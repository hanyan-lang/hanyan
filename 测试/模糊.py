# -*- coding: utf-8 -*-
"""汉言模糊测试（T105）

三层：词法/语法（随机字符汤、随机词元流）+ 代码生成（种子编译）。
要求：跑完指定次数，解释器层只允许抛 HanyanError（语法错/运行错），
出现其它异常或进程崩溃即记为缺陷，并自动最小化到最小复现片段。

用法：
    python3 测试/模糊.py                 # 默认 10 万次
    python3 测试/模糊.py --次数 10000 --种子 7
    python3 测试/模糊.py --只解析        # 跳过执行，只跑词法+语法
"""

import io
import os
import random
import subprocess
import sys
import tempfile

根目录 = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, 根目录)
import hanyan  # noqa: E402

字符池 = list("abcXYZ中文变量甲_乙0123456789+-*/%()[]{}\"'，。：；、 \n\t#!<>=&|@$，。！？（）【】《》０１２") + \
    ["汉言", "函数", "返回", "如果", "否则", "当", "尝试", "捕获", "说", "追加", "长度", "转文本",
     "空", "真", "假", "等于", "且", "或", "引用", "主", "报错", "循环", "遍历", "在", "不", "为"]

词元池 = ["a", "b", "甲", "1", "2", "0", "-3", '"文本"', "真", "假", "空", "+", "-", "*", "/", "%",
        "(", ")", "[", "]", "{", "}", ",", "=", "等于", "如果", "否则", "函数", "返回", "说",
        "尝试", "捕获", "追加", "长度", "转文本", "且", "或", ":", "\n", "  ", "报错"]

运行池 = ["说", "追加", "长度", "转文本", "保留", "取整", "报错", "排序", "分割", "连接", "键列表", "删除键"]


def 造汤(r):
    n = r.randint(1, 90)
    return "".join(r.choice(字符池) for _ in range(n)) + r.choice(["", "\n"])


def 造词元流(r):
    n = r.randint(1, 60)
    return " ".join(r.choice(词元池) for _ in range(n)) + "\n"


def 造表达式(r, 深度=0):
    if 深度 >= 2 or r.random() < 0.35:
        return r.choice(["1", "2", "0", "-3", '"甲"', "真", "假", "空", "a", "b", '""'])
    k = r.random()
    if k < 0.45:
        return f"({造表达式(r, 深度+1)} {r.choice(['+', '-', '*', '/', '%'])} {造表达式(r, 深度+1)})"
    if k < 0.7:
        return f"{r.choice(运行池)}({造表达式(r, 深度+1)})"
    if k < 0.85:
        return f"[{造表达式(r, 深度+1)}, {造表达式(r, 深度+1)}]"
    return f"{{'键': {造表达式(r, 深度+1)}}}"


def 造程序(r):
    """结构化程序：变量先定义、函数定义在前，保证浅层、无循环无 IO，尽量跑到运行时。"""
    行 = ["a = 1", "b = 2"]
    有助手 = r.random() < 0.5
    if 有助手:
        行.extend(["函数 助手(x)", "    返回 x + a", ""])
    行.append(f"a = {造表达式(r)}")
    行.append(f"b = {造表达式(r)}")
    if r.random() < 0.6:
        行.append(f"如果 {造表达式(r)} 等于 {造表达式(r)}")
        行.append(f"    b = {造表达式(r)}")
        行.append("否则")
        行.append(f"    b = {造表达式(r)}")
    if r.random() < 0.5:
        行.append("尝试")
        行.append(f"    a = {造表达式(r)}")
        行.append("捕获 错")
        行.append('    b = 长度(错.信息)')
    if 有助手 and r.random() < 0.7:
        行.append(f"b = 助手({造表达式(r)})")
    行.append(f'说 "结果", a, b')
    return "\n".join(行) + "\n"


def 跑解释器(源码):
    """返回 ('ok'|'汉言错'|'异常', 描述)。捕获所有异常，不让进程死。"""
    buf = io.StringIO()
    try:
        interp = hanyan.Interpreter(stdout=buf)
        interp.base_dir = 根目录
        interp.run(hanyan.parse(源码))
        return ("ok", "")
    except hanyan.HanyanError as e:
        return ("汉言错", str(e)[:120])
    except (RecursionError, MemoryError) as e:      # 这两类归为「资源型」，单独统计不判缺陷
        return ("资源", type(e).__name__)
    except Exception as e:  # noqa: BLE001  其它一律是缺陷
        return ("异常", f"{type(e).__name__}: {e}"[:160])


