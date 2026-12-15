/* cticket_editor -- 可视化模板编辑器（Win32 参照实现）。
**   cticket_editor [in.ctkt [sample_data.txt]]
**
** 全部编辑逻辑在库里的编辑器核心（src/tk_editor.c，tests/test_editor.c 已在 Linux 上测过）；
** 本文件只做三件事：事件翻译（像素->纸面坐标）、位图显示、GDI 装饰（网格/选择/手柄/橡皮筋）。
**
** 操作（详见 docs/EDITOR.md）：
**   拖动=移动(格子吸附，Alt=自由)   拖手柄=改跨度/端点/角   空白拖动=框选   Ctrl+点击=增减选择
**   双击 或 F2=编辑文字   Del=删除   方向键=微调(Shift=5格)   +/-=跨度±1   Tab=循环选择
**   Ctrl+Z/Y=撤销/重做  Ctrl+C/X/V=复制/剪切/粘贴  Ctrl+D=再制  Ctrl+A=全选  Esc=取消
**   F6=设计/预览切换   G=网格开关   Ctrl+滚轮=缩放   滚轮/右键拖动=平移
**   Ctrl+S=保存(.ctkt)  Ctrl+Shift+S=另存  Ctrl+O=打开  Ctrl+N=新建
**
** 本程序是 Windows 专用示例：未经真实 Windows 编译运行验证（开发环境是 Linux）；
** 编辑器核心本身已全平台测试。控制台子系统，便于看到启动失败的原因。 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "cticket.h"
#include "example_util.h"

#define ED_DPI_BASE 96          /* zoom=100% 时的渲染 dpi */
#define ED_MARGIN   10
#define ED_STATUS_H 64
#define IDC_EDITBOX 100
#define IDC_EDITOK  101
#define IDC_EDITCANCEL 102

static struct {
    HWND main, canvas, status;
    TkEd *ed;
    TkFieldSet *fields;
    TkBitmap *bm;               /* 纸面缓存（tked_render -> tk_raster_render） */
    TkGlyphRasterizer glyph;
    int haveGlyph;
    int zoom;                   /* 0=适应窗口，否则百分比 */
    int panX, panY, panning, panBtn, panX0, panY0;
    char path[MAX_PATH];        /* 当前文件（空 = 未命名） */
    /* 文本编辑弹层 */
    HWND editBox, editOk, editCancel;
    int32_t editId;
    int  editIsField;
    int  needRerender;          /* 纸面位图需要重建 */
} g;

/* ------------------------------ 编码转换 ------------------------------ */

static wchar_t *u8w(const char *s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    wchar_t *w = (wchar_t *)malloc((size_t)(n > 0 ? n : 1) * sizeof(wchar_t));
    if (!w) return NULL;
    if (n <= 0 || MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n) != n) { w[0] = 0; }
    return w;
}
static char *wu8(const wchar_t *w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    char *s = (char *)malloc((size_t)(n > 0 ? n : 1));
    if (!s) return NULL;
    if (n <= 0 || WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL) != n) s[0] = 0;
    return s;
}
/* wide -> ANSI 代码页（tk_template_load/save 的路径在 Windows 上按 ANSI 处理） */
static char *wacp(const wchar_t *w) {
    int n = WideCharToMultiByte(CP_ACP, 0, w, -1, NULL, 0, NULL, NULL);
    char *s = (char *)malloc((size_t)(n > 0 ? n : 1));
    if (!s) return NULL;
    if (n <= 0 || WideCharToMultiByte(CP_ACP, 0, w, -1, s, n, NULL, NULL) != n) s[0] = 0;
    return s;
}

/* ------------------------------ 纸面位图与坐标 ------------------------------ */

static void rerender(void) { g.needRerender = 1; InvalidateRect(g.canvas, NULL, FALSE); }

static void rebuild(void) {
    TkDisplayList *dl = NULL;
    g.needRerender = 0;
    if (g.bm) { tk_bitmap_free(g.bm); g.bm = NULL; }
    if (!g.ed) return;
    if (!g.haveGlyph) {
        if (tkw_glyph_gdi_create(&g.glyph) != TK_OK) return;
        g.haveGlyph = 1;
    }
    if (tked_render(g.ed, &dl) != TK_OK) return;
    {   int zoom = g.zoom ? g.zoom : 100;
        int dpi = ED_DPI_BASE * zoom / 100;
        if (dpi < 24) dpi = 24;
        if (dpi > 720) dpi = 720;
        tk_raster_render(dl, dpi, dpi, &g.glyph, &g.bm);
    }
    tk_dl_free(dl);
}

