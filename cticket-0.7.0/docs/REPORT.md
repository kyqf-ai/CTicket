# 报表网格与多页报表（0.6.0）

本文覆盖表格模型、分页、汇总、单任务多页打印与 A4 纸型。
磅单继续走普通模板 + `TK_ELEM_TABLE`；**多页报表**（题头/页头/分组/明细/小计/合计/页脚、A4 或针打）
用 `TK_ELEM_REPORT` 报表网格。

## 1. 什么时候用报表网格

| 特征 | 普通模板（TEXT/FIELD/TABLE） | 报表网格（TK_ELEM_REPORT） |
|---|---|---|
| 页数 | 1 页（明细溢出由调用方循环） | 任意多页，一次排版全部产出 |
| 行角色 | 无 | 题头/页头/分组头/明细/小计/合计/页脚 |
| 聚合 | 无 | `{sum:}` `{avg:}` `{min:}` `{max:}` `{count}` |
| 单元格 | 只能绑定字段路径 | 一段可混写变量的文字 + 样式 + 跨行跨列 |
| 适用 | 磅单、单页票据 | 明细报表、分类统计报表、皮重查询等 |

每个模板**至多 1 个** `TK_ELEM_REPORT`（第二个返回 `TK_E_INVALID_ARG`）。
`tk_layout`/`tkw_print` 的单页路径会**忽略**报表元素；含报表元素的模板必须走
`tk_report_layout`（预览：`tkw_preview_set_report`）。

## 2. 模型

- **流式区域** `TkElemDesc.rect`：`left/top` = 内容起点；`right` = 右边界（轨道从 left 依次排开，
  0 = 纸宽）；`bottom` = 换页线（内容排到该线即换页，0 = 纸高减 10mm）。
- **列轨道**：宽度 0.01mm，`tk_report_track_add/insert/remove/set_width`。轨道总数即网格列数。
- **行**：`TkRRow{role, height, groupLevel}`，按添加顺序即输出顺序。`height=0` 取 1 行网格行高。
- **单元格**：`TkRCell{row, track, rowSpan, colSpan, text, 字体/字号/字重/对齐/溢出/倍宽/颜色, border, borderPen}`。
  - `border` 是四边位掩码 `TK_RB_TOP/BOTTOM/LEFT/RIGHT/ALL`，默认无边框；
    报表网格**不自动画格线**，要线就给单元格设边框（与旧表格元素一致：线是元素的事，格子说了算）。
  - `text` 里 `{{` `}}` 是字面花括号。
- **分组路径**：`tk_report_set_group(t, id, level, "items[].goods")`，最多 `TK_RGROUP_MAX=4` 层；
  模板里存的只是**默认值**，布局时 `TkReportLayoutOptions.groupBy` 可逐层覆盖。

### 行角色

| 角色 | 输出时机 |
|---|---|
| `TK_ROLE_TITLE` | 题头：仅第 1 页页首 |
| `TK_ROLE_PAGE_HEADER` | 每页页头（含列标题行）：逐页重复 |
| `TK_ROLE_GROUP_HEADER` | 每个分组段开始（`groupLevel` 层） |
| `TK_ROLE_DETAIL` | 每条明细数据输出一组（可多行） |
| `TK_ROLE_GROUP_FOOTER` | 每个分组段结束 = 分组小计 |
| `TK_ROLE_TOTAL` | 合计：末页、全部明细之后一次 |
| `TK_ROLE_PAGE_FOOTER` | 每页页脚：钉在流式区域底部 |

## 3. 单元格文字令牌

| 令牌 | 含义 | 允许的行 |
|---|---|---|
| `{路径}` | 取字段（明细列写 `items[].name`，按当前明细条绑定） | 任意 |
| `{count}` | 当前作用域明细条数 | 分组头/小计/合计 |
| `{sum:路径}` `{avg:路径}` `{min:路径}` `{max:路径}` | 聚合，作用域 = 当前分组段或全表 | 分组头/小计/合计 |
| `{sum:a}/{sum:b}` | 两聚合相除（均价），用【未舍入】的累加值相除（0.6.1 十进制定点）；分母 0 或分母侧无有效值 → 空串并计 `info->divZero` | 分组头/小计/合计 |
| `{line}` | 明细序号（从 1 起，跨页连续） | 仅明细 |
| `{page.no}` `{page.count}` | 页码 / 总页数，库注入 | 任意 |
| `{group1}..{group4}` | 当前分组键值（第 K 层） | 分组行，且 K-1 ≤ 行的分组层 |

