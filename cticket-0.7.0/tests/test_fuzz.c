/* 随机压力 / 属性测试：随机模板 + 随机字段（含非法参数、非法 UTF-8、超长串）。
** 不变量：不崩溃不泄漏(ASan)；布局确定；文本框尺寸 = 格数*格宽；光栅尺寸正确；
**         .ctkt 往返后排版不变；文本脚本往返后 .ctkt 逐字节相同。 */
#include <stdlib.h>
#include "../tools/ctkt_script.h"
#include "tk_test.h"

static uint32_t seed = 20261212u;
static uint32_t rnd(uint32_t n) { seed = seed * 1664525u + 1013904223u; return n ? (seed >> 8) % n : 0; }
static int chance(int pct) { return (int)rnd(100) < pct; }

static const char *PATHS[] = { "a", "b", "items[].x", "items[].y", "copy.name", "page.no", "bad[", "", "x.y.z", "items[3].x", "grp[].k" };
static const char *TEXTS[] = { "", "ABC", "hello world", "\xE4\xB8\xAD\xE6\x96\x87\xE6\xB5\x8B\xE8\xAF\x95", "a\xE4\xB8\xAD" "b",
    "\xFF\xFE\xFD", "tab\there", "line\nbreak", "\xEF\xBC\xA1\xEF\xBC\xA2", "12,345.67", "quote\"back\\slash",
    "{a}", "No.{b} {{x}}", "{items[0].x}", "{ bad", "{}", "}}{{", "{copy.name}-{page.no}" };

static void rand_text(char *buf, size_t cap) {
    size_t n = 0, k = rnd(4);
    buf[0] = 0;
    while (k--) { const char *t = TEXTS[rnd(sizeof TEXTS / sizeof *TEXTS)]; size_t l = strlen(t); if (n + l + 1 < cap) { strcpy(buf + n, t); n += l; } }
    if (chance(5)) { size_t i; for (i = 0; i < 300 && n + 2 < cap; i++) buf[n++] = (char)('a' + i % 26); buf[n] = 0; }
}

