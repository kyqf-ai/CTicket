# FastReport 2.x（.frf）导入

`tk_import_frf` / `ctkt_tool import-frf` 把 FastReport 2.x 的报表一次性转成针式网格模板，**双路径**（0.6.0）：

- **无 Band 的单页、绝对定位**报表（磅单）→ 文本/字段/线元素；
- **带 Band 的报表**（明细/统计/分类）→ `TK_ELEM_REPORT` 报表网格（行角色 + 单元格 + 分组 + 聚合），
  布局/打印走 `tk_report_layout` 多页路径（见 `docs/REPORT.md`）。

`.frf` 只是迁移来源，不是存储格式：导入后用 `.ctkt` / `.ctks` 保存和编辑。

## 用法

```
ctkt_tool import-frf 出厂磅单.frf 出厂磅单.ctkt --paper 190x90 --cpi 17 --lpi 6 --vars examples/frf_vars_weigh.txt
```

取舍和警告打印到 stderr；也可输出 `.ctks` 文本脚本直接查看。变量表 `名称=路径[,shrink]`，`shrink` 表示数值字段放不下时压窄字宽而不是截断。

常用选项：

| 选项 | 含义 |
|---|---|
| `--paper 190x90` / `--paper auto` | 纸张宽×高（mm）；带 Band 报表可省略或 `auto`：从 `.frf` 文件头读（A4 纵/横都能读） |
| `--cpi 10/12/17`、`--lpi 6/8` | 字符网格密度；默认 17cpi/6lpi |
| `--src-dpi 96` | `.frf` 坐标的 dpi；默认 96（未用原程序打印核实，见下） |
| `--base-font-pt 10` | 正文字号，用来换算倍宽；默认 10 |
| `--line-pen 28` | 线宽（0.01mm）；默认 28 |
| `--no-snap-lines` | 线条不吸附网格，保持原位置（文字仍吸附） |
| `--name TEMPLATE` | 模板名；默认 `imported` |
| `--vars map.txt` | 变量表；坏行/重复名/未知后缀会报行号并退出 |
| `--allow-incomplete` | 对象链不完整（文件被截断）时仍写出部分模板；默认拒绝 |

库接口见 `cticket.h` 第 11 节（`TkFrfOptions` / `TkFrfReport`）。`TkFrfReport.incomplete` 为 1 表示对象链在文件
结束前中断：已导入的对象仍可用，但源文件里其后的内容没有导入，调用方应提示用户。

## 转换规则

| .frf 对象 | 结果 |
|---|---|
| Memo，整框只含一个 `[变量]` | `FIELD`，路径取变量表 |
| Memo，静态文字与 `[变量]` 混合（如 `单号：[单号]`） | `TEXT` + `TK_ELEM_F_TEXT_TEMPLATE`，文字改写为 `单号：{id}` |
| Memo，纯静态文字 | `TEXT`，只占自己需要的格数（居中的按框宽） |
| Memo，窄而高（高 > 3×宽）且含 ≥2 个字 | 竖排 `TEXT`（`vertical=1`，`maxRows`=字数），占 2 格宽 |
| Memo，字号 ≥ 1.5 倍正文 | `scale = round(字号/正文字号)`（上限 4），并设 `fontHeight` |
| Line（水平/垂直） | `LINE`，端点吸附到格线（`TK_FRF_NO_SNAP_LINES` 可关闭） |
| Band / 图片 / 子报表等未识别类型 | 跳过该对象并告警，**继续沿对象链导入后面的 Memo**，不会在第一个 Band 处丢掉整份报表 |

版面吸附：x/y 直接按 `tk_grid_x/tk_grid_y` 的逐格取整公式求最近的列/行（不是用四舍五入后的格宽累加，
避免整页漂移）；文字落在其所在横向格带（上下两条水平线之间）的中间行；不在任何格带内的文字（标题、日期行）
按纵向中心相差不到 3/4 行归为同一行；紧贴左侧竖线的文字空一格；字段宽度取到右侧竖线。

**不会静默丢内容**。以下情况都写入 `TkFrfReport.warnings`：纸外对象、斜线、双线（按单线）、未识别的对象类型、未映射的变量
（保留为字面 `[名字]`）、字体样式字非 0（粗体等未应用）、未识别字号、标签放不下所在单元格、竖排注脚在当前 cpi 下放不下两列。
对象链在文件结束前中断（缺少 `FE FE FF` 链尾、`next` 指向文件外或成环）时，`incomplete=1` 并告警；已导入的对象仍返回。
放不下的静态标签仍会生成（并告警），印出时 `TkLayoutInfo.truncatedTexts` 也会报告，`tkw_print` 默认拒绝带截断的打印。

