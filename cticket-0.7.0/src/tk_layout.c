/*
** FILE   tk_layout.c                                       LAYER L3
** ROLE   模板 + 字段 -> 显示列表。系统中唯一做版面决策的地方，纯函数。
**        0.6.0 增报表引擎：TK_ELEM_REPORT 的实例化/分组聚合/两遍分页/逐页渲染。
** OWNS   tk_layout；tk_validate；tk_report_layout / tk_report_pages_*
** DEPENDS tk_template(内部结构只读)、tk_fields、tk_text、tk_displaylist
** MUST NOT 包含字体/GDI/像素/dpi 概念；读文件；修改入参；使用全局状态
** 输入契约  tpl/out 非 NULL；fields 可为 NULL（视为空表）；opt/info 可为 NULL
** 输出契约  成功：*out 为新显示列表（调用方 tk_dl_free）；失败：*out=NULL
** RULES
**  L1 绘制顺序固定：IMAGE -> 表格线(RECT/LINE) -> LINE -> 文本（文本按元素顺序）。
**  L2 TEXT/FIELD：x=tk_grid_x(col)，y=tk_grid_y(row)，宽=span*cellW，高=cellH；
**     经 tkI_text_fit 后 box.left += padCells*cellW，box.right = box.left+usedCells*cellW。
**     空文本不产生指令。
**  L3 TABLE：固定列宽(>0)先扣除，其余列等分(余数给最后一个等分列)；固定列宽之和超过
**     rect 宽时按实际列宽延伸。rowHeight>0 时表高=rows*rowHeight，否则 rect 高等分
**     (边界取 top+r*H/rows，无累积误差)。gridPen>0 才画线：外框 RECT + 内部 LINE。
**     单元格文本：内边距=gridPen，可用格数=floor((列宽-2*pad)/cellW)，垂直居中，
**     用表格的 align 与字体，溢出一律 CLIP。单元格绑定只能是字段路径，
**     静态表头文字用 TEXT 元素叠放。
**  L4 明细：repeatRows>0 的表，[headerRows, headerRows+repeatRows) 为明细行 k；
**     明细区所有行共用【第一明细行】(第 headerRows 行)的单元格绑定，其余明细行的绑定被忽略；
**     路径中的 "[]" 以 tkI_path_bind 绑定为 startIndex+k。该下标>=数据条数则留空
**     (不算缺失)。info：detailTotal=各分组条数最大值；detailShown=各表实际展开行数最大值；
**     hasMore=任一分组 (条数-startIndex)>repeatRows。明细区之外出现 "[]" 路径按缺失处理。
**  L5 内置字段 copy.name copy.index page.no：opt 提供时优先于字段表，未提供则回落字段表；
**     tk_validate 视三者为已提供。
**     copy.name = opt->copyName，否则 copyIndex>=1 时取模板联名。
**  L6 字段缺失：info->missingFields++，输出空串（KEEP_PLACEHOLDER 则输出 "{path}"）。
**  L7 TEXT/FIELD/LINE/TABLE 颜色亮度>=128 视为白色，整个元素不产生指令。IMAGE 不受此限。
**  L8 字体：fontHeight=0 取模板默认，仍为 0 取 min(cellH, 2*cellW)；fontFace 缺省取模板
**     默认；fontWeight=0 视为 400。
**  L9 SHRINK：文本需要格数 need > span 时，op.cells=need，op.cellW=span*cellW/need，
**     fontHeight 按 span/need 缩小，文本占满 span 宽度。
**  L10 确定性：全部整数运算（64 位中间量），不依赖指针值、时间、locale。
**  L11 命中测试(tk_hit_test)/占位区域(tk_elem_bounds)：只看模板几何，不看字段值；表格边界复用
**     lay_table_geom，与绘制完全一致。优先级 文本/字段 > 线 > 表格 > 图片，同层后添加者优先。
**  L12 (0.2.0) TEXT 且设置 TK_ELEM_F_TEXT_TEMPLATE：text 中的 {路径} 按字段表展开（{{ → {，}} → }）。路径须非空、
**     <=TK_LIM_PATH、不含空白/控制字符/花括号，否则该 { 按字面处理。展开中缺失的字段计入 missingFields，
**     tk_validate 同样会报告。未设标志的 TEXT 一律按字面输出（旧模板里的花括号不受影响）。
**  L13 (0.2.0) scale(2..4)：每个字符占 scale 个基础格宽。op.cellW=scale*cellW，op.scale=scale（后端据此把字形加宽）；
**     可容纳 span/scale 格（向下取整）；span 仍以基础格计。fontHeight 不随 scale 变化。
**  L14 (0.2.0) 竖排(vertical)：值中每个非控制字符各占一行（row,row+1,…），列位置与 span 不变，每字单独按
**     align/overflow 处理；空格占一行但不输出。maxRows>0 时只排前 maxRows 个字符，多出的算截断。
**     占位区域高度：maxRows>0 取 maxRows 行；否则静态 TEXT 取字数、其余取 1 行。
**  L15 (0.2.0) info.truncatedTexts / shrunkTexts / firstTruncatedId：CLIP 放不下（含表格单元格、竖排超行、
**     宽度连一个字符都放不下）计 truncatedTexts，每个元素/单元格只计一次；SHRINK 压窄计 shrunkTexts。
**     库不替调用方决定“截断是否可接受”，但 tkw_print 默认拒绝截断（见 TK_PRINT_ALLOW_TRUNCATE）。
** STATUS 已实现
*/
#include "tk_internal.h"
#include <stdio.h>

typedef struct LayCtx {
    const TkTemplate *tpl;
    const TkFieldSet *fields;
    const TkLayoutOptions *opt;
    TkDisplayList *dl;
    TkLayoutInfo info;
    TkUnit cellW, cellH;
    int32_t start;
    TkMissingCb cb; void *user;
    char **seen; int32_t seenCount, seenCap;
    int aborted;
    TkResult err;
    char idxBuf[16];
    char phBuf[TK_LIM_PATH + 8];
} LayCtx;

static int lay_black(uint32_t c) {
    uint32_t y = (((c >> 16) & 255u) * 299u + ((c >> 8) & 255u) * 587u + (c & 255u) * 114u) / 1000u;
    return y < 128u;
}

/* ------------------------------ 取值 ------------------------------ */
static const char *lay_builtin(LayCtx *c, const char *path) {
    const TkLayoutOptions *o = c->opt;
    if (c->cb && (strcmp(path, "copy.index") == 0 || strcmp(path, "page.no") == 0 ||
                  strcmp(path, "copy.name") == 0))
        return "";                      /* tk_validate：内置字段视为已提供 */
    if (!o) return NULL;
    if (strcmp(path, "copy.index") == 0 && o->copyIndex > 0) {
        sprintf(c->idxBuf, "%d", (int)o->copyIndex); return c->idxBuf;
    }
    if (strcmp(path, "page.no") == 0 && o->pageNo > 0) {
        sprintf(c->idxBuf, "%d", (int)o->pageNo); return c->idxBuf;
    }
    if (strcmp(path, "copy.name") == 0) {
        if (o->copyName) return o->copyName;
        if (o->copyIndex >= 1 && o->copyIndex <= c->tpl->copies && c->tpl->copyNames[o->copyIndex - 1])
            return c->tpl->copyNames[o->copyIndex - 1];
    }
    return NULL;
}

static void lay_note_missing(LayCtx *c, const char *path) {
    int32_t i;
    char *d;
    void *arr;
    if (!c->cb || c->aborted || c->err != TK_OK) return;
    for (i = 0; i < c->seenCount; i++) if (strcmp(c->seen[i], path) == 0) return;   /* 去重 */
    d = tkI_strdup(path);
    arr = c->seen;
    if (!d || tkI_grow(&arr, &c->seenCap, c->seenCount + 1, sizeof(char *)) != TK_OK) {
        tkI_free(d); c->err = TK_E_NOMEM; return;
    }
    c->seen = (char **)arr;
    c->seen[c->seenCount++] = d;
    if (c->cb(c->user, path) != 0) c->aborted = 1;
}

static const char *lay_value(LayCtx *c, const char *path) {
    const char *v = lay_builtin(c, path);
    if (!v && c->fields) v = tk_fields_get(c->fields, path);
    if (v) return v;
    c->info.missingFields++;
    lay_note_missing(c, path);
    if (c->opt && (c->opt->flags & TK_LAYOUT_KEEP_PLACEHOLDER)) {
        size_t n = strlen(path);
        if (n > TK_LIM_PATH) n = TK_LIM_PATH;
        c->phBuf[0] = '{'; memcpy(c->phBuf + 1, path, n); c->phBuf[n + 1] = '}'; c->phBuf[n + 2] = '\0';
        return c->phBuf;
    }
    return "";
}

/* ------------------------------ 文本指令 ------------------------------ */
static void lay_font(const LayCtx *c, const TkElem *e, const char **face, TkUnit *fh, int32_t *fw) {
    TkUnit h = e->fontHeight ? e->fontHeight : c->tpl->defaultFontHeight;
    if (!h) h = TK_MIN(c->cellH, 2 * c->cellW);
    *fh = h;
    *face = e->fontFace ? e->fontFace : c->tpl->defaultFont;
    *fw = e->fontWeight ? e->fontWeight : 400;
}

static void lay_note_trunc(LayCtx *c, const TkElem *e) {
    c->info.truncatedTexts++;
    if (!c->info.firstTruncatedId && e) c->info.firstTruncatedId = e->id;
}

/* scale>=2：每个字符占 scale 个基础格，可容纳 spanCells/scale 格；其余同 L2/L9。 */
static TkResult lay_text(LayCtx *c, const TkElem *e, const char *value, TkUnit leftX, TkUnit topY,
                         int32_t spanCells, TkOverflow ov, TkAlign align, int32_t scale) {
    TkFit f;
    TkOp op;
    TkResult r;
    const char *face; TkUnit fh; int32_t fw;
    int32_t sc = scale < 1 ? 1 : scale;
    int32_t span = spanCells / sc;
    TkUnit cellW = (TkUnit)((int64_t)c->cellW * sc);
    r = tkI_text_fit(value, span, align, ov, &f);
    if (r != TK_OK) return r;
    if (f.truncated || (ov == TK_OVERFLOW_SHRINK && span < 1 && f.needCells > 0)) lay_note_trunc(c, e);
    if (f.usedCells <= 0 || !f.utf8[0]) { tkI_fit_free(&f); return TK_OK; }
    lay_font(c, e, &face, &fh, &fw);
    memset(&op, 0, sizeof op);
    op.type = TK_OP_TEXT; op.srcId = e->id; op.color = e->color; op.align = align;
    op.utf8 = f.utf8; op.fontFace = face; op.fontWeight = fw;
    op.cellW = cellW; op.fontHeight = fh;
    /* 倍宽拉伸仅当字形不超过基础双格宽（默认字号/票据倍宽场景：拉宽后恰好填满 sc 格）。
       大字号字形（FRF 导入的 16pt 标题，fh=564 > 2x149）已填满加宽格，再拉伸会与
       相邻字符叠印；cellW 仍含倍数，字形按 fh 原样输出。 */
    op.scale = (sc > 1 && fh <= 2 * c->cellW) ? sc : 0;
    if (ov == TK_OVERFLOW_SHRINK && f.needCells > span) {
        int64_t cw = ((int64_t)span * cellW) / f.needCells;
        int64_t sh = ((int64_t)fh * span) / f.needCells;
        op.cells = f.needCells;
        op.cellW = (TkUnit)(cw < 1 ? 1 : cw);
        op.fontHeight = (TkUnit)(sh < 1 ? 1 : sh);
        op.box.left = leftX;
        c->info.shrunkTexts++;
    } else {
        op.cells = f.usedCells;
        op.box.left = leftX + (TkUnit)((int64_t)f.padCells * cellW);
    }
    op.box.right = op.box.left + op.cells * op.cellW;
    op.box.top = topY; op.box.bottom = topY + c->cellH;
    r = tkI_dl_push(c->dl, &op);
    tkI_fit_free(&f);
    return r;
}

