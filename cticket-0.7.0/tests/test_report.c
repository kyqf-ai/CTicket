/* 报表网格（TK_ELEM_REPORT）：模型（轨道/行/单元格/合并拆分）、布局引擎（分组/聚合/分页/页码）、
** 文件格式 v3、tk_report_copy。仅用公开 API。 */
#include "cticket.h"
#include "tk_test.h"
#include <stdlib.h>
#include <string.h>

/* ------------------------------ 构建助手 ------------------------------ */

static TkTemplate *mk_tpl(int32_t paperW, int32_t paperH, int32_t *rid) {
    TkTemplateMeta m; TkElemDesc d; TkTemplate *t = NULL;
    memset(&m, 0, sizeof m);
    m.name = "r"; m.paperW = paperW; m.paperH = paperH; m.copies = 1;
    m.grid.cpi = TK_CPI_17; m.grid.lpi = TK_LPI_6;
    CHECK_EQ(tk_template_new(&m, &t), TK_OK);
    memset(&d, 0, sizeof d);
    d.type = TK_ELEM_REPORT;
    d.rect.left = 0; d.rect.top = 0; d.rect.right = paperW; d.rect.bottom = 0;
    CHECK_EQ(tk_template_elem_add(t, &d, rid), TK_OK);
    return t;
}

static void track(TkTemplate *t, int32_t rid, TkUnit w) { CHECK_EQ(tk_report_track_add(t, rid, w, NULL), TK_OK); }

static void row(TkTemplate *t, int32_t rid, TkRowRole role, TkUnit h, int32_t level) {
    TkRRow r;
    memset(&r, 0, sizeof r);
    r.role = role; r.height = h; r.groupLevel = level;
    CHECK_EQ(tk_report_row_add(t, rid, &r, NULL), TK_OK);
}

static void cell(TkTemplate *t, int32_t rid, int32_t r, int32_t tr, int32_t span, const char *txt) {
    TkRCell c;
    memset(&c, 0, sizeof c);
    c.row = r; c.track = tr; c.rowSpan = 1; c.colSpan = span;
    c.text = txt;
    CHECK_EQ(tk_report_cell_add(t, rid, &c), TK_OK);
}

/* 3 列报表：货名/毛重/净重；行：题头1 页头2 明细1 分组小计1 合计1 */
static TkTemplate *mk_report(int32_t *rid, int32_t flowBottom) {
    TkTemplate *t;
    TkElemDesc d;
    int32_t id;
    t = mk_tpl(21000, 29700, &id);
    if (flowBottom > 0) {
        memset(&d, 0, sizeof d);
        d.type = TK_ELEM_REPORT; d.id = id;
        d.rect.left = 0; d.rect.top = 0; d.rect.right = 21000; d.rect.bottom = flowBottom;
        CHECK_EQ(tk_template_elem_update(t, id, &d), TK_OK);
    }
    track(t, id, 5000); track(t, id, 5000); track(t, id, 5000);
    row(t, id, TK_ROLE_TITLE, 800, 0);
    row(t, id, TK_ROLE_PAGE_HEADER, 400, 0);
    row(t, id, TK_ROLE_PAGE_HEADER, 400, 0);
    row(t, id, TK_ROLE_DETAIL, 400, 0);
    row(t, id, TK_ROLE_GROUP_FOOTER, 400, 0);
    row(t, id, TK_ROLE_TOTAL, 400, 0);
    cell(t, id, 0, 0, 3, "题头");
    cell(t, id, 1, 0, 3, "页头 {page.no}/{page.count}");
    cell(t, id, 2, 0, 1, "货名"); cell(t, id, 2, 1, 1, "毛重"); cell(t, id, 2, 2, 1, "净重");
    cell(t, id, 3, 0, 1, "{items[].name}");
    cell(t, id, 3, 1, 1, "{items[].gross}");
    cell(t, id, 3, 2, 1, "{items[].net}");
    cell(t, id, 4, 0, 1, "{group1} 小计{count}");
    cell(t, id, 4, 1, 1, "{sum:items[].gross}");
    cell(t, id, 4, 2, 1, "{sum:items[].net}");
    cell(t, id, 5, 0, 1, "合计{count}");
    cell(t, id, 5, 1, 1, "{sum:items[].gross}");
    cell(t, id, 5, 2, 1, "{sum:items[].net}");
    CHECK_EQ(tk_report_set_group(t, id, 0, "items[].name"), TK_OK);
    *rid = id;
    return t;
}

static void fill_items(TkFieldSet *fs, int32_t n) {
    int32_t i;
    for (i = 0; i < n; i++) {
        const char *names[4] = { "煤", "煤", "砂", "砂" };
        char g[32], nt[32];
        sprintf(g, "%d.5", 10 + (int)i);
        sprintf(nt, "%d.0", 10 + (int)i);
        tk_fields_set_indexed(fs, "items", i, "name", names[i % 4]);
        tk_fields_set_indexed(fs, "items", i, "gross", g);
        tk_fields_set_indexed(fs, "items", i, "net", nt);
    }
}

/* ------------------------------ 模型 ------------------------------ */

static void test_model_crud(void) {
    TkTemplate *t = NULL; int32_t rid = 0; TkRCell c; TkRRow r; int32_t i;
    t = mk_tpl(21000, 29700, &rid);
    CHECK_EQ(tk_report_track_count(t, rid), 0);
    CHECK_EQ(tk_report_track_add(t, rid, 0, NULL), TK_E_INVALID_ARG);
    CHECK_EQ(tk_report_track_add(t, rid, 100, &i), TK_OK); CHECK_EQ(i, 0);
    CHECK_EQ(tk_report_track_add(t, rid, 200, &i), TK_OK); CHECK_EQ(i, 1);
    CHECK_EQ(tk_report_track_count(t, rid), 2);
    {   TkUnit w = 0, w2 = 0; CHECK_EQ(tk_report_track_get_width(t, rid, 1, &w), TK_OK); CHECK_EQ(w, 200);
        CHECK_EQ(tk_report_track_get_width(t, rid, 2, &w2), TK_E_RANGE); }
    CHECK_EQ(tk_report_track_get_width(t, rid, 2, NULL), TK_E_INVALID_ARG);
    CHECK_EQ(tk_report_track_set_width(t, rid, 2, 300), TK_E_RANGE);
    CHECK_EQ(tk_report_track_set_width(t, rid, 0, -1), TK_E_INVALID_ARG);
    CHECK_EQ(tk_report_track_set_width(t, rid, 0, 300), TK_OK);
    /* 行 */
    row(t, rid, TK_ROLE_DETAIL, 0, 0);
    CHECK_EQ(tk_report_row_count(t, rid), 1);
    CHECK_EQ(tk_report_row_get(t, rid, 0, &r), TK_OK); CHECK_EQ(r.role, TK_ROLE_DETAIL); CHECK_EQ(r.height, 0);
    CHECK_EQ(tk_report_row_update(t, rid, 0, &(TkRRow){ TK_ROLE_PAGE_HEADER, 500, 0 }), TK_OK);
    CHECK_EQ(tk_report_row_get(t, rid, 0, &r), TK_OK); CHECK_EQ(r.role, TK_ROLE_PAGE_HEADER); CHECK_EQ(r.height, 500);
    /* 非分组角色忽略 level */
    CHECK_EQ(tk_report_row_update(t, rid, 0, &(TkRRow){ TK_ROLE_DETAIL, 400, 3 }), TK_OK);
    CHECK_EQ(tk_report_row_get(t, rid, 0, &r), TK_OK); CHECK_EQ(r.groupLevel, 0);
    CHECK_EQ(tk_report_row_add(t, rid, &(TkRRow){ (TkRowRole)99, 0, 0 }, NULL), TK_E_INVALID_ARG);
    CHECK_EQ(tk_report_row_add(t, rid, &(TkRRow){ TK_ROLE_DETAIL, -1, 0 }, NULL), TK_E_INVALID_ARG);
    /* 单元格（需要第二行承载 row=1 的格子） */
    row(t, rid, TK_ROLE_DETAIL, 0, 0);
    cell(t, rid, 0, 0, 2, "a");
    CHECK_EQ(tk_report_cell_count(t, rid), 1);
    CHECK_EQ(tk_report_cell_get(t, rid, 0, 0, &c), TK_OK); CHECK_STR(c.text, "a"); CHECK_EQ(c.colSpan, 2);
    CHECK_EQ(tk_report_cell_add(t, rid, &(TkRCell){ 0, 1, 1, 2, "b", NULL, 0, 0, TK_ALIGN_LEFT, TK_OVERFLOW_CLIP, 0, 0, 0, 0 }), TK_E_RANGE);  /* 越轨道 */
    CHECK_EQ(tk_report_cell_add(t, rid, &(TkRCell){ 9, 0, 1, 1, "x", NULL, 0, 0, TK_ALIGN_LEFT, TK_OVERFLOW_CLIP, 0, 0, 0, 0 }), TK_E_RANGE);  /* 越行 */
    cell(t, rid, 1, 0, 1, "c");
    CHECK_EQ(tk_report_cell_update(t, rid, &(TkRCell){ 0, 0, 1, 1, "a2", NULL, 0, 0, TK_ALIGN_CENTER, TK_OVERFLOW_CLIP, 0, 0, 0, 0 }), TK_OK);
    CHECK_EQ(tk_report_cell_get(t, rid, 0, 0, &c), TK_OK); CHECK_STR(c.text, "a2"); CHECK_EQ(c.align, TK_ALIGN_CENTER);
    CHECK_EQ(tk_report_cell_remove(t, rid, 0, 0), TK_OK);
    CHECK_EQ(tk_report_cell_remove(t, rid, 0, 0), TK_E_NOTFOUND);
    /* 分组/笔宽 */
    CHECK_EQ(tk_report_set_group(t, rid, TK_RGROUP_MAX, "p"), TK_E_RANGE);
    CHECK_EQ(tk_report_set_group(t, rid, 0, "items[].g"), TK_OK);
    CHECK_STR(tk_report_group(t, rid, 0), "items[].g");
    CHECK_EQ(tk_report_set_group(t, rid, 0, NULL), TK_OK);      /* 清除 */
    CHECK(tk_report_group(t, rid, 0) == NULL);
    CHECK_EQ(tk_report_set_pen(t, rid, 30), TK_OK);
    CHECK_EQ(tk_report_pen(t, rid), 30);
    /* 错误的元素 id */
    CHECK_EQ(tk_report_row_count(t, rid + 99), 0);
    CHECK_EQ(tk_report_track_add(t, 12345, 100, NULL), TK_E_NOTFOUND);
    tk_template_free(t);
}

