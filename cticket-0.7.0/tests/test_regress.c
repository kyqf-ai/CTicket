/* r2 代码审查回归：S1–S9（每条在修复前都能用 ASan/UBSan 或错误返回码复现）。仅用公开 API。
** 注意：输入缓冲区一律按精确长度堆分配，这样越界读才会被 ASan 抓到。 */
#include "cticket.h"
#include "tk_test.h"
#include "frf_report_sample.h"
#include "frf_catstat_sample.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#  include <windows.h>
#else
#  include <iconv.h>
#endif

/* 与 test_frf.c 相同的 GBK->UTF-8 回调（两个 .frf 样本含中文） */
static int32_t gbk_conv(void *user, const char *src, size_t n, char *dst, size_t cap) {
    (void)user;
#ifdef _WIN32
    {
        int wl = MultiByteToWideChar(936, 0, src, (int)n, NULL, 0), ul; wchar_t *w;
        if (wl <= 0) return -1;
        w = (wchar_t *)malloc((size_t)wl * sizeof(wchar_t)); if (!w) return -1;
        MultiByteToWideChar(936, 0, src, (int)n, w, wl);
        ul = WideCharToMultiByte(CP_UTF8, 0, w, wl, dst, dst ? (int)cap : 0, NULL, NULL);
        free(w); return ul > 0 ? ul : -1;
    }
#else
    {
        iconv_t cd = iconv_open("UTF-8", "GBK"); char *in = (char *)src, *o, *buf; size_t inl = n, outl, total;
        if (cd == (iconv_t)-1) return -1;
        outl = n * 4 + 8; buf = (char *)malloc(outl); o = buf;
        if (iconv(cd, &in, &inl, &o, &outl) == (size_t)-1) { free(buf); iconv_close(cd); return -1; }
        iconv_close(cd); total = (size_t)(o - buf);
        if (dst) { if (total + 1 > cap) { free(buf); return -1; } memcpy(dst, buf, total); dst[total] = 0; }
        free(buf); return (int32_t)total;
    }
#endif
}

/* ------------------------------ 报表构建助手 ------------------------------ */
static TkTemplate *mk_report_tpl(int32_t *rid, int ntracks) {
    TkTemplateMeta m; TkElemDesc d; TkTemplate *t = NULL; int i;
    memset(&m, 0, sizeof m);
    m.name = "r"; m.paperW = 21000; m.paperH = 29700; m.copies = 1;
    m.grid.cpi = TK_CPI_17; m.grid.lpi = TK_LPI_6;
    CHECK_EQ(tk_template_new(&m, &t), TK_OK);
    memset(&d, 0, sizeof d);
    d.type = TK_ELEM_REPORT; d.rect.right = 21000;
    CHECK_EQ(tk_template_elem_add(t, &d, rid), TK_OK);
    for (i = 0; i < ntracks; i++) CHECK_EQ(tk_report_track_add(t, *rid, 5000, NULL), TK_OK);
    return t;
}
static void add_row(TkTemplate *t, int32_t rid, TkRowRole role) {
    TkRRow r; memset(&r, 0, sizeof r); r.role = role; r.height = 400;
    CHECK_EQ(tk_report_row_add(t, rid, &r, NULL), TK_OK);
}
static void add_cell(TkTemplate *t, int32_t rid, int r, int tr, const char *txt) {
    TkRCell c; memset(&c, 0, sizeof c);
    c.row = r; c.track = tr; c.rowSpan = 1; c.colSpan = 1; c.text = txt;
    CHECK_EQ(tk_report_cell_add(t, rid, &c), TK_OK);
}

/* S1：合并时锚点文字 > 63 字节曾 strcpy 溢出 64 字节缓冲 */
static void test_s1_merge_long_anchor(void) {
    int32_t rid; TkTemplate *t = mk_report_tpl(&rid, 2);
    char big[301]; TkRCell c;
    memset(big, 'x', 300); big[300] = '\0';
    add_row(t, rid, TK_ROLE_DETAIL);
    add_cell(t, rid, 0, 0, big); add_cell(t, rid, 0, 1, "tail");
    CHECK_EQ(tk_report_merge(t, rid, 0, 0, 0, 1), TK_OK);
    memset(&c, 0, sizeof c);
    CHECK_EQ(tk_report_cell_get(t, rid, 0, 0, &c), TK_OK);
    CHECK(c.text && strlen(c.text) == 305);
    CHECK(c.text && memcmp(c.text, big, 300) == 0);
    CHECK_STR(c.text + 300, " tail");
    tk_template_free(t);
}

