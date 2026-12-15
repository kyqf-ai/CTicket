/*
** FILE   tk_raster.c                                       LAYER L2
** ROLE   显示列表 -> 1bpp 位图。线/矩形/图片缩放自实现；文字交给 TkGlyphRasterizer。
** OWNS   tk_raster_render；tk_bitmap_free；tk_mm_to_px；tkI_bitmap_new；tkI_bmp_*
** DEPENDS tk_util、tk_displaylist(只读 TkOp)
** MUST NOT 使用 GDI；知道打印机；做版面决策（坐标以显示列表为准）
** RULES
**  R1 像素尺寸 = tk_mm_to_px(paper, dpi)；画布初始全白；单个位图上限 256MB。
**  R2 mm->px 一律经 tk_mm_to_px（对称四舍五入，int64 中间量），同一输入跨平台一致。
**  R3 线宽至少 1 像素；横线粗细用 dpiY，竖线用 dpiX。线端带半个线宽的方头，
**     使表格交点自然闭合。缩放只用最近邻，禁止灰度/半色调。
**  R4 绘制顺序 = 显示列表顺序。
**  R5 glyph==NULL 时跳过 TEXT；glyph 回调返回非 TK_OK 则中止并透传错误。
**  R6 字形隔离：每条 TEXT 先画到一块恰好 w*h 的临时白位图（回调看到的 dst 就是它，
**     x=y=0），再 OR 到页面并裁剪。因此无论回调实现如何，都不可能清除已有黑点或写出矩形。
** STATUS 已实现
*/
#include "tk_internal.h"

#define RAS_MAX_BYTES (256u * 1024u * 1024u)
#define RAS_MAX_DPI   2400

void tk_bitmap_free(TkBitmap *bm) { if (bm) { tkI_free(bm->bits); tkI_free(bm); } }

int32_t tk_mm_to_px(TkUnit mm, int32_t dpi) {
    int64_t v = (int64_t)mm * dpi;
    return (int32_t)(v >= 0 ? (v + 1270) / 2540 : -((-v + 1270) / 2540));
}

TkResult tkI_bitmap_new(int32_t w, int32_t h, int32_t dpiX, int32_t dpiY, TkBitmap **out) {
    TkBitmap *bm;
    int64_t bytes;
    if (!out) return TK_E_INVALID_ARG;
    *out = NULL;
    if (w < 1 || h < 1) return TK_E_INVALID_ARG;
    bytes = (int64_t)TK_STRIDE_1BPP(w) * h;
    if (w > 1000000 || h > 1000000 || bytes > (int64_t)RAS_MAX_BYTES) return TK_E_LIMIT;
    bm = (TkBitmap *)tkI_calloc(1, sizeof *bm);
    if (!bm) return TK_E_NOMEM;
    bm->bits = (uint8_t *)tkI_calloc((size_t)bytes, 1);
    if (!bm->bits) { tkI_free(bm); return TK_E_NOMEM; }
    bm->width = w; bm->height = h; bm->dpiX = dpiX; bm->dpiY = dpiY;
    bm->stride = TK_STRIDE_1BPP(w); bm->bitsLen = (int32_t)bytes;
    *out = bm;
    return TK_OK;
}

/* ------------------------------ 绘图原语 ------------------------------ */
static void ras_set(TkBitmap *bm, int32_t x, int32_t y) {
    bm->bits[(size_t)y * (size_t)bm->stride + (size_t)(x >> 3)] |= (uint8_t)(0x80u >> (x & 7));
}
static int ras_get(const uint8_t *b, int32_t stride, int32_t x, int32_t y) {
    return (b[(size_t)y * (size_t)stride + (size_t)(x >> 3)] >> (7 - (x & 7))) & 1;
}

