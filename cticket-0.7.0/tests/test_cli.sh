#!/bin/sh
# ctkt_tool 端到端测试（POSIX sh）。用法: tests/test_cli.sh <ctkt_tool> <frf_dump>
set -u
TOOL=${1:-}
DUMP=${2:-}
if [ -z "$TOOL" ] || [ -z "$DUMP" ] || [ ! -x "$TOOL" ] || [ ! -x "$DUMP" ]; then
    echo "usage: $0 <ctkt_tool> <frf_dump>" >&2
    exit 2
fi
TMP=$(mktemp -d) || exit 2
trap 'rm -rf "$TMP"' EXIT
checks=0
fails=0

ok() {   # 上一条命令必须成功
    checks=$((checks + 1))
    if [ "$1" -ne 0 ]; then echo "FAIL $2"; fails=$((fails + 1)); fi
}
bad() {  # 上一条命令必须失败
    checks=$((checks + 1))
    if [ "$1" -eq 0 ]; then echo "FAIL $2"; fails=$((fails + 1)); fi
}
run() { "$@" >/dev/null 2>"$TMP/stderr"; return $?; }

# 夹具
"$DUMP" weigh "$TMP/weigh.frf" || exit 2
"$DUMP" report "$TMP/report.frf" || exit 2
head -c 6700 "$TMP/weigh.frf" > "$TMP/trunc.frf"

cat > "$TMP/vars.txt" <<'EOF'
# 名称=路径[,shrink]
磅单标题=title
单号=id
日期时间=datetime
单位=unit
发货单位=sender
收货单位=receiver
货物名称=goods
承运单位=carrier
车号=plate
毛重=gross,shrink
皮重=tare,shrink
扣重=deduct,shrink
净重=net,shrink
单价=price,shrink
金额=amount,shrink
进出=dir
司磅员=op
驾驶员=driver
备注=remark
EOF

# 用法错误
run "$TOOL" dump;                                     bad $? "dump without args must fail"
run "$TOOL" dump "$TMP/weigh.frf" out extra;          bad $? "dump with extra arg must fail"
run "$TOOL" build "$TMP/weigh.frf";                   bad $? "build with missing output must fail"
run "$TOOL" import-frf "$TMP/weigh.frf";              bad $? "import-frf with missing output must fail"
run "$TOOL" import-frf "$TMP/weigh.frf" "$TMP/x.txt"; bad $? "output without .ctkt/.ctks must fail"
run "$TOOL" import-frf "$TMP/weigh.frf" "$TMP/x.ctks" --unknown; bad $? "unknown option must fail"
run "$TOOL" import-frf "$TMP/weigh.frf" "$TMP/x.ctks" --cpi 11; bad $? "invalid cpi must fail"
run "$TOOL" import-frf "$TMP/weigh.frf" "$TMP/x.ctks" --lpi 7; bad $? "invalid lpi must fail"
run "$TOOL" import-frf "$TMP/weigh.frf" "$TMP/x.ctks" --paper 190; bad $? "malformed paper must fail"
run "$TOOL" import-frf "$TMP/weigh.frf" "$TMP/x.ctks" --vars; bad $? "--vars without file must fail"
run "$TOOL" import-frf "$TMP/weigh.frf" "$TMP/x.ctks" --src-dpi 0; bad $? "invalid src-dpi must fail"
run "$TOOL" import-frf "$TMP/weigh.frf" "$TMP/x.ctks" --base-font-pt 0; bad $? "invalid base font must fail"
run "$TOOL" import-frf "$TMP/weigh.frf" "$TMP/x.ctks" --line-pen -1; bad $? "invalid line pen must fail"
run "$TOOL" import-frf "$TMP/weigh.frf" "$TMP/x.ctks" --name ""; bad $? "empty name must fail"

# 成功导入（默认参数）
rm -f "$TMP/out.ctks"
run "$TOOL" import-frf "$TMP/weigh.frf" "$TMP/out.ctks" --paper 190x90 --cpi 17 --lpi 6
ok $? "import weigh .ctks must succeed"
[ -s "$TMP/out.ctks" ]; ok $? "import must create the output file"
grep -q '^template name=' "$TMP/out.ctks"; ok $? "script must contain a template line"
grep -q 'incomplete=0' "$TMP/stderr"; ok $? "complete sample must report incomplete=0"

