# -*- coding: utf-8 -*-
"""TCP 内置测试（T22a）

运行：
    python3 测试/test_tcp.py

只测解释器侧。Python 标准库 socket 充当对端（客户端/服务端），
汉言脚本本身通过子进程真跑，所以这里验证的是端到端行为，不是桩。
"""

import json
import os
import socket
import subprocess
import sys
import tempfile
import threading
import unittest

根目录 = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
解释器 = os.path.join(根目录, "hanyan.py")


def 写脚本(源码):
    fd, 路径 = tempfile.mkstemp(suffix=".han", prefix="汉言TCP_")
    with os.fdopen(fd, "w", encoding="utf-8") as f:
        f.write(源码)
    return 路径


def 运行(源码, 超时=15):
    """整跑一段脚本，返回 CompletedProcess。"""
    路径 = 写脚本(源码)
    try:
        return subprocess.run(
            [sys.executable, 解释器, "运行", 路径],
            capture_output=True, text=True, timeout=超时,
        )
    finally:
        os.remove(路径)


def 行(text):
    return [x for x in text.split("\n") if x != ""]


def 收满(sock, 字节数, 超时=5):
    """收到指定字节数或被关闭为止（避免每次等到超时）。"""
    sock.settimeout(超时)
    buf = b""
    while len(buf) < 字节数:
        d = sock.recv(4096)
        if not d:
            break
        buf += d
    return buf


def 临时监听():
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("127.0.0.1", 0))
    s.listen(4)
    return s, s.getsockname()[1]


服务端脚本 = (
    '监听 = TCP监听(0)\n'
    '说 TCP端口(监听)\n'
    '说 类型(监听)\n'
    '连接 = TCP接受(监听)\n'
    '消息 = TCP接收(连接, 64)\n'
    '说 消息\n'
    '说 TCP发送(连接, "回：" + 消息)\n'
    'TCP关闭(连接)\n'
    'TCP关闭(监听)\n'
)


class 测试TCP服务端(unittest.TestCase):
    def test_监听接受接收发送(self):
        路径 = 写脚本(服务端脚本)
        try:
            p = subprocess.Popen(
                [sys.executable, 解释器, "运行", 路径],
                stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
            )
            端口 = int(p.stdout.readline().strip())
            self.assertTrue(1 <= 端口 <= 65535)
            self.assertEqual(p.stdout.readline().strip(), "字典")
            c = socket.create_connection(("127.0.0.1", 端口), timeout=5)
            c.sendall("你好".encode("utf-8"))
            # 期望 "回："（回 3 + 全角冒号 3）+ "你好"（6）= 12 字节
            回 = 收满(c, 12).decode("utf-8")
            c.close()
            剩余 = p.stdout.read()
            err = p.stderr.read()
            rc = p.wait(10)
        finally:
            os.remove(路径)

        self.assertEqual(回, "回：你好")
        self.assertEqual(rc, 0, err)
        self.assertEqual(行(剩余), ["你好", "12"])

    def test_句柄是字典且端口只读(self):
        p = 运行('监听 = TCP监听(0)\n说 TCP端口(监听)\nTCP关闭(监听)\n')
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertTrue(1 <= int(p.stdout.strip()) <= 65535)


class 测试TCP接收字节(unittest.TestCase):
    def test_原始字节可还原(self):
        """Python 端做发送方，直接送 UTF-8 字节；汉言用 接收字节 取回再解码。"""
        srv = socket.socket()
        srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        srv.bind(("127.0.0.1", 0))
        srv.listen(1)
        端口 = srv.getsockname()[1]

        def 服务():
            c, _ = srv.accept()
            数据 = "汉字🙂".encode("utf-8")
            c.sendall(数据)
            c.close()
            srv.close()

        t = threading.Thread(target=服务, daemon=True)
        t.start()
        p = 运行(f'''
套 = TCP连接("127.0.0.1", {端口})
原 = TCP接收字节(套, 4096)
说 长度(原)
说 转文本(原)
说 字节文本(原)
TCP关闭(套)
''')
        t.join(timeout=5)
        self.assertEqual(p.returncode, 0, p.stderr)
        行 = [x for x in p.stdout.split("\n") if x != ""]
        原字节 = "汉字🙂".encode("utf-8")
        self.assertEqual(行[0], str(len(原字节)))
        self.assertEqual(行[1], str(list(原字节)))
        self.assertEqual(行[2], "汉字🙂")


