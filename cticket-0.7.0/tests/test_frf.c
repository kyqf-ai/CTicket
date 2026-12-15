/* FastReport 2.x (.frf) 导入器。夹具 = 真实的"出厂磅单.frf"与两个带 Band 报表。仅用公开 API。 */
#include "cticket.h"
#include "tk_test.h"
#include "frf_sample.h"
#include "frf_report_sample.h"
#include "frf_catstat_sample.h"
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#  include <windows.h>
#else
#  include <iconv.h>
#endif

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

static const TkFrfVar VARS[] = {
    { "磅单标题", "title", "出厂磅单", 0, NULL }, { "单号", "id", "1", 0, NULL }, { "日期时间", "datetime", "", 0, NULL }, { "单位", "unit", "", 0, NULL },
    { "发货单位", "sender", "", 0, NULL }, { "收货单位", "receiver", "", 0, NULL }, { "货物名称", "goods", "", 0, NULL }, { "承运单位", "carrier", "", 0, NULL },
    { "车号", "plate", "", 0, NULL }, { "毛重", "gross", "", 1, NULL }, { "皮重", "tare", "", 1, NULL }, { "扣重", "deduct", "", 1, NULL }, { "净重", "net", "", 1, NULL },
    { "单价", "price", "", 1, NULL }, { "金额", "amount", "", 1, NULL }, { "进出", "dir", "", 0, NULL }, { "司磅员", "op", "", 0, NULL }, { "驾驶员", "driver", "", 0, NULL },
    { "备注", "remark", "", 0, NULL }
};
#define NVARS ((int32_t)(sizeof VARS / sizeof VARS[0]))

/* 带 Band 报表的变量表：页面变量 + 数据集字段（名称 = "数据集.字段"，去引号归一化后匹配） */
static const TkFrfVar RVARS[] = {
    { "标题", "title", "货物分类统计表", 0, NULL },
    { "DateTime1", "dt1", "2025-01-01", 0, NULL },
    { "DateTime2", "dt2", "2025-01-31", 0, NULL },
    { "制表人", "maker", "张三", 0, NULL },
    { "Date", "date", "2025-02-01", 0, NULL },
    { "Time", "time", "10:00", 0, NULL },
    { "字段1", "f1", "全部", 0, NULL }, { "字段2", "f2", "", 0, NULL },
    { "字段3", "f3", "", 0, NULL }, { "字段4", "f4", "", 0, NULL },
    { "分类名1", "gname1", "货物名称", 0, NULL },
    { "分类名2", "gname2", "规格型号", 0, NULL },
    { "DataModule1.chengzhongjiluchaxun_ADODataSet.毛重", "items[].gross", "12.34", 1, "%.2f" },
    { "DataModule1.chengzhongjiluchaxun_ADODataSet.皮重", "items[].tare", "8.00", 1, "%.2f" },
    { "DataModule1.chengzhongjiluchaxun_ADODataSet.扣重", "items[].ded", "0.00", 1, "%.2f" },
    { "DataModule1.chengzhongjiluchaxun_ADODataSet.净重", "items[].net", "4.34", 1, "%.2f" },
    { "DataModule1.chengzhongjiluchaxun_ADODataSet.金额", "items[].amt", "100.00", 1, "%.2f" },
    { "DataModule1.chengzhongjiluchaxun_ADODataSet.货物名称", "items[].name", "煤", 0, NULL },
    { "DataModule1.chengzhongjiluchaxun_ADODataSet.规格型号", "items[].spec", "块煤", 0, NULL },
    { "DataModule1.chengzhongjiluchaxun_ADODataSet.单号", "items[].id", "20250101001", 0, NULL },
    { "DataModule1.chengzhongjiluchaxun_ADODataSet.车号", "items[].plate", "及A12345", 0, NULL },
    { "DataModule1.chengzhongjiluchaxun_ADODataSet.发货单位", "items[].sender", "甲公司", 0, NULL },
    { "DataModule1.chengzhongjiluchaxun_ADODataSet.收货单位", "items[].receiver", "乙公司", 0, NULL },
    { "DataModule1.chengzhongjiluchaxun_ADODataSet.司磅员", "items[].op", "张三", 0, NULL },
    { "DataModule1.chengzhongjiluchaxun_ADODataSet.日期时间", "items[].dt", "2025-01-01 08:00", 0, NULL },
    { "DataModule1.pizhongku_ADODataSet.车号", "tares[].plate", "P01", 0, NULL },
    { "DataModule1.pizhongku_ADODataSet.皮重", "tares[].tare", "8.50", 1, "%.2f" },
    { "DataModule1.pizhongku_ADODataSet.司磅员", "tares[].op", "李四", 0, NULL },
    { "DataModule1.pizhongku_ADODataSet.日期时间", "tares[].dt", "2025-01-02 09:00", 0, NULL },
    { "DataModule1.pizhongku_ADODataSet.备注", "tares[].note", "", 0, NULL }
};
#define NRVARS ((int32_t)(sizeof RVARS / sizeof RVARS[0]))

static void opts(TkFrfOptions *o, int cpi) {
    memset(o, 0, sizeof *o);
    o->name = "出厂磅单"; o->paperW = TK_MM(190); o->paperH = TK_MM(90); o->cpi = (TkCpi)cpi; o->lpi = TK_LPI_6;
    o->vars = VARS; o->varCount = NVARS; o->conv = gbk_conv;
}

