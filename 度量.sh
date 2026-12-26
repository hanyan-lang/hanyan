#!/usr/bin/env bash
# 汉言度量：把“进度”变成可重复计算的数字（T19 附带工具）
#
# 用法：
#   bash 度量.sh          静态指标，秒级，不需要编译
#   bash 度量.sh --全     额外真实运行：52 项解释器测试、原生回归、自举检查（分钟级）
#
# 输出的每个数字都由仓库现场算出，脚本里没有任何写死的结果。
# 断言数按“源码里的断言调用点”计（含 断言/核对/核对真/核对假/核对文/核对错，以及 *_断 包装函数），
# 经核对包装后实际执行的断言条数会更多，这里取保守口径。
set -uo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$here" && pwd)"
cd "$root"

full=0
[ "${1:-}" = "--全" ] && full=1
[ "${1:-}" = "-h" ] && { sed -n '2,10p' "$0"; exit 0; }

# 渲染 800×600 实测（R12）：只测渲染，不跑回归，几十秒到两分钟
if [ "${1:-}" = "--渲染" ]; then
    mkdir -p 构建 原生版/out
    if ! 自举/种子 -- 应用/渲染.han -o 原生版/out/渲染.c >/tmp/度量-渲染-编译.txt 2>&1; then
        echo "原生编译失败：见 /tmp/度量-渲染-编译.txt"; exit 1
    fi
    if ! gcc -O2 -static -I原生版 原生版/out/渲染.c -o 原生版/out/渲染.bin -lm >>/tmp/度量-渲染-编译.txt 2>&1; then
        echo "gcc 失败：见 /tmp/度量-渲染-编译.txt"; exit 1
    fi
    t0=$(date +%s%N)
    python3 hanyan.py 运行 应用/渲染.han -- --宽 800 --高 600 --输出 构建/渲染-800-解释器.bmp >/tmp/度量-渲染-解释器.txt 2>&1
    t1=$(date +%s%N)
    python3 hanyan.py 运行 应用/渲染.han -- --宽 800 --高 600 --输出 构建/渲染-800-解释器2.bmp >/dev/null 2>&1
    t2=$(date +%s%N)
    ./原生版/out/渲染.bin -- --宽 800 --高 600 --输出 构建/渲染-800-原生.bmp >/tmp/度量-渲染-原生.txt 2>&1
    t3=$(date +%s%N)
    py1=$(python3 -c "print('%.2f' % (($t1-$t0)/1e9))")
    py2=$(python3 -c "print('%.2f' % (($t2-$t1)/1e9))")
    nat=$(python3 -c "print('%.2f' % (($t3-$t2)/1e9))")
    if cmp -s 构建/渲染-800-解释器.bmp 构建/渲染-800-原生.bmp; then bmp_same="逐字节相同"; else bmp_same="不同（要查）"; fi
    if cmp -s 构建/渲染-800-解释器.bmp 构建/渲染-800-解释器2.bmp; then rep_same="两次相同"; else rep_same="两次不同"; fi
    pyv=$(sed -n 1p /tmp/度量-渲染-解释器.txt)
    pyc=$(sed -n 2p /tmp/度量-渲染-解释器.txt)
    nav=$(sed -n 1p /tmp/度量-渲染-原生.txt)
    nac=$(sed -n 2p /tmp/度量-渲染-原生.txt)
    echo "# 汉言渲染实测（$(date +%Y-%m-%d)，800×600）"
    echo
    echo "| 指标 | 数值 | 口径 |"
    echo "| --- | --- | --- |"
    echo "| 解释器 800×600 首跑 | ${py1} 秒 | \`python3 hanyan.py 运行 应用/渲染.han -- --宽 800 --高 600\` |"
    echo "| 解释器 800×600 第二遍 | ${py2} 秒 | 同一命令，用于看重复性 |"
    echo "| 原生 800×600 | ${nat} 秒 | \`自举/种子\` 编 C + \`gcc -O2 -static\` |"
    echo "| 解释器/原生 倍数 | $(python3 -c "print('%.1f' % (($t1-$t0)/($t3-$t2)))") | 首跑 ÷ 原生 |"
    echo "| 两张 BMP | ${bmp_same} | 24 位 BMP 逐字节 cmp |"
    echo "| 解释器重复性 | ${rep_same} | 同一命令跑两遍再 cmp |"
    echo "| 片元计数 | 解释器「${pyv} / ${pyc}」；原生「${nav} / ${nac}」 | 地面 / 立方体 |"
    exit 0
fi

lines_of() { [ -f "$1" ] && cat "$1" | wc -l || echo 0; }

