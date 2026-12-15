/* 可视化编辑器核心测试：只用公开 API；事件驱动，无 UI。
** 网格用 10cpi/6lpi（cellW=254 精确、cellH=423），纸 190x90mm，便于手算期望值。 */
#include "cticket.h"
#include "tk_test.h"
#include <stdlib.h>
#include <string.h>

/* ------------------------------ 夹具与工具 ------------------------------ */

static TkTemplate *make_tpl(void) {
    TkTemplateMeta m;
    TkTemplate *t = NULL;
    TkElemDesc d;
    memset(&m, 0, sizeof m);
    m.name = "ed"; m.paperW = TK_MM(190); m.paperH = TK_MM(90); m.copies = 1;
    m.grid.cpi = TK_CPI_10; m.grid.lpi = TK_LPI_6;
    if (tk_template_new(&m, &t) != TK_OK) return NULL;
    memset(&d, 0, sizeof d);
    d.type = TK_ELEM_TEXT; d.text = "标题"; d.row = 0; d.col = 2; d.span = 10; d.align = TK_ALIGN_CENTER;
    tk_template_elem_add(t, &d, NULL);
    d.type = TK_ELEM_TEXT; d.text = "发货单位"; d.row = 2; d.col = 1; d.span = 8; d.align = TK_ALIGN_LEFT;
    tk_template_elem_add(t, &d, NULL);
    d.type = TK_ELEM_FIELD; d.text = "sender"; d.row = 2; d.col = 10; d.span = 20;
    tk_template_elem_add(t, &d, NULL);
    d.type = TK_ELEM_LINE; d.rect.left = 2540; d.rect.top = 2540; d.rect.right = 12700; d.rect.bottom = 2540;
    d.penWidth = 28; d.vertical = 0;
    tk_template_elem_add(t, &d, NULL);
    d.type = TK_ELEM_TABLE; d.rect.left = 2540; d.rect.top = 3387; d.rect.right = 7620; d.rect.bottom = 4233;
    d.rows = 2; d.cols = 2; d.rowHeight = 423; d.gridPen = 28;
    tk_template_elem_add(t, &d, NULL);
    return t;
}

static uint32_t ev(TkEd *e, TkEdEvType t, TkUnit x, TkUnit y, uint32_t mods, TkEdKey k) {
    TkEdEvent m;
    memset(&m, 0, sizeof m);
    m.type = t; m.x = x; m.y = y; m.mods = mods; m.key = k;
    return tked_event(e, &m);
}
static uint32_t click(TkEd *e, TkUnit x, TkUnit y) {
    uint32_t r = 0;
    r |= ev(e, TKED_EV_LDOWN, x, y, 0, TKED_K_NONE);
    r |= ev(e, TKED_EV_LUP, x, y, 0, TKED_K_NONE);
    return r;
}
static uint32_t drag(TkEd *e, TkUnit x0, TkUnit y0, TkUnit x1, TkUnit y1, uint32_t mods) {
    uint32_t r = 0;
    r |= ev(e, TKED_EV_LDOWN, x0, y0, mods, TKED_K_NONE);
    r |= ev(e, TKED_EV_MOVE, x1, y1, mods, TKED_K_NONE);
    r |= ev(e, TKED_EV_LUP, x1, y1, mods, TKED_K_NONE);
    return r;
}
static uint32_t key(TkEd *e, TkEdKey k, uint32_t mods) { return ev(e, TKED_EV_KEY, 0, 0, mods, k); }

/* 按文本找元素（撤销后 id 会重排，一律按内容找） */
static int32_t find_elem(const TkEd *e, const char *text, TkElemDesc *out) {
    int32_t i, n = tk_template_elem_count(tked_template((TkEd *)e));
    for (i = 0; i < n; i++) {
        TkElemDesc d;
        if (tk_template_elem_at(tked_template((TkEd *)e), i, &d) == TK_OK && d.text && strcmp(d.text, text) == 0) {
            if (out) *out = d;
            return d.id;
        }
    }
    return 0;
}
static int32_t count_type(const TkEd *e, TkElemType ty) {
    int32_t i, n = tk_template_elem_count(tked_template((TkEd *)e)), c = 0;
    for (i = 0; i < n; i++) {
        TkElemDesc d;
        if (tk_template_elem_at(tked_template((TkEd *)e), i, &d) == TK_OK && d.type == ty) c++;
    }
    return c;
}
static TkTemplate *g_src = NULL;   /* 每个测试的源模板，测试末尾统一释放 */
static TkEd *new_ed(TkFieldSet *fs) {
    TkEd *e = NULL;
    g_src = make_tpl();
    if (tked_new(g_src, fs, &e) != TK_OK) { tk_template_free(g_src); g_src = NULL; return NULL; }
    return e;
}
static void free_ed(TkEd *e) {
    tked_free(e);
    tk_template_free(g_src);
    g_src = NULL;
}

/* 元素中心（纸面坐标） */
static void center_of(const TkEd *e, const char *text, TkUnit *x, TkUnit *y) {
    TkElemDesc d;
    TkRect b;
    CHECK(find_elem(e, text, &d) != 0);
    CHECK_EQ(tk_elem_bounds(tked_template((TkEd *)e), d.id, &b), TK_OK);
    *x = (b.left + b.right) / 2;
    *y = (b.top + b.bottom) / 2;
}
static void save_bytes(const TkEd *e, void **d, size_t *n) {
    *d = NULL; *n = 0;
    CHECK_EQ(tk_template_save_mem(tked_template((TkEd *)e), d, n), TK_OK);
}

/* ------------------------------ 测试 ------------------------------ */

static void test_lifecycle(void) {
    TkTemplate *src = make_tpl();
    TkEd *e = NULL, *e2 = NULL;
    void *a = NULL, *b = NULL;
    size_t na = 0, nb = 0;
    TkElemDesc d;
    CHECK(src != NULL);
    CHECK_EQ(tked_new(src, NULL, &e), TK_OK);
    CHECK(e != NULL);
    CHECK(tked_template(e) != NULL && tked_template(e) != src);          /* 深拷贝，不是同一个对象 */
    save_bytes((const TkEd *)e, &a, &na);
    CHECK_EQ(tk_template_save_mem(src, &b, &nb), TK_OK);                 /* 源模板直接存 */
    CHECK(na == nb && memcmp(a, b, na) == 0);                            /* 内容一致 */
    tk_free(a); tk_free(b);
    /* 改源模板不影响编辑器 */
    memset(&d, 0, sizeof d);
    d.type = TK_ELEM_TEXT; d.text = "junk"; d.row = 9; d.col = 9; d.span = 2;
    CHECK_EQ(tk_template_elem_add(src, &d, NULL), TK_OK);
    CHECK_EQ(tked_sel_count(e), 0);
    CHECK(count_type((const TkEd *)e, TK_ELEM_TEXT) == 2);
    CHECK_EQ(tked_new(NULL, NULL, &e2), TK_OK);                          /* NULL = 默认模板 */
    CHECK(e2 != NULL && tked_template(e2) != NULL);
    CHECK_EQ(tked_event(NULL, NULL), 0);
    CHECK(tked_status(NULL) != NULL);
    tked_free(e2);
    free_ed(e);
    tked_free(NULL);
    tk_template_free(src);
}