/* 带 Band 报表选项：纸张 auto（读文件头）+ 报表变量表 */
static void ropts(TkFrfOptions *o) {
    memset(o, 0, sizeof *o);
    o->name = "报表"; o->paperW = 0; o->paperH = 0; o->cpi = TK_CPI_17; o->lpi = TK_LPI_6;
    o->vars = RVARS; o->varCount = NRVARS; o->conv = gbk_conv;
}

static int32_t find_text(const TkTemplate *t, const char *text, TkElemDesc *out) {
    int32_t i, n = tk_template_elem_count(t);
    for (i = 0; i < n; i++) {
        TkElemDesc d;
        if (tk_template_elem_at(t, i, &d) == TK_OK && (d.type == TK_ELEM_TEXT || d.type == TK_ELEM_FIELD) && d.text && strcmp(d.text, text) == 0) { if (out) *out = d; return d.id; }
    }
    return 0;
}

static void test_counts_and_content(void) {
    TkFrfOptions o; TkFrfReport *rep = (TkFrfReport *)calloc(1, sizeof *rep); TkTemplate *t = NULL; TkElemDesc d; int32_t i, n, nl = 0, nt = 0, nf = 0, nv = 0;
    opts(&o, 17);
    CHECK_EQ(tk_import_frf(frf_sample, sizeof frf_sample, &o, &t, rep), TK_OK);
    CHECK(t != NULL);
    CHECK_EQ(rep->memos, 39); CHECK_EQ(rep->lines, 18);
    CHECK_EQ(rep->imported, 55); CHECK_EQ(rep->skipped, 2);          /* 纸外的 Line5 + 空文字框 Memo34 */
    CHECK(strstr(rep->warnings, "Line5") != NULL);
    CHECK_EQ(rep->warnCount, 1);
    n = tk_template_elem_count(t); CHECK_EQ(n, 55);
    for (i = 0; i < n; i++) {
        tk_template_elem_at(t, i, &d);
        if (d.type == TK_ELEM_LINE) nl++; else if (d.type == TK_ELEM_TEXT) { nt++; if (d.vertical) nv++; } else if (d.type == TK_ELEM_FIELD) nf++;
    }
    CHECK_EQ(nl, 17); CHECK_EQ(nv, 2); CHECK_EQ(nt + nf, 38);
    CHECK_EQ(tk_template_decl_count(t), NVARS);
    /* 标题：整框只含 [磅单标题] -> FIELD，居中，倍宽 2 */
    CHECK(find_text(t, "title", &d) != 0);
    CHECK_EQ(d.type, TK_ELEM_FIELD); CHECK_EQ(d.align, TK_ALIGN_CENTER); CHECK_EQ(d.scale, 2); CHECK(d.fontHeight > 0);
    /* 静态文字与变量混合 -> TEXT + 占位 */
    CHECK(find_text(t, "单号：{id}", &d) != 0);
    CHECK_EQ(d.type, TK_ELEM_TEXT); CHECK(d.flags & TK_ELEM_F_TEXT_TEMPLATE);
    CHECK(find_text(t, "日期：{datetime}", &d) != 0);
    CHECK(find_text(t, "单位：{unit}", &d) != 0);
    /* 纯静态标签，以及原文里的 "4轴" */
    CHECK(find_text(t, "发货单位", &d) != 0); CHECK_EQ(d.type, TK_ELEM_TEXT); CHECK(!(d.flags & TK_ELEM_F_TEXT_TEMPLATE));
    CHECK(find_text(t, "4轴", &d) != 0);
    /* 数值变量压缩、非数值截断 */
    CHECK(find_text(t, "amount", &d) != 0); CHECK_EQ(d.type, TK_ELEM_FIELD); CHECK_EQ(d.overflow, TK_OVERFLOW_SHRINK);
    CHECK(find_text(t, "net", &d) != 0);    CHECK_EQ(d.overflow, TK_OVERFLOW_SHRINK);
    CHECK(find_text(t, "sender", &d) != 0); CHECK_EQ(d.overflow, TK_OVERFLOW_CLIP);
    tk_template_free(t); free(rep);
}

static void test_vertical_captions(void) {
    TkFrfOptions o; TkTemplate *t = NULL; TkElemDesc a, b; int32_t i, n, k = 0;
    TkElemDesc v[2];
    opts(&o, 17);
    CHECK_EQ(tk_import_frf(frf_sample, sizeof frf_sample, &o, &t, NULL), TK_OK);
    n = tk_template_elem_count(t);
    for (i = 0; i < n; i++) { TkElemDesc d; tk_template_elem_at(t, i, &d); if ((d.type == TK_ELEM_TEXT) && d.vertical && k < 2) v[k++] = d; }
    CHECK_EQ(k, 2); a = v[0]; b = v[1];
    CHECK(a.maxRows >= 6 && b.maxRows >= 6);                      /* 每个字符一行，没有被截 */
    CHECK(a.col + a.span <= b.col || b.col + b.span <= a.col);    /* 两列注脚不重叠 */
    {   TkRect ra, rb;
        CHECK_EQ(tk_elem_bounds(t, a.id, &ra), TK_OK); CHECK_EQ(tk_elem_bounds(t, b.id, &rb), TK_OK);
        CHECK(ra.right <= TK_MM(190) && rb.right <= TK_MM(190));  /* 不超出 190mm 纸宽 */
    }
    tk_template_free(t);
}

