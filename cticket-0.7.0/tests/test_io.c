/* tk_io 测试：往返、格式锁定、版本/未知块、截断与随机破坏（配合 ASan）。 */
#include <stdlib.h>
#include <stdio.h>
#include "cticket.h"
#include "tk_test.h"

static TkTemplate *build(void) {
    TkTemplate *t; TkTemplateMeta m; TkElemDesc d; int32_t id; uint8_t px[8] = {0xAA, 0, 0, 0, 0x55, 0, 0, 0}; TkFieldDecl fd;
    memset(&m, 0, sizeof m);
    m.name = "\xE5\x8F\x91\xE8\xB4\xA7\xE5\x8D\x95"; m.paperW = 24130; m.paperH = 13970; m.copies = 3;   /* 发货单 */
    m.grid.cpi = TK_CPI_12; m.grid.lpi = TK_LPI_8; m.grid.originX = 300; m.grid.originY = 200;
    m.defaultFont = "SimSun"; m.defaultFontHeight = 370;
    tk_template_new(&m, &t);
    tk_template_set_copy_name(t, 0, "Stub"); tk_template_set_copy_name(t, 2, "Cust");
    memset(&fd, 0, sizeof fd); fd.name = "customer"; fd.sample = "Zhang"; fd.desc = "客户"; tk_template_decl_add(t, &fd);
    fd.name = "total"; fd.sample = NULL; fd.desc = NULL; tk_template_decl_add(t, &fd);

    memset(&d, 0, sizeof d); d.type = TK_ELEM_TEXT; d.text = "Hello"; d.row = 1; d.col = 2; d.span = 9; d.align = TK_ALIGN_CENTER;
    d.fontFace = "Mono"; d.fontWeight = 700; d.fontHeight = 400; d.color = 0x101010; d.overflow = TK_OVERFLOW_SHRINK;
    tk_template_elem_add(t, &d, NULL);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_FIELD; d.text = "copy.name"; d.row = 0; d.col = 0; d.span = 12;
    tk_template_elem_add(t, &d, NULL);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_LINE; d.rect.left = 100; d.rect.right = 5000; d.rect.top = d.rect.bottom = 900; d.penWidth = 14;
    tk_template_elem_add(t, &d, NULL);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_TABLE; d.rect.left = 500; d.rect.top = 2000; d.rect.right = 9000; d.rect.bottom = 99999;
    d.rows = 4; d.cols = 3; d.rowHeight = 500; d.gridPen = 14; d.headerRows = 1; d.repeatRows = 3; d.align = TK_ALIGN_RIGHT;
    tk_template_elem_add(t, &d, &id);
    tk_template_table_set_colwidth(t, id, 0, 2000);
    tk_template_table_set_cell(t, id, 1, 0, "items[].name"); tk_template_table_set_cell(t, id, 1, 2, "items[].qty");
    tk_template_table_set_cell(t, id, 0, 1, "title");
    memset(&d, 0, sizeof d); d.type = TK_ELEM_IMAGE; d.rect.right = 800; d.rect.bottom = 200;
    tk_template_elem_add(t, &d, &id); tk_template_image_set(t, id, 8, 2, px, 8);
    return t;
}
static TkFieldSet *fields(void) {
    TkFieldSet *f; tk_fields_new(&f);
    tk_fields_set(f, "customer", "Zhang"); tk_fields_set(f, "title", "T");
    tk_fields_set_indexed(f, "items", 0, "name", "apple"); tk_fields_set_indexed(f, "items", 0, "qty", "3");
    tk_fields_set_indexed(f, "items", 1, "name", "pear");  tk_fields_set_indexed(f, "items", 1, "qty", "12");
    return f;
}
static char *layout_dump(const TkTemplate *t, const TkFieldSet *f) {
    TkDisplayList *dl; char *s = NULL; TkLayoutOptions o; memset(&o, 0, sizeof o); o.copyIndex = 3;
    CHECK_EQ(tk_layout(t, f, &o, &dl, NULL), TK_OK);
    tk_dl_dump(dl, &s); tk_dl_free(dl); return s;
}

