/* ctkt_script.h -- 模板文本脚本(.ctks) <-> TkTemplate。仅使用公开 API。头文件即实现（static），
** 供 ctkt_tool.c 与测试共用。
**
** 脚本语法：一行一条语句，# 开头为注释；语句 = 关键字 + 若干 key=value（值含空格或特殊字符时用双引号，
** 引号内支持 \\ \" \n \r \t \xHH）。长度单位一律为毫米，最多两位小数（即 0.01mm）。
**
**   template name="送货单" paper=241.30x139.70 copies=3 cpi=10 lpi=6 origin=0,0 font="SimSun" fh=0   （必须第一条）
**   copy index=0 name="存根联"
**   decl name="no" sample="" desc="单号"
**   text  row=1 col=30 span=36 align=center overflow=clip text="送 货 单" [font= fh= fw= color=]
**                 text/field 追加（0.2.0，缺省即旧行为）：scale=1..4 倍宽；vertical=1 竖排（每字一行）并可用 rows=N 限制行数；
**                 expand=1（仅 text）让 text 中的 {路径} 按字段表展开，{{ 与 }} 表示字面花括号。
**   field row=3 col=8 span=20 path="no" [align= overflow= font= fh= fw= color= scale= vertical= rows=]
**   line  x0=5 y0=20 x1=100 y1=20 pen=0.14 [color=] [vertical=0|1]   （必须水平或垂直；vertical 缺省按坐标推断，
**                                                                    仅长度为零的点线需要显式指定）
**   table left= top= right= bottom= rows= cols= rowh= pen= header= repeat= [align= font= fh= fw= color=]
**   colw  index=0 width=76.2                                    （作用于上一个 table）
**   cell  row=1 col=0 path="items[].name"                       （作用于上一个 table）
**   image left= top= right= bottom= [w= h= hex="…"]             （1bpp，hex 为行 4 字节对齐的位图）
**   report left= top= right= bottom= [pen=]                     （0.6.0：报表网格；right/bottom=0 取纸张宽/高）
**   rtrack width=7.62                                           （作用于上一个 report，追加；width 为毫米）
**   rrow role=title|page_header|group_header|detail|group_footer|total|page_footer height=4.23 [level=0]
**   rcell row=0 track=0 span=1 rowspan=1 text="{items[].id}" [align= overflow= font= fh= fw= scale= color= border= pen=]
**                                                                （border 为 TK_RB_* 位掩码的十进制：1上2下4左8右15全部）
**   rgroup level=0 path="items[].goods"                        （作用于上一个 report）
**   decl 追加（0.6.0）：fmt="%.2f"（聚合输出的数值格式，缺省 NULL）
*/
#ifndef CTKT_SCRIPT_H
#define CTKT_SCRIPT_H
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cticket.h"

/* 头文件即实现：并非每个包含者都会用到全部函数，关闭“未使用的静态函数”告警 */
#if defined(__GNUC__)
#  define CS_UNUSED __attribute__((unused))
#else
#  define CS_UNUSED
#endif
#ifdef _MSC_VER
#  pragma warning(disable : 4505)
#endif

/* 元素 id -> 脚本行号（解析时记录，编辑辅助用） */
typedef struct CsLineMap { int32_t *ids; int *lines; int n, cap; } CsLineMap;

typedef struct CsKV { char key[24]; char *val; int used; } CsKV;
typedef struct CsLine { CsKV kv[40]; int n; } CsLine;
typedef struct CsCtx { TkTemplate *t; int32_t lastTable; int32_t lastReport; int lineNo; char *err; size_t errCap; CsLineMap *map; } CsCtx;

static CS_UNUSED void cs_map_free(CsLineMap *m) { if (m) { free(m->ids); free(m->lines); memset(m, 0, sizeof *m); } }
static CS_UNUSED int cs_map_line(const CsLineMap *m, int32_t id) {
    int i;
    if (m) for (i = 0; i < m->n; i++) if (m->ids[i] == id) return m->lines[i];
    return 0;
}

static int cs_fail(CsCtx *c, const char *fmt, const char *a) {
    if (c->err && c->errCap) {
        char tmp[160];
        sprintf(tmp, fmt, a ? a : "");
        sprintf(c->err, "line %d: ", c->lineNo);
        strncat(c->err, tmp, c->errCap - strlen(c->err) - 1);
    }
    return -1;
}
static void cs_free_line(CsLine *l) { int i; for (i = 0; i < l->n; i++) free(l->kv[i].val); l->n = 0; }

/* ------------------------------ 数字与字符串 ------------------------------ */
static CS_UNUSED int cs_parse_mm(const char *s, int32_t *out) {
    long long ip = 0, v; int neg = 0, nd = 0, fd = 0, frac = 0;
    if (*s == '-') { neg = 1; s++; } else if (*s == '+') s++;
    while (*s >= '0' && *s <= '9') { ip = ip * 10 + (*s++ - '0'); if (++nd > 9) return 0; }
    if (*s == '.') {
        s++;
        while (*s >= '0' && *s <= '9') { if (fd < 2) frac = frac * 10 + (*s - '0'); fd++; s++; }
        if (fd == 0 || fd > 2) return 0;
        if (fd == 1) frac *= 10;
    } else if (nd == 0) return 0;
    if (*s || (nd == 0 && fd == 0)) return 0;
    v = ip * 100 + frac;
    if (v > 1000000000LL) return 0;
    *out = (int32_t)(neg ? -v : v);
    return 1;
}
static CS_UNUSED void cs_fmt_mm(int32_t v, char *out) {
    long long a = v < 0 ? -(long long)v : v;
    sprintf(out, "%s%lld.%02d", v < 0 ? "-" : "", a / 100, (int)(a % 100));
}