/* 竖排：每个非控制字符一行。同一元素只计一次截断/压缩。 */
static TkResult lay_vertical(LayCtx *c, const TkElem *e, const char *value) {
    const char *p = value ? value : "", *end = p + strlen(p);
    int32_t n = 0, t0 = c->info.truncatedTexts, s0 = c->info.shrunkTexts, firstId = c->info.firstTruncatedId;
    TkResult r = TK_OK;
    while (p < end && r == TK_OK) {
        int32_t adv;
        uint32_t cp = tkI_utf8_decode(p, end, &adv);
        char one[8];
        if (tkI_cp_cells(cp) <= 0) { p += adv; continue; }
        if (e->maxRows > 0 && n >= e->maxRows) { lay_note_trunc(c, e); break; }
        if (cp != 0x20) {
            memcpy(one, p, (size_t)adv); one[adv] = '\0';
            r = lay_text(c, e, one, tk_grid_x(&c->tpl->grid, e->col), tk_grid_y(&c->tpl->grid, e->row + n),
                         e->span, e->overflow, e->align, e->scale);
        }
        n++; p += adv;
    }
    if (c->info.truncatedTexts > t0) {                 /* 折成一次 */
        c->info.truncatedTexts = t0 + 1;
        c->info.firstTruncatedId = firstId ? firstId : e->id;
    }
    if (c->info.shrunkTexts > s0) c->info.shrunkTexts = s0 + 1;
    return r;
}

/* {路径} 占位展开（规则 L12）。成功返回新分配的字符串（调用方 tkI_free）。 */
typedef struct LayBuf { char *p; size_t len, cap; int oom; } LayBuf;
static void lb_put(LayBuf *b, const char *s, size_t n) {
    if (b->oom) return;
    if (b->len + n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap : 64;
        char *np;
        while (nc < b->len + n + 1) nc *= 2;
        np = (char *)tkI_realloc(b->p, nc);
        if (!np) { b->oom = 1; return; }
        b->p = np; b->cap = nc;
    }
    memcpy(b->p + b->len, s, n); b->len += n; b->p[b->len] = '\0';
}
static TkResult lay_expand(LayCtx *c, const char *t, char **out) {
    LayBuf b;
    size_t i = 0, n = strlen(t);
    memset(&b, 0, sizeof b);
    *out = NULL;
    while (i < n && !b.oom && c->err == TK_OK) {
        if (t[i] == '{' && i + 1 < n && t[i + 1] == '{') { lb_put(&b, "{", 1); i += 2; }
        else if (t[i] == '}' && i + 1 < n && t[i + 1] == '}') { lb_put(&b, "}", 1); i += 2; }
        else if (t[i] == '{') {
            size_t j = i + 1, len;
            int ok = 1;
            while (j < n && t[j] != '}') {
                unsigned char ch = (unsigned char)t[j];
                if (ch == '{' || ch <= 0x20 || ch == 0x7F) ok = 0;
                j++;
            }
            len = j - i - 1;
            if (j >= n || len == 0 || len > TK_LIM_PATH) ok = 0;
            if (ok) {
                char path[TK_LIM_PATH + 1];
                const char *v;
                memcpy(path, t + i + 1, len); path[len] = '\0';
                v = lay_value(c, path);
                lb_put(&b, v, strlen(v));
                i = j + 1;
            } else { lb_put(&b, "{", 1); i++; }
        } else { lb_put(&b, t + i, 1); i++; }
        if (b.len >= (size_t)TK_LIM_STRING) { b.oom = 1; }
    }
    if (b.oom) { tkI_free(b.p); return TK_E_NOMEM; }
    if (c->err != TK_OK) { tkI_free(b.p); return c->err; }
    if (!b.p) { b.p = tkI_strdup(""); if (!b.p) return TK_E_NOMEM; }
    *out = b.p;
    return TK_OK;
}

/* ------------------------------ 表格几何 ------------------------------ */
/* xs 需 cols+1 个，ys 需 rows+1 个 */
static void lay_table_geom(const TkElem *e, TkUnit *xs, TkUnit *ys) {
    int32_t c, r, z = 0;
    int64_t fixedSum = 0, W = (int64_t)e->rect.right - e->rect.left, rem, base = 0, extra = 0;
    int32_t lastZero = -1;
    for (c = 0; c < e->cols; c++) { if (e->colWidths[c] > 0) fixedSum += e->colWidths[c]; else { z++; lastZero = c; } }
    rem = W - fixedSum;
    if (z > 0 && rem > 0) { base = rem / z; extra = rem - base * z; }
    xs[0] = e->rect.left;
    for (c = 0; c < e->cols; c++) {
        int64_t w = e->colWidths[c] > 0 ? e->colWidths[c] : base;
        if (c == lastZero) w += extra;
        xs[c + 1] = (TkUnit)(xs[c] + w);
    }
    if (e->rowHeight > 0) {
        for (r = 0; r <= e->rows; r++) ys[r] = (TkUnit)(e->rect.top + (int64_t)r * e->rowHeight);
    } else {
        int64_t H = (int64_t)e->rect.bottom - e->rect.top;
        for (r = 0; r <= e->rows; r++) ys[r] = (TkUnit)(e->rect.top + (int64_t)r * H / e->rows);
    }
}

/* ------------------------------ 占位区域与命中测试 ------------------------------ */
/* 竖排元素占几行（规则 L14）；横排恒为 1。 */
static int32_t lay_vrows(const TkElem *e) {
    int32_t n = 0;
    if (!e->vertical) return 1;
    if (e->maxRows > 0) return e->maxRows;
    if (e->type == TK_ELEM_TEXT && !(e->flags & TK_ELEM_F_TEXT_TEMPLATE) && e->text) {
        const char *p = e->text, *end = p + strlen(p);
        while (p < end) {
            int32_t adv;
            uint32_t cp = tkI_utf8_decode(p, end, &adv);
            if (tkI_cp_cells(cp) > 0) n++;
            p += adv;
        }
    }
    return n < 1 ? 1 : n;
}

static void lay_bounds(const TkTemplate *t, const TkElem *e, TkRect *r, TkUnit *xs, TkUnit *ys) {
    switch (e->type) {
    case TK_ELEM_TEXT: case TK_ELEM_FIELD:
        r->left = tk_grid_x(&t->grid, e->col);
        r->right = r->left + (TkUnit)((int64_t)e->span * tk_grid_cell_w(&t->grid));
        r->top = tk_grid_y(&t->grid, e->row);
        r->bottom = e->vertical ? tk_grid_y(&t->grid, (int32_t)((int64_t)e->row + lay_vrows(e)))
                                : r->top + tk_grid_cell_h(&t->grid);
        break;
    case TK_ELEM_TABLE:
        lay_table_geom(e, xs, ys);
        r->left = xs[0]; r->right = xs[e->cols]; r->top = ys[0]; r->bottom = ys[e->rows];
        break;
    case TK_ELEM_REPORT:
        *r = e->rect;                    /* 报表元素的占位区域 = 流式区域（0.6.0） */
        if (r->right <= r->left) r->right = t->paperW;      /* 与 tk_report_layout 同一套缺省 */
        if (r->bottom <= r->top) r->bottom = t->paperH;
        break;
    default:
        *r = e->rect;
    }
}

TkResult tk_elem_bounds(const TkTemplate *t, int32_t id, TkRect *out) {
    TkUnit xs[TK_LIM_TABLE_COLS + 1], ys[TK_LIM_TABLE_ROWS + 1];
    int32_t i;
    if (out) memset(out, 0, sizeof *out);
    if (!t || !out) return TK_E_INVALID_ARG;
    for (i = 0; i < t->elemCount; i++)
        if (t->elems[i].id == id) { lay_bounds(t, &t->elems[i], out, xs, ys); return TK_OK; }
    return TK_E_NOTFOUND;
}

TkResult tk_hit_test(const TkTemplate *t, TkUnit x, TkUnit y, TkUnit tol, TkHit *out) {
    static const int layer[4][2] = { { TK_ELEM_TEXT, TK_ELEM_FIELD }, { TK_ELEM_LINE, TK_ELEM_LINE },
                                     { TK_ELEM_TABLE, TK_ELEM_REPORT }, { TK_ELEM_IMAGE, TK_ELEM_IMAGE } };
    TkUnit xs[TK_LIM_TABLE_COLS + 1], ys[TK_LIM_TABLE_ROWS + 1];
    int l;
    int32_t i;
    if (out) memset(out, 0, sizeof *out);
    if (!t || !out || tol < 0) return TK_E_INVALID_ARG;
    out->x = x; out->y = y; out->cellRow = out->cellCol = -1;
    /* 版面坐标都在 TK_LIM_UNIT 量级内；把离谱的入参夹住，后面的 int32 运算才不溢出 */
    x = TK_MAX(-100 * TK_LIM_UNIT, TK_MIN(x, 100 * TK_LIM_UNIT));
    y = TK_MAX(-100 * TK_LIM_UNIT, TK_MIN(y, 100 * TK_LIM_UNIT));
    tol = TK_MIN(tol, TK_LIM_UNIT);
    out->row = tk_grid_row_at(&t->grid, y); out->col = tk_grid_col_at(&t->grid, x);
    out->onPage = (x >= 0 && y >= 0 && x < t->paperW && y < t->paperH);
    /* 0.5.1 细线优先：与某条线的切比雪夫距离 <= tol/2 时，线先于文字层返回。
     * 表格格线常与下一行文字框的上边缘重合（FRF 导入的模板即如此），若按层序文字先判，
     * 表格区域内的线永远点不中。窄带（tol/2）保证只有"确实点在线上"才让线赢；同带内
     * 多条线时与线层一致：后加入者优先。tol<=0 时不启用，保持纯几何包含语义。 */
    if (tol > 0) {
        TkUnit band = tol / 2;
        for (i = t->elemCount - 1; i >= 0; i--) {
            const TkElem *e = &t->elems[i];
            TkRect r; TkUnit dx, dy;
            if (e->type != TK_ELEM_LINE) continue;
            lay_bounds(t, e, &r, xs, ys);
            dx = x < r.left ? r.left - x : (x > r.right ? x - r.right : 0);
            dy = y < r.top ? r.top - y : (y > r.bottom ? y - r.bottom : 0);
            if ((dx > dy ? dx : dy) <= band) {
                out->elemId = e->id;
                return TK_OK;
            }
        }
    }
    for (l = 0; l < 4; l++) {
        for (i = t->elemCount - 1; i >= 0; i--) {
            const TkElem *e = &t->elems[i];
            TkRect r;
            int hit;
            if ((int)e->type != layer[l][0] && (int)e->type != layer[l][1]) continue;
            lay_bounds(t, e, &r, xs, ys);
            if (e->type == TK_ELEM_LINE)
                hit = (int64_t)x >= (int64_t)r.left - tol && (int64_t)x <= (int64_t)r.right + tol &&
                      (int64_t)y >= (int64_t)r.top - tol && (int64_t)y <= (int64_t)r.bottom + tol;
            else
                hit = x >= r.left && x < r.right && y >= r.top && y < r.bottom;
            if (!hit) continue;
            out->elemId = e->id;
            if (e->type == TK_ELEM_TABLE) {
                int32_t k;
                for (k = 0; k < e->rows; k++) if (y >= ys[k] && y < ys[k + 1]) out->cellRow = k;
                for (k = 0; k < e->cols; k++) if (x >= xs[k] && x < xs[k + 1]) out->cellCol = k;
            }
            return TK_OK;
        }
    }
    return TK_OK;
}

