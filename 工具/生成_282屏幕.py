#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""生成 原生版/测试/屏幕映射.han（T901）与 多边形屏幕映射.han（T902）。

期望值全部由本文件的「有理数模型」现算：
    px = floor( ((x + w) · 宽) / (2w) + 1/2 )
    py = floor( ((w - y) · 高) / (2w) + 1/2 )
用分数精确算（fractions.Fraction），半点向 +∞，与实现（整数移位式 向下整除(2N+D, 2D)）无共享逻辑。

用法：python3 工具/生成_282屏幕.py
"""

import os
from fractions import Fraction
import math

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
测试目录 = os.path.join(ROOT, "原生版", "测试")


def model(x, y, w, width, height):
    """有理数模型：半点向 +∞（floor(v + 1/2)）。"""
    px = math.floor(Fraction(x + w, 2 * w) * width + Fraction(1, 2))
    py = math.floor(Fraction(w - y, 2 * w) * height + Fraction(1, 2))
    return px, py


def lit(n):
    if n < 0:
        return "0 - " + str(-n)
    return str(n)


def pt(x, y, z, w):
    return "[" + ", ".join(lit(v) for v in (x, y, z, w)) + "]"


class LCG:
    def __init__(self, seed):
        self.x = seed & ((1 << 64) - 1)

    def next(self):
        self.x = (self.x * 6364136223846793005 + 1442695040888963407) & ((1 << 64) - 1)
        return self.x

    def below(self, n):
        return self.next() % n


FRAME = """_sm_断言 = 0
_sm_失败 = 0

函数 _sm_等(名, 实, 期)
    _sm_断言 = _sm_断言 + 1
    如果 实 等于 期
        返回 0
    _sm_失败 = _sm_失败 + 1
    说 "✗ " + 名 + "：期望 " + 期 + " 实得 " + 实

函数 _sm_错(名, 做, 期)
    _sm_断言 = _sm_断言 + 1
    _sm_捕 = ""
    尝试
        做()
    捕获 错
        _sm_捕 = 错.信息
    如果 _sm_捕 等于 期
        返回 0
    _sm_失败 = _sm_失败 + 1
    说 "✗ " + 名 + "：期望报错「" + 期 + "」，实得「" + _sm_捕 + "」"

"""


def gen_点():
    out = ["""# 原生版/测试/屏幕映射.han —— T901 渲染_齐次点屏幕映射(点, 宽, 高)
# 语义：px = floor(((x + w)·宽) / (2w) + 1/2)、py = floor(((w - y)·高) / (2w) + 1/2)
#       —— 半点一律向 +∞；w 必须 > 0；不裁剪（出屏就是负值或超界值）。
# 期望全部由 工具/生成_282屏幕.py 的「有理数模型」现算（fractions 精确分数），与实现无共享逻辑。
引用 "../../库/渲染数学.han"

