"""T922 折线端点环批量 的独立模型：对「折线表的表」逐条走 T919 模型，丢掉空结果。

模型与 工具/生成_289端点环.py 同一套公开口径（Fraction 求交 + 定点切点 + 半上除像素），
区别只在输入形状：这里一次吃多条折线，逐条裁完把非空结果按原顺序拼成一张表。
批量函数本身没有新的数学，所以断言重点在「逐条结果与单条调用一致」「空结果被丢掉」「顺序保持」。

用法：python3 工具/生成_290批量.py
"""
from fractions import Fraction as F


def rdiv(a, b, d):
    n = a * b
    neg = (n < 0) != (d < 0)
    x, y = abs(n), abs(d)
    q = (x + y // 2) // y
    return -q if neg else q


def half_up(n, d):
    return (2 * n + d) // (2 * d)


def screen(p, w, h):
    return [half_up((p[0] + p[3]) * w, 2 * p[3]), half_up((p[3] - p[1]) * h, 2 * p[3])]


def interp(a, b, t_micro):
    return [a[i] + rdiv(t_micro, b[i] - a[i], 1000000) for i in range(4)]


def clip_segment(a, b, near, far, ratio):
    ka = rdiv(ratio, a[3], 1000)
    kb = rdiv(ratio, b[3], 1000)
    planes = [
        (a[3] - near, b[3] - near),
        (far - a[3], far - b[3]),
        (a[0] + ka, b[0] + kb),
        (ka - a[0], kb - b[0]),
        (a[1] + ka, b[1] + kb),
        (ka - a[1], kb - b[1]),
    ]
    t0, t1 = F(0), F(1)
    t0m, t1m = 0, 1000000
    for v0, v1 in planes:
        if v0 < 0 and v1 < 0:
            return None
        if v0 >= 0 and v1 >= 0:
            continue
        t = F(-v0, v1 - v0)
        micro = rdiv(-v0 * 1000000, 1, v1 - v0)
        if v1 > v0:
            if t > t0:
                t0, t0m = t, micro
        else:
            if t < t1:
                t1, t1m = t, micro
    if t0 >= t1 or t0m >= t1m:
        return None
    head = interp(a, b, t0m) if t0 > 0 else list(a)
    tail = interp(a, b, t1m) if t1 < 1 else list(b)
    return [head, tail]


def run_poly(points, w, h, near, far, ratio):
    segs = []
    cur = []
    for i in range(len(points) - 1):
        a, b = points[i], points[i + 1]
        got = clip_segment(a, b, near, far, ratio)
        if got is None:
            if cur:
                segs.append(cur)
                cur = []
            continue
        head, tail = got
        if head == list(a):
            if not cur:
                cur.append(head)
        else:
            if cur:
                segs.append(cur)
                cur = []
            cur.append(head)
        cur.append(tail)
        segs.append(cur)
        cur = []
    if cur:
        segs.append(cur)
    out = []
    for seg in segs:
        if len(seg) >= 2:
            out.append([screen(p, w, h) for p in seg])
    return out


def run(table, w, h, near, far, ratio):
    out = []
    for poly in table:
        for seg in run_poly(poly, w, h, near, far, ratio):
            out.append(seg)
    return out


def fmt(v):
    if not v:
        return "[]"
    return "[" + ", ".join("[" + ", ".join("[" + ", ".join(str(c) for c in p) + "]" for p in poly) + "]" for poly in v) + "]"


CASES = [
    ("A1 单条全在盒内", [[[0, 0, 0, 2], [1, 1, 0, 2]]], 10, 10, 1, 4, 1000),
    ("A2 单条左右两切", [[[10, 0, 0, 2], [-10, 0, 0, 2]]], 20, 20, 1, 4, 1000),
    ("A3 空表", [], 10, 10, 1, 4, 1000),
    ("A4 一条穿出再穿回", [[[0, 0, 0, 2], [0, 0, 0, 0], [0, 0, 0, 2]]], 10, 10, 1, 4, 1000),
    ("A5 三条混合（外/内/斜）", [[[5, 0, 0, 2], [6, 0, 0, 2]], [[0, 0, 0, 2], [1, 1, 0, 2]], [[4, -4, 0, 4], [-4, 4, 0, 4]]], 16, 16, 1, 8, 1000),
    ("A6 两条都全在外", [[[5, 0, 0, 2], [6, 0, 0, 2]], [[0, 0, 0, 10], [0, 0, 0, 12]]], 20, 20, 1, 4, 1000),
    ("A7 宽高不等 比例 2000", [[[0, 0, 0, 2], [6, 2, 0, 2]]], 16, 6, 1, 4, 2000),
    ("B1 单点多条折线", [[[3, 1, 0, 2], [9, 5, 0, 4], [2, 2, 0, 3]]], 32, 32, 1, 8, 1000),
]

if __name__ == "__main__":
    for name, table, w, h, near, far, ratio in CASES:
        r = run(table, w, h, near, far, ratio)
        print(name, "条数", len(r), fmt(r))