class 测试TCP客户端(unittest.TestCase):
    def test_连接发送接收(self):
        服务端, 端口 = 临时监听()
        结果 = {}

        def 应答():
            c, _ = 服务端.accept()
            try:
                结果["收到"] = 收满(c, 4).decode("utf-8")
                c.sendall(b"pong")
            finally:
                c.close()

        t = threading.Thread(target=应答)
        t.start()
        try:
            p = 运行(
                '连接 = TCP连接("127.0.0.1", %d)\n'
                '说 TCP发送(连接, "ping")\n'
                '说 TCP接收(连接, 64)\n'
                'TCP关闭(连接)\n' % 端口
            )
        finally:
            t.join(10)
            服务端.close()

        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertEqual(行(p.stdout), ["4", "pong"])
        self.assertEqual(结果.get("收到"), "ping")

    def test_对端关闭返回空文本(self):
        服务端, 端口 = 临时监听()

        def 立刻关():
            c, _ = 服务端.accept()
            c.close()

        t = threading.Thread(target=立刻关)
        t.start()
        try:
            p = 运行(
                '连接 = TCP连接("127.0.0.1", %d)\n'
                '说 长度(TCP接收(连接, 64))\n'
                'TCP关闭(连接)\n' % 端口
            )
        finally:
            t.join(10)
            服务端.close()

        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertEqual(行(p.stdout), ["0"])


class 测试TCP报错(unittest.TestCase):
    def test_参数需要整数(self):
        for 源码, 期望 in (
            ('TCP监听("x")\n', "TCP监听 的端口 需要整数，实际是 文本"),
            ('TCP连接("127.0.0.1", "80")\n', "TCP连接 的端口 需要整数，实际是 文本"),
            ('TCP连接(80, 80)\n', "TCP连接 的主机 需要文本，实际是 整数"),
        ):
            with self.subTest(源码=源码):
                p = 运行(源码)
                self.assertEqual(p.returncode, 1)
                self.assertIn(期望, p.stderr)

    def test_端口范围(self):
        for 端口 in (-1, 70000):
            with self.subTest(端口=端口):
                p = 运行('TCP监听(%d)\n' % 端口)
                self.assertEqual(p.returncode, 1)
                self.assertIn("端口必须在 0 到 65535 之间，实际是 %d" % 端口, p.stderr)

    def test_句柄无效或已关闭(self):
        p = 运行('TCP发送({"套接字": 999}, "x")\n')
        self.assertIn("套接字句柄无效或已关闭：999", p.stderr)

        p = 运行('监听 = TCP监听(0)\nTCP关闭(监听)\nTCP关闭(监听)\n')
        self.assertEqual(p.returncode, 1)
        self.assertIn("套接字句柄无效或已关闭：1", p.stderr)

    def test_接收字节数必须为正(self):
        p = 运行('监听 = TCP监听(0)\nTCP接收(监听, 0)\n')
        self.assertEqual(p.returncode, 1)
        self.assertIn("TCP接收 的字节数必须大于 0，实际是 0", p.stderr)

    def test_连接被拒(self):
        p = 运行('TCP连接("127.0.0.1", 1)\n')
        self.assertEqual(p.returncode, 1)
        self.assertIn('TCP 连接 “127.0.0.1:1” 失败', p.stderr)

    def test_接收字节数必须为正(self):
        p = 运行('退出的套接字 = TCP监听(0)\nTCP接收字节(退出的套接字, 0)\n')
        self.assertEqual(p.returncode, 1)
        self.assertIn("TCP接收字节 的字节数必须大于 0，实际是 0", p.stderr)


if __name__ == "__main__":
    unittest.main(verbosity=2)
