/* ctkt_tool -- 模板文本脚本与 .ctkt 互转、FastReport 2.x (.frf) 导入（跨平台，仅用公开 API）。
**
**   ctkt_tool dump  in.ctkt [out.ctks]     导出为文本脚本（默认输出到 stdout）
**   ctkt_tool build in.ctks out.ctkt       把文本脚本编译成 .ctkt
**   ctkt_tool import-frf in.frf out.(ctkt|ctks)
**          [--paper 190x90] [--cpi 17] [--lpi 6] [--src-dpi 96] [--base-font-pt 10]
**          [--line-pen 28] [--no-snap-lines] [--name 模板名] [--vars map.txt]
**          [--allow-incomplete]
**          把 FastReport 2.x 单页报表导入为网格模板；取舍与警告打印到 stderr。
**          对象链不完整（文件被截断）时默认拒绝写出；加 --allow-incomplete 才生成。
**
** 退出码：0 成功；1 文件/导入错误；2 命令行用法错误。
** 脚本语法见 tools/ctkt_script.h 顶部，或 docs/TEMPLATE_SCRIPT.md。 */
#include "ctkt_script.h"
#ifdef _WIN32
#  include <windows.h>
#else
#  include <iconv.h>
#endif
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- GBK -> UTF-8（.frf 里的文字是 ANSI/GBK）。dst==NULL 返回所需字节数。 ---- */
static int32_t gbk_conv(void *user, const char *src, size_t n, char *dst, size_t cap) {
    (void)user;
#ifdef _WIN32
    {
        int wl, ul;
        wchar_t *w;
        if (n > (size_t)INT_MAX) return -1;
        wl = MultiByteToWideChar(936, MB_ERR_INVALID_CHARS, src, (int)n, NULL, 0);
        if (wl <= 0) return -1;
        w = (wchar_t *)malloc((size_t)wl * sizeof(wchar_t));
        if (!w) return -1;
        if (MultiByteToWideChar(936, MB_ERR_INVALID_CHARS, src, (int)n, w, wl) != wl) { free(w); return -1; }
        ul = WideCharToMultiByte(CP_UTF8, 0, w, wl, dst, dst ? (int)cap : 0, NULL, NULL);
        free(w);
        return ul > 0 ? ul : -1;
    }
#else
    {
        iconv_t cd = iconv_open("UTF-8", "GBK");
        char *in = (char *)src, *o, *buf = NULL;
        size_t inl = n, outl, total;
        if (cd == (iconv_t)-1) cd = iconv_open("UTF-8", "GB18030");   /* 部分 libc 只有 GB18030 */
        if (cd == (iconv_t)-1) return -1;
        outl = n * 4 + 8;
        buf = (char *)malloc(outl);
        if (!buf) { iconv_close(cd); return -1; }
        o = buf; total = outl;
        if (iconv(cd, &in, &inl, &o, &outl) == (size_t)-1) { free(buf); iconv_close(cd); return -1; }
        iconv_close(cd);
        total = (size_t)(o - buf);
        if (dst) {
            if (total + 1 > cap) { free(buf); return -1; }
            memcpy(dst, buf, total); dst[total] = '\0';
        }
        free(buf);
        return (int32_t)total;
    }
#endif
}

