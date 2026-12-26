#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""T962 期望值生成器：整数位段按掩码合并范围三态域外镜像子区间。

完全按规格逐位建模，不照抄实现的掩码算术：
  对 p in [0, 64-起甲) 这一整个可用宽度逐位判定结果位，再决定该位是「有效位」还是「闲位」：
    有效位 = 起 <= p < 起+宽 且 掩码第 p 位 = 1；
    有效位且域内位图第 p 位 = 1 -> 取 op(甲[p], 乙[源(p)])，若取反位图第 p 位 = 1 再取补；
    有效位且域内位图第 p 位 = 0 -> 保留甲[p]；
    闲位且域外位图第 p 位 = 0 -> 保留甲[p]；
    闲位且域外位图第 p 位 = 1 -> 域外取反位图第 p 位 0 取 1、1 取 0。
  乙的取位偏移 源(p)：窗口内偏移 o = p - 起；镜像=0 时为 o；镜像=1 且 o 落在
    [镜像起, 镜像起+镜像宽) 时为 镜像起 + (镜像宽 - 1 - (o - 镜像起))；否则仍为 o。
  （镜像起 / 镜像宽 是「窗口内偏移」空间的量，不是绝对位下标。）
  [0, 起甲) 恒保留甲的对应位。
"""
import random
import sys

M = (1 << 64) - 1


def bit(v, i):
    return (v >> i) & 1


def s64(v):
    v &= M
    return v - (1 << 64) if v >> 63 else v


def model(a, b, sa, sb, st, w, m, k, om, onm, im, nm, mir, mis, miw):
    wf = 64 - sa
    res = 0
    for p in range(0, sa):
        res |= bit(a, p) << p
    for p in range(0, wf):
        abit = bit(a, sa + p)
        inwin = st <= p < st + w
        o = p - st
        if inwin:
            src = o
            if mir == 1 and mis <= o < mis + miw:
                src = mis + (miw - 1 - (o - mis))
            bbit = bit(b, sb + st + src)
        else:
            bbit = 0
        if k == 0:
            op = abit | bbit
        elif k == 1:
            op = abit & bbit
        elif k == 2:
            op = abit ^ bbit
        elif k == 3:
            op = 1 - (abit ^ bbit)
        else:
            op = 1 - (abit & bbit)
        live = (st <= p < st + w) and bit(m, p) == 1
        if live:
            if bit(im, p) == 1:
                v = op ^ bit(nm, p)
            else:
                v = abit
        else:
            if bit(om, p) == 1:
                v = 0 if bit(onm, p) == 1 else 1
            else:
                v = abit
        res |= v << (sa + p)
    return s64(res)


CASES = [
    # (甲, 乙, 起甲, 起乙, 起, 宽, 掩码, 口径, 域外位图, 域外取反位图, 域内位图, 取反位图, 镜像, 镜像起, 镜像宽, 说明)
    (0b1010, 0b0001, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 0, 0, 0, "镜像0：10|1=11"),
    (0b1010, 0b0001, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 1, 0, 4, "全窗口镜像：乙 b0 搬到 b3，10|8=10"),
    (0b1010, 0b0001, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 1, 0, 2, "只反b0b1：乙 bit1=1，10|2=10"),
    (0b1010, 0b0001, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 1, 2, 2, "反b2b3（全0）：与镜像0 同，10|1=11"),
    (0b1100, 0b0011, 0, 0, 0, 4, 15, 2, 0, 0, 15, 0, 1, 0, 4, "异或：乙反成1100，12^12=0"),
    (0b1100, 0b0011, 0, 0, 0, 4, 0, 0, 0, 0, 0, 0, 1, 0, 4, "掩码全0：结果=甲=12，镜像无关"),
    (0b0000, 0b0000, 0, 0, 0, 4, 0, 0, 15, 5, 0, 0, 0, 0, 0, "闲位三态：1010=10"),
    (0b1111, 0b1000, 0, 0, 0, 4, 0b0011, 0, 0, 0, 0b0011, 0, 1, 2, 2, "子区间只落在闲位：15"),
    (0b0000, 0b1010, 0, 0, 0, 4, 15, 1, 0, 0, 15, 0b0100, 1, 0, 4, "与+取反位b2：乙反成0101，与0=0，反b2得4"),
    (0xF00, 0b1100, 4, 2, 0, 4, 15, 0, 0, 0, 15, 0, 1, 0, 4, "起甲4起乙2全镜像：0xFC0=4032"),
    (0b0000, 0b0101, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 1, 0, 2, "乙0101 反b0b1 -> 0110=6"),
    (0b0000, 0b0101, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 1, 2, 1, "镜像宽1=恒等：5"),
    (0b0000, 0b0100, 0, 0, 2, 4, 60, 0, 0, 0, 60, 0, 1, 0, 4, "起=2：乙窗口基址=起乙+起=2，全反后乙b2搬到offset3 -> bit5 -> 32"),
    (0b0000, 0b0010100, 0, 0, 2, 4, 60, 0, 0, 0, 60, 0, 1, 1, 2, "起=2、只反offset1..2：b2->o0、b4->o1 -> bit2+bit3 -> 12"),
]


def main():
    if len(sys.argv) > 1 and sys.argv[1] == "fuzz":
        rnd = random.Random(962)
        lines = []
        n = 120
        for _ in range(n):
            sa = rnd.randrange(0, 56)
            wf = 64 - sa
            sb = rnd.randrange(0, min(8, 64 - wf) + 1) if 64 - wf > 0 else 0
            while sb + wf > 64:
                sb = 0
            w = rnd.randrange(0, min(wf, 12) + 1)
            st = rnd.randrange(0, wf - w + 1) if w < wf else 0
            m = rnd.randrange(0, 1 << min(wf, 16)) & ((1 << wf) - 1)
            im = rnd.randrange(0, 1 << min(wf, 16)) & ((1 << wf) - 1)
            nm = rnd.randrange(0, 1 << min(wf, 16)) & ((1 << wf) - 1)
            om = rnd.randrange(0, 1 << min(wf, 16)) & ((1 << wf) - 1)
            onm = rnd.randrange(0, 1 << min(wf, 16)) & ((1 << wf) - 1)
            k = rnd.randrange(0, 5)
            mir = rnd.randrange(0, 2)
            miw = rnd.randrange(0, w + 1)
            mis = rnd.randrange(0, w - miw + 1)
            a = rnd.randrange(0, 1 << 40)
            b = rnd.randrange(0, 1 << 40)
            e = model(a, b, sa, sb, st, w, m, k, om, onm, im, nm, mir, mis, miw)
            lines.append(
                "说 转文本(整数位段按掩码合并范围三态域外镜像子区间(%d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d)) + \" 期 \" + 转文本(%d)"
                % (a, b, sa, sb, st, w, m, k, om, onm, im, nm, mir, mis, miw, e)
            )
        print("\n".join(lines))
        return
    for i, c in enumerate(CASES, 1):
        v = model(*c[:15])
        print("A%d = %d   # %s" % (i, v, c[15]))


if __name__ == "__main__":
    main()