/* 10/12cpi 下表格右侧放不下两列注脚：绝不能叠印——要么错开，要么跳过第二列并告警 */
static void test_vertical_captions_low_cpi(void) {
    static const int cpis[] = { 10, 12 };
    int c;
    for (c = 0; c < 2; c++) {
        TkFrfOptions o; TkTemplate *t = NULL; TkFrfReport *rep = (TkFrfReport *)calloc(1, sizeof *rep); TkElemDesc v[2]; int32_t i, n, k = 0;
        opts(&o, cpis[c]);
        CHECK_EQ(tk_import_frf(frf_sample, sizeof frf_sample, &o, &t, rep), TK_OK);
        n = tk_template_elem_count(t);
        for (i = 0; i < n; i++) { TkElemDesc d; tk_template_elem_at(t, i, &d); if (d.type == TK_ELEM_TEXT && d.vertical && k < 2) v[k++] = d; }
        CHECK(k >= 1);
        if (k == 2) CHECK(v[0].col + v[0].span <= v[1].col || v[1].col + v[1].span <= v[0].col);
        else CHECK(strstr(rep->warnings, "放不下两列") != NULL);        /* 跳过了就必须说明 */
        {   int z; for (z = 0; z < k; z++) { TkRect r; CHECK_EQ(tk_elem_bounds(t, v[z].id, &r), TK_OK); CHECK(r.right <= TK_MM(190)); } }
        tk_template_free(t); free(rep);
    }
}

/* 纸面右侧有富余时，第二列注脚应被右移错开并保留（而不是被丢弃） */
static void test_vertical_captions_shift_right(void) {
    TkFrfOptions o; TkTemplate *t = NULL; TkElemDesc v[2]; int32_t i, n, k = 0;
    opts(&o, 10); o.paperW = TK_MM(200);
    CHECK_EQ(tk_import_frf(frf_sample, sizeof frf_sample, &o, &t, NULL), TK_OK);
    n = tk_template_elem_count(t);
    for (i = 0; i < n; i++) { TkElemDesc d; tk_template_elem_at(t, i, &d); if (d.type == TK_ELEM_TEXT && d.vertical && k < 2) v[k++] = d; }
    CHECK_EQ(k, 2);
    if (k == 2) CHECK(v[0].col + v[0].span <= v[1].col || v[1].col + v[1].span <= v[0].col);
    tk_template_free(t);
}

/* 原稿里 单号/日期/单位 三个框的纵向位置只差几个像素，必须落在同一行 */
static void test_same_row_cluster(void) {
    TkFrfOptions o; TkTemplate *t = NULL; TkElemDesc a, b, c;
    opts(&o, 17);
    CHECK_EQ(tk_import_frf(frf_sample, sizeof frf_sample, &o, &t, NULL), TK_OK);
    CHECK(find_text(t, "单号：{id}", &a) && find_text(t, "日期：{datetime}", &b) && find_text(t, "单位：{unit}", &c));
    CHECK_EQ(a.row, b.row); CHECK_EQ(b.row, c.row);
    tk_template_free(t);
}

/* 合成夹具：把"发货单位"标签的字号 10pt 改成 20pt（只改一个字节），应得到 2 倍宽，所需格数按倍宽计算并告警 */
static void test_scaled_static_label(void) {
    static const unsigned char key[] = { 0xb7, 0xa2, 0xbb, 0xf5, 0xb5, 0xa5, 0xce, 0xbb, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff };   /* "发货单位" 的 GBK + 后续固定字节 */
    unsigned char *buf = (unsigned char *)malloc(sizeof frf_sample); size_t i, at = 0; int found = 0;
    TkFrfOptions o; TkTemplate *t = NULL; TkFrfReport *rep = (TkFrfReport *)calloc(1, sizeof *rep); TkElemDesc d;
    memcpy(buf, frf_sample, sizeof frf_sample);
    for (i = 0; i + sizeof key + 40 < sizeof frf_sample; i++)
        if (memcmp(buf + i, key, sizeof key) == 0) { at = i; found = 1; break; }
    CHECK(found);
    if (found) {
        size_t k;
        for (k = at; k < at + 80; k++)                                 /* 找到紧随其后的 "05 00 Arial 00 0a" */
            if (memcmp(buf + k, "\x05\x00" "Arial\x00", 8) == 0) { CHECK_EQ(buf[k + 8], 0x0a); buf[k + 8] = 20; break; }
        opts(&o, 17);
        CHECK_EQ(tk_import_frf(buf, sizeof frf_sample, &o, &t, rep), TK_OK);
        CHECK(find_text(t, "发货单位", &d) != 0);
        CHECK_EQ(d.scale, 2);
        CHECK(strstr(rep->warnings, "需要 16 格") != NULL);               /* 8 格 × 倍宽 2 = 16 格，单元格只有 11 格 */
        CHECK_EQ(d.span, 11);
        tk_template_free(t);
    }
    free(buf); free(rep);
}

