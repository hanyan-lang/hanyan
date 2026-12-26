"""T930 整数位段按掩码循环移位 的独立模型：位串 + 列表旋转，不碰移位/掩码运算。

语义：取 k ∈ [0, 宽)，掩码第 k 位为 1 的位置集合 P（按 k 升序），把这些位上的比特按这个顺序
取出来做循环左移 步 位，再按原顺序写回 P；掩码之外的位一位不动。
宽 = 64 - 起（不跨出第 64 位）；步 先对 |P| 取模；|P| == 0 时原样返回。
用法：python3 工具/生成_930掩码环移.py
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


def mask_rot(a, s, w, step, m):
    assert 0 <= s < 64 and w >= 1 and 0 <= s + w <= 64 and m >= 0
    assert m >> w == 0, "mask overflow"
    ba = bits(a)
    pos = [k for k in range(w) if (m >> k) & 1]
    n = len(pos)
    if n == 0:
        return val(ba)
    st = step % n
    seq = [ba[s + k] for k in pos]
    seq = seq[st:] + seq[:st]
    for i, k in enumerate(pos):
        ba[s + k] = seq[i]
    return val(ba)


CASES = [
    ("A1 全 1 掩码 4 位环移 1", 0b1011, 0, 4, 1, 0b1111),
    ("A2 全 1 掩码 4 位环移 3", 0b1011, 0, 4, 3, 0b1111),
    ("A3 环移 0 不动", 0x1234, 0, 16, 0, 0xFFFF),
    ("A4 环移 4 等于满一圈", 0x1234, 0, 16, 4, 0xF),
    ("A5 隔位掩码 0b0101 环移 1", 0xAB, 0, 8, 1, 0b0101),
    ("A6 单个位自转", 0b1000, 0, 4, 5, 0b1000),
    ("A7 掩码 0 不动", 0x1234, 0, 8, 3, 0),
    ("A8 起点 8 宽 8", 0xE300, 8, 8, 2, 0xFF),
    ("A9 负数", -1, 0, 8, 3, 0b00001111),
    ("A10 步大于位数取模", 0b1001, 0, 4, 9, 0b1111),
    ("A11 顶位宽 1", 0x8000000000000000 - (1 << 64), 63, 1, 1, 1),
    ("A12 起点 0 宽 64 全环移 1", 1, 0, 64, 1, 0xFFFFFFFFFFFFFFFF),
]

if __name__ == "__main__":
    for name, a, s, w, st, m in CASES:
        print(name, mask_rot(a, s, w, st, m))
