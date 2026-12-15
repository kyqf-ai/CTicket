#include <stdlib.h>
#include <string.h>
#include "mock_win.h"

MockWin g_mock;

enum { K_MEMDC = 1, K_PRNDC, K_BMP, K_FONT, K_STOCK, K_PRINTER, K_PAINTDC };
typedef struct Obj { int kind, sel; } Obj;
typedef struct Bmp { Obj o; int w, h, stride; uint8_t *bits; } Bmp;
typedef struct Font { Obj o; int h, w, weight; wchar_t face[32]; } Font;
typedef struct Dc { Obj o; Bmp *bmp; Font *font; int physW, physH; } Dc;

static Obj defBmp = { K_STOCK, 0 }, defFont = { K_STOCK, 0 }, stockBrush = { K_STOCK, 0 };
static Dc paintDc;
static int tmH(const Dc *dc) { return (dc->font ? dc->font->h : 12) + 2; }

void mock_reset(void) {
    memset(&g_mock, 0, sizeof g_mock);
    g_mock.dpiX = g_mock.dpiY = 180; g_mock.offX = 15; g_mock.offY = 20; g_mock.honorCustomPaper = 1;
}

/* ------------------------------ 字符串转换（UTF-8 <-> wchar_t 码点） ------------------------------ */
int MultiByteToWideChar(UINT cp, DWORD fl, LPCSTR s, int n, LPWSTR d, int cap) {
    const unsigned char *p = (const unsigned char *)s; int out = 0; (void)cp;
    if (n != -1) return 0;
    for (;; ) {
        unsigned c = *p, k = 1, v;
        if (c < 0x80) v = c;
        else if (c >= 0xC2 && c < 0xE0) { v = c & 31; k = 2; }
        else if (c >= 0xE0 && c < 0xF0) { v = c & 15; k = 3; }
        else if (c >= 0xF0 && c < 0xF5) { v = c & 7; k = 4; }
        else { if (fl & MB_ERR_INVALID_CHARS) return 0; v = 0xFFFD; }
        { unsigned i; for (i = 1; i < k; i++) { if ((p[i] & 0xC0) != 0x80) { if (fl & MB_ERR_INVALID_CHARS) return 0; v = 0xFFFD; k = i; break; } v = (v << 6) | (p[i] & 63); } }
        if (d && out < cap) d[out] = (wchar_t)v;
        out++;
        if (c == 0) break;
        p += k;
    }
    return out;
}
int WideCharToMultiByte(UINT cp, DWORD fl, LPCWSTR w, int n, char *d, int cap, const char *def, BOOL *used) {
    int out = 0; (void)cp; (void)fl; (void)def; (void)used;
    if (n != -1) return 0;
    for (;; w++) {
        unsigned v = (unsigned)*w; char b[4]; int k, i;
        if (v < 0x80) { b[0] = (char)v; k = 1; }
        else if (v < 0x800) { b[0] = (char)(0xC0 | (v >> 6)); b[1] = (char)(0x80 | (v & 63)); k = 2; }
        else if (v < 0x10000) { b[0] = (char)(0xE0 | (v >> 12)); b[1] = (char)(0x80 | ((v >> 6) & 63)); b[2] = (char)(0x80 | (v & 63)); k = 3; }
        else { b[0] = (char)(0xF0 | (v >> 18)); b[1] = (char)(0x80 | ((v >> 12) & 63)); b[2] = (char)(0x80 | ((v >> 6) & 63)); b[3] = (char)(0x80 | (v & 63)); k = 4; }
        for (i = 0; i < k; i++) { if (d && out < cap) d[out] = b[i]; out++; }
        if (v == 0) break;
    }
    return out;
}
DWORD GetGuiResources(HANDLE h, DWORD f) { (void)h; (void)f; return (DWORD)g_mock.liveGdi; }
HANDLE GetCurrentProcess(void) { return (HANDLE)1; }

