#!/usr/bin/env bash
# 分段跑 TEST_LIST（云主机前台调用有 5 分钟上限，整轮回归约 60 分钟，只能切段跑）
# 用法：HY_I=0 HY_N=40 bash 分段回归.sh   → 只跑 idx % 40 == 0 的组
# 注意：名单文件按 片号/片数 分开写（build/名单.I.N.txt）。多片并行时若共用同一个文件，
#       后启动的片会把别的片正在读的名单截断，那一瞬间读到空文件就会「0 组」直接跳过整片（2026-12-18 踩到）。
# 判定口径与 回归.sh 完全相同：hycc 编译 → 原生跑 → 解释器跑 → diff 逐字节
set -uo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$here"
compiler="$here/../自举/种子"
mkdir -p out
HY_CACHE_DIR="$here/build/对象缓存"
HY_STAT="$here/build/缓存统计.txt"
hcbin="$here/build/缓存编译.bin"
hycc() {
    if [ -x "$hcbin" ]; then
        "$hcbin" -- --源 "$1" --产物 "$2" --缓存 "$HY_CACHE_DIR" --种子 "$compiler" --包含 "$here" \
            --统计 "$HY_STAT" >/dev/null
    else
        "$compiler" -- "$1" -o "$2.c" || return 1
        gcc -O2 -static -I. "$2.c" -o "$2.bin" -lm
    fi
}
python3 - "$here/回归.sh" "$here/build/名单.${HY_I:-0}.${HY_N:-40}.txt" <<'PY'
import sys
s=open(sys.argv[1],encoding='utf-8').read()
i=s.index('TEST_LIST=(')+len('TEST_LIST=(')
j=s.index(')', i)
open(sys.argv[2],'w',encoding='utf-8').write('\n'.join(s[i:j].split())+'\n')
PY
mapfile -t TEST_LIST < "build/名单.${HY_I:-0}.${HY_N:-40}.txt"
N=${HY_N:-40}
I=${HY_I:-0}
SKIP=${HY_SKIP:-0}
fail=0; idx=0; cnt=0; seen=0
for t in "${TEST_LIST[@]}"; do
    if [ $((idx % N)) -eq "$I" ]; then
        seen=$((seen+1))
        if [ "$seen" -le "$SKIP" ]; then idx=$((idx+1)); continue; fi
        cnt=$((cnt+1))
        if hycc "$here/测试/$t.han" "out/$t"; then
            "./out/$t.bin" > "out/$t.native.txt" 2>&1
            python3 ../hanyan.py 运行 "测试/$t.han" > "out/$t.py.txt" 2>&1
            if diff -q "out/$t.native.txt" "out/$t.py.txt" >/dev/null; then
                echo "✓ $t"
            else
                echo "✗ $t 输出不一致"; fail=1
            fi
        else
            echo "✗ $t 编译失败"; fail=1
        fi
    fi
    idx=$((idx+1))
done
echo "# 分片 $I/$N：$cnt 组，失败 $fail"
exit $fail
