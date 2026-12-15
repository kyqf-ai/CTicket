/*
** FILE   tk_editor.c                                        LAYER L4 (纯 C，无 Win32)
** ROLE   可视化编辑器核心：选择/拖动/手柄/框选/创建、撤销重做、剪贴板、对齐、微调、设计/预览。
** OWNS   tked_*
** DEPENDS 只用公开 API（tk_template_* / tk_layout / tk_hit_test / tk_grid_*）+ tk_util
** MUST NOT 知道窗口/像素/字体；访问 TkTemplate 内部结构；使用全局状态；做任何绘制
**
** RULES
**  ED1 所有可撤销修改 = 整模板快照（ed_clone_tpl，公开 API 深拷贝），上限 TKED_MAX_UNDO，最旧淘汰。
**      快照恢复按元素顺序进行 -> 元素 id 重新变密（头文件 E2 已声明）。
**  ED2 选择按元素下标保存（跨撤销稳定）；对外暴露 id（属性面板用完即弃）。
**  ED3 拖动从"拖动起点的标量快照"计算目标（不做增量累加，避免吸附误差累积）；
**      吸附用 ed_col/row_nearest（对称四舍五入到最近格），与 tk_grid_x/y 的逐格取整一致。
**  ED4 方向键/跨度± 使用合并标签（"nudge"/"span"）：连续同类操作只占一个撤销步。
**  ED5 撤销快照在按下时克隆、抬起且确有变更时入栈；无变更则丢弃，不产生空撤销步；
**      Esc 取消拖动 = 把起点标量写回（元素 id 不变）。
**  ED6 预览模式只允许选择/悬停/F6/Esc/Tab，其余编辑事件被忽略（头文件 E4）。
** STATUS 已实现
*/
#include "tk_internal.h"
#include <stdio.h>
#include <stdarg.h>

#define ED_STATUS_CAP 256

/* 拖动状态 */
enum { ED_DRAG_NONE = 0, ED_DRAG_MOVE, ED_DRAG_HANDLE, ED_DRAG_MARQUEE, ED_DRAG_CREATE };

/* 拖动起点的元素标量快照。d.text/d.fontFace 为按下时刻的借用指针，可能已被 update 换掉，
** 因此恢复时只用标量，字符串一律重读当前值（见 ed_cancel_drag）。 */
typedef struct EdSnapElem { int32_t idx; TkElemDesc d; } EdSnapElem;

struct TkEd {
    TkTemplate          *tpl;              /* 工作文档（拥有） */
    const TkFieldSet    *fields;           /* 样例数据（借用） */
    TkEdTool             tool;
    int                  preview, showGrid;
    int32_t             *sel;  int32_t selCount, selCap;   /* 元素下标，升序去重 */
    int32_t              hoverIdx;         /* -1 = 无 */
    int                  drag;             /* ED_DRAG_* */
    int32_t              dragHandle;
    TkUnit               dragX, dragY;
    TkRect               band;             /* 橡皮筋（框选/创建） */
    EdSnapElem          *snap;  int32_t snapCount;
    int                  dragChanged;
    TkTemplate          *undo[TKED_MAX_UNDO];  int32_t undoN;
    TkTemplate          *redo[TKED_MAX_UNDO];  int32_t redoN;
    TkTemplate          *opSnap;           /* 进行中操作的起点快照 */
    const char          *opTag, *lastTag;  /* 合并标签（静态字符串字面量） */
    int                  groupOpen;
    int                  inDirect;         /* tked_begin..commit 期间拒绝事件编辑 */
    TkTemplate          *clip;             /* 剪贴板（迷你模板） */
    char                 status[ED_STATUS_CAP];
    char                 nameBuf[64];
    uint32_t             request;
    uint64_t             seq, savedSeq;
    TkUnit               pickTol, handleTol;
};

/* ------------------------------ 小工具 ------------------------------ */

static void ed_status(TkEd *e, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(e->status, ED_STATUS_CAP, fmt, ap);
    va_end(ap);
}

static int32_t ed_round_div(int64_t a, int64_t b) {
    int64_t half = b / 2;
    if (a >= 0) return (int32_t)((a + half) / b);
    return (int32_t)-((-a + half) / b);
}
static int32_t ed_col_nearest(const TkGridSpec *g, TkUnit x) {
    return ed_round_div(((int64_t)x - g->originX) * (int64_t)g->cpi, 2540);
}
static int32_t ed_row_nearest(const TkGridSpec *g, TkUnit y) {
    return ed_round_div(((int64_t)y - g->originY) * (int64_t)g->lpi, 2540);
}
static TkGridSpec ed_grid(const TkEd *e) {
    TkTemplateMeta m;
    memset(&m, 0, sizeof m);
    tk_template_get_meta(e->tpl, &m);
    return m.grid;
}

static int32_t ed_idx_of_id(const TkEd *e, int32_t id) {
    int32_t i;
    if (id <= 0) return -1;
    if (tk_template_elem_find(e->tpl, id, &i) != TK_OK) return -1;
    return i;
}
static int32_t ed_id_of_idx(const TkEd *e, int32_t idx) {
    TkElemDesc d;
    if (idx < 0 || idx >= tk_template_elem_count(e->tpl)) return 0;
    if (tk_template_elem_at(e->tpl, idx, &d) != TK_OK) return 0;
    return d.id;
}
static const char *ed_elem_name(TkEd *e, int32_t idx) {
    TkElemDesc d;
    if (tk_template_elem_at(e->tpl, idx, &d) != TK_OK) return "?";
    if (d.type == TK_ELEM_LINE) return "线条";
    if (d.type == TK_ELEM_TABLE) return "表格";
    if (d.type == TK_ELEM_IMAGE) return "图片";
    if (d.type == TK_ELEM_FIELD) return "字段";
    snprintf(e->nameBuf, sizeof e->nameBuf, "文字「%.24s」", d.text ? d.text : "");
    return e->nameBuf;
}

/* ------------------------------ 选择 ------------------------------ */

static int ed_sel_has(const TkEd *e, int32_t idx) {
    int32_t i;
    for (i = 0; i < e->selCount; i++) if (e->sel[i] == idx) return 1;
    return 0;
}
static TkResult ed_sel_push(TkEd *e, int32_t idx) {
    void *arr = e->sel;
    if (tkI_grow(&arr, &e->selCap, e->selCount + 1, sizeof(int32_t)) != TK_OK) return TK_E_NOMEM;
    e->sel = (int32_t *)arr;
    e->sel[e->selCount++] = idx;
    return TK_OK;
}
static void ed_sel_clear(TkEd *e) { e->selCount = 0; }
static void ed_sel_set(TkEd *e, int32_t idx) { ed_sel_clear(e); (void)ed_sel_push(e, idx); }
static void ed_sel_toggle(TkEd *e, int32_t idx) {
    int32_t i, j;
    for (i = 0; i < e->selCount; i++)
        if (e->sel[i] == idx) {
            for (j = i; j < e->selCount - 1; j++) e->sel[j] = e->sel[j + 1];
            e->selCount--;
            return;
        }
    (void)ed_sel_push(e, idx);
}
static void ed_sel_all(TkEd *e) {
    int32_t i, n = tk_template_elem_count(e->tpl);
    ed_sel_clear(e);
    for (i = 0; i < n; i++) (void)ed_sel_push(e, i);
}
/* 撤销/重做后：下标夹进有效范围并去重 */
static void ed_sel_normalize(TkEd *e) {
    int32_t n = tk_template_elem_count(e->tpl), i, j, k;
    if (n == 0) { ed_sel_clear(e); return; }
    for (i = 0; i < e->selCount; i++) {
        if (e->sel[i] >= n) e->sel[i] = n - 1;
        if (e->sel[i] < 0) e->sel[i] = 0;
    }
    for (i = 0; i < e->selCount; i++)
        for (j = i + 1; j < e->selCount; j++)
            if (e->sel[j] == e->sel[i]) {
                for (k = j; k < e->selCount - 1; k++) e->sel[k] = e->sel[k + 1];
                e->selCount--;
                j--;
            }
}

/* ------------------------------ 深拷贝（只用公开 API） ------------------------------ */

/* 把 src[srcIdx] 元素（含表格列宽/单元格绑定、位图）加到 dst；dcol/drow 平移文字，dx/dy 平移图形。 */
/* 平移图形元素。报表的 right/bottom=0 是“取纸张边”的标记，平移时保持 0 */
static void ed_shift_rect(TkElemDesc *d, TkUnit dx, TkUnit dy) {
    int rep = d->type == TK_ELEM_REPORT;
    d->rect.left += dx; d->rect.top += dy;
    if (!rep || d->rect.right)  d->rect.right += dx;
    if (!rep || d->rect.bottom) d->rect.bottom += dy;
}

