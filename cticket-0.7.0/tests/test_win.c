/* Win32 层测试：tk_win_common / tk_win_font / tk_win_print / tk_win_preview 对着“模拟 GDI”运行。
** 验证：字符落格坐标、纸张协商、调用顺序与配对、错误路径不泄漏、预览窗口状态机。
** 不能验证：真实驱动行为、真实字体度量、真实纸张走纸——这些仍须真机。 */
#include <stdlib.h>
#include "tk_internal.h"
#include "mock_win.h"
#include "tk_test.h"

static void check_clean(const char *what) {
    (void)what;
    CHECK_EQ(g_mock.liveGdi, 0);       CHECK_EQ(g_mock.livePrinters, 0);   CHECK_EQ(g_mock.liveGlobals, 0);
    CHECK_EQ(g_mock.orderErrors, 0);   CHECK_EQ(g_mock.badDelete, 0);      CHECK_EQ(g_mock.leakedSelection, 0);
    CHECK_EQ(g_mock.badDib, 0);        CHECK_EQ(g_mock.docOpen, 0);        CHECK_EQ(g_mock.pageOpen, 0);
}

/* 4"x2" 纸，2 联，10cpi/6lpi：TEXT "AB中"(行1列2)、FIELD copy.name(行3列2)、横线 */
static TkTemplate *make_tpl(void) {
    TkTemplateMeta m; TkTemplate *t; TkElemDesc d;
    memset(&m, 0, sizeof m);
    m.name = "t"; m.paperW = 10160; m.paperH = 5080; m.copies = 2; m.grid.cpi = TK_CPI_10; m.grid.lpi = TK_LPI_6; m.defaultFont = "SimSun";
    tk_template_new(&m, &t);
    tk_template_set_copy_name(t, 0, "\xE5\xAD\x98\xE6\xA0\xB9\xE8\x81\x94");     /* 存根联 */
    tk_template_set_copy_name(t, 1, "\xE5\xAE\xA2\xE6\x88\xB7\xE8\x81\x94");     /* 客户联 */
    memset(&d, 0, sizeof d); d.type = TK_ELEM_TEXT; d.text = "AB\xE4\xB8\xAD"; d.row = 1; d.col = 2; d.span = 10;
    tk_template_elem_add(t, &d, NULL);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_FIELD; d.text = "copy.name"; d.row = 3; d.col = 2; d.span = 10;
    tk_template_elem_add(t, &d, NULL);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_LINE; d.rect.left = 500; d.rect.right = 3000; d.rect.top = d.rect.bottom = 2000; d.penWidth = 14;
    tk_template_elem_add(t, &d, NULL);
    return t;
}

/* ============================ common ============================ */
static void test_common(void) {
    wchar_t *w; char *u, *a; TkBitmap bm; TkiDibInfo bi; const unsigned char *raw = (const unsigned char *)&bi;
    mock_reset();
    w = tkI_w_from_utf8("A\xE4\xB8\xAD"); CHECK(w && w[0] == 'A' && w[1] == 0x4E2D && w[2] == 0);
    u = tkI_w_to_utf8(w); CHECK_STR(u, "A\xE4\xB8\xAD"); tkI_free(u);
    a = tkI_w_utf8_to_acp("x\xE4\xB8\xAD"); CHECK(a != NULL); tkI_free(a); tkI_free(w);
    CHECK(tkI_w_from_utf8("\xFF\xFE") == NULL);                              /* 非法 UTF-8 -> NULL */
    w = tkI_w_from_utf8(NULL); CHECK(w && w[0] == 0); tkI_free(w);
    memset(&bm, 0, sizeof bm); bm.width = 100; bm.height = 50; bm.dpiX = 254; bm.dpiY = 127; bm.bitsLen = 13 * 50;
    tkI_w_dibinfo(&bm, &bi);
    CHECK_EQ(bi.biSize, 40u); CHECK_EQ(bi.biWidth, 100); CHECK_EQ(bi.biHeight, -50); CHECK_EQ(bi.biBitCount, 1);
    CHECK_EQ(bi.biXPelsPerMeter, 10000); CHECK_EQ(bi.biYPelsPerMeter, 5000); CHECK_EQ(bi.biClrUsed, 2u);
    CHECK(raw[40] == 255 && raw[44] == 0);                                   /* 调色板 [0]=白 [1]=黑 */
    CHECK_EQ(tkI_w_gdi_count(), 0);
}

/* ============================ font ============================ */
static int px(const TkBitmap *b, int x, int y) { return (b->bits[(size_t)y * b->stride + (x >> 3)] >> (7 - (x & 7))) & 1; }

static void test_font(void) {
    TkDisplayList *dl; TkOp o; TkGlyphRasterizer g; TkBitmap *b; int y;
    mock_reset();
    CHECK_EQ(tkw_glyph_gdi_create(&g), TK_OK);
    tkI_dl_new(2000, 1000, &dl);
    memset(&o, 0, sizeof o); o.type = TK_OP_TEXT; o.utf8 = "AB\xE4\xB8\xAD"; o.cells = 4; o.cellW = 254; o.fontHeight = 423;
    o.fontFace = "SimSun"; o.fontWeight = 400; o.box.right = 1016; o.box.bottom = 423;
    tkI_dl_push(dl, &o);
    CHECK_EQ(tk_raster_render(dl, 254, 254, &g, &b), TK_OK);
    CHECK_EQ(b->width, 200);
    CHECK_EQ(g_mock.lastFontH, 42); CHECK(wcscmp(g_mock.lastFace, L"SimSun") == 0);
    /* 字号 42px，半角字块 21 宽，全角 42 宽；格边界 0/25/51/102。居中后：
    **   A: 25 宽格 -> x0=2  => [2,23)     B: 26 宽格 -> x0=27 => [27,48)     中: 51 宽格 -> x0=55 => [55,97) */
    CHECK(px(b, 2, 0) && px(b, 22, 0) && !px(b, 1, 0) && !px(b, 23, 0));
    CHECK(px(b, 27, 0) && px(b, 47, 0) && !px(b, 26, 0) && !px(b, 48, 0));
    CHECK(px(b, 55, 0) && px(b, 96, 0) && !px(b, 54, 0) && !px(b, 97, 0));
    CHECK(px(b, 10, 41) && !px(b, 10, 42));                                   /* 字块比 42 行盒高(44)：被隔离裁剪在盒内 */
    for (y = 0; y < b->height; y++) CHECK(!px(b, 150, y));                    /* 盒外无任何黑点 */
    tk_bitmap_free(b);
    CHECK_EQ(g_mock.liveGdi, 0 + 1);                                         /* 只剩缓存的 1 个字体 */
    CHECK_EQ(g_mock.memDCs, 1);
    /* 同字体再渲染：命中缓存，不再创建字体 */
    CHECK_EQ(tk_raster_render(dl, 254, 254, &g, &b), TK_OK); tk_bitmap_free(b);
    CHECK_EQ(g_mock.fontsCreated, 1);
    tkw_glyph_gdi_destroy(&g);
    CHECK(g.user == NULL && g.draw_text == NULL);
    tk_dl_free(dl);
    check_clean("font");
    /* 非法 UTF-8 的字体名 -> 内存/参数错误而非崩溃；空文本直接成功 */
    tkw_glyph_gdi_create(&g);
    tkI_dl_new(2000, 1000, &dl);
    o.fontFace = "\xFF"; tkI_dl_push(dl, &o);
    CHECK(tk_raster_render(dl, 254, 254, &g, &b) != TK_OK);
    tk_dl_free(dl); tkw_glyph_gdi_destroy(&g); check_clean("font-badface");
}