# 成功导入为 .ctkt，并 dump/build 往返逐字节相同（0.6.0：单页 Memo/Line 报表需 --paper）
run "$TOOL" import-frf "$TMP/weigh.frf" "$TMP/out.ctkt" --paper 190x90 --vars "$TMP/vars.txt" --name 出厂磅单
ok $? "import weigh .ctkt must succeed"
[ -s "$TMP/out.ctkt" ]; ok $? ".ctkt must be non-empty"
run "$TOOL" dump "$TMP/out.ctkt" "$TMP/out.ctks"
ok $? "dump .ctkt must succeed"
run "$TOOL" build "$TMP/out.ctks" "$TMP/roundtrip.ctkt"
ok $? "build .ctks must succeed"
cmp -s "$TMP/out.ctkt" "$TMP/roundtrip.ctkt"; ok $? "dump/build must be byte-identical"

# 变量表严格解析
printf 'badline\n' > "$TMP/badvars.txt"
run "$TOOL" import-frf "$TMP/weigh.frf" "$TMP/x.ctks" --vars "$TMP/badvars.txt"
bad $? "bad variable line must fail"
printf 'a=b,c\n' > "$TMP/badvars2.txt"
run "$TOOL" import-frf "$TMP/weigh.frf" "$TMP/x.ctks" --vars "$TMP/badvars2.txt"
bad $? "unknown variable option must fail"
printf 'a=b\na=c\n' > "$TMP/dupvars.txt"
run "$TOOL" import-frf "$TMP/weigh.frf" "$TMP/x.ctks" --vars "$TMP/dupvars.txt"
bad $? "duplicate variable name must fail"
run "$TOOL" import-frf "$TMP/weigh.frf" "$TMP/x.ctks" --vars "$TMP/missing.txt"
bad $? "missing variable file must fail"

# 单页路径不传纸张：按设计报错（纸张信息在 .frf 里只有带 Band 报表才读得到）
run "$TOOL" import-frf "$TMP/weigh.frf" "$TMP/np.ctkt"
bad $? "plain-frf without --paper must fail"

# 半截文件：默认拒绝写出，显式允许才生成
rm -f "$TMP/partial.ctks"
run "$TOOL" import-frf "$TMP/trunc.frf" "$TMP/partial.ctks" --paper 190x90
r=$?; [ "$r" -ne 0 ]; ok $? "truncated import must fail by default"
[ ! -e "$TMP/partial.ctks" ]; ok $? "truncated import must not write output by default"
run "$TOOL" import-frf "$TMP/trunc.frf" "$TMP/partial.ctks" --paper 190x90 --allow-incomplete
ok $? "truncated import with --allow-incomplete must succeed"
[ -s "$TMP/partial.ctks" ]; ok $? "partial output must be created when allowed"
grep -q 'incomplete=1' "$TMP/stderr"; ok $? "truncated import must report incomplete=1"

# 带 Band 的报表（0.6.0）：转成报表网格（免配置：纸张从文件头读 A4，无需 --paper）
run "$TOOL" import-frf "$TMP/report.frf" "$TMP/report.ctks"
ok $? "band report import must succeed"
grep -q 'memos=17 lines=0' "$TMP/stderr"; ok $? "band report counts must be reported"
grep -q 'incomplete=0' "$TMP/stderr"; ok $? "band report chain must be complete"
grep -q '^report ' "$TMP/report.ctks"; ok $? "band report must import as report grid"
grep -q '^rcell ' "$TMP/report.ctks"; ok $? "band report must have cells"
grep -q '{sum:items' "$TMP/report.ctks"; ok $? "band report must translate aggregates"
run "$TOOL" build "$TMP/report.ctks" "$TMP/report.ctkt" && run "$TOOL" dump "$TMP/report.ctkt" "$TMP/report2.ctks"
ok $? "band report script roundtrip must succeed"
cmp -s "$TMP/report.ctks" "$TMP/report2.ctks"; ok $? "band report dump/build must be byte-identical"

# 其它选项
run "$TOOL" import-frf "$TMP/weigh.frf" "$TMP/opt.ctks" --paper 190x90 --src-dpi 120 --base-font-pt 11 --line-pen 35 --no-snap-lines --name 自定义
ok $? "all import options must be accepted"
grep -q 'name="自定义"' "$TMP/opt.ctks"; ok $? "--name must be used"
# 带 Band 报表 + 显式 auto：等价于缺省
run "$TOOL" import-frf "$TMP/report.frf" "$TMP/auto.ctks" --paper auto --cpi 12 --lpi 8 --src-dpi 96 --base-font-pt 10 --line-pen 28 --vars "$TMP/vars.txt"
ok $? "banded import with --paper auto and all options must succeed"
run "$TOOL" --help; ok $? "--help must succeed"

echo "$checks checks, $fails failure(s)"
[ "$fails" -eq 0 ]
