/* tk_layout / tk_validate 测试：黄金 dump + 行为断言。仅用公开 API。 */
#include <stdlib.h>
#include "cticket.h"
#include "tk_test.h"

static TkTemplate *new_tpl(void) { TkTemplate *t; tk_template_new(NULL, &t); return t; }   /* 24130x27940, 10cpi/6lpi */

static int32_t add_text(TkTemplate *t, int type, int row, int col, int span, const char *s, int align) {
    TkElemDesc d; int32_t id;
    memset(&d, 0, sizeof d);
    d.type = (TkElemType)type; d.text = s; d.row = row; d.col = col; d.span = span; d.align = (TkAlign)align;
    tk_template_elem_add(t, &d, &id);
    return id;
}
static char *dump_of(const TkTemplate *t, const TkFieldSet *f, const TkLayoutOptions *o, TkLayoutInfo *info) {
    TkDisplayList *dl = NULL; char *txt = NULL;
    if (tk_layout(t, f, o, &dl, info) != TK_OK) return NULL;
    tk_dl_dump(dl, &txt); tk_dl_free(dl);
    return txt;
}

static void test_text_basic(void) {
    TkTemplate *t = new_tpl(); TkFieldSet *f; char *d; TkLayoutInfo info;
    add_text(t, TK_ELEM_TEXT, 1, 2, 10, "ABC", TK_ALIGN_LEFT);
    add_text(t, TK_ELEM_FIELD, 2, 0, 8, "customer", TK_ALIGN_RIGHT);
    tk_fields_new(&f); tk_fields_set(f, "customer", "\xE5\xBC\xA0\xE4\xB8\x89");     /* 张三 */
    d = dump_of(t, f, NULL, &info);
    CHECK_STR(d,
        "PAPER 24130 27940\n"
        "TEXT id=1 box=508,423,1270,846 col=000000 cells=3 cw=254 al=0 fh=423 fw=400 font=\"\" text=\"ABC\"\n"
        "TEXT id=2 box=1016,847,2032,1270 col=000000 cells=4 cw=254 al=2 fh=423 fw=400 font=\"\" text=\"\xE5\xBC\xA0\xE4\xB8\x89\"\n");
    CHECK_EQ(info.missingFields, 0); CHECK_EQ(info.hasMore, 0);
    tk_free(d); tk_fields_free(f); tk_template_free(t);
}
static void test_missing_and_placeholder(void) {
    TkTemplate *t = new_tpl(); TkFieldSet *f; char *d; TkLayoutInfo info; TkLayoutOptions o;
    add_text(t, TK_ELEM_FIELD, 0, 0, 12, "customer", TK_ALIGN_LEFT);
    tk_fields_new(&f);
    d = dump_of(t, f, NULL, &info);
    CHECK_STR(d, "PAPER 24130 27940\n"); CHECK_EQ(info.missingFields, 1); tk_free(d);
    memset(&o, 0, sizeof o); o.flags = TK_LAYOUT_KEEP_PLACEHOLDER;
    d = dump_of(t, f, &o, &info);
    CHECK(strstr(d, "text=\"{customer}\"") != NULL); tk_free(d);
    d = dump_of(t, NULL, NULL, &info); CHECK_EQ(info.missingFields, 1); tk_free(d);          /* fields==NULL 视为空表 */
    tk_fields_free(f); tk_template_free(t);
}
static void test_clip_shrink_color(void) {
    TkTemplate *t = new_tpl(); TkElemDesc d; TkFieldSet *f; char *s;
    memset(&d, 0, sizeof d);
    d.type = TK_ELEM_TEXT; d.text = "ABCDEFGH"; d.row = 0; d.col = 0; d.span = 4; d.fontHeight = 400;
    tk_template_elem_add(t, &d, NULL);                                    /* CLIP */
    d.overflow = TK_OVERFLOW_SHRINK; d.row = 1; tk_template_elem_add(t, &d, NULL);   /* SHRINK */
    d.overflow = TK_OVERFLOW_CLIP; d.row = 2; d.color = 0xFFFFFF; tk_template_elem_add(t, &d, NULL);   /* 白色：不画 */
    d.color = 0x202020; d.row = 3; d.text = ""; tk_template_elem_add(t, &d, NULL);   /* 空文本：不画 */
    s = dump_of(t, NULL, NULL, NULL);
    CHECK_STR(s,
        "PAPER 24130 27940\n"
        "TEXT id=1 box=0,0,1016,423 col=000000 cells=4 cw=254 al=0 fh=400 fw=400 font=\"\" text=\"ABCD\"\n"
        /* SHRINK: cw=4*254/8=127, fh=400*4/8=200, 占满 1016 */
        "TEXT id=2 box=0,423,1016,846 col=000000 cells=8 cw=127 al=0 fh=200 fw=400 font=\"\" text=\"ABCDEFGH\"\n");
    tk_free(s);
    tk_fields_new(&f); tk_fields_free(f); tk_template_free(t);
}
static void test_default_font_and_meta(void) {
    TkTemplate *t; TkTemplateMeta m; char *s; TkElemDesc d;
    memset(&m, 0, sizeof m);
    m.name = "x"; m.paperW = 10000; m.paperH = 5000; m.copies = 1; m.grid.cpi = TK_CPI_17; m.grid.lpi = TK_LPI_8;
    m.grid.originX = 100; m.grid.originY = 50; m.defaultFont = "SimSun";
    tk_template_new(&m, &t);
    add_text(t, TK_ELEM_TEXT, 8, 17, 3, "ab", TK_ALIGN_CENTER);
    s = dump_of(t, NULL, NULL, NULL);
    /* cellW=149 cellH=318；x=100+2540=2640，pad=(3-2)/2=0；y=50+2540=2590；fh=min(318,298)=298 */
    CHECK_STR(s, "PAPER 10000 5000\n"
        "TEXT id=1 box=2640,2590,2938,2908 col=000000 cells=2 cw=149 al=1 fh=298 fw=400 font=\"SimSun\" text=\"ab\"\n");
    tk_free(s);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_TEXT; d.text = "z"; d.span = 5; d.align = TK_ALIGN_CENTER; d.fontFace = "Mono"; d.fontWeight = 700;
    tk_template_elem_add(t, &d, NULL);
    s = dump_of(t, NULL, NULL, NULL);
    CHECK(strstr(s, "al=1 fh=298 fw=700 font=\"Mono\" text=\"z\"") != NULL);
    CHECK(strstr(s, "box=398,50,547,368") != NULL);                         /* pad=(5-1)/2=2 -> 100+2*149 */
    tk_free(s); tk_template_free(t);
}
static void test_order_and_shapes(void) {
    TkTemplate *t = new_tpl(); TkElemDesc d; TkDisplayList *dl; int32_t id, i; uint8_t px[4] = {0xF0, 0, 0, 0};
    add_text(t, TK_ELEM_TEXT, 0, 0, 3, "T", TK_ALIGN_LEFT);                   /* 先加文本 */
    memset(&d, 0, sizeof d); d.type = TK_ELEM_LINE; d.rect.left = 100; d.rect.right = 900; d.rect.top = d.rect.bottom = 700; d.penWidth = 14;
    tk_template_elem_add(t, &d, NULL);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_TABLE; d.rect.right = 1000; d.rect.bottom = 600; d.rows = 2; d.cols = 2; d.gridPen = 14;
    tk_template_elem_add(t, &d, NULL);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_IMAGE; d.rect.right = 800; d.rect.bottom = 100;
    tk_template_elem_add(t, &d, &id); tk_template_image_set(t, id, 8, 1, px, 4);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_IMAGE; d.rect.right = 50; d.rect.bottom = 50;
    tk_template_elem_add(t, &d, NULL);                                        /* 无位图：跳过 */
    CHECK_EQ(tk_layout(t, NULL, NULL, &dl, NULL), TK_OK);
    /* 期望顺序：IMAGE, RECT, LINE(表内横), LINE(表内竖), LINE(独立线), TEXT */
    CHECK_EQ(tk_dl_count(dl), 6);
    { static const TkOpType want[6] = { TK_OP_IMAGE, TK_OP_RECT, TK_OP_LINE, TK_OP_LINE, TK_OP_LINE, TK_OP_TEXT };
      for (i = 0; i < 6; i++) CHECK_EQ(tk_dl_op(dl, i)->type, want[i]); }
    CHECK_EQ(tk_dl_op(dl, 0)->bits[0], 0xF0);
    CHECK_EQ(tk_dl_op(dl, 2)->box.top, 300); CHECK_EQ(tk_dl_op(dl, 2)->box.right, 1000);   /* 2 行等分：600/2 */
    CHECK_EQ(tk_dl_op(dl, 3)->box.left, 500); CHECK_EQ(tk_dl_op(dl, 3)->box.bottom, 600);
    CHECK_EQ(tk_dl_op(dl, 4)->penWidth, 14);
    tk_dl_free(dl);
    /* gridPen=0：不画线 */
    memset(&d, 0, sizeof d);
    tk_template_elem_at(t, 2, &d); d.gridPen = 0; tk_template_elem_update(t, d.id, &d);
    tk_layout(t, NULL, NULL, &dl, NULL); CHECK_EQ(tk_dl_count(dl), 3); tk_dl_free(dl);
    tk_template_free(t);
}