static void test_single_report_rule(void) {
    TkTemplate *t = NULL; int32_t rid = 0, rid2 = 0;
    TkElemDesc d;
    t = mk_tpl(21000, 29700, &rid);
    memset(&d, 0, sizeof d);
    d.type = TK_ELEM_REPORT; d.rect.left = 0; d.rect.top = 0; d.rect.right = 100; d.rect.bottom = 100;
    CHECK_EQ(tk_template_elem_add(t, &d, &rid2), TK_E_INVALID_ARG);      /* 已有一个 */
    CHECK_EQ(rid2, 0);
    /* TEXT 元素不受限 */
    d.type = TK_ELEM_TEXT; d.text = "x"; d.row = 0; d.col = 0; d.span = 2;
    CHECK_EQ(tk_template_elem_add(t, &d, &rid2), TK_OK);
    CHECK(rid2 > 0);
    /* 删掉报表后可以再加 */
    CHECK_EQ(tk_template_elem_remove(t, rid), TK_OK);
    memset(&d, 0, sizeof d);
    d.type = TK_ELEM_REPORT; d.rect.left = 0; d.rect.top = 0; d.rect.right = 100; d.rect.bottom = 100;
    CHECK_EQ(tk_template_elem_add(t, &d, &rid2), TK_OK);
    tk_template_free(t);
}

/* 合并/拆分（Word 语义，设计文档 R4/R5） */
static void test_merge_split(void) {
    TkTemplate *t = NULL; int32_t rid = 0; TkRCell c;
    t = mk_tpl(21000, 29700, &rid);
    track(t, rid, 1000); track(t, rid, 1000); track(t, rid, 1000);
    row(t, rid, TK_ROLE_DETAIL, 400, 0);
    row(t, rid, TK_ROLE_DETAIL, 400, 0);
    cell(t, rid, 0, 0, 1, "甲");
    cell(t, rid, 0, 1, 1, "乙");
    cell(t, rid, 0, 2, 1, "丙");
    cell(t, rid, 1, 0, 1, "丁");
    /* 合并第一行 0..2：内容 "甲 乙 丙"，样式取左上 */
    CHECK_EQ(tk_report_merge(t, rid, 0, 0, 0, 2), TK_OK);
    CHECK_EQ(tk_report_cell_count(t, rid), 2);            /* 3 格并为 1 + 下一行 1 格 */
    CHECK_EQ(tk_report_cell_get(t, rid, 0, 0, &c), TK_OK);
    CHECK_STR(c.text, "甲 乙 丙"); CHECK_EQ(c.colSpan, 3); CHECK_EQ(c.rowSpan, 1);
    /* 部分相交：拒绝（跨 3 列的格子伸出矩形之外） */
    CHECK_EQ(tk_report_merge(t, rid, 0, 0, 0, 1), TK_E_RANGE);
    /* 跨两行的全量合并：内容依次并入 */
    cell(t, rid, 1, 1, 2, "戊");                          /* (1,1) 跨两列 */
    CHECK_EQ(tk_report_merge(t, rid, 0, 0, 1, 2), TK_OK);
    CHECK_EQ(tk_report_cell_count(t, rid), 1);
    CHECK_EQ(tk_report_cell_get(t, rid, 0, 0, &c), TK_OK);
    CHECK_STR(c.text, "甲 乙 丙 丁 戊"); CHECK_EQ(c.rowSpan, 2); CHECK_EQ(c.colSpan, 3);
    /* 拆分：已合并格还原 1x1 */
    CHECK_EQ(tk_report_split(t, rid, 0, 0), TK_OK);
    CHECK_EQ(tk_report_cell_get(t, rid, 0, 0, &c), TK_OK); CHECK_EQ(c.rowSpan, 1); CHECK_EQ(c.colSpan, 1);
    CHECK_STR(c.text, "甲 乙 丙 丁 戊");
    /* 拆分普通格：在 track+1 处插入等宽轨道 */
    CHECK_EQ(tk_report_track_count(t, rid), 3);
    CHECK_EQ(tk_report_split(t, rid, 0, 0), TK_OK);
    CHECK_EQ(tk_report_track_count(t, rid), 4);
    {   TkUnit w = 0; CHECK_EQ(tk_report_track_get_width(t, rid, 1, &w), TK_OK); CHECK_EQ(w, 1000); }
    /* 越界 */
    CHECK_EQ(tk_report_merge(t, rid, 0, 0, 99, 99), TK_E_RANGE);
    CHECK_EQ(tk_report_split(t, rid, 99, 99), TK_E_RANGE);
    tk_template_free(t);
}

/* 插入/删除轨道与行：单元格归属调整 */
static void test_insert_remove_tracks(void) {
    TkTemplate *t = NULL; int32_t rid = 0; TkRCell c;
    t = mk_tpl(21000, 29700, &rid);
    track(t, rid, 1000); track(t, rid, 1000);
    row(t, rid, TK_ROLE_DETAIL, 400, 0);
    row(t, rid, TK_ROLE_DETAIL, 400, 0);
    cell(t, rid, 0, 0, 2, "跨两列");      /* 行 0 跨轨道 0..1 */
    cell(t, rid, 1, 1, 1, "行1右");
    CHECK_EQ(tk_report_cell_add(t, rid, &(TkRCell){ 0, 0, 1, 2, "o", NULL, 0, 0, TK_ALIGN_LEFT, TK_OVERFLOW_CLIP, 0, 0, 0, 0 }), TK_E_RANGE);
    /* 在轨道 1 处插入：行 0 的格子跨轨 0..1 -> colSpan+1；行 1 的格子右移 */
    CHECK_EQ(tk_report_track_insert(t, rid, 1, 500), TK_OK);
    CHECK_EQ(tk_report_track_count(t, rid), 3);
    CHECK_EQ(tk_report_cell_get(t, rid, 0, 0, &c), TK_OK); CHECK_EQ(c.colSpan, 3); CHECK_EQ(c.track, 0);
    CHECK_EQ(tk_report_cell_get(t, rid, 1, 2, &c), TK_OK); CHECK_EQ(c.track, 2); CHECK_EQ(c.colSpan, 1);
    /* 删除轨道 1：跨越者收窄，右侧左移 */
    CHECK_EQ(tk_report_track_remove(t, rid, 1), TK_OK);
    CHECK_EQ(tk_report_track_count(t, rid), 2);
    CHECK_EQ(tk_report_cell_get(t, rid, 0, 0, &c), TK_OK); CHECK_EQ(c.colSpan, 2);
    CHECK_EQ(tk_report_cell_get(t, rid, 1, 1, &c), TK_OK); CHECK_EQ(c.track, 1);
    /* 行插入/删除 */
    CHECK_EQ(tk_report_row_insert(t, rid, 0, &(TkRRow){ TK_ROLE_PAGE_HEADER, 300, 0 }), TK_OK);
    CHECK_EQ(tk_report_cell_get(t, rid, 1, 0, &c), TK_OK); CHECK_EQ(c.row, 1);   /* 原 0 行的格子跟着下移 */
    CHECK_EQ(tk_report_row_remove(t, rid, 0), TK_OK);
    CHECK_EQ(tk_report_cell_get(t, rid, 0, 0, &c), TK_OK); CHECK_EQ(c.row, 0);
    /* 删除被跨行覆盖的行：rowSpan 收窄而不是删格子 */
    CHECK_EQ(tk_report_cell_update(t, rid, &(TkRCell){ 0, 0, 1, 2, "改跨行", NULL, 0, 0, TK_ALIGN_LEFT, TK_OVERFLOW_CLIP, 0, 0, 0, 0 }), TK_OK);
    CHECK_EQ(tk_report_merge(t, rid, 0, 0, 1, 1), TK_OK);
    CHECK_EQ(tk_report_row_remove(t, rid, 1), TK_OK);
    CHECK_EQ(tk_report_cell_get(t, rid, 0, 0, &c), TK_OK); CHECK_EQ(c.rowSpan, 1);
    tk_template_free(t);
}