static char *dup_str(const char *s) {
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

/* 动态读一行（去掉 \r\n）。返回 0=读到一行，1=EOF，-1=内存/读错误。 */
static int read_line(FILE *f, char **buf, size_t *cap) {
    size_t n = 0;
    int ch;
    if (!*buf) { *cap = 256; *buf = (char *)malloc(*cap); if (!*buf) return -1; }
    for (;;) {
        ch = fgetc(f);
        if (ch == EOF) { if (n == 0) return 1; break; }
        if (ch == '\n') break;
        if (n + 2 > *cap) {
            size_t nc = *cap * 2;
            char *nb = (char *)realloc(*buf, nc);
            if (!nb) return -1;
            *buf = nb; *cap = nc;
        }
        (*buf)[n++] = (char)ch;
    }
    while (n && (*buf)[n - 1] == '\r') n--;
    (*buf)[n] = '\0';
    return 0;
}

static char *trim(char *s) {
    char *e;
    while (*s == ' ' || *s == '\t') s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t')) *--e = '\0';
    return s;
}

static void free_vars(TkFrfVar *v, int32_t n) {
    int32_t i;
    for (i = 0; i < n; i++) {
        free((void *)v[i].name); free((void *)v[i].path);
        free((void *)v[i].sample); free((void *)v[i].fmt);
    }
    free(v);
}

/* 变量表文件：每行 名称=路径[,选项]（选项可重复：shrink、fmt=printf浮点格式如 fmt=%.2f、
** sample=示例值） ，# 注释；UTF-8（允许 BOM）。
** 返回 0=成功；-1=失败（err 中带行号与原因）。任何坏行都报错，不静默忽略。 */
static int load_vars(const char *path, TkFrfVar **out, int32_t *cnt, char *err, size_t errCap) {
    FILE *f = fopen(path, "rb");
    char *line = NULL, *s;
    size_t cap = 0;
    int32_t n = 0, capv = 0, i;
    TkFrfVar *v = NULL;
    int lineno = 0, rc = 0;
    if (!f) { snprintf(err, errCap, "cannot open %s", path); return -1; }
    for (;;) {
        char *eq, *name, *val, *p;
        int r = read_line(f, &line, &cap);
        char *sample = NULL, *fmt = NULL;
        int shrink = 0;
        if (r < 0) { snprintf(err, errCap, "%s: out of memory", path); rc = -1; break; }
        if (r == 1) break;
        lineno++;
        s = line;
        if (lineno == 1 && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) s += 3;
        s = trim(s);
        if (!*s || *s == '#') continue;
        eq = strchr(s, '=');
        if (!eq) { snprintf(err, errCap, "%s:%d: expected name=path[,shrink][,fmt=...][,sample=...], got \"%s\"", path, lineno, s); rc = -1; break; }
        *eq = '\0';
        name = trim(s); val = trim(eq + 1);
        if (!*name || !*val) { snprintf(err, errCap, "%s:%d: empty name or path", path, lineno); rc = -1; break; }
        /* 选项段：路径后跟 ,选项 */
        p = strchr(val, ',');
        if (p) {
            *p = '\0';
            val = trim(val);
            p = trim(p + 1);
            while (p && *p && !rc) {
                char *nxt = strchr(p, ',');
                char *opt;
                if (nxt) *nxt = '\0';
                opt = trim(p);
                if (strcmp(opt, "shrink") == 0) shrink = 1;
                else if (strncmp(opt, "fmt=", 4) == 0 && opt[4]) fmt = opt + 4;
                else if (strncmp(opt, "sample=", 7) == 0) sample = opt + 7;
                else {
                    snprintf(err, errCap, "%s:%d: unknown option \"%s\" (shrink / fmt=... / sample=...)", path, lineno, opt);
                    rc = -1;
                }
                p = nxt ? nxt + 1 : NULL;
            }
            if (rc) break;
        }
        for (i = 0; i < n; i++)
            if (strcmp(v[i].name, name) == 0) {
                snprintf(err, errCap, "%s:%d: duplicate variable name \"%s\"", path, lineno, name);
                rc = -1; break;
            }
        if (rc) break;
        if (n == capv) {
            int32_t nc = capv ? capv * 2 : 32;
            TkFrfVar *nv = (TkFrfVar *)realloc(v, (size_t)nc * sizeof *v);
            if (!nv) { snprintf(err, errCap, "%s: out of memory", path); rc = -1; break; }
            v = nv; capv = nc;
        }
        v[n].name = dup_str(name); v[n].path = dup_str(val);
        v[n].sample = sample ? dup_str(sample) : NULL;
        v[n].fmt = fmt ? dup_str(fmt) : NULL;
        v[n].shrink = shrink;
        if (!v[n].name || !v[n].path || (sample && !v[n].sample) || (fmt && !v[n].fmt)) {
            free((void *)v[n].name); free((void *)v[n].path);
            free((void *)v[n].sample); free((void *)v[n].fmt);
            snprintf(err, errCap, "%s: out of memory", path); rc = -1; break;
        }
        n++;
    }
    free(line);
    fclose(f);
    if (rc) { free_vars(v, n); return -1; }
    *out = v; *cnt = n;
    return 0;
}

static int ends_with(const char *s, const char *suf) {
    size_t a = strlen(s), b = strlen(suf);
    return a >= b && strcmp(s + a - b, suf) == 0;
}

static char *read_all(const char *path, size_t *outLen) {
    FILE *f = fopen(path, "rb");
    long n;
    char *b;
    *outLen = 0;
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0 || (n = ftell(f)) < 0 || n > (64L << 20) || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f); return NULL;
    }
    b = (char *)malloc((size_t)n + 1);
    if (!b) { fclose(f); return NULL; }
    if (n > 0 && fread(b, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(b); return NULL; }
    b[n] = '\0';
    fclose(f);
    *outLen = (size_t)n;
    return b;
}

static int parse_long(const char *s, long *out) {
    char *end;
    long v;
    if (!s || !*s) return 0;
    errno = 0;
    v = strtol(s, &end, 10);
    if (errno == ERANGE || *end) return 0;
    *out = v;
    return 1;
}

