#!/usr/bin/env python3
"""生成_941最差.py —— T941 `渲染_齐次折线端点环批量反查裁剪率最差` 的期望值现算器。

口径：回 [最差下标, 原段, 留段]。保留率 = 留段 / 原段（用 Fraction 精确比较，不做浮点），
取保留率最小的一条；并列取下标最小；空表回 []。
逐条 原段 / 留段 由 `生成_937裁剪率.py` 的 table() 现算（它复用 `生成_290批量.py` 的
Fraction 求交 + 定点切点 + 半上除像素模型，独立于汉言实现）。
用法：python3 工具/生成_941最差.py
"""
import importlib.util
import os
from fractions import Fraction

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("m937", os.path.join(HERE, "生成_937裁剪率.py"))
m937 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m937)


def worst(table, w, h, near, far, ratio):
    rows = m937.table(table, w, h, near, far, ratio)
    if not rows:
        return []
    best = rows[0]
    best_r = Fraction(best[2], best[1])
    for row in rows[1:]:
        r = Fraction(row[2], row[1])
        if r < best_r:
            best, best_r = row, r
    return best


CASES = [
    # (名, 折线表, 宽, 高, 近平, 远, 比例)
    ("A1 单条全在盒内", [[[0, 0, 0, 2], [1, 1, 0, 2]]], 10, 10, 1, 4, 1000),
    ("A2 三条混合", [[[5, 0, 0, 2], [6, 0, 0, 2]], [[0, 0, 0, 2], [1, 1, 0, 2]], [[4, -4, 0, 4], [-4, 4, 0, 4]]], 16, 16, 1, 8, 1000),
    ("A3 空表", [], 10, 10, 1, 4, 1000),
    ("A4 全在内与穿两次并列", [[[0, 0, 0, 2], [0, 0, 0, 0], [0, 0, 0, 2]], [[0, 0, 0, 2], [1, 1, 0, 2]]], 10, 10, 1, 4, 1000),
    ("A5 四条比例递减", [[[0, 0, 0, 2], [1, 1, 0, 2]], [[5, 0, 0, 2], [6, 0, 0, 2]], [[0, 0, 0, 2], [9, 0, 0, 2], [9, 9, 0, 2]], [[0, 0, 0, 2], [4, 4, 0, 2]]], 12, 12, 1, 4, 1000),
    ("A6 两条全裁光取小下标", [[[5, 0, 0, 2], [6, 0, 0, 2]], [[0, 0, 0, 10], [0, 0, 0, 12]]], 20, 20, 1, 4, 1000),
    ("A7 最差在中间", [[[0, 0, 0, 2], [1, 1, 0, 2]], [[5, 0, 0, 2], [6, 0, 0, 2]], [[0, 0, 0, 2], [2, 2, 0, 2]]], 10, 10, 1, 4, 1000),
    ("A8 四点中段出盒", [[[0, 0, 0, 2], [9, 0, 0, 2], [9, 9, 0, 2], [0, 9, 0, 2]]], 12, 12, 1, 4, 1000),
]


def han(x):
    if isinstance(x, list):
        return "[" + ", ".join(han(v) for v in x) + "]"
    return str(x)


def main():
    for name, tb, w, h, near, far, ratio in CASES:
        rows = m937.table(tb, w, h, near, far, ratio)
        print("# %-22s 逐条表 = %s" % (name, han(rows)))
        print('_cw_等("%s", 转文本(渲染_齐次折线端点环批量反查裁剪率最差(%s, %d, %d, %d, %d, %d)), 转文本(%s))'
              % (name, han(tb), w, h, near, far, ratio, han(worst(tb, w, h, near, far, ratio))))


if __name__ == "__main__":
    main()
