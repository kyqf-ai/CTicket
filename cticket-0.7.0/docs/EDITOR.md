# 可视化编辑器（tked_）

cticket 0.5.0 起自带**与 UI 框架无关的编辑器核心**（`src/tk_editor.c`，公开 API 见 `cticket.h` 第 12 节），
以及一个 Win32 参照程序 `examples/editor_win.c`。核心覆盖模板设计器的全部"编辑语义"：

选择（单选/加选/框选/循环）、拖动移动（格子吸附）、手柄改尺寸（跨度/线端点/表格角）、
创建（文字/字段/线条/表格）、方向键微调、跨度±、对齐、删除、复制/剪切/粘贴/再制、
撤销/重做（100 步，微调自动合并）、设计/预览切换、状态文本。

```
UI（你的程序）                          cticket
─────────────────────────────          ─────────────────────────────
鼠标/键盘 ──换算成纸面坐标──▶ TkEdEvent ─▶ tked_event() ──▶ 重绘掩码
纸面显示   ◀── tked_render() ── 显示列表 ──┘
编辑装饰   ◀── sel/handles/rubberband 数据（UI 自己画）
属性面板   ──▶ tked_update_elem / tked_begin+commit
```

## 快速上手（Win32 参照程序）

```bat
build\cticket_editor.exe                        & 新建模板（默认 9.5x11 英寸）
build\cticket_editor.exe 出厂磅单.ctkt sample_data.txt
```

| 操作 | 效果 |
|---|---|
| 拖动元素 | 移动，按格子吸附（文字落在行/列，图形对齐到格线）；**Alt = 自由移动** |
| 拖手柄 | 文字：右缘=改跨度；线条：端点（轴锁定）；表格/图片：四角改矩形 |
| 空白处拖动 | 框选；Ctrl/Shift+框选 = 在已有选择上增减 |
| Ctrl+点击 | 增减选择 |
| 双击 或 F2 | 编辑选中文字/字段的内容 |
| Del | 删除 |
| 方向键 | 微调 1 格；Shift+方向键 = 5 格 |
| `+` / `-` | 跨度 ±1 格 |
| Tab / Shift+Tab | 循环选择 |
| Ctrl+Z / Ctrl+Y | 撤销 / 重做（连续的方向键、连续的跨度调整各合并为一步） |
| Ctrl+C/X/V/D | 复制 / 剪切 / 粘贴（右下错一格）/ 再制 |
| Ctrl+A | 全选 |
| Esc | 取消拖动 → 取消选择 → 回选择工具 |
| F6 | 设计 ⇄ 预览（预览 = 用样例数据走普通布局；设计 = 缺失字段印 `{路径}`） |
| G | 网格开关 |
| Ctrl+滚轮 / 滚轮 / 右键拖动 | 缩放 / 平移 |
| Ctrl+S / Ctrl+Shift+S / Ctrl+O / Ctrl+N | 保存 / 另存 / 打开 / 新建（`.ctkt`） |

参照程序**未经真实 Windows 编译运行验证**（开发环境是 Linux）；编辑器核心本身有 690 项测试。

## 嵌入自己的程序

核心不知道窗口、像素、字体：UI 只负责三件事。

### 1. 事件翻译（像素 → 纸面坐标）

```c
TkEd *ed;
tked_new(loaded_template, sample_fields, &ed);      /* 深拷贝，编辑不影响原对象 */

/* 鼠标：客户区像素 -> 0.01mm */
TkEdEvent e; memset(&e, 0, sizeof e);
e.type = TKED_EV_LDOWN;                 /* LUP / MOVE / DBLCLICK / KEY */
e.x = (TkUnit)(client_x * paperW / shown_w);
e.y = (TkUnit)(client_y * paperH / shown_h);
e.mods = TKED_MOD_CTRL;                 /* 按住的控制键 */
uint32_t redraw = tked_event(ed, &e);
if (redraw & TKED_REDRAW_PAGE)    re-render_and_repaint();
if (redraw & TKED_REDRAW_OVERLAY) repaint_overlay_only();
/* 键盘：e.type = TKED_EV_KEY; e.key = TKED_K_...; e.mods = ... */
```

### 2. 纸面与装饰

