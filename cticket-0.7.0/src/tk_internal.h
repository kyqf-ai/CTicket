/*
** tk_internal.h -- 库内部共享头（不对外发布；amalgamate 时内联进 cticket.c）
**
** 规则：
**  I1 本头不包含 <windows.h>。Win32 内部接口只用 void* / wchar_t。
**  I2 内部符号前缀 tkI_（跨文件）；文件私有函数一律 static 且以文件标签为前缀
**     (text_ fields_ tpl_ io_ lay_ dl_ ras_ prof_ wf_ wp_ wv_ wc_)，
**     因为合并后所有文件处于同一编译单元，重名会直接冲突。
**  I3 内部函数同样遵循 cticket.h 的 C1~C8 约定。
**  I4 模块依赖只允许自上而下（见 docs/ARCHITECTURE.md 的层次表），禁止反向 include。
*/
#ifndef TK_INTERNAL_H
#define TK_INTERNAL_H

/* MSVC：库刻意使用受检的标准 C 函数（长度均已校验），关闭 C4996 "不安全函数" 警告。
** 必须先于任何 CRT 头文件定义；合并单文件时由 amalgamate.py 在文件最开头写入同样的定义。 */
#if defined(_MSC_VER) && !defined(_CRT_SECURE_NO_WARNINGS)
#  define _CRT_SECURE_NO_WARNINGS 1
#endif

#include "cticket.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TK_UNUSED(x)  ((void)(x))
#define TK_MIN(a, b)  ((a) < (b) ? (a) : (b))
#define TK_MAX(a, b)  ((a) > (b) ? (a) : (b))

#ifndef CTICKET_MALLOC
#  define CTICKET_MALLOC(n)      malloc(n)
#  define CTICKET_CALLOC(n, m)   calloc((n), (m))
#  define CTICKET_REALLOC(p, n)  realloc((p), (n))
#  define CTICKET_FREE(p)        free(p)
#endif

/* 内部上限（超出返回 TK_E_LIMIT） */
#define TK_LIM_ELEMS      4096
#define TK_LIM_COPIES     16
#define TK_LIM_PATH       255      /* 字段路径最大字节数 */
#define TK_FORMAT_VERSION 3        /* 当前 .ctkt 版本（3：报表网格 RGRP 块 + 魔数 CTK3；读取兼容 CTKT v1/v2） */
#define TK_LIM_TABLE_ROWS 256
#define TK_LIM_TABLE_COLS 64
#define TK_LIM_CELLS      4096     /* 单表 rows*cols */
#define TK_LIM_STRING     (1 << 20)
#define TK_LIM_IMAGE_BYTES (4 << 20)
#define TK_LIM_R_TRACKS   256      /* 报表网格：列轨道上限 */
#define TK_LIM_R_ROWS     512      /* 报表网格：行模板上限 */
#define TK_LIM_R_CELLS    4096     /* 报表网格：单元格上限 */
#define TK_LIM_UNIT       1000000  /* 坐标/尺寸绝对值上限 10m；保证版面累加在 int32 内不溢出 */
#define TK_LIM_GRID       10000    /* 网格行号/列号/跨度上限 */
#define TK_LIM_ITEMS      1000000  /* 报表明细条数上限（防 "items[999999999]" 之类的脏下标） */

/* ===================== L0  tk_util.c ===================== */
void *tkI_malloc(size_t n);                 /* 失败返回 NULL，不 abort */
void *tkI_calloc(size_t n, size_t m);
void *tkI_realloc(void *p, size_t n);
void  tkI_free(void *p);
char *tkI_strdup(const char *s);            /* NULL -> 返回 ""的拷贝；失败 NULL */
char *tkI_strndup(const char *s, size_t n);
/* 增长一个动态数组：保证 *cap >= need，元素大小 esz。失败返回 TK_E_NOMEM，原数组不变。 */
TkResult tkI_grow(void **arr, int32_t *cap, int32_t need, size_t esz);

