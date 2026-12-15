/*
** cticket.h -- 针式多联票据库 公开头文件（唯一对外头文件）
**
** 本头文件不包含 <windows.h>：窗口/设备句柄一律用 void* 表示。
** Win32 相关函数(前缀 tkw_)仅在 !CTICKET_OMIT_WIN32 时声明。
**
** ======================= 全局调用约定（所有 API 必须遵守）=======================
** C1 返回值   所有可失败函数返回 TkResult；产出对象/数据一律通过 out 参数。
**             失败时 out 参数被置为 NULL / 0，调用方无需释放。
** C2 参数顺序 输入(const) -> 选项(可为 NULL) -> 输出(out)。
** C3 所有权   名为 *_new / *_load / tk_layout / tk_raster_render / *_dump 产出的对象
**             归调用方，用配对的 *_free (字符串用 tk_free) 释放。
**             名为 *_get / *_at / *_cell 返回的 const 指针是"借用"，
**             在下一次修改同一对象前有效，调用方不得释放、不得保存。
**             所有"set / add / update"类函数拷贝入参，调用方保留自己的内存。
** C4 字符串   UTF-8、NUL 结尾。输入 NULL 视为空串（除非注明）。
** C5 单位     长度一律 TkUnit = 0.01mm 的 int32；字符网格用 (row,col,span) 整数；
**             像素只出现在 TkBitmap 与 dpi 相关接口里。
** C6 位图     1bpp，高位在前，行首对齐 4 字节，自上而下，1=黑。
** C7 线程     无全局可变状态。同一对象不可并发修改；只读对象可并发读。
**             tkw_preview_* 只能在创建窗口的线程调用。
** C8 选项结构 可为 NULL（取默认值）；调用方先 memset 为 0 再填写。
** C9 下标基准 除页号和联序号外，一切下标 / 行列号 / 轨道号都从 0 起：
**             从 1 起的只有：页号（tk_report_pages_at、tkw_preview_set_page、{page.no}）与
**             TkLayoutOptions.copyIndex（注入 copy.index）。注意 tk_template_set_copy_name /
**             tk_template_copy_name 的 copyIdx 是 0 起（对应第几联），与 copyIndex 差 1。
** C10 失败值  *_count 在对象或 id 无效时返回 0；返回借用指针的 *_get / *_at / *_group /
**             *_copy_name / tk_dl_op 在无效时返回 NULL。二者都不区分"没有"与"无效"，
**             需要区分时改用返回 TkResult 的函数（如 tk_report_row_get 的 TK_E_NOTFOUND / TK_E_RANGE）。
** C11 布尔值  接口里的"是/否"一律用 int：入参非 0 即真，返回值只会是 0 或 1。
**             选项位标志用 uint32_t，结构体里的开关字段用 int32_t。
** C12 命名    tk_<对象>_<动作>：核心；tked_：编辑器；tkw_：Win32 后端（仅 !CTICKET_OMIT_WIN32）；
**             tkI_：内部符号，不属于公开接口，不保证稳定。
**             C2 补充：附加的统计输出（TkLayoutInfo / TkReportInfo / TkPrintReport / TkFrfReport）
**             排在主输出之后，且都可为 NULL。
**
** ======================= 接口分区索引（按出现顺序） =======================
**  1 基础类型与通用工具    TkResult TkUnit TkRect  tk_version tk_strerror tk_free
**  2 字段表               tk_fields_*
**  3 模板模型             tk_template_* tk_grid_*             元素/表格/图片/字段字典
**  4 报表网格模型         tk_report_*（track/row/cell/merge/group/pen/copy）
**  5 模板文件 .ctkt       tk_template_load/save(+_mem)
**  6 显示列表与单页布局   tk_dl_*  tk_layout
**  7 报表布局             tk_report_layout  tk_report_pages_*
**  8 命中测试与校验       tk_elem_bounds tk_hit_test tk_validate
**  9 光栅器               tk_raster_render tk_bitmap_free tk_mm_to_px
** 10 打印机配置           tk_profile_*
** 11 FastReport 导入      tk_import_frf
** 12 可视化编辑器核心     tked_*
** 13 Win32 后端           tkw_*（字形 / 打印 / 预览）
** ===================================================================================
*/
#ifndef CTICKET_H
#define CTICKET_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CTICKET_VERSION        "0.7.0"
#define CTICKET_VERSION_NUMBER 7000      /* major*1000000 + minor*1000 + patch */

/* CTICKET_STATIC 仅用于"单编译单元"用法：把 dist/cticket.c 直接 #include 进自己的 .c，
** 让所有符号成为 static，避免与同名符号冲突。链接静态库/动态库时不要定义它；
** 静态库的公开符号仍然是 extern，动态库在 Windows 上用 CTICKET_DLL / CTICKET_DLL_BUILD。 */
#if defined(CTICKET_STATIC)
#  define CTICKET_API static
#elif defined(CTICKET_DLL_BUILD) && defined(_WIN32)
#  define CTICKET_API __declspec(dllexport)
#elif defined(CTICKET_DLL) && defined(_WIN32)
#  define CTICKET_API __declspec(dllimport)
#elif defined(__GNUC__) && !defined(_WIN32)
#  define CTICKET_API extern __attribute__((visibility("default")))
#else
#  define CTICKET_API extern
#endif

/* ============================== 1. 基础类型与通用工具 ============================== */

typedef int32_t TkUnit;                  /* 0.01mm */
#define TK_MM(x)            ((TkUnit)((x) * 100))
#define TK_STRIDE_1BPP(w)   ((((w) + 31) / 32) * 4)

typedef struct TkRect { TkUnit left, top, right, bottom; } TkRect;

typedef enum TkResult {
    TK_OK = 0,
    TK_E_INVALID_ARG,   /* 空指针、枚举越界、负尺寸 */
    TK_E_NOMEM,
    TK_E_IO,            /* 文件读写失败 */
    TK_E_FORMAT,        /* 文件内容损坏 */
    TK_E_VERSION,       /* 文件版本高于本库（可只读打开时用 flags 区分） */
    TK_E_NOTFOUND,      /* id / 字段 / 打印机 不存在 */
    TK_E_RANGE,         /* 下标越界 */
    TK_E_LIMIT,         /* 超过内部上限 */
    TK_E_PLATFORM,      /* 当前平台/构建不支持 */
    TK_E_PRINTER,       /* 打印机/驱动错误 */
    TK_E_PAPER,         /* 纸张尺寸无法满足 */
    TK_E_CANCELLED,     /* 用户取消 */
    TK_E_NOTIMPL,       /* 骨架阶段占位 */
    TK_E_TRUNCATED      /* 0.2.0：有文本/数值放不下被截断，且调用方未允许截断（见 TK_PRINT_ALLOW_TRUNCATE） */
} TkResult;

typedef enum TkElemType {
    TK_ELEM_TEXT = 1, TK_ELEM_FIELD, TK_ELEM_LINE, TK_ELEM_TABLE, TK_ELEM_IMAGE,
    TK_ELEM_REPORT     /* 0.6.0：报表网格（带 Band 报表导入/多页打印）。每模板至多 1 个；
                       ** 附属数据（轨道/行/单元格）经 tk_report_* 读写（见第 4、7 节） */
} TkElemType;

