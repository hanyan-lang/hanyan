# 汉言 Hanyan

用中文关键字写代码的编程语言。解释器、原生编译器、渲染与游戏引擎全部自研，运行时零第三方依赖。

## 在线体验（不用装任何东西）

- 官网与全部文档：https://hanyan-lang.github.io/hanyan/
- 浏览器里直接写代码、直接运行：https://hanyan-lang.github.io/hanyan/在线体验/编译器/index.html
- 汉言版 2048：https://hanyan-lang.github.io/hanyan/在线体验/2048/index.html
- 镜像站：https://hanyan-lang.surge.sh
- 源码：GitHub `hanyan-lang/hanyan` · Codeberg `hanyan-lang/hanyan`（内容一致，MIT）

## 三个组成部分

| 部分 | 实现方式 | 说明 |
| --- | --- | --- |
| 解释器 hanyan.py | 仅用 Python 标准库 | 词法、语法、静态检查、三地址码中间表示、虚拟机执行 |
| 原生版 | 仅用 C 标准库与系统调用 | 汉言到 C 的编译器，带种子程序与自举链 |
| 渲染与游戏引擎 | 纯汉言代码 | 数学库、渲染管线、游戏逻辑都不依赖外部库 |

## 一段汉言代码

```han
遍历 行 从 1 到 9
    一 = ""
    遍历 列 从 1 到 行
        一 = 一 + "{列}×{行}={列 * 行}  "
    说 一
```

## 获取代码

```bash
git clone https://codeberg.org/hanyan-lang/hanyan.git
```

克隆下来直接跑解释器（只要 Python 3，无第三方依赖）：

```bash
python3 hanyan.py 运行 示例/01-你好.han
```

目录速览：`hanyan.py` 解释器 / `库` 内置库 / `自举` 自举链 / `原生版` C 后端与运行时 / `渲染引擎` `游戏引擎` / `测试` / `工具` / `示例` / `语法手册.md`。


## 许可证

MIT。免费使用、免费修改、免费商用、免费再发布，唯一要求是保留版权声明与许可证原文（[LICENSE](LICENSE)）。


## 状态

项目在持续开发中，源码会陆续整理上来。文档、示例、在线编译器都已可用，欢迎试用并在议题里反馈问题。