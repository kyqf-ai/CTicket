/*
** FILE   tk_displaylist.c                                  LAYER L1
** ROLE   显示列表容器、深拷贝、只读访问、稳定文本 dump。
** OWNS   tk_dl_*；tkI_dl_new；tkI_dl_push
** DEPENDS tk_util
** MUST NOT 做任何版面或绘制决策
** RULES
**  D1 push 深拷贝 utf8 / fontFace / bits（bits 长度 = TK_STRIDE_1BPP(imgW)*imgH）；
**     失败时列表不变。tk_dl_op 返回的指针在下一次 push 前有效。
**  D2 dump 格式（每指令一行，字段顺序固定，整数十进制，换行固定 '\n'，与平台无关）：
**       PAPER <w> <h>
**       TEXT  id=%d box=%d,%d,%d,%d col=%06X cells=%d cw=%d al=%d fh=%d fw=%d [sc=%d，仅 scale>=2 时] font="%s" text="%s"
**       LINE  id=%d box=... col=%06X pen=%d
**       RECT  id=%d box=... col=%06X pen=%d fill=%d
**       IMAGE id=%d box=... col=%06X img=%dx%d
**     字符串转义：\\ \" \n \r \t，其余 <0x20 与 0x7F 用 \xNN；>=0x80 的字节原样输出。
** STATUS 已实现
*/
#include "tk_internal.h"
#include <stdio.h>

TkResult tkI_dl_new(TkUnit paperW, TkUnit paperH, TkDisplayList **out) {
    TkDisplayList *dl;
    if (!out) return TK_E_INVALID_ARG;
    *out = NULL;
    if (paperW < 0 || paperH < 0) return TK_E_INVALID_ARG;
    dl = (TkDisplayList *)tkI_calloc(1, sizeof *dl);
    if (!dl) return TK_E_NOMEM;
    dl->paperW = paperW; dl->paperH = paperH;
    *out = dl;
    return TK_OK;
}

static void dl_op_free(TkOp *op) {
    tkI_free((void *)op->utf8);
    tkI_free((void *)op->fontFace);
    tkI_free((void *)op->bits);
    memset(op, 0, sizeof *op);
}

TkResult tkI_dl_push(TkDisplayList *dl, const TkOp *op) {
    TkOp n;
    size_t blen = 0;
    void *arr;
    TkResult r;
    if (!dl || !op || op->type < TK_OP_TEXT || op->type > TK_OP_IMAGE) return TK_E_INVALID_ARG;
    n = *op;
    n.utf8 = NULL; n.fontFace = NULL; n.bits = NULL;
    if (op->type == TK_OP_IMAGE) {
        if (!op->bits || op->imgW <= 0 || op->imgH <= 0) return TK_E_INVALID_ARG;
        if ((int64_t)TK_STRIDE_1BPP(op->imgW) * op->imgH > TK_LIM_IMAGE_BYTES) return TK_E_LIMIT;
        blen = (size_t)TK_STRIDE_1BPP(op->imgW) * (size_t)op->imgH;
    }
    if (op->utf8) { n.utf8 = tkI_strdup(op->utf8); if (!n.utf8) return TK_E_NOMEM; }
    if (op->fontFace) {
        n.fontFace = tkI_strdup(op->fontFace);
        if (!n.fontFace) { dl_op_free(&n); return TK_E_NOMEM; }
    }
    if (blen) {
        uint8_t *b = (uint8_t *)tkI_malloc(blen);
        if (!b) { dl_op_free(&n); return TK_E_NOMEM; }
        memcpy(b, op->bits, blen);
        n.bits = b;
    }
    arr = dl->ops;
    r = tkI_grow(&arr, &dl->cap, dl->count + 1, sizeof(TkOp));
    if (r != TK_OK) { dl_op_free(&n); return r; }
    dl->ops = (TkOp *)arr;
    dl->ops[dl->count++] = n;
    return TK_OK;
}

void tk_dl_free(TkDisplayList *dl) {
    int32_t i;
    if (!dl) return;
    for (i = 0; i < dl->count; i++) dl_op_free(&dl->ops[i]);
    tkI_free(dl->ops);
    tkI_free(dl);
}

/* 深拷贝（0.6.0）：tked_render 报表首页要返回归调用方的显示列表 */
TkResult tkI_dl_clone(const TkDisplayList *src, TkDisplayList **out) {
    TkDisplayList *dl = NULL;
    int32_t i;
    TkResult r;
    if (out) *out = NULL;
    if (!src || !out) return TK_E_INVALID_ARG;
    r = tkI_dl_new(src->paperW, src->paperH, &dl);
    if (r != TK_OK) return r;
    for (i = 0; i < src->count; i++) {
        r = tkI_dl_push(dl, &src->ops[i]);
        if (r != TK_OK) { tk_dl_free(dl); return r; }
    }
    *out = dl;
    return TK_OK;
}

