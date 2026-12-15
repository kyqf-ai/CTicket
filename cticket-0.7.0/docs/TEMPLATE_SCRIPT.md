# 模板文本脚本（.ctks）

没有可视化编辑器时，用文本脚本编写和修改模板：

```sh
ctkt_tool build invoice.ctks invoice.ctkt     # 脚本 -> 模板
ctkt_tool dump  invoice.ctkt invoice.ctks     # 模板 -> 脚本（可反复往返，.ctkt 逐字节相同）
```

出错时会指出行号：`invoice.ctks: line 12: unknown key 'txt' for 'text'`。
完整示例见 `examples/templates/invoice.ctks`（由示例模板导出，脚本编译回去与原文件逐字节相同）。

## 边写边看：实时预览

Windows 上用 `cticket_live`（`examples/live_preview.c`）：

```bat
cticket_live my.ctks my_data.txt [联序号]
```

保存 `.ctks` 或数据文件后约 1 秒自动刷新。写错时窗口保留上一次正确的版面，底部显示 `脚本错误: line 12: unknown key 'txt' for 'text'`；
改对后自动恢复。**点击**版面上的元素会用虚线框选中，并显示它对应的脚本语句、`脚本第 N 行`、纸面坐标与网格行列，
点在表格上还会显示单元格及其绑定。刷新后选择按位置自动跟随。键盘：F5 重新加载，←/→ 切换联。

典型流程：编辑器里打开 `.ctks`，旁边放着 `cticket_live`；在预览里点一下要改的元素 → 看提示的脚本行号 → 改完保存 → 看结果。

## 语法

- 一行一条语句；`#` 开头为注释（不支持行尾注释）。
- 语句 = 关键字 + 若干 `key=value`，用空格分隔。值含空格或特殊字符时用双引号；引号内支持 `\\ \" \n \r \t \xHH`。
- **长度一律是毫米，最多两位小数**（即 0.01mm 精度），例如 `241.30`、`-0.5`。
- `template` 必须是第一条语句；其余语句的顺序即元素的叠放顺序（后写的在上层，布局时按“图片 → 表格线 → 线 → 文本”分层绘制）。
- 未知关键字、未知键、缺少必填键、数值非法都会报错，不会被静默忽略。

## 语句一览

| 语句 | 必填键 | 可选键（默认值） |
|---|---|---|
| `template` | `paper=宽x高` | `name` `copies`(1) `cpi`(10/12/17，默认10) `lpi`(6/8，默认6) `origin=x,y`(0,0) `font` `fh` |
| `copy` | `index` | `name` |
| `decl` | `name` | `sample` `desc` `fmt`(聚合数值格式，如 "%.2f") |
| `text` | `row col span text` | `align`(left/center/right) `overflow`(clip/shrink) `font fh fw color` `scale`(1..4) `vertical`(0/1) `rows` `expand`(0/1) |
| `field` | `row col span path` | 同 `text`，但没有 `expand` |
| `line` | `x0 y0 x1 y1`（须水平或垂直） | `pen`(0.14) `color` `vertical`（仅点线需要） |
| `table` | `left top right bottom rows cols` | `rowh pen header repeat align font fh fw color` |
| `colw`（作用于上一个 table） | `index width` | |
| `cell`（作用于上一个 table） | `row col path` | |
| `image` | `left top right bottom` | `w h hex color`（`hex` 为 1bpp 位图，行首 4 字节对齐） |
| `report`（0.6.0，每模板至多 1 个） | `left top` | `right`(0=纸宽) `bottom`(0=纸高-10mm) `pen`(0) |
| `rtrack`（作用于上一个 report） | `width` | |
| `rrow` | `role height` | `level`(0，仅分组行) |
| `rcell` | `row track text` | `span`(1) `rowspan`(1) `align` `overflow` `font fh fw scale color` `border`(0..15) `pen` |
| `rgroup`（作用于上一个 report） | `path` | `level` |

字符网格位置 `row/col/span` 用整数格数（见 README“版面约定”）；`fh`（字高）、线宽、表格尺寸等是毫米。
`color` 为 6 位十六进制 `RRGGBB`，亮度 ≥ 128 视为白（不打印）。

## 明细表怎么写

```
table left=5.08 top=25.40 right=233.68 bottom=72.00 rows=11 cols=5 rowh=4.23 pen=0.14 header=1 repeat=10
colw index=0 width=76.20
colw index=1 width=35.56
cell row=1 col=0 path="items[].name"     # 只写第一明细行，自动展开 repeat 行
cell row=1 col=1 path="items[].spec"
```

