/* ctkt_script 测试：脚本 <-> 模板 往返、错误报告。 */
#include <stdlib.h>
#include "../tools/ctkt_script.h"
#include "tk_test.h"

static char *dump_str(const TkTemplate *t) { return cs_dump_str(t); }
static TkTemplate *build_full(void) {
    TkTemplateMeta m; TkTemplate *t; TkElemDesc d; int32_t id; uint8_t px[8] = {0xAA, 0, 0, 0, 0x55, 0, 0, 0}; TkFieldDecl fd;
    memset(&m, 0, sizeof m);
    m.name = "\xE5\x8F\x91\xE8\xB4\xA7 \"A\"\\\xE5\x8D\x95"; m.paperW = 24130; m.paperH = 13970; m.copies = 3;
    m.grid.cpi = TK_CPI_12; m.grid.lpi = TK_LPI_8; m.grid.originX = 300; m.grid.originY = -150; m.defaultFont = "SimSun"; m.defaultFontHeight = 370;
    tk_template_new(&m, &t);
    tk_template_set_copy_name(t, 0, "Stub"); tk_template_set_copy_name(t, 2, "\xE5\xAE\xA2\xE6\x88\xB7\xE8\x81\x94");
    memset(&fd, 0, sizeof fd); fd.name = "customer"; fd.sample = "Zhang"; fd.desc = "line1\nline2\t\x01"; tk_template_decl_add(t, &fd);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_TEXT; d.text = "Hello \"w\" \\ 100%"; d.row = 1; d.col = 2; d.span = 9; d.align = TK_ALIGN_CENTER;
    d.fontFace = "Mono"; d.fontWeight = 700; d.fontHeight = 405; d.color = 0x101010; d.overflow = TK_OVERFLOW_SHRINK; tk_template_elem_add(t, &d, NULL);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_FIELD; d.text = "copy.name"; d.span = 12; d.align = TK_ALIGN_RIGHT; tk_template_elem_add(t, &d, NULL);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_TEXT; d.text = "No.{no} {{x}}"; d.row = 4; d.col = 1; d.span = 20; d.scale = 2; d.flags = TK_ELEM_F_TEXT_TEMPLATE;
    tk_template_elem_add(t, &d, NULL);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_FIELD; d.text = "memo"; d.row = 5; d.col = 0; d.span = 2; d.vertical = 1; d.maxRows = 6; d.scale = 3;
    tk_template_elem_add(t, &d, NULL);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_TEXT; d.text = "\xE7\x99\xBD\xE8\x81\x94"; d.row = 6; d.col = 0; d.span = 2; d.vertical = 1;
    tk_template_elem_add(t, &d, NULL);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_LINE; d.rect.left = 100; d.rect.right = 5005; d.rect.top = d.rect.bottom = 900; d.penWidth = 14; tk_template_elem_add(t, &d, NULL);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_LINE; d.rect.left = d.rect.right = 700; d.rect.top = 100; d.rect.bottom = 2000; d.vertical = 1; d.penWidth = 28; d.color = 0x000001; tk_template_elem_add(t, &d, NULL);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_TABLE; d.rect.left = 500; d.rect.top = 2000; d.rect.right = 9000; d.rect.bottom = 9999;
    d.rows = 4; d.cols = 3; d.rowHeight = 423; d.gridPen = 14; d.headerRows = 1; d.repeatRows = 3; d.align = TK_ALIGN_RIGHT; d.fontFace = "F"; d.fontHeight = 111;
    tk_template_elem_add(t, &d, &id);
    tk_template_table_set_colwidth(t, id, 0, 2000); tk_template_table_set_cell(t, id, 1, 0, "items[].name"); tk_template_table_set_cell(t, id, 0, 2, "ti\"tle");
    memset(&d, 0, sizeof d); d.type = TK_ELEM_IMAGE; d.rect.right = 800; d.rect.bottom = 200; d.color = 0x123456;
    tk_template_elem_add(t, &d, &id); tk_template_image_set(t, id, 8, 2, px, 8);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_IMAGE; d.rect.right = 50; d.rect.bottom = 50; tk_template_elem_add(t, &d, NULL);   /* 无位图 */
    return t;
}

