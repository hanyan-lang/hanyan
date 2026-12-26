#!/usr/bin/env bash
# 一条命令：编译并运行
# 用法：./han.sh 程序.han -- 程序参数
set -e
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
src="${1:-}"
shift || true
name="$(basename "$src" .han)"
"$here/build.sh" "$src" "$name" >/dev/null
exec "$here/build/$name" "$@"