static const char *cs_get(CsLine *l, const char *key) {
    int i;
    for (i = 0; i < l->n; i++) if (strcmp(l->kv[i].key, key) == 0) { l->kv[i].used = 1; return l->kv[i].val; }
    return NULL;
}
static int cs_has(const CsLine *l, const char *key) {
    int i;
    for (i = 0; i < l->n; i++) if (strcmp(l->kv[i].key, key) == 0) return 1;
    return 0;
}
static int cs_int(CsCtx *c, CsLine *l, const char *key, int32_t def, int req, int32_t *out) {
    const char *v = cs_get(l, key); char *end; long n;
    if (!v) { if (req) return cs_fail(c, "missing key '%s'", key); *out = def; return 0; }
    n = strtol(v, &end, 10);
    if (end == v || *end || n < -2000000000L || n > 2000000000L) return cs_fail(c, "bad integer for '%s'", key);
    *out = (int32_t)n; return 0;
}
static int cs_mm(CsCtx *c, CsLine *l, const char *key, int32_t def, int req, int32_t *out) {
    const char *v = cs_get(l, key);
    if (!v) { if (req) return cs_fail(c, "missing key '%s'", key); *out = def; return 0; }
    if (!cs_parse_mm(v, out)) return cs_fail(c, "bad mm value for '%s' (max 2 decimals)", key);
    return 0;
}
static int cs_enum(CsCtx *c, CsLine *l, const char *key, const char *const *names, int n, int def, int *out) {
    const char *v = cs_get(l, key); int i;
    if (!v) { *out = def; return 0; }
    for (i = 0; i < n; i++) if (strcmp(v, names[i]) == 0) { *out = i; return 0; }
    return cs_fail(c, "bad value for '%s'", key);
}
static int cs_color(CsCtx *c, CsLine *l, uint32_t *out) {
    const char *v = cs_get(l, "color"); char *end; unsigned long n;
    if (!v) { *out = 0; return 0; }
    n = strtoul(v, &end, 16);
    if (end == v || *end || strlen(v) != 6) return cs_fail(c, "bad color (need 6 hex digits)%s", "");
    *out = (uint32_t)n; return 0;
}

/* ------------------------------ 词法 ------------------------------ */
static int cs_tokenize(CsCtx *c, const char *s, char *kw, size_t kwCap, CsLine *out) {
    size_t k = 0;
    out->n = 0;
    while (*s == ' ' || *s == '\t') s++;
    while (*s && *s != ' ' && *s != '\t') { if (k + 1 < kwCap) kw[k++] = *s; s++; }
    kw[k] = '\0';
    for (;;) {
        char key[24]; size_t kl = 0; char *val; size_t vl = 0, vcap = 32;
        while (*s == ' ' || *s == '\t') s++;
        if (!*s) break;
        while (*s && *s != '=' && *s != ' ' && *s != '\t') { if (kl + 1 < sizeof key) key[kl++] = *s; s++; }
        key[kl] = '\0';
        if (*s != '=' || kl == 0) { cs_free_line(out); return cs_fail(c, "expected key=value near '%s'", key); }
        s++;
        if (out->n >= 40) { cs_free_line(out); return cs_fail(c, "too many keys%s", ""); }
        val = (char *)malloc(vcap);
        if (!val) { cs_free_line(out); return cs_fail(c, "out of memory%s", ""); }
        if (*s == '"') {
            s++;
            for (;;) {
                char ch;
                if (!*s) { free(val); cs_free_line(out); return cs_fail(c, "unterminated quote%s", ""); }
                if (*s == '"') { s++; break; }
                if (*s == '\\') {
                    s++;
                    if (*s == 'n') ch = '\n'; else if (*s == 'r') ch = '\r'; else if (*s == 't') ch = '\t';
                    else if (*s == '\\' || *s == '"') ch = *s;
                    else if (*s == 'x' && s[1] && s[2]) {
                        char h[3]; char *e; h[0] = s[1]; h[1] = s[2]; h[2] = 0; ch = (char)strtol(h, &e, 16);
                        if (*e) { free(val); cs_free_line(out); return cs_fail(c, "bad \\x escape%s", ""); }
                        s += 2;
                    } else { free(val); cs_free_line(out); return cs_fail(c, "bad escape%s", ""); }
                    s++;
                } else ch = *s++;
                if (vl + 2 > vcap) { char *nv = (char *)realloc(val, vcap *= 2); if (!nv) { free(val); cs_free_line(out); return cs_fail(c, "out of memory%s", ""); } val = nv; }
                val[vl++] = ch;
            }
        } else {
            while (*s && *s != ' ' && *s != '\t') {
                if (vl + 2 > vcap) { char *nv = (char *)realloc(val, vcap *= 2); if (!nv) { free(val); cs_free_line(out); return cs_fail(c, "out of memory%s", ""); } val = nv; }
                val[vl++] = *s++;
            }
        }
        val[vl] = '\0';
        strcpy(out->kv[out->n].key, key); out->kv[out->n].val = val; out->kv[out->n].used = 0; out->n++;
    }
    return 0;
}

