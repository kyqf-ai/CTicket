/* 健壮性回归：内存分配失败、改名失败、离谱数值、拖动中按键。
** 直接包含源文件，以便用 CTICKET_* 钩子注入故障（不依赖 GNU ld 的 --wrap）。 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

static long g_allocs, g_failAt;      /* g_failAt=N：第 N 次分配失败；0=不注入 */
static int  g_failRename;            /* 接下来几次改名失败 */
static int  t_fail(void) { return g_failAt && ++g_allocs == g_failAt; }
static void *t_malloc(size_t n)            { return t_fail() ? NULL : malloc(n); }
static void *t_calloc(size_t n, size_t m)  { return t_fail() ? NULL : calloc(n, m); }
static void *t_realloc(void *p, size_t n)  { return t_fail() ? NULL : realloc(p, n); }
static int t_rename(const char *a, const char *b) {
    if (g_failRename > 0) { g_failRename--; errno = EACCES; return -1; }
    return rename(a, b);
}
#define CTICKET_MALLOC(n)      t_malloc(n)
#define CTICKET_CALLOC(n, m)   t_calloc((n), (m))
#define CTICKET_REALLOC(p, n)  t_realloc((p), (n))
#define CTICKET_FREE(p)        free(p)
#define CTICKET_RENAME(a, b)   t_rename((a), (b))

#include "tk_util.c"
#include "tk_text.c"
#include "tk_fields.c"
#include "tk_displaylist.c"
#include "tk_template.c"
#include "tk_report.c"
#include "tk_raster.c"
#include "tk_profile.c"
#include "tk_layout.c"
#include "tk_io.c"
#include "tk_editor.c"
#include "tk_test.h"

static TkTemplate *make_report(void) {
    TkTemplate *t = NULL; TkElemDesc d; int32_t id = 0, r, c;
    static const TkRowRole role[4] = { TK_ROLE_PAGE_HEADER, TK_ROLE_GROUP_HEADER, TK_ROLE_DETAIL, TK_ROLE_GROUP_FOOTER };
    CHECK_EQ(tk_template_new(NULL, &t), TK_OK);
    memset(&d, 0, sizeof d);
    d.type = TK_ELEM_REPORT; d.rect.left = 500; d.rect.top = 500;     /* right/bottom=0：取纸张边 */
    CHECK_EQ(tk_template_elem_add(t, &d, &id), TK_OK);
    CHECK_EQ(tk_report_track_add(t, id, 5000, NULL), TK_OK);
    for (r = 0; r < 4; r++) {
        TkRRow row; TkRCell x;
        memset(&row, 0, sizeof row); row.role = role[r];
        CHECK_EQ(tk_report_row_add(t, id, &row, NULL), TK_OK);
        for (c = 0; c < 1; c++) {
            memset(&x, 0, sizeof x); x.row = r; x.rowSpan = x.colSpan = 1;
            x.text = r == 2 ? "{items[].name}" : r == 3 ? "{count}" : "h";
            CHECK_EQ(tk_report_cell_add(t, id, &x), TK_OK);
        }
    }
    CHECK_EQ(tk_report_set_group(t, id, 0, "items[].g"), TK_OK);
    return t;
}

static int32_t total_ops(const TkReportPages *pg) {
    int32_t i, n = 0;
    for (i = 1; i <= tk_report_pages_count(pg); i++) n += tk_dl_count(tk_report_pages_at(pg, i));
    return n;
}

