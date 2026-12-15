/*
** FILE   tk_win_print.c                                    LAYER L4 (Win32)
** ROLE   打印后端：打印机选择、纸张校验、文本模式 / 光栅模式输出、校准页。
** OWNS   tkw_default_printer / tkw_pick_printer / tkw_print / tkw_print_calibration
** DEPENDS tk_layout、tk_raster、tk_win_font、tk_win_common、tk_profile、<windows.h>
** MUST NOT 自行计算版面（只消费显示列表）；修改调用方传入的 job/tpl/fields
** FLOW (tkw_print)
**  P0 模板含 TK_ELEM_REPORT（0.6.0）→ 报表路径：tk_report_layout 一次产出全部页，
**     预检截断后一个打印任务（一次 StartDoc）逐页 StartPage/EndPage；copies 联数各自
**     完整输出全部页。A4 尺寸按标准纸型提交并支持横向。联号页码/分组覆盖用 job->ropt。
**  P1 校验参数；取联数 copies（job->copies>0 取之，否则取模板联数）。
**  P2 OpenPrinter -> DocumentProperties 取默认 DEVMODE -> 写入自定义纸张
**     (DMPAPER_USER, 长宽单位 0.1mm = TkUnit/10) -> 让驱动合并校验 -> CreateDC(WINSPOOL)。
**     job->devmode 非 NULL（0.5.1）时改为：以调用方的 DEVMODEW 为基础（dmCopies=1），
**     不注入模板纸张；驱动拒绝时退回默认 DEVMODE 并走注入路径。
**     【报表路径（0.6.1）例外】：devmode 之上仍注入模板纸张（A4 标准纸型+方向），
**     磅单和报表的纸张语义不同——磅单纸张用户选、报表纸张模板定。
**     DC 创建后【才】读取 LOGPIXELSX/Y、PHYSICALWIDTH/HEIGHT、PHYSICALOFFSETX/Y。
**  P3 纸张校验（仅库自己请求纸张时）：驱动回报的物理纸张与模板偏差 > WP_PAPER_TOL(2mm)
**     -> TK_E_PAPER；磅单路径调用方 devmode 自带纸张时跳过（内容按模板坐标原样输出）。
**     报表路径（0.6.1）无论 devmode 与否都校验：A4 报表被塞进窄纸是事故，宁可不出纸。
**  P4 StartDoc；对每联 i=1..copies：tk_layout(copyIndex=i,startIndex) -> 显示列表 ->
**     StartPage -> 按 profile.mode 绘制 -> EndPage。任何失败 AbortDoc 并释放全部资源。
**  P5 坐标原点：SetViewportOrgEx(-PHYSICALOFFSET + profile.offset + 页序号*feedAdjust)，
**     使显示列表的 (0,0) 对应纸张物理左上角。feedAdjust 为正则该页内容下移。
**  P6 光栅模式：tk_raster_render(dpi=forceDpi 或驱动 dpi) -> 整页 StretchDIBits 拉伸到
**     整页设备像素（forceDpi 与驱动不同时靠拉伸对齐）。
**  P7 文本模式：TEXT 用 TextOutW 逐字符落格（字形在格内居中，字体取 profile.deviceFont，
**     为空则取指令字体）；LINE/RECT 用 FillRect(黑刷) 且几何与光栅器同源(tkI_line_box)；
**     IMAGE 用 StretchDIBits(COLORONCOLOR)。
**  P8 分页：本函数只打印一页明细（含各联）。report->hasMore/detailShown 告知调用方，
**     调用方令 startIndex += detailShown 再次调用即可。
** STATUS 已实现（未经真机编译验证；打印行为必须在真实针式打印机上验收）
*/
#include "tk_internal.h"
#ifndef CTICKET_OMIT_WIN32
#include <windows.h>
#include <winspool.h>
#include <commdlg.h>
#include <stdio.h>

#define WP_PAPER_TOL 200      /* 纸张校验容差 2mm */
#define WP_MAX_COPIES 99

/* ------------------------------ 设备 ------------------------------ */
typedef struct WpDev {
    wchar_t  *name;
    HANDLE    hPrinter;
    DEVMODEW *dm;
    HDC       dc;
    int32_t   dpiX, dpiY, offPxX, offPxY;
    TkUnit    physW, physH;
} WpDev;

static void wp_close(WpDev *d) {
    if (d->dc) DeleteDC(d->dc);
    if (d->hPrinter) ClosePrinter(d->hPrinter);
    tkI_free(d->dm);
    tkI_free(d->name);
    memset(d, 0, sizeof *d);
}

/* DC 创建完成后读取能力：DPI、可打印区偏移、物理纸张。 */
static TkResult wp_caps(WpDev *d) {
    d->dpiX = GetDeviceCaps(d->dc, LOGPIXELSX);
    d->dpiY = GetDeviceCaps(d->dc, LOGPIXELSY);
    if (d->dpiX < 1 || d->dpiY < 1) { wp_close(d); return TK_E_PRINTER; }
    d->offPxX = GetDeviceCaps(d->dc, PHYSICALOFFSETX);
    d->offPxY = GetDeviceCaps(d->dc, PHYSICALOFFSETY);
    d->physW = (TkUnit)((int64_t)GetDeviceCaps(d->dc, PHYSICALWIDTH) * 2540 / d->dpiX);
    d->physH = (TkUnit)((int64_t)GetDeviceCaps(d->dc, PHYSICALHEIGHT) * 2540 / d->dpiY);
    return TK_OK;
}

