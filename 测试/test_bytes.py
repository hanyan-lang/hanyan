# -*- coding: utf-8 -*-
"""字节与码点内置测试（T22d）

运行：
    python3 测试/test_bytes.py

与 CPython 对拍：同一批文本，比较
  字节长度 == len(s.encode("utf-8"))
  字节     == list(s.encode("utf-8"))
  码点序列 == [ord(c) for c in s]
  字节文本(字节(s)) == s
不是手写期望值，所以不会因为手算错而假绿。
"""

import json
import os
import subprocess
import sys
import tempfile
import unittest

根目录 = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
解释器 = os.path.join(根目录, "hanyan.py")

样例 = [
    "",
    "A",
    "abc",
    "汉",
    "你好，世界",
    "🙂",
    "a🙂b",
    "naïve",
    "e\u0301",          # 基字母 + 组合重音符，两个字素但两个码点
    "𝄞",                # U+1D11E，四字节
    "中\r\n文",          # CRLF 各算一字节
    "0",
    "a" * 1000,          # 长文本：验证没有 256/1024 之类的隐藏上限
]


def 汉言字面(s):
    """把 Python 字符串写成汉言字符串字面。"""
    out = ['"']
    for ch in s:
        if ch == '"':
            out.append('\\"')
        elif ch == "\\":
            out.append("\\\\")
        elif ch == "\n":
            out.append("\\n")
        elif ch == "\r":
            out.append("\\r")
        elif ch == "\t":
            out.append("\\t")
        else:
            out.append(ch)
    out.append('"')
    return "".join(out)


def 造脚本():
    行 = []
    行.append("序号 = 0")
    for s in 样例:
        lit = 汉言字面(s)
        行.append('码点串 = ""')
        行.append("位置 = 0")
        行.append(f"当 位置 小于 长度({lit})")
        行.append(f'    码点串 = 码点串 + 转文本(码点({lit}, 位置)) + ","')
        行.append("    位置 = 位置 + 1")
        行.append(
            f'说 "{{序号}}|{{字节长度({lit})}}|{{转文本(字节({lit}))}}|{{码点串}}|'
            f'{{生成JSON(字节文本(字节({lit})))}}"'
        )
        行.append("序号 = 序号 + 1")
    return "\n".join(行) + "\n"


def 跑(源码):
    fd, 路径 = tempfile.mkstemp(suffix=".han", prefix="汉言字节_")
    with os.fdopen(fd, "w", encoding="utf-8") as f:
        f.write(源码)
    try:
        return subprocess.run(
            [sys.executable, 解释器, "运行", 路径],
            capture_output=True, text=True, timeout=60,
        )
    finally:
        os.remove(路径)


class 字节内置(unittest.TestCase):
    def test_与_cpython_逐项一致(self):
        r = 跑(造脚本())
        self.assertEqual(r.returncode, 0, r.stderr)
        行 = [x for x in r.stdout.split("\n") if x != ""]
        self.assertEqual(len(行), len(样例), "输出行数应等于样例数")
        for i, (s, 行文) in enumerate(zip(样例, 行)):
            with self.subTest(i=i, 样例=s[:20]):
                段 = 行文.split("|")
                self.assertEqual(len(段), 5, f"字段数不对：{行文!r}")
                原字节 = s.encode("utf-8")
                self.assertEqual(段[1], str(len(原字节)), "字节长度")
                # 汉言列表转文本：逗号+空格分隔
                self.assertEqual(段[2], "[" + ", ".join(str(b) for b in 原字节) + "]", "字节")
                码点 = "".join(str(ord(c)) + "," for c in s)
                self.assertEqual(段[3], 码点, "码点序列")
                self.assertEqual(段[4], json.dumps(s, ensure_ascii=False), "字节文本 往返")

    def test_非文本参数报错(self):
        r = 跑("字节长度(1)\n")
        self.assertEqual(r.returncode, 1)
        self.assertIn("字节长度 需要文本，实际是 整数", r.stderr)

    def test_非法序列报错(self):
        r = 跑('字节文本([230, 177])\n')
        self.assertEqual(r.returncode, 1)
        self.assertIn("字节文本 的字节列表不是合法的 UTF-8 序列", r.stderr)

    def test_代理区码点报错(self):
        r = 跑("字符(55296)\n")
        self.assertEqual(r.returncode, 1)
        self.assertIn("代理区", r.stderr)


if __name__ == "__main__":
    unittest.main(verbosity=2)