/* 纸面在客户区的显示矩形 */
static void shown(RECT *rc, int *x, int *y, int *w, int *h) {
    TkTemplateMeta m;
    int64_t aw, ah, dw, dh;
    int cw, ch;
    GetClientRect(g.canvas, rc);
    cw = rc->right - rc->left; ch = rc->bottom - rc->top;
    if (!g.bm || cw <= 2 * ED_MARGIN || ch <= 2 * ED_MARGIN) { *x = *y = *w = *h = 0; return; }
    memset(&m, 0, sizeof m);
    tk_template_get_meta(tked_template_const(g.ed), &m);
    if (g.zoom == 0) {
        aw = cw - 2 * ED_MARGIN; ah = ch - 2 * ED_MARGIN;
        dw = aw; dh = dw * m.paperH / m.paperW;
        if (dh > ah) { dh = ah; dw = dh * m.paperW / m.paperH; }
    } else {
        dw = g.bm->width; dh = g.bm->height;
    }
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    if (dw + 2 * ED_MARGIN <= cw) *x = (int)((cw - dw) / 2);
    else {
        int lo = cw - dw - ED_MARGIN, hi = ED_MARGIN;
        if (g.panX < lo) g.panX = lo;
        if (g.panX > hi) g.panX = hi;
        *x = g.panX;
    }
    if (dh + 2 * ED_MARGIN <= ch) *y = (int)((ch - dh) / 2);
    else {
        int lo = ch - dh - ED_MARGIN, hi = ED_MARGIN;
        if (g.panY < lo) g.panY = lo;
        if (g.panY > hi) g.panY = hi;
        *y = g.panY;
    }
    *w = (int)dw; *h = (int)dh;
}