int32_t tk_dl_count(const TkDisplayList *dl) { return dl ? dl->count : 0; }
const TkOp *tk_dl_op(const TkDisplayList *dl, int32_t i)
    { return (dl && i >= 0 && i < dl->count) ? &dl->ops[i] : NULL; }
TkResult tk_dl_paper(const TkDisplayList *dl, TkUnit *w, TkUnit *h) {
    if (w) *w = dl ? dl->paperW : 0;           /* 失败时 out 置 0（C1） */
    if (h) *h = dl ? dl->paperH : 0;
    return dl ? TK_OK : TK_E_INVALID_ARG;
}

/* ------------------------------ dump ------------------------------ */
typedef struct { char *p; size_t len, cap; int oom; } DlStr;

static void dl_put(DlStr *s, const char *t, size_t n) {
    if (s->oom) return;
    if (s->len + n + 1 > s->cap) {
        size_t nc = s->cap ? s->cap : 256;
        char *np;
        while (nc < s->len + n + 1) nc *= 2;
        np = (char *)tkI_realloc(s->p, nc);
        if (!np) { s->oom = 1; return; }
        s->p = np; s->cap = nc;
    }
    memcpy(s->p + s->len, t, n);
    s->len += n;
    s->p[s->len] = '\0';
}
static void dl_puts(DlStr *s, const char *t) { dl_put(s, t, strlen(t)); }

static void dl_put_escaped(DlStr *s, const char *t) {
    const unsigned char *p = (const unsigned char *)(t ? t : "");
    char tmp[8];
    for (; *p; p++) {
        switch (*p) {
        case '\\': dl_puts(s, "\\\\"); break;
        case '"':  dl_puts(s, "\\\""); break;
        case '\n': dl_puts(s, "\\n");  break;
        case '\r': dl_puts(s, "\\r");  break;
        case '\t': dl_puts(s, "\\t");  break;
        default:
            if (*p < 0x20 || *p == 0x7F) { sprintf(tmp, "\\x%02X", *p); dl_puts(s, tmp); }
            else dl_put(s, (const char *)p, 1);
        }
    }
}

TkResult tk_dl_dump(const TkDisplayList *dl, char **outText) {
    DlStr s;
    char line[256];
    int32_t i;
    if (!outText) return TK_E_INVALID_ARG;
    *outText = NULL;
    if (!dl) return TK_E_INVALID_ARG;
    memset(&s, 0, sizeof s);
    sprintf(line, "PAPER %d %d\n", (int)dl->paperW, (int)dl->paperH);
    dl_puts(&s, line);
    for (i = 0; i < dl->count; i++) {
        const TkOp *o = &dl->ops[i];
        char head[160];
        const char *name = o->type == TK_OP_TEXT ? "TEXT" : o->type == TK_OP_LINE ? "LINE"
                         : o->type == TK_OP_RECT ? "RECT" : "IMAGE";
        sprintf(head, "%s id=%d box=%d,%d,%d,%d col=%06X", name, (int)o->srcId,
                (int)o->box.left, (int)o->box.top, (int)o->box.right, (int)o->box.bottom,
                (unsigned)(o->color & 0xFFFFFFu));
        dl_puts(&s, head);
        switch (o->type) {
        case TK_OP_TEXT:
            sprintf(line, " cells=%d cw=%d al=%d fh=%d fw=%d", (int)o->cells, (int)o->cellW,
                    (int)o->align, (int)o->fontHeight, (int)o->fontWeight);
            dl_puts(&s, line);
            if (o->scale > 1) { sprintf(line, " sc=%d", (int)o->scale); dl_puts(&s, line); }   /* 仅倍宽时输出，旧黄金文件不变 */
            dl_puts(&s, " font=\""); dl_put_escaped(&s, o->fontFace);
            dl_puts(&s, "\" text=\""); dl_put_escaped(&s, o->utf8); dl_puts(&s, "\"");
            break;
        case TK_OP_LINE:
            sprintf(line, " pen=%d", (int)o->penWidth); dl_puts(&s, line); break;
        case TK_OP_RECT:
            sprintf(line, " pen=%d fill=%d", (int)o->penWidth, (int)o->fill); dl_puts(&s, line); break;
        case TK_OP_IMAGE:
            sprintf(line, " img=%dx%d", (int)o->imgW, (int)o->imgH); dl_puts(&s, line); break;
        }
        dl_puts(&s, "\n");
    }
    if (s.oom) { tkI_free(s.p); return TK_E_NOMEM; }
    *outText = s.p;
    return TK_OK;
}
