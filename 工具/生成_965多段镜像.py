#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""T965 期望值生成器：整数位段按掩码合并范围三态域外镜像多段。

完全按规格逐位建模，不照抄实现的掩码算术：
  对 p in [0, 64-起甲) 这一整个可用宽度逐位判定结果位：
    有效位 = 起 <= p < 起+宽 且 掩码第 p 位 = 1；
    有效位且域内位图第 p 位 = 1 -> 取 op(甲[p], 乙[源(p)])，若取反位图第 p 位 = 1 再取补；
    有效位且域内位图第 p 位 = 0 -> 保留甲[p]；
    闲位且域外位图第 p 位 = 0 -> 保留甲[p]；
    闲位且域外位图第 p 位 = 1 -> 域外取反位图第 p 位 0 取 1、1 取 0。
  [0, 起甲) 恒保留甲的对应位。

  镜像段位图 是「窗口内偏移」空间上的位图（第 o 位 = 偏移 o 是否属于某个镜像段）：
    镜像 = 0          -> 乙的源偏移恒为 o（镜像段位图无关）；
    镜像 = 1          -> 段位图里每一段「极大连续 1 串」[a, b) 各自内部反转：
                         偏移 o ∈ [a, b) 的源偏移 = a + (b - 1 - o)；串外偏移源偏移 = o。
  乙的绝对取位 = 起乙 + 起 + 源偏移（与 T958/T960/T962 的 起乙 + 起 基址一致）。

  本模型的构造方式与实现不同：先把每个偏移的「源偏移」算成一张显式映射表
  （用「收集连续成员 → 反转读取」的方式建，而不是边算边写位），再逐位取乙。
"""
import random
import sys

M = (1 << 64) - 1


def bit(v, i):
    return (v >> i) & 1


def s64(v):
    v &= M
    return v - (1 << 64) if v >> 63 else v


def 源偏移图(宽, 段位图, 镜像):
    """构造偏移 -> 源偏移 的映射表（长度 宽）。"""
    映射 = list(range(宽))
    if 镜像 != 1 or 段位图 == 0:
        return 映射
    o = 0
    while o < 宽:
        if bit(段位图, o) == 0:
            o += 1
            continue
        成员 = []
        e = o
        while e < 宽 and bit(段位图, e) == 1:
            成员.append(e)
            e += 1
        # 段内反转：成员依次取段的倒序成员作为源
        for i, dst in enumerate(成员):
            映射[dst] = 成员[len(成员) - 1 - i]
        o = e
    return 映射


def model(a, b, sa, sb, st, w, m, k, om, onm, im, nm, mir, seg):
    wf = 64 - sa
    映射 = 源偏移图(w, seg, mir)
    res = 0
    for p in range(0, sa):
        res |= bit(a, p) << p
    for p in range(0, wf):
        abit = bit(a, sa + p)
        inwin = st <= p < st + w
        if inwin:
            src = 映射[p - st]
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
    # (甲, 乙, 起甲, 起乙, 起, 宽, 掩码, 口径, 域外位图, 域外取反位图, 域内位图, 取反位图, 镜像, 镜像段位图, 说明)
    (0b1010, 0b0001, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 0, 0b1111, "镜像0：段位图无关，10|1=11"),
    (0b1010, 0b0001, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 1, 0b1111, "全窗口一段：乙b0->o3，10|8=10"),
    (0b1010, 0b0001, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 1, 0b0011, "只反 o0..1：乙b1=0 到 o0，乙b0=1 到 o1 -> 10"),
    (0b1010, 0b0001, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 1, 0b1100, "只反 o2..3：乙高2位全0，低2位顺向 -> 11"),
    (0b0000, 0b0101, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 1, 0b0101, "两段各长1：单点反转=恒等 -> 5"),
    (0b0000, 0b1011, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 1, 0b0110, "中段 o1..2 反：b1->o2、b2->o1 -> bit0+bit2+bit3 = 1101 = 13"),
    (0b0000, 0b1101, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 1, 0b1001, "两段 o0 与 o3：各长1 -> 恒等 1101 = 13"),
    (0b0000, 0b1010, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 1, 0b0010, "段只盖 o1（长1）-> 恒等 10"),
    (0b1100, 0b0011, 0, 0, 0, 4, 15, 2, 0, 0, 15, 0, 1, 0b0110, "异或 + 中段反：o0=0^1=1、o1=0^0=0、o2=1^1=0、o3=1^0=1 -> 9"),
    (0b0000, 0b000000, 0, 0, 2, 4, 60, 0, 0, 0, 60, 0, 1, 0b1111, "起=2 全段：甲乙皆0，全反仍是0"),
    (0xF00, 0b1100, 4, 2, 0, 4, 15, 0, 0, 0, 15, 0, 1, 0b0110, "起甲4起乙2 中段反：窗口 1,0,1,0 或 x=240 -> 3920"),
    (0b1111, 0b1000, 0, 0, 0, 4, 0b0011, 0, 0, 0, 0b0011, 0, 1, 0b1100, "段只落闲位：15 不变"),
    (0b0000, 0b0101, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 1, 0b0000, "段位图全0：与镜像0 同 -> 5"),
    (0b0000, 0b0110, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 1, 0b0110, "窗内 o1..2 反：b2=1->o1、b1=1->o2 -> bit1+bit2 = 6"),
]


def main():
    if len(sys.argv) > 1 and sys.argv[1] == "fuzz":
        rnd = random.Random(965)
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
            a = rnd.randrange(0, 1 << 40)
            b = rnd.randrange(0, 1 << 40)
            e = model(a, b, sa, sb, st, w, m, k, om, onm, im, nm, mir, seg)
            lines.append(
                "说 转文本(整数位段按掩码合并范围三态域外镜像多段(%d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d)) + \" 期 \" + 转文本(%d)"
                % (a, b, sa, sb, st, w, m, k, om, onm, im, nm, mir, seg, e)
            )
        print("\n".join(lines))
        return
    for i, c in enumerate(CASES, 1):
        v = model(*c[:14])
        print("A%d = %d   # %s" % (i, v, c[14]))


if __name__ == "__main__":
    main()
