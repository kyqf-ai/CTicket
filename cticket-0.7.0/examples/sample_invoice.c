/* 生成示例模板与示例数据（跨平台）：
**   sample_invoice [out.ctkt] [out_data.txt]
** 版面：9.5x5.5 英寸（半张连续纸）送货单，3 联，10cpi / 6lpi，共 95 列 x 33 行。
** 演示：网格文本、字段、表格（1 表头 + 10 明细行，自动展开与分页）、内置字段 copy.name。 */
#include <stdio.h>
#include <string.h>
#include "cticket.h"

static void text(TkTemplate *t, TkElemType type, int row, int col, int span, const char *s, TkAlign al) {
    TkElemDesc d;
    memset(&d, 0, sizeof d);
    d.type = type; d.text = s; d.row = row; d.col = col; d.span = span; d.align = al;
    if (tk_template_elem_add(t, &d, NULL) != TK_OK) fprintf(stderr, "add failed: %s\n", s);
}
#define LABEL(r, c, sp, s) text(t, TK_ELEM_TEXT,  r, c, sp, s, TK_ALIGN_LEFT)
#define FIELD(r, c, sp, s, al) text(t, TK_ELEM_FIELD, r, c, sp, s, al)

int main(int argc, char **argv) {
    const char *tplPath = argc > 1 ? argv[1] : "invoice.ctkt";
    const char *dataPath = argc > 2 ? argv[2] : "invoice_data.txt";
    TkTemplateMeta m;
    TkTemplate *t = NULL;
    TkElemDesc d;
    TkFieldDecl fd;
    int32_t id, i;
    FILE *f;
    TkResult r;
    static const char *decl[][2] = { {"no", "单号"}, {"date", "日期"}, {"customer", "客户名称"}, {"phone", "电话"},
        {"total", "合计小写"}, {"total_cn", "合计大写"}, {"maker", "制单人"}, {"items[].name", "品名"},
        {"items[].spec", "规格"}, {"items[].qty", "数量"}, {"items[].price", "单价"}, {"items[].amount", "金额"} };

    memset(&m, 0, sizeof m);
    m.name = "送货单"; m.paperW = 24130; m.paperH = 13970; m.copies = 3;
    m.grid.cpi = TK_CPI_10; m.grid.lpi = TK_LPI_6; m.defaultFont = "SimSun";
    r = tk_template_new(&m, &t);
    if (r != TK_OK) { fprintf(stderr, "new: %s\n", tk_strerror(r)); return 1; }
    tk_template_set_copy_name(t, 0, "存根联");
    tk_template_set_copy_name(t, 1, "客户联");
    tk_template_set_copy_name(t, 2, "回单联");
    for (i = 0; i < (int)(sizeof decl / sizeof decl[0]); i++) {
        memset(&fd, 0, sizeof fd);                      /* 结构体只做逐字段赋值的代码必须先清零：0.6.0 尾追加了 fmt */
        fd.name = decl[i][0]; fd.sample = ""; fd.desc = decl[i][1];
        tk_template_decl_add(t, &fd);
    }

    text(t, TK_ELEM_TEXT, 1, 30, 36, "送 货 单", TK_ALIGN_CENTER);
    FIELD(1, 78, 14, "copy.name", TK_ALIGN_RIGHT);                 /* 内置字段：存根联/客户联/回单联 */
    LABEL(3, 2, 6, "单号:");   FIELD(3, 8, 20, "no", TK_ALIGN_LEFT);
    LABEL(3, 60, 6, "日期:");  FIELD(3, 66, 20, "date", TK_ALIGN_LEFT);
    LABEL(4, 2, 6, "客户:");   FIELD(4, 8, 50, "customer", TK_ALIGN_LEFT);
    LABEL(4, 60, 6, "电话:");  FIELD(4, 66, 20, "phone", TK_ALIGN_LEFT);

    memset(&d, 0, sizeof d);                                        /* 明细表：x=2..92 列，顶在第 6 行 */
    d.type = TK_ELEM_TABLE;
    d.rect.left = tk_grid_x(&m.grid, 2); d.rect.right = tk_grid_x(&m.grid, 92);
    d.rect.top = tk_grid_y(&m.grid, 6);  d.rect.bottom = d.rect.top + 11 * 423;
    d.rows = 11; d.cols = 5; d.rowHeight = 423; d.gridPen = 14; d.headerRows = 1; d.repeatRows = 10;
    tk_template_elem_add(t, &d, &id);
    tk_template_table_set_colwidth(t, id, 0, 30 * 254);             /* 品名 30 格 */
    tk_template_table_set_colwidth(t, id, 1, 14 * 254);             /* 规格 */
    tk_template_table_set_colwidth(t, id, 2, 10 * 254);             /* 数量 */
    tk_template_table_set_colwidth(t, id, 3, 14 * 254);             /* 单价；金额列等分剩余 */
    tk_template_table_set_cell(t, id, 1, 0, "items[].name");        /* 只绑定第一明细行，自动展开 10 行 */
    tk_template_table_set_cell(t, id, 1, 1, "items[].spec");
    tk_template_table_set_cell(t, id, 1, 2, "items[].qty");
    tk_template_table_set_cell(t, id, 1, 3, "items[].price");
    tk_template_table_set_cell(t, id, 1, 4, "items[].amount");
    LABEL(6, 2, 8, "品名");  LABEL(6, 32, 8, "规格");  LABEL(6, 46, 8, "数量");
    LABEL(6, 56, 8, "单价");  LABEL(6, 70, 8, "金额");

    LABEL(18, 2, 12, "合计(大写):");  FIELD(18, 14, 44, "total_cn", TK_ALIGN_LEFT);
    LABEL(18, 60, 6, "小写:");        FIELD(18, 66, 20, "total", TK_ALIGN_LEFT);
    LABEL(20, 2, 6, "制单:");         FIELD(20, 8, 14, "maker", TK_ALIGN_LEFT);
    LABEL(20, 40, 12, "收货人签字:");

    r = tk_template_save(t, tplPath);
    tk_template_free(t);
    if (r != TK_OK) { fprintf(stderr, "save %s: %s\n", tplPath, tk_strerror(r)); return 1; }

    f = fopen(dataPath, "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", dataPath); return 1; }
    fprintf(f, "# 示例数据（UTF-8，key=value）。12 条明细 > 10 行，演示分页。\n");
    fprintf(f, "no=SH20260001\ndate=2026-12-11\ncustomer=上海示例贸易有限公司\nphone=021-12345678\n");
    fprintf(f, "maker=王芳\ntotal=3,486.00\ntotal_cn=叁仟肆佰捌拾陆元整\n");
    for (i = 0; i < 12; i++) {
        fprintf(f, "items[%d].name=商品%02d 号 A4 复写纸\nitems[%d].spec=500张/包\nitems[%d].qty=%d\nitems[%d].price=%d.50\nitems[%d].amount=%d.00\n",
                (int)i, (int)i + 1, (int)i, (int)i, (int)i + 1, (int)i, 20 + (int)i, (int)i, (int)(i + 1) * (20 + i));
    }
    fclose(f);
    printf("wrote %s and %s\n", tplPath, dataPath);
    return 0;
}
