/*
** FILE   tk_frf.c                                          LAYER L3
** ROLE   FastReport 2.x (.frf) -> 针式网格模板（一次性导入，不是存储格式）。
**        0.6.0 起双路径：无 Band 的单页报表（Memo/Line）同旧行为；带 Band 的报表
**        （ReportTitle/PageHeader/MasterHeader/MasterData/MasterFooter/GroupHeader/
**        GroupFooter）转成 TK_ELEM_REPORT 报表网格（行角色+单元格+聚合翻译）。
** OWNS   tk_import_frf
** DEPENDS tk_template(公开 API)、tk_report(公开 API)、tk_text(格数)、tk_util
** MUST NOT 访问文件系统；信任文件里的任何长度/偏移；使用全局状态
**
** 已知的 .frf 二进制布局（由 出厂磅单.frf 逆向，仅覆盖下列范围）：
**   对象链：每个对象 = [typ:u8][00][next:i32][nameLen:u16][name]，next 是下一个对象 typ 的绝对偏移；
**           链尾的 next 指向一个不是 0/4 的字节（样本里是 0xFE）。typ: 0=Memo 4=Line，其余类型按 next 跳过并报告。
**   对象体(紧跟 name)：[3 字节未识别][x,y,dx,dy:i32 像素]，随后 r = 体 +19：
**     Line： r+0 flags:u16，r+2 边框位:u16，r+10 ==2 表示双线（导入时按单线并报告）
**     Memo： r+0 flags:u16，r+2 水平对齐:u16(0左 1右 2中)，r+14 起 ff ff ff 为固定标记，
**            r+27 文字长度:u16，r+29 文字(GBK)；文字之后 64 字节内是 [len:u16][字体名][00][字号:i32][样式:i32]。
**   推断而未被样本证实的部分：样式字(样本里全为 0，非 0 时只报告不应用)、flags 各位含义(原样忽略)。
** RULES
**  F1 全部读取经 frf_rd_* 检查边界；对象数上限 2000；文字上限 4000 字节；坐标绝对值上限 1,000,000 像素。
**  F2 找不到至少一个合法对象 -> TK_E_FORMAT。某个对象体不合法 -> 跳过该对象并报告，不让整个导入失败。
**  F3 版面吸附：x/y 直接换算成最近的列/行（用 tk_grid_x/tk_grid_y 的逐格取整，不用四舍五入后的格宽，
**     避免整页累计漂移）；线条端点取最近的格线；文字落在其所在横向格带的中间行。
**  F4 不静默丢内容：纸外对象、斜线、未识别类型、空文字、未知变量、倍宽/竖排取舍都进 report。
**  F5 对象链完整性：链尾必须是 FE FE FF 标记；next 指向文件外/成环/指向非对象头时，report->incomplete=1 并告警，
**     已导入的对象仍然返回。
** STATUS 已实现
*/
#include "tk_internal.h"
#include <stdio.h>
#include <stdarg.h>

#define FRF_MAX_OBJ   2000
#define FRF_MAX_TEXT  4000
#define FRF_MAX_COORD 1000000

typedef struct FrfObj {
    int       isLine;
    int32_t   x, y, dx, dy;          /* 像素 */
    uint32_t  flags;
    uint32_t  halign;
    int32_t   sizePt, style;
    char     *text;                  /* UTF-8（Memo） */
    char      name[40];
} FrfObj;

typedef struct FrfCtx {
    const uint8_t *d; size_t n;
    const TkFrfOptions *o;
    TkFrfReport *rep;
    TkFrfReport local;
    size_t warnLen;
} FrfCtx;

/* ---- 报告 ---- */
static void frf_warn(FrfCtx *c, const char *fmt, ...) {
    char line[256];
    va_list ap;
    size_t k, room;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    c->rep->warnCount++;
    k = strlen(line);
    room = sizeof c->rep->warnings - 1 - c->warnLen;
    if (k + 1 > room) {                                    /* 放不下：打上省略号 */
        if (room >= 4 && c->warnLen + 4 <= sizeof c->rep->warnings - 1) {
            memcpy(c->rep->warnings + sizeof c->rep->warnings - 4, "...", 4);
        }
        c->warnLen = sizeof c->rep->warnings - 1;
        return;
    }
    memcpy(c->rep->warnings + c->warnLen, line, k);
    c->warnLen += k;
    c->rep->warnings[c->warnLen++] = '\n';
    c->rep->warnings[c->warnLen] = '\0';
}

/* ---- 边界检查读取 ---- */
static int frf_ok(const FrfCtx *c, size_t off, size_t len) { return off <= c->n && len <= c->n - off; }
static uint32_t frf_u16(const FrfCtx *c, size_t o) { return (uint32_t)c->d[o] | ((uint32_t)c->d[o + 1] << 8); }
static int32_t frf_i32(const FrfCtx *c, size_t o) {
    return (int32_t)((uint32_t)c->d[o] | ((uint32_t)c->d[o + 1] << 8) | ((uint32_t)c->d[o + 2] << 16) | ((uint32_t)c->d[o + 3] << 24));
}

