# 工具/生成_952位图.py —— T952 期望值生成器（逐位模型，与实现的掩码算术独立）
# 整数位段按掩码合并范围域外位图(甲, 乙, 起甲, 起乙, 起, 宽, 掩码, 口径, 位图)
#   宽全 = 64 - 起甲；x = 甲 >> 起甲；y = 乙 >> 起乙
#   对窗口位号 p in [0, 宽全)：
#     p 在区间 [起, 起+宽) 且 掩码第 p 位 = 1  -> 结果位 = op(x_p, y_p)       （域内）
#     否则                                    -> 结果位 = 位图第 p 位          （域外，逐位指定）
#   高位：[0, 起甲) 原样保留甲。
# 注意：这里按「结果位下标 r」逐位走，不复用任何掩码/移位技巧。

def model(a, b, sa, sb, st, w, m, k, bm):
    wf = 64 - sa
    assert 0 <= sa < 64 and 0 <= sb < 64 and sb + wf <= 64
    assert 0 <= m < (1 << wf), f"掩码超出可用宽度 m={m} wf={wf}"
    assert 0 <= st <= wf and 0 <= w and st + w <= wf
    assert 0 <= k <= 4
    assert 0 <= bm < (1 << wf), f"位图超出可用宽度 bm={bm} wf={wf}"
    ua = a & 0xFFFFFFFFFFFFFFFF
    ub = b & 0xFFFFFFFFFFFFFFFF
    low = ua & ((1 << sa) - 1)
    x = ua >> sa
    y = ub >> sb
    z = 0
    for p in range(wf):
        inside = (st <= p < st + w) and ((m >> p) & 1) == 1
        if inside:
            xp = (x >> p) & 1
            yp = (y >> p) & 1
            if k == 0:
                bit = xp | yp
            elif k == 1:
                bit = xp & yp
            elif k == 2:
                bit = xp ^ yp
            elif k == 3:
                bit = 0 if (xp ^ yp) == 1 else 1
            else:
                bit = 0 if (xp & yp) == 1 else 1
        else:
            bit = (bm >> p) & 1
        if bit:
            z |= (1 << p)
    r = low | (z << sa)
    r &= 0xFFFFFFFFFFFFFFFF
    if r >= (1 << 63):
        r -= (1 << 64)
    return r


CASES = [
    # 甲, 乙, 起甲, 起乙, 起, 宽, 掩码, 口径, 位图
    (170, 255, 0, 0, 0, 8, 255, 3, 0),
    (43981, 3054, 0, 0, 4, 8, 0xFF, 0, 3),
    (43981, 3054, 0, 0, 4, 8, 0x0F, 0, 255),
    (4095, 240, 4, 0, 2, 3, 28, 3, 7),
    (4095, 240, 4, 0, 2, 3, 28, 2, 0),
    (4095, 240, 4, 0, 2, 3, 28, 1, 1023),
    (255, 15, 4, 0, 0, 4, 15, 2, 1),
    (2047, 31, 3, 2, 1, 5, 31, 4, 31),
    (77, 200, 3, 1, 2, 6, 60, 2, 45),
    (65535, 0, 8, 0, 8, 8, 0xFF, 1, 128),
    (0, 0, 0, 0, 0, 0, 0, 0, 0),
    (12345, 54321, 7, 3, 3, 7, 127, 0, 96),
]


def show(r):
    if r < 0:
        return "转文本(0 - %d)" % (-r)
    return '"%d"' % r


def main():
    for i, c in enumerate(CASES, 1):
        r = model(*c)
        print('_yh15_等("A%d%r", 转文本(整数位段按掩码合并范围域外位图(%s)), %s)'
              % (i, c, ", ".join(str(v) for v in c), show(r)))
    # B1 用到的「三段等价位图」：宽全 8、界一 3、界二 6、值一 1、值二 0、值三 1
    wf = 8
    bm = 0
    for p in range(wf):
        if p < 3:
            bit = 1
        elif p < 6:
            bit = 0
        else:
            bit = 1
        if bit:
            bm |= 1 << p
    print("# 三段等价位图（界一 3 / 界二 6 / 值 1,0,1）= %d" % bm)
    r1 = model(43981, 3054, 56, 0, 0, 8, 0x99, 0, bm)
    print("# B1 位图版期望 %d" % r1)


if __name__ == "__main__":
    main()