static void test_layout_no_truncation(void) {
    static const char *kv[][2] = { {"title","出厂磅单"},{"id","202612120007"},{"datetime","2026-12-12 10:31:08"},{"unit","吨"},{"sender","东风水泥厂"},
        {"receiver","恒基建材有限公司"},{"goods","P.O42.5水泥"},{"carrier","顺达运输"},{"plate","冀A·8K321"},{"gross","48.620"},{"tare","17.380"},
        {"deduct","0.000"},{"net","31.240"},{"price","420.00"},{"amount","13120.80"},{"dir","出厂"},{"op","张伟"},{"driver","李强"},{"remark","散装"} };
    TkFrfOptions o; TkTemplate *t = NULL; TkFieldSet *fs = NULL; TkDisplayList *dl = NULL; TkLayoutInfo li; int32_t i, n, texts = 0;
    opts(&o, 17);
    CHECK_EQ(tk_import_frf(frf_sample, sizeof frf_sample, &o, &t, NULL), TK_OK);
    CHECK_EQ(tk_fields_new(&fs), TK_OK);
    for (i = 0; i < (int32_t)(sizeof kv / sizeof kv[0]); i++) CHECK_EQ(tk_fields_set(fs, kv[i][0], kv[i][1]), TK_OK);
    CHECK_EQ(tk_layout(t, fs, NULL, &dl, &li), TK_OK);
    CHECK_EQ(li.missingFields, 0); CHECK_EQ(li.truncatedTexts, 0);            /* 17cpi 下 13120.80 能完整放下 */
    n = tk_dl_count(dl);
    for (i = 0; i < n; i++) {
        const TkOp *op = tk_dl_op(dl, i);
        CHECK(op->box.left >= 0 && op->box.top >= 0 && op->box.right <= TK_MM(190) && op->box.bottom <= TK_MM(90));   /* 所有输出都在纸内 */
        if (op->type == TK_OP_TEXT) texts++;
    }
    CHECK(texts >= 40);
    tk_dl_free(dl);
    /* 同一数据在 12cpi 下：数值字段被压缩而不是截断；但"车辆轴数"这个 4 字标签的单元格只有 7 格，放不下 8 格——
    ** 版面确实会截断，导入器必须事先警告，布局信息也必须报告（不能静默）。 */
    tk_template_free(t); t = NULL;
    opts(&o, 12);
    /* 12cpi 下金额栏正好 8 格：用 9 个字符的值触发 SHRINK，验证"压窄而不是截断"。
    ** 真实数据 13120.80 在 12cpi 下也能放下；这里刻意加一位，确保走到压缩分支。 */
    CHECK_EQ(tk_fields_set(fs, "amount", "13120.800"), TK_OK);
    {   TkFrfReport *rep = (TkFrfReport *)calloc(1, sizeof *rep); TkElemDesc d;
        CHECK_EQ(tk_import_frf(frf_sample, sizeof frf_sample, &o, &t, rep), TK_OK);
        CHECK(strstr(rep->warnings, "车辆轴数") != NULL); CHECK(strstr(rep->warnings, "需要 8 格") != NULL);
        CHECK_EQ(tk_layout(t, fs, NULL, &dl, &li), TK_OK);
        CHECK_EQ(li.truncatedTexts, 1); CHECK(li.shrunkTexts >= 1);
        CHECK(tk_template_elem_find(t, li.firstTruncatedId, &i) == TK_OK);
        CHECK(tk_template_elem_at(t, i, &d) == TK_OK && d.text && strcmp(d.text, "车辆轴数") == 0);
        free(rep); }
    tk_dl_free(dl); tk_template_free(t); tk_fields_free(fs);
}

static void test_everything_inside_paper(void) {
    static const int cpis[] = { 10, 12, 17 };
    int c;
    for (c = 0; c < 3; c++) {
        TkFrfOptions o; TkTemplate *t = NULL; int32_t i, n;
        opts(&o, cpis[c]);
        CHECK_EQ(tk_import_frf(frf_sample, sizeof frf_sample, &o, &t, NULL), TK_OK);
        n = tk_template_elem_count(t);
        for (i = 0; i < n; i++) {
            TkElemDesc d; TkRect r;
            tk_template_elem_at(t, i, &d);
            CHECK_EQ(tk_elem_bounds(t, d.id, &r), TK_OK);
            CHECK(r.left >= 0 && r.top >= 0 && r.right <= TK_MM(190) && r.bottom <= TK_MM(90));
        }
        tk_template_free(t);
    }
}

static void test_deterministic(void) {
    TkFrfOptions o; TkTemplate *a = NULL, *b = NULL; void *da = NULL, *db = NULL; size_t la = 0, lb = 0;
    opts(&o, 17);
    CHECK_EQ(tk_import_frf(frf_sample, sizeof frf_sample, &o, &a, NULL), TK_OK);
    CHECK_EQ(tk_import_frf(frf_sample, sizeof frf_sample, &o, &b, NULL), TK_OK);
    CHECK_EQ(tk_template_save_mem(a, &da, &la), TK_OK); CHECK_EQ(tk_template_save_mem(b, &db, &lb), TK_OK);
    CHECK(la == lb && la > 0 && memcmp(da, db, la) == 0);
    /* 导入结果能存盘再读回，且再存一次逐字节相同 */
    {   TkTemplate *c = NULL; void *dc = NULL; size_t lc = 0;
        CHECK_EQ(tk_template_load_mem(da, la, 0, &c), TK_OK);
        CHECK_EQ(tk_template_save_mem(c, &dc, &lc), TK_OK);
        CHECK(lc == la && memcmp(dc, da, la) == 0);
        tk_free(dc); tk_template_free(c); }
    tk_free(da); tk_free(db); tk_template_free(a); tk_template_free(b);
}

