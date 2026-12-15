/*
** FILE   tk_io.c                                           LAYER L3
** ROLE   .ctkt 文件读写（分块 TLV）。
** OWNS   tk_template_load / save / load_mem / save_mem
** DEPENDS tk_util，以及【仅公开的】tk_template_* API（不访问 struct TkTemplate 成员）
** MUST NOT 使用 fwrite(struct)；写入指针值；信任文件中的任何长度字段
** FORMAT 小端。0.6.0 起魔数为 "CTK3"（旧库 0.5.x 见非 CTKT 魔数直接 TK_E_FORMAT，
**        即旧库硬拒绝新文件——不能跳过报表数据后静默显示；0.6.0 兼容读 "CTKT" v1/v2）。
**        0.6.1 起写入分两档：无报表元素 -> CTKT v2（0.5.x 旧宿主可读，DECL 不带 fmt 尾
**        字段，与旧字节形态一致）；有报表元素 -> CTK3 v3（RGRP 块 + DECL 尾字段 fmt）。
**        Header: 4B 魔数, u16 version, u16 flags(=0)
**        Chunk*: tag(4 个 ASCII 字节) u32 length, payload[length]
**          'META' str name, i32 paperW,paperH,copies,cpi,lpi,originX,originY, str defaultFont, i32 defaultFontHeight
**          'COPY' u32 count, str name[count]
**          'DECL' str name, str sample, str desc, str fmt       （每个字段声明一块；fmt 为 0.6.0 追加尾字段，
**                                                                 旧文件无尾字段时 fmt 取 NULL）
**          'ELEM' i32 type; str text, str fontFace, i32 fontHeight,fontWeight,align, u32 color;
**                 然后按 type：
**                   TEXT/FIELD: i32 row,col,span,overflow  [v2：i32 scale, vertical, maxRows, u32 flags]
**                   LINE : i32 left,top,right,bottom, penWidth, vertical
**                   TABLE: i32 left,top,right,bottom, rows,cols,rowHeight,gridPen,headerRows,repeatRows,
**                          i32 colWidths[cols], str cells[rows*cols]
**                   REPORT(v3): i32 left,top,right,bottom   （附属数据紧随其后的 RGRP 块）
**                   IMAGE: i32 left,top,right,bottom, w,h, u32 bitsLen, bytes[bitsLen]
**          'RGRP'(v3，紧随 type=REPORT 的 ELEM 后，最多一次) i32 pen,
**                 u32 trackCount, i32 trackW[trackCount],
**                 u32 rowCount, 每行 i32 role,height,groupLevel,
**                 u32 cellCount, 每格 i32 row,track,rowSpan,colSpan, str text, str fontFace,
**                     i32 fontHeight,fontWeight,align,overflow,scale, u32 color,border, i32 borderPen,
**                 str groupBy[4]
**          'END ' 空块，必须存在（用来识别截断）
**        字符串 = u32 长度 + UTF-8 字节（无终止符，空串/NULL 都写长度 0）。
** v2（0.2.0）：TEXT/FIELD 的 ELEM 块尾追加 scale / vertical / maxRows / flags 四个 32 位值；v1 文件没有，读取时取 0。
** v3（0.6.0）：新魔数 CTK3；新块 RGRP；DECL 块尾追加 fmt（0.6.1 起 fmt 仅在 CTK3 文件里写）。
** RULES
**  O1 未知 tag：跳过。块内多出的尾部字节：忽略（新版本只在块尾追加字段）。
**  O2 version==0 -> TK_E_FORMAT；version>TK_FORMAT_VERSION 且无 TK_IO_ALLOW_NEWER -> TK_E_VERSION。
**  O3 META 必须最先出现且仅一次；缺 END -> TK_E_FORMAT。
**  O4 读取全程做越界检查；任何 length 超过剩余字节、字符串超过 TK_LIM_STRING、
**     或 tk_template_* 拒绝了内容 -> TK_E_FORMAT。失败时不泄漏。
**  O5 元素 id 不落盘，加载后按顺序重新分配（1..n）。
**  O6 保存先写 path.tmp 再 rename（目标已存在则先删除再 rename），避免半截文件。
**  O7 path 一律按 UTF-8 解释（Windows 上经 tkI_fopen/_wfopen 转宽字符）。
**  O8 保存与读取共用 IO_MAX_FILE 上限：超限时 tk_template_save* 返回 TK_E_LIMIT，保证写得出就读得回。
**     临时文件名固定为 path.tmp：同一路径的并发保存不受保护（后写者胜，不保证原子互斥）。
** STATUS 已实现
*/
#include "tk_internal.h"
#include <stdio.h>