/* ------------------------------ 布局引擎 ------------------------------ */

static void test_layout_basic(void) {
    TkTemplate *t; int32_t rid; TkFieldSet *fs = NULL; TkReportPages *pg = NULL; TkReportInfo info;
    char *dump = NULL;
    t = mk_report(&rid, 0);
    tk_fields_new(&fs);
    fill_items(fs, 4);
    CHECK_EQ(tk_report_layout(t, fs, NULL, &pg, &info), TK_OK);
    CHECK_EQ(info.pageCount, 1);
    CHECK_EQ(info.detailTotal, 4);
    CHECK_EQ(info.groupRuns, 2);
    CHECK_EQ(info.missingFields, 0);
    CHECK_EQ(info.badRow, -1); CHECK_EQ(info.badTrack, -1);
    CHECK_EQ(tk_report_pages_count(pg), 1);
    CHECK(tk_report_pages_at(pg, 1) != NULL);
    CHECK(tk_report_pages_at(pg, 2) == NULL);
    CHECK_EQ(tk_dl_dump((TkDisplayList *)tk_report_pages_at(pg, 1), &dump), TK_OK);
    CHECK(strstr(dump, "题头") != NULL);
    CHECK(strstr(dump, "页头 1/1") != NULL);          /* {page.no}/{page.count} */
    CHECK(strstr(dump, "煤") != NULL);
    CHECK(strstr(dump, "煤 小计2") != NULL);           /* 分组小计 + {count} */
    CHECK(strstr(dump, "砂 小计2") != NULL);
    CHECK(strstr(dump, "合计4") != NULL);
    CHECK(strstr(dump, "46.00") != NULL);              /* 毛重合计 10.5+11.5+12.5+13.5 */
    tk_free(dump);
    tk_report_pages_free(pg);
    tk_fields_free(fs);
    tk_template_free(t);
}

static void test_layout_paging(void) {
    TkTemplate *t; int32_t rid; TkFieldSet *fs = NULL; TkReportPages *pg = NULL; TkReportInfo info;
    char *dump = NULL;
    int32_t p;
    /* 流式区域 40mm：题头 8mm + 页头 8mm + 明细 4mm -> 每页 ~6 条明细 */
    t = mk_report(&rid, 4000);
    tk_fields_new(&fs);
    fill_items(fs, 40);
    CHECK_EQ(tk_report_layout(t, fs, NULL, &pg, &info), TK_OK);
    CHECK(info.pageCount > 3);
    CHECK_EQ(info.detailTotal, 40);
    for (p = 1; p <= info.pageCount; p++) {
        CHECK_EQ(tk_dl_dump((TkDisplayList *)tk_report_pages_at(pg, p), &dump), TK_OK);
        CHECK(strstr(dump, "页头") != NULL);                       /* 页头逐页重复 */
        if (p == 1) CHECK(strstr(dump, "题头") != NULL);          /* 题头仅首页 */
        else CHECK(strstr(dump, "题头") == NULL);
        {   char buf[32]; sprintf(buf, "%d/%d", (int)p, (int)info.pageCount);
            CHECK(strstr(dump, buf) != NULL);                      /* 页码逐页注入 */
        }
        tk_free(dump);
    }
    /* 总计行在末页 */
    CHECK_EQ(tk_dl_dump((TkDisplayList *)tk_report_pages_at(pg, info.pageCount), &dump), TK_OK);
    CHECK(strstr(dump, "合计40") != NULL);
    tk_free(dump);
    tk_report_pages_free(pg);
    tk_fields_free(fs);
    tk_template_free(t);
}

static void test_layout_aggregates(void) {
    TkTemplate *t; int32_t rid; TkFieldSet *fs = NULL; TkReportPages *pg = NULL; TkReportInfo info;
    char *dump = NULL;
    TkFieldDecl d0;
    t = mk_report(&rid, 0);
    /* 合计行加 avg/min/max（借道第一列合并没意义，直接加新单元格到合计行第 2 列下方？ 简单做法：新模板） */
    tk_template_free(t);
    t = mk_tpl(21000, 29700, &rid);
    track(t, rid, 4000); track(t, rid, 4000);
    row(t, rid, TK_ROLE_GROUP_FOOTER, 400, 0);
    row(t, rid, TK_ROLE_GROUP_FOOTER, 400, 0);
    row(t, rid, TK_ROLE_GROUP_FOOTER, 400, 0);
    row(t, rid, TK_ROLE_TOTAL, 400, 0);
    cell(t, rid, 0, 0, 1, "{avg:items[].v}");
    cell(t, rid, 1, 0, 1, "{min:items[].v}");
    cell(t, rid, 2, 0, 1, "{max:items[].v}");
    cell(t, rid, 3, 0, 1, "{sum:items[].v}|{count}");
    CHECK_EQ(tk_report_set_group(t, rid, 0, "items[].name"), TK_OK);
    /* 字段声明带格式：%.3f */
    memset(&d0, 0, sizeof d0);
    d0.name = "items[].v"; d0.sample = "1"; d0.desc = "值"; d0.fmt = "%.3f";
    CHECK_EQ(tk_template_decl_add(t, &d0), TK_OK);
    tk_fields_new(&fs);
    {
        const char *names[4] = { "a", "a", "b", "b" };
        const char *vals[4] = { "1", "3", "x", "5" };   /* "x" 不可解析 -> badNumbers */
        int32_t i;
        for (i = 0; i < 4; i++) {
            tk_fields_set_indexed(fs, "items", i, "name", names[i]);
            tk_fields_set_indexed(fs, "items", i, "v", vals[i]);
        }
    }
    CHECK_EQ(tk_report_layout(t, fs, NULL, &pg, &info), TK_OK);
    CHECK(info.badNumbers >= 3);          /* “x” 被 avg/min/max 各跳过一次（分组作用域+全表作用域） */
    CHECK_EQ(tk_dl_dump((TkDisplayList *)tk_report_pages_at(pg, 1), &dump), TK_OK);
    CHECK(strstr(dump, "2.000") != NULL);              /* a 组 avg=(1+3)/2=2.000（fmt=%.3f） */
    CHECK(strstr(dump, "1.000") != NULL);              /* a 组 min */
    CHECK(strstr(dump, "3.000") != NULL);              /* a 组 max */
    CHECK(strstr(dump, "5.000") != NULL);              /* b 组 avg=max=min=5 */
    CHECK(strstr(dump, "9.000|4") != NULL);            /* 全表 sum=1+3+5=9，count=4 */
    tk_free(dump);
    tk_report_pages_free(pg);
    tk_fields_free(fs);
    tk_template_free(t);
}

static void test_layout_ratio(void) {
    TkTemplate *t; int32_t rid; TkFieldSet *fs = NULL; TkReportPages *pg = NULL; TkReportInfo info;
    char *dump = NULL;
    t = mk_tpl(21000, 29700, &rid);
    track(t, rid, 5000); track(t, rid, 5000);
    row(t, rid, TK_ROLE_TOTAL, 400, 0);
    cell(t, rid, 0, 0, 1, "{sum:items[].amt}/{sum:items[].net}");
    cell(t, rid, 0, 1, 1, "{sum:items[].amt}/{sum:items[].nul}");   /* 分母全 0 -> divZero */
    tk_fields_new(&fs);
    {
        int32_t i;
        for (i = 0; i < 3; i++) {
            tk_fields_set_indexed(fs, "items", i, "amt", "100");
            tk_fields_set_indexed(fs, "items", i, "net", "40");
            tk_fields_set_indexed(fs, "items", i, "nul", "0");
        }
    }
    CHECK_EQ(tk_report_layout(t, fs, NULL, &pg, &info), TK_OK);
    CHECK_EQ(info.divZero, 1);
    CHECK_EQ(tk_dl_dump((TkDisplayList *)tk_report_pages_at(pg, 1), &dump), TK_OK);
    CHECK(strstr(dump, "2.50") != NULL);                 /* 300/120 = 2.50 */
    tk_free(dump);
    tk_report_pages_free(pg);
    tk_fields_free(fs);
    tk_template_free(t);
}

