#!/usr/bin/env bash
# 汉言 · 一条命令跑完全部把关项（T110）
#
# 六段：解释器单元测试 → 原生回归（逐字节对比）→ 自举跨引擎检查 → 度量 → 示例 01–10 冒烟 → 交付包自检
# 任一段失败：打印失败项，退出码 1。全绿：打印通过段数与耗时，退出码 0。
#
# 用法：
#   ./ci.sh              跑全部
#   ./ci.sh --快         跳过自举检查（约省 60 秒），其余照跑
#   ./ci.sh --段 单元     只跑一段（单元/回归/自举/度量/示例/交付）

set -uo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$here"

fast=0
only=""
while [ $# -gt 0 ]; do
    case "$1" in
        --快) fast=1 ;;
        --段) shift; only="${1:-}" ;;
        *) echo "未知参数：$1"; exit 2 ;;
    esac
    shift
done

fails=()
passed=0
t0=$(date +%s)

title() { echo; echo "==== $1 ===="; }

need() {   # $1=段名
    [ -n "$only" ] && [ "$only" != "$1" ] && return 1
    return 0
}

# ---------------------------------------------------------------- 1 单元测试
if need 单元; then
    title "单元测试（解释器 52 项）"
    if python3 测试/test_hanyan.py; then
        passed=$((passed + 1))
    else
        fails+=("单元测试")
    fi
fi

# ---------------------------------------------------------------- 2 原生回归
if need 回归; then
    title "原生回归（种子编译输出 vs 解释器，逐字节）"
    if (cd 原生版 && ./回归.sh); then
        passed=$((passed + 1))
    else
        fails+=("原生回归")
    fi
fi

# ---------------------------------------------------------------- 3 自举检查
if need 自举; then
    if [ "$fast" -eq 1 ]; then
        echo "（--快：跳过自举检查）"
    else
        title "自举跨引擎检查（词法/语法/代码生成 三段）"
        if bash 自举/检查.sh > /tmp/汉言-ci-自举.txt 2>&1; then
            tail -1 /tmp/汉言-ci-自举.txt
            passed=$((passed + 1))
        else
            echo "自举检查失败，末尾 10 行："
            tail -10 /tmp/汉言-ci-自举.txt
            fails+=("自举检查")
        fi
    fi
fi

# ---------------------------------------------------------------- 4 度量
if need 度量; then
    title "度量（内置/断言/种子/交付包）"
    if bash 度量.sh > /tmp/汉言-ci-度量.txt 2>&1; then
        grep -E "内置函数|种子|交付包|断言调用点" /tmp/汉言-ci-度量.txt
        passed=$((passed + 1))
    else
        echo "度量脚本失败，末尾 10 行："
        tail -10 /tmp/汉言-ci-度量.txt
        fails+=("度量")
    fi
fi

# ---------------------------------------------------------------- 5 示例冒烟
if need 示例; then
    title "示例 01–10 冒烟（解释器）"
    bad=0
    for n in 01-你好 02-九九乘法表 03-斐波那契 04-猜数字 05-素数 \
             06-冒泡排序 07-成绩单 08-汉诺塔 09-汉字频率 10-模块与数据; do
        if [ "$n" = "04-猜数字" ]; then
            printf '3\n' | python3 hanyan.py 运行 "示例/$n.han" > /dev/null 2>&1 || { echo "  ✗ 示例/$n.han"; bad=1; }
        else
            python3 hanyan.py 运行 "示例/$n.han" > /dev/null 2>&1 || { echo "  ✗ 示例/$n.han"; bad=1; }
        fi
    done
    if [ "$bad" -eq 0 ]; then
        echo "  ✓ 10 个示例全部跑通"
        passed=$((passed + 1))
    else
        fails+=("示例冒烟")
    fi
fi

# ---------------------------------------------------------------- 6 交付包自检
if need 交付; then
    title "交付包自检（zip 结构、必需文件、排除物）"
    pkg="$(dirname "$here")/汉言-中文编程语言.zip"
    if [ ! -f "$pkg" ]; then
        echo "  ✗ 缺少 汉言-中文编程语言.zip（先打包）"
        fails+=("交付包")
    else
        list=$(unzip -l "$pkg" 2>/dev/null)
        bad=0
        for f in 推进计划.md 进度.md 能力矩阵.md 自举/种子 原生版/hy_rt.h 库/图.han; do
            echo "$list" | grep -q " $f\$" || { echo "  ✗ 包内缺 $f"; bad=1; }
        done
        if echo "$list" | grep -q "__pycache__/"; then echo "  ✗ 包内有 __pycache__"; bad=1; fi
        if echo "$list" | grep -q "原生版/build/"; then echo "  ✗ 包内有原生版/build"; bad=1; fi
        unzip -t "$pkg" > /dev/null 2>&1 || { echo "  ✗ zip 结构损坏"; bad=1; }
        if [ "$bad" -eq 0 ]; then
            echo "  ✓ 交付包结构正确"
            passed=$((passed + 1))
        else
            fails+=("交付包")
        fi
    fi
fi

# ---------------------------------------------------------------- 总结
cost=$(( $(date +%s) - t0 ))
echo
if [ "${#fails[@]}" -eq 0 ]; then
    echo "CI 全绿：$passed 段通过，用时 ${cost}s"
    exit 0
else
    echo "CI 失败：${#fails[@]} 段未通过（通过 $passed 段，用时 ${cost}s）"
    for f in "${fails[@]}"; do
        echo "  ✗ $f"
    done
    exit 1
fi