static TkResult ed_add_full(TkTemplate *dst, const TkTemplate *src, int32_t srcIdx,
                            int32_t dcol, int32_t drow, TkUnit dx, TkUnit dy, int32_t *outId) {
    TkElemDesc d;
    TkResult r = tk_template_elem_at(src, srcIdx, &d);
    int32_t id = 0, i;
    if (r != TK_OK) return r;
    if (d.type == TK_ELEM_TEXT || d.type == TK_ELEM_FIELD) {
        d.col += dcol; d.row += drow;
        if (d.col < 0) d.col = 0;
        if (d.row < 0) d.row = 0;
    } else {
        ed_shift_rect(&d, dx, dy);
    }
    if ((r = tk_template_elem_add(dst, &d, &id)) != TK_OK) return r;
    if (d.type == TK_ELEM_TABLE) {
        for (i = 0; i < d.cols; i++) {
            TkUnit w = 0;
            if (tk_template_table_get_colwidth(src, d.id, i, &w) == TK_OK && w > 0)
                if (tk_template_table_set_colwidth(dst, id, i, w) != TK_OK) { r = TK_E_NOMEM; goto fail; }
        }
        for (i = 0; i < d.rows * d.cols; i++) {
            const char *cell = NULL;
            if (tk_template_table_get_cell(src, d.id, i / d.cols, i % d.cols, &cell) == TK_OK && cell && *cell)
                if (tk_template_table_set_cell(dst, id, i / d.cols, i % d.cols, cell) != TK_OK) { r = TK_E_NOMEM; goto fail; }
        }
    } else if (d.type == TK_ELEM_REPORT) {                   /* 0.6.0：报表整体深拷贝 */
        if (tk_report_copy(dst, id, src, d.id) != TK_OK) { r = TK_E_NOMEM; goto fail; }
    } else if (d.type == TK_ELEM_IMAGE) {
        int32_t w = 0, h = 0, n = 0; const uint8_t *bits = NULL;
        if (tk_template_image_get(src, d.id, &w, &h, &bits, &n) == TK_OK && n > 0) {
            r = tk_template_image_set(dst, id, w, h, bits, n);
            if (r != TK_OK) goto fail;
        }
    }
    if (outId) *outId = id;
    return TK_OK;
fail:
    tk_template_elem_remove(dst, id);
    return r;
}

static TkResult ed_clone_tpl(const TkTemplate *src, TkTemplate **out) {
    TkTemplateMeta m;
    TkTemplate *t = NULL;
    int32_t i, n;
    TkResult r;
    *out = NULL;
    memset(&m, 0, sizeof m);
    if ((r = tk_template_get_meta(src, &m)) != TK_OK) return r;
    if ((r = tk_template_new(&m, &t)) != TK_OK) return r;
    for (i = 0; i < m.copies; i++) {
        const char *nm = tk_template_copy_name(src, i);
        if (nm && tk_template_set_copy_name(t, i, nm) != TK_OK) { r = TK_E_NOMEM; goto fail; }
    }
    n = tk_template_decl_count(src);
    for (i = 0; i < n; i++) {
        TkFieldDecl d;
        if (tk_template_decl_at(src, i, &d) == TK_OK && tk_template_decl_add(t, &d) != TK_OK) { r = TK_E_NOMEM; goto fail; }
    }
    n = tk_template_elem_count(src);
    for (i = 0; i < n; i++)
        if ((r = ed_add_full(t, src, i, 0, 0, 0, 0, NULL)) != TK_OK) goto fail;
    *out = t;
    return TK_OK;
fail:
    tk_template_free(t);
    return r;
}

/* ------------------------------ 撤销 ------------------------------ */

static void ed_redo_clear(TkEd *e) {
    int32_t i;
    for (i = 0; i < e->redoN; i++) tk_template_free(e->redo[i]);
    e->redoN = 0;
}
static void ed_undo_push(TkEd *e, TkTemplate *snap) {
    if (e->undoN == TKED_MAX_UNDO) {
        tk_template_free(e->undo[0]);
        memmove(&e->undo[0], &e->undo[1], (size_t)(TKED_MAX_UNDO - 1) * sizeof(TkTemplate *));
        e->undoN--;
    }
    e->undo[e->undoN++] = snap;
}
static void ed_redo_push(TkEd *e, TkTemplate *snap) {
    if (e->redoN == TKED_MAX_UNDO) {
        tk_template_free(e->redo[0]);
        memmove(&e->redo[0], &e->redo[1], (size_t)(TKED_MAX_UNDO - 1) * sizeof(TkTemplate *));
        e->redoN--;
    }
    e->redo[e->redoN++] = snap;
}

static void ed_cancel_drag(TkEd *e);
static TkResult ed_begin_op(TkEd *e, const char *tag) {
    TkTemplate *snap = NULL;
    if (tag && e->groupOpen && e->lastTag && strcmp(e->lastTag, tag) == 0) {
        e->opSnap = NULL;                         /* 并入当前合并组（栈顶已是组前状态） */
        e->opTag = tag;
        return TK_OK;
    }
    if (ed_clone_tpl(e->tpl, &snap) != TK_OK) return TK_E_NOMEM;
    e->opSnap = snap;
    e->opTag = tag;
    return TK_OK;
}
static void ed_commit_op(TkEd *e) {
    if (e->opSnap) {
        ed_undo_push(e, e->opSnap);
        e->opSnap = NULL;
        e->lastTag = e->opTag;
        e->groupOpen = e->opTag != NULL;
    }
    ed_redo_clear(e);
    e->seq++;
}
static void ed_abort_op(TkEd *e) {
    tk_template_free(e->opSnap);
    e->opSnap = NULL;
}

/* ------------------------------ 手柄 ------------------------------ */

/* 手柄顺序（UI 绘制与内核拾取共用）：
**   TEXT/FIELD: [0]=右缘中点(kind2)
**   LINE:       [0]=起点 [1]=终点(kind1)
**   TABLE/IMAGE:[0]=左上 [1]=右上 [2]=右下 [3]=左下(kind0) */
static int ed_handles_of(const TkEd *e, int32_t idx, TkEdHandle out[4]) {
    TkElemDesc d;
    TkRect b;
    int n = 0;
    if (tk_template_elem_at(e->tpl, idx, &d) != TK_OK) return 0;
    if (tk_elem_bounds(e->tpl, d.id, &b) != TK_OK) return 0;
    if (d.type == TK_ELEM_TEXT || d.type == TK_ELEM_FIELD) {
        out[0].x = b.right; out[0].y = (b.top + b.bottom) / 2; out[0].kind = 2; n = 1;
    } else if (d.type == TK_ELEM_LINE) {
        out[0].x = d.rect.left;  out[0].y = d.rect.top;    out[0].kind = 1;
        out[1].x = d.rect.right; out[1].y = d.rect.bottom; out[1].kind = 1; n = 2;
    } else {
        out[0].x = b.left;  out[0].y = b.top;    out[0].kind = 0;
        out[1].x = b.right; out[1].y = b.top;    out[1].kind = 0;
        out[2].x = b.right; out[2].y = b.bottom; out[2].kind = 0;
        out[3].x = b.left;  out[3].y = b.bottom; out[3].kind = 0; n = 4;
    }
    return n;
}

/* ------------------------------ 拖动应用 ------------------------------ */

static void ed_snap_sel(TkEd *e) {
    int32_t i;
    tkI_free(e->snap);
    e->snap = NULL; e->snapCount = 0;
    if (e->selCount == 0) return;
    e->snap = (EdSnapElem *)tkI_calloc((size_t)e->selCount, sizeof(EdSnapElem));
    if (!e->snap) return;
    for (i = 0; i < e->selCount; i++) {
        TkElemDesc d;
        if (tk_template_elem_at(e->tpl, e->sel[i], &d) != TK_OK) continue;
        e->snap[e->snapCount].idx = e->sel[i];
        e->snap[e->snapCount].d = d;
        e->snapCount++;
    }
}

/* 从起点快照应用整体移动；返回是否有实际变更 */
static int ed_apply_move(TkEd *e, TkUnit x, TkUnit y, uint32_t mods) {
    TkGridSpec g = ed_grid(e);
    int alt = (mods & TKED_MOD_ALT) != 0;
    int32_t dcol, drow, i;
    TkUnit sdx, sdy, fdx, fdy;
    int changed = 0;
    if (e->snapCount == 0) return 0;
    fdx = x - e->dragX; fdy = y - e->dragY;
    dcol = ed_col_nearest(&g, x) - ed_col_nearest(&g, e->dragX);
    drow = ed_row_nearest(&g, y) - ed_row_nearest(&g, e->dragY);
    sdx = tk_grid_x(&g, ed_col_nearest(&g, e->dragX) + dcol) - tk_grid_x(&g, ed_col_nearest(&g, e->dragX));
    sdy = tk_grid_y(&g, ed_row_nearest(&g, e->dragY) + drow) - tk_grid_y(&g, ed_row_nearest(&g, e->dragY));
    for (i = 0; i < e->snapCount; i++) {
        EdSnapElem *s = &e->snap[i];
        TkElemDesc d;
        if (tk_template_elem_at(e->tpl, s->idx, &d) != TK_OK) continue;
        if (d.type == TK_ELEM_TEXT || d.type == TK_ELEM_FIELD) {
            int32_t nc = s->d.col + dcol, nr = s->d.row + drow;   /* 文字最小分辨率是格子，Alt 无更细档 */
            if (nc < 0) nc = 0;
            if (nr < 0) nr = 0;
            if (nc != d.col || nr != d.row) {
                d.col = nc; d.row = nr;
                if (tk_template_elem_update(e->tpl, d.id, &d) == TK_OK) changed = 1;
            }
        } else {
            TkUnit ox = alt ? fdx : sdx, oy = alt ? fdy : sdy;
            if (ox || oy) {
                d.rect = s->d.rect;
                ed_shift_rect(&d, ox, oy);
                if (tk_template_elem_update(e->tpl, d.id, &d) == TK_OK) changed = 1;
            }
        }
    }
    return changed;
}

