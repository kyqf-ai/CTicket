/* P0 核心单元测试：text / fields / template。链接 cticket 静态库（或 dist/cticket.c）。 */
#include <stdlib.h>
#include "cticket.h"
#include "../src/tk_internal.h"
#include "tk_test.h"

/* ============================ text ============================ */
static void test_text_decode(void) {
    int32_t adv; const char *s;
    s = "\xE2\x82\xAC";           CHECK_EQ(tkI_utf8_decode(s, s + 3, &adv), 0x20ACu); CHECK_EQ(adv, 3);
    s = "A";                      CHECK_EQ(tkI_utf8_decode(s, s + 1, &adv), 0x41u);   CHECK_EQ(adv, 1);
    s = "\xC0\x80";               CHECK_EQ(tkI_utf8_decode(s, s + 2, &adv), 0xFFFDu); CHECK_EQ(adv, 1);   /* 过长 */
    s = "\xE2\x82";               CHECK_EQ(tkI_utf8_decode(s, s + 2, &adv), 0xFFFDu); CHECK_EQ(adv, 1);   /* 截断 */
    s = "\xED\xA0\x80";           CHECK_EQ(tkI_utf8_decode(s, s + 3, &adv), 0xFFFDu); CHECK_EQ(adv, 1);   /* 代理 */
    s = "\xFF";                   CHECK_EQ(tkI_utf8_decode(s, s + 1, &adv), 0xFFFDu); CHECK_EQ(adv, 1);
    s = "\xF0\x9F\x98\x80";       CHECK_EQ(tkI_utf8_decode(s, s + 4, &adv), 0x1F600u); CHECK_EQ(adv, 4);
}
static void test_text_cells(void) {
    CHECK_EQ(tkI_cp_cells('A'), 1);
    CHECK_EQ(tkI_cp_cells(0x4E2D), 2);
    CHECK_EQ(tkI_cp_cells(0xFF21), 2);     /* 全角 A */
    CHECK_EQ(tkI_cp_cells(0xFF61), 1);     /* 半角标点 */
    CHECK_EQ(tkI_cp_cells(0xFFE0), 2);
    CHECK_EQ(tkI_cp_cells(0x20000), 2);
    CHECK_EQ(tkI_cp_cells('\t'), 0);
    CHECK_EQ(tkI_cp_cells(0x7F), 0);
    CHECK_EQ(tkI_text_cells("abc", 3), 3);
    CHECK_EQ(tkI_text_cells("\xE4\xB8\xAD\xE6\x96\x87", 6), 4);        /* 中文 */
    CHECK_EQ(tkI_text_cells("a\xE4\xB8\xAD", 4), 3);
    CHECK_EQ(tkI_text_cells("a\tb", 3), 2);
    CHECK_EQ(tkI_text_cells("\xFF", 1), 1);
    CHECK_EQ(tkI_text_cells(NULL, 0), 0);
}
static void test_text_fit(void) {
    TkFit f;
    const char *cn = "\xE4\xB8\xAD\xE6\x96\x87";   /* 中文 */
    CHECK_EQ(tkI_text_fit("ABCDE", 3, TK_ALIGN_LEFT, TK_OVERFLOW_CLIP, &f), TK_OK);
    CHECK_STR(f.utf8, "ABC"); CHECK_EQ(f.usedCells, 3); CHECK_EQ(f.padCells, 0); CHECK_EQ(f.needCells, 5); CHECK(f.truncated);
    tkI_fit_free(&f);
    CHECK_EQ(tkI_text_fit(cn, 3, TK_ALIGN_LEFT, TK_OVERFLOW_CLIP, &f), TK_OK);      /* 全角不拆 */
    CHECK_STR(f.utf8, "\xE4\xB8\xAD"); CHECK_EQ(f.usedCells, 2); CHECK(f.truncated);
    tkI_fit_free(&f);
    CHECK_EQ(tkI_text_fit("AB", 6, TK_ALIGN_CENTER, TK_OVERFLOW_CLIP, &f), TK_OK);
    CHECK_EQ(f.padCells, 2); CHECK_EQ(f.usedCells, 2); CHECK(!f.truncated); tkI_fit_free(&f);
    CHECK_EQ(tkI_text_fit("AB", 6, TK_ALIGN_RIGHT, TK_OVERFLOW_CLIP, &f), TK_OK);
    CHECK_EQ(f.padCells, 4); tkI_fit_free(&f);
    CHECK_EQ(tkI_text_fit("A", 4, TK_ALIGN_CENTER, TK_OVERFLOW_CLIP, &f), TK_OK);
    CHECK_EQ(f.padCells, 1); tkI_fit_free(&f);                                       /* 3/2 向下取整 */
    CHECK_EQ(tkI_text_fit("ABCDE", 3, TK_ALIGN_RIGHT, TK_OVERFLOW_SHRINK, &f), TK_OK);
    CHECK_STR(f.utf8, "ABCDE"); CHECK_EQ(f.usedCells, 3); CHECK_EQ(f.needCells, 5); CHECK_EQ(f.padCells, 0); CHECK(!f.truncated);
    tkI_fit_free(&f);
    CHECK_EQ(tkI_text_fit("ABC", 0, TK_ALIGN_LEFT, TK_OVERFLOW_CLIP, &f), TK_OK);
    CHECK_STR(f.utf8, ""); CHECK_EQ(f.usedCells, 0); CHECK(f.truncated); tkI_fit_free(&f);
    CHECK_EQ(tkI_text_fit(NULL, 5, TK_ALIGN_LEFT, TK_OVERFLOW_CLIP, &f), TK_OK);
    CHECK_STR(f.utf8, ""); tkI_fit_free(&f);
    CHECK_EQ(tkI_text_fit("a\tb", 5, TK_ALIGN_LEFT, TK_OVERFLOW_CLIP, &f), TK_OK);   /* 控制字符被丢弃 */
    CHECK_STR(f.utf8, "ab"); tkI_fit_free(&f);
    CHECK_EQ(tkI_text_fit("a\xFF" "b", 5, TK_ALIGN_LEFT, TK_OVERFLOW_CLIP, &f), TK_OK); /* 非法字节 -> U+FFFD */
    CHECK_STR(f.utf8, "a\xEF\xBF\xBD" "b"); CHECK_EQ(f.usedCells, 3); tkI_fit_free(&f);
    /* CLIP 后面的半角不得越过放不下的全角补进来 */
    CHECK_EQ(tkI_text_fit("a\xE4\xB8\xAD" "b", 2, TK_ALIGN_LEFT, TK_OVERFLOW_CLIP, &f), TK_OK);
    CHECK_STR(f.utf8, "a"); tkI_fit_free(&f);
    CHECK_EQ(tkI_text_fit("x", -1, TK_ALIGN_LEFT, TK_OVERFLOW_CLIP, &f), TK_E_INVALID_ARG);
    CHECK_EQ(tkI_text_fit("x", 1, (TkAlign)9, TK_OVERFLOW_CLIP, &f), TK_E_INVALID_ARG);
    CHECK_EQ(tkI_text_fit("x", 1, TK_ALIGN_LEFT, TK_OVERFLOW_CLIP, NULL), TK_E_INVALID_ARG);
}

