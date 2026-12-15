# cticket 接口总览（0.6.1）

唯一的公开头文件是 `include/cticket.h`（单文件发布形态为 `dist/cticket.h`）。本文是它的导读：
先看约定与易错点，再看典型流程。**函数的精确语义以头文件注释为准**；`tools/check_api.py`
（`build.sh` 自动运行）保证头文件与实现一一对应、命名与返回类型符合下面的约定。

## 1. 分区（与头文件章节号一致）

| 节 | 内容 | 前缀 / 入口 |
|---|---|---|
| 1 | 基础类型、版本、错误文本 | `TkResult` `TkUnit` `TkRect` · `tk_version` `tk_strerror` `tk_free` |
| 2 | 字段表（键值数据源） | `tk_fields_*` |
| 3 | 模板模型：元素 / 表格 / 图片 / 字段字典 / 字符网格 | `tk_template_*` `tk_grid_*` |
| 4 | 报表网格模型（`TK_ELEM_REPORT`）：轨道 / 行角色 / 单元格 / 合并 / 分组 | `tk_report_*`（除布局） |
| 5 | 模板文件 `.ctkt` | `tk_template_load/save`（+`_mem`） |
| 6 | 显示列表与单页布局 | `tk_dl_*` `tk_layout` |
| 7 | 报表布局（一次产出全部页） | `tk_report_layout` `tk_report_pages_*` |
| 8 | 命中测试与校验 | `tk_elem_bounds` `tk_hit_test` `tk_validate` |
| 9 | 光栅器（预览 / 光栅打印共用） | `tk_raster_render` `tk_bitmap_free` `tk_mm_to_px` |
| 10 | 打印机校准配置 | `tk_profile_*` |
| 11 | FastReport 2.x 导入 | `tk_import_frf` |
| 12 | 可视化编辑器核心（与 UI 框架无关） | `tked_*` |
| 13 | Win32 后端（仅 `!CTICKET_OMIT_WIN32`） | `tkw_*` |

数据流：`模板 + 字段表 → tk_layout / tk_report_layout → 显示列表 → 光栅器 / 打印后端`。
版面只在布局这一步决定，后端只消费显示列表。

## 2. 约定速查（C1–C12，完整文字见头文件开头）

| 编号 | 约定 | 一句话 |
|---|---|---|
| C1 | 返回值 | 可失败函数返回 `TkResult`，产出走 out 参数；失败时 out 置 NULL/0，无需释放 |
| C2 | 参数顺序 | 输入(const) → 选项(可 NULL) → 主输出 → 附加统计输出(`info`/`report`，可 NULL) |
| C3 | 所有权 | `_new/_load/tk_layout/tk_raster_render/_dump` 产出归调用方；`_get/_at/_cell` 是借用；`set/add/update` 拷贝入参 |
| C4 | 字符串 | UTF-8，NUL 结尾，输入 NULL ≡ 空串 |
| C5 | 单位 | 长度 `TkUnit`=0.01mm；网格 (row,col,span)；像素只在位图与 dpi 接口出现 |
| C6 | 位图 | 1bpp，高位在前，行 4 字节对齐，自上而下，1=黑 |
| C7 | 线程 | 无全局状态；同一对象不可并发修改；`tkw_preview_*` 限窗口线程 |
| C8 | 选项结构 | 可为 NULL；先 `memset` 0 再填 |
| C9 | 下标基准 | **0 起**，除页号与 `copyIndex`（见 §3） |
| C10 | 失败值 | `*_count` 无效返回 0；借用指针函数无效返回 NULL；二者不区分“没有”与“无效” |
| C11 | 布尔值 | 用 `int`：入参非 0 即真，返回只会是 0 或 1；位标志 `uint32_t`；结构体开关 `int32_t` |
| C12 | 命名 | `tk_` 核心 · `tked_` 编辑器 · `tkw_` Win32 · `tkI_` 内部（不属公开接口） |

## 3. 易错点

1. **页号 1 起，其余下标 0 起。** `tk_report_pages_at(pg, 1)` 是第一页；`tk_dl_op(dl, 0)` 是第一条指令；
   `tkw_preview_set_page` 也是 1 起。另一个例外是 `TkLayoutOptions.copyIndex`（注入 `copy.index`，**1 起**），
   而 `tk_template_set_copy_name/copy_name` 的 `copyIdx` 是 **0 起**——同一个“第几联”，两处差 1。