/* 手柄拖动（单选）：kind 2=跨度 1=线端点 0=角 */
static int ed_apply_handle(TkEd *e, TkUnit x, TkUnit y, uint32_t mods) {
    TkGridSpec g = ed_grid(e);
    EdSnapElem *s;
    TkElemDesc d;
    int alt = (mods & TKED_MOD_ALT) != 0;
    if (e->snapCount != 1) return 0;
    s = &e->snap[0];
    if (tk_template_elem_at(e->tpl, s->idx, &d) != TK_OK) return 0;
    if (d.type == TK_ELEM_TEXT || d.type == TK_ELEM_FIELD) {           /* 跨度 */
        int32_t dcol = ed_col_nearest(&g, x) - ed_col_nearest(&g, e->dragX);
        int32_t ns = s->d.span + dcol;
        if (ns < 1) ns = 1;
        if (ns != d.span) {
            d.span = ns;
            if (tk_template_elem_update(e->tpl, d.id, &d) == TK_OK) return 1;
        }
    } else if (d.type == TK_ELEM_LINE) {                               /* 端点，轴锁定 */
        TkRect r = s->d.rect;
        if (s->d.vertical) {
            TkUnit ny = alt ? y : tk_grid_y(&g, ed_row_nearest(&g, y));
            if (e->dragHandle == 0) r.top = ny; else r.bottom = ny;
        } else {
            TkUnit nx = alt ? x : tk_grid_x(&g, ed_col_nearest(&g, x));
            if (e->dragHandle == 0) r.left = nx; else r.right = nx;
        }
        if (r.left > r.right) { TkUnit t = r.left; r.left = r.right; r.right = t; }
        if (r.top > r.bottom)  { TkUnit t = r.top;  r.top = r.bottom; r.bottom = t; }
        if (r.left != d.rect.left || r.top != d.rect.top || r.right != d.rect.right || r.bottom != d.rect.bottom) {
            d.rect = r;
            if (tk_template_elem_update(e->tpl, d.id, &d) == TK_OK) return 1;
        }
    } else {                                                            /* 角：对角固定 */
        TkRect a = s->d.rect, r;
        if (s->d.type == TK_ELEM_REPORT) {                  /* 0 边先换成实际纸张边再缩放 */
            if (a.right <= a.left || a.bottom <= a.top) {
                TkTemplateMeta m;
                if (tk_template_get_meta(e->tpl, &m) != TK_OK) return 0;
                if (a.right <= a.left) a.right = m.paperW;
                if (a.bottom <= a.top) a.bottom = m.paperH;
            }
        }
        TkUnit nx = alt ? x : tk_grid_x(&g, ed_col_nearest(&g, x));
        TkUnit ny = alt ? y : tk_grid_y(&g, ed_row_nearest(&g, y));
        TkUnit ax = (e->dragHandle == 1 || e->dragHandle == 2) ? a.left : a.right;
        TkUnit ay = (e->dragHandle >= 2) ? a.top : a.bottom;
        r.left = ax < nx ? ax : nx;  r.right = ax < nx ? nx : ax;
        r.top = ay < ny ? ay : ny;   r.bottom = ay < ny ? ny : ay;
        if (r.right - r.left < 1) r.right = r.left + 1;
        if (r.bottom - r.top < 1) r.bottom = r.top + 1;
        if (r.left != d.rect.left || r.top != d.rect.top || r.right != d.rect.right || r.bottom != d.rect.bottom) {
            d.rect = r;
            if (tk_template_elem_update(e->tpl, d.id, &d) == TK_OK) return 1;
        }
    }
    return 0;
}

static void ed_band_set(TkEd *e, TkUnit x0, TkUnit y0, TkUnit x1, TkUnit y1) {
    e->band.left = x0 < x1 ? x0 : x1;  e->band.right = x0 < x1 ? x1 : x0;
    e->band.top = y0 < y1 ? y0 : y1;   e->band.bottom = y0 < y1 ? y1 : y0;
}

static void ed_marquee_select(TkEd *e, int keep) {
    int32_t i, n = tk_template_elem_count(e->tpl);
    if (!keep) ed_sel_clear(e);
    for (i = 0; i < n; i++) {
        TkElemDesc d;
        TkRect b;
        if (tk_template_elem_at(e->tpl, i, &d) != TK_OK) continue;
        if (tk_elem_bounds(e->tpl, d.id, &b) != TK_OK) continue;
        if (b.left < e->band.right && b.right > e->band.left && b.top < e->band.bottom && b.bottom > e->band.top)
            if (!ed_sel_has(e, i)) (void)ed_sel_push(e, i);
    }
}

/* 创建元素（按下/抬起两点，吸附到网格）。返回新元素下标，-1 = 未创建 */
static int32_t ed_create(TkEd *e, TkUnit sx, TkUnit sy, TkUnit ex, TkUnit ey) {
    TkGridSpec g = ed_grid(e);
    TkElemDesc d;
    TkResult r;
    int32_t id = 0, c0, r0;
    int click = (ex > sx ? ex - sx : sx - ex) + (ey > sy ? ey - sy : sy - ey) < tk_grid_cell_w(&g) / 2;
    memset(&d, 0, sizeof d);
    c0 = ed_col_nearest(&g, sx); r0 = ed_row_nearest(&g, sy);
    if (c0 < 0) c0 = 0;
    if (r0 < 0) r0 = 0;
    if (e->tool == TKED_TOOL_TEXT || e->tool == TKED_TOOL_FIELD) {
        int32_t c1 = ed_col_nearest(&g, ex), span;
        if (c1 < c0) c1 = c0;
        span = (!click && c1 > c0) ? c1 - c0 : 4;
        d.type = e->tool == TKED_TOOL_TEXT ? TK_ELEM_TEXT : TK_ELEM_FIELD;
        d.text = e->tool == TKED_TOOL_TEXT ? "文字" : "field";
        d.row = r0; d.col = c0; d.span = span;
    } else if (e->tool == TKED_TOOL_LINE) {
        TkUnit x0 = tk_grid_x(&g, c0), y0 = tk_grid_y(&g, r0);
        TkUnit x1 = tk_grid_x(&g, ed_col_nearest(&g, ex));
        TkUnit y1 = tk_grid_y(&g, ed_row_nearest(&g, ey));
        int horiz = (x1 > x0 ? x1 - x0 : x0 - x1) >= (y1 > y0 ? y1 - y0 : y0 - y1);
        d.type = TK_ELEM_LINE; d.penWidth = 28;
        if (horiz) {
            if (x1 == x0) { ed_status(e, "线条长度为 0，未创建"); return -1; }
            d.rect.left = x0 < x1 ? x0 : x1; d.rect.right = x0 < x1 ? x1 : x0;
            d.rect.top = d.rect.bottom = y0; d.vertical = 0;
        } else {
            if (y1 == y0) { ed_status(e, "线条长度为 0，未创建"); return -1; }
            d.rect.top = y0 < y1 ? y0 : y1; d.rect.bottom = y0 < y1 ? y1 : y0;
            d.rect.left = d.rect.right = x0; d.vertical = 1;
        }
    } else {                                                            /* TABLE */
        TkUnit x0 = tk_grid_x(&g, c0), y0 = tk_grid_y(&g, r0);
        TkUnit xe = click ? tk_grid_x(&g, c0 + 10) : tk_grid_x(&g, ed_col_nearest(&g, ex));
        TkUnit ye = click ? tk_grid_y(&g, r0 + 2)  : tk_grid_y(&g, ed_row_nearest(&g, ey));
        TkUnit h = ye > y0 ? ye - y0 : y0 - ye;
        int32_t rows = (int32_t)(((int64_t)h + tk_grid_cell_h(&g) / 2) / tk_grid_cell_h(&g));
        if (rows < 1) rows = 1;
        if (rows > TK_LIM_TABLE_ROWS) rows = TK_LIM_TABLE_ROWS;
        d.type = TK_ELEM_TABLE;
        d.rect.left = x0 < xe ? x0 : xe;  d.rect.right = x0 < xe ? xe : x0;
        d.rect.top = y0 < ye ? y0 : ye;
        d.rect.bottom = d.rect.top + (TkUnit)((int64_t)rows * tk_grid_cell_h(&g));
        d.rows = rows; d.cols = 2; d.rowHeight = tk_grid_cell_h(&g); d.gridPen = 28;
    }
    r = tk_template_elem_add(e->tpl, &d, &id);
    if (r != TK_OK) { ed_status(e, "创建失败：%s", tk_strerror(r)); return -1; }
    return ed_idx_of_id(e, id);
}

