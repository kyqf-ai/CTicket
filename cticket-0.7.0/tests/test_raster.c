/* tk_raster 测试：原语、渲染、字形隔离。使用内部头以访问 tkI_bmp_*。 */
#include <stdlib.h>
#include "tk_internal.h"
#include "tk_test.h"

static int px(const TkBitmap *b, int x, int y) { return (b->bits[(size_t)y * b->stride + (x >> 3)] >> (7 - (x & 7))) & 1; }
static int count_black(const TkBitmap *b) {
    int x, y, n = 0;
    for (y = 0; y < b->height; y++) for (x = 0; x < b->width; x++) n += px(b, x, y);
    return n;
}

static void test_mm_to_px(void) {
    CHECK_EQ(tk_mm_to_px(2540, 180), 180); CHECK_EQ(tk_mm_to_px(0, 300), 0);
    CHECK_EQ(tk_mm_to_px(1270, 180), 90);  CHECK_EQ(tk_mm_to_px(14, 180), 1);
    CHECK_EQ(tk_mm_to_px(7, 180), 0);      CHECK_EQ(tk_mm_to_px(8, 180), 1);
    CHECK_EQ(tk_mm_to_px(-2540, 180), -180); CHECK_EQ(tk_mm_to_px(-8, 180), -1);   /* 对称取整 */
    CHECK_EQ(tk_mm_to_px(24130, 360), 3420);                                         /* 9.5 英寸 @360 */
}
static void test_bitmap_new(void) {
    TkBitmap *b = (TkBitmap *)1;
    CHECK_EQ(tkI_bitmap_new(33, 5, 180, 360, &b), TK_OK);
    CHECK_EQ(b->stride, 8); CHECK_EQ(b->bitsLen, 40); CHECK_EQ(b->dpiY, 360); CHECK_EQ(count_black(b), 0);
    tk_bitmap_free(b); tk_bitmap_free(NULL);
    CHECK_EQ(tkI_bitmap_new(0, 5, 1, 1, &b), TK_E_INVALID_ARG); CHECK(b == NULL);
    CHECK_EQ(tkI_bitmap_new(100000, 100000, 1, 1, &b), TK_E_LIMIT); CHECK(b == NULL);
}
static void test_primitives(void) {
    TkBitmap *b; uint8_t src[4] = {0x80, 0, 0, 0}; uint8_t two[8] = {0xC0, 0, 0, 0, 0x40, 0, 0, 0};
    tkI_bitmap_new(40, 20, 180, 180, &b);
    tkI_bmp_fill_rect(b, -2, -2, 5, 5);                                   /* 裁剪：只剩 3x3 */
    CHECK_EQ(count_black(b), 9); CHECK(px(b, 2, 2) && !px(b, 3, 3));
    tkI_bmp_fill_rect(b, 38, 18, 10, 10); CHECK(px(b, 39, 19));           /* 右下越界裁剪 */
    tkI_bmp_fill_rect(b, 5, 5, 0, 3); tkI_bmp_fill_rect(b, 5, 5, 3, -1);  /* 空矩形无操作 */
    CHECK_EQ(count_black(b), 9 + 4);
    tk_bitmap_free(b);

    tkI_bitmap_new(40, 20, 180, 180, &b);
    tkI_bmp_fill_rect(b, 3, 4, 30, 1);                                    /* 跨字节边界的长横条 */
    CHECK_EQ(count_black(b), 30); CHECK(!px(b, 2, 4) && px(b, 3, 4) && px(b, 32, 4) && !px(b, 33, 4));
    tk_bitmap_free(b);

    tkI_bitmap_new(40, 20, 180, 180, &b);
    tkI_bmp_line(b, 10, 10, 30, 10, 1);                                   /* 横线：含两端点 */
    CHECK_EQ(count_black(b), 21); CHECK(px(b, 10, 10) && px(b, 30, 10) && !px(b, 31, 10));
    tkI_bmp_line(b, 5, 2, 5, 8, 3);                                       /* 竖线粗 3，两端延伸 1 */
    CHECK(px(b, 4, 1) && px(b, 6, 9) && !px(b, 3, 5) && !px(b, 7, 5) && !px(b, 5, 10));
    tk_bitmap_free(b);

    tkI_bitmap_new(40, 20, 180, 180, &b);
    tkI_bmp_line(b, 0, 0, 10, 10, 1); CHECK_EQ(count_black(b), 11);       /* 斜线 */
    tk_bitmap_free(b);

    tkI_bitmap_new(16, 4, 180, 180, &b);
    tkI_bmp_blit_scaled(b, 0, 0, 8, 2, two, 2, 2, 4);                     /* 2x2 放大到 8x2：左上、右下 */
    /* 源行0=(1,1) 行1=(0,1)：放大后第 0 行 8 格全黑；第 1 行只有右半 4 格黑 */
    CHECK_EQ(count_black(b), 12); CHECK(px(b, 0, 0) && px(b, 7, 0) && !px(b, 0, 1) && !px(b, 3, 1) && px(b, 4, 1) && px(b, 7, 1));
    tk_bitmap_free(b);
    tkI_bitmap_new(16, 4, 180, 180, &b);
    tkI_bmp_blit_scaled(b, 2, 1, 4, 2, src, 1, 1, 4);                     /* 1x1 黑点放大 4x2 */
    CHECK_EQ(count_black(b), 8); CHECK(px(b, 2, 1) && px(b, 5, 2) && !px(b, 6, 2));
    tkI_bmp_blit_scaled(b, -100, -100, 4, 4, src, 1, 1, 4);               /* 完全在外：无操作 */
    CHECK_EQ(count_black(b), 8);
    tk_bitmap_free(b);

    tkI_bitmap_new(8, 2, 180, 180, &b);                                   /* OR 不清除、可裁剪 */
    tkI_bmp_fill_rect(b, 0, 0, 1, 1);
    tkI_bmp_or(b, -1, 0, two, 2, 2, 4);                                   /* 源(1,0)=1 落在 (0,0)；源(1,1)=1 落在 (0,1) */
    CHECK(px(b, 0, 0) && px(b, 0, 1)); CHECK_EQ(count_black(b), 2);
    tk_bitmap_free(b);
}