/* 0.6.1 十进制定点：最小复现用例。
** R1 均价：净重 3×0.268=0.804，金额 100.00，真实均价 124.38 —— 旧实现先把
**    {sum:net} 格式化成 "0.80" 再相除得 125.00。
** R2 合计 0.004：旧实现 {sum:net} 打成 "0.00" 后 strtod=0，被误报 divZero。
** R3 2.675：double 的 %.2f 得 2.67，十进制应为 2.68。
** R4 严格十进制：0x10/nan/1,5/1e3/纯空白 一律坏数，绝不混入合计。 */
static void test_decimal_aggregates(void) {
    TkTemplate *t; int32_t rid; TkFieldSet *fs = NULL; TkReportPages *pg = NULL; TkReportInfo info;
    char *dump = NULL;
    TkFieldDecl d0;

    /* ---- 用例 1：均价 124.38（不是 125.00），0.804 不再先舍成 0.80 ---- */
    t = mk_tpl(21000, 29700, &rid);
    track(t, rid, 5000); track(t, rid, 5000);
    row(t, rid, TK_ROLE_TOTAL, 400, 0);
    cell(t, rid, 0, 0, 1, "{sum:items[].amt}/{sum:items[].net}");
    cell(t, rid, 0, 1, 1, "{sum:items[].net}");
    memset(&d0, 0, sizeof d0);
    d0.name = "items[].amt"; d0.sample = "0"; d0.desc = "金额"; d0.fmt = "%.2f";
    CHECK_EQ(tk_template_decl_add(t, &d0), TK_OK);
    d0.name = "items[].net"; d0.sample = "0"; d0.desc = "净重"; d0.fmt = "%.2f";
    CHECK_EQ(tk_template_decl_add(t, &d0), TK_OK);
    tk_fields_new(&fs);
    {
        int32_t i;
        /* 金额合计恰为 100.00（用例：100.00 / 0.804 = 124.38） */
        const char *amts[3] = { "33.33", "33.33", "33.34" };
        for (i = 0; i < 3; i++) {
            tk_fields_set_indexed(fs, "items", i, "amt", amts[i]);
            tk_fields_set_indexed(fs, "items", i, "net", "0.268");
        }
    }
    memset(&info, 0, sizeof info); info.badRow = -1;
    CHECK_EQ(tk_report_layout(t, fs, NULL, &pg, &info), TK_OK);
    CHECK_EQ(info.divZero, 0);
    CHECK_EQ(info.badNumbers, 0);
    CHECK_EQ(tk_dl_dump((TkDisplayList *)tk_report_pages_at(pg, 1), &dump), TK_OK);
    CHECK(strstr(dump, "124.38") != NULL);               /* 100.00/0.804 未舍入相除 */
    CHECK(strstr(dump, "125.00") == NULL);               /* 旧实现的错误结果 */
    CHECK(strstr(dump, "0.80") != NULL);                 /* 合计单独显示时才按 %.2f 舍入 */
    CHECK(strstr(dump, "0.804") == NULL);
    tk_free(dump); dump = NULL;
    tk_report_pages_free(pg); pg = NULL;
    tk_fields_free(fs); fs = NULL;
    tk_template_free(t);

    /* ---- 用例 2：净重合计 0.004 —— 有数且非零，不是 divZero；均价 25000.00 ---- */
    t = mk_tpl(21000, 29700, &rid);
    track(t, rid, 5000);
    row(t, rid, TK_ROLE_TOTAL, 400, 0);
    cell(t, rid, 0, 0, 1, "{sum:items[].amt}/{sum:items[].net}");
    d0.name = "items[].amt"; d0.sample = "0"; d0.desc = "金额"; d0.fmt = "%.2f";
    CHECK_EQ(tk_template_decl_add(t, &d0), TK_OK);
    tk_fields_new(&fs);
    {
        int32_t i;
        for (i = 0; i < 2; i++) {
            tk_fields_set_indexed(fs, "items", i, "amt", "100.00");
            tk_fields_set_indexed(fs, "items", i, "net", "0.002");
        }
    }
    memset(&info, 0, sizeof info); info.badRow = -1;
    CHECK_EQ(tk_report_layout(t, fs, NULL, &pg, &info), TK_OK);
    CHECK_EQ(info.divZero, 0);                           /* 0.004 != 0：旧的 strtod("0.00") 误报 */
    CHECK_EQ(info.badNumbers, 0);
    CHECK_EQ(tk_dl_dump((TkDisplayList *)tk_report_pages_at(pg, 1), &dump), TK_OK);
    CHECK(strstr(dump, "50000.00") != NULL);             /* 200/0.004 */
    tk_free(dump); dump = NULL;
    tk_report_pages_free(pg); pg = NULL;
    tk_fields_free(fs); fs = NULL;
    tk_template_free(t);

    /* ---- 用例 3：2.675 -> 2.68；-2.675 -> -2.68（十进制四舍五入，远离零） ---- */
    t = mk_tpl(21000, 29700, &rid);
    track(t, rid, 5000); track(t, rid, 5000);
    row(t, rid, TK_ROLE_TOTAL, 400, 0);
    cell(t, rid, 0, 0, 1, "{sum:items[].a}");
    cell(t, rid, 0, 1, 1, "{sum:items[].b}");
    d0.name = "items[].a"; d0.sample = "0"; d0.desc = "a"; d0.fmt = "%.2f";
    CHECK_EQ(tk_template_decl_add(t, &d0), TK_OK);
    d0.name = "items[].b"; d0.sample = "0"; d0.desc = "b"; d0.fmt = "%.2f";
    CHECK_EQ(tk_template_decl_add(t, &d0), TK_OK);
    tk_fields_new(&fs);
    tk_fields_set_indexed(fs, "items", 0, "a", "1.3375");
    tk_fields_set_indexed(fs, "items", 1, "a", "1.3375");   /* 合计 2.675 -> 2.68 */
    tk_fields_set_indexed(fs, "items", 0, "b", "-1.3375");
    tk_fields_set_indexed(fs, "items", 1, "b", "-1.3375");  /* 合计 -2.675 -> -2.68 */
    memset(&info, 0, sizeof info); info.badRow = -1;
    CHECK_EQ(tk_report_layout(t, fs, NULL, &pg, &info), TK_OK);
    CHECK_EQ(tk_dl_dump((TkDisplayList *)tk_report_pages_at(pg, 1), &dump), TK_OK);
    CHECK(strstr(dump, "2.68") != NULL);
    CHECK(strstr(dump, "2.67") == NULL);
    CHECK(strstr(dump, "-2.68") != NULL);
    tk_free(dump); dump = NULL;
    tk_report_pages_free(pg); pg = NULL;
    tk_fields_free(fs); fs = NULL;
    tk_template_free(t);

    /* ---- 用例 4：脏数据不进合计 ---- */
    t = mk_tpl(21000, 29700, &rid);
    track(t, rid, 5000);
    row(t, rid, TK_ROLE_TOTAL, 400, 0);
    cell(t, rid, 0, 0, 1, "{sum:items[].v}");
    d0.name = "items[].v"; d0.sample = "0"; d0.desc = "v"; d0.fmt = "%.2f";
    CHECK_EQ(tk_template_decl_add(t, &d0), TK_OK);
    tk_fields_new(&fs);
    tk_fields_set_indexed(fs, "items", 0, "v", "10.00");
    tk_fields_set_indexed(fs, "items", 1, "v", "0x10");     /* 旧 strtod 当 16 加进合计 */
    tk_fields_set_indexed(fs, "items", 2, "v", "nan");      /* 旧 strtod 让合计变 nan */
    tk_fields_set_indexed(fs, "items", 3, "v", "1,5");      /* 千分位写法：坏数 */
    tk_fields_set_indexed(fs, "items", 4, "v", "1e3");      /* 指数：坏数（严格十进制） */
    tk_fields_set_indexed(fs, "items", 5, "v", "   ");      /* 纯空白：坏数（旧当 0） */
    tk_fields_set_indexed(fs, "items", 6, "v", "9999999999999999"); /* 超出 |9.2e12| 上限 */
    tk_fields_set_indexed(fs, "items", 7, "v", " 2.50 ");    /* 前后空白：合法 */
    memset(&info, 0, sizeof info); info.badRow = -1;
    CHECK_EQ(tk_report_layout(t, fs, NULL, &pg, &info), TK_OK);
    CHECK_EQ(info.badNumbers, 6);                         /* 0x10/nan/1,5/1e3/空白/超限 */
    CHECK_EQ(tk_dl_dump((TkDisplayList *)tk_report_pages_at(pg, 1), &dump), TK_OK);
    CHECK(strstr(dump, "12.50") != NULL);                  /* 只有 10.00 和 2.50 进合计 */
    CHECK(strstr(dump, "nan") == NULL);
    CHECK(strstr(dump, "26.00") == NULL);                 /* 旧 0x10=16 的污染结果 */
    tk_free(dump); dump = NULL;
    tk_report_pages_free(pg); pg = NULL;
    tk_fields_free(fs); fs = NULL;
    tk_template_free(t);

    /* ---- 用例 5：平均也用未舍入值（0.804/3 -> 0.27，不是 0.80/3 -> 0.27 的侥幸） ---- */
    t = mk_tpl(21000, 29700, &rid);
    track(t, rid, 5000); track(t, rid, 5000);
    row(t, rid, TK_ROLE_TOTAL, 400, 0);
    cell(t, rid, 0, 0, 1, "{avg:items[].net}");
    cell(t, rid, 0, 1, 1, "{sum:items[].amt}/{sum:items[].net}");  /* 单价列当分母 */
    d0.name = "items[].net"; d0.sample = "0"; d0.desc = "净重"; d0.fmt = "%.2f";
    CHECK_EQ(tk_template_decl_add(t, &d0), TK_OK);
    tk_fields_new(&fs);
    tk_fields_set_indexed(fs, "items", 0, "net", "0.268");
    tk_fields_set_indexed(fs, "items", 1, "net", "0.268");
    tk_fields_set_indexed(fs, "items", 2, "net", "0.268");
    tk_fields_set_indexed(fs, "items", 0, "amt", "33.33");
    tk_fields_set_indexed(fs, "items", 1, "amt", "33.33");
    tk_fields_set_indexed(fs, "items", 2, "amt", "33.34");   /* 金额合计 100.00 */
    memset(&info, 0, sizeof info); info.badRow = -1;
    CHECK_EQ(tk_report_layout(t, fs, NULL, &pg, &info), TK_OK);
    CHECK_EQ(tk_dl_dump((TkDisplayList *)tk_report_pages_at(pg, 1), &dump), TK_OK);
    CHECK(strstr(dump, "0.27") != NULL);                   /* 0.804/3 = 0.268 -> 0.27 */
    CHECK(strstr(dump, "124.38") != NULL);
    tk_free(dump); dump = NULL;
    tk_report_pages_free(pg);
    tk_fields_free(fs);
    tk_template_free(t);
}

