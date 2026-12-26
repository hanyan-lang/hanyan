#!/usr/bin/env python3
"""生成_943最差表.py —— T943 `渲染_齐次折线端点环批量反查裁剪率最差表(折线表, 宽, 高, 近平, 远, 比例, 最多条数)`
的期望值现算器。

口径：按保留率 = 留段 / 原段（Fraction 精确比较，不做浮点）升序排，并列按下标升序；
取前 最多条数 行，行格式 [下标, 原段, 留段]；最多条数 <= 0 或空表 → []；超出条数时全给。
逐条 原段 / 留段 由 `生成_937裁剪率.py` 的 table() 现算（独立于汉言实现的 Fraction 求交模型）。
用法：python3 工具/生成_943最差表.py
"""
import importlib.util
import os
from fractions import Fraction

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("m937", os.path.join(HERE, "生成_937裁剪率.py"))
m937 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m937)


def worst_table(tb, w, h, near, far, ratio, n):
    rows = m937.table(tb, w, h, near, far, ratio)
    if n <= 0:
        return []
    # 稳定排序：先按 (留/原) 升序，再按下标升序；用 Fraction 保证精确
    keyed = sorted(rows, key=lambda r: (Fraction(r[2], r[1]), r[0]))
    return keyed[:n]


CASES = [
    # (名, 折线表, 宽, 高, 近平, 远, 比例, 最多条数)
    ("A1 四条取前2", [[[0, 0, 0, 2], [1, 1, 0, 2]], [[5, 0, 0, 2], [6, 0, 0, 2]], [[0, 0, 0, 2], [9, 0, 0, 2], [9, 9, 0, 2]], [[0, 0, 0, 2], [4, 4, 0, 2]]], 12, 12, 1, 4, 1000, 2),
    ("A2 同四条取前3", [[[0, 0, 0, 2], [1, 1, 0, 2]], [[5, 0, 0, 2], [6, 0, 0, 2]], [[0, 0, 0, 2], [9, 0, 0, 2], [9, 9, 0, 2]], [[0, 0, 0, 2], [4, 4, 0, 2]]], 12, 12, 1, 4, 1000, 3),
    ("A3 条数超上限全给", [[[0, 0, 0, 2], [1, 1, 0, 2]], [[5, 0, 0, 2], [6, 0, 0, 2]]], 10, 10, 1, 4, 1000, 9),
    ("A4 最多条数为0", [[[0, 0, 0, 2], [1, 1, 0, 2]]], 10, 10, 1, 4, 1000, 0),
    ("A5 空表", [], 10, 10, 1, 4, 1000, 3),
    ("A6 并列按下标升序", [[[5, 0, 0, 2], [6, 0, 0, 2]], [[0, 0, 0, 10], [0, 0, 0, 12]], [[7, 7, 0, 2], [8, 8, 0, 2]]], 20, 20, 1, 4, 1000, 3),
    ("A7 全在盒内等多行", [[[0, 0, 0, 2], [1, 1, 0, 2]], [[0, 0, 0, 2], [2, 2, 0, 2]]], 10, 10, 1, 4, 1000, 2),
    ("A8 三条混合取1", [[[5, 0, 0, 2], [6, 0, 0, 2]], [[0, 0, 0, 2], [1, 1, 0, 2]], [[4, -4, 0, 4], [-4, 4, 0, 4]]], 16, 16, 1, 8, 1000, 1),
]


def han(x):
    if isinstance(x, list):
        return "[" + ", ".join(han(v) for v in x) + "]"
    return str(x)


def main():
    for name, tb, w, h, near, far, ratio, n in CASES:
        rows = m937.table(tb, w, h, near, far, ratio)
        print("# %-18s 逐条表 = %s" % (name, han(rows)))
        print('_w10_等("%s", 转文本(渲染_齐次折线端点环批量反查裁剪率最差表(%s, %d, %d, %d, %d, %d, %d)), 转文本(%s))'
              % (name, han(tb), w, h, near, far, ratio, n, han(worst_table(tb, w, h, near, far, ratio, n))))


if __name__ == "__main__":
    main()