/* ============================ print ============================ */
static TkPrintJob mkjob(const TkTemplate *t, const TkFieldSet *f, const TkPrinterProfile *p) {
    TkPrintJob j; memset(&j, 0, sizeof j); j.tpl = t; j.fields = f; j.profile = p; j.printerName = "MockPrinter"; return j;
}

static void test_print_text_mode(void) {
    TkTemplate *t = make_tpl(); TkFieldSet *f; TkPrinterProfile p; TkPrintJob j; TkPrintReport r;
    mock_reset(); tk_fields_new(&f); tk_profile_default(&p);
    j = mkjob(t, f, &p);
    CHECK_EQ(tkw_print(&j, &r), TK_OK);
    CHECK_EQ(g_mock.startDocs, 1); CHECK_EQ(g_mock.endDocs, 1); CHECK_EQ(g_mock.abortDocs, 0);
    CHECK_EQ(g_mock.startPages, 2); CHECK_EQ(g_mock.endPages, 2); CHECK_EQ(r.pagesPrinted, 2);
    CHECK_EQ(r.dpiX, 180); CHECK_EQ(r.paperW, 10160); CHECK_EQ(r.paperH, 5080); CHECK_EQ(r.hasMore, 0);
    CHECK_EQ(g_mock.vpN, 2); CHECK(g_mock.vpX[0] == -15 && g_mock.vpY[0] == -20 && g_mock.vpX[1] == -15 && g_mock.vpY[1] == -20);
    /* 每页 6 个字符：AB中 + 联名 3 字；文本模式不应有整页位图 */
    CHECK_EQ(g_mock.textN, 12); CHECK_EQ(g_mock.stretchCalls, 0);
    /* 10cpi@180dpi 格宽 18px，字号 30px：半角块 15 宽 => x=36+(18-15)/2=37、55；全角 36 宽格内 30 宽块 => 72+3=75；y=30 */
    CHECK(g_mock.textCh[0] == 'A' && g_mock.textX[0] == 37 && g_mock.textY[0] == 30);
    CHECK(g_mock.textCh[1] == 'B' && g_mock.textX[1] == 55 && g_mock.textY[1] == 30);
    CHECK(g_mock.textCh[2] == 0x4E2D && g_mock.textX[2] == 75 && g_mock.textY[2] == 30);
    CHECK(g_mock.textCh[3] == 0x5B58 && g_mock.textX[3] == 39 && g_mock.textY[3] == 90);   /* 存：行3，两格宽字 */
    CHECK_EQ(g_mock.textX[4], 75); CHECK_EQ(g_mock.textX[5], 111);
    CHECK_EQ(g_mock.textCh[9], 0x5BA2);                                                    /* 第 2 页：客户联 */
    /* 线：x 35..213(含端点)，y=142，厚 1 => RECT {35,142,214,143}；每页一条 */
    CHECK_EQ(g_mock.fillN, 2);
    CHECK(g_mock.fills[0].left == 35 && g_mock.fills[0].top == 142 && g_mock.fills[0].right == 214 && g_mock.fills[0].bottom == 143);
    CHECK_EQ(g_mock.lastFontH, 30); CHECK(wcscmp(g_mock.lastFace, L"SimSun") == 0);
    check_clean("text");

    /* deviceFont 覆盖；offset 与 feedAdjust；copies 覆盖 */
    mock_reset();
    strcpy(p.deviceFont, "Draft"); p.offsetX = 254; p.offsetY = -127; p.feedAdjust = 1270;
    j.copies = 3;                                                          /* 模板 2 联，作业要求 3 张 */
    CHECK_EQ(tkw_print(&j, &r), TK_OK);
    CHECK_EQ(r.pagesPrinted, 3); CHECK(wcscmp(g_mock.lastFace, L"Draft") == 0);
    /* ox = -15 + px(254)=18 => 3；oy(页i) = -20 + px(-127 + (i-1)*1270)：-9, +81, +171 => -29, 61, 151... */
    CHECK_EQ(g_mock.vpX[0], 3);
    CHECK_EQ(g_mock.vpY[0], -20 + tk_mm_to_px(-127, 180));
    CHECK_EQ(g_mock.vpY[1], -20 + tk_mm_to_px(-127 + 1270, 180));
    CHECK_EQ(g_mock.vpY[2], -20 + tk_mm_to_px(-127 + 2540, 180));
    check_clean("text2");
    tk_fields_free(f); tk_template_free(t);
}

static void test_print_raster_mode(void) {
    TkTemplate *t = make_tpl(); TkFieldSet *f; TkPrinterProfile p; TkPrintJob j; TkPrintReport r;
    mock_reset(); tk_fields_new(&f); tk_profile_default(&p); p.mode = TK_MODE_RASTER;
    j = mkjob(t, f, &p);
    CHECK_EQ(tkw_print(&j, &r), TK_OK);
    CHECK_EQ(g_mock.stretchCalls, 2); CHECK_EQ(g_mock.textN, 0); CHECK_EQ(g_mock.fillN, 0);   /* 整页位图，不走文本/填充 */
    { const MockStretch *s = &g_mock.stretches[0];
      CHECK(s->dx == 0 && s->dy == 0 && s->dw == 720 && s->dh == 360 && s->sw == 720 && s->sh == 360);
      CHECK(s->popcount > 100); }                                                              /* 线与文字块确实画进去了 */
    check_clean("raster");
    /* 强制 90dpi 渲染：源 360x180，拉伸到整页 720x360 */
    mock_reset(); p.forceDpiX = 90; p.forceDpiY = 90;
    CHECK_EQ(tkw_print(&j, &r), TK_OK);
    CHECK(g_mock.stretches[0].sw == 360 && g_mock.stretches[0].sh == 180 && g_mock.stretches[0].dw == 720 && g_mock.stretches[0].dh == 360);
    check_clean("raster-force");
    tk_fields_free(f); tk_template_free(t);
}