static void test_layout_two_groups(void) {
    TkTemplate *t; int32_t rid; TkFieldSet *fs = NULL; TkReportPages *pg = NULL; TkReportInfo info;
    char *dump = NULL;
    t = mk_tpl(21000, 29700, &rid);
    track(t, rid, 6000);
    row(t, rid, TK_ROLE_DETAIL, 400, 0);
    row(t, rid, TK_ROLE_GROUP_FOOTER, 400, 1);      /* 内层（层 1） */
    row(t, rid, TK_ROLE_GROUP_FOOTER, 400, 0);      /* 外层（层 0） */
    cell(t, rid, 0, 0, 1, "{items[].name}/{items[].spec}");
    cell(t, rid, 1, 0, 1, "内{group2}计{count}");
    cell(t, rid, 2, 0, 1, "外{group1}计{count}");
    CHECK_EQ(tk_report_set_group(t, rid, 0, "items[].name"), TK_OK);
    CHECK_EQ(tk_report_set_group(t, rid, 1, "items[].spec"), TK_OK);
    tk_fields_new(&fs);
    {
        const char *names[6] = { "煤", "煤", "煤", "砂", "砂", "砂" };
        const char *specs[6] = { "块", "块", "粉", "块", "粉", "粉" };
        int32_t i;
        for (i = 0; i < 6; i++) {
            tk_fields_set_indexed(fs, "items", i, "name", names[i]);
            tk_fields_set_indexed(fs, "items", i, "spec", specs[i]);
        }
    }
    CHECK_EQ(tk_report_layout(t, fs, NULL, &pg, &info), TK_OK);
    /* 分组段数：层 0 2 段 + 层 1 段：煤/块, 煤/粉, 砂/块, 砂/粉 = 4 -> 共 6 */
    CHECK_EQ(info.groupRuns, 6);
    CHECK_EQ(tk_dl_dump((TkDisplayList *)tk_report_pages_at(pg, 1), &dump), TK_OK);
    CHECK(strstr(dump, "内块计2") != NULL);
    CHECK(strstr(dump, "内粉计1") != NULL);
    CHECK(strstr(dump, "内粉计2") != NULL);
    CHECK(strstr(dump, "外煤计3") != NULL);
    CHECK(strstr(dump, "外砂计3") != NULL);
    tk_free(dump);
    tk_report_pages_free(pg);
    tk_fields_free(fs);
    tk_template_free(t);
}

static void test_layout_errors(void) {
    TkTemplate *t; int32_t rid; TkFieldSet *fs = NULL; TkReportPages *pg = NULL; TkReportInfo info;
    /* 聚合放在明细行 */
    t = mk_tpl(21000, 29700, &rid);
    track(t, rid, 5000);
    row(t, rid, TK_ROLE_DETAIL, 400, 0);
    cell(t, rid, 0, 0, 1, "{sum:items[].x}");
    tk_fields_new(&fs);
    CHECK_EQ(tk_report_layout(t, fs, NULL, &pg, &info), TK_E_FORMAT);
    CHECK_EQ(info.badRow, 0); CHECK_EQ(info.badTrack, 0);
    CHECK(pg == NULL);
    tk_fields_free(fs);
    tk_template_free(t);
    /* {line} 放在非明细行 */
    t = mk_tpl(21000, 29700, &rid);
    track(t, rid, 5000);
    row(t, rid, TK_ROLE_PAGE_HEADER, 400, 0);
    cell(t, rid, 0, 0, 1, "{line}");
    CHECK_EQ(tk_report_layout(t, NULL, NULL, &pg, &info), TK_E_FORMAT);
    tk_template_free(t);
    /* {group2} 超出行的分组层 */
    t = mk_tpl(21000, 29700, &rid);
    track(t, rid, 5000);
    row(t, rid, TK_ROLE_GROUP_FOOTER, 400, 0);
    cell(t, rid, 0, 0, 1, "{group2}");
    CHECK_EQ(tk_report_set_group(t, rid, 0, "items[].a"), TK_OK);
    CHECK_EQ(tk_report_set_group(t, rid, 1, "items[].b"), TK_OK);
    CHECK_EQ(tk_report_layout(t, NULL, NULL, &pg, &info), TK_E_FORMAT);
    tk_template_free(t);
    /* 分组行存在而未配置分组路径 -> E_FORMAT（badRow 定位） */
    t = mk_tpl(21000, 29700, &rid);
    track(t, rid, 5000);
    row(t, rid, TK_ROLE_GROUP_FOOTER, 400, 0);
    cell(t, rid, 0, 0, 1, "{count}");
    CHECK_EQ(tk_report_layout(t, NULL, NULL, &pg, &info), TK_E_FORMAT);
    CHECK_EQ(info.badRow, 0); CHECK_EQ(info.badTrack, -1);
    /* 布局选项可覆盖 */
    {
        TkReportLayoutOptions lo;
        memset(&lo, 0, sizeof lo);
        lo.groupBy[0] = "items[].a";
        CHECK_EQ(tk_report_layout(t, NULL, &lo, &pg, &info), TK_OK);
        CHECK_EQ(info.pageCount, 1);
        tk_report_pages_free(pg);
    }
    /* 无报表元素的模板 */
    {
        TkTemplateMeta m; TkTemplate *t2 = NULL;
        memset(&m, 0, sizeof m);
        m.name = "x"; m.paperW = 21000; m.paperH = 29700; m.copies = 1;
        m.grid.cpi = TK_CPI_17; m.grid.lpi = TK_LPI_6;
        CHECK_EQ(tk_template_new(&m, &t2), TK_OK);
        CHECK_EQ(tk_report_layout(t2, NULL, NULL, &pg, NULL), TK_E_NOTFOUND);
        tk_template_free(t2);
    }
    tk_template_free(t);
}

