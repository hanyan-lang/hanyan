#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""生成 原生版/测试/双面折线裁剪.han —— T912 渲染_齐次折线双面裁剪(点表, 宽, 高, 近平, 远)

模型按语义手写，不复用实现：
  1. 逐段判两端是否落在板内（近平 ≤ w ≤ 远）：
     都内 → 接上；一内一外 → 切点（靠近平用 near 公式、靠远用 far 公式，切点 w 钉成对应平面）；
     都在同一侧外 → 断开；分处两侧（整段穿板）→ 两端各切一次，成一条独立 2 点折线。
  2. 每条 ≥ 2 点的折线逐点映到像素：px = floor((2(x+w)W + 2w) / 4w)，py = floor((2(w−y)H + 2w) / 4w)。
  3. 切点：t = round_half_away((平面 − 外w)·1e6 / (内w − 外w))，分量 = 外 + round_half_away(t·(内 − 外)/1e6)。
用法：python3 工具/生成_286双面裁剪.py
"""


def rdiv(n, d):
    neg = (n < 0) != (d < 0)
    a, b = abs(n), abs(d)
    q = (a + b // 2) // b
    return -q if neg else q


def cutp(a, b, plane):
    t = rdiv((plane - a[3]) * 1000000, b[3] - a[3])
    return [a[0] + rdiv(t * (b[0] - a[0]), 1000000),
            a[1] + rdiv(t * (b[1] - a[1]), 1000000),
            a[2] + rdiv(t * (b[2] - a[2]), 1000000),
            plane]


def cut(a, b, near, far):
    """a 在板外、b 在板内 → a 侧切点"""
    if a[3] < near:
        return cutp(a, b, near)
    return cutp(a, b, far)


def clip(points, near, far):
    runs, cur = [], []
    for i in range(len(points) - 1):
        a, b = points[i], points[i + 1]
        ai = near <= a[3] <= far
        bi = near <= b[3] <= far
        if ai and bi:
            if not cur:
                cur.append(a)
            cur.append(b)
        elif ai and not bi:
            if not cur:
                cur.append(a)
            cur.append(cut(b, a, near, far))
            runs.append(cur)
            cur = []
        elif (not ai) and bi:
            if cur:
                runs.append(cur)
                cur = []
            cur.append(cut(a, b, near, far))
            cur.append(b)
        else:
            if cur:
                runs.append(cur)
                cur = []
            if not (a[3] < near and b[3] < near) and not (a[3] > far and b[3] > far):
                runs.append([cut(a, b, near, far), cut(b, a, near, far)])
    if cur:
        runs.append(cur)
    return [r for r in runs if len(r) >= 2]


def px(x, w, W):
    return (2 * (x + w) * W + 2 * w) // (4 * w)


def py(y, w, H):
    return (2 * (w - y) * H + 2 * w) // (4 * w)


def model(points, W, H, near, far):
    return [[[px(p[0], p[3], W), py(p[1], p[3], H)] for p in r] for r in clip(points, near, far)]


def lit(n):
    return ("0 - " + str(-n)) if n < 0 else str(n)


def pt(p):
    return "[" + ", ".join(lit(c) for c in p) + "]"


def pts(ps):
    return "[" + ", ".join(pt(p) for p in ps) + "]"


def show(v):
    if not v:
        return "[]"
    return "[" + ", ".join("[" + ", ".join(str(c) for c in p) + "]" for p in v) + "]"


class LCG:
    def __init__(self, seed):
        self.x = seed & ((1 << 64) - 1)

    def next(self):
        self.x = (self.x * 6364136223846793005 + 1442695040888963407) & ((1 << 64) - 1)
        return self.x

    def rng(self, lo, hi):
        return lo + self.next() % (hi - lo + 1)


HEAD = '''# 原生版/测试/双面折线裁剪.han —— T912 渲染_齐次折线双面裁剪(点表, 宽, 高, 近平, 远)
# 语义：把折线裁到「板」近平 ≤ w ≤ 远；一内一外按外端所在平面切（w 钉成该平面），
#       都在同侧外则断开，分处两侧（整段穿板）成一条独立 2 点折线；每条 ≥ 2 点的折线逐点映像素；全在外返回 []。
# 期望值全部由 工具/生成_286双面裁剪.py 的独立模型现算（切线公式 + 像素公式 + 板判定三份都手写）。

_bs_断言 = 0
_bs_失败 = 0

函数 _bs_等(名, 实, 期)
    _bs_断言 = _bs_断言 + 1
    如果 实 等于 期
        返回 0
    _bs_失败 = _bs_失败 + 1
    说 "✗ " + 名 + "：期望 " + 期 + " 实得 " + 实

函数 _bs_错(名, 做, 期)
    _bs_断言 = _bs_断言 + 1
    _bs_捕 = ""
    尝试
        做()
    捕获 错
        _bs_捕 = 错.信息
    如果 _bs_捕 等于 期
        返回 0
    _bs_失败 = _bs_失败 + 1
    说 "✗ " + 名 + "：期望报错「" + 期 + "」，实得「" + _bs_捕 + "」"


引用 "../../库/渲染数学.han"
'''


def main():
    out = [HEAD]
    n = [0]

    def add(name, ps, W, H, near, far):
        n[0] += 1
        exp = show(model(ps, W, H, near, far))
        out.append('_bs_等("%s", 转文本(渲染_齐次折线双面裁剪(%s, %d, %d, %d, %d)), "%s")'
                   % (name, pts(ps), W, H, near, far, exp))

    out.append("\n# ---------- A 组：定值（板的两面各切一次） ----------")
    add("A1 两端都在板内", [[0, 0, 0, 4], [1, 1, 0, 6]], 10, 10, 2, 8)
    add("A2 只超远平面：在远平面切", [[0, 0, 0, 4], [2, 2, 0, 20]], 10, 10, 2, 8)
    add("A3 只落近平面前：在近平面切", [[0, 0, 0, 4], [2, 2, 0, 1]], 10, 10, 2, 8)
    add("A4 两端都在远平面外：整段不可见", [[0, 0, 0, 20], [2, 2, 0, 30]], 10, 10, 2, 8)
    add("A5 两端都在近平面前：整段不可见", [[0, 0, 0, 1], [2, 2, 0, 0]], 10, 10, 2, 8)
    add("A6 一端太近一端太远：整段穿板成一条两点折线", [[0, 0, 0, 1], [4, 4, 0, 40]], 12, 12, 2, 8)
    add("A7 进-出-再进：两条折线", [[0, 0, 0, 4], [2, 0, 0, 50], [4, 0, 0, 4]], 12, 12, 2, 8)
    add("A8 贴面算在内（w 恰等于 近平 / 远）", [[0, 0, 0, 2], [3, 3, 0, 8]], 12, 12, 2, 8)
    add("A9 单段贴远平面外一点点", [[0, 0, 0, 8], [1, 1, 0, 9]], 12, 12, 2, 8)
    add("A10 板退化成一点（近平 == 远）", [[0, 0, 0, 4], [2, 2, 0, 4]], 8, 8, 4, 4)
    add("A11 宽高不等（横 20 纵 6）", [[0, 0, 0, 4], [2, 2, 0, 6]], 20, 6, 2, 8)
    add("A12 远平面 500 与 近平 1 的大跨度", [[0, 0, 0, 2], [3, 3, 0, 900]], 10, 10, 1, 500)

    out.append("\n# ---------- B 组：伪随机对拍（模型现算） ----------")
    lcg = LCG(20270106)
    for i in range(1, 41):
        k = lcg.rng(2, 5)
        ps = [[lcg.rng(-60, 60), lcg.rng(-60, 60), lcg.rng(-20, 20), lcg.rng(-20, 60)] for _ in range(k)]
        W, H = lcg.rng(4, 40), lcg.rng(4, 40)
        near = lcg.rng(1, 12)
        far = near + lcg.rng(0, 30)
        add("B%d 随机折线 %d 点 板 %d..%d" % (i, k, near, far), ps, W, H, near, far)

    out.append("\n# ---------- C 组：结构性质 ----------")
    c1 = [[0, 0, 0, 3], [2, 2, 0, 5], [-3, 1, 0, 6]]
    out.append('_bs_等("C1 全内时与 T910 单近裁一致", 转文本(渲染_齐次折线双面裁剪(%s, 10, 10, 1, 100)), 转文本(渲染_齐次折线裁剪(%s, 10, 10, 1)))'
               % (pts(c1), pts(c1)))
    n[0] += 1
    c2 = [[0, 0, 0, 5], [1, 0, 0, 50], [2, 0, 0, 5], [3, 0, 0, 50], [4, 0, 0, 5]]
    out.append('_bs_等("C2 两进两出得到 3 条折线", 转文本(长度(渲染_齐次折线双面裁剪(%s, 8, 8, 1, 10))), "%d")'
               % (pts(c2), len(model(c2, 8, 8, 1, 10))))
    n[0] += 1
    out.append('_bs_等("C3 全在远平面外长度为 0", 转文本(长度(渲染_齐次折线双面裁剪(%s, 8, 8, 1, 10))), "0")'
               % pts([[0, 0, 0, 20], [1, 1, 0, 30]]))
    n[0] += 1
    out.append('_bs_等("C4 每条折线至少 2 点", 转文本(长度(渲染_齐次折线双面裁剪(%s, 9, 9, 2, 6)[0]) >= 2), "真")'
               % pts([[0, 0, 0, 3], [3, 3, 0, 40], [6, 6, 0, 3]]))
    n[0] += 1
    c5 = [[0, 0, 0, 0 - 4], [2, 2, 0, 30], [4, 4, 0, 5]]
    out.append('_bs_等("C5 从背后穿进板内只有近切点起的那条", 转文本(渲染_齐次折线双面裁剪(%s, 10, 10, 2, 8)), "%s")'
               % (pts(c5), show(model(c5, 10, 10, 2, 8))))
    n[0] += 1

    out.append("\n# ---------- D 组：报错 ----------")
    D = [
        ("D1 点表不是列表", "渲染_齐次折线双面裁剪(1, 10, 10, 1, 8)", "渲染_齐次折线双面裁剪 的点表 需要列表，实际是 整数"),
        ("D2 只有一个点", "渲染_齐次折线双面裁剪([[0, 0, 0, 1]], 10, 10, 1, 8)", "渲染_齐次折线双面裁剪 的点表 至少需要 2 个点，实际是 1"),
        ("D3 点不是 4 分量", "渲染_齐次折线双面裁剪([[0, 0, 0, 1], [1, 1, 1]], 10, 10, 1, 8)", "渲染_齐次折线双面裁剪 的 点表 第 1 项 需要 4 个分量，实际是 3"),
        ("D4 近平 非整数", "渲染_齐次折线双面裁剪([[0, 0, 0, 1], [1, 1, 0, 2]], 10, 10, 1.5, 8)", "渲染_齐次折线双面裁剪 的 近平 需要整数，实际是 小数"),
        ("D5 近平 小于 1", "渲染_齐次折线双面裁剪([[0, 0, 0, 1], [1, 1, 0, 2]], 10, 10, 0, 8)", "渲染_齐次折线双面裁剪 的 近平 必须 ≥ 1，实际是 0"),
        ("D6 远 小于 近平", "渲染_齐次折线双面裁剪([[0, 0, 0, 1], [1, 1, 0, 2]], 10, 10, 5, 4)", "渲染_齐次折线双面裁剪 的远 必须 ≥ 近平（近平 5，远 4）"),
        ("D7 宽 为 0", "渲染_齐次折线双面裁剪([[0, 0, 0, 1], [1, 1, 0, 2]], 0, 10, 1, 8)", "渲染_齐次折线双面裁剪 的宽 必须 ≥ 1，实际是 0"),
        ("D8 高 为 0", "渲染_齐次折线双面裁剪([[0, 0, 0, 1], [1, 1, 0, 2]], 10, 0, 1, 8)", "渲染_齐次折线双面裁剪 的高 必须 ≥ 1，实际是 0"),
    ]
    for i, (名, 调用, 期) in enumerate(D, 1):
        out.append("函数 _bs_误%d()\n    %s\n" % (i, 调用))
    for i, (名, 调用, 期) in enumerate(D, 1):
        out.append('_bs_错("%s", _bs_误%d, "%s")\n' % (名, i, 期))
    n[0] += len(D)

    out.append('''
如果 _bs_失败 等于 0
    说 "双面裁剪 测试通过：" + 转文本(_bs_断言) + " 条"
否则
    说 "双面裁剪 测试失败：" + 转文本(_bs_失败) + " / " + 转文本(_bs_断言)
''')
    open('原生版/测试/双面折线裁剪.han', 'w', encoding='utf-8').write("\n".join(out))
    print("断言条数 =", n[0])


main()
