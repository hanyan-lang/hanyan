# -*- coding: utf-8 -*-
"""T949 期望现算器：裁剪率分档边界表（自定义千分比边界）。
输入是 T937/T947 已钉住的「原段 / 留段」对（保留率 = 留/原），
分档规则：千分 = floor(留*1000/原)（Fraction 求 floor，与实现的整数整除是两条路）；
档 = 边界表里 <= 千分的条目数（边界严格递增、每项 0..1000）；返回长度 = 边界数 + 1。
"""
from fractions import Fraction

SET1 = [(1, 1), (1, 0), (2, 1), (1, 1)]   # 四条 2 点折线：1000 / 0 / 500 / 1000 千分
SET2 = [(1, 0), (1, 1), (1, 1)]           # 三条：0 / 1000 / 1000 千分

def thousand(yuan, liu):
    v = Fraction(liu * 1000, yuan)
    return v.numerator // v.denominator

def buckets(pairs, bounds):
    cnt = [0] * (len(bounds) + 1)
    for yuan, liu in pairs:
        t = thousand(yuan, liu)
        k = sum(1 for b in bounds if b <= t)
        cnt[k] += 1
    return cnt

CASES = [
    ("A1 四条 边界250/500/750（与 T947 四档等价）", SET1, [250, 500, 750]),
    ("A2 四条 边界空表 → 1 档", SET1, []),
    ("A3 四条 边界500 → 2 档", SET1, [500]),
    ("A4 三条 边界0/1000 → 3 档", SET2, [0, 1000]),
    ("A5 三条 边界1000 → 2 档", SET2, [1000]),
    ("A8 四条 边界1000 → 2 档", SET1, [1000]),
    ("A9 四条 边界501 → 2 档（500 千分落 0 档）", SET1, [501]),
    ("A10 四条 边界0 → 2 档（全落 1 档）", SET1, [0]),
]

if __name__ == '__main__':
    for name, pairs, bounds in CASES:
        print(name, '=>', buckets(pairs, bounds))
    print('A6 四条 边界1..10 =>', buckets(SET1, list(range(1, 11))))
    print('A7 空表 边界250/500 =>', buckets([], [250, 500]))
    print('B3 四条 边界0/250/500/750 =>', buckets(SET1, [0, 250, 500, 750]))