static void test_select(void) {
    TkEd *e = NULL;
    TkUnit x, y;
    TkElemDesc d;
    e = new_ed(NULL); CHECK(e != NULL);
    CHECK_EQ(tked_sel_count(e), 0);
    center_of((const TkEd *)e, "标题", &x, &y);
    (void)click(e, x, y);
    CHECK_EQ(tked_sel_count(e), 1);
    CHECK_EQ(tked_sel_id(e, 0), find_elem((const TkEd *)e, "标题", &d));
    CHECK_EQ(tked_sel_id(e, 1), 0);                                      /* 越界 */
    CHECK_EQ(tked_sel_bounds(e, &d.rect), TK_OK);
    (void)click(e, TK_MM(185), TK_MM(88));                               /* 空白处 */
    CHECK_EQ(tked_sel_count(e), 0);
    CHECK_EQ(tked_sel_bounds(e, &d.rect), TK_E_NOTFOUND);
    /* Ctrl+点击 增减选择 */
    center_of((const TkEd *)e, "发货单位", &x, &y);
    (void)click(e, x, y);
    center_of((const TkEd *)e, "sender", &x, &y);
    (void)ev(e, TKED_EV_LDOWN, x, y, TKED_MOD_CTRL, TKED_K_NONE);
    (void)ev(e, TKED_EV_LUP, x, y, TKED_MOD_CTRL, TKED_K_NONE);
    CHECK_EQ(tked_sel_count(e), 2);
    (void)ev(e, TKED_EV_LDOWN, x, y, TKED_MOD_CTRL, TKED_K_NONE);        /* 再点一次取消 */
    (void)ev(e, TKED_EV_LUP, x, y, TKED_MOD_CTRL, TKED_K_NONE);
    CHECK_EQ(tked_sel_count(e), 1);
    /* Tab 循环 */
    (void)key(e, TKED_K_TAB, 0);
    CHECK_EQ(tked_sel_count(e), 1);
    (void)key(e, TKED_K_TAB, TKED_MOD_SHIFT);
    CHECK_EQ(tked_sel_count(e), 1);
    (void)key(e, TKED_K_A, TKED_MOD_CTRL);                               /* 全选 */
    CHECK_EQ(tked_sel_count(e), 5);
    (void)key(e, TKED_K_ESC, 0);
    CHECK_EQ(tked_sel_count(e), 0);
    free_ed(e);
}

static void test_drag_move_text(void) {
    TkEd *e = NULL;
    TkUnit x, y;
    TkElemDesc d;
    e = new_ed(NULL); CHECK(e != NULL);
    center_of((const TkEd *)e, "发货单位", &x, &y);
    /* 拖 1 格 */
    (void)drag(e, x, y, x + 254, y, 0);
    CHECK(find_elem((const TkEd *)e, "发货单位", &d) != 0);
    CHECK_EQ(d.col, 2); CHECK_EQ(d.row, 2);
    CHECK(tked_can_undo(e));
    CHECK_EQ(tked_undo(e), TK_OK);
    CHECK(find_elem((const TkEd *)e, "发货单位", &d) != 0);
    CHECK_EQ(d.col, 1);
    /* 拖不足半格：不动（x 方向 100 单位不够换格） */
    (void)drag(e, x, y, x + 100, y, 0);
    CHECK(find_elem((const TkEd *)e, "发货单位", &d) != 0);
    CHECK_EQ(d.col, 1); CHECK_EQ(d.row, 2);
    CHECK(!tked_can_undo(e));                                            /* 无变更 -> 无撤销步 */
    /* 斜向拖 3 列 2 行（用格线间距：中心在行中央，必须用 grid_y 差值才不跨行界） */
    {   TkGridSpec g; memset(&g, 0, sizeof g); g.cpi = TK_CPI_10; g.lpi = TK_LPI_6;
        (void)drag(e, x, y, x + 3 * 254, y + (tk_grid_y(&g, 4) - tk_grid_y(&g, 2)), 0);
    }
    CHECK(find_elem((const TkEd *)e, "发货单位", &d) != 0);
    CHECK_EQ(d.col, 4); CHECK_EQ(d.row, 4);
    CHECK_EQ(tked_undo(e), TK_OK);
    /* Alt 自由移动：文字仍按格（最小分辨率），100 单位不足以换格 */
    (void)drag(e, x, y, x + 100, y, TKED_MOD_ALT);
    CHECK(find_elem((const TkEd *)e, "发货单位", &d) != 0);
    CHECK_EQ(d.col, 1);
    /* 拖到左上角：钳制到 0 */
    (void)drag(e, x, y, 0, 0, 0);
    CHECK(find_elem((const TkEd *)e, "发货单位", &d) != 0);
    CHECK_EQ(d.col, 0); CHECK_EQ(d.row, 0);
    (void)key(e, TKED_K_LEFT, 0);                                        /* 已在边缘 */
    CHECK(find_elem((const TkEd *)e, "发货单位", &d) != 0);
    CHECK_EQ(d.col, 0);
    CHECK(strstr(tked_status(e), "边缘") != NULL);
    free_ed(e);
}

static void test_drag_snap_walk(void) {
    /* 把元素拖到一串目标坐标，验证 col/row 精确等于最近格 */
    TkEd *e = NULL;
    int32_t c;
    e = new_ed(NULL); CHECK(e != NULL);
    for (c = 0; c <= 70; c += 7) {
        TkElemDesc d;
        TkUnit x, y;
        center_of((const TkEd *)e, "标题", &x, &y);
        (void)drag(e, x, y, (TkUnit)(c * 254), y, 0);
        CHECK(find_elem((const TkEd *)e, "标题", &d) != 0);
        CHECK_EQ(d.col, c > 5 ? c - 5 : 0);                              /* 锚点列 7 - 元素列 2 = 偏移 5 */
        CHECK_EQ(d.row, 0);
        if (c != 7) CHECK_EQ(tked_undo(e), TK_OK);                      /* c=7：目标==原位，无撤销步 */
        else CHECK(!tked_can_undo(e));
    }
    free_ed(e);
}

/* 半格拖动必须四舍五入到最近格（不是截断） */
static void test_drag_rounding(void) {
    TkEd *e = NULL;
    TkElemDesc d;
    e = new_ed(NULL); CHECK(e != NULL);
    {   TkUnit x, y;
        center_of((const TkEd *)e, "发货单位", &x, &y);              /* 锚点列 5 */
        (void)drag(e, x, y, x + 254 + 178, y, 0);                   /* +1.7 格 -> 2 格 */
        CHECK(find_elem((const TkEd *)e, "发货单位", &d) != 0);
        CHECK_EQ(d.col, 3);
        CHECK_EQ(tked_undo(e), TK_OK);
        (void)drag(e, x, y, x + 254 + 76, y, 0);                    /* +1.3 格 -> 1 格 */
        CHECK(find_elem((const TkEd *)e, "发货单位", &d) != 0);
        CHECK_EQ(d.col, 2);
        CHECK_EQ(tked_undo(e), TK_OK);
        (void)drag(e, x, y, x - (254 + 178), y, 0);                  /* -1.7 格 -> -2 格 */
        CHECK(find_elem((const TkEd *)e, "发货单位", &d) != 0);
        CHECK_EQ(d.col, 0);                                          /* 1-2 = -1 钳到 0 */
    }
    /* 行方向同理（用格线差保证锚点对齐） */
    {   TkGridSpec g; TkElemDesc dd; TkUnit x, y;
        memset(&g, 0, sizeof g); g.cpi = TK_CPI_10; g.lpi = TK_LPI_6;
        CHECK(find_elem((const TkEd *)e, "标题", &dd) != 0);
        x = tk_grid_x(&g, dd.col) + 254 / 2;                         /* 格中央 */
        y = tk_grid_y(&g, dd.row) + 423 / 2;
        (void)drag(e, x, y, x, y + 423 + 260, 0);                    /* +1.6 行 -> 2 行 */
        CHECK(find_elem((const TkEd *)e, "标题", &dd) != 0);
        CHECK_EQ(dd.row, 2);
    }
    free_ed(e);
}