static int64_t fdiv(int64_t a, int64_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
static TkUnit px_to_paper_x(int cx, int x, int w) {
    TkTemplateMeta m; memset(&m, 0, sizeof m);
    tk_template_get_meta(tked_template_const(g.ed), &m);
    return (TkUnit)fdiv((int64_t)(cx - x) * m.paperW, w);
}
static TkUnit px_to_paper_y(int cy, int y, int h) {
    TkTemplateMeta m; memset(&m, 0, sizeof m);
    tk_template_get_meta(tked_template_const(g.ed), &m);
    return (TkUnit)fdiv((int64_t)(cy - y) * m.paperH, h);
}

/* ------------------------------ 状态栏 ------------------------------ */

static void set_status(void);
static void open_text_editor(void);

static void set_status(void) {
    char buf[1600], sel[512];
    int i, n;
    TkElemDesc d;
    sel[0] = 0;
    n = g.ed ? tked_sel_count(g.ed) : 0;
    for (i = 0; i < n && i < 3; i++) {
        int32_t id = tked_sel_id(g.ed, i), idx;
        char one[160];
        if (id && tk_template_elem_find(tked_template_const(g.ed), id, &idx) == TK_OK &&
            tk_template_elem_at(tked_template_const(g.ed), idx, &d) == TK_OK) {
            if (d.type == TK_ELEM_TEXT || d.type == TK_ELEM_FIELD)
                sprintf(one, "[%s] 行%d 列%d 跨%d%s%s  ", d.type == TK_ELEM_FIELD ? "字段" : "文字",
                        (int)d.row, (int)d.col, (int)d.span, d.scale > 1 ? " 倍宽" : "",
                        d.vertical ? " 竖排" : "");
            else if (d.type == TK_ELEM_LINE)
                sprintf(one, "[线条] (%d,%d)-(%d,%d)  ", (int)d.rect.left, (int)d.rect.top, (int)d.rect.right, (int)d.rect.bottom);
            else
                sprintf(one, "[%s]  ", d.type == TK_ELEM_TABLE ? "表格" : "图片");
            strcat(sel, one);
        }
    }
    if (n > 3) { char more[64]; sprintf(more, "…共 %d 个", n); strcat(sel, more); }
    sprintf(buf, "%s%s%s\n%s\n%s",
            g.ed ? tked_status(g.ed) : "未打开模板",
            g.ed && tked_dirty(g.ed) ? "  [未保存]" : "",
            g.ed && tked_preview_mode(g.ed) ? "  [预览 F6]" : "  [设计 F6]",
            sel,
            "拖动=移动(吸附) Alt=自由 手柄=改尺寸 空白拖=框选 Ctrl+点=加选 F2/双击=改文字 Del=删 方向键=微调 +/-=跨度 "
            "Ctrl+Z/Y Ctrl+C/X/V/D F6=预览 G=网格 Ctrl+S=保存 Ctrl+O=开 Ctrl+N=新");
    {   wchar_t *w = u8w(buf);
        if (w) { SetWindowTextW(g.status, w); free(w); }
    }
}

static void apply_redraw(uint32_t mask) {
    if (mask & TKED_REDRAW_PAGE) rerender();
    if (mask & (TKED_REDRAW_OVERLAY | TKED_REDRAW_STATUS)) InvalidateRect(g.canvas, NULL, FALSE);
    set_status();
    /* F2 / 双击 -> 打开文字编辑弹层 */
    if (g.ed && (tked_request(g.ed) & TKED_REQ_EDIT_TEXT)) open_text_editor();
}

/* ------------------------------ 文字编辑弹层 ------------------------------ */

static void close_text_editor(int apply) {
    if (!g.editBox) return;
    if (apply && g.ed) {
        wchar_t wbuf[2048];
        int32_t idx;
        char *u8;
        TkElemDesc d;
        if (GetWindowTextW(g.editBox, wbuf, 2048) > 0 && tk_template_elem_find(tked_template_const(g.ed), g.editId, &idx) == TK_OK &&
            tk_template_elem_at(tked_template_const(g.ed), idx, &d) == TK_OK) {
            u8 = wu8(wbuf);
            if (u8) {
                if (*u8) d.text = u8;                  /* 空文本取消编辑（FIELD 不允许空路径） */
                (void)tked_update_elem(g.ed, &d);
                free(u8);
                rerender();
            }
        }
    }
    DestroyWindow(g.editBox); DestroyWindow(g.editOk); DestroyWindow(g.editCancel);
    g.editBox = g.editOk = g.editCancel = NULL;
    SetFocus(g.canvas);
    set_status();
}

static void open_text_editor(void) {
    TkElemDesc d;
    int32_t idx, id = tked_sel_count(g.ed) == 1 ? tked_sel_id(g.ed, 0) : 0;
    if (!id || tk_template_elem_find(tked_template_const(g.ed), id, &idx) != TK_OK ||
        tk_template_elem_at(tked_template_const(g.ed), idx, &d) != TK_OK ||
        (d.type != TK_ELEM_TEXT && d.type != TK_ELEM_FIELD)) return;
    if (g.editBox) close_text_editor(0);
    g.editId = d.id;
    g.editIsField = d.type == TK_ELEM_FIELD;
    g.editBox = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL,
                                8, 8, 420, 24, g.canvas, (HMENU)IDC_EDITBOX, NULL, NULL);
    g.editOk = CreateWindowExW(0, L"BUTTON", L"确定", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                               434, 8, 60, 24, g.canvas, (HMENU)IDC_EDITOK, NULL, NULL);
    g.editCancel = CreateWindowExW(0, L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                   498, 8, 60, 24, g.canvas, (HMENU)IDC_EDITCANCEL, NULL, NULL);
    if (!g.editBox || !g.editOk || !g.editCancel) { close_text_editor(0); return; }
    {   wchar_t *w = u8w(d.text ? d.text : "");
        if (w) { SetWindowTextW(g.editBox, w); free(w); }
    }
    SetFocus(g.editBox);
}

/* ------------------------------ 事件翻译 ------------------------------ */