/* 假字形回调：记录参数，在矩形左上与右下角点画点；故意试图“清除”其它像素（OR 隔离应使其无效） */
typedef struct { int calls, w, h, x, y, dpiX; char text[16]; int fail; } FakeG;
static TkResult fake_draw(void *u, const TkOp *op, int32_t dpiX, int32_t dpiY, TkBitmap *dst, int32_t x, int32_t y, int32_t w, int32_t h) {
    FakeG *g = (FakeG *)u; (void)dpiY;
    g->calls++; g->w = dst->width; g->h = dst->height; g->x = x; g->y = y; g->dpiX = dpiX; strcpy(g->text, op->utf8);
    if (g->fail) return TK_E_PRINTER;
    memset(dst->bits, 0, (size_t)dst->bitsLen);                           /* 试图清除：只会清掉临时位图 */
    tkI_bmp_fill_rect(dst, x, y, 1, 1); tkI_bmp_fill_rect(dst, x + w - 1, y + h - 1, 1, 1);
    return TK_OK;
}
static TkDisplayList *make_dl(void) {
    /* dpi=254 => 1px = 10 单位。纸 1000x500 -> 100x50 px */
    TkDisplayList *dl; TkOp o; uint8_t img[4] = {0x80, 0, 0, 0};
    tkI_dl_new(1000, 500, &dl);
    memset(&o, 0, sizeof o); o.type = TK_OP_RECT; o.box.left = 100; o.box.top = 100; o.box.right = 900; o.box.bottom = 400; o.penWidth = 10;
    tkI_dl_push(dl, &o);
    memset(&o, 0, sizeof o); o.type = TK_OP_RECT; o.fill = 1; o.box.left = 200; o.box.top = 200; o.box.right = 300; o.box.bottom = 300;
    tkI_dl_push(dl, &o);
    memset(&o, 0, sizeof o); o.type = TK_OP_IMAGE; o.bits = img; o.imgW = 2; o.imgH = 1; o.box.left = 500; o.box.top = 300; o.box.right = 700; o.box.bottom = 350;
    tkI_dl_push(dl, &o);
    memset(&o, 0, sizeof o); o.type = TK_OP_TEXT; o.utf8 = "ABC"; o.box.left = 300; o.box.top = 100; o.box.right = 500; o.box.bottom = 200;
    tkI_dl_push(dl, &o);
    return dl;
}
static void test_render(void) {
    TkDisplayList *dl = make_dl(); TkBitmap *b, *b2; FakeG g; TkGlyphRasterizer gr; int n0;
    memset(&g, 0, sizeof g); gr.user = &g; gr.draw_text = fake_draw;
    CHECK_EQ(tk_raster_render(dl, 254, 254, NULL, &b), TK_OK);            /* 无字形：跳过文字 */
    CHECK_EQ(b->width, 100); CHECK_EQ(b->height, 50);
    CHECK(px(b, 10, 10) && px(b, 90, 10) && px(b, 50, 10) && px(b, 10, 40) && px(b, 90, 40));   /* 外框四边与四角 */
    CHECK(!px(b, 50, 25) && !px(b, 9, 25) && !px(b, 91, 25));
    CHECK(px(b, 20, 20) && px(b, 29, 29) && !px(b, 30, 30));              /* 实心 10x10 */
    CHECK(px(b, 50, 30) && px(b, 59, 34) && !px(b, 60, 30) && !px(b, 69, 32));   /* 2x1 图左半黑 */
    n0 = count_black(b);
    tk_bitmap_free(b);

    CHECK_EQ(tk_raster_render(dl, 254, 254, &gr, &b), TK_OK);
    CHECK_EQ(g.calls, 1); CHECK_EQ(g.w, 20); CHECK_EQ(g.h, 10); CHECK_EQ(g.x, 0); CHECK_EQ(g.y, 0);
    CHECK_EQ(g.dpiX, 254); CHECK_STR(g.text, "ABC");
    CHECK(px(b, 30, 10) && px(b, 49, 19));                                /* 字形点位于页面坐标 */
    CHECK(px(b, 10, 10) && px(b, 50, 10));                                /* 回调的“清除”不影响已有黑点 */
    /* (30,10) 恰好落在外框上边（已是黑点），只有 (49,19) 是新增 */
    CHECK_EQ(count_black(b), n0 + 1);
    CHECK_EQ(tk_raster_render(dl, 254, 254, &gr, &b2), TK_OK);            /* 确定性 */
    CHECK(b->bitsLen == b2->bitsLen && memcmp(b->bits, b2->bits, (size_t)b->bitsLen) == 0);
    tk_bitmap_free(b); tk_bitmap_free(b2);

    g.fail = 1; b = (TkBitmap *)1;                                        /* 回调失败：透传错误且不泄漏 */
    CHECK_EQ(tk_raster_render(dl, 254, 254, &gr, &b), TK_E_PRINTER); CHECK(b == NULL);
    b = (TkBitmap *)1;
    CHECK_EQ(tk_raster_render(dl, 0, 254, NULL, &b), TK_E_INVALID_ARG); CHECK(b == NULL);
    CHECK_EQ(tk_raster_render(dl, 254, 99999, NULL, &b), TK_E_INVALID_ARG);
    CHECK_EQ(tk_raster_render(NULL, 254, 254, NULL, &b), TK_E_INVALID_ARG);
    CHECK_EQ(tk_raster_render(dl, 254, 254, NULL, NULL), TK_E_INVALID_ARG);
    tk_dl_free(dl);
}
static void test_render_offpage_and_dpi(void) {
    TkDisplayList *dl; TkOp o; TkBitmap *b; FakeG g; TkGlyphRasterizer gr;
    memset(&g, 0, sizeof g); gr.user = &g; gr.draw_text = fake_draw;
    tkI_dl_new(1000, 500, &dl);
    memset(&o, 0, sizeof o); o.type = TK_OP_TEXT; o.utf8 = "X"; o.box.left = 900; o.box.top = 450; o.box.right = 1500; o.box.bottom = 900;
    tkI_dl_push(dl, &o);                                                  /* 大部分在页面之外：只裁剪，不崩溃 */
    memset(&o, 0, sizeof o); o.type = TK_OP_LINE; o.penWidth = 50; o.box.left = 0; o.box.right = 1000; o.box.top = o.box.bottom = 250;
    tkI_dl_push(dl, &o);
    CHECK_EQ(tk_raster_render(dl, 254, 127, &gr, &b), TK_OK);             /* 非对称 dpi：高度 25 */
    CHECK_EQ(b->width, 100); CHECK_EQ(b->height, 25);
    CHECK(px(b, 50, 12));                                                 /* 横线粗用 dpiY：50 单位*127/2540=2.5->3 */
    tk_bitmap_free(b); tk_dl_free(dl);
}

int main(void) {
    RUN(test_mm_to_px); RUN(test_bitmap_new); RUN(test_primitives); RUN(test_render); RUN(test_render_offpage_and_dpi);
    return TEST_REPORT();
}
