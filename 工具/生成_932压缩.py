"""T932 整数位段按掩码压缩 的独立模型：位串操作（PEXT 式压缩）。

语义：宽 = 64 - 起；把 甲 在 [起, 起+宽) 里掩码为 1 的那些位，按 k 升序依次写进
[起, 起+个数) 这段连续低位，其余位（含 起+个数 以上到 起+宽-1）全部清 0，[0,起) 原样保留。
个数 = 掩码里 1 的位数。
用法：python3 工具/生成_932压缩.py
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


def mask_pack(a, s, m):
    assert 0 <= s < 64 and m >= 0
    w = 64 - s
    assert m >> w == 0, "mask overflow"
    ba = bits(a)
    out = [0] * 64
    for i in range(s):
        out[i] = ba[i]
    j = s
    for k in range(w):
        if (m >> k) & 1:
            out[j] = ba[s + k]
            j += 1
    return val(out)


def mask_pack_bits(a, s, m):
    w = 64 - s
    n = bin(m).count("1")
    return n


CASES = [
    ("A1 只留低 4 位", 0xABCD, 0, 0b1111),
    ("A2 隔位压缩 0b0101", 0xABCD, 0, 0b0101),
    ("A3 掩码 0 全清零", 0x1234, 0, 0),
    ("A4 全 1 掩码原样", 0x1234, 0, 0xFFFF),
    ("A5 起点 8 只压高 8 位", 0xA55A, 8, 0xFF),
    ("A6 起点 8 隔位", 0xA55A, 8, 0b01010101),
    ("A7 负数", -1, 0, 0b1010),
    ("A8 高位掩码", 0xF0F0F0F0, 0, 0xF0F0),
    ("A9 单点", 0x8000, 0, 0x8000),
    ("A10 起点 60 宽 4", 0xF000000000000000 - (1 << 64), 60, 0b1010),
]

if __name__ == "__main__":
    for name, a, s, m in CASES:
        print(name, mask_pack(a, s, m), "位数", mask_pack_bits(a, s, m))