static int parse_paper(const char *s, int *w, int *h) {
    char *end;
    long a, b;
    if (!s) return 0;
    if (strcmp(s, "auto") == 0) { *w = 0; *h = 0; return 1; }   /* 0.6.0：从 .frf 文件头读 */
    errno = 0;
    a = strtol(s, &end, 10);
    if (errno == ERANGE || end == s || (*end != 'x' && *end != 'X')) return 0;
    s = end + 1;
    errno = 0;
    b = strtol(s, &end, 10);
    if (errno == ERANGE || end == s || *end) return 0;
    if (a <= 0 || b <= 0 || a > 10000 || b > 10000) return 0;
    *w = (int)a; *h = (int)b;
    return 1;
}

static void usage(const char *prog) {
    fprintf(stderr,
        "usage: %s dump in.ctkt [out.ctks]\n"
        "       %s build in.ctks out.ctkt\n"
        "       %s import-frf in.frf out.(ctkt|ctks)\n"
        "          [--paper 190x90|auto] [--cpi 17] [--lpi 6] [--src-dpi 96]\n"
        "          [--base-font-pt 10] [--line-pen 28] [--no-snap-lines]\n"
        "          [--name TEMPLATE] [--vars map.txt] [--allow-incomplete]\n"
        "          (auto/缺省：带 Band 报表读文件头纸号；单页 Memo/Line 报表需 --paper)\n",
        prog, prog, prog);
}

static int cmd_import_frf(int argc, char **argv) {
    TkFrfOptions o;
    TkFrfReport *rep = (TkFrfReport *)calloc(1, sizeof *rep);
    TkFrfVar *vars = NULL;
    int32_t nv = 0;
    char *data = NULL, err[512];
    size_t dn = 0;
    int ai, haveVars = 0, allowIncomplete = 0;
    const char *in, *out;
    TkTemplate *t = NULL;
    TkResult r;
    FILE *f;

    if (!rep) { fprintf(stderr, "out of memory\n"); return 1; }
    in = argv[2]; out = argv[3];
    memset(&o, 0, sizeof o);
    o.paperW = 0; o.paperH = 0; o.conv = gbk_conv;   /* 0.6.0：缺省 auto——带 Band 报表读文件头 */

    for (ai = 4; ai < argc; ) {
        const char *a = argv[ai];
        if (strcmp(a, "--paper") == 0) {
            int w = 0, h = 0;
            if (ai + 1 >= argc || !parse_paper(argv[ai + 1], &w, &h)) {
                fprintf(stderr, "bad --paper (expected WIDTHxHEIGHT in mm, e.g. 190x90; or auto)\n"); return 2;
            }
            o.paperW = w ? TK_MM(w) : 0; o.paperH = h ? TK_MM(h) : 0; ai += 2;
        } else if (strcmp(a, "--cpi") == 0) {
            long v;
            if (ai + 1 >= argc || !parse_long(argv[ai + 1], &v) || (v != 10 && v != 12 && v != 17)) {
                fprintf(stderr, "bad --cpi (10, 12 or 17)\n"); return 2;
            }
            o.cpi = (TkCpi)v; ai += 2;
        } else if (strcmp(a, "--lpi") == 0) {
            long v;
            if (ai + 1 >= argc || !parse_long(argv[ai + 1], &v) || (v != 6 && v != 8)) {
                fprintf(stderr, "bad --lpi (6 or 8)\n"); return 2;
            }
            o.lpi = (TkLpi)v; ai += 2;
        } else if (strcmp(a, "--src-dpi") == 0) {
            long v;
            if (ai + 1 >= argc || !parse_long(argv[ai + 1], &v) || v < 1 || v > 4800) {
                fprintf(stderr, "bad --src-dpi (1..4800)\n"); return 2;
            }
            o.srcDpi = (int32_t)v; ai += 2;
        } else if (strcmp(a, "--base-font-pt") == 0) {
            long v;
            if (ai + 1 >= argc || !parse_long(argv[ai + 1], &v) || v < 1 || v > 200) {
                fprintf(stderr, "bad --base-font-pt (1..200)\n"); return 2;
            }
            o.baseFontPt = (int32_t)v; ai += 2;
        } else if (strcmp(a, "--line-pen") == 0) {
            long v;
            if (ai + 1 >= argc || !parse_long(argv[ai + 1], &v) || v < 0 || v > 10000) {
                fprintf(stderr, "bad --line-pen (0..10000, 0.01mm)\n"); return 2;
            }
            o.linePen = (TkUnit)v; ai += 2;
        } else if (strcmp(a, "--name") == 0) {
            if (ai + 1 >= argc || !argv[ai + 1][0]) { fprintf(stderr, "bad --name\n"); return 2; }
            o.name = argv[ai + 1]; ai += 2;
        } else if (strcmp(a, "--no-snap-lines") == 0) {
            o.flags |= TK_FRF_NO_SNAP_LINES; ai += 1;
        } else if (strcmp(a, "--allow-incomplete") == 0) {
            allowIncomplete = 1; ai += 1;
        } else if (strcmp(a, "--vars") == 0) {
            if (ai + 1 >= argc) { fprintf(stderr, "--vars needs a file\n"); return 2; }
            if (load_vars(argv[ai + 1], &vars, &nv, err, sizeof err) != 0) {
                fprintf(stderr, "%s\n", err); free_vars(vars, nv); free(rep); return 1;
            }
            haveVars = 1; ai += 2;
        } else if (strcmp(a, "--help") == 0) {
            usage(argv[0]); free_vars(vars, nv); free(rep); return 0;
        } else {
            fprintf(stderr, "unknown option: %s\n", a); free_vars(vars, nv); free(rep); return 2;
        }
    }
    if (!ends_with(out, ".ctkt") && !ends_with(out, ".ctks")) {
        fprintf(stderr, "output must end with .ctkt or .ctks\n"); free_vars(vars, nv); free(rep); return 2;
    }
    o.vars = vars; o.varCount = nv;
    (void)haveVars;

    data = read_all(in, &dn);
    if (!data) { fprintf(stderr, "cannot read %s\n", in); free_vars(vars, nv); free(rep); return 1; }
    r = tk_import_frf(data, dn, &o, &t, rep);
    free(data);
    if (rep->warnCount) fprintf(stderr, "%s", rep->warnings);
    fprintf(stderr, "memos=%d lines=%d imported=%d skipped=%d warnings=%d incomplete=%d\n",
            (int)rep->memos, (int)rep->lines, (int)rep->imported, (int)rep->skipped,
            (int)rep->warnCount, (int)rep->incomplete);
    if (r != TK_OK) {
        fprintf(stderr, "import failed: %s\n", tk_strerror(r));
        tk_template_free(t); free_vars(vars, nv); free(rep);
        return 1;
    }
    if (rep->incomplete && !allowIncomplete) {
        fprintf(stderr, "import failed: object chain is incomplete; use --allow-incomplete to write the partial template\n");
        tk_template_free(t); free_vars(vars, nv); free(rep);
        return 1;
    }
    if (ends_with(out, ".ctks")) {
        f = fopen(out, "wb");
        if (!f) { fprintf(stderr, "cannot write %s\n", out); tk_template_free(t); free_vars(vars, nv); free(rep); return 1; }
        cs_dump(t, f);
        if (fclose(f) != 0) { fprintf(stderr, "write error: %s\n", out); tk_template_free(t); free_vars(vars, nv); free(rep); return 1; }
    } else {
        r = tk_template_save(t, out);
        if (r != TK_OK) {
            fprintf(stderr, "save %s: %s\n", out, tk_strerror(r));
            tk_template_free(t); free_vars(vars, nv); free(rep); return 1;
        }
    }
    tk_template_free(t); free_vars(vars, nv); free(rep);
    return 0;
}