static void ed_snap_free(TkEd *e) {
    tkI_free(e->snap);
    e->snap = NULL; e->snapCount = 0;
}

/* 取消拖动：把起点标量写回（字符串用当前值，元素 id 不变） */
static void ed_cancel_drag(TkEd *e) {
    int32_t i;
    if (e->drag == ED_DRAG_MOVE || e->drag == ED_DRAG_HANDLE) {
        for (i = 0; i < e->snapCount; i++) {
            TkElemDesc d, s;
            if (tk_template_elem_at(e->tpl, e->snap[i].idx, &d) != TK_OK) continue;
            s = e->snap[i].d;
            s.id = d.id; s.text = d.text; s.fontFace = d.fontFace;     /* 字符串重读当前值 */
            (void)tk_template_elem_update(e->tpl, d.id, &s);
        }
    }
    ed_abort_op(e);
    e->drag = ED_DRAG_NONE;
    e->dragChanged = 0;
    ed_snap_free(e);
    ed_status(e, "已取消拖动");
}

/* ------------------------------ 微调 / 对齐 ------------------------------ */

static uint32_t ed_nudge(TkEd *e, int32_t dcol, int32_t drow) {
    TkGridSpec g = ed_grid(e);
    int32_t i;
    int any = 0;
    if (!e->selCount) { ed_status(e, "没有选中元素"); return TKED_REDRAW_STATUS; }
    if (ed_begin_op(e, "nudge") != TK_OK) { ed_status(e, "内存不足"); return TKED_REDRAW_STATUS; }
    for (i = 0; i < e->selCount; i++) {
        TkElemDesc d;
        if (tk_template_elem_at(e->tpl, e->sel[i], &d) != TK_OK) continue;
        if (d.type == TK_ELEM_TEXT || d.type == TK_ELEM_FIELD) {
            int32_t nc = d.col + dcol, nr = d.row + drow;
            if (nc < 0) nc = 0;
            if (nr < 0) nr = 0;
            if (nc != d.col || nr != d.row) {
                d.col = nc; d.row = nr;
                if (tk_template_elem_update(e->tpl, d.id, &d) == TK_OK) any = 1;
            }
        } else {
            int32_t c0 = ed_col_nearest(&g, d.rect.left), r0 = ed_row_nearest(&g, d.rect.top);
            TkUnit dx = tk_grid_x(&g, c0 + dcol) - tk_grid_x(&g, c0);
            TkUnit dy = tk_grid_y(&g, r0 + drow) - tk_grid_y(&g, r0);
            if (dx || dy) {
                ed_shift_rect(&d, dx, dy);
                if (tk_template_elem_update(e->tpl, d.id, &d) == TK_OK) any = 1;
            }
        }
    }
    if (any) {
        ed_commit_op(e);
        ed_status(e, "移动 (%d,%d) 格", (int)dcol, (int)drow);
        return TKED_REDRAW_ALL;
    }
    ed_abort_op(e);
    ed_status(e, "已在版面边缘");
    return TKED_REDRAW_STATUS;
}

/* 对齐：全文字/字段时在格空间精确对齐；混合时在毫米空间对齐（文字吸附到最近格） */
static uint32_t ed_align(TkEd *e, TkEdAlignOp op) {
    int32_t i, n = e->selCount;
    int allText = 1, any = 0;
    TkGridSpec g;
    if (n < 2) { ed_status(e, "对齐需要至少 2 个元素"); return TKED_REDRAW_STATUS; }
    for (i = 0; i < n; i++) {
        TkElemDesc d;
        if (tk_template_elem_at(e->tpl, e->sel[i], &d) != TK_OK) continue;
        if (d.type != TK_ELEM_TEXT && d.type != TK_ELEM_FIELD) { allText = 0; break; }
    }
    if (ed_begin_op(e, NULL) != TK_OK) { ed_status(e, "内存不足"); return TKED_REDRAW_STATUS; }
    g = ed_grid(e);
    if (allText) {
        int32_t minC = 0x7fffffff, maxR = -0x7fffffff, minR = 0x7fffffff, maxB = -0x7fffffff;
        for (i = 0; i < n; i++) {
            TkElemDesc d;
            tk_template_elem_at(e->tpl, e->sel[i], &d);
            if (d.col < minC) minC = d.col;
            if (d.col + d.span > maxR) maxR = d.col + d.span;
            if (d.row < minR) minR = d.row;
            if (d.row + 1 > maxB) maxB = d.row + 1;
        }
        for (i = 0; i < n; i++) {
            TkElemDesc d;
            if (tk_template_elem_at(e->tpl, e->sel[i], &d) != TK_OK) continue;
            if (op == TKED_ALIGN_LEFT)       d.col = minC;
            else if (op == TKED_ALIGN_RIGHT) d.col = maxR - d.span;
            else if (op == TKED_ALIGN_CENTER_H) d.col = (minC + maxR) / 2 - d.span / 2;
            else if (op == TKED_ALIGN_TOP)       d.row = minR;
            else if (op == TKED_ALIGN_BOTTOM)    d.row = maxB - 1;
            else                                d.row = (minR + maxB - 1) / 2;
            if (d.col < 0) d.col = 0;
            if (d.row < 0) d.row = 0;
            if (tk_template_elem_update(e->tpl, d.id, &d) == TK_OK) any = 1;
        }
    } else {
        TkRect u; int32_t minL = 0x7fffffff, maxRt = -0x7fffffff, minT = 0x7fffffff, maxBm = -0x7fffffff;
        memset(&u, 0, sizeof u);
        for (i = 0; i < n; i++) {
            TkElemDesc d; TkRect b;
            if (tk_template_elem_at(e->tpl, e->sel[i], &d) != TK_OK) continue;
            if (tk_elem_bounds(e->tpl, d.id, &b) != TK_OK) continue;
            if (b.left < minL) minL = b.left;
            if (b.right > maxRt) maxRt = b.right;
            if (b.top < minT) minT = b.top;
            if (b.bottom > maxBm) maxBm = b.bottom;
        }
        u.left = minL; u.right = maxRt; u.top = minT; u.bottom = maxBm;
        for (i = 0; i < n; i++) {
            TkElemDesc d; TkRect b;
            if (tk_template_elem_at(e->tpl, e->sel[i], &d) != TK_OK) continue;
            if (tk_elem_bounds(e->tpl, d.id, &b) != TK_OK) continue;
            if (d.type == TK_ELEM_TEXT || d.type == TK_ELEM_FIELD) {
                int32_t nc = d.col, nr = d.row;
                if (op == TKED_ALIGN_LEFT)       nc = ed_col_nearest(&g, u.left);
                else if (op == TKED_ALIGN_RIGHT) nc = ed_col_nearest(&g, u.right) - d.span;
                else if (op == TKED_ALIGN_CENTER_H) nc = ed_col_nearest(&g, (u.left + u.right) / 2) - d.span / 2;
                else if (op == TKED_ALIGN_TOP)    nr = ed_row_nearest(&g, u.top);
                else if (op == TKED_ALIGN_BOTTOM) nr = ed_row_nearest(&g, u.bottom) - 1;
                else                              nr = ed_row_nearest(&g, (u.top + u.bottom) / 2);
                if (nc < 0) nc = 0;
                if (nr < 0) nr = 0;
                if (nc != d.col || nr != d.row) { d.col = nc; d.row = nr; if (tk_template_elem_update(e->tpl, d.id, &d) == TK_OK) any = 1; }
            } else {
                TkUnit dx = 0, dy = 0;
                if (op == TKED_ALIGN_LEFT)       dx = u.left - b.left;
                else if (op == TKED_ALIGN_RIGHT) dx = u.right - b.right;
                else if (op == TKED_ALIGN_CENTER_H) dx = (u.left + u.right) / 2 - (b.left + b.right) / 2;
                else if (op == TKED_ALIGN_TOP)    dy = u.top - b.top;
                else if (op == TKED_ALIGN_BOTTOM) dy = u.bottom - b.bottom;
                else                              dy = (u.top + u.bottom) / 2 - (b.top + b.bottom) / 2;
                if (dx || dy) {
                    ed_shift_rect(&d, dx, dy);
                    if (tk_template_elem_update(e->tpl, d.id, &d) == TK_OK) any = 1;
                }
            }
        }
    }
    if (any) {
        ed_commit_op(e);
        ed_status(e, "已对齐 %d 个元素", (int)n);
        return TKED_REDRAW_ALL;
    }
    ed_abort_op(e);
    ed_status(e, "已经对齐");
    return TKED_REDRAW_STATUS;
}

/* ------------------------------ 键盘 ------------------------------ */