/* ------------------------------ GDI 对象 ------------------------------ */
HFONT CreateFontW(int h, int w0, int w1, int w2, int weight, DWORD a, DWORD b, DWORD c, DWORD d, DWORD e, DWORD f, DWORD g, DWORD hh, LPCWSTR face) {
    Font *ft = (Font *)calloc(1, sizeof *ft);
    (void)w1; (void)w2; (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)hh;
    ft->o.kind = K_FONT; ft->h = h < 0 ? -h : h; ft->w = w0; ft->weight = weight;
    wcsncpy(ft->face, face, 31);
    g_mock.liveGdi++; g_mock.fontsCreated++;
    g_mock.lastFontH = ft->h; g_mock.lastFontW = w0; if (w0 > 0) g_mock.wideFonts++; g_mock.lastFontWeight = weight; wcsncpy(g_mock.lastFace, face, 31);
    return ft;
}
BOOL DeleteObject(HGDIOBJ h) {
    Obj *o = (Obj *)h;
    if (!o) return FALSE;
    if (o->kind == K_STOCK) return TRUE;
    if (o->sel > 0) { g_mock.badDelete++; return FALSE; }       /* 真实 GDI：被选入 DC 的对象删不掉 -> 泄漏 */
    if (o->kind == K_BMP) free(((Bmp *)o)->bits);
    free(o); g_mock.liveGdi--;
    return TRUE;
}
HDC CreateCompatibleDC(HDC h) { Dc *d = (Dc *)calloc(1, sizeof *d); (void)h; d->o.kind = K_MEMDC; g_mock.liveGdi++; g_mock.memDCs++; return d; }
BOOL DeleteDC(HDC h) {
    Dc *d = (Dc *)h;
    if (d->bmp || d->font) g_mock.leakedSelection++;             /* 删除 DC 前必须还原选入的对象 */
    if (d->bmp) d->bmp->o.sel--;
    if (d->font) d->font->o.sel--;
    free(d); g_mock.liveGdi--;
    return TRUE;
}
static void check_dib(const BITMAPINFO *bi) {
    const uint8_t *pal = (const uint8_t *)bi + bi->bmiHeader.biSize;
    if (bi->bmiHeader.biBitCount != 1 || bi->bmiHeader.biHeight >= 0 || bi->bmiHeader.biWidth <= 0 || bi->bmiHeader.biPlanes != 1 ||
        pal[0] != 255 || pal[1] != 255 || pal[2] != 255 || pal[4] != 0 || pal[5] != 0 || pal[6] != 0)
        g_mock.badDib++;                                         /* 必须是自上而下 1bpp，调色板 [0]=白 [1]=黑 */
}
HBITMAP CreateDIBSection(HDC dc, const BITMAPINFO *bi, UINT u, void **bits, HANDLE sec, DWORD off) {
    Bmp *b = (Bmp *)calloc(1, sizeof *b);
    (void)dc; (void)u; (void)sec; (void)off;
    check_dib(bi);
    b->o.kind = K_BMP; b->w = bi->bmiHeader.biWidth; b->h = -bi->bmiHeader.biHeight; b->stride = ((b->w + 31) / 32) * 4;
    b->bits = (uint8_t *)calloc((size_t)b->stride * (size_t)b->h, 1);
    *bits = b->bits; g_mock.liveGdi++;
    return b;
}
HGDIOBJ SelectObject(HDC hdc, HGDIOBJ obj) {
    Dc *dc = (Dc *)hdc; Obj *o = (Obj *)obj;
    if (o->kind == K_BMP || o == &defBmp) {
        Bmp *prev = dc->bmp;
        if (prev) prev->o.sel--;
        dc->bmp = (o == &defBmp) ? NULL : (Bmp *)o;
        if (dc->bmp) o->sel++;
        return prev ? (HGDIOBJ)prev : (HGDIOBJ)&defBmp;
    } else {
        Font *prev = dc->font;
        if (prev) prev->o.sel--;
        dc->font = (o == &defFont) ? NULL : (Font *)o;
        if (dc->font) o->sel++;
        return prev ? (HGDIOBJ)prev : (HGDIOBJ)&defFont;
    }
}
HGDIOBJ GetStockObject(int i) { (void)i; return &stockBrush; }
HBRUSH GetSysColorBrush(int i) { (void)i; return &stockBrush; }
int SetBkMode(HDC h, int m) { (void)h; (void)m; return 0; }
COLORREF SetTextColor(HDC h, COLORREF c) { (void)h; (void)c; return 0; }
UINT SetTextAlign(HDC h, UINT a) { (void)h; (void)a; return 0; }
BOOL GdiFlush(void) { return TRUE; }
BOOL GetTextMetricsW(HDC h, TEXTMETRICW *tm) { Dc *d = (Dc *)h; tm->tmHeight = tmH(d); tm->tmAscent = d->font ? d->font->h : 12; tm->tmDescent = 2;
    tm->tmInternalLeading = tm->tmExternalLeading = 0;
    tm->tmAveCharWidth = d->font ? (d->font->w > 0 ? d->font->w : d->font->h / 2) : 6;      /* 假度量：半角 = h/2；指定 lfWidth 则取之 */
    return TRUE; }