/* ============================ fields ============================ */
static void test_fields_basic(void) {
    TkFieldSet *fs = NULL;
    CHECK_EQ(tk_fields_new(&fs), TK_OK);
    CHECK_EQ(tk_fields_set(fs, "customer", "张三"), TK_OK);
    CHECK_STR(tk_fields_get(fs, "customer"), "张三");
    CHECK_EQ(tk_fields_set(fs, "customer", "李四"), TK_OK);               /* 覆盖 */
    CHECK_STR(tk_fields_get(fs, "customer"), "李四");
    CHECK_EQ(tk_fields_set(fs, "  total  ", NULL), TK_OK);                /* NULL -> "" 且首尾空白被去除 */
    CHECK_STR(tk_fields_get(fs, "total"), "");
    CHECK(tk_fields_get(fs, "nope") == NULL);
    CHECK_EQ(tk_fields_set(fs, "copy.name", "客户联"), TK_OK);
    CHECK_STR(tk_fields_get(fs, "copy.name"), "客户联");
    CHECK_EQ(tk_fields_set(fs, "items[007].x", "v"), TK_OK);              /* 规范化去前导零 */
    CHECK_STR(tk_fields_get(fs, "items[7].x"), "v");
    CHECK_STR(tk_fields_get(fs, "items[0007].x"), "v");
    CHECK_EQ(tk_fields_set(fs, "", "x"), TK_E_INVALID_ARG);
    CHECK_EQ(tk_fields_set(fs, "1abc", "x"), TK_E_INVALID_ARG);
    CHECK_EQ(tk_fields_set(fs, "a..b", "x"), TK_E_INVALID_ARG);
    CHECK_EQ(tk_fields_set(fs, "a[", "x"), TK_E_INVALID_ARG);
    CHECK_EQ(tk_fields_set(fs, "a[]", "x"), TK_E_INVALID_ARG);            /* 模板路径不能进字段表 */
    CHECK_EQ(tk_fields_set(fs, "a b", "x"), TK_E_INVALID_ARG);
    CHECK_EQ(tk_fields_set(NULL, "a", "x"), TK_E_INVALID_ARG);
    tk_fields_free(fs);
    tk_fields_free(NULL);
}
static void test_fields_indexed(void) {
    TkFieldSet *fs; int32_t i; char buf[64];
    tk_fields_new(&fs);
    CHECK_EQ(tk_fields_count_indexed(fs, "items"), 0);
    for (i = 0; i < 3; i++) CHECK_EQ(tk_fields_set_indexed(fs, "items", i, "name", "n"), TK_OK);
    CHECK_EQ(tk_fields_count_indexed(fs, "items"), 3);
    CHECK_EQ(tk_fields_set_indexed(fs, "items", 5, "qty", "9"), TK_OK);
    CHECK_EQ(tk_fields_count_indexed(fs, "items"), 6);                    /* 稀疏取最大+1 */
    CHECK_STR(tk_fields_get(fs, "items[5].qty"), "9");
    CHECK_EQ(tk_fields_count_indexed(fs, "item"), 0);                     /* 前缀不匹配 */
    CHECK_EQ(tk_fields_set_indexed(fs, "tags", 0, NULL, "red"), TK_OK);   /* 无子字段 */
    CHECK_STR(tk_fields_get(fs, "tags[0]"), "red");
    CHECK_EQ(tk_fields_set_indexed(fs, "items", -1, "x", "y"), TK_E_INVALID_ARG);
    for (i = 0; i < 1000; i++) { sprintf(buf, "f%d", (int)i); CHECK_EQ(tk_fields_set(fs, buf, buf), TK_OK); }
    CHECK_STR(tk_fields_get(fs, "f999"), "f999");
    tk_fields_free(fs);
}
static void test_fields_path(void) {
    char out[32], g[16];
    CHECK_EQ(tkI_path_bind("items[].name", 3, out, sizeof out), TK_OK);  CHECK_STR(out, "items[3].name");
    CHECK_EQ(tkI_path_bind("plain", 3, out, sizeof out), TK_OK);          CHECK_STR(out, "plain");
    CHECK_EQ(tkI_path_bind("items[].name", 12, out, sizeof out), TK_OK);  CHECK_STR(out, "items[12].name");
    CHECK_EQ(tkI_path_bind("items[].name", 3, out, 8), TK_E_LIMIT);
    CHECK_EQ(tkI_path_bind("items[].name", -1, out, sizeof out), TK_E_INVALID_ARG);
    CHECK_EQ(tkI_path_group("items[].name", g, sizeof g), 5u);            CHECK_STR(g, "items");
    CHECK_EQ(tkI_path_group("items[0].name", g, sizeof g), 0u);
    CHECK_EQ(tkI_path_group("[].x", g, sizeof g), 0u);
    CHECK_EQ(tkI_path_group("items[].name", g, 3), 0u);                   /* 缓冲不足 */
}

