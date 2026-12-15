/*
** FILE   tk_util.c                                         LAYER L0
** ROLE   内存分配封装、字符串复制、动态数组扩容、版本与错误文本、tk_free。
** OWNS   tkI_malloc/calloc/realloc/free/strdup/strndup/grow；tkI_fopen/rename/remove/utf8_to_utf16（UTF-8 路径）；tk_version/tk_strerror/tk_free
** DEPENDS 仅标准库
** MUST NOT 持有任何全局状态；不 abort；不依赖其他 tk_*.c
** STATUS 已实现
*/
#include "tk_internal.h"
#ifndef CTICKET_RENAME
#  define CTICKET_RENAME(a, b) rename((a), (b))   /* 与分配器一样可替换，供故障注入测试 */
#endif
#ifdef _WIN32
#  include <wchar.h>      /* _wfopen / _wrename / _wremove，CRT 自带，不需要 windows.h */
#endif

void *tkI_malloc(size_t n)             { return CTICKET_MALLOC(n ? n : 1); }
void *tkI_calloc(size_t n, size_t m)   { return CTICKET_CALLOC(n ? n : 1, m ? m : 1); }
void *tkI_realloc(void *p, size_t n)   { return CTICKET_REALLOC(p, n ? n : 1); }
void  tkI_free(void *p)                { CTICKET_FREE(p); }

char *tkI_strndup(const char *s, size_t n) {
    char *d = (char *)tkI_malloc(n + 1);
    if (!d) return NULL;
    if (n) memcpy(d, s, n);
    d[n] = '\0';
    return d;
}
char *tkI_strdup(const char *s) { return s ? tkI_strndup(s, strlen(s)) : tkI_strndup("", 0); }

TkResult tkI_grow(void **arr, int32_t *cap, int32_t need, size_t esz) {
    int32_t nc; void *p;
    if (need <= *cap) return TK_OK;
    nc = *cap ? *cap : 8;
    while (nc < need) {
        if (nc > INT32_MAX / 2) return TK_E_LIMIT;
        nc *= 2;
    }
    p = tkI_realloc(*arr, (size_t)nc * esz);
    if (!p) return TK_E_NOMEM;
    *arr = p; *cap = nc;
    return TK_OK;
}

const char *tk_version(void) { return CTICKET_VERSION; }
int32_t tk_version_number(void) { return CTICKET_VERSION_NUMBER; }
void tk_free(void *p) { tkI_free(p); }

const char *tk_strerror(TkResult r) {
    switch (r) {
    case TK_OK:             return "ok";
    case TK_E_INVALID_ARG:  return "invalid argument";
    case TK_E_NOMEM:        return "out of memory";
    case TK_E_IO:           return "i/o error";
    case TK_E_FORMAT:       return "corrupt file";
    case TK_E_VERSION:      return "file version too new";
    case TK_E_NOTFOUND:     return "not found";
    case TK_E_RANGE:        return "index out of range";
    case TK_E_LIMIT:        return "limit exceeded";
    case TK_E_PLATFORM:     return "unsupported on this platform/build";
    case TK_E_PRINTER:      return "printer error";
    case TK_E_PAPER:        return "paper size not satisfiable";
    case TK_E_CANCELLED:    return "cancelled";
    case TK_E_NOTIMPL:      return "not implemented";
    case TK_E_TRUNCATED:    return "text truncated";
    }
    return "unknown error";
}

/* ---------------------------- UTF-8 路径 ---------------------------- */
int tkI_utf8_to_utf16(const char *s, uint16_t *out, int cap) {
    const unsigned char *p = (const unsigned char *)s;
    int n = 0;
    if (!s) return -1;
    while (*p) {
        uint32_t cp; int len, i;
        if (*p < 0x80)                { cp = *p; len = 1; }
        else if ((*p & 0xE0) == 0xC0) { cp = *p & 0x1Fu; len = 2; }
        else if ((*p & 0xF0) == 0xE0) { cp = *p & 0x0Fu; len = 3; }
        else if ((*p & 0xF8) == 0xF0) { cp = *p & 0x07u; len = 4; }
        else return -1;
        for (i = 1; i < len; i++) {
            if ((p[i] & 0xC0) != 0x80) return -1;          /* 含提前遇到结尾 0 */
            cp = (cp << 6) | (p[i] & 0x3Fu);
        }
        if ((len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) || (len == 4 && cp < 0x10000)) return -1;   /* 过长编码 */
        if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return -1;
        p += len;
        if (cp >= 0x10000) {
            if (out) { if (n + 2 > cap) return -1; cp -= 0x10000; out[n] = (uint16_t)(0xD800 + (cp >> 10)); out[n + 1] = (uint16_t)(0xDC00 + (cp & 0x3FF)); }
            n += 2;
        } else {
            if (out) { if (n + 1 > cap) return -1; out[n] = (uint16_t)cp; }
            n += 1;
        }
    }
    if (out) { if (n + 1 > cap) return -1; out[n] = 0; }
    return n;
}

#ifdef _WIN32
/* 把 UTF-8 转成 malloc 出来的宽字符串；NULL = 不是合法 UTF-8（或内存不足） */
static wchar_t *path_w(const char *s) {
    int n = tkI_utf8_to_utf16(s, NULL, 0);
    wchar_t *w;
    if (n < 0) return NULL;
    w = (wchar_t *)tkI_malloc(((size_t)n + 1) * sizeof(wchar_t));
    if (!w) return NULL;
    if (tkI_utf8_to_utf16(s, (uint16_t *)w, n + 1) != n) { tkI_free(w); return NULL; }
    return w;
}
FILE *tkI_fopen(const char *path, const char *mode) {
    wchar_t *wp = path_w(path), *wm = path_w(mode);
    FILE *f;
    if (wp && wm) f = _wfopen(wp, wm);
    else f = fopen(path, mode);                             /* 非法 UTF-8：按旧行为交给 ANSI */
    tkI_free(wp); tkI_free(wm);
    return f;
}
int tkI_rename(const char *from, const char *to) {
    wchar_t *a = path_w(from), *b = path_w(to);
    int r = (a && b) ? _wrename(a, b) : CTICKET_RENAME(from, to);
    tkI_free(a); tkI_free(b);
    return r;
}
int tkI_remove(const char *path) {
    wchar_t *w = path_w(path);
    int r = w ? _wremove(w) : remove(path);
    tkI_free(w);
    return r;
}
#else
FILE *tkI_fopen(const char *path, const char *mode) { return fopen(path, mode); }
int   tkI_rename(const char *from, const char *to)  { return CTICKET_RENAME(from, to); }
int   tkI_remove(const char *path)                  { return remove(path); }
#endif

int tkI_replace(const char *tmp, const char *path) {
    char *bak;
    if (tkI_rename(tmp, path) == 0) return 0;                /* POSIX：原子覆盖 */
    /* Windows：目标存在时改名失败。先把旧文件挪开（不删），新文件就位后才删它。 */
    bak = (char *)tkI_malloc(strlen(path) + 6);
    if (!bak) return -1;
    strcpy(bak, path); strcat(bak, ".bak~");
    tkI_remove(bak);
    if (tkI_rename(path, bak) != 0) { tkI_free(bak); return -1; }
    if (tkI_rename(tmp, path) != 0) { (void)tkI_rename(bak, path); tkI_free(bak); return -1; }
    tkI_remove(bak);
    tkI_free(bak);
    return 0;
}
