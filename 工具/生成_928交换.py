"""T928 整数位段按掩码交换 的独立模型：位串操作，不碰移位与掩码。

语义：宽 = 64 - max(起甲, 起乙)；掩码第 k 位为 1 时，交换 甲 的 起甲+k 位 与 乙 的 起乙+k 位；其余位不动。
输出 [新甲, 新乙] 的 64 位有符号十进制表示。
用法：python3 工具/生成_928交换.py
"""
M64 = (1 << 64) - 1


def bits(v):
    u = v & M64
    return [(u >> i) & 1 for i in range(64)]


def val(bs):
    v = 0
    for i, b in enumerate(bs):
        if b:
            v |= 1 << i
    if v >= 1 << 63:
        v -= 1 << 64
    return v


def mask_swap(a, b, sa, sb, m):
    assert 0 <= sa < 64 and 0 <= sb < 64 and m >= 0
    w = 64 - max(sa, sb)
    assert m >> w == 0, "mask overflow"
    ba, bb = bits(a), bits(b)
    for k in range(w):
        if (m >> k) & 1:
            ba[sa + k], bb[sb + k] = bb[sb + k], ba[sa + k]
    return [val(ba), val(bb)]


CASES = [
    ("A1 全 1 掩码等于整段交换", 0x0F0F, 0xF0F0, 0, 0, 0xFFFF),
    ("A2 只换低 4 位", 0xAB, 0x50, 0, 0, 0b1111),
    ("A3 隔位换 0b0101", 0xAB, 0x50, 0, 0, 0b0101),
    ("A4 掩码 0 都不动", 0x1234, 0x5678, 0, 0, 0),
    ("A5 低搬到高", 0x000F, 0x0000, 0, 60, 0b1111),
    ("A6 高搬到低", 0xF000000000000000, 0x0, 60, 0, 0b1111),
    ("A7 负数两边", -1, 0, 0, 0, 0b1010),
    ("A8 单点交换", 0x1, 0x0, 0, 5, 0b1),
    ("A9 宽 1 顶位交换", 0x0, 0xC000000000000000, 63, 63, 0b1),
    ("A10 起甲 8 / 起乙 0", 0xFF00, 0x00FF, 8, 0, 0xFF),
]

if __name__ == "__main__":
    for name, a, b, sa, sb, m in CASES:
        print(name, mask_swap(a, b, sa, sb, m))
