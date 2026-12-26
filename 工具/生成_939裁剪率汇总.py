#!/usr/bin/env python3
"""生成_939裁剪率汇总.py —— T939 `渲染_齐次折线端点环批量反查裁剪率汇总` 的期望值现算器。

汇总口径（把 T937 的逐条折线裁剪率压成一行）：
    [总条数, 总原段, 总留段]
    总条数 = 折线条数（含被整条裁光的），空表回 0
    总原段 = 各折线 (点数 - 1) 之和
    总留段 = T925 端点环裁剪后所有折线贡献的条目数之和

这里不重写裁剪模型，直接调用 `工具/生成_937裁剪率.py` 的 table()（它内部复用
`生成_290批量.py` 的 Fraction 求交 + 定点切点 + 半上除像素模型），再对结果求和。
期望值只从这条独立链路出，禁止抄汉言实现输出。
用法：python3 工具/生成_939裁剪率汇总.py
"""
import importlib.util
import os

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("g937", os.path.join(HERE, "生成_937裁剪率.py"))
g937 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(g937)


def summary(table_, w, h, near, far, ratio):
    rows = g937.table(table_, w, h, near, far, ratio)
    tot_orig = sum(r[1] for r in rows)
    tot_keep = sum(r[2] for r in rows)
    return [len(rows), tot_orig, tot_keep]


def han(x):
    if isinstance(x, list):
        return "[" + ", ".join(han(v) for v in x) + "]"
    return str(x)


def main():
    for name, tb, w, h, near, far, ratio in g937.CASES:
        exp = summary(tb, w, h, near, far, ratio)
        print('_hz_等("%s", 转文本(渲染_齐次折线端点环批量反查裁剪率汇总(%s, %d, %d, %d, %d, %d)), 转文本(%s))'
              % (name, han(tb), w, h, near, far, ratio, han(exp)))


if __name__ == "__main__":
    main()
