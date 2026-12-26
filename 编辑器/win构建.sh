#!/usr/bin/env bash
# hyside.exe 交叉构建（Linux 云主机 → Windows PE32+）
# 与 原生版/win构建.sh 同一套思路：zig 只当构建工具，不进产物；产物只依赖系统 DLL。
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

if ! Z=$(找zig); then
    echo "✗ 没找到 zig。先跑：../原生版/win构建.sh --装工具链" >&2
    exit 1
fi

out="${1:-$root/Windows/编辑器/hyside.exe}"
mkdir -p "$(dirname "$out")"

echo "· 编 hyside.exe（$("$Z" version)）"
"$Z" cc -target x86_64-windows-gnu -O2 -municode \
    -o "$out" "$here/hyside.c" "$here/核心.c" \
    -luser32 -lgdi32 -lcomdlg32 -lshell32 -lole32 \
    -Wl,--subsystem,windows

echo "· PE 校验"
objdump -f "$out" | sed -n '1,2p'
objdump -p "$out" | grep -iE '^Subsystem|DLL Name' | sed 's/^/  /'
ls -l "$out" | awk '{print "  大小", $5, "字节 →", $9}'
echo "✓ 构建完成：$out"
