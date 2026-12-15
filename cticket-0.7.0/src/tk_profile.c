/*
** FILE   tk_profile.c                                      LAYER L1
** ROLE   TkPrinterProfile 默认值与 INI 读写（每台打印机一份校准配置）。
** OWNS   tk_profile_default / load / save
** DEPENDS tk_util
** MUST NOT 访问打印机；把校准信息写进模板
** FORMAT INI，仅读取 [cticket] 节，其它节与未知键忽略；缺失键取默认值：
**          offsetX=<int>  offsetY=<int>  feedAdjust=<int>      (0.01mm，|v|<=5000)
**          mode=text|raster   deviceFont=<text,<64字节>   dpiX=<int>  dpiY=<int>  (0 或 72..2400)
**        行首/行尾空白去除；以 ; 或 # 开头为注释；兼容 UTF-8 BOM 与 CRLF。
** RULES
**  P1 load 总是先把 *out 置为默认值；任何错误（TK_E_FORMAT/TK_E_IO）时 *out 保持默认值。
**  P2 数值非法、越界、mode 未知、deviceFont 过长 -> TK_E_FORMAT，不做静默截断。
**  P3 save 先写 .tmp 再 rename；deviceFont 含换行 -> TK_E_INVALID_ARG。
** STATUS 已实现
*/
#include "tk_internal.h"
#include <stdio.h>
#include <errno.h>

#define PROF_MAX_FILE (1u << 20)

void tk_profile_default(TkPrinterProfile *out) {
    if (!out) return;
    memset(out, 0, sizeof *out);
    out->mode = TK_MODE_TEXT;
}

static int prof_int(const char *v, long lo, long hi, int allowZeroOnly72, int32_t *out) {
    char *end; long n;
    errno = 0;
    n = strtol(v, &end, 10);
    if (end == v || *end != '\0' || errno != 0) return 0;
    if (allowZeroOnly72) { if (n != 0 && (n < 72 || n > 2400)) return 0; }
    else if (n < lo || n > hi) return 0;
    *out = (int32_t)n;
    return 1;
}

static TkResult prof_parse(char *text, TkPrinterProfile *p) {
    int inSection = 0;
    char *line = text, *next;
    if ((unsigned char)line[0] == 0xEF && (unsigned char)line[1] == 0xBB && (unsigned char)line[2] == 0xBF) line += 3;
    for (; line && *line; line = next) {
        char *e, *eq, *key, *val;
        next = strchr(line, '\n');
        if (next) *next++ = '\0';
        while (*line == ' ' || *line == '\t' || *line == '\r') line++;
        e = line + strlen(line);
        while (e > line && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) *--e = '\0';
        if (!*line || *line == ';' || *line == '#') continue;
        if (*line == '[') { inSection = strcmp(line, "[cticket]") == 0; continue; }
        if (!inSection) continue;
        eq = strchr(line, '=');
        if (!eq) return TK_E_FORMAT;
        *eq = '\0'; key = line; val = eq + 1;
        e = key + strlen(key); while (e > key && (e[-1] == ' ' || e[-1] == '\t')) *--e = '\0';
        while (*val == ' ' || *val == '\t') val++;
        if (strcmp(key, "offsetX") == 0)        { if (!prof_int(val, -5000, 5000, 0, &p->offsetX)) return TK_E_FORMAT; }
        else if (strcmp(key, "offsetY") == 0)   { if (!prof_int(val, -5000, 5000, 0, &p->offsetY)) return TK_E_FORMAT; }
        else if (strcmp(key, "feedAdjust") == 0){ if (!prof_int(val, -5000, 5000, 0, &p->feedAdjust)) return TK_E_FORMAT; }
        else if (strcmp(key, "dpiX") == 0)      { if (!prof_int(val, 0, 0, 1, &p->forceDpiX)) return TK_E_FORMAT; }
        else if (strcmp(key, "dpiY") == 0)      { if (!prof_int(val, 0, 0, 1, &p->forceDpiY)) return TK_E_FORMAT; }
        else if (strcmp(key, "mode") == 0) {
            if (strcmp(val, "text") == 0) p->mode = TK_MODE_TEXT;
            else if (strcmp(val, "raster") == 0) p->mode = TK_MODE_RASTER;
            else return TK_E_FORMAT;
        } else if (strcmp(key, "deviceFont") == 0) {
            if (strlen(val) >= sizeof p->deviceFont) return TK_E_FORMAT;
            strcpy(p->deviceFont, val);
        }                                                  /* 未知键：忽略 */
    }
    return TK_OK;
}

TkResult tk_profile_load(const char *path, TkPrinterProfile *out) {
    FILE *f; long sz; char *buf; TkPrinterProfile tmp; TkResult r;
    tk_profile_default(out);
    if (!path || !out) return TK_E_INVALID_ARG;
    f = tkI_fopen(path, "rb");
    if (!f) return TK_E_IO;
    if (fseek(f, 0, SEEK_END) != 0 || (sz = ftell(f)) < 0 || (unsigned long)sz > PROF_MAX_FILE || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f); return TK_E_IO;
    }
    buf = (char *)tkI_malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return TK_E_NOMEM; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) { fclose(f); tkI_free(buf); return TK_E_IO; }
    fclose(f);
    buf[sz] = '\0';
    tk_profile_default(&tmp);
    r = prof_parse(buf, &tmp);
    tkI_free(buf);
    if (r == TK_OK) *out = tmp;
    return r;
}

TkResult tk_profile_save(const TkPrinterProfile *p, const char *path) {
    char *tmp; FILE *f; int ok;
    if (!p || !path) return TK_E_INVALID_ARG;
    if (memchr(p->deviceFont, '\0', sizeof p->deviceFont) == NULL) return TK_E_INVALID_ARG;   /* 先确认有 NUL，再做 strchr */
    if (strchr(p->deviceFont, '\n') || strchr(p->deviceFont, '\r')) return TK_E_INVALID_ARG;
    tmp = (char *)tkI_malloc(strlen(path) + 5);
    if (!tmp) return TK_E_NOMEM;
    strcpy(tmp, path); strcat(tmp, ".tmp");
    f = tkI_fopen(tmp, "wb");
    if (!f) { tkI_free(tmp); return TK_E_IO; }
    ok = fprintf(f, "[cticket]\noffsetX=%d\noffsetY=%d\nfeedAdjust=%d\nmode=%s\ndeviceFont=%s\ndpiX=%d\ndpiY=%d\n",
                 (int)p->offsetX, (int)p->offsetY, (int)p->feedAdjust,
                 p->mode == TK_MODE_RASTER ? "raster" : "text", p->deviceFont,
                 (int)p->forceDpiX, (int)p->forceDpiY) > 0;
    ok = (fclose(f) == 0) && ok;
    if (ok) ok = tkI_replace(tmp, path) == 0;
    if (!ok) tkI_remove(tmp);
    tkI_free(tmp);
    return ok ? TK_OK : TK_E_IO;
}