/* ------------------------------ 各遍绘制 ------------------------------ */
static TkResult lay_pass_images(LayCtx *c) {
    int32_t i;
    for (i = 0; i < c->tpl->elemCount; i++) {
        const TkElem *e = &c->tpl->elems[i];
        TkOp op; TkResult r;
        if (e->type != TK_ELEM_IMAGE || !e->bits) continue;
        memset(&op, 0, sizeof op);
        op.type = TK_OP_IMAGE; op.srcId = e->id; op.box = e->rect; op.color = e->color;
        op.bits = e->bits; op.imgW = e->imgW; op.imgH = e->imgH;
        r = tkI_dl_push(c->dl, &op);
        if (r != TK_OK) return r;
    }
    return TK_OK;
}

static TkResult lay_push_line(LayCtx *c, const TkElem *e, TkUnit x0, TkUnit y0, TkUnit x1, TkUnit y1) {
    TkOp op;
    memset(&op, 0, sizeof op);
    op.type = TK_OP_LINE; op.srcId = e->id; op.color = e->color; op.penWidth = e->gridPen;
    op.box.left = x0; op.box.top = y0; op.box.right = x1; op.box.bottom = y1;
    return tkI_dl_push(c->dl, &op);
}

static TkResult lay_pass_tablelines(LayCtx *c) {
    int32_t i, k;
    for (i = 0; i < c->tpl->elemCount; i++) {
        const TkElem *e = &c->tpl->elems[i];
        TkUnit *xs, *ys;
        TkResult r = TK_OK;
        TkOp op;
        if (e->type != TK_ELEM_TABLE || e->gridPen <= 0 || !lay_black(e->color)) continue;
        xs = (TkUnit *)tkI_malloc((size_t)(e->cols + 1) * sizeof(TkUnit));
        ys = (TkUnit *)tkI_malloc((size_t)(e->rows + 1) * sizeof(TkUnit));
        if (!xs || !ys) { tkI_free(xs); tkI_free(ys); return TK_E_NOMEM; }
        lay_table_geom(e, xs, ys);
        memset(&op, 0, sizeof op);
        op.type = TK_OP_RECT; op.srcId = e->id; op.color = e->color; op.penWidth = e->gridPen;
        op.box.left = xs[0]; op.box.top = ys[0]; op.box.right = xs[e->cols]; op.box.bottom = ys[e->rows];
        r = tkI_dl_push(c->dl, &op);
        for (k = 1; r == TK_OK && k < e->rows; k++)
            r = lay_push_line(c, e, xs[0], ys[k], xs[e->cols], ys[k]);
        for (k = 1; r == TK_OK && k < e->cols; k++)
            r = lay_push_line(c, e, xs[k], ys[0], xs[k], ys[e->rows]);
        tkI_free(xs); tkI_free(ys);
        if (r != TK_OK) return r;
    }
    return TK_OK;
}

static TkResult lay_pass_lines(LayCtx *c) {
    int32_t i;
    for (i = 0; i < c->tpl->elemCount; i++) {
        const TkElem *e = &c->tpl->elems[i];
        TkOp op; TkResult r;
        if (e->type != TK_ELEM_LINE || !lay_black(e->color)) continue;
        memset(&op, 0, sizeof op);
        op.type = TK_OP_LINE; op.srcId = e->id; op.color = e->color; op.penWidth = e->penWidth; op.box = e->rect;
        r = tkI_dl_push(c->dl, &op);
        if (r != TK_OK) return r;
    }
    return TK_OK;
}

static TkResult lay_table_text(LayCtx *c, const TkElem *e) {
    TkUnit *xs, *ys;
    int32_t r_, c_, shownRows = 0;
    TkResult r = TK_OK;
    char bound[TK_LIM_PATH + 16], grp[TK_LIM_PATH + 1];
    xs = (TkUnit *)tkI_malloc((size_t)(e->cols + 1) * sizeof(TkUnit));
    ys = (TkUnit *)tkI_malloc((size_t)(e->rows + 1) * sizeof(TkUnit));
    if (!xs || !ys) { tkI_free(xs); tkI_free(ys); return TK_E_NOMEM; }
    lay_table_geom(e, xs, ys);
    for (r_ = 0; r == TK_OK && !c->aborted && r_ < e->rows; r_++) {
        int detail = e->repeatRows > 0 && r_ >= e->headerRows && r_ < e->headerRows + e->repeatRows;
        int32_t k = r_ - e->headerRows;
        for (c_ = 0; r == TK_OK && !c->aborted && c_ < e->cols; c_++) {
            const char *path = e->cells[(detail ? e->headerRows : r_) * e->cols + c_], *value;
            TkUnit pad = e->gridPen, rowH = ys[r_ + 1] - ys[r_];
            int32_t avail;
            TkUnit top;
            if (!path || !*path) continue;
            if (strstr(path, "[]") && detail) {
                int32_t count, idx = c->start + k;
                size_t gl = tkI_path_group(path, grp, sizeof grp);
                count = gl ? tk_fields_count_indexed(c->fields, grp) : 0;
                if (count > c->info.detailTotal) c->info.detailTotal = count;
                if ((int64_t)count - c->start > e->repeatRows) c->info.hasMore = 1;
                if (idx >= count) continue;                       /* 数据不足：留空 */
                if (k + 1 > shownRows) shownRows = k + 1;
                if (tkI_path_bind(path, idx, bound, sizeof bound) != TK_OK) {
                    c->info.missingFields++; lay_note_missing(c, path); continue;
                }
                value = lay_value(c, bound);
            } else {
                value = lay_value(c, path);
            }
            avail = (int32_t)(((int64_t)(xs[c_ + 1] - xs[c_]) - 2 * (int64_t)pad) / c->cellW);
            if (!*value) continue;
            if (avail < 1) {                                 /* 列太窄，一个字也放不下：必须计入截断 */
                if (tkI_text_cells(value, strlen(value)) > 0) lay_note_trunc(c, e);
                continue;
            }
            top = ys[r_] + (rowH > c->cellH ? (rowH - c->cellH) / 2 : 0);
            r = lay_text(c, e, value, xs[c_] + pad, top, avail, TK_OVERFLOW_CLIP, e->align, 1);
        }
    }
    if (shownRows > c->info.detailShown) c->info.detailShown = shownRows;
    tkI_free(xs); tkI_free(ys);
    return r != TK_OK ? r : c->err;
}

static TkResult lay_pass_text(LayCtx *c) {
    int32_t i;
    for (i = 0; i < c->tpl->elemCount && !c->aborted; i++) {
        const TkElem *e = &c->tpl->elems[i];
        TkResult r = TK_OK;
        if (e->type == TK_ELEM_TEXT || e->type == TK_ELEM_FIELD) {
            const char *v;
            char *expanded = NULL;
            if (!lay_black(e->color)) continue;
            if (e->type == TK_ELEM_TEXT) {
                v = e->text ? e->text : "";
                if (e->flags & TK_ELEM_F_TEXT_TEMPLATE) {
                    r = lay_expand(c, v, &expanded);
                    if (r != TK_OK) return r;
                    v = expanded;
                }
            } else v = (e->text && *e->text) ? lay_value(c, e->text) : "";
            if (c->err != TK_OK) { tkI_free(expanded); return c->err; }
            if (e->vertical) r = lay_vertical(c, e, v);
            else r = lay_text(c, e, v, tk_grid_x(&c->tpl->grid, e->col), tk_grid_y(&c->tpl->grid, e->row),
                              e->span, e->overflow, e->align, e->scale);
            tkI_free(expanded);
        } else if (e->type == TK_ELEM_TABLE) {
            if (!lay_black(e->color)) continue;
            r = lay_table_text(c, e);
        } else if (e->type == TK_ELEM_REPORT) {
            c->info.ignoredReports++;                      /* 0.6.1：单页排版跳过报表元素不再无声 */
        }
        if (r != TK_OK) return r;
    }
    return c->err;
}


/* ============================== 报表引擎（0.6.0） ==============================
** 两遍排版：A 实例化（分组段/明细/合计 -> 行实例序列 + 原子单位），B 按行高分页，
** C 逐页渲染（额外元素每页重复、题头仅首页、页头逐页、页脚钉底）。
** 聚合在渲染时按实例作用域现算（每个实例在整份报表里只出现一次，无重复求值）。
** 规则：
**  X1 聚合仅允许 GROUP_HEADER/GROUP_FOOTER/TOTAL 行；{line} 仅 DETAIL；{groupK} 仅分组行
**     且 K-1 <= 行的分组层。违反 -> TK_E_FORMAT + info->badRow/badTrack（DESIGN 模式保留字面）。
**  X2 分组路径解析：opt 覆盖模板；存在分组行而无任何分组路径 -> TK_E_FORMAT（badRow 定位）。
**  X3 全部 [] 路径（明细与聚合）必须同组；条数取该组 count_indexed。
**  X4 孤儿控制：分组头与其后第一条明细同页；分组小计/合计/页脚不跨页；
**     单位高过整页 -> TK_E_PAPER。
**  X5 数字格式：聚合引用字段的声明 fmt（printf 浮点，如 "%.2f"）；无声明默认 "%.2f"；
**     {count} 恒整数。聚合按十进制定点计算（规则 D1~D3，见下），只在输出时舍入一次；
**     除法分母为 0/无有效值 -> 空串 + info->divZero。坏数（非严格十进制、超范围、
**     累加溢出）跳过并计 info->badNumbers，绝不混入合计。
*/

typedef struct RepRun { int32_t start, end; } RepRun;

typedef struct RepInst {          /* 一个行实例 */
    int32_t rowIdx;               /* 行模板下标 */
    int32_t item;                 /* DETAIL：数据下标；其余 -1 */
    int32_t scope0, scope1;       /* 聚合作用域（明细条数区间）；无作用域 -1,-1 */
    int32_t level;                /* 分组行：层；其余 -1 */
} RepInst;

typedef struct RepUnit {          /* 原子输出单位（一组实例一起上页） */
    int32_t first, count;
    int     sticky;               /* 1=分组头：须与下一单位同页起头 */
} RepUnit;

