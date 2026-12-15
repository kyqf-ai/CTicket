/* 示例程序共用：把 "key=value" 文本文件读入 TkFieldSet。
** 格式：UTF-8；一行一项；# 开头为注释；空行忽略；key 可以是 items[0].name 这样的路径。 */
#ifndef EXAMPLE_UTIL_H
#define EXAMPLE_UTIL_H
#include <stdio.h>
#include <string.h>
#include "cticket.h"

static TkResult load_fields(const char *path, TkFieldSet **out) {
    FILE *f = fopen(path, "rb");
    char line[1024];
    TkFieldSet *fs = NULL;
    TkResult r = tk_fields_new(&fs);
    *out = NULL;
    if (r != TK_OK) { if (f) fclose(f); return r; }
    if (!f) { tk_fields_free(fs); return TK_E_IO; }
    while (fgets(line, sizeof line, f)) {
        char *s = line, *eq, *nl;
        if ((unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) s += 3;
        nl = s + strlen(s);
        while (nl > s && (nl[-1] == '\n' || nl[-1] == '\r')) *--nl = '\0';
        if (!*s || *s == '#') continue;
        eq = strchr(s, '=');
        if (!eq) continue;
        *eq = '\0';
        r = tk_fields_set(fs, s, eq + 1);
        if (r != TK_OK) fprintf(stderr, "warning: skip field \"%s\": %s\n", s, tk_strerror(r));
    }
    fclose(f);
    *out = fs;
    return TK_OK;
}
#endif
