#!/usr/bin/env bash
# 用现有种子重建种子：种子编译 代码生成命令.han → 种子.c → gcc → 新种子
# 用法：自举/种子重建.sh [--install]
#   不带 --install 只验证，不覆盖 自举/种子
#   带 --install 时，用新种子替换 自举/种子 并更新 种子.c.sha256
#
# 注意：生成的 .c 里内嵌编译器源码的绝对路径（`hy_script_path`），
# 所以 种子.c.sha256 只在仓库原位置有效；把仓库搬到别处后哈希自然变化，
# 这时仍会完成自洽验证，只是提示“与记录不同”。
set -uo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$here/.." && pwd)"
work="${HANYAN_WORK:-/tmp/hanyan-bootstrap}/rebuild"
mkdir -p "$work"

seed="$here/种子"
[ -x "$seed" ] || { echo "缺少种子：$here/种子"; exit 1; }

echo "· 种子编译 自举/代码生成命令.han"
"$seed" -- "$root/自举/代码生成命令.han" "$work/种子.c" || { echo "✗ 生成失败"; exit 1; }
got=$(sha256sum "$work/种子.c" | cut -d' ' -f1)

echo "· 链接新种子"
gcc -O2 -static -I"$root/原生版" "$work/种子.c" -o "$work/种子.new" -lm || { echo "✗ 链接失败"; exit 1; }

# 自洽要迭代到不动点：改了代码生成规则（例如给每个函数插剖析钩子）后，
# 旧种子产出的 .c 与新种子产出的 .c 第一跳必然不同，第二跳才收敛。最多 4 跳。
echo "· 新种子自洽：编译自己（迭代到不动点，最多 4 跳）"
hop=1
while : ; do
    "$work/种子.new" -- "$root/自举/代码生成命令.han" "$work/种子2.c" || { echo "✗ 新种子自编译失败"; exit 1; }
    if cmp -s "$work/种子.c" "$work/种子2.c"; then
        echo "✓ 新种子自洽（第 $hop 跳）  $(wc -c < "$work/种子.c") 字节"
        break
    fi
    if [ "$hop" -ge 4 ]; then
        echo "✗ 新种子 4 跳仍未收敛"; diff "$work/种子.c" "$work/种子2.c" | head -8; exit 1
    fi
    hop=$((hop + 1))
    echo "· 第 $hop 跳：产物不一致，用新种子再编一次看是否收敛"
    cp "$work/种子2.c" "$work/种子.c"
    gcc -O2 -static -I"$root/原生版" "$work/种子.c" -o "$work/种子.new" -lm || { echo "✗ 链接失败"; exit 1; }
done
got=$(sha256sum "$work/种子.c" | cut -d' ' -f1)

same=1
if [ -f "$here/种子.c.sha256" ]; then
    want=$(cut -d' ' -f1 "$here/种子.c.sha256")
    if [ "$got" = "$want" ]; then
        echo "✓ 种子.c 与记录一致  sha256 $got"
    else
        same=0
        echo "· 种子.c 与记录不同：旧 $want / 新 $got"
        echo "  原因可能是源码改进，或仓库换了路径（.c 内嵌源码绝对路径）"
    fi
fi

if [ "${1:-}" = "--install" ]; then
    cp "$work/种子.new" "$here/种子"
    printf '%s\n' "$got" > "$here/种子.c.sha256"
    echo "✓ 已安装新种子（sha256 $got）"
elif [ "$same" -eq 0 ]; then
    echo "  确认新种子可用后执行：自举/种子重建.sh --install"
    exit 2
fi