typedef struct RepBuild {
    LayCtx ctx;                   /* 复用缺失统计/截断统计；dl 每页一换 */
    const TkReportLayoutOptions *opt;   /* 呼叫方的 opt（可为 NULL）；DESIGN 语义由 b.design 驱动 */
    const TkElem    *re;
    const TkReport  *rep;
    TkReportInfo    *info;
    int     infoOwned;
    int     design, keepPh;
    int     groupCount;
    const char *groupBy[TK_RGROUP_MAX];      /* 解析后的有效路径（opt 覆盖模板） */
    const char **keys[TK_RGROUP_MAX];        /* keys[L][i]：借用的字段值 */
    RepRun  *runs[TK_RGROUP_MAX];
    int32_t  runCount[TK_RGROUP_MAX];
    char     gbuf[TK_LIM_PATH + 1];          /* 明细组名 */
    int32_t  N;
    TkUnit   flowRight, flowBottom;
    int32_t  pageNo, pageCount;
    int32_t  inst_item, inst_scope0, inst_scope1, curRowLevel;
    RepInst *insts; int32_t instCount, instCap;
    RepUnit *units;  int32_t unitCount, unitCap;
    int32_t *unitPage;                        /* 每单位所在页（1 起） */
    int32_t *rowCell0, *rowCellN;             /* 每行模板的单元格范围（cells 按行升序） */
    TkDisplayList **pages;
    int32_t  errRow, errTrack;                /* X1/X2/X3 定位；-1=无 */
    int      hasErr;
} RepBuild;

/* ---- 行高 ---- */
static TkUnit rep_row_h(const RepBuild *b, int32_t rowIdx) {
    TkUnit h = b->rep->rows[rowIdx].height;
    return h > 0 ? h : b->ctx.cellH;
}
static TkUnit rep_role_h(const RepBuild *b, TkRowRole role) {
    int32_t i;
    TkUnit h = 0;
    for (i = 0; i < b->rep->rowCount; i++) if (b->rep->rows[i].role == role) h += rep_row_h(b, i);
    return h;
}
static TkUnit rep_unit_h(const RepBuild *b, const RepUnit *u) {
    TkUnit h = 0;
    int32_t k;
    for (k = 0; k < u->count; k++) h += rep_row_h(b, b->insts[u->first + k].rowIdx);
    return h;
}

/* ---- 令牌识别 ---- */
typedef enum RepTok {
    RTOK_PATH = 0, RTOK_COUNT, RTOK_LINE, RTOK_PAGE, RTOK_PAGES, RTOK_GROUP,
    RTOK_SUM, RTOK_AVG, RTOK_MIN, RTOK_MAX
} RepTok;

/* 解析 {..} 内的令牌。path 指向令牌内文本（聚合参数或纯路径）。 */
static RepTok rep_token(const char *t, size_t len, const char **path) {
    if (len >= 5 && memcmp(t, "sum:", 4) == 0)    { *path = t + 4; return RTOK_SUM; }
    if (len >= 5 && memcmp(t, "avg:", 4) == 0)    { *path = t + 4; return RTOK_AVG; }
    if (len >= 5 && memcmp(t, "min:", 4) == 0)    { *path = t + 4; return RTOK_MIN; }
    if (len >= 5 && memcmp(t, "max:", 4) == 0)    { *path = t + 4; return RTOK_MAX; }
    if (len == 5 && memcmp(t, "count", 5) == 0)   { *path = NULL; return RTOK_COUNT; }
    if (len == 4 && memcmp(t, "line", 4) == 0)    { *path = NULL; return RTOK_LINE; }
    if (len == 7 && memcmp(t, "page.no", 7) == 0) { *path = NULL; return RTOK_PAGE; }
    if (len == 10 && memcmp(t, "page.count", 10) == 0) { *path = NULL; return RTOK_PAGES; }
    if (len == 6 && memcmp(t, "group", 5) == 0 &&
        t[5] >= '1' && t[5] <= '0' + TK_RGROUP_MAX) { *path = t + 5; return RTOK_GROUP; }
    *path = t;
    return RTOK_PATH;
}
static int rep_is_agg(RepTok k) { return k >= RTOK_SUM && k <= RTOK_MAX; }

/* ============================== 十进制定点聚合（0.6.1） ==============================
** 金额/重量用 double 累加会引入二进制误差（0.268×3 得 0.8039…；2.675 按 %.2f 打成
** 2.67），"两个聚合各自先格式化成字符串再 strtod 相除"更是把误差放大成错误单价
** （净重合计 0.804 先被舍成 0.80，100/0.80=125.00，真实 124.38）。聚合一律十进制定点：
**  D1 严格十进制：[+-]整数部分[.小数部分]（'.' 后至少一位数字），前后可留空白；
**     其余写法（0x10、nan、inf、1e3、"1,5"、".5"、纯空白）都是坏数，计入
**     info->badNumbers，绝不混入合计（防止 hex/nan 静默污染金额）。
**  D2 定点微单位（值×1e6）用 int64 累加；小数第 7 位起四舍五入（对 %.2f 输出无影响）。
**     单值上限 |9.2e12|（吨/元都差 4 个数量级），累加用溢出检查，溢出按坏数处理。
**  D3 只在输出时舍入一次，十进制四舍五入（恰好一半远离零）；除法（均价）与平均
**     直接用【未舍入】的累加值相除（0.804 不再先变成 0.80）；分母为 0 或分母侧
**     一个有效值都没有才计 info->divZero（0.004 的合计不再是 divZero）。
*/
#define REP_DEC_SCALE 6
static const int64_t REP_DEC_POW10[10] = {
    1, 10, 100, 1000, 10000, 100000, 1000000, 10000000, 100000000, 1000000000
};

/* D1 严格解析 -> 微单位。返回 1=成功；0=坏数（调用方计 badNumbers）。 */
static int rep_dec_parse(const char *s, int64_t *out) {
    const char *p = s;
    int neg = 0, nd = 0, fd = 0, roundUp = 0;
    int64_t ip = 0, fr = 0;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '+') p++;
    else if (*p == '-') { neg = 1; p++; }
    while (*p >= '0' && *p <= '9') {
        if (ip > (INT64_MAX - 9) / 10) return 0;                 /* 整数部分超长 */
        ip = ip * 10 + (*p - '0'); nd++; p++;
    }
    if (!nd) return 0;                                           /* 无整数部分（含 hex/nan/"1,5" 等） */
    if (ip > (INT64_MAX - REP_DEC_POW10[REP_DEC_SCALE]) / REP_DEC_POW10[REP_DEC_SCALE])
        return 0;                                                /* 超出定点可表示范围 */
    if (*p == '.') {
        p++;
        if (!(*p >= '0' && *p <= '9')) return 0;                 /* "12." / "12.x" */
        while (*p >= '0' && *p <= '9') {
            if (fd < REP_DEC_SCALE) { fr = fr * 10 + (*p - '0'); fd++; }
            else if (fd == REP_DEC_SCALE) { roundUp = (*p >= '5'); fd++; }   /* 第 7 位决定入 */
            p++;                                                 /* 更低位不影响舍入 */
        }
    }
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '\0') return 0;                                    /* 尾部还有东西：指数/逗号/单位一概拒绝 */
    if (fd > REP_DEC_SCALE) fd = REP_DEC_SCALE;                  /* 第 7 位起只用于舍入，不参与乘权（防 POW10[-1]） */
    ip = ip * REP_DEC_POW10[REP_DEC_SCALE] + fr * REP_DEC_POW10[REP_DEC_SCALE - fd];
    if (roundUp) ip++;
    *out = neg ? -ip : ip;
    return 1;
}

/* D2 溢出检查的累加。返回 1=成功；0=溢出。 */
static int rep_dec_add(int64_t *acc, int64_t v) {
    if (v > 0 && *acc > INT64_MAX - v) return 0;
    if (v < 0 && *acc < INT64_MIN - v) return 0;
    *acc += v;
    return 1;
}

/* |v| 十进制串（自带，避免依赖平台 %lld）。out >= 21 字节。 */
static size_t rep_u64_str(uint64_t v, char *out) {
    char tmp[24];
    size_t n = 0, w = 0;
    do { tmp[n++] = (char)('0' + (int)(v % 10u)); v /= 10u; } while (v);
    while (n) out[w++] = tmp[--n];
    out[w] = '\0';
    return w;
}

/* 整数部分 + prec 位小数（fr < 10^prec，调用方已四舍五入）拼成字符串。 */
static const char *rep_parts_format(int neg, int64_t ip, int64_t fr, int prec, char *out, size_t cap) {
    size_t o = 0;
    if (neg && (ip || fr)) out[o++] = '-';
    o += rep_u64_str((uint64_t)ip, out + o);
    if (prec > 0) {
        size_t k;
        out[o++] = '.';
        for (k = (size_t)prec; k > 0; k--) {                      /* 前导零补齐 */
            out[o + k - 1] = (char)('0' + (int)(fr % 10));
            fr /= 10;
        }
        o += (size_t)prec;
    }
    out[o] = '\0';
    (void)cap;
    return out;
}

/* D3：微单位 -> 输出字符串（prec 0..9，越界收敛到 2/9）。四舍五入恰好一半远离零。 */
static const char *rep_dec_format(int64_t micro, int prec, char *out, size_t cap) {
    int neg = micro < 0;
    uint64_t ma = neg ? (uint64_t)(-(micro + 1)) + 1u : (uint64_t)micro;   /* INT64_MIN 安全 */
    uint64_t ip, fr = 0;
    if (prec < 0) prec = 2;
    if (prec > 9) prec = 9;
    if (prec <= REP_DEC_SCALE) {
        uint64_t div = (uint64_t)REP_DEC_POW10[REP_DEC_SCALE - prec], r;
        ip = ma / div;
        r = ma % div;
        if (2 * r >= div) ip++;                                    /* 2*r < 2*div <= 2e6，不溢出 */
        if (prec > 0) {
            fr = ip % (uint64_t)REP_DEC_POW10[prec];
            ip /= (uint64_t)REP_DEC_POW10[prec];
        }
    } else {                                                       /* prec 7..9：微单位只有 6 位小数，补零 */
        ip = ma / (uint64_t)REP_DEC_POW10[REP_DEC_SCALE];
        fr = (ma % (uint64_t)REP_DEC_POW10[REP_DEC_SCALE]) * (uint64_t)REP_DEC_POW10[prec - REP_DEC_SCALE];
    }
    return rep_parts_format(neg, (int64_t)ip, (int64_t)fr, prec, out, cap);
}

/* D3：精确定点除法 round_half_away(a/b) 的输出字符串。
** a = 分子累加（微单位），b = 分母（微单位或 n×1e6），prec = 输出小数位。
** 逐位长除：整数部分一次除，小数部分逐位 ×10 取商——全程只用 int64 除法与取余，
** 不做大数乘法（b 的上限保证 rem×10 不溢出）。b == 0 或 |b| 超上限返回 NULL。 */
static const char *rep_dec_ratio(int64_t a, int64_t b, int prec, char *out, size_t cap) {
    uint64_t ma, mb, ip, rem, fr = 0;
    int neg, k;
    if (prec < 0) prec = 2;
    if (prec > 9) prec = 9;
    if (b == 0) return NULL;
    mb = b < 0 ? (uint64_t)(-(b + 1)) + 1u : (uint64_t)b;
    if (mb > (uint64_t)INT64_MAX / 10u) return NULL;                /* 分母太大：rem*10 会溢出，按超范围处理 */
    neg = (a < 0) != (b < 0);
    ma = a < 0 ? (uint64_t)(-(a + 1)) + 1u : (uint64_t)a;
    ip = ma / mb;
    rem = ma % mb;
    for (k = 0; k < prec; k++) {                                   /* 小数部分逐位长除 */
        rem *= 10;
        fr = fr * 10 + rem / mb;
        rem %= mb;
    }
    if (prec == 0) {                                               /* 整数输出：看下一位 */
        rem *= 10;
        if (rem / mb >= 5) ip++;
    } else if (2 * rem >= mb) {                                    /* 恰一半：远离零（rem < mb，2*rem 不溢出） */
        fr++;
        if (fr >= (uint64_t)REP_DEC_POW10[prec]) { fr = 0; ip++; }
    }
    return rep_parts_format(neg, (int64_t)ip, (int64_t)fr, prec, out, cap);
}