```c
/* 纸面：显示列表（设计模式自动带 KEEP_PLACEHOLDER，缺失字段显示 {路径}） */
TkDisplayList *dl;
tked_render(ed, &dl);
/* -> 你的画布：tk_raster_render 或自绘指令 */

/* 装饰：全是纸面坐标（0.01mm），UI 换算成像素后画虚线框/小方块 */
int n = tked_sel_count(ed);
for (int i = 0; i < n; i++)
    tk_elem_bounds(tked_template_const(ed), tked_sel_id(ed, i), &box);       /* 选中框 */
TkEdHandle h[4]; int32_t hn;
if (n == 1) tked_elem_handles(ed, tked_sel_id(ed, 0), h, &hn);          /* 手柄小方块 */
TkRect band;
if (tked_rubberband(ed, &band)) { /* 框选/创建的橡皮筋矩形 */ }
```

### 3. 属性面板提交

```c
/* 元素列表面板：按 id 直接选择（0.5.1）；撤销/重做后 id 会重新变密，失效返回 TK_E_NOTFOUND */
tked_select(ed, list_selected_id, 0);              /* extend=1 相当于 Ctrl+点击 */

/* 单个元素：读取（借用）→ 改 → 提交（可撤销） */
TkElemDesc d; int32_t idx;
tk_template_elem_find(tked_template_const(ed), sel_id, &idx);
tk_template_elem_at(tked_template_const(ed), idx, &d);
d.scale = 2;                                        /* 倍宽 */
tked_update_elem(ed, &d);

/* 复杂属性（表格列宽/单元格绑定、联名、字段字典、元数据）：直接改模板 + 手动事务 */
tked_begin(ed);
{   /* 直接调 tk_template_table_set_colwidth / tk_template_set_meta / ... */
}
tked_commit(ed);                                    /* 入撤销栈 */
/* 或 tked_rollback(ed); 放弃 */
```

保存：`tk_template_save(tked_template_const(ed), path)` 后 `tked_mark_saved(ed)`；
`tked_dirty(ed)` 用于关闭前提示。

## 语义与限制

- **吸附**：文字最小分辨率是一格（行/列）；线端点与表格角吸附到 `tk_grid_x/y` 的精确格线。
  按 Alt 时图形按原始 0.01mm 移动（文字仍按格）。
- **撤销**：整模板快照（公开 API 深拷贝），上限 100 步、最旧淘汰；连续方向键/跨度调整合并为一步。
  **撤销/重做后元素 id 会重新变密（1..n）**——不要跨撤销长期持有元素 id；编辑器内部的选择按元素
  位置保持。`tked_template_const()`（只读，读操作首选）与 `tked_template()`（可写，仅限 begin/commit 之间）返回的指针在撤销/重做/`tked_rollback` 后会变，事件处理后请重新获取。
- **预览模式**禁止一切编辑（只能选择/悬停/Tab/F6/Esc），避免误改；设计模式的字段缺失值显示为 `{路径}`。
- **创建工具**（文字/字段/线条/表格）：点击 = 默认尺寸（文字跨度 4、表格 10 格 × 2 行），
  拖动 = 拖出大小；创建成功后自动回到选择工具并选中新元素。线条只支持水平/垂直（拖动时按主轴判定）。
- **表格**：编辑器只管矩形与整体移动；列宽、单元格绑定、表头/明细行数走属性面板
  （`tked_begin` + `tk_template_table_*` + `tked_commit`）。
- **图片**：可选中/移动/改矩形，不能创建（位图来自代码或旧模板）；复制粘贴保留位图。
- 事件中的坐标会被钳制到纸面范围内；线条有 0.8mm 拾取样差（可调 `tked_set_pick_tolerance`），
  手柄 1.0mm（`tked_set_handle_tolerance`）。

## 与其它模块的关系

| 模块 | 编辑器怎么用 |
|---|---|
| `tk_template_*` | 文档模型与增删改（经快照实现撤销） |
| `tk_layout` | 设计/预览两种模式的纸面渲染 |
| `tk_hit_test` / `tk_elem_bounds` / `tk_grid_*` | 命中、选中框、吸附 |
| `tkw_preview_*` | 独立的"只读预览窗口"；编辑器不依赖它（参照程序自带画布） |

## 测试

`tests/test_editor.c`（644 项，ASan/UBSan）：生命周期与深拷贝、选择/加选/框选/循环、拖动吸附
（含逐格扫描 11 个目标列）、手柄（跨度/线端点轴锁定/表格角）、创建工具全部路径、删除、微调与
合并撤销、撤销/重做/深度上限、剪贴板、Esc 取消、校验失败不留撤销步、begin/commit/rollback、
预览模式渲染与编辑封锁、对齐（纯文字与混合）、悬停/状态/编辑请求、脏标记、确定性、API 错误路径。
