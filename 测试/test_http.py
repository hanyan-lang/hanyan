# -*- coding: utf-8 -*-
"""HTTP 客户端库端到端测试（T22c）

运行：
    python3 测试/test_http.py

Python 标准库 socket 充当真实服务端（并发线程），汉言脚本走子进程真跑，
验证的是网络上的实际行为，不是桩：
  - GET / POST 的报文构造与 Content-Length 按 UTF-8 字节计
  - 响应解析（状态码、原因、头名小写、体）
  - 服务端逐字节慢速发送时，客户端按字节累积仍能拼回完整中文
  - chunked / 长度不符 / 头部超长 / 二进制体 的报错路径
"""

import json
import os
import socket
import subprocess
import sys
import tempfile
import threading
import time
import unittest

根目录 = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
解释器 = os.path.join(根目录, "hanyan.py")


def 跑(源码, 超时=20):
    fd, 路径 = tempfile.mkstemp(suffix=".han", prefix="汉言HTTP_")
    with os.fdopen(fd, "w", encoding="utf-8") as f:
        f.write(源码)
    try:
        return subprocess.run(
            [sys.executable, 解释器, "运行", 路径],
            capture_output=True, text=True, timeout=超时,
            cwd=根目录,
        )
    finally:
        os.remove(路径)


def 读请求(c):
    """读到 \r\n\r\n，再按 Content-Length 读满体，返回完整请求字节。"""
    buf = b""
    while b"\r\n\r\n" not in buf:
        d = c.recv(4096)
        if not d:
            return buf
        buf += d
    头, _, 余 = buf.partition(b"\r\n\r\n")
    长 = 0
    for 行 in 头.split(b"\r\n")[1:]:
        if 行.lower().startswith(b"content-length:"):
            长 = int(行.split(b":", 1)[1].strip())
    while len(余) < 长:
        d = c.recv(4096)
        if not d:
            break
        余 += d
    return 头 + b"\r\n\r\n" + 余


def 起服务端(处理器, 读请求体=True):
    """起一个只服务一次的 TCP 服务端，返回端口号。"""
    srv = socket.socket()
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", 0))
    srv.listen(1)
    端口 = srv.getsockname()[1]

    def 跑():
        try:
            c, _ = srv.accept()
        except OSError:
            return
        try:
            数据 = 读请求(c) if 读请求体 else b""
            处理器(c, 数据)
        except (BrokenPipeError, ConnectionResetError):
            pass
        finally:
            try:
                c.close()
            finally:
                srv.close()

    threading.Thread(target=跑, daemon=True).start()
    return 端口


def 简单响应(体, 状态="200 OK", 额外头=b""):
    体字节 = 体.encode("utf-8") if isinstance(体, str) else 体
    头 = f"HTTP/1.1 {状态}\r\nContent-Type: text/plain; charset=utf-8\r\n".encode()
    头 += 额外头
    头 += f"Content-Length: {len(体字节)}\r\n\r\n".encode()
    return 头 + 体字节


库路径 = os.path.join(根目录, "库", "HTTP.han")


def 请求脚本(端口, 方法="GET", 路径="/", 头="[]", 体="空"):
    return f'''
引用 "{库路径}"
响应 = HTTP请求("127.0.0.1", {端口}, "{方法}", "{路径}", {头}, {体})
说 响应["状态码"]
说 响应["原因"]
说 响应["头"]["content-type"]
说 响应["体"]
'''