typedef enum TkAlign    { TK_ALIGN_LEFT = 0, TK_ALIGN_CENTER = 1, TK_ALIGN_RIGHT = 2 } TkAlign;
typedef enum TkOverflow { TK_OVERFLOW_CLIP = 0, TK_OVERFLOW_SHRINK = 1 } TkOverflow;
typedef enum TkCpi      { TK_CPI_10 = 10, TK_CPI_12 = 12, TK_CPI_17 = 17 } TkCpi;
typedef enum TkLpi      { TK_LPI_6 = 6,  TK_LPI_8 = 8 } TkLpi;

/* 通用工具 */
CTICKET_API const char *tk_version(void);
CTICKET_API int32_t     tk_version_number(void);   /* 与 CTICKET_VERSION_NUMBER 相同，便于运行时比较 */
CTICKET_API const char *tk_strerror(TkResult r);
CTICKET_API void        tk_free(void *p);        /* 释放本库返回的 char* / 缓冲 */

/* ============================== 2. 字段表 ============================== */
/*
** 字段路径语法：  name | group[idx].name | group[idx]
** 例：customer、items[0].qty、copy.name。
** 模板里表格明细列写作 "items[].name"（空括号 = 当前明细行），
** 由布局器在展开时替换为具体下标，字段表本身只存具体路径。
*/
typedef struct TkFieldSet TkFieldSet;

CTICKET_API TkResult    tk_fields_new(TkFieldSet **out);
CTICKET_API void        tk_fields_free(TkFieldSet *fs);
/* path 不存在则追加，存在则覆盖。value NULL 视为 ""。 */
CTICKET_API TkResult    tk_fields_set(TkFieldSet *fs, const char *path, const char *value);
CTICKET_API TkResult    tk_fields_set_indexed(TkFieldSet *fs, const char *group,
                                              int32_t idx, const char *name, const char *value);
/* 借用指针；未找到返回 NULL。 */
CTICKET_API const char *tk_fields_get(const TkFieldSet *fs, const char *path);
/* group 下已有的最大下标+1；无则 0。 */
CTICKET_API int32_t     tk_fields_count_indexed(const TkFieldSet *fs, const char *group);

/* ============================== 3. 模板模型 ============================== */
/*
** TkTemplate 是不透明对象。外部通过 TkElemDesc（值拷贝）读写元素，
** 内部存储布局不对外承诺。元素有稳定 id（>0，新建时分配，删除后不复用）。
*/
typedef struct TkTemplate TkTemplate;

typedef struct TkGridSpec {
    TkUnit originX, originY;     /* 网格左上角 */
    TkCpi  cpi;                  /* 字宽 = 2540/cpi，由库推导，不自由填写 */
    TkLpi  lpi;                  /* 行高 = 2540/lpi */
} TkGridSpec;

/* 网格 -> 毫米。逐格取整误差不累积（用 row*2540/lpi 而非 row*取整后行高）。 */
CTICKET_API TkUnit tk_grid_x(const TkGridSpec *g, int32_t col);
CTICKET_API TkUnit tk_grid_y(const TkGridSpec *g, int32_t row);
CTICKET_API TkUnit tk_grid_cell_w(const TkGridSpec *g);   /* 供字形光栅化用的单格宽 */
CTICKET_API TkUnit tk_grid_cell_h(const TkGridSpec *g);
/* 反查：毫米坐标 -> 所在的列/行（满足 tk_grid_x(col) <= x < tk_grid_x(col+1)）。点在网格原点左/上方时为负值。 */
CTICKET_API int32_t tk_grid_col_at(const TkGridSpec *g, TkUnit x);
CTICKET_API int32_t tk_grid_row_at(const TkGridSpec *g, TkUnit y);

typedef struct TkTemplateMeta {
    const char *name;
    TkUnit      paperW, paperH;       /* 单联纸张尺寸 */
    int32_t     copies;               /* 联数，>=1 */
    TkGridSpec  grid;
    const char *defaultFont;          /* 元素未指定字体时使用，NULL=系统默认 */
    TkUnit      defaultFontHeight;    /* 0=按行高推导 */
} TkTemplateMeta;

/* 元素的值拷贝视图。add/update 时字符串被拷贝；get 时字符串为借用。 */
typedef struct TkElemDesc {
    TkElemType type;                  /* update 时不可改变 */
    int32_t    id;                    /* add：忽略；at/find：输出 */
    const char *text;                 /* TEXT=静态文本（设置 TK_ELEM_F_TEXT_TEMPLATE 后可含 {路径} 占位）；FIELD=字段路径 */
    const char *fontFace;             /* NULL=模板默认 */
    TkUnit     fontHeight;            /* 0=模板默认 */
    int32_t    fontWeight;            /* 400/700 */
    TkAlign    align;
    uint32_t   color;                 /* 0xRRGGBB，亮度<128 视为黑 */
    /* 网格层：TEXT / FIELD */
    int32_t    row, col, span;
    TkOverflow overflow;
    /* 图形层：LINE / TABLE / IMAGE */
    TkRect     rect;
    /* LINE */
    TkUnit     penWidth;
    int32_t    vertical;              /* LINE：1=竖线；TEXT/FIELD(0.2.0)：1=竖排，每个字符占一行 */
    /* TABLE（列宽与单元格绑定用专门函数设置） */
    int32_t    rows, cols;
    TkUnit     rowHeight, gridPen;
    int32_t    headerRows;            /* 前 N 行为表头，不参与明细展开 */
    int32_t    repeatRows;            /* 0=普通表；>0=明细区行数 */
    /* IMAGE（位图数据用 tk_template_image_set 设置） */
    int32_t    imgW, imgH;
    /* 0.2.0 扩展（只在末尾追加：旧代码 memset 为 0 即保持原行为） */
    int32_t    scale;                 /* TEXT/FIELD：倍宽 1..4（0 视为 1）。每个字符占 scale 个基础格宽，字形同比加宽（ESC/P 倍宽） */
    int32_t    maxRows;               /* TEXT/FIELD 竖排：最多占几行；0=TEXT 按字数、FIELD 按 1 行 */
    uint32_t   flags;                 /* TK_ELEM_F_* */
} TkElemDesc;

/* TkElemDesc.flags */
#define TK_ELEM_F_TEXT_TEMPLATE 0x1u  /* 仅 TEXT：text 中的 {路径} 按字段表展开，{{ 与 }} 表示字面花括号。
                                      ** 不设置则 text 一律按字面输出（所以含花括号的旧模板行为不变）。 */

typedef struct TkFieldDecl {
    const char *name, *sample, *desc;
    const char *fmt;   /* 0.6.0 追加：数值格式（printf 浮点格式，如 "%.2f"）；NULL=默认。
                      ** 仅作用于聚合输出（{sum}/{avg}/{min}/{max}/聚合除法引用该字段时）；
                      ** 明细字段仍按传入原样输出。旧代码 memset 为 0 即保持原行为。 */
} TkFieldDecl;

/* 数值上限（超出返回 TK_E_LIMIT）：纸张/坐标/尺寸的绝对值 <= 10m（1000000）；
** 网格 row/col/span <= 10000。报表明细下标超过 1000000 时 tk_report_layout 返回 TK_E_LIMIT。 */
/* meta 可为 NULL：取默认值（9.5x11 英寸连续纸、1 联、10cpi/6lpi）。copies 范围 [1,16]。 */
CTICKET_API TkResult tk_template_new(const TkTemplateMeta *meta, TkTemplate **out);
CTICKET_API void     tk_template_free(TkTemplate *tpl);
CTICKET_API TkResult tk_template_get_meta(const TkTemplate *tpl, TkTemplateMeta *out);  /* 字符串借用 */
CTICKET_API TkResult tk_template_set_meta(TkTemplate *tpl, const TkTemplateMeta *meta);

