#!/usr/bin/env bash
# 汉言自举 · 词法器 + 语法分析器 + 代码生成 跨引擎对照检查（T15 后不再依赖 hyc.cpp）
#
# 基准方式：同一份汉言源码，分别由
#   ① 解释器 hanyan.py 运行 自举/*命令.han
#   ② 种子（自举/种子）接收同一命令，原生执行
# 两者的输出必须逐字节一致。
#
# 用法：自举/检查.sh
set -u
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$here/.." && pwd)"
seed="$here/种子"
work="${HANYAN_WORK:-/tmp/hanyan-check}"
mkdir -p "$work"
cd "$root"

[ -x "$seed" ] || { echo "缺少种子二进制：自举/种子"; exit 1; }

echo "· 自测 自举/测试_词法.han"
python3 hanyan.py 运行 自举/测试_词法.han || exit 1

echo "· 自测 自举/测试_语法.han"
python3 hanyan.py 运行 自举/测试_语法.han || exit 1

echo "· 自测 自举/测试_中间表示.han"
python3 hanyan.py 运行 自举/测试_中间表示.han || exit 1

echo "· 自测 自举/测试_寄存器分配.han"
python3 hanyan.py 运行 自举/测试_寄存器分配.han || exit 1

echo "· 自测 自举/测试_循环优化.han"
python3 hanyan.py 运行 自举/测试_循环优化.han || exit 1

echo "· 验收 结构化诊断（T69a）"
bash 对照实验/诊断.sh || exit 1

echo "· 验收 增量构建（T69c）"
bash 对照实验/增量.sh || exit 1

echo "· 验收 常驻服务（T69e）"
python3 对照实验/服务.py || exit 1

# 用种子把两个纯汉言命令行外壳编成原生二进制（产物放临时目录，不进仓库）
for n in 词法 语法; do
    echo "· 用种子构建原生 $n 命令"
    "$seed" -- "$root/自举/${n}命令.han" "$work/${n}命令.c" || { echo "✗ 生成 ${n}命令.c 失败"; exit 1; }
    gcc -O2 -static -I"$root/原生版" "$work/${n}命令.c" -o "$work/${n}命令.bin" -lm \
        || { echo "✗ 链接 ${n}命令 失败"; exit 1; }
done

fail=0
tok_total=0
ast_total=0

cmp_one() {   # $1=模式名 $2=原生二进制 $3=汉言命令 $4=文件
    local mode="$1" bin="$2" cmd="$3" f="$4"
    local a b n
    a="$(mktemp)"; b="$(mktemp)"
    "$bin" -- "$f" > "$a" 2>/dev/null || { echo "  ✗ 原生 $mode 失败：$f"; fail=1; rm -f "$a" "$b"; return; }
    python3 hanyan.py 运行 "$cmd" -- "$f" > "$b" 2>/dev/null || { echo "  ✗ 汉言 $mode 失败：$f"; fail=1; rm -f "$a" "$b"; return; }
    n=$(wc -l < "$a")
    if [ "$mode" = "切词" ]; then tok_total=$((tok_total + n)); else ast_total=$((ast_total + n)); fi
    if diff -q "$a" "$b" > /dev/null; then
        echo "  ✓ $mode $n 项  $f"
    else
        echo "  ✗ $mode 不一致：$f"
        diff "$a" "$b" | head -10
        fail=1
    fi
    rm -f "$a" "$b"
}

FILES=""
for n in 01-你好 02-九九乘法表 03-斐波那契 04-猜数字 05-素数 \
         06-冒泡排序 07-成绩单 08-汉诺塔 09-汉字频率 10-模块与数据 工具库; do
    FILES="$FILES 示例/$n.han"