#define IO_MAX_FILE (64u * 1024u * 1024u)

/* ============================== 写 ============================== */
typedef struct { uint8_t *p; size_t len, cap; int oom; } IoBuf;

static void io_put(IoBuf *b, const void *d, size_t n) {
    if (b->oom) return;
    if (n > SIZE_MAX / 2 - b->len) { b->oom = 1; return; }          /* len+n 与翻倍都不会回绕 */
    if (b->len + n > b->cap) {
        size_t nc = b->cap ? b->cap : 1024;
        uint8_t *np;
        while (nc < b->len + n) nc *= 2;
        np = (uint8_t *)tkI_realloc(b->p, nc);
        if (!np) { b->oom = 1; return; }
        b->p = np; b->cap = nc;
    }
    if (n) memcpy(b->p + b->len, d, n);
    b->len += n;
}
static void io_u16(IoBuf *b, uint32_t v) { uint8_t t[2]; t[0] = (uint8_t)v; t[1] = (uint8_t)(v >> 8); io_put(b, t, 2); }
static void io_u32(IoBuf *b, uint32_t v) {
    uint8_t t[4]; t[0] = (uint8_t)v; t[1] = (uint8_t)(v >> 8); t[2] = (uint8_t)(v >> 16); t[3] = (uint8_t)(v >> 24);
    io_put(b, t, 4);
}
static void io_i32(IoBuf *b, int32_t v) { io_u32(b, (uint32_t)v); }
static void io_str(IoBuf *b, const char *s) {
    size_t n = s ? strlen(s) : 0;
    io_u32(b, (uint32_t)n); io_put(b, s, n);
}
static size_t io_begin(IoBuf *b, const char *tag) { size_t at; io_put(b, tag, 4); at = b->len; io_u32(b, 0); return at; }
static void io_end(IoBuf *b, size_t at) {
    uint32_t n;
    if (b->oom) return;
    if (b->len - at - 4 > 0xFFFFFFFFu) { b->oom = 1; return; }      /* 段长度字段是 u32：放不下就报错，不静默截断 */
    n = (uint32_t)(b->len - at - 4);
    b->p[at] = (uint8_t)n; b->p[at + 1] = (uint8_t)(n >> 8); b->p[at + 2] = (uint8_t)(n >> 16); b->p[at + 3] = (uint8_t)(n >> 24);
}