/* ------------------------------ 语句 ------------------------------ */
static const char *const CS_ALIGN[] = { "left", "center", "right" };
static const char *const CS_OVER[] = { "clip", "shrink" };
static const char *const CS_ROLES[] = { "title", "page_header", "group_header", "detail", "group_footer", "total", "page_footer" };

static int cs_common(CsCtx *c, CsLine *l, TkElemDesc *d, int withFont) {
    int32_t fh = 0, fw = 0;
    if (withFont) {
        const char *f = cs_get(l, "font");
        d->fontFace = (f && *f) ? f : NULL;
        if (cs_mm(c, l, "fh", 0, 0, &fh) || cs_int(c, l, "fw", 0, 0, &fw)) return -1;
        d->fontHeight = fh; d->fontWeight = fw;
    }
    return cs_color(c, l, &d->color);
}
static int cs_check_unused(CsCtx *c, CsLine *l, const char *kw) {
    int i;
    for (i = 0; i < l->n; i++) if (!l->kv[i].used) { char m[80]; sprintf(m, "%.20s' for '%.20s", l->kv[i].key, kw); return cs_fail(c, "unknown key '%s'", m); }
    return 0;
}
static int cs_api(CsCtx *c, TkResult r, const char *what) {
    if (r == TK_OK) return 0;
    { char m[100]; sprintf(m, "%.30s: %.50s", what, tk_strerror(r)); return cs_fail(c, "%s", m); }
}

static int cs_add(CsCtx *c, const TkElemDesc *d, int32_t *id, const char *what) {
    TkResult r = tk_template_elem_add(c->t, d, id);
    if (r != TK_OK) return cs_api(c, r, what);
    if (c->map) {
        CsLineMap *m = c->map;
        if (m->n >= m->cap) {
            int nc = m->cap ? m->cap * 2 : 32;
            int32_t *ni = (int32_t *)realloc(m->ids, (size_t)nc * sizeof *ni);
            int *nl;
            if (!ni) return cs_fail(c, "out of memory%s", "");
            m->ids = ni;
            nl = (int *)realloc(m->lines, (size_t)nc * sizeof *nl);
            if (!nl) return cs_fail(c, "out of memory%s", "");
            m->lines = nl; m->cap = nc;
        }
        m->ids[m->n] = *id; m->lines[m->n] = c->lineNo; m->n++;
    }
    return 0;
}