/* 文件路径一律按 UTF-8 解释（0.5.2 起）。Windows 上合法 UTF-8 转 UTF-16 后走宽字符 CRT（_wfopen 等），
** 与中文版系统的 ANSI 代码页无关；非法 UTF-8（老宿主传来的 ANSI 路径）退回 ANSI 接口，行为同 0.5.1。
** 其他平台直接转调标准 C 函数。 */
FILE *tkI_fopen(const char *path, const char *mode);
int   tkI_rename(const char *from, const char *to);   /* 0 成功，与 rename() 同 */
int   tkI_remove(const char *path);                   /* 0 成功，与 remove() 同 */
/* 用 tmp 覆盖 path，0 成功。任何失败都保证 path 的原内容不丢（最坏情况留在 path.bak~）。 */
int   tkI_replace(const char *tmp, const char *path);
/* 严格 UTF-8 -> UTF-16 码元。out 为 NULL 时只计数。返回码元个数（不含结尾 0）；非法序列（含过长编码、
** 代理区、超过 U+10FFFF）或 cap 不足返回 -1。所有平台可用，便于在 Linux 上测试 Windows 路径转换。 */
int   tkI_utf8_to_utf16(const char *s, uint16_t *out, int cap);

/* ===================== L1  tk_text.c =====================
** 职责：UTF-8 解码、字符格数（半角1/全角2）、按格数裁剪与对齐。
** 边界：不查字体、不碰 GDI、不分配 TkOp。 */
uint32_t tkI_utf8_decode(const char *s, const char *end, int32_t *adv); /* 非法序列 -> U+FFFD，adv>=1 */
int32_t  tkI_cp_cells(uint32_t cp);                                     /* 1 或 2 (CJK/全角=2) */
int32_t  tkI_text_cells(const char *s, size_t len);                     /* 总格数 */

typedef struct TkFit {
    char   *utf8;          /* 结果文本（已裁剪，不含左侧对齐空格），归调用方 */
    int32_t usedCells;     /* utf8 实际占格 */
    int32_t padCells;      /* 对齐产生的左侧偏移格数 */
    int32_t needCells;     /* 原文所需格数（SHRINK 时供布局器算缩放比） */
    int32_t truncated;     /* CLIP 时 原文格数 > 实际占格 */
} TkFit;
/* CLIP：超出 span 则按字符边界截断，全角字符放不下时宁少不多。
** SHRINK：不截断，utf8=原文，usedCells=min(need,span)，由布局器缩小字体。 */
TkResult tkI_text_fit(const char *s, int32_t spanCells, TkAlign align, TkOverflow ov, TkFit *out);
void     tkI_fit_free(TkFit *f);

/* ===================== L1  tk_fields.c =====================
** 职责：字段表存取、路径规范化、"[]"->"[idx]" 替换。
** 边界：不认识模板、不认识布局。 */
struct TkFieldEntry { char *path; char *value; };
/* 0.6.1：字段表加了有序视图（order = 按 path strcmp 升序的下标数组，惰性构建）。
** 背景：报表的字段集是 行数×列数（1 万条 × 15 列 = 15 万项），聚合/分组键每条明细
** 查一次字段，线性扫描让总代价随 N² 增长（1 万条 3 秒，5 万条分钟级）。
** 查找 = 已索引部分二分 + 未索引尾段线性；尾段超过 TK_FIELDS_MERGE_AT 时
** 尾段排序后与已索引部分归并（归并 O(N)，不需要整体重排，保证追加阶段不退化）。
** 字段数 < TK_FIELDS_MERGE_AT 的表（磅单场景 <200）永远不建索引，行为同旧版。 */
#define TK_FIELDS_MERGE_AT 256
/* 连续 8 次查找没有追加：视为填充已结束（进入排版/聚合阶段），把尾段并入索引。 */
#define TK_FIELDS_SEAL_GETS 8
struct TkFieldSet   { struct TkFieldEntry *items; int32_t count, cap;
                      int32_t *order; int32_t indexed; int32_t orderCap;
                      int32_t getsSinceAppend; };
/* 把 "items[].name" 中的 "[]" 替换为 "[idx]" 写入 out；缓冲不足返回 TK_E_LIMIT。 */
TkResult tkI_path_bind(const char *tmplPath, int32_t idx, char *out, size_t outSize);
/* 若 path 含 "[]" 返回 group 名长度（如 "items[].x" -> 5），否则 0。供布局器识别明细绑定。 */
size_t   tkI_path_group(const char *path, char *groupOut, size_t groupSize);

