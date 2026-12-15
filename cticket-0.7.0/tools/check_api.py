#!/usr/bin/env python3
"""接口一致性检查（头文件约定 C1/C3/C10/C12 的可自动检查部分）。
用法: python3 tools/check_api.py      （在项目根目录运行；build.sh 会自动调用）
任何一条不满足就以非 0 退出，并逐条列出。
"""
import glob
import os
import re
import sys

# Windows 控制台默认代码页可能无法输出中文
if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
hdr_path = os.path.join(root, "include", "cticket.h")
hdr = open(hdr_path, encoding="utf-8").read()
errors = []


def err(msg):
    errors.append(msg)


def strip_comments(t):
    return re.sub(r"/\*.*?\*/", "", t, flags=re.S)


code = strip_comments(hdr)

# ---- 1. 解析公开原型 ----
protos = {}   # name -> (返回类型, [参数文本])
# 只认行首的 CTICKET_API（"#  define CTICKET_API ..." 是宏定义，不是原型）
for m in re.finditer(r"^CTICKET_API\s+([^;(]*?)\b(\w+)\s*\((.*?)\)\s*;", code, flags=re.S | re.M):
    ret = " ".join(m.group(1).split())
    name = m.group(2)
    if name in ("defined", "__attribute__", "__declspec"):
        continue
    params = [" ".join(p.split()) for p in m.group(3).split(",")]
    if name in protos:
        err("重复声明: %s" % name)
    protos[name] = (ret, params)

# ---- 2. 与实现一一对应 ----
defs = {}
def_re = re.compile(
    r"^(?!static)(?:const\s+)?[A-Za-z_][\w\s\*]*?\b((?:tk|tked|tkw|tkI)\w*)\s*\([^;{]*\)\s*\{", re.M)
for f in sorted(glob.glob(os.path.join(root, "src", "tk_*.c"))):
    s = open(f, encoding="utf-8").read()
    for m in def_re.finditer(s):
        defs.setdefault(m.group(1), os.path.basename(f))
for n in sorted(protos):
    if n not in defs:
        err("声明了但没有实现: %s" % n)
for n, f in sorted(defs.items()):
    if not n.startswith("tkI_") and n not in protos:
        err("非 static 函数既不是 tkI_ 内部符号也没在头文件声明: %s (%s)" % (n, f))

# ---- 3. 命名前缀（C12）----
for n in protos:
    if not re.match(r"tk(ed|w)?_", n):
        err("公开符号前缀不合规: %s" % n)

# ---- 4. 返回类型规则（C1/C3/C10）----
for n, (ret, params) in sorted(protos.items()):
    if re.search(r"_(new|load|load_mem|save|save_mem)$", n) and ret != "TkResult":
        err("%s 应返回 TkResult（C1），实际 %s" % (n, ret))
    if n.endswith("_free") and ret != "void":
        err("%s 应返回 void，实际 %s" % (n, ret))
    if n.endswith("_count") and ret != "int32_t":
        err("%s 计数函数应返回 int32_t（C10），实际 %s" % (n, ret))
    # tk_grid_col_at / tk_grid_row_at 是"坐标反查"，不是元素访问器，返回 int32_t
    if n.endswith("_at") and not n.startswith("tk_grid_") and ret not in ("TkResult", "const TkDisplayList *"):
        err("%s 的 _at 应返回 TkResult 或借用指针，实际 %s" % (n, ret))

# ---- 5. tk_report_* 里的 TkTemplate 参数名统一为 tpl（tk_report_copy 的 dst/src 除外）----
for n, (ret, params) in sorted(protos.items()):
    if not n.startswith("tk_report_"):
        continue
    for p in params:
        if "TkTemplate" in p and not re.search(r"\b(tpl|dst|src)$", p):
            err("%s 的模板参数应命名为 tpl（或 dst/src）: %s" % (n, p))

# ---- 6. 分区编号连续、无字母后缀 ----
secs = re.findall(r"^/\* =+ (\d+[a-z]?)\. ", hdr, flags=re.M)
if not secs:
    err("没有找到分区标题")
else:
    for i, s in enumerate(secs, 1):
        if s != str(i):
            err("分区编号应连续且无字母后缀: 第 %d 个分区写成了 %s" % (i, s))
    idx = re.search(r"接口分区索引.*?\n(.*?)\n\*\* =====", hdr, flags=re.S)
    if idx:
        listed = re.findall(r"^\*\*\s+(\d+) ", idx.group(1), flags=re.M)
        if listed != secs:
            err("横幅里的分区索引 %s 与实际分区 %s 不一致" % (listed, secs))

# ---- 7. Win32 函数只出现在 Win32 守卫内，守卫内只有 tkw_ ----
g0 = hdr.find("#ifndef CTICKET_OMIT_WIN32")
g1 = hdr.find("#endif /* CTICKET_OMIT_WIN32 */")
if g0 < 0 or g1 < g0:
    err("找不到 CTICKET_OMIT_WIN32 守卫")
else:
    inside = strip_comments(hdr[g0:g1])
    for m in re.finditer(r"^CTICKET_API\s+[^;(]*?\b(\w+)\s*\(", inside, flags=re.M):
        if not m.group(1).startswith("tkw_"):
            err("Win32 守卫内出现非 tkw_ 函数: %s" % m.group(1))
    outside = strip_comments(hdr[:g0] + hdr[g1:])
    for m in re.finditer(r"^CTICKET_API\s+[^;(]*?\b(tkw_\w+)\s*\(", outside, flags=re.M):
        err("tkw_ 函数在 Win32 守卫之外: %s" % m.group(1))

# ---- 8. dist/cticket.h 与 include/cticket.h 必须相同（dist 存在时）----
dh = os.path.join(root, "dist", "cticket.h")
if os.path.exists(dh) and open(dh, encoding="utf-8").read() != hdr:
    err("dist/cticket.h 与 include/cticket.h 不同（重新运行 tools/amalgamate.py）")

# ---- 9. CMakeLists.txt 的版本号与头文件一致 ----
hv = re.search(r'#define CTICKET_VERSION\s+"([^"]+)"', hdr)
cv = re.search(r"project\(cticket VERSION ([0-9.]+)",
               open(os.path.join(root, "CMakeLists.txt"), encoding="utf-8").read())
if not hv or not cv or hv.group(1) != cv.group(1):
    err("版本号不一致: cticket.h 与 CMakeLists.txt")

if errors:
    print("check_api: %d 个问题" % len(errors))
    for e in errors:
        print("  - " + e)
    sys.exit(1)
print("check_api: %d 个公开函数，分区 %d 个，全部符合约定" % (len(protos), len(secs)))