static void test_print_errors(void) {
    TkTemplate *t = make_tpl(); TkFieldSet *f; TkPrinterProfile p; TkPrintJob j; TkPrintReport r;
    tk_fields_new(&f); tk_profile_default(&p); j = mkjob(t, f, &p);

    mock_reset(); g_mock.honorCustomPaper = 0;                              /* 驱动忽略自定义纸张 -> A4，与模板差太多 */
    CHECK_EQ(tkw_print(&j, &r), TK_E_PAPER); CHECK_EQ(g_mock.startDocs, 0);
    CHECK(r.paperW > 20000 && r.paperW < 22000); check_clean("paper");

    mock_reset(); j.printerName = "NoSuchPrinter";
    CHECK_EQ(tkw_print(&j, &r), TK_E_NOTFOUND); check_clean("noprinter");
    j.printerName = "MockPrinter";
    mock_reset(); g_mock.failOpenPrinter = 1; CHECK_EQ(tkw_print(&j, &r), TK_E_NOTFOUND); check_clean("openfail");
    mock_reset(); g_mock.failCreateDC = 1;    CHECK_EQ(tkw_print(&j, &r), TK_E_PRINTER);  check_clean("dcfail");
    mock_reset(); g_mock.failStartDoc = 1;    CHECK_EQ(tkw_print(&j, &r), TK_E_PRINTER);  CHECK_EQ(g_mock.startPages, 0); check_clean("startdoc");
    mock_reset(); g_mock.failStartPage = 1;   CHECK_EQ(tkw_print(&j, &r), TK_E_PRINTER);
    CHECK_EQ(g_mock.abortDocs, 1); CHECK_EQ(g_mock.endDocs, 0); check_clean("startpage");
    mock_reset(); g_mock.failEndPage = 1;     CHECK_EQ(tkw_print(&j, &r), TK_E_PRINTER);
    CHECK_EQ(g_mock.abortDocs, 1); CHECK_EQ(g_mock.endDocs, 0); check_clean("endpage");
    mock_reset(); g_mock.failEndDoc = 1;      CHECK_EQ(tkw_print(&j, &r), TK_E_PRINTER);       /* M25：EndDoc 失败不再报成功 */
    CHECK_EQ(g_mock.endDocs, 1); check_clean("enddoc");
    mock_reset(); p.mode = TK_MODE_RASTER; g_mock.failStretch = 1;
    CHECK_EQ(tkw_print(&j, &r), TK_E_PRINTER); CHECK_EQ(g_mock.abortDocs, 1); check_clean("stretch");
    p.mode = TK_MODE_TEXT;

    mock_reset(); j.copies = 100; CHECK_EQ(tkw_print(&j, &r), TK_E_INVALID_ARG);
    j.copies = 0; j.startIndex = -1; CHECK_EQ(tkw_print(&j, &r), TK_E_INVALID_ARG); j.startIndex = 0;
    j.tpl = NULL; CHECK_EQ(tkw_print(&j, &r), TK_E_INVALID_ARG); CHECK_EQ(tkw_print(NULL, &r), TK_E_INVALID_ARG);
    check_clean("args");
    tk_fields_free(f); tk_template_free(t);
}

/* 0.5.1 打印设置透传：job->devmode = 宿主"打印设置"保存的 DEVMODEW。
** 纸张/来源/方向以宿主设置为准：不注入模板纸张、不校验纸张一致；dmCopies 恒为 1；
** 驱动拒绝该块时退回默认+模板纸张路径（模板纸张再被拒 -> TK_E_PRINTER，绝不静默错纸）。 */
static void test_print_devmode_passthrough(void) {
    TkTemplate *t = make_tpl(); TkFieldSet *f; TkPrinterProfile p; TkPrintJob j; TkPrintReport r;
    /* 宿主保存的块 = 公共部分 + 驱动私有 16 字节（GlobalLock 拿到的就是这么大） */
    unsigned char dmBuf[sizeof(DEVMODEW) + 16];
    DEVMODEW *dm = (DEVMODEW *)dmBuf;
    tk_fields_new(&f); tk_profile_default(&p); j = mkjob(t, f, &p);
    memset(dmBuf, 0, sizeof dmBuf);
    dm->dmSize = sizeof(DEVMODEW); dm->dmDriverExtra = 16;
    dm->dmFields = DM_ORIENTATION | DM_PAPERSIZE | DM_PAPERLENGTH | DM_PAPERWIDTH | DM_COPIES;
    dm->dmPaperSize = DMPAPER_B5; dm->dmPaperLength = 2100; dm->dmPaperWidth = 1400; dm->dmCopies = 5;   /* B5 竖向（纸型 ID 13；旧版误写 9=A4） */

    /* 基线（无 devmode）：驱动接受自定义纸张 -> 正常 */
    mock_reset(); CHECK_EQ(tkw_print(&j, &r), TK_OK); check_clean("dm-base");

    /* 基线（无 devmode）：驱动忽略自定义纸张 -> 纸张校验拦截 */
    mock_reset(); g_mock.honorCustomPaper = 0;
    CHECK_EQ(tkw_print(&j, &r), TK_E_PAPER); CHECK_EQ(g_mock.startDocs, 0); check_clean("dm-nopaper");

    /* 宿主自带 B5 纸张：不校验模板纸张，照常打印；dmCopies 被改为 1；联数仍由作业控制 */
    mock_reset(); g_mock.honorCustomPaper = 0;                              /* 驱动会把纸重置为 A4，仍以宿主设置为准 */
    j.devmode = dm;
    CHECK_EQ(tkw_print(&j, &r), TK_OK);
    CHECK_EQ(r.pagesPrinted, 2); CHECK_EQ(g_mock.startDocs, 1);
    CHECK_EQ(g_mock.lastDmCopies, 1);
    CHECK(r.paperW > 20000 && r.paperW < 22000);                            /* 驱动物理纸张（被规范化为 A4） */
    check_clean("dm-user");

    /* 驱动尊重宿主纸张（honorCustomPaper=1）：B5 原样生效 */
    mock_reset();
    CHECK_EQ(tkw_print(&j, &r), TK_OK);
    CHECK_EQ(g_mock.lastDmPaperW, 1400); CHECK_EQ(g_mock.lastDmPaperL, 2100);
    CHECK_EQ(g_mock.lastDmCopies, 1);
    CHECK(r.paperW > 13900 && r.paperW < 14100 && r.paperH > 20900 && r.paperH < 21100);
    check_clean("dm-user2");

    /* 驱动两次合并都拒绝（用户块 + 模板纸张注入）-> TK_E_PRINTER，绝不静默错纸 */
    mock_reset(); g_mock.failDocPropsMerge = 2;
    CHECK_EQ(tkw_print(&j, &r), TK_E_PRINTER); CHECK_EQ(g_mock.startDocs, 0); check_clean("dm-reject");

    /* 驱动只拒绝宿主块（第 1 次）：退回默认 + 模板纸张注入照常 -> 等于没传 devmode */
    mock_reset(); g_mock.failDocPropsMerge = 1;
    CHECK_EQ(tkw_print(&j, &r), TK_OK);
    CHECK_EQ(g_mock.lastDmPaperW, 1016); CHECK_EQ(g_mock.lastDmPaperL, 508);   /* 模板纸张 */
    check_clean("dm-fallback");
    j.devmode = NULL;
    tk_fields_free(f); tk_template_free(t);
}