static uint32_t key_mods(void) {
    uint32_t m = 0;
    if (GetKeyState(VK_CONTROL) & 0x8000) m |= TKED_MOD_CTRL;
    if (GetKeyState(VK_SHIFT) & 0x8000) m |= TKED_MOD_SHIFT;
    if (GetKeyState(VK_MENU) & 0x8000) m |= TKED_MOD_ALT;
    return m;
}
static TkEdKey map_key(WPARAM vk) {
    switch (vk) {
    case VK_ESCAPE: return TKED_K_ESC;
    case VK_DELETE: return TKED_K_DELETE;
    case VK_LEFT:   return TKED_K_LEFT;
    case VK_RIGHT:  return TKED_K_RIGHT;
    case VK_UP:     return TKED_K_UP;
    case VK_DOWN:   return TKED_K_DOWN;
    case VK_TAB:    return TKED_K_TAB;
    case VK_F2:     return TKED_K_F2;
    case VK_F6:     return TKED_K_F6;
    case VK_OEM_PLUS: case VK_ADD:      return TKED_K_PLUS;
    case VK_OEM_MINUS: case VK_SUBTRACT: return TKED_K_MINUS;
    case 'A': return TKED_K_A;  case 'C': return TKED_K_C;
    case 'D': return TKED_K_D;  case 'V': return TKED_K_V;
    case 'X': return TKED_K_X;  case 'Y': return TKED_K_Y;
    case 'Z': return TKED_K_Z;
    }
    return TKED_K_NONE;
}
static uint32_t send_ev(TkEdEvType t, int cx, int cy, TkEdKey k) {
    TkEdEvent e;
    RECT rc;
    int x, y, w, h;
    if (!g.ed) return 0;
    shown(&rc, &x, &y, &w, &h);
    if (w <= 0) return 0;
    memset(&e, 0, sizeof e);
    e.type = t;
    e.x = px_to_paper_x(cx, x, w);
    e.y = px_to_paper_y(cy, y, h);
    e.mods = key_mods();
    e.key = k;
    return tked_event(g.ed, &e);
}

/* ------------------------------ 文件 ------------------------------ */

static int ask_path(wchar_t *out, int save) {
    OPENFILENAMEW ofn;
    wchar_t file[MAX_PATH];
    file[0] = 0;
    memset(&ofn, 0, sizeof ofn);
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = g.main;
    ofn.lpstrFilter = L"cticket 模板 (*.ctkt)\0*.ctkt\0所有文件\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    ofn.lpstrDefExt = L"ctkt";
    if (!(save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn))) return 0;
    memcpy(out, file, sizeof file);
    return 1;
}

static void do_save(int ask) {
    wchar_t wpath[MAX_PATH];
    char *p;
    TkResult r;
    if (!g.ed) return;
    if (ask || !g.path[0]) {
        if (!ask_path(wpath, 1)) return;
        p = wacp(wpath);
        if (!p) return;
        strncpy(g.path, p, sizeof g.path - 1);
        g.path[sizeof g.path - 1] = 0;
        free(p);
    }
    r = tk_template_save(tked_template_const(g.ed), g.path);
    if (r == TK_OK) {
        tked_mark_saved(g.ed);
        set_status();
    } else {
        char msg[256];
        sprintf(msg, "保存失败：%s", tk_strerror(r));
        MessageBoxA(g.main, msg, "cticket editor", 0);
    }
}

static void do_open(void) {
    wchar_t wpath[MAX_PATH];
    char *p;
    TkTemplate *tpl = NULL;
    if (!ask_path(wpath, 0)) return;
    p = wacp(wpath);
    if (!p) return;
    if (tk_template_load(p, TK_IO_ALLOW_NEWER, &tpl) != TK_OK) {
        MessageBoxA(g.main, "无法打开模板（格式损坏或版本过新）", "cticket editor", 0);
        free(p);
        return;
    }
    tked_free(g.ed);
    tked_new(tpl, g.fields, &g.ed);
    tk_template_free(tpl);
    strncpy(g.path, p, sizeof g.path - 1);
    g.path[sizeof g.path - 1] = 0;
    free(p);
    g.zoom = 0; g.panX = g.panY = 0;
    rerender();
    set_status();
}

static void do_new(void) {
    tked_free(g.ed);
    g.ed = NULL;
    tked_new(NULL, g.fields, &g.ed);
    g.path[0] = 0;
    g.zoom = 0; g.panX = g.panY = 0;
    rerender();
    set_status();
}

/* ------------------------------ 绘制 ------------------------------ */