/* 联名称（"存根联"等），下标 [0, meta.copies) */
CTICKET_API TkResult tk_template_set_copy_name(TkTemplate *tpl, int32_t copyIdx, const char *name);
CTICKET_API const char *tk_template_copy_name(const TkTemplate *tpl, int32_t copyIdx);   /* 无则 NULL */

/* 元素 */
CTICKET_API int32_t  tk_template_elem_count(const TkTemplate *tpl);
CTICKET_API TkResult tk_template_elem_add(TkTemplate *tpl, const TkElemDesc *d, int32_t *outId);
CTICKET_API TkResult tk_template_elem_update(TkTemplate *tpl, int32_t id, const TkElemDesc *d);
CTICKET_API TkResult tk_template_elem_remove(TkTemplate *tpl, int32_t id);
CTICKET_API TkResult tk_template_elem_move(TkTemplate *tpl, int32_t id, int32_t newIndex);  /* 改 z 序 */
CTICKET_API TkResult tk_template_elem_at(const TkTemplate *tpl, int32_t index, TkElemDesc *out);
CTICKET_API TkResult tk_template_elem_find(const TkTemplate *tpl, int32_t id, int32_t *outIndex);

/* 表格附属数据（单元格索引 = r*cols+c） */
CTICKET_API TkResult tk_template_table_set_colwidth(TkTemplate *tpl, int32_t id, int32_t col, TkUnit w);
CTICKET_API TkResult tk_template_table_get_colwidth(const TkTemplate *tpl, int32_t id, int32_t col, TkUnit *w);
CTICKET_API TkResult tk_template_table_set_cell(TkTemplate *tpl, int32_t id, int32_t r, int32_t c, const char *fieldPath);
CTICKET_API TkResult tk_template_table_get_cell(const TkTemplate *tpl, int32_t id, int32_t r, int32_t c, const char **fieldPath);

/* 图片附属数据：1bpp，格式见 C6，bitsLen 必须 == TK_STRIDE_1BPP(w)*h */
CTICKET_API TkResult tk_template_image_set(TkTemplate *tpl, int32_t id, int32_t w, int32_t h,
                                           const uint8_t *bits, int32_t bitsLen);
CTICKET_API TkResult tk_template_image_get(const TkTemplate *tpl, int32_t id, int32_t *w, int32_t *h,
                                           const uint8_t **bits, int32_t *bitsLen);

/* 字段字典（供编辑器下拉与校验） */
CTICKET_API TkResult tk_template_decl_add(TkTemplate *tpl, const TkFieldDecl *d);
CTICKET_API int32_t  tk_template_decl_count(const TkTemplate *tpl);
CTICKET_API TkResult tk_template_decl_at(const TkTemplate *tpl, int32_t index, TkFieldDecl *out);  /* 借用 */

/* ============================== 4. 报表网格模型（TK_ELEM_REPORT） ============================== */
/*
** 报表网格 = 行轨道 x 列轨道 + 单元格（跨行跨列）+ 行角色，见 docs/REPORT.md。
** 元素经 tk_template_elem_add(type=TK_ELEM_REPORT, rect=流式区域) 创建（每模板至多 1 个，
** 第二个返回 TK_E_INVALID_ARG），随后用本节接口配置。rect：left/top=内容起点，
** right=右侧边界（轨道从 left 开始排），bottom=换页线（下行另起一页）；0 的 right/bottom
** 取纸张宽/高。tk_layout/tkw_print 的单页路径会忽略报表元素，报表模板必须用 tk_report_layout。
**
** 单元格内容是一段可混写变量的文字：{路径} 取字段；{count}/{sum:路径}/{avg:路径}/{min:路径}/
** {max:路径} 聚合（仅分组头/分组小计/合计行，作用域=当前分组段或全表）；{sum:a}/{sum:b}
** 两聚合相除（分母 0 输出空串并计入 info->divZero）；{line} 明细序号（仅明细行）；
** {page.no}/{page.count} 页码；{group1}..{group4} 当前分组键值（仅分组头/小计行）。
** {{ 与 }} 表示字面花括号。
*/

typedef enum TkRowRole {
    TK_ROLE_TITLE = 1,       /* 报表题头：仅第 1 页页首 */
    TK_ROLE_PAGE_HEADER,    /* 每页页头（含列标题行）：逐页重复 */
    TK_ROLE_GROUP_HEADER,    /* 分组头：分组段开始时输出 */
    TK_ROLE_DETAIL,         /* 明细行：每条数据输出一组（可多行） */
    TK_ROLE_GROUP_FOOTER,   /* 分组小计：分组段结束时输出 */
    TK_ROLE_TOTAL,          /* 合计：末页、全部明细之后输出一次 */
    TK_ROLE_PAGE_FOOTER     /* 每页页脚：钉在流式区域底部 */
} TkRowRole;

#define TK_RGROUP_MAX 4       /* 最多 4 层分组（.frf 样本用到 2 层） */

/* TkRCell.border 的四边边框位 */
#define TK_RB_TOP    0x1u
#define TK_RB_BOTTOM 0x2u
#define TK_RB_LEFT   0x4u
#define TK_RB_RIGHT  0x8u
#define TK_RB_ALL    0xFu

typedef struct TkRRow {
    TkRowRole role;
    TkUnit    height;        /* 行高（0.01mm）；0=1 行网格行高 */
    int32_t   groupLevel;   /* 仅 GROUP_HEADER/GROUP_FOOTER：分组层 0..TK_RGROUP_MAX-1，其余忽略 */
} TkRRow;

typedef struct TkRCell {
    int32_t    row, track;      /* 起始行/列轨道（0 起） */
    int32_t    rowSpan, colSpan;/* 跨行/跨轨道数，>=1 */
    const char *text;           /* 内容模板；add/update 拷贝，get 借用 */
    const char *fontFace;       /* NULL=模板默认 */
    TkUnit     fontHeight;      /* 0=按行高推导 */
    int32_t    fontWeight;
    TkAlign    align;
    TkOverflow overflow;
    int32_t    scale;           /* 倍宽 1..4（0 视为 1） */
    uint32_t   color;           /* 0xRRGGBB，亮度<128 视为黑 */
    uint32_t   border;          /* TK_RB_*；0=无边框 */
    TkUnit     borderPen;        /* 边框线宽；0=报表默认（tk_report_set_pen） */
} TkRCell;

/* 列轨道（width 0.01mm，>0）。行模板顺序即输出顺序。 */
CTICKET_API TkResult tk_report_track_add(TkTemplate *tpl, int32_t id, TkUnit width, int32_t *outIdx);
CTICKET_API TkResult tk_report_track_insert(TkTemplate *tpl, int32_t id, int32_t at, TkUnit width);
CTICKET_API TkResult tk_report_track_remove(TkTemplate *tpl, int32_t id, int32_t track);
CTICKET_API TkResult tk_report_track_set_width(TkTemplate *tpl, int32_t id, int32_t track, TkUnit width);
CTICKET_API TkResult tk_report_track_get_width(const TkTemplate *tpl, int32_t id, int32_t track, TkUnit *out);
CTICKET_API int32_t  tk_report_track_count(const TkTemplate *tpl, int32_t id);