static TkTemplate *rand_template(void) {
    TkTemplateMeta m; TkTemplate *t; int n, i; char text[400];
    static const int cpis[] = { 10, 12, 17 }, lpis[] = { 6, 8 };
    memset(&m, 0, sizeof m);
    m.name = "fuzz"; m.paperW = (TkUnit)(2000 + rnd(30000)); m.paperH = (TkUnit)(2000 + rnd(40000)); m.copies = (int32_t)(1 + rnd(3));
    m.grid.cpi = (TkCpi)cpis[rnd(3)]; m.grid.lpi = (TkLpi)lpis[rnd(2)]; m.grid.originX = (TkUnit)rnd(1000); m.grid.originY = (TkUnit)rnd(1000);
    m.defaultFont = chance(50) ? "SimSun" : NULL; m.defaultFontHeight = chance(30) ? (TkUnit)(100 + rnd(900)) : 0;
    if (tk_template_new(&m, &t) != TK_OK) return NULL;
    tk_template_set_copy_name(t, 0, "Stub");
    n = (int)rnd(25);
    for (i = 0; i < n; i++) {
        TkElemDesc d; int32_t id = 0; int ty = (int)(1 + rnd(5));
        memset(&d, 0, sizeof d);
        d.type = (TkElemType)ty; d.align = (TkAlign)rnd(3); d.color = chance(10) ? 0xFFFFFF : (chance(10) ? 0x303030 : 0);
        d.fontHeight = chance(30) ? (TkUnit)rnd(800) : 0; d.fontWeight = chance(20) ? 700 : 0; d.fontFace = chance(30) ? "Mono" : NULL;
        rand_text(text, sizeof text);
        if (ty == TK_ELEM_TEXT || ty == TK_ELEM_FIELD) {
            d.text = ty == TK_ELEM_TEXT ? text : PATHS[rnd(sizeof PATHS / sizeof *PATHS)];
            d.row = (int32_t)rnd(40); d.col = (int32_t)rnd(100); d.span = (int32_t)(chance(5) ? 0 : 1 + rnd(30)); d.overflow = (TkOverflow)rnd(2);
            /* 0.2.0 字段：倍宽（偶尔越界，应被拒绝）、竖排、行数上限、占位展开 */
            d.scale = chance(40) ? (int32_t)rnd(6) : 0;
            if (chance(25)) { d.vertical = 1; d.maxRows = chance(50) ? (int32_t)rnd(8) : 0; }
            if (ty == TK_ELEM_TEXT && chance(40)) d.flags = TK_ELEM_F_TEXT_TEMPLATE;
        } else if (ty == TK_ELEM_LINE) {
            d.rect.left = (TkUnit)rnd(20000); d.rect.right = d.rect.left + (TkUnit)rnd(15000); d.rect.top = d.rect.bottom = (TkUnit)rnd(20000);
            if (chance(30)) { d.vertical = 1; d.rect.right = d.rect.left; d.rect.bottom = d.rect.top + (TkUnit)rnd(10000); }
            if (chance(5)) d.rect.bottom += 7;                              /* 斜线 -> 应被拒绝 */
            d.penWidth = (TkUnit)rnd(60);
        } else if (ty == TK_ELEM_TABLE) {
            d.rect.left = (TkUnit)rnd(5000); d.rect.top = (TkUnit)rnd(5000); d.rect.right = d.rect.left + (TkUnit)rnd(20000); d.rect.bottom = d.rect.top + (TkUnit)rnd(15000);
            d.rows = (int32_t)(1 + rnd(8)); d.cols = (int32_t)(1 + rnd(7)); d.rowHeight = chance(50) ? (TkUnit)(300 + rnd(500)) : 0; d.gridPen = (TkUnit)rnd(30);
            d.headerRows = (int32_t)rnd(3); d.repeatRows = (int32_t)rnd(5);
        } else {
            d.rect.left = (TkUnit)rnd(5000); d.rect.top = (TkUnit)rnd(5000); d.rect.right = d.rect.left + (TkUnit)rnd(5000); d.rect.bottom = d.rect.top + (TkUnit)rnd(3000);
        }
        if (tk_template_elem_add(t, &d, &id) != TK_OK) continue;
        if (ty == TK_ELEM_TABLE) {
            int32_t r, c;
            for (c = 0; c < d.cols; c++) if (chance(40)) tk_template_table_set_colwidth(t, id, c, (TkUnit)(500 + rnd(4000)));
            for (r = 0; r < d.rows; r++) for (c = 0; c < d.cols; c++) if (chance(50)) tk_template_table_set_cell(t, id, r, c, PATHS[rnd(sizeof PATHS / sizeof *PATHS)]);
        } else if (ty == TK_ELEM_IMAGE && chance(70)) {
            int32_t w = (int32_t)(1 + rnd(70)), h = (int32_t)(1 + rnd(20)), len = TK_STRIDE_1BPP(w) * h, k; uint8_t *b = (uint8_t *)malloc((size_t)len);
            for (k = 0; k < len; k++) b[k] = (uint8_t)rnd(256);
            tk_template_image_set(t, id, w, h, b, len); free(b);
        }
    }
    return t;
}

static TkFieldSet *rand_fields(void) {
    TkFieldSet *f; int i, n = (int)rnd(30); char v[400];
    tk_fields_new(&f);
    for (i = 0; i < n; i++) {
        rand_text(v, sizeof v);
        if (chance(50)) tk_fields_set_indexed(f, chance(50) ? "items" : "grp", (int32_t)rnd(15), chance(50) ? "x" : (chance(50) ? "y" : "k"), v);
        else tk_fields_set(f, PATHS[rnd(sizeof PATHS / sizeof *PATHS)], v);
    }
    return f;
}

