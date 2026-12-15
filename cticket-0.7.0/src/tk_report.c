/*
** FILE   tk_report.c                                        LAYER L2
** ROLE   报表网格模型：TK_ELEM_REPORT 的轨道/行/单元格增删改查、合并拆分、分组路径、克隆。
** OWNS   tk_report_*（模型部分）、tkI_report_free / tkI_report_clone
** DEPENDS tk_util（内部结构来自 tk_internal.h；不回访 tk_template 的私有函数）
** MUST NOT 读写文件；布局渲染（引擎在 tk_layout.c）；信任输入的矩形范围
** RULES
**  R1 单元格数组按 (row, track) 升序存储；插入/删除用 memmove 维持有序。
**  R2 add/update 校验重叠：行区间与列轨道区间同时相交即拒绝（TK_E_RANGE）。
**     单元格必须落在已有行/轨道范围内（row+rowSpan<=rowCount, track+colSpan<=trackCount）。
**  R3 强异常安全：所有可能失败的分配完成后才提交（先 realloc 增容、再移动、后写入）。
**  R4 合并：与矩形相交的单元格必须完整落在矩形内（部分相交 -> TK_E_RANGE）；
**     左上格（不存在则以矩形左上角新建）扩大跨度，其余格子文字以空格依次并入后删除。
**  R5 拆分：命中已合并格还原为 1x1；命中普通格在 track+1 处插入等宽轨道（整列插入，
**     跨越新轨道的格子 colSpan+1，右侧格子右移）——设计文档约定的 Word 行为。
**  R6 插删轨道/行时单元格的归属调整顺序：先处理跨越者，再移动起点，最后删除整体位于其中的。
** STATUS 已实现
*/
#include "tk_internal.h"

/* ------------------------------ 定位 ------------------------------ */
static TkResult rep_find(TkTemplate *t, int32_t id, TkElem **out) {
    int32_t i;
    if (!t) return TK_E_INVALID_ARG;
    for (i = 0; i < t->elemCount; i++) {
        if (t->elems[i].id == id) {
            if (t->elems[i].type != TK_ELEM_REPORT) return TK_E_INVALID_ARG;
            *out = &t->elems[i];
            return TK_OK;
        }
    }
    return TK_E_NOTFOUND;
}
static TkResult rep_find_c(const TkTemplate *t, int32_t id, const TkElem **out) {
    return rep_find((TkTemplate *)t, id, (TkElem **)out);
}
static int rep_has_report_other(const TkTemplate *t, int32_t exceptId) {
    int32_t i;
    for (i = 0; i < t->elemCount; i++)
        if (t->elems[i].type == TK_ELEM_REPORT && t->elems[i].id != exceptId) return 1;
    return 0;
}

/* ------------------------------ 释放与克隆 ------------------------------ */
void tkI_report_free(TkReport *rep) {
    int32_t i;
    if (!rep) return;
    for (i = 0; i < rep->cellCount; i++) { tkI_free(rep->cells[i].text); tkI_free(rep->cells[i].fontFace); }
    tkI_free(rep->cells); tkI_free(rep->rows); tkI_free(rep->trackW);
    for (i = 0; i < TK_RGROUP_MAX; i++) tkI_free(rep->groupBy[i]);
    memset(rep, 0, sizeof *rep);
    tkI_free(rep);
}

TkResult tkI_report_clone(TkReport **out, const TkReport *src) {
    TkReport *r;
    int32_t i;
    if (!out) return TK_E_INVALID_ARG;
    *out = NULL;
    if (!src) return TK_E_INVALID_ARG;
    r = (TkReport *)tkI_calloc(1, sizeof *r);
    if (!r) return TK_E_NOMEM;
    if (src->trackCount > 0) {
        r->trackW = (TkUnit *)tkI_malloc((size_t)src->trackCount * sizeof(TkUnit));
        if (!r->trackW) { tkI_report_free(r); return TK_E_NOMEM; }
        memcpy(r->trackW, src->trackW, (size_t)src->trackCount * sizeof(TkUnit));
    }
    r->trackCount = r->trackCap = src->trackCount;
    if (src->rowCount > 0) {
        r->rows = (TkRRowRec *)tkI_malloc((size_t)src->rowCount * sizeof(TkRRowRec));
        if (!r->rows) { tkI_report_free(r); return TK_E_NOMEM; }
        memcpy(r->rows, src->rows, (size_t)src->rowCount * sizeof(TkRRowRec));
    }
    r->rowCount = r->rowCap = src->rowCount;
    for (i = 0; i < src->cellCount; i++) {
        TkRCellRec c = src->cells[i];
        c.text = tkI_strdup(src->cells[i].text ? src->cells[i].text : "");
        c.fontFace = (src->cells[i].fontFace && *src->cells[i].fontFace) ? tkI_strdup(src->cells[i].fontFace) : NULL;
        if (!c.text || (src->cells[i].fontFace && *src->cells[i].fontFace && !c.fontFace)) {
            tkI_free(c.text); tkI_free(c.fontFace);
            tkI_report_free(r);
            return TK_E_NOMEM;
        }
        if (r->cellCount >= r->cellCap) {
            void *arr = r->cells;
            TkResult rr = tkI_grow(&arr, &r->cellCap, r->cellCount + 1, sizeof(TkRCellRec));
            if (rr != TK_OK) { tkI_free(c.text); tkI_free(c.fontFace); tkI_report_free(r); return rr; }
            r->cells = (TkRCellRec *)arr;
        }
        r->cells[r->cellCount++] = c;
    }
    for (i = 0; i < TK_RGROUP_MAX; i++)
        if (src->groupBy[i]) {
            r->groupBy[i] = tkI_strdup(src->groupBy[i]);
            if (!r->groupBy[i]) { tkI_report_free(r); return TK_E_NOMEM; }
        }
    r->pen = src->pen;
    *out = r;
    return TK_OK;
}

