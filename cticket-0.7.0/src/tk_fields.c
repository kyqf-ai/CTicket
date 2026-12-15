/*
** FILE   tk_fields.c                                       LAYER L1
** ROLE   字段表（路径->值）存取；路径规范化；明细路径 "[]" 绑定。
** OWNS   tk_fields_*；tkI_path_bind；tkI_path_group
** DEPENDS tk_util
** MUST NOT 认识模板/元素/布局；做编码转换
** GRAMMAR path    := segment ('.' segment)*
**         segment := ident ('[' digits ']')?       ident := [A-Za-z_][A-Za-z0-9_]*
**         规范化：去首尾空白；下标去前导零；最长 TK_LIM_PATH 字节。
**         tk_fields_set/get 不接受 "[]"（那是模板路径，仅 tkI_path_bind 处理）。
** STORE  小表（< TK_FIELDS_MERGE_AT 项）线性查找（磅单场景 <200 项，行为同旧版）；
**        大表（报表：行×列可达十几万项）惰性建有序视图，查找 = 已索引部分二分 +
**        尾段线性，尾段超阈值时排序归并（追加阶段不退化，见 tk_internal.h）。
** STATUS 已实现
*/
#include "tk_internal.h"
#include <stdio.h>

static int fields_isident0(int c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'; }
static int fields_isident(int c)  { return fields_isident0(c) || (c >= '0' && c <= '9'); }

/* 规范化 in -> out(cap>=TK_LIM_PATH+1)。成功 TK_OK。 */
static TkResult fields_canon(const char *in, char *out, size_t cap) {
    const char *p, *e;
    size_t o = 0;
    if (!in) return TK_E_INVALID_ARG;
    p = in; while (*p == ' ' || *p == '\t') p++;
    e = in + strlen(in); while (e > p && (e[-1] == ' ' || e[-1] == '\t')) e--;
    if (p == e) return TK_E_INVALID_ARG;
    if ((size_t)(e - p) > TK_LIM_PATH || cap < (size_t)TK_LIM_PATH + 1) return TK_E_LIMIT;
    for (;;) {
        if (p >= e || !fields_isident0((unsigned char)*p)) return TK_E_INVALID_ARG;
        while (p < e && fields_isident((unsigned char)*p)) out[o++] = *p++;
        if (p < e && *p == '[') {
            long v = 0; int nd = 0, w;
            p++;
            while (p < e && *p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); p++; if (++nd > 9) return TK_E_INVALID_ARG; }
            if (nd == 0 || p >= e || *p != ']') return TK_E_INVALID_ARG;
            p++;
            w = snprintf(out + o, cap - o, "[%ld]", v);
            if (w < 0 || (size_t)w >= cap - o) return TK_E_LIMIT;
            o += (size_t)w;
        }
        if (p == e) break;
        if (*p != '.') return TK_E_INVALID_ARG;
        out[o++] = *p++;
    }
    out[o] = '\0';
    return TK_OK;
}

/* 尾段并入有序视图：尾段插入排序后与已索引部分归并（都是有序下标数组）。
** tail > 0 时才做事；内存不足静默退回线性查找（正确性不受影响）。 */
static void fields_merge_tail(struct TkFieldSet *fs) {
    int32_t tail = fs->count - fs->indexed, i, j, k;
    int32_t *tmp, *dst;
    if (tail <= 0) return;
    tmp = (int32_t *)tkI_malloc((size_t)tail * sizeof(int32_t));
    if (!tmp) return;
    for (i = 0; i < tail; i++) tmp[i] = fs->indexed + i;
    for (i = 1; i < tail; i++) {                            /* 插入排序（尾段最多几百项） */
        int32_t v = tmp[i];
        for (j = i - 1; j >= 0 && strcmp(fs->items[tmp[j]].path, fs->items[v].path) > 0; j--) tmp[j + 1] = tmp[j];
        tmp[j + 1] = v;
    }
    if (fs->orderCap < fs->count) {
        int32_t *no = (int32_t *)tkI_realloc(fs->order, (size_t)fs->count * sizeof(int32_t));
        if (!no) { tkI_free(tmp); return; }
        fs->order = no; fs->orderCap = fs->count;
    }
    dst = fs->order;
    i = fs->indexed - 1; j = tail - 1; k = fs->count - 1;
    /* 从后往前归并（原地）：写位置 k=i+j+1 恒大于两个读游标，覆盖的都是已消费区间。
       （从前往后会踩坏 order 中尚未读取的段——这正是初版被探针抓到的 bug。） */
    while (i >= 0 && j >= 0)
        dst[k--] = strcmp(fs->items[fs->order[i]].path, fs->items[tmp[j]].path) >= 0
                   ? fs->order[i--] : tmp[j--];
    while (i >= 0) dst[k--] = fs->order[i--];
    while (j >= 0) dst[k--] = tmp[j--];
    fs->indexed = fs->count;
    tkI_free(tmp);
}