static void test_args_and_options(void) {
    TkFrfOptions o; TkTemplate *t = NULL; TkFrfReport *rep = (TkFrfReport *)calloc(1, sizeof *rep);
    opts(&o, 17);
    CHECK_EQ(tk_import_frf(NULL, 10, &o, &t, NULL), TK_E_INVALID_ARG); CHECK(t == NULL);
    CHECK_EQ(tk_import_frf(frf_sample, sizeof frf_sample, NULL, &t, NULL), TK_E_INVALID_ARG);
    CHECK_EQ(tk_import_frf(frf_sample, sizeof frf_sample, &o, NULL, NULL), TK_E_INVALID_ARG);
    o.paperW = 0; CHECK_EQ(tk_import_frf(frf_sample, sizeof frf_sample, &o, &t, NULL), TK_E_INVALID_ARG); opts(&o, 17);
    o.cpi = (TkCpi)11; CHECK_EQ(tk_import_frf(frf_sample, sizeof frf_sample, &o, &t, NULL), TK_E_INVALID_ARG); opts(&o, 17);
    o.lpi = (TkLpi)7; CHECK_EQ(tk_import_frf(frf_sample, sizeof frf_sample, &o, &t, NULL), TK_E_INVALID_ARG); opts(&o, 17);
    o.varCount = 3; o.vars = NULL; CHECK_EQ(tk_import_frf(frf_sample, sizeof frf_sample, &o, &t, NULL), TK_E_INVALID_ARG); opts(&o, 17);
    CHECK_EQ(tk_import_frf(frf_sample, 10, &o, &t, NULL), TK_E_FORMAT);
    /* 含中文却没有转换回调 */
    o.conv = NULL; CHECK_EQ(tk_import_frf(frf_sample, sizeof frf_sample, &o, &t, rep), TK_E_NOTIMPL); CHECK(t == NULL); opts(&o, 17);
    /* 变量表为空：全部变量按字面保留并逐个警告，不是失败 */
    o.varCount = 0; o.vars = NULL;
    CHECK_EQ(tk_import_frf(frf_sample, sizeof frf_sample, &o, &t, rep), TK_OK);
    CHECK(rep->warnCount > 10); CHECK(strstr(rep->warnings, "未映射的变量") != NULL);
    tk_template_free(t); t = NULL; opts(&o, 17);
    /* 纸太小：纸外的线条被跳过并报告，而不是生成越界元素 */
    o.paperW = TK_MM(100); o.paperH = TK_MM(50);
    CHECK_EQ(tk_import_frf(frf_sample, sizeof frf_sample, &o, &t, rep), TK_OK);
    CHECK(rep->skipped > 2);
    {   int32_t i, n = tk_template_elem_count(t);
        for (i = 0; i < n; i++) { TkElemDesc d; TkRect r; tk_template_elem_at(t, i, &d); tk_elem_bounds(t, d.id, &r); CHECK(r.right <= TK_MM(100) || d.type == TK_ELEM_TEXT || d.type == TK_ELEM_FIELD); } }
    tk_template_free(t); t = NULL; opts(&o, 17);
    /* 线条不吸附：端点保持原位置(33px = 8.73mm) */
    o.flags = TK_FRF_NO_SNAP_LINES;
    CHECK_EQ(tk_import_frf(frf_sample, sizeof frf_sample, &o, &t, NULL), TK_OK);
    {   TkElemDesc d; tk_template_elem_at(t, 0, &d); CHECK_EQ(d.type, TK_ELEM_LINE); CHECK_EQ(d.rect.left, 873); }
    tk_template_free(t); free(rep);
}