typedef struct RepAgg {
    int64_t sum;                 /* 微单位累加 */
    int64_t mn, mx;
    int32_t n;                   /* 有效值个数 */
    int     have, ovf;
} RepAgg;

/* 聚合参数在字段声明里的浮点精度；无/不合规声明取 2（"%.2f"）。 */
static int rep_fmt_prec(const TkTemplate *t, const char *path) {
    int32_t i;
    const char *fmt = NULL;
    for (i = 0; i < t->declCount; i++)
        if (strcmp(t->decls[i].name, path) == 0) { fmt = t->decls[i].fmt; break; }
    if (!fmt || fmt[0] != '%') return 2;
    {
        int prec = 2;
        const char *p = fmt + 1;
        if (*p == '.') { p++; if (*p >= '0' && *p <= '9') { prec = *p - '0'; p++; } }
        if (*p != 'f' || p[1] != '\0' || prec > 9) return 2;
        return prec;
    }
}

/* 绑定 "a[].b" -> "a[i].b" 后取值；无 [] 原样取。 */
static const char *rep_value_at(LayCtx *c, const char *path, int32_t idx) {
    if (strstr(path, "[]")) {
        if (tkI_path_bind(path, idx, c->phBuf, TK_LIM_PATH + 8) != TK_OK) return NULL;
        return c->fields ? tk_fields_get(c->fields, c->phBuf) : NULL;
    }
    return c->fields ? tk_fields_get(c->fields, path) : NULL;
}

static void rep_note_missing_tmpl(LayCtx *c, const char *path) {
    c->info.missingFields++;
    lay_note_missing(c, path);
}

/* 扫描作用域填 RepAgg（严格十进制；坏数/溢出计 info->badNumbers）。 */
static void rep_agg_fill(RepBuild *b, const char *path, RepAgg *a) {
    LayCtx *c = &b->ctx;
    int32_t i;
    int seen = 0;
    memset(a, 0, sizeof *a);
    for (i = b->inst_scope0; i < b->inst_scope1 && i < b->N; i++) {
        const char *v = rep_value_at(c, path, i);
        int64_t d;
        if (v && *v) {
            seen = 1;
            if (!rep_dec_parse(v, &d)) { b->info->badNumbers++; continue; }
            if (!rep_dec_add(&a->sum, d)) { a->ovf = 1; b->info->badNumbers++; continue; }
            if (!a->have) { a->mn = a->mx = d; a->have = 1; }
            else {
                if (d < a->mn) a->mn = d;
                if (d > a->mx) a->mx = d;
            }
            a->n++;
        }
    }
    if (a->n == 0 && !seen && b->inst_scope1 > b->inst_scope0)
        rep_note_missing_tmpl(c, path);   /* 作用域非空却一个值都没取到：路径多半不存在 */
}

/* 求一次聚合（含 count）。out 至少 64 字节。 */
static const char *rep_aggregate(RepBuild *b, RepTok kind, const char *path, char *out) {
    RepAgg a;
    int prec;
    out[0] = '\0';
    if (kind == RTOK_COUNT) { sprintf(out, "%d", (int)(b->inst_scope1 - b->inst_scope0)); return out; }
    rep_agg_fill(b, path, &a);
    if (a.n == 0) return out;                              /* 空数据/空组/全坏数：输出空串 */
    if (a.ovf) { b->info->badNumbers++; return out; }     /* 累加溢出：数值已不可信，不出数 */
    prec = rep_fmt_prec(b->ctx.tpl, path);
    switch (kind) {
    case RTOK_SUM: return rep_dec_format(a.sum, prec, out, 64);
    case RTOK_AVG: return rep_dec_ratio(a.sum, (int64_t)a.n * REP_DEC_POW10[REP_DEC_SCALE], prec, out, 64);
    case RTOK_MIN: return rep_dec_format(a.mn, prec, out, 64);
    default:       return rep_dec_format(a.mx, prec, out, 64);
    }
}

/* 两聚合相除（均价）。D3：用【未舍入】的累加值相除，只在输出时舍入一次。
** 分母为 0、分母侧无有效值、或分母超范围 -> 空串 + info->divZero。 */
static const char *rep_aggregate_div(RepBuild *b, RepTok k1, const char *p1, RepTok k2, const char *p2,
                                     char *out, char *bufL, char *bufR) {
    RepAgg A, B;
    const char *rv;
    int prec;
    out[0] = '\0';
    bufL[0] = bufR[0] = '\0';
    rep_agg_fill(b, p1, &A);
    rep_agg_fill(b, p2, &B);
    if (B.n == 0) {                                        /* 分母侧一个有效值都没有 */
        if (B.sum == 0 && b->inst_scope1 > b->inst_scope0) b->info->divZero++;
        return out;
    }
    if (A.n == 0 || A.ovf || B.ovf) return out;            /* 分子空/溢出：不出数（坏数已在 fill 计数） */
    if (B.sum == 0) { b->info->divZero++; return out; }    /* 有效值但合计恰为 0：真除零 */
    prec = rep_fmt_prec(b->ctx.tpl, p1);
    rv = rep_dec_ratio(A.sum, B.sum, prec, out, 64);
    if (!rv) { b->info->badNumbers++; out[0] = '\0'; }     /* 分母超范围 */
    (void)k1; (void)k2; (void)bufL; (void)bufR;
    return out;
}

/* 分组键值：keys[K-1][scope0]（借用字段值；无则空串）。 */
static const char *rep_group_key(RepBuild *b, int levelChar) {
    int L = levelChar - '1';
    if (L < 0 || L >= b->groupCount || b->inst_scope0 < 0) return "";
    if (b->keys[L] && b->inst_scope0 < b->N && b->keys[L][b->inst_scope0])
        return b->keys[L][b->inst_scope0];
    return "";
}

/* ---- 单元格内容展开 ---- */
typedef struct RepOut { char *p; size_t len, cap; int oom; } RepOut;

static void ro_put(RepOut *o, const char *s, size_t n) {
    if (o->oom) return;
    if (o->len + n + 1 > o->cap) {
        size_t nc = o->cap ? o->cap : 64;
        char *np;
        while (nc < o->len + n + 1) nc *= 2;
        np = (char *)tkI_realloc(o->p, nc);
        if (!np) { o->oom = 1; return; }
        o->p = np; o->cap = nc;
    }
    memcpy(o->p + o->len, s, n); o->len += n; o->p[o->len] = '\0';
}

/* 单个 {..} 令牌求值。非法角色置 *err=1（非设计模式）。 */
static void rep_emit_token(RepBuild *b, const char *t, size_t len, RepOut *o, TkRowRole role, int *err) {
    LayCtx *c = &b->ctx;
    const char *path, *v;
    RepTok k = rep_token(t, len, &path);
    char buf[64], pb[TK_LIM_PATH + 8];
    if (b->design && k != RTOK_PATH) {           /* 设计模式：非纯路径令牌保留字面 */
        char tmp[TK_LIM_PATH + 4];
        tmp[0] = '{';
        if (len > TK_LIM_PATH) len = TK_LIM_PATH;
        memcpy(tmp + 1, t, len); tmp[len + 1] = '}'; tmp[len + 2] = '\0';
        ro_put(o, tmp, strlen(tmp));
        return;
    }
    switch (k) {
    case RTOK_COUNT: case RTOK_SUM: case RTOK_AVG: case RTOK_MIN: case RTOK_MAX:
        if (role != TK_ROLE_GROUP_HEADER && role != TK_ROLE_GROUP_FOOTER && role != TK_ROLE_TOTAL) { *err = 1; return; }
        v = rep_aggregate(b, k, path, buf);
        ro_put(o, v, strlen(v));
        return;
    case RTOK_LINE:
        if (role != TK_ROLE_DETAIL) { *err = 1; return; }
        sprintf(buf, "%d", (int)(b->inst_item + 1));
        ro_put(o, buf, strlen(buf));
        return;
    case RTOK_PAGE:
        sprintf(buf, "%d", (int)b->pageNo);
        ro_put(o, buf, strlen(buf));
        return;
    case RTOK_PAGES:
        sprintf(buf, "%d", (int)b->pageCount);
        ro_put(o, buf, strlen(buf));
        return;
    case RTOK_GROUP:
        if ((role != TK_ROLE_GROUP_HEADER && role != TK_ROLE_GROUP_FOOTER) || path[0] - '1' > b->curRowLevel) { *err = 1; return; }
        v = rep_group_key(b, path[0]);
        ro_put(o, v, strlen(v));
        return;
    default:                                    /* RTOK_PATH */
        if (strstr(path, "[]")) {
            int32_t idx = b->inst_item >= 0 ? b->inst_item : 0;
            if (tkI_path_bind(path, idx, pb, sizeof pb) != TK_OK) { *err = 1; return; }
            v = lay_value(c, pb);
        } else {
            v = lay_value(c, path);
        }
        ro_put(o, v, strlen(v));
        return;
    }
}

/* 展开单元格内容。*out 归调用方 tkI_free；非法令牌置 *err=1。 */
static TkResult rep_expand_cell(RepBuild *b, const char *t, TkRowRole role, int *err, char **out) {
    RepOut o;
    size_t i = 0, n = strlen(t);
    int localErr = 0;
    memset(&o, 0, sizeof o);
    *out = NULL;
    while (i < n) {
        if (t[i] == '{' && i + 1 < n && t[i + 1] == '{') { ro_put(&o, "{", 1); i += 2; continue; }
        if (t[i] == '}' && i + 1 < n && t[i + 1] == '}') { ro_put(&o, "}", 1); i += 2; continue; }
        if (t[i] == '{') {
            size_t j = i + 1, len;
            char tok[TK_LIM_PATH + 1];
            while (j < n && t[j] != '}') {
                unsigned char ch = (unsigned char)t[j];
                if (ch == '{' || ch <= 0x20 || ch == 0x7F) break;
                j++;
            }
            if (j >= n || j == i + 1) { ro_put(&o, "{", 1); i++; continue; }
            len = j - i - 1;
            if (len > TK_LIM_PATH) { ro_put(&o, "{", 1); i++; continue; }
            memcpy(tok, t + i + 1, len); tok[len] = '\0';
            /* 聚合相除：{agg:a}/{agg:b} */
            {
                const char *p1, *p2;
                RepTok k1 = rep_token(tok, len, &p1);
                if (rep_is_agg(k1) && t[j + 1] == '/' && t[j + 2] == '{') {
                    size_t k2s = j + 3, k2e = k2s;
                    char tok2[TK_LIM_PATH + 1];
                    RepTok k2;
                    while (k2e < n && t[k2e] != '}' && (unsigned char)t[k2e] > 0x20 && t[k2e] != '{') k2e++;
                    if (k2e < n && t[k2e] == '}' && k2e > k2s && k2e - k2s <= TK_LIM_PATH) {
                        memcpy(tok2, t + k2s, k2e - k2s); tok2[k2e - k2s] = '\0';
                        k2 = rep_token(tok2, k2e - k2s, &p2);
                        if (rep_is_agg(k2)) {
                            char outb[64], bl[64], br[64];
                            const char *rv;
                            if (b->design) {
                                ro_put(&o, t + i, k2e + 1 - i);
                                i = k2e + 1;
                                continue;
                            }
                            if (role != TK_ROLE_GROUP_HEADER && role != TK_ROLE_GROUP_FOOTER &&
                                role != TK_ROLE_TOTAL) localErr = 1;
                            else {
                                rv = rep_aggregate_div(b, k1, p1, k2, p2, outb, bl, br);
                                ro_put(&o, rv, strlen(rv));
                            }
                            i = k2e + 1;
                            continue;
                        }
                    }
                }
            }
            rep_emit_token(b, tok, len, &o, role, &localErr);
            i = j + 1;
            continue;
        }
        ro_put(&o, t + i, 1);
        i++;
    }
    if (o.oom) { tkI_free(o.p); return TK_E_NOMEM; }
    if (!o.p) { o.p = tkI_strdup(""); if (!o.p) return TK_E_NOMEM; }
    *out = o.p;
    if (err) *err = localErr;
    return TK_OK;
}

