/*
** FILE   tk_win_preview.c                                  LAYER L4 (Win32)
** ROLE   预览子窗口：布局 -> 光栅(单色) -> 缩放显示。
** OWNS   tkw_preview_*
** DEPENDS tk_layout、tk_raster、tk_win_font、tk_win_common、<windows.h>
** MUST NOT 修改模板/字段；自建绘制逻辑（只显示光栅器的位图）
** RULES
**  V1 窗口类 "CticketPreview"，首次 create 时注册（以宿主 exe 的模块句柄）。
**     窗口状态指针存 GWLP_USERDATA，在 WM_NCCREATE 取得所有权，WM_NCDESTROY 释放。
**  V2 预览位图固定 PV_DPI(300) 渲染并缓存；仅 set_source / refresh 后置脏，下一次 WM_PAINT 重建。
**  V3 显示：StretchDIBits + BLACKONWHITE（缩小时保留黑点，结果仍是严格黑白），纵横比保持，
**     四周灰底，纸张加 1px 黑框；绝不出现彩色/灰度。
**  V4 tpl/fields/opt.copyName 为借用指针，窗口不拥有；销毁时只释放自己的位图与字形实例。
**  V5 交互：Ctrl+滚轮缩放(10%~800%，100%=96dpi 实际大小)，滚轮平移，左键拖动平移；
**     set_zoom(0)=适应窗口。
**  V6 渲染失败时在窗口内显示 tk_strerror 文本，不弹对话框。
**  V6b 交互：悬停/点击经回调通知；点击=按下与抬起之间移动不超过 3 像素。命中测试用
**     tk_hit_test（模板几何，与字段值无关），客户区->纸面坐标按“当前显示矩形”做向下取整的整数换算，
**     线条容差 = 3 个屏幕像素折算成纸面单位。选中元素用 DrawFocusRect 虚线框标出（UI 装饰，不进入纸面位图）。
**  V8 报表（0.6.0）：tkw_preview_set_report 设置报表来源（内部持有 TkReportPages），
**     set_page 翻页（重建仅栅格化当前页）；set_source 会切回单页模式并释放报表页。
**  V7 全部函数只能在窗口所属线程调用；hwnd 不是本库创建的窗口返回 TK_E_INVALID_ARG。
** STATUS 已实现（未经真机编译验证）
*/
#include "tk_internal.h"
#ifndef CTICKET_OMIT_WIN32
#include <windows.h>

#define PV_CLASS L"CticketPreview"
#define PV_DPI   300
#define PV_MARGIN 8

typedef struct PvState {
    const TkTemplate *tpl;
    const TkFieldSet *fields;
    TkLayoutOptions   opt;
    int               hasOpt;
    TkBitmap         *bm;
    int               dirty, owned, zoom;       /* zoom: 0=适应窗口，否则百分比 */
    TkResult          err;
    int               panX, panY, dragging, dragX, dragY, panX0, panY0;
    TkGlyphRasterizer glyph;
    int               haveGlyph;
    TkPreviewCb       cb;
    void             *cbUser;
    int32_t           selId;
    int               downX, downY, moved;
    TkReportPages    *pages;                     /* 0.6.0：报表模式（非 NULL 时有效） */
    const TkReportLayoutOptions *ropt;           /* 借用 */
    int32_t           pageNo, pageCount;
} PvState;

static LRESULT CALLBACK pv_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

static PvState *pv_of(void *hwnd) {
    if (!hwnd || !IsWindow((HWND)hwnd)) return NULL;
    if (GetWindowLongPtrW((HWND)hwnd, GWLP_WNDPROC) != (LONG_PTR)pv_proc) return NULL;
    return (PvState *)GetWindowLongPtrW((HWND)hwnd, GWLP_USERDATA);
}

static void pv_rebuild(PvState *s) {
    const TkDisplayList *dl = NULL;
    if (s->bm) { tk_bitmap_free(s->bm); s->bm = NULL; }
    s->dirty = 0;
    s->err = TK_OK;
    if (!s->tpl) return;
    if (!s->haveGlyph) {
        s->err = tkw_glyph_gdi_create(&s->glyph);
        if (s->err != TK_OK) return;
        s->haveGlyph = 1;
    }
    if (s->pages) {                                        /* 报表模式：只栅格化当前页 */
        dl = tk_report_pages_at(s->pages, s->pageNo);
        if (!dl) { s->err = TK_E_NOTFOUND; return; }
        s->err = tk_raster_render(dl, PV_DPI, PV_DPI, &s->glyph, &s->bm);
        return;
    }
    {
        TkDisplayList *dl1 = NULL;
        s->err = tk_layout(s->tpl, s->fields, s->hasOpt ? &s->opt : NULL, &dl1, NULL);
        if (s->err != TK_OK) return;
        s->err = tk_raster_render(dl1, PV_DPI, PV_DPI, &s->glyph, &s->bm);
        tk_dl_free(dl1);
    }
}