static void test_roundtrip(void) {
    TkTemplate *a = build(), *b = NULL, *c = NULL; TkFieldSet *f = fields();
    void *d1, *d2; size_t n1, n2; char *s1, *s2; TkTemplateMeta m;
    CHECK_EQ(tk_template_save_mem(a, &d1, &n1), TK_OK);
    CHECK_EQ(tk_template_load_mem(d1, n1, 0, &b), TK_OK);
    CHECK_EQ(tk_template_save_mem(b, &d2, &n2), TK_OK);
    CHECK(n1 == n2 && memcmp(d1, d2, n1) == 0);                          /* 保存是幂等的 */
    s1 = layout_dump(a, f); s2 = layout_dump(b, f);
    CHECK(s1 && s2 && strcmp(s1, s2) == 0);                              /* 往返后排版完全一致 */
    CHECK(strstr(s1, "text=\"Cust\"") != NULL && strstr(s1, "apple") != NULL);
    tk_free(s1); tk_free(s2);
    tk_template_get_meta(b, &m); CHECK_STR(m.name, "\xE5\x8F\x91\xE8\xB4\xA7\xE5\x8D\x95"); CHECK_EQ(m.copies, 3);
    CHECK_STR(tk_template_copy_name(b, 2), "Cust"); CHECK(tk_template_copy_name(b, 1) == NULL);
    CHECK_EQ(tk_template_decl_count(b), 2); CHECK_EQ(tk_template_elem_count(b), 5);
    /* 格式锁定：魔数、版本、首块、末块 */
    CHECK(memcmp(d1, "CTKT\x02\x00\x00\x00" "META", 12) == 0);   /* 0.6.1：无报表元素写 CTKT v2，0.5.x 旧宿主可读 */
    CHECK(memcmp((uint8_t *)d1 + n1 - 8, "END \x00\x00\x00\x00", 8) == 0);
    tk_free(d1); tk_free(d2);
    /* 文件接口 */
    CHECK_EQ(tk_template_save(a, "cticket_test.ctkt"), TK_OK);
    CHECK_EQ(tk_template_save(a, "cticket_test.ctkt"), TK_OK);            /* 覆盖已有文件 */
    CHECK_EQ(tk_template_load("cticket_test.ctkt", 0, &c), TK_OK); CHECK_EQ(tk_template_elem_count(c), 5);
    remove("cticket_test.ctkt");
    tk_template_free(c); c = (TkTemplate *)1;                              /* 失败时 out 必须被置 NULL（约定 C1） */
    CHECK_EQ(tk_template_load("no_such_file.ctkt", 0, &c), TK_E_IO); CHECK(c == NULL);
    tk_template_free(a); tk_template_free(b); tk_fields_free(f);
}
static void test_version_and_unknown(void) {
    TkTemplate *a = build(), *b = NULL; void *d; size_t n; uint8_t *mod; size_t i;
    TkElemDesc d0;
    memset(&d0, 0, sizeof d0); d0.type = TK_ELEM_REPORT;               /* 0.6.1：带报表 -> 存 CTK3 v3 */
    d0.rect.right = 20000; d0.rect.bottom = 28000;
    CHECK_EQ(tk_template_elem_add(a, &d0, NULL), TK_OK);
    tk_template_save_mem(a, &d, &n);
    CHECK(memcmp(d, "CTK3\x03\x00\x00\x00", 8) == 0);
    mod = (uint8_t *)malloc(n + 11);
    memcpy(mod, d, n);
    mod[4] = 4;                                                           /* 比当前(3)更新的版本 */
    CHECK_EQ(tk_template_load_mem(mod, n, 0, &b), TK_E_VERSION); CHECK(b == NULL);
    CHECK_EQ(tk_template_load_mem(mod, n, TK_IO_ALLOW_NEWER, &b), TK_OK); tk_template_free(b); b = NULL;
    mod[4] = 0;                                                           /* 版本 0 非法 */
    CHECK_EQ(tk_template_load_mem(mod, n, 0, &b), TK_E_FORMAT);
    mod[4] = 2;                                                           /* CTK3 配 v2 版本号：魔数与版本必须匹配 */
    CHECK_EQ(tk_template_load_mem(mod, n, 0, &b), TK_E_FORMAT); CHECK(b == NULL);
    mod[4] = 3;
    memcpy(mod, "CTKT", 4);                                               /* CTKT 配 v3 版本号：同样拒绝 */
    CHECK_EQ(tk_template_load_mem(mod, n, 0, &b), TK_E_FORMAT); CHECK(b == NULL);
    memcpy(mod, "CTK3", 4);
    /* 在 END 前插入未知块 "ZZZZ" len=3 */
    memcpy(mod, d, n - 8);
    memcpy(mod + n - 8, "ZZZZ\x03\x00\x00\x00" "abc", 11);
    memcpy(mod + n + 3, (uint8_t *)d + n - 8, 8);
    CHECK_EQ(tk_template_load_mem(mod, n + 11, 0, &b), TK_OK); CHECK_EQ(tk_template_elem_count(b), 6);
    tk_template_free(b); b = NULL;
    /* 魔数错误 / 太短 / NULL */
    mod[0] = 'X'; CHECK_EQ(tk_template_load_mem(mod, n, 0, &b), TK_E_FORMAT);
    CHECK_EQ(tk_template_load_mem(mod, 4, 0, &b), TK_E_FORMAT);
    CHECK_EQ(tk_template_load_mem(NULL, 10, 0, &b), TK_E_INVALID_ARG);
    (void)i;
    free(mod); tk_free(d); tk_template_free(a);
}
/* ---- v2：TEXT/FIELD 的 scale / vertical / maxRows / flags 往返；v1 文件（无尾部）仍可读 ---- */
static void test_v2_fields_roundtrip(void) {
    TkTemplate *a, *b = NULL; TkElemDesc d, g; void *d1, *d2; size_t n1, n2; int32_t id1, id2;
    tk_template_new(NULL, &a);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_TEXT; d.text = "{no}"; d.row = 1; d.col = 2; d.span = 10; d.span = 10;
    d.scale = 2; d.flags = TK_ELEM_F_TEXT_TEMPLATE;
    CHECK_EQ(tk_template_elem_add(a, &d, &id1), TK_OK);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_FIELD; d.text = "memo"; d.row = 3; d.col = 0; d.span = 2;
    d.vertical = 1; d.maxRows = 7; d.scale = 3;
    CHECK_EQ(tk_template_elem_add(a, &d, &id2), TK_OK);
    CHECK_EQ(tk_template_save_mem(a, &d1, &n1), TK_OK);
    CHECK_EQ(tk_template_load_mem(d1, n1, 0, &b), TK_OK);
    CHECK_EQ(tk_template_elem_at(b, 0, &g), TK_OK);
    CHECK(g.scale == 2 && g.flags == TK_ELEM_F_TEXT_TEMPLATE && g.vertical == 0 && g.maxRows == 0);
    CHECK_EQ(tk_template_elem_at(b, 1, &g), TK_OK);
    CHECK(g.scale == 3 && g.vertical == 1 && g.maxRows == 7 && g.flags == 0);
    CHECK_EQ(tk_template_save_mem(b, &d2, &n2), TK_OK);
    CHECK(n1 == n2 && memcmp(d1, d2, n1) == 0);
    tk_free(d1); tk_free(d2); tk_template_free(a); tk_template_free(b);
}