2. **报表模板不能用 `tk_layout` / `tkw_preview_set_source`。** 前者只排报表网格之外的元素，
   被跳过的报表元素计入 `TkLayoutInfo.ignoredReports`（>0 即误用）；预览请用 `tkw_preview_set_report`，
   布局请用 `tk_report_layout`。
3. **借用指针的生存期。** `tk_template_elem_at` 的字符串、`tk_report_pages_at` 的显示列表、
   `tked_status` 等都是借用：下次修改同一对象、或释放其所有者后失效。
4. **`tked_template_const()` / `tked_template()` 的指针会被撤销 / 重做 / `tked_rollback` 替换**，每次事件处理后重新获取；
   元素 id 在快照恢复后会重新变密（1..n），不要跨撤销长期保存。读（保存、打印、查询）一律用只读的
   `tked_template_const()`；可写的 `tked_template()` 只在 `tked_begin`…`tked_commit` 之间直接修改时使用，
   其余时候改它会绕过撤销栈。
5. **`TkLayoutInfo.truncatedTexts > 0` 表示有内容没印全**（金额被截断是事故）。打印默认在出纸前返回
   `TK_E_TRUNCATED`；确需放行用 `TK_PRINT_ALLOW_TRUNCATE`。
6. **`tked_copy_sel` 返回 `TkResult`**：无选中是 `TK_OK` 的空操作（与 `tked_paste` 对称），预览模式
   `TK_E_INVALID_ARG`，内存不足 `TK_E_NOMEM` 且**旧剪贴板原样保留**。要在复制之后做破坏性操作（剪切 = 复制 + 删除）
   的宿主必须检查返回值，复制没成功就不要删。

## 4. 典型流程

### 4.1 单页票据：建模板 → 填字段 → 布局 → 光栅

```c
#include <string.h>
#include "cticket.h"

int render_one(void) {
    TkTemplate *tpl = NULL; TkFieldSet *fs = NULL;
    TkDisplayList *dl = NULL; TkBitmap *bm = NULL;
    TkElemDesc d; int32_t id; int rc = 1;

    if (tk_template_new(NULL, &tpl) != TK_OK) goto done;        /* NULL = 默认纸张/网格 */
    memset(&d, 0, sizeof d);                                    /* C8：先清零再填 */
    d.type = TK_ELEM_FIELD; d.text = "customer"; d.row = 2; d.col = 5; d.span = 20;
    if (tk_template_elem_add(tpl, &d, &id) != TK_OK) goto done;

    if (tk_fields_new(&fs) != TK_OK) goto done;
    if (tk_fields_set(fs, "customer", "张三") != TK_OK) goto done;

    {
        TkLayoutInfo info;
        if (tk_layout(tpl, fs, NULL, &dl, &info) != TK_OK) goto done;
        if (info.truncatedTexts > 0) goto done;                 /* 有内容没印全 */
    }
    if (tk_raster_render(dl, 300, 300, NULL, &bm) != TK_OK) goto done;   /* glyph=NULL 不画文字 */
    rc = 0;
done:
    tk_bitmap_free(bm); tk_dl_free(dl); tk_fields_free(fs); tk_template_free(tpl);
    return rc;                                                  /* 各 free 都接受 NULL */
}
```

### 4.2 报表：多页，一次取全

```c
int report_pages(const TkTemplate *tpl, const TkFieldSet *fs) {
    TkReportLayoutOptions ro; TkReportPages *pg = NULL; TkReportInfo ri;
    int32_t p, n;
    memset(&ro, 0, sizeof ro);
    ro.groupBy[0] = "items[].goods";                 /* NULL = 用模板存的分组路径 */
    if (tk_report_layout(tpl, fs, &ro, &pg, &ri) != TK_OK) return 1;
    n = tk_report_pages_count(pg);
    for (p = 1; p <= n; p++) {                       /* 页号从 1 起 */
        const TkDisplayList *dl = tk_report_pages_at(pg, p);   /* 借用，随 pg 释放而失效 */
        (void)dl;                                    /* 交给光栅器 / 打印后端 */
    }
    tk_report_pages_free(pg);
    return ri.divZero + ri.badNumbers;               /* 数值问题计数，非 0 应提示用户 */
}
```

### 4.3 存取模板