/* ============================ template ============================ */
static TkElemDesc mk_text(int row, int col, int span, const char *t) {
    TkElemDesc d; memset(&d, 0, sizeof d);
    d.type = TK_ELEM_TEXT; d.text = t; d.row = row; d.col = col; d.span = span; d.fontWeight = 400;
    return d;
}
static void test_grid(void) {
    TkGridSpec g; memset(&g, 0, sizeof g);
    g.originX = 500; g.originY = 300; g.cpi = TK_CPI_10; g.lpi = TK_LPI_6;
    CHECK_EQ(tk_grid_cell_w(&g), 254);  CHECK_EQ(tk_grid_cell_h(&g), 423);
    CHECK_EQ(tk_grid_x(&g, 0), 500);    CHECK_EQ(tk_grid_x(&g, 80), 500 + 20320);
    CHECK_EQ(tk_grid_y(&g, 6), 300 + 2540);                               /* 6 行 = 1 英寸，无累积误差 */
    CHECK_EQ(tk_grid_y(&g, 60), 300 + 25400);
    g.cpi = TK_CPI_12; CHECK_EQ(tk_grid_cell_w(&g), 212); CHECK_EQ(tk_grid_x(&g, 12), 500 + 2540);
    g.cpi = TK_CPI_17; CHECK_EQ(tk_grid_cell_w(&g), 149); CHECK_EQ(tk_grid_x(&g, 17), 500 + 2540);
    g.lpi = TK_LPI_8;  CHECK_EQ(tk_grid_cell_h(&g), 318); CHECK_EQ(tk_grid_y(&g, 8), 300 + 2540);
}
static void test_meta(void) {
    TkTemplate *t = NULL; TkTemplateMeta m, g;
    CHECK_EQ(tk_template_new(NULL, &t), TK_OK);
    CHECK_EQ(tk_template_get_meta(t, &g), TK_OK);
    CHECK_STR(g.name, ""); CHECK_EQ(g.copies, 1); CHECK_EQ(g.paperW, 24130); CHECK(g.defaultFont == NULL);
    memset(&m, 0, sizeof m);
    m.name = "发货单"; m.paperW = 24130; m.paperH = 13970; m.copies = 3;
    m.grid.cpi = TK_CPI_12; m.grid.lpi = TK_LPI_8; m.defaultFont = "宋体"; m.defaultFontHeight = 370;
    CHECK_EQ(tk_template_set_meta(t, &m), TK_OK);
    tk_template_get_meta(t, &g);
    CHECK_STR(g.name, "发货单"); CHECK_EQ(g.copies, 3); CHECK_EQ(g.grid.cpi, TK_CPI_12); CHECK_STR(g.defaultFont, "宋体");
    CHECK_EQ(tk_template_set_copy_name(t, 2, "存根联"), TK_OK);
    CHECK_STR(tk_template_copy_name(t, 2), "存根联");
    CHECK(tk_template_copy_name(t, 0) == NULL);
    CHECK_EQ(tk_template_set_copy_name(t, 3, "x"), TK_E_RANGE);
    m.copies = 1;                                                          /* 缩小：被截掉的联名丢弃 */
    CHECK_EQ(tk_template_set_meta(t, &m), TK_OK);
    CHECK(tk_template_copy_name(t, 2) == NULL);
    m.copies = 3;                                                          /* 再扩：新增联名为空 */
    CHECK_EQ(tk_template_set_meta(t, &m), TK_OK);
    CHECK(tk_template_copy_name(t, 2) == NULL);
    m.copies = 0;   CHECK_EQ(tk_template_set_meta(t, &m), TK_E_INVALID_ARG);
    m.copies = 99;  CHECK_EQ(tk_template_set_meta(t, &m), TK_E_LIMIT);
    m.copies = 1; m.grid.cpi = (TkCpi)11; CHECK_EQ(tk_template_set_meta(t, &m), TK_E_INVALID_ARG);
    tk_template_get_meta(t, &g); CHECK_EQ(g.copies, 3);                    /* 失败后保持原状 */
    { TkTemplate *bad = (TkTemplate *)1;
      CHECK_EQ(tk_template_new(&m, &bad), TK_E_INVALID_ARG); CHECK(bad == NULL); }
    tk_template_free(t);
    tk_template_free(NULL);
}
static void test_elems(void) {
    TkTemplate *t; TkElemDesc d, g; int32_t id1, id2, id3, id4, idx; char buf[16] = "客户";
    tk_template_new(NULL, &t);
    d = mk_text(2, 3, 10, buf);
    CHECK_EQ(tk_template_elem_add(t, &d, &id1), TK_OK); CHECK_EQ(id1, 1);
    strcpy(buf, "XXXX");                                                   /* 调用方改动不影响模板 */
    CHECK_EQ(tk_template_elem_at(t, 0, &g), TK_OK); CHECK_STR(g.text, "客户"); CHECK_EQ(g.row, 2); CHECK_EQ(g.id, 1);

    memset(&d, 0, sizeof d); d.type = TK_ELEM_FIELD; d.text = "customer"; d.row = 1; d.col = 0; d.span = 20;
    d.align = TK_ALIGN_RIGHT; d.fontFace = "Courier New"; d.fontHeight = 370;
    CHECK_EQ(tk_template_elem_add(t, &d, &id2), TK_OK); CHECK_EQ(id2, 2);
    tk_template_elem_at(t, 1, &g); CHECK_STR(g.fontFace, "Courier New"); CHECK_EQ(g.align, TK_ALIGN_RIGHT);

    memset(&d, 0, sizeof d); d.type = TK_ELEM_LINE; d.rect.left = 100; d.rect.right = 5000; d.rect.top = d.rect.bottom = 800; d.penWidth = 14;
    CHECK_EQ(tk_template_elem_add(t, &d, &id3), TK_OK);
    d.rect.bottom = 900;                                                    /* 斜线 */
    CHECK_EQ(tk_template_elem_add(t, &d, NULL), TK_E_INVALID_ARG);
    d.rect.bottom = 800; d.vertical = 1;                                    /* 标记与矩形不一致 */
    CHECK_EQ(tk_template_elem_add(t, &d, NULL), TK_E_INVALID_ARG);
    CHECK_EQ(tk_template_elem_count(t), 3);                                 /* 失败不改变模板 */

    d = mk_text(0, 0, 0, "x");  CHECK_EQ(tk_template_elem_add(t, &d, NULL), TK_E_INVALID_ARG);   /* span=0 */
    d = mk_text(-1, 0, 1, "x"); CHECK_EQ(tk_template_elem_add(t, &d, NULL), TK_E_INVALID_ARG);
    d.type = (TkElemType)0;     CHECK_EQ(tk_template_elem_add(t, &d, NULL), TK_E_INVALID_ARG);
    CHECK_EQ(tk_template_elem_add(NULL, &d, NULL), TK_E_INVALID_ARG);

    /* update：不可变更类型；文本替换 */
    d = mk_text(5, 5, 8, "NEW");
    CHECK_EQ(tk_template_elem_update(t, id1, &d), TK_OK);
    tk_template_elem_at(t, 0, &g); CHECK_STR(g.text, "NEW"); CHECK_EQ(g.row, 5);
    d.type = TK_ELEM_FIELD; CHECK_EQ(tk_template_elem_update(t, id1, &d), TK_E_INVALID_ARG);
    CHECK_EQ(tk_template_elem_update(t, 999, &d), TK_E_NOTFOUND);

    /* move / find / remove / id 不复用 */
    CHECK_EQ(tk_template_elem_move(t, id1, 2), TK_OK);
    tk_template_elem_find(t, id1, &idx); CHECK_EQ(idx, 2);
    tk_template_elem_at(t, 0, &g); CHECK_EQ(g.id, id2);
    CHECK_EQ(tk_template_elem_move(t, id1, 0), TK_OK);
    tk_template_elem_find(t, id1, &idx); CHECK_EQ(idx, 0);
    CHECK_EQ(tk_template_elem_move(t, id1, 3), TK_E_RANGE);
    CHECK_EQ(tk_template_elem_remove(t, id2), TK_OK);
    CHECK_EQ(tk_template_elem_count(t), 2);
    CHECK_EQ(tk_template_elem_find(t, id2, &idx), TK_E_NOTFOUND); CHECK_EQ(idx, -1);
    d = mk_text(0, 0, 1, "n"); CHECK_EQ(tk_template_elem_add(t, &d, &id4), TK_OK); CHECK_EQ(id4, 4);
    CHECK_EQ(tk_template_elem_at(t, 9, &g), TK_E_RANGE);
    tk_template_free(t);
}
/* 0.2.0：TEXT/FIELD 的 scale / vertical / maxRows / flags */
static void test_elem_v2(void) {
    TkTemplate *t; TkElemDesc d, g; int32_t id, id2;
    tk_template_new(NULL, &t);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_TEXT; d.text = "{a}"; d.span = 4;
    d.scale = 4; d.flags = TK_ELEM_F_TEXT_TEMPLATE;
    CHECK_EQ(tk_template_elem_add(t, &d, &id), TK_OK);
    tk_template_elem_at(t, 0, &g); CHECK(g.scale == 4 && g.flags == TK_ELEM_F_TEXT_TEMPLATE && g.vertical == 0 && g.maxRows == 0);
    /* 越界与非法组合 */
    d.scale = 5;  CHECK_EQ(tk_template_elem_add(t, &d, NULL), TK_E_INVALID_ARG);
    d.scale = -1; CHECK_EQ(tk_template_elem_add(t, &d, NULL), TK_E_INVALID_ARG);
    d.scale = 1;  d.maxRows = 1001; CHECK_EQ(tk_template_elem_add(t, &d, NULL), TK_E_INVALID_ARG);
    d.maxRows = -1; CHECK_EQ(tk_template_elem_add(t, &d, NULL), TK_E_INVALID_ARG);
    d.maxRows = 0; d.flags = 0x2u; CHECK_EQ(tk_template_elem_add(t, &d, NULL), TK_E_INVALID_ARG);        /* 未定义的标志位 */
    d.type = TK_ELEM_FIELD; d.flags = TK_ELEM_F_TEXT_TEMPLATE; CHECK_EQ(tk_template_elem_add(t, &d, NULL), TK_E_INVALID_ARG);   /* FIELD 不能展开占位 */
    CHECK_EQ(tk_template_elem_count(t), 1);                                   /* 失败不留残余 */
    /* scale=1 与 0 等价：存取统一为 0 */
    memset(&d, 0, sizeof d); d.type = TK_ELEM_FIELD; d.text = "x"; d.span = 3; d.scale = 1;
    CHECK_EQ(tk_template_elem_add(t, &d, &id2), TK_OK);
    tk_template_elem_at(t, 1, &g); CHECK_EQ(g.scale, 0);
    /* maxRows 只在竖排时保留；update 能改全部新字段 */
    d.maxRows = 9; CHECK_EQ(tk_template_elem_update(t, id2, &d), TK_OK);
    tk_template_elem_at(t, 1, &g); CHECK(g.maxRows == 0 && g.vertical == 0);
    d.vertical = 5; d.scale = 2; CHECK_EQ(tk_template_elem_update(t, id2, &d), TK_OK);
    tk_template_elem_at(t, 1, &g); CHECK(g.vertical == 1 && g.maxRows == 9 && g.scale == 2);
    d.scale = 9; CHECK_EQ(tk_template_elem_update(t, id2, &d), TK_E_INVALID_ARG);
    tk_template_elem_at(t, 1, &g); CHECK(g.scale == 2 && g.maxRows == 9);   /* update 失败：原状 */
    /* LINE 不受影响：新字段被忽略，vertical 仍是线方向 */
    memset(&d, 0, sizeof d); d.type = TK_ELEM_LINE; d.rect.left = d.rect.right = 10; d.rect.bottom = 100; d.vertical = 1; d.scale = 3; d.maxRows = 4;
    CHECK_EQ(tk_template_elem_add(t, &d, &id), TK_OK);
    tk_template_elem_at(t, 2, &g); CHECK(g.vertical == 1 && g.scale == 0 && g.maxRows == 0 && g.flags == 0);
    tk_template_free(t);
}

