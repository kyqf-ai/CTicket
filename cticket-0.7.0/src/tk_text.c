/*
** FILE   tk_text.c                                         LAYER L1
** ROLE   UTF-8 解码；字符占格数（半角1/全角2）；按格数裁剪与对齐。
** OWNS   tkI_utf8_decode / tkI_cp_cells / tkI_text_cells / tkI_text_fit / tkI_fit_free
** DEPENDS tk_util
** MUST NOT 查询字体度量；调用 GDI；知道毫米/像素；创建 TkOp
** INPUT  s: UTF-8 NUL 结尾（NULL 视为空串）；spanCells>=0
** OUTPUT TkFit：utf8 归调用方，用 tkI_fit_free
** RULE   格数：U+1100-115F, 2E80-A4CF, AC00-D7A3, F900-FAFF, FE30-FE6F,
**        FF00-FF60, FFE0-FFE6, 20000-3FFFD 为 2 格；控制字符(C0/DEL/C1)为 0 格并被丢弃；
**        其余 1 格。非法 UTF-8 按字节替换为 U+FFFD（1 格）。
** STATUS 已实现
*/
#include "tk_internal.h"

uint32_t tkI_utf8_decode(const char *s, const char *end, int32_t *adv) {
    const unsigned char *p = (const unsigned char *)s;
    size_t avail = (size_t)(end - s);
    uint32_t c, cp;
    int32_t n, i;
    if (avail == 0) { *adv = 1; return 0xFFFD; }   /* 调用方不应如此调用，保证 adv>=1 */
    c = p[0];
    if (c < 0x80) { *adv = 1; return c; }
    if (c >= 0xC2 && c <= 0xDF)      { n = 2; cp = c & 0x1F; }
    else if (c >= 0xE0 && c <= 0xEF) { n = 3; cp = c & 0x0F; }
    else if (c >= 0xF0 && c <= 0xF4) { n = 4; cp = c & 0x07; }
    else { *adv = 1; return 0xFFFD; }
    if ((size_t)n > avail) { *adv = 1; return 0xFFFD; }
    for (i = 1; i < n; i++) {
        if ((p[i] & 0xC0) != 0x80) { *adv = 1; return 0xFFFD; }
        cp = (cp << 6) | (p[i] & 0x3F);
    }
    if ((n == 3 && cp < 0x800) || (n == 4 && cp < 0x10000) ||   /* 过长编码 */
        (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF) {      /* 代理区/越界 */
        *adv = 1; return 0xFFFD;
    }
    *adv = n;
    return cp;
}

int32_t tkI_cp_cells(uint32_t cp) {
    if (cp < 0x20 || (cp >= 0x7F && cp <= 0x9F)) return 0;
    if ((cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0xA4CF) ||
        (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xF900 && cp <= 0xFAFF) ||
        (cp >= 0xFE30 && cp <= 0xFE6F) || (cp >= 0xFF00 && cp <= 0xFF60) ||
        (cp >= 0xFFE0 && cp <= 0xFFE6) || (cp >= 0x20000 && cp <= 0x3FFFD))
        return 2;
    return 1;
}

int32_t tkI_text_cells(const char *s, size_t len) {
    const char *p = s, *end = s + len;
    int64_t total = 0;
    if (!s) return 0;
    while (p < end) {
        int32_t adv;
        uint32_t cp = tkI_utf8_decode(p, end, &adv);
        total += tkI_cp_cells(cp);
        p += adv;
        if (total > INT32_MAX) return INT32_MAX;
    }
    return (int32_t)total;
}

TkResult tkI_text_fit(const char *s, int32_t spanCells, TkAlign align, TkOverflow ov, TkFit *out) {
    const char *p, *end;
    char *buf;
    size_t o = 0;
    int64_t need = 0, used = 0;
    int full = 0;

    if (!out) return TK_E_INVALID_ARG;
    memset(out, 0, sizeof *out);
    if (spanCells < 0 || (unsigned)align > TK_ALIGN_RIGHT ||
        (ov != TK_OVERFLOW_CLIP && ov != TK_OVERFLOW_SHRINK))
        return TK_E_INVALID_ARG;
    if (!s) s = "";
    if (strlen(s) >= (size_t)TK_LIM_STRING) return TK_E_LIMIT;

    p = s; end = s + strlen(s);
    buf = (char *)tkI_malloc((size_t)(end - s) * 3 + 1);   /* 最坏：每字节变 U+FFFD(3B) */
    if (!buf) return TK_E_NOMEM;

    while (p < end) {
        int32_t adv, w;
        uint32_t cp = tkI_utf8_decode(p, end, &adv);
        w = tkI_cp_cells(cp);
        if (w > 0) {
            need += w;
            if (ov == TK_OVERFLOW_SHRINK || (!full && used + w <= spanCells)) {
                if (cp == 0xFFFD && !(adv == 3 && (unsigned char)p[0] == 0xEF)) {
                    buf[o++] = (char)0xEF; buf[o++] = (char)0xBF; buf[o++] = (char)0xBD;
                } else {
                    memcpy(buf + o, p, (size_t)adv); o += (size_t)adv;
                }
                used += w;
            } else {
                full = 1;      /* 一旦放不下就停止收字符，保持原文顺序 */
            }
        }
        p += adv;
    }
    buf[o] = '\0';

    if (ov == TK_OVERFLOW_SHRINK && used > spanCells) used = spanCells;
    out->utf8 = buf;
    out->needCells = (int32_t)(need > INT32_MAX ? INT32_MAX : need);
    out->usedCells = (int32_t)used;
    out->truncated = (ov == TK_OVERFLOW_CLIP && need > used);
    {
        int32_t rem = spanCells - out->usedCells;
        if (rem < 0) rem = 0;
        out->padCells = (align == TK_ALIGN_LEFT) ? 0 : (align == TK_ALIGN_CENTER) ? rem / 2 : rem;
    }
    return TK_OK;
}

void tkI_fit_free(TkFit *f) { if (f) { tkI_free(f->utf8); f->utf8 = NULL; } }