static void test_span_handle(void) {
    TkEd *e = NULL;
    TkUnit x, y;
    TkElemDesc d;
    TkEdHandle h[4];
    int32_t n = 0;
    e = new_ed(NULL); CHECK(e != NULL);
    center_of((const TkEd *)e, "标题", &x, &y);
    (void)click(e, x, y);
    CHECK(find_elem((const TkEd *)e, "标题", &d) != 0);
    CHECK_EQ(tked_elem_handles(e, d.id, h, &n), TK_OK);
    CHECK_EQ(n, 1); CHECK_EQ(h[0].kind, 2);
    CHECK_EQ(h[0].x, 2 * 254 + 10 * 254);                                /* 右缘 = grid_x(col+span) */
    /* 拖手柄 +3 格 */
    (void)drag(e, h[0].x, h[0].y, h[0].x + 3 * 254, h[0].y, 0);
    CHECK(find_elem((const TkEd *)e, "标题", &d) != 0);
    CHECK_EQ(d.span, 13);
    CHECK_EQ(tked_undo(e), TK_OK);
    CHECK(find_elem((const TkEd *)e, "标题", &d) != 0);
    CHECK_EQ(d.span, 10);
    /* 拖手柄大幅向左：span 钳制到 1 */
    (void)drag(e, h[0].x, h[0].y, 0, h[0].y, 0);
    CHECK(find_elem((const TkEd *)e, "标题", &d) != 0);
    CHECK_EQ(d.span, 1);
    /* + / - 键改跨度（合并撤销） */
    (void)key(e, TKED_K_PLUS, 0);
    (void)key(e, TKED_K_PLUS, 0);
    (void)key(e, TKED_K_PLUS, 0);
    CHECK(find_elem((const TkEd *)e, "标题", &d) != 0);
    CHECK_EQ(d.span, 4);
    CHECK_EQ(tked_undo(e), TK_OK);                                       /* 三次 + 合并为一步 */
    CHECK(find_elem((const TkEd *)e, "标题", &d) != 0);
    CHECK_EQ(d.span, 1);
    (void)key(e, TKED_K_MINUS, 0);
    CHECK(find_elem((const TkEd *)e, "标题", &d) != 0);
    CHECK_EQ(d.span, 1);                                                 /* 已到下界 */
    free_ed(e);
}

static void test_line_handle(void) {
    TkEd *e = NULL;
    TkElemDesc d;
    TkEdHandle h[4];
    int32_t n = 0, id;
    e = new_ed(NULL); CHECK(e != NULL);
    id = find_elem((const TkEd *)e, "sender", &d);                       /* 借位找线：直接按下标找 LINE */
    (void)id;
    {   int32_t i, cnt = tk_template_elem_count(tked_template(e));
        for (i = 0; i < cnt; i++) {
            if (tk_template_elem_at(tked_template(e), i, &d) == TK_OK && d.type == TK_ELEM_LINE) break;
            d.type = TK_ELEM_TEXT;
        }
        CHECK(d.type == TK_ELEM_LINE);
    }
    (void)click(e, (d.rect.left + d.rect.right) / 2, d.rect.top);        /* 点在线上 */
    CHECK_EQ(tked_sel_count(e), 1);
    CHECK_EQ(tked_elem_handles(e, d.id, h, &n), TK_OK);
    CHECK_EQ(n, 2); CHECK_EQ(h[0].kind, 1); CHECK_EQ(h[1].kind, 1);
    CHECK_EQ(h[0].x, 2540); CHECK_EQ(h[1].x, 12700);
    /* 拖右端点向右 5 格、且故意带纵向偏移：水平线只改 x，且落在格线上 */
    (void)drag(e, h[1].x, h[1].y, h[1].x + 5 * 254, h[1].y + 900, 0);
    {   int32_t i, cnt = tk_template_elem_count(tked_template(e));
        TkElemDesc ld; ld.type = TK_ELEM_TEXT;
        for (i = 0; i < cnt; i++)
            if (tk_template_elem_at(tked_template(e), i, &ld) == TK_OK && ld.type == TK_ELEM_LINE) break;
        CHECK_EQ(ld.rect.top, 2540); CHECK_EQ(ld.rect.bottom, 2540);     /* 轴锁定 */
        CHECK_EQ(ld.rect.right, 12700 + 5 * 254);
        CHECK_EQ(ld.rect.left, 2540);
    }
    CHECK_EQ(tked_undo(e), TK_OK);
    /* Alt：端点用原始坐标（不吸附） */
    (void)drag(e, h[1].x, h[1].y, h[1].x + 300, h[1].y, TKED_MOD_ALT);
    {   int32_t i, cnt = tk_template_elem_count(tked_template(e));
        TkElemDesc ld; ld.type = TK_ELEM_TEXT;
        for (i = 0; i < cnt; i++)
            if (tk_template_elem_at(tked_template(e), i, &ld) == TK_OK && ld.type == TK_ELEM_LINE) break;
        CHECK_EQ(ld.rect.right, 12700 + 300);
    }
    free_ed(e);
}

static void test_table_handle(void) {
    TkEd *e = NULL;
    TkElemDesc d;
    TkEdHandle h[4];
    int32_t n = 0, i, cnt;
    e = new_ed(NULL); CHECK(e != NULL);
    cnt = tk_template_elem_count(tked_template(e));
    d.type = TK_ELEM_TEXT;
    for (i = 0; i < cnt; i++)
        if (tk_template_elem_at(tked_template(e), i, &d) == TK_OK && d.type == TK_ELEM_TABLE) break;
    CHECK(d.type == TK_ELEM_TABLE);
    (void)click(e, (d.rect.left + d.rect.right) / 2, (d.rect.top + d.rect.bottom) / 2);
    CHECK_EQ(tked_sel_count(e), 1);
    CHECK_EQ(tked_elem_handles(e, d.id, h, &n), TK_OK);
    CHECK_EQ(n, 4);
    /* 拖右下角 (+5 列, +2 行)：矩形吸附到格线 */
    (void)drag(e, h[2].x, h[2].y, h[2].x + 5 * 254, h[2].y + 2 * 424, 0);
    {   TkElemDesc td; int32_t j;
        td.type = TK_ELEM_TEXT;
        for (j = 0; j < tk_template_elem_count(tked_template(e)); j++)
            if (tk_template_elem_at(tked_template(e), j, &td) == TK_OK && td.type == TK_ELEM_TABLE) break;
        CHECK_EQ(td.rect.right, 7620 + 5 * 254);
        CHECK_EQ(td.rect.bottom, 4233 + (tk_grid_y(&(TkGridSpec){0, 0, TK_CPI_10, TK_LPI_6}, 10 + 2) - tk_grid_y(&(TkGridSpec){0, 0, TK_CPI_10, TK_LPI_6}, 10)));
        CHECK_EQ(td.rect.left, 2540); CHECK_EQ(td.rect.top, 3387);
    }
    CHECK_EQ(tked_undo(e), TK_OK);
    free_ed(e);
}

static void test_marquee(void) {
    TkEd *e = NULL;
    e = new_ed(NULL); CHECK(e != NULL);
    (void)drag(e, 0, 0, 9000, 1500, 0);                                  /* 罩住三行文字 */
    CHECK_EQ(tked_sel_count(e), 3);
    /* Ctrl 保持已有选择再框选（起点远离线条，避免落进拾取样差变成拖动） */
    (void)ev(e, TKED_EV_LDOWN, 2540, 2200, TKED_MOD_CTRL, TKED_K_NONE);
    (void)ev(e, TKED_EV_MOVE, 8000, 4000, TKED_MOD_CTRL, TKED_K_NONE);
    (void)ev(e, TKED_EV_LUP, 8000, 4000, TKED_MOD_CTRL, TKED_K_NONE);    /* 罩住线与表格 */
    CHECK_EQ(tked_sel_count(e), 5);
    /* 橡皮筋只在拖动期间可见 */
    {   TkRect r;
        CHECK_EQ(tked_rubberband(e, &r), 0);
    }
    free_ed(e);
}

