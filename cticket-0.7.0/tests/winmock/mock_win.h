/* 模拟 GDI / 打印假脱机 / 窗口系统：让 tk_win_*.c 在没有 Windows 的机器上真正“跑起来”。
** 它记录每一次调用、跟踪对象生灭（泄漏检测）、校验调用顺序与 DIB 格式，并在内存里真的画出文字块，
** 因此能验证：字符落格位置、纸张协商、资源配对释放、错误路径、预览窗口状态机。
** 它不是 Windows 的替代品：驱动行为、真实字体度量、真实打印仍须真机验证。 */
#ifndef MOCK_WIN_H
#define MOCK_WIN_H
#include "windows.h"

typedef struct MockStretch { int dx, dy, dw, dh, sx, sy, sw, sh, popcount, mode; } MockStretch;

typedef struct MockWin {
    /* ---- 配置（mock_reset 后为默认值） ---- */
    int dpiX, dpiY, offX, offY;            /* 打印机 DC 参数（像素） */
    int honorCustomPaper;                  /* 1: 驱动接受自定义纸张；0: 忽略并回退 A4 */
    int narrowPrinter;                     /* 1: 针式窄纸打印机——无论注入什么都重置为 210x101.6mm 自定义纸 */
    int noDefaultPrinter, failOpenPrinter, failCreateDC, failStartDoc, failStartPage, failEndPage, failEndDoc, failStretch;
    int pickCancel, pickError;
    int failDocPropsMerge;               /* >0: DocumentProperties 的 IN|OUT 合并再拒绝 N 次 */
    /* ---- 状态 / 统计 ---- */
    int liveGdi, livePrinters, liveGlobals, liveWindows;
    int docOpen, pageOpen, startDocs, endDocs, abortDocs, startPages, endPages;
    int orderErrors, badDelete, leakedSelection, badDib;
    int lastDmPaperW, lastDmPaperL, lastDmCopies;   /* CreateDC 收到的 DEVMODE */
    int lastDmPaperSize, lastDmOrientation;         /* 0.6.0：A4 标准纸型与方向 */
    int memDCs, fontsCreated, memTextOuts, textOutsA, frameRects, stretchCalls, captures, releases, focusRects;
    RECT lastFocus;
    int vpN; int vpX[64], vpY[64];                         /* 每次 SetViewportOrgEx */
    int textN; int textX[512], textY[512]; wchar_t textCh[512];   /* 打印机 DC 上的 TextOutW */
    int fillN; RECT fills[512];                            /* FillRect */
    int stretchN; MockStretch stretches[16];               /* 最近 16 次 StretchDIBits */
    int lastFontH, lastFontW, lastFontWeight, wideFonts; wchar_t lastFace[32];   /* lastFontW：最近一次 CreateFontW 的 lfWidth；wideFonts：lfWidth>0 的次数 */
    char lastErrText[128];                                 /* 最近一次 TextOutA（预览错误文本） */
    DWORD dlgError;
} MockWin;

extern MockWin g_mock;
void    mock_reset(void);
LRESULT mock_send(HWND h, UINT msg, WPARAM wp, LPARAM lp);
HWND    mock_create_foreign_window(void);          /* 一个非 cticket 的窗口，用于测试 hwnd 校验 */
#endif