/* ---- 渲染一行实例 ---- */
static TkResult rep_render_inst(RepBuild *b, const RepInst *inst, TkUnit yTop, TkUnit *outBottom) {
    LayCtx *c = &b->ctx;
    const TkRRowRec *row = &b->rep->rows[inst->rowIdx];
    TkUnit rowH = rep_row_h(b, inst->rowIdx);
    int32_t k, k0, k1;
    TkUnit y0 = yTop, y1 = yTop + rowH;
    TkResult r = TK_OK;
    b->inst_item = inst->item;
    b->inst_scope0 = inst->scope0; b->inst_scope1 = inst->scope1;
    b->curRowLevel = inst->level;
    k0 = b->rowCell0[inst->rowIdx]; k1 = k0 + b->rowCellN[inst->rowIdx];
    for (k = k0; r == TK_OK && k < k1; k++) {
        const TkRCellRec *rc = &b->rep->cells[k];
        char *expanded = NULL;
        int err = 0;
        TkUnit x = b->re->rect.left, w = 0, pad;
        int32_t t;
        for (t = 0; t < rc->track; t++) x += b->rep->trackW[t];
        for (t = 0; t < rc->colSpan; t++) {
            int32_t ti = rc->track + t;
            w += b->rep->trackW[ti < b->rep->trackCount ? ti : b->rep->trackCount - 1];
        }
        if (x + w > b->flowRight) w = b->flowRight > x ? b->flowRight - x : 0;
        if (rc->border && lay_black(rc->color)) {           /* 边框 */
            TkElem le;
            TkUnit pen = rc->borderPen ? rc->borderPen : (b->rep->pen ? b->rep->pen : 20);
            memset(&le, 0, sizeof le);
            le.type = TK_ELEM_LINE; le.id = b->re->id; le.color = rc->color; le.penWidth = pen;
            if (rc->border & TK_RB_TOP)    r = lay_push_line(c, &le, x, y0, x + w, y0);
            if (r == TK_OK && (rc->border & TK_RB_BOTTOM)) r = lay_push_line(c, &le, x, y1, x + w, y1);
            if (r == TK_OK && (rc->border & TK_RB_LEFT))   r = lay_push_line(c, &le, x, y0, x, y1);
            if (r == TK_OK && (rc->border & TK_RB_RIGHT))  r = lay_push_line(c, &le, x + w, y0, x + w, y1);
            if (r != TK_OK) return r;
        }
        if (!rc->text || !*rc->text) continue;
        r = rep_expand_cell(b, rc->text, row->role, &err, &expanded);
        if (r != TK_OK) return r;
        if (err) {
            tkI_free(expanded);
            if (!b->hasErr) { b->hasErr = 1; b->errRow = inst->rowIdx; b->errTrack = rc->track; }
            continue;
        }
        if (expanded && *expanded) {
            TkElem ce;
            TkUnit top;
            int32_t avail;
            pad = rc->border ? (rc->borderPen ? rc->borderPen : (b->rep->pen ? b->rep->pen : 20)) : 0;
            avail = (int32_t)(((int64_t)w - 2 * (int64_t)pad) / c->cellW);
            memset(&ce, 0, sizeof ce);
            ce.type = TK_ELEM_TEXT; ce.id = b->re->id;
            ce.fontFace = rc->fontFace; ce.fontHeight = rc->fontHeight; ce.fontWeight = rc->fontWeight;
            ce.color = rc->color; ce.scale = rc->scale;
            top = y0 + (rowH > c->cellH ? (rowH - c->cellH) / 2 : 0);
            if (avail < 1) {
                if (tkI_text_cells(expanded, strlen(expanded)) > 0) lay_note_trunc(c, &ce);
            } else {
                r = lay_text(c, &ce, expanded, x + pad, top, avail, rc->overflow, rc->align, rc->scale);
            }
        }
        tkI_free(expanded);
    }
    if (outBottom) *outBottom = y1;
    return r;
}

/* ---- Pass A ---- */
static TkResult rep_push_inst(RepBuild *b, int32_t rowIdx, int32_t item, int32_t s0, int32_t s1, int32_t level) {
    void *arr;
    TkResult r;
    if (b->instCount >= b->instCap) {
        arr = b->insts;
        r = tkI_grow(&arr, &b->instCap, b->instCount + 1, sizeof(RepInst));
        if (r != TK_OK) return r;
        b->insts = (RepInst *)arr;
    }
    b->insts[b->instCount].rowIdx = rowIdx;
    b->insts[b->instCount].item = item;
    b->insts[b->instCount].scope0 = s0;
    b->insts[b->instCount].scope1 = s1;
    b->insts[b->instCount].level = level;
    b->instCount++;
    return TK_OK;
}
static TkResult rep_push_unit(RepBuild *b, int32_t first, int32_t count, int sticky) {
    void *arr;
    TkResult r;
    if (count <= 0) return TK_OK;
    if (b->unitCount >= b->unitCap) {
        arr = b->units;
        r = tkI_grow(&arr, &b->unitCap, b->unitCount + 1, sizeof(RepUnit));
        if (r != TK_OK) return r;
        b->units = (RepUnit *)arr;
    }
    b->units[b->unitCount].first = first;
    b->units[b->unitCount].count = count;
    b->units[b->unitCount].sticky = sticky;
    b->unitCount++;
    return TK_OK;
}
/* role 的全部行模板 -> 实例 + 一个单位 */
static TkResult rep_emit_role(RepBuild *b, TkRowRole role, int32_t item, int32_t s0, int32_t s1, int32_t level, int sticky) {
    int32_t i, first = b->instCount;
    TkResult r;
    for (i = 0; i < b->rep->rowCount; i++)
        if (b->rep->rows[i].role == role) {
            r = rep_push_inst(b, i, item, s0, s1, level);
            if (r != TK_OK) return r;
        }
    return rep_push_unit(b, first, b->instCount - first, sticky);
}

/* 令牌预检（X1/X2）。返回 1=有错（已定位）。 */
static int rep_prescan(RepBuild *b) {
    int32_t rIdx, k;
    int haveGroupRows = 0;
    if (b->design) return 0;
    for (rIdx = 0; rIdx < b->rep->rowCount; rIdx++) {
        TkRowRole role = b->rep->rows[rIdx].role;
        if (role == TK_ROLE_GROUP_HEADER || role == TK_ROLE_GROUP_FOOTER) haveGroupRows = 1;
        if ((role == TK_ROLE_GROUP_HEADER || role == TK_ROLE_GROUP_FOOTER) && b->rep->rows[rIdx].groupLevel >= b->groupCount) {
            b->errRow = rIdx; b->errTrack = -1; b->hasErr = 1;
            return 1;
        }
        for (k = b->rowCell0[rIdx]; k < b->rowCell0[rIdx] + b->rowCellN[rIdx]; k++) {
            const TkRCellRec *rc = &b->rep->cells[k];
            const char *t = rc->text;
            size_t i, n;
            if (!t) continue;
            n = strlen(t);
            for (i = 0; i + 1 < n; i++) {
                if (t[i] != '{' || t[i + 1] == '{') continue;
                {
                    size_t j = i + 1;
                    const char *p;
                    RepTok tk;
                    while (j < n && t[j] != '}') j++;
                    if (j >= n) break;
                    if (j == i + 1) { i = j; continue; }
                    tk = rep_token(t + i + 1, j - i - 1, &p);
                    if ((rep_is_agg(tk) || tk == RTOK_COUNT) &&
                        role != TK_ROLE_GROUP_HEADER && role != TK_ROLE_GROUP_FOOTER && role != TK_ROLE_TOTAL) {
                        b->errRow = rIdx; b->errTrack = rc->track; b->hasErr = 1;
                        return 1;
                    }
                    if (tk == RTOK_LINE && role != TK_ROLE_DETAIL) {
                        b->errRow = rIdx; b->errTrack = rc->track; b->hasErr = 1;
                        return 1;
                    }
                    if (tk == RTOK_GROUP &&
                        ((role != TK_ROLE_GROUP_HEADER && role != TK_ROLE_GROUP_FOOTER) || p[0] - '1' > b->rep->rows[rIdx].groupLevel)) {
                        b->errRow = rIdx; b->errTrack = rc->track; b->hasErr = 1;
                        return 1;
                    }
                    i = j;
                }
            }
        }
    }
    if (haveGroupRows && b->groupCount == 0) {
        for (rIdx = 0; rIdx < b->rep->rowCount; rIdx++) {
            TkRowRole role = b->rep->rows[rIdx].role;
            if (role == TK_ROLE_GROUP_HEADER || role == TK_ROLE_GROUP_FOOTER) {
                b->errRow = rIdx; b->errTrack = -1; b->hasErr = 1;
                return 1;
            }
        }
    }
    return 0;
}

static TkResult rep_build_runs(RepBuild *b) {
    int32_t L, i;
    b->groupCount = 0;
    for (L = 0; L < TK_RGROUP_MAX; L++) {
        if (!b->groupBy[L] || !*b->groupBy[L]) break;
        b->groupCount = L + 1;
    }
    if (b->groupCount == 0) return TK_OK;
    for (L = 0; L < b->groupCount; L++) {
        const char *p = b->groupBy[L];
        b->keys[L] = (const char **)tkI_calloc((size_t)(b->N > 0 ? b->N : 1), sizeof(const char *));
        b->runs[L] = (RepRun *)tkI_calloc((size_t)(b->N > 0 ? b->N : 1), sizeof(RepRun));
        if (!b->keys[L] || !b->runs[L]) return TK_E_NOMEM;
        b->runCount[L] = 0;
        for (i = 0; i < b->N; i++) {
            const char *v = rep_value_at(&b->ctx, p, i);
            int newRun = 0;
            if (!v) { v = ""; rep_note_missing_tmpl(&b->ctx, p); }
            b->keys[L][i] = v;
            if (i == 0) newRun = 1;
            else {
                const char *prev = b->keys[L][i - 1] ? b->keys[L][i - 1] : "";
                if (strcmp(prev, v) != 0) newRun = 1;
                if (L > 0) {                                  /* 上层开新段则本层也开 */
                    int32_t u = b->runCount[L - 1] - 1;
                    if (u >= 0 && b->runs[L - 1][u].start == i) newRun = 1;
                }
            }
            if (newRun) {
                b->runs[L][b->runCount[L]].start = i;
                b->runs[L][b->runCount[L]].end = i + 1;
                b->runCount[L]++;
            } else {
                b->runs[L][b->runCount[L] - 1].end = i + 1;
            }
        }
    }
    return TK_OK;
}