## 带 Band 报表 -> 报表网格（0.6.0）

文件里存在 Band 对象时自动走报表路径，产出 1 个 `TK_ELEM_REPORT`（每模板至多 1 个）：

| FastReport Band | 行角色 |
|---|---|
| ReportTitle(0) | 题头（仅首页） |
| PageHeader(2)、MasterHeader(4) | 页头（含列标题行，逐页重复） |
| PageFooter(3) | 页脚（钉底） |
| MasterData(5) | 明细 |
| MasterFooter(6) | 合计 |
| GroupHeader(16) / GroupFooter(17) | 分组头 / 分组小计（层号按纵向顺序） |
| 其余类型码 | 跳过并告警 |

- Memo 按纵向中心归属 Band，Band 内按吸附行聚类成行；**空 Band 不产生行**（纯统计报表：空 MasterData +
  只有列头与合计也能用）。流式区域、轨道宽度、行高均从原稿几何换算。
- 公式翻译：`[PAGE#]`→`{page.no}`、`[TOTALPAGES]`→`{page.count}`、`[LINE#]`→`{line}`、`[COUNT()]`→`{count}`、
  `[SUM/AVG/MIN/MAX([数据集."字段"])]`→`{sum|avg|min|max:路径}`（经变量表）、
  `[FormatFloat('0.00',[ [SUM(a)]/[SUM(b)] ])]`→`{sum:a}/{sum:b}`（均价；格式非 0.00 告警后按字段声明处理）。
- 分组行里命中分组条件的 `[变量]` → `{groupK}`；分组**条件名**留在告警里，**分组字段路径由宿主在布局/打印时**
  经 `TkReportLayoutOptions.groupBy` / `TkPrintJob.ropt` 指定（业务决定，库不猜）。
- **聚合参数免映射可用**：变量表没有该条目时，默认取最后一个点后的字段名映射为 `items[].<字段>` 并告警。
- 未映射的普通变量按**原文字面保留**（连同方括号），与单页路径一致。
- 纸张：`--paper auto`（或库接口 `paperW/H=0`）从 `.frf` 文件头读，读不出报 `TK_E_PAPER`；
  A4 纵向（210x297）与横向（297x210）都能读。
- 明细字段经变量表映射到 `items[].*`；第二数据集（如皮重库）映射到 `tares[].*` 等——同一模板内全部
  `[]` 路径必须同组（见 `docs/REPORT.md` 布局规则）。

## 已验证与未验证

已验证（`tests/test_frf.c`，ASan/UBSan 下，32128 项）：
- 真实的 `出厂磅单.frf`（39 个 Memo + 18 条 Line）：元素数量/类型/内容、版面不越界、数据排版无截断（17cpi）、
  同输入两次导入字节相同、保存读回往返。
- 真实的 `统计报表.frf`（4 个 Band + 17 个 Memo）与 `一级分类统计报表.frf`（6 个 Band + 28 个 Memo，
  GroupHeader 条件 / GroupFooter 小计 / FormatFloat 均价）：Band -> 报表网格、角色序列、聚合/页码/分组键翻译、
  真实数据布局的小计与合计数值、分组路径缺失的定位。
- 链截断（去掉链尾）返回 `incomplete=1`；线条端点与文字左边界落在精确的 `tk_grid_x/y` 格线上。
- 全部前缀截断、2 万+ 次随机字节变异、2000 次全随机输入不崩溃、不越界。

**未验证 / 已知限制**
- 真实样本：单页 1 份（出厂磅单）；带 Band 夹具 2 份（统计报表、一级分类统计报表）。二进制布局（对象链、字段偏移、字体块）是从它们逆向出来的；
  其它 FastReport 版本、压缩保存的 `.frf`、含图片/表格/子报表的报表不保证可读，遇到会返回 `TK_E_FORMAT` 或跳过并报告。
- Memo 的 `flags` 各位、字体样式字、Memo 自带边框的含义未被样本证实，导入时忽略（样式字非 0 会告警）。
- 像素→毫米按 `srcDpi`（默认 96）换算；这是假设，需拿原程序实际打印的一张纸叠比确认。
- 吸附到字符网格必然改变版面：表格行高会变成整数行（原 7.4mm 的行在 6lpi 下变成 1 行或 2 行）。导入结果是"可用的起点"，不是像素级复刻。
- 12cpi 及以下，原稿里 `车辆轴数` 这类 4 字标签放不进它的单元格（导入时会告警）；17cpi 能完整放下。