/* ===================== L1  tk_displaylist.c =====================
** 职责：显示列表容器；深拷贝 TkOp 中的字符串/位图；dump。
** 边界：不做任何布局或绘制决策。 */
struct TkDisplayList { TkUnit paperW, paperH; TkOp *ops; int32_t count, cap; };
TkResult tkI_dl_new(TkUnit paperW, TkUnit paperH, TkDisplayList **out);
/* 深拷贝 op->utf8 / fontFace / bits（bits 长度 = TK_STRIDE_1BPP(imgW)*imgH）。 */
TkResult tkI_dl_push(TkDisplayList *dl, const TkOp *op);

/* 深拷贝一个显示列表（含全部字符串/位图）。tked_render 报表首页用（0.6.0）。 */
TkResult tkI_dl_clone(const TkDisplayList *src, TkDisplayList **out);

/* ===================== L1  tk_profile.c =====================
** 职责：TkPrinterProfile 的默认值与 INI 读写。边界：纯 C，不碰打印机。 */

/* ===================== L2  tk_template.c =====================
** 职责：模板内存模型、元素增删改移、网格换算、字段字典。
** 边界：不读写文件、不布局、不渲染。tk_io.c 只能经公开 tk_template_* API 访问它。 */
typedef struct TkElem {
    TkElemType type;  int32_t id;
    char *text, *fontFace;
    TkUnit fontHeight;  int32_t fontWeight;  TkAlign align;  uint32_t color;
    int32_t row, col, span;  TkOverflow overflow;
    TkRect rect;
    TkUnit penWidth;  int32_t vertical;
    int32_t rows, cols;  TkUnit rowHeight, gridPen;  int32_t headerRows, repeatRows;
    TkUnit *colWidths;       /* cols 个，0=等分；仅 TABLE */
    char  **cells;           /* rows*cols，NULL 项=未绑定；仅 TABLE */
    int32_t imgW, imgH;  uint8_t *bits;  int32_t bitsLen;  /* 仅 IMAGE */
    int32_t scale, maxRows;  uint32_t flags;               /* 仅 TEXT/FIELD（0.2.0）；竖排标志复用 vertical */
    struct TkReport *report;                               /* 仅 TK_ELEM_REPORT（0.6.0） */
} TkElem;

struct TkTemplate {
    uint16_t version;                 /* 内存模型版本，=当前写入的文件版本 */
    char *name, *defaultFont;
    TkUnit paperW, paperH, defaultFontHeight;
    int32_t copies;
    TkGridSpec grid;
    char **copyNames;  int32_t copyNameCap;      /* 长度 = copies，元素可为 NULL */
    TkElem *elems;  int32_t elemCount, elemCap;
    int32_t nextId;
    TkFieldDecl *decls;  int32_t declCount, declCap;   /* 字符串归模板所有 */
};

/* ===================== L3  tk_layout.c =====================
** 职责：模板+字段 -> 显示列表（纯函数）。唯一做版面决策的地方。
** 依赖：template(读内部结构)、fields、text、displaylist。
** 边界：不含任何字体/GDI/像素概念；不做文件 IO。 */

/* ===================== L3  tk_io.c =====================
** 职责：.ctkt 分块读写（TLV）。
** 依赖：只用公开 tk_template_* API 构建/读取模板，不访问 struct TkTemplate。 */

/* ===================== L2  tk_report.c =====================
** 职责：报表网格模型（TK_ELEM_REPORT 的附属数据）：轨道/行/单元格增删改查、
**       合并拆分、分组路径、克隆与释放。TkRowRole/TkRRow/TkRCell 公开类型在 cticket.h。
** 边界：不读写文件、不布局、不解析字段值。 */
#define TK_RGROUP_MAXI TK_RGROUP_MAX
typedef struct TkRCellRec {
    int32_t row, track, rowSpan, colSpan;
    char *text, *fontFace;
    TkUnit fontHeight;
    int32_t fontWeight, scale;
    TkAlign align;
    TkOverflow overflow;
    uint32_t color, border;
    TkUnit borderPen;
} TkRCellRec;

typedef struct TkRRowRec {
    TkRowRole role;
    TkUnit height;          /* 0=按 1 行网格行高 */
    int32_t groupLevel;    /* 仅 GROUP_HEADER/GROUP_FOOTER：0..TK_RGROUP_MAX-1 */
} TkRRowRec;

typedef struct TkReport {
    TkUnit     *trackW;  int32_t trackCount, trackCap;
    TkRRowRec  *rows;    int32_t rowCount, rowCap;
    TkRCellRec *cells;   int32_t cellCount, cellCap;   /* 按 (row,track) 升序 */
    char       *groupBy[TK_RGROUP_MAX];               /* NULL=未设置 */
    TkUnit     pen;                                  /* 默认边框笔宽，0=0.2mm */
} TkReport;