CTICKET_API TkResult tk_report_row_add(TkTemplate *tpl, int32_t id, const TkRRow *row, int32_t *outIdx);
CTICKET_API TkResult tk_report_row_insert(TkTemplate *tpl, int32_t id, int32_t at, const TkRRow *row);
CTICKET_API TkResult tk_report_row_remove(TkTemplate *tpl, int32_t id, int32_t row);
CTICKET_API TkResult tk_report_row_update(TkTemplate *tpl, int32_t id, int32_t row, const TkRRow *desc);
CTICKET_API TkResult tk_report_row_get(const TkTemplate *tpl, int32_t id, int32_t row, TkRRow *out);
CTICKET_API int32_t  tk_report_row_count(const TkTemplate *tpl, int32_t id);

/* add：row/track 必须无重叠（返回 TK_E_RANGE）；update 按 row+track 定位（不可移动位置，
** 只改跨度/内容/样式，跨度不得与其它单元格重叠）。 */
CTICKET_API TkResult tk_report_cell_add(TkTemplate *tpl, int32_t id, const TkRCell *cell);
CTICKET_API TkResult tk_report_cell_update(TkTemplate *tpl, int32_t id, const TkRCell *cell);
CTICKET_API TkResult tk_report_cell_remove(TkTemplate *tpl, int32_t id, int32_t row, int32_t track);
CTICKET_API TkResult tk_report_cell_get(const TkTemplate *tpl, int32_t id, int32_t row, int32_t track, TkRCell *out);
CTICKET_API int32_t  tk_report_cell_count(const TkTemplate *tpl, int32_t id);
/* 按内部顺序枚举（(row,track) 升序；保存/编辑器列表用）。text/fontFace 为借用。 */
CTICKET_API TkResult tk_report_cell_at(const TkTemplate *tpl, int32_t id, int32_t index, TkRCell *out);

/* 合并：矩形 [row0..row1]x[track0..track1] 内必须被现有单元格完整覆盖（部分相交返回
** TK_E_RANGE）；合并后左上格扩大跨度，其余格子的内容以空格依次并入后删除。
** 拆分：命中已合并格（任一跨度>1）则还原为 1x1（内容留在左上）；命中普通格则在
** track+1 处插入一条轨道（即插入列，同行同列受影响的格子跨度自动调整）。
** 这就是设计文档约定的 Word 行为；详细语义见 docs/REPORT.md。 */
CTICKET_API TkResult tk_report_merge(TkTemplate *tpl, int32_t id,
                                     int32_t row0, int32_t track0, int32_t row1, int32_t track1);
CTICKET_API TkResult tk_report_split(TkTemplate *tpl, int32_t id, int32_t row, int32_t track);

/* 分组字段路径（如 "items[].goods"）。模板可存默认值，布局时 TkReportLayoutOptions 可覆盖。
** level 范围 [0, TK_RGROUP_MAX)。path NULL=清除。 */
CTICKET_API TkResult tk_report_set_group(TkTemplate *tpl, int32_t id, int32_t level, const char *path);
CTICKET_API const char *tk_report_group(const TkTemplate *tpl, int32_t id, int32_t level);

CTICKET_API TkResult tk_report_set_pen(TkTemplate *tpl, int32_t id, TkUnit pen);
CTICKET_API TkUnit   tk_report_pen(const TkTemplate *tpl, int32_t id);

/* 把 src 模板的报表完整拷入 dst 的报表元素（编辑器深拷贝/导入器复用）。 */
CTICKET_API TkResult tk_report_copy(TkTemplate *dst, int32_t dstId, const TkTemplate *src, int32_t srcId);

/* ============================== 5. 模板文件 .ctkt ============================== */
/* flags: TK_IO_ALLOW_NEWER = 文件版本更高时仍尽力读取（未知块跳过） */
#define TK_IO_ALLOW_NEWER 0x1
CTICKET_API TkResult tk_template_load(const char *path, uint32_t flags, TkTemplate **out);
CTICKET_API TkResult tk_template_save(const TkTemplate *tpl, const char *path);
CTICKET_API TkResult tk_template_load_mem(const void *data, size_t len, uint32_t flags, TkTemplate **out);
CTICKET_API TkResult tk_template_save_mem(const TkTemplate *tpl, void **outData, size_t *outLen); /* tk_free */

/* ============================== 6. 显示列表与单页布局 ============================== */

typedef enum TkOpType { TK_OP_TEXT = 1, TK_OP_LINE, TK_OP_RECT, TK_OP_IMAGE } TkOpType;

/*
** 显示列表中的一条绘制指令，坐标已全部解析为绝对毫米。
** 语义：
**   TEXT  box = 文本实际占用区域（已含对齐产生的左侧空格偏移，宽 = cells*cellW）；
**         utf8 已按格数裁剪；字符 i 的左边界 = box.left + (其前面所有字符格数和)*cellW。
**   LINE  从 (box.left,box.top) 到 (box.right,box.bottom)，只允许水平或垂直，粗 penWidth。
**   RECT  fill=0 空心边框(粗 penWidth)，fill=1 实心。
**   IMAGE 把 bits(imgW x imgH, 1bpp) 最近邻缩放到 box。
** srcId = 产生该指令的元素 id（编辑器命中测试用）。字符串/位图指针归显示列表所有。
*/
typedef struct TkOp {
    TkOpType    type;
    int32_t     srcId;
    TkRect      box;
    uint32_t    color;
    const char *utf8;  int32_t cells;  TkUnit cellW;  TkAlign align;
    const char *fontFace;  TkUnit fontHeight;  int32_t fontWeight;
    TkUnit      penWidth;  int32_t fill;
    const uint8_t *bits;  int32_t imgW, imgH;
    int32_t     scale;     /* 0.2.0 TEXT：倍宽(>=2 时后端应把字形加宽到 scale 倍；cellW 已含倍数，格数/位置不需再乘)；0/1=正常 */
} TkOp;

typedef struct TkDisplayList TkDisplayList;

CTICKET_API void     tk_dl_free(TkDisplayList *dl);
CTICKET_API int32_t  tk_dl_count(const TkDisplayList *dl);
CTICKET_API const TkOp *tk_dl_op(const TkDisplayList *dl, int32_t index);   /* 越界 NULL */
CTICKET_API TkResult tk_dl_paper(const TkDisplayList *dl, TkUnit *w, TkUnit *h);
/* 稳定文本格式，一行一指令，用于黄金测试。返回的字符串用 tk_free 释放。 */
CTICKET_API TkResult tk_dl_dump(const TkDisplayList *dl, char **outText);

#define TK_LAYOUT_KEEP_PLACEHOLDER 0x1   /* 字段缺失时保留 "{path}" 而非空串 */

typedef struct TkLayoutOptions {
    uint32_t    flags;
    int32_t     startIndex;    /* 明细分页：从第几条明细开始 */
    int32_t     copyIndex;     /* 当前联序号，注入 copy.index（从 1 起） */
    const char *copyName;      /* 注入 copy.name；NULL 则取模板 copy_name */
    int32_t     pageNo;        /* 注入 page.no */
} TkLayoutOptions;