/* 表格：4 行 3 列，第 0 列固定 2000，其余等分；1 表头 + 3 明细 */
static int32_t make_detail_table(TkTemplate *t) {
    TkElemDesc d; int32_t id;
    memset(&d, 0, sizeof d);
    d.type = TK_ELEM_TABLE; d.rect.left = 1000; d.rect.top = 2000; d.rect.right = 9000; d.rect.bottom = 99999;
    d.rows = 4; d.cols = 3; d.rowHeight = 500; d.gridPen = 14; d.headerRows = 1; d.repeatRows = 3;
    tk_template_elem_add(t, &d, &id);
    tk_template_table_set_colwidth(t, id, 0, 2000);
    tk_template_table_set_cell(t, id, 1, 0, "items[].name");
    tk_template_table_set_cell(t, id, 1, 1, "items[].qty");
    tk_template_table_set_cell(t, id, 0, 2, "title");                          /* 表头固定字段 */
    tk_template_table_set_cell(t, id, 2, 0, "ignored[].x");                    /* 非首个明细行的绑定被忽略 */
    return id;
}
static void test_table_detail(void) {
    TkTemplate *t = new_tpl(); TkFieldSet *f; TkDisplayList *dl; TkLayoutInfo info; char *s; TkLayoutOptions o;
    make_detail_table(t);
    tk_fields_new(&f);
    tk_fields_set(f, "title", "T");
    tk_fields_set_indexed(f, "items", 0, "name", "\xE8\x8B\xB9\xE6\x9E\x9C");   /* 苹果 */
    tk_fields_set_indexed(f, "items", 0, "qty", "3");
    tk_fields_set_indexed(f, "items", 1, "name", "pear");
    tk_fields_set_indexed(f, "items", 1, "qty", "12");
    s = dump_of(t, f, NULL, &info);
    /* xs=1000,3000,6000,9000  ys=2000,2500,3000,3500,4000；cellH=423，居中偏移 38；pad=14 */
    CHECK_STR(s,
        "PAPER 24130 27940\n"
        "RECT id=1 box=1000,2000,9000,4000 col=000000 pen=14 fill=0\n"
        "LINE id=1 box=1000,2500,9000,2500 col=000000 pen=14\n"
        "LINE id=1 box=1000,3000,9000,3000 col=000000 pen=14\n"
        "LINE id=1 box=1000,3500,9000,3500 col=000000 pen=14\n"
        "LINE id=1 box=3000,2000,3000,4000 col=000000 pen=14\n"
        "LINE id=1 box=6000,2000,6000,4000 col=000000 pen=14\n"
        "TEXT id=1 box=6014,2038,6268,2461 col=000000 cells=1 cw=254 al=0 fh=423 fw=400 font=\"\" text=\"T\"\n"
        "TEXT id=1 box=1014,2538,2030,2961 col=000000 cells=4 cw=254 al=0 fh=423 fw=400 font=\"\" text=\"\xE8\x8B\xB9\xE6\x9E\x9C\"\n"
        "TEXT id=1 box=3014,2538,3268,2961 col=000000 cells=1 cw=254 al=0 fh=423 fw=400 font=\"\" text=\"3\"\n"
        "TEXT id=1 box=1014,3038,2030,3461 col=000000 cells=4 cw=254 al=0 fh=423 fw=400 font=\"\" text=\"pear\"\n"
        "TEXT id=1 box=3014,3038,3522,3461 col=000000 cells=2 cw=254 al=0 fh=423 fw=400 font=\"\" text=\"12\"\n");
    tk_free(s);
    CHECK_EQ(info.detailTotal, 2); CHECK_EQ(info.detailShown, 2); CHECK_EQ(info.hasMore, 0); CHECK_EQ(info.missingFields, 0);

    /* 分页：5 条数据，每页 3 行 */
    tk_fields_set_indexed(f, "items", 2, "name", "c"); tk_fields_set_indexed(f, "items", 2, "qty", "1");
    tk_fields_set_indexed(f, "items", 3, "name", "d"); tk_fields_set_indexed(f, "items", 3, "qty", "1");
    tk_fields_set_indexed(f, "items", 4, "name", "e"); tk_fields_set_indexed(f, "items", 4, "qty", "1");
    tk_layout(t, f, NULL, &dl, &info);
    CHECK_EQ(info.detailTotal, 5); CHECK_EQ(info.detailShown, 3); CHECK_EQ(info.hasMore, 1); tk_dl_free(dl);
    memset(&o, 0, sizeof o); o.startIndex = 3;
    tk_layout(t, f, &o, &dl, &info);
    CHECK_EQ(info.detailShown, 2); CHECK_EQ(info.hasMore, 0); CHECK_EQ(info.missingFields, 0);
    { int found = 0, i; for (i = 0; i < tk_dl_count(dl); i++) if (tk_dl_op(dl, i)->type == TK_OP_TEXT && strcmp(tk_dl_op(dl, i)->utf8, "d") == 0) found = 1;
      CHECK(found); }
    tk_dl_free(dl);
    o.startIndex = 2; tk_layout(t, f, &o, &dl, &info); CHECK_EQ(info.detailShown, 3); CHECK_EQ(info.hasMore, 0); tk_dl_free(dl);   /* 5-2=3 刚好 */
    o.startIndex = -1; CHECK_EQ(tk_layout(t, f, &o, &dl, &info), TK_E_INVALID_ARG); CHECK(dl == NULL);
    tk_fields_free(f); tk_template_free(t);
}
static void test_table_geometry_edge(void) {
    TkTemplate *t = new_tpl(); TkElemDesc d; int32_t id; TkDisplayList *dl;
    memset(&d, 0, sizeof d);
    d.type = TK_ELEM_TABLE; d.rect.left = 0; d.rect.top = 0; d.rect.right = 1000; d.rect.bottom = 1000;
    d.rows = 3; d.cols = 3; d.gridPen = 10;                                    /* rowHeight=0：高度三等分 */
    tk_template_elem_add(t, &d, &id);
    tk_layout(t, NULL, NULL, &dl, NULL);
    /* 1000/3：列边界 0,333,666,1000（余数给最后列）；行边界 0,333,666,1000 */
    CHECK_EQ(tk_dl_op(dl, 1)->box.top, 333); CHECK_EQ(tk_dl_op(dl, 2)->box.top, 666);
    CHECK_EQ(tk_dl_op(dl, 3)->box.left, 333); CHECK_EQ(tk_dl_op(dl, 4)->box.left, 666);
    CHECK_EQ(tk_dl_op(dl, 0)->box.right, 1000); CHECK_EQ(tk_dl_op(dl, 0)->box.bottom, 1000);
    tk_dl_free(dl);
    tk_template_table_set_colwidth(t, id, 0, 1500);                            /* 固定宽超出 rect：按实际延伸 */
    tk_layout(t, NULL, NULL, &dl, NULL);
    CHECK_EQ(tk_dl_op(dl, 0)->box.right, 1500); tk_dl_free(dl);
    tk_template_free(t);
}
static void test_builtins(void) {
    TkTemplate *t = new_tpl(); TkFieldSet *f; TkLayoutOptions o; char *s; TkLayoutInfo info;
    add_text(t, TK_ELEM_FIELD, 0, 0, 20, "copy.name", TK_ALIGN_LEFT);
    add_text(t, TK_ELEM_FIELD, 1, 0, 20, "copy.index", TK_ALIGN_LEFT);
    add_text(t, TK_ELEM_FIELD, 2, 0, 20, "page.no", TK_ALIGN_LEFT);
    tk_template_set_copy_name(t, 0, "A"); tk_template_set_copy_name(t, 0, "Stub");
    { TkTemplateMeta m; tk_template_get_meta(t, &m); m.copies = 2; tk_template_set_meta(t, &m); }
    tk_template_set_copy_name(t, 1, "Cust");
    tk_fields_new(&f); tk_fields_set(f, "copy.name", "FROM_FIELDS");
    s = dump_of(t, f, NULL, &info);                                            /* 未提供 opt：回落字段表 */
    CHECK(strstr(s, "text=\"FROM_FIELDS\"") != NULL); CHECK_EQ(info.missingFields, 2); tk_free(s);
    memset(&o, 0, sizeof o); o.copyIndex = 2; o.pageNo = 7;
    s = dump_of(t, f, &o, &info);                                              /* 联名取模板联名并优先于字段表 */
    CHECK(strstr(s, "text=\"Cust\"") != NULL && strstr(s, "text=\"2\"") != NULL && strstr(s, "text=\"7\"") != NULL);
    CHECK(strstr(s, "FROM_FIELDS") == NULL); CHECK_EQ(info.missingFields, 0); tk_free(s);
    o.copyName = "Override";
    s = dump_of(t, f, &o, NULL); CHECK(strstr(s, "text=\"Override\"") != NULL); tk_free(s);
    tk_fields_free(f); tk_template_free(t);
}

