"""T935 折线表合并包围盒 的独立模型：复用 工具/生成_290批量.py 的 T919/T922 口径，
逐条裁完取全部端点，min/max 合成一个总包围盒，并数出「有段的折线条数」。

空表或全部被裁光 → [0, 0, 0, 0, 0]。
用法：python3 工具/生成_935合并.py
"""
import importlib.util
import os

_here = os.path.dirname(os.path.abspath(__file__))
_spec = importlib.util.spec_from_file_location("m290", os.path.join(_here, "生成_290批量.py"))
_m = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(_m)


def merged(table, w, h, near, far, ratio):
    idx = []
    xs = []
    ys = []
    for i, poly in enumerate(table):
        for seg in _m.run_poly(poly, w, h, near, far, ratio):
            idx.append(i)
            for p in seg:
                xs.append(p[0])
                ys.append(p[1])
    if not xs:
        return [0, 0, 0, 0, 0]
    return [min(xs), min(ys), max(xs), max(ys), len(set(idx))]


CASES = _m.CASES

if __name__ == "__main__":
    for name, table, w, h, near, far, ratio in CASES:
        r = merged(table, w, h, near, far, ratio)
        print(name, "->", r)
