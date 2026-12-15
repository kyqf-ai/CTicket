/*
** FILE   tk_template.c                                     LAYER L2
** ROLE   模板内存模型：元数据、元素增删改移、表格/图片附属数据、字段字典、网格换算。
** OWNS   tk_template_*（除 load/save）；tk_grid_*
** DEPENDS tk_util
** MUST NOT 读写文件；布局；渲染；解析字段值
** RULES
**  T1 add/update/set_* 拷贝所有入参；失败时模板保持原状（强异常安全）。
**  T2 id 从 1 起单调递增，删除后不复用。
**  T3 update 不可改变 type；TABLE 的 rows/cols 改变时 colWidths/cells 重置，否则保留；
**     IMAGE 的位图数据在 update 中保留（imgW/imgH 入参被忽略，由 image_set 决定）。
**  T4 只存与 type 相关的字段，其余清零，保证存取与序列化确定。
**  T5 校验：TEXT/FIELD row>=0 col>=0 span>=1，scale∈[0,4]，maxRows∈[0,1000]，flags 只允许已定义位；rect 规范(left<=right,top<=bottom)；
**     LINE 必须水平或垂直且 vertical 与 rect 一致；TABLE rows/cols 在上限内，
**     headerRows+repeatRows<=rows；违反返回 TK_E_INVALID_ARG / TK_E_LIMIT。
**  T6 tk_grid_x(col) = originX + (col*2540 + cpi/2)/cpi，tk_grid_y 同理（逐格取整，不累积）。
** STATUS 已实现
*/
#include "tk_internal.h"

/* ------------------------------ 网格 ------------------------------ */
static int tpl_cpi_ok(int v) { return v == TK_CPI_10 || v == TK_CPI_12 || v == TK_CPI_17; }
static int tpl_lpi_ok(int v) { return v == TK_LPI_6 || v == TK_LPI_8; }

static int64_t tpl_grid_pos(TkUnit origin, int64_t idx, int32_t per) {
    return origin + (idx * 2540 + per / 2) / per;
}
TkUnit tk_grid_x(const TkGridSpec *g, int32_t col) {
    int32_t cpi;
    if (!g) return 0;
    cpi = tpl_cpi_ok(g->cpi) ? (int32_t)g->cpi : 10;
    return (TkUnit)(g->originX + ((int64_t)col * 2540 + cpi / 2) / cpi);
}
TkUnit tk_grid_y(const TkGridSpec *g, int32_t row) {
    int32_t lpi;
    if (!g) return 0;
    lpi = tpl_lpi_ok(g->lpi) ? (int32_t)g->lpi : 6;
    return (TkUnit)(g->originY + ((int64_t)row * 2540 + lpi / 2) / lpi);
}
TkUnit tk_grid_cell_w(const TkGridSpec *g) {
    int32_t cpi = (g && tpl_cpi_ok(g->cpi)) ? (int32_t)g->cpi : 10;
    return (2540 + cpi / 2) / cpi;
}
TkUnit tk_grid_cell_h(const TkGridSpec *g) {
    int32_t lpi = (g && tpl_lpi_ok(g->lpi)) ? (int32_t)g->lpi : 6;
    return (2540 + lpi / 2) / lpi;
}