static int ext_w(const Dc *d, const wchar_t *w, int n) {
    int fh = d->font ? d->font->h : 12, half = (d->font && d->font->w > 0) ? d->font->w : fh / 2, i, sum = 0;
    for (i = 0; i < n; i++) sum += ((unsigned)w[i] >= 0x2E80u) ? 2 * half : half;  /* 假度量：半角 h/2（或 lfWidth），全角 2 倍半角 */
    return sum;
}
BOOL GetTextExtentPoint32W(HDC h, LPCWSTR w, int n, SIZE *sz) { Dc *d = (Dc *)h; sz->cx = ext_w(d, w, n); sz->cy = tmH(d); return TRUE; }
BOOL TextOutW(HDC h, int x, int y, LPCWSTR w, int n) {
    Dc *d = (Dc *)h;
    if (d->o.kind == K_PRNDC) {
        if (!g_mock.pageOpen) g_mock.orderErrors++;
        if (g_mock.textN < 512) { g_mock.textX[g_mock.textN] = x; g_mock.textY[g_mock.textN] = y; g_mock.textCh[g_mock.textN] = w[0]; g_mock.textN++; }
    } else {
        g_mock.memTextOuts++;
    }
    if (d->bmp) {                                                  /* 在 DIB 里画出实心字块（1=黑） */
        int bw = ext_w(d, w, n), bh = tmH(d), xx, yy;
        for (yy = y; yy < y + bh; yy++) for (xx = x; xx < x + bw; xx++)
            if (xx >= 0 && yy >= 0 && xx < d->bmp->w && yy < d->bmp->h) d->bmp->bits[(size_t)yy * d->bmp->stride + (xx >> 3)] |= (uint8_t)(0x80u >> (xx & 7));
    }
    return TRUE;
}
BOOL TextOutA(HDC h, int x, int y, LPCSTR s, int n) {
    (void)h; (void)x; (void)y; g_mock.textOutsA++;
    if (n > 127) n = 127;
    memcpy(g_mock.lastErrText, s, (size_t)n); g_mock.lastErrText[n] = 0;
    return TRUE;
}
int FillRect(HDC h, const RECT *rc, HBRUSH b) {
    (void)b;
    if (((Obj *)h)->kind == K_PRNDC && !g_mock.pageOpen) g_mock.orderErrors++;
    if (g_mock.fillN < 512) g_mock.fills[g_mock.fillN++] = *rc;
    return 1;
}
BOOL DrawFocusRect(HDC h, const RECT *rc) { (void)h; g_mock.focusRects++; g_mock.lastFocus = *rc; return TRUE; }
int FrameRect(HDC h, const RECT *rc, HBRUSH b) { (void)h; (void)rc; (void)b; g_mock.frameRects++; return 1; }
int SetStretchBltMode(HDC h, int m) { (void)h; return m; }
int StretchDIBits(HDC h, int dx, int dy, int dw, int dh, int sx, int sy, int sw, int sh, const void *bits, const BITMAPINFO *bi, UINT u, DWORD rop) {
    MockStretch *m; int stride, i, n;
    (void)u; (void)rop;
    check_dib(bi);
    if (((Obj *)h)->kind == K_PRNDC && !g_mock.pageOpen) g_mock.orderErrors++;
    g_mock.stretchCalls++;
    if (g_mock.failStretch) return 0;
    if (g_mock.stretchN < 16) g_mock.stretchN++;
    else memmove(&g_mock.stretches[0], &g_mock.stretches[1], 15 * sizeof(MockStretch));
    m = &g_mock.stretches[g_mock.stretchN - 1];
    m->dx = dx; m->dy = dy; m->dw = dw; m->dh = dh; m->sx = sx; m->sy = sy; m->sw = sw; m->sh = sh; m->mode = 0;
    stride = ((bi->bmiHeader.biWidth + 31) / 32) * 4; n = stride * (-bi->bmiHeader.biHeight); m->popcount = 0;
    for (i = 0; i < n; i++) { unsigned v = ((const uint8_t *)bits)[i]; while (v) { m->popcount += (int)(v & 1u); v >>= 1; } }
    return sh;
}