typedef struct TkLayoutInfo {
    int32_t detailTotal;       /* 数据中明细条数（按重复区绑定的 group 计） */
    int32_t detailShown;       /* 本页已展开条数 */
    int32_t hasMore;           /* 1=还有未展开明细，调用方应分页 */
    int32_t missingFields;     /* 引用了但字段表中没有的字段数 */
    /* 0.2.0：文本放不下的统计。针式票据上金额被静默截成 "13120.8" 是事故，调用方必须检查 truncatedTexts。 */
    int32_t truncatedTexts;    /* 被 CLIP 截断（含放不下任何一个字符）的文本/字段/单元格个数；>0 表示有内容没印全 */
    int32_t shrunkTexts;       /* 被 SHRINK 压窄了字宽的文本个数（内容完整，但字比版面设计的小） */
    int32_t firstTruncatedId;  /* 第一个被截断的元素 id（编辑器据此高亮）；无则 0 */
    int32_t ignoredReports;    /* 0.6.1：本页被跳过的 TK_ELEM_REPORT 元素个数。tk_layout 只排单页票据，
                             ** 报表内容必须用 tk_report_layout；对含报表的模板调本函数
                             ** 不再是“静默丢掉”，调用方据此发现误用（>0 即误用）。 */
} TkLayoutInfo;

/*
** 纯函数：相同 (tpl, fields, opt) 必得到相同显示列表；不依赖字体、不依赖平台。
** opt、info 可为 NULL。明细溢出不是错误，通过 info->hasMore 通知。
** 模板含 TK_ELEM_REPORT 时本函数只渲染报表网格之外的元素，报表内容用 tk_report_layout；
** 被跳过的报表元素计入 info->ignoredReports（>0 说明应改调 tk_report_layout，0.6.1）。
*/
CTICKET_API TkResult tk_layout(const TkTemplate *tpl, const TkFieldSet *fields,
                               const TkLayoutOptions *opt,
                               TkDisplayList **out, TkLayoutInfo *info);

/* ============================== 7. 报表布局（tk_report_layout） ============================== */
/*
** 两遍排版：先确定分组段、明细展开与总页数，再逐页生成显示列表；一次调用产出全部页。
** 调用方用 tk_report_pages_count/at 取页；页内 {page.no}/{page.count} 由库注入。
** 分组：明细按 groupBy 路径的值依序分段（连续相同=同组，宿主负责排序）；
** groupBy 优先取 opt，其次模板，都没有而模板又有分组行 -> TK_E_FORMAT（info->badRow 定位）。
** 页面规则：题头仅首页；页头逐页重复；分组头与其后首条明细同页（孤儿控制）；
** 分组小计/合计/页脚各自不跨页；单行高过整页返回 TK_E_PAPER。
** 格外元素（线条/静态文字等）在每一页原位重复输出。
*/

typedef struct TkReportLayoutOptions {
    uint32_t    flags;                        /* TK_RLAYOUT_* */
    const char *groupBy[TK_RGROUP_MAX];      /* NULL=用模板存的分组路径 */
} TkReportLayoutOptions;

#define TK_RLAYOUT_DESIGN          0x1u   /* 设计模式：单页；聚合/分组值等不支持项保留 {字面}；
                                          ** 空数据时按 1 条明细展开，供编辑器显示 */
#define TK_RLAYOUT_KEEP_PLACEHOLDER 0x2u   /* 缺失字段保留 {路径} 而非空串 */

typedef struct TkReportInfo {
    int32_t pageCount;      /* 总页数（>=1） */
    int32_t detailTotal;   /* 明细条数 */
    int32_t groupRuns;      /* 分组段数（所有层合计） */
    int32_t missingFields;
    int32_t truncatedTexts;
    int32_t shrunkTexts;
    int32_t firstTruncatedId;
    int32_t divZero;        /* 聚合相除分母为 0 的次数（输出空串） */
    int32_t badNumbers;    /* 聚合中无法按数值解析、被跳过的字段值个数 */
    int32_t badRow, badTrack; /* 非法聚合/变量或分组未配置的第一个单元格；无问题为 -1。
                             ** 返回 TK_E_FORMAT 时据此定位 */
} TkReportInfo;

typedef struct TkReportPages TkReportPages;

CTICKET_API void     tk_report_pages_free(TkReportPages *pg);
CTICKET_API int32_t tk_report_pages_count(const TkReportPages *pg);
CTICKET_API const TkDisplayList *tk_report_pages_at(const TkReportPages *pg, int32_t page /*从1起*/);

/* 模板含 TK_ELEM_REPORT 时用本函数排版；无报表元素返回 TK_E_NOTFOUND。
** opt、info 可为 NULL。产出归调用方（tk_report_pages_free）。 */
CTICKET_API TkResult tk_report_layout(const TkTemplate *tpl, const TkFieldSet *fields,
                                       const TkReportLayoutOptions *opt,
                                       TkReportPages **out, TkReportInfo *info);

/* ============================== 8. 命中测试与校验 ============================== */
/* ---- 命中测试（编辑/调试辅助）：基于模板里元素的“占位区域”，与字段值无关，所以空字段也能点中 ---- */
typedef struct TkHit {
    TkUnit  x, y;            /* 被测点（纸面坐标，0.01mm） */
    int32_t row, col;        /* 该点所在的字符网格（可为负/越界） */
    int32_t onPage;          /* 1=点在纸张范围内 */
    int32_t elemId;          /* 命中的最上层元素 id；0=空白处 */
    int32_t cellRow, cellCol;/* 命中表格时的单元格，否则 -1 */
} TkHit;

/* 元素占位区域：TEXT/FIELD=span*格宽 x 行高；LINE/IMAGE=rect；TABLE=实际列边界/行边界围成的范围。 */
CTICKET_API TkResult tk_elem_bounds(const TkTemplate *tpl, int32_t elemId, TkRect *out);
/* 优先级与绘制顺序一致（上层优先）：文本/字段 > 线条 > 表格 > 图片；同层后添加的优先。
** tolerance(>=0) 只放宽线条的命中范围（线很细，不放宽几乎点不中）。 */
CTICKET_API TkResult tk_hit_test(const TkTemplate *tpl, TkUnit x, TkUnit y, TkUnit tolerance, TkHit *out);

/* 校验：对每个缺失字段调用一次 cb(user, path)。cb 返回非 0 则中止。 */
typedef int (*TkMissingCb)(void *user, const char *path);
CTICKET_API TkResult tk_validate(const TkTemplate *tpl, const TkFieldSet *fields,
                                 TkMissingCb cb, void *user);

/* ============================== 9. 光栅器（预览/光栅打印共用） ============================== */

typedef struct TkBitmap {
    int32_t width, height;     /* 像素 */
    int32_t dpiX, dpiY;
    int32_t stride;            /* 字节/行，4 对齐 */
    uint8_t *bits;             /* 1bpp，1=黑，自上而下，归 TkBitmap 所有 */
    int32_t bitsLen;
} TkBitmap;

CTICKET_API void    tk_bitmap_free(TkBitmap *bm);
CTICKET_API int32_t tk_mm_to_px(TkUnit mm, int32_t dpi);   /* 四舍五入，64 位中间量 */

/*
** 字形光栅化回调：把一条 TEXT 指令画进 dst 的像素矩形 (x,y,w,h)。
** 契约：
**  - 只允许把像素置黑（OR 语义），不得清除已有黑点，不得写出矩形之外；
**  - 第 i 个字符必须从 x + (其前字符格数和) * cellPx 开始（cellPx = op->cellW 换算像素），
**    即版面由格子决定，字形只负责在格内画；
**  - 不得保存 op / dst 指针。
** 若 rasterizer 为 NULL，tk_raster_render 跳过所有 TEXT（用于纯图形回归测试）。
*/
typedef struct TkGlyphRasterizer {
    void *user;
    TkResult (*draw_text)(void *user, const TkOp *op, int32_t dpiX, int32_t dpiY,
                          TkBitmap *dst, int32_t x, int32_t y, int32_t w, int32_t h);
} TkGlyphRasterizer;

