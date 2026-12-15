/* cticket_live -- 实时预览（Win32）：边改脚本边看版面。
**   cticket_live script.ctks data.txt [copyIndex]
**
** · 保存脚本或数据文件后约 1 秒内自动刷新；脚本写错时保留上一次正确的预览，并在底部显示错误行号。
** · 鼠标移动：标题栏显示纸面坐标（毫米）与字符网格的行列。
** · 点击：用虚线框选中元素，底部显示它在脚本里的语句、所在行号、位置、表格单元格绑定。
**   刷新后选择会按位置自动跟随。点击不到的地方就是空白处。
** · 键盘：F5 立即重新加载；←/→ 切换联；Ctrl+滚轮缩放；滚轮/左键拖动平移。
** 窗口与定时器之外的全部逻辑在 live_core.h（可移植，tests/test_live.c 已测）。
** 控制台子系统程序，便于在控制台看到启动失败的原因。 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "live_core.h"

#define TIMER_ID   1
#define TIMER_MS   400
#define STATUS_H   64

static LiveSession g_live;
static HWND g_main, g_pv, g_status;
static int g_haveSel;
static TkUnit g_selX, g_selY;

static wchar_t *to_wide_crlf(const char *u8) {                 /* UTF-8 -> UTF-16，并把 \n 换成 \r\n（STATIC 控件需要） */
    int n = MultiByteToWideChar(CP_UTF8, 0, u8, -1, NULL, 0), i, o = 0; wchar_t *w, *out;
    if (n <= 0) return NULL;
    w = (wchar_t *)malloc((size_t)n * sizeof(wchar_t));
    out = (wchar_t *)malloc((size_t)n * 2 * sizeof(wchar_t));
    if (!w || !out) { free(w); free(out); return NULL; }
    MultiByteToWideChar(CP_UTF8, 0, u8, -1, w, n);
    for (i = 0; i < n; i++) { if (w[i] == L'\n') out[o++] = L'\r'; out[o++] = w[i]; }
    free(w);
    return out;
}
static void set_text(HWND h, const char *u8) { wchar_t *w = to_wide_crlf(u8); if (w) { SetWindowTextW(h, w); free(w); } }

static void apply_source(void) {
    if (g_live.tpl) tkw_preview_set_source(g_pv, g_live.tpl, g_live.fields, &g_live.opt);
}

/* 重新计算底部状态栏：选中元素的说明（若有）+ 最近一次加载状态 */
static void refresh_status(void) {
    char buf[1400], desc[900];
    TkHit h;
    desc[0] = '\0';
    if (g_haveSel && g_live.tpl && tk_hit_test(g_live.tpl, g_selX, g_selY, 30, &h) == TK_OK) {
        tkw_preview_select(g_pv, h.elemId);                      /* 刷新后选择按位置跟随 */
        live_describe(&g_live, &h, desc, sizeof desc);
    } else {
        tkw_preview_select(g_pv, 0);
    }
    sprintf(buf, "%s%s第 %d 联 | %.600s", desc, desc[0] ? "\n" : "", (int)g_live.opt.copyIndex, g_live.status);
    set_text(g_status, buf);
}

static void on_preview(void *user, TkPreviewEvent ev, const TkHit *h) {
    (void)user;
    if (ev == TK_PV_HOVER) {
        char x[32], y[32], t[160]; wchar_t wt[160]; int i;
        cs_fmt_mm(h->x, x); cs_fmt_mm(h->y, y);
        sprintf(t, "cticket live - x=%smm y=%smm  row %d col %d%s", x, y, (int)h->row, (int)h->col, h->elemId ? "  [click for details]" : "");
        for (i = 0; t[i]; i++) wt[i] = (wchar_t)(unsigned char)t[i];
        wt[i] = 0;
        SetWindowTextW(g_main, wt);
    } else {
        g_haveSel = h->elemId != 0; g_selX = h->x; g_selY = h->y;
        refresh_status();
    }
}

static LRESULT CALLBACK main_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_SIZE: {
        int w = LOWORD(lp), ht = HIWORD(lp);
        if (g_pv) MoveWindow(g_pv, 0, 0, w, ht > STATUS_H ? ht - STATUS_H : 0, TRUE);
        if (g_status) MoveWindow(g_status, 4, ht > STATUS_H ? ht - STATUS_H : 0, w - 8, STATUS_H, TRUE);
        return 0; }
    case WM_TIMER: {
        int r = live_poll(&g_live);
        if (r == 1) { apply_source(); refresh_status(); }
        else if (r == 2) refresh_status();
        return 0; }
    case WM_KEYDOWN:
        if (wp == VK_F5) { if (live_force(&g_live) == 1) apply_source(); refresh_status(); }
        else if (wp == VK_LEFT || wp == VK_RIGHT) {
            if (live_set_copy(&g_live, g_live.opt.copyIndex + (wp == VK_RIGHT ? 1 : -1))) { apply_source(); refresh_status(); }
        }
        return 0;
    case WM_DESTROY: KillTimer(h, TIMER_ID); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

int main(int argc, char **argv) {
    WNDCLASSEXW wc; MSG m; RECT rc; HINSTANCE hi = GetModuleHandleW(NULL);
    if (argc < 3) { fprintf(stderr, "usage: %s script.ctks data.txt [copyIndex]\n", argv[0]); return 2; }
    if (live_open(&g_live, argv[1], argv[2], argc > 3 ? atoi(argv[3]) : 1) != TK_OK) { fprintf(stderr, "path too long\n"); return 2; }
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc; wc.lpfnWndProc = main_proc; wc.hInstance = hi;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW); wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    wc.lpszClassName = L"CticketLive";
    RegisterClassExW(&wc);
    g_main = CreateWindowExW(0, L"CticketLive", L"cticket live", WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT, 1100, 800, NULL, NULL, hi, NULL);
    if (!g_main) { fprintf(stderr, "cannot create window\n"); return 1; }
    GetClientRect(g_main, &rc);
    g_status = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT, 4, rc.bottom - STATUS_H, rc.right - 8, STATUS_H, g_main, NULL, hi, NULL);
    if (tkw_preview_create(g_main, 0, 0, rc.right, rc.bottom - STATUS_H, (void **)&g_pv) != TK_OK) { fprintf(stderr, "preview_create failed\n"); return 1; }
    tkw_preview_set_callback(g_pv, on_preview, NULL);
    apply_source();
    refresh_status();
    SetTimer(g_main, TIMER_ID, TIMER_MS, NULL);
    ShowWindow(g_main, SW_SHOW);
    while (GetMessageW(&m, NULL, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    live_free(&g_live);
    return 0;
}