void tkI_bmp_fill_rect(TkBitmap *bm, int32_t x, int32_t y, int32_t w, int32_t h) {
    int64_t x0, y0, x1, y1, yy, xx;
    if (!bm || w <= 0 || h <= 0) return;
    x0 = x < 0 ? 0 : x;  y0 = y < 0 ? 0 : y;
    x1 = (int64_t)x + w; if (x1 > bm->width) x1 = bm->width;
    y1 = (int64_t)y + h; if (y1 > bm->height) y1 = bm->height;
    if (x0 >= x1 || y0 >= y1) return;
    for (yy = y0; yy < y1; yy++) {
        uint8_t *row = bm->bits + (size_t)yy * (size_t)bm->stride;
        xx = x0;
        while (xx < x1 && (xx & 7)) { row[xx >> 3] |= (uint8_t)(0x80u >> (xx & 7)); xx++; }
        while (xx + 8 <= x1) { row[xx >> 3] = 0xFF; xx += 8; }
        while (xx < x1) { row[xx >> 3] |= (uint8_t)(0x80u >> (xx & 7)); xx++; }
    }
}

int tkI_line_box(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t thick,
                 int32_t *x, int32_t *y, int32_t *w, int32_t *h) {
    int32_t t = thick < 1 ? 1 : thick, hf = t / 2;
    if (y0 == y1) {                                       /* 水平：两端各延伸半个线宽 */
        int32_t xa = x0 < x1 ? x0 : x1, xb = x0 < x1 ? x1 : x0;
        *x = xa - hf; *y = y0 - hf; *w = (xb - xa) + t; *h = t;
        return 1;
    }
    if (x0 == x1) {                                       /* 垂直 */
        int32_t ya = y0 < y1 ? y0 : y1, yb = y0 < y1 ? y1 : y0;
        *x = x0 - hf; *y = ya - hf; *w = t; *h = (yb - ya) + t;
        return 1;
    }
    return 0;
}

void tkI_bmp_line(TkBitmap *bm, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t thick) {
    int32_t t = thick < 1 ? 1 : thick, h = t / 2, bx, by, bw, bh;
    if (!bm) return;
    if (tkI_line_box(x0, y0, x1, y1, thick, &bx, &by, &bw, &bh)) {
        tkI_bmp_fill_rect(bm, bx, by, bw, bh);
    } else {                                              /* 斜线：Bresenham + 方形笔刷 */
        int64_t dx = x1 > x0 ? (int64_t)x1 - x0 : (int64_t)x0 - x1, dy = y1 > y0 ? (int64_t)y1 - y0 : (int64_t)y0 - y1;
        int64_t sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, err = dx - dy, x = x0, y = y0;
        for (;;) {
            int64_t e2;
            tkI_bmp_fill_rect(bm, (int32_t)(x - h), (int32_t)(y - h), t, t);
            if (x == x1 && y == y1) break;
            e2 = 2 * err;
            if (e2 > -dy) { err -= dy; x += sx; }
            if (e2 < dx)  { err += dx; y += sy; }
        }
    }
}

void tkI_bmp_blit_scaled(TkBitmap *dst, int32_t dx, int32_t dy, int32_t dw, int32_t dh,
                         const uint8_t *src, int32_t sw, int32_t sh, int32_t sstride) {
    int32_t ix, iy;
    if (!dst || !src || dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0) return;
    /* 只遍历落在目标内的部分：超大目标框不再空转 */
    int64_t x0 = dx < 0 ? -(int64_t)dx : 0, y0 = dy < 0 ? -(int64_t)dy : 0;
    int64_t x1 = TK_MIN((int64_t)dw, (int64_t)dst->width - dx), y1 = TK_MIN((int64_t)dh, (int64_t)dst->height - dy);
    for (iy = (int32_t)TK_MIN(y0, dh); iy < y1; iy++) {
        int64_t py = (int64_t)dy + iy;
        int32_t sy = (int32_t)((int64_t)iy * sh / dh);
        for (ix = (int32_t)TK_MIN(x0, dw); ix < x1; ix++) {
            int64_t px = (int64_t)dx + ix;
            int32_t sx = (int32_t)((int64_t)ix * sw / dw);
            if (ras_get(src, sstride, sx, sy)) ras_set(dst, (int32_t)px, (int32_t)py);
        }
    }
}