typedef struct { int n; char seen[8][32]; int stopAt; } VCtx;
static int vcb(void *u, const char *p) { VCtx *v = (VCtx *)u; strcpy(v->seen[v->n++], p); return v->stopAt && v->n >= v->stopAt; }
static void test_validate(void) {
    TkTemplate *t = new_tpl(); TkFieldSet *f; VCtx v;
    add_text(t, TK_ELEM_FIELD, 0, 0, 10, "a", TK_ALIGN_LEFT);
    add_text(t, TK_ELEM_FIELD, 1, 0, 10, "b", TK_ALIGN_LEFT);
    add_text(t, TK_ELEM_FIELD, 2, 0, 10, "a", TK_ALIGN_LEFT);                  /* 重复引用只报一次 */
    add_text(t, TK_ELEM_FIELD, 3, 0, 10, "copy.name", TK_ALIGN_LEFT);          /* 内置字段不报 */
    tk_fields_new(&f); tk_fields_set(f, "b", "x");
    memset(&v, 0, sizeof v);
    CHECK_EQ(tk_validate(t, f, vcb, &v), TK_OK); CHECK_EQ(v.n, 1); CHECK_STR(v.seen[0], "a");
    tk_fields_set(f, "a", "y");
    memset(&v, 0, sizeof v); CHECK_EQ(tk_validate(t, f, vcb, &v), TK_OK); CHECK_EQ(v.n, 0);
    tk_fields_free(f); tk_fields_new(&f);
    memset(&v, 0, sizeof v); v.stopAt = 1;
    CHECK_EQ(tk_validate(t, f, vcb, &v), TK_E_CANCELLED); CHECK_EQ(v.n, 1);
    CHECK_EQ(tk_validate(t, f, NULL, NULL), TK_E_INVALID_ARG);
    tk_fields_free(f); tk_template_free(t);
}
/* ---------------- 0.2.0：占位符、倍宽、竖排、截断统计 ---------------- */
static int32_t add_ex(TkTemplate *t, int type, int row, int col, int span, const char *s,
                      int scale, int vertical, int maxRows, uint32_t flags, TkOverflow ov, TkAlign al) {
    TkElemDesc d; int32_t id = 0;
    memset(&d, 0, sizeof d);
    d.type = (TkElemType)type; d.text = s; d.row = row; d.col = col; d.span = span; d.align = al; d.overflow = ov;
    d.scale = scale; d.vertical = vertical; d.maxRows = maxRows; d.flags = flags; d.fontHeight = 400;
    CHECK_EQ(tk_template_elem_add(t, &d, &id), TK_OK);
    return id;
}
typedef struct { int n; char first[64]; } Miss;
static int miss_cb(void *u, const char *p) { Miss *m = (Miss *)u; if (!m->n++) { strncpy(m->first, p, 63); m->first[63] = 0; } return 0; }