static uint32_t ed_cycle_sel(TkEd *e, int backward) {
    int32_t n = tk_template_elem_count(e->tpl), cur, next;
    if (n == 0) { ed_status(e, "模板没有元素"); return TKED_REDRAW_STATUS; }
    cur = e->selCount ? e->sel[e->selCount - 1] : (backward ? n - 1 : -1);
    next = backward ? (cur <= 0 ? n - 1 : cur - 1) : (cur + 1 >= n ? 0 : cur + 1);
    ed_sel_set(e, next);
    ed_status(e, "选中 %s（第 %d/%d 个）", ed_elem_name(e, next), (int)(next + 1), (int)n);
    return TKED_REDRAW_OVERLAY | TKED_REDRAW_STATUS;
}

static uint32_t ed_key(TkEd *e, TkEdKey key, uint32_t mods) {
    int ctrl = (mods & TKED_MOD_CTRL) != 0, shift = (mods & TKED_MOD_SHIFT) != 0;

    if (key == TKED_K_F6) {
        e->preview = !e->preview;
        ed_sel_clear(e);
        e->hoverIdx = -1;
        ed_status(e, e->preview ? "预览模式（F6 返回设计）" : "设计模式");
        return TKED_REDRAW_ALL;
    }
    if (e->preview) {
        if (key == TKED_K_TAB)  return ed_cycle_sel(e, shift);
        if (key == TKED_K_ESC && e->selCount) { ed_sel_clear(e); return TKED_REDRAW_OVERLAY | TKED_REDRAW_STATUS; }
        ed_status(e, "预览模式：按 F6 返回设计模式后编辑");
        return TKED_REDRAW_STATUS;
    }
    if (key == TKED_K_ESC) {
        if (e->drag == ED_DRAG_MOVE || e->drag == ED_DRAG_HANDLE) {
            ed_cancel_drag(e);
            return TKED_REDRAW_ALL;
        }
        if (e->selCount) { ed_sel_clear(e); ed_status(e, "已取消选择"); return TKED_REDRAW_OVERLAY | TKED_REDRAW_STATUS; }
        if (e->tool != TKED_TOOL_SELECT) { e->tool = TKED_TOOL_SELECT; ed_status(e, "选择工具"); return TKED_REDRAW_STATUS; }
        return 0;
    }
    if (key == TKED_K_DELETE) {
        if (!e->selCount) { ed_status(e, "没有选中元素"); return TKED_REDRAW_STATUS; }
        return tked_remove_sel(e) == TK_OK ? TKED_REDRAW_ALL : TKED_REDRAW_STATUS;
    }
    if (key == TKED_K_TAB) return ed_cycle_sel(e, shift);
    if (key == TKED_K_F2) {
        TkElemDesc d;
        if (e->selCount == 1 && tk_template_elem_at(e->tpl, e->sel[0], &d) == TK_OK &&
            (d.type == TK_ELEM_TEXT || d.type == TK_ELEM_FIELD)) {
            e->request = TKED_REQ_EDIT_TEXT;
            ed_status(e, "编辑文字");
            return TKED_REDRAW_STATUS;
        }
        ed_status(e, "先选中一个文字/字段元素再按 F2");
        return TKED_REDRAW_STATUS;
    }
    if (ctrl && key == TKED_K_Z && shift) return tked_redo(e) == TK_OK ? TKED_REDRAW_ALL : TKED_REDRAW_STATUS;
    if (ctrl && (key == TKED_K_Z || key == TKED_K_Y))
        return (key == TKED_K_Z ? tked_undo(e) : tked_redo(e)) == TK_OK ? TKED_REDRAW_ALL : TKED_REDRAW_STATUS;
    if (ctrl && key == TKED_K_A) { ed_sel_all(e); ed_status(e, "已全选 %d 个元素", (int)e->selCount); return TKED_REDRAW_OVERLAY | TKED_REDRAW_STATUS; }
    if (ctrl && key == TKED_K_C) { (void)tked_copy_sel(e); return TKED_REDRAW_STATUS; }
    if (ctrl && key == TKED_K_X) {
        if (!e->selCount) { ed_status(e, "没有选中元素"); return TKED_REDRAW_STATUS; }
        if (tked_copy_sel(e) != TK_OK) return TKED_REDRAW_STATUS;   /* 没复制成就不删：剪切不能丢数据 */
        return tked_remove_sel(e) == TK_OK ? TKED_REDRAW_ALL : TKED_REDRAW_STATUS;
    }
    if (ctrl && (key == TKED_K_V || key == TKED_K_D)) return tked_paste(e) == TK_OK ? TKED_REDRAW_ALL : TKED_REDRAW_STATUS;
    if (key == TKED_K_PLUS || key == TKED_K_MINUS) {
        int32_t i, step = key == TKED_K_PLUS ? 1 : -1, any = 0;
        if (!e->selCount) { ed_status(e, "没有选中元素"); return TKED_REDRAW_STATUS; }
        if (ed_begin_op(e, "span") != TK_OK) { ed_status(e, "内存不足"); return TKED_REDRAW_STATUS; }
        for (i = 0; i < e->selCount; i++) {
            TkElemDesc d;
            if (tk_template_elem_at(e->tpl, e->sel[i], &d) != TK_OK) continue;
            if (d.type != TK_ELEM_TEXT && d.type != TK_ELEM_FIELD) continue;
            if (d.span + step >= 1 && d.span + step != d.span) {
                d.span += step;
                if (tk_template_elem_update(e->tpl, d.id, &d) == TK_OK) any = 1;
            }
        }
        if (any) { ed_commit_op(e); ed_status(e, "跨度 %s1 格", step > 0 ? "+" : "-"); return TKED_REDRAW_ALL; }
        ed_abort_op(e);
        ed_status(e, "跨度已到界限");
        return TKED_REDRAW_STATUS;
    }
    if (key == TKED_K_LEFT || key == TKED_K_RIGHT || key == TKED_K_UP || key == TKED_K_DOWN) {
        int32_t step = shift ? 5 : 1;
        return ed_nudge(e,
                        key == TKED_K_LEFT ? -step : key == TKED_K_RIGHT ? step : 0,
                        key == TKED_K_UP ? -step : key == TKED_K_DOWN ? step : 0);
    }
    return 0;
}

/* ------------------------------ 鼠标 ------------------------------ */

static uint32_t ed_ldown(TkEd *e, TkUnit x, TkUnit y, uint32_t mods) {
    TkHit hit;
    int32_t hitIdx;
    if (e->drag != ED_DRAG_NONE) ed_cancel_drag(e);            /* 丢失的 LUP：先取消 */
    if (e->preview) {
        if (tk_hit_test(e->tpl, x, y, e->pickTol, &hit) == TK_OK && hit.elemId) {
            ed_sel_set(e, ed_idx_of_id(e, hit.elemId));
            ed_status(e, "选中 %s（预览模式）", ed_elem_name(e, e->sel[0]));
        } else {
            ed_sel_clear(e);
            ed_status(e, "预览模式：按 F6 返回设计模式后编辑");
        }
        return TKED_REDRAW_OVERLAY | TKED_REDRAW_STATUS;
    }
    if (e->tool != TKED_TOOL_SELECT) {
        e->drag = ED_DRAG_CREATE;
        e->dragX = x; e->dragY = y;
        ed_band_set(e, x, y, x, y);
        if (ed_begin_op(e, NULL) != TK_OK) { e->drag = ED_DRAG_NONE; ed_status(e, "内存不足"); return TKED_REDRAW_STATUS; }
        return TKED_REDRAW_OVERLAY;
    }
    if (e->selCount == 1) {
        TkEdHandle h[4];
        int n = ed_handles_of(e, e->sel[0], h), i;
        for (i = 0; i < n; i++) {
            TkUnit dx = x > h[i].x ? x - h[i].x : h[i].x - x;
            TkUnit dy = y > h[i].y ? y - h[i].y : h[i].y - y;
            if (dx <= e->handleTol && dy <= e->handleTol) {
                e->drag = ED_DRAG_HANDLE;
                e->dragHandle = i;
                e->dragX = x; e->dragY = y;
                ed_snap_sel(e);
                e->dragChanged = 0;
                if (ed_begin_op(e, NULL) != TK_OK) { e->drag = ED_DRAG_NONE; ed_snap_free(e); ed_status(e, "内存不足"); return TKED_REDRAW_STATUS; }
                ed_status(e, "拖动手柄调整（Alt=自由）");
                return TKED_REDRAW_STATUS;
            }
        }
    }
    if (tk_hit_test(e->tpl, x, y, e->pickTol, &hit) == TK_OK && hit.elemId) {
        hitIdx = ed_idx_of_id(e, hit.elemId);
        if (mods & (TKED_MOD_CTRL | TKED_MOD_SHIFT)) ed_sel_toggle(e, hitIdx);
        else if (!ed_sel_has(e, hitIdx)) ed_sel_set(e, hitIdx);
        e->drag = ED_DRAG_MOVE;
        e->dragX = x; e->dragY = y;
        ed_snap_sel(e);
        e->dragChanged = 0;
        if (ed_begin_op(e, NULL) != TK_OK) { e->drag = ED_DRAG_NONE; ed_snap_free(e); ed_status(e, "内存不足"); return TKED_REDRAW_STATUS; }
        ed_status(e, "拖动 %d 个元素（Alt=自由移动）", (int)e->selCount);
        return TKED_REDRAW_OVERLAY | TKED_REDRAW_STATUS;
    }
    e->drag = ED_DRAG_MARQUEE;
    e->dragX = x; e->dragY = y;
    ed_band_set(e, x, y, x, y);
    if (!(mods & (TKED_MOD_CTRL | TKED_MOD_SHIFT))) ed_sel_clear(e);
    return TKED_REDRAW_OVERLAY | TKED_REDRAW_STATUS;
}

