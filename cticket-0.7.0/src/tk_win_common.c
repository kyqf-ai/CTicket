/*
** FILE   tk_win_common.c                                   LAYER L1 (Win32)
** ROLE   Win32 通用辅助：UTF-8<->UTF-16/ANSI 转换、1bpp DIB 头构造、GDI 对象计数。
** OWNS   tkI_w_from_utf8 / tkI_w_to_utf8 / tkI_w_utf8_to_acp / tkI_w_dibinfo / tkI_w_gdi_count
** DEPENDS tk_util、<windows.h>
** MUST NOT 含业务逻辑；调用 tk_layout/tk_raster
** RULES
**  W1 转换函数返回 NULL 表示失败（内存不足或非法 UTF-8）；返回值归调用方 tkI_free。
**  W2 tkI_w_dibinfo：biHeight 为负(自上而下)，1bpp，BI_RGB，调色板 [0]=白 [1]=黑，
**     使 TkBitmap 的 1=黑 可零拷贝送 StretchDIBits。buf 必须 DWORD 对齐且 >=48 字节
**     （调用方用 TkiDibInfo 局部变量）。
**  W3 tkI_w_gdi_count 仅用于测试/诊断（验收：连续打印 1000 次 GDI 对象数不增长）。
** STATUS 已实现（未经真机编译验证）
*/
#include "tk_internal.h"
#ifndef CTICKET_OMIT_WIN32
#include <windows.h>

#ifdef _MSC_VER
#  pragma comment(lib, "gdi32.lib")
#  pragma comment(lib, "user32.lib")
#  pragma comment(lib, "comdlg32.lib")
#  pragma comment(lib, "winspool.lib")
#endif

typedef char tki_dibinfo_size_check[(sizeof(TkiDibInfo) == TKI_DIBINFO_SIZE) ? 1 : -1];
typedef char tki_dibinfo_hdr_check[(sizeof(BITMAPINFOHEADER) == 40 && sizeof(RGBQUAD) == 4) ? 1 : -1];

wchar_t *tkI_w_from_utf8(const char *s) {
    int n;
    wchar_t *w;
    if (!s) s = "";
    n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, NULL, 0);
    if (n <= 0) return NULL;
    w = (wchar_t *)tkI_malloc((size_t)n * sizeof(wchar_t));
    if (!w) return NULL;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, w, n) <= 0) { tkI_free(w); return NULL; }
    return w;
}

char *tkI_w_to_utf8(const wchar_t *w) {
    int n;
    char *s;
    if (!w) w = L"";
    n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (n <= 0) return NULL;
    s = (char *)tkI_malloc((size_t)n);
    if (!s) return NULL;
    if (WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL) <= 0) { tkI_free(s); return NULL; }
    return s;
}

/* 注意：当前 Win32 层没有生产调用点（路径已走 UTF-8），仅被 tests/test_win.c 覆盖；保留作文本模式送 ANSI 的备用工具。 */
char *tkI_w_utf8_to_acp(const char *s) {
    wchar_t *w = tkI_w_from_utf8(s);
    int n;
    char *a;
    if (!w) return NULL;
    n = WideCharToMultiByte(CP_ACP, 0, w, -1, NULL, 0, NULL, NULL);
    if (n <= 0) { tkI_free(w); return NULL; }
    a = (char *)tkI_malloc((size_t)n);
    if (a && WideCharToMultiByte(CP_ACP, 0, w, -1, a, n, NULL, NULL) <= 0) { tkI_free(a); a = NULL; }
    tkI_free(w);
    return a;
}

void tkI_w_dibinfo(const TkBitmap *bm, void *buf) {
    TkiDibInfo *d = (TkiDibInfo *)buf;
    memset(d, 0, sizeof *d);
    d->biSize = 40;
    d->biWidth = bm->width;
    d->biHeight = -bm->height;                        /* 负值 = 自上而下 */
    d->biPlanes = 1;
    d->biBitCount = 1;
    d->biCompression = 0;                             /* BI_RGB */
    d->biSizeImage = (uint32_t)bm->bitsLen;
    d->biXPelsPerMeter = (int32_t)((int64_t)bm->dpiX * 10000 / 254);
    d->biYPelsPerMeter = (int32_t)((int64_t)bm->dpiY * 10000 / 254);
    d->biClrUsed = 2;
    d->biClrImportant = 2;
    d->pal[0] = d->pal[1] = d->pal[2] = 255;          /* 索引 0 = 白 */
    d->pal[4] = d->pal[5] = d->pal[6] = 0;            /* 索引 1 = 黑 */
}

int tkI_w_gdi_count(void) {
    return (int)GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
}
#endif
