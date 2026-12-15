/* live_core 测试：文件监视去抖、出错保留旧模板、恢复、点击说明。用真实临时文件。 */
#include <stdlib.h>
#include "../examples/live_core.h"
#include "tk_test.h"

#define SCRIPT "live_t_script.ctks"
#define DATA   "live_t_data.txt"

static void put(const char *path, const char *s) { FILE *f = fopen(path, "wb"); fputs(s, f); fclose(f); }
static int poll2(LiveSession *s) { int r = live_poll(s); if (r != 0) return -r; return live_poll(s); }   /* 第 1 次必为 0（去抖），返回第 2 次的结果 */

static const char *V1 =
    "template name=\"T\" paper=100x50 copies=3\n"
    "text row=1 col=2 span=10 text=\"Hello\"\n"
    "table left=10 top=20 right=60 bottom=40 rows=2 cols=2 rowh=5 pen=0.14 header=1 repeat=1\n"
    "cell row=1 col=0 path=\"items[].name\"\n"
    "field row=5 col=0 span=8 path=\"customer\"\n";

static void test_session(void) {
    LiveSession s; int r;
    remove(SCRIPT); remove(DATA);
    put(SCRIPT, V1); put(DATA, "customer=Zhang\nitems[0].name=apple\n");
    CHECK_EQ(live_open(&s, SCRIPT, DATA, 2), TK_OK);
    CHECK(s.tpl != NULL && !s.hasError); CHECK_EQ(s.generation, 1); CHECK_EQ(tk_template_elem_count(s.tpl), 3);
    CHECK(strstr(s.status, "3 个元素") != NULL); CHECK_EQ(s.opt.copyIndex, 2);
    CHECK_STR(tk_fields_get(s.fields, "customer"), "Zhang");

    CHECK_EQ(live_poll(&s), 0); CHECK_EQ(live_poll(&s), 0);                    /* 无变化 */

    /* 有效修改：去抖——第 1 次轮询只记录，第 2 次才加载 */
    put(SCRIPT, "template name=\"T\" paper=100x50 copies=3\ntext row=1 col=2 span=10 text=\"Hello World\"\n");
    CHECK_EQ(live_poll(&s), 0); CHECK_EQ(s.generation, 1);
    CHECK_EQ(live_poll(&s), 1); CHECK_EQ(s.generation, 2); CHECK_EQ(tk_template_elem_count(s.tpl), 1); CHECK(!s.hasError);
    CHECK_EQ(live_poll(&s), 0);

    /* 写到一半又变了：去抖重新计时，不会加载中间状态 */
    put(SCRIPT, "template name=\"T\" paper=100x50\n");
    CHECK_EQ(live_poll(&s), 0);
    put(SCRIPT, "template name=\"T\" paper=100x50 copies=2\ntext row=0 col=0 span=3 text=\"A\"\ntext row=1 col=0 span=3 text=\"B\"\n");
    CHECK_EQ(live_poll(&s), 0); CHECK_EQ(s.generation, 2);
    CHECK_EQ(live_poll(&s), 1); CHECK_EQ(tk_template_elem_count(s.tpl), 2);

    /* 脚本出错：保留上一次正确的模板，status 带行号，同一份坏文件不重试 */
    { TkTemplate *good = s.tpl; int g = s.generation;
      put(SCRIPT, "template name=\"T\" paper=100x50\ntext row=0 col=0 span=3 text=\"A\"\ntext row=oops col=0 span=3 text=\"B\"\n");
      r = poll2(&s); CHECK_EQ(r, 2);
      CHECK(s.hasError && s.tpl == good && s.generation == g);
      CHECK(strstr(s.status, "脚本错误") != NULL && strstr(s.status, "line 3") != NULL && strstr(s.status, "bad integer for 'row'") != NULL);
      CHECK_EQ(tk_template_elem_count(s.tpl), 2);
      CHECK_EQ(live_poll(&s), 0); CHECK_EQ(live_poll(&s), 0);                         /* 不反复重试 */
    }
    /* 修好后自动恢复 */
    put(SCRIPT, V1);
    CHECK_EQ(poll2(&s), 1); CHECK(!s.hasError); CHECK_EQ(tk_template_elem_count(s.tpl), 3);

    /* 数据文件变化 */
    put(DATA, "customer=Li\nitems[0].name=pear\nitems[1].name=fig\n");
    CHECK_EQ(poll2(&s), 1); CHECK_STR(tk_fields_get(s.fields, "customer"), "Li"); CHECK_STR(tk_fields_get(s.fields, "items[1].name"), "fig");
    /* 数据文件消失：报错并保留旧数据 */
    remove(DATA);
    CHECK_EQ(poll2(&s), 2); CHECK(s.hasError && strstr(s.status, "数据错误") != NULL); CHECK_STR(tk_fields_get(s.fields, "customer"), "Li");
    put(DATA, "customer=Wang\n");
    CHECK_EQ(poll2(&s), 1); CHECK_STR(tk_fields_get(s.fields, "customer"), "Wang"); CHECK(!s.hasError);

    /* F5 强制刷新 */
    { int g = s.generation; CHECK_EQ(live_force(&s), 1); CHECK_EQ(s.generation, g + 1); }
    /* 联序号夹紧 */
    CHECK_EQ(live_set_copy(&s, 99), 1); CHECK_EQ(s.opt.copyIndex, 3);
    CHECK_EQ(live_set_copy(&s, 0), 1);  CHECK_EQ(s.opt.copyIndex, 1);
    CHECK_EQ(live_set_copy(&s, 1), 0);
    live_free(&s);
    remove(SCRIPT); remove(DATA);
}