/* 真实的 统计报表.frf（0.6.0 起）：4 个 Band + 17 个 Memo -> 1 个 TK_ELEM_REPORT。
** ReportTitle 3 行(TITLE)、MasterHeader 1 行(PAGE_HEADER)、MasterFooter 1 行(TOTAL)；
** 空的 MasterData 不产生行；纸张从文件头读 A4 纵向；聚合/公式翻译进单元格内容。 */
static void test_report_with_bands(void) {
    TkFrfOptions o; TkTemplate *t = NULL; TkFrfReport *rep = (TkFrfReport *)calloc(1, sizeof *rep);
    TkElemDesc d; int32_t rid, i, n;
    ropts(&o);
    CHECK_EQ(tk_import_frf(frf_report_sample, sizeof frf_report_sample, &o, &t, rep), TK_OK);
    CHECK(t != NULL);
    CHECK_EQ(rep->memos, 17); CHECK_EQ(rep->lines, 0);
    CHECK_EQ(rep->skipped, 0);
    CHECK_EQ(rep->imported, 1 + 17);              /* 报表元素 + 17 个非空单元格 */
    CHECK_EQ(rep->incomplete, 0);
    CHECK(strstr(rep->warnings, "210.00 x 297.00") != NULL);   /* 纸张取自文件头 */
    n = tk_template_elem_count(t); CHECK_EQ(n, 1);
    CHECK_EQ(tk_template_elem_at(t, 0, &d), TK_OK);
    CHECK_EQ(d.type, TK_ELEM_REPORT);
    CHECK_EQ(d.rect.right, 21000); CHECK_EQ(d.rect.bottom, 29700 - TK_MM(10));
    rid = d.id;
    CHECK_EQ(tk_report_row_count(t, rid), 5);
    {   /* 角色序列：3 TITLE + 1 PAGE_HEADER + 1 TOTAL */
        int32_t roles[5];
        for (i = 0; i < 5; i++) { TkRRow r; CHECK_EQ(tk_report_row_get(t, rid, i, &r), TK_OK); roles[i] = (int)r.role; }
        CHECK_EQ(roles[0], TK_ROLE_TITLE); CHECK_EQ(roles[1], TK_ROLE_TITLE); CHECK_EQ(roles[2], TK_ROLE_TITLE);
        CHECK_EQ(roles[3], TK_ROLE_PAGE_HEADER); CHECK_EQ(roles[4], TK_ROLE_TOTAL);
    }
    CHECK_EQ(tk_report_cell_count(t, rid), 17);
    /* 公式翻译：合计行 */
    {   TkRCell c;
        CHECK_EQ(tk_report_cell_get(t, rid, 4, 0, &c), TK_OK); CHECK_STR(c.text, "合计  {count}车");
        CHECK_EQ(tk_report_cell_get(t, rid, 4, 1, &c), TK_OK); CHECK_STR(c.text, "{sum:items[].gross}");
        CHECK_EQ(tk_report_cell_get(t, rid, 4, 5, &c), TK_OK); CHECK_STR(c.text, "{sum:items[].amt}/{sum:items[].net}");
        CHECK_EQ(c.colSpan, 2);                              /* 平均单价跨两轨 */
        CHECK_EQ(tk_report_cell_get(t, rid, 4, 7, &c), TK_OK); CHECK_STR(c.text, "{sum:items[].amt}");
        CHECK_EQ(c.overflow, TK_OVERFLOW_SHRINK);          /* 数值字段 shrink */
    }
    /* 页面变量 */
    {   TkRCell c;
        CHECK_EQ(tk_report_cell_get(t, rid, 1, 0, &c), TK_OK); CHECK_STR(c.text, "查询时间：从{dt1}至{dt2}");
        CHECK_EQ(tk_report_cell_get(t, rid, 0, 0, &c), TK_OK); CHECK_STR(c.text, "{title}");
        CHECK_EQ(c.scale, 2);                              /* 16pt 标题 -> 倍宽 2 */
    }
    tk_template_free(t); free(rep);
}

