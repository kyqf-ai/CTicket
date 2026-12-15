# cticket 架构（v0.6）

## 1. 数据流

```
 .ctkt ──tk_template_load──▶ TkTemplate ─┬─ tk_layout ─▶ TkDisplayList ─┬─ tk_raster_render ─▶ TkBitmap ─┬─ 预览 (tkw_preview)
 TkFieldSet ─────────────────────┘        (纯函数)     (绝对 mm 指令)   │          ▲                        └─ 光栅打印 (tkw_print, RASTER)
                                                                       │   TkGlyphRasterizer(GDI)
                                                                       └─ 文本打印 (tkw_print, TEXT) 直接消费指令

 模板含 TK_ELEM_REPORT（0.6.0）时改走报表引擎：
 TkTemplate ── tk_report_layout ──▶ TkReportPages（全部页的显示列表）
                                    ├─ tkw_print：一个打印任务输出全部页（TkPrintJob.ropt；A4 按标准纸型）
                                    └─ tkw_preview_set_report / set_page：逐页预览
```

三条硬规则：
1. 版面只在 `tk_layout` 决定；后端只消费显示列表，不得自行算坐标。
2. 文字位置由字符网格（格数）决定，与字体度量无关；字形回调只负责在格内画。
3. 模板与打印机校准分离（`TkPrinterProfile` 不进 .ctkt）。

## 2. 层次与依赖（只允许向上层依赖下层）

| 层 | 文件 | 依赖 |
|---|---|---|
| L0 | tk_util.c | 标准库 |
| L1 | tk_text.c · tk_fields.c · tk_displaylist.c · tk_profile.c · tk_win_common.c* | L0 |
| L2 | tk_template.c · tk_report.c · tk_raster.c | L0 L1 |
| L3 | tk_layout.c · tk_io.c · tk_frf.c · tk_win_font.c* | L0 L1 L2 |
| L4 | tk_editor.c · tk_win_print.c* · tk_win_preview.c* | L0–L3（tk_editor 仅用公开 API） |

`*` = 仅 `!CTICKET_OMIT_WIN32` 时编译。`tk_io.c` 只允许使用公开 `tk_template_*` / `tk_report_*` API。

## 3. 文件职责与边界

| 文件 | 负责 | 明确不负责 | 公开/内部符号 |
|---|---|---|---|
| tk_util.c | 分配、字符串复制、数组扩容、版本、错误文本 | 全局状态 | tk_version/strerror/free · tkI_malloc… |
| tk_text.c | UTF-8 解码、半/全角格数、按格裁剪与对齐 | 字体度量、GDI、毫米 | tkI_text_fit … |
| tk_fields.c | 字段表、路径规范、`[]`→`[idx]` 绑定 | 模板、布局 | tk_fields_* · tkI_path_* |
| tk_displaylist.c | 指令容器、深拷贝、dump | 任何版面决策 | tk_dl_* · tkI_dl_* |
| tk_profile.c | 校准配置默认值与 INI | 访问打印机 | tk_profile_* |
| tk_template.c | 模板模型、元素 CRUD、网格换算、字段字典 | 文件 IO、布局、渲染 | tk_template_* · tk_grid_* |
| tk_report.c | 报表网格模型（0.6.0）：轨道/行角色/单元格增删改查、合并拆分、分组路径、克隆 | 布局渲染（引擎在 tk_layout.c）；信任输入的矩形范围 | tk_report_*（模型部分）· tkI_report_free/clone |
| tk_raster.c | 指令→1bpp 位图，线/矩形/缩放 | GDI、打印机、版面 | tk_raster_render · tkI_bmp_* |
| tk_io.c | .ctkt 分块读写（v3：`CTK3` 魔数 + `RGRP` 报表块；旧库硬拒绝新文件） | 访问模板内部结构 | tk_template_load/save* |
| tk_layout.c | 模板+字段→显示列表；校验；**报表引擎（0.6.0：两遍排版、分组/聚合/分页/页头页脚）** | 字体、像素、dpi、IO | tk_layout · tk_validate · tk_report_layout |
| tk_frf.c | FastReport 2.x `.frf` 导入（单页磅单 + 带 Band 报表双路径） | 文件系统、打印机 | tk_import_frf |
| tk_editor.c | 可视化编辑器核心：选择/拖动/手柄/撤销/剪贴板/对齐/事务 | 窗口/像素/字体、绘制、模板内部结构 | tked_* |
| tk_win_common.c | UTF-8↔UTF-16/ANSI、DIB 头 | 业务逻辑 | tkI_w_* |
| tk_win_font.c | GDI 字形光栅化回调 | 决定字符位置 | tkw_glyph_gdi_* |
| tk_win_print.c | 打印机选择、纸张校验、文本/光栅输出、校准页 | 自行算坐标 | tkw_default_printer/pick_printer/print/print_calibration |
| tk_win_preview.c | 预览窗口、缓存、缩放显示 | 修改模板、自绘逻辑 | tkw_preview_* |

## 4. 参数传递规范（摘自 cticket.h C1–C12，实现与评审以此为准；导读见 `docs/API.md`）