static void test_placeholder_text(void) {
    TkTemplate *t = new_tpl(); TkFieldSet *f; char *d; TkLayoutInfo info; Miss m; TkLayoutOptions o;
    add_ex(t, TK_ELEM_TEXT, 0, 0, 40, "No:{no} Date:{date}", 0, 0, 0, TK_ELEM_F_TEXT_TEMPLATE, TK_OVERFLOW_CLIP, TK_ALIGN_LEFT);
    add_ex(t, TK_ELEM_TEXT, 1, 0, 40, "{{literal}} {no}", 0, 0, 0, TK_ELEM_F_TEXT_TEMPLATE, TK_OVERFLOW_CLIP, TK_ALIGN_LEFT);
    add_ex(t, TK_ELEM_TEXT, 2, 0, 40, "{no} stays literal", 0, 0, 0, 0, TK_OVERFLOW_CLIP, TK_ALIGN_LEFT);     /* 无标志：字面 */
    add_ex(t, TK_ELEM_TEXT, 3, 0, 40, "a{ b}c{}d{x", 0, 0, 0, TK_ELEM_F_TEXT_TEMPLATE, TK_OVERFLOW_CLIP, TK_ALIGN_LEFT); /* 非法占位：原样 */
    tk_fields_new(&f); tk_fields_set(f, "no", "A001");
    d = dump_of(t, f, NULL, &info);
    CHECK(strstr(d, "text=\"No:A001 Date:\"") != NULL);                 /* date 缺失 -> 空串 */
    CHECK(strstr(d, "text=\"{literal} A001\"") != NULL);                /* {{ }} 转义 */
    CHECK(strstr(d, "text=\"{no} stays literal\"") != NULL);
    CHECK(strstr(d, "text=\"a{ b}c{}d{x\"") != NULL);
    CHECK_EQ(info.missingFields, 1);
    memset(&o, 0, sizeof o); o.flags = TK_LAYOUT_KEEP_PLACEHOLDER;
    tk_free(d); d = dump_of(t, f, &o, &info);
    CHECK(strstr(d, "text=\"No:A001 Date:{date}\"") != NULL);
    tk_free(d);
    memset(&m, 0, sizeof m);                                              /* tk_validate 也要能看到占位里的缺失字段 */
    CHECK_EQ(tk_validate(t, f, miss_cb, &m), TK_OK); CHECK_EQ(m.n, 1); CHECK_STR(m.first, "date");
    tk_fields_free(f); tk_template_free(t);
}