/* S2：第 7 位及以上小数曾读 REP_DEC_POW10[-1]，且聚合静默算错（1.1234567 的 avg 曾输出 1.00） */
static void agg_text(const char *v1, const char *v2, char *out, size_t cap) {
    int32_t rid; TkTemplate *t = mk_report_tpl(&rid, 1);
    TkFieldSet *fs = NULL; TkReportPages *pg = NULL; TkReportInfo info; char *dump = NULL, *p;
    out[0] = '\0';
    add_row(t, rid, TK_ROLE_TOTAL);
    add_cell(t, rid, 0, 0, "<{avg:items[].v}|{sum:items[].v}>");
    CHECK_EQ(tk_fields_new(&fs), TK_OK);
    tk_fields_set_indexed(fs, "items", 0, "v", v1);
    tk_fields_set_indexed(fs, "items", 1, "v", v2);
    CHECK_EQ(tk_report_layout(t, fs, NULL, &pg, &info), TK_OK);
    CHECK_EQ(info.badNumbers, 0);
    CHECK_EQ(tk_dl_dump((TkDisplayList *)tk_report_pages_at(pg, 1), &dump), TK_OK);
    p = dump ? strstr(dump, "text=\"") : NULL;
    if (p) { char *q = strchr(p + 6, '"'); if (q) { size_t n = (size_t)(q - (p + 6)); if (n >= cap) n = cap - 1; memcpy(out, p + 6, n); out[n] = '\0'; } }
    tk_free(dump); tk_report_pages_free(pg); tk_fields_free(fs); tk_template_free(t);
}
static void test_s2_decimal_digits(void) {
    char o[64];
    agg_text("1.12", "1.12", o, sizeof o);              CHECK_STR(o, "<1.12|2.24>");
    agg_text("1.1234567", "1.1234567", o, sizeof o);    CHECK_STR(o, "<1.12|2.25>");      /* 修复前 avg=1.00 */
    agg_text("1.12345678901", "1", o, sizeof o);        CHECK_STR(o, "<1.06|2.12>");      /* 远多于 7 位 */
    agg_text("0.0000005", "0.0000004", o, sizeof o);    CHECK_STR(o, "<0.00|0.00>");
}

/* S3：deviceFont 无 NUL 时必须先被 memchr 拦下，不能让 strchr 越过 64 字节缓冲 */
static void test_s3_profile_unterminated(void) {
    TkPrinterProfile *p = (TkPrinterProfile *)malloc(sizeof *p);
    CHECK(p != NULL);
    if (!p) return;
    memset(p, 'A', sizeof *p);                          /* 整个结构体无 NUL：strchr 会冲出堆块 */
    CHECK_EQ(tk_profile_save(p, "regress_s3.ini"), TK_E_INVALID_ARG);
    free(p);
}

/* ------------------------------ FRF（S4 / S5 / S6） ------------------------------ */
static TkResult frf_import_exact(const unsigned char *d, size_t n, TkTemplate **out, TkFrfReport *rep) {
    TkFrfOptions o; unsigned char *hd = (unsigned char *)malloc(n ? n : 1);
    TkResult r;
    memcpy(hd, d, n);
    memset(&o, 0, sizeof o);
    o.name = "r"; o.cpi = TK_CPI_17; o.lpi = TK_LPI_6; o.conv = gbk_conv;   /* 纸张读文件头 */
    r = tk_import_frf(hd, n, &o, out, rep);
    free(hd);                                           /* 精确长度：越界读会被 ASan 报告 */
    return r;
}
static void put32(unsigned char *d, size_t o, int32_t v) { uint32_t u = (uint32_t)v; d[o] = (unsigned char)u; d[o + 1] = (unsigned char)(u >> 8); d[o + 2] = (unsigned char)(u >> 16); d[o + 3] = (unsigned char)(u >> 24); }
static int32_t get32(const unsigned char *d, size_t o) { return (int32_t)((uint32_t)d[o] | ((uint32_t)d[o + 1] << 8) | ((uint32_t)d[o + 2] << 16) | ((uint32_t)d[o + 3] << 24)); }

