#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""独立模型：1e6 刻度的 4×4（列向量约定）乘齐次点，用于验收期望现算。
round half away from zero（与 定点乘除 口径一致）。不引用任何汉言实现。
"""
import math


def rdiv(a, b=10 ** 6):
    q, r = abs(a) // b, abs(a) % b
    if r * 2 >= b:
        q += 1
    return q if a >= 0 else -q


def mul(M, P):
    return [rdiv(sum(M[i * 4 + j] * P[j] for j in range(4))) for i in range(4)]


def rotx(deg, k=10 ** 6):
    c = round(math.cos(math.radians(deg)) * k)
    s = round(math.sin(math.radians(deg)) * k)
    return [k, 0, 0, 0, 0, c, -s, 0, 0, s, c, 0, 0, 0, 0, k]


def roty(deg, k=10 ** 6):
    c = round(math.cos(math.radians(deg)) * k)
    s = round(math.sin(math.radians(deg)) * k)
    return [c, 0, s, 0, 0, k, 0, 0, -s, 0, c, 0, 0, 0, 0, k]


def rotz(deg, k=10 ** 6):
    c = round(math.cos(math.radians(deg)) * k)
    s = round(math.sin(math.radians(deg)) * k)
    return [c, -s, 0, 0, s, c, 0, 0, 0, 0, k, 0, 0, 0, 0, k]


def trans(x, y, z, k=10 ** 6):
    return [k, 0, 0, x, 0, k, 0, y, 0, 0, k, z, 0, 0, 0, k]


def scale(sx, sy, sz, k=10 ** 6):
    return [sx, 0, 0, 0, 0, sy, 0, 0, 0, 0, sz, 0, 0, 0, 0, k]


def matmul(A, B):
    return [rdiv(sum(A[i * 4 + t] * B[t * 4 + j] for t in range(4))) for i in range(4) for j in range(4)]


if __name__ == "__main__":
    P = [123456, -654321, 2000000, 1000000]
    print("rotX30*P", mul(rotx(30), P))
    print("rotY40*P", mul(roty(40), P))
    print("rotZ25*P", mul(rotz(25), P))
    print("trans*P", mul(trans(500000, -250000, 125000), P))
    print("scale*P", mul(scale(2000000, 500000, 1500000), P))
    print("trans@rotX30*P", mul(matmul(trans(500000, -250000, 125000), rotx(30)), P))
    print("w*P", mul(scale(1000000, 1000000, 1000000), [1000000, 2000000, 300000, 2000000]))