static void pv_dest(PvState *s, const RECT *rc, int *x, int *y, int *w, int *h) {
    int cw = rc->right - rc->left, ch = rc->bottom - rc->top;
    int64_t dw, dh;
    if (s->zoom == 0) {
        int64_t aw = cw - 2 * PV_MARGIN, ah = ch - 2 * PV_MARGIN;
        if (aw < 1) aw = 1;
        if (ah < 1) ah = 1;
        dw = aw; dh = dw * s->bm->height / s->bm->width;
        if (dh > ah) { dh = ah; dw = dh * s->bm->width / s->bm->height; }
    } else {
        dw = (int64_t)s->bm->width * 96 * s->zoom / ((int64_t)s->bm->dpiX * 100);
        dh = (int64_t)s->bm->height * 96 * s->zoom / ((int64_t)s->bm->dpiY * 100);
    }
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    if (dw + 2 * PV_MARGIN <= cw) *x = (int)((cw - dw) / 2);
    else { int lo = (int)(cw - dw - PV_MARGIN), hi = PV_MARGIN; if (s->panX < lo) s->panX = lo; if (s->panX > hi) s->panX = hi; *x = s->panX; }
    if (dh + 2 * PV_MARGIN <= ch) *y = (int)((ch - dh) / 2);
    else { int lo = (int)(ch - dh - PV_MARGIN), hi = PV_MARGIN; if (s->panY < lo) s->panY = lo; if (s->panY > hi) s->panY = hi; *y = s->panY; }
    *w = (int)dw; *h = (int)dh;
}