```c
TkTemplate *tpl = NULL;
if (tk_template_load("invoice.ctkt", 0, &tpl) == TK_OK) {   /* flags: 0 或 TK_IO_ALLOW_NEWER */
    /* ...编辑... */
    tk_template_save(tpl, "invoice.ctkt");
    tk_template_free(tpl);
}
```

### 4.4 导入 FastReport 报表

```c
TkFrfOptions fo; TkFrfReport rep; TkTemplate *tpl = NULL;
memset(&fo, 0, sizeof fo);
fo.conv = my_gbk_to_utf8;  fo.convUser = NULL;               /* 含中文必填 */
if (tk_import_frf(data, len, &fo, &tpl, &rep) == TK_OK) {
    if (rep.warnCount > 0 || rep.incomplete) { /* 把 rep.warnings 展示给用户 */ }
}
```

### 4.5 编辑器宿主循环

```c
TkEd *ed = NULL; TkEdEvent ev; TkDisplayList *dl = NULL;
tked_new(tpl, sample, &ed);                                  /* 深拷贝模板 */
memset(&ev, 0, sizeof ev);
ev.type = TKED_EV_LDOWN; ev.x = TK_MM(30); ev.y = TK_MM(20); /* UI 负责像素→纸面换算 */
{
    uint32_t redraw = tked_event(ed, &ev);
    if (redraw & TKED_REDRAW_PAGE) { tked_render(ed, &dl); /* 画 dl */ tk_dl_free(dl); dl = NULL; }
}
tk_template_save(tked_template_const(ed), "out.ctkt");       /* 只读访问；每次取，不长期持有 */
tked_free(ed);
```

## 5. 所有权速查

| 产出（来自） | 释放 |
|---|---|
| `TkTemplate`（`tk_template_new/load/load_mem`、`tk_import_frf`） | `tk_template_free` |
| `TkFieldSet`（`tk_fields_new`） | `tk_fields_free` |
| `TkDisplayList`（`tk_layout`、`tked_render`） | `tk_dl_free` |
| `TkReportPages`（`tk_report_layout`） | `tk_report_pages_free`（其中的页是借用，不要单独 `tk_dl_free`） |
| `TkBitmap`（`tk_raster_render`） | `tk_bitmap_free` |
| `char *`（`tk_dl_dump`）· `void *`（`tk_template_save_mem`） | `tk_free` |
| `TkEd`（`tked_new`） | `tked_free` |
| `TkGlyphRasterizer`（`tkw_glyph_gdi_create`） | `tkw_glyph_gdi_destroy` |
| 预览窗口（`tkw_preview_create`） | 销毁窗口句柄（窗口线程） |

## 6. 接口改动的取舍（本轮已决策）

评判标准：**只做能消除真实误用或不一致、源码兼容、且不制造“第二种做法”的改动**；破坏性改动和纯形式统一不做。

| # | 现状 | 决定 | 理由 |
|---|---|---|---|
| 1 | `tked_copy_sel` 返回 `void` | **做**：改返回 `TkResult` | 不只是风格问题——`Ctrl+X` 在复制失败时照样删除选区，内存不足会丢元素（已修并加回归用例）。忽略返回值的旧调用源码兼容 |
| 2 | 页号 1 起、其余 0 起（C9） | **不做** | 改语义会让旧调用静默错一页；另加 `tk_report_pages_get(pg, idx0)` 会让同一件事有两种写法，反而更乱。靠 C9 与 §3 第 1 条写明 |
| 3 | `tk_report_` 前缀跨模型（节 4）与布局（节 7） | **不做** | 要改约 20 个公开符号并留兼容宏，换来的只是前缀更整齐；分区索引已说明归属，代价大于收益 |
| 4 | `tk_dl_paper` 返回 `void`，违背 C1 | **做**：改返回 `TkResult`（`dl` 为 NULL → `TK_E_INVALID_ARG`，out 置 0） | 一个调用点、源码兼容；不引入 `_w/_h` 两个新函数 |
| 5 | `tked_template()` 可写指针，直接改会绕过撤销 | **做**：新增只读 `tked_template_const()`，示例与文档的读操作全部改用它；`tked_template()` 保留，限定在 begin/commit 之间用 | 让“只读”体现在类型上，而不是靠文档提醒；只增不改 |
| 6 | 布尔值 `int`（C11）与结构体 `int32_t` | **不做** | 两者在所有目标平台上同类型，统一没有收益 |