static void draw_overlay(HDC dc, int x, int y, int w, int h) {
    TkTemplateMeta m;
    TkGridSpec gr;
    int i, n;
    if (!g.ed) return;
    memset(&m, 0, sizeof m);
    tk_template_get_meta(tked_template_const(g.ed), &m);
    gr = m.grid;

    /* 网格（设计模式且开启时）：每格画淡线，格太密时只画每 5 格 */
    if (!tked_preview_mode(g.ed) && tked_show_grid(g.ed)) {
        int64_t cwPx = (int64_t)w * tk_grid_cell_w(&gr) / m.paperW;
        int64_t chPx = (int64_t)h * tk_grid_cell_h(&gr) / m.paperH;
        int step = 1;
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(210, 210, 210)), old;
        if (cwPx < 4) step = 5;
        old = (HPEN)SelectObject(dc, pen);
        for (i = 0; (int64_t)i * tk_grid_x(&gr, 1) <= m.paperW; i += step) {
            int px = x + (int)((int64_t)tk_grid_x(&gr, i) * w / m.paperW);
            MoveToEx(dc, px, y, NULL); LineTo(dc, px, y + h);
        }
        if (chPx < 4) step = 5;
        for (i = 0; (int64_t)i * tk_grid_y(&gr, 1) <= m.paperH; i += step) {
            int py = y + (int)((int64_t)tk_grid_y(&gr, i) * h / m.paperH);
            MoveToEx(dc, x, py, NULL); LineTo(dc, x + w, py);
        }
        SelectObject(dc, old);
        DeleteObject(pen);
    }
#define P2X(mm) (x + (int)((int64_t)(mm) * w / m.paperW))
#define P2Y(mm) (y + (int)((int64_t)(mm) * h / m.paperH))
    /* 悬停 */
    {   int32_t hv = tked_hover_id(g.ed);
        if (hv) {
            TkRect b;
            if (tk_elem_bounds(tked_template_const(g.ed), hv, &b) == TK_OK) {
                RECT r; r.left = P2X(b.left) - 1; r.top = P2Y(b.top) - 1;
                r.right = P2X(b.right) + 1; r.bottom = P2Y(b.bottom) + 1;
                FrameRect(dc, &r, (HBRUSH)GetStockObject(GRAY_BRUSH));
            }
        }
    }
    /* 选中框 */
    n = tked_sel_count(g.ed);
    for (i = 0; i < n; i++) {
        int32_t id = tked_sel_id(g.ed, i);
        TkRect b;
        if (id && tk_elem_bounds(tked_template_const(g.ed), id, &b) == TK_OK) {
            RECT r; r.left = P2X(b.left) - 2; r.top = P2Y(b.top) - 2;
            r.right = P2X(b.right) + 2; r.bottom = P2Y(b.bottom) + 2;
            DrawFocusRect(dc, &r);
            if (n == 1) {                                     /* 单选：画手柄 */
                TkEdHandle hs[4];
                int32_t hn = 0, k;
                if (tked_elem_handles(g.ed, id, hs, &hn) == TK_OK)
                    for (k = 0; k < hn; k++) {
                        RECT hr;
                        hr.left = P2X(hs[k].x) - 3; hr.top = P2Y(hs[k].y) - 3;
                        hr.right = P2X(hs[k].x) + 4; hr.bottom = P2Y(hs[k].y) + 4;
                        FillRect(dc, &hr, (HBRUSH)GetStockObject(BLACK_BRUSH));
                    }
            }
        }
    }
    /* 橡皮筋 */
    {   TkRect b;
        if (tked_rubberband(g.ed, &b)) {
            RECT r; r.left = P2X(b.left); r.top = P2Y(b.top);
            r.right = P2X(b.right); r.bottom = P2Y(b.bottom);
            FrameRect(dc, &r, (HBRUSH)GetStockObject(DKGRAY_BRUSH));
        }
    }
#undef P2X
#undef P2Y
}