static uint32_t ed_move(TkEd *e, TkUnit x, TkUnit y, uint32_t mods) {
    switch (e->drag) {
    case ED_DRAG_MOVE:
        if (ed_apply_move(e, x, y, mods)) e->dragChanged = 1;
        return TKED_REDRAW_PAGE | TKED_REDRAW_OVERLAY | TKED_REDRAW_STATUS;
    case ED_DRAG_HANDLE:
        if (ed_apply_handle(e, x, y, mods)) e->dragChanged = 1;
        return TKED_REDRAW_PAGE | TKED_REDRAW_OVERLAY;
    case ED_DRAG_MARQUEE:
    case ED_DRAG_CREATE:
        ed_band_set(e, e->dragX, e->dragY, x, y);
        return TKED_REDRAW_OVERLAY;
    default: {                                                  /* 悬停 */
        TkHit hit;
        int32_t h = -1;
        if (tk_hit_test(e->tpl, x, y, e->pickTol, &hit) == TK_OK && hit.elemId) h = ed_idx_of_id(e, hit.elemId);
        if (h != e->hoverIdx) {
            TkGridSpec g = ed_grid(e);
            e->hoverIdx = h;
            if (h >= 0) ed_status(e, "%s：行 %d 列 %d（点击选中）", ed_elem_name(e, h),
                                  (int)ed_row_nearest(&g, y), (int)ed_col_nearest(&g, x));
            return TKED_REDRAW_OVERLAY | TKED_REDRAW_STATUS;
        }
        return 0;
    }
    }
}

static uint32_t ed_lup(TkEd *e, TkUnit x, TkUnit y, uint32_t mods) {
    uint32_t r;
    switch (e->drag) {
    case ED_DRAG_MOVE:
        if (e->dragChanged) { ed_commit_op(e); ed_status(e, "已移动（Ctrl+Z 撤销）"); }
        else ed_abort_op(e);
        r = e->dragChanged ? TKED_REDRAW_ALL : 0;
        break;
    case ED_DRAG_HANDLE:
        if (e->dragChanged) { ed_commit_op(e); ed_status(e, "已调整（Ctrl+Z 撤销）"); }
        else ed_abort_op(e);
        r = e->dragChanged ? TKED_REDRAW_ALL : 0;
        break;
    case ED_DRAG_MARQUEE:
        ed_marquee_select(e, (mods & (TKED_MOD_CTRL | TKED_MOD_SHIFT)) != 0);
        if (e->selCount) ed_status(e, "已选择 %d 个元素", (int)e->selCount);
        else             ed_status(e, "未选中元素");
        r = TKED_REDRAW_OVERLAY | TKED_REDRAW_STATUS;
        break;
    case ED_DRAG_CREATE: {
        int32_t idx = ed_create(e, e->dragX, e->dragY, x, y);
        if (idx >= 0) {
            ed_commit_op(e);
            ed_sel_set(e, idx);
            e->tool = TKED_TOOL_SELECT;
            ed_status(e, "已创建 %s", ed_elem_name(e, idx));
            r = TKED_REDRAW_ALL;
        } else {
            ed_abort_op(e);
            r = TKED_REDRAW_STATUS;
        }
        break; }
    default:
        return 0;
    }
    e->drag = ED_DRAG_NONE;
    e->dragChanged = 0;
    ed_snap_free(e);
    return r;
}

static uint32_t ed_dblclick(TkEd *e, TkUnit x, TkUnit y) {
    TkHit hit;
    TkElemDesc d;
    if (e->preview) { ed_status(e, "预览模式：按 F6 返回设计模式后编辑"); return TKED_REDRAW_STATUS; }
    if (tk_hit_test(e->tpl, x, y, e->pickTol, &hit) == TK_OK && hit.elemId) {
        int32_t idx = ed_idx_of_id(e, hit.elemId);
        ed_sel_set(e, idx);
        if (tk_template_elem_at(e->tpl, idx, &d) == TK_OK && (d.type == TK_ELEM_TEXT || d.type == TK_ELEM_FIELD)) {
            e->request = TKED_REQ_EDIT_TEXT;
            ed_status(e, "编辑文字");
            return TKED_REDRAW_OVERLAY | TKED_REDRAW_STATUS;
        }
        ed_status(e, "选中 %s", ed_elem_name(e, idx));
        return TKED_REDRAW_OVERLAY | TKED_REDRAW_STATUS;
    }
    return 0;
}

/* ------------------------------ 公开 API ------------------------------ */

TkResult tked_new(const TkTemplate *tpl, const TkFieldSet *sample, TkEd **out) {
    TkEd *e;
    TkResult r;
    if (out) *out = NULL;
    if (!out) return TK_E_INVALID_ARG;
    e = (TkEd *)tkI_calloc(1, sizeof *e);
    if (!e) return TK_E_NOMEM;
    if (tpl) r = ed_clone_tpl(tpl, &e->tpl);
    else     r = tk_template_new(NULL, &e->tpl);
    if (r != TK_OK) { tkI_free(e); return r; }
    e->fields = sample;
    e->tool = TKED_TOOL_SELECT;
    e->showGrid = 1;
    e->hoverIdx = -1;
    e->pickTol = 80;                                            /* 0.8mm */
    e->handleTol = 100;                                         /* 1.0mm */
    ed_status(e, "就绪");
    *out = e;
    return TK_OK;
}

void tked_free(TkEd *e) {
    int32_t i;
    if (!e) return;
    tk_template_free(e->tpl);
    for (i = 0; i < e->undoN; i++) tk_template_free(e->undo[i]);
    for (i = 0; i < e->redoN; i++) tk_template_free(e->redo[i]);
    tk_template_free(e->opSnap);
    tk_template_free(e->clip);
    tkI_free(e->snap);
    tkI_free(e->sel);
    tkI_free(e);
}

TkTemplate *tked_template(TkEd *e) { return e ? e->tpl : NULL; }
const TkTemplate *tked_template_const(const TkEd *e) { return e ? e->tpl : NULL; }
const TkFieldSet *tked_sample(const TkEd *e) { return e ? e->fields : NULL; }
void tked_set_sample(TkEd *e, const TkFieldSet *sample) { if (e) e->fields = sample; }

uint32_t tked_event(TkEd *ed, const TkEdEvent *ev) {
    TkTemplateMeta m;
    TkUnit x, y;
    uint32_t r;
    if (!ed || !ev) return 0;
    if (ed->inDirect) { ed_status(ed, "请先 tked_commit / tked_rollback"); return TKED_REDRAW_STATUS; }
    memset(&m, 0, sizeof m);
    if (tk_template_get_meta(ed->tpl, &m) != TK_OK) return 0;
    x = ev->x; y = ev->y;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x > m.paperW) x = m.paperW;
    if (y > m.paperH) y = m.paperH;
    ed->request = 0;
    /* 拖动中按键（删除/撤销/微调…）或双击：先取消手势。否则手势记着的元素下标会过期。
    ** ESC 由 ed_key 处理（本来就是取消）。 */
    if (ed->drag != ED_DRAG_NONE &&
        (ev->type == TKED_EV_DBLCLICK || (ev->type == TKED_EV_KEY && ev->key != TKED_K_ESC)))
        ed_cancel_drag(ed);
    switch (ev->type) {
    case TKED_EV_LDOWN:     r = ed_ldown(ed, x, y, ev->mods); break;
    case TKED_EV_LUP:       r = ed_lup(ed, x, y, ev->mods); break;
    case TKED_EV_MOVE:      r = ed_move(ed, x, y, ev->mods); break;
    case TKED_EV_DBLCLICK:  r = ed_dblclick(ed, x, y); break;
    case TKED_EV_KEY:       r = ed_key(ed, ev->key, ev->mods); break;
    default: r = 0; break;
    }
    return r;
}

int32_t tked_sel_count(const TkEd *e) { return e ? e->selCount : 0; }
int32_t tked_sel_id(const TkEd *e, int32_t i) { return (e && i >= 0 && i < e->selCount) ? ed_id_of_idx(e, e->sel[i]) : 0; }

/* 0.5.1 编程式选择：宿主的元素列表面板 / 撤销后的 UI 同步需要直接按 id 选择，
 * 不必合成鼠标事件。extend=1 相当于 Ctrl+点击（在已有选择上增减，已选则移除），
 * extend=0 替换整个选择。id 无效（<=0、不存在、撤销压缩后失效）时清空选择并返回
 * TK_E_NOTFOUND，宿主据此重新同步列表。进行中的拖动先取消（不产生撤销步）。 */
