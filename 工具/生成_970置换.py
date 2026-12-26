# -*- coding: utf-8 -*-
"""工具/生成_970置换.py —— T970 的独立模型（只用于现算断言期望，不参与运行时）。

刻意与 hanyan.py 的实现走不同路径：这里把窗口位先摊成「位列表」，镜像用列表切片反转、
置换用列表切片重排，实现里则是原地位运算。两边独立落地，结果一致才算数。
"""

M64 = (1 << 64) - 1


def merge_perm(a, b, sa, sb, st, w, mask, k, om, onm, im, nm, mirror, seg, pseg, tbl):
    ua = a & M64
    ub = b & M64
    low = ua & ((1 << sa) - 1) if sa > 0 else 0
    x = ua >> sa
    y = ub >> sb
    bits = [(y >> (st + i)) & 1 for i in range(w)]

    # 第一层：段内反转（T965）
    if mirror == 1 and seg:
        i = 0
        while i < w:
            if (seg >> i) & 1:
                j = i
                while j < w and ((seg >> j) & 1):
                    j += 1
                bits[i:j] = bits[i:j][::-1]
                i = j
            else:
                i += 1

    # 第二层：段内按表分块重排（T970）
    n = len(tbl)
    if pseg:
        i = 0
        while i < w:
            if (pseg >> i) & 1:
                j = i
                while j < w and ((pseg >> j) & 1):
                    j += 1
                ln = j - i
                q = 0
                while q * n + n <= ln:
                    base = i + q * n
                    blk = bits[base:base + n]
                    bits[base:base + n] = [blk[tbl[t]] for t in range(n)]
                    q += 1
                i = j
            else:
                i += 1

    y2 = y & ~(((1 << w) - 1) << st if w > 0 else 0)
    for t in range(w):
        if bits[t]:
            y2 |= 1 << (st + t)
    y = y2

    if k == 0:
        z = x | y
    elif k == 1:
        z = x & y
    elif k == 2:
        z = x ^ y
    elif k == 3:
        z = ~(x ^ y) & M64
    else:
        z = ~(x & y) & M64

    wf = 64 - sa
    dom = (((1 << w) - 1) << st) if w > 0 else 0
    live = dom & mask
    full = ((1 << wf) - 1) if wf < 64 else M64
    idle = full & ~live
    sel = live & im
    inv = sel & nm
    z = (z & sel & ~inv) | (~z & inv) | (x & live & ~im)
    isel = idle & om
    iinv = isel & onm
    z = z | (x & idle & ~om) | (isel & ~iinv)
    z = z & ~iinv
    z &= M64
    return signed(low | (z << sa))


def signed(v):
    v &= M64
    return v - (1 << 64) if v >> 63 else v


def 说(标签, *args):
    print(标签, *args)


if __name__ == "__main__":
    print("== A1 恒等表（[0]）与 T968 洗牌=0 一致")
    print(merge_perm(10, 1, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 0, 15, 15, [0]))
    print("== A2 表[1,0] 等价 T968 全窗洗（乙=1 窗[0,0,0,1]）")
    print(merge_perm(0, 1, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 0, 0, 15, [1, 0]))
    print("== A3 段长 2 < 表长 3 → 尾块不动（乙位0=1 → 仍 1）")
    print(merge_perm(0, 1, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 0, 0, 3, [2, 0, 1]))
    print("== A4 段长 6、n=4：首块按[2,0,1,3]，尾 2 位不动")
    # 乙窗 [0,0,0,0,0,1]（bit5=1），段位图 0b111111，表 [2,0,1,3]
    print(merge_perm(0, 1 << 5, 0, 0, 0, 6, 63, 0, 0, 0, 63, 0, 0, 0, 63, [2, 0, 1, 3]))
    print("== A5 表 [2,0,1] 三段循环：乙窗 bit0=1")
    print(merge_perm(0, 1, 0, 0, 0, 6, 63, 0, 0, 0, 63, 0, 0, 0, 63, [2, 0, 1]))
    print("== A6 镜像 + 置换（先镜像再置换）")
    # 乙窗 6 位 = 0b100100 (bit2,bit5), 镜像段全 6, 置换段全 6, 表 [2,0,1,3]
    print(merge_perm(0, 0b100100, 0, 0, 0, 6, 63, 0, 0, 0, 63, 0, 1, 63, 63, [2, 0, 1, 3]))
    print("== A7 起/起甲 偏移：起=2 起甲=8 起乙=3（乙 = 0b101<<3 = 40）")
    print(merge_perm(0xAB, 40, 8, 3, 2, 3, 7 << 2, 2, 0, 0, 7, 0, 0, 0, 7, [1, 2, 0]))
    print("== A10 同 A5，但口径 1（与）")
    print(merge_perm(0xFF, 1, 0, 0, 0, 6, 63, 1, 0, 0, 63, 0, 0, 0, 63, [2, 0, 1]))
    print("== A11 置换 + 域内位图只选低 3 位（im=7）、取反位图 bit1")
    print(merge_perm(0, 0b110, 0, 0, 0, 6, 63, 0, 0, 0, 7, 2, 0, 0, 63, [2, 0, 1]))
    print("== A12 表长 8 全窗反序（等价 8 位镜像）")
    print(merge_perm(0, 0b10110001, 0, 0, 0, 8, 255, 0, 0, 0, 255, 0, 1, 255, 0, [7, 6, 5, 4, 3, 2, 1, 0]))
    print("== A8 反序表 [3,2,1,0] 在段长 4 上 == 镜像段（等价关系）")
    print(merge_perm(0, 0b1010, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 1, 15, 0, [3, 2, 1, 0]))
    print("== A9 同参数但置换段=0（不置换）")
    print(merge_perm(0, 0b1010, 0, 0, 0, 4, 15, 0, 0, 0, 15, 0, 0, 15, 0, [3, 2, 1, 0]))