/* 任何一次分配失败：要么返回 TK_E_NOMEM，要么结果完整。绝不能“成功但少内容”。 */
static void test_oom_report(void) {
    TkTemplate *t = make_report(); TkFieldSet *f = NULL; TkReportPages *pg = NULL;
    int32_t i, want; long n; void *data = NULL; size_t len = 0;
    CHECK_EQ(tk_fields_new(&f), TK_OK);
    for (i = 0; i < 40; i++) {
        CHECK_EQ(tk_fields_set_indexed(f, "items", i, "name", "x"), TK_OK);
        CHECK_EQ(tk_fields_set_indexed(f, "items", i, "g", i < 20 ? "a" : "b"), TK_OK);
    }
    CHECK_EQ(tk_report_layout(t, f, NULL, &pg, NULL), TK_OK);
    want = total_ops(pg); tk_report_pages_free(pg);
    for (n = 1; ; n++) {
        TkResult r; int hit;
        g_allocs = 0; g_failAt = n;
        r = tk_report_layout(t, f, NULL, &pg, NULL);
        hit = g_allocs >= n; g_failAt = 0;
        if (r == TK_OK) { if (total_ops(pg) != want) CHECK(!"rows silently lost"); tk_report_pages_free(pg); }
        else if (r != TK_E_NOMEM) CHECK_EQ(r, TK_E_NOMEM);
        if (!hit) break;
    }
    CHECK(n > 10);
    /* 读模板时内存不足不能报成“文件损坏” */
    CHECK_EQ(tk_template_save_mem(t, &data, &len), TK_OK);
    for (n = 1; ; n++) {
        TkTemplate *u = NULL; TkResult r; int hit;
        g_allocs = 0; g_failAt = n;
        r = tk_template_load_mem(data, len, 0, &u);
        hit = g_allocs >= n; g_failAt = 0;
        CHECK(r == (hit ? TK_E_NOMEM : TK_OK));
        tk_template_free(u);
        if (!hit) break;
    }
    tk_free(data); tk_fields_free(f); tk_template_free(t);
}

static int file_exists(const char *p) { FILE *f = fopen(p, "rb"); if (f) fclose(f); return f != NULL; }

static void test_save_keeps_original(void) {
#ifndef _WIN32                          /* Windows 走 _wrename，钩子不生效 */
    TkTemplate *t = NULL; TkPrinterProfile p; int k;
    tk_profile_default(&p);
    CHECK_EQ(tk_template_new(NULL, &t), TK_OK);
    CHECK_EQ(tk_template_save(t, "robust.ctkt"), TK_OK);
    CHECK_EQ(tk_profile_save(&p, "robust.ini"), TK_OK);
    for (k = 1; k <= 3; k++) {          /* 第 1..k 次改名失败 */
        g_failRename = k; (void)tk_template_save(t, "robust.ctkt"); g_failRename = 0;
        CHECK(file_exists("robust.ctkt") || file_exists("robust.ctkt.bak~"));
        g_failRename = k; (void)tk_profile_save(&p, "robust.ini"); g_failRename = 0;
        CHECK(file_exists("robust.ini") || file_exists("robust.ini.bak~"));
    }
    g_failRename = 2; CHECK_EQ(tk_template_save(t, "robust.ctkt"), TK_E_IO);
    CHECK(file_exists("robust.ctkt") && !file_exists("robust.ctkt.tmp"));
    remove("robust.ctkt"); remove("robust.ini");
    tk_template_free(t);
#endif
}

static void test_extreme_values(void) {
    TkTemplate *t = NULL; TkElemDesc d; TkTemplateMeta m; TkHit h; int32_t id; TkGridSpec g;
    CHECK_EQ(tk_template_new(NULL, &t), TK_OK);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_TEXT; d.span = 1; d.row = INT32_MAX;
    CHECK_EQ(tk_template_elem_add(t, &d, &id), TK_E_LIMIT);
    d.row = 0; d.span = INT32_MAX;
    CHECK_EQ(tk_template_elem_add(t, &d, &id), TK_E_LIMIT);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_IMAGE; d.rect.left = INT32_MIN;
    CHECK_EQ(tk_template_elem_add(t, &d, &id), TK_E_LIMIT);
    CHECK_EQ(tk_template_get_meta(t, &m), TK_OK);
    g = m.grid;
    m.paperW = INT32_MAX;
    CHECK_EQ(tk_template_set_meta(t, &m), TK_E_LIMIT);
    /* 以前这里会死循环 / 有符号溢出 */
    (void)tk_grid_col_at(&g, INT32_MAX); (void)tk_grid_row_at(&g, INT32_MIN);
    CHECK_EQ(tk_hit_test(t, INT32_MAX, INT32_MIN, INT32_MAX, &h), TK_OK);
    CHECK(h.x == INT32_MAX && h.y == INT32_MIN);
    tk_template_free(t);
    {   /* 脏下标不应让报表去展开十亿条明细 */
        TkFieldSet *f = NULL; TkReportPages *pg = NULL;
        t = make_report();
        CHECK_EQ(tk_fields_new(&f), TK_OK);
        CHECK_EQ(tk_fields_set(f, "items[999999999].name", "x"), TK_OK);
        CHECK_EQ(tk_report_layout(t, f, NULL, &pg, NULL), TK_E_LIMIT);
        CHECK(pg == NULL);
        tk_fields_free(f); tk_template_free(t);
    }
}