TkResult tked_select(TkEd *e, int32_t elemId, int extend) {
    int32_t idx;
    if (!e) return TK_E_INVALID_ARG;
    if (e->drag != ED_DRAG_NONE) ed_cancel_drag(e);      /* 进行中的手势先取消，不产生撤销步 */
    idx = ed_idx_of_id(e, elemId);
    if (idx < 0) {
        ed_sel_clear(e);
        ed_status(e, "元素已不存在，选择已清空");
        return TK_E_NOTFOUND;
    }
    if (extend) ed_sel_toggle(e, idx);
    else ed_sel_set(e, idx);
    if (e->selCount == 1)
        ed_status(e, e->preview ? "选中 %s（预览模式）" : "选中 %s", ed_elem_name(e, e->sel[0]));
    else if (e->selCount > 1)
        ed_status(e, "已选中 %d 个元素", (int)e->selCount);
    return TK_OK;
}

TkResult tked_sel_bounds(const TkEd *e, TkRect *out) {
    int32_t i;
    if (out) memset(out, 0, sizeof *out);
    if (!e || !out) return TK_E_INVALID_ARG;
    if (!e->selCount) return TK_E_NOTFOUND;
    for (i = 0; i < e->selCount; i++) {
        TkRect b;
        int32_t id = ed_id_of_idx(e, e->sel[i]);
        if (id && tk_elem_bounds(e->tpl, id, &b) == TK_OK) {
            if (i == 0) *out = b;
            else {
                if (b.left < out->left) out->left = b.left;
                if (b.top < out->top) out->top = b.top;
                if (b.right > out->right) out->right = b.right;
                if (b.bottom > out->bottom) out->bottom = b.bottom;
            }
        }
    }
    return TK_OK;
}

int32_t tked_hover_id(const TkEd *e) { return (e && e->hoverIdx >= 0) ? ed_id_of_idx(e, e->hoverIdx) : 0; }

int tked_rubberband(const TkEd *e, TkRect *out) {
    if (!e || !out) return 0;
    if (e->drag != ED_DRAG_MARQUEE && e->drag != ED_DRAG_CREATE) return 0;
    *out = e->band;
    return 1;
}

TkResult tked_elem_handles(const TkEd *e, int32_t elemId, TkEdHandle out[4], int32_t *outCount) {
    int32_t idx;
    if (outCount) *outCount = 0;
    if (!e || !out || !outCount) return TK_E_INVALID_ARG;
    idx = ed_idx_of_id(e, elemId);
    if (idx < 0) return TK_E_NOTFOUND;
    *outCount = ed_handles_of(e, idx, out);
    return TK_OK;
}

const char *tked_status(const TkEd *e) { return e ? e->status : ""; }
uint32_t tked_request(const TkEd *e) { return e ? e->request : 0; }
int tked_preview_mode(const TkEd *e) { return e ? e->preview : 0; }
int tked_show_grid(const TkEd *e) { return e ? e->showGrid : 0; }

void tked_set_preview(TkEd *e, int on) {
    if (!e) return;
    if (e->drag != ED_DRAG_NONE) ed_cancel_drag(e);     /* 进行中的手势先取消 */
    e->preview = on != 0;
    ed_sel_clear(e);
    e->hoverIdx = -1;
    ed_status(e, e->preview ? "预览模式（F6 返回设计）" : "设计模式");
}
void tked_set_show_grid(TkEd *e, int on) { if (e) e->showGrid = on != 0; }
TkResult tked_set_tool(TkEd *e, TkEdTool tool) {
    if (!e || tool < TKED_TOOL_SELECT || tool > TKED_TOOL_TABLE) return TK_E_INVALID_ARG;
    if (e->preview) { ed_status(e, "预览模式：按 F6 返回设计模式后编辑"); return TK_E_INVALID_ARG; }
    e->tool = tool;
    ed_status(e, tool == TKED_TOOL_SELECT ? "选择工具" :
                  tool == TKED_TOOL_TEXT ? "文字工具：点击或拖出宽度" :
                  tool == TKED_TOOL_FIELD ? "字段工具：点击或拖出宽度" :
                  tool == TKED_TOOL_LINE ? "线条工具：拖出水平/垂直线" : "表格工具：拖出表格");
    return TK_OK;
}
TkEdTool tked_tool(const TkEd *e) { return e ? e->tool : TKED_TOOL_SELECT; }
void tked_set_pick_tolerance(TkEd *e, TkUnit paperUnits) { if (e && paperUnits >= 0) e->pickTol = paperUnits; }
void tked_set_handle_tolerance(TkEd *e, TkUnit paperUnits) { if (e && paperUnits >= 0) e->handleTol = paperUnits; }

TkResult tked_render(const TkEd *e, TkDisplayList **out) {
    TkLayoutOptions o;
    TkReportLayoutOptions ro;
    int32_t i, n;
    if (out) *out = NULL;
    if (!e || !out) return TK_E_INVALID_ARG;
    /* 0.6.0：报表模板渲染报表首页（设计=DESIGN 单页；预览=真实排版第 1 页） */
    n = tk_template_elem_count(e->tpl);
    for (i = 0; i < n; i++) {
        TkElemDesc d;
        if (tk_template_elem_at(e->tpl, i, &d) == TK_OK && d.type == TK_ELEM_REPORT) {
            TkReportPages *pg = NULL;
            const TkDisplayList *p1;
            TkDisplayList *cp = NULL;
            TkResult r;
            memset(&ro, 0, sizeof ro);
            if (!e->preview) ro.flags = TK_RLAYOUT_DESIGN | TK_RLAYOUT_KEEP_PLACEHOLDER;
            r = tk_report_layout(e->tpl, e->fields, &ro, &pg, NULL);
            if (r != TK_OK) return r;
            p1 = tk_report_pages_at(pg, 1);
            if (p1) r = tkI_dl_clone(p1, &cp);
            tk_report_pages_free(pg);
            if (r == TK_OK && !p1) r = TK_E_NOTFOUND;
            if (r != TK_OK) return r;
            *out = cp;
            return TK_OK;
        }
    }
    memset(&o, 0, sizeof o);
    o.copyIndex = 1;
    if (!e->preview) o.flags = TK_LAYOUT_KEEP_PLACEHOLDER;      /* 设计模式：缺失字段印 {路径} */
    return tk_layout(e->tpl, e->fields, &o, out, NULL);
}

TkResult tked_update_elem(TkEd *ed, const TkElemDesc *d) {
    TkResult r;
    if (!ed || !d) return TK_E_INVALID_ARG;
    if (ed->drag != ED_DRAG_NONE) ed_cancel_drag(ed);     /* 进行中的手势先取消 */
    if (ed->preview) { ed_status(ed, "预览模式：按 F6 返回设计模式后编辑"); return TK_E_INVALID_ARG; }
    if (ed->inDirect) { ed_status(ed, "请先 tked_commit / tked_rollback"); return TK_E_INVALID_ARG; }
    if (ed_begin_op(ed, NULL) != TK_OK) { ed_status(ed, "内存不足"); return TK_E_NOMEM; }
    r = tk_template_elem_update(ed->tpl, d->id, d);
    if (r != TK_OK) { ed_abort_op(ed); ed_status(ed, "更新失败：%s", tk_strerror(r)); return r; }
    ed_commit_op(ed);
    ed_status(ed, "已更新 %s", ed_elem_name(ed, ed_idx_of_id(ed, d->id)));
    return TK_OK;
}

TkResult tked_add_elem(TkEd *ed, const TkElemDesc *d, int32_t *outId) {
    TkResult r;
    int32_t id = 0, idx;
    if (outId) *outId = 0;
    if (!ed || !d) return TK_E_INVALID_ARG;
    if (ed->drag != ED_DRAG_NONE) ed_cancel_drag(ed);     /* 进行中的手势先取消 */
    if (ed->preview) { ed_status(ed, "预览模式：按 F6 返回设计模式后编辑"); return TK_E_INVALID_ARG; }
    if (ed->inDirect) { ed_status(ed, "请先 tked_commit / tked_rollback"); return TK_E_INVALID_ARG; }
    if (ed_begin_op(ed, NULL) != TK_OK) { ed_status(ed, "内存不足"); return TK_E_NOMEM; }
    r = tk_template_elem_add(ed->tpl, d, &id);
    if (r != TK_OK) { ed_abort_op(ed); ed_status(ed, "添加失败：%s", tk_strerror(r)); return r; }
    ed_commit_op(ed);
    idx = ed_idx_of_id(ed, id);
    ed_sel_set(ed, idx);
    if (outId) *outId = id;
    ed_status(ed, "已添加 %s", ed_elem_name(ed, idx));
    return TK_OK;
}