class 测试HTTP正常路径(unittest.TestCase):
    def test_get_中文响应(self):
        端口 = 起服务端(lambda c, r: c.sendall(简单响应("你好，世界")))
        p = 跑(请求脚本(端口))
        self.assertEqual(p.returncode, 0, p.stderr)
        行 = [x for x in p.stdout.split("\n") if x != ""]
        self.assertEqual(行[0], "200")
        self.assertEqual(行[1], "OK")
        self.assertEqual(行[2], "text/plain; charset=utf-8")
        self.assertEqual(行[3], "你好，世界")

    def test_post_中文体长度按字节(self):
        记录 = {}

        def 处理器(c, 数据):
            记录["请求"] = 数据
            c.sendall(简单响应("收到"))

        端口 = 起服务端(处理器)
        p = 跑(请求脚本(端口, "POST", "/提交", "[]", '"你好🙂"'))
        self.assertEqual(p.returncode, 0, p.stderr)
        原始 = 记录["请求"]
        头, _, 体 = 原始.partition(b"\r\n\r\n")
        期望 = "你好🙂".encode("utf-8")
        self.assertEqual(体, 期望, "请求体必须逐字节到达")
        self.assertIn(f"Content-Length: {len(期望)}".encode(), 头)
        self.assertIn(b"Connection: close", 头)
        self.assertIn(b"Host: 127.0.0.1:", 头)

    def test_自定义头与404(self):
        端口 = 起服务端(lambda c, r: c.sendall(简单响应("没有", "404 Not Found")))
        p = 跑(请求脚本(端口, "GET", "/无", '[["Accept", "text/plain"]]'))
        self.assertEqual(p.returncode, 0, p.stderr)
        行 = [x for x in p.stdout.split("\n") if x != ""]
        self.assertEqual(行[0], "404")
        self.assertEqual(行[1], "Not Found")
        self.assertEqual(行[3], "没有")

    def test_服务端逐字节慢发(self):
        """每次发 1 字节且中间 sleep：客户端必然多次 recv，且多次切在多字节字符中间。"""

        def 处理器(c, _):
            数据 = 简单响应("汉字🙂测试")
            for i in range(len(数据)):
                c.sendall(数据[i:i + 1])
                time.sleep(0.002)

        端口 = 起服务端(处理器)
        p = 跑(请求脚本(端口))
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertEqual([x for x in p.stdout.split("\n") if x != ""][3], "汉字🙂测试")


class 测试HTTP报错(unittest.TestCase):
    def test_chunked_明确拒绝(self):
        def 处理器(c, _):
            c.sendall(b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n")
            c.sendall(b"4\r\nabcd\r\n0\r\n\r\n")

        端口 = 起服务端(处理器)
        p = 跑(请求脚本(端口))
        self.assertEqual(p.returncode, 1)
        self.assertIn("HTTP 响应使用分块传输（chunked），本库暂不支持", p.stderr)

    def test_长度不符(self):
        def 处理器(c, _):
            c.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: 9\r\n\r\n" + "你好".encode("utf-8"))

        端口 = 起服务端(处理器)
        p = 跑(请求脚本(端口))
        self.assertEqual(p.returncode, 1)
        self.assertIn("HTTP 响应体是 6 字节，与 Content-Length 9 不符", p.stderr)

    def test_头部超长(self):
        def 处理器(c, _):
            c.sendall(b"HTTP/1.1 200 OK\r\n")
            for i in range(20):
                c.sendall((f"X-长-{i}: " + "v" * 400 + "\r\n").encode())
            c.sendall(b"\r\n")

        端口 = 起服务端(处理器)
        p = 跑(请求脚本(端口))
        self.assertEqual(p.returncode, 1)
        self.assertIn("HTTP 响应头部超过 8192 字节", p.stderr)

    def test_二进制体被拒(self):
        def 处理器(c, _):
            体 = b"\x00\x01\x02"
            c.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\n" + 体)

        端口 = 起服务端(处理器)
        p = 跑(请求脚本(端口))
        self.assertEqual(p.returncode, 1)
        self.assertIn("字节文本 不接受 0 字节", p.stderr)

    def test_连接被对端立刻关闭(self):
        def 处理器(c, _):
            pass

        端口 = 起服务端(处理器)
        p = 跑(请求脚本(端口))
        self.assertEqual(p.returncode, 1)
        self.assertIn("HTTP 连接被对端关闭，没有收到任何数据", p.stderr)


if __name__ == "__main__":
    unittest.main(verbosity=2)