static void test_report_default_edges(void) {
    TkTemplate *t = make_report(); TkRect b; TkElemDesc d; TkEd *e = NULL; TkEdEvent v;
    CHECK_EQ(tk_template_elem_at(t, 0, &d), TK_OK);
    CHECK_EQ(tk_elem_bounds(t, d.id, &b), TK_OK);
    CHECK(b.right > b.left && b.bottom > b.top);
    CHECK_EQ(tked_new(t, NULL, &e), TK_OK);
    CHECK_EQ(tked_select(e, d.id, 0), TK_OK);
    memset(&v, 0, sizeof v); v.type = TKED_EV_KEY; v.key = TKED_K_RIGHT;
    tked_event(e, &v);
    CHECK_EQ(tk_template_elem_at(tked_template(e), 0, &d), TK_OK);
    CHECK(d.rect.left > 500 && d.rect.right == 0 && d.rect.bottom == 0);   /* 平移不破坏“取纸张边” */
    tked_free(e); tk_template_free(t);
}

static void test_key_during_drag(void) {
    TkTemplate *t = NULL; TkElemDesc d; TkEd *e = NULL; TkEdEvent v; TkTemplateMeta m; int32_t id, i;
    CHECK_EQ(tk_template_new(NULL, &t), TK_OK);
    for (i = 0; i < 3; i++) {
        memset(&d, 0, sizeof d); d.type = TK_ELEM_TEXT; d.text = "A"; d.row = i * 4; d.span = 4;
        CHECK_EQ(tk_template_elem_add(t, &d, &id), TK_OK);
    }
    CHECK_EQ(tk_template_get_meta(t, &m), TK_OK);
    CHECK_EQ(tked_new(t, NULL, &e), TK_OK);
    memset(&v, 0, sizeof v);
    v.type = TKED_EV_LDOWN; v.x = m.grid.originX + 200; v.y = m.grid.originY + 100; tked_event(e, &v);
    CHECK_EQ(tked_sel_count(e), 1);
    v.type = TKED_EV_KEY; v.key = TKED_K_DELETE; tked_event(e, &v);
    v.type = TKED_EV_MOVE; v.x += 2000; tked_event(e, &v);
    v.type = TKED_EV_LUP; tked_event(e, &v);
    CHECK_EQ(tk_template_elem_count(tked_template(e)), 2);
    for (i = 0; i < 2; i++) {                        /* 剩下的元素一个都不能动 */
        CHECK_EQ(tk_template_elem_at(tked_template(e), i, &d), TK_OK);
        CHECK(d.col == 0 && d.row == (i + 1) * 4);
    }
    tked_free(e); tk_template_free(t);
}

