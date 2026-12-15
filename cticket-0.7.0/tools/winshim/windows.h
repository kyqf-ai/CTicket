/*
** winshim/windows.h -- 【不是真正的 windows.h】
** 仅供在没有 Windows SDK / MinGW 的机器上，对 tk_win_*.c 与 Win32 示例做 `gcc -fsyntax-only`
** 语法与用法检查（拼写、结构体成员、未声明标识符）。这里的声明由人工按 Win32 文档书写，
** 不能证明与真实 SDK 完全一致；真实构建一律使用 Windows SDK 或 MinGW-w64 的头文件。
*/
#ifndef TK_WINSHIM_H
#define TK_WINSHIM_H
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <wchar.h>

typedef int BOOL; typedef uint32_t DWORD; typedef int32_t LONG; typedef unsigned int UINT;
typedef int16_t SHORT;
typedef uint16_t WORD; typedef uint8_t BYTE; typedef intptr_t LONG_PTR, LRESULT, LPARAM; typedef uintptr_t WPARAM;
typedef void *HANDLE, *LPVOID; typedef HANDLE HDC, HBITMAP, HFONT, HBRUSH, HWND, HINSTANCE, HGLOBAL, HGDIOBJ, HCURSOR, HMODULE, HICON, HMENU, HPEN, *PHANDLE;
typedef uintptr_t UINT_PTR;
typedef uint16_t ATOM; typedef wchar_t *LPWSTR; typedef const wchar_t *LPCWSTR; typedef const char *LPCSTR; typedef DWORD COLORREF, *LPDWORD;
#define TRUE 1
#define FALSE 0
#define CALLBACK
#define WINAPI
#define RGB(r, g, b) ((COLORREF)(((BYTE)(r)) | ((WORD)((BYTE)(g)) << 8) | (((DWORD)(BYTE)(b)) << 16)))
#define LOWORD(l) ((WORD)((uintptr_t)(l) & 0xffff))
#define HIWORD(l) ((WORD)(((uintptr_t)(l) >> 16) & 0xffff))
#define MAKEINTRESOURCEW(i) ((LPCWSTR)(uintptr_t)(WORD)(i))
#define IDC_ARROW MAKEINTRESOURCEW(32512)

typedef struct { LONG left, top, right, bottom; } RECT;
typedef struct { LONG x, y; } POINT;
typedef struct { LONG cx, cy; } SIZE;
typedef struct { DWORD biSize; LONG biWidth, biHeight; WORD biPlanes, biBitCount; DWORD biCompression, biSizeImage;
                 LONG biXPelsPerMeter, biYPelsPerMeter; DWORD biClrUsed, biClrImportant; } BITMAPINFOHEADER;
typedef struct { BYTE rgbBlue, rgbGreen, rgbRed, rgbReserved; } RGBQUAD;
typedef struct { BITMAPINFOHEADER bmiHeader; RGBQUAD bmiColors[1]; } BITMAPINFO;
typedef struct { LONG tmHeight, tmAscent, tmDescent, tmInternalLeading, tmExternalLeading, tmAveCharWidth; } TEXTMETRICW;
typedef struct { wchar_t dmDeviceName[32]; unsigned short dmSpecVersion, dmDriverVersion, dmSize, dmDriverExtra;
                     DWORD dmFields; short dmOrientation, dmPaperSize, dmPaperLength, dmPaperWidth, dmCopies; } DEVMODEW;
typedef struct { int cbSize; LPCWSTR lpszDocName, lpszOutput, lpszDatatype; DWORD fwType; } DOCINFOW;
typedef struct { WORD wDriverOffset, wDeviceOffset, wOutputOffset, wDefault; } DEVNAMES;
typedef struct { DWORD lStructSize; HWND hwndOwner; HGLOBAL hDevMode, hDevNames; HDC hDC; DWORD Flags; } PRINTDLGW;
typedef struct { LPVOID lpCreateParams; } CREATESTRUCTW;
typedef struct { HDC hdc; BOOL fErase; RECT rcPaint; } PAINTSTRUCT;
typedef LRESULT (*WNDPROC)(HWND, UINT, WPARAM, LPARAM);
typedef struct { UINT cbSize, style; WNDPROC lpfnWndProc; int cbClsExtra, cbWndExtra; HINSTANCE hInstance; HICON hIcon; HCURSOR hCursor;
                 HBRUSH hbrBackground; LPCWSTR lpszMenuName, lpszClassName; HICON hIconSm; } WNDCLASSEXW;
typedef struct { UINT style; WNDPROC lpfnWndProc; int cbClsExtra, cbWndExtra; HINSTANCE hInstance; HICON hIcon; HCURSOR hCursor;
                 HBRUSH hbrBackground; LPCWSTR lpszMenuName, lpszClassName; } WNDCLASSW;