static void test_scale_double_width(void) {
    TkTemplate *t = new_tpl(); char *d; TkLayoutInfo info;
    /* 10cpi：基础格宽 254；scale=2 => 每字 508，span=10 只容纳 5 格 */
    add_ex(t, TK_ELEM_TEXT, 0, 0, 10, "ABC", 2, 0, 0, 0, TK_OVERFLOW_CLIP, TK_ALIGN_LEFT);
    add_ex(t, TK_ELEM_TEXT, 1, 0, 10, "ABCDEFG", 2, 0, 0, 0, TK_OVERFLOW_CLIP, TK_ALIGN_LEFT);          /* 7>5：截断 */
    add_ex(t, TK_ELEM_TEXT, 2, 0, 10, "AB", 2, 0, 0, 0, TK_OVERFLOW_CLIP, TK_ALIGN_RIGHT);              /* 右对齐偏移按倍宽格计 */
    add_ex(t, TK_ELEM_TEXT, 3, 0, 10, "0123456789", 2, 0, 0, 0, TK_OVERFLOW_SHRINK, TK_ALIGN_LEFT);     /* 压窄 */
    d = dump_of(t, NULL, NULL, &info);
    CHECK(strstr(d, "id=1 box=0,0,1524,423 col=000000 cells=3 cw=508 al=0 fh=400 fw=400 sc=2") != NULL);
    CHECK(strstr(d, "id=2 box=0,423,2540,846 col=000000 cells=5 cw=508 al=0 fh=400 fw=400 sc=2") != NULL);  /* 只剩 ABCDE */
    CHECK(strstr(d, "text=\"ABCDE\"") != NULL && strstr(d, "text=\"ABCDEF") == NULL);   /* 被截断成 5 格 */
    CHECK(strstr(d, "id=3 box=1524,847,2540,1270") != NULL);               /* span=5 倍宽格，用掉 2，左侧偏移 3 格*508 */
    /* SHRINK: span=5, need=10 -> cw=5*508/10=254, fh=400*5/10=200 */
    CHECK(strstr(d, "id=4 box=0,1270,2540,1693 col=000000 cells=10 cw=254 al=0 fh=200 fw=400 sc=2") != NULL);
    CHECK_EQ(info.truncatedTexts, 1); CHECK_EQ(info.shrunkTexts, 1); CHECK_EQ(info.firstTruncatedId, 2);
    tk_free(d);
    tk_template_free(t);
    /* span 比 scale 还小：一个字都放不下 -> 截断，不输出 */
    t = new_tpl();
    add_ex(t, TK_ELEM_TEXT, 0, 0, 1, "A", 2, 0, 0, 0, TK_OVERFLOW_CLIP, TK_ALIGN_LEFT);
    d = dump_of(t, NULL, NULL, &info); CHECK_STR(d, "PAPER 24130 27940\n"); CHECK_EQ(info.truncatedTexts, 1); tk_free(d);
    tk_template_free(t);
    t = new_tpl();
    add_ex(t, TK_ELEM_TEXT, 0, 0, 1, "A", 2, 0, 0, 0, TK_OVERFLOW_SHRINK, TK_ALIGN_LEFT);
    d = dump_of(t, NULL, NULL, &info); CHECK_STR(d, "PAPER 24130 27940\n"); CHECK_EQ(info.truncatedTexts, 1); CHECK_EQ(info.shrunkTexts, 0); tk_free(d);
    tk_template_free(t);
}