static int64_t tpl_floor_div(int64_t a, int64_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

int32_t tk_grid_col_at(const TkGridSpec *g, TkUnit x) {
    int32_t cpi;
    int64_t c;
    if (!g) return 0;
    cpi = tpl_cpi_ok(g->cpi) ? (int32_t)g->cpi : 10;
    c = tpl_floor_div(((int64_t)x - g->originX) * cpi, 2540);
    while (tpl_grid_pos(g->originX, c + 1, cpi) <= x) c++;      /* tk_grid_x 逐格取整：用单调性修正估计值 */
    while (tpl_grid_pos(g->originX, c, cpi) > x) c--;
    return (int32_t)c;
}
int32_t tk_grid_row_at(const TkGridSpec *g, TkUnit y) {
    int32_t lpi;
    int64_t r;
    if (!g) return 0;
    lpi = tpl_lpi_ok(g->lpi) ? (int32_t)g->lpi : 6;
    r = tpl_floor_div(((int64_t)y - g->originY) * lpi, 2540);
    while (tpl_grid_pos(g->originY, r + 1, lpi) <= y) r++;
    while (tpl_grid_pos(g->originY, r, lpi) > y) r--;
    return (int32_t)r;
}

/* ------------------------------ 内部工具 ------------------------------ */
static char *tpl_dup_opt(const char *s) {      /* NULL/空 -> NULL；否则拷贝；内存失败也是 NULL，由调用方区分 */
    return (s && *s) ? tkI_strdup(s) : NULL;
}
static int tpl_str_ok(const char *s) { return !s || strlen(s) < (size_t)TK_LIM_STRING; }
static int tpl_rect_ok(const TkRect *r) { return r->left <= r->right && r->top <= r->bottom; }
static int tpl_unit_ok(TkUnit v) { return v >= -TK_LIM_UNIT && v <= TK_LIM_UNIT; }

static void tpl_elem_free_parts(TkElem *e) {
    int32_t i;
    tkI_free(e->text); tkI_free(e->fontFace); tkI_free(e->colWidths);
    if (e->cells) {
        for (i = 0; i < e->rows * e->cols; i++) tkI_free(e->cells[i]);
        tkI_free(e->cells);
    }
    tkI_free(e->bits);
    tkI_report_free(e->report);
    memset(e, 0, sizeof *e);
}

static TkResult tpl_validate_desc(const TkElemDesc *d) {
    if (!d || d->type < TK_ELEM_TEXT || d->type > TK_ELEM_REPORT) return TK_E_INVALID_ARG;
    if ((unsigned)d->align > TK_ALIGN_RIGHT || d->fontHeight < 0 || d->fontWeight < 0) return TK_E_INVALID_ARG;
    if (!tpl_str_ok(d->text) || !tpl_str_ok(d->fontFace)) return TK_E_LIMIT;
    if (d->fontHeight > TK_LIM_UNIT) return TK_E_LIMIT;
    if (d->type == TK_ELEM_TEXT || d->type == TK_ELEM_FIELD) {
        if (d->row > TK_LIM_GRID || d->col > TK_LIM_GRID || d->span > TK_LIM_GRID) return TK_E_LIMIT;
    } else {
        if (!tpl_unit_ok(d->rect.left) || !tpl_unit_ok(d->rect.top) ||
            !tpl_unit_ok(d->rect.right) || !tpl_unit_ok(d->rect.bottom)) return TK_E_LIMIT;
        if (d->type == TK_ELEM_LINE && d->penWidth > TK_LIM_UNIT) return TK_E_LIMIT;
        if (d->type == TK_ELEM_TABLE && (d->rowHeight > TK_LIM_UNIT || d->gridPen > TK_LIM_UNIT)) return TK_E_LIMIT;
    }
    switch (d->type) {
    case TK_ELEM_TEXT: case TK_ELEM_FIELD:
        if (d->row < 0 || d->col < 0 || d->span < 1) return TK_E_INVALID_ARG;
        if (d->overflow != TK_OVERFLOW_CLIP && d->overflow != TK_OVERFLOW_SHRINK) return TK_E_INVALID_ARG;
        if (d->scale < 0 || d->scale > 4 || d->maxRows < 0 || d->maxRows > 1000) return TK_E_INVALID_ARG;
        if (d->flags & ~(uint32_t)TK_ELEM_F_TEXT_TEMPLATE) return TK_E_INVALID_ARG;
        if ((d->flags & TK_ELEM_F_TEXT_TEMPLATE) && d->type != TK_ELEM_TEXT) return TK_E_INVALID_ARG;
        break;
    case TK_ELEM_LINE:
        if (!tpl_rect_ok(&d->rect) || d->penWidth < 0) return TK_E_INVALID_ARG;
        if (d->vertical ? d->rect.left != d->rect.right : d->rect.top != d->rect.bottom) return TK_E_INVALID_ARG;
        break;
    case TK_ELEM_TABLE:
        if (!tpl_rect_ok(&d->rect) || d->rowHeight < 0 || d->gridPen < 0) return TK_E_INVALID_ARG;
        if (d->rows < 1 || d->cols < 1 || d->headerRows < 0 || d->repeatRows < 0) return TK_E_INVALID_ARG;
        if (d->rows > TK_LIM_TABLE_ROWS || d->cols > TK_LIM_TABLE_COLS ||
            d->rows * d->cols > TK_LIM_CELLS) return TK_E_LIMIT;
        if ((int64_t)d->headerRows + d->repeatRows > d->rows) return TK_E_INVALID_ARG;
        break;
    case TK_ELEM_IMAGE:
        if (!tpl_rect_ok(&d->rect)) return TK_E_INVALID_ARG;
        break;
    case TK_ELEM_REPORT:                                   /* right/bottom 为 0 = 取纸张宽/高 */
        if ((d->rect.right != 0 && d->rect.right < d->rect.left) ||
            (d->rect.bottom != 0 && d->rect.bottom < d->rect.top)) return TK_E_INVALID_ARG;
        break;
    }
    return TK_OK;
}

/* 把与 type 相关的标量字段写入 e（e->type 已设置）；其余清零。字符串/附属数据不在此处理。 */
static void tpl_apply_scalars(TkElem *e, const TkElemDesc *d) {
    e->fontHeight = 0; e->fontWeight = 0; e->align = TK_ALIGN_LEFT; e->color = 0;
    e->row = e->col = e->span = 0; e->overflow = TK_OVERFLOW_CLIP;
    memset(&e->rect, 0, sizeof e->rect);
    e->penWidth = 0; e->vertical = 0; e->scale = 0; e->maxRows = 0; e->flags = 0;
    e->rowHeight = 0; e->gridPen = 0; e->headerRows = e->repeatRows = 0;
    e->color = d->color;
    switch (e->type) {
    case TK_ELEM_TEXT: case TK_ELEM_FIELD:
        e->fontHeight = d->fontHeight; e->fontWeight = d->fontWeight; e->align = d->align;
        e->row = d->row; e->col = d->col; e->span = d->span; e->overflow = d->overflow;
        e->scale = d->scale == 1 ? 0 : d->scale;            /* 1 与 0 等价，统一存 0，保证存取确定 */
        e->vertical = d->vertical ? 1 : 0; e->maxRows = d->vertical ? d->maxRows : 0; e->flags = d->flags;
        break;
    case TK_ELEM_LINE:
        e->rect = d->rect; e->penWidth = d->penWidth; e->vertical = d->vertical ? 1 : 0;
        break;
    case TK_ELEM_TABLE:
        e->fontHeight = d->fontHeight; e->fontWeight = d->fontWeight; e->align = d->align;
        e->rect = d->rect; e->rowHeight = d->rowHeight; e->gridPen = d->gridPen;
        e->headerRows = d->headerRows; e->repeatRows = d->repeatRows;
        break;
    case TK_ELEM_IMAGE:
        e->rect = d->rect;
        break;
    case TK_ELEM_REPORT:
        e->rect = d->rect;
        break;
    }
}

static void tpl_to_desc(const TkElem *e, TkElemDesc *d) {
    memset(d, 0, sizeof *d);
    d->type = e->type; d->id = e->id; d->text = e->text; d->fontFace = e->fontFace;
    d->fontHeight = e->fontHeight; d->fontWeight = e->fontWeight; d->align = e->align; d->color = e->color;
    d->row = e->row; d->col = e->col; d->span = e->span; d->overflow = e->overflow;
    d->rect = e->rect; d->penWidth = e->penWidth; d->vertical = e->vertical;
    d->rows = e->rows; d->cols = e->cols; d->rowHeight = e->rowHeight; d->gridPen = e->gridPen;
    d->headerRows = e->headerRows; d->repeatRows = e->repeatRows;
    d->imgW = e->imgW; d->imgH = e->imgH;
    d->scale = e->scale; d->maxRows = e->maxRows; d->flags = e->flags;
}

static int32_t tpl_index_of(const TkTemplate *t, int32_t id) {
    int32_t i;
    if (!t) return -1;
    for (i = 0; i < t->elemCount; i++) if (t->elems[i].id == id) return i;
    return -1;
}

static TkResult tpl_find_typed(const TkTemplate *t, int32_t id, TkElemType type, TkElem **out) {
    int32_t i;
    if (!t) return TK_E_INVALID_ARG;
    i = tpl_index_of(t, id);
    if (i < 0) return TK_E_NOTFOUND;
    if (t->elems[i].type != type) return TK_E_INVALID_ARG;
    *out = &t->elems[i];
    return TK_OK;
}

/* ------------------------------ 元数据 ------------------------------ */
static TkResult tpl_validate_meta(const TkTemplateMeta *m) {
    if (m->paperW <= 0 || m->paperH <= 0 || m->defaultFontHeight < 0) return TK_E_INVALID_ARG;
    if (m->paperW > TK_LIM_UNIT || m->paperH > TK_LIM_UNIT || m->defaultFontHeight > TK_LIM_UNIT ||
        !tpl_unit_ok(m->grid.originX) || !tpl_unit_ok(m->grid.originY)) return TK_E_LIMIT;
    if (m->copies < 1) return TK_E_INVALID_ARG;
    if (m->copies > TK_LIM_COPIES) return TK_E_LIMIT;
    if (!tpl_cpi_ok(m->grid.cpi) || !tpl_lpi_ok(m->grid.lpi)) return TK_E_INVALID_ARG;
    if (!tpl_str_ok(m->name) || !tpl_str_ok(m->defaultFont)) return TK_E_LIMIT;
    return TK_OK;
}

void tk_template_free(TkTemplate *t) {
    int32_t i;
    if (!t) return;
    for (i = 0; i < t->elemCount; i++) tpl_elem_free_parts(&t->elems[i]);
    for (i = 0; i < t->copyNameCap; i++) tkI_free(t->copyNames[i]);
    for (i = 0; i < t->declCount; i++) {
        tkI_free((void *)t->decls[i].name); tkI_free((void *)t->decls[i].sample);
        tkI_free((void *)t->decls[i].desc); tkI_free((void *)t->decls[i].fmt);      /* fmt 0.6.0 */
    }
    tkI_free(t->elems); tkI_free(t->copyNames); tkI_free(t->decls);
    tkI_free(t->name); tkI_free(t->defaultFont);
    tkI_free(t);
}

TkResult tk_template_new(const TkTemplateMeta *meta, TkTemplate **out) {
    TkTemplate *t;
    TkTemplateMeta def;
    TkResult r;
    if (!out) return TK_E_INVALID_ARG;
    *out = NULL;
    if (!meta) {
        memset(&def, 0, sizeof def);
        def.paperW = 24130; def.paperH = 27940;          /* 9.5 x 11 英寸连续纸 */
        def.copies = 1; def.grid.cpi = TK_CPI_10; def.grid.lpi = TK_LPI_6;
        meta = &def;
    }
    r = tpl_validate_meta(meta);
    if (r != TK_OK) return r;
    t = (TkTemplate *)tkI_calloc(1, sizeof *t);
    if (!t) return TK_E_NOMEM;
    t->version = TK_FORMAT_VERSION;
    t->nextId = 1;
    t->name = tkI_strdup(meta->name);
    t->defaultFont = tpl_dup_opt(meta->defaultFont);
    t->copyNames = (char **)tkI_calloc((size_t)meta->copies, sizeof(char *));
    if (!t->name || !t->copyNames || (meta->defaultFont && *meta->defaultFont && !t->defaultFont)) {
        tk_template_free(t); return TK_E_NOMEM;
    }
    t->copyNameCap = meta->copies;
    t->paperW = meta->paperW; t->paperH = meta->paperH; t->copies = meta->copies;
    t->grid = meta->grid; t->defaultFontHeight = meta->defaultFontHeight;
    *out = t;
    return TK_OK;
}

TkResult tk_template_get_meta(const TkTemplate *t, TkTemplateMeta *out) {
    if (!out) return TK_E_INVALID_ARG;
    memset(out, 0, sizeof *out);
    if (!t) return TK_E_INVALID_ARG;
    out->name = t->name; out->paperW = t->paperW; out->paperH = t->paperH; out->copies = t->copies;
    out->grid = t->grid; out->defaultFont = t->defaultFont; out->defaultFontHeight = t->defaultFontHeight;
    return TK_OK;
}

TkResult tk_template_set_meta(TkTemplate *t, const TkTemplateMeta *m) {
    char *nn, *nf, **ncn = t ? t->copyNames : NULL;
    TkResult r;
    int32_t i;
    if (!t || !m) return TK_E_INVALID_ARG;
    r = tpl_validate_meta(m);
    if (r != TK_OK) return r;
    nn = tkI_strdup(m->name);
    nf = tpl_dup_opt(m->defaultFont);
    if (!nn || (m->defaultFont && *m->defaultFont && !nf)) { tkI_free(nn); tkI_free(nf); return TK_E_NOMEM; }
    if (m->copies > t->copyNameCap) {                       /* 先做可能失败的分配 */
        ncn = (char **)tkI_realloc(t->copyNames, (size_t)m->copies * sizeof(char *));
        if (!ncn) { tkI_free(nn); tkI_free(nf); return TK_E_NOMEM; }
        for (i = t->copyNameCap; i < m->copies; i++) ncn[i] = NULL;
        t->copyNames = ncn; t->copyNameCap = m->copies;
    } else {                                                /* 缩小：提交点，不会失败 */
        for (i = m->copies; i < t->copyNameCap; i++) { tkI_free(t->copyNames[i]); t->copyNames[i] = NULL; }
    }
    tkI_free(t->name); tkI_free(t->defaultFont);
    t->name = nn; t->defaultFont = nf;
    t->paperW = m->paperW; t->paperH = m->paperH; t->copies = m->copies;
    t->grid = m->grid; t->defaultFontHeight = m->defaultFontHeight;
    return TK_OK;
}

TkResult tk_template_set_copy_name(TkTemplate *t, int32_t i, const char *name) {
    char *d;
    if (!t) return TK_E_INVALID_ARG;
    if (i < 0 || i >= t->copies) return TK_E_RANGE;
    if (!tpl_str_ok(name)) return TK_E_LIMIT;
    d = tpl_dup_opt(name);
    if (name && *name && !d) return TK_E_NOMEM;
    tkI_free(t->copyNames[i]); t->copyNames[i] = d;
    return TK_OK;
}
const char *tk_template_copy_name(const TkTemplate *t, int32_t i) {
    return (t && i >= 0 && i < t->copies) ? t->copyNames[i] : NULL;
}

/* ------------------------------ 元素 ------------------------------ */
int32_t tk_template_elem_count(const TkTemplate *t) { return t ? t->elemCount : 0; }

TkResult tk_template_elem_add(TkTemplate *t, const TkElemDesc *d, int32_t *outId) {
    TkElem e;
    TkResult r;
    void *arr;
    if (outId) *outId = 0;
    if (!t) return TK_E_INVALID_ARG;
    r = tpl_validate_desc(d);
    if (r != TK_OK) return r;
    if (t->elemCount >= TK_LIM_ELEMS) return TK_E_LIMIT;
    memset(&e, 0, sizeof e);
    e.type = d->type;
    tpl_apply_scalars(&e, d);
    if (e.type == TK_ELEM_TEXT || e.type == TK_ELEM_FIELD) {
        e.text = tkI_strdup(d->text);
        if (!e.text) return TK_E_NOMEM;
    }
    if (e.type == TK_ELEM_TEXT || e.type == TK_ELEM_FIELD || e.type == TK_ELEM_TABLE) {
        e.fontFace = tpl_dup_opt(d->fontFace);
        if (d->fontFace && *d->fontFace && !e.fontFace) { tpl_elem_free_parts(&e); return TK_E_NOMEM; }
    }
    if (e.type == TK_ELEM_TABLE) {
        e.rows = d->rows; e.cols = d->cols;
        e.colWidths = (TkUnit *)tkI_calloc((size_t)e.cols, sizeof(TkUnit));
        e.cells = (char **)tkI_calloc((size_t)e.rows * (size_t)e.cols, sizeof(char *));
        if (!e.colWidths || !e.cells) { tpl_elem_free_parts(&e); return TK_E_NOMEM; }
    }
    if (e.type == TK_ELEM_REPORT) {                        /* 每模板至多一个报表（0.6.0） */
        if (!tkI_report_unique_ok(t, -1)) { tpl_elem_free_parts(&e); return TK_E_INVALID_ARG; }
        e.report = (TkReport *)tkI_calloc(1, sizeof(TkReport));
        if (!e.report) { tpl_elem_free_parts(&e); return TK_E_NOMEM; }
    }
    arr = t->elems;
    r = tkI_grow(&arr, &t->elemCap, t->elemCount + 1, sizeof(TkElem));
    if (r != TK_OK) { tpl_elem_free_parts(&e); return r; }
    t->elems = (TkElem *)arr;
    e.id = t->nextId++;
    t->elems[t->elemCount++] = e;
    if (outId) *outId = e.id;
    return TK_OK;
}

TkResult tk_template_elem_update(TkTemplate *t, int32_t id, const TkElemDesc *d) {
    TkElem *old, n;
    int32_t idx;
    TkResult r;
    int dimsChanged = 0;
    if (!t) return TK_E_INVALID_ARG;
    idx = tpl_index_of(t, id);
    if (idx < 0) return TK_E_NOTFOUND;
    old = &t->elems[idx];
    r = tpl_validate_desc(d);
    if (r != TK_OK) return r;
    if (d->type != old->type) return TK_E_INVALID_ARG;

    n = *old;                       /* 浅拷贝，随后仅替换需要替换的部分 */
    tpl_apply_scalars(&n, d);
    n.text = old->text; n.fontFace = old->fontFace;
    n.colWidths = old->colWidths; n.cells = old->cells; n.rows = old->rows; n.cols = old->cols;
    n.imgW = old->imgW; n.imgH = old->imgH; n.bits = old->bits; n.bitsLen = old->bitsLen;
    n.report = old->report;                                /* 报表数据在 update 中保留（0.6.0，同 TABLE 的附属数据） */

    if (n.type == TK_ELEM_TEXT || n.type == TK_ELEM_FIELD) {
        n.text = tkI_strdup(d->text);
        if (!n.text) return TK_E_NOMEM;
    }
    if (n.type == TK_ELEM_TEXT || n.type == TK_ELEM_FIELD || n.type == TK_ELEM_TABLE) {
        n.fontFace = tpl_dup_opt(d->fontFace);
        if (d->fontFace && *d->fontFace && !n.fontFace) {
            if (n.text != old->text) tkI_free(n.text);
            return TK_E_NOMEM;
        }
    }
    if (n.type == TK_ELEM_TABLE && (d->rows != old->rows || d->cols != old->cols)) {
        dimsChanged = 1;
        n.rows = d->rows; n.cols = d->cols;
        n.colWidths = (TkUnit *)tkI_calloc((size_t)n.cols, sizeof(TkUnit));
        n.cells = (char **)tkI_calloc((size_t)n.rows * (size_t)n.cols, sizeof(char *));
        if (!n.colWidths || !n.cells) {
            tkI_free(n.colWidths); tkI_free(n.cells);
            if (n.text != old->text) tkI_free(n.text);
            if (n.fontFace != old->fontFace) tkI_free(n.fontFace);
            return TK_E_NOMEM;
        }
    }
    /* 提交 */
    if (n.text != old->text) tkI_free(old->text);
    if (n.fontFace != old->fontFace) tkI_free(old->fontFace);
    if (dimsChanged) {
        int32_t i;
        for (i = 0; i < old->rows * old->cols; i++) tkI_free(old->cells[i]);
        tkI_free(old->cells); tkI_free(old->colWidths);
    }
    *old = n;
    return TK_OK;
}

TkResult tk_template_elem_remove(TkTemplate *t, int32_t id) {
    int32_t i;
    if (!t) return TK_E_INVALID_ARG;
    i = tpl_index_of(t, id);
    if (i < 0) return TK_E_NOTFOUND;
    tpl_elem_free_parts(&t->elems[i]);
    memmove(&t->elems[i], &t->elems[i + 1], (size_t)(t->elemCount - i - 1) * sizeof(TkElem));
    t->elemCount--;
    return TK_OK;
}

TkResult tk_template_elem_move(TkTemplate *t, int32_t id, int32_t newIndex) {
    int32_t i;
    TkElem tmp;
    if (!t) return TK_E_INVALID_ARG;
    i = tpl_index_of(t, id);
    if (i < 0) return TK_E_NOTFOUND;
    if (newIndex < 0 || newIndex >= t->elemCount) return TK_E_RANGE;
    if (newIndex == i) return TK_OK;
    tmp = t->elems[i];
    if (newIndex > i) memmove(&t->elems[i], &t->elems[i + 1], (size_t)(newIndex - i) * sizeof(TkElem));
    else              memmove(&t->elems[newIndex + 1], &t->elems[newIndex], (size_t)(i - newIndex) * sizeof(TkElem));
    t->elems[newIndex] = tmp;
    return TK_OK;
}

TkResult tk_template_elem_at(const TkTemplate *t, int32_t index, TkElemDesc *out) {
    if (!out) return TK_E_INVALID_ARG;
    memset(out, 0, sizeof *out);
    if (!t) return TK_E_INVALID_ARG;
    if (index < 0 || index >= t->elemCount) return TK_E_RANGE;
    tpl_to_desc(&t->elems[index], out);
    return TK_OK;
}

TkResult tk_template_elem_find(const TkTemplate *t, int32_t id, int32_t *outIndex) {
    int32_t i;
    if (!outIndex) return TK_E_INVALID_ARG;
    *outIndex = -1;
    if (!t) return TK_E_INVALID_ARG;
    i = tpl_index_of(t, id);
    if (i < 0) return TK_E_NOTFOUND;
    *outIndex = i;
    return TK_OK;
}

/* ------------------------------ 表格附属 ------------------------------ */
TkResult tk_template_table_set_colwidth(TkTemplate *t, int32_t id, int32_t col, TkUnit w) {
    TkElem *e; TkResult r = tpl_find_typed(t, id, TK_ELEM_TABLE, &e);
    if (r != TK_OK) return r;
    if (col < 0 || col >= e->cols) return TK_E_RANGE;
    if (w < 0) return TK_E_INVALID_ARG;
    if (w > TK_LIM_UNIT) return TK_E_LIMIT;
    e->colWidths[col] = w;
    return TK_OK;
}
TkResult tk_template_table_get_colwidth(const TkTemplate *t, int32_t id, int32_t col, TkUnit *w) {
    TkElem *e; TkResult r;
    if (!w) return TK_E_INVALID_ARG;
    *w = 0;
    r = tpl_find_typed(t, id, TK_ELEM_TABLE, &e);
    if (r != TK_OK) return r;
    if (col < 0 || col >= e->cols) return TK_E_RANGE;
    *w = e->colWidths[col];
    return TK_OK;
}
TkResult tk_template_table_set_cell(TkTemplate *t, int32_t id, int32_t r_, int32_t c, const char *path) {
    TkElem *e; TkResult r = tpl_find_typed(t, id, TK_ELEM_TABLE, &e);
    char *d;
    if (r != TK_OK) return r;
    if (r_ < 0 || r_ >= e->rows || c < 0 || c >= e->cols) return TK_E_RANGE;
    if (!tpl_str_ok(path)) return TK_E_LIMIT;
    d = tpl_dup_opt(path);
    if (path && *path && !d) return TK_E_NOMEM;
    tkI_free(e->cells[r_ * e->cols + c]);
    e->cells[r_ * e->cols + c] = d;
    return TK_OK;
}
TkResult tk_template_table_get_cell(const TkTemplate *t, int32_t id, int32_t r_, int32_t c, const char **path) {
    TkElem *e; TkResult r;
    if (!path) return TK_E_INVALID_ARG;
    *path = NULL;
    r = tpl_find_typed(t, id, TK_ELEM_TABLE, &e);
    if (r != TK_OK) return r;
    if (r_ < 0 || r_ >= e->rows || c < 0 || c >= e->cols) return TK_E_RANGE;
    *path = e->cells[r_ * e->cols + c];
    return TK_OK;
}

/* ------------------------------ 图片附属 ------------------------------ */
TkResult tk_template_image_set(TkTemplate *t, int32_t id, int32_t w, int32_t h,
                               const uint8_t *bits, int32_t bitsLen) {
    TkElem *e; TkResult r = tpl_find_typed(t, id, TK_ELEM_IMAGE, &e);
    uint8_t *copy;
    if (r != TK_OK) return r;
    if (!bits && w == 0 && h == 0 && bitsLen == 0) {            /* 清除 */
        tkI_free(e->bits); e->bits = NULL; e->imgW = e->imgH = 0; e->bitsLen = 0;
        return TK_OK;
    }
    if (!bits || w <= 0 || h <= 0) return TK_E_INVALID_ARG;
    if (w > 65535 || h > 65535) return TK_E_LIMIT;               /* 先限宽高，TK_STRIDE_1BPP 的 w+31 才不会在 int 域溢出 */
    if ((int64_t)TK_STRIDE_1BPP(w) * h != bitsLen) return TK_E_INVALID_ARG;
    if (bitsLen > TK_LIM_IMAGE_BYTES) return TK_E_LIMIT;
    copy = (uint8_t *)tkI_malloc((size_t)bitsLen);
    if (!copy) return TK_E_NOMEM;
    memcpy(copy, bits, (size_t)bitsLen);
    tkI_free(e->bits);
    e->bits = copy; e->imgW = w; e->imgH = h; e->bitsLen = bitsLen;
    return TK_OK;
}
TkResult tk_template_image_get(const TkTemplate *t, int32_t id, int32_t *w, int32_t *h,
                               const uint8_t **bits, int32_t *bitsLen) {
    TkElem *e; TkResult r;
    if (w) *w = 0;
    if (h) *h = 0;
    if (bits) *bits = NULL;
    if (bitsLen) *bitsLen = 0;
    r = tpl_find_typed(t, id, TK_ELEM_IMAGE, &e);
    if (r != TK_OK) return r;
    if (w) *w = e->imgW;
    if (h) *h = e->imgH;
    if (bits) *bits = e->bits;
    if (bitsLen) *bitsLen = e->bitsLen;
    return TK_OK;
}

/* ------------------------------ 字段字典 ------------------------------ */
TkResult tk_template_decl_add(TkTemplate *t, const TkFieldDecl *d) {
    char *n, *s, *de, *fm;
    int32_t i;
    if (!t || !d || !d->name || !*d->name) return TK_E_INVALID_ARG;
    if (!tpl_str_ok(d->name) || !tpl_str_ok(d->sample) || !tpl_str_ok(d->desc) || !tpl_str_ok(d->fmt)) return TK_E_LIMIT;
    s = tkI_strdup(d->sample); de = tkI_strdup(d->desc); fm = tpl_dup_opt(d->fmt);
    if (!s || !de || (d->fmt && *d->fmt && !fm)) {
        tkI_free(s); tkI_free(de); tkI_free(fm); return TK_E_NOMEM;
    }
    for (i = 0; i < t->declCount; i++) {
        if (strcmp(t->decls[i].name, d->name) == 0) {            /* 同名则覆盖 */
            tkI_free((void *)t->decls[i].sample); tkI_free((void *)t->decls[i].desc);
            tkI_free((void *)t->decls[i].fmt);
            t->decls[i].sample = s; t->decls[i].desc = de; t->decls[i].fmt = fm;
            return TK_OK;
        }
    }
    n = tkI_strdup(d->name);
    if (!n) { tkI_free(s); tkI_free(de); tkI_free(fm); return TK_E_NOMEM; }
    if (t->declCount >= TK_LIM_ELEMS) { tkI_free(n); tkI_free(s); tkI_free(de); tkI_free(fm); return TK_E_LIMIT; }
    {
        void *arr = t->decls;
        TkResult r = tkI_grow(&arr, &t->declCap, t->declCount + 1, sizeof(TkFieldDecl));
        if (r != TK_OK) { tkI_free(n); tkI_free(s); tkI_free(de); tkI_free(fm); return r; }
        t->decls = (TkFieldDecl *)arr;
    }
    t->decls[t->declCount].name = n; t->decls[t->declCount].sample = s;
    t->decls[t->declCount].desc = de; t->decls[t->declCount].fmt = fm;
    t->declCount++;
    return TK_OK;
}
int32_t tk_template_decl_count(const TkTemplate *t) { return t ? t->declCount : 0; }
TkResult tk_template_decl_at(const TkTemplate *t, int32_t i, TkFieldDecl *out) {
    if (!out) return TK_E_INVALID_ARG;
    memset(out, 0, sizeof *out);
    if (!t) return TK_E_INVALID_ARG;
    if (i < 0 || i >= t->declCount) return TK_E_RANGE;
    *out = t->decls[i];
    return TK_OK;
}