void     tkI_report_free(TkReport *rep);              /* NULL 安全；释放全部字符串 */
TkResult tkI_report_clone(TkReport **out, const TkReport *src);   /* 深拷贝 */
/* 模板里是否还能再加一个报表元素（除 exceptId 外没有其它 TK_ELEM_REPORT）；
tk_template.c 的 elem_add 用它强制“每模板至多一个报表” */
int      tkI_report_unique_ok(const TkTemplate *t, int32_t exceptId);

/* 报表引擎的页容器：pages[0..count) 各自独立（渲染顺序已定，无共享指针） */
struct TkReportPages { TkDisplayList **pages; int32_t count; };

/* ===================== L2  tk_raster.c =====================
** 职责：显示列表 -> 1bpp 位图。线/矩形/位图缩放自实现，文字走 TkGlyphRasterizer 回调。
** 边界：不含 GDI；不知道打印机。 */
TkResult tkI_bitmap_new(int32_t w, int32_t h, int32_t dpiX, int32_t dpiY, TkBitmap **out); /* 全白 */
void     tkI_bmp_fill_rect(TkBitmap *bm, int32_t x, int32_t y, int32_t w, int32_t h);      /* 置黑，自动裁剪 */
/* 轴向线段 -> 填充矩形(含方头延伸)。水平/垂直返回 1 并填 x,y,w,h；斜线返回 0。
** 光栅器与 GDI 文本打印共用，保证两种输出的线位置逐像素一致。 */
int      tkI_line_box(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t thick,
                      int32_t *x, int32_t *y, int32_t *w, int32_t *h);
void     tkI_bmp_line(TkBitmap *bm, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t thick);
/* 最近邻缩放，源像素=1 则目标置黑。src 为 1bpp，stride 自定。 */
void     tkI_bmp_blit_scaled(TkBitmap *dst, int32_t dx, int32_t dy, int32_t dw, int32_t dh,
                             const uint8_t *src, int32_t sw, int32_t sh, int32_t sstride);
/* 把源位图中的黑点 OR 到目标 (dx,dy)；供字形回调使用。 */
void     tkI_bmp_or(TkBitmap *dst, int32_t dx, int32_t dy,
                    const uint8_t *src, int32_t sw, int32_t sh, int32_t sstride);

#ifndef CTICKET_OMIT_WIN32
/* ===================== L1  tk_win_common.c =====================
** 职责：Win32 辅助：UTF-8<->UTF-16/ANSI 转换、1bpp DIB 头构造、GDI 对象计数(调试)。
** 边界：不含业务逻辑。 */
wchar_t *tkI_w_from_utf8(const char *s);                 /* 归调用方，tkI_free */
char    *tkI_w_to_utf8(const wchar_t *w);
char    *tkI_w_utf8_to_acp(const char *s);               /* 文本模式送打印机的 ANSI/GBK */
#define TKI_DIBINFO_SIZE 48                              /* BITMAPINFOHEADER(40)+2*RGBQUAD(8) */
/* 与 BITMAPINFOHEADER + RGBQUAD[2] 二进制布局一致的纯 C 定义（保持本头不含 windows.h）。
** 使用处转换：(const BITMAPINFO *)&bi */
typedef struct TkiDibInfo {
    uint32_t biSize;  int32_t biWidth, biHeight;  uint16_t biPlanes, biBitCount;
    uint32_t biCompression, biSizeImage;  int32_t biXPelsPerMeter, biYPelsPerMeter;
    uint32_t biClrUsed, biClrImportant;
    uint8_t  pal[8];                                      /* 2 x RGBQUAD(B,G,R,0)：[0]=白 [1]=黑 */
} TkiDibInfo;
/* 在 buf(>=48 字节) 内构造自上而下 1bpp DIB 头，调色板 [0]=白 [1]=黑，对应 TkBitmap 的 1=黑。 */
void     tkI_w_dibinfo(const TkBitmap *bm, void *buf);

int      tkI_w_gdi_count(void);                          /* 当前进程 GDI 对象数（泄漏检测用） */

/* tk_win_font.c / tk_win_print.c / tk_win_preview.c 无内部对外接口。 */
#endif

#endif /* TK_INTERNAL_H */