static void test_table(void) {
    TkTemplate *t; TkElemDesc d, g; int32_t id; TkUnit w; const char *c;
    tk_template_new(NULL, &t);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_TABLE; d.rect.left = 500; d.rect.top = 3000; d.rect.right = 20000; d.rect.bottom = 12000;
    d.rows = 5; d.cols = 4; d.rowHeight = 600; d.gridPen = 14; d.headerRows = 1; d.repeatRows = 3;
    CHECK_EQ(tk_template_elem_add(t, &d, &id), TK_OK);
    CHECK_EQ(tk_template_table_set_colwidth(t, id, 1, 3000), TK_OK);
    CHECK_EQ(tk_template_table_get_colwidth(t, id, 1, &w), TK_OK); CHECK_EQ(w, 3000);
    CHECK_EQ(tk_template_table_get_colwidth(t, id, 0, &w), TK_OK); CHECK_EQ(w, 0);
    CHECK_EQ(tk_template_table_set_colwidth(t, id, 4, 1), TK_E_RANGE);
    CHECK_EQ(tk_template_table_set_cell(t, id, 1, 2, "items[].name"), TK_OK);
    CHECK_EQ(tk_template_table_get_cell(t, id, 1, 2, &c), TK_OK); CHECK_STR(c, "items[].name");
    CHECK_EQ(tk_template_table_get_cell(t, id, 0, 0, &c), TK_OK); CHECK(c == NULL);
    CHECK_EQ(tk_template_table_set_cell(t, id, 5, 0, "x"), TK_E_RANGE);
    CHECK_EQ(tk_template_table_set_cell(t, id, 1, 2, NULL), TK_OK);                     /* 清除 */
    tk_template_table_get_cell(t, id, 1, 2, &c); CHECK(c == NULL);
    /* update 保持维度 -> 保留附属；改维度 -> 重置 */
    tk_template_table_set_cell(t, id, 2, 3, "items[].qty");
    tk_template_elem_at(t, 0, &g); g.rowHeight = 700;
    CHECK_EQ(tk_template_elem_update(t, id, &g), TK_OK);
    tk_template_table_get_cell(t, id, 2, 3, &c); CHECK_STR(c, "items[].qty");
    tk_template_table_get_colwidth(t, id, 1, &w); CHECK_EQ(w, 3000);
    g.rows = 6;
    CHECK_EQ(tk_template_elem_update(t, id, &g), TK_OK);
    tk_template_table_get_cell(t, id, 2, 3, &c); CHECK(c == NULL);
    tk_template_table_get_colwidth(t, id, 1, &w); CHECK_EQ(w, 0);
    /* 校验 */
    d.rows = 0; CHECK_EQ(tk_template_elem_add(t, &d, NULL), TK_E_INVALID_ARG);
    d.rows = 5; d.repeatRows = 5; CHECK_EQ(tk_template_elem_add(t, &d, NULL), TK_E_INVALID_ARG);   /* header+repeat>rows */
    d.repeatRows = 3; d.cols = TK_LIM_TABLE_COLS + 1; CHECK_EQ(tk_template_elem_add(t, &d, NULL), TK_E_LIMIT);
    /* 类型不符 */
    CHECK_EQ(tk_template_image_set(t, id, 8, 1, (const uint8_t *)"\0\0\0\0", 4), TK_E_INVALID_ARG);
    tk_template_free(t);
}
static void test_image(void) {
    TkTemplate *t; TkElemDesc d; int32_t id, w, h, len; const uint8_t *b; uint8_t px[8] = {0xFF, 0, 0, 0, 0xAA, 0, 0, 0};
    tk_template_new(NULL, &t);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_IMAGE; d.rect.right = 3000; d.rect.bottom = 2000;
    CHECK_EQ(tk_template_elem_add(t, &d, &id), TK_OK);
    CHECK_EQ(tk_template_image_get(t, id, &w, &h, &b, &len), TK_OK); CHECK(b == NULL && w == 0);
    CHECK_EQ(tk_template_image_set(t, id, 8, 2, px, 8), TK_OK);            /* stride=4, 2 行 */
    CHECK_EQ(tk_template_image_get(t, id, &w, &h, &b, &len), TK_OK);
    CHECK_EQ(w, 8); CHECK_EQ(h, 2); CHECK_EQ(len, 8); CHECK(b && b != px && memcmp(b, px, 8) == 0);
    CHECK_EQ(tk_template_image_set(t, id, 8, 2, px, 7), TK_E_INVALID_ARG); /* 长度不符 */
    CHECK_EQ(tk_template_image_set(t, id, 0, 2, px, 8), TK_E_INVALID_ARG);
    d.rect.right = 4000;                                                    /* update 保留位图 */
    CHECK_EQ(tk_template_elem_update(t, id, &d), TK_OK);
    tk_template_image_get(t, id, &w, &h, &b, &len); CHECK(b != NULL && w == 8);
    CHECK_EQ(tk_template_image_set(t, id, 0, 0, NULL, 0), TK_OK);          /* 清除 */
    tk_template_image_get(t, id, &w, &h, &b, &len); CHECK(b == NULL && w == 0);
    tk_template_free(t);
}
static void test_decls(void) {
    TkTemplate *t; TkFieldDecl d, g;
    tk_template_new(NULL, &t);
    d.name = "customer"; d.sample = "张三"; d.desc = "客户名称";
    CHECK_EQ(tk_template_decl_add(t, &d), TK_OK);
    d.name = "total"; d.sample = NULL; d.desc = NULL;
    CHECK_EQ(tk_template_decl_add(t, &d), TK_OK);
    CHECK_EQ(tk_template_decl_count(t), 2);
    d.name = "customer"; d.sample = "李四"; d.desc = "x";                 /* 同名覆盖 */
    CHECK_EQ(tk_template_decl_add(t, &d), TK_OK);
    CHECK_EQ(tk_template_decl_count(t), 2);
    CHECK_EQ(tk_template_decl_at(t, 0, &g), TK_OK); CHECK_STR(g.sample, "李四"); CHECK_STR(g.name, "customer");
    CHECK_EQ(tk_template_decl_at(t, 1, &g), TK_OK); CHECK_STR(g.sample, "");
    CHECK_EQ(tk_template_decl_at(t, 2, &g), TK_E_RANGE);
    d.name = ""; CHECK_EQ(tk_template_decl_add(t, &d), TK_E_INVALID_ARG);
    tk_template_free(t);
}
static void test_stress(void) {                 /* 反复增删，配合 ASan 查泄漏/越界 */
    TkTemplate *t; int i; int32_t id;
    tk_template_new(NULL, &t);
    for (i = 0; i < 500; i++) {
        TkElemDesc d = mk_text(i % 60, i % 80, 5, "abc");
        CHECK_EQ(tk_template_elem_add(t, &d, &id), TK_OK);
        if (i % 3 == 0) tk_template_elem_remove(t, id);
    }
    CHECK_EQ(tk_template_elem_count(t), 500 - 167);
    tk_template_free(t);
}