聚合参数必须是明细路径（含 `[]`）；数字格式取该字段声明里的 `fmt`（`TkFieldDecl.fmt`，如 `"%.2f"`），
没有或不合规默认 `%.2f`；`{count}` 恒整数。聚合按十进制定点计算（0.6.1）：值必须是严格十进制（`0x10`、`nan`、指数、千分位、纯空白、超范围都算坏数），只在输出时四舍五入一次（恰好一半远离零）；坏数跳过并计入 `info->badNumbers`，绝不进合计。
违反"允许的行"约束返回 `TK_E_FORMAT`，`info->badRow/badTrack` 指向第一个出错的单元格
（`TK_RLAYOUT_DESIGN` 设计模式下保留 `{字面}`，不报错）。

## 4. 布局（tk_report_layout）

```
tk_report_layout(tpl, fields, opt, &pages, &info)
  opt->groupBy[K]  覆盖模板第 K 层分组路径（NULL = 用模板存的）
  pages: tk_report_pages_count / tk_report_pages_at(pg, 1..N) / tk_report_pages_free
```

两遍排版：先按分组路径把明细**连续相同值**分段（宿主负责排序），展开行实例并算出总页数，
再逐页生成显示列表。页面规则：

- 题头仅首页；页头逐页重复；页脚钉底；**格外元素**（流式区域外的线条/静态文字）每页原位重复。
- 孤儿控制：分组头与其后第一条明细同页；分组小计/合计/页脚不跨页。
- 明细行、行高过整页可用高度 → `TK_E_PAPER`。
- 全部 `[]` 路径（明细与聚合）必须在同一个明细组（如都是 `items[]`）；
  模板存在分组行而没有可用的分组路径 → `TK_E_FORMAT`（`badRow` 定位）。

`TkReportInfo`：`pageCount / detailTotal / groupRuns / missingFields / truncatedTexts /
shrunkTexts / divZero / badNumbers / badRow / badTrack`。

## 5. 合并 / 拆分（Word 行为）

- `tk_report_merge(t, id, r0, t0, r1, t1)`：矩形内必须被现有单元格**完整覆盖**（部分相交 →
  `TK_E_RANGE`）；左上格扩大跨度，其余格子的内容以空格依次并入后删除。
- `tk_report_split(t, id, row, track)`：
  - 命中已合并格（任一跨度 >1）→ 还原为 1x1，内容留在左上；
  - 命中普通格 → 在 `track+1` 处**插入一条等宽轨道**（即插入一列），跨越新轨道的格子
    `colSpan+1`，右侧格子右移。
- 插入/删除轨道与行时单元格的归属调整：先处理跨越者，再移动起点，最后删整体位于其中的。
- 编辑器事务里每步可撤销（`tked_begin/commit/rollback` 包住以上操作）。

## 6. 文件格式与脚本

- `.ctkt` 升到 **v3**：新魔数 `CTK3`，报表元素后紧跟 `RGRP` 块（画笔、轨道、行、单元格、分组）。
  **旧库硬拒绝新文件**（不会跳过报表数据后静默显示）；0.6.0 兼容读旧 `CTKT` v1/v2。
- 脚本语句（`docs/TEMPLATE_SCRIPT.md`）：

```
report left=5.98 top=8.47 right=0 bottom=0 pen=0
rtrack width=35.86                       （作用于上一个 report，追加）
rrow role=page_header height=4.23        （role 同 TkRowRole 名；分组行加 level=N）
rcell row=0 track=0 span=6 rowspan=1 align=center overflow=clip text="合计  {count}车"
rgroup level=0 path="items[].goods"
decl name="items[].net" sample="4.34" desc="" fmt="%.2f"    （fmt 供聚合数值格式）
```

`build`/`dump` 往返逐字节相同（含报表网格）。

## 7. 打印与预览

- `TkPrintJob.ropt`：模板含报表元素时传 `TkReportLayoutOptions`（分组覆盖）。**一个打印任务输出
  全部页**（`copies` 联数仍有效：每联完整输出全部页），不再一页一个任务反复弹保存框。