static void test_mm(void) {
    int32_t v; char b[32];
    CHECK(cs_parse_mm("12", &v) && v == 1200);  CHECK(cs_parse_mm("12.3", &v) && v == 1230); CHECK(cs_parse_mm("12.34", &v) && v == 1234);
    CHECK(cs_parse_mm("-0.5", &v) && v == -50); CHECK(cs_parse_mm("0.07", &v) && v == 7);    CHECK(cs_parse_mm("+3", &v) && v == 300);
    CHECK(!cs_parse_mm("12.345", &v)); CHECK(!cs_parse_mm("", &v)); CHECK(!cs_parse_mm(".", &v)); CHECK(!cs_parse_mm("1.", &v));
    CHECK(!cs_parse_mm("abc", &v)); CHECK(!cs_parse_mm("1e3", &v)); CHECK(!cs_parse_mm("99999999999", &v));
    cs_fmt_mm(-50, b); CHECK_STR(b, "-0.50"); cs_fmt_mm(24130, b); CHECK_STR(b, "241.30"); cs_fmt_mm(7, b); CHECK_STR(b, "0.07"); cs_fmt_mm(0, b); CHECK_STR(b, "0.00");
}
static void test_roundtrip(void) {
    TkTemplate *a = build_full(), *b = NULL; char *d1, *d2, err[256]; void *x, *y; size_t nx, ny;
    d1 = dump_str(a);
    CHECK_EQ(cs_parse(d1, &b, err, sizeof err), TK_OK);
    if (!b) { printf("parse error: %s\n--- script ---\n%s\n", err, d1); tk_t_fails++; free(d1); tk_template_free(a); return; }
    tk_template_save_mem(a, &x, &nx); tk_template_save_mem(b, &y, &ny);
    CHECK(nx == ny && memcmp(x, y, nx) == 0);                           /* 脚本往返后 .ctkt 逐字节相同 */
    d2 = dump_str(b); CHECK_STR(d1, d2);                                /* 导出幂等 */
    CHECK(strstr(d1, "paper=241.30x139.70") != NULL && strstr(d1, "origin=3.00,-1.50") != NULL);
    CHECK(strstr(d1, "text=\"Hello \\\"w\\\" \\\\ 100%\"") != NULL);     /* 引号/反斜杠转义 */
    CHECK(strstr(d1, "desc=\"line1\\nline2\\t\\x01\"") != NULL);
    tk_free(x); tk_free(y); free(d1); free(d2); tk_template_free(a); tk_template_free(b);
}
static void test_point_line_flag(void) {      /* 随机测试发现：长度为零的线，vertical 标志必须能往返 */
    int v;
    for (v = 0; v < 2; v++) {
        TkTemplate *a, *b = NULL; TkElemDesc d; char err[200]; void *x, *y; size_t nx, ny; char *txt;
        tk_template_new(NULL, &a);
        memset(&d, 0, sizeof d); d.type = TK_ELEM_LINE; d.rect.left = d.rect.right = 500; d.rect.top = d.rect.bottom = 700; d.vertical = v; d.penWidth = 14;
        CHECK_EQ(tk_template_elem_add(a, &d, NULL), TK_OK);
        txt = dump_str(a);
        CHECK_EQ(cs_parse(txt, &b, err, sizeof err), TK_OK);
        CHECK(strstr(txt, "vertical=1") != NULL ? v == 1 : v == 0);
        tk_template_save_mem(a, &x, &nx); tk_template_save_mem(b, &y, &ny);
        CHECK(nx == ny && memcmp(x, y, nx) == 0);
        tk_free(x); tk_free(y); free(txt); tk_template_free(a); tk_template_free(b);
    }
}
static void test_parse_features(void) {
    TkTemplate *t = NULL; char err[256]; TkElemDesc d; TkTemplateMeta m;
    const char *s =
        "\xEF\xBB\xBF# comment\r\n\r\n"
        "template name=\"T\" paper=100x50 copies=2\r\n"
        "  text row=0 col=0 span=5 text=\"a b\"   \r\n"
        "line x0=10 y0=5 x1=2 y1=5\r\n"
        "table left=1 top=1 right=50 bottom=20 rows=2 cols=2\r\n"
        "colw index=1 width=7.5\r\ncell row=1 col=1 path=x\r\n"
        "image left=0 top=0 right=5 bottom=5 w=8 h=1 hex=\"f0000000\"\r\n";
    CHECK_EQ(cs_parse(s, &t, err, sizeof err), TK_OK);
    tk_template_get_meta(t, &m); CHECK_EQ(m.copies, 2); CHECK_EQ(m.paperW, 10000); CHECK_EQ(m.grid.cpi, TK_CPI_10); CHECK_EQ(m.grid.lpi, TK_LPI_6);
    CHECK_EQ(tk_template_elem_count(t), 4);
    tk_template_elem_at(t, 0, &d); CHECK_STR(d.text, "a b"); CHECK_EQ(d.align, TK_ALIGN_LEFT);
    tk_template_elem_at(t, 1, &d); CHECK(d.rect.left == 200 && d.rect.right == 1000 && d.rect.top == 500 && !d.vertical);   /* 反向端点被规范化 */
    tk_template_elem_at(t, 2, &d); { TkUnit w; const char *p; tk_template_table_get_colwidth(t, d.id, 1, &w); tk_template_table_get_cell(t, d.id, 1, 1, &p); CHECK_EQ(w, 750); CHECK_STR(p, "x"); }
    tk_template_elem_at(t, 3, &d); { int32_t w, h, n; const uint8_t *b; tk_template_image_get(t, d.id, &w, &h, &b, &n); CHECK(w == 8 && h == 1 && n == 4 && b[0] == 0xF0); }
    tk_template_free(t);
}
static int fails_with(const char *script, const char *needle) {
    TkTemplate *t = (TkTemplate *)1; char err[256]; TkResult r = cs_parse(script, &t, err, sizeof err);
    if (r == TK_OK) { tk_template_free(t); return 0; }
    if (t != NULL) return 0;
    if (!strstr(err, needle)) { printf("  error text was: %s (wanted '%s')\n", err, needle); return 0; }
    return 1;
}
static void test_v2_keys(void) {
    char err[200], *d; TkTemplate *t = NULL; TkElemDesc g; TkResult r;
    const char *H2 = "template name=x paper=100x50\n";
    char buf[400];
    sprintf(buf, "%stext row=0 col=0 span=8 text=\"{a}\" scale=2 expand=1\nfield row=1 col=0 span=2 path=m vertical=1 rows=5\n", H2);
    r = cs_parse(buf, &t, err, sizeof err); CHECK_EQ(r, TK_OK);
    if (r == TK_OK) {
        tk_template_elem_at(t, 0, &g); CHECK(g.scale == 2 && g.flags == TK_ELEM_F_TEXT_TEMPLATE && !g.vertical);
        tk_template_elem_at(t, 1, &g); CHECK(g.vertical == 1 && g.maxRows == 5 && g.scale == 0 && g.flags == 0);
        d = cs_dump_str(t);                                    /* 新键只在非默认时出现，往返稳定 */
        CHECK(strstr(d, "scale=2 expand=1") != NULL && strstr(d, "vertical=1 rows=5") != NULL);
        free(d);
    }
    tk_template_free(t);
    /* 旧脚本的 dump 不出现新键（保持旧文件逐字节不变） */
    sprintf(buf, "%stext row=0 col=0 span=8 text=a\n", H2);
    r = cs_parse(buf, &t, err, sizeof err); CHECK_EQ(r, TK_OK);
    d = cs_dump_str(t); CHECK(strstr(d, "scale=") == NULL && strstr(d, "vertical") == NULL && strstr(d, "expand") == NULL); free(d);
    tk_template_free(t);
    /* 错误报告 */
    sprintf(buf, "%stext row=0 col=0 span=8 text=a scale=5\n", H2);    CHECK(fails_with(buf, "text: invalid argument"));
    sprintf(buf, "%stext row=0 col=0 span=8 text=a vertical=2\n", H2); CHECK(fails_with(buf, "vertical must be 0 or 1"));
    sprintf(buf, "%sfield row=0 col=0 span=8 path=a expand=1\n", H2);  CHECK(fails_with(buf, "'expand' is only valid for text"));
    sprintf(buf, "%stext row=0 col=0 span=8 text=a expand=2\n", H2);   CHECK(fails_with(buf, "expand must be 0 or 1"));
    sprintf(buf, "%stext row=0 col=0 span=8 text=a rows=-1 vertical=1\n", H2); CHECK(fails_with(buf, "text: invalid argument"));
}

