"""T919 端点环的独立模型：六张面区间求交 → 切点（定点）→ 像素。

模型只依赖两条公开口径：
  · 定点乘除(a, b, d) = 四舍五入（远离零）的 a*b/d；
  · 半上除(分, 母) = floor(分/母 + 1/2)（母 > 0），屏幕映射 横 = 半上除((x+w)*宽, 2w)、纵 = 半上除((w-y)*高, 2w)。
区间求交本身用 Fraction 精确写，与库里的整数微刻度实现是两条独立实现。

用法：python3 工具/生成_289端点环.py        # 打印 A/B 两组用例的期望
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


def run(points, w, h, near, far, ratio):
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


def fmt(v):
    if not v:
        return "[]"
    return "[" + ", ".join("[" + ", ".join("[" + ", ".join(str(c) for c in p) + "]" for p in poly) + "]" for poly in v) + "]"


CASES = [
    ("A1 全在盒内", [[0, 0, 0, 2], [1, 1, 0, 2]], 10, 10, 1, 4, 1000),
    ("A2 左右两侧同时切", [[10, 0, 0, 2], [-10, 0, 0, 2]], 20, 20, 1, 4, 1000),
    ("A3 近平面切出切点", [[0, 0, 0, 2], [0, 0, 0, 0]], 10, 10, 1, 4, 1000),
    ("A4 远平面切出切点", [[0, 0, 0, 2], [0, 0, 0, 10]], 10, 10, 1, 4, 1000),
    ("A5 全在近平面前", [[0, 0, 0, -2], [1, 1, 0, -1]], 10, 10, 1, 4, 1000),
    ("A6 穿出再穿回", [[0, 0, 0, 2], [0, 0, 0, 0], [0, 0, 0, 2]], 10, 10, 1, 4, 1000),
    ("A7 比例 500 侧面更窄", [[0, 0, 0, 2], [10, 0, 0, 2]], 20, 20, 1, 4, 500),
    ("A8 贴住远平面", [[0, 0, 0, 4], [4, 0, 0, 4]], 12, 12, 1, 4, 1000),
    ("A9 斜穿右下角", [[4, -4, 0, 4], [-4, 4, 0, 4]], 16, 16, 1, 8, 1000),
    ("A10 宽高不等 比例 2000", [[0, 0, 0, 2], [6, 2, 0, 2]], 16, 6, 1, 4, 2000),
]

RANDOM = [
    ("B1", [[3, 1, 0, 2], [9, 5, 0, 4]], 32, 32, 1, 8, 1000),
    ("B2", [[-6, 2, 1, 3], [8, -4, 0, 1]], 24, 24, 2, 8, 1000),
    ("B3", [[0, 0, 0, 3], [12, 0, 0, 3], [12, 9, 0, 3]], 16, 16, 1, 4, 1000),
    ("B4", [[2, 2, 0, 2], [2, 2, 0, 6], [8, 2, 0, 6]], 20, 12, 1, 4, 1000),
    ("B5", [[-10, 0, 0, 2], [0, 10, 0, 2], [10, 0, 0, 2]], 20, 20, 1, 4, 1000),
    ("B6", [[5, 5, 0, 4], [-5, -5, 0, 4]], 40, 40, 2, 8, 500),
    ("B7", [[0, 0, 0, 1], [20, 0, 0, 1]], 10, 10, 1, 8, 2000),
    ("B8", [[-3, 3, 0, 3], [3, -3, 0, 3], [9, 9, 0, 3]], 18, 18, 1, 6, 1000),
]

if __name__ == "__main__":
    for name, pts, w, h, near, far, ratio in CASES + RANDOM:
        print(name, fmt(run(pts, w, h, near, far, ratio)))
