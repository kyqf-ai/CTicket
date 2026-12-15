# cticket — 纯 C / Win32 多联票据与报表打印库

[English](README.en.md)

面向**针式打印机**的多联票据与**多页报表**：模板定义、变量绑定、确定性布局、预览与打印，
FastReport 2.x（`.frf`）模板的一次性导入（单页磅单 + 带 Band 报表），
**报表网格**（行角色/分组/小计/合计/分页/聚合，一个打印任务输出全部页，A4 含横向），
以及**配套的可视化编辑器核心**（选择/拖动/手柄/撤销/剪贴板/设计预览切换，UI 无关，可嵌入任意白绘界面）。
纯 C99，MIT 许可，**单文件发布**（`dist/cticket.h` + `dist/cticket.c`，类似 sqlite 的 amalgamation），
也可以用 CMake 安装成静态库/共享库并通过 `find_package(cticket)` 使用。

```
模板 .ctkt ─┐
            ├─ tk_layout ─▶ 显示列表 ─┬─ tk_raster_render ─▶ 1bpp 位图 ─┬─ 预览窗口
字段 key=value ┘   (纯函数，确定)      │                                  └─ 光栅打印
                                       └─ 文本模式打印（打印机内置字体，快）
```

## 状态（请先读）

| 部分 | 状态 |
|---|---|
| 纯 C 核心（模板、字段、文件格式、布局、光栅、校准配置、脚本工具、命中测试、实时预览核心、`.frf` 导入、编辑器核心） | ✅ 已实现并测试。单元/属性测试 + 随机压力测试，ASan/UBSan 通过，`gcc -Wall -Wextra -pedantic` 零警告 |
| **报表网格与多页报表**（0.6.0：`TK_ELEM_REPORT` 行角色/合并拆分/分组小计合计/聚合/分页/单任务多页打印/A4 含横向/带 Band `.frf` 导入；0.6.1：十进制定点聚合、入口上限、报表纸张强制模板纸型） | ✅ 模型+引擎+文件格式 v3+脚本+导入+打印/预览全链路，有单元、模拟 GDI 与文件变异测试。见 `docs/REPORT.md` |
| 可视化编辑器核心 `tked_`（选择/拖动/手柄/框选/创建/撤销/剪贴板/对齐/微调/设计预览） | ✅ 纯事件驱动、UI 无关，`test_editor` 测试通过（0.5.1 增 `tked_select` 编程式选择）；Win32 参照程序 `examples/editor_win.c`（见 `docs/EDITOR.md`）🟡 仅过 winshim 语法检查，未经真机验证 |
| Win32 层（`tk_win_*.c`：GDI 字形、打印、预览窗口） | 🟡 **逻辑已在“模拟 GDI”中真正执行并通过检查**：字符落格坐标、纸张协商与 2mm 容差、调用配对与失败时 AbortDoc、句柄无泄漏、预览窗口交互、**报表单任务多页/联数/A4 标准纸型+横向提交/ropt 透传/报表纸张不被磅单 devmode 绑架（0.6.1）**。并用 17 处人为注入的缺陷验证过这些测试能发现问题 |
| 仍**未**验证的 | ⚠️ 真实 Windows SDK 下的编译（模拟层的函数声明是人工按文档书写的）、真实驱动对 DEVMODE 自定义纸张/分辨率的行为、真实字体度量、真实针式打印机的走纸与定位。**必须**按 `docs/PRINTER_GUIDE.md` 第 7 节在真机上验收 |
| CMake 构建 | 🟡 已补齐静态/共享库、`install`、`find_package(cticket)` 导出与 `pkg-config`；`build.sh` 与手工“静态库/共享库 + 消费方”已实测。本机没有 CMake，CMake 脚本本身未在本机执行 |

## 特点

- **版面由网格决定，与字体无关**：文本用字符网格 `(行, 列, 格数)`，半角 1 格、全角 2 格；对齐、截断、缩放全部按格数计算，所以 10cpi 下的列对齐不依赖机器上的字体度量。
- **布局是纯函数**：相同的模板 + 字段 → 逐字节相同的显示列表，可做黄金文件测试。
- **表格是一等元素**：列宽、行高、单元格绑定变量；明细行只需绑定一行，自动展开 N 行，超出自动提示分页。
- **报表网格**（0.6.0）：行角色（题头/页头/分组头/明细/小计/合计/页脚）、单元格可跨行跨列并混写变量与聚合
  （`{sum:items[].net}`、`{count}`、`{line}`、`{page.no}`），合并/拆分同 Word 行为；两遍排版一次产出全部页，
  一个打印任务打完（含 A4 标准纸型与横向）。