/* A4 尺寸（0.01mm）与容差（2mm）——按标准纸型提交，避免部分驱动拒收自定义尺寸 */
#define WP_A4_W 21000
#define WP_A4_H 29700
#define WP_A4_TOL 200

static int wp_is_a4(TkUnit w, TkUnit h) {
    return (w > WP_A4_W - WP_A4_TOL && w < WP_A4_W + WP_A4_TOL &&
            h > WP_A4_H - WP_A4_TOL && h < WP_A4_H + WP_A4_TOL) ||
           (h > WP_A4_W - WP_A4_TOL && h < WP_A4_W + WP_A4_TOL &&
            w > WP_A4_H - WP_A4_TOL && w < WP_A4_H + WP_A4_TOL);
}

/* 把模板纸张写进 DEVMODE：A4 尺寸按标准纸型（DMPAPER_A4 + 方向由宽高决定），
 * 其余按自定义纸张（0.1mm）。dmFields 不含 DM_PAPERLENGTH/WIDTH 的分支：驱动按纸型
 * ID 取几何，结构体长宽字段保持驱动默认值。超尺寸返回 TK_E_PAPER。 */
static TkResult wp_inject_paper(WpDev *d, TkUnit paperW, TkUnit paperH) {
    if (paperW / 10 > 32000 || paperH / 10 > 32000) return TK_E_PAPER;
    if (wp_is_a4(paperW, paperH)) {
        d->dm->dmFields |= DM_ORIENTATION | DM_PAPERSIZE | DM_COPIES;
        d->dm->dmOrientation = paperW > paperH ? DMORIENT_LANDSCAPE : DMORIENT_PORTRAIT;
        d->dm->dmPaperSize = DMPAPER_A4;
        d->dm->dmCopies = 1;
    } else {
        d->dm->dmFields |= DM_ORIENTATION | DM_PAPERSIZE | DM_PAPERLENGTH | DM_PAPERWIDTH | DM_COPIES;
        d->dm->dmOrientation = DMORIENT_PORTRAIT;
        d->dm->dmPaperSize = DMPAPER_USER;
        d->dm->dmPaperLength = (short)(paperH / 10);
        d->dm->dmPaperWidth = (short)(paperW / 10);
        d->dm->dmCopies = 1;
    }
    return TK_OK;
}

/* paperW/H > 0 时请求纸张：A4 尺寸按标准纸型（DMPAPER_A4，横向由宽高决定），
 * 其余按自定义纸张；=0 时保持驱动默认纸张。
 * user != NULL（0.5.1 打印设置透传）：以调用方保存的 DEVMODEW 为基础；dmCopies 强制 1。
 * forcePaper = 0（磅单路径，0.5.1 语义）：用户纸张优先——合并成功就【原样使用】
 *   该 DEVMODE（不注入模板纸张、不校验），驱动拒绝时退回默认 + 注入路径。
 * forcePaper = 1（报表路径，0.6.1）：模板纸张优先——报表模板的纸型（.frf 带来的
 *   A4 横向）是版面的一部分，用户保存的设置只提供打印机/进纸盒等；用户 DEVMODE
 *   合并后仍在其上注入模板纸张并重新校验，物理纸张与模板偏差 > 2mm 返回
 *   TK_E_PAPER（不再无声地把 A4 报表塞进磅单针式纸）。 */