static TkResult io_write_elem(IoBuf *b, const TkTemplate *t, int32_t index) {
    TkElemDesc d;
    TkResult r = tk_template_elem_at(t, index, &d);
    size_t at;
    int32_t i, j;
    if (r != TK_OK) return r;
    at = io_begin(b, "ELEM");
    io_i32(b, (int32_t)d.type); io_str(b, d.text); io_str(b, d.fontFace);
    io_i32(b, d.fontHeight); io_i32(b, d.fontWeight); io_i32(b, (int32_t)d.align); io_u32(b, d.color);
    switch (d.type) {
    case TK_ELEM_TEXT: case TK_ELEM_FIELD:
        io_i32(b, d.row); io_i32(b, d.col); io_i32(b, d.span); io_i32(b, (int32_t)d.overflow);
        io_i32(b, d.scale); io_i32(b, d.vertical); io_i32(b, d.maxRows); io_u32(b, d.flags);   /* v2：块尾追加 */
        break;
    case TK_ELEM_LINE:
        io_i32(b, d.rect.left); io_i32(b, d.rect.top); io_i32(b, d.rect.right); io_i32(b, d.rect.bottom);
        io_i32(b, d.penWidth); io_i32(b, d.vertical);
        break;
    case TK_ELEM_TABLE:
        io_i32(b, d.rect.left); io_i32(b, d.rect.top); io_i32(b, d.rect.right); io_i32(b, d.rect.bottom);
        io_i32(b, d.rows); io_i32(b, d.cols); io_i32(b, d.rowHeight); io_i32(b, d.gridPen);
        io_i32(b, d.headerRows); io_i32(b, d.repeatRows);
        for (j = 0; j < d.cols; j++) { TkUnit w = 0; tk_template_table_get_colwidth(t, d.id, j, &w); io_i32(b, w); }
        for (i = 0; i < d.rows; i++)
            for (j = 0; j < d.cols; j++) { const char *p = NULL; tk_template_table_get_cell(t, d.id, i, j, &p); io_str(b, p); }
        break;
    case TK_ELEM_IMAGE: {
        int32_t w = 0, h = 0, n = 0; const uint8_t *bits = NULL;
        tk_template_image_get(t, d.id, &w, &h, &bits, &n);
        io_i32(b, d.rect.left); io_i32(b, d.rect.top); io_i32(b, d.rect.right); io_i32(b, d.rect.bottom);
        io_i32(b, w); io_i32(b, h); io_u32(b, (uint32_t)n);
        if (n > 0) io_put(b, bits, (size_t)n);
        break; }
    case TK_ELEM_REPORT:
        io_i32(b, d.rect.left); io_i32(b, d.rect.top); io_i32(b, d.rect.right); io_i32(b, d.rect.bottom);
        break;
    }
    io_end(b, at);
    return TK_OK;
}

/* RGRP：报表附属数据（紧随 REPORT 元素的 ELEM 块后）。只用公开 tk_report_* API。 */
static TkResult io_write_report(IoBuf *b, const TkTemplate *t, int32_t id) {
    size_t at = io_begin(b, "RGRP");
    int32_t i, n;
    io_i32(b, tk_report_pen(t, id));
    n = tk_report_track_count(t, id);
    io_u32(b, (uint32_t)n);
    for (i = 0; i < n; i++) { TkUnit w = 0; tk_report_track_get_width(t, id, i, &w); io_i32(b, w); }
    n = tk_report_row_count(t, id);
    io_u32(b, (uint32_t)n);
    for (i = 0; i < n; i++) {
        TkRRow r;
        TkResult rr = tk_report_row_get(t, id, i, &r);
        if (rr != TK_OK) return rr;
        io_i32(b, (int32_t)r.role); io_i32(b, r.height); io_i32(b, r.groupLevel);
    }
    n = tk_report_cell_count(t, id);
    io_u32(b, (uint32_t)n);
    for (i = 0; i < n; i++) {
        TkRCell c;
        TkResult rr = tk_report_cell_at(t, id, i, &c);
        if (rr != TK_OK) return rr;
        io_i32(b, c.row); io_i32(b, c.track); io_i32(b, c.rowSpan); io_i32(b, c.colSpan);
        io_str(b, c.text); io_str(b, c.fontFace);
        io_i32(b, c.fontHeight); io_i32(b, c.fontWeight); io_i32(b, (int32_t)c.align);
        io_i32(b, (int32_t)c.overflow); io_i32(b, c.scale);
        io_u32(b, c.color); io_u32(b, c.border); io_i32(b, c.borderPen);
    }
    for (i = 0; i < TK_RGROUP_MAX; i++) io_str(b, tk_report_group(t, id, i));
    io_end(b, at);
    return TK_OK;
}

/* 0.6.1：无报表元素的模板仍写 CTKT v2——旧版宿主（只认 CTKT <=2）要能打开
** 新库存的磅单模板；只有真带报表网格的模板才需要 CTK3 v3。v2 的 DECL 块不写
** fmt 尾字段（fmt 只服务于报表聚合），与 0.5.x 的字节形态一致。 */
static int io_tpl_has_report(const TkTemplate *t) {
    int32_t i, n = tk_template_elem_count(t);
    for (i = 0; i < n; i++) {
        TkElemDesc d;
        if (tk_template_elem_at(t, i, &d) == TK_OK && d.type == TK_ELEM_REPORT) return 1;
    }
    return 0;
}

