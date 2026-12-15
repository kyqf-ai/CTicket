/* live_core.h -- “实时预览”的可移植核心：监视脚本与数据文件、去抖、解析、出错时保留上一次正确的模板、
** 把预览窗口里的点击翻译成人能读的说明（元素语句 + 脚本行号 + 位置 + 表格单元格绑定）。
** 不含任何窗口代码，所以能在没有 Windows 的机器上完整测试（tests/test_live.c）。
**
** 流程：
**   live_open(&s, "x.ctks", "data.txt", 1);            // 首次加载（脚本暂时有错也行，之后会继续监视）
**   定时器里:  r = live_poll(&s);                      // 0 无变化；1 重新加载成功；2 状态变化（出错）
**              if (r == 1) 把 s.tpl / s.fields 交给预览窗口
**   点击预览:  tk_hit_test(s.tpl,…) -> live_describe(&s, &hit, buf, sizeof buf)
**
** 去抖：编辑器保存常常分几次写文件，所以“文件签名(大小+修改时间)变化后，连续两次轮询保持一致”才重新加载。
** 出错：解析失败时保留上一次成功的 tpl/fields，只更新 status（含行号）；同一份损坏的文件不会反复重试。
** 生命周期：被替换下来的旧模板/字段延后一代释放（retired*），宿主在同一个定时器回调里把新对象交给预览窗口，
**           不会出现悬空指针。 */
#ifndef LIVE_CORE_H
#define LIVE_CORE_H
#include <sys/types.h>
#include <sys/stat.h>
#include "ctkt_script.h"

#ifdef _MSC_VER
#  define LIVE_STAT_T struct _stat
#  define live_stat_fn _stat
#else
#  define LIVE_STAT_T struct stat
#  define live_stat_fn stat
#endif

typedef struct LiveStamp { int ok; long long size, mtime; } LiveStamp;

typedef struct LiveSession {
    char scriptPath[512], dataPath[512];
    TkTemplate *tpl, *retiredTpl;
    TkFieldSet *fields, *retiredFields;
    TkLayoutOptions opt;
    CsLineMap map;
    char status[640];
    int hasError, generation;
    LiveStamp applied[2], pending[2];
    int hasPending;
} LiveSession;

static void live_stamp(const char *path, LiveStamp *s) {
    LIVE_STAT_T st;
    memset(s, 0, sizeof *s);
    if (live_stat_fn(path, &st) == 0) { s->ok = 1; s->size = (long long)st.st_size; s->mtime = (long long)st.st_mtime; }
}
static int live_same(const LiveStamp *a, const LiveStamp *b) {
    int i;
    for (i = 0; i < 2; i++) if (a[i].ok != b[i].ok || a[i].size != b[i].size || a[i].mtime != b[i].mtime) return 0;
    return 1;
}
static void live_stamps(const LiveSession *s, LiveStamp out[2]) { live_stamp(s->scriptPath, &out[0]); live_stamp(s->dataPath, &out[1]); }

static char *live_read(const char *path) {
    FILE *f = fopen(path, "rb"); long n; char *b;
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0 || (n = ftell(f)) < 0 || n > (32L << 20) || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    b = (char *)malloc((size_t)n + 1);
    if (!b) { fclose(f); return NULL; }
    if (fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); fclose(f); return NULL; }
    b[n] = '\0'; fclose(f);
    return b;
}
static void live_set_status(LiveSession *s, int err, const char *fmt, const char *a) {
    char tmp[560];
    sprintf(tmp, fmt, a ? a : "");
    strncpy(s->status, tmp, sizeof s->status - 1); s->status[sizeof s->status - 1] = '\0';
    s->hasError = err;
}