| 编号 | 规则 |
|---|---|
| C1 | 可失败函数返回 `TkResult`，产出走 out 参数；失败时 out 置 NULL/0 |
| C2 | 参数顺序：输入(const) → 选项(可 NULL) → 输出 |
| C3 | `_new/_load/tk_layout/_render/_dump` 产出归调用方，配对 `_free` / `tk_free`；`_get/_at/_cell` 为借用指针，下次修改前有效；`set/add/update` 一律拷贝入参 |
| C4 | 字符串 UTF-8、NUL 结尾，NULL≡空串 |
| C5 | 长度 `TkUnit`=0.01mm；网格用 (row,col,span)；像素仅在 TkBitmap/dpi 接口出现 |
| C6 | 位图 1bpp、高位在前、4 字节行对齐、自上而下、1=黑 |
| C7 | 无全局可变状态；对象不可并发修改；tkw_preview_* 限窗口线程 |
| C8 | 选项结构可为 NULL，先 memset 0 再填 |
| C9 | 下标/行列号/轨道号一律 0 起；仅页号（`tk_report_pages_at`、`tkw_preview_set_page`、`{page.no}`）与 `TkLayoutOptions.copyIndex` 从 1 起 |
| C10 | `*_count` 对无效对象/id 返回 0；返回借用指针的 `*_get/_at/_group/_copy_name/tk_dl_op` 无效返回 NULL；不区分“没有”与“无效” |
| C11 | 是/否用 `int`（入参非 0 即真，返回 0 或 1）；位标志 `uint32_t`；结构体开关 `int32_t` |
| C12 | 前缀：`tk_` 核心 · `tked_` 编辑器 · `tkw_` Win32 · `tkI_` 内部；附加统计输出（`info`/`report`）排在主输出之后且可为 NULL |

内部再加：文件私有函数 `static` + 文件标签前缀（防合并后重名）；内部跨文件符号 `tkI_`。

## 5. 关键接口契约速查

| 接口 | 入 | 出 | 所有权 / 备注 |
|---|---|---|---|
| `tk_template_elem_add(tpl, desc, &id)` | 值拷贝 TkElemDesc | 新元素 id | 字符串被拷贝；失败模板不变 |
| `tk_template_elem_at(tpl, i, &desc)` | 下标 | TkElemDesc | 字符串借用 |
| `tk_template_table_set_cell(tpl,id,r,c,path)` | 单元格索引 r*cols+c | — | path=NULL 清除绑定 |
| `tk_layout(tpl, fields, opt, &dl, &info)` | opt/info 可 NULL | 显示列表 | 明细溢出走 `info->hasMore`，不报错 |
| `tk_report_layout(tpl, fields, opt, &pg, &info)`（0.6.0） | 模板须含 TK_ELEM_REPORT；`opt.groupBy` 覆盖模板分组路径 | `TkReportPages`（全部页） | `pg` 归调用方（`tk_report_pages_free`）；`pages_at` 借用；语义见 `docs/REPORT.md` |
| `tk_raster_render(dl, dpiX, dpiY, glyph, &bm)` | glyph 可 NULL | TkBitmap | glyph 为 NULL 则跳过文字 |
| `TkGlyphRasterizer.draw_text` | op、dpi、dst、像素矩形 | OR 黑点 | 字符位置由格数决定；不得写出矩形 |
| `tkw_print(job, &report)` | TkPrintJob | TkPrintReport | job 内指针均借用；report 可 NULL；报表模板走单任务多页路径（`job.ropt`，A4 按标准纸型提交） |
| `tkw_preview_set_source(h, tpl, fields, opt)` | 借用指针 | — | 调用方保证存活；改动后 `refresh` |
| `tkw_preview_set_report(h, tpl, fields, ropt)` + `set_page`（0.6.0） | 借用指针 | — | 报表模板专用（`set_source` 会漏报表内容）；翻页夹到 `[1, 总页数]` |

## 6. 相对 v2 方案的修订（骨架阶段发现）

1. **单一公开头**：合并 `cticket_win.h`，句柄用 `void*`，sqlite 式 `.h + .c` 更干净。
2. **元素用扁平 `TkElemDesc` 值拷贝**，内部存储不透明，编辑器与 `tk_io.c` 都只走公开 API。
3. **明细溢出不当错误**：改为 `TkLayoutInfo.hasMore`，分页是正常流程。
4. **17cpi 行距修正**：原文把 353 标成 1/8 英寸，实为 1/8" = 317.5 → 取 `lpi=8`，由 `2540/lpi` 推导。
5. **网格坐标逐格取整**：`row*2540/lpi` 而非 `row*423`，避免整页累积 0.33 单位/行的漂移。
6. **新增 `tk_win_common.c`**：转码与 DIB 头集中，print/preview/font 不重复。
7. **新增 `TkGlyphRasterizer` 位置契约**：字形只在格内画，使"版面确定、字形可换"成立。

## 7. 实现顺序与进度

