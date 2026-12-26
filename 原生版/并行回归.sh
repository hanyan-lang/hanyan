#!/usr/bin/env bash
# 并行回归.sh —— 自动切片 + 限并发跑整套原生回归（分段回归.sh 的自动版）
#
# 用法：
#   bash 并行回归.sh                # 每片 100 组，并发 2
#   bash 并行回归.sh 60             # 每片 60 组
#   HY_PAR=1 bash 并行回归.sh       # 强制串行（把 gcc OOM 假红降到最低）
#
# 片数怎么来的：TEST_LIST 的组数 → `库/分片.han` 的 `分片_片数`（向上取整，空名单也 1 片），
# 由 `自动片数.han` 算；切片口径与 分段回归.sh 完全一致（同一个 `分片_起止` 公式）。
# 为什么要限并发：本机 2 核 3 GB，3 路起 gcc 会 OOM（二SAT 会被挤成「编译失败」假红）。
set -uo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$here"

每片="${1:-100}"
并发="${HY_PAR:-2}"
日志目录="${HY_LOG:-$here/../回归日志/自动}"

总数=$(python3 - "$here/回归.sh" <<'PY'
import sys
s = open(sys.argv[1], encoding='utf-8').read()
i = s.index('TEST_LIST=(') + len('TEST_LIST=(')
j = s.index(')', i)
print(len(s[i:j].split()))
PY
)
片数=$(python3 ../hanyan.py 运行 自动片数.han -- "$总数" "$每片" | tail -1)
mkdir -p "$日志目录"
echo "· 共 $总数 组 → 片数 $片数（每片 ≤ $每片），并发 $并发，日志 $日志目录"

seq 0 $((片数 - 1)) | HY_N="$片数" xargs -P "$并发" -I{} bash -c \
    'HY_I={} HY_N='"$片数"' bash 分段回归.sh > '"$日志目录"'/片{}.log 2>&1'

失败=0
for f in "$日志目录"/片*.log; do
    if grep -q '^✗' "$f"; then
        echo "✗ $(basename "$f")：$(grep -c '^✗' "$f") 组红"
        grep '^✗' "$f" | head -5
        失败=$((失败 + 1))
    fi
done
if [ "$失败" -eq 0 ]; then
    echo "✓ 全部片无 ✗（$(grep -h '^✓' "$日志目录"/片*.log | wc -l) 组）"
else
    echo "✗ 有 $失败 片存在 ✗，逐个看日志"
    exit 1
fi