static void test_rubberband_visible_during_drag(void) {
    TkEd *e = NULL;
    TkRect r;
    e = new_ed(NULL); CHECK(e != NULL);
    (void)ev(e, TKED_EV_LDOWN, 0, 0, 0, TKED_K_NONE);
    (void)ev(e, TKED_EV_MOVE, 2000, 1000, 0, TKED_K_NONE);
    CHECK_EQ(tked_rubberband(e, &r), 1);
    CHECK_EQ(r.left, 0); CHECK_EQ(r.top, 0); CHECK_EQ(r.right, 2000); CHECK_EQ(r.bottom, 1000);
    (void)ev(e, TKED_EV_LUP, 2000, 1000, 0, TKED_K_NONE);
    CHECK_EQ(tked_rubberband(e, &r), 0);
    free_ed(e);
}

static void test_create_tools(void) {
    TkEd *e = NULL;
    TkElemDesc d;
    e = new_ed(NULL); CHECK(e != NULL);
    /* TEXT：点击 -> 默认跨度 4 */
    CHECK_EQ(tked_set_tool(e, TKED_TOOL_TEXT), TK_OK);
    (void)click(e, 2540, 2540);                                          /* col 10 row 6 */
    CHECK(find_elem((const TkEd *)e, "文字", &d) != 0);
    CHECK_EQ(d.col, 10); CHECK_EQ(d.row, 6); CHECK_EQ(d.span, 4);
    CHECK_EQ(tked_tool(e), TKED_TOOL_SELECT);                            /* 创建后回到选择工具 */
    CHECK_EQ(tked_sel_count(e), 1);
    CHECK_EQ(tked_undo(e), TK_OK);
    /* TEXT：拖出宽度 */
    CHECK_EQ(tked_set_tool(e, TKED_TOOL_TEXT), TK_OK);
    (void)drag(e, 2540, 2540, 2540 + 6 * 254, 2540, 0);
    CHECK(find_elem((const TkEd *)e, "文字", &d) != 0);
    CHECK_EQ(d.span, 6);
    CHECK_EQ(tked_undo(e), TK_OK);
    /* FIELD */
    CHECK_EQ(tked_set_tool(e, TKED_TOOL_FIELD), TK_OK);
    (void)click(e, 1270, 847);
    CHECK(find_elem((const TkEd *)e, "field", &d) != 0);
    CHECK_EQ(d.type, TK_ELEM_FIELD); CHECK_EQ(d.col, 5); CHECK_EQ(d.row, 2);
    CHECK_EQ(tked_undo(e), TK_OK);
    /* LINE：水平 */
    CHECK_EQ(tked_set_tool(e, TKED_TOOL_LINE), TK_OK);
    (void)drag(e, 2540, 3387, 7620, 3387, 0);
    {   int32_t i, cnt = tk_template_elem_count(tked_template(e));
        TkElemDesc ld; ld.type = TK_ELEM_TEXT;
        for (i = 0; i < cnt; i++)
            if (tk_template_elem_at(tked_template(e), i, &ld) == TK_OK && ld.type == TK_ELEM_LINE && ld.rect.top == 3387) break;
        CHECK(ld.type == TK_ELEM_LINE);
        CHECK_EQ(ld.rect.left, 2540); CHECK_EQ(ld.rect.right, 7620);
        CHECK_EQ(ld.rect.top, 3387); CHECK_EQ(ld.rect.bottom, 3387); CHECK_EQ(ld.vertical, 0);
    }
    CHECK_EQ(tked_undo(e), TK_OK);
    /* LINE：纵向拖 -> 竖线 */
    CHECK_EQ(tked_set_tool(e, TKED_TOOL_LINE), TK_OK);
    (void)drag(e, 2540, 3387, 2600, 3387 + 3 * 424, 0);
    {   int32_t i, cnt = tk_template_elem_count(tked_template(e));
        TkElemDesc ld; ld.type = TK_ELEM_TEXT;
        for (i = 0; i < cnt; i++)
            if (tk_template_elem_at(tked_template(e), i, &ld) == TK_OK && ld.type == TK_ELEM_LINE && ld.vertical) break;
        CHECK(ld.type == TK_ELEM_LINE && ld.vertical);
        CHECK_EQ(ld.rect.left, ld.rect.right);
        CHECK_EQ(ld.rect.top, 3387);
    }
    CHECK_EQ(tked_undo(e), TK_OK);
    /* LINE：零长度 -> 不创建 */
    {   int32_t before = tk_template_elem_count(tked_template(e));
        CHECK_EQ(tked_set_tool(e, TKED_TOOL_LINE), TK_OK);
        (void)click(e, 5080, 5080);
        CHECK_EQ(tk_template_elem_count(tked_template(e)), before);
        CHECK(!tked_can_undo(e));                                        /* 未创建 -> 无撤销步 */
    }
    /* TABLE */
    CHECK_EQ(tked_set_tool(e, TKED_TOOL_TABLE), TK_OK);
    (void)drag(e, 2540, 3387, 7620, 3387 + 3 * 424, 0);
    {   int32_t i, cnt = tk_template_elem_count(tked_template(e));
        TkElemDesc td; td.type = TK_ELEM_TEXT;
        for (i = 0; i < cnt; i++)
            if (tk_template_elem_at(tked_template(e), i, &td) == TK_OK && td.type == TK_ELEM_TABLE && td.rect.top == 3387 && td.rows == 3) break;
        CHECK(td.type == TK_ELEM_TABLE);
        CHECK_EQ(td.cols, 2);
        CHECK_EQ(td.rect.bottom - td.rect.top, 3 * 423);
    }
    CHECK_EQ(tked_undo(e), TK_OK);
    /* 非法工具 */
    CHECK_EQ(tked_set_tool(e, (TkEdTool)99), TK_E_INVALID_ARG);
    free_ed(e);
}

static void test_delete_and_undo(void) {
    TkEd *e = NULL;
    e = new_ed(NULL); CHECK(e != NULL);
    {   TkUnit x, y;
        center_of((const TkEd *)e, "标题", &x, &y);
        (void)click(e, x, y);
    }
    CHECK_EQ(tked_sel_count(e), 1);
    CHECK_EQ(count_type((const TkEd *)e, TK_ELEM_TEXT), 2);
    (void)key(e, TKED_K_DELETE, 0);
    CHECK_EQ(count_type((const TkEd *)e, TK_ELEM_TEXT), 1);
    CHECK_EQ(tked_sel_count(e), 0);
    CHECK(find_elem((const TkEd *)e, "标题", NULL) == 0);
    CHECK_EQ(tked_undo(e), TK_OK);
    CHECK(find_elem((const TkEd *)e, "标题", NULL) != 0);                /* 恢复（id 可能不同） */
    CHECK_EQ(count_type((const TkEd *)e, TK_ELEM_TEXT), 2);
    /* 无选择时 Delete */
    (void)key(e, TKED_K_DELETE, 0);
    CHECK_EQ(count_type((const TkEd *)e, TK_ELEM_TEXT), 2);
    free_ed(e);
}