TkResult tk_report_copy(TkTemplate *dst, int32_t dstId, const TkTemplate *src, int32_t srcId) {
    const TkElem *se;
    TkElem *de;
    TkResult r;
    if (!dst || !src) return TK_E_INVALID_ARG;
    r = rep_find_c(src, srcId, &se);
    if (r != TK_OK) return r;
    r = rep_find(dst, dstId, &de);
    if (r != TK_OK) return r;
    if (!de->report || !se->report) return TK_E_INVALID_ARG;
    {
        TkReport *nr = NULL;
        r = tkI_report_clone(&nr, se->report);
        if (r != TK_OK) return r;
        tkI_report_free(de->report);
        de->report = nr;
    }
    return TK_OK;
}

/* ------------------------------ 校验与查找 ------------------------------ */
static int rep_role_ok(TkRowRole r) { return r >= TK_ROLE_TITLE && r <= TK_ROLE_PAGE_FOOTER; }

static int rep_cell_hit(const TkRCellRec *c, int32_t row, int32_t track) {
    return row >= c->row && row < c->row + c->rowSpan && track >= c->track && track < c->track + c->colSpan;
}
static int rep_cell_cross(const TkRCellRec *a, int32_t row, int32_t track, int32_t rowSpan, int32_t colSpan) {
    int32_t r1 = row + rowSpan, t1 = track + colSpan;
    return row < a->row + a->rowSpan && r1 > a->row && track < a->track + a->colSpan && t1 > a->track;
}
/* 覆盖 (row,track) 的单元格下标；无则 -1 */
static int rep_cell_at(const TkReport *rep, int32_t row, int32_t track) {
    int32_t i;
    for (i = 0; i < rep->cellCount; i++) if (rep_cell_hit(&rep->cells[i], row, track)) return i;
    return -1;
}
/* 与区间相交的单元格下标；无则 -1（重叠检查用） */
static int rep_cell_cross_any(const TkReport *rep, int32_t row, int32_t track, int32_t rowSpan, int32_t colSpan) {
    int32_t i;
    for (i = 0; i < rep->cellCount; i++) if (rep_cell_cross(&rep->cells[i], row, track, rowSpan, colSpan)) return i;
    return -1;
}
/* (row,track) 的插入位置（升序）；存在相同锚点返回其下标 */
static int rep_insert_pos(const TkReport *rep, int32_t row, int32_t track) {
    int32_t lo = 0, hi = rep->cellCount;
    while (lo < hi) {
        int32_t mid = (lo + hi) / 2;
        const TkRCellRec *c = &rep->cells[mid];
        if (c->row < row || (c->row == row && c->track < track)) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

/* R2'(0.6.1) 来自文件/调用方的数值一律限定上限：损坏文件的 0x7ffffff0 不能靠
** 有符号溢出（row+rowSpan 回绕成负）绕过范围检查，也不许把行高/笔宽/字号撑爆
** 后续的 int32 累加。上限都远超真实版面（A4 宽 29700 单位 = 297mm）。 */
#define TK_LIM_R_TRACK_W 1000000   /* 单轨道宽上限：10m；256 轨道累加 < 2.56e8，int32 不溢出 */
#define TK_LIM_R_ROW_H   1000000   /* 行高上限：10m；512 行累加 < 5.12e8 */

static int rep_cell_desc_ok(const TkRCell *c) {
    if (!c) return 0;
    if (c->row < 0 || c->track < 0 || c->rowSpan < 1 || c->colSpan < 1) return 0;
    if (c->row >= TK_LIM_R_ROWS || c->track >= TK_LIM_R_TRACKS ||
        c->rowSpan > TK_LIM_R_ROWS || c->colSpan > TK_LIM_R_TRACKS) return 0;
    if ((unsigned)c->align > TK_ALIGN_RIGHT || c->overflow < TK_OVERFLOW_CLIP || c->overflow > TK_OVERFLOW_SHRINK) return 0;
    if (c->scale < 0 || c->scale > 4 || c->fontWeight < 0 || c->fontWeight > 10000) return 0;
    if (c->fontHeight < 0 || c->fontHeight > TK_LIM_R_ROW_H || c->borderPen < 0 || c->borderPen > TK_LIM_R_ROW_H) return 0;
    if (c->border & ~(uint32_t)TK_RB_ALL) return 0;
    return 1;
}

/* 溢出无关的包含检查：row > rowCount - rowSpan（两侧都已限上限，减法不回绕）。 */
static int rep_cell_out_of_range(const TkReport *rep, const TkRCell *c) {
    return c->row > rep->rowCount - c->rowSpan || c->track > rep->trackCount - c->colSpan;
}

/* ------------------------------ 轨道 ------------------------------ */
TkResult tk_report_track_add(TkTemplate *t, int32_t id, TkUnit width, int32_t *outIdx) {
    TkElem *e; TkReport *rep; void *arr;
    TkResult r;
    if (outIdx) *outIdx = 0;
    r = rep_find(t, id, &e);
    if (r != TK_OK) return r;
    rep = e->report;
    if (!rep) return TK_E_INVALID_ARG;
    if (width <= 0) return TK_E_INVALID_ARG;
    if (width > TK_LIM_R_TRACK_W) return TK_E_INVALID_ARG;               /* 0.6.1 上限 */
    if (rep->trackCount >= TK_LIM_R_TRACKS) return TK_E_LIMIT;
    arr = rep->trackW;
    r = tkI_grow(&arr, &rep->trackCap, rep->trackCount + 1, sizeof(TkUnit));
    if (r != TK_OK) return r;
    rep->trackW = (TkUnit *)arr;
    rep->trackW[rep->trackCount] = width;
    if (outIdx) *outIdx = rep->trackCount;
    rep->trackCount++;
    return TK_OK;
}

static TkResult rep_track_insert(TkReport *rep, int32_t at, TkUnit width) {
    int32_t i;
    void *arr;
    TkResult r;
    if (at < 0 || at > rep->trackCount) return TK_E_RANGE;
    if (width <= 0 || width > TK_LIM_R_TRACK_W) return TK_E_INVALID_ARG;   /* 0.6.1 上限 */
    if (rep->trackCount >= TK_LIM_R_TRACKS) return TK_E_LIMIT;
    arr = rep->trackW;
    r = tkI_grow(&arr, &rep->trackCap, rep->trackCount + 1, sizeof(TkUnit));
    if (r != TK_OK) return r;
    rep->trackW = (TkUnit *)arr;
    memmove(&rep->trackW[at + 1], &rep->trackW[at], (size_t)(rep->trackCount - at) * sizeof(TkUnit));
    rep->trackW[at] = width;
    rep->trackCount++;
    for (i = 0; i < rep->cellCount; i++) {
        TkRCellRec *c = &rep->cells[i];
        if (c->track >= at) c->track++;
        else if (c->track + c->colSpan > at) c->colSpan++;
    }
    return TK_OK;
}

TkResult tk_report_track_insert(TkTemplate *t, int32_t id, int32_t at, TkUnit width) {
    TkElem *e; TkReport *rep; TkResult r;
    r = rep_find(t, id, &e);
    if (r != TK_OK) return r;
    rep = e->report;
    if (!rep) return TK_E_INVALID_ARG;
    if (width <= 0) return TK_E_INVALID_ARG;
    return rep_track_insert(rep, at, width);
}

TkResult tk_report_track_remove(TkTemplate *t, int32_t id, int32_t track) {
    TkElem *e; TkReport *rep; TkResult r;
    int32_t i, w;
    if (r = rep_find(t, id, &e), r != TK_OK) return r;
    rep = e->report;
    if (!rep) return TK_E_INVALID_ARG;
    if (track < 0 || track >= rep->trackCount) return TK_E_RANGE;
    memmove(&rep->trackW[track], &rep->trackW[track + 1], (size_t)(rep->trackCount - track - 1) * sizeof(TkUnit));
    rep->trackCount--;
    for (i = rep->cellCount - 1; i >= 0; i--) {
        TkRCellRec *c = &rep->cells[i];
        if (c->track + c->colSpan > track && c->track < track) c->colSpan--;   /* 跨越者收窄 */
        else if (c->track == track && c->colSpan > 1) c->colSpan--;            /* 起点即被删轨道：右缩 */
        else if (c->track > track) c->track--;                                  /* 右侧整体左移 */
        else if (c->track == track) {                                           /* 整体在其中：删除 */
            tkI_free(c->text); tkI_free(c->fontFace);
            memmove(&rep->cells[i], &rep->cells[i + 1], (size_t)(rep->cellCount - i - 1) * sizeof(TkRCellRec));
            rep->cellCount--;
        }
    }
    (void)w;
    return TK_OK;
}

TkResult tk_report_track_set_width(TkTemplate *t, int32_t id, int32_t track, TkUnit width) {
    TkElem *e; TkReport *rep; TkResult r;
    if (r = rep_find(t, id, &e), r != TK_OK) return r;
    rep = e->report;
    if (!rep) return TK_E_INVALID_ARG;
    if (track < 0 || track >= rep->trackCount) return TK_E_RANGE;
    if (width <= 0 || width > TK_LIM_R_TRACK_W) return TK_E_INVALID_ARG;   /* 0.6.1 上限 */
    rep->trackW[track] = width;
    return TK_OK;
}

TkResult tk_report_track_get_width(const TkTemplate *t, int32_t id, int32_t track, TkUnit *out) {
    const TkElem *e; TkResult r;
    if (!out) return TK_E_INVALID_ARG;
    *out = 0;
    if (r = rep_find_c(t, id, &e), r != TK_OK) return r;
    if (!e->report) return TK_E_INVALID_ARG;
    if (track < 0 || track >= e->report->trackCount) return TK_E_RANGE;
    *out = e->report->trackW[track];
    return TK_OK;
}

int32_t tk_report_track_count(const TkTemplate *t, int32_t id) {
    const TkElem *e;
    if (rep_find_c(t, id, &e) != TK_OK || !e->report) return 0;
    return e->report->trackCount;
}

/* ------------------------------ 行 ------------------------------ */
static TkResult rep_row_desc_ok(const TkRRow *d) {
    if (!d || !rep_role_ok(d->role) || d->height < 0) return TK_E_INVALID_ARG;
    if (d->height > TK_LIM_R_ROW_H) return TK_E_INVALID_ARG;            /* 0.6.1 上限 */
    if (d->groupLevel < 0 || d->groupLevel >= TK_RGROUP_MAX) return TK_E_INVALID_ARG;
    return TK_OK;
}

static TkResult rep_row_grow(TkReport *rep, int32_t need) {
    void *arr;
    TkResult r;
    if (rep->rowCount >= TK_LIM_R_ROWS) return TK_E_LIMIT;
    arr = rep->rows;
    r = tkI_grow(&arr, &rep->rowCap, need, sizeof(TkRRowRec));
    if (r != TK_OK) return r;
    rep->rows = (TkRRowRec *)arr;
    return TK_OK;
}

TkResult tk_report_row_add(TkTemplate *t, int32_t id, const TkRRow *row, int32_t *outIdx) {
    TkElem *e; TkReport *rep; TkResult r;
    if (outIdx) *outIdx = 0;
    if (r = rep_find(t, id, &e), r != TK_OK) return r;
    rep = e->report;
    if (!rep) return TK_E_INVALID_ARG;
    r = rep_row_desc_ok(row);
    if (r != TK_OK) return r;
    r = rep_row_grow(rep, rep->rowCount + 1);
    if (r != TK_OK) return r;
    rep->rows[rep->rowCount].role = row->role;
    rep->rows[rep->rowCount].height = row->height;
    rep->rows[rep->rowCount].groupLevel =
        (row->role == TK_ROLE_GROUP_HEADER || row->role == TK_ROLE_GROUP_FOOTER) ? row->groupLevel : 0;
    if (outIdx) *outIdx = rep->rowCount;
    rep->rowCount++;
    return TK_OK;
}

static void rep_row_insert_at(TkReport *rep, int32_t at, const TkRRow *row) {
    memmove(&rep->rows[at + 1], &rep->rows[at], (size_t)(rep->rowCount - at) * sizeof(TkRRowRec));
    rep->rows[at].role = row->role;
    rep->rows[at].height = row->height;
    rep->rows[at].groupLevel = row->groupLevel;
    rep->rowCount++;
}

TkResult tk_report_row_insert(TkTemplate *t, int32_t id, int32_t at, const TkRRow *row) {
    TkElem *e; TkReport *rep; TkResult r;
    int32_t i;
    if (r = rep_find(t, id, &e), r != TK_OK) return r;
    rep = e->report;
    if (!rep) return TK_E_INVALID_ARG;
    r = rep_row_desc_ok(row);
    if (r != TK_OK) return r;
    if (at < 0 || at > rep->rowCount) return TK_E_RANGE;
    r = rep_row_grow(rep, rep->rowCount + 1);
    if (r != TK_OK) return r;
    rep_row_insert_at(rep, at, row);
    for (i = 0; i < rep->cellCount; i++) {
        TkRCellRec *c = &rep->cells[i];
        if (c->row >= at) c->row++;
        else if (c->row + c->rowSpan > at) c->rowSpan++;
    }
    return TK_OK;
}

TkResult tk_report_row_remove(TkTemplate *t, int32_t id, int32_t row) {
    TkElem *e; TkReport *rep; TkResult r;
    int32_t i;
    if (r = rep_find(t, id, &e), r != TK_OK) return r;
    rep = e->report;
    if (!rep) return TK_E_INVALID_ARG;
    if (row < 0 || row >= rep->rowCount) return TK_E_RANGE;
    memmove(&rep->rows[row], &rep->rows[row + 1], (size_t)(rep->rowCount - row - 1) * sizeof(TkRRowRec));
    rep->rowCount--;
    for (i = rep->cellCount - 1; i >= 0; i--) {
        TkRCellRec *c = &rep->cells[i];
        if (c->row + c->rowSpan > row && c->row < row) c->rowSpan--;
        else if (c->row == row && c->rowSpan > 1) c->rowSpan--;
        else if (c->row > row) c->row--;
        else if (c->row == row) {
            tkI_free(c->text); tkI_free(c->fontFace);
            memmove(&rep->cells[i], &rep->cells[i + 1], (size_t)(rep->cellCount - i - 1) * sizeof(TkRCellRec));
            rep->cellCount--;
        }
    }
    return TK_OK;
}

TkResult tk_report_row_update(TkTemplate *t, int32_t id, int32_t row, const TkRRow *desc) {
    TkElem *e; TkReport *rep; TkResult r;
    if (r = rep_find(t, id, &e), r != TK_OK) return r;
    rep = e->report;
    if (!rep) return TK_E_INVALID_ARG;
    r = rep_row_desc_ok(desc);
    if (r != TK_OK) return r;
    if (row < 0 || row >= rep->rowCount) return TK_E_RANGE;
    rep->rows[row].role = desc->role;
    rep->rows[row].height = desc->height;
    rep->rows[row].groupLevel =
        (desc->role == TK_ROLE_GROUP_HEADER || desc->role == TK_ROLE_GROUP_FOOTER) ? desc->groupLevel : 0;
    return TK_OK;
}

TkResult tk_report_row_get(const TkTemplate *t, int32_t id, int32_t row, TkRRow *out) {
    const TkElem *e; TkResult r;
    if (!out) return TK_E_INVALID_ARG;
    memset(out, 0, sizeof *out);
    if (r = rep_find_c(t, id, &e), r != TK_OK) return r;
    if (!e->report) return TK_E_INVALID_ARG;
    if (row < 0 || row >= e->report->rowCount) return TK_E_RANGE;
    out->role = e->report->rows[row].role;
    out->height = e->report->rows[row].height;
    out->groupLevel = e->report->rows[row].groupLevel;
    return TK_OK;
}

int32_t tk_report_row_count(const TkTemplate *t, int32_t id) {
    const TkElem *e;
    if (rep_find_c(t, id, &e) != TK_OK || !e->report) return 0;
    return e->report->rowCount;
}

/* ------------------------------ 单元格 ------------------------------ */
static TkResult rep_cell_grow(TkReport *rep, int32_t need) {
    void *arr;
    TkResult r;
    if (rep->cellCount >= TK_LIM_R_CELLS) return TK_E_LIMIT;
    arr = rep->cells;
    r = tkI_grow(&arr, &rep->cellCap, need, sizeof(TkRCellRec));
    if (r != TK_OK) return r;
    rep->cells = (TkRCellRec *)arr;
    return TK_OK;
}

/* 把公开描述转成内部记录（字符串已拷贝）。失败返回 TK_E_NOMEM/LIMIT。 */
static TkResult rep_cell_rec(const TkReport *rep, const TkRCell *d, TkRCellRec *out) {
    memset(out, 0, sizeof *out);
    out->row = d->row; out->track = d->track; out->rowSpan = d->rowSpan; out->colSpan = d->colSpan;
    out->text = tkI_strdup(d->text ? d->text : "");
    if (!out->text) return TK_E_NOMEM;
    if (d->fontFace && *d->fontFace) {
        out->fontFace = tkI_strdup(d->fontFace);
        if (!out->fontFace) { tkI_free(out->text); out->text = NULL; return TK_E_NOMEM; }
    }
    if (rep && (out->text && strlen(out->text) >= (size_t)TK_LIM_STRING)) {
        tkI_free(out->text); tkI_free(out->fontFace);
        return TK_E_LIMIT;
    }
    out->fontHeight = d->fontHeight; out->fontWeight = d->fontWeight; out->align = d->align;
    out->overflow = d->overflow; out->scale = d->scale == 1 ? 0 : d->scale;
    out->color = d->color; out->border = d->border; out->borderPen = d->borderPen;
    return TK_OK;
}
static void rep_cell_rec_free(TkRCellRec *c) { tkI_free(c->text); tkI_free(c->fontFace); memset(c, 0, sizeof *c); }

static void rep_cell_to_desc(const TkRCellRec *c, TkRCell *out) {
    memset(out, 0, sizeof *out);
    out->row = c->row; out->track = c->track; out->rowSpan = c->rowSpan; out->colSpan = c->colSpan;
    out->text = c->text; out->fontFace = c->fontFace;
    out->fontHeight = c->fontHeight; out->fontWeight = c->fontWeight; out->align = c->align;
    out->overflow = c->overflow; out->scale = c->scale; out->color = c->color;
    out->border = c->border; out->borderPen = c->borderPen;
}

TkResult tk_report_cell_add(TkTemplate *t, int32_t id, const TkRCell *cell) {
    TkElem *e; TkReport *rep; TkRCellRec rec;
    TkResult r;
    int32_t at;
    if (r = rep_find(t, id, &e), r != TK_OK) return r;
    rep = e->report;
    if (!rep) return TK_E_INVALID_ARG;
    if (!rep_cell_desc_ok(cell)) return TK_E_INVALID_ARG;
    if (rep_cell_out_of_range(rep, cell)) return TK_E_RANGE;
    if (rep_cell_cross_any(rep, cell->row, cell->track, cell->rowSpan, cell->colSpan) >= 0) return TK_E_RANGE;
    r = rep_cell_rec(rep, cell, &rec);
    if (r != TK_OK) return r;
    r = rep_cell_grow(rep, rep->cellCount + 1);
    if (r != TK_OK) { rep_cell_rec_free(&rec); return r; }
    at = rep_insert_pos(rep, cell->row, cell->track);
    memmove(&rep->cells[at + 1], &rep->cells[at], (size_t)(rep->cellCount - at) * sizeof(TkRCellRec));
    rep->cells[at] = rec;
    rep->cellCount++;
    return TK_OK;
}

TkResult tk_report_cell_update(TkTemplate *t, int32_t id, const TkRCell *cell) {
    TkElem *e; TkReport *rep; TkRCellRec rec, old;
    TkResult r;
    int32_t at;
    if (r = rep_find(t, id, &e), r != TK_OK) return r;
    rep = e->report;
    if (!rep) return TK_E_INVALID_ARG;
    if (!rep_cell_desc_ok(cell)) return TK_E_INVALID_ARG;
    if (rep_cell_out_of_range(rep, cell)) return TK_E_RANGE;
    at = rep_cell_at(rep, cell->row, cell->track);
    if (at < 0) return TK_E_NOTFOUND;
    /* 位置锚点不变（row/track 即定位键），允许改跨度：与其它格子相交则拒绝 */
    {
        int32_t i;
        for (i = 0; i < rep->cellCount; i++)
            if (i != at && rep_cell_cross(&rep->cells[i], cell->row, cell->track, cell->rowSpan, cell->colSpan))
                return TK_E_RANGE;
    }
    r = rep_cell_rec(rep, cell, &rec);
    if (r != TK_OK) return r;
    old = rep->cells[at];
    rep->cells[at] = rec;
    rep_cell_rec_free(&old);
    return TK_OK;
}

TkResult tk_report_cell_remove(TkTemplate *t, int32_t id, int32_t row, int32_t track) {
    TkElem *e; TkReport *rep; TkResult r;
    int32_t at;
    if (r = rep_find(t, id, &e), r != TK_OK) return r;
    rep = e->report;
    if (!rep) return TK_E_INVALID_ARG;
    at = rep_cell_at(rep, row, track);
    if (at < 0) return TK_E_NOTFOUND;
    rep_cell_rec_free(&rep->cells[at]);
    memmove(&rep->cells[at], &rep->cells[at + 1], (size_t)(rep->cellCount - at - 1) * sizeof(TkRCellRec));
    rep->cellCount--;
    return TK_OK;
}

TkResult tk_report_cell_get(const TkTemplate *t, int32_t id, int32_t row, int32_t track, TkRCell *out) {
    const TkElem *e; TkResult r;
    int32_t at;
    if (!out) return TK_E_INVALID_ARG;
    memset(out, 0, sizeof *out);
    if (r = rep_find_c(t, id, &e), r != TK_OK) return r;
    if (!e->report) return TK_E_INVALID_ARG;
    at = rep_cell_at(e->report, row, track);
    if (at < 0) return TK_E_NOTFOUND;
    rep_cell_to_desc(&e->report->cells[at], out);
    return TK_OK;
}

int32_t tk_report_cell_count(const TkTemplate *t, int32_t id) {
    const TkElem *e;
    if (rep_find_c(t, id, &e) != TK_OK || !e->report) return 0;
    return e->report->cellCount;
}

TkResult tk_report_cell_at(const TkTemplate *t, int32_t id, int32_t index, TkRCell *out) {
    const TkElem *e; TkResult r;
    if (!out) return TK_E_INVALID_ARG;
    memset(out, 0, sizeof *out);
    if (r = rep_find_c(t, id, &e), r != TK_OK) return r;
    if (!e->report) return TK_E_INVALID_ARG;
    if (index < 0 || index >= e->report->cellCount) return TK_E_RANGE;
    rep_cell_to_desc(&e->report->cells[index], out);
    return TK_OK;
}

/* ------------------------------ 合并 / 拆分 ------------------------------ */
TkResult tk_report_merge(TkTemplate *t, int32_t id,
                         int32_t row0, int32_t track0, int32_t row1, int32_t track1) {
    TkElem *e; TkReport *rep; TkResult r;
    int32_t i, anchor, firstHit;
    TkRCellRec merged;
    char *text;
    size_t cap = 64, len = 0;
    if (r = rep_find(t, id, &e), r != TK_OK) return r;
    rep = e->report;
    if (!rep) return TK_E_INVALID_ARG;
    if (row0 > row1) { int32_t tmp = row0; row0 = row1; row1 = tmp; }
    if (track0 > track1) { int32_t tmp = track0; track0 = track1; track1 = tmp; }
    if (row0 < 0 || track0 < 0 || row1 >= rep->rowCount || track1 >= rep->trackCount) return TK_E_RANGE;
    /* 0.6.1：相交格必须完整落在矩形内（减法不回绕——两侧均已限上限） */
    anchor = -1; firstHit = -1;
    for (i = 0; i < rep->cellCount; i++) {
        const TkRCellRec *c = &rep->cells[i];
        if (!rep_cell_cross(c, row0, track0, row1 - row0 + 1, track1 - track0 + 1)) continue;
        if (c->row < row0 || c->row > row1 + 1 - c->rowSpan ||
            c->track < track0 || c->track > track1 + 1 - c->colSpan) return TK_E_RANGE;
        if (c->row == row0 && c->track == track0) anchor = i;
        if (firstHit < 0) firstHit = i;
    }
    /* 样式基准：优先锚点格，否则第一个相交格 */
    memset(&merged, 0, sizeof merged);
    if (anchor >= 0) merged = rep->cells[anchor];
    else if (firstHit >= 0) merged = rep->cells[firstHit];
    else { /* 空矩形：默认样式 */ }
    merged.row = row0; merged.track = track0;
    merged.rowSpan = row1 - row0 + 1; merged.colSpan = track1 - track0 + 1;
    merged.text = NULL; merged.fontFace = NULL;
    if ((anchor >= 0 && rep->cells[anchor].fontFace) || (anchor < 0 && firstHit >= 0 && rep->cells[firstHit].fontFace)) {
        const char *f = anchor >= 0 ? rep->cells[anchor].fontFace : rep->cells[firstHit].fontFace;
        if (f && *f) {
            merged.fontFace = tkI_strdup(f);
            if (!merged.fontFace) return TK_E_NOMEM;
        }
    }
    /* 文字：锚点文字在前，其余非空文字以空格依次并入 */
    text = (char *)tkI_malloc(cap);
    if (!text) { tkI_free(merged.fontFace); return TK_E_NOMEM; }
    text[0] = '\0';
    if (anchor >= 0 && rep->cells[anchor].text && *rep->cells[anchor].text) {
        size_t al = strlen(rep->cells[anchor].text);
        while (al + 1 > cap) {                          /* 锚点文字同样先扩容再拷贝 */
            size_t nc = cap * 2;
            char *nb = (char *)tkI_realloc(text, nc);
            if (!nb) { tkI_free(text); tkI_free(merged.fontFace); return TK_E_NOMEM; }
            text = nb; cap = nc;
        }
        memcpy(text, rep->cells[anchor].text, al + 1);
        len = al;
    }
    for (i = 0; i < rep->cellCount; i++) {
        const TkRCellRec *c = &rep->cells[i];
        if (i == anchor || !rep_cell_cross(c, row0, track0, merged.rowSpan, merged.colSpan)) continue;
        if (!c->text || !*c->text) continue;
        if (len) {
            while (len + 2 > cap) {
                size_t nc = cap * 2;
                char *nb = (char *)tkI_realloc(text, nc);
                if (!nb) { tkI_free(text); tkI_free(merged.fontFace); return TK_E_NOMEM; }
                text = nb; cap = nc;
            }
            text[len++] = ' ';
            text[len] = '\0';
        }
        while (len + strlen(c->text) + 1 > cap) {
            size_t nc = cap * 2;
            char *nb = (char *)tkI_realloc(text, nc);
            if (!nb) { tkI_free(text); tkI_free(merged.fontFace); return TK_E_NOMEM; }
            text = nb; cap = nc;
        }
        memcpy(text + len, c->text, strlen(c->text));
        len += strlen(c->text);
        text[len] = '\0';
        if (len >= (size_t)TK_LIM_STRING) {
            tkI_free(text); tkI_free(merged.fontFace);
            return TK_E_LIMIT;
        }
    }
    /* 删除全部相交格，再插入合并格（数组必然腾出空位，插入不会超限） */
    for (i = rep->cellCount - 1; i >= 0; i--) {
        if (rep_cell_cross(&rep->cells[i], row0, track0, merged.rowSpan, merged.colSpan)) {
            rep_cell_rec_free(&rep->cells[i]);
            memmove(&rep->cells[i], &rep->cells[i + 1], (size_t)(rep->cellCount - i - 1) * sizeof(TkRCellRec));
            rep->cellCount--;
        }
    }
    merged.text = text;
    {
        int32_t at = rep_insert_pos(rep, row0, track0);
        r = rep_cell_grow(rep, rep->cellCount + 1);
        if (r != TK_OK) { rep_cell_rec_free(&merged); return r; }
        memmove(&rep->cells[at + 1], &rep->cells[at], (size_t)(rep->cellCount - at) * sizeof(TkRCellRec));
        rep->cells[at] = merged;
        rep->cellCount++;
    }
    return TK_OK;
}

TkResult tk_report_split(TkTemplate *t, int32_t id, int32_t row, int32_t track) {
    TkElem *e; TkReport *rep; TkResult r;
    int32_t at;
    if (r = rep_find(t, id, &e), r != TK_OK) return r;
    rep = e->report;
    if (!rep) return TK_E_INVALID_ARG;
    if (row < 0 || row >= rep->rowCount || track < 0 || track >= rep->trackCount) return TK_E_RANGE;
    at = rep_cell_at(rep, row, track);
    if (at < 0) return TK_E_RANGE;
    if (rep->cells[at].rowSpan > 1 || rep->cells[at].colSpan > 1) {
        rep->cells[at].rowSpan = 1;                 /* 已合并：还原为 1x1（内容留在锚点） */
        rep->cells[at].colSpan = 1;
        return TK_OK;
    }
    /* 普通格：在 track+1 处插入等宽轨道 */
    return rep_track_insert(rep, track + 1, rep->trackW[track]);
}

/* ------------------------------ 分组 / 笔宽 ------------------------------ */
TkResult tk_report_set_group(TkTemplate *t, int32_t id, int32_t level, const char *path) {
    TkElem *e; TkReport *rep; TkResult r;
    char *d = NULL;
    if (r = rep_find(t, id, &e), r != TK_OK) return r;
    rep = e->report;
    if (!rep) return TK_E_INVALID_ARG;
    if (level < 0 || level >= TK_RGROUP_MAX) return TK_E_RANGE;
    if (path && *path) {
        if (strlen(path) >= (size_t)TK_LIM_PATH) return TK_E_LIMIT;
        d = tkI_strdup(path);
        if (!d) return TK_E_NOMEM;
    }
    tkI_free(rep->groupBy[level]);
    rep->groupBy[level] = d;
    return TK_OK;
}

const char *tk_report_group(const TkTemplate *t, int32_t id, int32_t level) {
    const TkElem *e;
    if (rep_find_c(t, id, &e) != TK_OK || !e->report) return NULL;
    if (level < 0 || level >= TK_RGROUP_MAX) return NULL;
    return e->report->groupBy[level];
}

TkResult tk_report_set_pen(TkTemplate *t, int32_t id, TkUnit pen) {
    TkElem *e; TkReport *rep; TkResult r;
    if (r = rep_find(t, id, &e), r != TK_OK) return r;
    rep = e->report;
    if (!rep) return TK_E_INVALID_ARG;
    if (pen < 0 || pen > TK_LIM_R_ROW_H) return TK_E_INVALID_ARG;          /* 0.6.1 上限 */
    rep->pen = pen;
    return TK_OK;
}

TkUnit tk_report_pen(const TkTemplate *t, int32_t id) {
    const TkElem *e;
    if (rep_find_c(t, id, &e) != TK_OK || !e->report) return 0;
    return e->report->pen;
}

/* 给 tk_template.c 用的查询：模板里是否已有报表元素（除 exceptId 外） */
int tkI_report_unique_ok(const TkTemplate *t, int32_t exceptId) {
    return !rep_has_report_other(t, exceptId);
}