static int cs_stmt(CsCtx *c, const char *kw, CsLine *l) {
    TkElemDesc d; int32_t id = 0, i1, i2; int e;
    memset(&d, 0, sizeof d);
    if (strcmp(kw, "template") == 0) {
        TkTemplateMeta m; const char *name, *paper, *org, *font; int32_t cpi, lpi, copies, w, h, ox = 0, oy = 0; char *x;
        if (c->t) return cs_fail(c, "duplicate 'template'%s", "");
        memset(&m, 0, sizeof m);
        name = cs_get(l, "name"); paper = cs_get(l, "paper"); org = cs_get(l, "origin"); font = cs_get(l, "font");
        if (!paper) return cs_fail(c, "missing key 'paper'%s", "");
        { char buf[64]; strncpy(buf, paper, 63); buf[63] = 0; x = strchr(buf, 'x');
          if (!x) return cs_fail(c, "paper must look like 241.3x139.7%s", "");
          *x++ = 0; if (!cs_parse_mm(buf, &w) || !cs_parse_mm(x, &h)) return cs_fail(c, "bad paper size%s", ""); }
        if (org) { char buf[64]; char *cm; strncpy(buf, org, 63); buf[63] = 0; cm = strchr(buf, ',');
          if (!cm) return cs_fail(c, "origin must look like 0,0%s", "");
          *cm++ = 0; if (!cs_parse_mm(buf, &ox) || !cs_parse_mm(cm, &oy)) return cs_fail(c, "bad origin%s", ""); }
        if (cs_int(c, l, "copies", 1, 0, &copies) || cs_int(c, l, "cpi", 10, 0, &cpi) || cs_int(c, l, "lpi", 6, 0, &lpi) ||
            cs_mm(c, l, "fh", 0, 0, &i1)) return -1;
        m.name = name ? name : ""; m.paperW = w; m.paperH = h; m.copies = copies;
        m.grid.cpi = (TkCpi)cpi; m.grid.lpi = (TkLpi)lpi; m.grid.originX = ox; m.grid.originY = oy;
        m.defaultFont = (font && *font) ? font : NULL; m.defaultFontHeight = i1;
        if (cs_api(c, tk_template_new(&m, &c->t), "template")) return -1;
        return cs_check_unused(c, l, kw);
    }
    if (!c->t) return cs_fail(c, "'template' must be the first statement%s", "");
    if (strcmp(kw, "copy") == 0) {
        const char *n = cs_get(l, "name");
        if (cs_int(c, l, "index", 0, 1, &i1)) return -1;
        if (cs_api(c, tk_template_set_copy_name(c->t, i1, n), "copy")) return -1;
    } else if (strcmp(kw, "report") == 0) {
        int32_t pen = 0;
        d.type = TK_ELEM_REPORT;
        if (cs_mm(c, l, "left", 0, 1, &d.rect.left) || cs_mm(c, l, "top", 0, 1, &d.rect.top) ||
            cs_mm(c, l, "right", 0, 0, &d.rect.right) || cs_mm(c, l, "bottom", 0, 0, &d.rect.bottom)) return -1;
        if (cs_has(l, "pen") && cs_mm(c, l, "pen", 0, 0, &pen)) return -1;   /* 先消费 pen 再查未知键 */
        if (cs_check_unused(c, l, kw)) return -1;
        if (cs_add(c, &d, &id, kw)) return -1;
        c->lastReport = id;
        if (pen && cs_api(c, tk_report_set_pen(c->t, id, pen), "report pen")) return -1;
        return 0;
    } else if (strcmp(kw, "rtrack") == 0 || strcmp(kw, "rrow") == 0 ||
               strcmp(kw, "rcell") == 0 || strcmp(kw, "rgroup") == 0) {
        if (c->lastReport <= 0) return cs_fail(c, "'%s' needs a preceding report", kw);
        if (kw[1] == 't') {                                    /* rtrack */
            int32_t w;
            if (cs_mm(c, l, "width", 0, 1, &w)) return -1;
            if (w <= 0) return cs_fail(c, "rtrack width must be > 0%s", "");
            if (cs_check_unused(c, l, kw)) return -1;
            return cs_api(c, tk_report_track_add(c->t, c->lastReport, w, NULL), kw);
        }
        if (kw[1] == 'r') {                                    /* rrow */
            int32_t role, level = 0, h;
            TkRRow row;
            if (cs_enum(c, l, "role", CS_ROLES, 7, 0, &role)) return -1;
            if (cs_mm(c, l, "height", 0, 0, &h)) return -1;
            if (cs_int(c, l, "level", 0, 0, &level)) return -1;
            if (cs_check_unused(c, l, kw)) return -1;
            memset(&row, 0, sizeof row);
            row.role = (TkRowRole)(role + 1);
            row.height = h;
            row.groupLevel = level;
            return cs_api(c, tk_report_row_add(c->t, c->lastReport, &row, NULL), kw);
        }
        if (kw[1] == 'c') {                                    /* rcell */
            TkRCell rc;
            int32_t i1, span = 1, rowspan = 1, scale = 0;
            const char *t;
            memset(&rc, 0, sizeof rc);
            if (cs_int(c, l, "row", 0, 1, &rc.row) || cs_int(c, l, "track", 0, 1, &rc.track)) return -1;
            if (cs_int(c, l, "span", 1, 0, &span) || cs_int(c, l, "rowspan", 1, 0, &rowspan)) return -1;
            t = cs_get(l, "text");
            if (!t) return cs_fail(c, "missing key 'text'%s", "");
            rc.colSpan = span; rc.rowSpan = rowspan; rc.text = t;
            if (cs_enum(c, l, "align", CS_ALIGN, 3, 0, &i1)) return -1;
            rc.align = (TkAlign)i1;
            if (cs_enum(c, l, "overflow", CS_OVER, 2, 0, &i1)) return -1;
            rc.overflow = (TkOverflow)i1;
            if (cs_int(c, l, "scale", 0, 0, &scale)) return -1;
            rc.scale = scale;
            if (cs_has(l, "font")) {
                const char *f = cs_get(l, "font");
                rc.fontFace = (f && *f) ? f : NULL;
            }
            if (cs_mm(c, l, "fh", 0, 0, &rc.fontHeight) || cs_int(c, l, "fw", 0, 0, &rc.fontWeight)) return -1;
            if (cs_color(c, l, &rc.color)) return -1;
            if (cs_has(l, "border")) {
                int32_t b;
                if (cs_int(c, l, "border", 0, 1, &b)) return -1;
                if (b < 0 || b > 15) return cs_fail(c, "border must be 0..15 (TK_RB mask)%s", "");
                rc.border = (uint32_t)b;
            }
            if (cs_mm(c, l, "pen", 0, 0, &rc.borderPen)) return -1;
            if (cs_check_unused(c, l, kw)) return -1;
            return cs_api(c, tk_report_cell_add(c->t, c->lastReport, &rc), kw);
        }
        /* rgroup */
        {
            int32_t lvl;
            const char *p = cs_get(l, "path");
            if (!p) return cs_fail(c, "missing key 'path'%s", "");
            if (cs_int(c, l, "level", 0, 1, &lvl)) return -1;
            if (cs_check_unused(c, l, kw)) return -1;
            return cs_api(c, tk_report_set_group(c->t, c->lastReport, lvl, p), kw);
        }
    } else if (strcmp(kw, "decl") == 0) {
        TkFieldDecl fd; fd.name = cs_get(l, "name"); fd.sample = cs_get(l, "sample"); fd.desc = cs_get(l, "desc");
        fd.fmt = cs_get(l, "fmt");                     /* 0.6.0：聚合数值格式 */
        if (!fd.name) return cs_fail(c, "missing key 'name'%s", "");
        if (cs_api(c, tk_template_decl_add(c->t, &fd), "decl")) return -1;
    } else if (strcmp(kw, "text") == 0 || strcmp(kw, "field") == 0) {
        int isText = kw[0] == 't';
        d.type = isText ? TK_ELEM_TEXT : TK_ELEM_FIELD;
        d.text = cs_get(l, isText ? "text" : "path");
        if (!d.text) return cs_fail(c, "missing key '%s'", isText ? "text" : "path");
        if (cs_int(c, l, "row", 0, 1, &d.row) || cs_int(c, l, "col", 0, 1, &d.col) || cs_int(c, l, "span", 0, 1, &d.span)) return -1;
        if (cs_enum(c, l, "align", CS_ALIGN, 3, 0, &e)) return -1;
        d.align = (TkAlign)e;
        if (cs_enum(c, l, "overflow", CS_OVER, 2, 0, &e)) return -1;
        d.overflow = (TkOverflow)e;
        if (cs_common(c, l, &d, 1)) return -1;
        if (cs_int(c, l, "scale", 0, 0, &d.scale) || cs_int(c, l, "vertical", 0, 0, &d.vertical) ||
            cs_int(c, l, "rows", 0, 0, &d.maxRows)) return -1;
        if (d.vertical != 0 && d.vertical != 1) return cs_fail(c, "vertical must be 0 or 1%s", "");
        if (cs_has(l, "expand")) {
            int32_t ex;
            if (!isText) return cs_fail(c, "'expand' is only valid for text%s", "");
            if (cs_int(c, l, "expand", 0, 0, &ex)) return -1;
            if (ex != 0 && ex != 1) return cs_fail(c, "expand must be 0 or 1%s", "");
            if (ex) d.flags |= TK_ELEM_F_TEXT_TEMPLATE;
        }
        if (cs_check_unused(c, l, kw)) return -1;
        return cs_add(c, &d, &id, kw);
    } else if (strcmp(kw, "line") == 0) {
        int32_t x0, y0, x1, y1;
        d.type = TK_ELEM_LINE;
        if (cs_mm(c, l, "x0", 0, 1, &x0) || cs_mm(c, l, "y0", 0, 1, &y0) || cs_mm(c, l, "x1", 0, 1, &x1) || cs_mm(c, l, "y1", 0, 1, &y1) ||
            cs_mm(c, l, "pen", 14, 0, &d.penWidth) || cs_common(c, l, &d, 0)) return -1;
        d.rect.left = x0 < x1 ? x0 : x1; d.rect.right = x0 < x1 ? x1 : x0;
        d.rect.top = y0 < y1 ? y0 : y1;  d.rect.bottom = y0 < y1 ? y1 : y0;
        d.vertical = (x0 == x1 && y0 != y1);                         /* 点线(两端重合)缺省为水平 */
        if (cs_has(l, "vertical")) {
            int32_t vv;
            if (cs_int(c, l, "vertical", 0, 0, &vv)) return -1;
            if (vv != 0 && vv != 1) return cs_fail(c, "vertical must be 0 or 1%s", "");
            d.vertical = vv;
        }
        if (cs_check_unused(c, l, kw)) return -1;
        return cs_add(c, &d, &id, "line");
    } else if (strcmp(kw, "table") == 0) {
        d.type = TK_ELEM_TABLE;
        if (cs_mm(c, l, "left", 0, 1, &d.rect.left) || cs_mm(c, l, "top", 0, 1, &d.rect.top) ||
            cs_mm(c, l, "right", 0, 1, &d.rect.right) || cs_mm(c, l, "bottom", 0, 1, &d.rect.bottom) ||
            cs_int(c, l, "rows", 0, 1, &d.rows) || cs_int(c, l, "cols", 0, 1, &d.cols) ||
            cs_mm(c, l, "rowh", 0, 0, &d.rowHeight) || cs_mm(c, l, "pen", 0, 0, &d.gridPen) ||
            cs_int(c, l, "header", 0, 0, &d.headerRows) || cs_int(c, l, "repeat", 0, 0, &d.repeatRows)) return -1;
        if (cs_enum(c, l, "align", CS_ALIGN, 3, 0, &e)) return -1;
        d.align = (TkAlign)e;
        if (cs_common(c, l, &d, 1) || cs_check_unused(c, l, kw)) return -1;
        if (cs_add(c, &d, &id, "table")) return -1;
        c->lastTable = id;
        return 0;
    } else if (strcmp(kw, "colw") == 0 || strcmp(kw, "cell") == 0) {
        if (c->lastTable <= 0) return cs_fail(c, "'%s' needs a preceding table", kw);
        if (kw[1] == 'o') {
            if (cs_int(c, l, "index", 0, 1, &i1) || cs_mm(c, l, "width", 0, 1, &i2)) return -1;
            if (cs_check_unused(c, l, kw)) return -1;
            return cs_api(c, tk_template_table_set_colwidth(c->t, c->lastTable, i1, i2), "colw");
        } else {
            const char *p = cs_get(l, "path");
            if (!p) return cs_fail(c, "missing key 'path'%s", "");
            if (cs_int(c, l, "row", 0, 1, &i1) || cs_int(c, l, "col", 0, 1, &i2)) return -1;
            if (cs_check_unused(c, l, kw)) return -1;
            return cs_api(c, tk_template_table_set_cell(c->t, c->lastTable, i1, i2, p), "cell");
        }
    } else if (strcmp(kw, "image") == 0) {
        const char *hex; uint8_t *bits = NULL; int32_t w, h; size_t n = 0, k;
        d.type = TK_ELEM_IMAGE;
        if (cs_mm(c, l, "left", 0, 1, &d.rect.left) || cs_mm(c, l, "top", 0, 1, &d.rect.top) ||
            cs_mm(c, l, "right", 0, 1, &d.rect.right) || cs_mm(c, l, "bottom", 0, 1, &d.rect.bottom) ||
            cs_int(c, l, "w", 0, 0, &w) || cs_int(c, l, "h", 0, 0, &h) || cs_color(c, l, &d.color)) return -1;
        hex = cs_get(l, "hex");
        if (cs_check_unused(c, l, kw)) return -1;
        if (cs_add(c, &d, &id, "image")) return -1;
        if (hex && *hex) {
            n = strlen(hex);
            if (n % 2 || (int64_t)TK_STRIDE_1BPP(w) * h * 2 != (int64_t)n) return cs_fail(c, "hex length does not match w/h%s", "");
            bits = (uint8_t *)malloc(n / 2);
            if (!bits) return cs_fail(c, "out of memory%s", "");
            for (k = 0; k < n / 2; k++) { char t[3]; char *en; t[0] = hex[2 * k]; t[1] = hex[2 * k + 1]; t[2] = 0; bits[k] = (uint8_t)strtol(t, &en, 16); if (*en) { free(bits); return cs_fail(c, "bad hex%s", ""); } }
            e = cs_api(c, tk_template_image_set(c->t, id, w, h, bits, (int32_t)(n / 2)), "image");
            free(bits);
            return e;
        }
        return 0;
    } else {
        return cs_fail(c, "unknown statement '%s'", kw);
    }
    return cs_check_unused(c, l, kw);
}