static void test_nudge(void) {
    TkEd *e = NULL;
    TkElemDesc d;
    e = new_ed(NULL); CHECK(e != NULL);
    {   TkUnit x, y;
        center_of((const TkEd *)e, "标题", &x, &y);
        (void)click(e, x, y);
    }
    (void)key(e, TKED_K_RIGHT, 0);
    (void)key(e, TKED_K_DOWN, 0);
    CHECK(find_elem((const TkEd *)e, "标题", &d) != 0);
    CHECK_EQ(d.col, 3); CHECK_EQ(d.row, 1);
    (void)key(e, TKED_K_RIGHT, TKED_MOD_SHIFT);                          /* Shift = 5 格 */
    CHECK(find_elem((const TkEd *)e, "标题", &d) != 0);
    CHECK_EQ(d.col, 8);
    /* 连续方向键合并为一个撤销步：RIGHT+DOWN+Shift+RIGHT 一起回到起点 */
    CHECK(tked_can_undo(e));
    CHECK_EQ(tked_undo(e), TK_OK);
    CHECK(find_elem((const TkEd *)e, "标题", &d) != 0);
    CHECK_EQ(d.col, 2); CHECK_EQ(d.row, 0);
    /* 线条微调 = 整格位移 */
    {   int32_t i, cnt = tk_template_elem_count(tked_template(e));
        TkElemDesc ld; ld.type = TK_ELEM_TEXT;
        for (i = 0; i < cnt; i++)
            if (tk_template_elem_at(tked_template(e), i, &ld) == TK_OK && ld.type == TK_ELEM_LINE) break;
        (void)click(e, (ld.rect.left + ld.rect.right) / 2, ld.rect.top);
        (void)key(e, TKED_K_DOWN, 0);
        for (i = 0; i < cnt; i++)
            if (tk_template_elem_at(tked_template(e), i, &ld) == TK_OK && ld.type == TK_ELEM_LINE) break;
        CHECK_EQ(ld.rect.top, 2540 + 423);                               /* grid_y(7)-grid_y(6) */
        CHECK_EQ(ld.rect.bottom, 2540 + 423);
    }
    free_ed(e);
}

static void test_undo_redo_and_merge(void) {
    TkEd *e = NULL;
    TkElemDesc d;
    int i;
    e = new_ed(NULL); CHECK(e != NULL);
    CHECK(!tked_can_undo(e) && !tked_can_redo(e));
    CHECK_EQ(tked_undo(e), TK_E_NOTFOUND);
    CHECK_EQ(tked_redo(e), TK_E_NOTFOUND);
    {   TkUnit x, y;
        center_of((const TkEd *)e, "标题", &x, &y);
        (void)click(e, x, y);
    }
    /* 右移 3 次 -> 一步撤销 */
    for (i = 0; i < 3; i++) (void)key(e, TKED_K_RIGHT, 0);
    CHECK(find_elem((const TkEd *)e, "标题", &d) != 0);
    CHECK_EQ(d.col, 5);
    CHECK_EQ(tked_undo(e), TK_OK);
    CHECK(find_elem((const TkEd *)e, "标题", &d) != 0);
    CHECK_EQ(d.col, 2);
    CHECK_EQ(tked_redo(e), TK_OK);
    CHECK(find_elem((const TkEd *)e, "标题", &d) != 0);
    CHECK_EQ(d.col, 5);
    /* 换标签后重新成组 */
    (void)key(e, TKED_K_PLUS, 0);
    CHECK(find_elem((const TkEd *)e, "标题", &d) != 0);
    CHECK_EQ(d.span, 11);
    (void)key(e, TKED_K_RIGHT, 0);
    CHECK(find_elem((const TkEd *)e, "标题", &d) != 0);
    CHECK_EQ(d.col, 6);
    CHECK_EQ(tked_undo(e), TK_OK);                                       /* 撤 RIGHT */
    CHECK(find_elem((const TkEd *)e, "标题", &d) != 0);
    CHECK_EQ(d.col, 5); CHECK_EQ(d.span, 11);
    CHECK_EQ(tked_undo(e), TK_OK);                                       /* 撤 PLUS */
    CHECK(find_elem((const TkEd *)e, "标题", &d) != 0);
    CHECK_EQ(d.span, 10);
    CHECK_EQ(tked_undo(e), TK_OK);                                       /* 撤整组 RIGHT×3+redo */
    CHECK(find_elem((const TkEd *)e, "标题", &d) != 0);
    CHECK_EQ(d.col, 2);
    CHECK(!tked_can_undo(e));
    /* 深度上限：交替两类操作 105 次 -> 最多 100 步 */
    for (i = 0; i < 105; i++) (void)key(e, i % 2 ? TKED_K_RIGHT : TKED_K_PLUS, 0);
    {   int steps = 0;
        while (tked_can_undo(e)) { CHECK_EQ(tked_undo(e), TK_OK); steps++; CHECK(steps <= TKED_MAX_UNDO); }
        CHECK_EQ(steps, TKED_MAX_UNDO);
    }
    free_ed(e);
}

static void test_clipboard(void) {
    TkEd *e = NULL;
    TkElemDesc d;
    e = new_ed(NULL); CHECK(e != NULL);
    (void)key(e, TKED_K_V, TKED_MOD_CTRL);                               /* 空剪贴板 */
    CHECK_EQ(tk_template_elem_count(tked_template(e)), 5);
    /* 复制 + 粘贴：右下错一格 */
    {   TkUnit x, y;
        center_of((const TkEd *)e, "发货单位", &x, &y);
        (void)click(e, x, y);
    }
    (void)key(e, TKED_K_C, TKED_MOD_CTRL);
    CHECK(strstr(tked_status(e), "已复制") != NULL);
    (void)key(e, TKED_K_V, TKED_MOD_CTRL);
    CHECK_EQ(tk_template_elem_count(tked_template(e)), 6);
    CHECK(find_elem((const TkEd *)e, "发货单位", &d) != 0);              /* 找到的是原元素 */
    CHECK_EQ(d.col, 1); CHECK_EQ(d.row, 2);
    {   /* 新粘贴的元素在下标 5 */
        TkElemDesc p;
        CHECK_EQ(tk_template_elem_at(tked_template(e), 5, &p), TK_OK);
        CHECK_EQ(p.type, TK_ELEM_TEXT);
        CHECK_EQ(p.col, 2); CHECK_EQ(p.row, 3);
        CHECK_EQ(tked_sel_count(e), 1);
        CHECK_EQ(tked_sel_id(e, 0), p.id);
    }
    CHECK_EQ(tked_undo(e), TK_OK);
    CHECK_EQ(tk_template_elem_count(tked_template(e)), 5);
    /* 剪切 + 粘贴 */
    {   TkUnit x, y;
        center_of((const TkEd *)e, "sender", &x, &y);
        (void)click(e, x, y);
    }
    (void)key(e, TKED_K_X, TKED_MOD_CTRL);
    CHECK_EQ(tk_template_elem_count(tked_template(e)), 4);
    CHECK(find_elem((const TkEd *)e, "sender", NULL) == 0);
    (void)key(e, TKED_K_V, TKED_MOD_CTRL);
    CHECK_EQ(tk_template_elem_count(tked_template(e)), 5);
    {   TkElemDesc p;
        CHECK_EQ(tk_template_elem_at(tked_template(e), 4, &p), TK_OK);
        CHECK_EQ(p.type, TK_ELEM_FIELD);
        CHECK(strcmp(p.text, "sender") == 0);
        CHECK_EQ(p.col, 11); CHECK_EQ(p.row, 3);
    }
    /* Ctrl+D = 就地复制粘贴 */
    {   TkUnit x, y;
        center_of((const TkEd *)e, "标题", &x, &y);
        (void)click(e, x, y);
    }
    (void)key(e, TKED_K_D, TKED_MOD_CTRL);
    CHECK_EQ(tk_template_elem_count(tked_template(e)), 6);
    free_ed(e);
}