/* 真实的 一级分类统计报表.frf：6 个 Band，含 GroupHeader(条件[分类1])/GroupFooter(分组小计)/
** FormatFloat 均价。验证分组层序、{group1} 翻译、分组路径留空告警、真实数据布局。 */
static void test_report_grouped_bands(void) {
    TkFrfOptions o; TkTemplate *t = NULL; TkFrfReport *rep = (TkFrfReport *)calloc(1, sizeof *rep);
    TkElemDesc d; int32_t rid, i, n;
    TkFieldSet *fs = NULL;
    TkReportPages *pg = NULL;
    TkReportInfo info;
    TkReportLayoutOptions lo;
    char *dump = NULL;
    ropts(&o);
    CHECK_EQ(tk_import_frf(frf_catstat_sample, sizeof frf_catstat_sample, &o, &t, rep), TK_OK);
    CHECK(t != NULL);
    CHECK_EQ(rep->memos, 28);
    CHECK_EQ(rep->skipped, 0);
    CHECK_EQ(rep->incomplete, 0);
    CHECK(strstr(rep->warnings, "分组条件") != NULL);        /* 分组路径由宿主指定 */
    CHECK(strstr(rep->warnings, "[分类1]") != NULL);
    n = tk_template_elem_count(t); CHECK_EQ(n, 1);
    CHECK_EQ(tk_template_elem_at(t, 0, &d), TK_OK); CHECK_EQ(d.type, TK_ELEM_REPORT);
    rid = d.id;
    CHECK_EQ(d.rect.right, 21000);
    {   /* PageHeader(题头/时间/范围+页码) 3 行 + MasterHeader(列头) 1 行 = 4 行 PAGE_HEADER；
        ** GroupHeader/MasterData 为空不产生行；GroupFooter 1 行 + MasterFooter 1 行(TOTAL)，共 6 行 */
        int32_t nrow = tk_report_row_count(t, rid), nGroup = 0, nTotal = 0, nPh = 0;
        CHECK_EQ(nrow, 6);
        for (i = 0; i < nrow; i++) {
            TkRRow r;
            CHECK_EQ(tk_report_row_get(t, rid, i, &r), TK_OK);
            if (r.role == TK_ROLE_GROUP_FOOTER) { nGroup++; CHECK_EQ(r.groupLevel, 0); }
            else if (r.role == TK_ROLE_TOTAL) nTotal++;
            else if (r.role == TK_ROLE_PAGE_HEADER) nPh++;
        }
        CHECK_EQ(nGroup, 1); CHECK_EQ(nTotal, 1); CHECK_EQ(nPh, 4);
    }
    {   /* 分组小计单元格：{group1}、{count}、SUM、均价 */
        TkRCell c;
        CHECK_EQ(tk_report_cell_get(t, rid, 4, 0, &c), TK_OK); CHECK_STR(c.text, "{group1}   (合计)");
        CHECK_EQ(tk_report_cell_get(t, rid, 4, 2, &c), TK_OK); CHECK_STR(c.text, "{count}车");
        CHECK_EQ(tk_report_cell_get(t, rid, 4, 10, &c), TK_OK); CHECK_STR(c.text, "{sum:items[].amt}/{sum:items[].net}");
        CHECK_EQ(tk_report_cell_get(t, rid, 5, 0, &c), TK_OK); CHECK_STR(c.text, "总合计");
        CHECK_EQ(tk_report_cell_get(t, rid, 5, 2, &c), TK_OK); CHECK_STR(c.text, "{count}车");
    }
    CHECK(tk_report_group(t, rid, 0) == NULL);              /* 模板不存分组路径（宿主指定） */
    /* 真实数据布局：两组各 2 条，小计与合计数值正确 */
    tk_fields_new(&fs);
    for (i = 0; i < 4; i++) {
        const char *names[4] = { "煤", "煤", "砂", "砂" };
        char g[32], n2[32], a[32];
        sprintf(g, "%d.%d5", 10 + i, i); sprintf(n2, "%d.0", 10 + i); sprintf(a, "%d0.0", 10 + i);
        tk_fields_set_indexed(fs, "items", i, "name", names[i]);
        tk_fields_set_indexed(fs, "items", i, "gross", g);
        tk_fields_set_indexed(fs, "items", i, "net", n2);
        tk_fields_set_indexed(fs, "items", i, "amt", a);
    }
    tk_fields_set(fs, "title", "一级分类统计表");
    tk_fields_set(fs, "dt1", "2025-01-01"); tk_fields_set(fs, "dt2", "2025-01-31");
    tk_fields_set(fs, "gname1", "货物名称");
    memset(&lo, 0, sizeof lo);
    lo.groupBy[0] = "items[].name";
    CHECK_EQ(tk_report_layout(t, fs, &lo, &pg, &info), TK_OK);
    CHECK_EQ(info.pageCount, 1);
    CHECK_EQ(info.detailTotal, 4);
    CHECK_EQ(info.groupRuns, 2);
    CHECK_EQ(info.badRow, -1);
    CHECK_EQ(tk_dl_dump((TkDisplayList *)tk_report_pages_at(pg, 1), &dump), TK_OK);
    CHECK(strstr(dump, "煤   (合计)") != NULL);
    CHECK(strstr(dump, "2车") != NULL);
    CHECK(strstr(dump, "总合计") != NULL);
    CHECK(strstr(dump, "4车") != NULL);
    {   /* 煤小计毛重 = 10.05+11.15 = 21.20；均价 = (100+110)/(10+11) = 10.00 */
        CHECK(strstr(dump, "21.20") != NULL);
        CHECK(strstr(dump, "10.00") != NULL);
    }
    tk_free(dump);
    tk_report_pages_free(pg);
    tk_fields_free(fs);
    /* 分组路径不指定 -> TK_E_FORMAT，info.badRow 定位到分组行 */
    tk_fields_new(&fs);
    memset(&lo, 0, sizeof lo);
    CHECK_EQ(tk_report_layout(t, fs, &lo, &pg, &info), TK_E_FORMAT);
    CHECK(info.badRow >= 0);
    tk_report_pages_free(pg);
    tk_fields_free(fs);
    tk_template_free(t); free(rep);
}

/* 链在文件结束前中断：已导入的对象仍然返回，但 report.incomplete 必须为 1 且有告警。 */
static void test_incomplete_chain(void) {
    TkFrfOptions o; TkTemplate *t = NULL; TkFrfReport *rep = (TkFrfReport *)calloc(1, sizeof *rep);
    size_t cut = sizeof frf_sample - 64;                 /* 去掉链尾 FE FE FF，保留最后一个对象的大部分 */
    opts(&o, 17);
    CHECK_EQ(tk_import_frf(frf_sample, cut, &o, &t, rep), TK_OK);
    CHECK(t != NULL);
    CHECK_EQ(rep->incomplete, 1);
    CHECK(strstr(rep->warnings, "中断") != NULL);
    CHECK(tk_template_elem_count(t) > 0);
    tk_template_free(t); free(rep);
}

/* 吸附必须落在精确的格线上（tk_grid_x/y 的逐格取整），而不是四舍五入后的 cellW 的整数倍。 */
static void test_exact_grid_snap(void) {
    TkFrfOptions o; TkTemplate *t = NULL; TkTemplateMeta m; TkGridSpec g; int32_t i, n;
    opts(&o, 17);
    CHECK_EQ(tk_import_frf(frf_sample, sizeof frf_sample, &o, &t, NULL), TK_OK);
    CHECK_EQ(tk_template_get_meta(t, &m), TK_OK); g = m.grid;
    n = tk_template_elem_count(t);
    for (i = 0; i < n; i++) {
        TkElemDesc d; tk_template_elem_at(t, i, &d);
        if (d.type == TK_ELEM_LINE) {
            int32_t c0 = tk_grid_col_at(&g, d.rect.left), c1 = tk_grid_col_at(&g, d.rect.right);
            int32_t r0 = tk_grid_row_at(&g, d.rect.top), r1 = tk_grid_row_at(&g, d.rect.bottom);
            CHECK_EQ(d.rect.left, tk_grid_x(&g, c0));
            CHECK_EQ(d.rect.right, tk_grid_x(&g, c1));
            CHECK_EQ(d.rect.top, tk_grid_y(&g, r0));
            CHECK_EQ(d.rect.bottom, tk_grid_y(&g, r1));
        } else if (d.type == TK_ELEM_TEXT || d.type == TK_ELEM_FIELD) {
            TkRect r; CHECK_EQ(tk_elem_bounds(t, d.id, &r), TK_OK);
            CHECK_EQ(r.left, tk_grid_x(&g, d.col));
            CHECK_EQ(r.top, tk_grid_y(&g, d.row));
        }
    }
    tk_template_free(t);
}