TkResult tked_remove_sel(TkEd *ed) {
    int32_t i;
    if (!ed) return TK_E_INVALID_ARG;
    if (ed->drag != ED_DRAG_NONE) ed_cancel_drag(ed);     /* 进行中的手势先取消 */
    if (ed->preview) { ed_status(ed, "预览模式：按 F6 返回设计模式后编辑"); return TK_E_INVALID_ARG; }
    if (ed->inDirect) { ed_status(ed, "请先 tked_commit / tked_rollback"); return TK_E_INVALID_ARG; }
    if (!ed->selCount) { ed_status(ed, "没有选中元素"); return TK_OK; }
    if (ed_begin_op(ed, NULL) != TK_OK) { ed_status(ed, "内存不足"); return TK_E_NOMEM; }
    /* 选区存的是下标，删一个后面的下标就前移：不能按 sel[] 顺序逐个删。
    ** 从文档末尾向前扫，命中选区的就删——被删元素之前的下标不受影响，也不需要额外分配内存。 */
    for (i = tk_template_elem_count(ed->tpl) - 1; i >= 0; i--) {
        int32_t k;
        for (k = 0; k < ed->selCount; k++)
            if (ed->sel[k] == i) {
                int32_t id = ed_id_of_idx(ed, i);
                if (id) (void)tk_template_elem_remove(ed->tpl, id);
                break;
            }
    }
    ed_commit_op(ed);
    ed_status(ed, "已删除 %d 个元素", (int)ed->selCount);
    ed_sel_clear(ed);
    ed->hoverIdx = -1;
    return TK_OK;
}

TkResult tked_align_sel(TkEd *ed, TkEdAlignOp op) {
    if (!ed) return TK_E_INVALID_ARG;
    if (ed->drag != ED_DRAG_NONE) ed_cancel_drag(ed);     /* 进行中的手势先取消 */
    if (ed->preview) { ed_status(ed, "预览模式：按 F6 返回设计模式后编辑"); return TK_E_INVALID_ARG; }
    if (ed->inDirect) { ed_status(ed, "请先 tked_commit / tked_rollback"); return TK_E_INVALID_ARG; }
    ed_align(ed, op);
    return TK_OK;
}

TkResult tked_undo(TkEd *ed) {
    if (!ed) return TK_E_INVALID_ARG;
    if (ed->drag != ED_DRAG_NONE) ed_cancel_drag(ed);     /* 进行中的手势先取消 */
    if (!ed->undoN) { ed_status(ed, "无法撤销"); return TK_E_NOTFOUND; }
    ed_redo_push(ed, ed->tpl);                                   /* 当前文档整体挪进重做栈 */
    ed->tpl = ed->undo[--ed->undoN];
    ed->groupOpen = 0;
    ed->seq++;
    ed_sel_normalize(ed);
    ed->hoverIdx = -1;
    ed_status(ed, "撤销（还可撤销 %d 步）", (int)ed->undoN);
    return TK_OK;
}

TkResult tked_redo(TkEd *ed) {
    if (!ed) return TK_E_INVALID_ARG;
    if (ed->drag != ED_DRAG_NONE) ed_cancel_drag(ed);     /* 进行中的手势先取消 */
    if (!ed->redoN) { ed_status(ed, "无法重做"); return TK_E_NOTFOUND; }
    ed_undo_push(ed, ed->tpl);                                   /* 当前文档整体挪回撤销栈 */
    ed->tpl = ed->redo[--ed->redoN];
    ed->groupOpen = 0;
    ed->seq++;
    ed_sel_normalize(ed);
    ed->hoverIdx = -1;
    ed_status(ed, "重做（还可重做 %d 步）", (int)ed->redoN);
    return TK_OK;
}

int tked_can_undo(const TkEd *e) { return e && e->undoN > 0; }
int tked_can_redo(const TkEd *e) { return e && e->redoN > 0; }

TkResult tked_copy_sel(TkEd *ed) {
    TkTemplateMeta m;
    TkTemplate *clip = NULL;
    TkResult r;
    int32_t i;
    if (!ed) return TK_E_INVALID_ARG;
    if (ed->preview) { ed_status(ed, "预览模式：按 F6 返回设计模式后编辑"); return TK_E_INVALID_ARG; }
    if (!ed->selCount) { ed_status(ed, "没有选中元素"); return TK_OK; }     /* 与 tked_paste 对称：空操作不算错 */
    memset(&m, 0, sizeof m);
    if ((r = tk_template_get_meta(ed->tpl, &m)) != TK_OK) { ed_status(ed, "复制失败（错误码 %d）", (int)r); return r; }
    if ((r = tk_template_new(&m, &clip)) != TK_OK) { ed_status(ed, "内存不足"); return r; }
    for (i = 0; i < ed->selCount; i++)
        if ((r = ed_add_full(clip, ed->tpl, ed->sel[i], 0, 0, 0, 0, NULL)) != TK_OK) {
            tk_template_free(clip);
            ed_status(ed, "内存不足");
            return r;
        }
    tk_template_free(ed->clip);                   /* 全部成功才替换：失败时旧剪贴板原样保留 */
    ed->clip = clip;
    ed_status(ed, "已复制 %d 个元素", (int)ed->selCount);
    return TK_OK;
}

TkResult tked_paste(TkEd *ed) {
    TkGridSpec g;
    int32_t n, i, added = 0;
    if (!ed) return TK_E_INVALID_ARG;
    if (ed->drag != ED_DRAG_NONE) ed_cancel_drag(ed);     /* 进行中的手势先取消 */
    if (ed->preview) { ed_status(ed, "预览模式：按 F6 返回设计模式后编辑"); return TK_E_INVALID_ARG; }
    if (ed->inDirect) { ed_status(ed, "请先 tked_commit / tked_rollback"); return TK_E_INVALID_ARG; }
    if (!ed->clip) { ed_status(ed, "剪贴板为空"); return TK_OK; }
    if (ed_begin_op(ed, NULL) != TK_OK) { ed_status(ed, "内存不足"); return TK_E_NOMEM; }
    g = ed_grid(ed);
    n = tk_template_elem_count(ed->clip);
    ed_sel_clear(ed);
    for (i = 0; i < n; i++) {
        int32_t id = 0;
        TkResult r = ed_add_full(ed->tpl, ed->clip, i, 1, 1, tk_grid_cell_w(&g), tk_grid_cell_h(&g), &id);
        if (r == TK_OK) {
            (void)ed_sel_push(ed, ed_idx_of_id(ed, id));
            added++;
        } else {                                   /* 任何失败都整次回退，不留下只粘了一半的文档（也不进撤销栈） */
            tk_template_free(ed->tpl);
            ed->tpl = ed->opSnap; ed->opSnap = NULL;
            ed_sel_clear(ed);
            if (r == TK_E_NOMEM) ed_status(ed, "内存不足，粘贴已取消");
            else if (r == TK_E_LIMIT) ed_status(ed, "粘贴失败（已达上限，例如模板里已有报表元素）：已粘贴的 %d 个元素已撤回", (int)added);
            else ed_status(ed, "粘贴失败（错误码 %d）：已粘贴的 %d 个元素已撤回", (int)r, (int)added);
            return r;
        }
    }
    if (!added) { ed_abort_op(ed); ed_status(ed, "粘贴失败"); return TK_E_NOTFOUND; }
    ed_commit_op(ed);
    ed_status(ed, "已粘贴 %d 个元素", (int)added);
    return TK_OK;
}

TkResult tked_begin(TkEd *ed) {
    if (!ed) return TK_E_INVALID_ARG;
    if (ed->drag != ED_DRAG_NONE) ed_cancel_drag(ed);     /* 进行中的手势先取消 */
    if (ed->inDirect) return TK_E_INVALID_ARG;
    if (ed->preview) { ed_status(ed, "预览模式：按 F6 返回设计模式后编辑"); return TK_E_INVALID_ARG; }
    if (ed_begin_op(ed, NULL) != TK_OK) { ed_status(ed, "内存不足"); return TK_E_NOMEM; }
    ed->inDirect = 1;
    ed_status(ed, "直接修改模式：改 tked_template() 后 commit/rollback");
    return TK_OK;
}

TkResult tked_commit(TkEd *ed) {
    if (!ed || !ed->inDirect) return TK_E_INVALID_ARG;
    ed->inDirect = 0;
    ed_commit_op(ed);
    ed_sel_normalize(ed);
    ed->hoverIdx = -1;
    ed_status(ed, "已提交修改");
    return TK_OK;
}

void tked_rollback(TkEd *ed) {
    if (!ed || !ed->inDirect) return;
    ed->inDirect = 0;
    if (ed->opSnap) {
        tk_template_free(ed->tpl);
        ed->tpl = ed->opSnap;
        ed->opSnap = NULL;
    }
    ed->groupOpen = 0;
    ed_sel_normalize(ed);
    ed->hoverIdx = -1;
    ed_status(ed, "已放弃修改");
}

int tked_dirty(const TkEd *e) { return e ? e->seq != e->savedSeq : 0; }
void tked_mark_saved(TkEd *e) { if (e) e->savedSeq = e->seq; }