static void test_esc_cancel_drag(void) {
    TkEd *e = NULL;
    TkElemDesc d;
    e = new_ed(NULL); CHECK(e != NULL);
    {   TkUnit x, y;
        center_of((const TkEd *)e, "发货单位", &x, &y);
        (void)ev(e, TKED_EV_LDOWN, x, y, 0, TKED_K_NONE);
        (void)ev(e, TKED_EV_MOVE, x + 5 * 254, y, 0, TKED_K_NONE);
        (void)key(e, TKED_K_ESC, 0);                                     /* 取消拖动 */
    }
    CHECK(find_elem((const TkEd *)e, "发货单位", &d) != 0);
    CHECK_EQ(d.col, 1); CHECK_EQ(d.row, 2);
    CHECK(!tked_can_undo(e));                                            /* 取消不产生撤销步 */
    /* Esc 层级：取消选择 -> 回选择工具 */
    CHECK_EQ(tked_sel_count(e), 1);
    (void)key(e, TKED_K_ESC, 0);
    CHECK_EQ(tked_sel_count(e), 0);
    CHECK_EQ(tked_set_tool(e, TKED_TOOL_TEXT), TK_OK);
    (void)key(e, TKED_K_ESC, 0);
    CHECK_EQ(tked_tool(e), TKED_TOOL_SELECT);
    free_ed(e);
}

static void test_update_and_validation(void) {
    TkEd *e = NULL;
    TkElemDesc d;
    void *a = NULL, *b = NULL;
    size_t na = 0, nb = 0;
    e = new_ed(NULL); CHECK(e != NULL);
    CHECK(find_elem((const TkEd *)e, "标题", &d) != 0);
    save_bytes((const TkEd *)e, &a, &na);
    d.span = 0;                                                          /* 非法 */
    CHECK_EQ(tked_update_elem(e, &d), TK_E_INVALID_ARG);
    save_bytes((const TkEd *)e, &b, &nb);
    CHECK(na == nb && memcmp(a, b, na) == 0);                            /* 模板未被改动 */
    CHECK(!tked_can_undo(e));                                            /* 也没有撤销步 */
    tk_free(b);
    d.span = 30; d.text = "新标题";
    CHECK_EQ(tked_update_elem(e, &d), TK_OK);
    CHECK(find_elem((const TkEd *)e, "新标题", &d) != 0);
    CHECK_EQ(d.span, 30);
    CHECK(tked_can_undo(e));
    CHECK_EQ(tked_undo(e), TK_OK);
    CHECK(find_elem((const TkEd *)e, "标题", &d) != 0);
    /* add_elem */
    memset(&d, 0, sizeof d);
    d.type = TK_ELEM_TEXT; d.text = "添加的"; d.row = 5; d.col = 5; d.span = 6;
    {   int32_t id = 0;
        CHECK_EQ(tked_add_elem(e, &d, &id), TK_OK);
        CHECK(id > 0);
        CHECK_EQ(tked_sel_count(e), 1);
        CHECK_EQ(tked_sel_id(e, 0), id);
        CHECK(find_elem((const TkEd *)e, "添加的", NULL) != 0);
        CHECK_EQ(tked_undo(e), TK_OK);
        CHECK(find_elem((const TkEd *)e, "添加的", NULL) == 0);
    }
    tk_free(a);
    free_ed(e);
}

static void test_begin_commit_rollback(void) {
    TkEd *e = NULL;
    TkElemDesc d;
    e = new_ed(NULL); CHECK(e != NULL);
    /* rollback */
    CHECK_EQ(tked_begin(e), TK_OK);
    memset(&d, 0, sizeof d);
    d.type = TK_ELEM_TEXT; d.text = "临时"; d.row = 1; d.col = 1; d.span = 2;
    CHECK_EQ(tk_template_elem_add(tked_template(e), &d, NULL), TK_OK);
    CHECK_EQ(tk_template_elem_count(tked_template(e)), 6);
    (void)key(e, TKED_K_DELETE, 0);                                      /* 期间事件被拒 */
    CHECK(strstr(tked_status(e), "commit") != NULL);
    tked_rollback(e);
    CHECK_EQ(tk_template_elem_count(tked_template(e)), 5);
    CHECK(!tked_dirty(e));
    /* commit：改 cpi 可撤销 */
    {   TkTemplateMeta m;
        CHECK_EQ(tked_begin(e), TK_OK);
        CHECK_EQ(tk_template_get_meta(tked_template(e), &m), TK_OK);
        m.grid.cpi = TK_CPI_17;
        CHECK_EQ(tk_template_set_meta(tked_template(e), &m), TK_OK);
        CHECK_EQ(tked_commit(e), TK_OK);
        CHECK(tked_dirty(e));
        CHECK(tked_can_undo(e));
        CHECK_EQ(tked_undo(e), TK_OK);
        CHECK_EQ(tk_template_get_meta(tked_template(e), &m), TK_OK);
        CHECK_EQ(m.grid.cpi, TK_CPI_10);
    }
    /* 嵌套 begin 拒绝 */
    CHECK_EQ(tked_begin(e), TK_OK);
    CHECK_EQ(tked_begin(e), TK_E_INVALID_ARG);
    tked_rollback(e);
    free_ed(e);
}

static void test_preview_mode(void) {
    TkFieldSet *fs = NULL;
    TkEd *e = NULL;
    TkDisplayList *dl = NULL;
    TkElemDesc d;
    e = new_ed(fs); CHECK(e != NULL);                       /* 无样例数据 */
    CHECK(!tked_preview_mode(e));
    /* 设计模式：缺失字段印 {sender} */
    CHECK_EQ(tked_render(e, &dl), TK_OK);
    {   int32_t i, n = tk_dl_count(dl), found = 0;
        for (i = 0; i < n; i++) {
            const TkOp *op = tk_dl_op(dl, i);
            if (op->type == TK_OP_TEXT && op->utf8 && strcmp(op->utf8, "{sender}") == 0) found = 1;
        }
        CHECK(found);
    }
    tk_dl_free(dl);
    (void)key(e, TKED_K_F6, 0);
    CHECK(tked_preview_mode(e));
    CHECK_EQ(tked_render(e, &dl), TK_OK);                                /* 预览模式：字段缺失 -> 空 */
    {   int32_t i, n = tk_dl_count(dl), found = 0;
        for (i = 0; i < n; i++) {
            const TkOp *op = tk_dl_op(dl, i);
            if (op->type == TK_OP_TEXT && op->utf8 && strcmp(op->utf8, "{sender}") == 0) found = 1;
        }
        CHECK(!found);
    }
    tk_dl_free(dl);
    /* 编辑被拒绝 */
    {   TkUnit x, y;
        center_of((const TkEd *)e, "发货单位", &x, &y);
        (void)click(e, x, y);                                            /* 可以选择 */
        CHECK_EQ(tked_sel_count(e), 1);
        (void)drag(e, x, y, x + 5 * 254, y, 0);
        CHECK(find_elem((const TkEd *)e, "发货单位", &d) != 0);
        CHECK_EQ(d.col, 1);
        (void)key(e, TKED_K_DELETE, 0);
        CHECK_EQ(tk_template_elem_count(tked_template(e)), 5);
        (void)key(e, TKED_K_RIGHT, 0);
        CHECK(find_elem((const TkEd *)e, "发货单位", &d) != 0);
        CHECK_EQ(d.col, 1);
        CHECK(strstr(tked_status(e), "F6") != NULL);
    }
    CHECK_EQ(tked_set_tool(e, TKED_TOOL_TEXT), TK_E_INVALID_ARG);
    (void)key(e, TKED_K_F6, 0);                                          /* 回设计 */
    CHECK(!tked_preview_mode(e));
    /* 有样例数据：两种模式都显示值 */
    CHECK_EQ(tk_fields_new(&fs), TK_OK);
    CHECK_EQ(tk_fields_set(fs, "sender", "东风水泥厂"), TK_OK);
    tked_set_sample(e, fs);
    CHECK_EQ(tked_render(e, &dl), TK_OK);
    {   int32_t i, n = tk_dl_count(dl), found = 0;
        for (i = 0; i < n; i++) {
            const TkOp *op = tk_dl_op(dl, i);
            if (op->type == TK_OP_TEXT && op->utf8 && strcmp(op->utf8, "东风水泥厂") == 0) found = 1;
        }
        CHECK(found);
    }
    tk_dl_free(dl);
    tk_fields_free(fs);
    free_ed(e);
}