CTICKET_API TkResult tk_raster_render(const TkDisplayList *dl, int32_t dpiX, int32_t dpiY,
                                      const TkGlyphRasterizer *glyph, TkBitmap **out);

/* ============================== 10. 打印机配置（独立于模板） ============================== */

typedef enum TkPrintMode { TK_MODE_TEXT = 0, TK_MODE_RASTER = 1 } TkPrintMode;

typedef struct TkPrinterProfile {
    TkUnit  offsetX, offsetY;     /* 校准偏移 */
    TkUnit  feedAdjust;           /* 每页走纸补偿，抵消孔距累积误差 */
    int32_t mode;                 /* TkPrintMode */
    char    deviceFont[64];       /* 文本模式使用的打印机内置字体名，空=驱动默认 */
    int32_t forceDpiX, forceDpiY; /* 仅光栅模式：0=取驱动值；非 0=按此分辨率渲染后拉伸到整页 */
} TkPrinterProfile;

CTICKET_API void     tk_profile_default(TkPrinterProfile *out);
CTICKET_API TkResult tk_profile_load(const char *path, TkPrinterProfile *out);   /* INI */
CTICKET_API TkResult tk_profile_save(const TkPrinterProfile *p, const char *path);

/* ============================== 11. FastReport 2.x (.frf) 导入 ============================== */
/*
** 把 FastReport 2.x 报表转成针式网格模板（一次性导入，不是存储格式）。
** 0.6.0 起分两条路径：
**   单页报表（只含 Memo/Line，无 Band）：同旧版行为（Memo->TEXT/FIELD，Line->LINE，
**     版面吸附到字符网格，取舍写入 report->warnings；见 docs/FRF_IMPORT.md）。
**   带 Band 报表（ReportTitle/PageHeader/MasterHeader/MasterData/MasterFooter/
**     GroupHeader/GroupFooter）：转成 TK_ELEM_REPORT 报表网格（行角色 + 单元格 + 分组 +
**     聚合翻译；纸张从文件头读），布局/打印走 tk_report_layout/tkw_print 多页路径。
**     分组条件变量（如 [分类1]）只作为分组键引用保留（{group1}），分组字段路径由宿主在
**     布局时指定（导入时写入 warning）；支持 [PAGE#]/[TOTALPAGES]/[LINE#]/[COUNT()]/
**     [SUM([数据集."字段"])]/[FormatFloat('0.00',[SUM(a)]/[SUM(b)])] 的翻译。
** 做不到的不会静默丢掉：每一处取舍都写入 report->warnings。不认识的文件返回 TK_E_FORMAT。
*/
typedef struct TkFrfVar {
    const char *name;          /* .frf 里 [] 内的变量名（UTF-8，如 "单号"） */
    const char *path;          /* 对应的字段路径（如 "id"） */
    const char *sample;        /* 字段声明的示例值，可为 NULL */
    int32_t     shrink;        /* 1=放不下时压缩字宽而不是截断（金额、重量等数值字段） */
    const char *fmt;           /* 0.6.0 追加：该字段聚合输出的数值格式（如 "%.2f"）；NULL=默认。
                              ** 数据集字段映射（name 形如 "DataModule1.xxx_ADODataSet.毛重"）
                              ** 除本字段外还需把明细路径写进 path（如 "items[].gross"） */
} TkFrfVar;

/* 字符集转换回调：把 src[0..n) 转成 UTF-8。dst==NULL 时只返回所需字节数；否则写入 dst（容量 cap，含 NUL）。
** 返回不含 NUL 的字节数，失败返回负数。 */
typedef int32_t (*TkFrfConv)(void *user, const char *src, size_t n, char *dst, size_t cap);

typedef struct TkFrfOptions {
    const char     *name;               /* 模板名，NULL="imported" */
    TkUnit          paperW, paperH;     /* 0.01mm；0.6.0 起可为 0=从 .frf 文件头读（带 Band 报表
                                        ** 的纸号存在偏移 18 处，A4=2100x2970；读不到或离谱时报
                                        ** TK_E_PAPER。单页 Memo/Line 老路径仍必填） */
    TkCpi           cpi;                /* 0=17 */
    TkLpi           lpi;                /* 0=6 */
    int32_t         srcDpi;             /* .frf 坐标的 dpi，0=96 */
    int32_t         baseFontPt;         /* 正文字号(pt)，用来换算倍宽；0=10 */
    TkUnit          linePen;            /* 线宽，0=0.28mm */
    uint32_t        flags;              /* TK_FRF_* */
    const TkFrfVar *vars;  int32_t varCount;
    TkFrfConv       conv;  void *convUser;   /* 含非 ASCII 文字时必填（GBK->UTF-8） */
} TkFrfOptions;
#define TK_FRF_NO_SNAP_LINES 0x1u      /* 线条不吸附网格，保持原位置（文字仍吸附） */

typedef struct TkFrfReport {
    int32_t memos, lines;               /* 源文件里识别到的数量 */
    int32_t imported;                   /* 生成的元素个数 */
    int32_t skipped;                    /* 因超出纸张/不支持/空文字而没有生成的对象数 */
    int32_t warnCount;
    char    warnings[4096];             /* 每条一行，UTF-8；超长时截断并以 "..." 结尾（此时 warnings 里的行数可能少于
                                        ** warnCount：warnCount 是产生过的告警总数，被截掉的告警仍计数） */
    int32_t incomplete;                 /* 0.4.0：1=对象链在文件结束前中断（文件被截断或 next 指针损坏）。
                                        ** 已导入的对象仍可用，但源文件里其后的内容没有导入；调用方应提示用户。 */
} TkFrfReport;

CTICKET_API TkResult tk_import_frf(const void *data, size_t len, const TkFrfOptions *opt,
                                   TkTemplate **out, TkFrfReport *report /*可为 NULL*/);

/* ============================== 12. 可视化编辑器核心（tked_） ============================== */
/*
** 与 UI 框架无关的模板编辑器：选择、拖动（格子吸附）、手柄改尺寸、撤销/重做、
** 剪贴板、方向键微调、对齐、设计/预览切换。UI 只负责三件事：
**   1) 把输入事件（鼠标/键盘）换算成纸面坐标后调 tked_event；
**   2) 用 tked_render 拿显示列表画纸面，用 sel/handles/rubberband 数据画编辑装饰；
**   3) 属性面板经 tked_update_elem / tked_begin+commit 提交修改。
**
** 事件驱动的所有状态都在 TkEd 里，没有全局状态、不知道窗口/像素（C7 同样适用）。
**
** 约定：
**  E1 tked_new 深拷贝模板（编辑不影响调用方的对象）；样例字段为借用指针，存活期由调用方保证，
**     可随时 tked_set_sample 更换。
**  E2 撤销/重做保存整个模板快照（上限 100 步，最旧淘汰）。恢复按元素顺序进行，因此
**     快照恢复后元素 id 会重新变密（1..n）——不要跨撤销长期保存元素 id，选择由编辑器按位置保持。
**  E3 拖动/微调按字符网格吸附：文字落在格子上（行/列），线端点与表格角吸附到格线；按住 Alt 自由移动。
**  E4 预览模式下编辑被禁止（只能看与选择）；F6 在两种模式间切换。
**  E5 tked_event 返回重绘掩码 TKED_REDRAW_*；tked_status 给一行人话（UTF-8， borrow， 下次事件前有效）。
*/