static void paint_canvas(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    RECT rc;
    int x, y, w, h;
    GetClientRect(hwnd, &rc);
    FillRect(dc, &rc, GetSysColorBrush(COLOR_APPWORKSPACE));
    if (!g.ed) { EndPaint(hwnd, &ps); return; }
    if (g.needRerender) rebuild();
    shown(&rc, &x, &y, &w, &h);
    if (g.bm && w > 0) {
        BITMAPINFO *bi = (BITMAPINFO *)calloc(1, sizeof(BITMAPINFOHEADER) + 2 * sizeof(RGBQUAD));
        if (bi) {
            RECT fr;
            bi->bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bi->bmiHeader.biWidth = g.bm->width;
            bi->bmiHeader.biHeight = g.bm->height;
            bi->bmiHeader.biPlanes = 1;
            bi->bmiHeader.biBitCount = 1;
            bi->bmiHeader.biCompression = BI_RGB;
            bi->bmiColors[0].rgbBlue = bi->bmiColors[0].rgbGreen = bi->bmiColors[0].rgbRed = 255;
            bi->bmiColors[1].rgbBlue = bi->bmiColors[1].rgbGreen = bi->bmiColors[1].rgbRed = 0;
            fr.left = x - 1; fr.top = y - 1; fr.right = x + w + 1; fr.bottom = y + h + 1;
            FrameRect(dc, &fr, (HBRUSH)GetStockObject(BLACK_BRUSH));
            SetStretchBltMode(dc, BLACKONWHITE);
            StretchDIBits(dc, x, y, w, h, 0, 0, g.bm->width, g.bm->height, g.bm->bits,
                          bi, DIB_RGB_COLORS, SRCCOPY);
            free(bi);
        }
        draw_overlay(dc, x, y, w, h);
    }
    EndPaint(hwnd, &ps);
}

/* ------------------------------ 窗口过程 ------------------------------ */

