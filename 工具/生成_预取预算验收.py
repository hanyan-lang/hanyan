#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""生成 原生版/测试/预取预算.han（R120）。

独立 LRU 模拟器：窗口几何、容量退让、装序（方向）、命中提末尾、满容量淘汰头部，
外加 R120 的新规则「命中不耗预算、未命中且预算用尽即停」，逐帧推进现算期望，
不调用任何汉言实现。
"""
import os

OUT = os.path.join(os.path.dirname(__file__), "..", "原生版", "测试", "预取预算.han")


class LRU:
    def __init__(self, cap):
        self.cap = cap
        self.keys = []
        self.hit = 0
        self.miss = 0
        self.evict = 0

    def put(self, k):
        if k in self.keys:
            self.hit += 1
            self.keys.remove(k)
            self.keys.append(k)
            return 0
        self.miss += 1
        if len(self.keys) >= self.cap:
            self.keys.pop(0)
            self.evict += 1
        self.keys.append(k)
        return 1

    def stat(self):
        return [self.hit, self.miss, self.evict, len(self.keys)]


BLK20 = [0, 3, 5]   # 载荷 6 帧、段长 20 字节 → 块首帧 [0,3,5]（实测）
BLK200 = [0]        # 段长 200 → 单块 [0..5]


def window(total, goal, radius):
    return max(0, goal - radius), min(total - 1, goal + radius)


def prefetch_budget(cache, starts, n, goal, radius, direction, cap, budget):
    a, b = window(n, goal, radius)
    order = list(range(len(starts)))
    if direction == -1:
        order.reverse()
    got = 0
    for bi in order:
        bs = starts[bi]
        be = (starts[bi + 1] - 1) if bi + 1 < len(starts) else n - 1
        if be >= a and bs <= b:
            lo, hi = bs, be
            if be - bs + 1 > cap:
                lo = max(bs, a)
                hi = min(be, b)
            rng = range(hi, lo - 1, -1) if direction == -1 else range(lo, hi + 1)
            for f in rng:
                if f not in cache.keys and got >= budget:
                    return got
                got += cache.put(f)
    return got


L = []
A = L.append
A("# 原生版/测试/预取预算.han —— R120 按方向装 + 新解帧预算截止")
A("#")
A("# 问题（R119 留下）：装序按方向对了，但仍然整块贪心 —— 倒放时窗口外的高帧整块解码，")
A("#   把下一步要用的邻居块头挤出缓存。R120 给窗口加一个「新解帧预算」：")
A("#   · 预算 = 本轮最多允许多少次**新解帧**（未命中）；")
A("#   · 命中（已在缓存里）不消耗预算，照常提到最近用过（它不解码，白拿）；")
A("#   · 未命中且预算已用尽 → 立即停止，后续帧（含其它块）一律不碰；")
A("#   · 装序沿用 R119（方向 1 升序 / −1 降序），窗口几何与容量退让沿用 R118/R119。")
A("# 期望值由独立 LRU 模拟器（Python，按上面规则逐帧推进）现算，不调用被测函数。")
A("#   载荷 6 帧、段长 20 → 块 [0..2] / [3..4] / [5]；段长 200 → 单块 [0..5]。")
A('引用 "../../库/帧缓冲.han"')
A('引用 "../../库/光栅.han"')
A("")
A("_pb_断言 = 0")
A("_pb_失败 = 0")
A("")
A("函数 _pb_对(名, 实, 期)")
A("    _pb_断言 = _pb_断言 + 1")
A("    如果 实 等于 期")
A("        返回 0")
A("    _pb_失败 = _pb_失败 + 1")
A('    说 "✗ " + 名 + "：期望 " + 转文本(期) + " 实得 " + 转文本(实)')
A("")
A("函数 _pb_错(名, 做, 期)")
A("    _pb_断言 = _pb_断言 + 1")
A('    _pb_捕 = ""')
A("    尝试")
A("        做()")
A("    捕获 错")
A("        _pb_捕 = 错.信息")
A("    如果 _pb_捕 等于 期")
A("        返回 0")
A("    _pb_失败 = _pb_失败 + 1")
A('    说 "✗ " + 名 + "：期望报错「" + 期 + "」，实得「" + _pb_捕 + "」"')
A("")
A("_pb_载 = [[1], [2, 2], [3, 3, 3], [4], [5, 5], [6, 6, 6]]")
A("_pb_容 = 光栅_回放打包(_pb_载)")
A("_pb_表 = 光栅_回放块表(_pb_容, 20)")
A("_pb_大表 = 光栅_回放块表(_pb_容, 200)")
A("")
A("函数 _pb_预算负()")
A("    返回 光栅_回放缓存预取窗口方向预算(光栅_回放缓存(_pb_容, 3), _pb_表, 4, 2, 0 - 1, 0 - 1)")
A("")
A("函数 _pb_预算小数()")
A("    返回 光栅_回放缓存预取窗口方向预算(光栅_回放缓存(_pb_容, 3), _pb_表, 4, 2, 1, 1.5)")
A("")
A("函数 _pb_方向零()")
A("    返回 光栅_回放缓存预取窗口方向预算(光栅_回放缓存(_pb_容, 3), _pb_表, 4, 2, 0, 2)")
A("")
A("函数 _pb_帧越界()")
A("    返回 光栅_回放缓存预取窗口方向预算(光栅_回放缓存(_pb_容, 3), _pb_表, 6, 2, 1, 2)")
A("")
A("函数 _pb_半径负()")
A("    返回 光栅_回放缓存预取窗口方向预算(光栅_回放缓存(_pb_容, 3), _pb_表, 3, 0 - 1, 1, 2)")
A("")


def block(lines):
    A("")
    for ln in lines:
        A(ln)


# ---------- A 预算够大 ≡ R119（逐位等价） ----------
cA = LRU(3)
gA = prefetch_budget(cA, BLK20, 6, 4, 2, -1, 3, 99)
A("# ---------- A 预算充足（99）≡ R119 倒放，逐位等价 ----------")
A("")
A("_pb_缓A1 = 光栅_回放缓存(_pb_容, 3)")
A("_pb_缓A2 = 光栅_回放缓存(_pb_容, 3)")
A('_pb_对("A2 新装数与 R119 相同", 光栅_回放缓存预取窗口方向预算(_pb_缓A1, _pb_表, 4, 2, 0 - 1, 99), 光栅_回放缓存预取窗口方向(_pb_缓A2, _pb_表, 4, 2, 0 - 1))')
A('_pb_对("A3 键相同", _pb_缓A1["键"], _pb_缓A2["键"])')
A('_pb_对("A4 键为 [%s]" , _pb_缓A1["键"], [%s])' % (",".join(map(str, cA.keys)), ", ".join(map(str, cA.keys))))
A('_pb_对("A5 统计相同", 光栅_回放缓存统计(_pb_缓A1), 光栅_回放缓存统计(_pb_缓A2))')
A('_pb_对("A6 统计 [%s]", 光栅_回放缓存统计(_pb_缓A1), [%s])' % (", ".join(map(str, cA.stat())), ", ".join(map(str, cA.stat()))))

# ---------- B 预算 0：命中照装，未命中立刻停 ----------
cB = LRU(3)
gB = prefetch_budget(cB, BLK20, 6, 4, 2, -1, 3, 0)
A("# ---------- B 预算 0：一帧都不解（空缓存） ----------")
A("")
A("_pb_缓B = 光栅_回放缓存(_pb_容, 3)")
A('_pb_对("B1 新装 0", 光栅_回放缓存预取窗口方向预算(_pb_缓B, _pb_表, 4, 2, 0 - 1, 0), %d)' % gB)
A('_pb_对("B2 键仍为空", _pb_缓B["键"], [])')
A('_pb_对("B3 统计 [0,0,0,0]", 光栅_回放缓存统计(_pb_缓B), [0, 0, 0, 0])')

# ---------- C 预算 2 倒放：装 5、4 后停在 3 ----------
cC = LRU(3)
gC = prefetch_budget(cC, BLK20, 6, 4, 2, -1, 3, 2)
A("# ---------- C 预算 2、倒放 帧4 半径2（窗口 2..5） ----------")
A("")
A("_pb_缓C = 光栅_回放缓存(_pb_容, 3)")
A('_pb_对("C1 新装 2", 光栅_回放缓存预取窗口方向预算(_pb_缓C, _pb_表, 4, 2, 0 - 1, 2), %d)' % gC)
A('_pb_对("C2 键 [%s]（5、4 已装，3 因预算耗尽跳过）", _pb_缓C["键"], [%s])' % (",".join(map(str, cC.keys)), ", ".join(map(str, cC.keys))))
A('_pb_对("C3 统计 [%s]", 光栅_回放缓存统计(_pb_缓C), [%s])' % (", ".join(map(str, cC.stat())), ", ".join(map(str, cC.stat()))))

# ---------- D 预算 2 正放：装 2、3 ----------
cD = LRU(3)
gD = prefetch_budget(cD, BLK20, 6, 4, 2, 1, 3, 2)
A("# ---------- D 预算 2、正放 帧4 半径2 ----------")
A("")
A("_pb_缓D = 光栅_回放缓存(_pb_容, 3)")
A('_pb_对("D1 新装 2", 光栅_回放缓存预取窗口方向预算(_pb_缓D, _pb_表, 4, 2, 1, 2), %d)' % gD)
A('_pb_对("D2 键 [%s]（从左端起装）", _pb_缓D["键"], [%s])' % (",".join(map(str, cD.keys)), ", ".join(map(str, cD.keys))))
A('_pb_对("D3 统计 [%s]", 光栅_回放缓存统计(_pb_缓D), [%s])' % (", ".join(map(str, cD.stat())), ", ".join(map(str, cD.stat()))))

# ---------- E 命中不耗预算 ----------
# 先正常装一次帧5（窗口 5..5），再预算 1 倒放帧4 半径2：5 命中（不耗预算）、4 新装、3 停止
warm = LRU(3)
prefetch_budget(warm, BLK20, 6, 5, 0, -1, 3, 99)
cE = LRU(3)
cE.keys = list(warm.keys)
cE.hit, cE.miss, cE.evict = warm.hit, warm.miss, warm.evict
gE = prefetch_budget(cE, BLK20, 6, 4, 2, -1, 3, 1)
A("# ---------- E 命中不耗预算：预装帧5 后，预算 1 倒放帧4 半径2 ----------")
A("")
A("_pb_缓E = 光栅_回放缓存(_pb_容, 3)")
A('_pb_对("E0 预装帧5", 光栅_回放缓存预取窗口方向预算(_pb_缓E, _pb_表, 5, 0, 0 - 1, 99), 1)')
A('_pb_对("E1 预算 1 下新装 1（5 命中不花预算，4 新装，3 停）", 光栅_回放缓存预取窗口方向预算(_pb_缓E, _pb_表, 4, 2, 0 - 1, 1), %d)' % gE)
A('_pb_对("E2 键 [%s]", _pb_缓E["键"], [%s])' % (",".join(map(str, cE.keys)), ", ".join(map(str, cE.keys))))
A('_pb_对("E3 统计 [%s]（命中 1 次）", 光栅_回放缓存统计(_pb_缓E), [%s])' % (", ".join(map(str, cE.stat())), ", ".join(map(str, cE.stat()))))

# ---------- F 预算 = 容量：等价「装到容量为止」 ----------
cF = LRU(3)
gF = prefetch_budget(cF, BLK20, 6, 4, 2, -1, 3, 3)
A("# ---------- F 预算 = 容量 3：装到满即停（不再整块贪心） ----------")
A("")
A("_pb_缓F = 光栅_回放缓存(_pb_容, 3)")
A('_pb_对("F1 新装 3", 光栅_回放缓存预取窗口方向预算(_pb_缓F, _pb_表, 4, 2, 0 - 1, 3), %d)' % gF)
A('_pb_对("F2 键 [%s]", _pb_缓F["键"], [%s])' % (",".join(map(str, cF.keys)), ", ".join(map(str, cF.keys))))
A('_pb_对("F3 统计 [%s]（没有淘汰）", 光栅_回放缓存统计(_pb_缓F), [%s])' % (", ".join(map(str, cF.stat())), ", ".join(map(str, cF.stat()))))

# ---------- G 单大块 + 预算：块 6 帧 > 容量 2 ----------
cG = LRU(2)
gG = prefetch_budget(cG, BLK200, 6, 3, 1, -1, 2, 2)
A("# ---------- G 单大块 6 帧 > 容量 2，倒放 帧3 半径1，预算 2 ----------")
A("")
A("_pb_缓G = 光栅_回放缓存(_pb_容, 2)")
A('_pb_对("G1 新装 2", 光栅_回放缓存预取窗口方向预算(_pb_缓G, _pb_大表, 3, 1, 0 - 1, 2), %d)' % gG)
A('_pb_对("G2 键 [%s]（4、3，2 停）", _pb_缓G["键"], [%s])' % (",".join(map(str, cG.keys)), ", ".join(map(str, cG.keys))))
A('_pb_对("G3 统计 [%s]（淘汰 1 次）", 光栅_回放缓存统计(_pb_缓G), [%s])' % (", ".join(map(str, cG.stat())), ", ".join(map(str, cG.stat()))))

# ---------- H 连续两次带预算：第二次接着上次的键 ----------
cH = LRU(3)
g1 = prefetch_budget(cH, BLK20, 6, 5, 1, -1, 3, 2)
k1, s1 = list(cH.keys), cH.stat()
g2 = prefetch_budget(cH, BLK20, 6, 2, 2, -1, 3, 2)
A("# ---------- H 连续两次预算 2：帧5 半径1 → 帧2 半径2 ----------")
A("")
A("_pb_缓H = 光栅_回放缓存(_pb_容, 3)")
A('_pb_对("H2 第一次新装 %d", 光栅_回放缓存预取窗口方向预算(_pb_缓H, _pb_表, 5, 1, 0 - 1, 2), %d)' % (g1, g1))
A('_pb_对("H3 第一次后键 [%s]", _pb_缓H["键"], [%s])' % (",".join(map(str, k1)), ", ".join(map(str, k1))))
A('_pb_对("H4 第一次后统计 [%s]", 光栅_回放缓存统计(_pb_缓H), [%s])' % (", ".join(map(str, s1)), ", ".join(map(str, s1))))
A('_pb_对("H5 第二次新装 %d", 光栅_回放缓存预取窗口方向预算(_pb_缓H, _pb_表, 2, 2, 0 - 1, 2), %d)' % (g2, g2))
A('_pb_对("H6 第二次后键 [%s]", _pb_缓H["键"], [%s])' % (",".join(map(str, cH.keys)), ", ".join(map(str, cH.keys))))
A('_pb_对("H7 第二次后统计 [%s]", 光栅_回放缓存统计(_pb_缓H), [%s])' % (", ".join(map(str, cH.stat())), ", ".join(map(str, cH.stat()))))

# ---------- I 报错 ----------
A("")
A("# ---------- I 报错（5 条）")
A("")
A('_pb_错("I1 预算负", _pb_预算负, "光栅_回放缓存预取窗口方向预算 的预算 不能为负，实际是 -1")')
A('_pb_错("I2 预算小数", _pb_预算小数, "光栅_回放缓存预取窗口方向预算 的预算 需要整数（最多新解帧数），实际是 小数")')
A('_pb_错("I3 方向 0", _pb_方向零, "光栅_回放缓存预取窗口方向预算 的方向 只能是 1 或 -1，实际是 0")')
A('_pb_错("I4 帧号越界", _pb_帧越界, "光栅_回放缓存预取窗口方向预算 的帧号 必须在 0..5，实际是 6")')
A('_pb_错("I5 半径负", _pb_半径负, "光栅_回放缓存预取窗口方向预算 的半径 不能为负，实际是 -1")')
A("")
A("如果 _pb_失败 等于 0")
A('    说 "R120 预取预算截止 测试通过：{_pb_断言} 条"')
A("否则")
A('    说 "R120 预取预算截止 测试失败：{_pb_失败} / {_pb_断言} 条"')

open(OUT, "w", encoding="utf-8").write("\n".join(L) + "\n")
print("生成完成", OUT)
