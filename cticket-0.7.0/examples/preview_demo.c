/* Win32 预览窗口示例：
**   cticket_preview template.ctkt data.txt [copyIndex]
** 窗口内：Ctrl+滚轮缩放，滚轮/左键拖动平移，F5 重新读取模板与数据文件并刷新。
** 控制台子系统程序（便于看错误信息），窗口由本程序的消息循环驱动。 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "cticket.h"
#include "example_util.h"

static HWND g_pv;
static TkTemplate *g_tpl;
static TkFieldSet *g_fs;
static TkLayoutOptions g_opt;
static const char *g_tplPath, *g_dataPath;

static int reload(void) {
    TkTemplate *t = NULL; TkFieldSet *f = NULL; TkResult r;
    if ((r = tk_template_load(g_tplPath, 0, &t)) != TK_OK) { fprintf(stderr, "template: %s\n", tk_strerror(r)); return 0; }
    if ((r = load_fields(g_dataPath, &f)) != TK_OK) { fprintf(stderr, "data: %s\n", tk_strerror(r)); tk_template_free(t); return 0; }
    tkw_preview_set_source(g_pv, t, f, &g_opt);            /* 先切到新对象，再释放旧对象 */
    tk_template_free(g_tpl); tk_fields_free(g_fs);
    g_tpl = t; g_fs = f;
    return 1;
}

static LRESULT CALLBACK main_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_SIZE: if (g_pv) MoveWindow(g_pv, 0, 0, LOWORD(lp), HIWORD(lp), TRUE); return 0;
    case WM_KEYDOWN: if (wp == VK_F5) reload(); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

int main(int argc, char **argv) {
    WNDCLASSEXW wc; HWND w; MSG m; RECT rc; HINSTANCE hi = GetModuleHandleW(NULL);
    if (argc < 3) { fprintf(stderr, "usage: %s template.ctkt data.txt [copyIndex]\n", argv[0]); return 2; }
    g_tplPath = argv[1]; g_dataPath = argv[2];
    memset(&g_opt, 0, sizeof g_opt);
    g_opt.copyIndex = argc > 3 ? atoi(argv[3]) : 1; g_opt.pageNo = 1;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc; wc.lpfnWndProc = main_proc; wc.hInstance = hi;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW); wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    wc.lpszClassName = L"CticketPreviewDemo";
    RegisterClassExW(&wc);
    w = CreateWindowExW(0, L"CticketPreviewDemo", L"cticket preview", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                        CW_USEDEFAULT, CW_USEDEFAULT, 1000, 700, NULL, NULL, hi, NULL);
    if (!w) return 1;
    GetClientRect(w, &rc);
    if (tkw_preview_create(w, 0, 0, rc.right, rc.bottom, (void **)&g_pv) != TK_OK) { fprintf(stderr, "preview_create failed\n"); return 1; }
    if (!reload()) return 1;
    ShowWindow(w, SW_SHOW);
    while (GetMessageW(&m, NULL, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    tk_template_free(g_tpl); tk_fields_free(g_fs);
    return 0;
}
