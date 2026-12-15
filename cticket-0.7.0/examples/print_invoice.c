/* Win32 命令行打印示例：
**   cticket_print template.ctkt data.txt [printer] [options]
**     --raster            光栅模式（与预览逐像素一致，较慢）；默认文本模式
**     --profile file.ini  加载打印机校准配置（见 docs/PRINTER_GUIDE.md）
**     --copies N          覆盖模板联数（复写纸场景用 1）
**     --calibrate         打印校准页后退出（此时无需 template/data，仅 [printer]）
** 明细超过一页时自动分页：每页单独提交一个打印作业。 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cticket.h"
#include "example_util.h"

int main(int argc, char **argv) {
    const char *tplPath = NULL, *dataPath = NULL, *printer = NULL, *profPath = NULL;
    int raster = 0, copies = 0, calibrate = 0, i, pos = 0, pages = 0;
    TkPrinterProfile prof;
    TkTemplate *t = NULL;
    TkFieldSet *fs = NULL;
    TkPrintJob job;
    TkPrintReport rep;
    TkResult r;

    tk_profile_default(&prof);
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--raster")) raster = 1;
        else if (!strcmp(argv[i], "--calibrate")) calibrate = 1;
        else if (!strcmp(argv[i], "--profile") && i + 1 < argc) profPath = argv[++i];
        else if (!strcmp(argv[i], "--copies") && i + 1 < argc) copies = atoi(argv[++i]);
        else if (pos == 0) { tplPath = argv[i]; pos++; }
        else if (pos == 1) { dataPath = argv[i]; pos++; }
        else if (pos == 2) { printer = argv[i]; pos++; }
    }
    if (calibrate && pos == 1) { printer = tplPath; tplPath = NULL; }     /* --calibrate 时第一个位置参数是打印机名 */
    if (profPath && (r = tk_profile_load(profPath, &prof)) != TK_OK) {
        fprintf(stderr, "profile %s: %s\n", profPath, tk_strerror(r)); return 1;
    }
    if (raster) prof.mode = TK_MODE_RASTER;

    if (calibrate) {
        r = tkw_print_calibration(printer, &prof);
        printf("calibration: %s\n", tk_strerror(r));
        return r == TK_OK ? 0 : 1;
    }
    if (!tplPath || !dataPath) {
        fprintf(stderr, "usage: %s template.ctkt data.txt [printer] [--raster] [--profile f.ini] [--copies N]\n"
                        "       %s --calibrate [printer] [--profile f.ini]\n", argv[0], argv[0]);
        return 2;
    }
    if ((r = tk_template_load(tplPath, 0, &t)) != TK_OK) { fprintf(stderr, "template: %s\n", tk_strerror(r)); return 1; }
    if ((r = load_fields(dataPath, &fs)) != TK_OK) { fprintf(stderr, "data: %s\n", tk_strerror(r)); tk_template_free(t); return 1; }

    memset(&job, 0, sizeof job);
    job.tpl = t; job.fields = fs; job.printerName = printer; job.profile = &prof;
    job.jobName = "cticket invoice"; job.copies = copies;
    for (;;) {
        r = tkw_print(&job, &rep);
        if (r == TK_E_TRUNCATED) {            /* 0.2.0：有文字放不下，默认不出纸；确认可接受再设 TK_PRINT_ALLOW_TRUNCATE */
            fprintf(stderr, "refused: %d text(s) would be truncated (first element id %d); widen the field or shrink the text\n",
                    (int)rep.truncatedTexts, (int)rep.firstTruncatedId);
            break;
        }
        if (r != TK_OK) { fprintf(stderr, "print failed: %s\n", tk_strerror(r)); break; }
        pages++;
        printf("page %d: %d sheet(s) @%dx%d dpi, paper %.1fx%.1f mm, details shown %d%s\n", pages, (int)rep.pagesPrinted,
               (int)rep.dpiX, (int)rep.dpiY, rep.paperW / 100.0, rep.paperH / 100.0, (int)rep.detailShown,
               rep.hasMore ? ", more..." : "");
        if (!rep.hasMore || rep.detailShown <= 0) break;
        job.startIndex += rep.detailShown;
    }
    tk_fields_free(fs); tk_template_free(t);
    return r == TK_OK ? 0 : 1;
}