static void test_align(void) {
    TkEd *e = NULL;
    TkElemDesc d;
    e = new_ed(NULL); CHECK(e != NULL);
    /* 加两个不同列的文字 */
    memset(&d, 0, sizeof d);
    d.type = TK_ELEM_TEXT; d.text = "A"; d.row = 5; d.col = 3; d.span = 4;
    CHECK_EQ(tked_add_elem(e, &d, NULL), TK_OK);
    d.text = "B"; d.col = 9; d.span = 6;
    CHECK_EQ(tked_add_elem(e, &d, NULL), TK_OK);
    d.text = "C"; d.col = 15; d.span = 2;
    CHECK_EQ(tked_add_elem(e, &d, NULL), TK_OK);
    (void)key(e, TKED_K_A, TKED_MOD_CTRL);
    CHECK_EQ(tked_sel_count(e), 8);
    {   int32_t ids[3], i, j, n = 0;
        /* 只选三个新文字：先全选再减？用 Ctrl 点选三个 */
        (void)key(e, TKED_K_ESC, 0);
        for (i = 0; i < tk_template_elem_count(tked_template(e)); i++) {
            TkElemDesc dd;
            tk_template_elem_at(tked_template(e), i, &dd);
            if (dd.type == TK_ELEM_TEXT && dd.row == 5) {
                TkRect b;
                tk_elem_bounds(tked_template(e), dd.id, &b);
                (void)ev(e, TKED_EV_LDOWN, (b.left + b.right) / 2, (b.top + b.bottom) / 2, TKED_MOD_CTRL, TKED_K_NONE);
                (void)ev(e, TKED_EV_LUP, (b.left + b.right) / 2, (b.top + b.bottom) / 2, TKED_MOD_CTRL, TKED_K_NONE);
                if (n < 3) ids[n++] = dd.id;
            }
        }
        CHECK_EQ(tked_sel_count(e), 3);
        CHECK_EQ(tked_align_sel(e, TKED_ALIGN_LEFT), TK_OK);
        for (j = 0; j < 3; j++) {
            TkElemDesc dd;
            CHECK_EQ(tk_template_elem_find(tked_template(e), ids[j], &i), TK_OK);
            tk_template_elem_at(tked_template(e), i, &dd);
            CHECK_EQ(dd.col, 3);
        }
        CHECK_EQ(tked_undo(e), TK_OK);                                   /* 先撤销左对齐，恢复原始列 */
        CHECK_EQ(tked_align_sel(e, TKED_ALIGN_RIGHT), TK_OK);
        for (j = 0; j < 3; j++) {                                        /* 右缘对齐 = col+span 相等 */
            TkElemDesc dd;
            CHECK_EQ(tk_template_elem_find(tked_template(e), ids[j], &i), TK_OK);
            tk_template_elem_at(tked_template(e), i, &dd);
            CHECK_EQ(dd.col + dd.span, 17);                              /* max(3+4, 9+6, 15+2)=17 */
        }
        CHECK_EQ(tked_undo(e), TK_OK);                                   /* 撤销右对齐 */
    }
    /* 少于 2 个：提示 */
    {   TkUnit x, y;
        center_of((const TkEd *)e, "标题", &x, &y);
        (void)click(e, x, y);
    }
    CHECK_EQ(tked_align_sel(e, TKED_ALIGN_LEFT), TK_OK);
    CHECK(strstr(tked_status(e), "至少 2") != NULL);
    free_ed(e);
}

static void test_hover_status_request(void) {
    TkEd *e = NULL;
    TkUnit x, y;
    e = new_ed(NULL); CHECK(e != NULL);
    CHECK(tked_status(e) != NULL && tked_status(e)[0] != '\0');
    center_of((const TkEd *)e, "发货单位", &x, &y);
    (void)ev(e, TKED_EV_MOVE, x, y, 0, TKED_K_NONE);
    {   TkElemDesc d;
        CHECK(find_elem((const TkEd *)e, "发货单位", &d) != 0);
        CHECK_EQ(tked_hover_id(e), d.id);
    }
    (void)ev(e, TKED_EV_MOVE, TK_MM(185), TK_MM(88), 0, TKED_K_NONE);
    CHECK_EQ(tked_hover_id(e), 0);
    /* F2 -> 请求编辑文字；下一事件清零 */
    (void)click(e, x, y);
    (void)key(e, TKED_K_F2, 0);
    CHECK(tked_request(e) & TKED_REQ_EDIT_TEXT);
    (void)ev(e, TKED_EV_MOVE, x, y, 0, TKED_K_NONE);
    CHECK_EQ(tked_request(e), 0);
    /* 双击 = 请求编辑 */
    (void)ev(e, TKED_EV_DBLCLICK, x, y, 0, TKED_K_NONE);
    CHECK(tked_request(e) & TKED_REQ_EDIT_TEXT);
    /* F2 在非文字上：提示 */
    {   int32_t i, cnt = tk_template_elem_count(tked_template(e));
        for (i = 0; i < cnt; i++) {
            TkElemDesc d;
            tk_template_elem_at(tked_template(e), i, &d);
            if (d.type == TK_ELEM_LINE) {
                (void)click(e, (d.rect.left + d.rect.right) / 2, d.rect.top);
                break;
            }
        }
    }
    (void)key(e, TKED_K_F2, 0);
    CHECK_EQ(tked_request(e), 0);
    CHECK(strstr(tked_status(e), "F2") != NULL);
    free_ed(e);
}

static void test_dirty(void) {
    TkEd *e = NULL;
    e = new_ed(NULL); CHECK(e != NULL);
    CHECK(!tked_dirty(e));
    {   TkUnit x, y;
        center_of((const TkEd *)e, "标题", &x, &y);
        (void)click(e, x, y);
    }
    (void)key(e, TKED_K_RIGHT, 0);
    CHECK(tked_dirty(e));
    tked_mark_saved(e);
    CHECK(!tked_dirty(e));
    (void)key(e, TKED_K_RIGHT, 0);
    (void)key(e, TKED_K_Z, TKED_MOD_CTRL);
    CHECK(tked_dirty(e));                                                /* 撤销也算改动 */
    tked_mark_saved(e);
    {   /* 选择/悬停不算脏 */
        TkUnit x, y;
        center_of((const TkEd *)e, "发货单位", &x, &y);
        (void)click(e, x, y);
        (void)ev(e, TKED_EV_MOVE, x, y, 0, TKED_K_NONE);
        CHECK(!tked_dirty(e));
    }
    free_ed(e);
}

static void test_determinism(void) {
    TkTemplate *s1 = make_tpl(), *s2 = make_tpl();
    TkEd *a = NULL, *b = NULL;
    void *da = NULL, *db = NULL;
    size_t na = 0, nb = 0;
    CHECK(s1 != NULL && s2 != NULL);
    CHECK_EQ(tked_new(s1, NULL, &a), TK_OK);
    CHECK_EQ(tked_new(s2, NULL, &b), TK_OK);
    {   int i;
        for (i = 0; i < 4; i++) {
            (void)key(a, TKED_K_RIGHT, 0);
            (void)key(b, TKED_K_RIGHT, 0);
        }
        (void)key(a, TKED_K_C, TKED_MOD_CTRL); (void)key(a, TKED_K_V, TKED_MOD_CTRL);
        (void)key(b, TKED_K_C, TKED_MOD_CTRL); (void)key(b, TKED_K_V, TKED_MOD_CTRL);
    }
    save_bytes((const TkEd *)a, &da, &na);
    save_bytes((const TkEd *)b, &db, &nb);
    CHECK(na == nb && memcmp(da, db, na) == 0);
    tk_free(da); tk_free(db);
    tked_free(a); tked_free(b);
    tk_template_free(s1); tk_template_free(s2);
}