""", FRAME]

    out.append("# ---------- A 组：定值 ----------")
    fixed = [
        ("A1 正中 (0,0,0,2) 100x50", 0, 0, 0, 2, 100, 50),
        ("A2 左上角 (-1,1,0,1) 100x50", -1, 1, 0, 1, 100, 50),
        ("A3 右下角 (1,-1,0,1) 100x50", 1, -1, 0, 1, 100, 50),
        ("A4 半点向 +∞ 1x1", 0, 0, 0, 1, 1, 1),
        ("A5 负半格 (x/w=-2) 3x3", -2, 0, 0, 1, 3, 3),
        ("A6 w=4 未归一 8x8", 2, 0, 0, 4, 8, 8),
        ("A7 三分之一 9x9", 1, 1, 0, 3, 9, 9),
        ("A8 大数 1e6 640x480", 1000000, 0, 0, 1000000, 640, 480),
        ("A9 出屏左 x/w=-3 100x50", -3, 0, 0, 1, 100, 50),
        ("A10 出屏上 y/w=3 100x50", 0, 3, 0, 1, 100, 50),
        ("A11 左下 (-1,-1,0,1) 100x50", -1, -1, 0, 1, 100, 50),
        ("A12 右上 (1,1,0,1) 100x50", 1, 1, 0, 1, 100, 50),
        ("A13 宽 1 高 1 中心", 0, 0, 0, 2, 1, 1),
        ("A14 z 不参与 (z 任意)", 0, 0, 999, 2, 100, 50),
    ]
    for name, x, y, z, w, width, height in fixed:
        px, py = model(x, y, w, width, height)
        out.append('_sm_等("%s 横", 转文本(渲染_齐次点屏幕映射(%s, %d, %d)[0]), "%d")'
                   % (name, pt(x, y, z, w), width, height, px))
        out.append('_sm_等("%s 纵", 转文本(渲染_齐次点屏幕映射(%s, %d, %d)[1]), "%d")'
                   % (name, pt(x, y, z, w), width, height, py))
    out.append("")

    out.append("# ---------- B 组：伪随机对拍（有理数模型） ----------")
    rng = LCG(20261224)
    for i in range(1, 21):
        w = 1 + rng.below(200)
        x = rng.below(4 * w) - 2 * w
        y = rng.below(4 * w) - 2 * w
        width = 1 + rng.below(500)
        height = 1 + rng.below(500)
        px, py = model(x, y, w, width, height)
        out.append('_sm_等("B%d-横 点(%d,%d)w%d %dx%d", 转文本(渲染_齐次点屏幕映射(%s, %d, %d)[0]), "%d")'
                   % (i, x, y, w, width, height, pt(x, y, 0, w), width, height, px))
        out.append('_sm_等("B%d-纵 点(%d,%d)w%d %dx%d", 转文本(渲染_齐次点屏幕映射(%s, %d, %d)[1]), "%d")'
                   % (i, x, y, w, width, height, pt(x, y, 0, w), width, height, py))
    out.append("")

    out.append("# ---------- C 组：与定点版的分歧（这就是本函数存在的理由） ----------")
    out.append("_sm_等(\"C1 结构长度为 2\", 转文本(长度(渲染_齐次点屏幕映射([0, 0, 0, 1], 3, 3))), \"2\")")
    out.append("_sm_等(\"C2 精确版 -2/1 宽 3 给 -1\", 转文本(渲染_齐次点屏幕映射([0 - 2, 0, 0, 1], 3, 3)[0]), \"-1\")")
    out.append("_sm_等(\"C3 定点版同一输入给 -2（半点远离零）\", 转文本(渲染_投影到视口四(渲染_单位矩阵四(), [0 - 2, 0, 0, 1], 3, 3)[0]), \"-2\")")
    out.append("_sm_等(\"C4 正坐标两版一致\", 转文本(渲染_齐次点屏幕映射([1, 0, 0, 1], 8, 8)[0] 等于 渲染_投影到视口四(渲染_单位矩阵四(), [1, 0, 0, 1], 8, 8)[0]), \"真\")")
    out.append("_sm_等(\"C5 中心两版一致\", 转文本(渲染_齐次点屏幕映射([0, 0, 0, 4], 64, 48)[0] 等于 渲染_投影到视口四(渲染_单位矩阵四(), [0, 0, 0, 4], 64, 48)[0]), \"真\")")
    out.append("")

    out.append("# ---------- D 组：报错 ----------")
    bad = [
        ("_sm_误1", "渲染_齐次点屏幕映射(0, 3, 3)", "D1 点非列表", "渲染_齐次点屏幕映射 的 点 需要列表，实际是 整数"),
        ("_sm_误2", "渲染_齐次点屏幕映射([1, 2, 3], 3, 3)", "D2 分量数 3", "渲染_齐次点屏幕映射 的 点 需要 4 个分量，实际是 3"),
        ("_sm_误3", "渲染_齐次点屏幕映射([1, 2, 3, 1.5], 3, 3)", "D3 分量小数", "渲染_齐次点屏幕映射 的 点 第 3 个分量 需要整数，实际是 小数"),
        ("_sm_误4", "渲染_齐次点屏幕映射([1, 2, 3, 0], 3, 3)", "D4 w=0", "渲染_齐次点屏幕映射 的点 的 w 必须大于 0（点在相机背后或超出近平面），实际是 0"),
        ("_sm_误5", "渲染_齐次点屏幕映射([1, 2, 3, 0 - 2], 3, 3)", "D5 w 为负", "渲染_齐次点屏幕映射 的点 的 w 必须大于 0（点在相机背后或超出近平面），实际是 -2"),
        ("_sm_误6", "渲染_齐次点屏幕映射([0, 0, 0, 1], 0, 3)", "D6 宽 0", "渲染_齐次点屏幕映射 的宽 必须 ≥ 1，实际是 0"),
        ("_sm_误7", "渲染_齐次点屏幕映射([0, 0, 0, 1], 3, 0)", "D7 高 0", "渲染_齐次点屏幕映射 的高 必须 ≥ 1，实际是 0"),
        ("_sm_误8", "渲染_齐次点屏幕映射([0, 0, 0, 1], 3.5, 3)", "D8 宽小数", "渲染_齐次点屏幕映射 的宽 需要整数，实际是 小数"),
        ("_sm_误9", "渲染_齐次点屏幕映射([0, 0, 0, 1], 3, \"甲\")", "D9 高文本", "渲染_齐次点屏幕映射 的高 需要整数，实际是 文本"),
    ]
    for fname, expr, _, _ in bad:
        out.append("函数 %s()\n    返回 %s\n" % (fname, expr))
    for fname, _, name, msg in bad:
        out.append('_sm_错("%s", %s, "%s")' % (name, fname, msg))
    out.append("")
    out.append('如果 _sm_失败 等于 0\n    说 "T901 屏幕映射 测试通过：{_sm_断言} 条"\n否则\n    说 "T901 屏幕映射 测试失败：{_sm_失败} / {_sm_断言} 条"')

    path = os.path.join(测试目录, "屏幕映射.han")
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(out) + "\n")
    print("已写", path)


def gen_多边形():
    out = ["""# 原生版/测试/多边形屏幕映射.han —— T902 渲染_齐次多边形屏幕映射(点表, 宽, 高)