static LRESULT CALLBACK canvas_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paint_canvas(hwnd); return 0;
    case WM_SIZE: InvalidateRect(hwnd, NULL, FALSE); return 0;
    case WM_MOUSEWHEEL: {
        int delta = (short)HIWORD(wp);
        if (!g.ed) return 0;
        if (LOWORD(wp) & MK_CONTROL) {
            int z = g.zoom ? g.zoom : 100;
            z = delta > 0 ? z * 5 / 4 : z * 4 / 5;
            g.zoom = z < 10 ? 10 : (z > 800 ? 800 : z);
            g.panX = g.panY = 0;
            rerender();
        } else if (g.zoom) {
            g.panY += delta / 2;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0; }
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
        g.panning = 1; g.panBtn = 1;
        g.panX0 = (short)LOWORD(lp); g.panY0 = (short)HIWORD(lp);
        SetCapture(hwnd);
        return 0;
    case WM_MOUSEMOVE:
        if (g.panning) {
            g.panX += (short)LOWORD(lp) - g.panX0;
            g.panY += (short)HIWORD(lp) - g.panY0;
            g.panX0 = (short)LOWORD(lp); g.panY0 = (short)HIWORD(lp);
            if (g.zoom) InvalidateRect(hwnd, NULL, FALSE);
        } else if (g.editBox) {
            /* 编辑弹层打开时不转发鼠标 */
        } else {
            apply_redraw(send_ev(TKED_EV_MOVE, (short)LOWORD(lp), (short)HIWORD(lp), TKED_K_NONE));
        }
        return 0;
    case WM_LBUTTONDBLCLK:
        if (g.editBox) close_text_editor(0);
        apply_redraw(send_ev(TKED_EV_DBLCLICK, (short)LOWORD(lp), (short)HIWORD(lp), TKED_K_NONE));
        return 0;
    case WM_LBUTTONDOWN:
        if (g.editBox) close_text_editor(0);
        SetFocus(hwnd);
        SetCapture(hwnd);
        apply_redraw(send_ev(TKED_EV_LDOWN, (short)LOWORD(lp), (short)HIWORD(lp), TKED_K_NONE));
        return 0;
    case WM_LBUTTONUP:
        ReleaseCapture();
        apply_redraw(send_ev(TKED_EV_LUP, (short)LOWORD(lp), (short)HIWORD(lp), TKED_K_NONE));
        return 0;
    case WM_RBUTTONUP:
    case WM_MBUTTONUP:
        if (g.panning) { g.panning = 0; ReleaseCapture(); }
        return 0;
    case WM_CAPTURECHANGED:
        if (g.panning) g.panning = 0;
        return 0;
    case WM_COMMAND:
        if (HIWORD(wp) == BN_CLICKED) {
            if ((int)LOWORD(wp) == IDC_EDITOK) close_text_editor(1);
            else if ((int)LOWORD(wp) == IDC_EDITCANCEL) close_text_editor(0);
        }
        return 0;
    case WM_KEYDOWN: {
        TkEdKey k;
        if (g.editBox) {                                     /* 弹层内：Esc 取消，Ctrl+Enter 确定 */
            if (wp == VK_ESCAPE) { close_text_editor(0); return 0; }
            if (wp == VK_RETURN && (key_mods() & TKED_MOD_CTRL)) { close_text_editor(1); return 0; }
            return DefWindowProcW(hwnd, msg, wp, lp);
        }
        if (!g.ed) return 0;
        if (wp == 'S' && (key_mods() & TKED_MOD_CTRL)) { do_save(key_mods() & TKED_MOD_SHIFT ? 1 : 0); return 0; }
        if (wp == 'O' && (key_mods() & TKED_MOD_CTRL)) { do_open(); return 0; }
        if (wp == 'N' && (key_mods() & TKED_MOD_CTRL)) { do_new(); return 0; }
        if (wp == 'G' && !(key_mods() & TKED_MOD_CTRL)) {
            tked_set_show_grid(g.ed, !tked_show_grid(g.ed));
            InvalidateRect(hwnd, NULL, FALSE);
            set_status();
            return 0;
        }
        k = map_key(wp);
        if (k != TKED_K_NONE) {
            apply_redraw(send_ev(TKED_EV_KEY, 0, 0, k));
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp); }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK main_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_SIZE: {
        int w = LOWORD(lp), ht = HIWORD(lp);
        if (g.canvas) MoveWindow(g.canvas, 0, 0, w, ht > ED_STATUS_H ? ht - ED_STATUS_H : 0, TRUE);
        if (g.status) MoveWindow(g.status, 4, ht > ED_STATUS_H ? ht - ED_STATUS_H : 0, w - 8, ED_STATUS_H, TRUE);
        return 0; }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/* ------------------------------ 入口 ------------------------------ */

int main(int argc, char **argv) {
    WNDCLASSW wc;
    MSG msg;
    HINSTANCE hi = GetModuleHandleW(NULL);

    if (argc >= 2) {
        TkTemplate *tpl = NULL;
        if (tk_template_load(argv[1], TK_IO_ALLOW_NEWER, &tpl) != TK_OK) {
            fprintf(stderr, "cannot open %s\n", argv[1]);
            return 1;
        }
        tked_new(tpl, NULL, &g.ed);
        tk_template_free(tpl);
        strncpy(g.path, argv[1], sizeof g.path - 1);
    } else {
        tked_new(NULL, NULL, &g.ed);
    }
    if (argc >= 3) (void)load_fields(argv[2], &g.fields);    /* 样例数据（可失败） */
    tked_set_sample(g.ed, g.fields);

    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = main_proc;
    wc.hInstance = hi;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_APPWORKSPACE);
    wc.lpszClassName = L"CticketEditorMain";
    if (!RegisterClassW(&wc)) return 1;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = canvas_proc;
    wc.hInstance = hi;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.lpszClassName = L"CticketEditorCanvas";
    if (!RegisterClassW(&wc)) return 1;

    g.main = CreateWindowExW(0, L"CticketEditorMain", L"cticket editor",
                             WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 980, 720,
                             NULL, NULL, hi, NULL);
    if (!g.main) return 1;
    g.canvas = CreateWindowExW(0, L"CticketEditorCanvas", L"", WS_CHILD | WS_VISIBLE,
                               0, 0, 100, 100, g.main, NULL, hi, NULL);
    g.status = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT,
                               4, 0, 100, ED_STATUS_H, g.main, NULL, hi, NULL);
    if (!g.canvas || !g.status) return 1;
    ShowWindow(g.main, SW_SHOW);
    UpdateWindow(g.main);
    set_status();
    rerender();

    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g.ed) tked_free(g.ed);
    if (g.fields) tk_fields_free(g.fields);
    if (g.haveGlyph) tkw_glyph_gdi_destroy(&g.glyph);
    if (g.bm) tk_bitmap_free(g.bm);
    return 0;
}