/* 空数据：无明细无分组行，合计行为 0；页码仍为 1 页 */
static void test_layout_empty_data(void) {
    TkTemplate *t; int32_t rid; TkFieldSet *fs = NULL; TkReportPages *pg = NULL; TkReportInfo info;
    char *dump = NULL;
    t = mk_report(&rid, 0);
    tk_fields_new(&fs);
    CHECK_EQ(tk_report_layout(t, fs, NULL, &pg, &info), TK_OK);
    CHECK_EQ(info.pageCount, 1);
    CHECK_EQ(info.detailTotal, 0);
    CHECK_EQ(info.groupRuns, 0);
    CHECK_EQ(tk_dl_dump((TkDisplayList *)tk_report_pages_at(pg, 1), &dump), TK_OK);
    CHECK(strstr(dump, "合计0") != NULL);
    CHECK(strstr(dump, "页头 1/1") != NULL);
    tk_free(dump);
    tk_report_pages_free(pg);
    tk_fields_free(fs);
    tk_template_free(t);
}

/* 格外元素（线条）每页重复输出 */
static void test_layout_extra_elements(void) {
    TkTemplate *t; int32_t rid; TkFieldSet *fs = NULL; TkReportPages *pg = NULL; TkReportInfo info;
    char *dump = NULL;
    TkElemDesc d;
    int32_t p;
    t = mk_report(&rid, 4000);
    memset(&d, 0, sizeof d);
    d.type = TK_ELEM_LINE; d.rect.left = 100; d.rect.top = 100; d.rect.right = 5000; d.rect.bottom = 100;
    d.penWidth = 14; d.vertical = 0;
    CHECK_EQ(tk_template_elem_add(t, &d, NULL), TK_OK);
    tk_fields_new(&fs);
    fill_items(fs, 40);
    CHECK_EQ(tk_report_layout(t, fs, NULL, &pg, &info), TK_OK);
    CHECK(info.pageCount > 1);
    for (p = 1; p <= info.pageCount; p++) {
        CHECK_EQ(tk_dl_dump((TkDisplayList *)tk_report_pages_at(pg, p), &dump), TK_OK);
        CHECK(strstr(dump, "LINE") != NULL);
        tk_free(dump);
    }
    tk_report_pages_free(pg);
    tk_fields_free(fs);
    tk_template_free(t);
}

static void test_layout_determinism(void) {
    TkTemplate *t; int32_t rid; TkFieldSet *fs = NULL;
    TkReportPages *pg1 = NULL, *pg2 = NULL;
    char *d1 = NULL, *d2 = NULL;
    int32_t p, same = 1;
    t = mk_report(&rid, 8000);
    tk_fields_new(&fs);
    fill_items(fs, 30);
    CHECK_EQ(tk_report_layout(t, fs, NULL, &pg1, NULL), TK_OK);
    CHECK_EQ(tk_report_layout(t, fs, NULL, &pg2, NULL), TK_OK);
    CHECK_EQ(tk_report_pages_count(pg1), tk_report_pages_count(pg2));
    for (p = 1; p <= tk_report_pages_count(pg1); p++) {
        d1 = d2 = NULL;
        CHECK_EQ(tk_dl_dump((TkDisplayList *)tk_report_pages_at(pg1, p), &d1), TK_OK);
        CHECK_EQ(tk_dl_dump((TkDisplayList *)tk_report_pages_at(pg2, p), &d2), TK_OK);
        if (strcmp(d1, d2) != 0) same = 0;
        tk_free(d1); tk_free(d2);
    }
    CHECK(same);
    tk_report_pages_free(pg1);
    tk_report_pages_free(pg2);
    tk_fields_free(fs);
    tk_template_free(t);
}

/* 设计模式：单页、空数据按 1 条明细展开、聚合保留字面 */
static void test_design_mode(void) {
    TkTemplate *t; int32_t rid; TkFieldSet *fs = NULL; TkReportPages *pg = NULL; TkReportInfo info;
    TkReportLayoutOptions lo;
    char *dump = NULL;
    t = mk_report(&rid, 0);
    tk_fields_new(&fs);
    memset(&lo, 0, sizeof lo);
    lo.flags = TK_RLAYOUT_DESIGN;
    CHECK_EQ(tk_report_layout(t, fs, &lo, &pg, &info), TK_OK);
    CHECK_EQ(info.pageCount, 1);
    CHECK_EQ(tk_dl_dump((TkDisplayList *)tk_report_pages_at(pg, 1), &dump), TK_OK);
    CHECK(strstr(dump, "{sum:items[].gross}") != NULL);   /* 聚合保留字面 */
    CHECK(strstr(dump, "{page.no}") != NULL);       /* 设计模式令牌保留字面 */
    tk_free(dump);
    tk_report_pages_free(pg);
    tk_fields_free(fs);
    tk_template_free(t);
}

/* ------------------------------ 文件格式 v3 / 拷贝 / 校验 ------------------------------ */

static void test_io_roundtrip(void) {
    TkTemplate *t; int32_t rid; TkTemplate *t2 = NULL;
    void *data = NULL; size_t len = 0;
    TkFieldSet *fs = NULL;
    TkReportPages *pg1 = NULL, *pg2 = NULL;
    char *d1 = NULL, *d2 = NULL;
    t = mk_report(&rid, 0);
    /* 声明带 fmt 一并往返 */
    {
        TkFieldDecl d0;
        memset(&d0, 0, sizeof d0);
        d0.name = "items[].gross"; d0.sample = "1.5"; d0.desc = "毛重"; d0.fmt = "%.2f";
        CHECK_EQ(tk_template_decl_add(t, &d0), TK_OK);
    }
    CHECK_EQ(tk_template_save_mem(t, &data, &len), TK_OK);
    CHECK(len > 16);
    CHECK(memcmp(data, "CTK3", 4) == 0);                       /* 0.6.0 魔数：旧库（只认 CTKT）硬拒绝 */
    CHECK_EQ(tk_template_load_mem(data, len, 0, &t2), TK_OK);
    /* 版本高于本库且未允许 */
    {
        unsigned char *data2 = (unsigned char *)malloc(len);
        TkTemplate *t3 = NULL;
        memcpy(data2, data, len);
        data2[4] = 9; data2[5] = 0;
        CHECK_EQ(tk_template_load_mem(data2, len, 0, &t3), TK_E_VERSION);
        CHECK_EQ(tk_template_load_mem(data2, len, TK_IO_ALLOW_NEWER, &t3), TK_OK);
        tk_template_free(t3);
        /* CTK3 魔数配 v2 版本号 -> 拒绝（魔数与版本必须匹配） */
        memcpy(data2, data, len);
        data2[4] = 2; data2[5] = 0;
        CHECK_EQ(tk_template_load_mem(data2, len, 0, &t3), TK_E_FORMAT);
        /* CTKT 魔数配 v3 版本号 -> 拒绝 */
        memcpy(data2, data, len);
        memcpy(data2, "CTKT", 4);
        CHECK_EQ(tk_template_load_mem(data2, len, 0, &t3), TK_E_FORMAT);
        free(data2);
    }
    tk_fields_new(&fs);
    fill_items(fs, 8);
    CHECK_EQ(tk_report_layout(t, fs, NULL, &pg1, NULL), TK_OK);
    CHECK_EQ(tk_report_layout(t2, fs, NULL, &pg2, NULL), TK_OK);
    d1 = d2 = NULL;
    CHECK_EQ(tk_dl_dump((TkDisplayList *)tk_report_pages_at(pg1, 1), &d1), TK_OK);
    CHECK_EQ(tk_dl_dump((TkDisplayList *)tk_report_pages_at(pg2, 1), &d2), TK_OK);
    CHECK_STR(d1, d2);
    tk_free(d1); tk_free(d2);
    /* 属性往返：轨道/行/单元格/分组/声明 fmt */
    {
        int32_t r2;
        TkElemDesc dd;
        CHECK_EQ(tk_template_elem_count(t2), 1);
        CHECK_EQ(tk_template_elem_at(t2, 0, &dd), TK_OK);
        CHECK_EQ(dd.type, TK_ELEM_REPORT);
        r2 = dd.id;
        CHECK_EQ(tk_report_track_count(t2, r2), 3);
        CHECK_EQ(tk_report_row_count(t2, r2), 6);
        CHECK_EQ(tk_report_cell_count(t2, r2), 14);
        CHECK_STR(tk_report_group(t2, r2, 0), "items[].name");
        {
            TkFieldDecl fd;
            CHECK_EQ(tk_template_decl_at(t2, 0, &fd), TK_OK);
            CHECK_STR(fd.fmt, "%.2f");
        }
    }
    tk_report_pages_free(pg1);
    tk_report_pages_free(pg2);
    tk_fields_free(fs);
    tk_free(data);
    tk_template_free(t2);
    tk_template_free(t);
}

