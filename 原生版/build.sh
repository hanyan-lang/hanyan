#!/usr/bin/env bash
# 编译汉言原生编译器，然后把一个 .han 文件编译成独立二进制
# 用法：./build.sh 程序.han [输出名]
#   输出名以 .exe 结尾时产出 Windows 可执行文件（PE32+），否则产出 Linux ELF
set -e
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

src="${1:-}"
if [ -z "$src" ]; then
    echo "用法：./build.sh 程序.han [输出名]"
    exit 2
fi
[ -f "$src" ] || { echo "找不到源文件：$src"; exit 1; }
src="$(cd "$(dirname "$src")" && pwd)/$(basename "$src")"
cd "$here"

# 编译器：仓库自带的汉言自举种子（参数风格与 hyc 一致，需 `--` 分隔）
compiler="$here/../自举/种子"
[ -x "$compiler" ] || { echo "找不到编译器：自举/种子"; exit 1; }

name="${2:-$(basename "$src" .han)}"
# 输出名以 .exe 结尾 → 产出 Windows PE32+（用 zig 交叉编译，见 win构建.sh）
case "$name" in
  *.exe) exec "$here/win构建.sh" "$src" "$here/build/$name" ;;
esac
mkdir -p build
"$compiler" -- "$src" -o "build/$name.c"
gcc -O2 -static -I. "build/$name.c" -o "build/$name" -lm
echo "· 生成 build/$name"