static void test_vertical_text(void) {
    TkTemplate *t = new_tpl(); char *d; TkLayoutInfo info; TkRect r; TkHit h; int32_t id1, id2, id3;
    /* 竖排“白联存根”：4 个字（全角 2 格），span=2；每字一行 */
    id1 = add_ex(t, TK_ELEM_TEXT, 2, 5, 2, "\xE7\x99\xBD\xE8\x81\x94\xE5\xAD\x98\xE6\xA0\xB9", 0, 1, 0, 0, TK_OVERFLOW_CLIP, TK_ALIGN_LEFT);
    id2 = add_ex(t, TK_ELEM_TEXT, 0, 20, 2, "A B", 0, 1, 0, 0, TK_OVERFLOW_CLIP, TK_ALIGN_LEFT);               /* 空格占行不输出 */
    id3 = add_ex(t, TK_ELEM_TEXT, 0, 30, 2, "WXYZ", 0, 1, 2, 0, TK_OVERFLOW_CLIP, TK_ALIGN_LEFT);              /* maxRows=2：超出算截断 */
    d = dump_of(t, NULL, NULL, &info);
    CHECK(strstr(d, "id=1 box=1270,847,1778,1270") != NULL);                    /* 第 1 字：row 2（y=847），宽 2 格 */
    CHECK(strstr(d, "text=\"\xE7\x99\xBD\"") && strstr(d, "text=\"\xE8\x81\x94\"") &&
          strstr(d, "text=\"\xE5\xAD\x98\"") && strstr(d, "text=\"\xE6\xA0\xB9\""));
    CHECK(strstr(d, "id=1 box=1270,2117,1778,2540") != NULL);                   /* 第 4 字：row 5 */
    CHECK(strstr(d, "id=2 box=5080,0,5334,423") != NULL && strstr(d, "id=2 box=5080,847,5334,1270") != NULL);   /* A(row0) 与 B(row2)，空格 row1 无输出 */
    CHECK(strstr(d, "id=2 box=5080,423") == NULL);
    CHECK(strstr(d, "text=\"W\"") != NULL && strstr(d, "text=\"X\"") != NULL && strstr(d, "text=\"Y\"") == NULL);
    CHECK_EQ(info.truncatedTexts, 1); CHECK_EQ(info.firstTruncatedId, id3);       /* 同一元素只计一次 */
    tk_free(d);
    /* 占位区域高度：静态文本按字数；maxRows 优先 */
    CHECK_EQ(tk_elem_bounds(t, id1, &r), TK_OK); CHECK(r.top == 847 && r.bottom == 2540);                                    /* 4 个字：row 2..6 */
    CHECK_EQ(tk_elem_bounds(t, id2, &r), TK_OK); CHECK_EQ(r.bottom - r.top, 1270);
    CHECK_EQ(tk_elem_bounds(t, id3, &r), TK_OK); CHECK_EQ(r.bottom - r.top, 847);          /* maxRows=2 -> row 0..2 */
    CHECK_EQ(tk_hit_test(t, 1500, 1900, 0, &h), TK_OK); CHECK_EQ(h.elemId, id1);   /* 点在第 3 个字所在行，命中竖排元素 */
    tk_template_free(t);
}

