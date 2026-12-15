/* 网格反查 / 元素占位区域 / 命中测试。仅用公开 API。 */
#include "cticket.h"
#include "tk_test.h"
#include <string.h>

static void test_grid_inverse(void) {
    static const int cpis[] = { 10, 12, 17 }, lpis[] = { 6, 8 };
    static const int ox[] = { 0, 123, -77 };
    int a, b, o, c;
    for (a = 0; a < 3; a++) for (b = 0; b < 2; b++) for (o = 0; o < 3; o++) {
        TkGridSpec g; memset(&g, 0, sizeof g);
        g.cpi = (TkCpi)cpis[a]; g.lpi = (TkLpi)lpis[b]; g.originX = ox[o]; g.originY = ox[(o + 1) % 3];
        for (c = 0; c <= 300; c++) {
            TkUnit x = tk_grid_x(&g, c), x1 = tk_grid_x(&g, c + 1), y = tk_grid_y(&g, c), y1 = tk_grid_y(&g, c + 1);
            CHECK_EQ(tk_grid_col_at(&g, x), c);            CHECK_EQ(tk_grid_col_at(&g, x1 - 1), c);
            CHECK_EQ(tk_grid_col_at(&g, x + (x1 - x) / 2), c);
            CHECK_EQ(tk_grid_row_at(&g, y), c);            CHECK_EQ(tk_grid_row_at(&g, y1 - 1), c);
            if (c > 0) { CHECK_EQ(tk_grid_col_at(&g, x - 1), c - 1); CHECK_EQ(tk_grid_row_at(&g, y - 1), c - 1); }
        }
        CHECK(tk_grid_col_at(&g, g.originX - 1) < 0); CHECK(tk_grid_row_at(&g, g.originY - 1) < 0);   /* 原点左/上方为负 */
    }
}

/* 地图：paper 24130x13970，10cpi/6lpi。ids: 1 IMAGE 2 TABLE 3 LINE 4 FIELD 5 TEXT */
static TkTemplate *make(void) {
    TkTemplateMeta m; TkTemplate *t; TkElemDesc d; int32_t id;
    memset(&m, 0, sizeof m); m.name = "h"; m.paperW = 24130; m.paperH = 13970; m.copies = 1; m.grid.cpi = TK_CPI_10; m.grid.lpi = TK_LPI_6;
    tk_template_new(&m, &t);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_IMAGE; d.rect.left = 500; d.rect.top = 500; d.rect.right = 5000; d.rect.bottom = 3000; tk_template_elem_add(t, &d, &id);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_TABLE; d.rect.left = 1000; d.rect.top = 1000; d.rect.right = 9000; d.rect.bottom = 99999;
    d.rows = 3; d.cols = 2; d.rowHeight = 500; d.gridPen = 14; tk_template_elem_add(t, &d, &id);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_LINE; d.rect.left = 200; d.rect.right = 8000; d.rect.top = d.rect.bottom = 1200; d.penWidth = 14; tk_template_elem_add(t, &d, &id);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_FIELD; d.text = "x"; d.row = 3; d.col = 5; d.span = 10; tk_template_elem_add(t, &d, &id);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_TEXT; d.text = "T"; d.row = 0; d.col = 0; d.span = 4; tk_template_elem_add(t, &d, &id);
    return t;
}
static int32_t hit_id(const TkTemplate *t, TkUnit x, TkUnit y, TkUnit tol, TkHit *h) { TkHit tmp; if (!h) h = &tmp; CHECK_EQ(tk_hit_test(t, x, y, tol, h), TK_OK); return h->elemId; }

static void test_bounds(void) {
    TkTemplate *t = make(); TkRect r;
    CHECK_EQ(tk_elem_bounds(t, 5, &r), TK_OK); CHECK(r.left == 0 && r.top == 0 && r.right == 1016 && r.bottom == 423);      /* 4 格 x 254 */
    CHECK_EQ(tk_elem_bounds(t, 4, &r), TK_OK); CHECK(r.left == 1270 && r.top == 1270 && r.right == 3810 && r.bottom == 1693);   /* (5,3) 起 10 格 */
    CHECK_EQ(tk_elem_bounds(t, 3, &r), TK_OK); CHECK(r.left == 200 && r.right == 8000 && r.top == 1200 && r.bottom == 1200);
    CHECK_EQ(tk_elem_bounds(t, 1, &r), TK_OK); CHECK(r.left == 500 && r.bottom == 3000);
    CHECK_EQ(tk_elem_bounds(t, 2, &r), TK_OK); CHECK(r.left == 1000 && r.right == 9000 && r.top == 1000 && r.bottom == 2500);   /* rowHeight*3，忽略 rect.bottom */
    CHECK_EQ(tk_elem_bounds(t, 99, &r), TK_E_NOTFOUND); CHECK(r.right == 0);
    CHECK_EQ(tk_elem_bounds(NULL, 1, &r), TK_E_INVALID_ARG); CHECK_EQ(tk_elem_bounds(t, 1, NULL), TK_E_INVALID_ARG);
    /* 固定列宽超出 rect：占位区域按实际列边界延伸 */
    tk_template_table_set_colwidth(t, 2, 0, 6000); tk_template_table_set_colwidth(t, 2, 1, 6000);
    CHECK_EQ(tk_elem_bounds(t, 2, &r), TK_OK); CHECK_EQ(r.right, 13000);
    tk_template_free(t);
}