/* 0.2.0：倍宽字形宽度（文本/光栅两种模式）、截断默认拒绝、显式允许 */
static void test_print_scale_and_truncate(void) {
    TkTemplate *t = make_tpl(); TkFieldSet *f; TkPrinterProfile p; TkPrintJob j; TkPrintReport r; TkElemDesc d; int32_t amountId = 0, i, ax = -1, bx = -1;
    tk_fields_new(&f); tk_profile_default(&p); j = mkjob(t, f, &p);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_TEXT; d.text = "AB"; d.row = 0; d.col = 0; d.span = 10; d.scale = 2;
    tk_template_elem_add(t, &d, NULL);                                         /* 最后一个元素：最后绘制 */

    /* 文本模式：10cpi@180dpi 格宽 18px、字号 30px、半角字宽 15px；scale=2 => lfWidth 30，格宽 36px */
    mock_reset();
    CHECK_EQ(tkw_print(&j, &r), TK_OK);
    CHECK(g_mock.wideFonts >= 1); CHECK_EQ(g_mock.lastFontW, 30); CHECK_EQ(g_mock.lastFontH, 30);
    for (i = 0; i < g_mock.textN; i++) if (g_mock.textY[i] == 0) { if (g_mock.textCh[i] == 'A' && ax < 0) ax = g_mock.textX[i]; if (g_mock.textCh[i] == 'B' && bx < 0) bx = g_mock.textX[i]; }
    CHECK_EQ(ax, 3); CHECK_EQ(bx, 39);                                         /* 字块 30 宽居中于 36 宽的倍宽格 */
    check_clean("scale text");

    /* 光栅模式：同样应创建 lfWidth=30 的字体，且 GDI 对象全部配对释放 */
    mock_reset(); p.mode = TK_MODE_RASTER;
    CHECK_EQ(tkw_print(&j, &r), TK_OK);
    CHECK(g_mock.wideFonts >= 1); CHECK_EQ(g_mock.lastFontW, 30);
    check_clean("scale raster");
    p.mode = TK_MODE_TEXT;

    /* 未设置 scale 的模板不应创建加宽字体 */
    { TkTemplate *t0 = make_tpl(); TkPrintJob j0 = mkjob(t0, f, &p);
      mock_reset(); CHECK_EQ(tkw_print(&j0, &r), TK_OK); CHECK_EQ(g_mock.wideFonts, 0); check_clean("noscale"); tk_template_free(t0); }

    /* 截断：金额栏 7 格、数据 8 个字符。默认在出纸之前就拒绝 */
    memset(&d, 0, sizeof d); d.type = TK_ELEM_FIELD; d.text = "amount"; d.row = 5; d.col = 0; d.span = 7; d.align = TK_ALIGN_RIGHT;
    tk_template_elem_add(t, &d, &amountId);
    tk_fields_set(f, "amount", "13120.80");
    mock_reset(); memset(&r, 0xAB, sizeof r);
    CHECK_EQ(tkw_print(&j, &r), TK_E_TRUNCATED);
    CHECK_EQ(g_mock.startDocs, 0); CHECK_EQ(g_mock.startPages, 0); CHECK_EQ(g_mock.textN, 0);   /* 没走纸、没打任何字 */
    CHECK_EQ(r.truncatedTexts, 2); CHECK_EQ(r.firstTruncatedId, amountId);                        /* 2 联各一次 */
    check_clean("truncate refuse");
    /* 调用方明确允许：照常打印，报告里仍如实记录 */
    mock_reset(); j.flags = TK_PRINT_ALLOW_TRUNCATE;
    CHECK_EQ(tkw_print(&j, &r), TK_OK); CHECK_EQ(r.pagesPrinted, 2); CHECK_EQ(r.truncatedTexts, 2);
    check_clean("truncate allowed");
    /* 放得下就不拦 */
    mock_reset(); j.flags = 0; tk_fields_set(f, "amount", "420.00");
    CHECK_EQ(tkw_print(&j, &r), TK_OK); CHECK_EQ(r.truncatedTexts, 0); CHECK_EQ(r.firstTruncatedId, 0);
    check_clean("truncate fits");
    CHECK(strcmp(tk_strerror(TK_E_TRUNCATED), "text truncated") == 0);
    tk_fields_free(f); tk_template_free(t);
}

static void test_print_pagination(void) {
    TkTemplateMeta m; TkTemplate *t; TkElemDesc d; int32_t id; TkFieldSet *f; TkPrintJob j; TkPrintReport r; int i;
    memset(&m, 0, sizeof m);
    m.name = "t"; m.paperW = 10160; m.paperH = 5080; m.copies = 1; m.grid.cpi = TK_CPI_10; m.grid.lpi = TK_LPI_6;
    tk_template_new(&m, &t);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_TABLE; d.rect.left = 500; d.rect.top = 1000; d.rect.right = 3500; d.rect.bottom = 3000;
    d.rows = 3; d.cols = 1; d.rowHeight = 423; d.gridPen = 14; d.headerRows = 1; d.repeatRows = 2;
    tk_template_elem_add(t, &d, &id); tk_template_table_set_cell(t, id, 1, 0, "items[].n");
    tk_fields_new(&f);
    for (i = 0; i < 5; i++) tk_fields_set_indexed(f, "items", i, "n", "x");
    mock_reset(); j = mkjob(t, f, NULL);
    CHECK_EQ(tkw_print(&j, &r), TK_OK); CHECK_EQ(r.hasMore, 1); CHECK_EQ(r.detailShown, 2); CHECK_EQ(g_mock.textN, 2);
    j.startIndex = 2; CHECK_EQ(tkw_print(&j, &r), TK_OK); CHECK_EQ(r.hasMore, 1); CHECK_EQ(r.detailShown, 2);
    j.startIndex = 4; CHECK_EQ(tkw_print(&j, &r), TK_OK); CHECK_EQ(r.hasMore, 0); CHECK_EQ(r.detailShown, 1);
    check_clean("pagination");
    tk_fields_free(f); tk_template_free(t);
}

static void test_printer_selection(void) {
    char buf[64], small[4];
    mock_reset();
    CHECK_EQ(tkw_default_printer(buf, sizeof buf), TK_OK); CHECK_STR(buf, "MockPrinter");
    CHECK_EQ(tkw_default_printer(small, sizeof small), TK_E_LIMIT);
    g_mock.noDefaultPrinter = 1; CHECK_EQ(tkw_default_printer(buf, sizeof buf), TK_E_NOTFOUND); g_mock.noDefaultPrinter = 0;
    CHECK_EQ(tkw_pick_printer(NULL, buf, sizeof buf), TK_OK); CHECK_STR(buf, "MockPrinter"); CHECK_EQ(g_mock.liveGlobals, 0);
    CHECK_EQ(tkw_pick_printer(NULL, small, sizeof small), TK_E_LIMIT); CHECK_EQ(g_mock.liveGlobals, 0);   /* 缓冲小也不泄漏 */
    g_mock.pickCancel = 1; CHECK_EQ(tkw_pick_printer(NULL, buf, sizeof buf), TK_E_CANCELLED);
    g_mock.pickCancel = 0; g_mock.pickError = 1; CHECK_EQ(tkw_pick_printer(NULL, buf, sizeof buf), TK_E_PRINTER);
    CHECK_EQ(tkw_pick_printer(NULL, NULL, 10), TK_E_INVALID_ARG);
    check_clean("select");
    /* 缺省打印机名（NULL）走默认打印机 */
    { TkTemplate *t = make_tpl(); TkFieldSet *f; TkPrintJob j; mock_reset(); tk_fields_new(&f); j = mkjob(t, f, NULL); j.printerName = NULL;
      CHECK_EQ(tkw_print(&j, NULL), TK_OK); check_clean("defprinter"); tk_fields_free(f); tk_template_free(t); }
}