/* 剪切 = 复制 + 删除：复制失败（内存不足）时绝不能照删，否则元素凭空消失。
** 对 Ctrl+X 扫描每个分配点：结果要么原样不动，要么已删除且剪贴板里有完整副本。 */
static void test_cut_never_loses(void) {
    long n; int sawFail = 0, sawCut = 0;
    for (n = 1; n < 200; n++) {
        TkTemplate *t = NULL; TkElemDesc d; TkEd *e = NULL; TkEdEvent v; int32_t i, id, after;
        CHECK_EQ(tk_template_new(NULL, &t), TK_OK);
        for (i = 0; i < 3; i++) {
            memset(&d, 0, sizeof d); d.type = TK_ELEM_TEXT; d.text = "A"; d.row = i * 4; d.span = 4;
            CHECK_EQ(tk_template_elem_add(t, &d, &id), TK_OK);
        }
        CHECK_EQ(tked_new(t, NULL, &e), TK_OK);
        CHECK_EQ(tked_select(e, 1, 0), TK_OK);
        CHECK_EQ(tked_select(e, 2, 1), TK_OK);
        CHECK_EQ(tked_select(e, 3, 1), TK_OK);
        CHECK_EQ(tked_sel_count(e), 3);
        memset(&v, 0, sizeof v); v.type = TKED_EV_KEY; v.key = TKED_K_X; v.mods = TKED_MOD_CTRL;
        g_allocs = 0; g_failAt = n;
        tked_event(e, &v);
        { int hit = g_failAt && g_allocs >= g_failAt; g_failAt = 0; if (hit) sawFail = 1; }
        after = tk_template_elem_count(tked_template(e));
        if (after == 3) {
            /* 没剪成：剪贴板可以空，但三个元素必须都在 */
        } else {
            CHECK_EQ(after, 0);                       /* 删了，就必须能粘回来 */
            CHECK_EQ(tked_paste(e), TK_OK);
            CHECK_EQ(tk_template_elem_count(tked_template(e)), 3);
            sawCut = 1;
        }
        tked_free(e); tk_template_free(t);
    }
    CHECK(sawFail && sawCut);                          /* 扫描确实覆盖了失败与成功两种路径 */
}

/* tked_copy_sel / tk_dl_paper / tked_template_const 的返回值约定 */
static void test_result_contracts(void) {
    TkTemplate *t = NULL; TkElemDesc d; TkEd *e = NULL; TkUnit w = 7, h = 7; int32_t id;
    CHECK_EQ(tked_copy_sel(NULL), TK_E_INVALID_ARG);
    CHECK_EQ(tk_dl_paper(NULL, &w, &h), TK_E_INVALID_ARG);
    CHECK(w == 0 && h == 0);                                   /* C1：失败时 out 置 0 */
    CHECK_EQ(tk_dl_paper(NULL, NULL, NULL), TK_E_INVALID_ARG); /* out 可为 NULL */
    CHECK(tked_template_const(NULL) == NULL);
    CHECK_EQ(tk_template_new(NULL, &t), TK_OK);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_TEXT; d.text = "A"; d.span = 4;
    CHECK_EQ(tk_template_elem_add(t, &d, &id), TK_OK);
    CHECK_EQ(tked_new(t, NULL, &e), TK_OK);
    CHECK(tked_template_const(e) == tked_template(e));         /* 同一对象，只是类型上只读 */
    CHECK_EQ(tked_copy_sel(e), TK_OK);                         /* 无选中：空操作 */
    CHECK_EQ(tked_paste(e), TK_OK);                            /* 剪贴板仍空 */
    CHECK_EQ(tk_template_elem_count(tked_template_const(e)), 1);
    CHECK_EQ(tked_select(e, id, 0), TK_OK);
    CHECK_EQ(tked_copy_sel(e), TK_OK);
    CHECK_EQ(tked_paste(e), TK_OK);
    CHECK_EQ(tk_template_elem_count(tked_template_const(e)), 2);
    {   TkEdEvent v; memset(&v, 0, sizeof v); v.type = TKED_EV_KEY; v.key = TKED_K_F6;
        tked_event(e, &v);                                     /* 进入预览模式 */
        CHECK_EQ(tked_copy_sel(e), TK_E_INVALID_ARG);
    }
    tked_free(e); tk_template_free(t);
}

int main(void) {
    CHECK_EQ(tk_version_number(), 7000);
    RUN(test_oom_report);
    RUN(test_save_keeps_original);
    RUN(test_extreme_values);
    RUN(test_report_default_edges);
    RUN(test_key_during_drag);
    RUN(test_cut_never_loses);
    RUN(test_result_contracts);
    return TEST_REPORT();
}