TkResult tk_template_save_mem(const TkTemplate *t, void **outData, size_t *outLen) {
    IoBuf b;
    TkTemplateMeta m;
    TkElemDesc d0;
    TkResult r;
    size_t at;
    int32_t i, n;
    int hasReport;
    if (outData) *outData = NULL;
    if (outLen) *outLen = 0;
    if (!t || !outData || !outLen) return TK_E_INVALID_ARG;
    r = tk_template_get_meta(t, &m);
    if (r != TK_OK) return r;
    hasReport = io_tpl_has_report(t);
    memset(&b, 0, sizeof b);
    if (hasReport) { io_put(&b, "CTK3", 4); io_u16(&b, TK_FORMAT_VERSION); }
    else           { io_put(&b, "CTKT", 4); io_u16(&b, 2); }
    io_u16(&b, 0);

    at = io_begin(&b, "META");
    io_str(&b, m.name); io_i32(&b, m.paperW); io_i32(&b, m.paperH); io_i32(&b, m.copies);
    io_i32(&b, (int32_t)m.grid.cpi); io_i32(&b, (int32_t)m.grid.lpi);
    io_i32(&b, m.grid.originX); io_i32(&b, m.grid.originY);
    io_str(&b, m.defaultFont); io_i32(&b, m.defaultFontHeight);
    io_end(&b, at);

    at = io_begin(&b, "COPY");
    io_u32(&b, (uint32_t)m.copies);
    for (i = 0; i < m.copies; i++) io_str(&b, tk_template_copy_name(t, i));
    io_end(&b, at);

    n = tk_template_decl_count(t);
    for (i = 0; i < n; i++) {
        TkFieldDecl d;
        if (tk_template_decl_at(t, i, &d) != TK_OK) continue;
        at = io_begin(&b, "DECL");
        io_str(&b, d.name); io_str(&b, d.sample); io_str(&b, d.desc);
        if (hasReport) io_str(&b, d.fmt);                  /* v3 才有尾字段；v2 与 0.5.x 字节一致 */
        io_end(&b, at);
    }
    n = tk_template_elem_count(t);
    for (i = 0; i < n; i++) {
        r = io_write_elem(&b, t, i);
        if (r != TK_OK) { tkI_free(b.p); return r; }
        if (tk_template_elem_at(t, i, &d0) == TK_OK && d0.type == TK_ELEM_REPORT) {
            r = io_write_report(&b, t, d0.id);
            if (r != TK_OK) { tkI_free(b.p); return r; }
        }
    }
    at = io_begin(&b, "END "); io_end(&b, at);
    if (b.oom) { tkI_free(b.p); return TK_E_NOMEM; }
    if (b.len > IO_MAX_FILE) { tkI_free(b.p); return TK_E_LIMIT; }     /* 与 tk_template_load 同一上限：写得出就读得回 */
    *outData = b.p; *outLen = b.len;
    return TK_OK;
}

/* ============================== 读 ============================== */
typedef struct { const uint8_t *p, *end; int bad, oom; } IoRd;

/* 记下模型 API 报告的内存不足，避免被笼统归为“文件损坏” */
static TkResult io_chk(IoRd *r, TkResult x) { if (x == TK_E_NOMEM) r->oom = 1; return x; }

static uint32_t rd_u32(IoRd *r) {
    uint32_t v;
    if (r->bad || (size_t)(r->end - r->p) < 4) { r->bad = 1; return 0; }
    v = (uint32_t)r->p[0] | ((uint32_t)r->p[1] << 8) | ((uint32_t)r->p[2] << 16) | ((uint32_t)r->p[3] << 24);
    r->p += 4;
    return v;
}
static int32_t rd_i32(IoRd *r) { return (int32_t)rd_u32(r); }
/* 读字符串，返回 malloc 拷贝（失败返回 NULL 并置 bad；内存不足也置 bad）。 */
static char *rd_str(IoRd *r) {
    uint32_t n = rd_u32(r);
    char *s;
    if (r->bad) return NULL;
    if (n >= (uint32_t)TK_LIM_STRING || (size_t)(r->end - r->p) < n) { r->bad = 1; return NULL; }
    s = tkI_strndup((const char *)r->p, n);
    if (!s) { r->bad = 1; r->oom = 1; return NULL; }
    r->p += n;
    return s;
}