- A4 尺寸自动按标准纸型提交并支持**横向**（明细类报表 297x210 亦可直接打印）。
- 预览窗口：`tkw_preview_set_report(h, tpl, fields, ropt)`（`set_source` 会漏掉报表内容），
  `tkw_preview_set_page` 翻页（自动夹到 `[1, 总页数]`）。

## 8. 编辑器核心现状

0.6.0 的编辑器核心对报表元素支持：整体选择/移动/拷贝（`tk_report_copy` 深拷贝，剪贴板可用）、
渲染（设计 = DESIGN 单页、空数据按 1 条明细展开；预览 = 真实排版第 1 页）。
**单元格级编辑**（框选单元格、拖轨道线、右键合并拆分、字段拖放进格）属方案阶段 2，尚未实现；
现阶段单元格内容经脚本或 `tk_report_cell_add/update` 修改。

## 9. FastReport（.frf）带 Band 报表导入

`tk_import_frf` 双路径：文件里有 Band 对象时自动转成 `TK_ELEM_REPORT`（无 Band 的单页磅单
仍是旧路径）。Band kind → 行角色映射：

| FastReport Band | 角色 |
|---|---|
| ReportTitle(0) | TITLE |
| PageHeader(2)、MasterHeader(4) | PAGE_HEADER（列标题行逐页重复） |
| PageFooter(3) | PAGE_FOOTER |
| MasterData(5) | DETAIL |
| MasterFooter(6) | TOTAL |
| GroupHeader(16) / GroupFooter(17) | GROUP_HEADER / GROUP_FOOTER（层号按纵向顺序） |
| 其余类型 | 跳过并告警 |

- Memo 按纵向中心归属 Band，Band 内按吸附行聚类成行；**空 Band 不产生行**（统计报表的空
  MasterData 即如此，报表只有列头与合计也能用）。
- 公式翻译：`[PAGE#]`→`{page.no}`、`[TOTALPAGES]`→`{page.count}`、`[LINE#]`→`{line}`、
  `[COUNT()]`→`{count}`、`[SUM/AVG/MIN/MAX([数据集."字段"])]`→`{sum|avg|min|max:路径}`（经变量表）、
  `[FormatFloat('0.00',[ [SUM(a)]/[SUM(b)] ])]`→`{sum:a}/{sum:b}`（格式非 0.00 告警后按字段声明处理）。
- 分组行里命中分组条件的 `[变量]` → `{groupK}`；**分组路径不落在模板里**（告警提示），
  由宿主在布局/打印时经 `groupBy`/`ropt` 指定。
- 聚合参数若未在变量表映射：**默认取最后一个点后的字段名映射为 `items[].<字段>`** 并告警
  （免变量表导入的报表也能直接布局；变量表可覆盖）。
- 未映射的普通变量按**原文字面保留**（连同方括号），与单页路径一致，告警提示。
- 大字号（如 16pt 标题）：导入为 `cell.scale=2`（加宽格）+ `cell.fontHeight`（真实字号）；
  排版端**不再叠加拉伸**——字形高度超过基础双格宽时按 `fontHeight` 原样输出，
  默认字号的票据倍宽（`scale=2`、`fontHeight=0`）仍拉宽字形填满双格。
- 聚合（`{sum:}` 等）作用域非空却一个值都取不到（路径拼错/字段表没给）：输出空串，
  但计入 `info->missingFields`（金额列静默留空是事故，必须能发现）；空数据/空组不误报。
- 纸张：`TkFrfOptions.paperW/H = 0` 时从 `.frf` 文件头读（A4 纵向 210x297、横向 297x210 都支持），
  读不出报 `TK_E_PAPER`。
- 明细类报表（车号、毛重…）经变量表映射到 `items[].*`；皮重库等第二数据集映射到
  `tares[].*`（同一模板内全部 `[]` 路径须同组）。

## 10. 宿主接线示例

```
1) tk_import_frf(.frf, vars表含 GBK conv, &tpl, &rep)      —— 告警展示给用户
2) tk_template_save(tpl, "报表模板/明细报表.ctkt")          —— 或 .ctks 脚本供人工微调
3) 查询数据 → tk_fields_set_indexed(fs, "items", i, …)
4) TkReportLayoutOptions lo = {0}; lo.groupBy[0]="items[].name"; （分组报表才需要）
   tk_report_layout(tpl, fs, &lo, &pg, &info)
5) tkw_print(&job, NULL)：job.ropt = &lo —— 一个任务打全部页
```