/* S4：Band 体被截断在 24..42 字节之间时，读条件名长度曾越界 */
static void test_s4_truncated_band(void) {
    /* frf_report_sample：第一个 Band（ReportTitle1）p=95，body=115。截到 body+26 并把它的 next 指到文件尾。 */
    size_t n = 115 + 26, len;
    unsigned char *d = (unsigned char *)malloc(n);
    TkTemplate *t = NULL; TkFrfReport rep;
    memcpy(d, frf_report_sample, n);
    CHECK(memcmp(d + 95 + 8, "ReportTitle1", 12) == 0);
    put32(d, 95 + 2, (int32_t)n);
    for (len = 26; len <= 43; len += 3) {                /* 24..43 字节的各种截断都不得越界 */
        unsigned char *d2 = (unsigned char *)malloc(115 + len);
        memcpy(d2, frf_report_sample, 115 + len);
        put32(d2, 95 + 2, (int32_t)(115 + len));
        (void)frf_import_exact(d2, 115 + len, &t, &rep);
        if (t) { tk_template_free(t); t = NULL; }
        free(d2);
    }
    (void)frf_import_exact(d, n, &t, &rep);
    if (t) tk_template_free(t);
    free(d);
}

/* S5：第一个 band 的第一行行号为 -1 时曾写 rows[-1]（关掉 sanitizer 直接 SIGSEGV） */
static void test_s5_first_row_negative_line(void) {
    size_t n = sizeof frf_report_sample, p = 95;
    unsigned char *d = (unsigned char *)malloc(n);
    TkTemplate *t = NULL; TkFrfReport rep; int memos = 0;
    memcpy(d, frf_report_sample, n);
    while (p + 8 < n && d[p + 1] == 0) {                 /* 沿对象链补丁：memo -> y=-6,dy=2；最靠前的 Band -> y=-1000,dy=0 */
        int32_t nx = get32(d, p + 2); size_t nl = (size_t)d[p + 6] | ((size_t)d[p + 7] << 8), body = p + 8 + nl;
        if (d[p] == 0) { put32(d, body + 7, -6); put32(d, body + 15, 2); memos++; }
        else if (d[p] == 2 && memcmp(d + p + 8, "ReportTitle1", 12) == 0) { put32(d, body + 7, -1000); put32(d, body + 15, 0); }
        if (nx <= (int32_t)p) break;
        p = (size_t)nx;
    }
    CHECK(memos > 0);
    (void)frf_import_exact(d, n, &t, &rep);              /* 不崩即可；结果码不是本条的关注点 */
    if (t) tk_template_free(t);
    free(d);
}

/* S6：3 层分组、条件名各 128 字节：snprintf 返回值累加曾让偏移越过 256 字节栈缓冲 */
static void test_s6_long_group_conditions(void) {
    const unsigned char *s = frf_catstat_sample;
    size_t n = sizeof frf_catstat_sample;
    const size_t P = 539, BODY = 559, NX = 654;          /* GroupHeader1：p / body / 原 next */
    const size_t SLPOS = BODY + 19 + 22, TXT = SLPOS + 2, OLDEND = TXT + 7;   /* 原条件名 7 字节 */
    size_t objLen = NX - P, newObj = (OLDEND - P) + 128 + (NX - OLDEND), k, w, delta;
    unsigned char *d, *obj[3], *dst; size_t pp;
    TkTemplate *t = NULL; TkFrfReport rep;
    CHECK(memcmp(s + P + 8, "GroupHeader1", 12) == 0);
    CHECK(s[SLPOS] == 7 && s[SLPOS + 1] == 0);
    delta = 3 * newObj - objLen;
    d = (unsigned char *)malloc(n + delta);
    memcpy(d, s, P); w = P;
    for (k = 0; k < 3; k++) {                            /* 三个 GroupHeader：名字 1/2/3，y 依次 +30，条件名 "[AAAA…]"（128 字节） */
        unsigned char *o = d + w;
        memcpy(o, s + P, OLDEND - P);
        o[8 + 11] = (unsigned char)('1' + k);
        put32(o, BODY - P + 7, get32(s, BODY + 7) + (int32_t)k * 30);
        o[SLPOS - P] = 128; o[SLPOS - P + 1] = 0;
        o[TXT - P] = '['; memset(o + TXT - P + 1, 'A' + (int)k, 126); o[TXT - P + 127] = ']';
        memcpy(o + (OLDEND - P) + 128 - 7 + 7, s + OLDEND, NX - OLDEND);
        put32(o, 2, (int32_t)(w + newObj));
        w += newObj;
    }
    memcpy(d + w, s + NX, n - NX);
    obj[0] = obj[1] = obj[2] = NULL; (void)obj; (void)dst;
    for (pp = w; pp + 8 < n + delta && d[pp + 1] == 0; ) {   /* 其后的对象 next 整体平移 */
        int32_t nx = get32(d, pp + 2);
        put32(d, pp + 2, nx + (int32_t)delta);
        pp = (size_t)(nx + (int32_t)delta);
    }
    (void)frf_import_exact(d, n + delta, &t, &rep);      /* 修复前：stack-buffer-overflow */
    if (t) {
        CHECK(rep.warnCount > 0);                        /* 分组条件提示仍应产出（被截断也可） */
        tk_template_free(t);
    }
    free(d);
}