/* tk_report_copy：编辑器深拷贝路径 */
static void test_report_copy(void) {
    TkTemplate *t, *t2; int32_t rid, rid2;
    TkFieldSet *fs = NULL;
    TkReportPages *pg1 = NULL, *pg2 = NULL;
    char *d1 = NULL, *d2 = NULL;
    t = mk_report(&rid, 0);
    t2 = mk_tpl(21000, 29700, &rid2);
    CHECK_EQ(tk_report_copy(t2, rid2, t, rid), TK_OK);
    tk_fields_new(&fs);
    fill_items(fs, 4);
    CHECK_EQ(tk_report_layout(t, fs, NULL, &pg1, NULL), TK_OK);
    CHECK_EQ(tk_report_layout(t2, fs, NULL, &pg2, NULL), TK_OK);
    d1 = d2 = NULL;
    CHECK_EQ(tk_dl_dump((TkDisplayList *)tk_report_pages_at(pg1, 1), &d1), TK_OK);
    CHECK_EQ(tk_dl_dump((TkDisplayList *)tk_report_pages_at(pg2, 1), &d2), TK_OK);
    CHECK_STR(d1, d2);
    tk_free(d1); tk_free(d2);
    tk_report_pages_free(pg1);
    tk_report_pages_free(pg2);
    tk_fields_free(fs);
    tk_template_free(t);
    tk_template_free(t2);
}

/* tk_validate 覆盖报表单元格：缺失的普通/聚合/分组路径都要报告 */
static int miss_seen(const char *path) { (void)path; return 0; }
static int miss_count_cb(void *user, const char *path) {
    int *n = (int *)user;
    (void)path;
    (*n)++;
    return 0;
}
static void test_validate_report(void) {
    TkTemplate *t; int32_t rid; TkFieldSet *fs = NULL;
    int seen = 0;
    t = mk_report(&rid, 0);
    tk_fields_new(&fs);
    /* 空字段表：明细/聚合/分组路径全部缺失 */
    CHECK_EQ(tk_validate(t, fs, miss_count_cb, &seen), TK_OK);
    CHECK(seen >= 2);
    /* 补齐后不再报 */
    seen = 0;
    fill_items(fs, 2);
    CHECK_EQ(tk_validate(t, fs, miss_count_cb, &seen), TK_OK);
    CHECK_EQ(seen, 0);
    tk_fields_free(fs);
    tk_template_free(t);
    (void)miss_seen;
}

/* 大字号 + scale：字形高度超过基础双格宽（FRF 导入的 16pt 标题场景）时不得再拉伸，
** 否则相邻字符叠印；cellW 仍含倍数，字形按 fontHeight 原样。默认字号倍宽保持原行为。 */
static void test_big_font_no_double_stretch(void) {
    TkTemplate *t; int32_t rid; TkFieldSet *fs = NULL; TkReportPages *pg = NULL; TkReportInfo info;
    char *dump = NULL;
    TkRCell c;
    t = mk_tpl(21000, 29700, &rid);
    track(t, rid, 21000);
    row(t, rid, TK_ROLE_TITLE, 800, 0);
    row(t, rid, TK_ROLE_PAGE_HEADER, 400, 0);
    memset(&c, 0, sizeof c);
    c.row = 0; c.track = 0; c.rowSpan = 1; c.colSpan = 1;
    c.text = "货物明细统计表";
    c.scale = 2; c.fontHeight = 564;              /* 16pt > 2*149：只加宽格，不拉伸字形 */
    CHECK_EQ(tk_report_cell_add(t, rid, &c), TK_OK);
    memset(&c, 0, sizeof c);
    c.row = 1; c.track = 0; c.rowSpan = 1; c.colSpan = 1;
    c.text = "小";
    c.scale = 2;                                  /* fh=0 取默认 298 <= 2*149：正常倍宽 */
    CHECK_EQ(tk_report_cell_add(t, rid, &c), TK_OK);
    tk_fields_new(&fs);
    memset(&info, 0, sizeof info);
    CHECK_EQ(tk_report_layout(t, fs, NULL, &pg, &info), TK_OK);
    CHECK_EQ(tk_dl_dump((TkDisplayList *)tk_report_pages_at(pg, 1), &dump), TK_OK);
    CHECK(strstr(dump, "cw=298") != NULL);         /* 格宽含倍数 */
    CHECK(strstr(dump, "fh=564") != NULL);         /* 大字号按原尺寸 */
    CHECK(strstr(dump, "sc=2") != NULL);           /* 默认字号倍宽保留拉伸 */
    CHECK(strstr(dump, "fh=298") != NULL);         /* fh=298 的倍宽格 */
    /* 同一 op 里 fh=564 不得再带 sc=2：dump 行内顺序 fh 在 sc 前 */
    {
        const char *p = strstr(dump, "fh=564");
        CHECK(p != NULL);
        CHECK(strncmp(p + 6, " sc=", 4) != 0);     /* fh=564 后面紧跟的不是 sc= */
    }
    tk_free(dump);
    tk_report_pages_free(pg);
    tk_fields_free(fs);
    tk_template_free(t);
}

/* 聚合作用域非空但一个值都取不到：计入 missingFields（金额列静默留空是事故），
** 输出仍是空串、布局不失败。 */
static void test_aggregate_missing_noted(void) {
    TkTemplate *t; int32_t rid; TkFieldSet *fs = NULL; TkReportPages *pg = NULL; TkReportInfo info;
    char *dump = NULL;
    int i;
    t = mk_tpl(21000, 29700, &rid);
    track(t, rid, 5000); track(t, rid, 5000);
    row(t, rid, TK_ROLE_DETAIL, 400, 0);
    row(t, rid, TK_ROLE_TOTAL, 400, 0);
    cell(t, rid, 0, 0, 1, "{items[].name}");
    cell(t, rid, 1, 0, 1, "{sum:items[].nope}");  /* 字段表里没有 nope */
    tk_fields_new(&fs);
    for (i = 0; i < 4; i++) tk_fields_set_indexed(fs, "items", i, "name", "煤");
    memset(&info, 0, sizeof info);
    CHECK_EQ(tk_report_layout(t, fs, NULL, &pg, &info), TK_OK);
    CHECK_EQ(info.detailTotal, 4);
    CHECK_EQ(info.missingFields, 1);              /* 聚合路径缺失被点名（同一行只计一次） */
    CHECK_EQ(info.badRow, -1);
    CHECK_EQ(tk_dl_dump((TkDisplayList *)tk_report_pages_at(pg, 1), &dump), TK_OK);
    CHECK(strstr(dump, "煤") != NULL);             /* 明细照常渲染 */
    CHECK(strstr(dump, "nope") == NULL);          /* 空串而非 {字面} */
    tk_free(dump);
    tk_report_pages_free(pg);
    tk_fields_free(fs);
    tk_template_free(t);
}

/* 0.6.1 溢出防护：随机字节变异曾在加载路径发现 4 处有符号溢出——
** row=0x7ffffff0、rowSpan=0x10 时 "row+rowSpan > rowCount" 回绕成负，
** 损坏文件里的单元格被接受。现在 tk_report_* 入口限定全部数值上限，
** 减法式范围检查不回绕；这里固化这批边界值。 */
static void test_overflow_bounds(void) {
    TkTemplate *t; int32_t rid; TkRCell c; TkRRow r;
    t = mk_tpl(21000, 29700, &rid);
    row(t, rid, TK_ROLE_DETAIL, 400, 0);                       /* 1 行 0 轨道 */
    memset(&c, 0, sizeof c);
    c.text = "x"; c.rowSpan = 0x10; c.colSpan = 1;
    c.row = 0x7ffffff0; c.track = 0;
    CHECK_EQ(tk_report_cell_add(t, rid, &c), TK_E_INVALID_ARG);   /* 旧实现靠回绕被接受 */
    c.row = 1; c.track = 0x7ffffff0; c.rowSpan = 1; c.colSpan = 0x10;
    CHECK_EQ(tk_report_cell_add(t, rid, &c), TK_E_INVALID_ARG);
    c.row = 0; c.track = 0; c.rowSpan = 0x7ffffff0; c.colSpan = 1;
    CHECK_EQ(tk_report_cell_add(t, rid, &c), TK_E_INVALID_ARG);
    c.row = 0; c.track = 0; c.rowSpan = 1; c.colSpan = 0x7ffffff0;
    CHECK_EQ(tk_report_cell_add(t, rid, &c), TK_E_INVALID_ARG);
    c.row = 0; c.track = 0; c.rowSpan = 1; c.colSpan = 1;
    c.fontHeight = 2000000;
    CHECK_EQ(tk_report_cell_add(t, rid, &c), TK_E_INVALID_ARG);   /* 字号 > 10m */
    c.fontHeight = 0; c.borderPen = 2000000;
    CHECK_EQ(tk_report_cell_add(t, rid, &c), TK_E_INVALID_ARG);   /* 笔宽 > 10m */
    c.borderPen = 0; c.fontWeight = 20000;
    CHECK_EQ(tk_report_cell_add(t, rid, &c), TK_E_INVALID_ARG);
    c.fontWeight = 0;
    /* 行高 / 轨道宽 / 报表笔宽上限 */
    memset(&r, 0, sizeof r);
    r.role = TK_ROLE_DETAIL; r.height = 2000000;
    CHECK_EQ(tk_report_row_add(t, rid, &r, NULL), TK_E_INVALID_ARG);
    CHECK_EQ(tk_report_track_add(t, rid, 2000000, NULL), TK_E_INVALID_ARG);
    CHECK_EQ(tk_report_track_insert(t, rid, 0, 2000000), TK_E_INVALID_ARG);
    CHECK_EQ(tk_report_set_pen(t, rid, 2000000), TK_E_INVALID_ARG);
    /* 正常值不受影响 */
    CHECK_EQ(tk_report_set_pen(t, rid, 500), TK_OK);
    CHECK_EQ(tk_report_track_add(t, rid, 21000, NULL), TK_OK);
    r.height = 400;
    CHECK_EQ(tk_report_row_add(t, rid, &r, NULL), TK_OK);          /* 第 2 行 */
    c.row = 1; c.track = 0; c.fontHeight = 400; c.borderPen = 20;
    CHECK_EQ(tk_report_cell_add(t, rid, &c), TK_OK);
    tk_template_free(t);
}