static TkResult trivial_glyph(void *u, const TkOp *op, int32_t dx, int32_t dy, TkBitmap *dst, int32_t x, int32_t y, int32_t w, int32_t h) {
    int32_t i; (void)u; (void)op; (void)dx; (void)dy;
    for (i = 0; i < w && i < 6; i++) if (x + i >= 0 && x + i < dst->width && y >= 0 && y < dst->height)
        dst->bits[(size_t)y * dst->stride + ((x + i) >> 3)] |= (uint8_t)(0x80u >> ((x + i) & 7));
    (void)h;
    return TK_OK;
}

static char *dl_text(const TkDisplayList *dl) { char *s = NULL; tk_dl_dump(dl, &s); return s; }

static void one_iteration(void) {
    TkTemplate *t = rand_template(), *t2 = NULL; TkFieldSet *f = rand_fields(); TkLayoutOptions o; TkLayoutInfo info;
    TkDisplayList *a = NULL, *b = NULL; TkResult r; char *sa, *sb, err[200]; TkTemplateMeta m; int32_t i;
    if (!t) { tk_fields_free(f); return; }
    memset(&o, 0, sizeof o); o.copyIndex = (int32_t)rnd(3); o.pageNo = (int32_t)rnd(3); o.startIndex = (int32_t)rnd(12);
    if (chance(20)) o.flags = TK_LAYOUT_KEEP_PLACEHOLDER;
    tk_template_get_meta(t, &m);

    r = tk_layout(t, f, &o, &a, &info);
    CHECK_EQ(r, TK_OK);
    if (r == TK_OK) {
        r = tk_layout(t, f, &o, &b, NULL); CHECK_EQ(r, TK_OK);
        sa = dl_text(a); sb = dl_text(b); CHECK(sa && sb && strcmp(sa, sb) == 0); tk_free(sa); tk_free(sb);   /* 确定性 */
        for (i = 0; i < tk_dl_count(a); i++) {
            const TkOp *op = tk_dl_op(a, i);
            CHECK(op->box.left <= op->box.right && op->box.top <= op->box.bottom);
            if (op->type == TK_OP_TEXT) {
                CHECK(op->cells >= 1 && op->utf8 && op->utf8[0] && op->cellW >= 1);
                CHECK_EQ(op->box.right - op->box.left, op->cells * op->cellW);
                CHECK_EQ(op->box.bottom - op->box.top, tk_grid_cell_h(&m.grid));
            }
        }
        CHECK(info.missingFields >= 0 && info.detailShown >= 0 && info.detailTotal >= 0);
        CHECK(info.truncatedTexts >= 0 && info.shrunkTexts >= 0 && (info.truncatedTexts == 0) == (info.firstTruncatedId == 0));
        {   /* 光栅：无字形 / 平凡字形；随机 dpi */
            int32_t dpi = (int32_t)(72 + rnd(289)); TkBitmap *bm = NULL; TkGlyphRasterizer g; g.user = NULL; g.draw_text = trivial_glyph;
            r = tk_raster_render(a, dpi, dpi, NULL, &bm); CHECK_EQ(r, TK_OK);
            if (bm) { CHECK_EQ(bm->width, tk_mm_to_px(m.paperW, dpi)); CHECK_EQ(bm->height, tk_mm_to_px(m.paperH, dpi)); tk_bitmap_free(bm); }
            r = tk_raster_render(a, dpi, dpi, &g, &bm); CHECK_EQ(r, TK_OK); tk_bitmap_free(bm);
        }
        {   /* .ctkt 往返后排版不变 */
            void *buf; size_t n; TkDisplayList *c = NULL;
            CHECK_EQ(tk_template_save_mem(t, &buf, &n), TK_OK);
            CHECK_EQ(tk_template_load_mem(buf, n, 0, &t2), TK_OK);
            tk_free(buf);
            if (t2) { CHECK_EQ(tk_layout(t2, f, &o, &c, NULL), TK_OK); sa = dl_text(a); sb = c ? dl_text(c) : NULL; CHECK(sb && strcmp(sa, sb) == 0); tk_free(sa); tk_free(sb); tk_dl_free(c); }
        }
        {   /* 脚本往返：.ctkt 逐字节相同 */
            TkTemplate *t3 = NULL; char *txt = cs_dump_str(t); void *x, *y; size_t nx, ny;
            r = cs_parse(txt, &t3, err, sizeof err);
            if (r != TK_OK) { printf("script parse failed: %s\n", err); tk_t_fails++; }
            else {
                tk_template_save_mem(t, &x, &nx); tk_template_save_mem(t3, &y, &ny);
                CHECK(nx == ny && memcmp(x, y, nx) == 0); tk_free(x); tk_free(y);
            }
            tk_template_free(t3); free(txt);
        }
    }
    tk_dl_free(a); tk_dl_free(b); tk_template_free(t); tk_template_free(t2); tk_fields_free(f);
}

