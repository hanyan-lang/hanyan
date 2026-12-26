#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""能力矩阵探测（T107）

扫描 `能力矩阵.md` 的表格行：凡行内引用了 `原生版/测试/xxx.han`，而该文件
在仓库里不存在，就把该行「状态」列由「有」降为「部分」。有任何缺失时退出码 1。

用法：
    python3 探测矩阵.py              # 只检查，不改文件
    python3 探测矩阵.py --写          # 把降级结果写回 能力矩阵.md
    python3 探测矩阵.py --根 /tmp/x   # 对别的项目根做检查（验收演示用）

口径：只自动改「状态」列（有→部分），描述列与边界列仍由人写；
脚本不会把「部分」自动升回「有」——升级必须人工确认后改。
"""
import os
import re
import sys

行模式 = re.compile(r"^\|\s*(?P<名>[^|]+?)\s*\|\s*(?P<状态>有|部分|无)\s*\|")
引用模式 = re.compile(r"原生版/测试/([^\s`、，,）)]+\.han)")


def 探测(root, write):
    path = os.path.join(root, "能力矩阵.md")
    if not os.path.isfile(path):
        print(f"✗ 找不到 {path}")
        return 2
    with open(path, encoding="utf-8") as f:
        lines = f.readlines()

    检查行 = 0
    引用数 = 0
    缺失 = []
    改写 = 0
    for i, line in enumerate(lines):
        m = 行模式.match(line)
        if not m:
            continue
        检查行 += 1
        # 含 * 的是说明文字里的通配写法，不是真实路径
        names = [n for n in 引用模式.findall(line) if "*" not in n]
        引用数 += len(names)
        missing = [n for n in names
                   if not os.path.isfile(os.path.join(root, "原生版", "测试", n))]
        if not missing:
            continue
        for n in missing:
            缺失.append((i + 1, m.group("名").strip(), n))
        if m.group("状态") == "有":
            a, b = m.start("状态"), m.end("状态")
            lines[i] = line[:a] + "部分" + line[b:]
            改写 += 1
            print(f"✗ 第 {i + 1} 行「{m.group('名').strip()}」缺测试 "
                  f"{'、'.join(missing)} → 降为「部分」")
        else:
            print(f"· 第 {i + 1} 行「{m.group('名').strip()}」缺测试 "
                  f"{'、'.join(missing)}（状态已是「{m.group('状态')}」）")

    if write and 改写:
        with open(path, "w", encoding="utf-8") as f:
            f.writelines(lines)

    print(f"检查 {检查行} 行 / 引用 {引用数} 个测试文件 / 缺失 {len(缺失)} 个"
          f"{'，已写回 ' + str(改写) + ' 行' if write and 改写 else ''}")
    return 1 if 缺失 else 0


def main():
    root = "."
    write = False
    args = sys.argv[1:]
    i = 0
    while i < len(args):
        if args[i] == "--根" and i + 1 < len(args):
            root = args[i + 1]
            i += 2
        elif args[i] == "--写":
            write = True
            i += 1
        else:
            print(f"未知参数：{args[i]}")
            return 2
    return 探测(root, write)


if __name__ == "__main__":
    sys.exit(main())