static TkResult io_read_elem(TkTemplate *t, IoRd *r, int32_t *outId) {
    TkElemDesc d;
    char *text, *face, **cells = NULL;
    int32_t id = 0, i, ncell = 0;
    TkUnit *cw = NULL;
    uint32_t bitsLen = 0; const uint8_t *bits = NULL; int32_t iw = 0, ih = 0;
    TkResult res;
    if (outId) *outId = 0;
    memset(&d, 0, sizeof d);
    d.type = (TkElemType)rd_i32(r);
    text = rd_str(r); face = rd_str(r);
    d.fontHeight = rd_i32(r); d.fontWeight = rd_i32(r); d.align = (TkAlign)rd_i32(r); d.color = rd_u32(r);
    switch (d.type) {
    case TK_ELEM_TEXT: case TK_ELEM_FIELD:
        d.row = rd_i32(r); d.col = rd_i32(r); d.span = rd_i32(r); d.overflow = (TkOverflow)rd_i32(r);
        if (!r->bad && (size_t)(r->end - r->p) >= 16) {        /* v2 追加字段；v1 文件在此处已结束 */
            d.scale = rd_i32(r); d.vertical = rd_i32(r); d.maxRows = rd_i32(r); d.flags = rd_u32(r);
        }
        break;
    case TK_ELEM_LINE:
        d.rect.left = rd_i32(r); d.rect.top = rd_i32(r); d.rect.right = rd_i32(r); d.rect.bottom = rd_i32(r);
        d.penWidth = rd_i32(r); d.vertical = rd_i32(r);
        break;
    case TK_ELEM_TABLE:
        d.rect.left = rd_i32(r); d.rect.top = rd_i32(r); d.rect.right = rd_i32(r); d.rect.bottom = rd_i32(r);
        d.rows = rd_i32(r); d.cols = rd_i32(r); d.rowHeight = rd_i32(r); d.gridPen = rd_i32(r);
        d.headerRows = rd_i32(r); d.repeatRows = rd_i32(r);
        if (!r->bad && (d.rows < 1 || d.cols < 1 || d.rows > TK_LIM_TABLE_ROWS || d.cols > TK_LIM_TABLE_COLS ||
                        d.rows * d.cols > TK_LIM_CELLS)) { r->bad = 1; break; }
        if (!r->bad) {
            cw = (TkUnit *)tkI_calloc((size_t)d.cols, sizeof(TkUnit));
            cells = (char **)tkI_calloc((size_t)d.rows * (size_t)d.cols, sizeof(char *));
            if (!cw || !cells) { r->bad = 1; r->oom = 1; break; }
            ncell = d.rows * d.cols;
            for (i = 0; i < d.cols; i++) cw[i] = rd_i32(r);
            for (i = 0; i < ncell && !r->bad; i++) cells[i] = rd_str(r);
        }
        break;
    case TK_ELEM_IMAGE:
        d.rect.left = rd_i32(r); d.rect.top = rd_i32(r); d.rect.right = rd_i32(r); d.rect.bottom = rd_i32(r);
        iw = rd_i32(r); ih = rd_i32(r); bitsLen = rd_u32(r);
        if (!r->bad && bitsLen > 0 && (iw <= 0 || ih <= 0 || iw > 65535 || ih > 65535)) r->bad = 1;   /* 不可信宽高在边界处拒绝 */
        if (!r->bad && bitsLen > 0) {
            if ((size_t)(r->end - r->p) < bitsLen) r->bad = 1;
            else { bits = r->p; r->p += bitsLen; }
        }
        break;
    case TK_ELEM_REPORT:
        d.rect.left = rd_i32(r); d.rect.top = rd_i32(r); d.rect.right = rd_i32(r); d.rect.bottom = rd_i32(r);
        break;
    default: r->bad = 1;
    }
    res = TK_E_FORMAT;
    if (!r->bad) {
        d.text = text; d.fontFace = face;
        if (io_chk(r, tk_template_elem_add(t, &d, &id)) == TK_OK) {
            res = TK_OK;
            if (outId) *outId = id;
            if (d.type == TK_ELEM_TABLE) {
                for (i = 0; res == TK_OK && i < d.cols; i++)
                    if (cw[i] && io_chk(r, tk_template_table_set_colwidth(t, id, i, cw[i])) != TK_OK) res = TK_E_FORMAT;
                for (i = 0; res == TK_OK && i < ncell; i++)
                    if (cells[i] && *cells[i]) {
                        TkResult rr = tk_template_table_set_cell(t, id, i / d.cols, i % d.cols, cells[i]);
                        if (rr == TK_E_NOMEM) res = rr; else if (rr != TK_OK) res = TK_E_FORMAT;
                    }
            } else if (d.type == TK_ELEM_IMAGE && bitsLen > 0) {
                TkResult rr = tk_template_image_set(t, id, iw, ih, bits, (int32_t)bitsLen);
                res = rr == TK_E_NOMEM ? rr : (rr == TK_OK ? TK_OK : TK_E_FORMAT);
            }
        }
    }
    tkI_free(text); tkI_free(face); tkI_free(cw);
    if (cells) { for (i = 0; i < ncell; i++) tkI_free(cells[i]); tkI_free(cells); }
    return res;
}