/* map 可为 NULL；成功时 map 记录每个元素 id 对应的脚本行号（调用方用 cs_map_free 释放）。 */
static CS_UNUSED TkResult cs_parse_ex(const char *text, TkTemplate **out, CsLineMap *map, char *err, size_t errCap) {
    CsCtx c; const char *p = text; TkResult r = TK_OK;
    memset(&c, 0, sizeof c); c.err = err; c.errCap = errCap; c.map = map; *out = NULL;
    if (map) memset(map, 0, sizeof *map);
    if (err && errCap) err[0] = '\0';
    if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) p += 3;
    while (*p && r == TK_OK) {
        const char *e = strchr(p, '\n'); size_t len = e ? (size_t)(e - p) : strlen(p); char *line; const char *s; CsLine kv; char kw[24];
        c.lineNo++;
        line = (char *)malloc(len + 1);
        if (!line) { r = TK_E_NOMEM; break; }
        memcpy(line, p, len); line[len] = '\0';
        while (len && (line[len - 1] == '\r' || line[len - 1] == ' ' || line[len - 1] == '\t')) line[--len] = '\0';
        s = line; while (*s == ' ' || *s == '\t') s++;
        if (*s && *s != '#') {
            memset(&kv, 0, sizeof kv);
            if (cs_tokenize(&c, s, kw, sizeof kw, &kv) != 0 || cs_stmt(&c, kw, &kv) != 0) r = TK_E_FORMAT;
            cs_free_line(&kv);
        }
        free(line);
        p = e ? e + 1 : p + len;
        if (!e) break;
    }
    if (r == TK_OK && !c.t) { c.lineNo = 0; cs_fail(&c, "empty script: 'template' statement required%s", ""); r = TK_E_FORMAT; }
    if (r != TK_OK) { tk_template_free(c.t); cs_map_free(map); return r; }
    *out = c.t;
    return TK_OK;
}
static CS_UNUSED TkResult cs_parse(const char *text, TkTemplate **out, char *err, size_t errCap) { return cs_parse_ex(text, out, NULL, err, errCap); }