| 状态 | 内容 | 测试 |
|---|---|---|
| 已完成 | tk_util · tk_text · tk_fields · tk_template · tk_displaylist | `test_core` |
| 已完成 | tk_layout | `test_layout` |
| 已完成 | **tk_report（报表网格模型，0.6.0；0.6.1 入口上限与十进制聚合）** | `test_report` |
| 已完成 | tk_io（v3：CTK3 + RGRP；0.6.1 无报表模板写 CTKT v2） | `test_io` |
| 已完成 | tk_raster · tk_profile | `test_raster` · `test_profile` |
| 已完成 | tools/ctkt_script.h + ctkt_tool（文本脚本，含 report 语句） | `test_script` · `test_cli` |
| 已完成 | tk_frf（单页磅单 + 带 Band 报表双路径） | `test_frf`（真实磅单 + 两份真实带 Band 报表 + 链完整性 + 精确吸附 + 真实数据布局） |
| 已完成 | tk_editor（可视化编辑器核心；0.6.0 报表深拷贝/首页渲染） | `test_editor`（见 docs/EDITOR.md；Win32 参照程序仅过 winshim 语法检查） |
| 已完成 | 随机压力/属性测试 | `test_fuzz`（含 .ctkt 与脚本往返） |
| 已完成 | 命中测试 `tk_hit_test` / `tk_elem_bounds` / 网格反查（tk_layout.c、tk_template.c） | `test_hit` |
| 已完成 | examples/live_core.h（实时预览的可移植核心） | `test_live` |
| 已完成 | 单文件发布形态 `dist/cticket.{h,c}` | `test_dist`（只链接 dist，不链接 src） |
| 已写成，**逻辑在模拟 GDI 中验证，未经真机** | tk_win_common · tk_win_font · tk_win_print · tk_win_preview | `test_win`（`tests/winmock`，含报表单任务多页/A4+横向/ropt），见下 |

### Win32 层的验证方式与边界

`tests/winmock` 是一个模拟的 GDI / 打印假脱机 / 窗口系统：记录每次调用、跟踪对象生灭、校验调用顺序与 DIB 格式，
并在内存里真的画出文字块。它能验证“我们的代码按正确的顺序、用正确的参数、无泄漏地调用 Win32”，
**不能**验证“真实 Win32 在这些调用下的行为”。已通过 17 处人为注入的缺陷（不还原字体、漏 AbortDoc、符号取反、
漏关句柄、取消纸张校验等）确认测试足够灵敏。真机验收见 `docs/PRINTER_GUIDE.md` §7。

**纯 C 核心已全部完成**（可在 Linux/macOS 以 `-DCTICKET_OMIT_WIN32` 构建与测试），所有测试在 ASan/UBSan 下通过，
并对合并后的 `dist/cticket.c` 重跑一致。报表（0.6.0）的完整语义见 `docs/REPORT.md`。

## 8. 构建、安装与发布形态

| 形态 | 入口 | 说明 |
|---|---|---|
| 开发构建（Linux/macOS） | `sh build.sh` | 重新生成 `dist/`，跑 全部核心测试 + Win32 模拟 + `dist` + `cli`，生成示例 |
| CMake 静态库 | `cmake -S . -B build && cmake --build build` | 默认；`CTICKET_OMIT_WIN32` 在非 Windows 自动开启 |
| CMake 共享库 | 加 `-DCTICKET_BUILD_SHARED=ON` | Windows 用 `CTICKET_DLL_BUILD` 导出；消费方用 `CTICKET_DLL` |
| 安装 | `cmake --install build --prefix <prefix>` | 头文件、库、`cticketConfig.cmake`、`cticket.pc`、单文件形态、文档 |
| 消费方（CMake） | `find_package(cticket CONFIG REQUIRED)` → `cticket::cticket` | 自动带上 `CTICKET_OMIT_WIN32` 与 Windows 链接项 |
| 消费方（pkg-config） | `pkg-config --cflags --libs cticket` | Unix 常见 |
| 单文件 | `dist/cticket.h` + `dist/cticket.c` | 不构建库；非 Windows 加 `-DCTICKET_OMIT_WIN32` |
| 单编译单元 | `#define CTICKET_STATIC` + `#include "cticket.c"` | 所有符号 static，适合嵌入一个 `.c`；链接库时不要用 |

公开符号：`CTICKET_API` 在 GCC/Clang 上带默认可见性，Windows 共享库用 `dllexport/dllimport`；
内部符号统一 `tkI_` 前缀，不安装 `src/tk_internal.h`，不对外承诺 ABI。
`tools/check_api.py`（`build.sh` 与 ctest `api` 项自动运行）检查头文件与实现一一对应、命名前缀、`_new/_load/_save` 返回 `TkResult`、
`_free` 返回 `void`、`_count` 返回 `int32_t`、分区编号连续且与横幅索引一致、`dist/cticket.h` 与 `include/cticket.h` 相同。
`dist/cticket.c` 由 `tools/amalgamate.py` 按 `tools/amalgam_order.txt` 生成，`build.sh` 每次重建并用
`test_dist` 验证，保证单文件形态与多文件源码一致。