static void test_truncation_counters(void) {
    TkTemplate *t = new_tpl(); TkFieldSet *f; TkLayoutInfo info; char *d; TkElemDesc td; int32_t tid, e1;
    /* 金额栏只有 7 格，数据 8 个字符 -> 必须被统计为截断 */
    e1 = add_ex(t, TK_ELEM_FIELD, 0, 0, 7, "amount", 0, 0, 0, 0, TK_OVERFLOW_CLIP, TK_ALIGN_RIGHT);
    memset(&td, 0, sizeof td);
    td.type = TK_ELEM_TABLE; td.rows = 2; td.cols = 2; td.rect.left = 0; td.rect.top = 3000; td.rect.right = 400; td.rect.bottom = 4000;
    td.gridPen = 14; td.headerRows = 0; td.repeatRows = 0;
    tk_template_elem_add(t, &td, &tid);
    tk_template_table_set_cell(t, tid, 0, 0, "amount");      /* 列宽 200 < 1 格(254)：avail<1，一个字也放不下，走“列太窄”分支 */
    tk_fields_new(&f);
    tk_fields_set(f, "amount", "13120.80");
    d = dump_of(t, f, NULL, &info); tk_free(d);
    CHECK_EQ(info.truncatedTexts, 2); CHECK_EQ(info.firstTruncatedId, e1);
    tk_fields_set(f, "amount", "420.00");
    d = dump_of(t, f, NULL, &info); tk_free(d);
    CHECK_EQ(info.truncatedTexts, 1);                                           /* 字段栏现在放得下，表格单元格仍放不下 */
    tk_fields_set(f, "amount", "");
    d = dump_of(t, f, NULL, &info); tk_free(d);
    CHECK_EQ(info.truncatedTexts, 0);                                           /* 空值不算截断 */
    tk_fields_free(f); tk_template_free(t);
}

