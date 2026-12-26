#!/usr/bin/env python3
"""生成_945阈值表.py —— T945 `渲染_齐次折线端点环批量反查裁剪率阈值表(折线表, 宽, 高, 近平, 远, 比例, 阈值千分比)`
的期望值现算器。

口径：先取 T937 逐条表（每行 [下标, 原段, 留段]），只留「留/原 < 阈值/1000」的行，
保持 T937 的原始顺序（按下标升序）；阈值千分比 <= 0 → []；空表 → []。
比较用 Fraction（精确），不做浮点，也不用交叉相乘以外的手段。
逐条 原段 / 留段 由 `生成_937裁剪率.py` 的 table() 现算。
用法：python3 工具/生成_945阈值表.py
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


def filter_table(tb, w, h, near, far, ratio, thr):
    rows = m937.table(tb, w, h, near, far, ratio)
    if thr <= 0:
        return []
    lim = Fraction(thr, 1000)
    return [r for r in rows if Fraction(r[2], r[1]) < lim]


CASES = [
    # (名, 折线表, 宽, 高, 近平, 远, 比例, 阈值千分比)
    ("A1 四条 阈值1000 留<原", TB4, 12, 12, 1, 4, 1000, 1000),
    ("A2 四条 阈值500 留<原一半", TB4, 12, 12, 1, 4, 1000, 500),
    ("A3 四条 阈值300", TB4, 12, 12, 1, 4, 1000, 300),
    ("A4 四条 阈值1 几乎全滤掉", TB4, 12, 12, 1, 4, 1000, 1),
    ("A5 四条 阈值2000 全留（留<原）", TB4, 12, 12, 1, 4, 1000, 2000),
    ("A6 阈值0 回空表", TB4, 12, 12, 1, 4, 1000, 0),
    ("A7 空表", [], 10, 10, 1, 4, 1000, 1000),
    ("A8 三条 阈值750", TB3, 16, 16, 1, 8, 1000, 750),
    ("A9 两条 阈值1000", TB2, 10, 10, 1, 4, 1000, 1000),
    ("A10 四条 阈值999 全保留率<1 的都留", TB4, 12, 12, 1, 4, 1000, 999),
]


def han(x):
    if isinstance(x, list):
        return "[" + ", ".join(han(v) for v in x) + "]"
    return str(x)


def main():
    for name, tb, w, h, near, far, ratio, thr in CASES:
        rows = m937.table(tb, w, h, near, far, ratio)
        got = filter_table(tb, w, h, near, far, ratio, thr)
        print("# %-22s 逐条表 = %s" % (name, han(rows)))
        print('_w11_等("%s", 转文本(渲染_齐次折线端点环批量反查裁剪率阈值表(%s, %d, %d, %d, %d, %d, %d)), 转文本(%s))'
              % (name, han(tb), w, h, near, far, ratio, thr, han(got)))


if __name__ == "__main__":
    main()