static struct TkFieldEntry *fields_find(const TkFieldSet *fs, const char *canon) {
    int32_t i;
    struct TkFieldSet *f = (struct TkFieldSet *)fs;         /* 惰性索引：语义上是只读缓存 */
    if (f->indexed < f->count) {
        int32_t tail = f->count - f->indexed;
        if (tail > TK_FIELDS_MERGE_AT) fields_merge_tail(f);          /* 填充中：定期归并 */
        else if (++f->getsSinceAppend >= TK_FIELDS_SEAL_GETS)         /* 连续查找无追加：封口 */
            { fields_merge_tail(f); f->getsSinceAppend = 0; }
    }
    if (f->indexed > 0) {                                   /* 已索引部分：二分 */
        int32_t lo = 0, hi = f->indexed;
        while (lo < hi) {
            int32_t mid = lo + ((hi - lo) >> 1);
            int c = strcmp(f->items[f->order[mid]].path, canon);
            if (c == 0) return &f->items[f->order[mid]];
            if (c < 0) lo = mid + 1; else hi = mid;
        }
    }
    for (i = f->indexed; i < fs->count; i++)               /* 尾段：线性 */
        if (strcmp(fs->items[i].path, canon) == 0) return &fs->items[i];
    return NULL;
}

TkResult tk_fields_new(TkFieldSet **out) {
    if (!out) return TK_E_INVALID_ARG;
    *out = (TkFieldSet *)tkI_calloc(1, sizeof(TkFieldSet));
    return *out ? TK_OK : TK_E_NOMEM;
}

void tk_fields_free(TkFieldSet *fs) {
    int32_t i;
    if (!fs) return;
    for (i = 0; i < fs->count; i++) { tkI_free(fs->items[i].path); tkI_free(fs->items[i].value); }
    tkI_free(fs->items);
    tkI_free(fs->order);
    tkI_free(fs);
}

TkResult tk_fields_set(TkFieldSet *fs, const char *path, const char *value) {
    char canon[TK_LIM_PATH + 1];
    struct TkFieldEntry *e;
    char *v, *k;
    TkResult r;
    if (!fs || !path) return TK_E_INVALID_ARG;
    r = fields_canon(path, canon, sizeof canon);
    if (r != TK_OK) return r;
    if (value && strlen(value) >= (size_t)TK_LIM_STRING) return TK_E_LIMIT;
    v = tkI_strdup(value);
    if (!v) return TK_E_NOMEM;
    e = fields_find(fs, canon);
    if (e) { tkI_free(e->value); e->value = v; return TK_OK; }
    k = tkI_strdup(canon);
    if (!k) { tkI_free(v); return TK_E_NOMEM; }
    {
        void *arr = fs->items;
        r = tkI_grow(&arr, &fs->cap, fs->count + 1, sizeof *fs->items);
        if (r != TK_OK) { tkI_free(k); tkI_free(v); return r; }
        fs->items = (struct TkFieldEntry *)arr;
    }
    fs->items[fs->count].path = k;
    fs->items[fs->count].value = v;
    fs->count++;
    fs->getsSinceAppend = 0;                                /* 追加会打乱尾段计数 */
    return TK_OK;
}

TkResult tk_fields_set_indexed(TkFieldSet *fs, const char *group, int32_t idx,
                               const char *name, const char *value) {
    char path[TK_LIM_PATH + 64];
    int n;
    if (!fs || !group || idx < 0) return TK_E_INVALID_ARG;
    if (strlen(group) + (name ? strlen(name) : 0) > TK_LIM_PATH - 16) return TK_E_LIMIT;
    if (name && *name) n = snprintf(path, sizeof path, "%s[%d].%s", group, (int)idx, name);
    else               n = snprintf(path, sizeof path, "%s[%d]", group, (int)idx);
    if (n < 0 || (size_t)n >= sizeof path) return TK_E_LIMIT;
    return tk_fields_set(fs, path, value);
}

const char *tk_fields_get(const TkFieldSet *fs, const char *path) {
    char canon[TK_LIM_PATH + 1];
    struct TkFieldEntry *e;
    if (!fs || !path || fields_canon(path, canon, sizeof canon) != TK_OK) return NULL;
    e = fields_find(fs, canon);
    return e ? e->value : NULL;
}

int32_t tk_fields_count_indexed(const TkFieldSet *fs, const char *group) {
    size_t gl;
    int32_t i, best = 0;
    if (!fs || !group || !*group) return 0;
    gl = strlen(group);
    for (i = 0; i < fs->count; i++) {
        const char *p = fs->items[i].path;
        long v = 0;
        if (strncmp(p, group, gl) != 0 || p[gl] != '[') continue;
        p += gl + 1;
        while (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); p++; }
        if (*p != ']') continue;
        if (v + 1 > best && v + 1 <= INT32_MAX) best = (int32_t)(v + 1);
    }
    return best;
}

TkResult tkI_path_bind(const char *tmplPath, int32_t idx, char *out, size_t outSize) {
    char num[16];
    size_t nl, o = 0;
    const char *p;
    if (!tmplPath || !out || outSize == 0 || idx < 0) return TK_E_INVALID_ARG;
    nl = (size_t)sprintf(num, "%d", (int)idx);
    for (p = tmplPath; *p; ) {
        if (p[0] == '[' && p[1] == ']') {
            if (o + 1 + nl + 1 + 1 > outSize) return TK_E_LIMIT;
            out[o++] = '['; memcpy(out + o, num, nl); o += nl; out[o++] = ']';
            p += 2;
        } else {
            if (o + 2 > outSize) return TK_E_LIMIT;
            out[o++] = *p++;
        }
    }
    out[o] = '\0';
    return TK_OK;
}

size_t tkI_path_group(const char *path, char *groupOut, size_t groupSize) {
    const char *b;
    size_t n;
    if (!path) return 0;
    b = strstr(path, "[]");
    if (!b || b == path) return 0;
    n = (size_t)(b - path);
    if (groupOut) {
        if (n + 1 > groupSize) return 0;
        memcpy(groupOut, path, n); groupOut[n] = '\0';
    }
    return n;
}