/* ------------------------------ 导出 ------------------------------ */
/* 输出目标：FILE（f 非空）或内存缓冲（f 为空）。生产代码不使用 tmpfile（Windows 上常因权限失败）。 */
typedef struct CsOut { FILE *f; char *buf; size_t len, cap; int oom; } CsOut;

static void cs_write(CsOut *o, const char *s, size_t n) {
    if (o->f) { fwrite(s, 1, n, o->f); return; }
    if (o->oom) return;
    if (o->len + n + 1 > o->cap) {
        size_t nc = o->cap ? o->cap : 256; char *nb;
        while (nc < o->len + n + 1) nc *= 2;
        nb = (char *)realloc(o->buf, nc);
        if (!nb) { o->oom = 1; return; }
        o->buf = nb; o->cap = nc;
    }
    memcpy(o->buf + o->len, s, n); o->len += n; o->buf[o->len] = '\0';
}
static void cs_puts(CsOut *o, const char *s) { cs_write(o, s, strlen(s)); }
static void cs_printf(CsOut *o, const char *fmt, ...) {
    char tmp[512]; va_list ap; int n;
    va_start(ap, fmt); n = vsnprintf(tmp, sizeof tmp, fmt, ap); va_end(ap);
    if (n > 0) cs_write(o, tmp, (size_t)n < sizeof tmp ? (size_t)n : sizeof tmp - 1);
}
static void cs_q(CsOut *o, const char *s) {
    cs_write(o, "\"", 1);
    for (; s && *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '\\' || ch == '"') { char b[2]; b[0] = '\\'; b[1] = (char)ch; cs_write(o, b, 2); }
        else if (ch == '\n') cs_puts(o, "\\n"); else if (ch == '\r') cs_puts(o, "\\r"); else if (ch == '\t') cs_puts(o, "\\t");
        else if (ch < 0x20 || ch == 0x7F) cs_printf(o, "\\x%02X", ch);
        else cs_write(o, (const char *)&ch, 1);
    }
    cs_write(o, "\"", 1);
}
static void cs_pmm(CsOut *o, const char *key, int32_t v) { char b[32]; cs_fmt_mm(v, b); cs_printf(o, " %s=%s", key, b); }