void tkI_bmp_or(TkBitmap *dst, int32_t dx, int32_t dy, const uint8_t *src,
                int32_t sw, int32_t sh, int32_t sstride) {
    int32_t ix, iy;
    if (!dst || !src || sw <= 0 || sh <= 0) return;
    for (iy = 0; iy < sh; iy++) {
        int64_t py = (int64_t)dy + iy;
        if (py < 0 || py >= dst->height) continue;
        for (ix = 0; ix < sw; ix++) {
            int64_t px = (int64_t)dx + ix;
            if (px < 0 || px >= dst->width) continue;
            if (ras_get(src, sstride, ix, iy)) ras_set(dst, (int32_t)px, (int32_t)py);
        }
    }
}

/* ------------------------------ 渲染 ------------------------------ */
static int32_t ras_pen(TkUnit pen, int32_t dpi) { int32_t p = tk_mm_to_px(pen, dpi); return p < 1 ? 1 : p; }

static TkResult ras_text(TkBitmap *bm, const TkOp *op, const TkGlyphRasterizer *g, int32_t x, int32_t y, int32_t w, int32_t h) {
    TkBitmap *tmp = NULL;
    TkResult r = tkI_bitmap_new(w, h, bm->dpiX, bm->dpiY, &tmp);
    if (r != TK_OK) return r;
    r = g->draw_text(g->user, op, bm->dpiX, bm->dpiY, tmp, 0, 0, w, h);
    if (r == TK_OK) tkI_bmp_or(bm, x, y, tmp->bits, w, h, tmp->stride);
    tk_bitmap_free(tmp);
    return r;
}

TkResult tk_raster_render(const TkDisplayList *dl, int32_t dpiX, int32_t dpiY,
                          const TkGlyphRasterizer *glyph, TkBitmap **out) {
    TkBitmap *bm = NULL;
    TkResult r;
    int32_t i, W, H;
    if (out) *out = NULL;
    if (!dl || !out || dpiX < 1 || dpiY < 1 || dpiX > RAS_MAX_DPI || dpiY > RAS_MAX_DPI) return TK_E_INVALID_ARG;
    W = tk_mm_to_px(dl->paperW, dpiX); H = tk_mm_to_px(dl->paperH, dpiY);
    r = tkI_bitmap_new(W, H, dpiX, dpiY, &bm);
    if (r != TK_OK) return r;
    for (i = 0; i < dl->count && r == TK_OK; i++) {
        const TkOp *o = &dl->ops[i];
        int32_t x = tk_mm_to_px(o->box.left, dpiX),  y = tk_mm_to_px(o->box.top, dpiY);
        int32_t x2 = tk_mm_to_px(o->box.right, dpiX), y2 = tk_mm_to_px(o->box.bottom, dpiY);
        int32_t w = x2 - x, h = y2 - y;
        switch (o->type) {
        case TK_OP_TEXT:
            if (!glyph || !glyph->draw_text || !o->utf8 || !*o->utf8) break;
            r = ras_text(bm, o, glyph, x, y, w < 1 ? 1 : w, h < 1 ? 1 : h);
            break;
        case TK_OP_LINE: {
            int32_t t = ras_pen(o->penWidth, o->box.left == o->box.right ? dpiX : dpiY);
            tkI_bmp_line(bm, x, y, x2, y2, t);
            break; }
        case TK_OP_RECT:
            if (o->fill) tkI_bmp_fill_rect(bm, x, y, w < 1 ? 1 : w, h < 1 ? 1 : h);
            else {
                int32_t tx = ras_pen(o->penWidth, dpiX), ty = ras_pen(o->penWidth, dpiY);
                tkI_bmp_line(bm, x, y, x2, y, ty);  tkI_bmp_line(bm, x, y2, x2, y2, ty);
                tkI_bmp_line(bm, x, y, x, y2, tx);  tkI_bmp_line(bm, x2, y, x2, y2, tx);
            }
            break;
        case TK_OP_IMAGE:
            if (o->bits)
                tkI_bmp_blit_scaled(bm, x, y, w < 1 ? 1 : w, h < 1 ? 1 : h, o->bits, o->imgW, o->imgH,
                                    TK_STRIDE_1BPP(o->imgW));
            break;
        }
    }
    if (r != TK_OK) { tk_bitmap_free(bm); return r; }
    *out = bm;
    return TK_OK;
}
