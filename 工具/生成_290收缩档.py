"""R135 抖动收缩加权档的独立模型。

两步独立算：
  1) 加权档（R133 口径）：窗口长 k、距尾 d 的权重 = 2^(k-1-d)，得分 = Σ命中·w / Σ请求·w，
     比较走交叉相乘（不除），取最高分，并列取较小档；基准档取候选表首项。
  2) 收缩（R135 口径）：抖动数 0 不收缩；1 → 只留 ≤2 的候选；≥2 → 只留 1；削空则退成 1。
本脚本只用整数运算手写，与库里的实现是两套代码。

用法：python3 工具/生成_290收缩档.py
"""


def weighted_pick(hits, reqs, cands):
    n = len(hits)

    def score(k):
        num = den = 0
        for d in range(k):
            i = n - 1 - d
            w = 1 << (k - 1 - d)
            num += hits[i] * w
            den += reqs[i] * w
        return num, den

    best = cands[0]
    bn, bd = score(best)
    for c in cands[1:]:
        cn, cd = score(c)
        if cn * bd > bn * cd:
            best, bn, bd = c, cn, cd
        elif cn * bd == bn * cd and c < best:
            best, bn, bd = c, cn, cd
    return best


def shrink_pick(hits, reqs, cands, jitter):
    j = min(jitter, 2)
    if j == 0:
        return weighted_pick(hits, reqs, cands)
    cap = 2 if j == 1 else 1
    keep = [c for c in cands if c <= cap]
    if not keep:
        keep = [1]
    return weighted_pick(hits, reqs, keep)


CASES = [
    ("C1", [4, 0, 0], [4, 4, 4], [1, 2, 3]),
    ("C2", [0, 0, 4], [4, 4, 4], [1, 2, 3]),
    ("C3", [4, 4, 0, 0], [4, 4, 4, 4], [1, 2, 3, 4]),
    ("C4", [0, 0, 4], [4, 4, 4], [2, 3]),
    ("C5", [1, 2, 3], [4, 4, 4], [1]),
    ("C6", [0, 3, 2], [2, 4, 4], [1, 3]),
    ("C7", [2, 1, 3, 4], [4, 4, 4, 8], [1, 2, 3, 4]),
]

if __name__ == "__main__":
    for name, h, r, c in CASES:
        row = [str(weighted_pick(h, r, c))]
        for j in (0, 1, 2, 3, 9):
            row.append(str(shrink_pick(h, r, c, j)))
        print(name, "hits", h, "reqs", r, "cands", c, "加权", row[0], "抖动0..3,9", row[1:])