static TkResult io_read_meta(IoRd *r, TkTemplate **out) {
    TkTemplateMeta m;
    char *name = rd_str(r), *font;
    TkResult res;
    memset(&m, 0, sizeof m);
    m.paperW = rd_i32(r); m.paperH = rd_i32(r); m.copies = rd_i32(r);
    m.grid.cpi = (TkCpi)rd_i32(r); m.grid.lpi = (TkLpi)rd_i32(r);
    m.grid.originX = rd_i32(r); m.grid.originY = rd_i32(r);
    font = rd_str(r); m.defaultFontHeight = rd_i32(r);
    res = TK_E_FORMAT;
    if (!r->bad) {
        m.name = name; m.defaultFont = font;
        res = tk_template_new(&m, out);
        if (res != TK_OK && res != TK_E_NOMEM) res = TK_E_FORMAT;
    }
    tkI_free(name); tkI_free(font);
    return res;
}

/* RGRP 读取：应用到刚添加的 REPORT 元素。只用公开 tk_report_* API。 */
static TkResult io_read_report(TkTemplate *t, int32_t reportId, IoRd *r) {
    uint32_t trackN, rowN, cellN, i, k;
    TkResult res = TK_E_FORMAT;
    int32_t pen = rd_i32(r);
    if (r->bad || pen < 0) return TK_E_FORMAT;
    trackN = rd_u32(r);
    if (r->bad || trackN > (uint32_t)TK_LIM_R_TRACKS) return TK_E_FORMAT;
    if (io_chk(r, tk_report_set_pen(t, reportId, pen)) != TK_OK) return TK_E_FORMAT;
    for (i = 0; i < trackN && !r->bad; i++) {
        int32_t w = rd_i32(r);
        if (w <= 0 || io_chk(r, tk_report_track_add(t, reportId, w, NULL)) != TK_OK) { r->bad = 1; break; }
    }
    rowN = rd_u32(r);
    if (r->bad || rowN > (uint32_t)TK_LIM_R_ROWS) return TK_E_FORMAT;
    for (i = 0; i < rowN && !r->bad; i++) {
        TkRRow row;
        memset(&row, 0, sizeof row);
        row.role = (TkRowRole)rd_i32(r);
        row.height = rd_i32(r);
        row.groupLevel = rd_i32(r);
        if (io_chk(r, tk_report_row_add(t, reportId, &row, NULL)) != TK_OK) { r->bad = 1; break; }
    }
    cellN = rd_u32(r);
    if (r->bad || cellN > (uint32_t)TK_LIM_R_CELLS) return TK_E_FORMAT;
    for (i = 0; i < cellN && !r->bad; i++) {
        TkRCell cell;
        char *text, *face;
        memset(&cell, 0, sizeof cell);
        cell.row = rd_i32(r); cell.track = rd_i32(r); cell.rowSpan = rd_i32(r); cell.colSpan = rd_i32(r);
        text = rd_str(r); face = rd_str(r);
        cell.fontHeight = rd_i32(r); cell.fontWeight = rd_i32(r); cell.align = (TkAlign)rd_i32(r);
        cell.overflow = (TkOverflow)rd_i32(r); cell.scale = rd_i32(r);
        cell.color = rd_u32(r); cell.border = rd_u32(r); cell.borderPen = rd_i32(r);
        if (!r->bad) {
            cell.text = text; cell.fontFace = face;
            res = tk_report_cell_add(t, reportId, &cell);
            if (res == TK_E_NOMEM) { tkI_free(text); tkI_free(face); return res; }
            if (res != TK_OK) r->bad = 1;
        }
        tkI_free(text); tkI_free(face);
    }
    for (k = 0; k < TK_RGROUP_MAX && !r->bad; k++) {
        char *g = rd_str(r);
        if (!r->bad && g && *g && io_chk(r, tk_report_set_group(t, reportId, (int32_t)k, g)) != TK_OK) r->bad = 1;
        tkI_free(g);
    }
    return r->bad ? TK_E_FORMAT : TK_OK;
}