static TkResult wp_open_impl(const char *printerName, TkUnit paperW, TkUnit paperH,
                             const DEVMODEW *user, int *usedUser, int forcePaper, WpDev *d) {
    LONG sz;
    memset(d, 0, sizeof *d);
    if (usedUser) *usedUser = 0;
    if (printerName && *printerName) {
        d->name = tkI_w_from_utf8(printerName);
        if (!d->name) return TK_E_INVALID_ARG;
    } else {
        DWORD n = 0;
        GetDefaultPrinterW(NULL, &n);
        if (n == 0) return TK_E_NOTFOUND;
        d->name = (wchar_t *)tkI_malloc((size_t)n * sizeof(wchar_t));
        if (!d->name) return TK_E_NOMEM;
        if (!GetDefaultPrinterW(d->name, &n)) { wp_close(d); return TK_E_NOTFOUND; }
    }
    if (!OpenPrinterW(d->name, &d->hPrinter, NULL)) { wp_close(d); return TK_E_NOTFOUND; }
    sz = DocumentPropertiesW(NULL, d->hPrinter, d->name, NULL, NULL, 0);
    if (sz <= 0) { wp_close(d); return TK_E_PRINTER; }
    d->dm = (DEVMODEW *)tkI_calloc(1, (size_t)sz);
    if (!d->dm) { wp_close(d); return TK_E_NOMEM; }
    if (DocumentPropertiesW(NULL, d->hPrinter, d->name, d->dm, NULL, DM_OUT_BUFFER) != IDOK) { wp_close(d); return TK_E_PRINTER; }
    if (user && user->dmSize >= sizeof(DEVMODEW)) {
        size_t need = (size_t)user->dmSize + (size_t)user->dmDriverExtra;
        if (need > (size_t)sz) need = (size_t)sz;          /* 只覆盖双方都有的部分，驱动私有尾部保留 */
        memcpy(d->dm, user, need);
        d->dm->dmFields |= DM_COPIES;
        d->dm->dmCopies = 1;                               /* 联数由库的页循环控制，不让驱动再翻倍 */
        if (DocumentPropertiesW(NULL, d->hPrinter, d->name, d->dm, d->dm, DM_IN_BUFFER | DM_OUT_BUFFER) == IDOK) {
            if (forcePaper && paperW > 0 && paperH > 0) {
                /* 0.6.1 报表路径：用户 DEVMODE 之上仍要模板纸张（A4 标准纸型+方向）。 */
                if (wp_inject_paper(d, paperW, paperH) != TK_OK) { wp_close(d); return TK_E_PRINTER; }
                if (DocumentPropertiesW(NULL, d->hPrinter, d->name, d->dm, d->dm, DM_IN_BUFFER | DM_OUT_BUFFER) != IDOK) {
                    /* 驱动不接受注入（例如保存的打印机已换）：退回默认并走普通注入路径 */
                    if (DocumentPropertiesW(NULL, d->hPrinter, d->name, d->dm, NULL, DM_OUT_BUFFER) != IDOK) {
                        wp_close(d); return TK_E_PRINTER;
                    }
                    if (wp_inject_paper(d, paperW, paperH) != TK_OK ||
                        DocumentPropertiesW(NULL, d->hPrinter, d->name, d->dm, d->dm, DM_IN_BUFFER | DM_OUT_BUFFER) != IDOK) {
                        wp_close(d); return TK_E_PRINTER;
                    }
                }
            }
            if (usedUser) *usedUser = 1;
            d->dc = CreateDCW(L"WINSPOOL", d->name, NULL, d->dm);
            if (!d->dc) { wp_close(d); return TK_E_PRINTER; }
            return wp_caps(d);
        }
        /* 驱动拒绝：回到驱动默认，继续按模板纸张的普通路径 */
        if (DocumentPropertiesW(NULL, d->hPrinter, d->name, d->dm, NULL, DM_OUT_BUFFER) != IDOK) { wp_close(d); return TK_E_PRINTER; }
    }
    if (paperW > 0 && paperH > 0) {
        if (wp_inject_paper(d, paperW, paperH) != TK_OK) { wp_close(d); return TK_E_PAPER; }
        if (DocumentPropertiesW(NULL, d->hPrinter, d->name, d->dm, d->dm, DM_IN_BUFFER | DM_OUT_BUFFER) != IDOK) {
            wp_close(d); return TK_E_PRINTER;
        }
    }
    d->dc = CreateDCW(L"WINSPOOL", d->name, NULL, d->dm);
    if (!d->dc) { wp_close(d); return TK_E_PRINTER; }
    return wp_caps(d);
}

static TkResult wp_open(const char *printerName, TkUnit paperW, TkUnit paperH,
                        const DEVMODEW *user, int *usedUser, WpDev *d) {
    return wp_open_impl(printerName, paperW, paperH, user, usedUser, 0, d);
}
static TkResult wp_open_report(const char *printerName, TkUnit paperW, TkUnit paperH,
                               const DEVMODEW *user, int *usedUser, WpDev *d) {
    return wp_open_impl(printerName, paperW, paperH, user, usedUser, 1, d);
}