static int64_t pv_fdiv(int64_t a, int64_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

/* 当前显示矩形（客户区坐标）；没有可显示内容返回 0。必要时先重建位图。 */
static int pv_shown(PvState *s, HWND hwnd, int *x, int *y, int *w, int *h) {
    RECT rc;
    if (!s->tpl) return 0;
    if (s->dirty) pv_rebuild(s);
    if (!s->bm) return 0;
    GetClientRect(hwnd, &rc);
    pv_dest(s, &rc, x, y, w, h);
    return 1;
}

static TkResult pv_hit(PvState *s, HWND hwnd, int cx, int cy, TkHit *out) {
    TkTemplateMeta m;
    int x, y, w, h;
    int64_t tol;
    if (!pv_shown(s, hwnd, &x, &y, &w, &h)) return TK_E_NOTFOUND;
    memset(&m, 0, sizeof m);
    if (tk_template_get_meta(s->tpl, &m) != TK_OK || w <= 0 || m.paperW <= 0) return TK_E_NOTFOUND;
    tol = (int64_t)3 * m.paperW / w; if (tol < 1) tol = 1;
    return tk_hit_test(s->tpl, (TkUnit)pv_fdiv((int64_t)(cx - x) * m.paperW, w), (TkUnit)pv_fdiv((int64_t)(cy - y) * m.paperH, h), (TkUnit)tol, out);
}

static void pv_notify(PvState *s, HWND hwnd, TkPreviewEvent ev, int cx, int cy) {
    TkHit hit;
    if (s->cb && pv_hit(s, hwnd, cx, cy, &hit) == TK_OK) s->cb(s->cbUser, ev, &hit);
}

static void pv_paint(HWND hwnd, PvState *s) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    RECT rc;
    GetClientRect(hwnd, &rc);
    FillRect(dc, &rc, GetSysColorBrush(COLOR_APPWORKSPACE));
    if (s) {
        if (s->dirty) pv_rebuild(s);
        if (s->bm) {
            TkiDibInfo bi;
            RECT fr;
            int x, y, w, h;
            pv_dest(s, &rc, &x, &y, &w, &h);
            fr.left = x - 1; fr.top = y - 1; fr.right = x + w + 1; fr.bottom = y + h + 1;
            FrameRect(dc, &fr, (HBRUSH)GetStockObject(BLACK_BRUSH));
            tkI_w_dibinfo(s->bm, &bi);
            SetStretchBltMode(dc, BLACKONWHITE);
            StretchDIBits(dc, x, y, w, h, 0, 0, s->bm->width, s->bm->height, s->bm->bits,
                          (const BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY);
            if (s->selId > 0) {                                  /* 选中元素的虚线框（UI 装饰） */
                TkRect b; TkTemplateMeta m; RECT sr;
                if (tk_elem_bounds(s->tpl, s->selId, &b) == TK_OK && tk_template_get_meta(s->tpl, &m) == TK_OK) {
                    sr.left = x + (int)((int64_t)b.left * w / m.paperW) - 2;   sr.right = x + (int)((int64_t)b.right * w / m.paperW) + 2;
                    sr.top = y + (int)((int64_t)b.top * h / m.paperH) - 2;     sr.bottom = y + (int)((int64_t)b.bottom * h / m.paperH) + 2;
                    DrawFocusRect(dc, &sr);
                }
            }
        } else if (s->tpl && s->err != TK_OK) {
            const char *msg = tk_strerror(s->err);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(255, 255, 255));
            TextOutA(dc, 12, 12, msg, (int)strlen(msg));
        }
    }
    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK pv_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    PvState *s = (PvState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    switch (msg) {
    case WM_NCCREATE: {
        const CREATESTRUCTW *cs = (const CREATESTRUCTW *)lp;
        s = (PvState *)cs->lpCreateParams;
        if (s) { s->owned = 1; SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)s); }
        return DefWindowProcW(hwnd, msg, wp, lp); }
    case WM_NCDESTROY:
        if (s) {
            if (s->bm) tk_bitmap_free(s->bm);
            if (s->haveGlyph) tkw_glyph_gdi_destroy(&s->glyph);
            tk_report_pages_free(s->pages);
            tkI_free(s);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: pv_paint(hwnd, s); return 0;
    case WM_SIZE: InvalidateRect(hwnd, NULL, FALSE); return 0;
    case WM_MOUSEWHEEL:
        if (s && s->bm) {
            int delta = (short)HIWORD(wp);
            if (LOWORD(wp) & MK_CONTROL) {
                int z = s->zoom ? s->zoom : 100;
                z = delta > 0 ? z * 5 / 4 : z * 4 / 5;
                s->zoom = z < 10 ? 10 : (z > 800 ? 800 : z);
            } else if (s->zoom) {
                s->panY += delta / 2;
            }
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN:
        if (s) { s->dragging = 1; s->moved = 0; s->dragX = (short)LOWORD(lp); s->dragY = (short)HIWORD(lp); s->panX0 = s->panX; s->panY0 = s->panY; SetCapture(hwnd); }
        return 0;
    case WM_MOUSEMOVE:
        if (s && s->dragging) {
            int dx = (short)LOWORD(lp) - s->dragX, dy = (short)HIWORD(lp) - s->dragY;
            if (dx > 3 || dx < -3 || dy > 3 || dy < -3) s->moved = 1;
            if (s->zoom) { s->panX = s->panX0 + dx; s->panY = s->panY0 + dy; InvalidateRect(hwnd, NULL, FALSE); }
        } else if (s) {
            pv_notify(s, hwnd, TK_PV_HOVER, (short)LOWORD(lp), (short)HIWORD(lp));
        }
        return 0;
    case WM_LBUTTONUP:
        if (s) {
            int wasDrag = s->dragging;
            s->dragging = 0;
            ReleaseCapture();
            if (wasDrag && !s->moved) pv_notify(s, hwnd, TK_PV_CLICK, (short)LOWORD(lp), (short)HIWORD(lp));
        } else {
            ReleaseCapture();
        }
        return 0;
    case WM_CAPTURECHANGED: if (s) s->dragging = 0; return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

TkResult tkw_preview_create(void *hwndParent, int32_t x, int32_t y, int32_t w, int32_t h, void **outHwnd) {
    HINSTANCE hi = GetModuleHandleW(NULL);
    WNDCLASSEXW wc;
    PvState *s;
    HWND hwnd;
    if (outHwnd) *outHwnd = NULL;
    if (!outHwnd || !hwndParent) return TK_E_INVALID_ARG;
    if (!GetClassInfoExW(hi, PV_CLASS, &wc)) {
        memset(&wc, 0, sizeof wc);
        wc.cbSize = sizeof wc;
        wc.lpfnWndProc = pv_proc;
        wc.hInstance = hi;
        wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
        wc.lpszClassName = PV_CLASS;
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return TK_E_PLATFORM;
    }
    s = (PvState *)tkI_calloc(1, sizeof *s);
    if (!s) return TK_E_NOMEM;
    s->dirty = 1;
    hwnd = CreateWindowExW(0, PV_CLASS, L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, x, y, w, h,
                           (HWND)hwndParent, NULL, hi, s);
    if (!hwnd) { if (!s->owned) tkI_free(s); return TK_E_PLATFORM; }
    *outHwnd = hwnd;
    return TK_OK;
}

TkResult tkw_preview_set_source(void *hwnd, const TkTemplate *tpl, const TkFieldSet *fields, const TkLayoutOptions *opt) {
    PvState *s = pv_of(hwnd);
    if (!s) return TK_E_INVALID_ARG;
    tk_report_pages_free(s->pages);                     /* 切回单页模式（0.6.0） */
    s->pages = NULL; s->pageCount = 0; s->pageNo = 0;
    s->tpl = tpl; s->fields = fields;
    s->hasOpt = opt != NULL;
    if (opt) s->opt = *opt;
    s->dirty = 1;
    InvalidateRect((HWND)hwnd, NULL, FALSE);
    return TK_OK;
}

TkResult tkw_preview_set_report(void *hwnd, const TkTemplate *tpl,
                                const TkFieldSet *fields, const TkReportLayoutOptions *ropt) {
    PvState *s = pv_of(hwnd);
    TkReportPages *pg = NULL;
    TkResult r;
    if (!s) return TK_E_INVALID_ARG;
    if (!tpl) return TK_E_INVALID_ARG;
    r = tk_report_layout(tpl, fields, ropt, &pg, NULL);
    if (r != TK_OK) return r;
    tk_report_pages_free(s->pages);
    s->pages = pg;
    s->pageCount = tk_report_pages_count(pg);
    s->pageNo = 1;
    s->tpl = tpl; s->fields = fields; s->ropt = ropt;
    s->dirty = 1;
    InvalidateRect((HWND)hwnd, NULL, FALSE);
    return TK_OK;
}

TkResult tkw_preview_set_page(void *hwnd, int32_t pageIdx, int32_t *curPage) {
    PvState *s = pv_of(hwnd);
    if (curPage) *curPage = 0;
    if (!s) return TK_E_INVALID_ARG;
    if (!s->pages) return TK_E_NOTFOUND;
    if (pageIdx < 1) pageIdx = 1;
    if (pageIdx > s->pageCount) pageIdx = s->pageCount;
    s->pageNo = pageIdx;
    s->dirty = 1;
    InvalidateRect((HWND)hwnd, NULL, FALSE);
    if (curPage) *curPage = s->pageNo;
    return TK_OK;
}

TkResult tkw_preview_refresh(void *hwnd) {
    PvState *s = pv_of(hwnd);
    if (!s) return TK_E_INVALID_ARG;
    if (s->pages) {                                       /* 报表模式：重排全部页（0.6.0） */
        TkReportPages *pg = NULL;
        TkResult r = tk_report_layout(s->tpl, s->fields, s->ropt, &pg, NULL);
        if (r == TK_OK) {
            tk_report_pages_free(s->pages);
            s->pages = pg;
            s->pageCount = tk_report_pages_count(pg);
            if (s->pageNo > s->pageCount) s->pageNo = s->pageCount;
        } else {
            s->err = r;
        }
    }
    s->dirty = 1;
    InvalidateRect((HWND)hwnd, NULL, FALSE);
    return TK_OK;
}

TkResult tkw_preview_set_zoom(void *hwnd, int32_t percent) {
    PvState *s = pv_of(hwnd);
    if (!s) return TK_E_INVALID_ARG;
    if (percent != 0 && (percent < 10 || percent > 800)) return TK_E_INVALID_ARG;
    s->zoom = percent; s->panX = s->panY = 0;
    InvalidateRect((HWND)hwnd, NULL, FALSE);
    return TK_OK;
}

TkResult tkw_preview_set_callback(void *hwnd, TkPreviewCb cb, void *user) {
    PvState *s = pv_of(hwnd);
    if (!s) return TK_E_INVALID_ARG;
    s->cb = cb; s->cbUser = user;
    return TK_OK;
}

TkResult tkw_preview_hit(void *hwnd, int32_t cx, int32_t cy, TkHit *out) {
    PvState *s = pv_of(hwnd);
    if (out) memset(out, 0, sizeof *out);
    if (!s || !out) return TK_E_INVALID_ARG;
    return pv_hit(s, (HWND)hwnd, cx, cy, out);
}

TkResult tkw_preview_select(void *hwnd, int32_t elemId) {
    PvState *s = pv_of(hwnd);
    if (!s || elemId < 0) return TK_E_INVALID_ARG;
    s->selId = elemId;
    InvalidateRect((HWND)hwnd, NULL, FALSE);
    return TK_OK;
}
#endif