static int iters = 400;
static void test_random(void) { int i; for (i = 0; i < iters; i++) one_iteration(); }

/* ============================== 0.6.1 报表文件变异 ==============================
** 背景：对含报表的 .ctkt 做随机字节变异，曾在 tk_report_* 入口找到 4 处有符号
** 溢出（cell->row + rowSpan > rowCount 回绕成负绕过范围检查，0x7ffffff0 的行号
** 被接受）。入口已加数值上限；这里把变异测试固化：
**   - 逐字节/块改写（含 0x7FFFFFF0/0xFFFFFFF0 这类绕过值），加载要么 TK_OK 要么
**     干净的错误码，绝不崩溃/不触发 UBSan；
**   - 加载成功的一律再跑一次 tk_report_layout（空字段表），报表引擎必须不越界。
*/
static void build_report_template(TkTemplate **out) {
    TkTemplateMeta m; TkElemDesc d; TkTemplate *t = NULL; int32_t rid = 0, i;
    TkRRow r; TkRCell c;
    memset(&m, 0, sizeof m);
    m.name = "fz"; m.paperW = 21000; m.paperH = 29700; m.copies = 1;
    m.grid.cpi = TK_CPI_17; m.grid.lpi = TK_LPI_6;
    memset(&d, 0, sizeof d);
    d.type = TK_ELEM_REPORT;
    d.rect.left = 0; d.rect.top = 3000; d.rect.right = 20500; d.rect.bottom = 28000;
    CHECK_EQ(tk_template_new(&m, &t), TK_OK);
    CHECK_EQ(tk_template_elem_add(t, &d, &rid), TK_OK);
    for (i = 0; i < 6; i++) CHECK_EQ(tk_report_track_add(t, rid, (TkUnit)(2000 + i * 500), NULL), TK_OK);
    memset(&r, 0, sizeof r);
    r.role = TK_ROLE_TITLE; r.height = 900;
    CHECK_EQ(tk_report_row_add(t, rid, &r, NULL), TK_OK);
    r.role = TK_ROLE_PAGE_HEADER; r.height = 400;
    CHECK_EQ(tk_report_row_add(t, rid, &r, NULL), TK_OK);
    r.role = TK_ROLE_DETAIL; r.height = 400;
    CHECK_EQ(tk_report_row_add(t, rid, &r, NULL), TK_OK);
    r.role = TK_ROLE_GROUP_FOOTER; r.height = 450; r.groupLevel = 0;
    CHECK_EQ(tk_report_row_add(t, rid, &r, NULL), TK_OK);
    r.role = TK_ROLE_TOTAL; r.height = 450;
    CHECK_EQ(tk_report_row_add(t, rid, &r, NULL), TK_OK);
    memset(&c, 0, sizeof c);
    c.text = "题头"; c.rowSpan = 1; c.colSpan = 6; c.border = TK_RB_ALL;
    CHECK_EQ(tk_report_cell_add(t, rid, &c), TK_OK);
    memset(&c, 0, sizeof c);
    c.rowSpan = 1; c.colSpan = 1;
    c.text = "{items[].name}"; c.row = 1; c.track = 1;
    CHECK_EQ(tk_report_cell_add(t, rid, &c), TK_OK);
    memset(&c, 0, sizeof c);
    c.rowSpan = 1; c.colSpan = 1;
    c.text = "{items[].amt}"; c.row = 2; c.track = 2;
    CHECK_EQ(tk_report_cell_add(t, rid, &c), TK_OK);
    memset(&c, 0, sizeof c);
    c.text = "小计 {sum:items[].amt}"; c.row = 3; c.track = 3; c.rowSpan = 1; c.colSpan = 2;
    CHECK_EQ(tk_report_cell_add(t, rid, &c), TK_OK);
    memset(&c, 0, sizeof c);
    c.rowSpan = 1; c.colSpan = 1;
    c.text = "{sum:items[].amt}/{sum:items[].net}"; c.row = 4; c.track = 4;
    CHECK_EQ(tk_report_cell_add(t, rid, &c), TK_OK);
    CHECK_EQ(tk_report_set_group(t, rid, 0, "items[].name"), TK_OK);
    *out = t;
}

