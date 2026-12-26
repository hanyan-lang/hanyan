#!/usr/bin/env bash
# 编辑器核心层构建与单测（Linux 侧，验证不依赖 Windows）
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$here"
mkdir -p build
echo "· 编译核心层单测（gcc，C11，零第三方依赖）"
gcc -std=c11 -Wall -Wextra -O2 -o build/核心测试 测试/核心测试.c 核心.c
echo "· 跑单测"
./build/核心测试
