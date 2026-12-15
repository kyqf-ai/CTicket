/* dist 单文件发布形态的独立冒烟测试：只包含 dist/cticket.h，只调用公开 API，
** 编译时链接 dist/cticket.c（不链接 src/），用来证明"拷贝两个文件即可用"。 */
#include "cticket.h"
#include <stdio.h>
#include <string.h>

static int checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
#define CHECK_EQ(a, b) CHECK((a) == (b))

int main(void) {
    TkTemplate *t = NULL, *t2 = NULL;
    TkTemplateMeta m;
    TkElemDesc d;
    TkFieldSet *fs = NULL;
    TkDisplayList *dl = NULL;
    TkLayoutInfo li;
    TkBitmap *bm = NULL;
    TkHit hit;
    TkRect r;
    TkPrinterProfile prof;
    char *dump = NULL;
    void *data = NULL;
    size_t len = 0;
    int32_t id = 0;

    CHECK(strcmp(tk_version(), CTICKET_VERSION) == 0);
    CHECK_EQ(tk_version_number(), CTICKET_VERSION_NUMBER);
    CHECK(strcmp(tk_strerror(TK_OK), "ok") == 0);
    CHECK(TK_STRIDE_1BPP(33) == 8);
    CHECK_EQ(tk_mm_to_px(2540, 180), 180);

    memset(&m, 0, sizeof m);
    m.name = "dist-smoke"; m.paperW = TK_MM(100); m.paperH = TK_MM(50); m.copies = 1;
    m.grid.cpi = TK_CPI_10; m.grid.lpi = TK_LPI_6;
    CHECK_EQ(tk_template_new(&m, &t), TK_OK);
    CHECK(t != NULL);

    memset(&d, 0, sizeof d);
    d.type = TK_ELEM_TEXT; d.text = "hello"; d.row = 0; d.col = 0; d.span = 5;
    CHECK_EQ(tk_template_elem_add(t, &d, &id), TK_OK);
    CHECK(id > 0);
    memset(&d, 0, sizeof d);
    d.type = TK_ELEM_LINE; d.rect.left = TK_MM(10); d.rect.top = TK_MM(20); d.rect.right = TK_MM(80); d.rect.bottom = TK_MM(20);
    d.penWidth = 28; d.vertical = 0;
    CHECK_EQ(tk_template_elem_add(t, &d, NULL), TK_OK);
    memset(&d, 0, sizeof d);
    d.type = TK_ELEM_TABLE; d.rect.left = TK_MM(5); d.rect.top = TK_MM(25); d.rect.right = TK_MM(90); d.rect.bottom = TK_MM(45);
    d.rows = 2; d.cols = 2; d.rowHeight = TK_MM(4); d.gridPen = 20; d.headerRows = 1; d.repeatRows = 1;
    CHECK_EQ(tk_template_elem_add(t, &d, &id), TK_OK);
    CHECK_EQ(tk_template_table_set_cell(t, id, 1, 0, "items[0].name"), TK_OK);
    CHECK_EQ(tk_template_table_set_colwidth(t, id, 0, TK_MM(40)), TK_OK);

    CHECK_EQ(tk_fields_new(&fs), TK_OK);
    CHECK_EQ(tk_fields_set(fs, "title", "标题"), TK_OK);
    CHECK_EQ(tk_fields_set_indexed(fs, "items", 0, "name", "A4 纸"), TK_OK);
    CHECK_EQ(tk_fields_count_indexed(fs, "items"), 1);
    CHECK(strcmp(tk_fields_get(fs, "items[0].name"), "A4 纸") == 0);

    memset(&li, 0, sizeof li);
    CHECK_EQ(tk_layout(t, fs, NULL, &dl, &li), TK_OK);
    CHECK(dl != NULL && tk_dl_count(dl) >= 3);
    CHECK_EQ(li.truncatedTexts, 0);
    CHECK_EQ(tk_dl_dump(dl, &dump), TK_OK);
    CHECK(dump != NULL && strstr(dump, "TEXT") != NULL);
    tk_free(dump);

    CHECK_EQ(tk_elem_bounds(t, 1, &r), TK_OK);
    CHECK_EQ(tk_hit_test(t, r.left + 1, r.top + 1, 10, &hit), TK_OK);
    CHECK(hit.elemId == 1);

    CHECK_EQ(tk_raster_render(dl, 100, 100, NULL, &bm), TK_OK);
    CHECK(bm != NULL && bm->width > 0 && bm->height > 0);
    tk_bitmap_free(bm);

    CHECK_EQ(tk_template_save_mem(t, &data, &len), TK_OK);
    CHECK(data != NULL && len > 0);
    CHECK_EQ(tk_template_load_mem(data, len, 0, &t2), TK_OK);
    CHECK(t2 != NULL && tk_template_elem_count(t2) == tk_template_elem_count(t));
    tk_template_free(t2); t2 = NULL;
    CHECK_EQ(tk_template_load_mem(data, 4, 0, &t2), TK_E_FORMAT);
    CHECK(t2 == NULL);

    tk_profile_default(&prof);
    CHECK(prof.mode == TK_MODE_TEXT);

    /* 编辑器核心也在单文件形态里（事件进、重绘掩码出、撤销） */
    {
        TkEd *ed = NULL;
        TkEdEvent ev;
        TkEd *ed2 = NULL;
        CHECK_EQ(tked_new(t, NULL, &ed), TK_OK);
        memset(&ev, 0, sizeof ev);
        ev.type = TKED_EV_KEY; ev.key = TKED_K_A; ev.mods = TKED_MOD_CTRL;
        CHECK(tked_event(ed, &ev) != 0);
        CHECK_EQ(tked_sel_count(ed), 3);                     /* 文字+线条+表格 */
        ev.key = TKED_K_RIGHT; ev.mods = 0;
        CHECK(tked_event(ed, &ev) != 0);
        CHECK(tked_can_undo(ed));
        CHECK_EQ(tked_undo(ed), TK_OK);
        CHECK_EQ(tked_redo(ed), TK_OK);
        CHECK_EQ(tked_new(NULL, NULL, &ed2), TK_OK);
        CHECK(tked_template(ed2) != NULL);
        tked_free(ed2);
        tked_free(ed);
    }

    /* 公开 API 的错误路径也必须可用（不依赖内部头） */
    CHECK_EQ(tk_template_new(NULL, NULL), TK_E_INVALID_ARG);
    CHECK_EQ(tk_import_frf("\0\0\0\0", 4, NULL, NULL, NULL), TK_E_INVALID_ARG);

    tk_free(data);
    tk_dl_free(dl);
    tk_template_free(t2);
    tk_template_free(t);
    tk_fields_free(fs);

    printf("%d checks, %d failure(s)\n", checks, fails);
    return fails != 0;
}