/* 导出第 index 个元素：一条语句，表格后面跟 colw / cell 行。 */
static CS_UNUSED void cs_dump_elem(const TkTemplate *t, int32_t index, CsOut *o) {
    TkElemDesc d; int32_t r, c2;
    if (tk_template_elem_at(t, index, &d) != TK_OK) return;
    switch (d.type) {
    case TK_ELEM_TEXT: case TK_ELEM_FIELD:
        cs_printf(o, "%s row=%d col=%d span=%d align=%s overflow=%s %s=", d.type == TK_ELEM_TEXT ? "text " : "field", (int)d.row, (int)d.col, (int)d.span,
                  CS_ALIGN[d.align], CS_OVER[d.overflow], d.type == TK_ELEM_TEXT ? "text" : "path");
        cs_q(o, d.text); cs_puts(o, " font="); cs_q(o, d.fontFace ? d.fontFace : ""); cs_pmm(o, "fh", d.fontHeight);
        cs_printf(o, " fw=%d color=%06X", (int)d.fontWeight, (unsigned)(d.color & 0xFFFFFFu));
        if (d.scale > 1) cs_printf(o, " scale=%d", (int)d.scale);                     /* 0.2.0 扩展键：仅非默认时输出 */
        if (d.vertical) { cs_puts(o, " vertical=1"); if (d.maxRows) cs_printf(o, " rows=%d", (int)d.maxRows); }
        if (d.flags & TK_ELEM_F_TEXT_TEMPLATE) cs_puts(o, " expand=1");
        cs_puts(o, "\n");
        break;
    case TK_ELEM_LINE:
        cs_puts(o, "line "); cs_pmm(o, "x0", d.rect.left); cs_pmm(o, "y0", d.rect.top); cs_pmm(o, "x1", d.rect.right); cs_pmm(o, "y1", d.rect.bottom);
        cs_pmm(o, "pen", d.penWidth); cs_printf(o, " color=%06X", (unsigned)(d.color & 0xFFFFFFu));
        if (d.vertical && d.rect.left == d.rect.right && d.rect.top == d.rect.bottom) cs_puts(o, " vertical=1");   /* 点线的非默认标志 */
        cs_puts(o, "\n");
        break;
    case TK_ELEM_TABLE:
        cs_puts(o, "table"); cs_pmm(o, "left", d.rect.left); cs_pmm(o, "top", d.rect.top); cs_pmm(o, "right", d.rect.right); cs_pmm(o, "bottom", d.rect.bottom);
        cs_printf(o, " rows=%d cols=%d", (int)d.rows, (int)d.cols); cs_pmm(o, "rowh", d.rowHeight); cs_pmm(o, "pen", d.gridPen);
        cs_printf(o, " header=%d repeat=%d align=%s font=", (int)d.headerRows, (int)d.repeatRows, CS_ALIGN[d.align]);
        cs_q(o, d.fontFace ? d.fontFace : ""); cs_pmm(o, "fh", d.fontHeight);
        cs_printf(o, " fw=%d color=%06X\n", (int)d.fontWeight, (unsigned)(d.color & 0xFFFFFFu));
        for (c2 = 0; c2 < d.cols; c2++) { TkUnit w = 0; tk_template_table_get_colwidth(t, d.id, c2, &w); if (w) { cs_printf(o, "colw index=%d", (int)c2); cs_pmm(o, "width", w); cs_puts(o, "\n"); } }
        for (r = 0; r < d.rows; r++) for (c2 = 0; c2 < d.cols; c2++) {
            const char *p = NULL; tk_template_table_get_cell(t, d.id, r, c2, &p);
            if (p) { cs_printf(o, "cell row=%d col=%d path=", (int)r, (int)c2); cs_q(o, p); cs_puts(o, "\n"); }
        }
        break;
    case TK_ELEM_IMAGE: {
        int32_t w = 0, h = 0, len = 0, k; const uint8_t *bits = NULL;
        tk_template_image_get(t, d.id, &w, &h, &bits, &len);
        cs_puts(o, "image"); cs_pmm(o, "left", d.rect.left); cs_pmm(o, "top", d.rect.top); cs_pmm(o, "right", d.rect.right); cs_pmm(o, "bottom", d.rect.bottom);
        cs_printf(o, " color=%06X", (unsigned)(d.color & 0xFFFFFFu));
        if (bits) { cs_printf(o, " w=%d h=%d hex=\"", (int)w, (int)h); for (k = 0; k < len; k++) cs_printf(o, "%02x", bits[k]); cs_puts(o, "\""); }
        cs_puts(o, "\n");
        break; }
    case TK_ELEM_REPORT: {                                     /* 0.6.0 */
        int32_t i, n;
        TkUnit pen = tk_report_pen(t, d.id);
        cs_puts(o, "report"); cs_pmm(o, "left", d.rect.left); cs_pmm(o, "top", d.rect.top);
        cs_pmm(o, "right", d.rect.right); cs_pmm(o, "bottom", d.rect.bottom);
        cs_printf(o, " pen=%d", (int)pen);
        cs_puts(o, "\n");
        n = tk_report_track_count(t, d.id);
        for (i = 0; i < n; i++) {
            TkUnit w = 0;
            tk_report_track_get_width(t, d.id, i, &w);
            cs_printf(o, "rtrack width="); { char b[32]; cs_fmt_mm(w, b); cs_puts(o, b); }
            cs_puts(o, "\n");
        }
        n = tk_report_row_count(t, d.id);
        for (i = 0; i < n; i++) {
            TkRRow row;
            tk_report_row_get(t, d.id, i, &row);
            cs_printf(o, "rrow role=%s height=", CS_ROLES[(int)row.role - 1]);
            { char b[32]; cs_fmt_mm(row.height, b); cs_puts(o, b); }
            if (row.role == TK_ROLE_GROUP_HEADER || row.role == TK_ROLE_GROUP_FOOTER)
                cs_printf(o, " level=%d", (int)row.groupLevel);
            cs_puts(o, "\n");
        }
        n = tk_report_cell_count(t, d.id);
        for (i = 0; i < n; i++) {
            TkRCell rc;
            if (tk_report_cell_at(t, d.id, i, &rc) != TK_OK) break;
            cs_printf(o, "rcell row=%d track=%d span=%d rowspan=%d align=%s overflow=%s text=",
                      (int)rc.row, (int)rc.track, (int)rc.colSpan, (int)rc.rowSpan,
                      CS_ALIGN[rc.align], CS_OVER[rc.overflow]);
            cs_q(o, rc.text ? rc.text : "");
            cs_puts(o, " font="); cs_q(o, rc.fontFace ? rc.fontFace : "");
            cs_pmm(o, "fh", rc.fontHeight);
            cs_printf(o, " fw=%d", (int)rc.fontWeight);
            if (rc.scale > 1) cs_printf(o, " scale=%d", (int)rc.scale);
            if (rc.color) cs_printf(o, " color=%06X", (unsigned)(rc.color & 0xFFFFFFu));
            if (rc.border) cs_printf(o, " border=%d", (int)rc.border);
            if (rc.borderPen) { cs_puts(o, " pen="); { char b[32]; cs_fmt_mm(rc.borderPen, b); cs_puts(o, b); } }
            cs_puts(o, "\n");
        }
        for (i = 0; i < TK_RGROUP_MAX; i++) {
            const char *g = tk_report_group(t, d.id, i);
            if (g && *g) { cs_printf(o, "rgroup level=%d path=", (int)i); cs_q(o, g); cs_puts(o, "\n"); }
        }
        break; }
    }
}