static void test_hit(void) {
    TkTemplate *t = make(); TkHit h;
    /* 表格内部：单元格坐标。xs=1000,5000,9000  ys=1000,1500,2000,2500 */
    CHECK_EQ(hit_id(t, 1100, 1100, 0, &h), 2); CHECK(h.cellRow == 0 && h.cellCol == 0);
    CHECK_EQ(hit_id(t, 6000, 2200, 0, &h), 2); CHECK(h.cellRow == 2 && h.cellCol == 1);
    CHECK_EQ(hit_id(t, 4000, 1500, 0, &h), 2); CHECK_EQ(h.cellRow, 1);                  /* 行边界：下界含（x=4000 在空字段范围之外） */
    CHECK_EQ(hit_id(t, 4000, 1499, 0, &h), 2); CHECK_EQ(h.cellRow, 0);
    CHECK_EQ(hit_id(t, 5000, 1100, 0, &h), 2); CHECK_EQ(h.cellCol, 1);
    CHECK_EQ(hit_id(t, 9000, 1100, 0, &h), 0);                                           /* 右/下边界不含 */
    CHECK_EQ(hit_id(t, 6000, 2500, 0, &h), 0);                                           /* 下边界不含（x=6000 已出图片范围） */
    CHECK_EQ(hit_id(t, 6000, 2499, 0, &h), 2); CHECK_EQ(h.cellRow, 2);
    /* 线在表格之上；容差只放宽线 */
    CHECK_EQ(hit_id(t, 3000, 1200, 0, &h), 3); CHECK(h.cellRow == -1 && h.cellCol == -1);
    CHECK_EQ(hit_id(t, 3000, 1203, 0, NULL), 2);
    CHECK_EQ(hit_id(t, 3000, 1203, 5, NULL), 3);
    CHECK_EQ(hit_id(t, 3000, 1210, 5, NULL), 2);
    CHECK_EQ(hit_id(t, 8005, 1200, 5, NULL), 3);                                         /* 端点外恰好在容差内：线 */
    CHECK_EQ(hit_id(t, 8006, 1200, 5, NULL), 2);                                         /* 超出容差：落到表格 */
    /* 空字段（没有任何值）也能点中，且优先于表格和线 */
    CHECK_EQ(hit_id(t, 1500, 1400, 0, NULL), 4);
    CHECK_EQ(hit_id(t, 1300, 1280, 0, NULL), 4);
    CHECK_EQ(hit_id(t, 3810, 1500, 0, NULL), 2);                                         /* 字段右边界不含，落到表格上 */
    /* 图片在最底层 */
    CHECK_EQ(hit_id(t, 600, 600, 0, &h), 1); CHECK_EQ(h.cellRow, -1);
    CHECK_EQ(hit_id(t, 600, 1100, 0, NULL), 1);                                          /* x<1000 不在表内 */
    CHECK_EQ(hit_id(t, 2000, 600, 0, NULL), 1);
    /* 文本在最上 */
    CHECK_EQ(hit_id(t, 100, 100, 0, NULL), 5);
    CHECK_EQ(hit_id(t, 1015, 100, 0, NULL), 5);                                          /* 文本右边界(1016)不含 */
    CHECK_EQ(hit_id(t, 1016, 100, 0, NULL), 0);                                          /* 此处没有图片/表格：空白 */
    /* 空白处与页面范围、网格行列 */
    CHECK_EQ(hit_id(t, 20000, 12000, 0, &h), 0); CHECK(h.onPage == 1 && h.row == 28 && h.col == 78);
    hit_id(t, 30000, 100, 0, &h); CHECK_EQ(h.onPage, 0);
    hit_id(t, -50, -50, 0, &h);   CHECK(h.onPage == 0 && h.row == -1 && h.col == -1);
    hit_id(t, 24129, 13969, 0, &h); CHECK_EQ(h.onPage, 1);
    hit_id(t, 24130, 0, 0, &h);     CHECK_EQ(h.onPage, 0);
    /* 参数检查 */
    CHECK_EQ(tk_hit_test(NULL, 0, 0, 0, &h), TK_E_INVALID_ARG);
    CHECK_EQ(tk_hit_test(t, 0, 0, -1, &h), TK_E_INVALID_ARG);
    CHECK_EQ(tk_hit_test(t, 0, 0, 0, NULL), TK_E_INVALID_ARG);
    /* 删除元素后不再命中；后加入的同层元素优先 */
    tk_template_elem_remove(t, 5); CHECK_EQ(hit_id(t, 100, 100, 0, NULL), 0);
    { TkElemDesc d; int32_t a, b; memset(&d, 0, sizeof d); d.type = TK_ELEM_TEXT; d.text = "A"; d.row = 10; d.col = 10; d.span = 5; tk_template_elem_add(t, &d, &a);
      d.text = "B"; tk_template_elem_add(t, &d, &b); CHECK_EQ(hit_id(t, 2600, 4300, 0, NULL), b); }
    tk_template_free(t);
}