typedef struct TkEd TkEd;

typedef enum TkEdTool {
    TKED_TOOL_SELECT = 0,
    TKED_TOOL_TEXT, TKED_TOOL_FIELD, TKED_TOOL_LINE, TKED_TOOL_TABLE
} TkEdTool;

typedef enum TkEdEvType {
    TKED_EV_LDOWN = 1, TKED_EV_LUP, TKED_EV_MOVE, TKED_EV_DBLCLICK,
    TKED_EV_KEY
} TkEdEvType;

typedef enum TkEdKey {
    TKED_K_NONE = 0,
    TKED_K_ESC, TKED_K_DELETE,
    TKED_K_LEFT, TKED_K_RIGHT, TKED_K_UP, TKED_K_DOWN,
    TKED_K_TAB, TKED_K_F2, TKED_K_F6,
    TKED_K_PLUS, TKED_K_MINUS,
    TKED_K_A, TKED_K_C, TKED_K_D, TKED_K_V, TKED_K_X, TKED_K_Y, TKED_K_Z
} TkEdKey;

#define TKED_MOD_CTRL  0x1u
#define TKED_MOD_SHIFT 0x2u
#define TKED_MOD_ALT   0x4u

typedef struct TkEdEvent {
    TkEdEvType type;
    TkUnit     x, y;         /* 纸面坐标 0.01mm（UI 负责像素->纸面换算） */
    uint32_t   mods;
    TkEdKey    key;          /* type==TKED_EV_KEY 时有效 */
} TkEdEvent;

/* tked_event 的返回值：告诉 UI 哪些部分需要重画 */
#define TKED_REDRAW_PAGE    0x1u    /* 纸面内容变了（重新 tked_render） */
#define TKED_REDRAW_OVERLAY 0x2u    /* 装饰变了（选择/手柄/橡皮筋/悬停） */
#define TKED_REDRAW_STATUS  0x4u    /* 状态栏/属性面板文字变了 */
#define TKED_REDRAW_ALL     0x7u

/* F2 / 双击文字后置位，UI 应弹文本编辑框，用 tked_update_elem 提交；下一次事件开始时清零 */
#define TKED_REQ_EDIT_TEXT 0x1u

/* 手柄（UI 画成小方块）：kind 0=角(矩形缩放) 1=线端点 2=右缘(跨度) */
typedef struct TkEdHandle { TkUnit x, y; int32_t kind; } TkEdHandle;

typedef enum TkEdAlignOp {
    TKED_ALIGN_LEFT = 0, TKED_ALIGN_CENTER_H, TKED_ALIGN_RIGHT,
    TKED_ALIGN_TOP, TKED_ALIGN_CENTER_V, TKED_ALIGN_BOTTOM
} TkEdAlignOp;

/* 撤销深度上限（超出淘汰最旧） */
#define TKED_MAX_UNDO 100

CTICKET_API TkResult tked_new(const TkTemplate *tpl /*NULL=默认模板*/, const TkFieldSet *sample /*可 NULL*/,
                              TkEd **out);
CTICKET_API void     tked_free(TkEd *ed);
CTICKET_API const TkTemplate *tked_template_const(const TkEd *ed);   /* 借用，只读：保存/打印/查询用（首选） */
CTICKET_API TkTemplate   *tked_template(TkEd *ed);          /* 借用，可写：仅用于 tked_begin..commit 之间的直接修改，
                                                          ** 其余时候直接改它会绕过撤销。
                                                          ** 撤销/重做/rollback 会替换内部模板指针——
                                                          ** 每次事件处理后请重新获取，不要长期持有。 */
CTICKET_API const TkFieldSet *tked_sample(const TkEd *ed);  /* 借用 */
CTICKET_API void     tked_set_sample(TkEd *ed, const TkFieldSet *sample);

/* 事件。返回重绘掩码；内部错误（内存不足等）体现在 status，不中断。 */
CTICKET_API uint32_t tked_event(TkEd *ed, const TkEdEvent *ev);

/* 查询（供绘制与属性面板） */
CTICKET_API int32_t      tked_sel_count(const TkEd *ed);
CTICKET_API int32_t      tked_sel_id(const TkEd *ed, int32_t i);          /* 第 i 个选中元素的 id；越界 0 */
CTICKET_API TkResult     tked_select(TkEd *ed, int32_t elemId, int extend); /* 0.5.1 编程式选择：按 id 选中
                                                          ** extend=1 相当于 Ctrl+点击（已选则移除）；extend=0 替换选择。
                                                          ** id 无效时清空选择并返回 TK_E_NOTFOUND（撤销/重做后 id 会
                                                          ** 重新变密，宿主面板应据此重新同步）。进行中的手势先取消。 */
CTICKET_API TkResult     tked_sel_bounds(const TkEd *ed, TkRect *out);    /* 选中项的联合外框 */
CTICKET_API int32_t      tked_hover_id(const TkEd *ed);                   /* 0=无 */
CTICKET_API int          tked_rubberband(const TkEd *ed, TkRect *out);    /* 1=框选/创建的橡皮筋激活 */
CTICKET_API TkResult     tked_elem_handles(const TkEd *ed, int32_t elemId, TkEdHandle out[4], int32_t *outCount);
CTICKET_API const char  *tked_status(const TkEd *ed);                     /* 一行状态文本，借用 */
CTICKET_API uint32_t     tked_request(const TkEd *ed);                    /* TKED_REQ_* */
CTICKET_API int          tked_preview_mode(const TkEd *ed);
CTICKET_API int          tked_show_grid(const TkEd *ed);

/* 设置 */
CTICKET_API void tked_set_preview(TkEd *ed, int on);
CTICKET_API void tked_set_show_grid(TkEd *ed, int on);
CTICKET_API TkResult tked_set_tool(TkEd *ed, TkEdTool tool);
CTICKET_API TkEdTool tked_tool(const TkEd *ed);
CTICKET_API void tked_set_pick_tolerance(TkEd *ed, TkUnit paperUnits /*默认 0.8mm*/);
CTICKET_API void tked_set_handle_tolerance(TkEd *ed, TkUnit paperUnits /*默认 1.0mm*/);

/* 渲染当前模式的纸面：设计模式 = KEEP_PLACEHOLDER（缺失字段印 {路径}），预览模式 = 普通布局。
** 产出的显示列表归调用方（tk_dl_free）。 */
CTICKET_API TkResult tked_render(const TkEd *ed, TkDisplayList **out);

/* 程序化（可撤销）修改 —— 属性面板从这里提交 */
CTICKET_API TkResult tked_update_elem(TkEd *ed, const TkElemDesc *d);       /* 按 d->id 定位；失败模板不变 */
CTICKET_API TkResult tked_add_elem(TkEd *ed, const TkElemDesc *d, int32_t *outId);
CTICKET_API TkResult tked_remove_sel(TkEd *ed);
CTICKET_API TkResult tked_align_sel(TkEd *ed, TkEdAlignOp op);
CTICKET_API TkResult tked_undo(TkEd *ed);
CTICKET_API TkResult tked_redo(TkEd *ed);
CTICKET_API int      tked_can_undo(const TkEd *ed);
CTICKET_API int      tked_can_redo(const TkEd *ed);
CTICKET_API TkResult tked_copy_sel(TkEd *ed);   /* 无选中=TK_OK 空操作；预览模式 TK_E_INVALID_ARG；内存不足 TK_E_NOMEM，剪贴板保持原状 */
CTICKET_API TkResult tked_paste(TkEd *ed);                                  /* 粘贴并选中新元素（右下错一格） */