/* ------------------------------ 打印假脱机 ------------------------------ */
BOOL GetDefaultPrinterW(LPWSTR buf, LPDWORD n) {
    if (g_mock.noDefaultPrinter) { *n = 0; return FALSE; }
    if (!buf) { *n = 12; return FALSE; }
    wcscpy(buf, L"MockPrinter"); *n = 12; return TRUE;
}
BOOL OpenPrinterW(LPWSTR name, PHANDLE h, void *def) {
    Obj *o; (void)def;
    if (g_mock.failOpenPrinter || wcscmp(name, L"MockPrinter") != 0) return FALSE;
    o = (Obj *)calloc(1, sizeof *o); o->kind = K_PRINTER; *h = o; g_mock.livePrinters++;
    return TRUE;
}
BOOL ClosePrinter(HANDLE h) { free(h); g_mock.livePrinters--; return TRUE; }
LONG DocumentPropertiesW(HWND hw, HANDLE hp, LPWSTR name, DEVMODEW *out, DEVMODEW *in, DWORD mode) {
    (void)hp; (void)name; (void)hw;
    if (mode == 0) return (LONG)sizeof(DEVMODEW) + 16;
    if ((mode & DM_IN_BUFFER) && g_mock.failDocPropsMerge > 0) { g_mock.failDocPropsMerge--; return -1; }   /* 拒绝 N 次后放行 */
    if ((mode & DM_OUT_BUFFER) && !(mode & DM_IN_BUFFER)) {          /* 取默认：A4 竖向（0.1mm） */
        memset(out, 0, sizeof *out); out->dmPaperSize = 9; out->dmPaperLength = 2970; out->dmPaperWidth = 2100; out->dmCopies = 1;
    } else if ((mode & DM_IN_BUFFER) && (mode & DM_OUT_BUFFER) && out == in && g_mock.narrowPrinter) {
        out->dmPaperSize = DMPAPER_USER; out->dmPaperLength = 1016; out->dmPaperWidth = 2100;   /* 针式窄纸：拒收 A4 */
    } else if ((mode & DM_IN_BUFFER) && (mode & DM_OUT_BUFFER) && out == in && !g_mock.honorCustomPaper) {
        out->dmPaperSize = 9; out->dmPaperLength = 2970; out->dmPaperWidth = 2100;   /* 驱动忽略自定义纸张 */
    }
    return IDOK;
}
HDC CreateDCW(LPCWSTR drv, LPCWSTR name, LPCWSTR port, const DEVMODEW *dm) {
    Dc *d;
    (void)port;
    if (g_mock.failCreateDC || wcscmp(drv, L"WINSPOOL") != 0 || wcscmp(name, L"MockPrinter") != 0) return NULL;
    d = (Dc *)calloc(1, sizeof *d); d->o.kind = K_PRNDC;
    /* 0.6.1：真实驱动在 dmPaperSize == DMPAPER_A4 时按纸型 ID 取几何（结构体长宽字段
       可能还是旧值），mock 对齐这个行为 */
    {   int pw = dm->dmPaperSize == DMPAPER_A4 ? 2100 : dm->dmPaperWidth;
        int pl = dm->dmPaperSize == DMPAPER_A4 ? 2970 : dm->dmPaperLength;
        d->physW = pw * g_mock.dpiX / 254; d->physH = pl * g_mock.dpiY / 254;
        if (dm->dmPaperSize == DMPAPER_A4 && dm->dmOrientation == DMORIENT_LANDSCAPE) {   /* 横向：驱动按旋转后的几何回报 */
            int tmp = d->physW; d->physW = d->physH; d->physH = tmp;
        }
    }
    g_mock.lastDmPaperW = dm->dmPaperWidth; g_mock.lastDmPaperL = dm->dmPaperLength; g_mock.lastDmCopies = dm->dmCopies;
    g_mock.lastDmPaperSize = dm->dmPaperSize; g_mock.lastDmOrientation = dm->dmOrientation;
    g_mock.liveGdi++;
    return d;
}
int GetDeviceCaps(HDC h, int i) {
    Dc *d = (Dc *)h;
    switch (i) {
    case LOGPIXELSX: return g_mock.dpiX;   case LOGPIXELSY: return g_mock.dpiY;
    case PHYSICALWIDTH: return d->physW;   case PHYSICALHEIGHT: return d->physH;
    case PHYSICALOFFSETX: return g_mock.offX; case PHYSICALOFFSETY: return g_mock.offY;
    }
    return 0;
}
int StartDocW(HDC h, const DOCINFOW *di) {
    (void)h; (void)di;
    if (g_mock.failStartDoc) return -1;
    if (g_mock.docOpen) g_mock.orderErrors++;
    g_mock.docOpen = 1; g_mock.startDocs++; return 1;
}
int EndDoc(HDC h) { (void)h; if (!g_mock.docOpen || g_mock.pageOpen) g_mock.orderErrors++; g_mock.docOpen = 0; g_mock.endDocs++; return g_mock.failEndDoc ? 0 : 1; }
int AbortDoc(HDC h) { (void)h; if (!g_mock.docOpen) g_mock.orderErrors++; g_mock.docOpen = 0; g_mock.pageOpen = 0; g_mock.abortDocs++; return 1; }
int StartPage(HDC h) {
    (void)h;
    if (!g_mock.docOpen || g_mock.pageOpen) g_mock.orderErrors++;
    if (g_mock.failStartPage) return 0;
    g_mock.pageOpen = 1; g_mock.startPages++; return 1;
}
int EndPage(HDC h) {
    (void)h;
    if (!g_mock.pageOpen) g_mock.orderErrors++;
    g_mock.pageOpen = 0; g_mock.endPages++;
    return g_mock.failEndPage ? 0 : 1;
}
BOOL SetViewportOrgEx(HDC h, int x, int y, POINT *old) {
    (void)h; (void)old;
    if (g_mock.vpN < 64) { g_mock.vpX[g_mock.vpN] = x; g_mock.vpY[g_mock.vpN] = y; g_mock.vpN++; }
    return TRUE;
}
int SetMapMode(HDC h, int m) { (void)h; return m; }

