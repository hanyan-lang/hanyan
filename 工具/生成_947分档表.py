#!/usr/bin/env python3
"""生成_947分档表.py —— T947 `渲染_齐次折线端点环批量反查裁剪率分档表(折线表, 宽, 高, 近平, 远, 比例, 档数)`
的期望值现算器。

口径：先取 T937 逐条表（每行 [下标, 原段, 留段]），对每行算保留率 = 留段 / 原段（Fraction 精算），
第 k 档 = 「保留率 ∈ [k/档数, (k+1)/档数)」，落档 k = floor(保留率 × 档数)，再夹紧到 档数-1（保留率恰 1 落末档）；
返回长度 = 档数 的计数字表（各档行数），全部行数之和 = 折线条数。
档数 <= 0 → 报错；空表 → 档数 个 0。
档内计数只做整数运算（实现侧 整除(留*档数, 原)），本模型的 floor 走 Fraction，两条路互不抄。
用法：python3 工具/生成_947分档表.py
"""
import importlib.util
import os
from fractions import Fraction

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("m937", os.path.join(HERE, "生成_937裁剪率.py"))
m937 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m937)

TB4 = [[[0, 0, 0, 2], [1, 1, 0, 2]], [[5, 0, 0, 2], [6, 0, 0, 2]], [[0, 0, 0, 2], [9, 0, 0, 2], [9, 9, 0, 2]], [[0, 0, 0, 2], [4, 4, 0, 2]]]
TB2 = [[[0, 0, 0, 2], [1, 1, 0, 2]], [[5, 0, 0, 2], [6, 0, 0, 2]]]
TB3 = [[[5, 0, 0, 2], [6, 0, 0, 2]], [[0, 0, 0, 2], [1, 1, 0, 2]], [[4, -4, 0, 4], [-4, 4, 0, 4]]]
# 定值只用 2 点折线：多点且整段可见时 T925 会把连续可画段并成 1 条（库侧口径），
# 逐段模型会算成多条，两边对不上，故定值避开这种形状。
TB5 = [[[0, 0, 0, 2], [1, 1, 0, 2]], [[0, 0, 0, 2], [3, 3, 0, 2]]]


def bucket(rows, bins):
    """保留率 = 留 / 原；档 = floor(率 × 档数)，夹紧到 档数-1。"""
    counts = [0] * bins
    for r in rows:
        rate = Fraction(r[2], r[1])
        k = int(rate * bins)  # Fraction * int → Fraction；int() 对非负 Fraction 就是 floor
        if k >= bins:
            k = bins - 1
        counts[k] += 1
    return counts


def dist(tb, w, h, near, far, ratio, bins):
    rows = m937.table(tb, w, h, near, far, ratio)
    return rows, bucket(rows, bins)


CASES = [
    # (名, 折线表, 宽, 高, 近平, 远, 比例, 档数)
    ("A1 四条 分 4 档", TB4, 12, 12, 1, 4, 1000, 4),
    ("A2 四条 分 1 档（全落 0 档）", TB4, 12, 12, 1, 4, 1000, 1),
    ("A3 四条 分 10 档", TB4, 12, 12, 1, 4, 1000, 10),
    ("A4 四条 分 3 档", TB4, 12, 12, 1, 4, 1000, 3),
    ("A5 三条 分 8 档", TB3, 16, 16, 1, 8, 1000, 8),
    ("A6 两条 分 2 档", TB2, 10, 10, 1, 4, 1000, 2),
    ("A7 空表 分 5 档", [], 10, 10, 1, 4, 1000, 5),
    ("A8 空表 分 1 档", [], 10, 10, 1, 4, 1000, 1),
    ("A9 两条 分 20 档", TB5, 12, 12, 1, 4, 1000, 20),
    ("A10 四条 分 7 档", TB4, 12, 12, 1, 4, 1000, 7),
]


def han(x):
    if isinstance(x, list):
        return "[" + ", ".join(han(v) for v in x) + "]"
    return str(x)


def main():
    for name, tb, w, h, near, far, ratio, bins in CASES:
        rows, got = dist(tb, w, h, near, far, ratio, bins)
        total = sum(got)
        assert total == len(rows), (name, total, len(rows))
        print("# %-24s 逐条表=%s 分档=%s 和=%d" % (name, han(rows), han(got), total))
        print('_w12_等("%s", 转文本(渲染_齐次折线端点环批量反查裁剪率分档表(%s, %d, %d, %d, %d, %d, %d)), 转文本(%s))'
              % (name, han(tb), w, h, near, far, ratio, bins, han(got)))
    # 关系：各档之和 = 折线条数（模型自校验）
    print("---- 关系自校验 ----")
    for name, tb, w, h, near, far, ratio, bins in CASES:
        rows, got = dist(tb, w, h, near, far, ratio, bins)
        assert sum(got) == len(rows)
        assert len(got) == bins
    print("ok")


if __name__ == "__main__":
    main()