static void test_calibration(void) {
    TkPrinterProfile p; TkPrintReport dummy; (void)dummy;
    mock_reset(); tk_profile_default(&p); p.offsetX = 30;
    CHECK_EQ(tkw_print_calibration("MockPrinter", &p), TK_OK);
    CHECK_EQ(g_mock.startPages, 1);
    /* A4(0.1mm 2100x2970 @180dpi -> 20997 x 29689)：4 个十字 8 线 + 顶刻度 18 + 左刻度 27 = 53 个填充矩形 */
    CHECK_EQ(g_mock.fillN, 53);
    CHECK(g_mock.textN > 40);                                               /* 三行说明文字 */
    check_clean("calibration");
    mock_reset(); CHECK_EQ(tkw_print_calibration("MockPrinter", NULL), TK_OK); check_clean("calibration2");
    mock_reset(); g_mock.failOpenPrinter = 1; CHECK_EQ(tkw_print_calibration("MockPrinter", NULL), TK_E_NOTFOUND); check_clean("calibration3");
}

/* ============================ preview ============================ */
static LPARAM pt(int x, int y) { return (LPARAM)(((unsigned)(unsigned short)y << 16) | (unsigned short)x); }
static const MockStretch *last_stretch(void) { return &g_mock.stretches[g_mock.stretchN - 1]; }

static void test_preview(void) {
    TkTemplate *t = make_tpl(); TkFieldSet *f; TkLayoutOptions o; HWND parent, hw = NULL, other; const MockStretch *s; int n;
    mock_reset(); tk_fields_new(&f); memset(&o, 0, sizeof o); o.copyIndex = 1;
    parent = mock_create_foreign_window(); other = mock_create_foreign_window();
    CHECK_EQ(tkw_preview_create(NULL, 0, 0, 500, 300, (void **)&hw), TK_E_INVALID_ARG); CHECK(hw == NULL);
    CHECK_EQ(tkw_preview_create(parent, 0, 0, 500, 300, (void **)&hw), TK_OK); CHECK(hw != NULL);
    /* hwnd 校验：外来窗口 / NULL 被拒绝 */
    CHECK_EQ(tkw_preview_set_source(other, t, f, &o), TK_E_INVALID_ARG);
    CHECK_EQ(tkw_preview_refresh(other), TK_E_INVALID_ARG); CHECK_EQ(tkw_preview_set_zoom(NULL, 100), TK_E_INVALID_ARG);
    CHECK_EQ(tkw_preview_set_source(hw, t, f, &o), TK_OK);
    CHECK_EQ(mock_send(hw, WM_ERASEBKGND, 0, 0), 1);

    mock_send(hw, WM_PAINT, 0, 0);                                           /* 适应窗口：纸 1200x600@300dpi -> 484x242 居中 */
    CHECK_EQ(g_mock.stretchN, 1); s = last_stretch();
    CHECK(s->dx == 8 && s->dy == 29 && s->dw == 484 && s->dh == 242 && s->sw == 1200 && s->sh == 600 && s->popcount > 100);
    CHECK_EQ(g_mock.frameRects, 1); n = g_mock.memDCs; CHECK_EQ(n, 2);       /* 2 个文本指令 -> 2 次字形绘制 */
    mock_send(hw, WM_PAINT, 0, 0); CHECK_EQ(g_mock.memDCs, n);               /* 缓存：不重建 */
    tkw_preview_refresh(hw); mock_send(hw, WM_PAINT, 0, 0); CHECK_EQ(g_mock.memDCs, 2 * n);   /* 刷新后重建 */

    CHECK_EQ(tkw_preview_set_zoom(hw, 100), TK_OK); mock_send(hw, WM_PAINT, 0, 0);   /* 100% = 96dpi 实际大小 */
    s = last_stretch(); CHECK(s->dx == 58 && s->dy == 54 && s->dw == 384 && s->dh == 192);
    CHECK_EQ(tkw_preview_set_zoom(hw, 5), TK_E_INVALID_ARG); CHECK_EQ(tkw_preview_set_zoom(hw, 900), TK_E_INVALID_ARG);
    CHECK_EQ(tkw_preview_set_zoom(hw, 0), TK_OK);
    mock_send(hw, WM_MOUSEWHEEL, (WPARAM)((120u << 16) | MK_CONTROL), 0);   /* Ctrl+滚轮：适应->100->125% */
    mock_send(hw, WM_PAINT, 0, 0); s = last_stretch(); CHECK(s->dw == 480 && s->dh == 240 && s->dx == 10 && s->dy == 30);
    mock_send(hw, WM_MOUSEWHEEL, (WPARAM)(((unsigned)(unsigned short)(short)-120 << 16) | MK_CONTROL), 0);   /* 125*4/5=100 */
    mock_send(hw, WM_PAINT, 0, 0); s = last_stretch(); CHECK_EQ(s->dw, 384);

    tkw_preview_set_zoom(hw, 400);                                            /* 1536x768 超出窗口：拖动平移并夹紧 */
    mock_send(hw, WM_PAINT, 0, 0); s = last_stretch(); CHECK(s->dw == 1536 && s->dh == 768 && s->dx == 0 && s->dy == 0);
    mock_send(hw, WM_LBUTTONDOWN, 0, pt(100, 100)); mock_send(hw, WM_MOUSEMOVE, 0, pt(50, 60));
    mock_send(hw, WM_PAINT, 0, 0); s = last_stretch(); CHECK(s->dx == -50 && s->dy == -40);
    mock_send(hw, WM_LBUTTONUP, 0, 0); CHECK_EQ(g_mock.captures, 1); CHECK(g_mock.releases >= 1);
    mock_send(hw, WM_MOUSEMOVE, 0, pt(0, 0));                                  /* 松开后移动不再平移 */
    mock_send(hw, WM_PAINT, 0, 0); s = last_stretch(); CHECK(s->dx == -50 && s->dy == -40);
    mock_send(hw, WM_LBUTTONDOWN, 0, pt(30000, 30000)); mock_send(hw, WM_MOUSEMOVE, 0, pt(0, 0));
    mock_send(hw, WM_PAINT, 0, 0); s = last_stretch(); CHECK(s->dx == -1044 && s->dy == -476);     /* 夹紧到边界 */
    mock_send(hw, WM_LBUTTONUP, 0, 0);
    tkw_preview_set_zoom(hw, 400); mock_send(hw, WM_PAINT, 0, 0); s = last_stretch(); CHECK(s->dx == 0 && s->dy == 0);   /* 重设缩放复位平移 */
    mock_send(hw, WM_MOUSEWHEEL, (WPARAM)(120u << 16), 0);                    /* 无 Ctrl：滚轮平移，上限 8 */
    mock_send(hw, WM_PAINT, 0, 0); s = last_stretch(); CHECK_EQ(s->dy, 8);

    /* 渲染失败：显示错误文本而不是位图 */
    o.startIndex = -1; tkw_preview_set_source(hw, t, f, &o); n = g_mock.stretchCalls;
    mock_send(hw, WM_PAINT, 0, 0); CHECK_EQ(g_mock.stretchCalls, n); CHECK_STR(g_mock.lastErrText, tk_strerror(TK_E_INVALID_ARG));
    o.startIndex = 0; tkw_preview_set_source(hw, t, f, &o); mock_send(hw, WM_PAINT, 0, 0); CHECK_EQ(g_mock.stretchCalls, n + 1);   /* 恢复 */

    /* 第二个预览窗口共用已注册的窗口类；销毁后无泄漏 */
    { void *hw2 = NULL; CHECK_EQ(tkw_preview_create(parent, 0, 0, 100, 100, &hw2), TK_OK); CHECK(hw2 != NULL); DestroyWindow((HWND)hw2); }
    DestroyWindow(hw); DestroyWindow(parent); DestroyWindow(other);
    CHECK_EQ(g_mock.liveWindows, 0); check_clean("preview");
    tk_fields_free(f); tk_template_free(t);
}