/* 读取并解析脚本与数据；成功则替换 tpl/fields（旧的延后释放）并返回 1，失败保留旧的并返回 0。 */
static int live_reload(LiveSession *s) {
    char *text = live_read(s->scriptPath), err[300];
    TkTemplate *t = NULL; TkFieldSet *f = NULL; CsLineMap m; TkResult r;
    if (!text) { live_set_status(s, 1, "脚本错误: 无法读取脚本文件 %s", s->scriptPath); return 0; }
    r = cs_parse_ex(text, &t, &m, err, sizeof err);
    free(text);
    if (r != TK_OK) { live_set_status(s, 1, "脚本错误: %s", err[0] ? err : tk_strerror(r)); return 0; }
    {   /* 数据文件：复用 example_util.h 的格式 */
        char *d = live_read(s->dataPath); char *line, *next;
        if (!d) { tk_template_free(t); cs_map_free(&m); live_set_status(s, 1, "数据错误: 无法读取数据文件 %s", s->dataPath); return 0; }
        if (tk_fields_new(&f) != TK_OK) { free(d); tk_template_free(t); cs_map_free(&m); live_set_status(s, 1, "内存不足%s", ""); return 0; }
        line = d;
        if ((unsigned char)line[0] == 0xEF && (unsigned char)line[1] == 0xBB && (unsigned char)line[2] == 0xBF) line += 3;
        for (; line && *line; line = next) {
            char *eq, *e;
            next = strchr(line, '\n');
            if (next) *next++ = '\0';
            e = line + strlen(line); while (e > line && (e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t')) *--e = '\0';
            if (!*line || *line == '#') continue;
            eq = strchr(line, '=');
            if (!eq) continue;
            *eq = '\0';
            tk_fields_set(f, line, eq + 1);                    /* 非法键名：忽略，不影响其它行 */
        }
        free(d);
    }
    tk_template_free(s->retiredTpl); tk_fields_free(s->retiredFields);       /* 再早一代的对象此时才释放 */
    s->retiredTpl = s->tpl; s->retiredFields = s->fields;
    s->tpl = t; s->fields = f;
    cs_map_free(&s->map); s->map = m;
    if (s->opt.copyIndex > 0) { TkTemplateMeta mm; tk_template_get_meta(t, &mm); if (s->opt.copyIndex > mm.copies) s->opt.copyIndex = mm.copies; }
    s->generation++;
    { char n[64]; sprintf(n, "%d", (int)tk_template_elem_count(t)); live_set_status(s, 0, "已刷新：%s 个元素", n); }
    return 1;
}

static TkResult live_open(LiveSession *s, const char *script, const char *data, int copyIndex) {
    if (!s || !script || !data || strlen(script) >= sizeof s->scriptPath || strlen(data) >= sizeof s->dataPath) return TK_E_INVALID_ARG;
    memset(s, 0, sizeof *s);
    strcpy(s->scriptPath, script); strcpy(s->dataPath, data);
    s->opt.copyIndex = copyIndex > 0 ? copyIndex : 1; s->opt.pageNo = 1;
    live_stamps(s, s->applied);
    live_reload(s);                                            /* 首次失败也没关系：继续监视，文件修好后自动加载 */
    return TK_OK;
}

/* 0=无变化（含等待去抖）；1=重新加载成功，宿主应把 s->tpl / s->fields 交给预览；2=出错，仅 status 变化。 */
static int live_poll(LiveSession *s) {
    LiveStamp cur[2];
    live_stamps(s, cur);
    if (live_same(cur, s->applied)) { s->hasPending = 0; return 0; }
    if (!s->hasPending || !live_same(cur, s->pending)) { memcpy(s->pending, cur, sizeof cur); s->hasPending = 1; return 0; }
    memcpy(s->applied, cur, sizeof cur); s->hasPending = 0;
    return live_reload(s) ? 1 : 2;
}
/* 立即重新加载（F5）。返回值同 live_poll。 */
static int live_force(LiveSession *s) { LiveStamp cur[2]; live_stamps(s, cur); memcpy(s->applied, cur, sizeof cur); s->hasPending = 0; return live_reload(s) ? 1 : 2; }
/* 切换联序号（夹紧到 [1, 联数]）；变化返回 1。 */
static int live_set_copy(LiveSession *s, int idx) {
    int max = 1, old = s->opt.copyIndex;
    if (s->tpl) { TkTemplateMeta m; tk_template_get_meta(s->tpl, &m); max = m.copies; }
    if (idx < 1) idx = 1;
    if (idx > max) idx = max;
    s->opt.copyIndex = idx;
    return idx != old;
}
static void live_free(LiveSession *s) {
    tk_template_free(s->tpl); tk_template_free(s->retiredTpl); tk_fields_free(s->fields); tk_fields_free(s->retiredFields);
    cs_map_free(&s->map); memset(s, 0, sizeof *s);
}

/* 把一次点击翻译成两行说明：
**   #7  field row=3 col=8 span=20 …            （该元素在脚本里的语句，表格只取第一行）
**   脚本第 23 行 | x=20.32mm y=12.70mm | 网格 行3 列8 | 单元格(行1,列0) 绑定 "items[].name"          */
static void live_describe(const LiveSession *s, const TkHit *h, char *buf, size_t cap) {
    char px[32], py[32], line1[400], pos[200]; int32_t idx;
    cs_fmt_mm(h->x, px); cs_fmt_mm(h->y, py);
    line1[0] = '\0';
    sprintf(pos, "x=%smm y=%smm | 网格 行%d 列%d%s", px, py, (int)h->row, (int)h->col, h->onPage ? "" : " | 纸张之外");
    if (!s->tpl || h->elemId == 0 || tk_template_elem_find(s->tpl, h->elemId, &idx) != TK_OK) {
        snprintf(buf, cap, "空白处\n%s", pos);
        return;
    }
    {
        CsOut o; char *nl; memset(&o, 0, sizeof o);
        cs_dump_elem(s->tpl, idx, &o);
        if (o.buf) { nl = strchr(o.buf, '\n'); if (nl) *nl = '\0'; strncpy(line1, o.buf, sizeof line1 - 1); line1[sizeof line1 - 1] = '\0'; }
        free(o.buf);
    }
    {
        int ln = cs_map_line(&s->map, h->elemId); char where[40], cell[300];
        if (ln > 0) sprintf(where, "脚本第 %d 行", ln); else strcpy(where, "（无脚本行号）");
        cell[0] = '\0';
        if (h->cellRow >= 0 && h->cellCol >= 0) {
            const char *p = NULL; tk_template_table_get_cell(s->tpl, h->elemId, h->cellRow, h->cellCol, &p);
            if (p) sprintf(cell, " | 单元格(行%d,列%d) 绑定 \"%.200s\"", (int)h->cellRow, (int)h->cellCol, p);
            else sprintf(cell, " | 单元格(行%d,列%d) 未绑定", (int)h->cellRow, (int)h->cellCol);
        }
        snprintf(buf, cap, "#%d  %s\n%s | %s%s", (int)h->elemId, line1, where, pos, cell);
    }
}
#endif