static void test_errors(void) {
    const char *H = "template name=\"T\" paper=100x50\n";
    char buf[512];
    CHECK(fails_with("", "empty script"));
    CHECK(fails_with("text row=0 col=0 span=1 text=a\n", "must be the first"));
    CHECK(fails_with("template paper=100x50\ntemplate paper=1x1\n", "duplicate"));
    CHECK(fails_with("template name=T\n", "missing key 'paper'"));
    CHECK(fails_with("template paper=100\n", "paper must look like"));
    CHECK(fails_with("template paper=100x50 cpi=11\n", "template: invalid argument"));
    { char b2[300]; sprintf(b2, "%sline x0=0 y0=0 x1=0 y1=0 vertical=2\n", H); CHECK(fails_with(b2, "vertical must be 0 or 1")); }
    CHECK(fails_with("template paper=100x50.123\n", "bad paper size"));
    sprintf(buf, "%sbogus a=1\n", H);                                   CHECK(fails_with(buf, "line 2: unknown statement 'bogus'"));
    sprintf(buf, "%stext row=0 col=0 span=1 text=a typo=1\n", H);       CHECK(fails_with(buf, "unknown key 'typo' for 'text'"));
    sprintf(buf, "%stext row=0 col=0 span=1\n", H);                     CHECK(fails_with(buf, "missing key 'text'"));
    sprintf(buf, "%stext row=x col=0 span=1 text=a\n", H);              CHECK(fails_with(buf, "bad integer for 'row'"));
    sprintf(buf, "%stext row=0 col=0 span=0 text=a\n", H);              CHECK(fails_with(buf, "text: invalid argument"));
    sprintf(buf, "%stext row=0 col=0 span=1 text=a align=middle\n", H); CHECK(fails_with(buf, "bad value for 'align'"));
    sprintf(buf, "%stext row=0 col=0 span=1 text=a color=12\n", H);     CHECK(fails_with(buf, "bad color"));
    sprintf(buf, "%stext row=0 col=0 span=1 text=\"abc\n", H);          CHECK(fails_with(buf, "unterminated quote"));
    sprintf(buf, "%stext row=0 col=0 span=1 text=\"a\\q\"\n", H);       CHECK(fails_with(buf, "bad escape"));
    sprintf(buf, "%stext row=0 col=0 span=1 text\n", H);                CHECK(fails_with(buf, "expected key=value"));
    sprintf(buf, "%sline x0=0 y0=0 x1=5 y1=5\n", H);                    CHECK(fails_with(buf, "line: invalid argument"));      /* 斜线 */
    sprintf(buf, "%sline x0=0 y0=0 x1=5 y1=0 pen=1.234\n", H);          CHECK(fails_with(buf, "bad mm value for 'pen'"));
    sprintf(buf, "%scell row=0 col=0 path=a\n", H);                     CHECK(fails_with(buf, "needs a preceding table"));
    sprintf(buf, "%stable left=0 top=0 right=9 bottom=9 rows=2 cols=2\ncell row=5 col=0 path=a\n", H); CHECK(fails_with(buf, "cell: index out of range"));
    sprintf(buf, "%simage left=0 top=0 right=1 bottom=1 w=8 h=1 hex=\"f0\"\n", H);   CHECK(fails_with(buf, "hex length"));
    sprintf(buf, "%simage left=0 top=0 right=1 bottom=1 w=8 h=1 hex=\"zz000000\"\n", H); CHECK(fails_with(buf, "bad hex"));
    sprintf(buf, "%scopy index=9 name=x\n", H);                         CHECK(fails_with(buf, "copy: index out of range"));
}

int main(void) { RUN(test_mm); RUN(test_roundtrip); RUN(test_v2_keys); RUN(test_point_line_flag); RUN(test_parse_features); RUN(test_errors); return TEST_REPORT(); }