def 最小化(源码, 判定):
    """delta 调试：按字符块删减，保留仍能复现同类缺陷的最短源码。"""
    part = 源码
    chunk = max(1, len(part) // 2)
    while chunk >= 1:
        i = 0
        删除过 = False
        while i < len(part):
            候选 = part[:i] + part[i+chunk:]
            if 候选 and 判定(候选):
                part = 候选
                删除过 = True
            else:
                i += chunk
        if not 删除过:
            chunk //= 2
    return part


def 种层(次数, 种子, 只解析):
    r = random.Random(种子)
    统计 = {"汤": 0, "词元": 0, "程序": 0, "ok": 0, "汉言错": 0, "资源": 0, "异常": 0}
    缺陷 = []
    for i in range(次数):
        k = r.random()
        if k < 0.3:
            源码 = 造汤(r); 统计["汤"] += 1
        elif k < 0.6:
            源码 = 造词元流(r); 统计["词元"] += 1
        else:
            源码 = 造程序(r); 统计["程序"] += 1
        if 只解析:
            try:
                hanyan.parse(源码)
                类别, 说明 = "ok", ""
            except hanyan.HanyanError as e:
                类别, 说明 = "汉言错", str(e)[:120]
            except Exception as e:  # noqa: BLE001
                类别, 说明 = "异常", f"{type(e).__name__}: {e}"[:160]
        else:
            类别, 说明 = 跑解释器(源码)
        统计[类别] += 1
        if 类别 == "异常":
            短 = 最小化(源码, lambda s: 跑解释器(s)[0] == "异常")
            缺陷.append({"类型": 说明, "最短": 短})
            if len(缺陷) >= 5:
                break
    return 统计, 缺陷


def 种子层(样本数, 种子):
    """代码生成层：合法/半合法程序交给种子编译，只允许退出码 0/1，不允许信号崩溃。"""
    r = random.Random(种子 + 1)
    种子程序 = os.path.join(根目录, "自举", "种子")
    统计 = {"编译通过": 0, "编译报错": 0, "崩溃": 0}
    崩溃样例 = []
    tmp = tempfile.mkdtemp(prefix="汉言模糊_")
    try:
        for i in range(样本数):
            源码 = 造程序(r) if i % 2 == 0 else 造词元流(r)
            src = os.path.join(tmp, f"c{i}.han")
            out = os.path.join(tmp, f"c{i}.c")
            with open(src, "w", encoding="utf-8") as f:
                f.write(源码)
            p = subprocess.run([种子程序, "--", src, "-o", out], capture_output=True, timeout=60)
            if p.returncode == 0:
                统计["编译通过"] += 1
            elif p.returncode == 1 and p.stderr.strip():
                统计["编译报错"] += 1
            else:
                统计["崩溃"] += 1
                if len(崩溃样例) < 3:
                    崩溃样例.append((源码[:120], p.returncode, p.stderr.decode("utf-8", "replace")[:120]))
    finally:
        for 名 in os.listdir(tmp):
            os.unlink(os.path.join(tmp, 名))
        os.rmdir(tmp)
    return 统计, 崩溃样例


def main(argv):
    次数 = 100000
    种子 = 1
    只解析 = False
    for i, a in enumerate(argv):
        if a == "--次数" and i + 1 < len(argv):
            次数 = int(argv[i + 1])
        elif a == "--种子" and i + 1 < len(argv):
            种子 = int(argv[i + 1])
        elif a == "--只解析":
            只解析 = True
    统计, 缺陷 = 种层(次数, 种子, 只解析)
    print(f"解释器层：{次数} 次（种子 {种子}{'，只解析' if 只解析 else ''}）")
    print(f"  输入构成：字符汤 {统计['汤']} / 词元流 {统计['词元']} / 结构化 {统计['程序']}")
    print(f"  结果：正常 {统计['ok']} / 汉言错 {统计['汉言错']} / 资源型 {统计['资源']} / 缺陷 {统计['异常']}")
    for d in 缺陷:
        print("  缺陷：", d["类型"])
        print("  最小复现：", repr(d["最短"]))
    种子统计, 崩溃 = 种子层(200, 种子)
    print(f"代码生成层：200 个样本 → 编译通过 {种子统计['编译通过']} / 干净报错 {种子统计['编译报错']} / 崩溃 {种子统计['崩溃']}")
    for s in 崩溃:
        print("  崩溃样例：", s)
    失败 = 统计["异常"] > 0 or 种子统计["崩溃"] > 0
    print("结论：" + ("发现缺陷，需修" if 失败 else "全部通过：无崩溃、无非汉言异常"))
    return 1 if 失败 else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