static void test_args_and_determinism(void) {
    TkTemplate *t = new_tpl(); TkFieldSet *f; TkDisplayList *dl = (TkDisplayList *)1; char *a, *b;
    CHECK_EQ(tk_layout(NULL, NULL, NULL, &dl, NULL), TK_E_INVALID_ARG); CHECK(dl == NULL);
    CHECK_EQ(tk_layout(t, NULL, NULL, NULL, NULL), TK_E_INVALID_ARG);
    make_detail_table(t); add_text(t, TK_ELEM_FIELD, 5, 5, 6, "x", TK_ALIGN_CENTER);
    tk_fields_new(&f); tk_fields_set_indexed(f, "items", 0, "name", "n"); tk_fields_set(f, "x", "hello");
    a = dump_of(t, f, NULL, NULL); b = dump_of(t, f, NULL, NULL);
    CHECK(a && b && strcmp(a, b) == 0);
    tk_free(a); tk_free(b); tk_fields_free(f); tk_template_free(t);
}

int main(void) {
    RUN(test_text_basic); RUN(test_missing_and_placeholder); RUN(test_clip_shrink_color);
    RUN(test_default_font_and_meta); RUN(test_order_and_shapes); RUN(test_table_detail);
    RUN(test_table_geometry_edge); RUN(test_builtins); RUN(test_validate); RUN(test_placeholder_text); RUN(test_scale_double_width);
    RUN(test_vertical_text); RUN(test_truncation_counters); RUN(test_args_and_determinism);
    return TEST_REPORT();
}
