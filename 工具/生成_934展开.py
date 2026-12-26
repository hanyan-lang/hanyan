"""T934 整数位段按掩码展开 的独立模型：位串操作（T932 压缩的逆运算）。

语义：宽 = 64 - 起，个数 = 掩码里 1 的位数。
把 甲 在 [起, 起+个数) 这段连续位按 k 升序取出（第 k 位 = 甲[起+k]），
写到掩码第 k 个为 1 的相对位置 p_k 上；[起, 64) 其余位全部清 0，[0, 起) 原样保留。
即 expand(compress(x)) == x 中只留掩码位（区间外的高位清零）。

用法：python3 工具/生成_934展开.py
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


def mask_expand(a, s, m):
    assert 0 <= s < 64 and m >= 0
    w = 64 - s
    assert m >> w == 0, "mask overflow"
    ba = bits(a)
    out = [0] * 64
    for i in range(s):
        out[i] = ba[i]
    k = 0
    for p in range(w):
        if (m >> p) & 1:
            out[s + p] = ba[s + k]
            k += 1
    return val(out)


def mask_pack_val(a, s, m):
    """压缩（T932）的模型，用来核对 expand∘compress 关系。"""
    w = 64 - s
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


CASES = [
    ("A1 掩码 0b0101 摊开两格", 0b1011, 0, 0b0101),
    ("A2 把 0b101 摊到 4 位", 0b101, 0, 0b1111),
    ("A3 掩码 0 全清零", 0x1234, 0, 0),
    ("A4 低 16 位全 1 原样", 0x1234, 0, 0xFFFF),
    ("A5 起点 8 摊到 bit8/bit15", 0x500, 8, 0b10000001),
    ("A6 负数全 1 取低 2 位", -1, 0, 0b1010),
    ("A7 起点 60 摊到 61/63", 0xB000000000000000 - (1 << 64), 60, 0b1010),
    ("A8 单点摊到 bit62", 1, 0, 1 << 62),
    ("A9 起点 8 摊到 8/10/12/14", 0xB00, 8, 0x55),
    ("A10 起点 40 摊到 40 与 63", 0b11 << 40, 40, (1 << 0) | (1 << 23)),
]

REL = [
    # 名字, x, 起, 掩码 —— 用于关系断言（展开∘压缩）
    ("B1", 0xABCD, 0, 0b01010101),
    ("B2", 0x1234, 4, 0b10110011),
    ("B3", -12345, 8, 0xFF00),
    ("B4", 0x7FFFFFFFFFFFFFF, 0, 0xF0F0F0F),
    ("B5", 0xDEADBEEF, 16, 0b1000100010001),
]

if __name__ == "__main__":
    for name, a, s, m in CASES:
        print("A", name, mask_expand(a, s, m))
    print()
    for name, x, s, m in REL:
        low = x & ((1 << s) - 1) if s else 0
        kept = x & (m << s)
        print(name, "expand(compress)=", mask_expand(mask_pack_val(x, s, m), s, m),
              "期望(保留低位+掩码位)=", val(bits(low | kept)), "起", s, "掩码", m, "x", x)
    print()
    # B6 幂等：expand(expand(x)) == expand(x)
    for name, x, s, m in REL:
        e = mask_expand(x, s, m)
        print("B6", name, "幂等", mask_expand(e, s, m), "==", e)