/* 手动批量修改（复杂属性用）：begin 后直接改 tked_template()，再 commit 入撤销栈；
** rollback 恢复到 begin 时的状态（整模板快照，元素 id 会重新变密）。 */
CTICKET_API TkResult tked_begin(TkEd *ed);
CTICKET_API TkResult tked_commit(TkEd *ed);
CTICKET_API void     tked_rollback(TkEd *ed);

/* 脏标记：自 mark_saved 之后是否改过（撤销/重做同样算改动） */
CTICKET_API int      tked_dirty(const TkEd *ed);
CTICKET_API void     tked_mark_saved(TkEd *ed);

/* ============================== 13. Win32 后端（前缀 tkw_） ============================== */
#ifndef CTICKET_OMIT_WIN32

/* 8.1 字形光栅化（GDI）。create 后可重复使用，destroy 释放内部缓存。 */
CTICKET_API TkResult tkw_glyph_gdi_create(TkGlyphRasterizer *out);
CTICKET_API void     tkw_glyph_gdi_destroy(TkGlyphRasterizer *g);

/* 8.2 打印 */
typedef struct TkPrintJob {
    const TkTemplate        *tpl;          /* 必填，借用 */
    const TkFieldSet        *fields;       /* 可为 NULL（视为空表），借用 */
    const char              *printerName;  /* NULL=默认打印机 */
    const TkPrinterProfile  *profile;      /* NULL=tk_profile_default */
    const char              *jobName;      /* NULL="cticket" */
    int32_t                  copies;       /* 0=取模板联数；复写纸场景填 1 */
    int32_t                  startIndex;   /* 明细起始下标（分页打印用） */
    uint32_t                 flags;        /* 0.2.0：TK_PRINT_*（旧代码 memset 为 0 = 默认拒绝截断） */
    const void              *devmode;      /* 0.5.1（仅 Win32 层）：调用方保存的 DEVMODEW*，借用。
                                               ** 非 NULL 时作为基础 DEVMODE（纸张/来源/方向以调用方设置为准），
                                               ** 不再注入模板自定义纸张、不校验纸张一致性——内容按模板坐标原样
                                               ** 输出到纸张物理左上角（与"纸张以用户设置为准"的宿主行为一致）。
                                               ** dmCopies 恒被改为 1（联数由 copies 控制）。驱动拒绝该块时自动
                                               ** 退回驱动默认纸张并照常校验。非 Win32 编译忽略该字段。 */
    const TkReportLayoutOptions *ropt;     /* 0.6.0：模板含 TK_ELEM_REPORT 时的报表选项（分组覆盖等），
                                               ** NULL=模板默认。报表作业为一个打印任务输出全部页（copies 联数
                                               ** 仍有效：每联完整输出全部页）。A4 尺寸自动按标准纸型提交并支持横向 */
} TkPrintJob;

/* TkPrintJob.flags */
#define TK_PRINT_ALLOW_TRUNCATE 0x1u   /* 允许文本被截断后照常打印（默认：发现截断就在出纸前返回 TK_E_TRUNCATED） */

typedef struct TkPrintReport {
    int32_t pagesPrinted;
    int32_t dpiX, dpiY;            /* 实际使用 */
    TkUnit  paperW, paperH;        /* 驱动回报的实际纸张 */
    int32_t hasMore;               /* 明细未打完（见 TkLayoutInfo） */
    int32_t detailShown;           /* 本次打印展开的明细条数；分页时 startIndex += detailShown */
    int32_t truncatedTexts;        /* 0.2.0：被截断的文本个数（返回 TK_E_TRUNCATED 时也会填写） */
    int32_t firstTruncatedId;      /* 0.2.0：第一个被截断的元素 id */
} TkPrintReport;

CTICKET_API TkResult tkw_default_printer(char *nameBuf, int32_t bufSize);
CTICKET_API TkResult tkw_pick_printer(void *hwndOwner, char *nameBuf, int32_t bufSize);  /* 弹对话框 */
CTICKET_API TkResult tkw_print(const TkPrintJob *job, TkPrintReport *report /*可为NULL*/);
CTICKET_API TkResult tkw_print_calibration(const char *printerName, const TkPrinterProfile *profile);

/* 8.3 预览窗口 */
CTICKET_API TkResult tkw_preview_create(void *hwndParent, int32_t x, int32_t y, int32_t w, int32_t h,
                                        void **outHwnd);
/* 借用 tpl/fields/opt：调用方保证其在预览窗口存活期间有效；变更后调用 refresh。 */
CTICKET_API TkResult tkw_preview_set_source(void *hwndPreview, const TkTemplate *tpl,
                                            const TkFieldSet *fields, const TkLayoutOptions *opt);
CTICKET_API TkResult tkw_preview_refresh(void *hwndPreview);
CTICKET_API TkResult tkw_preview_set_zoom(void *hwndPreview, int32_t percent /*0=适应窗口*/);

/* 报表预览：模板含 TK_ELEM_REPORT 时用本函数设置来源（set_source 会漏掉报表内容）。
** 借用 tpl/fields/ropt；变更后调用 refresh。页面数由窗口内部排版得出。 */
CTICKET_API TkResult tkw_preview_set_report(void *hwndPreview, const TkTemplate *tpl,
                                            const TkFieldSet *fields, const TkReportLayoutOptions *ropt);
/* 翻页：pageIdx 从 1 起，超出范围夹到 [1, 总页数]；返回当前页号。无报表来源返回 TK_E_NOTFOUND。 */
CTICKET_API TkResult tkw_preview_set_page(void *hwndPreview, int32_t pageIdx, int32_t *curPage /*可为NULL*/);

/* 交互（编辑辅助）：悬停与点击。
** 回调在窗口线程内被调用；hit 指针只在回调期间有效。拖动平移不会触发 CLICK（移动超过 3 像素视为拖动）。
** 回调里可以调用 tkw_preview_select / tkw_preview_set_source，但不要销毁窗口。 */
typedef enum TkPreviewEvent { TK_PV_HOVER = 1, TK_PV_CLICK = 2 } TkPreviewEvent;
typedef void (*TkPreviewCb)(void *user, TkPreviewEvent ev, const TkHit *hit);
CTICKET_API TkResult tkw_preview_set_callback(void *hwndPreview, TkPreviewCb cb, void *user);   /* cb=NULL 取消 */
/* 客户区像素 -> 纸面坐标并命中测试。尚无可显示内容（未设置来源/渲染失败）时返回 TK_E_NOTFOUND。 */
CTICKET_API TkResult tkw_preview_hit(void *hwndPreview, int32_t clientX, int32_t clientY, TkHit *out);
/* 在预览上用虚线框标出某元素（elemId=0 取消）。元素不存在时不画。 */
CTICKET_API TkResult tkw_preview_select(void *hwndPreview, int32_t elemId);

#endif /* CTICKET_OMIT_WIN32 */

#ifdef __cplusplus
}
#endif
#endif /* CTICKET_H */