done
for f in 原生版/测试/*.han; do
    [ -f "$f" ] || continue
    FILES="$FILES $f"
done

echo
echo "· 词法：原生种子 与 解释器 逐字节对比"
for f in $FILES; do
    cmp_one 切词 "$work/词法命令.bin" 自举/词法命令.han "$f"
done

echo
echo "· 语法：原生种子 与 解释器 逐字节对比"
for f in $FILES; do
    cmp_one 语法 "$work/语法命令.bin" 自举/语法命令.han "$f"
done

echo
echo "· 代码生成：原生种子 与 解释器 逐字节对比"
gen_files=0
gen_bytes=0
for f in $FILES; do
    abs="$root/$f"
    a="$(mktemp)"; b="$(mktemp)"
    if ! "$seed" -- "$abs" "$a" 2>/dev/null; then
        echo "  ✗ 原生编译失败：$f"; fail=1; rm -f "$a" "$b"; continue
    fi
    if ! python3 hanyan.py 运行 自举/代码生成命令.han -- "$abs" "$b" > /dev/null 2>&1; then
        echo "  ✗ 汉言编译失败：$f"; fail=1; rm -f "$a" "$b"; continue
    fi
    n=$(wc -c < "$b")
    if cmp -s "$a" "$b"; then
        echo "  ✓ 代码生成 $n 字节  $f"
        gen_files=$((gen_files + 1))
        gen_bytes=$((gen_bytes + n))
    else
        echo "  ✗ 代码生成不一致：$f"
        diff "$a" "$b" | head -10
        fail=1
    fi
    rm -f "$a" "$b"
done

echo
echo "· 中间表示：原生种子 与 解释器 逐字节对比（未优化 / --优化 / --分配 / --循环）"
# T64：IR 抽 44 个文件对照（示例全部 12 + 原生版/测试 前 32），避免 553 个测试文件 × 2 遍拉长检查时间
IRFILES=""
for n in 01-你好 02-九九乘法表 03-斐波那契 04-猜数字 05-素数 \
         06-冒泡排序 07-成绩单 08-汉诺塔 09-汉字频率 10-模块与数据 工具库; do
    IRFILES="$IRFILES 示例/$n.han"
done
k=0
for f in 原生版/测试/*.han; do
    [ -f "$f" ] || continue
    k=$((k + 1))
    [ "$k" -le 32 ] && IRFILES="$IRFILES $f"
done
ir_files=0
ir_bytes=0
ir2_files=0
ir2_bytes=0
ir3_files=0
ir3_bytes=0
ir4_files=0
ir4_bytes=0
for f in $IRFILES; do
    abs="$root/$f"
    for mode in "" "--优化" "--分配" "--循环"; do
        a="$(mktemp)"; b="$(mktemp)"
        if ! "$seed" -- "$abs" --ir $mode > "$a" 2>/dev/null; then
            echo "  ✗ 原生 IR 失败：$f $mode"; fail=1; rm -f "$a" "$b"; continue
        fi
        if ! python3 hanyan.py 运行 自举/代码生成命令.han -- "$abs" --ir $mode > "$b" 2>/dev/null; then
            echo "  ✗ 汉言 IR 失败：$f $mode"; fail=1; rm -f "$a" "$b"; continue
        fi
        n=$(wc -c < "$b")
        if cmp -s "$a" "$b"; then
            if [ -z "$mode" ]; then ir_files=$((ir_files + 1)); ir_bytes=$((ir_bytes + n));
            elif [ "$mode" = "--分配" ]; then ir3_files=$((ir3_files + 1)); ir3_bytes=$((ir3_bytes + n));
            elif [ "$mode" = "--循环" ]; then ir4_files=$((ir4_files + 1)); ir4_bytes=$((ir4_bytes + n));
            else ir2_files=$((ir2_files + 1)); ir2_bytes=$((ir2_bytes + n)); fi
        else
            echo "  ✗ IR 不一致：$f $mode"
            diff "$a" "$b" | head -10
            fail=1
        fi
        rm -f "$a" "$b"
    done
done
echo "  IR 未优化 $ir_files 个文件 / $ir_bytes 字节；优化后 $ir2_files 个文件 / $ir2_bytes 字节；分配 $ir3_files 个文件 / $ir3_bytes 字节；循环 $ir4_files 个文件 / $ir4_bytes 字节"

echo
if [ "$fail" -ne 0 ]; then
    echo "自举检查：失败"
    exit 1
fi
echo "自举检查：全部一致 —— 切词 $tok_total 个记号，语法树 $ast_total 个节点，代码生成 $gen_files 个文件 / $gen_bytes 字节，IR $ir_files 个文件 / $ir_bytes 字节（优化后 $ir2_files 个 / $ir2_bytes 字节，分配 $ir3_files 个 / $ir3_bytes 字节，循环 $ir4_files 个 / $ir4_bytes 字节）"