/* M14：FormatFloat 除式右侧无法解析时，告警里引用的原文曾因偏移加了两次而是乱码（并可能越界读） */
static void test_m14_formatfloat_bad_right(void) {
    size_t n = sizeof frf_catstat_sample, i, ff = 0, j = 0;
    unsigned char *d = (unsigned char *)malloc(n);
    TkTemplate *t = NULL; TkFrfReport rep;
    memcpy(d, frf_catstat_sample, n);
    for (i = 0; i + 11 < n; i++) if (memcmp(d + i, "FormatFloat", 11) == 0) { ff = i; break; }
    CHECK(ff > 0);
    for (i = ff; i + 6 < n; i++) if (memcmp(d + i, "/[SUM(", 6) == 0) { j = i; break; }
    CHECK(j > 0);
    if (ff && j) d[j + 2] = 'X';                                  /* 右侧 SUM( -> XUM(：agg_head 失败 */
    CHECK_EQ(frf_import_exact(d, n, &t, &rep), TK_OK);
    CHECK(strstr(rep.warnings, "XUM(") != NULL);                  /* 告警如实引用右侧原文 */
    if (t) tk_template_free(t);
    free(d);
}

/* ------------------------------ S7：.ctkt 里的超大图像宽度 ------------------------------ */
static void test_s7_huge_image_width(void) {
    TkTemplate *t = NULL, *lt = NULL; TkTemplateMeta m; TkElemDesc d; int32_t id = 0;
    const uint8_t bits[4] = { 0xFF, 0, 0, 0 };
    void *buf = NULL; size_t len = 0, i, hit = 0;
    unsigned char pat[12] = { 8,0,0,0, 1,0,0,0, 4,0,0,0 };      /* iw=8, ih=1, bitsLen=4（小端） */
    memset(&m, 0, sizeof m); m.name = "i"; m.paperW = 10000; m.paperH = 10000; m.copies = 1;
    m.grid.cpi = TK_CPI_17; m.grid.lpi = TK_LPI_6;
    CHECK_EQ(tk_template_new(&m, &t), TK_OK);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_IMAGE; d.rect.right = 800; d.rect.bottom = 800;
    CHECK_EQ(tk_template_elem_add(t, &d, &id), TK_OK);
    CHECK_EQ(tk_template_image_set(t, id, 8, 1, bits, 4), TK_OK);
    /* 公开 API：宽度接近 INT32_MAX 必须按 TK_E_LIMIT 拒绝，而不是在 w+31 上有符号溢出 */
    CHECK_EQ(tk_template_image_set(t, id, INT32_MAX, 1, bits, 4), TK_E_LIMIT);
    CHECK_EQ(tk_template_image_set(t, id, INT32_MAX - 20, 1, bits, 4), TK_E_LIMIT);
    CHECK_EQ(tk_template_image_set(t, id, 1, INT32_MAX, bits, 4), TK_E_LIMIT);
    CHECK_EQ(tk_template_save_mem(t, &buf, &len), TK_OK);
    for (i = 0; i + sizeof pat <= len; i++)
        if (memcmp((unsigned char *)buf + i, pat, sizeof pat) == 0) { hit++; put32((unsigned char *)buf, i, 0x7FFFFFF0); }
    CHECK_EQ(hit, 1);
    lt = NULL;
    CHECK_EQ(tk_template_load_mem(buf, len, 0, &lt), TK_E_FORMAT);   /* 文件边界处拒绝 */
    CHECK(lt == NULL);
    tk_free(buf); tk_template_free(t);
}