/* 预览交互：悬停/点击回调、客户区坐标命中测试、选中虚线框 */
typedef struct Rec { int n; TkPreviewEvent ev[16]; TkHit hit[16]; } Rec;
static void rec_cb(void *u, TkPreviewEvent ev, const TkHit *h) { Rec *r = (Rec *)u; if (r->n < 16) { r->ev[r->n] = ev; r->hit[r->n] = *h; } r->n++; }

static void test_preview_interaction(void) {
    TkTemplate *t = make_tpl(); TkFieldSet *f; TkLayoutOptions o; HWND parent, hw = NULL, hw2 = NULL, other; Rec rec; TkHit h, h2; int n;
    mock_reset(); tk_fields_new(&f); memset(&o, 0, sizeof o); o.copyIndex = 1; memset(&rec, 0, sizeof rec);
    parent = mock_create_foreign_window(); other = mock_create_foreign_window();
    CHECK_EQ(tkw_preview_create(parent, 0, 0, 500, 300, (void **)&hw), TK_OK);
    CHECK_EQ(tkw_preview_create(parent, 0, 0, 500, 300, (void **)&hw2), TK_OK);
    CHECK_EQ(tkw_preview_hit(hw, 56, 58, &h), TK_E_NOTFOUND);                  /* 还没有来源 */
    tkw_preview_set_source(hw, t, f, &o);
    CHECK_EQ(tkw_preview_set_callback(hw, rec_cb, &rec), TK_OK);

    /* 适应窗口：显示矩形 (8,29,484,242)。client(56,58) -> 纸面 (48*10160/484, 29*5080/242) = (1007,608)；落在 AB中 的占位区域内 */
    mock_send(hw, WM_MOUSEMOVE, 0, pt(56, 58));                              /* 尚未绘制也能命中（按需渲染） */
    CHECK_EQ(rec.n, 1); CHECK_EQ(rec.ev[0], TK_PV_HOVER);
    CHECK(rec.hit[0].elemId == 1 && rec.hit[0].x == 1007 && rec.hit[0].y == 608 && rec.hit[0].row == 1 && rec.hit[0].col == 3 && rec.hit[0].onPage == 1);
    mock_send(hw, WM_LBUTTONDOWN, 0, pt(56, 58)); mock_send(hw, WM_LBUTTONUP, 0, pt(56, 58));
    CHECK_EQ(rec.n, 2); CHECK_EQ(rec.ev[1], TK_PV_CLICK); CHECK_EQ(rec.hit[1].elemId, 1);
    /* 拖动（移动 > 3 像素）：不产生 CLICK，拖动中也不产生 HOVER */
    mock_send(hw, WM_LBUTTONDOWN, 0, pt(56, 58)); mock_send(hw, WM_MOUSEMOVE, 0, pt(80, 90)); mock_send(hw, WM_LBUTTONUP, 0, pt(80, 90));
    CHECK_EQ(rec.n, 2);
    /* 轻微抖动（<=3 像素）仍算点击 */
    mock_send(hw, WM_LBUTTONDOWN, 0, pt(56, 58)); mock_send(hw, WM_MOUSEMOVE, 0, pt(58, 59)); mock_send(hw, WM_LBUTTONUP, 0, pt(58, 59));
    CHECK_EQ(rec.n, 3); CHECK_EQ(rec.ev[2], TK_PV_CLICK);
    /* 空白处 */
    mock_send(hw, WM_MOUSEMOVE, 0, pt(400, 250));
    CHECK_EQ(rec.n, 4); CHECK(rec.hit[3].elemId == 0 && rec.hit[3].onPage == 1);
    CHECK_EQ(rec.hit[3].x, (TkUnit)((392LL * 10160) / 484)); CHECK_EQ(rec.hit[3].y, (TkUnit)((221LL * 5080) / 242));
    /* 页面之外（向下取整，负数不向零靠拢） */
    mock_send(hw, WM_MOUSEMOVE, 0, pt(2, 2));
    CHECK_EQ(rec.n, 5); CHECK(rec.hit[4].onPage == 0 && rec.hit[4].x == -126 && rec.hit[4].row < 0 && rec.hit[4].col < 0);
    /* 直接查询与回调一致 */
    CHECK_EQ(tkw_preview_hit(hw, 56, 58, &h), TK_OK); CHECK(h.elemId == 1 && h.x == 1007);
    /* 细线：y=2000 的线，3 像素折算成纸面单位 = 3*10160/484 = 62。client y=126 -> 纸面 2036 在容差内命中线；y=140 -> 2330 落空 */
    CHECK_EQ(tkw_preview_hit(hw, 60, 126, &h), TK_OK); CHECK_EQ(h.elemId, 3);
    CHECK_EQ(tkw_preview_hit(hw, 60, 140, &h), TK_OK); CHECK_EQ(h.elemId, 0);
    /* 100% 缩放：显示矩形 (58,54,384,192)；client(100,80) -> (1111,687) */
    tkw_preview_set_zoom(hw, 100);
    CHECK_EQ(tkw_preview_hit(hw, 100, 80, &h2), TK_OK); CHECK(h2.elemId == 1 && h2.x == 1111 && h2.y == 687);
    tkw_preview_set_zoom(hw, 0);

    /* 选中虚线框：元素 1 的占位区域 (508,423)-(3048,846) -> client (32,49)-(153,69)，外扩 2 像素 */
    CHECK_EQ(tkw_preview_select(hw, 1), TK_OK); mock_send(hw, WM_PAINT, 0, 0);
    CHECK_EQ(g_mock.focusRects, 1);
    CHECK(g_mock.lastFocus.left == 30 && g_mock.lastFocus.top == 47 && g_mock.lastFocus.right == 155 && g_mock.lastFocus.bottom == 71);
    mock_send(hw, WM_PAINT, 0, 0); CHECK_EQ(g_mock.focusRects, 2);
    n = g_mock.focusRects;
    CHECK_EQ(tkw_preview_select(hw, 0), TK_OK);   mock_send(hw, WM_PAINT, 0, 0); CHECK_EQ(g_mock.focusRects, n);      /* 取消选择 */
    CHECK_EQ(tkw_preview_select(hw, 999), TK_OK); mock_send(hw, WM_PAINT, 0, 0); CHECK_EQ(g_mock.focusRects, n);      /* 不存在的元素：不画 */
    CHECK_EQ(tkw_preview_select(hw, -1), TK_E_INVALID_ARG);

    /* 取消回调后不再通知；非法 hwnd / 参数 */
    CHECK_EQ(tkw_preview_set_callback(hw, NULL, NULL), TK_OK); n = rec.n;
    mock_send(hw, WM_MOUSEMOVE, 0, pt(56, 58)); CHECK_EQ(rec.n, n);
    CHECK_EQ(tkw_preview_set_callback(other, rec_cb, &rec), TK_E_INVALID_ARG);
    CHECK_EQ(tkw_preview_hit(other, 1, 1, &h), TK_E_INVALID_ARG); CHECK_EQ(tkw_preview_select(other, 1), TK_E_INVALID_ARG);
    CHECK_EQ(tkw_preview_hit(hw, 1, 1, NULL), TK_E_INVALID_ARG); CHECK_EQ(tkw_preview_hit(NULL, 1, 1, &h), TK_E_INVALID_ARG);

    DestroyWindow(hw); DestroyWindow(hw2); DestroyWindow(parent); DestroyWindow(other);
    CHECK_EQ(g_mock.liveWindows, 0); check_clean("preview-interaction");
    tk_fields_free(f); tk_template_free(t);
}

