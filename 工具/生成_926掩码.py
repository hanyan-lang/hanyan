"""T926 整数位段按掩码拷贝 的独立模型：一律用位串（字符串）做，不碰移位与掩码。

语义：宽 = 64 - max(起甲, 起乙)；掩码 的第 k 位（k < 宽）为 1 时，乙 的第 起乙+k 位 := 甲 的第 起甲+k 位；
其余位（掩码为 0 的位、以及起乙+宽 以上的位）保持 乙 原值；甲 一位不动。
输出 [甲, 新乙] 的 64 位有符号十进制表示。

用法：python3 工具/生成_926掩码.py
"""
M64 = (1 << 64) - 1


def bits(v, n=64):
    u = v & M64
    return [(u >> i) & 1 for i in range(n)]  # 低位在前


def val(bs):
    v = 0
    for i, b in enumerate(bs):
        if b:
            v |= 1 << i
    if v >= 1 << 63:
        v -= 1 << 64
    return v


def mask_copy(a, b, sa, sb, m):
    assert 0 <= sa < 64 and 0 <= sb < 64 and m >= 0
    w = 64 - max(sa, sb)
    assert m >> w == 0, "mask overflow"
    ba, bb = bits(a), bits(b)
    nb = bb[:]
    for k in range(w):
        if (m >> k) & 1:
            nb[sb + k] = ba[sa + k]
    return [val(ba), val(nb)]


CASES = [
    # (说明, 甲, 乙, 起甲, 起乙, 掩码)
    ("A1 全 1 掩码等于整段拷贝", 0x1234, 0xFFFF0000, 0, 32, 0xFFFF),
    ("A2 只搬低 4 位", 0xAB, 0x50, 0, 4, 0b1111),
    ("A3 隔位搬（0b0101）", 0xAB, 0xF0, 0, 8, 0b0101),
    ("A4 掩码 0 全不动", 0x1234, 0x5678, 0, 0, 0),
    ("A5 起甲 4 / 起乙 0", 0x1234, 0x0, 4, 0, 0xFF),
    ("A6 低位起、搬到高位", 0x000F, 0x0, 0, 60, 0b1111),
    ("A7 高位起、搬到低位", 0xF0000000, 0x0, 60, 0, 0b1),
    ("A8 掩码越过可用宽 1 位", 0x0, 0x0, 0, 0, 1 << 63),
    ("A9 负数甲（符号位也搬）", -1, 0, 0, 0, 0b1111),
    ("A10 负数乙参与", 0x0F, -16, 0, 4, 0b1111),
    ("A11 宽 1 只搬最高位", 0xC000000000000000, 0x0, 63, 63, 0b1),
]

if __name__ == "__main__":
    for name, a, b, sa, sb, m in CASES:
        print(name, mask_copy(a, b, sa, sb, m))