static CS_UNUSED void cs_dump_out(const TkTemplate *t, CsOut *o) {
    TkTemplateMeta m; int32_t i, n; char a[32], b[32];
    tk_template_get_meta(t, &m);
    cs_fmt_mm(m.paperW, a); cs_fmt_mm(m.paperH, b);
    cs_puts(o, "# cticket template script (generated by ctkt_tool dump). Units: mm.\n");
    cs_puts(o, "template name="); cs_q(o, m.name);
    cs_printf(o, " paper=%sx%s copies=%d cpi=%d lpi=%d", a, b, (int)m.copies, (int)m.grid.cpi, (int)m.grid.lpi);
    cs_fmt_mm(m.grid.originX, a); cs_fmt_mm(m.grid.originY, b); cs_printf(o, " origin=%s,%s font=", a, b);
    cs_q(o, m.defaultFont ? m.defaultFont : ""); cs_pmm(o, "fh", m.defaultFontHeight); cs_puts(o, "\n");
    for (i = 0; i < m.copies; i++) { const char *nm = tk_template_copy_name(t, i); if (nm) { cs_printf(o, "copy index=%d name=", (int)i); cs_q(o, nm); cs_puts(o, "\n"); } }
    n = tk_template_decl_count(t);
    for (i = 0; i < n; i++) { TkFieldDecl d; tk_template_decl_at(t, i, &d); cs_puts(o, "decl name="); cs_q(o, d.name); cs_puts(o, " sample="); cs_q(o, d.sample); cs_puts(o, " desc="); cs_q(o, d.desc);
        cs_puts(o, " fmt="); cs_q(o, d.fmt ? d.fmt : ""); cs_puts(o, "\n"); }
    n = tk_template_elem_count(t);
    for (i = 0; i < n; i++) cs_dump_elem(t, i, o);
}

static CS_UNUSED void cs_dump(const TkTemplate *t, FILE *f) { CsOut o; memset(&o, 0, sizeof o); o.f = f; cs_dump_out(t, &o); }
/* 导出为内存字符串（调用方 free）；内存不足返回 NULL。 */
static CS_UNUSED char *cs_dump_str(const TkTemplate *t) {
    CsOut o; memset(&o, 0, sizeof o); cs_dump_out(t, &o);
    if (o.oom) { free(o.buf); return NULL; }
    if (!o.buf) { o.buf = (char *)malloc(1); if (o.buf) o.buf[0] = '\0'; }
    return o.buf;
}
#endif
