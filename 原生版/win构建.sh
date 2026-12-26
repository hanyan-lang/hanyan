#!/usr/bin/env bash
# 汉言 Windows 目标构建：程序.han → 程序.c → PE32+ 程序.exe
#
# 用法：
#   ./win构建.sh 程序.han [输出.exe]
#   ./win构建.sh --装工具链        # 只安装/检查交叉工具链
#
# 为什么用 zig：汉言坚持零第三方依赖（指运行时与解释器），但交叉编译到 Windows
# 需要一个能产出 PE32+ 的 C 工具链。zig 官方发行版自带 mingw-w64 头文件与 libc，
# 一条命令就能出 .exe，不需要在 Windows 上装环境。它只是构建工具，不进入汉言产物。
# 环境变量：ZIG=/path/to/zig 可指定已有 zig；不指定则用 PATH 里的 zig，
#           再不行就下载官方稳定版到 ~/.cache/hanyan-zig/。
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$here/.." && pwd)"
cache="$HOME/.cache/hanyan-zig"
zig_ver="0.17.1"

找zig() {
    if [ -n "${ZIG:-}" ] && [ -x "${ZIG}" ]; then echo "$ZIG"; return 0; fi
    if command -v zig >/dev/null 2>&1; then command -v zig; return 0; fi
    if [ -x "$cache/zig" ]; then echo "$cache/zig"; return 0; fi
    return 1
}

装工具链() {
    if 工具=$(找zig); then
        echo "✓ 已有 zig：$工具（$( "$工具" version )）"
        return 0
    fi
    mkdir -p "$cache"
    echo "· 下载 zig 官方稳定版 $zig_ver（约 57MB，仅首次）"
    idx="$cache/index.json"
    curl -fsSL -o "$idx" https://ziglang.org/download/index.json
    url=$(python3 - "$idx" "$zig_ver" <<'PY'
import json, sys
d = json.load(open(sys.argv[1], encoding='utf-8'))
v = d[sys.argv[2]]['x86_64-linux']['tarball']
print(v)
PY
)
    tar="$cache/zig.tar.xz"
    curl -fsSL -o "$tar" "$url"
    echo "· 解包到 $cache"
    rm -rf "$cache"/zig-x86_64-linux-*
    tar -xf "$tar" -C "$cache"
    d=$(ls -d "$cache"/zig-x86_64-linux-* | head -1)
    ln -sfn "$d/zig" "$cache/zig"
    "$cache/zig" version
}

if [ "${1:-}" = "--装工具链" ]; then
    装工具链
    exit 0
fi

src="${1:-}"
if [ -z "$src" ]; then
    echo "用法：./win构建.sh 程序.han [输出.exe]"
    exit 2
fi
[ -f "$src" ] || { echo "找不到源文件：$src"; exit 1; }
src="$(cd "$(dirname "$src")" && pwd)/$(basename "$src")"

zig=$(找zig) || { echo "缺少 zig：先运行 ./win构建.sh --装工具链"; exit 1; }

name="${2:-$(basename "$src" .han).exe}"
case "$name" in *.exe) ;; *) name="$name.exe" ;; esac
out="$(cd "$(dirname "$name")" 2>/dev/null && pwd || echo "$here/build")/$(basename "$name")"
mkdir -p "$(dirname "$out")"

compiler="$root/自举/种子"
[ -x "$compiler" ] || { echo "找不到编译器：自举/种子"; exit 1; }

mkdir -p "$here/build"
"$compiler" -- "$src" -o "$here/build/$(basename "$name" .exe).c"
"$zig" cc -target x86_64-windows-gnu -O2 -I"$here" \
    "$here/build/$(basename "$name" .exe).c" -o "$out" -lm
echo "· 生成 $out"
file "$out" 2>/dev/null || true
