"""T925 端点环批量反查 的独立模型：复用 工具/生成_290批量.py 的 T919 模型，
把每条折线的结果打上它自己的下标（0 起），再按原顺序摊平。

与 T922 的关系：段的内容完全相同，只多一列「源下标」；
所以断言重点在「下标与逐条调用一致」「段与批量结果逐项相等」「顺序保持」。

用法：python3 工具/生成_291反查.py
"""
import importlib.util
import os

_here = os.path.dirname(os.path.abspath(__file__))
_spec = importlib.util.spec_from_file_location("m290", os.path.join(_here, "生成_290批量.py"))
_m = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(_m)


def run(table, w, h, near, far, ratio):
    out = []
    for i, poly in enumerate(table):
        for seg in _m.run_poly(poly, w, h, near, far, ratio):
            out.append([i, seg])
    return out


def fmt_seg(seg):
    return "[" + ", ".join("[" + ", ".join(str(c) for c in p) + "]" for p in seg) + "]"


def fmt(pairs):
    if not pairs:
        return "[]"
    return "[" + ", ".join("[" + str(i) + ", " + fmt_seg(seg) + "]" for i, seg in pairs) + "]"


CASES = _m.CASES

if __name__ == "__main__":
    for name, table, w, h, near, far, ratio in CASES:
        r = run(table, w, h, near, far, ratio)
        print(name, "条数", len(r), fmt(r))