/* ============================ 报表打印（0.6.0） ============================ */
/* 报表模板：1 条 30mm 轨道，列头/明细/合计 3 行；流式区域 right/bottom=0（取纸宽/纸高-10mm）。
** grouped=1 时插入分组小计行（层 0），用于验证 job.ropt 透传到 tk_report_layout。 */
static TkTemplate *make_report_tpl(int paperW, int paperH, int grouped) {
    TkTemplateMeta m; TkTemplate *t; TkElemDesc d; TkRRow r; TkRCell c; int32_t rid;
    memset(&m, 0, sizeof m);
    m.name = "rep"; m.paperW = paperW; m.paperH = paperH; m.copies = 1;
    m.grid.cpi = TK_CPI_17; m.grid.lpi = TK_LPI_6; m.defaultFont = "SimSun";
    CHECK_EQ(tk_template_new(&m, &t), TK_OK);
    memset(&d, 0, sizeof d); d.type = TK_ELEM_REPORT;
    CHECK_EQ(tk_template_elem_add(t, &d, &rid), TK_OK);
    CHECK_EQ(tk_report_track_add(t, rid, TK_MM(30), NULL), TK_OK);
    memset(&r, 0, sizeof r); r.role = TK_ROLE_PAGE_HEADER; r.height = TK_MM(4);
    CHECK_EQ(tk_report_row_add(t, rid, &r, NULL), TK_OK);
    memset(&r, 0, sizeof r); r.role = TK_ROLE_DETAIL;
    CHECK_EQ(tk_report_row_add(t, rid, &r, NULL), TK_OK);
    if (grouped) {
        memset(&r, 0, sizeof r); r.role = TK_ROLE_GROUP_FOOTER; r.groupLevel = 0; r.height = TK_MM(4);
        CHECK_EQ(tk_report_row_add(t, rid, &r, NULL), TK_OK);
    }
    memset(&r, 0, sizeof r); r.role = TK_ROLE_TOTAL; r.height = TK_MM(4);
    CHECK_EQ(tk_report_row_add(t, rid, &r, NULL), TK_OK);
    memset(&c, 0, sizeof c); c.row = 0; c.track = 0; c.colSpan = 1; c.rowSpan = 1; c.text = "ID";
    CHECK_EQ(tk_report_cell_add(t, rid, &c), TK_OK);
    memset(&c, 0, sizeof c); c.row = 1; c.track = 0; c.colSpan = 1; c.rowSpan = 1; c.text = "{items[].id}";
    CHECK_EQ(tk_report_cell_add(t, rid, &c), TK_OK);
    if (grouped) {
        memset(&c, 0, sizeof c); c.row = 2; c.track = 0; c.colSpan = 1; c.rowSpan = 1; c.text = "{group1}:{count}";
        CHECK_EQ(tk_report_cell_add(t, rid, &c), TK_OK);
    }
    memset(&c, 0, sizeof c); c.row = grouped ? 3 : 2; c.track = 0; c.colSpan = 1; c.rowSpan = 1; c.text = "{count}\xE8\xBD\xA6";   /* {count}车 */
    CHECK_EQ(tk_report_cell_add(t, rid, &c), TK_OK);
    return t;
}

static void test_print_report(void) {
    TkTemplate *t; TkFieldSet *f; TkPrinterProfile p; TkPrintJob j; TkPrintReport r; int i;
    mock_reset(); tk_fields_new(&f); tk_profile_default(&p);
    for (i = 0; i < 20; i++) {
        char b[8]; sprintf(b, "%d", i + 1);
        tk_fields_set_indexed(f, "items", i, "id", b);
        tk_fields_set_indexed(f, "items", i, "g", "\xE7\x85\xA4");     /* 煤：全同 -> 1 组 */
    }
    /* 80x50mm 自定义纸：流式高 40mm；页头 4 + 明细 4.23xN + 合计 4 -> 每页 7 条；20 条 -> 3 页 */
    t = make_report_tpl(8000, 5000, 0);
    j = mkjob(t, f, &p);
    CHECK_EQ(tkw_print(&j, &r), TK_OK);
    CHECK_EQ(g_mock.startDocs, 1); CHECK_EQ(g_mock.startPages, 3); CHECK_EQ(g_mock.endPages, 3);
    CHECK_EQ(g_mock.abortDocs, 0);
    CHECK_EQ(r.pagesPrinted, 3); CHECK_EQ(r.hasMore, 0); CHECK_EQ(r.detailShown, 20);
    CHECK_EQ(r.truncatedTexts, 0);
    CHECK_EQ(g_mock.lastDmPaperSize, DMPAPER_USER); CHECK_EQ(g_mock.lastDmPaperW, 800); CHECK_EQ(g_mock.lastDmPaperL, 500);
    CHECK_EQ(g_mock.lastDmOrientation, DMORIENT_PORTRAIT); CHECK_EQ(g_mock.lastDmCopies, 1);
    check_clean("report-basic");
    /* 2 联：仍是一个打印任务，每联完整输出全部页（3 页 x 2 联） */
    mock_reset(); j.copies = 2;
    CHECK_EQ(tkw_print(&j, &r), TK_OK);
    CHECK_EQ(g_mock.startDocs, 1); CHECK_EQ(g_mock.startPages, 6); CHECK_EQ(r.pagesPrinted, 6);
    check_clean("report-copies");
    /* 截断预检：窄轨道放不下 -> 开打印机前 TK_E_TRUNCATED；允许后照常打 */
    mock_reset(); j.copies = 0;
    {
        TkElemDesc d0; int32_t rid;
        CHECK_EQ(tk_template_elem_at(t, 0, &d0), TK_OK); rid = d0.id;
        CHECK_EQ(tk_report_track_set_width(t, rid, 0, TK_MM(2)), TK_OK);      /* 2mm ≈ 1 格：ID 两字都放不下 */
        CHECK_EQ(tkw_print(&j, &r), TK_E_TRUNCATED);
        CHECK_EQ(g_mock.startDocs, 0); CHECK(r.truncatedTexts > 0); check_clean("report-trunc");
        j.flags = TK_PRINT_ALLOW_TRUNCATE;
        CHECK_EQ(tkw_print(&j, &r), TK_OK); CHECK_EQ(g_mock.startDocs, 1); CHECK_EQ(g_mock.startPages, 3);
        j.flags = 0;
        CHECK_EQ(tk_report_track_set_width(t, rid, 0, TK_MM(30)), TK_OK);      /* 还原，供后续用例 */
    }
    check_clean("report-trunc2");
    /* A4 横向：按标准纸型提交（DMPAPER_A4 + 横向），纸宽纸高旋转匹配；20 条一页放下 */
    mock_reset();
    tk_template_free(t);
    t = make_report_tpl(29700, 21000, 0);
    j = mkjob(t, f, &p);
    CHECK_EQ(tkw_print(&j, &r), TK_OK);
    CHECK_EQ(g_mock.startDocs, 1); CHECK_EQ(g_mock.startPages, 1); CHECK_EQ(r.pagesPrinted, 1);
    CHECK(r.paperW > 29000 && r.paperW < 30000); CHECK(r.paperH > 20000 && r.paperH < 21500);   /* 旋转后的实际几何（含整数像素舍入） */
    CHECK_EQ(g_mock.lastDmPaperSize, DMPAPER_A4); CHECK_EQ(g_mock.lastDmOrientation, DMORIENT_LANDSCAPE);
    check_clean("report-a4-landscape");
    /* ropt 透传：模板有分组行而未给分组路径 -> TK_E_FORMAT（布局错误原样透出，未开打印机）；
    ** job.ropt 给出 groupBy 后照常打印 */
    mock_reset();
    tk_template_free(t);
    t = make_report_tpl(8000, 5000, 1);
    j = mkjob(t, f, &p);
    CHECK_EQ(tkw_print(&j, &r), TK_E_FORMAT);
    CHECK_EQ(g_mock.startDocs, 0); check_clean("report-nogroup");
    {
        TkReportLayoutOptions lo; memset(&lo, 0, sizeof lo); lo.groupBy[0] = "items[].g";
        mock_reset(); j.ropt = &lo;
        CHECK_EQ(tkw_print(&j, &r), TK_OK);
        CHECK_EQ(g_mock.startDocs, 1); CHECK_EQ(r.detailShown, 20);
        CHECK_EQ(g_mock.startPages, 3);                                   /* 小计行只在末页多占 1 行 */
        check_clean("report-ropt");
    }
    tk_template_free(t); tk_fields_free(f);
}