/* ------------------------------ 绘制 ------------------------------ */
static TkResult wp_draw_raster(const WpDev *dev, const TkDisplayList *dl, const TkPrinterProfile *pf,
                               const TkGlyphRasterizer *g, TkUnit paperW, TkUnit paperH) {
    TkBitmap *bm = NULL;
    TkiDibInfo bi;
    int32_t rdx = pf->forceDpiX > 0 ? pf->forceDpiX : dev->dpiX;
    int32_t rdy = pf->forceDpiY > 0 ? pf->forceDpiY : dev->dpiY;
    int32_t dw = tk_mm_to_px(paperW, dev->dpiX), dh = tk_mm_to_px(paperH, dev->dpiY);
    int rc;
    TkResult r = tk_raster_render(dl, rdx, rdy, g, &bm);
    if (r != TK_OK) return r;
    tkI_w_dibinfo(bm, &bi);
    SetStretchBltMode(dev->dc, COLORONCOLOR);
    rc = StretchDIBits(dev->dc, 0, 0, dw, dh, 0, 0, bm->width, bm->height, bm->bits,
                       (const BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY);
    tk_bitmap_free(bm);
    return (rc == 0 || (DWORD)rc == GDI_ERROR) ? TK_E_PRINTER : TK_OK;
}

typedef struct WpFont { HFONT f; wchar_t face[LF_FACESIZE]; int h, w, weight; } WpFont;

/* w=0：字体自然宽度；w>0：lfWidth（倍宽用）。调用方必须先把旧字体从 DC 中选出，本函数才能删除它。 */
static HFONT wp_font(WpFont *c, const wchar_t *face, int h, int w, int weight) {
    if (c->f && c->h == h && c->w == w && c->weight == weight && wcscmp(c->face, face) == 0) return c->f;
    if (c->f) { DeleteObject(c->f); c->f = NULL; }
    c->f = CreateFontW(-h, w, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEVICE_PRECIS,
                       CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, FIXED_PITCH | FF_MODERN, face);
    if (c->f) { memset(c->face, 0, sizeof c->face); wcsncpy(c->face, face, LF_FACESIZE - 1); c->h = h; c->w = w; c->weight = weight; }
    return c->f;
}

static void wp_black_rect(HDC dc, int32_t x, int32_t y, int32_t w, int32_t h) {
    RECT rc;
    if (w < 1 || h < 1) return;
    rc.left = x; rc.top = y; rc.right = x + w; rc.bottom = y + h;
    FillRect(dc, &rc, (HBRUSH)GetStockObject(BLACK_BRUSH));
}
static void wp_line(HDC dc, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t thick) {
    int32_t x, y, w, h;
    if (tkI_line_box(x0, y0, x1, y1, thick, &x, &y, &w, &h)) wp_black_rect(dc, x, y, w, h);
}

static TkResult wp_text_op(const WpDev *dev, const TkOp *o, const TkPrinterProfile *pf, WpFont *fc) {
    wchar_t *faceW, face[LF_FACESIZE];
    const char *p, *end;
    HFONT font, old;
    TEXTMETRICW tm;
    int32_t fh, cum = 0, left, top, cellHpx;
    int weight, ty;
    if (!o->utf8 || !*o->utf8) return TK_OK;
    fh = tk_mm_to_px(o->fontHeight, dev->dpiY); if (fh < 1) fh = 1;
    weight = o->fontWeight > 0 ? o->fontWeight : FW_NORMAL;
    faceW = tkI_w_from_utf8(pf->deviceFont[0] ? pf->deviceFont : (o->fontFace && *o->fontFace ? o->fontFace : "SimSun"));
    if (!faceW) return TK_E_NOMEM;
    wcsncpy(face, faceW, LF_FACESIZE - 1); face[LF_FACESIZE - 1] = L'\0';
    tkI_free(faceW);
    font = wp_font(fc, face, fh, 0, weight);
    if (!font) return TK_E_PRINTER;
    old = (HFONT)SelectObject(dev->dc, font);
    GetTextMetricsW(dev->dc, &tm);
    if (o->scale > 1 && tm.tmAveCharWidth > 0) {            /* 倍宽：字形同比加宽到 scale 倍（格宽已含倍数） */
        SelectObject(dev->dc, old);                          /* 先选出，才能换掉缓存字体 */
        font = wp_font(fc, face, fh, (int)(tm.tmAveCharWidth * o->scale), weight);
        if (!font) return TK_E_PRINTER;
        old = (HFONT)SelectObject(dev->dc, font);
        GetTextMetricsW(dev->dc, &tm);
    }
    left = o->box.left; top = tk_mm_to_px(o->box.top, dev->dpiY);
    cellHpx = tk_mm_to_px(o->box.bottom, dev->dpiY) - top;
    ty = top + (cellHpx > (int32_t)tm.tmHeight ? (cellHpx - (int32_t)tm.tmHeight) / 2 : 0);
    p = o->utf8; end = p + strlen(p);
    while (p < end) {
        int32_t adv, k, xl, xr, gx;
        uint32_t cp = tkI_utf8_decode(p, end, &adv);
        wchar_t wc[2]; int wn = 1; SIZE sz;
        p += adv;
        k = tkI_cp_cells(cp);
        if (k <= 0) continue;
        if (cp == 0x20) { cum += k; continue; }
        if (cp >= 0x10000) { uint32_t v = cp - 0x10000; wc[0] = (wchar_t)(0xD800 + (v >> 10)); wc[1] = (wchar_t)(0xDC00 + (v & 0x3FF)); wn = 2; }
        else wc[0] = (wchar_t)cp;
        xl = tk_mm_to_px(left + cum * o->cellW, dev->dpiX);
        xr = tk_mm_to_px(left + (cum + k) * o->cellW, dev->dpiX);
        sz.cx = 0; sz.cy = 0;
        GetTextExtentPoint32W(dev->dc, wc, wn, &sz);
        gx = xl + ((xr - xl) - (int32_t)sz.cx) / 2;
        if (gx < xl) gx = xl;
        TextOutW(dev->dc, gx, ty, wc, wn);
        cum += k;
    }
    SelectObject(dev->dc, old);
    return TK_OK;
}

static TkResult wp_draw_text(const WpDev *dev, const TkDisplayList *dl, const TkPrinterProfile *pf) {
    WpFont fc;
    int32_t i;
    TkResult r = TK_OK;
    HDC dc = dev->dc;
    memset(&fc, 0, sizeof fc);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(0, 0, 0));
    SetTextAlign(dc, TA_LEFT | TA_TOP);
    SetStretchBltMode(dc, COLORONCOLOR);
    for (i = 0; i < tk_dl_count(dl) && r == TK_OK; i++) {
        const TkOp *o = tk_dl_op(dl, i);
        int32_t x = tk_mm_to_px(o->box.left, dev->dpiX),  y = tk_mm_to_px(o->box.top, dev->dpiY);
        int32_t x2 = tk_mm_to_px(o->box.right, dev->dpiX), y2 = tk_mm_to_px(o->box.bottom, dev->dpiY);
        int32_t w = x2 - x, h = y2 - y;
        switch (o->type) {
        case TK_OP_TEXT: {
            TkOp t = *o;                                   /* 文本以毫米网格定位，转换在 wp_text_op 内完成 */
            r = wp_text_op(dev, &t, pf, &fc);
            break; }
        case TK_OP_LINE: {
            int32_t th = tk_mm_to_px(o->penWidth, o->box.left == o->box.right ? dev->dpiX : dev->dpiY);
            wp_line(dc, x, y, x2, y2, th < 1 ? 1 : th);
            break; }
        case TK_OP_RECT:
            if (o->fill) wp_black_rect(dc, x, y, w < 1 ? 1 : w, h < 1 ? 1 : h);
            else {
                int32_t tx = tk_mm_to_px(o->penWidth, dev->dpiX), ty = tk_mm_to_px(o->penWidth, dev->dpiY);
                if (tx < 1) tx = 1;
                if (ty < 1) ty = 1;
                wp_line(dc, x, y, x2, y, ty);  wp_line(dc, x, y2, x2, y2, ty);
                wp_line(dc, x, y, x, y2, tx);  wp_line(dc, x2, y, x2, y2, tx);
            }
            break;
        case TK_OP_IMAGE:
            if (o->bits && w > 0 && h > 0) {
                TkBitmap meta; TkiDibInfo bi; int rc;
                memset(&meta, 0, sizeof meta);
                meta.width = o->imgW; meta.height = o->imgH; meta.dpiX = dev->dpiX; meta.dpiY = dev->dpiY;
                meta.bitsLen = TK_STRIDE_1BPP(o->imgW) * o->imgH;
                tkI_w_dibinfo(&meta, &bi);
                rc = StretchDIBits(dc, x, y, w, h, 0, 0, o->imgW, o->imgH, o->bits,
                                   (const BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY);
                if (rc == 0 || (DWORD)rc == GDI_ERROR) r = TK_E_PRINTER;
            }
            break;
        }
    }
    if (fc.f) DeleteObject(fc.f);
    return r;
}

/* ------------------------------ 报表打印（0.6.0） ------------------------------ */
static TkResult wp_print_report(const TkPrintJob *job, TkPrintReport *report) {
    WpDev dev;
    TkPrinterProfile defProf;
    const TkPrinterProfile *pf;
    TkGlyphRasterizer glyph;
    TkTemplateMeta m;
    DOCINFOW di;
    wchar_t *jobName = NULL;
    TkReportPages *pg = NULL;
    TkReportInfo info;
    int32_t copies, npage, c, p, haveGlyph = 0, docStarted = 0;
    TkUnit dW, dH;
    TkResult r;

    if (report) memset(report, 0, sizeof *report);
    r = tk_template_get_meta(job->tpl, &m);
    if (r != TK_OK) return r;
    copies = job->copies > 0 ? job->copies : 1;
    if (copies > WP_MAX_COPIES) return TK_E_INVALID_ARG;
    if (job->profile) pf = job->profile; else { tk_profile_default(&defProf); pf = &defProf; }

    /* 预检：一次排完所有页，有截断且未允许则在开打印机前返回（同票据语义） */
    r = tk_report_layout(job->tpl, job->fields, job->ropt, &pg, &info);
    if (r != TK_OK) return r;
    if (report) {
        report->truncatedTexts = info.truncatedTexts;
        report->firstTruncatedId = info.firstTruncatedId;
    }
    if (info.truncatedTexts > 0 && !(job->flags & TK_PRINT_ALLOW_TRUNCATE)) {
        tk_report_pages_free(pg);
        return TK_E_TRUNCATED;
    }
    npage = tk_report_pages_count(pg);

    {   int usedUser = 0;
        /* 0.6.1：报表路径强制模板纸张（A4 标准纸型+方向）——即使调用方带了保存的
         * DEVMODE（报表打印机/进纸盒）也只保留打印机选择，纸张由模板决定；并且
         * 无论哪种来源都做纸张校验（旧版拿到 devmode 就提前返回，校验被跳过）。 */
        r = wp_open_report(job->printerName, m.paperW, m.paperH, (const DEVMODEW *)job->devmode, &usedUser, &dev);
        if (r != TK_OK) { tk_report_pages_free(pg); return r; }
        dW = dev.physW > m.paperW ? dev.physW - m.paperW : m.paperW - dev.physW;
        dH = dev.physH > m.paperH ? dev.physH - m.paperH : m.paperH - dev.physH;
        if (report) { report->dpiX = dev.dpiX; report->dpiY = dev.dpiY; report->paperW = dev.physW; report->paperH = dev.physH; }
        if (dW > WP_PAPER_TOL || dH > WP_PAPER_TOL) {
            wp_close(&dev); tk_report_pages_free(pg); return TK_E_PAPER;
        }
    }

    memset(&glyph, 0, sizeof glyph);
    if (pf->mode == TK_MODE_RASTER) {
        r = tkw_glyph_gdi_create(&glyph);
        if (r != TK_OK) { wp_close(&dev); tk_report_pages_free(pg); return r; }
        haveGlyph = 1;
    }
    jobName = tkI_w_from_utf8(job->jobName && *job->jobName ? job->jobName : "cticket");
    if (!jobName) {
        if (haveGlyph) tkw_glyph_gdi_destroy(&glyph);
        wp_close(&dev); tk_report_pages_free(pg);
        return TK_E_NOMEM;
    }
    memset(&di, 0, sizeof di);
    di.cbSize = (int)sizeof di;
    di.lpszDocName = jobName;
    if (StartDocW(dev.dc, &di) <= 0) r = TK_E_PRINTER; else docStarted = 1;

    for (c = 1; r == TK_OK && c <= copies; c++) {
        for (p = 1; r == TK_OK && p <= npage; p++) {
            const TkDisplayList *dl = tk_report_pages_at(pg, p);
            int32_t ox, oy;
            if (!dl) { r = TK_E_NOTFOUND; break; }
            if (StartPage(dev.dc) <= 0) { r = TK_E_PRINTER; break; }
            ox = -dev.offPxX + tk_mm_to_px(pf->offsetX, dev.dpiX);
            oy = -dev.offPxY + tk_mm_to_px(pf->offsetY + (TkUnit)(p - 1) * pf->feedAdjust, dev.dpiY);
            SetMapMode(dev.dc, MM_TEXT);
            SetViewportOrgEx(dev.dc, ox, oy, NULL);
            r = (pf->mode == TK_MODE_RASTER) ? wp_draw_raster(&dev, dl, pf, &glyph, m.paperW, m.paperH)
                                             : wp_draw_text(&dev, dl, pf);
            if (EndPage(dev.dc) <= 0 && r == TK_OK) r = TK_E_PRINTER;
            if (r == TK_OK && report) report->pagesPrinted++;
        }
    }
    if (docStarted) {
        if (r == TK_OK) { if (EndDoc(dev.dc) <= 0) r = TK_E_PRINTER; }      /* EndDoc 失败：假成功会让宿主以为已出纸 */
        else AbortDoc(dev.dc);
    }
    if (r == TK_OK && report) {
        report->hasMore = 0;
        report->detailShown = info.detailTotal;
    }
    tkI_free(jobName);
    if (haveGlyph) tkw_glyph_gdi_destroy(&glyph);
    wp_close(&dev);
    tk_report_pages_free(pg);
    return r;
}

/* ------------------------------ 打印 ------------------------------ */
TkResult tkw_print(const TkPrintJob *job, TkPrintReport *report) {
    WpDev dev;
    TkPrinterProfile defProf;
    const TkPrinterProfile *pf;
    TkGlyphRasterizer glyph;
    TkTemplateMeta m;
    DOCINFOW di;
    wchar_t *jobName = NULL;
    int32_t copies, i;
    int haveGlyph = 0, docStarted = 0;
    TkUnit dW, dH;
    TkResult r;

    if (report) memset(report, 0, sizeof *report);
    if (!job || !job->tpl) return TK_E_INVALID_ARG;
    r = tk_template_get_meta(job->tpl, &m);
    if (r != TK_OK) return r;
    /* 0.6.0：报表模板走多页单任务路径 */
    {
        int32_t i, n = tk_template_elem_count(job->tpl);
        for (i = 0; i < n; i++) {
            TkElemDesc d;
            if (tk_template_elem_at(job->tpl, i, &d) == TK_OK && d.type == TK_ELEM_REPORT)
                return wp_print_report(job, report);
        }
    }
    copies = job->copies > 0 ? job->copies : m.copies;
    if (copies > WP_MAX_COPIES || job->startIndex < 0) return TK_E_INVALID_ARG;
    if (job->profile) pf = job->profile; else { tk_profile_default(&defProf); pf = &defProf; }

    /* 预检：针式票据上数值被静默截断（如 13120.80 -> 13120.8）是事故。出纸之前先逐联排版统计，
    ** 有截断且调用方未声明 TK_PRINT_ALLOW_TRUNCATE 就返回 TK_E_TRUNCATED，不打开打印机、不走纸。 */
    {
        int32_t k, trunc = 0, firstId = 0;
        for (k = 1; k <= copies; k++) {
            TkDisplayList *pdl = NULL;
            TkLayoutInfo pinfo;
            TkLayoutOptions popt;
            memset(&popt, 0, sizeof popt);
            popt.copyIndex = k; popt.startIndex = job->startIndex; popt.pageNo = 1;
            r = tk_layout(job->tpl, job->fields, &popt, &pdl, &pinfo);
            tk_dl_free(pdl);
            if (r != TK_OK) return r;
            if (pinfo.truncatedTexts > 0) { trunc += pinfo.truncatedTexts; if (!firstId) firstId = pinfo.firstTruncatedId; }
        }
        if (report) { report->truncatedTexts = trunc; report->firstTruncatedId = firstId; }
        if (trunc > 0 && !(job->flags & TK_PRINT_ALLOW_TRUNCATE)) return TK_E_TRUNCATED;
    }

    {   int usedUser = 0;
        r = wp_open(job->printerName, m.paperW, m.paperH, (const DEVMODEW *)job->devmode, &usedUser, &dev);
        if (r != TK_OK) return r;
        dW = dev.physW > m.paperW ? dev.physW - m.paperW : m.paperW - dev.physW;
        dH = dev.physH > m.paperH ? dev.physH - m.paperH : m.paperH - dev.physH;
        if (report) { report->dpiX = dev.dpiX; report->dpiY = dev.dpiY; report->paperW = dev.physW; report->paperH = dev.physH; }
        /* 用户自带打印设置（devmode）时不校验纸张：内容按模板坐标原样输出到纸张左上角，
         * 与旧磅单路径一致；仅在库自己请求纸张时才校验。 */
        if (!usedUser && (dW > WP_PAPER_TOL || dH > WP_PAPER_TOL)) { wp_close(&dev); return TK_E_PAPER; }
    }

    memset(&glyph, 0, sizeof glyph);
    if (pf->mode == TK_MODE_RASTER) {
        r = tkw_glyph_gdi_create(&glyph);
        if (r != TK_OK) { wp_close(&dev); return r; }
        haveGlyph = 1;
    }
    jobName = tkI_w_from_utf8(job->jobName && *job->jobName ? job->jobName : "cticket");
    if (!jobName) { if (haveGlyph) tkw_glyph_gdi_destroy(&glyph); wp_close(&dev); return TK_E_NOMEM; }
    memset(&di, 0, sizeof di);
    di.cbSize = (int)sizeof di;
    di.lpszDocName = jobName;
    if (StartDocW(dev.dc, &di) <= 0) r = TK_E_PRINTER; else docStarted = 1;

    for (i = 1; r == TK_OK && i <= copies; i++) {
        TkDisplayList *dl = NULL;
        TkLayoutInfo info;
        TkLayoutOptions opt;
        int32_t ox, oy;
        memset(&opt, 0, sizeof opt);
        opt.copyIndex = i; opt.startIndex = job->startIndex; opt.pageNo = 1;
        r = tk_layout(job->tpl, job->fields, &opt, &dl, &info);
        if (r != TK_OK) break;
        if (StartPage(dev.dc) <= 0) { tk_dl_free(dl); r = TK_E_PRINTER; break; }
        ox = -dev.offPxX + tk_mm_to_px(pf->offsetX, dev.dpiX);
        oy = -dev.offPxY + tk_mm_to_px(pf->offsetY + (TkUnit)(i - 1) * pf->feedAdjust, dev.dpiY);
        SetMapMode(dev.dc, MM_TEXT);
        SetViewportOrgEx(dev.dc, ox, oy, NULL);
        r = (pf->mode == TK_MODE_RASTER) ? wp_draw_raster(&dev, dl, pf, &glyph, m.paperW, m.paperH)
                                         : wp_draw_text(&dev, dl, pf);
        tk_dl_free(dl);
        if (EndPage(dev.dc) <= 0 && r == TK_OK) r = TK_E_PRINTER;
        if (r == TK_OK && report) {
            report->pagesPrinted++;
            if (info.hasMore) report->hasMore = 1;
            if (info.detailShown > report->detailShown) report->detailShown = info.detailShown;
        }
    }
    if (docStarted) {
        if (r == TK_OK) { if (EndDoc(dev.dc) <= 0) r = TK_E_PRINTER; }      /* EndDoc 失败：假成功会让宿主以为已出纸 */
        else AbortDoc(dev.dc);
    }
    tkI_free(jobName);
    if (haveGlyph) tkw_glyph_gdi_destroy(&glyph);
    wp_close(&dev);
    return r;
}

/* ------------------------------ 打印机选择 ------------------------------ */
static TkResult wp_copy_name(const wchar_t *w, char *buf, int32_t size) {
    char *u = tkI_w_to_utf8(w);
    size_t n;
    if (!u) return TK_E_NOMEM;
    n = strlen(u);
    if (n + 1 > (size_t)size) { tkI_free(u); return TK_E_LIMIT; }
    memcpy(buf, u, n + 1);
    tkI_free(u);
    return TK_OK;
}

TkResult tkw_default_printer(char *nameBuf, int32_t bufSize) {
    DWORD n = 0;
    wchar_t *w;
    TkResult r;
    if (!nameBuf || bufSize < 1) return TK_E_INVALID_ARG;
    nameBuf[0] = '\0';
    GetDefaultPrinterW(NULL, &n);
    if (n == 0) return TK_E_NOTFOUND;
    w = (wchar_t *)tkI_malloc((size_t)n * sizeof(wchar_t));
    if (!w) return TK_E_NOMEM;
    if (!GetDefaultPrinterW(w, &n)) { tkI_free(w); return TK_E_NOTFOUND; }
    r = wp_copy_name(w, nameBuf, bufSize);
    tkI_free(w);
    return r;
}

TkResult tkw_pick_printer(void *hwndOwner, char *nameBuf, int32_t bufSize) {
    PRINTDLGW pd;
    TkResult r = TK_E_PRINTER;
    if (!nameBuf || bufSize < 1) return TK_E_INVALID_ARG;
    nameBuf[0] = '\0';
    memset(&pd, 0, sizeof pd);
    pd.lStructSize = sizeof pd;
    pd.hwndOwner = (HWND)hwndOwner;
    pd.Flags = PD_NOPAGENUMS | PD_NOSELECTION | PD_USEDEVMODECOPIESANDCOLLATE;   /* 点“确定”后对话框自行分配 hDevMode/hDevNames，由下面释放 */
    if (!PrintDlgW(&pd)) return CommDlgExtendedError() == 0 ? TK_E_CANCELLED : TK_E_PRINTER;
    if (pd.hDevNames) {
        DEVNAMES *dn = (DEVNAMES *)GlobalLock(pd.hDevNames);
        if (dn) {
            r = wp_copy_name((const wchar_t *)((const char *)dn + dn->wDeviceOffset * sizeof(wchar_t)), nameBuf, bufSize);
            GlobalUnlock(pd.hDevNames);
        }
    }
    if (pd.hDevMode) GlobalFree(pd.hDevMode);
    if (pd.hDevNames) GlobalFree(pd.hDevNames);
    return r;
}

/* ------------------------------ 校准页 ------------------------------ */
static void cal_line(TkTemplate *t, TkUnit x0, TkUnit y0, TkUnit x1, TkUnit y1) {
    TkElemDesc d;
    memset(&d, 0, sizeof d);
    d.type = TK_ELEM_LINE; d.rect.left = x0; d.rect.top = y0; d.rect.right = x1; d.rect.bottom = y1;
    d.penWidth = 14; d.vertical = (x0 == x1);
    tk_template_elem_add(t, &d, NULL);
}
static void cal_text(TkTemplate *t, int row, int col, int span, const char *s) {
    TkElemDesc d;
    memset(&d, 0, sizeof d);
    d.type = TK_ELEM_TEXT; d.text = s; d.row = row; d.col = col; d.span = span;
    tk_template_elem_add(t, &d, NULL);
}

/* 校准页：四角十字线(距纸边 10mm) + 顶/左 10mm 刻度 + 说明文字。
** 用法见 docs/PRINTER_GUIDE.md：量取十字线中心到纸边的实际距离，与 10mm 之差即为偏移。 */
TkResult tkw_print_calibration(const char *printerName, const TkPrinterProfile *profile) {
    WpDev dev;
    TkTemplate *t = NULL;
    TkFieldSet *fs = NULL;
    TkTemplateMeta m;
    TkPrintJob job;
    TkPrinterProfile pf;
    TkUnit W, H, x;
    char line[96];
    TkResult r = wp_open(printerName, 0, 0, NULL, NULL, &dev);
    if (r != TK_OK) return r;
    W = dev.physW; H = dev.physH;
    wp_close(&dev);
    if (W < TK_MM(60) || H < TK_MM(60)) return TK_E_PAPER;

    memset(&m, 0, sizeof m);
    m.name = "calibration"; m.paperW = W; m.paperH = H; m.copies = 1;
    m.grid.cpi = TK_CPI_10; m.grid.lpi = TK_LPI_6;
    r = tk_template_new(&m, &t);
    if (r != TK_OK) return r;
    {
        static const int cx[2] = { 0, 1 }, cy[2] = { 0, 1 };
        int a, b;
        for (a = 0; a < 2; a++) for (b = 0; b < 2; b++) {
            TkUnit px = cx[a] ? W - TK_MM(10) : TK_MM(10), py = cy[b] ? H - TK_MM(10) : TK_MM(10);
            cal_line(t, px - TK_MM(5), py, px + TK_MM(5), py);
            cal_line(t, px, py - TK_MM(5), px, py + TK_MM(5));
        }
    }
    for (x = TK_MM(20); x < W - TK_MM(10); x += TK_MM(10)) cal_line(t, x, TK_MM(15), x, TK_MM(18));
    for (x = TK_MM(20); x < H - TK_MM(10); x += TK_MM(10)) cal_line(t, TK_MM(15), x, TK_MM(18), x);
    cal_text(t, 4, 8, 60, "cticket calibration page");
    cal_text(t, 5, 8, 70, "Crosses are 10mm from each paper edge; ticks every 10mm.");
    if (profile) {
        sprintf(line, "offsetX=%d offsetY=%d feedAdjust=%d (0.01mm)", (int)profile->offsetX, (int)profile->offsetY, (int)profile->feedAdjust);
        cal_text(t, 6, 8, 70, line);
    }
    tk_fields_new(&fs);
    if (profile) pf = *profile; else tk_profile_default(&pf);
    memset(&job, 0, sizeof job);
    job.tpl = t; job.fields = fs; job.printerName = printerName; job.profile = &pf;
    job.jobName = "cticket calibration"; job.copies = 1;
    r = tkw_print(&job, NULL);
    tk_fields_free(fs);
    tk_template_free(t);
    return r;
}
#endif
