# 生成 280 轮验收：T894 整数位段展开
# 模型：64 位位串在 64-s 位置插入 w 个 "0"，只保留低 64 位（等价于插完截断）。
import sys


def expand(v, s, w):
    bits = format(v & (1 << 64) - 1, "064b")
    ins = bits[:64 - s] + "0" * w + bits[64 - s:]
    u = int(ins[-64:], 2)
    return u - (1 << 64) if u >= (1 << 63) else u


def comp(v, s, w):
    bits = format(v & (1 << 64) - 1, "064b")
    kept = bits[:64 - s - w] + bits[64 - s:]
    u = int(kept, 2) if kept else 0
    return u - (1 << 64) if u >= (1 << 63) else u


if __name__ == "__main__":
    print(expand(255, 0, 8), comp(255, 0, 8))