/* ---- Pass B：分页 ---- */
static TkResult rep_paginate(RepBuild *b) {
    int32_t u, page = 1;
    TkUnit budget = b->flowBottom - b->re->rect.top;
    TkUnit used, titleH = rep_role_h(b, TK_ROLE_TITLE), headerH = rep_role_h(b, TK_ROLE_PAGE_HEADER),
           footerH = rep_role_h(b, TK_ROLE_PAGE_FOOTER);
    if (budget <= 0) return TK_E_PAPER;
    if (headerH + footerH > budget || titleH + headerH + footerH > budget) return TK_E_PAPER;
    b->unitPage = (int32_t *)tkI_calloc((size_t)(b->unitCount > 0 ? b->unitCount : 1), sizeof(int32_t));
    if (!b->unitPage) return TK_E_NOMEM;
    used = titleH + headerH;
    for (u = 0; u < b->unitCount; u++) {
        TkUnit h = rep_unit_h(b, &b->units[u]);
        TkUnit need = h + footerH;
        if (b->units[u].sticky && u + 1 < b->unitCount)
            need += rep_unit_h(b, &b->units[u + 1]);          /* 分组头与下一条明细同页 */
        if (used + need > budget) {
            page++;
            used = headerH;
            if (used + h + footerH > budget) return TK_E_PAPER;
        }
        b->unitPage[u] = page;
        used += h;
    }
    b->pageCount = page;
    return TK_OK;
}

/* ---- Pass C：渲染一页 ---- */
static TkResult rep_render_page(RepBuild *b, int32_t page) {
    LayCtx *c = &b->ctx;
    TkDisplayList *dl = NULL;
    TkUnit y, footerH, usedTop;
    int32_t u, k;
    TkResult r;
    TkLayoutOptions lopt;
    b->pageNo = page;
    r = tkI_dl_new(c->tpl->paperW, c->tpl->paperH, &dl);
    if (r != TK_OK) return r;
    c->dl = dl;
    memset(&lopt, 0, sizeof lopt);
    lopt.pageNo = page; lopt.copyIndex = 1;
    lopt.flags = b->keepPh ? TK_LAYOUT_KEEP_PLACEHOLDER : 0;
    c->opt = &lopt;
    r = lay_pass_images(c);                                  /* 额外元素（每页重复） */
    if (r == TK_OK) r = lay_pass_tablelines(c);
    if (r == TK_OK) r = lay_pass_lines(c);
    y = b->re->rect.top;
    if (page == 1)                                           /* 题头：仅首页 */
        for (k = 0; r == TK_OK && k < b->rep->rowCount; k++)
            if (b->rep->rows[k].role == TK_ROLE_TITLE) {
                RepInst it; memset(&it, 0, sizeof it); it.rowIdx = k;
                r = rep_render_inst(b, &it, y, &y);
            }
    for (k = 0; r == TK_OK && k < b->rep->rowCount; k++)     /* 页头：逐页重复 */
        if (b->rep->rows[k].role == TK_ROLE_PAGE_HEADER) {
            RepInst it; memset(&it, 0, sizeof it); it.rowIdx = k;
            r = rep_render_inst(b, &it, y, &y);
        }
    usedTop = y;
    for (u = 0; r == TK_OK && u < b->unitCount; u++) {       /* 内容单位 */
        if (b->unitPage[u] != page) continue;
        for (k = 0; k < b->units[u].count; k++) {
            r = rep_render_inst(b, &b->insts[b->units[u].first + k], y, &y);
            if (r != TK_OK) break;
        }
    }
    footerH = rep_role_h(b, TK_ROLE_PAGE_FOOTER);            /* 页脚：钉底 */
    if (r == TK_OK && footerH > 0) {
        y = b->flowBottom - footerH;
        if (y < usedTop) y = usedTop;
        for (k = 0; r == TK_OK && k < b->rep->rowCount; k++)
            if (b->rep->rows[k].role == TK_ROLE_PAGE_FOOTER) {
                RepInst it; memset(&it, 0, sizeof it); it.rowIdx = k;
                r = rep_render_inst(b, &it, y, &y);
            }
    }
    if (r == TK_OK) r = lay_pass_text(c);                    /* 报表之外的文字元素 */
    c->opt = NULL;
    if (r != TK_OK) { tk_dl_free(dl); c->dl = NULL; return r; }
    b->pages[page - 1] = dl;
    return TK_OK;
}

/* ---- 报表页容器 ---- */
void tk_report_pages_free(TkReportPages *pg) {
    int32_t i;
    if (!pg) return;
    for (i = 0; i < pg->count; i++) tk_dl_free(pg->pages[i]);
    tkI_free(pg->pages);
    tkI_free(pg);
}
int32_t tk_report_pages_count(const TkReportPages *pg) { return pg ? pg->count : 0; }
const TkDisplayList *tk_report_pages_at(const TkReportPages *pg, int32_t page) {
    if (!pg || page < 1 || page > pg->count) return NULL;
    return pg->pages[page - 1];
}

static void rep_cleanup(RepBuild *b, char *groupOwned) {
    int32_t i, L;
    for (i = 0; i < b->pageCount && b->pages; i++) tk_dl_free(b->pages[i]);
    tkI_free(b->pages); b->pages = NULL;
    tkI_free(b->unitPage); tkI_free(b->insts); tkI_free(b->units);
    tkI_free(b->rowCell0); tkI_free(b->rowCellN);
    for (L = 0; L < TK_RGROUP_MAX; L++) { tkI_free(b->keys[L]); tkI_free(b->runs[L]); }
    for (i = 0; i < b->ctx.seenCount; i++) tkI_free(b->ctx.seen[i]);
    tkI_free(b->ctx.seen);
    tkI_free(groupOwned);
    if (b->infoOwned) tkI_free(b->info);
}

