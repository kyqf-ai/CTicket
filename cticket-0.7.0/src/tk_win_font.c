/*
** FILE   tk_win_font.c                                     LAYER L3 (Win32)
** ROLE   GDI 字形光栅化器：实现 TkGlyphRasterizer.draw_text。
** OWNS   tkw_glyph_gdi_create / tkw_glyph_gdi_destroy
** DEPENDS tk_raster(tkI_bmp_or)、tk_text、tk_win_common、<windows.h>
** MUST NOT 做版面决策；决定字符位置（位置由格子决定，见 cticket.h 的契约）
** RULES
**  F1 每次调用建一块 w*h 的 1bpp DIBSection(调色板 白/黑)+兼容 DC，逐字符 TextOutW：
**     字符 i 的格区间 = [px(cum*cellW), px((cum+格数)*cellW))，字形在区间内水平居中；
**     比格子宽的字形从格左边界开始向右溢出（不向左），不会影响其它字符的起点。
**  F2 字体：高度 = -tk_mm_to_px(fontHeight,dpiY)；fontFace 缺省 "SimSun"；
**     NONANTIALIASED_QUALITY（无灰度）；字体按 (face,高,粗细) 缓存，最多 8 个，LRU 淘汰。
**  F3 垂直方向：字体行高在 h 内居中（不足则顶对齐）。
**  F4 画完先 GdiFlush，再把位图 OR 到 dst 的 (x,y)；位图不引用调用方内存。
**  F5 所有 GDI 对象配对释放，任何失败路径不泄漏；缓存字体只在 destroy 时释放。
**  F6 一个实例只给一个线程使用。
** STATUS 已实现（未经真机编译验证）
*/
#include "tk_internal.h"
#ifndef CTICKET_OMIT_WIN32
#include <windows.h>

#define WF_CACHE 8
typedef struct WfEnt { wchar_t face[LF_FACESIZE]; int h, w, weight; HFONT font; unsigned long stamp; } WfEnt;
typedef struct WfCtx { WfEnt ent[WF_CACHE]; unsigned long clock; } WfCtx;