static void test_report_mutation(void) {
    TkTemplate *t = NULL; void *buf; size_t n, i, k;
    uint32_t sm = seed;                                   /* 独立子序列，别打乱主随机流 */
    build_report_template(&t);
    CHECK_EQ(tk_template_save_mem(t, &buf, &n), TK_OK);
    tk_template_free(t);
    CHECK(n > 64 && n < (32u << 20));
    for (k = 0; k < 600; k++) {
        uint8_t *m = (uint8_t *)malloc(n);
        TkTemplate *lt = NULL; TkResult r;
        int nmut = (int)(1 + (k & 3));
        memcpy(m, buf, n);
        sm = sm * 1664525u + 1013904223u;
        for (i = 0; i < (size_t)nmut; i++) {
            size_t at;
            sm = sm * 1664525u + 1013904223u;
            at = (sm >> 8) % n;
            sm = sm * 1664525u + 1013904223u;
            switch ((sm >> 6) & 3) {                      /* 三类改写：定点绕过值 / 全 0xFF / 随机字节 */
            case 0:                                       /* 4 字节写成 0x7FFFFFF0 / 0xFFFFFFF0 */
                if (at + 4 <= n) { m[at] = 0xF0; m[at+1] = 0xFF; m[at+2] = 0xFF; m[at+3] = (k & 4) ? 0xFF : 0x7F; }
                break;
            case 1:
                m[at] = 0xFF; break;
            default:
                m[at] = (uint8_t)(sm >> 16); break;
            }
        }
        r = tk_template_load_mem(m, n, 0, &lt);
        CHECK(r >= TK_OK && r <= TK_E_TRUNCATED);        /* 合法错误码即可，关键是不崩 */
        if (r == TK_OK && lt) {                           /* 加载成功：报表引擎必须扛住坏数据 */
            TkReportPages *pg = NULL; TkReportInfo info;
            TkFieldSet *fs = NULL;
            memset(&info, 0, sizeof info);
            tk_fields_new(&fs);
            tk_fields_set_indexed(fs, "items", 0, "name", "煤");
            tk_fields_set_indexed(fs, "items", 0, "amt", "1.5");
            tk_fields_set_indexed(fs, "items", 0, "net", "0.5");
            r = tk_report_layout(lt, fs, NULL, &pg, &info);   /* 任何返回码都行，不许崩 */
            CHECK(r >= TK_OK && r <= TK_E_TRUNCATED);
            tk_report_pages_free(pg);
            tk_fields_free(fs);
            tk_template_free(lt);
        }
        free(m);
    }
    tk_free(buf);
}

/* 用法: test_fuzz [seed] [iterations] */
int main(int argc, char **argv) {
    if (argc > 1) seed = (uint32_t)strtoul(argv[1], NULL, 10);
    if (argc > 2) iters = atoi(argv[2]);
    RUN(test_random);
    RUN(test_report_mutation);
    return TEST_REPORT();
}