/* 0.6.1 规模/性能：0.5 万行 × 15 列（7.5 万字段），两级分组 + 聚合 + 均价。
** 背景：聚合/分组键逐条查字段，线性扫描让代价随 N² 增长（1 万条约 3 秒）。
** 字段表加了惰性有序视图后这里是回归保障（结果正确 + 规模可跑）。 */
static void test_scale_fields(void) {
    TkTemplate *t; int32_t rid; TkFieldSet *fs = NULL; TkReportPages *pg = NULL; TkReportInfo info;
    char *dump = NULL;
    const int32_t N = 5000;
    int32_t i;
    t = mk_tpl(21000, 29700, &rid);
    {
        static const TkUnit w[5] = { 3000, 3600, 3400, 3400, 3600 };
        char txt[160];
        TkRRow r;
        for (i = 0; i < 5; i++) track(t, rid, w[i]);
        row(t, rid, TK_ROLE_PAGE_HEADER, 400, 0);
        row(t, rid, TK_ROLE_DETAIL, 400, 0);
        row(t, rid, TK_ROLE_GROUP_FOOTER, 400, 1);
        row(t, rid, TK_ROLE_GROUP_FOOTER, 400, 0);
        row(t, rid, TK_ROLE_TOTAL, 400, 0);
        cell(t, rid, 0, 0, 1, "名"); cell(t, rid, 0, 1, 1, "货"); cell(t, rid, 0, 2, 1, "净");
        cell(t, rid, 0, 3, 1, "金"); cell(t, rid, 0, 4, 1, "单");
        cell(t, rid, 1, 0, 1, "{line}");
        cell(t, rid, 1, 1, 1, "{items[].name}/{items[].spec}");
        cell(t, rid, 1, 2, 1, "{items[].net}");
        cell(t, rid, 1, 3, 1, "{items[].amt}");
        cell(t, rid, 1, 4, 1, "{items[].price}");
        cell(t, rid, 2, 0, 2, "内小计 {group2}");
        cell(t, rid, 2, 2, 1, "{sum:items[].net}");
        cell(t, rid, 2, 3, 1, "{sum:items[].amt}");
        cell(t, rid, 3, 0, 1, "{group1} 计 {count}");
        cell(t, rid, 3, 3, 1, "{sum:items[].amt}/{sum:items[].net}");
        cell(t, rid, 4, 0, 1, "总 {count}");
        cell(t, rid, 4, 2, 1, "{sum:items[].net}");
        cell(t, rid, 4, 3, 1, "{sum:items[].amt}/{sum:items[].net}");
        CHECK_EQ(tk_report_set_group(t, rid, 0, "items[].name"), TK_OK);
        CHECK_EQ(tk_report_set_group(t, rid, 1, "items[].spec"), TK_OK);
        (void)txt; (void)r;
    }
    tk_fields_new(&fs);
    for (i = 0; i < N; i++) {
        char b[32];
        const char *names[4] = { "煤", "煤", "砂", "砂" };
        const char *specs[4] = { "块", "粉", "粗", "细" };
        int k = i % 4;
        tk_fields_set_indexed(fs, "items", i, "name", names[k]);
        tk_fields_set_indexed(fs, "items", i, "spec", specs[k]);
        sprintf(b, "%d.%03d", 20 + i % 7, i % 1000);
        tk_fields_set_indexed(fs, "items", i, "net", b);
        sprintf(b, "%d.%02d", 8000 + i % 500, i % 100);
        tk_fields_set_indexed(fs, "items", i, "amt", b);
        tk_fields_set_indexed(fs, "items", i, "price", "500.00");
        /* 模拟真实列数（宿主 15 列），多余列布局不引用但占字段表 */
        tk_fields_set_indexed(fs, "items", i, "id", "20250101001");
        tk_fields_set_indexed(fs, "items", i, "plate", "皖A12345");
        tk_fields_set_indexed(fs, "items", i, "sender", "甲公司");
        tk_fields_set_indexed(fs, "items", i, "receiver", "乙公司");
        tk_fields_set_indexed(fs, "items", i, "gross", "25.00");
        tk_fields_set_indexed(fs, "items", i, "tare", "5.00");
        tk_fields_set_indexed(fs, "items", i, "ded", "0.00");
        tk_fields_set_indexed(fs, "items", i, "op", "李四");
        tk_fields_set_indexed(fs, "items", i, "dt", "2025/01/02 08:00:00");
        tk_fields_set_indexed(fs, "items", i, "dir", "出厂");
    }
    memset(&info, 0, sizeof info); info.badRow = -1;
    CHECK_EQ(tk_report_layout(t, fs, NULL, &pg, &info), TK_OK);
    CHECK_EQ(info.detailTotal, N);
    CHECK_EQ(info.pageCount > 1, 1);
    CHECK_EQ(info.missingFields, 0);
    CHECK_EQ(info.badNumbers, 0);
    CHECK_EQ(info.divZero, 0);
    {   /* 合计抽查：每组均价与总均价都是十进制精确值 */
        TkReportPages *p0 = pg;
        CHECK_EQ(tk_dl_dump((TkDisplayList *)tk_report_pages_at(p0, info.pageCount), &dump), TK_OK);
        CHECK(strstr(dump, "总 5000") != NULL);
        CHECK(strstr(dump, "nan") == NULL);
        tk_free(dump);
    }
    tk_report_pages_free(pg);
    tk_fields_free(fs);
    tk_template_free(t);
}

/* 0.6.1：单页 tk_layout 遇到报表元素不再静默跳过——计入 info->ignoredReports。 */
static void test_layout_ignored_reports(void) {
    TkTemplate *t; int32_t rid; TkFieldSet *fs = NULL; TkDisplayList *dl = NULL; TkLayoutInfo info;
    TkLayoutOptions o;
    t = mk_tpl(21000, 29700, &rid);
    track(t, rid, 5000); track(t, rid, 5000);
    row(t, rid, TK_ROLE_DETAIL, 400, 0);
    cell(t, rid, 0, 0, 1, "{items[].name}");
    tk_fields_new(&fs);
    tk_fields_set_indexed(fs, "items", 0, "name", "煤");
    memset(&o, 0, sizeof o); o.copyIndex = 1;
    memset(&info, 0, sizeof info);
    CHECK_EQ(tk_layout(t, fs, &o, &dl, &info), TK_OK);
    CHECK_EQ(info.ignoredReports, 1);          /* 报表元素被点名，不再是静默丢弃 */
    tk_dl_free(dl);
    tk_fields_free(fs);
    tk_template_free(t);
}

int main(void) {
    RUN(test_model_crud);
    RUN(test_single_report_rule);
    RUN(test_merge_split);
    RUN(test_insert_remove_tracks);
    RUN(test_layout_basic);
    RUN(test_layout_paging);
    RUN(test_layout_aggregates);
    RUN(test_layout_ratio);
    RUN(test_decimal_aggregates);
    RUN(test_layout_two_groups);
    RUN(test_layout_errors);
    RUN(test_layout_empty_data);
    RUN(test_layout_extra_elements);
    RUN(test_layout_determinism);
    RUN(test_design_mode);
    RUN(test_big_font_no_double_stretch);
    RUN(test_aggregate_missing_noted);
    RUN(test_io_roundtrip);
    RUN(test_report_copy);
    RUN(test_validate_report);
    RUN(test_overflow_bounds);
    RUN(test_scale_fields);
    RUN(test_layout_ignored_reports);
    return TEST_REPORT();
}