# 语义：逐点调 渲染_齐次点屏幕映射，点数与顺序不变；任一项 w ≤ 0 整体报错（不跳过、不填替身）。
# 期望由 工具/生成_282屏幕.py 的「有理数模型」逐点现算，与实现无共享逻辑。
引用 "../../库/渲染数学.han"

""", FRAME]

    out.append("# ---------- A 组：定值（保序保数） ----------")
    tris = [
        ("A1 左三角 100x50", [(-1, -1, 0, 1), (1, -1, 0, 1), (0, 1, 0, 1)], 100, 50),
        ("A2 单位方 4x4", [(-1, 1, 0, 1), (1, 1, 0, 1), (1, -1, 0, 1), (-1, -1, 0, 1)], 4, 4),
        ("A3 重复点 8x8", [(0, 0, 0, 1), (0, 0, 0, 1), (1, 0, 0, 1)], 8, 8),
        ("A4 空 z 不影响 10x10", [(0, 0, 7, 2), (2, 0, -7, 2)], 10, 10),
        ("A5 单词点", [(1, 1, 0, 1)], 9, 9),
    ]
    for name, pts, width, height in tris:
        lst = "[" + ", ".join(pt(*p) for p in pts) + "]"
        out.append('_sm_等("%s 点数", 转文本(长度(渲染_齐次多边形屏幕映射(%s, %d, %d))), "%d")'
                   % (name, lst, width, height, len(pts)))
        for i, p in enumerate(pts):
            px, py = model(p[0], p[1], p[3], width, height)
            out.append('_sm_等("%s 第%d点横", 转文本(渲染_齐次多边形屏幕映射(%s, %d, %d)[%d][0]), "%d")'
                       % (name, i, lst, width, height, i, px))
            out.append('_sm_等("%s 第%d点纵", 转文本(渲染_齐次多边形屏幕映射(%s, %d, %d)[%d][1]), "%d")'
                       % (name, i, lst, width, height, i, py))
    out.append("")

    out.append("# ---------- B 组：伪随机对拍（逐点与 T901 单点版对拍） ----------")
    rng = LCG(20261225)
    for i in range(1, 9):
        n = 2 + rng.below(4)
        pts = []
        parts = []
        for _ in range(n):
            w = 1 + rng.below(50)
            x = rng.below(3 * w) - w
            y = rng.below(3 * w) - w
            pts.append((x, y, 0, w))
            parts.append(pt(x, y, 0, w))
        lst = "[" + ", ".join(parts) + "]"
        width = 1 + rng.below(200)
        height = 1 + rng.below(200)
        out.append('_sm_等("B%d 点数", 转文本(长度(渲染_齐次多边形屏幕映射(%s, %d, %d))), "%d")'
                   % (i, lst, width, height, n))
        # 逐点与单点版对拍（整表 toText 比较）
        cmp_expr = " 等于 ".join("渲染_齐次多边形屏幕映射(%s, %d, %d)[%d]" % (lst, width, height, k)
                                 for k in range(n))
        # 用「全部相等」逐点比较：分别断言每个点
        for k, p in enumerate(pts):
            px, py = model(p[0], p[1], p[3], width, height)
            out.append('_sm_等("B%d-%d 与单点版相等", 转文本(渲染_齐次多边形屏幕映射(%s, %d, %d)[%d] 等于 渲染_齐次点屏幕映射(%s, %d, %d)), "真")'
                       % (i, k, lst, width, height, k, pt(*p), width, height))
            out.append('_sm_等("B%d-%d 横", 转文本(渲染_齐次多边形屏幕映射(%s, %d, %d)[%d][0]), "%d")'
                       % (i, k, lst, width, height, k, px))
            out.append('_sm_等("B%d-%d 纵", 转文本(渲染_齐次多边形屏幕映射(%s, %d, %d)[%d][1]), "%d")'
                       % (i, k, lst, width, height, k, py))
    out.append("")

    out.append("# ---------- C 组：报错 ----------")
    bad = [
        ("_sm_误1", "渲染_齐次多边形屏幕映射(0, 3, 3)", "C1 点表非列表", "渲染_齐次多边形屏幕映射 的点表 需要列表，实际是 整数"),
        ("_sm_误2", "渲染_齐次多边形屏幕映射([], 3, 3)", "C2 空点表", "渲染_齐次多边形屏幕映射 的点表 至少需要 1 个点，实际是 0"),
        ("_sm_误3", "渲染_齐次多边形屏幕映射([[0, 0, 0, 1], [1, 1, 1]], 3, 3)", "C3 第二点分量数 3",
         "渲染_齐次多边形屏幕映射 的 点表 第 1 项 需要 4 个分量，实际是 3"),
        ("_sm_误4", "渲染_齐次多边形屏幕映射([[0, 0, 0, 1], [1, 1, 1, 0]], 3, 3)", "C4 第二点 w=0",
         "渲染_齐次多边形屏幕映射 的点表 第 1 项 的 w 必须大于 0，实际是 0"),
        ("_sm_误5", "渲染_齐次多边形屏幕映射([[0, 0, 0, 0 - 1]], 3, 3)", "C5 首点 w 负",
         "渲染_齐次多边形屏幕映射 的点表 第 0 项 的 w 必须大于 0，实际是 -1"),
        ("_sm_误6", "渲染_齐次多边形屏幕映射([[0, 0, 0, 1]], 0, 3)", "C6 宽 0 由单点版报",
         "渲染_齐次点屏幕映射 的宽 必须 ≥ 1，实际是 0"),
    ]
    for fname, expr, _, _ in bad:
        out.append("函数 %s()\n    返回 %s\n" % (fname, expr))
    for fname, _, name, msg in bad:
        out.append('_sm_错("%s", %s, "%s")' % (name, fname, msg))
    out.append("")
    out.append('如果 _sm_失败 等于 0\n    说 "T902 多边形屏幕映射 测试通过：{_sm_断言} 条"\n否则\n    说 "T902 多边形屏幕映射 测试失败：{_sm_失败} / {_sm_断言} 条"')

    path = os.path.join(测试目录, "多边形屏幕映射.han")
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(out) + "\n")
    print("已写", path)


if __name__ == "__main__":
    gen_点()
    gen_多边形()