- **两种打印模式**：文本模式（用打印机内置字体，快）与光栅模式（和预览逐像素一致，慢）。
- **模板与校准分离**：打印机偏移、走纸补偿存在独立的 `.ini` 配置，不污染模板。
- **自带编辑器核心**：选择、拖动（格子吸附）、手柄、框选、创建、撤销/重做、剪贴板、对齐、微调、设计/预览切换；与 UI 框架无关（事件进、重绘掩码出），可在 Linux 上完整测试。
- **零依赖**：仅 C 标准库与 Win32（kernel32 / user32 / gdi32 / comdlg32 / winspool）。

## 快速开始

### 1. 先在任何系统上看版面（无需打印机、无需 Windows）

```sh
sh build.sh        # 构建、跑全部测试（含 Win32 层对模拟 GDI）、生成示例
# 产物：build/invoice.ctkt、invoice_data.txt、invoice_p1.pbm（版面预览）、ctkt_tool
```

没有可视化编辑器时，用**文本脚本 + 实时预览**编写模板（见 `docs/TEMPLATE_SCRIPT.md`）：

```sh
build/ctkt_tool dump  examples/templates/invoice.ctkt  my.ctks     # 模板 -> 脚本，改它
build/ctkt_tool build my.ctks my.ctkt                              # 脚本 -> 模板（出错会报行号）
build/render_pbm my.ctkt examples/templates/invoice_data.txt out.pbm 100   # 立即看版面
```

**实时预览**（Windows）：边改脚本边看版面，保存即刷新，点击元素告诉你它是脚本第几行：

```bat
build\cticket_live.exe examples\templates\invoice.ctks examples\templates\invoice_data.txt
```

- 保存脚本或数据文件后约 1 秒自动刷新；**脚本写错时保留上一次正确的预览**，底部显示错误行号，改对后自动恢复。
- 鼠标移动：标题栏显示纸面坐标（毫米）与字符网格行列。
- **点击**元素：虚线框选中，底部显示它的脚本语句、`脚本第 N 行`、位置、表格单元格绑定；空字段也能点中。
- 键盘：F5 重新加载，←/→ 切换联；Ctrl+滚轮缩放，拖动平移。

`examples/templates/invoice_layout_preview.png` 是示例送货单的版面预览（文字用方框占位，用来检查对齐与表格）。

### 2. 在 Windows 上构建

```bat
rem MSVC：在 "x64 Native Tools Command Prompt" 中
build_msvc.bat
rem 或 MinGW-w64
build_mingw.bat
```

```bat
build\sample_invoice.exe                                   & 生成 invoice.ctkt / invoice_data.txt
build\cticket_preview.exe invoice.ctkt invoice_data.txt    & 预览窗口（F5 刷新，Ctrl+滚轮缩放）
build\cticket_editor.exe invoice.ctkt invoice_data.txt     & 可视化编辑器（拖动/手柄/撤销，见 docs/EDITOR.md）
build\cticket_print.exe  invoice.ctkt invoice_data.txt "EPSON LQ-630K ESC/P2" --profile my.ini
build\cticket_print.exe  --calibrate "EPSON LQ-630K ESC/P2"       & 打印校准页
```

### 3. 嵌入自己的程序

把 `dist/cticket.h`、`dist/cticket.c` 加入工程即可。Windows 需链接 `gdi32 user32 comdlg32 winspool`
（MSVC 已通过 `#pragma comment(lib)` 自动链接；MinGW 加 `-lgdi32 -luser32 -lcomdlg32 -lwinspool`）。
只要布局与光栅（跨平台）时，编译加 `-DCTICKET_OMIT_WIN32`。

```c
#include "cticket.h"

TkTemplate *tpl;  TkFieldSet *fs;
tk_template_load("invoice.ctkt", 0, &tpl);

tk_fields_new(&fs);
tk_fields_set(fs, "customer", "上海示例贸易有限公司");
tk_fields_set_indexed(fs, "items", 0, "name", "A4 复写纸");   /* items[0].name */
tk_fields_set_indexed(fs, "items", 0, "qty",  "3");

/* 打印（分页：明细超出一页时 report.hasMore=1，让 startIndex += detailShown 再调用） */
TkPrinterProfile prof;  tk_profile_default(&prof);            /* 或 tk_profile_load("my.ini", &prof) */
TkPrintJob job = {0};   job.tpl = tpl; job.fields = fs; job.profile = &prof;   /* printerName=NULL: 默认打印机 */
TkPrintReport rep;
TkResult r = tkw_print(&job, &rep);
if (r != TK_OK) fprintf(stderr, "%s\n", tk_strerror(r));

tk_fields_free(fs);  tk_template_free(tpl);
```