typedef struct { HWND hwnd; UINT message; WPARAM wParam; LPARAM lParam; DWORD time; POINT pt; } MSG;
typedef struct { DWORD lStructSize; HWND hwndOwner; HINSTANCE hInstance; LPCWSTR lpstrFilter;
                 LPWSTR lpstrFile; DWORD nMaxFile; LPCWSTR lpstrTitle; DWORD Flags; LPCWSTR lpstrDefExt; } OPENFILENAMEW;
#define MAX_PATH 260

#define CP_ACP 0
#define CP_UTF8 65001
#define MB_ERR_INVALID_CHARS 8
#define GR_GDIOBJECTS 0
#define LF_FACESIZE 32
#define FW_NORMAL 400
#define DEFAULT_CHARSET 1
#define OUT_TT_PRECIS 4
#define OUT_DEVICE_PRECIS 5
#define CLIP_DEFAULT_PRECIS 0
#define NONANTIALIASED_QUALITY 3
#define DEFAULT_QUALITY 0
#define DEFAULT_PITCH 0
#define FIXED_PITCH 1
#define FF_DONTCARE 0
#define FF_MODERN 48
#define DIB_RGB_COLORS 0
#define SRCCOPY 0x00CC0020
#define TRANSPARENT 1
#define TA_LEFT 0
#define TA_TOP 0
#define COLORONCOLOR 3
#define BLACKONWHITE 1
#define MM_TEXT 1
#define GDI_ERROR 0xFFFFFFFFu
#define BLACK_BRUSH 4
#define GRAY_BRUSH 18
#define DKGRAY_BRUSH 19
#define PS_SOLID 0
#define BI_RGB 0
#define WS_BORDER 0x00800000u
#define WS_TABSTOP 0x00010000u
#define BS_PUSHBUTTON 0
#define ES_AUTOHSCROLL 0x80u
#define WM_LBUTTONDBLCLK 515
#define WM_RBUTTONUP 517
#define WM_RBUTTONDOWN 516
#define WM_MBUTTONDOWN 519
#define WM_MBUTTONUP 520
#define WM_COMMAND 273
#define BN_CLICKED 0
#define OFN_PATHMUSTEXIST 0x800u
#define OFN_HIDEREADONLY 0x4u
#define OFN_OVERWRITEPROMPT 0x2u
#define OFN_FILEMUSTEXIST 0x1000u
#define VK_ESCAPE 0x1B
#define VK_DELETE 0x2E
#define VK_SHIFT 0x10
#define VK_CONTROL 0x11
#define VK_MENU 0x12
#define VK_ADD 0x6B
#define VK_SUBTRACT 0x6D
#define VK_OEM_PLUS 0xBB
#define VK_OEM_MINUS 0xBD
#define VK_F2 0x71
#define VK_F6 0x75
#define LOGPIXELSX 88
#define LOGPIXELSY 90
#define PHYSICALWIDTH 110
#define PHYSICALHEIGHT 111
#define PHYSICALOFFSETX 112
#define PHYSICALOFFSETY 113
#define IDOK 1
#define DM_ORIENTATION 1u
#define DM_ORIENTATION 1u
#define DM_PAPERSIZE 2u
#define DM_PAPERLENGTH 4u
#define DM_PAPERWIDTH 8u
#define DM_COPIES 0x100u
#define DM_IN_BUFFER 8
#define DM_OUT_BUFFER 2
#define DMORIENT_PORTRAIT 1
#define DMORIENT_LANDSCAPE 2
#define DMPAPER_A4 9
#define DMPAPER_B5 13
#define DMPAPER_LETTER 1
#define DMPAPER_USER 256
#define PD_NOPAGENUMS 8u
#define PD_NOSELECTION 4u
#define PD_USEDEVMODECOPIESANDCOLLATE 0x40000u
#define WS_CHILD 0x40000000u
#define WS_VISIBLE 0x10000000u
#define WS_CLIPSIBLINGS 0x04000000u
#define WS_OVERLAPPEDWINDOW 0x00CF0000u
#define CW_USEDEFAULT ((int)0x80000000)
#define SW_SHOW 5
#define GWLP_USERDATA (-21)
#define GWLP_WNDPROC (-4)
#define COLOR_APPWORKSPACE 12
#define COLOR_WINDOW 5
#define ERROR_CLASS_ALREADY_EXISTS 1410
#define MK_CONTROL 8
#define WM_DESTROY 2
#define WM_SIZE 5
#define WM_PAINT 15
#define WM_ERASEBKGND 20
#define WM_NCCREATE 129
#define WM_NCDESTROY 130
#define WM_MOUSEMOVE 512
#define WM_LBUTTONDOWN 513
#define WM_LBUTTONUP 514
#define WM_MOUSEWHEEL 522
#define WM_CAPTURECHANGED 533
#define WM_KEYDOWN 256
#define WM_TIMER 275
#define VK_LEFT 0x25
#define VK_RIGHT 0x27
#define VK_UP 0x26
#define VK_DOWN 0x28
#define VK_TAB 0x09
#define VK_RETURN 0x0D
#define SS_LEFT 0
#define VK_F5 0x74