typedef struct { uint8_t *p; size_t n; } Raw;
static void raw_put(Raw *r, const void *s, size_t n) { r->p = (uint8_t *)realloc(r->p, r->n + n); memcpy(r->p + r->n, s, n); r->n += n; }
static void raw_i32(Raw *r, uint32_t v) { uint8_t t[4]; t[0] = (uint8_t)v; t[1] = (uint8_t)(v >> 8); t[2] = (uint8_t)(v >> 16); t[3] = (uint8_t)(v >> 24); raw_put(r, t, 4); }
static void raw_str(Raw *r, const char *s) { raw_i32(r, (uint32_t)strlen(s)); raw_put(r, s, strlen(s)); }
static void raw_chunk(Raw *r, const char *tag, const Raw *body) { raw_put(r, tag, 4); raw_i32(r, (uint32_t)body->n); if (body->n) raw_put(r, body->p, body->n); }

/* 手工拼一个 0.1.x 写出的 v1 文件：TEXT 元素块在 overflow 后立即结束。 */
static void test_v1_file_compat(void) {
    Raw f = {0, 0}, meta = {0, 0}, elem = {0, 0}, end = {0, 0};
    TkTemplate *t = NULL; TkElemDesc g; TkResult r;
    raw_put(&f, "CTKT\x01\x00\x00\x00", 8);
    raw_str(&meta, "old"); raw_i32(&meta, 24130); raw_i32(&meta, 13970); raw_i32(&meta, 1); raw_i32(&meta, 10); raw_i32(&meta, 6);
    raw_i32(&meta, 0); raw_i32(&meta, 0); raw_str(&meta, ""); raw_i32(&meta, 0);
    raw_chunk(&f, "META", &meta);
    raw_i32(&elem, TK_ELEM_TEXT); raw_str(&elem, "{keep}"); raw_str(&elem, ""); raw_i32(&elem, 0); raw_i32(&elem, 0); raw_i32(&elem, 0); raw_i32(&elem, 0);
    raw_i32(&elem, 2); raw_i32(&elem, 5); raw_i32(&elem, 8); raw_i32(&elem, 0);
    raw_chunk(&f, "ELEM", &elem);
    raw_chunk(&f, "END ", &end);
    r = tk_template_load_mem(f.p, f.n, 0, &t);
    CHECK_EQ(r, TK_OK);
    if (r == TK_OK) {
        CHECK_EQ(tk_template_elem_at(t, 0, &g), TK_OK);
        CHECK(g.row == 2 && g.col == 5 && g.span == 8);
        CHECK(g.scale == 0 && g.vertical == 0 && g.maxRows == 0 && g.flags == 0);   /* v1：新字段全 0，行为不变 */
        CHECK_STR(g.text, "{keep}");                                                   /* 花括号仍是字面文字 */
    }
    tk_template_free(t); free(f.p); free(meta.p); free(elem.p);
}