/* 0.6.1 报表纸张不被宿主保存的磅单设置绑架：
** 旧版 wp_print_report 把 job->devmode（宿主为磅单存的针式窄纸 210x101.6mm）原样交给
** wp_open，后者拿到 devmode 就提前返回——"A4 标准纸型+横向"注入与纸张校验全部被跳过，
** A4 横向报表被无声塞进针式纸。新版报表路径在用户 DEVMODE 之上仍注入模板纸张并校验：
**   1) 注入后是 A4 横向（lastDmPaperSize/Orientation 为证），校验通过照常打印；
**   2) 打印机只有窄纸（narrowPrinter）时 -> TK_E_PAPER，不出纸；
**   3) 对照：同一份窄纸 devmode 打磅单 -> 磅单纸张语义=用户优先，照常打印。 */
static void test_report_devmode_paper_forced(void) {
    TkTemplate *tr = NULL, *ts = NULL; TkFieldSet *f; TkPrinterProfile p;
    TkPrintJob j; TkPrintReport r;
    unsigned char dmBuf[sizeof(DEVMODEW) + 16];
    DEVMODEW *dm = (DEVMODEW *)dmBuf;
    int i;
    mock_reset(); tk_fields_new(&f); tk_profile_default(&p);
    for (i = 0; i < 20; i++) {
        char b[8]; sprintf(b, "%d", i + 1);
        tk_fields_set_indexed(f, "items", i, "id", b);
    }
    memset(dmBuf, 0, sizeof dmBuf);
    dm->dmSize = sizeof(DEVMODEW); dm->dmDriverExtra = 16;
    dm->dmFields = DM_ORIENTATION | DM_PAPERSIZE | DM_PAPERLENGTH | DM_PAPERWIDTH | DM_COPIES;
    dm->dmPaperSize = DMPAPER_USER; dm->dmPaperLength = 1016; dm->dmPaperWidth = 2100; dm->dmCopies = 5;

    /* 1) A4 横向报表 + 磅单窄纸 devmode：仍按模板注入 A4 横向，校验通过 */
    tr = make_report_tpl(29700, 21000, 0);
    j = mkjob(tr, f, &p); j.devmode = dm;
    mock_reset();
    CHECK_EQ(tkw_print(&j, &r), TK_OK);
    CHECK_EQ(g_mock.startDocs, 1); CHECK_EQ(r.pagesPrinted, 1);
    CHECK_EQ(g_mock.lastDmPaperSize, DMPAPER_A4);                    /* 旧版这里是 DMPAPER_USER(窄纸) */
    CHECK_EQ(g_mock.lastDmOrientation, DMORIENT_LANDSCAPE);
    CHECK_EQ(g_mock.lastDmCopies, 1);
    CHECK(r.paperW > 29000 && r.paperW < 30000);                      /* A4 横向几何，窄纸被替换 */
    check_clean("report-dm-a4");

    /* 2) 针式窄纸打印机：注入 A4 也被驱动改回窄纸 -> 纸张校验拦截，不出纸不报成功 */
    mock_reset(); g_mock.narrowPrinter = 1;
    CHECK_EQ(tkw_print(&j, &r), TK_E_PAPER);
    CHECK_EQ(g_mock.startDocs, 0); CHECK_EQ(r.pagesPrinted, 0);
    check_clean("report-dm-narrow");
    j.devmode = NULL;
    tk_template_free(tr);

    /* 3) 对照：无 devmode 的 A4 报表在窄纸打印机上同样被拦截（校验与 devmode 无关） */
    tr = make_report_tpl(29700, 21000, 0);
    j = mkjob(tr, f, &p);
    mock_reset(); g_mock.narrowPrinter = 1;
    CHECK_EQ(tkw_print(&j, &r), TK_E_PAPER);
    CHECK_EQ(g_mock.startDocs, 0);
    check_clean("report-nodm-narrow");
    tk_template_free(tr);

    /* 4) 对照：磅单（80x50mm 模板）+ 窄纸 devmode：用户纸张语义=磅单侧原样使用，不校验 */
    ts = make_tpl();
    j = mkjob(ts, f, &p); j.devmode = dm;
    mock_reset(); g_mock.narrowPrinter = 0; g_mock.honorCustomPaper = 1;
    CHECK_EQ(tkw_print(&j, &r), TK_OK);
    CHECK_EQ(g_mock.lastDmPaperW, 2100); CHECK_EQ(g_mock.lastDmPaperL, 1016);
    CHECK_EQ(r.pagesPrinted, 2);                                      /* 磅单分页照常 */
    check_clean("slip-dm-narrow");
    j.devmode = NULL;
    tk_template_free(ts);
    tk_fields_free(f);
}

int main(void) {
    RUN(test_common); RUN(test_font);
    RUN(test_print_text_mode); RUN(test_print_raster_mode); RUN(test_print_errors); RUN(test_print_devmode_passthrough);
    RUN(test_print_scale_and_truncate); RUN(test_print_pagination); RUN(test_print_report);
    RUN(test_report_devmode_paper_forced);
    RUN(test_printer_selection); RUN(test_calibration); RUN(test_preview); RUN(test_preview_interaction);
    return TEST_REPORT();
}