int main(int argc, char **argv) {
    TkTemplate *t = NULL;
    TkResult r;
    if (argc < 2) { usage(argv[0]); return 2; }
    if (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0) { usage(argv[0]); return 0; }

    if (strcmp(argv[1], "dump") == 0) {
        FILE *f = stdout;
        if (argc != 3 && argc != 4) { usage(argv[0]); return 2; }
        if ((r = tk_template_load(argv[2], TK_IO_ALLOW_NEWER, &t)) != TK_OK) {
            fprintf(stderr, "%s: %s\n", argv[2], tk_strerror(r)); return 1;
        }
        if (argc == 4 && !(f = fopen(argv[3], "wb"))) {
            fprintf(stderr, "cannot write %s\n", argv[3]); tk_template_free(t); return 1;
        }
        cs_dump(t, f);
        if (f != stdout && fclose(f) != 0) { fprintf(stderr, "write error: %s\n", argv[3]); tk_template_free(t); return 1; }
        tk_template_free(t);
        return 0;
    }
    if (strcmp(argv[1], "build") == 0) {
        char err[256], *text;
        size_t len;
        if (argc != 4) { usage(argv[0]); return 2; }
        text = read_all(argv[2], &len);
        if (!text) { fprintf(stderr, "cannot read %s\n", argv[2]); return 1; }
        r = cs_parse(text, &t, err, sizeof err);
        free(text);
        if (r != TK_OK) {
            fprintf(stderr, "%s: %s\n", argv[2], err[0] ? err : tk_strerror(r));
            tk_template_free(t); return 1;
        }
        r = tk_template_save(t, argv[3]);
        tk_template_free(t);
        if (r != TK_OK) { fprintf(stderr, "save %s: %s\n", argv[3], tk_strerror(r)); return 1; }
        return 0;
    }
    if (strcmp(argv[1], "import-frf") == 0) {
        if (argc < 4) { usage(argv[0]); return 2; }
        return cmd_import_frf(argc, argv);
    }
    usage(argv[0]);
    return 2;
}