py_lines=$(lines_of hanyan.py)
rt_lines=$(lines_of 原生版/hy_rt.h)
lib_lines=$(cat 库/*.han 2>/dev/null | wc -l)
boot_lines=$(cat 自举/*.han 2>/dev/null | wc -l)
test_lines=$(cat 原生版/测试/*.han 测试/*.py 2>/dev/null | wc -l)
ex_lines=$(cat 示例/*.han 2>/dev/null | wc -l)
sh_lines=$(cat 原生版/*.sh 自举/*.sh 2>/dev/null | wc -l)
total_lines=$((py_lines + rt_lines + lib_lines + boot_lines + test_lines + ex_lines + sh_lines))

src_files=$(ls hanyan.py 库/*.han 原生版/*.h 原生版/*.sh 自举/*.han 自举/*.sh 测试/*.py 原生版/测试/*.han 2>/dev/null | wc -l)
py_tests=$(grep -c "^    def test_" 测试/test_hanyan.py)
assert_sites=$(grep -ohE '(断言|核对|核对真|核对假|核对文|核对错|_断)\(' 原生版/测试/*.han 2>/dev/null | wc -l)

reg_examples=$(grep -oE 'for n in [^;]+; do' 原生版/回归.sh | sed 's/for n in //; s/; do//' | wc -w)
reg_names=$(grep -oE 'for t in [^;]+; do' 原生版/回归.sh | sed 's/for t in //; s/; do//' | wc -w)
reg_extra=$(( $(grep -c 'echo "✓ ' 原生版/回归.sh) - 2 ))
reg_total=$((reg_examples + reg_names + reg_extra))

seed_bytes=$(stat -c %s 自举/种子 2>/dev/null || echo 0)
seed_sha=$(cut -c1-8 自举/种子.c.sha256 2>/dev/null || echo "?")
zip_path="$root/../汉言-中文编程语言.zip"
zip_bytes=$(stat -c %s "$zip_path" 2>/dev/null || echo 0)
zip_files=$(unzip -l "$zip_path" 2>/dev/null | awk 'END{print $2}')

builtin_check=$(python3 - "$root" <<'PY'
import re, sys
root = sys.argv[1]
py = set(re.findall(r'reg\("([^"]+)"', open(root + '/hanyan.py', encoding='utf-8').read()))
cg = open(root + '/自举/代码生成.han', encoding='utf-8').read()
body = cg[cg.index('函数 生成调用'):cg.index('函数 生成表达式')]
native = set(re.findall(r'如果 名 等于 "([^"]+)"', body))
missing = sorted(py - native - {'打印'})   # 打印 走语句层，不算分发缺
print(f"{len(py)}/`{len(native)}`/{len(missing)}")
PY
)
builtin_total=$(echo "$builtin_check" | cut -d'/' -f1)
builtin_dispatch=$(echo "$builtin_check" | cut -d'/' -f2 | tr -d '`')
builtin_missing=$(echo "$builtin_check" | cut -d'/' -f3)

dep_check=$(python3 - "$root" <<'PY'
import re, sys
root = sys.argv[1]
src = open(root + '/hanyan.py', encoding='utf-8').read()
mods = sorted(set(re.findall(r'^import (\w+)|^from (\w+)', src, re.M) and
                 [a or b for a, b in re.findall(r'^import (\w+)|^from (\w+)', src, re.M)]))
inner = sorted(m for m in mods if m not in sys.stdlib_module_names)
print(f"{len(mods)}|{len(inner)}|{' '.join(mods)}")
PY
)
dep_mods=$(echo "$dep_check" | cut -d'|' -f1)
dep_bad=$(echo "$dep_check" | cut -d'|' -f2)
dep_list=$(echo "$dep_check" | cut -d'|' -f3)

c_headers=$(grep -ohE '#include <[a-z/]+\.h>' 原生版/hy_rt.h | sort -u | wc -l)

echo "# 汉言度量（$(date +%Y-%m-%d)）"
echo
echo "| 指标 | 数值 | 口径 |"
echo "| --- | --- | --- |"
echo "| 自有代码行数 | ${total_lines} | 解释器 ${py_lines} + 原生运行时 ${rt_lines} + 库 ${lib_lines} + 自举 ${boot_lines} + 测试 ${test_lines} + 示例 ${ex_lines} + 脚本 ${sh_lines} |"
echo "| 源码文件 | ${src_files} | .py/.han/.h/.sh，不含生成物 |"
echo "| 解释器测试项 | ${py_tests} | 测试/test_hanyan.py 里的 def test_ |"
echo "| 原生回归组 | ${reg_total} | 回归.sh 示例 ${reg_examples} + 测试名单 ${reg_names} + 独立块 ${reg_extra} |"
echo "| 断言调用点 | ${assert_sites} | 原生版/测试/*.han 源码计，包装后执行数更多 |"
echo "| 内置函数 | ${builtin_total} 个，原生分发 ${builtin_dispatch} 个（打印走语句层），缺 ${builtin_missing} | 解释器 reg() 与 自举/代码生成.han 静态对照 |"
echo "| 解释器依赖 | ${dep_mods} 个模块，非标准库 ${dep_bad} | ${dep_list} |"
echo "| 原生运行时 C 头 | ${c_headers} 个 | 全是标准库/系统头 |"
echo "| 种子 | ${seed_bytes} 字节，指纹 ${seed_sha} | 静态 ELF x86-64，自举编译 |"
echo "| 交付包 | ${zip_bytes} 字节 / ${zip_files} 文件 | 汉言-中文编程语言.zip |"

if [ "$full" -eq 1 ]; then
    echo
    echo "## 实跑（--全）"
    echo
    echo "| 检查 | 结果 |"
    echo "| --- | --- |"
    t_out=$(python3 测试/test_hanyan.py 2>&1)
    t_line=$(echo "$t_out" | grep -E "^Ran " | sed 's/Ran /Ran /')
    t_ok=$(echo "$t_out" | tail -1)
    echo "| 解释器测试 | ${t_line} · ${t_ok} |"
    r_out=$(bash 原生版/回归.sh 2>&1)
    r_ok=$(echo "$r_out" | grep -c "✓")
    r_bad=$(echo "$r_out" | grep -c "✗")
    echo "| 原生回归 | ${r_ok} 组 ✓，${r_bad} 组 ✗ |"
    b_out=$(bash 自举/检查.sh 2>&1)
    echo "| 自举检查 | $(echo "$b_out" | tail -1) |"
    if [ "$r_bad" -ne 0 ] || [ "$t_ok" != "OK" ] || ! echo "$b_out" | tail -1 | grep -q "全部一致"; then
        echo
        echo "**有检查未通过**"
        exit 1
    fi
fi