`header` 行不展开；`repeat` 行为明细区；数据不够留空，超出时 `TkLayoutInfo.hasMore=1`（打印时 `TkPrintReport.hasMore=1`），
用 `startIndex` 翻页。表头文字用独立的 `text` 语句叠放在表格上。

## 在程序里使用

`tools/ctkt_script.h` 是头文件即实现（static 函数，只依赖公开 API），可直接 `#include` 进自己的工具：
`cs_parse(text, &tpl, err, sizeof err)` 与 `cs_dump(tpl, FILE *)`。

## 0.2.0 扩展：倍宽、竖排、占位文字、截断

- **倍宽 `scale=2..4`**：每个字符占 `scale` 个基础格宽，字形同比加宽（针式机上是真倍宽）。`span` 仍按基础格计，
  可容纳 `span/scale` 格（向下取整）。例：`text row=0 col=0 span=20 text="磅单" scale=2`。
- **竖排 `vertical=1`**：每个非控制字符占一行（row、row+1…），列与 `span` 不变；空格占一行但不输出。
  `rows=N` 限制最多 N 个字，多出的算截断。含占位的竖排文字请设 `rows`，否则只按 1 行计占位区域。
- **占位文字 `expand=1`（仅 `text`）**：text 中的 `{路径}` 按字段表展开，`{{` `}}` 表示字面花括号；
  非法占位（`{ x}`、`{}`、未闭合）原样输出。不写 `expand` 时 text 一律按字面输出，旧模板不受影响。
  例：`text row=1 col=0 span=40 text="单号：{no}  日期：{date}" expand=1`。
- 以上键只在非默认值时才会被 `ctkt_tool dump` 写出，旧脚本往返不变。

### 截断怎么知道
文字放不下（`overflow=clip` 被截、表格单元格太窄、竖排超过 `rows`、宽度连一个字都放不下）时，
`tk_layout` 的 `TkLayoutInfo` 会给出 `truncatedTexts`（>0 即有内容没印全）、`firstTruncatedId`、`shrunkTexts`（被压窄的个数）。
`tkw_print` 默认在出纸之前预检，有截断就返回 `TK_E_TRUNCATED`；确认可以接受再设 `job.flags = TK_PRINT_ALLOW_TRUNCATE`。

## 0.6.0 扩展：报表网格（report/rtrack/rrow/rcell/rgroup）

多页报表（行角色/分组/小计/聚合/分页）用报表网格表达，语义与布局规则见 **`docs/REPORT.md`**：

```
template name="明细报表" paper=297.00x210.00 cpi=17 lpi=6
report left=5.98 top=8.47 right=0 bottom=0 pen=0
rtrack width=35.86
rtrack width=23.90
rrow role=page_header height=4.23
rrow role=detail height=4.23
rrow role=total height=4.23
rcell row=0 track=0 span=1 rowspan=1 align=center overflow=clip text="单号"
rcell row=1 track=0 span=1 rowspan=1 align=center overflow=shrink text="{items[].id}"
rcell row=2 track=0 span=2 rowspan=1 align=right overflow=clip text="合计  {count}车"
rgroup level=0 path="items[].name"        # 分组路径：模板可存默认值，布局时 TkReportLayoutOptions.groupBy 可覆盖
```

- `role` 取值：`title`（题头，仅首页）/ `page_header`（每页页头）/ `group_header` / `detail`（明细）/
  `group_footer`（分组小计）/ `total`（合计，末页一次）/ `page_footer`（页脚钉底）；`height=0` 取 1 行网格行高。
- 单元格 `text` 是一段可混写变量的文字：`{items[].net}`、`{count}`、`{sum:items[].net}`（avg/min/max 同）、
  `{sum:a}/{sum:b}`（均价）、`{line}`（明细行号）、`{page.no}`/`{page.count}`、`{group1..4}`（分组键值）、`{{`/`}}` 字面花括号。
  数字格式取该字段 `decl ... fmt="%.2f"` 的声明，没有则 `%.2f`。
- `border` 是四边边框位掩码：1=上 2=下 4=左 8=右（0..15）；报表网格不自动画格线，要线就设 `border`。
- `rtrack`/`rrow`/`rcell` 作用于上一个 `report`；`dump` 导出的顺序：轨道全部 → 行全部 → 单元格（按行列升序）→ 分组。
- 含报表网格的模板布局必须用 `tk_report_layout`（多页），`tk_layout` 单页路径会忽略报表元素；
  `ctkt_tool build/dump` 往返含报表网格逐字节相同。
