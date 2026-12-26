#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""T968 期望值生成器：整数位段按掩码合并范围多段洗牌。

规格（逐位建模，与实现路径不同）：
  1. 窗口值表：窗[o] = 乙 的第 (起乙 + 起 + o) 位，o ∈ [0, 宽)。
  2. 镜像：镜像段位图里每段「极大连续 1 串」[a, b) 内部整体反转（= T965）。
  3. 洗牌：洗牌段位图里每段「极大连续 1 串」[a, b) 内部相邻奇偶位对调
     （偏移 a 与 a+1 互换、a+2 与 a+3 互换……段尾孤立位不动）；先镜像后洗牌。
  4. 合并：口径 0 或 / 1 与 / 2 异 / 3 同或 / 4 与非；有效位 = 起<=p<起+宽 且 掩码[p]=1；
     有效位且域内位图[p]=1 -> 取 op（取反位图[p]=1 再取补），否则保留甲；
     闲位且域外位图[p]=1 -> 取反位图对应位决定填 1/0，否则保留甲；[0, 起甲) 恒保留甲。

  本模型的窗口重排用「列表切片 + 逐对交换」实现（先算出一整张窗口值表再回写），
  实现里是「在 y 上原地按位异或交换」，两条路径不同，fuzz 对拍才有意义。
