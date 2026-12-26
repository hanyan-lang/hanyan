#!/usr/bin/env python3
"""生成_937裁剪率.py —— T937 `渲染_齐次折线端点环批量反查裁剪率表` 的期望值现算器。

裁剪率表口径（每条折线一行、按原表顺序、含被裁光的行）：
    [下标, 原段数, 留段数]
    原段数 = 该折线点数 - 1
    留段数 = T925 端点环裁剪后该折线贡献的段数（全裁光 → 0）

这里直接复用 `工具/生成_290批量.py` 的 Fraction 求交 + 定点切点 + 半上除像素模型
（独立于汉言实现的一套代码），按折线逐条数 run_poly 的输出条数，不做任何取整近似。
用法：python3 工具/生成_937裁剪率.py
"""
import importlib.util
import os

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("m290", os.path.join(HERE, "生成_290批量.py"))
m290 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m290)


def table(table, w, h, near, far, ratio):
    out = []
    for i, poly in enumerate(table):
        kept = len(m290.run_poly(poly, w, h, near, far, ratio))
        out.append([i, len(poly) - 1, kept])
    return out


CASES = [
    ("A1 单条全在盒内", [[[0, 0, 0, 2], [1, 1, 0, 2]]], 10, 10, 1, 4, 1000),
    ("A2 单条左右两切", [[[10, 0, 0, 2], [-10, 0, 0, 2]]], 20, 20, 1, 4, 1000),
    ("A3 空表", [], 10, 10, 1, 4, 1000),
    ("A4 一条穿出再穿回", [[[0, 0, 0, 2], [0, 0, 0, 0], [0, 0, 0, 2]]], 10, 10, 1, 4, 1000),
    ("A5 三条混合", [[[5, 0, 0, 2], [6, 0, 0, 2]], [[0, 0, 0, 2], [1, 1, 0, 2]], [[4, -4, 0, 4], [-4, 4, 0, 4]]], 16, 16, 1, 8, 1000),
    ("A6 两条全在外", [[[5, 0, 0, 2], [6, 0, 0, 2]], [[0, 0, 0, 10], [0, 0, 0, 12]]], 20, 20, 1, 4, 1000),
    ("A7 宽高不等 比例 2000", [[[0, 0, 0, 2], [6, 2, 0, 2]]], 16, 6, 1, 4, 2000),
    ("A8 四点折线中段出盒", [[[0, 0, 0, 2], [9, 0, 0, 2], [9, 9, 0, 2], [0, 9, 0, 2]]], 12, 12, 1, 4, 1000),
]


def han(x):
    if isinstance(x, list):
        return "[" + ", ".join(han(v) for v in x) + "]"
    return str(x)


def main():
    for name, tb, w, h, near, far, ratio in CASES:
        exp = table(tb, w, h, near, far, ratio)
        print('_cl_等("%s", 转文本(渲染_齐次折线端点环批量反查裁剪率表(%s, %d, %d, %d, %d, %d)), 转文本(%s))'
              % (name, han(tb), w, h, near, far, ratio, han(exp)))


if __name__ == "__main__":
    main()