static void test_open_with_missing_or_bad_files(void) {
    LiveSession s;
    remove(SCRIPT); remove(DATA);
    CHECK_EQ(live_open(&s, SCRIPT, DATA, 1), TK_OK);                           /* 文件还不存在也能先打开 */
    CHECK(s.tpl == NULL && s.hasError); CHECK(strstr(s.status, "无法读取脚本") != NULL);
    put(SCRIPT, V1); put(DATA, "a=1\n");
    CHECK_EQ(poll2(&s), 1); CHECK(s.tpl != NULL && !s.hasError);               /* 出现后自动加载 */
    live_free(&s);
    put(SCRIPT, "nonsense\n"); put(DATA, "a=1\n");
    CHECK_EQ(live_open(&s, SCRIPT, DATA, 1), TK_OK); CHECK(s.tpl == NULL && s.hasError); CHECK(strstr(s.status, "must be the first") != NULL);
    live_free(&s);
    CHECK_EQ(live_open(&s, NULL, DATA, 1), TK_E_INVALID_ARG);
    remove(SCRIPT); remove(DATA);
}

static void test_describe(void) {
    LiveSession s; TkHit h; char buf[1024];
    remove(SCRIPT); remove(DATA);
    put(SCRIPT, V1); put(DATA, "customer=Zhang\n");
    live_open(&s, SCRIPT, DATA, 1);
    /* 元素 id 与脚本行号：text=1(第2行) table=2(第3行) field=3(第5行，第4行是 cell) */
    CHECK_EQ(cs_map_line(&s.map, 1), 2); CHECK_EQ(cs_map_line(&s.map, 2), 3); CHECK_EQ(cs_map_line(&s.map, 3), 5); CHECK_EQ(cs_map_line(&s.map, 9), 0);

    /* 点在文本上：x=508(第2列) y=423(第1行) */
    tk_hit_test(s.tpl, 600, 500, 0, &h); CHECK_EQ(h.elemId, 1);
    live_describe(&s, &h, buf, sizeof buf);
    CHECK(strncmp(buf, "#1  text  row=1 col=2 span=10", 29) == 0);
    CHECK(strstr(buf, "text=\"Hello\"") != NULL); CHECK(strstr(buf, "脚本第 2 行") != NULL);
    CHECK(strstr(buf, "x=6.00mm y=5.00mm") != NULL); CHECK(strstr(buf, "网格 行1 列2") != NULL);
    CHECK(strchr(buf, '\n') != NULL && strchr(strchr(buf, '\n') + 1, '\n') == NULL);        /* 恰好两行 */

    /* 点在表格单元格上：表格 left=10 top=20 right=60 -> xs=1000,3500,6000  ys=2000,2500,3000 -> 点(1500,2700)=行1列0 */
    tk_hit_test(s.tpl, 1500, 2700, 0, &h); CHECK(h.elemId == 2 && h.cellRow == 1 && h.cellCol == 0);
    live_describe(&s, &h, buf, sizeof buf);
    CHECK(strstr(buf, "脚本第 3 行") != NULL); CHECK(strstr(buf, "单元格(行1,列0) 绑定 \"items[].name\"") != NULL);
    CHECK(strstr(buf, "table left=10.00") != NULL && strchr(buf, '\n') == strrchr(buf, '\n'));   /* 表格只取语句首行 */
    tk_hit_test(s.tpl, 4000, 2200, 0, &h);                                                       /* 行0列1，未绑定 */
    live_describe(&s, &h, buf, sizeof buf); CHECK(strstr(buf, "单元格(行0,列1) 未绑定") != NULL);

    /* 空字段（值存在也无所谓）：row=5 col=0 -> y=tk_grid_y(5)=2117 */
    tk_hit_test(s.tpl, 100, 2200, 0, &h); CHECK_EQ(h.elemId, 3);
    live_describe(&s, &h, buf, sizeof buf); CHECK(strstr(buf, "field row=5 col=0 span=8") != NULL && strstr(buf, "脚本第 5 行") != NULL);

    /* 空白处 / 纸张之外 */
    tk_hit_test(s.tpl, 9000, 4500, 0, &h); live_describe(&s, &h, buf, sizeof buf);
    CHECK(strncmp(buf, "空白处\n", 10) == 0); CHECK(strstr(buf, "纸张之外") == NULL);
    tk_hit_test(s.tpl, 12000, 4500, 0, &h); live_describe(&s, &h, buf, sizeof buf); CHECK(strstr(buf, "纸张之外") != NULL);
    /* 缓冲很小：不溢出、有结尾 */
    { char tiny[12]; memset(tiny, 'x', sizeof tiny); live_describe(&s, &h, tiny, sizeof tiny); CHECK(memchr(tiny, 0, sizeof tiny) != NULL); }
    live_free(&s); remove(SCRIPT); remove(DATA);
}

int main(void) { RUN(test_session); RUN(test_open_with_missing_or_bad_files); RUN(test_describe); return TEST_REPORT(); }