/* 0.5.1 细线优先：表格格线与下一行文字框的上边缘重合（FRF 导入模板的标准形态）时，
 * tol/2 窄带内的点击应命中线而不是文字；窄带外仍是文字；tol=0 不启用（纯几何语义）。 */
static void test_line_priority(void) {
    TkTemplateMeta m; TkTemplate *t; TkElemDesc d; int32_t lineId, lineId2, textId;
    memset(&m, 0, sizeof m); m.name = "lp"; m.paperW = 24130; m.paperH = 13970; m.copies = 1;
    m.grid.cpi = TK_CPI_10; m.grid.lpi = TK_LPI_6;
    tk_template_new(&m, &t);
    /* 文字框 top = tk_grid_y(5)；横线压在它的上边缘，覆盖同一区域 */
    memset(&d, 0, sizeof d); d.type = TK_ELEM_TEXT; d.text = "表头"; d.row = 5; d.col = 2; d.span = 10; tk_template_elem_add(t, &d, &textId);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_LINE; d.penWidth = 14;
    d.rect.top = d.rect.bottom = tk_grid_y(&m.grid, 5); d.rect.left = tk_grid_x(&m.grid, 2); d.rect.right = tk_grid_x(&m.grid, 12);
    tk_template_elem_add(t, &d, &lineId);
    TkUnit ytop = tk_grid_y(&m.grid, 5);
    /* 点在线上：线赢（文字框 top 边界含该点，按层序本该文字赢） */
    CHECK_EQ(hit_id(t, 3000, ytop, 80, NULL), lineId);
    CHECK_EQ(hit_id(t, 3000, ytop + 40, 80, NULL), lineId);          /* band 边界：恰在 tol/2 内 */
    CHECK_EQ(hit_id(t, 3000, ytop - 40, 80, NULL), lineId);
    CHECK_EQ(hit_id(t, 3000, ytop + 41, 80, NULL), textId);          /* 出窄带：文字 */
    CHECK_EQ(hit_id(t, 3000, ytop - 41, 80, NULL), lineId);        /* 文字上缘之外：线层自身容差命中 */
    /* tol=0：不启用细线优先，纯几何包含 -> 文字框含上边缘，文字赢 */
    CHECK_EQ(hit_id(t, 3000, ytop, 0, NULL), textId);
    /* tol 很小：窄带也小，靠近但不在纯几何上 -> 谁都不赢（线层 dist=1>0，文字不含） */
    CHECK_EQ(hit_id(t, 3000, ytop + 1, 0, NULL), textId);            /* 仍在文字框内 */
    CHECK_EQ(hit_id(t, 3000, ytop - 1, 0, NULL), 0);
    CHECK_EQ(hit_id(t, 3000, ytop - 1, 4, NULL), lineId);            /* band=2：dist=1 在窄带内 */
    /* 两条等距重叠的线：后加入者优先（与线层语义一致） */
    memset(&d, 0, sizeof d); d.type = TK_ELEM_LINE; d.penWidth = 14;
    d.rect.top = d.rect.bottom = ytop; d.rect.left = tk_grid_x(&m.grid, 2); d.rect.right = tk_grid_x(&m.grid, 12);
    tk_template_elem_add(t, &d, &lineId2);
    CHECK(lineId2 != lineId);
    CHECK_EQ(hit_id(t, 3000, ytop, 80, NULL), lineId2);
    /* 竖线同样适用 */
    memset(&d, 0, sizeof d); d.type = TK_ELEM_TEXT; d.text = "列"; d.row = 8; d.col = 5; d.span = 4; tk_template_elem_add(t, &d, &textId);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_LINE; d.penWidth = 14; d.vertical = 1;
    d.rect.left = d.rect.right = tk_grid_x(&m.grid, 5); d.rect.top = tk_grid_y(&m.grid, 8); d.rect.bottom = tk_grid_y(&m.grid, 12);
    tk_template_elem_add(t, &d, &lineId);
    CHECK_EQ(hit_id(t, tk_grid_x(&m.grid, 5), tk_grid_y(&m.grid, 8) + 100, 80, NULL), lineId);
    CHECK_EQ(hit_id(t, tk_grid_x(&m.grid, 5) + 41, tk_grid_y(&m.grid, 8) + 100, 80, NULL), textId);
    tk_template_free(t);
}

int main(void) { RUN(test_grid_inverse); RUN(test_bounds); RUN(test_hit); RUN(test_line_priority); return TEST_REPORT(); }
