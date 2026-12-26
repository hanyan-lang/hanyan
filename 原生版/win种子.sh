#!/usr/bin/env bash
# 交叉构建 Windows 版编译器种子（种子.exe）：自举/种子 出 .c → zig cc 出 PE32+
#
# 为什么需要这个脚本：
#   自举/种子 是 Linux ELF，Windows 上不能直接跑；而 Windows/示例exe/种子.exe 一旦落后，
#   用户在新机器上就会遇到「新语法编不了 / 未知的内置函数」。种子随源码每轮变化，
#   所以每次改完 自举/ 或 原生版/hy_rt.h、hy_win.h，都要重新跑一遍本脚本。
#
# 用法：
#   ./win种子.sh [输出路径]        # 默认 ../Windows/示例exe/种子.exe
#   ZIG=/path/to/zig ./win种子.sh  # 指定 zig
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$here/.." && pwd)"
cache="$HOME/.cache/hanyan-zig"

找zig() {
    if [ -n "${ZIG:-}" ] && [ -x "${ZIG}" ]; then echo "$ZIG"; return 0; fi
    if command -v zig >/dev/null 2>&1; then command -v zig; return 0; fi
    if [ -x "$cache/zig" ]; then echo "$cache/zig"; return 0; fi
    return 1
}

Z=$(找zig) || { echo "✗ 没找到 zig：先跑 ./win构建.sh --装工具链" >&2; exit 1; }
seed="$root/自举/种子"
[ -x "$seed" ] || { echo "✗ 缺少自举/种子" >&2; exit 1; }

out="${1:-$root/Windows/示例exe/种子.exe}"
mkdir -p "$here/build" "$(dirname "$out")"

echo "· 种子编译 自举/代码生成命令.han"
"$seed" -- "$root/自举/代码生成命令.han" -o "$here/build/种子-win.c"

echo "· zig cc → PE32+"
"$Z" cc -target x86_64-windows-gnu -O2 -I"$here" "$here/build/种子-win.c" -o "$out" -lm

echo "· 校验"
file "$out"
objdump -p "$out" | grep -iE '^Subsystem' | sed 's/^/  /'
ls -l "$out" | awk '{print "  大小", $5, "字节"}'
miss=0
for nm in 写错误 进程存在 用户号 会话号; do
    if grep -aq "$nm" "$out"; then
        echo "  ✓ 含内置 $nm"
    else
        echo "  ✗ 缺内置 $nm（种子落后于源码）"
        miss=1
    fi
done
exit $miss