/* 在 p 处是否是一个"对象头"；是则给出 next 与体起点 */
static int frf_head(const FrfCtx *c, size_t p, int32_t *next, size_t *body, uint32_t *nameLen) {
    uint32_t nl, i;
    int32_t nx;
    if (!frf_ok(c, p, 8)) return 0;
    if (c->d[p + 1] != 0) return 0;
    nx = frf_i32(c, p + 2);
    if (nx < 0 || (size_t)nx <= p + 8 || (size_t)nx > c->n) return 0;
    nl = frf_u16(c, p + 6);
    if (nl < 1 || nl > 32 || !frf_ok(c, p + 8, nl)) return 0;
    for (i = 0; i < nl; i++) {
        unsigned char ch = c->d[p + 8 + i];
        if (!((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_')) return 0;
    }
    if ((size_t)nx < p + 8 + nl) return 0;
    *next = nx; *body = p + 8 + nl; *nameLen = nl;
    return 1;
}

/* 从 p 起沿链数合法对象个数。不限制对象类型：未识别类型也要沿 next 走下去，
** 这样带 Band 的报表不会在第一个 Band 处静默丢掉后面的 Memo。 */
static int32_t frf_chain_len(const FrfCtx *c, size_t p) {
    int32_t cnt = 0, nx; size_t body; uint32_t nl;
    while (cnt < FRF_MAX_OBJ && frf_head(c, p, &nx, &body, &nl)) {
        cnt++;
        if ((size_t)nx <= p) break;
        p = (size_t)nx;
    }
    return cnt;
}

static int frf_printable(unsigned char ch) { return ch >= 0x20 && ch != 0x7F; }

/* 文字 + 字体块 */
static int frf_text_utf8(FrfCtx *c, const uint8_t *s, size_t n, char **out) {
    size_t i; int ascii = 1;
    char *buf;
    *out = NULL;
    for (i = 0; i < n; i++) if (s[i] >= 0x80) { ascii = 0; break; }
    if (ascii) { buf = tkI_strndup((const char *)s, n); if (!buf) return TK_E_NOMEM; *out = buf; return TK_OK; }
    if (!c->o->conv) return TK_E_NOTIMPL;
    {
        int32_t need = c->o->conv(c->o->convUser, (const char *)s, n, NULL, 0);
        int32_t got;
        if (need < 0 || need > 16000) return TK_E_FORMAT;
        buf = (char *)tkI_malloc((size_t)need + 1);
        if (!buf) return TK_E_NOMEM;
        got = c->o->conv(c->o->convUser, (const char *)s, n, buf, (size_t)need + 1);
        if (got < 0 || got > need) { tkI_free(buf); return TK_E_FORMAT; }
        buf[got] = '\0';
        *out = buf;
    }
    return TK_OK;
}

/* 解析一个对象；成功返回 TK_OK 并填 o；"不支持/不合法" 返回 TK_E_NOTFOUND（调用方跳过） */
static TkResult frf_parse_obj(FrfCtx *c, size_t p, size_t body, size_t end, uint32_t nl, FrfObj *o) {
    size_t r, te, k;
    uint32_t tl;
    int32_t bestL = 0; size_t bestK = 0;
    memset(o, 0, sizeof *o);
    memcpy(o->name, c->d + p + 8, nl < sizeof o->name - 1 ? nl : sizeof o->name - 1);
    if (!frf_ok(c, body, 19) || body + 19 > end) return TK_E_NOTFOUND;
    o->x = frf_i32(c, body + 3); o->y = frf_i32(c, body + 7); o->dx = frf_i32(c, body + 11); o->dy = frf_i32(c, body + 15);
    if (o->x < -FRF_MAX_COORD || o->x > FRF_MAX_COORD || o->y < -FRF_MAX_COORD || o->y > FRF_MAX_COORD ||
        o->dx < 0 || o->dx > FRF_MAX_COORD || o->dy < 0 || o->dy > FRF_MAX_COORD) return TK_E_NOTFOUND;
    r = body + 19;
    if (c->d[p] == 4) {                                 /* Line */
        o->isLine = 1;
        if (r + 12 <= end) { if (c->d[r + 10] == 2) frf_warn(c, "%s 是双线，已按单线导入", o->name); }
        return TK_OK;
    }
    /* Memo */
    if (r + 29 > end) return TK_E_NOTFOUND;
    if (!(c->d[r + 14] == 0xFF && c->d[r + 15] == 0xFF && c->d[r + 16] == 0xFF)) return TK_E_NOTFOUND;
    o->flags = frf_u16(c, r); o->halign = frf_u16(c, r + 2) & 3u;
    tl = frf_u16(c, r + 27);
    if (tl > FRF_MAX_TEXT || r + 29 + tl > end) return TK_E_NOTFOUND;
    te = r + 29 + tl;
    {
        TkResult res = frf_text_utf8(c, c->d + r + 29, tl, &o->text);
        if (res != TK_OK) return res == TK_E_NOMEM ? res : (res == TK_E_NOTIMPL ? res : TK_E_NOTFOUND);
    }
    /* 字体块：[len:u16][name][00][size:i32][style:i32]；取窗口内最长的合法候选（len>=3，排除偶然的 2 字节巧合） */
    for (k = te; k + 2 < end && k < te + 64; k++) {
        uint32_t L = frf_u16(c, k), i;
        int good = 1;
        if (L < 3 || L > 31 || k + 2 + L + 1 + 8 > end) continue;
        for (i = 0; i < L; i++) if (!frf_printable(c->d[k + 2 + i])) { good = 0; break; }
        if (!good || c->d[k + 2 + L] != 0) continue;
        {
            int32_t sz = frf_i32(c, k + 3 + L);
            if (sz < 1 || sz > 200) continue;
            if ((int32_t)L > bestL) { bestL = (int32_t)L; bestK = k; }
        }
    }
    if (bestL > 0) {
        o->sizePt = frf_i32(c, bestK + 3 + (size_t)bestL);
        o->style = frf_i32(c, bestK + 7 + (size_t)bestL);
    } else {
        o->sizePt = 0;
    }
    return TK_OK;
}

/* ---- 版面换算 ---- */
static int32_t frf_px_to_u(int32_t px, int32_t dpi) { return (int32_t)(((int64_t)px * 2540 + (dpi / 2)) / dpi); }

/* 对称四舍五入除法（a 可正可负，b>0） */
static int32_t frf_round_div(int64_t a, int64_t b) {
    int64_t half = b / 2;
    if (a >= 0) return (int32_t)((a + half) / b);
    return (int32_t)-((-a + half) / b);
}

/* 精确吸附：用 grid 的逐格取整公式求最近的列/行，而不是用四舍五入后的 cellW。
** 17cpi 的 cellW=149 而 2540/17=149.41；用 149 累加到 100 格会差 41 个 0.01mm。 */
static int32_t frf_col_nearest(const TkGridSpec *g, TkUnit x) {
    return frf_round_div((int64_t)(x - g->originX) * (int64_t)g->cpi, 2540);
}
static int32_t frf_row_nearest(const TkGridSpec *g, TkUnit y) {
    return frf_round_div((int64_t)(y - g->originY) * (int64_t)g->lpi, 2540);
}

typedef struct FrfLine { int32_t c0, r0, c1, r1; int32_t oy0, oy1, ox0, ox1; } FrfLine;   /* 网格坐标 + 原始 0.01mm */

static const TkFrfVar *frf_find_var(const TkFrfOptions *o, const char *name, size_t n) {
    int32_t i;
    for (i = 0; i < o->varCount; i++)
        if (o->vars[i].name && strlen(o->vars[i].name) == n && memcmp(o->vars[i].name, name, n) == 0) return &o->vars[i];
    return NULL;
}

/* 文字切段：返回 0=纯静态 1=只含一个 [变量]（整框） 2=混合。*varCount 为变量个数。 */
static int frf_classify(const char *t, int *nvar) {
    const char *p = t, *q;
    int segs = 0, vars = 0, onlyVar = 1;
    while (*p) {
        if (*p == '[' && (q = strchr(p + 1, ']')) != NULL && q > p + 1) {
            vars++; segs++; p = q + 1;
        } else { onlyVar = 0; segs++; p++; }
    }
    *nvar = vars;
    if (vars == 0) return 0;
    return (onlyVar && vars == 1) ? 1 : 2;
}

/* 在水平线里找包住 (cx, ymid) 的上下两条（原始 0.01mm 坐标比较，返回网格行号；找不到为 -1） */
static void frf_band(const FrfLine *hl, int32_t nh, int32_t cx, int32_t ymid, int32_t *top, int32_t *bot) {
    int32_t k, bestT = -1, bestB = 0x7fffffff;
    *top = -1; *bot = -1;
    for (k = 0; k < nh; k++) {
        int32_t lx0 = hl[k].ox0 < hl[k].ox1 ? hl[k].ox0 : hl[k].ox1, lx1 = hl[k].ox0 < hl[k].ox1 ? hl[k].ox1 : hl[k].ox0;
        if (cx < lx0 || cx > lx1) continue;
        if (hl[k].oy0 <= ymid && hl[k].oy0 > bestT) { bestT = hl[k].oy0; *top = hl[k].r0; }
        if (hl[k].oy0 > ymid && hl[k].oy0 < bestB) { bestB = hl[k].oy0; *bot = hl[k].r0; }
    }
}

static int32_t frf_cells(const char *s) { return tkI_text_cells(s, strlen(s)); }

/* ============================== 带 Band 报表 -> TK_ELEM_REPORT（0.6.0） ==============================
** Band 体（r = body+19）：r+0..1=30 00 标记，r+2..3=kind:u16，r+4..13=10 字节，
** r+14..17=FF FF FF 1F，r+18..21=0，r+22..23=strLen:u16，r+24..=串（数据集名/分组条件，GBK）。
** kind：0=ReportTitle 2=PageHeader 3=PageFooter(未见于样本，按页脚处理) 4=MasterHeader
**       5=MasterData(带数据集名) 6=MasterFooter 16=GroupHeader(带条件) 17=GroupFooter。
** 行角色映射：0->TITLE；2/4->PAGE_HEADER（列头行也逐页重复）；3->PAGE_FOOTER；5->DETAIL；
**   6->TOTAL；16->GROUP_HEADER（按 y 升序定层）；17->GROUP_FOOTER（层 = 组头层数-1-按y升序的名次）。
** Memo 按纵向中心归属 Band（dy=0 的 Band 区间取 [y, 下一个 Band 的 y)）。
** 公式翻译：[PAGE#]->{page.no} [TOTALPAGES]->{page.count} [LINE#]->{line} [COUNT()]->{count}
**   [SUM/AVG/MIN/MAX([DS."字段"])]->{sum|avg|min|max:路径}（经 vars 表映射）
**   [FormatFloat('0.00',[ [SUM(a)]/[SUM(b)] ])]->{sum:A}/{sum:B}（其他格式告警后按字段声明处理）
**   分组行内命中分组条件的 [变量]->{groupN}；其余 [变量] 经 vars 表映射，未映射保留字面并告警。
** 分组字段路径不落在模板里（源文件由宿主 OnGetValue 动态决定），写入 warning 提示宿主经
**   TkReportLayoutOptions.groupBy / TkPrintJob.ropt 指定。
*/

typedef struct FrfBandRec {
    char     name[40];
    int      kind;
    int32_t  x, y, dx, dy;      /* 像素 */
    char    *cond;              /* 条件/数据集名（UTF-8），可为 NULL */
} FrfBandRec;

/* 解析 Band 体；失败返回 TK_E_NOTFOUND（调用方跳过并告警） */
static TkResult frf_parse_band(FrfCtx *c, size_t p, size_t body, size_t end, uint32_t nl, FrfBandRec *b) {
    size_t r;
    uint32_t sl;
    memset(b, 0, sizeof *b);
    memcpy(b->name, c->d + p + 8, nl < sizeof b->name - 1 ? nl : sizeof b->name - 1);
    if (!frf_ok(c, body, 24) || body + 24 > end) return TK_E_NOTFOUND;
    if (frf_u16(c, body + 19) != 0x0030u) return TK_E_NOTFOUND;
    b->x = frf_i32(c, body + 3); b->y = frf_i32(c, body + 7);
    b->dx = frf_i32(c, body + 11); b->dy = frf_i32(c, body + 15);
    if (b->x < -FRF_MAX_COORD || b->x > FRF_MAX_COORD || b->y < -FRF_MAX_COORD || b->y > FRF_MAX_COORD ||
        b->dx < 0 || b->dx > FRF_MAX_COORD || b->dy < 0 || b->dy > FRF_MAX_COORD) return TK_E_NOTFOUND;
    r = body + 19;
    b->kind = (int)frf_u16(c, r + 2);
    sl = (r + 24 <= end && frf_ok(c, r + 22, 2)) ? frf_u16(c, r + 22) : 0;   /* 读 sl 本身的 2 字节也要先校验 */
    if (sl >= 1 && sl <= 128 && r + 24 + sl <= end && frf_ok(c, r + 24, sl)) {
        TkResult rr = frf_text_utf8(c, c->d + r + 24, sl, &b->cond);
        if (rr != TK_OK) { b->cond = NULL; return rr == TK_E_NOMEM ? rr : TK_E_NOTFOUND; }
    }
    return TK_OK;
}

/* [DS."字段"] 归一化成 vars 查找名（去掉引号）：写入 out（容量 cap）。返回长度，0=失败。 */
static size_t frf_norm_ds(const char *s, size_t n, char *out, size_t cap) {
    size_t i, o = 0;
    for (i = 0; i < n; i++) {
        if (s[i] == '"') continue;
        if (o + 1 >= cap) return 0;
        out[o++] = s[i];
    }
    out[o] = '\0';
    return o ? o : 0;
}

/* 去空白；若首尾是一对配对的 [] 则去掉这一层 */
static void frf_strip_br(const char *s, size_t *i, size_t *j) {
    while (*i < *j && s[*i] == ' ') (*i)++;
    while (*j > *i && s[*j - 1] == ' ') (*j)--;
    if (*i < *j && s[*i] == '[' && s[*j - 1] == ']') { (*i)++; (*j)--; }
    while (*i < *j && s[*i] == ' ') (*i)++;
    while (*j > *i && s[*j - 1] == ' ') (*j)--;
}

/* 解析 "FN([X])"（FN=SUM/AVG/MIN/MAX）。成功时 fn 得到 0..3，inner 为 X 的区间。 */
static int frf_agg_head(const char *s, size_t n, int *fn, size_t *inner0, size_t *inner1) {
    static const char *const N[4] = { "SUM(", "AVG(", "MIN(", "MAX(" };
    int k;
    if (n < 5) return 0;
    for (k = 0; k < 4; k++)
        if (memcmp(s, N[k], 4) == 0) {
            size_t a = 4, b = n;
            if (s[b - 1] != ')') return 0;
            b--;
            while (a < b && s[a] == ' ') a++;
            frf_strip_br(s, &a, &b);
            if (a >= b) return 0;
            *fn = k; *inner0 = a; *inner1 = b;
            return 1;
        }
    return 0;
}

typedef struct FrfCellTx {
    FrfCtx   *c;
    const TkFrfOptions *opt;
    int       role;         /* TkRowRole；-1=未知 */
    int       level;        /* 分组行层；-1 */
    const char *cond[TK_RGROUP_MAX]; /* 各层分组条件名（已去括号，UTF-8 常量） */
    int       condN;
    char      buf[8192];
    size_t    len;
    int       shrink, unknown;
    int       truncated;    /* 文字超过 buf 容量被截断 */
} FrfCellTx;

static void frf_tx_put(FrfCellTx *t, const char *s, size_t n) {
    if (t->len + n + 1 > sizeof t->buf) {
        size_t room = sizeof t->buf - 1 - t->len;
        t->truncated = 1;
        if (room > 3) { memcpy(t->buf + t->len, "...", 3); t->len += 3; }
        t->buf[t->len] = '\0';
        return;
    }
    memcpy(t->buf + t->len, s, n); t->len += n; t->buf[t->len] = '\0';
}
static void frf_tx_tok(FrfCellTx *t, const char *s, size_t n) {   /* 输出 {..} */
    frf_tx_put(t, "{", 1);
    frf_tx_put(t, s, n);
    frf_tx_put(t, "}", 1);
}

/* 聚合名 -> cticket 前缀 */
static const char *const FRF_AGG[4] = { "sum", "avg", "min", "max" };

/* 把 inner（聚合参数区间）映射为路径并输出 {fn:path}。
** 变量表无条目时默认取最后一个点后的字段名，映射为明细组 items[].<字段>，
** 让免 --vars 导入的报表也能直接布局（0.6.0）。返回 0=无法映射。 */
static int frf_tx_agg_path(FrfCellTx *t, int fn, const char *s, size_t i, size_t j) {
    char nm[512];
    char path[512];
    size_t n, fl;
    const char *field;
    const TkFrfVar *v;
    int dflt = 0;
    if (j - i >= sizeof nm) return 0;
    n = frf_norm_ds(s + i, j - i, nm, sizeof nm);
    if (!n) return 0;
    v = frf_find_var(t->opt, nm, n);
    if (v && v->path) {
        if (snprintf(path, sizeof path, "%s", v->path) >= (int)sizeof path) return 0;
    } else {
        const char *dot = strrchr(nm, '.');
        field = dot ? dot + 1 : nm;
        fl = strlen(field);
        if (!fl || fl >= sizeof path - sizeof "items[].") return 0;
        memcpy(path, "items[].", 8); memcpy(path + 8, field, fl + 1);
        dflt = 1;
    }
    if (dflt)
        frf_warn(t->c, "聚合参数 [%.*s] 未在变量表映射，默认按明细字段 %s 处理（可用变量表覆盖）",
                 (int)(j - i), s + i, path);
    frf_tx_put(t, "{", 1);
    frf_tx_put(t, FRF_AGG[fn], strlen(FRF_AGG[fn]));
    frf_tx_put(t, ":", 1);
    frf_tx_put(t, path, strlen(path));
    frf_tx_put(t, "}", 1);
    if (v && v->shrink) t->shrink = 1;
    return 1;
}

/* 翻译一个 [段]（seg 指向括号内，长度 n）。返回 1=已处理（无论字面与否）。 */
static int frf_tx_segment(FrfCellTx *t, const char *seg, size_t n, const char *objName) {
    FrfCtx *c = t->c;
    char nm[512];
    size_t i = 0, j = n;
    size_t nn;
    const TkFrfVar *v;
    int fn;
    /* 顶层跳过首尾空白 */
    while (i < j && seg[i] == ' ') i++;
    while (j > i && seg[j - 1] == ' ') j--;
    if (i >= j) return 0;
    if (j - i == 5 && memcmp(seg + i, "PAGE#", 5) == 0) { frf_tx_tok(t, "page.no", 7); return 1; }
    if (j - i == 10 && memcmp(seg + i, "TOTALPAGES", 10) == 0) { frf_tx_tok(t, "page.count", 10); return 1; }
    if (j - i == 5 && memcmp(seg + i, "LINE#", 5) == 0) { frf_tx_tok(t, "line", 4); return 1; }
    if ((j - i == 7 && memcmp(seg + i, "COUNT()", 7) == 0) || (j - i == 5 && memcmp(seg + i, "COUNT", 5) == 0)) {
        frf_tx_tok(t, "count", 5);
        return 1;
    }
    /* 聚合 */
    {
        size_t a0, a1;
        if (frf_agg_head(seg + i, j - i, &fn, &a0, &a1)) {
            if (frf_tx_agg_path(t, fn, seg + i, a0, a1)) return 1;
            frf_warn(c, "%s 引用了无法映射的聚合参数 [%.*s]，保留为原文字面", objName, (int)(j - i), seg + i);
            frf_tx_put(t, seg - 1, n + 2);            /* 连同外层方括号原样保留 */
            t->unknown = 1;
            return 1;
        }
    }
    /* FormatFloat('fmt', expr)（大小写不敏感） */
    if (j - i >= 12 && (memcmp(seg + i, "FormatFloat(", 12) == 0 || memcmp(seg + i, "formatfloat(", 12) == 0) &&
        seg[j - 1] == ')') {
        size_t a = i + 12, b = j - 1, k0, k1;
        /* 参数1：'格式' */
        if (seg[a] != '\'') goto ffBad;
        k0 = a + 1;
        k1 = k0;
        while (k1 < b && seg[k1] != '\'') k1++;
        if (k1 >= b) goto ffBad;
        /* 参数2：表达式（[A]/[B] 形式的两个聚合相除） */
        {
            size_t e0 = k1 + 2, e1 = b, mid = 0;
            int depth, f1, f2;
            size_t l0, l1, r0, r1;
            while (e0 < e1 && seg[e0] == ' ') e0++;
            frf_strip_br(seg, &e0, &e1);                 /* 去掉最外层 [] */
            depth = 0; mid = 0;
            {
                size_t k;
                for (k = e0; k < e1; k++) {
                    if (seg[k] == '[') depth++;
                    else if (seg[k] == ']') { if (depth) depth--; }
                    else if (seg[k] == '/' && depth == 0) { mid = k; break; }
                }
            }
            if (!mid) goto ffBad;
            {
                size_t a0, a1, b0, b1;
                l0 = e0; l1 = mid; r0 = mid + 1; r1 = e1;
                frf_strip_br(seg, &l0, &l1);
                frf_strip_br(seg, &r0, &r1);
                a0 = l0; a1 = l1;
                if (!frf_agg_head(seg + l0, l1 - l0, &f1, &a0, &a1) || !frf_tx_agg_path(t, f1, seg + l0, a0, a1)) goto ffBad;
                frf_tx_put(t, "/", 1);
                b0 = r0; b1 = r1;
                if (!frf_agg_head(seg + r0, r1 - r0, &f2, &b0, &b1) || !frf_tx_agg_path(t, f2, seg + r0, b0, b1)) {
                    /* 左侧已写入：不完美，但作为“可用起点”接受并告警 */
                    frf_warn(c, "%s 的 FormatFloat 除式右侧 [%.*s] 未映射，输出不完整", objName, (int)(r1 - r0), seg + r0);
                    t->unknown = 1;
                    return 1;
                }
            }
            if (k1 - k0 != 4 || memcmp(seg + k0, "0.00", 4) != 0)
                frf_warn(c, "%s 的 FormatFloat 格式 '%.*s' 非 0.00：按左侧字段声明的格式（默认 %.2f）处理",
                         objName, (int)(k1 - k0), seg + k0);
            return 1;
        }
    ffBad:
        frf_warn(c, "%s 含不支持的 FormatFloat 表达式 [%.*s]，保留为原文字面", objName, (int)(j - i), seg + i);
        frf_tx_put(t, seg - 1, n + 2);            /* 连同外层方括号原样保留 */
        t->unknown = 1;
        return 1;
    }
    /* 分组行内命中分组条件的 [变量] -> {groupN}；可引用本层及外层的条件 */
    if (t->role == TK_ROLE_GROUP_HEADER || t->role == TK_ROLE_GROUP_FOOTER) {
        int k, kmax = t->level < 0 ? TK_RGROUP_MAX - 1 : t->level;
        for (k = 0; k <= kmax && k < t->condN && k < TK_RGROUP_MAX; k++) {
            char gname[24];
            if (t->cond[k] && t->cond[k][0] &&
                strlen(t->cond[k]) == j - i && memcmp(t->cond[k], seg + i, j - i) == 0) {
                sprintf(gname, "group%d", k + 1);
                frf_tx_tok(t, gname, strlen(gname));
                return 1;
            }
        }
    }
    /* 数据集字段 / 普通变量：vars 表映射 */
    nn = frf_norm_ds(seg + i, j - i, nm, sizeof nm);
    v = nn ? frf_find_var(t->opt, nm, nn) : NULL;
    if (v && v->path) {
        frf_tx_tok(t, v->path, strlen(v->path));
        if (v->shrink) t->shrink = 1;
        if ((t->role == TK_ROLE_GROUP_FOOTER || t->role == TK_ROLE_TOTAL) && strstr(v->path, "[]"))
            frf_warn(c, "%s 的明细字段 [%.*s] 位于汇总行：将按当前明细上下文解析（通常应使用聚合）",
                     objName, (int)(j - i), seg + i);
        return 1;
    }
    frf_warn(c, "%s 引用了未映射的变量 [%.*s]，保留为原文字面", objName, (int)(j - i), seg + i);
    frf_tx_put(t, seg - 1, n + 2);                /* 连同外层方括号原样保留（与单页路径一致） */
    t->unknown = 1;
    return 1;
}

/* 翻译 Memo 文字 -> 单元格内容。返回 malloc 字符串（NULL=内存不足）。 */
static char *frf_translate_cell(FrfCtx *c, const FrfObj *o, const TkFrfOptions *opt,
                                int role, int level, const char *const *cond, int condN,
                                int *shrinkOut, int *unknownOut) {
    FrfCellTx t;
    const char *s = o->text ? o->text : "";
    size_t i = 0, n = strlen(s);
    memset(&t, 0, sizeof t);
    t.c = c; t.opt = opt; t.role = role; t.level = level; t.condN = condN;
    {
        int k;
        for (k = 0; k < condN && k < TK_RGROUP_MAX; k++) t.cond[k] = cond[k];
    }
    while (i < n) {
        if (s[i] == '[') {
            size_t j = i + 1;
            int depth = 1;
            while (j < n && depth > 0) {
                if (s[j] == '[') depth++;
                else if (s[j] == ']') { depth--; if (depth == 0) break; }
                j++;
            }
            if (depth == 0) {
                frf_tx_segment(&t, s + i + 1, j - i - 1, o->name);
                i = j + 1;
                continue;
            }
        }
        {   /* 静态文字：转义 cticket 占位花括号 */
            char one = s[i];
            if (one == '{') frf_tx_put(&t, "{{", 2);
            else if (one == '}') frf_tx_put(&t, "}}", 2);
            else frf_tx_put(&t, &one, 1);
            i++;
        }
    }
    if (t.truncated)
        frf_warn(c, "%s 的文字超过 %d 字节，已截断（导入结果不完整）", o->name, (int)(sizeof t.buf - 1));
    if (shrinkOut) *shrinkOut = t.shrink;
    if (unknownOut) *unknownOut = t.unknown;
    return tkI_strdup(t.buf);
}

/* ------------------------------ 行/轨道几何 ------------------------------ */

typedef struct FrfRowMap {       /* 一个 Band 展开后的行 */
    int role;
    int level;
    int32_t line;                /* 起始网格行号 */
    int32_t heightLines;         /* 高度（行数） */
    int32_t firstMemo, memoCount; /* memoList 里的区间 */
} FrfRowMap;

/* 带 Band 导入主函数 */
static TkResult frf_import_report(FrfCtx *c, FrfObj *objs, int32_t nobj,
                                  FrfBandRec *bands, int32_t nband, TkTemplate **outTpl) {
    const TkFrfOptions *opt = c->o;
    TkTemplate *tpl = NULL;
    TkTemplateMeta meta;
    TkGridSpec g;
    TkElemDesc d;
    TkResult res = TK_OK;
    int32_t paperW = opt->paperW, paperH = opt->paperH;
    int32_t dpi, basePt, i, k, m;
    int32_t *bandOrder = NULL;      /* 按 y 排序的 band 下标 */
    int32_t *memoBand = NULL;       /* 每个 memo 的 band 下标；-1=无 */
    int32_t *bandRole = NULL;       /* 每 band 的行角色；-1=未知类型（内容跳过） */
    int32_t *memoList = NULL;       /* 行聚类后的 memo 全局顺序（objs 下标） */
    int32_t memoListN = 0;
    int32_t nbUsed = 0, ghCount = 0;
    int32_t *rowsOf = NULL;         /* 每 band 首行（行数组下标） */
    int32_t nRows = 0, rowCap = 0;
    FrfRowMap *rows = NULL;
    int32_t *bounds = NULL, nBounds = 0, boundCap = 0;
    int32_t reportId = 0;
    int32_t firstTopLine = 0x7fffffff;
    const char *condName[TK_RGROUP_MAX];
    char *condOwned[TK_RGROUP_MAX];
    TkUnit rh;
    int anyCell = 0;

    memset(condOwned, 0, sizeof condOwned);
    (void)nbUsed;
    *outTpl = NULL;

    /* 1. 纸张：未提供则读文件头（0.1mm @ offset 18；链起点前的头部） */
    if (paperW <= 0 || paperH <= 0) {
        int32_t w = 0, h = 0;
        if (c->n >= 26) { w = frf_i32(c, 18); h = frf_i32(c, 22); }
        if (w < 100 || w > 30000 || h < 100 || h > 30000) {
            res = TK_E_PAPER;
            frf_warn(c, "未提供纸张且 .frf 文件头读不出有效纸号（%d x %d 0.1mm），无法导入", (int)w, (int)h);
            goto done;
        }
        paperW = w * 10; paperH = h * 10;
        frf_warn(c, "纸张取自 .frf 文件头：%d.%02d x %d.%02d mm", (int)(paperW / 100), (int)(paperW % 100),
                 (int)(paperH / 100), (int)(paperH % 100));
    }

    dpi = opt->srcDpi ? opt->srcDpi : 96;
    basePt = opt->baseFontPt ? opt->baseFontPt : 10;
    memset(&meta, 0, sizeof meta);
    meta.name = opt->name ? opt->name : "imported";
    meta.paperW = paperW; meta.paperH = paperH; meta.copies = 1;
    meta.grid.cpi = opt->cpi ? opt->cpi : TK_CPI_17;
    meta.grid.lpi = opt->lpi ? opt->lpi : TK_LPI_6;
    res = tk_template_new(&meta, &tpl);
    if (res != TK_OK) goto done;
    g = meta.grid;
    rh = tk_grid_cell_h(&g);

    /* 2. 字段声明（含 fmt） */
    for (i = 0; i < opt->varCount; i++) {
        TkFieldDecl fd;
        if (!opt->vars[i].path || !opt->vars[i].name) continue;
        fd.name = opt->vars[i].path; fd.sample = opt->vars[i].sample ? opt->vars[i].sample : "";
        fd.desc = opt->vars[i].name; fd.fmt = opt->vars[i].fmt;
        res = tk_template_decl_add(tpl, &fd);
        if (res != TK_OK && res != TK_E_INVALID_ARG) goto done;
        res = TK_OK;
    }

    /* 2. Band 按 y 排序；确定分组层与条件名 */
    bandOrder = (int32_t *)tkI_malloc((size_t)(nband > 0 ? nband : 1) * sizeof(int32_t));
    memoBand = (int32_t *)tkI_malloc((size_t)(nobj > 0 ? nobj : 1) * sizeof(int32_t));
    bandRole = (int32_t *)tkI_malloc((size_t)(nband > 0 ? nband : 1) * sizeof(int32_t));
    memoList = (int32_t *)tkI_malloc((size_t)(nobj > 0 ? nobj : 1) * sizeof(int32_t));
    rowsOf = (int32_t *)tkI_malloc((size_t)(nband > 0 ? nband : 1) * sizeof(int32_t));
    if (!bandOrder || !memoBand || !bandRole || !memoList || !rowsOf) { res = TK_E_NOMEM; goto done; }
    for (i = 0; i < nband; i++) { bandRole[i] = -1; bandOrder[i] = i; }
    {
        /* 简单插入排序（nband 小） */
        for (i = 1; i < nband; i++) {
            int32_t v = bandOrder[i];
            for (k = i - 1; k >= 0 && bands[bandOrder[k]].y > bands[v].y; k--) bandOrder[k + 1] = bandOrder[k];
            bandOrder[k + 1] = v;
        }
    }
    ghCount = 0;
    for (i = 0; i < nband; i++) if (bands[i].kind == 16) ghCount++;
    /* 分组条件名（按层）：取各层 GroupHeader 的条件（去括号） */
    {
        int level = -1;
        for (i = 0; i < TK_RGROUP_MAX; i++) condName[i] = NULL;
        for (k = 0; k < nband; k++) {
            const FrfBandRec *b = &bands[bandOrder[k]];
            if (b->kind != 16) continue;
            level++;
            if (level < TK_RGROUP_MAX && b->cond && *b->cond) {
                const char *p = b->cond;
                size_t n = strlen(p), a = 0, e = n;
                if (p[0] == '[' && p[n - 1] == ']') { a = 1; e = n - 1; }
                if (e > a && e - a < 200) {
                    condOwned[level] = tkI_strndup(p + a, e - a);
                    if (!condOwned[level]) { res = TK_E_NOMEM; goto done; }
                    condName[level] = condOwned[level];
                }
            }
        }
    }

    /* 4. memo 归属 band */
    for (i = 0; i < nobj; i++) memoBand[i] = -1;
    for (k = 0; k < nband; k++) {
        const FrfBandRec *b = &bands[bandOrder[k]];
        int32_t topY = b->y, botY = b->dy > 0 ? b->y + b->dy : 0x7fffffff;
        if (k + 1 < nband && b->dy <= 0) botY = bands[bandOrder[k + 1]].y;
        if (botY < topY) botY = topY;
        for (i = 0; i < nobj; i++) {
            int32_t yc;
            if (objs[i].isLine || memoBand[i] >= 0) continue;
            yc = objs[i].y + objs[i].dy / 2;
            if (yc >= topY && yc < botY) memoBand[i] = bandOrder[k];
        }
    }

    /* 5. 行展开：每个 band 内按吸附行聚类 */
    for (k = 0; k < nband; k++) rowsOf[bandOrder[k]] = -1;
    for (k = 0; k < nband; k++) {
        const FrfBandRec *b = &bands[bandOrder[k]];
        int role = -1, level = -1;
        switch (b->kind) {
        case 0:  role = TK_ROLE_TITLE; break;
        case 2: case 4: role = TK_ROLE_PAGE_HEADER; break;
        case 3:  role = TK_ROLE_PAGE_FOOTER; break;
        case 5:  role = TK_ROLE_DETAIL; break;
        case 6:  role = TK_ROLE_TOTAL; break;
        case 16:
            role = TK_ROLE_GROUP_HEADER;
            level = -2;                       /* 下面按 y 名次计算 */
            break;
        case 17:
            role = TK_ROLE_GROUP_FOOTER;
            level = -2;
            break;
        default:
            frf_warn(c, "Band %s 的类型码 %d 不认识，其内容未导入", b->name, b->kind);
            c->rep->skipped++;
            continue;
        }
        bandRole[bandOrder[k]] = role;
        if (level == -2) {
            int rank = 0, l2;
            for (l2 = 0; l2 < k; l2++)
                if (bands[bandOrder[l2]].kind == b->kind) rank++;
            level = b->kind == 16 ? rank : (ghCount - 1 - rank);
            if (level < 0) level = 0;
            if (level >= TK_RGROUP_MAX) level = TK_RGROUP_MAX - 1;
        }
        /* 收集该 band 的 memo，按行聚类 */
        {
            int32_t *idx = NULL;
            int cnt = 0;
            idx = (int32_t *)tkI_malloc((size_t)(nobj > 0 ? nobj : 1) * sizeof(int32_t));
            if (!idx) { res = TK_E_NOMEM; goto done; }
            for (i = 0; i < nobj; i++)
                if (!objs[i].isLine && memoBand[i] == bandOrder[k]) idx[cnt++] = i;
            if (cnt == 0) { tkI_free(idx); continue; }   /* 空 band：不产生行 */
            /* 按 y 中心吸附行号聚类 */
            {
                int32_t lastLine = -1;
                int haveLast = 0;
                int r;
                for (m = 0; m < cnt; m++) {             /* 插入排序 by 行号 */
                    int v = idx[m];
                    int32_t line = frf_row_nearest(&g, frf_px_to_u(objs[v].y + objs[v].dy / 2, dpi) - rh / 2);
                    for (r = m - 1; r >= 0; r--) {
                        int32_t pl = frf_row_nearest(&g, frf_px_to_u(objs[idx[r]].y + objs[idx[r]].dy / 2, dpi) - rh / 2);
                        if (pl <= line) break;
                        idx[r + 1] = idx[r];
                    }
                    idx[r + 1] = v;
                }
                /* band 上下行号 */
                {
                    int32_t topLine = frf_row_nearest(&g, frf_px_to_u(b->y, dpi));
                    int32_t botLine = frf_row_nearest(&g, frf_px_to_u(b->dy > 0 ? b->y + b->dy : (k + 1 < nband ? bands[bandOrder[k + 1]].y : b->y + 16), dpi));
                    int consumed = 0;
                    if (firstTopLine > topLine) firstTopLine = topLine;
                    rowsOf[bandOrder[k]] = nRows;
                    lastLine = -1; haveLast = 0;
                    for (m = 0; m < cnt; m++) {
                        int32_t line = frf_row_nearest(&g, frf_px_to_u(objs[idx[m]].y + objs[idx[m]].dy / 2, dpi) - rh / 2);
                        int32_t nextLine;
                        if (haveLast && line == lastLine && nRows > 0) {
                            rows[nRows - 1].memoCount++;
                            consumed++;
                            continue;                    /* 同一行：并入 */
                        }
                        lastLine = line; haveLast = 1;
                        if (nRows >= rowCap) {
                            void *arr = rows;
                            res = tkI_grow(&arr, &rowCap, nRows + 1, sizeof(FrfRowMap));
                            if (res != TK_OK) { tkI_free(idx); goto done; }
                            rows = (FrfRowMap *)arr;
                        }
                        nextLine = (m + 1 < cnt)
                            ? frf_row_nearest(&g, frf_px_to_u(objs[idx[m + 1]].y + objs[idx[m + 1]].dy / 2, dpi) - rh / 2)
                            : botLine;
                        if (nextLine <= line) nextLine = line + 1;
                        if (botLine <= line) botLine = line + 1;
                        rows[nRows].role = role;
                        rows[nRows].level = level;
                        rows[nRows].line = line;
                        rows[nRows].heightLines = nextLine - line;
                        rows[nRows].firstMemo = memoListN + consumed;
                        rows[nRows].memoCount = 1;
                        nRows++;
                        consumed++;
                    }
                    /* 聚类成员写入扁平列表（与上面同序） */
                    for (m = 0; m < cnt; m++) memoList[memoListN++] = idx[m];
                }
            }
            tkI_free(idx);
        }
    }

    /* 6. 轨道边界：有主且角色已知的 memo 的左右吸附列 */
    for (i = 0; i < nobj; i++) {
        int32_t c0, c1;
        if (objs[i].isLine || memoBand[i] < 0 || bandRole[memoBand[i]] < 0) continue;
        c0 = frf_col_nearest(&g, frf_px_to_u(objs[i].x, dpi));
        c1 = frf_col_nearest(&g, frf_px_to_u(objs[i].x + objs[i].dx, dpi));
        if (c1 <= c0) c1 = c0 + 1;
        for (m = 0; m < 2; m++) {
            int32_t v = m ? c1 : c0, at;
            for (at = 0; at < nBounds && bounds[at] < v; at++) {}
            if (at < nBounds && bounds[at] == v) continue;
            if (nBounds >= boundCap) {
                void *arr = bounds;
                res = tkI_grow(&arr, &boundCap, nBounds + 1, sizeof(int32_t));
                if (res != TK_OK) goto done;
                bounds = (int32_t *)arr;
            }
            memmove(&bounds[at + 1], &bounds[at], (size_t)(nBounds - at) * sizeof(int32_t));
            bounds[at] = v;
            nBounds++;
        }
    }
    if (nBounds < 2 || nRows == 0) {
        frf_warn(c, "未找到可导入的 Band 内容（行 %d / 轨道边界 %d），导入终止", (int)nRows, (int)nBounds);
        res = TK_E_FORMAT;
        goto done;
    }

    /* 7. 建报表元素 */
    memset(&d, 0, sizeof d);
    d.type = TK_ELEM_REPORT;
    d.rect.left = tk_grid_x(&g, bounds[0]);
    d.rect.top = tk_grid_y(&g, firstTopLine == 0x7fffffff ? 0 : firstTopLine);
    d.rect.right = paperW;
    d.rect.bottom = paperH - TK_MM(10);                 /* 底部留 10mm 页边距 */
    res = tk_template_elem_add(tpl, &d, &reportId);
    if (res != TK_OK) goto done;
    c->rep->imported++;
    if (opt->linePen && opt->linePen != 20)
        if (tk_report_set_pen(tpl, reportId, opt->linePen) != TK_OK) { res = TK_E_NOMEM; goto done; }
    for (i = 0; i + 1 < nBounds; i++) {
        TkResult rr = tk_report_track_add(tpl, reportId, tk_grid_x(&g, bounds[i + 1]) - tk_grid_x(&g, bounds[i]), NULL);
        if (rr != TK_OK) {
            frf_warn(c, "第 %d 条列轨道无法加入报表（宽度 %d 0.01mm）：%s",
                     (int)i, (int)(tk_grid_x(&g, bounds[i + 1]) - tk_grid_x(&g, bounds[i])), tk_strerror(rr));
            res = rr;
            goto done;
        }
    }
    for (i = 0; i < nRows; i++) {
        TkRRow r;
        TkResult rr;
        memset(&r, 0, sizeof r);
        r.role = (TkRowRole)rows[i].role;
        r.height = (TkUnit)rows[i].heightLines * rh;
        r.groupLevel = rows[i].level >= 0 ? rows[i].level : 0;   /* 非分组行忽略层号 */
        rr = tk_report_row_add(tpl, reportId, &r, NULL);
        if (rr != TK_OK) {
            frf_warn(c, "第 %d 行（角色 %d）无法加入报表：%s", (int)i, (int)rows[i].role, tk_strerror(rr));
            res = rr;
            goto done;
        }
    }

    /* 8. 单元格（memoList 里的成员按行序） */
    for (i = 0; i < nRows; i++) {
        int m0 = rows[i].firstMemo, m1 = rows[i].firstMemo + rows[i].memoCount;
        int shrink = 0, unknown = 0;
        for (m = m0; m < m1; m++) {
            const FrfObj *o = &objs[memoList[m]];
            int32_t c0, c1, t0, t1;
            TkRCell cell;
            char *text;
            if (o->isLine) continue;
            c0 = frf_col_nearest(&g, frf_px_to_u(o->x, dpi));
            c1 = frf_col_nearest(&g, frf_px_to_u(o->x + o->dx, dpi));
            if (c1 <= c0) c1 = c0 + 1;
            for (t0 = 0; t0 < nBounds && bounds[t0] != c0; t0++) {}
            for (t1 = 0; t1 < nBounds && bounds[t1] != c1; t1++) {}
            if (t0 >= nBounds || t1 >= nBounds) {
                frf_warn(c, "%s 的列边界超出轨道表，未生成单元格", o->name);
                c->rep->skipped++;
                continue;
            }
            if (t1 <= t0) t1 = t0 + 1;
            if (t1 > nBounds) t1 = nBounds;
            text = frf_translate_cell(c, o, opt, rows[i].role, rows[i].level, condName, TK_RGROUP_MAX,
                                      &shrink, &unknown);
            if (!text) { res = TK_E_NOMEM; goto done; }
            if (!*text) { tkI_free(text); continue; }    /* 空文字框：排版占位，不生成（已计入轨道） */
            memset(&cell, 0, sizeof cell);
            cell.row = i;
            cell.track = t0;
            cell.rowSpan = 1;
            cell.colSpan = t1 - t0;
            cell.text = text;
            cell.align = (o->halign == 2 || o->halign == 3) ? TK_ALIGN_CENTER
                        : (o->halign == 1 ? TK_ALIGN_RIGHT : TK_ALIGN_LEFT);
            cell.overflow = shrink ? TK_OVERFLOW_SHRINK : TK_OVERFLOW_CLIP;
            {
                int32_t sizePt = o->sizePt > 0 ? o->sizePt : basePt;
                int32_t scale = (int32_t)(((int64_t)sizePt * 2 + basePt) / (2 * basePt));
                if (scale < 1) scale = 1;
                if (scale > 4) scale = 4;
                if (o->sizePt <= 0) frf_warn(c, "%s 未识别到字号，按 %dpt 处理", o->name, (int)basePt);
                if (o->style != 0) frf_warn(c, "%s 的字体样式字 0x%x 未应用（粗体/斜体等需在设计器里手工设置）",
                                             o->name, (unsigned)o->style);
                if (scale > 1) {
                    cell.scale = scale;
                    cell.fontHeight = (TkUnit)((int64_t)sizePt * 2540 / 72);
                }
            }
            if (tk_report_cell_add(tpl, reportId, &cell) != TK_OK) {
                tkI_free(text);
                frf_warn(c, "%s 单元格无法放置（重叠或超限），已跳过", o->name);
                c->rep->skipped++;
                continue;
            }
            tkI_free(text);
            anyCell = 1;
            c->rep->imported++;
        }
        (void)unknown;
    }
    if (!anyCell) {
        frf_warn(c, "没有任何可用的单元格内容，导入终止");
        res = TK_E_FORMAT;
        goto done;
    }

    /* 9. 分组字段路径：由宿主指定 */
    {
        int condAny = 0;
        for (i = 0; i < TK_RGROUP_MAX; i++) if (condName[i]) condAny = 1;
        if (condAny) {
            char condList[256];
            size_t w = 0;
            condList[0] = '\0';
            for (i = 0; i < TK_RGROUP_MAX && condName[i]; i++) {
                int nw = snprintf(condList + w, sizeof condList - w, "%s[%s]", i ? "、" : "", condName[i]);
                if (nw < 0) break;
                if ((size_t)nw >= sizeof condList - w) { w = sizeof condList - 1; break; }   /* 已截断：停在缓冲区末尾 */
                w += (size_t)nw;
            }
            frf_warn(c, "分组条件 %s 不落在模板里：请宿主在布局/打印时经 TkReportLayoutOptions.groupBy"
                        "/TkPrintJob.ropt 指定分组字段路径（层 %d）", condList, (int)(ghCount > 0 ? ghCount : 1));
        }
    }

    /* 10. 格外的线条 -> 每页重复的 LINE 元素 */
    for (i = 0; i < nobj; i++) {
        const FrfObj *o = &objs[i];
        int32_t x0, y0, x1, y1, cc0, rr0, cc1, rr1;
        int horiz;
        if (!o->isLine) continue;
        x0 = frf_px_to_u(o->x, dpi); y0 = frf_px_to_u(o->y, dpi);
        x1 = frf_px_to_u(o->x + o->dx, dpi); y1 = frf_px_to_u(o->y + o->dy, dpi);
        if (x0 < 0 || y0 < 0 || x1 > paperW || y1 > paperH) {
            c->rep->skipped++;
            frf_warn(c, "%s 在纸张之外，已跳过", o->name);
            continue;
        }
        if (o->dx != 0 && o->dy != 0) { c->rep->skipped++; frf_warn(c, "%s 是斜线，不支持，已跳过", o->name); continue; }
        horiz = (o->dy == 0);
        cc0 = frf_col_nearest(&g, x0); cc1 = frf_col_nearest(&g, x1);
        rr0 = frf_row_nearest(&g, y0); rr1 = frf_row_nearest(&g, y1);
        if (horiz ? cc0 == cc1 : rr0 == rr1) { c->rep->skipped++; frf_warn(c, "%s 吸附后长度为 0，已跳过", o->name); continue; }
        memset(&d, 0, sizeof d);
        d.type = TK_ELEM_LINE;
        d.penWidth = opt->linePen ? opt->linePen : 28;
        d.vertical = horiz ? 0 : 1;
        if (opt->flags & TK_FRF_NO_SNAP_LINES) { d.rect.left = x0; d.rect.top = y0; d.rect.right = x1; d.rect.bottom = y1; }
        else {
            d.rect.left = tk_grid_x(&g, cc0); d.rect.right = tk_grid_x(&g, cc1);
            d.rect.top = tk_grid_y(&g, rr0); d.rect.bottom = tk_grid_y(&g, rr1);
            if (horiz) d.rect.bottom = d.rect.top; else d.rect.right = d.rect.left;
        }
        if (tk_template_elem_add(tpl, &d, NULL) != TK_OK) { res = TK_E_LIMIT; goto done; }
        c->rep->imported++;
    }
    /* 11. 无主 memo：告警并跳过（不静默） */
    for (i = 0; i < nobj; i++) {
        if (objs[i].isLine || memoBand[i] >= 0) continue;
        if (objs[i].text && *objs[i].text) {
            frf_warn(c, "%s 在所有 Band 之外，未导入（报表网格之外的元素会每页重复，请自行取舍）", objs[i].name);
            c->rep->skipped++;
        }
    }

    res = TK_OK;
done:
    for (i = 0; i < TK_RGROUP_MAX; i++) tkI_free(condOwned[i]);
    tkI_free(bandOrder); tkI_free(memoBand); tkI_free(bandRole);
    tkI_free(memoList); tkI_free(rowsOf);
    tkI_free(rows); tkI_free(bounds);
    if (res == TK_OK) *outTpl = tpl;
    else tk_template_free(tpl);
    return res;
}

TkResult tk_import_frf(const void *data, size_t len, const TkFrfOptions *opt, TkTemplate **out, TkFrfReport *report) {
    FrfCtx c;
    FrfObj *objs = NULL;
    FrfBandRec *bands = NULL;
    FrfLine *hl = NULL, *vl = NULL;
    int32_t nobj = 0, nband = 0, nh = 0, nv = 0, i, k;
    int32_t sawEnd = 0;
    size_t start = (size_t)-1, p;
    TkTemplate *tpl = NULL;
    TkTemplateMeta meta;
    TkGridSpec g;
    TkUnit rh;
    int32_t dpi, basePt, paperCols, paperRows;
    TkResult res = TK_OK;
    int32_t bestLen = 0;
    char *pathBuf = NULL;
    int32_t *clusterRow = NULL, *ymAll = NULL;

    if (out) *out = NULL;
    if (report) memset(report, 0, sizeof *report);
    if (!data || !opt || !out) return TK_E_INVALID_ARG;
    if (opt->paperW < 0 || opt->paperH < 0 || opt->varCount < 0 || (opt->varCount > 0 && !opt->vars)) return TK_E_INVALID_ARG;
    if ((opt->cpi && opt->cpi != TK_CPI_10 && opt->cpi != TK_CPI_12 && opt->cpi != TK_CPI_17) ||
        (opt->lpi && opt->lpi != TK_LPI_6 && opt->lpi != TK_LPI_8)) return TK_E_INVALID_ARG;
    if (opt->srcDpi < 0 || opt->baseFontPt < 0 || opt->linePen < 0) return TK_E_INVALID_ARG;
    if (len < 32 || len > (size_t)(16u << 20)) return TK_E_FORMAT;

    memset(&c, 0, sizeof c);
    c.d = (const uint8_t *)data; c.n = len; c.o = opt;
    c.rep = report ? report : &c.local;
    memset(c.rep, 0, sizeof *c.rep);

    /* 1. 定位对象链：取第一个"链长 >= 1 且最长"的起点（只在链起点之前的前 64KB 内找，避免 O(n^2)） */
    for (p = 0; p + 8 < c.n && p < 65536; p++) {
        int32_t cl;
        if (c.d[p] > 10) continue;
        cl = frf_chain_len(&c, p);
        if (cl > bestLen) { bestLen = cl; start = p; }
        if (cl >= 2 && cl == bestLen && start == p) { /* 够长的链就用第一个 */ break; }
    }
    if (bestLen < 1) return TK_E_FORMAT;

    objs = (FrfObj *)tkI_calloc(FRF_MAX_OBJ, sizeof(FrfObj));
    bands = (FrfBandRec *)tkI_calloc(FRF_MAX_OBJ, sizeof(FrfBandRec));
    hl = (FrfLine *)tkI_calloc(FRF_MAX_OBJ, sizeof(FrfLine));
    vl = (FrfLine *)tkI_calloc(FRF_MAX_OBJ, sizeof(FrfLine));
    if (!objs || !bands || !hl || !vl) { res = TK_E_NOMEM; goto done; }

    /* 2. 解析对象 */
    p = start;
    sawEnd = 0;
    while (nobj < FRF_MAX_OBJ && p < c.n) {
        int32_t nx; size_t body; uint32_t nl;
        FrfObj o;
        TkResult pr;
        if (!frf_head(&c, p, &nx, &body, &nl)) {
            /* 正常链尾是 FE FE FF；其它情况说明 next 指向了非对象头（文件损坏/截断） */
            if (p + 3 <= c.n && c.d[p] == 0xFE && c.d[p + 1] == 0xFE && c.d[p + 2] == 0xFF) sawEnd = 1;
            else {
                c.rep->incomplete = 1;
                frf_warn(&c, "对象链在第 %d 个对象后中断（文件可能被截断或 next 指针损坏），其后的内容未导入", (int)nobj);
            }
            break;
        }
        if (c.d[p] == 0 || c.d[p] == 4) {
            pr = frf_parse_obj(&c, p, body, (size_t)nx, nl, &o);
            if (pr == TK_E_NOMEM || pr == TK_E_NOTIMPL) { res = pr; if (pr == TK_E_NOTIMPL) frf_warn(&c, "文字含非 ASCII 字符，需要提供 conv 回调(GBK->UTF-8)"); goto done; }
            if (pr == TK_OK) { objs[nobj++] = o; if (o.isLine) c.rep->lines++; else c.rep->memos++; }
            else { c.rep->skipped++; frf_warn(&c, "对象 %.*s 的内容无法识别，已跳过", (int)(nl > 32 ? 32 : nl), (const char *)c.d + p + 8); }
        } else if (c.d[p] == 2) {                          /* Band（0.6.0：带 Band 报表） */
            FrfBandRec b;
            pr = frf_parse_band(&c, p, body, (size_t)nx, nl, &b);
            if (pr == TK_E_NOMEM) { res = pr; goto done; }
            if (pr == TK_OK) {
                if (nband < FRF_MAX_OBJ) bands[nband++] = b;
                else frf_warn(&c, "Band 数超过 %d 上限，后续 Band 未导入", (int)FRF_MAX_OBJ);
            } else {
                c.rep->skipped++;
                frf_warn(&c, "Band %.*s 的内容无法识别，已跳过", (int)(nl > 32 ? 32 : nl), (const char *)c.d + p + 8);
            }
        } else {
            c.rep->skipped++;
            frf_warn(&c, "对象 %.*s 的类型 %d 暂不支持（图片/子报表等），已跳过", (int)(nl > 32 ? 32 : nl), (const char *)c.d + p + 8, (int)c.d[p]);
        }
        if ((size_t)nx <= p) {
            c.rep->incomplete = 1;
            frf_warn(&c, "对象链在第 %d 个对象后成环，已停止导入", (int)nobj);
            break;
        }
        p = (size_t)nx;
    }
    if (!sawEnd && p >= c.n) {
        c.rep->incomplete = 1;
        frf_warn(&c, "对象链在文件结束处中断（缺少 FE FE FF 链尾标记），其后的内容未导入");
    }
    if (nobj >= FRF_MAX_OBJ && p < c.n) {
        c.rep->incomplete = 1;
        frf_warn(&c, "对象数超过 %d 上限，其后的对象未导入", (int)FRF_MAX_OBJ);
    }
    if (nobj == 0 && nband == 0) { res = TK_E_FORMAT; goto done; }

    /* 带 Band 的报表 -> 报表网格路径（0.6.0） */
    if (nband > 0) {
        res = frf_import_report(&c, objs, nobj, bands, nband, &tpl);
        goto done;
    }
    if (opt->paperW <= 0 || opt->paperH <= 0) {           /* 单页路径仍要求显式纸张 */
        res = TK_E_INVALID_ARG;
        goto done;
    }

    /* 3. 建模板 */
    dpi = opt->srcDpi ? opt->srcDpi : 96;
    basePt = opt->baseFontPt ? opt->baseFontPt : 10;
    memset(&meta, 0, sizeof meta);
    meta.name = opt->name ? opt->name : "imported";
    meta.paperW = opt->paperW; meta.paperH = opt->paperH; meta.copies = 1;
    meta.grid.cpi = opt->cpi ? opt->cpi : TK_CPI_17;
    meta.grid.lpi = opt->lpi ? opt->lpi : TK_LPI_6;
    res = tk_template_new(&meta, &tpl);
    if (res != TK_OK) goto done;
    g = meta.grid;
    rh = tk_grid_cell_h(&g);
    paperCols = (int32_t)(((int64_t)(opt->paperW - g.originX) * (int64_t)g.cpi) / 2540);
    paperRows = (int32_t)(((int64_t)(opt->paperH - g.originY) * (int64_t)g.lpi) / 2540);
    if (paperCols < 1 || paperRows < 1) { res = TK_E_PAPER; goto done; }
    for (i = 0; i < opt->varCount; i++) {
        TkFieldDecl fd;
        memset(&fd, 0, sizeof fd);              /* 结构体尾追加了 fmt（0.6.0），逐字段赋值前必须清零 */
        if (!opt->vars[i].path || !opt->vars[i].name) continue;
        fd.name = opt->vars[i].path; fd.sample = opt->vars[i].sample ? opt->vars[i].sample : ""; fd.desc = opt->vars[i].name;
        fd.fmt = opt->vars[i].fmt;
        res = tk_template_decl_add(tpl, &fd);
        if (res != TK_OK && res != TK_E_INVALID_ARG) goto done;   /* 重复声明不是致命错误 */
        res = TK_OK;
    }

    /* 4. 线条 */
    for (i = 0; i < nobj; i++) {
        const FrfObj *o = &objs[i];
        TkElemDesc d;
        int32_t x0, y0, x1, y1, c0, r0, c1, r1;
        int horiz;
        if (!o->isLine) continue;
        x0 = frf_px_to_u(o->x, dpi); y0 = frf_px_to_u(o->y, dpi);
        x1 = frf_px_to_u(o->x + o->dx, dpi); y1 = frf_px_to_u(o->y + o->dy, dpi);
        if (x0 < 0 || y0 < 0 || x1 > opt->paperW || y1 > opt->paperH) {
            c.rep->skipped++;
            frf_warn(&c, "%s 在纸张之外（%d.%02d,%d.%02d mm），已跳过", o->name, x0 / 100, abs(x0 % 100), y0 / 100, abs(y0 % 100));
            continue;
        }
        if (o->dx != 0 && o->dy != 0) { c.rep->skipped++; frf_warn(&c, "%s 是斜线，不支持，已跳过", o->name); continue; }
        horiz = (o->dy == 0);
        c0 = frf_col_nearest(&g, x0); c1 = frf_col_nearest(&g, x1); r0 = frf_row_nearest(&g, y0); r1 = frf_row_nearest(&g, y1);
        if (horiz ? c0 == c1 : r0 == r1) { c.rep->skipped++; frf_warn(&c, "%s 吸附后长度为 0，已跳过", o->name); continue; }
        memset(&d, 0, sizeof d);
        d.type = TK_ELEM_LINE; d.penWidth = opt->linePen ? opt->linePen : 28; d.vertical = horiz ? 0 : 1;
        if (opt->flags & TK_FRF_NO_SNAP_LINES) { d.rect.left = x0; d.rect.top = y0; d.rect.right = x1; d.rect.bottom = y1; }
        else {
            d.rect.left = tk_grid_x(&g, c0); d.rect.right = tk_grid_x(&g, c1);
            d.rect.top = tk_grid_y(&g, r0); d.rect.bottom = tk_grid_y(&g, r1);
            if (horiz) d.rect.bottom = d.rect.top; else d.rect.right = d.rect.left;
        }
        res = tk_template_elem_add(tpl, &d, NULL);
        if (res != TK_OK) goto done;
        c.rep->imported++;
        {   FrfLine *L = horiz ? &hl[nh++] : &vl[nv++];
            L->c0 = c0; L->c1 = c1; L->r0 = r0; L->r1 = r1; L->ox0 = x0; L->ox1 = x1; L->oy0 = y0; L->oy1 = y1; }
    }

    /* 5a. 表格线之外的文字（标题、日期行等）：纵向中心相差不到 3/4 行的视为同一行，避免取整边界把同一行拆成两行 */
    clusterRow = (int32_t *)tkI_malloc((size_t)nobj * sizeof(int32_t));
    ymAll = (int32_t *)tkI_malloc((size_t)nobj * sizeof(int32_t));
    if (!clusterRow || !ymAll) { res = TK_E_NOMEM; goto done; }
    for (i = 0; i < nobj; i++) {
        int32_t sp = objs[i].sizePt > 0 ? objs[i].sizePt : basePt, bt, bb, cxx;
        clusterRow[i] = -1;
        ymAll[i] = frf_px_to_u(objs[i].y, dpi) + (int32_t)(((int64_t)sp * 2540 / 72) * 12 / 20);
        cxx = frf_px_to_u(objs[i].x, dpi) + frf_px_to_u(objs[i].dx, dpi) / 2;
        if (objs[i].isLine || !objs[i].text) continue;
        frf_band(hl, nh, cxx, ymAll[i], &bt, &bb);
        if (bt < 0 || bb <= bt) clusterRow[i] = -2;          /* -2 = 参与聚类 */
    }
    for (i = 0; i < nobj; i++) {
        int32_t j, n = 0; int64_t sum = 0;
        if (clusterRow[i] != -2) continue;
        for (j = 0; j < nobj; j++) {
            int32_t dlt;
            if (clusterRow[j] != -2) continue;
            dlt = ymAll[j] - ymAll[i]; if (dlt < 0) dlt = -dlt;
            if (dlt * 4 < rh * 3) { sum += ymAll[j]; n++; }
        }
        if (n > 0) {                                           /* 取该簇中最靠上者的行：用簇均值，结果对遍历顺序不敏感 */
            int32_t row0 = frf_row_nearest(&g, sum / n - rh / 2);
            for (j = 0; j < nobj; j++) {
                int32_t dlt = ymAll[j] - ymAll[i]; if (dlt < 0) dlt = -dlt;
                if (clusterRow[j] == -2 && dlt * 4 < rh * 3) clusterRow[j] = row0 < 0 ? 0 : row0;
            }
        }
    }

    /* 5. 文字 */
    for (i = 0; i < nobj; i++) {
        const FrfObj *o = &objs[i];
        TkElemDesc d;
        int32_t sizePt, scale, ncharCells, nvar, kind, xu, wu, ymidU, col, row, span, rightCol, leftLine, bandTop, bandBot;
        int32_t cx, avail;
        int shrink = 0, unknownVar = 0;
        const char *t;
        if (o->isLine) continue;
        t = o->text ? o->text : "";
        if (!*t) { c.rep->skipped++; continue; }              /* 空文字框：不报告，属于排版占位 */
        sizePt = o->sizePt > 0 ? o->sizePt : basePt;
        if (o->sizePt <= 0) frf_warn(&c, "%s 未识别到字号，按 %dpt 处理", o->name, (int)basePt);
        if (o->style != 0) frf_warn(&c, "%s 的字体样式字 0x%x 未应用（粗体/斜体等需在设计器里手工设置）", o->name, (unsigned)o->style);
        scale = (int32_t)(((int64_t)sizePt * 2 + basePt) / (2 * basePt));        /* round(size/base) */
        if (scale < 1) scale = 1;
        if (scale > 4) { frf_warn(&c, "%s 字号 %dpt 超过 4 倍宽，按 4 倍处理", o->name, (int)sizePt); scale = 4; }
        xu = frf_px_to_u(o->x, dpi); wu = frf_px_to_u(o->dx, dpi);
        ymidU = frf_px_to_u(o->y, dpi) + (int32_t)(((int64_t)sizePt * 2540 / 72) * 12 / 20);   /* 框顶 + 半行高(1.2 倍字号的一半) */
        memset(&d, 0, sizeof d);
        d.fontHeight = scale > 1 ? (TkUnit)((int64_t)sizePt * 2540 / 72) : 0;
        d.scale = scale > 1 ? scale : 0;
        d.align = o->halign == 2 ? TK_ALIGN_CENTER : (o->halign == 1 ? TK_ALIGN_RIGHT : TK_ALIGN_LEFT);

        /* 竖排注脚：窄而高的框 */
        ncharCells = frf_cells(t);
        if (o->dy > o->dx * 3 && ncharCells >= 2 && !strchr(t, '[')) {
            int32_t nchars = 0; const char *q = t;
            while (*q) { int32_t adv; uint32_t cp = tkI_utf8_decode(q, q + strlen(q), &adv); if (tkI_cp_cells(cp) > 0) nchars++; q += adv; }
            col = frf_col_nearest(&g, xu);
            row = frf_row_nearest(&g, frf_px_to_u(o->y, dpi)); if (row < 0) row = 0;
            d.type = TK_ELEM_TEXT; d.text = t; d.vertical = 1; d.maxRows = nchars; d.span = 2; d.align = TK_ALIGN_LEFT;
            d.scale = 0; d.fontHeight = 0;
            /* 与已放置的竖排注脚错开、并保证不出纸张右缘 */
            for (k = 0; k < tk_template_elem_count(tpl); k++) {
                TkElemDesc e;
                if (tk_template_elem_at(tpl, k, &e) == TK_OK && (e.type == TK_ELEM_TEXT) && e.vertical && col < e.col + 2 && col + 2 > e.col) col = e.col + 2;
            }
            if (col + 2 > paperCols) { frf_warn(&c, "%s（竖排注脚）右缘超出纸宽，已左移到纸内", o->name); col = paperCols - 2; }
            {   /* 左移后仍可能压到前一列注脚：叠印会得到乱码，宁可不生成并明确告警 */
                int overlap = 0;
                for (k = 0; k < tk_template_elem_count(tpl); k++) {
                    TkElemDesc e;
                    if (tk_template_elem_at(tpl, k, &e) == TK_OK && e.type == TK_ELEM_TEXT && e.vertical && col < e.col + 2 && col + 2 > e.col) overlap = 1;
                }
                if (overlap) {
                    c.rep->skipped++;
                    frf_warn(&c, "%s（竖排注脚）在当前 cpi 下纸面右侧放不下两列，已跳过；请用更高的 cpi 或在设计器里重排", o->name);
                    continue;
                }
            }
            if (row + nchars > paperRows) frf_warn(&c, "%s（竖排注脚）下缘超出纸高 %d 行", o->name, (int)(row + nchars - paperRows));
            d.row = row; d.col = col;
            res = tk_template_elem_add(tpl, &d, NULL);
            if (res != TK_OK) goto done;
            c.rep->imported++;
            continue;
        }

        /* 所在横向格带与左右竖线 */
        cx = xu + wu / 2;
        frf_band(hl, nh, cx, ymidU, &bandTop, &bandBot);
        if (bandTop >= 0 && bandBot > bandTop) row = bandTop + (bandBot - bandTop - 1) / 2;
        else if (clusterRow[i] >= 0) row = clusterRow[i];
        else row = frf_row_nearest(&g, ymidU - rh / 2);
        if (row < 0) row = 0;
        col = frf_col_nearest(&g, xu);
        leftLine = -1; rightCol = -1;
        for (k = 0; k < nv; k++) {
            int32_t ly0 = vl[k].oy0 < vl[k].oy1 ? vl[k].oy0 : vl[k].oy1, ly1 = vl[k].oy0 < vl[k].oy1 ? vl[k].oy1 : vl[k].oy0;
            if (ymidU < ly0 || ymidU > ly1) continue;
            if (vl[k].c0 <= col && vl[k].c0 > leftLine) leftLine = vl[k].c0;
            if (vl[k].c0 > col && (rightCol < 0 || vl[k].c0 < rightCol)) rightCol = vl[k].c0;
        }
        if (leftLine >= 0 && col - leftLine < 1) col = leftLine + 1;
        if (rightCol < 0 || rightCol <= col) rightCol = frf_col_nearest(&g, xu + wu);
        avail = rightCol - col;
        if (avail < 1) avail = 1;

        kind = frf_classify(t, &nvar);
        d.row = row; d.col = col;
        if (kind == 0) {                                         /* 静态文字：只占自己需要的格数 */
            int32_t need = ncharCells * (scale > 1 ? scale : 1);
            span = need < avail ? need : avail;
            if (need > avail)
                frf_warn(&c, "%s「%.20s」需要 %d 格，所在单元格只有 %d 格，印出时会被截断（可换更高的 cpi 或在设计器里调整）",
                         o->name, t, (int)need, (int)avail);
            if (d.align == TK_ALIGN_CENTER) { span = avail; }     /* 居中文字（标题）按框宽 */
            if (span < 1) span = 1;
            d.type = TK_ELEM_TEXT; d.text = t; d.span = span;
        } else {
            /* 变量：先全部查表 */
            const char *q = t; char *tb;
            size_t cap = strlen(t) * 2 + (size_t)opt->varCount * 0 + 64, w = 0;
            tb = (char *)tkI_malloc(cap);
            if (!tb) { res = TK_E_NOMEM; goto done; }
            pathBuf = tb;
            while (*q) {
                const char *e2;
                if (*q == '[' && (e2 = strchr(q + 1, ']')) != NULL && e2 > q + 1) {
                    const TkFrfVar *v = frf_find_var(opt, q + 1, (size_t)(e2 - q - 1));
                    if (!v || !v->path) {
                        frf_warn(&c, "%s 引用了未映射的变量 [%.*s]，保留为原文字面", o->name, (int)(e2 - q - 1), q + 1);
                        unknownVar = 1;
                        if (w + (size_t)(e2 - q) + 3 >= cap) { res = TK_E_LIMIT; goto done; }
                        memcpy(tb + w, q, (size_t)(e2 - q + 1)); w += (size_t)(e2 - q + 1);
                    } else {
                        size_t pl = strlen(v->path);
                        if (kind == 1) { if (w + pl + 1 >= cap) { res = TK_E_LIMIT; goto done; } memcpy(tb + w, v->path, pl); w += pl; }
                        else { if (w + pl + 3 >= cap) { res = TK_E_LIMIT; goto done; } tb[w++] = '{'; memcpy(tb + w, v->path, pl); w += pl; tb[w++] = '}'; }
                        if (v->shrink) shrink = 1;
                    }
                    q = e2 + 1;
                } else {
                    if (kind == 2 && (*q == '{' || *q == '}')) { if (w + 3 >= cap) { res = TK_E_LIMIT; goto done; } tb[w++] = *q; }
                    if (w + 2 >= cap) { res = TK_E_LIMIT; goto done; }
                    tb[w++] = *q++;
                }
                if (w + 8 >= cap) {                              /* 增长 */
                    size_t nc = cap * 2; char *nb = (char *)tkI_realloc(tb, nc);
                    if (!nb) { res = TK_E_NOMEM; goto done; }
                    tb = nb; pathBuf = nb; cap = nc;
                }
            }
            tb[w] = '\0';
            if (unknownVar) { d.type = TK_ELEM_TEXT; d.text = t; d.span = avail; }
            else if (kind == 1) { d.type = TK_ELEM_FIELD; d.text = tb; d.span = avail; }
            else { d.type = TK_ELEM_TEXT; d.text = tb; d.flags = TK_ELEM_F_TEXT_TEMPLATE; d.span = avail; }
            d.overflow = shrink ? TK_OVERFLOW_SHRINK : TK_OVERFLOW_CLIP;
        }
        if (col + d.span > paperCols) { frf_warn(&c, "%s 右缘超出纸宽（第 %d 格），已缩短", o->name, (int)(col + d.span)); d.span = paperCols - col; if (d.span < 1) d.span = 1; }
        res = tk_template_elem_add(tpl, &d, NULL);
        tkI_free(pathBuf); pathBuf = NULL;
        if (res != TK_OK) goto done;
        c.rep->imported++;
    }
    res = TK_OK;
done:
    tkI_free(pathBuf); tkI_free(clusterRow); tkI_free(ymAll);
    for (i = 0; objs && i < nobj; i++) tkI_free(objs[i].text);
    tkI_free(objs);
    for (i = 0; bands && i < nband; i++) tkI_free(bands[i].cond);
    tkI_free(bands);
    tkI_free(hl); tkI_free(vl);
    if (res == TK_OK) *out = tpl; else tk_template_free(tpl);
    return res;
}
