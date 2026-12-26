# -*- coding: utf-8 -*-
"""T950 期望现算器：整数位段按掩码合并范围三段域外 —— 逐位模型（与实现的掩码算术完全独立）。

位表模型：结果 bit(起甲 + p)，p 为窗口位号（窗口 = [0, 宽全)，宽全 = 64 - 起甲）
  p < 起 或 掩码位 p = 0（即 p 不在「区间 ∩ 掩码」里）
      -> 域外值：p < 界一 -> 值一；界一 <= p < 界二 -> 值二；否则 -> 值三
  p 落在 [起, 起+宽) 且 掩码位 p = 1
      -> op(口径, 甲 bit(起甲+p), 乙 bit(起乙+p))
低 [0, 起甲) 原样保留甲的位。
"""
import sys


def bit(x, i):
    return (x >> i) & 1


def op(k, u, v):
    if k == 0:
        return u | v
    if k == 1:
        return u & v
    if k == 2:
        return u ^ v
    if k == 3:
        return 1 - (u ^ v)
    if k == 4:
        return 1 - (u & v)
    raise ValueError(k)


def model(a, b, sa, sb, st, w, mask, k, b1, b2, v1, v2, v3):
    ua = a & ((1 << 64) - 1)
    ub = b & ((1 << 64) - 1)
    wf = 64 - sa
    assert 0 <= sa < 64 and 0 <= sb < 64 and sb + wf <= 64
    assert mask >= 0 and (wf >= 64 or mask < (1 << wf))
    assert 0 <= st <= wf and 0 <= w and st + w <= wf
    assert 0 <= b1 <= b2 <= wf, (b1, b2, wf)
    assert v1 in (0, 1) and v2 in (0, 1) and v3 in (0, 1)
    out = 0
    for r in range(64):
        if r < sa:
            v = bit(ua, r)
        else:
            p = r - sa
            if st <= p < st + w and (mask >> p) & 1:
                v = op(k, bit(ua, r), bit(ub, sb + p))
            else:
                if p < b1:
                    v = v1
                elif p < b2:
                    v = v2
                else:
                    v = v3
        out |= (v & 1) << r
    return out - (1 << 64) if out >= (1 << 63) else out


CASES = [
    # (a, b, sa, sb, st, w, mask, k, b1, b2, v1, v2, v3)
    (170, 255, 0, 0, 0, 8, 255, 3, 2, 5, 1, 0, 1),      # A1 掩码全1 无闲位 三段值不起作用
    (43981, 3054, 0, 0, 4, 8, 0, 0, 3, 6, 1, 0, 0),     # A2 掩码0 窗内全闲 三段各填一段
    (43981, 3054, 0, 0, 4, 8, 15, 0, 2, 4, 1, 1, 0),    # A3 低2位有效 闲位分三段
    (4095, 240, 4, 0, 2, 3, 28, 3, 1, 3, 1, 0, 0),      # A4 起甲4 三段界 1/3
    (4095, 240, 4, 0, 2, 3, 28, 2, 0, 2, 0, 1, 0),      # A5 界一0（首段空）
    (4095, 240, 4, 0, 2, 3, 28, 1, 5, 5, 1, 1, 0),      # A6 界一=界二=5（中段空）
    (255, 15, 4, 0, 0, 4, 15, 2, 2, 6, 1, 0, 1),        # A7 起甲4 口径2
    (2047, 31, 3, 2, 1, 5, 31, 4, 1, 4, 1, 0, 0),       # A8 起甲3 起乙2 口径4
    (77, 200, 3, 1, 2, 6, 60, 2, 2, 3, 0, 1, 1),        # A9 起乙1 口径2
    (65535, 0, 8, 0, 8, 8, 255, 1, 4, 8, 0, 1, 0),      # A10 起甲8 区间落窗底 全落域外
    (0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0),            # A11 宽0 全窗闲 首段=全窗
    (12345, 54321, 7, 3, 3, 7, 127, 0, 3, 9, 0, 1, 1),  # A12 起甲7 起乙3
]


def main():
    print("# ---------- A 定值（来自 生成_950三段.py） ----------")
    for i, c in enumerate(CASES, 1):
        v = model(*c)
        lit = '"%d"' % v if v >= 0 else '转文本(0 - %d)' % (-v)
        args = ", ".join(str(x) for x in c)
        print('_yh14_等("A%d(%s)", 转文本(整数位段按掩码合并范围三段域外(%s)), %s)' % (i, args, args, lit))


if __name__ == "__main__":
    main()