int MultiByteToWideChar(UINT, DWORD, LPCSTR, int, LPWSTR, int);
int WideCharToMultiByte(UINT, DWORD, LPCWSTR, int, char *, int, const char *, BOOL *);
DWORD GetGuiResources(HANDLE, DWORD);
HANDLE GetCurrentProcess(void);
HFONT CreateFontW(int, int, int, int, int, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, LPCWSTR);
BOOL DeleteObject(HGDIOBJ);
HDC CreateCompatibleDC(HDC);
HDC CreateDCW(LPCWSTR, LPCWSTR, LPCWSTR, const DEVMODEW *);
BOOL DeleteDC(HDC);
HBITMAP CreateDIBSection(HDC, const BITMAPINFO *, UINT, void **, HANDLE, DWORD);
HGDIOBJ SelectObject(HDC, HGDIOBJ);
int SetBkMode(HDC, int);
COLORREF SetTextColor(HDC, COLORREF);
UINT SetTextAlign(HDC, UINT);
BOOL GetTextMetricsW(HDC, TEXTMETRICW *);
BOOL GetTextExtentPoint32W(HDC, LPCWSTR, int, SIZE *);
BOOL TextOutW(HDC, int, int, LPCWSTR, int);
BOOL TextOutA(HDC, int, int, LPCSTR, int);
BOOL GdiFlush(void);
int GetDeviceCaps(HDC, int);
int StartDocW(HDC, const DOCINFOW *);
int EndDoc(HDC);
int AbortDoc(HDC);
int StartPage(HDC);
int EndPage(HDC);
BOOL SetViewportOrgEx(HDC, int, int, POINT *);
int SetMapMode(HDC, int);
int SetStretchBltMode(HDC, int);
int StretchDIBits(HDC, int, int, int, int, int, int, int, int, const void *, const BITMAPINFO *, UINT, DWORD);
int FillRect(HDC, const RECT *, HBRUSH);
int FrameRect(HDC, const RECT *, HBRUSH);
BOOL DrawFocusRect(HDC, const RECT *);
HGDIOBJ GetStockObject(int);
HBRUSH GetSysColorBrush(int);
BOOL OpenPrinterW(LPWSTR, PHANDLE, void *);
BOOL ClosePrinter(HANDLE);
LONG DocumentPropertiesW(HWND, HANDLE, LPWSTR, DEVMODEW *, DEVMODEW *, DWORD);
BOOL GetDefaultPrinterW(LPWSTR, LPDWORD);
BOOL PrintDlgW(PRINTDLGW *);
DWORD CommDlgExtendedError(void);
LPVOID GlobalLock(HGLOBAL);
BOOL GlobalUnlock(HGLOBAL);
HGLOBAL GlobalFree(HGLOBAL);
HMODULE GetModuleHandleW(LPCWSTR);
BOOL GetClassInfoExW(HINSTANCE, LPCWSTR, WNDCLASSEXW *);
ATOM RegisterClassExW(const WNDCLASSEXW *);
ATOM RegisterClassW(const WNDCLASSW *);
BOOL UpdateWindow(HWND);
HWND SetFocus(HWND);
int GetWindowTextW(HWND, LPWSTR, int);
SHORT GetKeyState(int);
HPEN CreatePen(int, int, COLORREF);
BOOL MoveToEx(HDC, int, int, POINT *);
BOOL LineTo(HDC, int, int);
BOOL GetOpenFileNameW(OPENFILENAMEW *);
BOOL GetSaveFileNameW(OPENFILENAMEW *);
HCURSOR LoadCursorW(HINSTANCE, LPCWSTR);
DWORD GetLastError(void);
HWND CreateWindowExW(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
LRESULT DefWindowProcW(HWND, UINT, WPARAM, LPARAM);
LONG_PTR SetWindowLongPtrW(HWND, int, LONG_PTR);
LONG_PTR GetWindowLongPtrW(HWND, int);
BOOL IsWindow(HWND);
BOOL InvalidateRect(HWND, const RECT *, BOOL);
HDC BeginPaint(HWND, PAINTSTRUCT *);
BOOL EndPaint(HWND, const PAINTSTRUCT *);
BOOL GetClientRect(HWND, RECT *);
HWND SetCapture(HWND);
BOOL ReleaseCapture(void);
BOOL ShowWindow(HWND, int);
BOOL DestroyWindow(HWND);
UINT_PTR SetTimer(HWND, UINT_PTR, UINT, void *);
BOOL KillTimer(HWND, UINT_PTR);
BOOL SetWindowTextW(HWND, LPCWSTR);
BOOL MoveWindow(HWND, int, int, int, int, BOOL);
BOOL GetMessageW(MSG *, HWND, UINT, UINT);
BOOL TranslateMessage(const MSG *);
LRESULT DispatchMessageW(const MSG *);
void PostQuitMessage(int);
int MessageBoxA(HWND, LPCSTR, LPCSTR, UINT);
int MultiByteToWideChar(UINT, DWORD, LPCSTR, int, LPWSTR, int);
#endif
