/* 跨平台版面查看器：模板 + 数据 -> PBM 图片（任何系统，无需打印机/Windows）。
**   render_pbm template.ctkt data.txt out.pbm [dpi=100] [copyIndex=1] [startIndex=0]
** 报表模板（含 TK_ELEM_REPORT，0.6.0）：一次排出全部页，out-1.pbm、out-2.pbm… 逐页输出；
**   out.pbm 写第 1 页（与单页路径一致），并打印总页数。
** 文字用"调试字形"绘制：每个字符画成其格子内的一个空心方框，全角占两格。
** 它不代表真实字形，只用来检查网格对齐、截断、表格与明细展开。 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cticket.h"
#include "example_util.h"

static int wide_cp(unsigned cp) {
    return (cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0xA4CF) || (cp >= 0xAC00 && cp <= 0xD7A3) ||
           (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0xFE30 && cp <= 0xFE6F) || (cp >= 0xFF00 && cp <= 0xFF60) ||
           (cp >= 0xFFE0 && cp <= 0xFFE6) || (cp >= 0x20000 && cp <= 0x3FFFD);
}
static void setpx(TkBitmap *b, int x, int y) {
    if (x >= 0 && y >= 0 && x < b->width && y < b->height) b->bits[(size_t)y * b->stride + (x >> 3)] |= (uint8_t)(0x80u >> (x & 7));
}
static void box(TkBitmap *b, int x0, int y0, int x1, int y1) {
    int x, y;
    for (x = x0; x <= x1; x++) { setpx(b, x, y0); setpx(b, x, y1); }
    for (y = y0; y <= y1; y++) { setpx(b, x0, y); setpx(b, x1, y); }
}
static TkResult dbg_draw(void *u, const TkOp *op, int32_t dpiX, int32_t dpiY, TkBitmap *dst,
                         int32_t x, int32_t y, int32_t w, int32_t h) {
    const unsigned char *p = (const unsigned char *)op->utf8;
    int cum = 0;
    (void)u; (void)dpiY; (void)w;
    while (*p) {
        unsigned cp = *p; int n = 1, k;
        if (cp >= 0xF0) { cp &= 7; n = 4; } else if (cp >= 0xE0) { cp &= 15; n = 3; } else if (cp >= 0xC0) { cp &= 31; n = 2; }
        { int i; for (i = 1; i < n && p[i]; i++) cp = (cp << 6) | (p[i] & 63); p += n; }
        k = wide_cp(cp) ? 2 : 1;
        if (cp != ' ') {
            int xl = (int)((int64_t)cum * op->cellW * dpiX / 2540), xr = (int)((int64_t)(cum + k) * op->cellW * dpiX / 2540);
            box(dst, x + xl + 1, y + h * 15 / 100, x + xr - 2, y + h * 85 / 100);
        }
        cum += k;
    }
    return TK_OK;
}

static int write_pbm(const char *path, const TkBitmap *bm) {
    FILE *f = fopen(path, "wb");
    int y;
    if (!f) { fprintf(stderr, "cannot write %s\n", path); return 1; }
    fprintf(f, "P4\n%d %d\n", bm->width, bm->height);
    for (y = 0; y < bm->height; y++) fwrite(bm->bits + (size_t)y * bm->stride, 1, (size_t)(bm->width + 7) / 8, f);
    fclose(f);
    return 0;
}

int main(int argc, char **argv) {
    TkTemplate *t = NULL; TkFieldSet *fs = NULL; TkDisplayList *dl = NULL; TkBitmap *bm = NULL;
    TkLayoutOptions opt; TkLayoutInfo info; TkGlyphRasterizer g; int dpi; TkResult r;
    int32_t i, n;
    if (argc < 4) { fprintf(stderr, "usage: %s template.ctkt data.txt out.pbm [dpi] [copyIndex] [startIndex]\n", argv[0]); return 2; }
    dpi = argc > 4 ? atoi(argv[4]) : 100;
    memset(&opt, 0, sizeof opt);
    opt.copyIndex = argc > 5 ? atoi(argv[5]) : 1; opt.startIndex = argc > 6 ? atoi(argv[6]) : 0; opt.pageNo = 1;
    if ((r = tk_template_load(argv[1], 0, &t)) != TK_OK) { fprintf(stderr, "load template: %s\n", tk_strerror(r)); return 1; }
    if ((r = load_fields(argv[2], &fs)) != TK_OK) { fprintf(stderr, "load data: %s\n", tk_strerror(r)); return 1; }
    g.user = NULL; g.draw_text = dbg_draw;

    /* 报表模板：全部页，out-N.pbm 逐页（0.6.0） */
    n = tk_template_elem_count(t);
    for (i = 0; i < n; i++) {
        TkElemDesc d;
        if (tk_template_elem_at(t, i, &d) == TK_OK && d.type == TK_ELEM_REPORT) {
            TkReportPages *pg = NULL;
            TkReportInfo rinfo;
            TkReportLayoutOptions ropt;
            int32_t p, pc;
            memset(&ropt, 0, sizeof ropt);
            r = tk_report_layout(t, fs, &ropt, &pg, &rinfo);
            if (r != TK_OK) { fprintf(stderr, "report layout: %s\n", tk_strerror(r)); return 1; }
            pc = tk_report_pages_count(pg);
            for (p = 1; p <= pc; p++) {
                const TkDisplayList *pdl = tk_report_pages_at(pg, p);
                char name[1024];
                if ((r = tk_raster_render(pdl, dpi, dpi, &g, &bm)) != TK_OK) {
                    fprintf(stderr, "render: %s\n", tk_strerror(r)); return 1;
                }
                if (p == 1) strcpy(name, argv[3]);
                else snprintf(name, sizeof name, "%.*s-%d.pbm", (int)(strlen(argv[3]) - 4), argv[3], (int)p);
                if (write_pbm(name, bm)) return 1;
                printf("page %d/%d -> %s (%dx%d px @%ddpi, ops=%d)\n", (int)p, (int)pc, name, bm->width, bm->height, dpi,
                       (int)tk_dl_count(pdl));
                tk_bitmap_free(bm); bm = NULL;
            }
            printf("pages=%d detail=%d runs=%d missing=%d truncated=%d shrunk=%d divZero=%d badNumbers=%d\n",
                   (int)rinfo.pageCount, (int)rinfo.detailTotal, (int)rinfo.groupRuns, (int)rinfo.missingFields,
                   (int)rinfo.truncatedTexts, (int)rinfo.shrunkTexts, (int)rinfo.divZero, (int)rinfo.badNumbers);
            tk_report_pages_free(pg);
            tk_fields_free(fs); tk_template_free(t);
            return 0;
        }
    }

    /* 单页路径（旧行为） */
    if ((r = tk_layout(t, fs, &opt, &dl, &info)) != TK_OK) { fprintf(stderr, "layout: %s\n", tk_strerror(r)); return 1; }
    if ((r = tk_raster_render(dl, dpi, dpi, &g, &bm)) != TK_OK) { fprintf(stderr, "render: %s\n", tk_strerror(r)); return 1; }
    if (write_pbm(argv[3], bm)) return 1;
    printf("%dx%d px @%ddpi, ops=%d, detail %d/%d shown, hasMore=%d, missing=%d, truncated=%d, shrunk=%d\n", bm->width, bm->height, dpi,
           (int)tk_dl_count(dl), (int)info.detailShown, (int)info.detailTotal, (int)info.hasMore, (int)info.missingFields,
           (int)info.truncatedTexts, (int)info.shrunkTexts);
    tk_bitmap_free(bm); tk_dl_free(dl); tk_fields_free(fs); tk_template_free(t);
    return 0;
}
