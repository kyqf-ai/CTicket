#!/bin/sh
# Linux / macOS：构建并测试全部可在非 Windows 上验证的部分，并生成示例。
#   - 纯 C 核心（-DCTICKET_OMIT_WIN32）：core layout io raster profile skeleton script fuzz hit live frf，带 ASan/UBSan
#   - Win32 层对"模拟 GDI"（tests/winmock + tools/winshim 的声明垫片）：test_win
#   - 单文件发布形态：test_dist 只编译 dist/cticket.c + dist/cticket.h，证明两个文件即可独立使用
#   - CLI 端到端：test_cli.sh 覆盖严格选项/变量表/半截文件/带 Band 报表
#   - 示例：sample_invoice / render_pbm / ctkt_tool，并校验示例脚本往返
# 用法: sh build.sh            （需要 gcc 或 clang；重新生成 dist 需要 python3）
#       BUILD=/tmp/b sh build.sh   指定构建目录（默认 ./build）
set -e
CC=${CC:-cc}
BUILD=${BUILD:-build}
SAN="-fsanitize=address,undefined -fno-sanitize-recover=undefined"
FL="-std=c99 -g -Wall -Wextra -pedantic -DCTICKET_OMIT_WIN32 -Iinclude -Isrc -Itests -Itools -Iexamples"
mkdir -p "$BUILD"

# 1. 重新生成单文件发布形态（没有 python3 时使用仓库里已有的 dist/）
if command -v python3 >/dev/null 2>&1; then python3 tools/amalgamate.py; fi

# 1b. 接口一致性检查（头文件约定 C1/C3/C10/C12：声明与实现一一对应、命名/返回类型/分区编号、dist 头同步）
if command -v python3 >/dev/null 2>&1; then python3 tools/check_api.py; fi

# 2. 纯 C 核心测试
for T in core layout io path raster profile skeleton script fuzz hit live frf editor report regress; do
  $CC $FL $SAN src/tk_*.c tests/test_$T.c -o "$BUILD/test_$T"
  printf '%-9s ' "$T"; (cd "$BUILD" && ./test_$T | tail -1)
done

# 2b. 故障注入回归（测试文件自己包含 src，以便替换分配器与 rename）
$CC $FL $SAN tests/test_robust.c -o "$BUILD/test_robust"
printf '%-9s ' "robust"; (cd "$BUILD" && ./test_robust | tail -1)

# 3. Win32 层（GDI/打印/预览）在模拟环境里真正执行；不含 -DCTICKET_OMIT_WIN32
$CC -std=c99 -g -Wall -Wextra $SAN -Iinclude -Isrc -Itests -Itests/winmock -Itools/winshim \
    src/tk_*.c tests/winmock/mock_win.c tests/test_win.c -o "$BUILD/test_win"
printf '%-9s ' "win(mock)"; (cd "$BUILD" && ./test_win | tail -1)

# 3b. Win32 源文件与示例对 winshim 声明垫片做语法检查（不链接、不运行）
for W in src/tk_win_common.c src/tk_win_font.c src/tk_win_print.c src/tk_win_preview.c \
         examples/live_preview.c examples/preview_demo.c examples/print_invoice.c examples/editor_win.c; do
  $CC -std=c99 -fsyntax-only -Wall -Wextra -Itools/winshim -Iinclude -Isrc -Iexamples -Itools "$W" || exit 1
done
printf '%-9s ' "winshim"; echo "8 个 Win32 文件语法检查通过"

# 4. 单文件发布形态：只链接 dist/cticket.c，不链接 src/
$CC -std=c99 -g -Wall -Wextra -pedantic $SAN -DCTICKET_OMIT_WIN32 -Idist tests/test_dist.c dist/cticket.c -o "$BUILD/test_dist"
printf '%-9s ' "dist"; (cd "$BUILD" && ./test_dist | tail -1)

# 5. 示例与工具
$CC $FL examples/sample_invoice.c src/tk_*.c -o "$BUILD/sample_invoice"
$CC $FL examples/render_pbm.c     src/tk_*.c -o "$BUILD/render_pbm"
$CC $FL tools/ctkt_tool.c         src/tk_*.c -o "$BUILD/ctkt_tool"
$CC $FL tests/frf_dump.c          -o "$BUILD/frf_dump"
(cd "$BUILD" && ./sample_invoice && ./render_pbm invoice.ctkt invoice_data.txt invoice_p1.pbm 100 1 0 \
   && ./ctkt_tool dump invoice.ctkt invoice.ctks && ./ctkt_tool build invoice.ctks rebuilt.ctkt && cmp invoice.ctkt rebuilt.ctkt \
   && echo "invoice.ctks -> .ctkt 往返逐字节相同")

# 6. CLI 端到端
sh tests/test_cli.sh "$BUILD/ctkt_tool" "$BUILD/frf_dump"

echo "OK: $BUILD/invoice_p1.pbm 是版面预览（PBM 格式，GIMP / ImageMagick / IrfanView 等可打开）"