/* ------------------------------ S8：同一单元格内多个 token ------------------------------ */
static TkResult layout_cell(const char *txt) {
    int32_t rid; TkTemplate *t = mk_report_tpl(&rid, 1);
    TkFieldSet *fs = NULL; TkReportPages *pg = NULL; TkReportInfo info; TkResult r; int i;
    add_row(t, rid, TK_ROLE_DETAIL); add_cell(t, rid, 0, 0, txt);
    CHECK_EQ(tk_fields_new(&fs), TK_OK);
    for (i = 0; i < 2; i++) tk_fields_set_indexed(fs, "b", i, "y", "Y");
    tk_fields_set(fs, "a", "A");
    r = tk_report_layout(t, fs, NULL, &pg, &info);
    if (pg) tk_report_pages_free(pg);
    tk_fields_free(fs); tk_template_free(t);
    return r;
}
static void test_s8_multi_token_cell(void) {
    CHECK_EQ(layout_cell("{b[].y}{a}"), TK_OK);
    CHECK_EQ(layout_cell("{a}{b[].y}"), TK_OK);            /* 修复前 TK_E_FORMAT：{a} 的路径一路延伸到了单元格末尾 */
    CHECK_EQ(layout_cell("{a} {b[].y}"), TK_OK);
    CHECK_EQ(layout_cell("{a}|{b[].y}|{a}"), TK_OK);
    CHECK_EQ(layout_cell("{a}{a}"), TK_OK);
}

/* ------------------------------ S9：粘贴部分失败不得当成功 ------------------------------ */
static void test_s9_paste_partial_failure(void) {
    TkTemplate *t = NULL; TkTemplateMeta m; TkElemDesc d; TkEd *e = NULL;
    int32_t tid = 0, rid = 0, before, undoBefore;
    TkResult r;
    memset(&m, 0, sizeof m); m.name = "p"; m.paperW = 21000; m.paperH = 29700; m.copies = 1;
    m.grid.cpi = TK_CPI_17; m.grid.lpi = TK_LPI_6;
    CHECK_EQ(tk_template_new(&m, &t), TK_OK);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_TEXT; d.text = "hello"; d.row = 1; d.col = 1; d.span = 5;
    CHECK_EQ(tk_template_elem_add(t, &d, &tid), TK_OK);          /* 文字在前：粘贴时先成功 */
    memset(&d, 0, sizeof d); d.type = TK_ELEM_REPORT; d.rect.right = 21000;
    CHECK_EQ(tk_template_elem_add(t, &d, &rid), TK_OK);          /* 报表在后：目标里已有报表 -> 粘贴它会失败 */
    CHECK_EQ(tked_new(t, NULL, &e), TK_OK);
    CHECK_EQ(tked_select(e, tid, 0), TK_OK);
    CHECK_EQ(tked_select(e, rid, 1), TK_OK);
    CHECK_EQ(tked_copy_sel(e), TK_OK);
    before = tk_template_elem_count(tked_template_const(e));
    undoBefore = tked_can_undo(e);
    r = tked_paste(e);
    CHECK(r != TK_OK);                                           /* 修复前：返回 TK_OK，只粘了文字，报表悄悄丢失 */
    CHECK_EQ(tk_template_elem_count(tked_template_const(e)), before);   /* 整次回退 */
    CHECK_EQ(tked_can_undo(e), undoBefore);                      /* 失败的粘贴不进撤销栈 */
    CHECK(strstr(tked_status(e), "已粘贴 ") == NULL);             /* 状态栏不能说“已粘贴 N 个” */
    tked_free(e); tk_template_free(t);
}

int main(void) {
    RUN(test_s1_merge_long_anchor);
    RUN(test_s2_decimal_digits);
    RUN(test_s3_profile_unterminated);
    RUN(test_s4_truncated_band);
    RUN(test_s5_first_row_negative_line);
    RUN(test_s6_long_group_conditions);
    RUN(test_m14_formatfloat_bad_right);
    RUN(test_s7_huge_image_width);
    RUN(test_s8_multi_token_cell);
    RUN(test_s9_paste_partial_failure);
    return TEST_REPORT();
}