/* ============================ displaylist ============================ */
static void test_displaylist(void) {
    TkDisplayList *dl = (TkDisplayList *)1; TkOp op; char *txt; TkUnit w, h;
    uint8_t px[4] = {0x80, 0, 0, 0};
    char buf[16] = "ab\"c";
    CHECK_EQ(tkI_dl_new(-1, 10, &dl), TK_E_INVALID_ARG); CHECK(dl == NULL);
    CHECK_EQ(tkI_dl_new(24130, 13970, &dl), TK_OK);
    CHECK_EQ(tk_dl_paper(dl, &w, &h), TK_OK); CHECK_EQ(w, 24130); CHECK_EQ(h, 13970);
    CHECK_EQ(tk_dl_count(dl), 0); CHECK(tk_dl_op(dl, 0) == NULL);

    memset(&op, 0, sizeof op);
    op.type = TK_OP_TEXT; op.srcId = 3; op.box.left = 100; op.box.top = 200; op.box.right = 354; op.box.bottom = 623;
    op.cells = 1; op.cellW = 254; op.fontHeight = 370; op.fontWeight = 400; op.utf8 = buf; op.fontFace = "Sim\tSun";
    CHECK_EQ(tkI_dl_push(dl, &op), TK_OK);
    strcpy(buf, "ZZZ");                                              /* 深拷贝：改原缓冲不影响列表 */
    CHECK_STR(tk_dl_op(dl, 0)->utf8, "ab\"c");

    memset(&op, 0, sizeof op);
    op.type = TK_OP_LINE; op.srcId = 4; op.box.left = 0; op.box.right = 500; op.penWidth = 14;
    CHECK_EQ(tkI_dl_push(dl, &op), TK_OK);
    op.type = TK_OP_RECT; op.fill = 1; CHECK_EQ(tkI_dl_push(dl, &op), TK_OK);
    memset(&op, 0, sizeof op);
    op.type = TK_OP_IMAGE; op.srcId = 5; op.bits = px; op.imgW = 8; op.imgH = 1; op.box.right = 800; op.box.bottom = 100;
    CHECK_EQ(tkI_dl_push(dl, &op), TK_OK);
    px[0] = 0;                                                       /* 位图也深拷贝 */
    CHECK_EQ(tk_dl_op(dl, 3)->bits[0], 0x80);
    CHECK(tk_dl_op(dl, 3)->bits != px);
    op.imgW = 0; CHECK_EQ(tkI_dl_push(dl, &op), TK_E_INVALID_ARG);   /* 非法图片 */
    op.type = (TkOpType)0; CHECK_EQ(tkI_dl_push(dl, &op), TK_E_INVALID_ARG);
    CHECK_EQ(tk_dl_count(dl), 4);

    CHECK_EQ(tk_dl_dump(dl, &txt), TK_OK);
    CHECK_STR(txt,
        "PAPER 24130 13970\n"
        "TEXT id=3 box=100,200,354,623 col=000000 cells=1 cw=254 al=0 fh=370 fw=400 font=\"Sim\\tSun\" text=\"ab\\\"c\"\n"
        "LINE id=4 box=0,0,500,0 col=000000 pen=14\n"
        "RECT id=4 box=0,0,500,0 col=000000 pen=14 fill=1\n"
        "IMAGE id=5 box=0,0,800,100 col=000000 img=8x1\n");
    tk_free(txt);
    CHECK_EQ(tk_dl_dump(NULL, &txt), TK_E_INVALID_ARG); CHECK(txt == NULL);
    tk_dl_free(dl); tk_dl_free(NULL);
}

int main(void) {
    printf("text\n");     RUN(test_text_decode); RUN(test_text_cells); RUN(test_text_fit);
    printf("fields\n");   RUN(test_fields_basic); RUN(test_fields_indexed); RUN(test_fields_path);
    printf("template\n"); RUN(test_grid); RUN(test_meta); RUN(test_elems); RUN(test_elem_v2); RUN(test_table);
                          RUN(test_image); RUN(test_decls); RUN(test_stress);
    printf("displaylist\n"); RUN(test_displaylist);
    return TEST_REPORT();
}