/* w=0：自然宽度；w>0：lfWidth（倍宽）。缓存键含 w。调用方须先把可能被淘汰的字体从 DC 选出。 */
static HFONT wf_font(WfCtx *c, const wchar_t *face, int h, int w, int weight) {
    int i, victim = 0;
    HFONT f;
    for (i = 0; i < WF_CACHE; i++) {
        WfEnt *e = &c->ent[i];
        if (e->font && e->h == h && e->w == w && e->weight == weight && wcscmp(e->face, face) == 0) {
            e->stamp = ++c->clock;
            return e->font;
        }
    }
    for (i = 0; i < WF_CACHE; i++) {                          /* 空槽优先，否则最久未用 */
        if (!c->ent[i].font) { victim = i; break; }
        if (c->ent[i].stamp < c->ent[victim].stamp) victim = i;
    }
    if (c->ent[victim].font) { DeleteObject(c->ent[victim].font); c->ent[victim].font = NULL; }
    f = CreateFontW(-h, w, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                    CLIP_DEFAULT_PRECIS, NONANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
    if (!f) return NULL;
    memset(&c->ent[victim], 0, sizeof c->ent[victim]);
    wcsncpy(c->ent[victim].face, face, LF_FACESIZE - 1);
    c->ent[victim].h = h; c->ent[victim].w = w; c->ent[victim].weight = weight; c->ent[victim].font = f;
    c->ent[victim].stamp = ++c->clock;
    return f;
}

static TkResult wf_draw(void *user, const TkOp *op, int32_t dpiX, int32_t dpiY,
                        TkBitmap *dst, int32_t x, int32_t y, int32_t w, int32_t h) {
    WfCtx *c = (WfCtx *)user;
    TkiDibInfo bi;
    TkBitmap meta;
    wchar_t *faceW, face[LF_FACESIZE];
    HDC dc;
    HBITMAP dib, oldBmp;
    HFONT font, oldFont;
    void *bits = NULL;
    TEXTMETRICW tm;
    const char *p, *end;
    int32_t cum = 0, fh, stride;
    int weight, top;
    TkResult r = TK_OK;

    if (!c || !op || !dst || w < 1 || h < 1) return TK_E_INVALID_ARG;
    if (!op->utf8 || !*op->utf8) return TK_OK;
    fh = tk_mm_to_px(op->fontHeight, dpiY);
    if (fh < 1) fh = 1;
    weight = op->fontWeight > 0 ? op->fontWeight : FW_NORMAL;
    faceW = tkI_w_from_utf8(op->fontFace && *op->fontFace ? op->fontFace : "SimSun");
    if (!faceW) return TK_E_NOMEM;
    wcsncpy(face, faceW, LF_FACESIZE - 1); face[LF_FACESIZE - 1] = L'\0';
    tkI_free(faceW);

    dc = CreateCompatibleDC(NULL);
    if (!dc) return TK_E_PLATFORM;
    stride = TK_STRIDE_1BPP(w);
    memset(&meta, 0, sizeof meta);
    meta.width = w; meta.height = h; meta.dpiX = dpiX; meta.dpiY = dpiY; meta.bitsLen = stride * h;
    tkI_w_dibinfo(&meta, &bi);
    dib = CreateDIBSection(dc, (const BITMAPINFO *)&bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!dib || !bits) { if (dib) DeleteObject(dib); DeleteDC(dc); return TK_E_PLATFORM; }
    memset(bits, 0, (size_t)stride * (size_t)h);              /* 全白 */
    oldBmp = (HBITMAP)SelectObject(dc, dib);
    font = wf_font(c, face, fh, 0, weight);
    oldFont = NULL;
    if (font && op->scale > 1) {                              /* 倍宽：先量自然字宽，再换 lfWidth=scale*字宽 的字体 */
        TEXTMETRICW t0;
        HFONT prev = (HFONT)SelectObject(dc, font);
        t0.tmAveCharWidth = 0;
        GetTextMetricsW(dc, &t0);
        SelectObject(dc, prev);                               /* 选出后缓存才能安全淘汰/替换 */
        if (t0.tmAveCharWidth > 0) font = wf_font(c, face, fh, (int)(t0.tmAveCharWidth * op->scale), weight);
    }
    if (!font) {
        r = TK_E_PLATFORM;
    } else {
        oldFont = (HFONT)SelectObject(dc, font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(0, 0, 0));
        SetTextAlign(dc, TA_LEFT | TA_TOP);
        GetTextMetricsW(dc, &tm);
        top = (h - (int)tm.tmHeight) / 2;
        if (top < 0) top = 0;
        p = op->utf8; end = p + strlen(p);
        while (p < end) {
            int32_t adv, k, xl, xr, gx;
            uint32_t cp = tkI_utf8_decode(p, end, &adv);
            wchar_t wc[2];
            int wn = 1;
            SIZE sz;
            p += adv;
            k = tkI_cp_cells(cp);
            if (k <= 0) continue;
            if (cp == 0x20) { cum += k; continue; }
            if (cp >= 0x10000) {
                uint32_t v = cp - 0x10000;
                wc[0] = (wchar_t)(0xD800 + (v >> 10)); wc[1] = (wchar_t)(0xDC00 + (v & 0x3FF)); wn = 2;
            } else {
                wc[0] = (wchar_t)cp;
            }
            xl = tk_mm_to_px(cum * op->cellW, dpiX);
            xr = tk_mm_to_px((cum + k) * op->cellW, dpiX);
            sz.cx = 0; sz.cy = 0;
            GetTextExtentPoint32W(dc, wc, wn, &sz);
            gx = xl + ((xr - xl) - (int32_t)sz.cx) / 2;
            if (gx < xl) gx = xl;
            TextOutW(dc, gx, top, wc, wn);
            cum += k;
        }
        GdiFlush();
        SelectObject(dc, oldFont);
        tkI_bmp_or(dst, x, y, (const uint8_t *)bits, w, h, stride);
    }
    SelectObject(dc, oldBmp);
    DeleteObject(dib);
    DeleteDC(dc);
    return r;
}

TkResult tkw_glyph_gdi_create(TkGlyphRasterizer *out) {
    WfCtx *c;
    if (!out) return TK_E_INVALID_ARG;
    memset(out, 0, sizeof *out);
    c = (WfCtx *)tkI_calloc(1, sizeof *c);
    if (!c) return TK_E_NOMEM;
    out->user = c;
    out->draw_text = wf_draw;
    return TK_OK;
}

void tkw_glyph_gdi_destroy(TkGlyphRasterizer *g) {
    WfCtx *c;
    int i;
    if (!g) return;
    c = (WfCtx *)g->user;
    if (c) {
        for (i = 0; i < WF_CACHE; i++) if (c->ent[i].font) DeleteObject(c->ent[i].font);
        tkI_free(c);
    }
    memset(g, 0, sizeof *g);
}
#endif