TkResult tk_report_layout(const TkTemplate *tpl, const TkFieldSet *fields,
                          const TkReportLayoutOptions *opt,
                          TkReportPages **out, TkReportInfo *info) {
    RepBuild b;
    const TkElem *re = NULL;
    int32_t i, L;
    TkResult r = TK_OK;
    char *groupOwned = NULL;
    if (out) *out = NULL;
    if (info) memset(info, 0, sizeof *info);
    if (!tpl || !out) return TK_E_INVALID_ARG;
    for (i = 0; i < tpl->elemCount; i++)
        if (tpl->elems[i].type == TK_ELEM_REPORT) { re = &tpl->elems[i]; break; }
    if (!re || !re->report) return TK_E_NOTFOUND;
    if (re->rect.bottom != 0 && re->rect.bottom <= re->rect.top) return TK_E_PAPER;

    memset(&b, 0, sizeof b);
    b.ctx.tpl = tpl; b.ctx.fields = fields;
    b.ctx.cellW = tk_grid_cell_w(&tpl->grid); b.ctx.cellH = tk_grid_cell_h(&tpl->grid);
    b.opt = opt; b.re = re; b.rep = re->report;
    b.info = info ? info : (TkReportInfo *)tkI_calloc(1, sizeof(TkReportInfo));
    if (!b.info) return TK_E_NOMEM;
    b.infoOwned = (info == NULL);
    b.design = opt ? (opt->flags & TK_RLAYOUT_DESIGN) != 0 : 0;
    b.keepPh = b.design || (opt && (opt->flags & TK_RLAYOUT_KEEP_PLACEHOLDER));
    b.flowRight = re->rect.right > re->rect.left ? re->rect.right : tpl->paperW;
    b.flowBottom = re->rect.bottom > re->rect.top ? re->rect.bottom : tpl->paperH;
    b.errRow = b.errTrack = -1;
    if (info) { info->badRow = info->badTrack = -1; }

    /* 分组路径：opt 覆盖模板 */
    for (L = 0; L < TK_RGROUP_MAX; L++) {
        const char *p = opt ? opt->groupBy[L] : NULL;
        if (!p || !*p) p = b.rep->groupBy[L];
        b.groupBy[L] = p;
    }
    /* X3：扫描全部令牌的 [] 组，必须一致 */
    {
        int32_t rIdx, k;
        int haveGroup = 0;
        for (rIdx = 0; rIdx < b.rep->rowCount && !b.hasErr; rIdx++) {
            for (k = 0; k < b.rep->cellCount; k++) {
                const TkRCellRec *rc = &b.rep->cells[k];
                const char *t = rc->text;
                size_t j, n;
                if (rc->row != rIdx || !t) continue;
                n = strlen(t);
                for (j = 0; j + 1 < n; j++) {
                    if (t[j] == '{' && t[j + 1] != '{') {
                        size_t e = j + 1;
                        const char *pp;
                        RepTok tk;
                        while (e < n && t[e] != '}') e++;
                        if (e >= n) break;
                        if (e == j + 1) continue;
                        tk = rep_token(t + j + 1, e - j - 1, &pp);
                        if (tk == RTOK_GROUP) continue;
                        {
                            char g2[TK_LIM_PATH + 1], pbuf[TK_LIM_PATH + 1];
                            size_t gl = 0;
                            if (pp) {                       /* pp 指向令牌内文本：按令牌结束位置 t+e 截断后再找 [] 组 */
                                size_t pl = (size_t)((t + e) - pp);
                                if (pl <= TK_LIM_PATH) {
                                    memcpy(pbuf, pp, pl); pbuf[pl] = '\0';
                                    gl = tkI_path_group(pbuf, g2, sizeof g2);
                                }
                            }
                            if (gl) {
                                if (!haveGroup) { strcpy(b.gbuf, g2); haveGroup = 1; }
                                else if (strcmp(b.gbuf, g2) != 0) {
                                    b.errRow = rIdx; b.errTrack = rc->track; b.hasErr = 1;
                                    break;
                                }
                            }
                        }
                        j = e;
                    }
                }
                if (b.hasErr) break;
            }
        }
        if (b.hasErr) { r = TK_E_FORMAT; goto fail; }
        if (haveGroup) {
            groupOwned = tkI_strdup(b.gbuf);
            if (!groupOwned) { r = TK_E_NOMEM; goto fail; }
            b.N = tk_fields_count_indexed(fields, groupOwned);
        } else b.N = 0;
        if (b.N > TK_LIM_ITEMS) { r = TK_E_LIMIT; goto fail; }
        if (b.design && b.N == 0) b.N = 1;
        b.info->detailTotal = b.N;
    }
    r = rep_build_runs(&b);
    if (r != TK_OK) goto fail;
    b.info->groupRuns = 0;
    for (L = 0; L < b.groupCount; L++) b.info->groupRuns += b.runCount[L];
    /* 每行单元格范围 */
    b.rowCell0 = (int32_t *)tkI_calloc((size_t)(b.rep->rowCount > 0 ? b.rep->rowCount : 1), sizeof(int32_t));
    b.rowCellN = (int32_t *)tkI_calloc((size_t)(b.rep->rowCount > 0 ? b.rep->rowCount : 1), sizeof(int32_t));
    if (!b.rowCell0 || !b.rowCellN) { r = TK_E_NOMEM; goto fail; }
    for (i = 0; i < b.rep->rowCount; i++) { b.rowCell0[i] = b.rep->cellCount; b.rowCellN[i] = 0; }
    for (i = 0; i < b.rep->cellCount; i++) {
        int32_t rr = b.rep->cells[i].row;
        if (rr < 0 || rr >= b.rep->rowCount) continue;
        if (b.rowCellN[rr] == 0) b.rowCell0[rr] = i;
        b.rowCellN[rr]++;
    }
    if (rep_prescan(&b)) { r = TK_E_FORMAT; goto fail; }
    /* Pass A：实例与单位 */
    {
        int32_t item;
        int32_t curRun[TK_RGROUP_MAX];
        for (L = 0; L < TK_RGROUP_MAX; L++) curRun[L] = 0;
        /* 题头/页头/页脚不进单位：渲染页时直接处理（题头仅首页、页头逐页、页脚钉底），
           分页的固定开销由 rep_paginate 的 titleH/headerH/footerH 单独计入。 */
        for (item = 0; r == TK_OK && item < b.N; item++) {
            int32_t rr, first;
            int openAtItem = 0;
            for (L = 0; L < b.groupCount; L++) {
                while (curRun[L] < b.runCount[L] && item >= b.runs[L][curRun[L]].end) curRun[L]++;
                if (curRun[L] < b.runCount[L] && b.runs[L][curRun[L]].start == item) openAtItem = 1;
            }
            if (openAtItem) {                                /* GOPEN：所有在 item 开段的层（外层在前） */
                first = b.instCount;
                for (L = 0; L < b.groupCount; L++) {
                    if (curRun[L] >= b.runCount[L] || item < b.runs[L][curRun[L]].start ||
                        item >= b.runs[L][curRun[L]].end) continue;
                    for (rr = 0; rr < b.rep->rowCount; rr++)
                        if (b.rep->rows[rr].role == TK_ROLE_GROUP_HEADER && b.rep->rows[rr].groupLevel == L) {
                            r = rep_push_inst(&b, rr, item, b.runs[L][curRun[L]].start, b.runs[L][curRun[L]].end, L);
                            if (r != TK_OK) goto fail;
                        }
                }
                r = rep_push_unit(&b, first, b.instCount - first, 1);
                if (r != TK_OK) goto fail;
            }
            first = b.instCount;                            /* DETAIL */
            for (rr = 0; rr < b.rep->rowCount; rr++)
                if (b.rep->rows[rr].role == TK_ROLE_DETAIL) {
                    r = rep_push_inst(&b, rr, item, item, item + 1, -1);
                    if (r != TK_OK) goto fail;
                }
            r = rep_push_unit(&b, first, b.instCount - first, 0);
            if (r != TK_OK) goto fail;
            first = b.instCount;                            /* GCLOSE：内层到外层，一个单位 */
            for (L = b.groupCount - 1; L >= 0; L--) {
                if (curRun[L] < b.runCount[L] && b.runs[L][curRun[L]].end == item + 1) {
                    for (rr = 0; rr < b.rep->rowCount; rr++)
                        if (b.rep->rows[rr].role == TK_ROLE_GROUP_FOOTER && b.rep->rows[rr].groupLevel == L) {
                            r = rep_push_inst(&b, rr, item, b.runs[L][curRun[L]].start, b.runs[L][curRun[L]].end, L);
                            if (r != TK_OK) goto fail;
                        }
                }
            }
            r = rep_push_unit(&b, first, b.instCount - first, 0);
        }
        if (r == TK_OK) r = rep_emit_role(&b, TK_ROLE_TOTAL, -1, 0, b.N, -1, 0);
        if (r != TK_OK) goto fail;
    }
    /* Pass B */
    if (b.design) {
        b.pageCount = 1;
        b.unitPage = (int32_t *)tkI_calloc((size_t)(b.unitCount > 0 ? b.unitCount : 1), sizeof(int32_t));
        if (!b.unitPage) { r = TK_E_NOMEM; goto fail; }
        for (i = 0; i < b.unitCount; i++) b.unitPage[i] = 1;
    } else {
        r = rep_paginate(&b);
        if (r != TK_OK) goto fail;
    }
    /* Pass C */
    b.pages = (TkDisplayList **)tkI_calloc((size_t)b.pageCount, sizeof(TkDisplayList *));
    if (!b.pages) { r = TK_E_NOMEM; goto fail; }
    for (i = 1; r == TK_OK && i <= b.pageCount; i++)
        r = rep_render_page(&b, i);
    if (r != TK_OK) goto fail;
    if (b.hasErr) { r = TK_E_FORMAT; goto fail; }
    {
        TkReportPages *pg = (TkReportPages *)tkI_calloc(1, sizeof *pg);
        if (!pg) { r = TK_E_NOMEM; goto fail; }
        pg->pages = b.pages; pg->count = b.pageCount;
        b.pages = NULL; b.pageCount = pg->count;            /* 移交；rep_cleanup 只清其余 */
        b.info->pageCount = pg->count;
        b.info->missingFields = b.ctx.info.missingFields;
        b.info->truncatedTexts = b.ctx.info.truncatedTexts;
        b.info->shrunkTexts = b.ctx.info.shrunkTexts;
        b.info->firstTruncatedId = b.ctx.info.firstTruncatedId;
        b.info->badRow = b.errRow; b.info->badTrack = b.errTrack;
        b.pageCount = 0;                                    /* 防重复释放 */
        tkI_free(b.unitPage); tkI_free(b.insts); tkI_free(b.units);
        tkI_free(b.rowCell0); tkI_free(b.rowCellN);
        for (L = 0; L < TK_RGROUP_MAX; L++) { tkI_free(b.keys[L]); tkI_free(b.runs[L]); }
        for (i = 0; i < b.ctx.seenCount; i++) tkI_free(b.ctx.seen[i]);
        tkI_free(b.ctx.seen);
        tkI_free(groupOwned);
        if (b.infoOwned) tkI_free(b.info);
        *out = pg;
        return TK_OK;
    }
fail:
    if (info) { info->badRow = b.errRow; info->badTrack = b.errTrack; }
    rep_cleanup(&b, groupOwned);
    return r;
}

/* tk_validate 对报表单元格的补充：普通/聚合/分组路径的缺失检查（绑定下标 0）。 */
static TkResult rep_validate_walk(const TkTemplate *tpl, const TkFieldSet *fields,
                                  TkMissingCb cb, void *user, const TkElem *re) {
    LayCtx c;
    const TkReport *rep = re->report;
    int32_t rIdx, k, L;
    memset(&c, 0, sizeof c);
    c.tpl = tpl; c.fields = fields; c.cb = cb; c.user = user;
    c.cellW = tk_grid_cell_w(&tpl->grid); c.cellH = tk_grid_cell_h(&tpl->grid);
    for (L = 0; L < TK_RGROUP_MAX; L++)
        if (rep->groupBy[L] && *rep->groupBy[L]) {
            char pb[TK_LIM_PATH + 8];
            if (strstr(rep->groupBy[L], "[]")) {
                if (tkI_path_bind(rep->groupBy[L], 0, pb, sizeof pb) == TK_OK) (void)lay_value(&c, pb);
            } else (void)lay_value(&c, rep->groupBy[L]);
        }
    for (rIdx = 0; rIdx < rep->rowCount && !c.aborted; rIdx++)
        for (k = 0; k < rep->cellCount && !c.aborted; k++) {
            const TkRCellRec *rc = &rep->cells[k];
            const char *t = rc->text;
            size_t j, n;
            if (rc->row != rIdx || !t) continue;
            n = strlen(t);
            for (j = 0; j + 1 < n && !c.aborted; j++) {
                if (t[j] == '{' && t[j + 1] != '{') {
                    size_t e = j + 1, tlen;
                    const char *pp;
                    RepTok tk;
                    char pb[TK_LIM_PATH + 8], tok[TK_LIM_PATH + 1];
                    while (e < n && t[e] != '}') e++;
                    if (e >= n) break;
                    tlen = e - j - 1;
                    if (tlen == 0 || tlen > TK_LIM_PATH) { j = e; continue; }
                    memcpy(tok, t + j + 1, tlen); tok[tlen] = '\0';   /* rep_token 返回指针+len，不 NUL 结尾 */
                    tk = rep_token(tok, tlen, &pp);
                    if (tk == RTOK_PAGE || tk == RTOK_PAGES || tk == RTOK_LINE || tk == RTOK_GROUP ||
                        tk == RTOK_COUNT) continue;
                    if (strstr(pp, "[]")) {
                        if (tkI_path_bind(pp, 0, pb, sizeof pb) == TK_OK) (void)lay_value(&c, pb);
                    } else (void)lay_value(&c, pp);
                    j = e;
                }
            }
        }
    for (k = 0; k < c.seenCount; k++) tkI_free(c.seen[k]);
    tkI_free(c.seen);
    if (c.err != TK_OK) return c.err;
    return c.aborted ? TK_E_CANCELLED : TK_OK;
}

/* ------------------------------ 入口（单页） ------------------------------ */
static TkResult lay_run(const TkTemplate *tpl, const TkFieldSet *fields, const TkLayoutOptions *opt,
                        TkMissingCb cb, void *user, TkDisplayList **out, TkLayoutInfo *info) {
    LayCtx c;
    TkResult r;
    int32_t i;
    memset(&c, 0, sizeof c);
    c.tpl = tpl; c.fields = fields; c.opt = opt; c.cb = cb; c.user = user;
    c.cellW = tk_grid_cell_w(&tpl->grid); c.cellH = tk_grid_cell_h(&tpl->grid);
    c.start = opt ? opt->startIndex : 0;
    r = tkI_dl_new(tpl->paperW, tpl->paperH, &c.dl);
    if (r == TK_OK) r = lay_pass_images(&c);
    if (r == TK_OK) r = lay_pass_tablelines(&c);
    if (r == TK_OK) r = lay_pass_lines(&c);
    if (r == TK_OK) r = lay_pass_text(&c);
    for (i = 0; i < c.seenCount; i++) tkI_free(c.seen[i]);
    tkI_free(c.seen);
    if (info) *info = c.info;
    if (r == TK_OK && c.aborted) r = TK_E_CANCELLED;
    if (r != TK_OK) { tk_dl_free(c.dl); c.dl = NULL; }
    if (out) *out = c.dl; else tk_dl_free(c.dl);
    return r;
}

TkResult tk_layout(const TkTemplate *tpl, const TkFieldSet *fields, const TkLayoutOptions *opt,
                   TkDisplayList **out, TkLayoutInfo *info) {
    if (out) *out = NULL;
    if (info) memset(info, 0, sizeof *info);
    if (!tpl || !out) return TK_E_INVALID_ARG;
    if (opt && (opt->startIndex < 0 || opt->copyIndex < 0 || opt->pageNo < 0)) return TK_E_INVALID_ARG;
    return lay_run(tpl, fields, opt, NULL, NULL, out, info);
}

TkResult tk_validate(const TkTemplate *tpl, const TkFieldSet *fields, TkMissingCb cb, void *user) {
    int32_t i;
    TkResult r;
    if (!tpl || !cb) return TK_E_INVALID_ARG;
    r = lay_run(tpl, fields, NULL, cb, user, NULL, NULL);
    if (r != TK_OK) return r;
    for (i = 0; i < tpl->elemCount; i++)
        if (tpl->elems[i].type == TK_ELEM_REPORT && tpl->elems[i].report) {
            r = rep_validate_walk(tpl, fields, cb, user, &tpl->elems[i]);
            if (r != TK_OK) return r;
            break;                                          /* 每模板至多一个报表 */
        }
    return TK_OK;
}