用代码创建模板见 `examples/sample_invoice.c`。

### 4. 作为独立库使用（CMake / pkg-config / 单文件）

库本身只依赖 C 标准库；Win32 打印/预览层在非 Windows 上自动裁剪（`CTICKET_OMIT_WIN32`）。
公开头只有 `include/cticket.h`，内部头 `src/tk_internal.h` 不安装、不对外承诺。

**CMake（推荐）**

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
cmake --install build --prefix /usr/local      # 或 %PREFIX%
```

消费方：

```cmake
find_package(cticket CONFIG REQUIRED)
target_link_libraries(myapp PRIVATE cticket::cticket)
```

- 默认构建静态库；要共享库用 `-DCTICKET_BUILD_SHARED=ON`（或 `-DBUILD_SHARED_LIBS=ON`）。
- 只要跨平台核心（不要 Win32 打印/预览）用 `-DCTICKET_OMIT_WIN32=ON`；在非 Windows 上默认就是 ON。
- 安装内容：`include/cticket.h`、`lib/libcticket.{a,so}`（Windows 为 `.lib/.dll`）、
  `lib/cmake/cticket/cticketConfig.cmake`、`lib/pkgconfig/cticket.pc`，以及单文件形态
  `share/cticket/amalgamation/cticket.{h,c}` 和文档。
- `find_package` 导出的目标自动带上 `CTICKET_OMIT_WIN32`（如果库是这样构建的）和 Windows 的
  `gdi32/user32/comdlg32/winspool` 链接项；消费方不需要再手写。

**pkg-config**

```sh
cc myapp.c $(pkg-config --cflags --libs cticket) -o myapp
```

**单文件（不构建库，拷贝两个文件）**

把 `dist/cticket.h`、`dist/cticket.c` 加入工程；非 Windows 编译加 `-DCTICKET_OMIT_WIN32`，
Windows 链接 `gdi32 user32 comdlg32 winspool`。`dist/cticket.c` 由 `tools/amalgamate.py`
从 `src/` 生成，`build.sh` 每次都会重新生成并编译测试，保证它与源码同步。

**单编译单元（可选）**

```c
#define CTICKET_STATIC
#include "cticket.h"
#include "cticket.c"      /* 所有符号变成 static，适合嵌进一个 .c */
```

链接静态库/动态库时**不要**定义 `CTICKET_STATIC`；静态库的公开符号仍是 `extern`，
Windows 动态库用 `CTICKET_DLL`（消费方）/`CTICKET_DLL_BUILD`（构建方）区分 dllimport/dllexport。

**自定义分配器（可选）**

编译 `src/` 或 `dist/cticket.c` 时定义 `CTICKET_MALLOC`、`CTICKET_CALLOC`、`CTICKET_REALLOC`、
`CTICKET_FREE` 四个宏，可以让库使用应用自己的分配器；不定义则用 `malloc/calloc/realloc/free`。

运行时版本检查：`tk_version()` 返回字符串，`tk_version_number()` 返回与 `CTICKET_VERSION_NUMBER`
相同的整数（`major*1000000 + minor*1000 + patch`）。

## 版面约定

| 项 | 约定 |
|---|---|
| 长度单位 | `TkUnit` = 0.01 mm（整数）；`TK_MM(x)` 换算 |
| 字符网格 | 10cpi 字宽 254、12cpi 212、17cpi 149；6lpi 行高 423、8lpi 318。位置用 `col*2540/cpi` 逐格取整，不累积误差 |
| 字段路径 | `name`、`group[idx].name`；表格明细列写 `items[].name`（`[]` 由布局器按行绑定） |
| 内置字段 | `copy.name`（联名）、`copy.index`、`page.no`，由布局选项注入 |
| 明细表 | `headerRows` 行表头 + `repeatRows` 行明细；只需绑定**第一明细行**，其余行自动展开 |
| 报表（0.6.0） | 单元格文字混写 `{路径}` 与聚合（`{sum:items[].net}` 等）；明细列 `items[].name`；行角色决定输出时机；分组按**连续相同值**分段（宿主负责排序）；数字格式取字段声明 `fmt` |
| 位图 | 1bpp，高位在前，行首 4 字节对齐，自上而下，1=黑 |

## API 速查（完整契约见 `include/cticket.h` 顶部 C1–C8）

| 模块 | 函数 |
|---|---|
| 字段 | `tk_fields_new/free/set/set_indexed/get/count_indexed` |
| 模板 | `tk_template_new/free/get_meta/set_meta`，`tk_template_elem_add/update/remove/move/at/find`，`tk_template_table_*`，`tk_template_image_*`，`tk_template_decl_*` |
| 文件 | `tk_template_load/save/load_mem/save_mem` |
| 命中测试 | `tk_hit_test`、`tk_elem_bounds`、`tk_grid_col_at/row_at`（点中哪个元素/格子/表格单元格） |
| 布局 | `tk_layout`、`tk_validate`、`tk_dl_*`（显示列表，含 `tk_dl_dump` 稳定文本） |
| 光栅 | `tk_raster_render`、`tk_bitmap_free`、`tk_mm_to_px`、`TkGlyphRasterizer`（可替换字形实现） |
| 导入 | `tk_import_frf`（FastReport 2.x：单页磅单 -> 网格模板；带 Band 报表 -> `TK_ELEM_REPORT` 报表网格。取舍写入 `TkFrfReport.warnings`，链不完整置 `incomplete`） |
| 报表 | `tk_report_track/row/cell_*`、`tk_report_merge/split`、`tk_report_set_group`、`tk_report_layout` + `tk_report_pages_count/at/free`（多页排版，见 `docs/REPORT.md`） |
| 编辑器 | `tked_new/free/event/render`，选择/拖动/手柄/橡皮筋查询，`tked_update_elem/add_elem/remove_sel/align_sel/undo/redo/copy_sel/paste`，`tked_begin/commit/rollback`，脏标记（见 `docs/EDITOR.md`） |
| 配置 | `tk_profile_default/load/save` |
| Win32 | `tkw_print`（报表：`TkPrintJob.ropt`，一个任务全部页）、`tkw_print_calibration`、`tkw_pick_printer`、`tkw_default_printer`、`tkw_preview_*`（含 `set_report`/`set_page` 翻页、`set_callback/hit/select`）、`tkw_glyph_gdi_*` |

约定摘要：可失败函数返回 `TkResult`，结果走输出参数，失败时输出参数置 NULL；`_new/_load/tk_layout/…` 产出归调用方并用配对的 `_free` / `tk_free` 释放；`_get/_at` 返回借用指针；`set/add/update` 拷贝入参。

## 目录

```
include/cticket.h     唯一公开头文件（不含 windows.h）
src/                  实现（开发形态，多文件）；tk_internal.h 为内部头
dist/                 单文件发布产物：cticket.h / cticket.c（python tools/amalgamate.py 生成）
cmake/                CMake 包配置与 pkg-config 模板
examples/             sample_invoice、render_pbm、print_invoice、preview_demo、live_preview（实时预览）、live_core.h（其可移植核心）、templates/（含 invoice.ctks 脚本）
tests/                单元测试、随机压力测试、Win32 对模拟 GDI 的测试（winmock/）、dist 单文件测试、CLI 端到端测试（test_cli.sh）
tools/                ctkt_tool（模板脚本互转、.frf 导入）、amalgamate.py、winshim/（无 Windows SDK 时的声明垫片，仅供检查/测试）
docs/                 API.md（接口总览：分区、约定 C1–C12、易错点、典型流程、所有权表）、ARCHITECTURE.md（模块边界与契约）、TEMPLATE_SCRIPT.md（脚本语法）、REPORT.md（报表网格与多页报表：模型、令牌、布局规则、合并拆分、Band 导入、宿主接线）、FRF_IMPORT.md（.frf 导入规则与限制）、EDITOR.md（可视化编辑器：嵌入指南、按键表、语义与限制）、PRINTER_GUIDE.md（打印机适配与校准）
```

## 测试

```sh
sh build.sh      # Linux/macOS；Windows 用 CMake: cmake -B b && cmake --build b && ctest --test-dir b
```

| 测试 | 内容 |
|---|---|
| core | UTF-8 / 全半角格数 / 截断对齐，字段路径，模板增删改与校验，显示列表 |
| layout | 布局黄金输出、表格几何、明细分页、内置字段、校验、**占位文字、倍宽、竖排、截断统计** |
| io | `.ctkt` 往返幂等、版本与未知块、**文件的每个截断前缀**、4000 次随机破坏、**v3 报表 RGRP 块** |
| raster | 光栅原语、渲染、字形隔离 |
| profile | 校准配置解析 |
| script | 文本脚本往返、错误报告、点线标志 |
| fuzz | 随机模板/字段：布局确定、文本框尺寸、光栅尺寸、`.ctkt` 与脚本往返 |
| hit | 网格反查（逐格往返）、元素占位区域、命中测试（优先级、容差、边界、表格单元格） |
| live | 实时预览核心：去抖、出错保留旧模板、恢复、文件缺失、点击说明与脚本行号 |
| frf | `.frf` 导入：真实出厂磅单 + **两份真实带 Band 报表（统计/一级分类统计）**、链完整性、精确格线吸附、Band->报表网格、公式/聚合翻译、真实数据布局、全部前缀与 2 万+ 次随机变异 |
| editor | 编辑器核心：选择/加选/框选、拖动吸附（含逐格扫描）、手柄（跨度/端点/角）、创建工具、撤销合并与深度上限、剪贴板、Esc 取消、事务、预览封锁、对齐、脏标记、确定性 |
| **report** | **报表网格**：模型增删改查、单报表约束、合并/拆分（Word 行为）、插删轨道、布局、分页、聚合与均价、两级分组、错误定位（badRow/badTrack）、空数据、额外元素每页重复、确定性、设计模式、大字号不叠加拉伸、聚合缺失计入 missingFields、文件往返 |
| win(mock) | Win32 层对模拟 GDI：落格坐标、纸张协商、调用配对、错误路径、资源泄漏、预览状态机与交互、**报表单任务多页/2 联 6 页/截断预检/A4+横向/ropt 透传** |
| dist | 只编译 `dist/cticket.c` + `dist/cticket.h` 的独立冒烟测试（不链接 `src/`） |
| cli | `ctkt_tool` 端到端：严格选项/变量表、半截文件默认拒绝写出、`--allow-incomplete`、**带 Band 报表导入/聚合翻译/脚本往返逐字节**、dump/build 往返 |
| path | UTF-8 文件路径、中文目录与文件名 |
| regress | 代码审查发现问题的回归用例 |
| robust | 内存分配与改名失败的故障注入、极端数值 |
| api | 头文件与实现一致性、命名约定、版本号（`tools/check_api.py`） |

全部在 ASan/UBSan 下运行；`dist` 组直接验证单文件发布形态，`cli` 组验证命令行工具。

## 已知限制
- 单元素只能整体倍宽（`scale`），不支持半角/全角分别设宽；倍宽后的字形宽度取决于打印机驱动是否响应 `lfWidth`，需真机确认。

- Win32 层只在模拟 GDI 中验证过逻辑，未经真实 Windows SDK 编译与真机验证（见“状态”）。
- 文本模式的字形取决于打印机/驱动的字体；版面（每个字符落在哪一格）由格子保证，但字形外观以打印机为准。预览永远是光栅（系统字体）渲染。
- 文件路径（`tk_template_load/save`、`tk_profile_load/save`）自 0.5.2 起按 **UTF-8** 解释：Windows 上转 UTF-16 后走宽字符 CRT，中文路径不再依赖系统 ANSI 代码页；传入非法 UTF-8（老宿主的 ANSI 路径）时退回 ANSI 接口，行为同 0.5.1。库不负责建目录，宿主建目录时同样要走宽字符接口。该路径转换在 Linux 上只能测到转换函数与普通文件读写，宽字符 CRT 调用本身需 Windows 真机确认。
- `.frf` 导入覆盖 FastReport 2.x：**单页绝对定位报表**（Memo + Line，老路径）与**带 Band 的报表**
  （转 `TK_ELEM_REPORT` 报表网格，0.6.0）。图片、子报表等未识别对象仍会跳过并告警，压缩保存或其它
  FastReport 版本不保证可读。导入结果是“可用的起点”，不是像素级复刻；单元格级微调用脚本或 `tk_report_*` API。
- CMake 脚本已补齐但本机没有 CMake，未在本机实际执行；`build.sh` 与手工静态/共享库消费方已实测。拿到 CMake 环境后请先跑一次 `ctest`。
- 不含：条码/二维码、PDF 输出、内嵌点阵字体、原始 ESC/P 模式（均为后续规划）。编辑器的表格列宽/单元格绑定没有专属手柄，走属性面板接口（`tked_begin/commit`）。

## 参与

见 `CONTRIBUTING.md`；安全问题见 `SECURITY.md`。

## 许可

MIT，见 `LICENSE`。