BOOL PrintDlgW(PRINTDLGW *pd) {
    unsigned char *g; DEVNAMES *dn; size_t hdr = sizeof(DEVNAMES) / sizeof(wchar_t);
    if (g_mock.pickCancel) { g_mock.dlgError = 0; return FALSE; }
    if (g_mock.pickError) { g_mock.dlgError = 0x1234; return FALSE; }
    g = (unsigned char *)calloc(1, sizeof(DEVNAMES) + 64 * sizeof(wchar_t));
    dn = (DEVNAMES *)g; dn->wDriverOffset = (WORD)hdr; dn->wDeviceOffset = (WORD)(hdr + 8); dn->wOutputOffset = (WORD)(hdr + 8 + 16);
    wcscpy((wchar_t *)g + hdr, L"winspool"); wcscpy((wchar_t *)g + hdr + 8, L"MockPrinter");
    pd->hDevNames = g; pd->hDevMode = calloc(1, 64); g_mock.liveGlobals += 2;
    return TRUE;
}
DWORD CommDlgExtendedError(void) { return g_mock.dlgError; }
LPVOID GlobalLock(HGLOBAL h) { return h; }
BOOL GlobalUnlock(HGLOBAL h) { (void)h; return TRUE; }
HGLOBAL GlobalFree(HGLOBAL h) { free(h); g_mock.liveGlobals--; return NULL; }

/* ------------------------------ 窗口系统 ------------------------------ */
typedef struct Wnd { Obj o; WNDPROC proc; LONG_PTR user; int w, h, alive; } Wnd;
static Wnd wnds[16];
static struct { wchar_t name[48]; WNDPROC proc; } classes[8];
static int nclasses;