TkResult tk_template_load_mem(const void *data, size_t len, uint32_t flags, TkTemplate **out) {
    const uint8_t *p = (const uint8_t *)data, *end;
    TkTemplate *t = NULL;
    uint32_t version;
    int gotEnd = 0;
    int32_t lastReportId = 0;
    int isV3;
    TkResult res = TK_OK;
    if (out) *out = NULL;
    if (!data || !out) return TK_E_INVALID_ARG;
    if (len < 8) return TK_E_FORMAT;
    if (memcmp(p, "CTK3", 4) == 0) isV3 = 1;
    else if (memcmp(p, "CTKT", 4) == 0) isV3 = 0;
    else return TK_E_FORMAT;
    version = (uint32_t)p[4] | ((uint32_t)p[5] << 8);
    if (version == 0) return TK_E_FORMAT;
    if (isV3 && version < 3) return TK_E_FORMAT;                 /* 魔数与版本号必须匹配 */
    if (!isV3 && version > 2) return TK_E_FORMAT;                /* CTKT 上限 v2（v3 数据在 CTK3 里） */
    if (version > TK_FORMAT_VERSION && !(flags & TK_IO_ALLOW_NEWER)) return TK_E_VERSION;
    end = p + len; p += 8;
    while (p < end && !gotEnd && res == TK_OK) {
        IoRd rd; char tag[5]; uint32_t n;
        if ((size_t)(end - p) < 8) { res = TK_E_FORMAT; break; }
        memcpy(tag, p, 4); tag[4] = '\0';
        n = (uint32_t)p[4] | ((uint32_t)p[5] << 8) | ((uint32_t)p[6] << 16) | ((uint32_t)p[7] << 24);
        p += 8;
        if ((size_t)(end - p) < n) { res = TK_E_FORMAT; break; }
        rd.p = p; rd.end = p + n; rd.bad = 0; rd.oom = 0;
        p += n;
        if (strcmp(tag, "META") == 0) {
            if (t) res = TK_E_FORMAT; else res = io_read_meta(&rd, &t);
        } else if (strcmp(tag, "END ") == 0) {
            gotEnd = 1;
        } else if (strcmp(tag, "ELEM") == 0) {
            int32_t elemId = 0;
            TkElemDesc d;
            if (!t) { res = TK_E_FORMAT; break; }
            lastReportId = 0;
            res = io_read_elem(t, &rd, &elemId);
            if (res == TK_OK && tk_template_elem_at(t, tk_template_elem_count(t) - 1, &d) == TK_OK &&
                d.type == TK_ELEM_REPORT)
                lastReportId = d.id;
        } else if (strcmp(tag, "RGRP") == 0) {
            if (!t || !lastReportId || !isV3) { res = TK_E_FORMAT; break; }
            res = io_read_report(t, lastReportId, &rd);
            lastReportId = 0;                                   /* 每个报表一个 RGRP */
        } else if (strcmp(tag, "DECL") == 0) {
            if (!t) { res = TK_E_FORMAT; break; }
            {
                TkFieldDecl d;
                char *a = rd_str(&rd), *b = rd_str(&rd), *c = rd_str(&rd), *f = NULL;
                if (!rd.bad && (size_t)(rd.end - rd.p) >= 4) f = rd_str(&rd);   /* v3 追加尾字段；旧文件无 */
                res = TK_E_FORMAT;
                if (!rd.bad) {
                    d.name = a; d.sample = b; d.desc = c; d.fmt = f;
                    res = tk_template_decl_add(t, &d);
                    if (res != TK_OK && res != TK_E_NOMEM) res = TK_E_FORMAT;
                }
                tkI_free(a); tkI_free(b); tkI_free(c); tkI_free(f);
            }
        } else if (strcmp(tag, "COPY") == 0) {
            uint32_t cnt, i;
            TkTemplateMeta m;
            if (!t) { res = TK_E_FORMAT; break; }
            cnt = rd_u32(&rd);
            tk_template_get_meta(t, &m);
            if (rd.bad || cnt > (uint32_t)m.copies) { res = TK_E_FORMAT; break; }
            for (i = 0; i < cnt && res == TK_OK; i++) {
                char *s = rd_str(&rd);
                if (rd.bad) { res = TK_E_FORMAT; break; }
                res = tk_template_set_copy_name(t, (int32_t)i, s);
                tkI_free(s);
            }
        }                                                        /* 未知 tag：已跳过 */
        if (rd.oom) res = TK_E_NOMEM;
    }
    if (res == TK_OK && (!t || !gotEnd)) res = TK_E_FORMAT;
    if (res != TK_OK) { tk_template_free(t); return res; }
    *out = t;
    return TK_OK;
}