"""
import random
import sys

M = (1 << 64) - 1


def bit(v, i):
    return (v >> i) & 1


def s64(v):
    v &= M
    return v - (1 << 64) if v >> 63 else v


def 窗表(b, sb, st, w):
    return [bit(b, sb + st + o) for o in range(w)]


def 重排(窗, 宽, 镜像, 段, 洗牌):
    表 = list(窗)
    if 镜像 == 1 and 段 != 0:
        o = 0
        while o < 宽:
            if bit(段, o) == 1:
                e = o
                while e < 宽 and bit(段, e) == 1:
                    e += 1
                表[o:e] = 表[o:e][::-1]
                o = e
            else:
                o += 1
    if 洗牌 != 0:
        o = 0
        while o < 宽:
            if bit(洗牌, o) == 1:
                e = o
                while e < 宽 and bit(洗牌, e) == 1:
                    e += 1
                段值 = 表[o:e]
                for t in range(0, len(段值) - 1, 2):
                    段值[t], 段值[t + 1] = 段值[t + 1], 段值[t]
                表[o:e] = 段值
                o = e
            else:
                o += 1
    return 表


def model(a, b, sa, sb, st, w, m, k, om, onm, im, nm, mir, seg, shf):
    wf = 64 - sa
    窗 = 重排(窗表(b, sb, st, w), w, mir, seg, shf)
    res = 0
    for p in range(0, sa):
        res |= bit(a, p) << p
    for p in range(0, wf):
        abit = bit(a, sa + p)
        inwin = st <= p < st + w
        bbit = 窗[p - st] if inwin else 0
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
        live = inwin and bit(m, p) == 1
        if live:
            v = (op ^ bit(nm, p)) if bit(im, p) == 1 else abit
        else:
            if bit(om, p) == 1:
                v = 0 if bit(onm, p) == 1 else 1
            else:
                v = abit
        res |= v << (sa + p)
    return s64(res)


# (甲, 乙, 起甲, 起乙, 起, 宽, 掩码, 口径, 域外位图, 域外取反位图, 域内位图, 取反位图, 镜像, 镜像段位图, 洗牌段位图, 说明)
CASES = [
    (0b1010, 0b0001, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 0, 0b1111, 0b0000, "洗牌0：与 T965 逐位一致 -> 10|1=11"),
    (0b0000, 0b0001, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 0, 0b0000, 0b1111, "全窗洗牌：[1,0,0,0]->[0,1,0,0] -> 2"),
    (0b0000, 0b0010, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 0, 0b0000, 0b0011, "只洗 [0,2)：[0,1,0,0]->[1,0,0,0] -> 1"),
    (0b0000, 0b0110, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 0, 0b0000, 0b1111, "全窗洗牌：[0,1,1,0]->[1,0,0,1] -> 9"),
    (0b0000, 0b0101, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 0, 0b0000, 0b0111, "洗 3 位 [0,3)：[1,0,1]->[0,1,1] -> 6"),
    (0b0000, 0b0001, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 1, 0b0011, 0b0011, "反 2 位再洗 2 位 = 恒等 -> 1"),
    (0b0000, 0b1010, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 1, 0b1111, 0b1111, "反 4 位再洗 4 位"),
    (0b0000, 0b1100, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 1, 0b0110, 0b0110, "中段反后洗：乙 b1b2=10"),
    (0b0000, 0b0110, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 1, 0b1111, 0b0011, "全窗反、只洗前 2 位"),
    (0b0000, 0b0110, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 1, 0b0011, 0b1111, "只反前 2 位、全窗洗"),
    (0b1100, 0b0011, 0, 0, 0, 4, 15, 2, 0, 0, 15, 0, 0, 0b0000, 0b1111, "异或 + 全窗洗"),
    (0, 0b1101, 0, 0, 2, 4, 60, 0, 0, 0, 60, 0, 1, 0b1111, 0b1111, "起=2 全窗反+洗"),
    (0xF00, 0b1100, 4, 2, 0, 4, 15, 0, 0, 0, 15, 0, 1, 0b1111, 0b0101, "起甲4 起乙2 全反 + 洗 [0,1) 与 [2,4)"),
    (0b1111, 0b1000, 0, 0, 0, 4, 0b0011, 0, 0, 0, 0b0011, 0, 0, 0b0000, 0b1100, "洗牌只落闲位：15 不变"),
    (0b0000, 0b100001, 0, 0, 0, 6, 63, 0, 0, 0, 63, 0, 0, 0b000000, 0b111111, "宽 6 全窗洗：[1,0,0,0,0,1]->[0,1,0,0,1,0]"),
]


def main():
    if len(sys.argv) > 1 and sys.argv[1] == "fuzz":
        rnd = random.Random(968)
        lines = []
        n = 120
        for _ in range(n):
            sa = rnd.randrange(0, 56)
            wf = 64 - sa
            sb = rnd.randrange(0, 8) if wf <= 56 else 0
            while sb + wf > 64:
                sb = 0
            w = rnd.randrange(0, min(wf, 12) + 1)
            st = rnd.randrange(0, wf - w + 1) if w < wf else 0
            m = rnd.randrange(0, 1 << 16) & ((1 << wf) - 1)
            im = rnd.randrange(0, 1 << 16) & ((1 << wf) - 1)
            nm = rnd.randrange(0, 1 << 16) & ((1 << wf) - 1)
            om = rnd.randrange(0, 1 << 16) & ((1 << wf) - 1)
            onm = rnd.randrange(0, 1 << 16) & ((1 << wf) - 1)
            k = rnd.randrange(0, 5)
            mir = rnd.randrange(0, 2)
            seg = rnd.randrange(0, 1 << w) if w > 0 else 0
            shf = rnd.randrange(0, 1 << w) if w > 0 else 0
            a = rnd.randrange(0, 1 << 40)
            b = rnd.randrange(0, 1 << 40)
            e = model(a, b, sa, sb, st, w, m, k, om, onm, im, nm, mir, seg, shf)
            lines.append(
                "说 转文本(整数位段按掩码合并范围多段洗牌(%d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d)) + \" 期 \" + 转文本(%d)"
                % (a, b, sa, sb, st, w, m, k, om, onm, im, nm, mir, seg, shf, e)
            )
        print("\n".join(lines))
        return
    for i, c in enumerate(CASES, 1):
        v = model(*c[:15])
        print("A%d = %d   # %s" % (i, v, c[15]))


if __name__ == "__main__":
    main()
