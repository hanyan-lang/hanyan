# 工具/生成_956三态.py —— T956 期望值生成器（逐位模型，与实现的掩码算术独立）
# 整数位段按掩码合并范围三态域内位图(甲, 乙, 起甲, 起乙, 起, 宽, 掩码, 口径, 域外位图, 域内位图, 取反位图)
#   宽全 = 64 - 起甲；x = 甲 >> 起甲；y = 乙 >> 起乙
#   对窗口位号 p in [0, 宽全)：
#     p 在区间 [起, 起+宽) 且 掩码第 p 位 = 1（有效位）
#         域内位图第 p 位 = 0 -> 结果位 = x_p                     （保留甲原位；取反位图对该位无效）
#         域内位图第 p 位 = 1、取反位图第 p 位 = 0 -> 结果位 = op(x_p, y_p)
#         域内位图第 p 位 = 1、取反位图第 p 位 = 1 -> 结果位 = 非 op(x_p, y_p)
#     其他（闲位）          -> 结果位 = 域外位图第 p 位
#   高位：[0, 起甲) 原样保留甲。
# 按「结果位下标」逐位走，不复用任何掩码/移位技巧。

def bit_of(xp, yp, k):
    if k == 0:
        return xp | yp
    if k == 1:
        return xp & yp
    if k == 2:
        return xp ^ yp
    if k == 3:
        return 0 if (xp ^ yp) == 1 else 1
    return 0 if (xp & yp) == 1 else 1


def model(a, b, sa, sb, st, w, m, k, om, im, nm):
    wf = 64 - sa
    assert 0 <= sa < 64 and 0 <= sb < 64 and sb + wf <= 64
    assert 0 <= m < (1 << wf), f"掩码超出可用宽度 m={m} wf={wf}"
    assert 0 <= st <= wf and 0 <= w and st + w <= wf
    assert 0 <= k <= 4
    assert 0 <= om < (1 << wf), f"域外位图超出可用宽度 om={om} wf={wf}"
    assert 0 <= im < (1 << wf), f"域内位图超出可用宽度 im={im} wf={wf}"
    assert 0 <= nm < (1 << wf), f"取反位图超出可用宽度 nm={nm} wf={wf}"
    ua = a & 0xFFFFFFFFFFFFFFFF
    ub = b & 0xFFFFFFFFFFFFFFFF
    low = ua & ((1 << sa) - 1)
    x = ua >> sa
    y = ub >> sb
    z = 0
    for p in range(wf):
        live = (st <= p < st + w) and ((m >> p) & 1) == 1
        xp = (x >> p) & 1
        yp = (y >> p) & 1
        if live:
            if (im >> p) & 1:
                bit = bit_of(xp, yp, k)
                if (nm >> p) & 1:
                    bit = 1 - bit
            else:
                bit = xp
        else:
            bit = (om >> p) & 1
        if bit:
            z |= (1 << p)
    r = low | (z << sa)
    r &= 0xFFFFFFFFFFFFFFFF
    if r >= (1 << 63):
        r -= (1 << 64)
    return r


CASES = [
    # 甲, 乙, 起甲, 起乙, 起, 宽, 掩码, 口径, 域外位图, 域内位图, 取反位图
    (43981, 3054, 0, 0, 4, 8, 255, 0, 3, 240, 0),
    (43981, 3054, 0, 0, 4, 8, 255, 0, 3, 240, 240),
    (43981, 3054, 0, 0, 4, 8, 255, 0, 3, 240, 16),
    (4095, 240, 4, 0, 2, 3, 28, 2, 7, 28, 28),
    (4095, 240, 4, 0, 2, 3, 28, 3, 7, 28, 0),
    (4095, 240, 4, 0, 2, 3, 28, 2, 7, 28, 4),
    (2047, 31, 3, 2, 1, 5, 31, 4, 31, 4, 4),
    (77, 200, 3, 1, 2, 6, 60, 2, 45, 20, 12),
    (65535, 0, 8, 0, 8, 8, 255, 1, 128, 128, 0),
    (170, 255, 0, 0, 0, 8, 255, 3, 0, 85, 17),
    (12345, 54321, 7, 3, 3, 7, 127, 0, 96, 8, 8),
    (255, 15, 4, 0, 1, 4, 15, 2, 1, 15, 1),
]


def show(r):
    if r < 0:
        return "转文本(0 - %d)" % (-r)
    return '"%d"' % r


def main():
    for i, c in enumerate(CASES, 1):
        r = model(*c)
        print('_yh17_等("A%d%r", 转文本(整数位段按掩码合并范围三态域内位图(%s)), %s)'
              % (i, c, ", ".join(str(v) for v in c), show(r)))
    # B 段要用的关系差值（全部由本模型现算，不看实现输出）
    t954 = model(4095, 240, 4, 0, 2, 3, 28, 2, 7, 28, 0)          # 域内全选、无取反
    t956_all_inv = model(4095, 240, 4, 0, 2, 3, 28, 2, 7, 28, 28)  # 全反
    t954_xnor = model(4095, 240, 4, 0, 2, 3, 28, 3, 7, 28, 0)      # 同或
    one_inv = model(4095, 240, 4, 0, 2, 3, 28, 2, 7, 28, 4)        # 只反 bit2
    t954_sel = model(43981, 3054, 0, 0, 4, 8, 255, 0, 3, 15, 0)
    t956_im0 = model(4095, 240, 4, 0, 2, 3, 28, 0, 7, 0, 15)
    t956_im0k4 = model(4095, 240, 4, 0, 2, 3, 28, 4, 7, 0, 15)
    t956_mask_out = model(4095, 240, 4, 0, 2, 3, 12, 2, 7, 12, 1)
    t956_mask_out0 = model(4095, 240, 4, 0, 2, 3, 12, 2, 7, 12, 0)
    print("# B 参考：t954=%d 全反=%d 同或=%d 单反bit2=%d 差=%d ; im0(k0)=%d im0(k4)=%d ; 反位在掩码外 %d / %d"
          % (t954, t956_all_inv, t954_xnor, one_inv, one_inv - t954, t956_im0, t956_im0k4,
             t956_mask_out, t956_mask_out0))
    print("# B1 t954 参考值 %d ; B4 差 %d ; B7 位图 15 参考 %d"
          % (t954_sel, one_inv - t954,
             model(4095, 240, 4, 0, 2, 3, 28, 2, 15, 0, 0)))


if __name__ == "__main__":
    main()