HMODULE GetModuleHandleW(LPCWSTR n) { (void)n; return (HMODULE)1; }
DWORD GetLastError(void) { return 0; }
HCURSOR LoadCursorW(HINSTANCE h, LPCWSTR n) { (void)h; (void)n; return (HCURSOR)1; }
BOOL GetClassInfoExW(HINSTANCE hi, LPCWSTR name, WNDCLASSEXW *wc) {
    int i; (void)hi;
    for (i = 0; i < nclasses; i++) if (wcscmp(classes[i].name, name) == 0) { wc->lpfnWndProc = classes[i].proc; return TRUE; }
    return FALSE;
}
ATOM RegisterClassExW(const WNDCLASSEXW *wc) {
    if (nclasses >= 8) return 0;
    wcsncpy(classes[nclasses].name, wc->lpszClassName, 47); classes[nclasses].proc = wc->lpfnWndProc;
    return (ATOM)++nclasses;
}
LRESULT DefWindowProcW(HWND h, UINT m, WPARAM w, LPARAM l) { (void)h; (void)w; (void)l; return m == WM_NCCREATE ? 1 : 0; }
HWND CreateWindowExW(DWORD ex, LPCWSTR cls, LPCWSTR title, DWORD style, int x, int y, int w, int h, HWND parent, HMENU menu, HINSTANCE hi, LPVOID param) {
    int i, ci = -1; Wnd *wn = NULL; CREATESTRUCTW cs;
    (void)ex; (void)title; (void)style; (void)x; (void)y; (void)parent; (void)menu; (void)hi;
    for (i = 0; i < nclasses; i++) if (wcscmp(classes[i].name, cls) == 0) ci = i;
    if (ci < 0) return NULL;
    for (i = 0; i < 16; i++) if (!wnds[i].alive && !wnds[i].proc) { wn = &wnds[i]; break; }
    if (!wn) return NULL;
    memset(wn, 0, sizeof *wn); wn->o.kind = 9; wn->proc = classes[ci].proc; wn->w = w; wn->h = h; wn->alive = 1; g_mock.liveWindows++;
    memset(&cs, 0, sizeof cs); cs.lpCreateParams = param;
    if (wn->proc(wn, WM_NCCREATE, 0, (LPARAM)&cs) == 0) { wn->proc(wn, WM_NCDESTROY, 0, 0); wn->alive = 0; wn->proc = NULL; g_mock.liveWindows--; return NULL; }
    return wn;
}
static Wnd *W(HWND h) { return (Wnd *)h; }
LONG_PTR SetWindowLongPtrW(HWND h, int i, LONG_PTR v) { LONG_PTR o = 0; if (i == GWLP_USERDATA) { o = W(h)->user; W(h)->user = v; } return o; }
LONG_PTR GetWindowLongPtrW(HWND h, int i) { return i == GWLP_USERDATA ? W(h)->user : (i == GWLP_WNDPROC ? (LONG_PTR)W(h)->proc : 0); }
BOOL IsWindow(HWND h) { int i; for (i = 0; i < 16; i++) if (&wnds[i] == (Wnd *)h) return wnds[i].alive; return FALSE; }
BOOL DestroyWindow(HWND h) {
    Wnd *w = W(h);
    w->proc(h, WM_DESTROY, 0, 0); w->proc(h, WM_NCDESTROY, 0, 0);
    w->alive = 0; w->proc = NULL; g_mock.liveWindows--;
    return TRUE;
}
BOOL InvalidateRect(HWND h, const RECT *r, BOOL e) { (void)h; (void)r; (void)e; return TRUE; }
HDC BeginPaint(HWND h, PAINTSTRUCT *ps) { (void)h; memset(&paintDc, 0, sizeof paintDc); paintDc.o.kind = K_PAINTDC; ps->hdc = &paintDc; return &paintDc; }
BOOL EndPaint(HWND h, const PAINTSTRUCT *ps) { (void)h; (void)ps; return TRUE; }
BOOL GetClientRect(HWND h, RECT *rc) { rc->left = rc->top = 0; rc->right = W(h)->w; rc->bottom = W(h)->h; return TRUE; }
HWND SetCapture(HWND h) { g_mock.captures++; return h; }
BOOL ReleaseCapture(void) { g_mock.releases++; return TRUE; }
LRESULT mock_send(HWND h, UINT m, WPARAM w, LPARAM l) { return W(h)->proc(h, m, w, l); }

static LRESULT foreign_proc(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcW(h, m, w, l); }
HWND mock_create_foreign_window(void) {
    WNDCLASSEXW wc;
    if (!GetClassInfoExW(NULL, L"MockForeign", &wc)) {
        memset(&wc, 0, sizeof wc); wc.lpfnWndProc = foreign_proc; wc.lpszClassName = L"MockForeign"; RegisterClassExW(&wc);
    }
    return CreateWindowExW(0, L"MockForeign", L"", 0, 0, 0, 100, 100, NULL, NULL, NULL, NULL);
}