static void test_truncation(void) {                                       /* 任何真前缀都必须失败且不崩溃 */
    TkTemplate *a = build(), *b; void *d; size_t n, k; int bad = 0;
    tk_template_save_mem(a, &d, &n);
    for (k = 0; k < n; k++) {
        b = (TkTemplate *)1;
        if (tk_template_load_mem(d, k, 0, &b) == TK_OK) bad++;
        if (b != NULL) bad++;
    }
    CHECK_EQ(bad, 0);
    tk_free(d); tk_template_free(a);
}
static void test_corruption_fuzz(void) {                                  /* 随机破坏：不得崩溃/泄漏/越界（结果不限） */
    TkTemplate *a = build(), *b; void *d; size_t n; uint8_t *m; uint32_t seed = 12345; int it, ok = 0, fail = 0;
    tk_template_save_mem(a, &d, &n);
    m = (uint8_t *)malloc(n);
    for (it = 0; it < 4000; it++) {
        int flips = 1 + (int)(seed % 4), j;
        memcpy(m, d, n);
        for (j = 0; j < flips; j++) {
            seed = seed * 1664525u + 1013904223u; { size_t pos = (seed >> 8) % n;
            seed = seed * 1664525u + 1013904223u; m[pos] = (uint8_t)(seed >> 16); }
        }
        b = NULL;
        if (tk_template_load_mem(m, n, TK_IO_ALLOW_NEWER, &b) == TK_OK) { ok++; tk_template_free(b); } else { fail++; CHECK(b == NULL); }
    }
    CHECK(ok + fail == 4000); CHECK(fail > 0);
    free(m); tk_free(d); tk_template_free(a);
}
static void test_empty_template(void) {
    TkTemplate *a, *b = NULL; void *d; size_t n;
    tk_template_new(NULL, &a);
    CHECK_EQ(tk_template_save_mem(a, &d, &n), TK_OK);
    CHECK_EQ(tk_template_load_mem(d, n, 0, &b), TK_OK); CHECK_EQ(tk_template_elem_count(b), 0);
    tk_free(d);
    CHECK_EQ(tk_template_save_mem(NULL, &d, &n), TK_E_INVALID_ARG); CHECK(d == NULL && n == 0);
    tk_template_free(a); tk_template_free(b);
}

int main(void) {
    RUN(test_roundtrip); RUN(test_version_and_unknown); RUN(test_v2_fields_roundtrip); RUN(test_v1_file_compat); RUN(test_truncation);
    RUN(test_corruption_fuzz); RUN(test_empty_template);
    return TEST_REPORT();
}
