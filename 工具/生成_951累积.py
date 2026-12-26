# -*- coding: utf-8 -*-
"""T951 期望现算器：裁剪率分档边界累积占比千分表。
千分(单条) = floor(留*1000/原)（Fraction 求 floor）；档 k = 边界表里 <= 千分 的条目数；
累积占比千分[k] = floor( (sum(计[0..k])) * 1000 / 总 )；总 = 0 时全 0。
"""
from fractions import Fraction

SET1 = [(1, 1), (1, 0), (2, 1), (1, 1)]
SET2 = [(1, 0), (1, 1), (1, 1)]


def thousand(yuan, liu):
    v = Fraction(liu * 1000, yuan)
    return v.numerator // v.denominator


def cum(pairs, bounds):
    cnt = [0] * (len(bounds) + 1)
    for y, l in pairs:
        t = thousand(y, l)
        cnt[sum(1 for b in bounds if b <= t)] += 1
    tot = sum(cnt)
    out, acc = [], 0
    for c in cnt:
        acc += c
        out.append(0 if tot == 0 else (Fraction(acc * 1000, tot).numerator // Fraction(acc * 1000, tot).denominator))
    return cnt, out


for name, pairs, bounds in [
    ("A1 四条 250/500/750", SET1, [250, 500, 750]),
    ("A2 四条 空表", SET1, []),
    ("A3 四条 500", SET1, [500]),
    ("A4 三条 0/1000", SET2, [0, 1000]),
    ("A5 三条 1000", SET2, [1000]),
    ("A6 四条 1..10", SET1, list(range(1, 11))),
    ("A7 空表折线 250/500", [], [250, 500]),
]:
    c, o = cum(pairs, bounds)
    print(name, "计=", c, "累积千分=", o)