/* ============================== 文件 ============================== */
TkResult tk_template_load(const char *path, uint32_t flags, TkTemplate **out) {
    FILE *f;
    long sz;
    uint8_t *buf;
    TkResult r;
    if (out) *out = NULL;
    if (!path || !out) return TK_E_INVALID_ARG;
    f = tkI_fopen(path, "rb");
    if (!f) return TK_E_IO;
    if (fseek(f, 0, SEEK_END) != 0 || (sz = ftell(f)) < 0 || (unsigned long)sz > IO_MAX_FILE || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f); return TK_E_IO;
    }
    buf = (uint8_t *)tkI_malloc((size_t)sz);
    if (!buf) { fclose(f); return TK_E_NOMEM; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) { fclose(f); tkI_free(buf); return TK_E_IO; }
    fclose(f);
    r = tk_template_load_mem(buf, (size_t)sz, flags, out);
    tkI_free(buf);
    return r;
}

TkResult tk_template_save(const TkTemplate *t, const char *path) {
    void *data; size_t len;
    char *tmp;
    FILE *f;
    int ok;
    TkResult r;
    if (!t || !path) return TK_E_INVALID_ARG;
    r = tk_template_save_mem(t, &data, &len);
    if (r != TK_OK) return r;
    tmp = (char *)tkI_malloc(strlen(path) + 5);
    if (!tmp) { tkI_free(data); return TK_E_NOMEM; }
    strcpy(tmp, path); strcat(tmp, ".tmp");
    f = tkI_fopen(tmp, "wb");
    if (!f) { tkI_free(tmp); tkI_free(data); return TK_E_IO; }
    ok = fwrite(data, 1, len, f) == len;
    ok = (fclose(f) == 0) && ok;
    tkI_free(data);
    if (ok) ok = tkI_replace(tmp, path) == 0;
    if (!ok) tkI_remove(tmp);
    tkI_free(tmp);
    return ok ? TK_OK : TK_E_IO;
}