/* 健壮性：任意截断、任意字节变异都不能崩溃/越界（在 ASan/UBSan 下运行）。结果只能是 OK 或明确的错误码。 */
static uint32_t rng_state = 12345u;
static uint32_t rnd(void) { rng_state = rng_state * 1664525u + 1013904223u; return rng_state >> 8; }

static void test_robustness(void) {
    TkFrfOptions o; size_t len = sizeof frf_sample, i; unsigned char *buf = (unsigned char *)malloc(len);
    int iter, bad = 0;
    opts(&o, 17);
    for (i = 0; i <= len; i++) {                                    /* 每一个前缀 */
        TkTemplate *t = NULL; TkResult r = tk_import_frf(frf_sample, i, &o, &t, NULL);
        if (r == TK_OK) { CHECK(t != NULL); tk_template_free(t); } else { CHECK(t == NULL); if (r != TK_E_FORMAT && r != TK_E_NOTIMPL && r != TK_E_INVALID_ARG) bad++; }
    }
    CHECK_EQ(bad, 0);
    for (iter = 0; iter < 20000; iter++) {                           /* 随机变异 1~6 个字节 */
        TkTemplate *t = NULL; int k, nm = 1 + (int)(rnd() % 6); TkResult r;
        memcpy(buf, frf_sample, len);
        for (k = 0; k < nm; k++) buf[rnd() % len] = (unsigned char)rnd();
        r = tk_import_frf(buf, len, &o, &t, NULL);
        if (r == TK_OK) { CHECK(t != NULL); tk_template_free(t); } else { CHECK(t == NULL); if (r != TK_E_FORMAT && r != TK_E_NOTIMPL && r != TK_E_INVALID_ARG && r != TK_E_LIMIT) bad++; }
    }
    CHECK_EQ(bad, 0);
    /* 全随机字节 */
    for (iter = 0; iter < 2000; iter++) {
        TkTemplate *t = NULL; size_t j, n = 64 + rnd() % 2000;
        for (j = 0; j < n && j < len; j++) buf[j] = (unsigned char)rnd();
        if (tk_import_frf(buf, n < len ? n : len, &o, &t, NULL) == TK_OK) tk_template_free(t);
    }
    free(buf);
}

/* 带 Band 样本的健壮性：截断/变异下不崩溃，错误码限定（含 TK_E_PAPER：纸号读不出时）。 */
static void test_report_robustness(void) {
    TkFrfOptions o; size_t len = sizeof frf_report_sample, i;
    unsigned char *buf = (unsigned char *)malloc(len);
    int iter, bad = 0;
    ropts(&o);
    for (i = 0; i <= len; i += 7) {
        TkTemplate *t = NULL; TkResult r = tk_import_frf(frf_report_sample, i, &o, &t, NULL);
        if (r == TK_OK) { CHECK(t != NULL); tk_template_free(t); } else { CHECK(t == NULL); if (r != TK_E_FORMAT && r != TK_E_NOTIMPL && r != TK_E_INVALID_ARG && r != TK_E_PAPER && r != TK_E_NOMEM && r != TK_E_LIMIT) bad++; }
    }
    CHECK_EQ(bad, 0);
    for (iter = 0; iter < 4000; iter++) {
        TkTemplate *t = NULL; int k, nm = 1 + (int)(rnd() % 6); TkResult r;
        memcpy(buf, frf_report_sample, len);
        for (k = 0; k < nm; k++) buf[rnd() % len] = (unsigned char)rnd();
        r = tk_import_frf(buf, len, &o, &t, NULL);
        if (r == TK_OK) { CHECK(t != NULL); tk_template_free(t); } else { CHECK(t == NULL); if (r != TK_E_FORMAT && r != TK_E_NOTIMPL && r != TK_E_INVALID_ARG && r != TK_E_PAPER && r != TK_E_NOMEM && r != TK_E_LIMIT) bad++; }
    }
    CHECK_EQ(bad, 0);
    free(buf);
}

int main(void) {
    RUN(test_counts_and_content); RUN(test_vertical_captions); RUN(test_vertical_captions_low_cpi); RUN(test_vertical_captions_shift_right);
    RUN(test_same_row_cluster); RUN(test_scaled_static_label); RUN(test_layout_no_truncation);
    RUN(test_everything_inside_paper); RUN(test_deterministic); RUN(test_args_and_options);
    RUN(test_report_with_bands); RUN(test_report_grouped_bands); RUN(test_incomplete_chain); RUN(test_exact_grid_snap);
    RUN(test_robustness); RUN(test_report_robustness);
    return TEST_REPORT();
}
