#!/usr/bin/env python3
# T78b：解释器侧批量运行——一个 Python 进程里跑完整张回归名单。
#
# 为什么存在：回归里那 700 多组 `python3 ../hanyan.py 运行 测试/X.han`，
# 每组光解释器启动 + 模块导入就要 ~0.24 秒，累积成 2–3 分钟纯启动开销。
# 这里把同一张名单放进**一个进程**里跑完，每份输出仍然**单独落盘**，
# 之后 回归.sh 照旧逐组 diff——判定口径一个字没改。
#
# 用法：
#   python3 批运行.py --解释器 ../hanyan.py --目录 测试 --名单 build/名单.txt --前缀 out
# 产物：<前缀>/<名>.py.txt（stdout 与 stderr 合并，与 shell 里 `… > f 2>&1` 同口径）
#
# 边界：
#   · 只跑名单里列出的名字（一行一个，无扩展名）；缺文件直接报错并不写该份输出；
#   · 单个用例抛的 `汉言` 错误由 run_file 自己打（带行号与调用栈），不会带走整批；
#   · 进程级状态不共享：`引用` 去重表 `loaded` 是 Interpreter 实例字段，每个用例一个新实例。

import argparse
import contextlib
import importlib.util
import os
import sys


def 载入解释器(路径):
    规范 = os.path.abspath(路径)
    规格 = importlib.util.spec_from_file_location("_hanyan_批", 规范)
    模块 = importlib.util.module_from_spec(规格)
    # dataclass 装饰器要靠 sys.modules 里的名字解析注解，先登记再执行
    sys.modules["_hanyan_批"] = 模块
    规格.loader.exec_module(模块)
    return 模块


def main(argv=None):
    解析 = argparse.ArgumentParser(description="解释器侧批量运行")
    解析.add_argument("--解释器", default="../hanyan.py")
    解析.add_argument("--目录", default="测试")
    解析.add_argument("--名单", required=True)
    解析.add_argument("--前缀", default="out")
    args = 解析.parse_args(argv)

    汉言 = 载入解释器(args.解释器)
    os.makedirs(args.前缀, exist_ok=True)

    名单 = []
    with open(args.名单, "r", encoding="utf-8") as f:
        for 行 in f:
            名 = 行.strip()
            if 名 and not 名.startswith("#"):
                名单.append(名)

    缺 = 0
    for 名 in 名单:
        源 = os.path.join(args.目录, 名 + ".han")
        出 = os.path.join(args.前缀, 名 + ".py.txt")
        if not os.path.exists(源):
            print(f"批运行：缺源文件 “{源}”", file=sys.stderr)
            缺 += 1
            continue
        with open(出, "w", encoding="utf-8") as f:
            with contextlib.redirect_stderr(f):
                try:
                    汉言.run_file(源, [], stdout=f)
                except SystemExit:          # 用例自己 退出(N)
                    pass
                except Exception as e:      # 解释器自身崩了也要落盘，别连累整批
                    print(f"批运行：{源} 异常 {type(e).__name__}: {e}", file=sys.stderr)
    print(f"批运行：{len(名单) - 缺}/{len(名单)} 份已落盘")
    return 1 if 缺 else 0


if __name__ == "__main__":
    sys.exit(main())