static void test_handles_api_errors(void) {
    TkEd *e = NULL;
    TkEdHandle h[4];
    int32_t n = 0;
    e = new_ed(NULL); CHECK(e != NULL);
    CHECK_EQ(tked_elem_handles(e, 99999, h, &n), TK_E_NOTFOUND);
    CHECK_EQ(tked_elem_handles(NULL, 1, h, &n), TK_E_INVALID_ARG);
    CHECK_EQ(tked_sel_id(NULL, 0), 0);
    CHECK_EQ(tked_hover_id(NULL), 0);
    CHECK_EQ(tked_rubberband(NULL, NULL), 0);
    free_ed(e);
}

/* 0.5.1 编程式选择：按 id 选中 / 加选 / 无效 id 清空并报 NOTFOUND；进行中的拖动先取消 */
static void test_programmatic_select(void) {
    TkEd *e = new_ed(NULL);
    int32_t title, sender, label;
    CHECK(e != NULL);
    title = find_elem(e, "标题", NULL);
    sender = find_elem(e, "sender", NULL);
    label = find_elem(e, "发货单位", NULL);
    CHECK(title && sender && label);
    /* 参数检查 */
    CHECK_EQ(tked_select(NULL, title, 0), TK_E_INVALID_ARG);
    /* 替换选择 */
    CHECK_EQ(tked_select(e, title, 0), TK_OK);
    CHECK_EQ(tked_sel_count(e), 1); CHECK_EQ(tked_sel_id(e, 0), title);
    CHECK(strstr(tked_status(e), "标题") != NULL);
    /* 加选：相当于 Ctrl+点击 */
    CHECK_EQ(tked_select(e, sender, 1), TK_OK);
    CHECK_EQ(tked_sel_count(e), 2);
    CHECK_EQ(tked_sel_id(e, 0), title); CHECK_EQ(tked_sel_id(e, 1), sender);
    CHECK(strstr(tked_status(e), "2") != NULL);
    /* 再加选同一个 = 移除 */
    CHECK_EQ(tked_select(e, sender, 1), TK_OK);
    CHECK_EQ(tked_sel_count(e), 1); CHECK_EQ(tked_sel_id(e, 0), title);
    /* extend=0 替换回单个 */
    CHECK_EQ(tked_select(e, sender, 0), TK_OK);
    CHECK_EQ(tked_sel_count(e), 1); CHECK_EQ(tked_sel_id(e, 0), sender);
    /* 无效 id：清空选择并报 NOTFOUND */
    CHECK_EQ(tked_select(e, 99999, 0), TK_E_NOTFOUND);
    CHECK_EQ(tked_sel_count(e), 0);
    CHECK_EQ(tked_select(e, 0, 0), TK_E_NOTFOUND);
    CHECK_EQ(tked_select(e, -1, 1), TK_E_NOTFOUND);
    /* 删除后 id 变密：旧 id 失效 -> NOTFOUND（宿主面板据此重新同步） */
    CHECK_EQ(tked_select(e, label, 0), TK_OK);
    (void)key(e, TKED_K_DELETE, 0);
    CHECK_EQ(tked_select(e, label, 0), TK_E_NOTFOUND);
    CHECK_EQ(tked_sel_count(e), 0);
    /* 进行中的拖动被编程式选择打断：不产生撤销步，且选择生效 */
    {   int32_t steps = 0;
        CHECK_EQ(tked_select(e, sender, 0), TK_OK);
        (void)ev(e, TKED_EV_LDOWN, TK_MM(10), TK_MM(10), 0, TKED_K_NONE);  /* 按下"发货单位"文字，进入拖动 */
        CHECK_EQ(tked_select(e, title, 0), TK_OK);                          /* 编程式选择打断拖动 */
        CHECK_EQ(tked_sel_count(e), 1); CHECK_EQ(tked_sel_id(e, 0), title);
        /* 预览模式下选择照常可用 */
        (void)key(e, TKED_K_F6, 0);
        CHECK_EQ(tked_select(e, sender, 0), TK_OK);
        CHECK_EQ(tked_sel_id(e, 0), sender);
        (void)key(e, TKED_K_F6, 0);
        /* 撤销栈只应有 DELETE 的一步（拖动被取消、选择不产生步骤） */
        while (tked_can_undo(e)) { (void)tked_undo(e); steps++; }
        CHECK_EQ(steps, 1);
    }
    free_ed(e);
}

/* 多选删除/剪切删的必须正是选中的那几个（选区存下标，删一个后下标会前移）。
** 回归：旧实现按 sel[] 顺序逐个删，删掉的是错的元素，被选中的反而留了下来。 */
static void test_multi_remove_exact(void) {
    TkTemplate *t = NULL; TkEd *e = NULL; TkElemDesc d; int32_t i, id, n;
    static const int pick[] = { 1, 3, 4, 6 };                 /* 非连续、含相邻 */
    char left[16]; int ln = 0;
    CHECK_EQ(tk_template_new(NULL, &t), TK_OK);
    for (i = 0; i < 8; i++) {
        static const char *tx[8] = { "T0", "T1", "T2", "T3", "T4", "T5", "T6", "T7" };
        memset(&d, 0, sizeof d); d.type = TK_ELEM_TEXT; d.text = tx[i]; d.row = i * 3; d.span = 4;
        CHECK_EQ(tk_template_elem_add(t, &d, &id), TK_OK);
    }
    CHECK_EQ(tked_new(t, NULL, &e), TK_OK);
    CHECK_EQ(tked_select(e, 1 + pick[0], 0), TK_OK);          /* id = 下标+1 */
    for (i = 1; i < 4; i++) CHECK_EQ(tked_select(e, 1 + pick[i], 1), TK_OK);
    CHECK_EQ(tked_sel_count(e), 4);
    CHECK_EQ(tked_remove_sel(e), TK_OK);
    n = tk_template_elem_count(tked_template_const(e));
    CHECK_EQ(n, 4);
    for (i = 0; i < n && ln < 15; i++) {
        CHECK_EQ(tk_template_elem_at(tked_template_const(e), i, &d), TK_OK);
        left[ln++] = d.text[1];
    }
    left[ln] = 0;
    CHECK(strcmp(left, "0257") == 0);                          /* 幸存者恰好是没选的 T0 T2 T5 T7 */
    CHECK_EQ(tked_sel_count(e), 0);
    CHECK_EQ(tked_undo(e), TK_OK);                             /* 一步撤销全部恢复 */
    CHECK_EQ(tk_template_elem_count(tked_template_const(e)), 8);
    tked_free(e); tk_template_free(t);
}

int main(void) {
    RUN(test_lifecycle);
    RUN(test_select);
    RUN(test_drag_move_text);
    RUN(test_drag_snap_walk);
    RUN(test_drag_rounding);
    RUN(test_span_handle);
    RUN(test_line_handle);
    RUN(test_table_handle);
    RUN(test_marquee);
    RUN(test_rubberband_visible_during_drag);
    RUN(test_create_tools);
    RUN(test_delete_and_undo);
    RUN(test_nudge);
    RUN(test_undo_redo_and_merge);
    RUN(test_clipboard);
    RUN(test_esc_cancel_drag);
    RUN(test_update_and_validation);
    RUN(test_begin_commit_rollback);
    RUN(test_preview_mode);
    RUN(test_align);
    RUN(test_hover_status_request);
    RUN(test_dirty);
    RUN(test_determinism);
    RUN(test_handles_api_errors);
    RUN(test_programmatic_select);
    RUN(test_multi_remove_exact);
    return TEST_REPORT();
}
