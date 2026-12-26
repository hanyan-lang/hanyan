#!/usr/bin/env bash
# 原生编译回归：编译示例，与解释器输出逐字节对比
set -uo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$here"

# 编译器：T15 后仓库只带自举种子（汉言自己写的编译器，参数风格与 hyc 一致，需 `--` 分隔）
compiler="$here/../自举/种子"
[ -x "$compiler" ] || { echo "找不到编译器：自举/种子"; exit 1; }
mkdir -p out

# T78：`.o` 级缓存。先把 应用/缓存编译.han 编成原生二进制（它就调 种子 + gcc），
# 之后每个用例都走「种子出 .c → 键命中就跳过 gcc -c → 只链接」。
# 编不出来就整体退回原来的「一条 gcc 命令」路径，**回归结果与是否命中无关**。
HY_CACHE_DIR="$here/build/对象缓存"
HY_STAT="$here/build/缓存统计.txt"
hcbin="$here/build/缓存编译.bin"
mkdir -p "$here/build"
rm -f "$HY_STAT"
T_ALL=$SECONDS
if [ "${HY_NOCACHE:-0}" = "1" ]; then
    rm -f "$hcbin"
    echo "# HY_NOCACHE=1：本轮不用对象缓存，退回直编"
elif "$compiler" -- "$here/../应用/缓存编译.han" -o "$here/build/缓存编译.c" 2>/dev/null \
     && gcc -O2 -static -I. "$here/build/缓存编译.c" -o "$hcbin" -lm 2>/dev/null; then
    echo "# 对象缓存就绪（build/缓存编译.bin）"
else
    rm -f "$hcbin"
    echo "# 缓存编译驱动编不出来，本轮退回直编"
fi
hycc() {
    if [ -x "$hcbin" ]; then
        "$hcbin" -- --源 "$1" --产物 "$2" --缓存 "$HY_CACHE_DIR" --种子 "$compiler" --包含 "$here" \
            --统计 "$HY_STAT" >/dev/null
    else
        "$compiler" -- "$1" -o "$2.c" || return 1
        gcc -O2 -static -I. "$2.c" -o "$2.bin" -lm
    fi
}

fail=0
for n in 01-你好 02-九九乘法表 03-斐波那契 05-素数 06-冒泡排序 07-成绩单 08-汉诺塔 09-汉字频率 10-模块与数据; do
    hycc "$here/../示例/$n.han" "out/$n" || { echo "✗ $n 编译失败"; fail=1; continue; }
    ./out/$n.bin > "out/$n.native.txt" 2>&1 || { echo "✗ $n 运行失败"; fail=1; continue; }
    python3 ../hanyan.py 运行 "../示例/$n.han" > "out/$n.py.txt" 2>&1
    if diff -q "out/$n.native.txt" "out/$n.py.txt" >/dev/null; then
        echo "✓ $n"
    else
        echo "✗ $n 输出不一致"
        diff "out/$n.native.txt" "out/$n.py.txt" | head -5
        fail=1
    fi
done

# T109b：产物头部必须带语言版本标记
if grep -q '汉言 v2.0.0' "out/01-你好.c"; then
    echo "✓ 产物版本标记"
else
    echo "✗ 产物缺少版本标记"; fail=1
fi

# 大数 / 精度：28 位有效数字与解释器一致
TEST_LIST=(
引擎蒙皮
引擎终端屏
引擎终端差量
三口径纵带封口标题
三口径纵带密度刻度
折线裁剪率累积占比区间计数前缀和区间最疏档
位段掩码合并范围多段洗牌
三口径纵带自适应刻度
位段掩码合并范围三态域外镜像多段
折线裁剪率累积占比区间计数前缀和区间最密档
三口径纵带封顶标题
位段掩码合并范围三态域外镜像子区间
折线裁剪率累积占比区间计数前缀和
折线裁剪率累积占比区间计数前缀和逆定位
三口径纵带刻度标题
位段掩码合并范围三态域外镜像
折线裁剪率累积占比区间计数二分定位
三口径纵带双色标题
三口径纵带底线标题
折线裁剪率累积占比区间计数
位段掩码合并范围三态域外位图
三口径纵带标题
折线裁剪率累积占比二分反查档号
位段掩码合并范围三态域内位图
三口径两列标题
折线裁剪率累积占比反查档号
位段掩码合并范围双位图
三口径三列标题
折线裁剪率反查档号
位段掩码合并范围域外位图
三口径中列标题
折线裁剪率分档累积表
位段掩码合并范围三段域外
三口径列宽自适应
折线裁剪率分档边界表
位段掩码合并范围分段域外
引擎内嵌
    三口径三行标注
    折线裁剪率分档表
    位段掩码合并范围五口径域外
    三口径柱顶标注行标题
    位段掩码合并范围五口径
    折线裁剪率阈值表
    三口径柱顶标注
    三口径柱顶标注行
    位段掩码合并范围
    位段掩码合并范围三口径掩码
    折线裁剪率最差
    折线裁剪率最差表
    三口径标签自适应
    折线裁剪率汇总
    位段掩码合并三口径
    位段掩码合并
    折线裁剪率表
    三口径刻度
    位段掩码展开
    折线合并包围盒
    三口径图例
    位段掩码压缩
    折线包围矩形表
    三口径演示
    位段掩码环移
    折线首末点表
    候选窗演示
    位段掩码交换
    折线段数表
    抖动双口径
    行注释 引擎运行器 抖动演示带宽 位段掩码拷贝 折线反查下标集 折线端点环批量反查 折线端点环批量 抖动收缩统一 抖动收缩 位段拷贝 端点环 线段端点环 加权链路 位段搬移 加权档 裁剪自检 位段交换段 站点生成 语法第二版 位段计数 双面折线裁剪 侧面裁剪 自选档 构建器复位 折线裁剪 自适应档 位段独占 折线屏幕映射 屏幕包围盒 滑窗门限 位段扩散 位段聚拢 线段屏幕映射 命中率滑窗 位段循环移位 屏幕映射 多边形屏幕映射 阈值命中 位段替换 透视除 多边形透视除 抖动命中率 位段展开 近远判定 包围盒中心 抖动回退 大数 精度 字典 异常 引用 引用环甲
    字面量 转义 闭包 文件与数据 文本列表 相等 文本库 容器库 数学库 内置补齐
    内置余项 文件库 时间库 格式化 测试框架 配置 正则 JSON 汉包 LSP
    TCP 字节 HTTP 线程 编码 并发进阶 哈希 加密 位运算 校验
    压缩 原子 国际化 序列化 优先级 进程 编辑器 LSP补全 游戏2048 管道
    汉包拉取 终端 构建 常量 图 互斥 可变参数 只读 日志 关键字实参
    文档 工作区 文件系统 仓库 文件锁 高级结构 数值 版本 递归上限 版本产物
    红黑树 栈余量 红黑树删除 数值三角FFT 包裹 时区 图像BMP 字节段 PNG 字形
    截断 词界 定时器 B树 线程池 并发容器 剖析 常量折叠 流式 字典哈希
    压缩双向 文本构建 SQLite Unicode 内存上限 内存上限策略 正则量词 正则环视 目录与处理器 JSON转义
    Unicode全半角 下标越界 源码行 断行 整除 源码片段 诊断 进制 下标口径 表格
    位段 路径 差异 字节序 循环移位 位计数 无符号移位 无符号除余 伽罗瓦域 分数
    校验码 位图 UTF16 JSON指针 区间 CRC32C IPv4 编辑距离 UTF8 罗马数字
    饱和算术 金额大写 身份证 多项式 乘积高低 条形码 矩阵 日期 几何 整数开方
    格雷码 组合数 Base32 整数立方根 Base58 并查集 二叉堆 摩尔斯电码 中文数字 整数乘幂
    整数对数 统计 模幂 公约数 线段树 树状数组 游程编码 模逆 阶乘模 稀疏表
    差分数组 欧拉函数 约数个数 约数之和 背包 KMP 莫比乌斯函数 最小质因数 素性判定 下一个素数
    二分查找 单调栈 单调队列 前缀和 最大子段和 拓扑排序 字符串哈希 质数筛 模乘法 前一个素数
    扩展欧几里得 LIS 区间合并 最长回文 Z函数 模平方根 质因数分解 矩阵快速幂 最小生成树 单源最短路
    二分图匹配 离散对数 素数个数 强连通分量 最大流 最长公共子序列 中国剩余定理 欧拉路径 SHA256 SHA512
    SHA3 SHA3_512 布隆过滤器 跳表 LRU缓存 一致性哈希 HMAC_SHA256 LFU缓存 倒排索引 时间轮
    令牌桶 TTL缓存 滑动窗口限流 雪花编号 开放寻址表 HMAC_SHA512 HMAC_SHA3_256 HMAC_SHA3_512 计数最小草图 布谷鸟哈希表
    基数树 环形缓冲区 SHAKE128 SHAKE256 哈希树 索引堆 左偏堆 哈夫曼 KMAC 可持久化线段树
    笛卡尔树 可撤销并查集 哈夫曼规范码 PBKDF2 二项堆 树堆 大数库 最小表示法 SHA512_256 斜堆
    精确覆盖 Base85 AES_CTR 后缀自动机 字典树 AC自动机 树链剖分 扫描线 最近公共祖先 割点与桥
    二SAT 后缀数组 费用流 死代码 HKDF 高斯消元 快速沃尔什变换 树度量 最大矩形 BLAKE2
    AVL树 李超树 最大权闭合子图 KD树 SHA1 MD5 SHA224 SHA384 配对堆 分块
    莫队 回文自动机 最小圆覆盖 二维前缀和 HMAC_SHA1 PBKDF2_SHA224 PBKDF2_SHA384 斐波那契堆 二维差分 三分搜索
    HKDF_SHA224 HKDF_SHA384 PBKDF2_SHA1 区间加区间和 最小编辑距离 二维树状数组 HKDF_SHA1 HKDF_SHA512_256 PBKDF2_SHA512_256 换位编辑距离
    区间乘加和 HKDF_SHA512_224 PBKDF2_SHA3_256 PBKDF2_SHA3_512 二维区间加区间和 无限制编辑距离 SHA3_224 HMAC_SHA3_224 PBKDF2_SHA3_224 差分约束
    最小树形图 线性基 生成树计数 SHAKE128区间 SHAKE256区间 区间线性基 矩阵求逆模 树形DP 序列重复与取片 康托展开
    整数拆分 数位DP 区间DP 状压DP 旋转卡壳 KMAC区间 BLAKE2区间 NTT 最近点对 点分治
    SM3 KM匹配 树同构 最大团 BM递推 SM4 支配树 线性规划 虚树 最小环
    随机 线段树合并 位或 PCG跳转 数论分块 原根 树上启发式合并 杜教筛 欧拉降幂 拉格朗日插值
    AES128 AES模式 斯特林数 博弈 波利亚 卢卡斯 AESGCM 莫比乌斯 斜率优化 稳定婚姻
    CHACHA 树上差分 贝尔数 上下界网络流 RIPEMD160 CDQ分治 整体二分 单调队列背包 SCRYPT 分数规划
    矩形周长并 树上背包 BASE32 扩展卢卡斯 最大子矩阵和 对顶堆中位数 BASE45 最少平方和 分数循环节 矩阵链乘
    PUNYCODE 中缀求值 通配符匹配 最长公共子串 CRC32 最优二叉搜索树 下一个排列 MTF变换 Z85 整数划分
    错排 约瑟夫 OTP 汉诺塔 区间调度 卡特兰数 考拉兹 HOTP算法 括号匹配 杨辉三角
    字母异位 最长公共前缀 ISO周日期 复数 汉明码 生命游戏 月历 ISO时间 URL 数独
    牌型判定 排序算法 维吉尼亚 八皇后 词频 URL解析 URL规范化 IPv6 颜色 金额
    CSV 邮箱 UUID ISBN HTML 信用卡 IBAN CRC64 VIN MRZ
    ISSN CRC16 IMEI 统一社会信用代码 ISIN FNV 集装箱 CPF Verhoeff CRC32族
    UPC-E PESEL LEI CRC64族 S10 BSN GTIN CNPJ SHA512_224 CRC8族
    PPS Orgnr Personnummer ABN NIF AHV HETU SHA3_384 CRC24族 台湾身分证
    加拿大SIN 英国NHS 比利时NRN 冰岛Kennitala 智利RUT 波兰NIP 印度GSTIN Base85内置 葡萄牙NIF 保加利亚EGN
    罗马尼亚CNP 捷克RC SHA384族 阿根廷CUIT 秘鲁RUC 丹麦CPR SM3PRF BECH32 法国NIR 波兰REGON
    挪威FNR BASE58 TFN 韩国RRN 法国SIREN GS1应用标识 引用可打印 德国SteuerID 泰国身份证 日本MyNumber
    奥地利SVNR 引用可打印折行 UUID_v3v5 UTF7 Damm校验 南非身份证 AES_CMAC 新加坡NRIC JMBG 哈萨克IIN
    哈希家族 Crockford HTTP状态码 MD2 土耳其TCKN 希腊AFM MD4 Base32hex JaroWinkler Whirlpool
    CUSIP BIC DES SEDOL ISO7064 Blowfish HKID INN cron JWT
    SipHash Magma 日计数 encodedword ISO持续时间 MIME 序数日期 Kuznyechik WCAG对比 自然排序
    IDEA Bencode 变长整数 Camellia 摩斯码 凸包 Aria 折线简化 三角剖分 Seed
    矩形裁剪 双线性缩放 Rc5 Base45 连通域标记 Cast 形态学 布尔最小化 Rc2 灰度形态学
    图像直方图 Cast256 图像滤波 边缘检测 Misty1 图像距离变换 图像混合 ELF 工程增量 渲染数学
    帧缓冲 光栅 三角填充 深度测试 管线 光照 三角颜色 类型名 字段列表 有字段
    纹理 修改时间 调试 诊断视图 抗锯齿 是否目录 项目树 导航 变更 网格
    文件行 大纲 变量视图 渲染整合 原子写 行编辑 折叠 渲染性能 规范路径 断点
    查找 渲染对照 文本替换全部 引用索引 自动缩进 文件行范围 书签 构建面板 渲染PNG 目录项
    追加全部 最近文件 配对 行起点 会话 重命名 图像降采样 文件哈希 语法高亮 增量构建
    光照布林 批量哈希 补全 差异文本 场景高光 环境变量 符号表 帧渐变 位置行列 状态栏
    撤销栈 渲染场景 子串位置 选区 折行 抖动 行尾偏移 成对编辑 滚动条 网格UV
    行文 缩进 网格扩展 缩进宽 网格变换 场景贴图 制表位 缩进对齐 行号栏 场景合并
    列宽 截到列 行截断 场景合并高光 下标列 列到下标 光标 场景合并叠采样 制表位前 列到下标前
    光标回退 行截断段 场景合并叠天空 字符到字节 字节到字符 光标字节 行截断段字节 场景抖动叠PNG 字节切片 行截断可视文
    光标字节列 场景四开关全叠 字节查找 字节搜索 图像裁剪 滚动页进 场景抖动分级 子串全部位置 缩进块缩进 场景抖动八阶
    选区整行 区间替换 缩进展开制表 选区行范围 场景拜尔开关 字符显示宽 滚动拖到 行截断显示宽 场景对照图排版 子串位置末
    选区多处替换 行截断显示段 场景对照图放大 显示列到下标 光标显示定位 行截断跟随 场景对照图位段 显示列宽 显示列到下标前 光标显示列
    折行显示切行 场景对照图标签 显示展开 折行视行 选区显示范围 场景对照图标签倍 显示列表 行截断显示窗口 折行点选 显示列表到下标
    行截断滚动绘制 折行视行列 显示列表到列 折行视行列反查 折行视行窗口 场景底边留白 位置显示列 折行选区段 折行选区块 场景并排拼图
    位置显示行列 折行选区块刷 折行视行窗口批 场景并排读图 显示列偏移 折行光标条刷 折行总视行 场景并排下图 对象缓存 当前毫秒
    场景并排下齐 折行整屏 场景并排左齐 文件修改毫秒 折行滚动 场景并排右齐 文件权限 折行滚动整屏 折行滚动整屏刷 访问变更时间
    权限文本 权限判定 场景拼图顺序 指令选择 文件索引号 最近访问排序 指令比较 网格拼图 指令局部 指令折叠
    指令循环 符号链接 网格命令行 文件类型 指令调用 函数参数 网格边框 运行命令带输入 指令栈参 指令变参
    网格框命令行 磁盘占用 折行选区块刷底 目录用量 网格选中 转整数 状态用量 折行刷底宽 网格选中命令行 转整数空白
    转小数科学 文本空白 网格框选 同一文件 状态栏行 路径相对 网格框选命令行 磁盘剩余 文本截显示 状态栏行缩
    对象防写穿 网格格宽 临时目录 磁盘预算 终端进度 网格格宽选中 文件链接 终端估算 沙箱 网格格宽内距
    引擎核心 网页2048 网格格宽内距多选 路径反斜杠 路径拆分 引擎相机 引擎精灵 单调毫秒 引擎相机缩放 引擎输入
    网格格宽内距悬停 删除目录 引擎拾取 网格格宽内距框选 复制文件 网格格宽内距叠层 矩形边框 文件截断 拖选框 写入字节段
    虚线框 设置权限 引擎场景栈 切角框 设置时间 引擎变换 圆角框 权限位文本 引擎物理 渐变填充
    文件属主 目录树 径向渐变 机器档案 机器档案库 椭圆渐变 进程号 异常返回 分片 环形渐变
    进程身份 格式 环形渐变细 盒模糊 CPU核数 分片片数 引擎跳跃 环形色表 系统名称 临时基目录
    引擎斜坡 引擎跳跃物理 环形抗锯齿 编译期参数检查 文本行 引擎斜坡物理 引擎斜坡抬出 过渡按环 环形调色 引擎文字
    引擎界面 引擎关卡 引擎资源 关卡拼接 多边形填充 十六进制 关卡热重载 斜坡推挤 多边形抗锯齿 整数字节
    引擎界面按钮 引擎粒子 多边形环绕 小数文本 JSON精度 引擎粒子曲线 多边形扫描线 金额文本 引擎对话框 引擎混合
    多边形扫描线增量 定宽文本 引擎对话框排版 引擎混合彩色 多边形覆盖率 定宽显示 引擎对话框头像 引擎混合透明 多边形覆盖率混色 引擎三维
    平方根千分 引擎三维地形 多边形覆盖率增量 正弦千分 引擎三维控制器 引擎三维视锥 多边形覆盖率纵向 向下整除 引擎三维关卡 多边形覆盖率带
    引擎三维摆动 引擎音频 引擎存档 反正切千分 朝向 引擎雾 脏矩形 对数千分 朝向插值 音距离
    脏队 指数千分 引擎雾指数 音尾音 覆盖率列带 幂千分 引擎缓动 引擎高度雾 脏矩形列带 对数底千分
    引擎幂律雾 三维法线插 覆盖率多框 反余弦千分 三维法线球插 引擎体积雾 覆盖率行段表 双曲千分 三维四元数球插 雾透射表
    覆盖率游程表 反双曲千分 三维四元数轴角 雾阴影步进 覆盖率线性表 整数开方族 三维四元数乘 雾HG相函数 覆盖率差分表 整数开方族二
    三维四元数逆 雾HG双项 覆盖率脏块表 整数开方根 三维四元数幂 雾多次散射 脏块队列 斜边 三维四元数对数 雾双瓣多次散射
    块裁剪 引擎回放 引擎性能 引擎编辑 引擎批绘 斜边三 雾三参数 兰乔斯 块游程 正切
    球谐 覆盖率 块差分 正割 左上 球谐三阶 差分字节 定点乘除 双线性 重心
    crc32c 反正切微度 三次采样 法线解包 带长封帧 正弦微度 三次权重16 角度工具 帧流索引 正切微度
    双三次16 旋转矩阵 索引帧 正割微度 双三次16短路 矩阵乘矩阵 回放容器 反余弦微度 双线性16 矩阵求逆
    回放流式 平方根微度 正交逆 双线性16短路 索引重建 分数近似 正交化 双三次降级 块索引 正弦余弦微度
    正交偏差 三线性8 块二分 整数对数2 Mip级 正交化四 帧缓存 整数对数十 透视投影 Mip链
    预取 前导零 正交投影 绕Y旋转 预取块 尾随零 绕X旋转 绕Z旋转 三线性16 预取帧
    位逆转 绕轴旋转 三线性16短路 预取窗口 字节交换 矩阵乘四 旋转四到三阶 预取窗口容量 字节序 矩阵乘点四
    平移缩放四 预取倒放 装字节 矩阵点透视 欧拉四阶 预取预算 取位段 视图矩阵 投影视口 预取自适应
    置位段 视图链 裁剪段 自适应方向 位段交换 远裁剪 多边形裁剪 步进方向 位段镜像 近远裁剪
    双面裁剪 抖动抑制 引擎剖析 引擎导出 位段压缩 多边形远裁剪 包围盒裁剪 抖动窗口
    位段掩码合并范围多段置换表 引擎终端成文差量合并 引擎终端脏段表
)

T_BATCH=$SECONDS
# T78b：解释器侧批量化——整张名单先在一个 Python 进程里跑完，每份输出仍然单独落盘，
# 之后逐组 diff（判定口径不变）；批运行不可用（或 HY_NOBATCH=1）就退回逐组 python3。
batch_list="$here/build/名单.txt"
batch_ok=0
printf "%s\n" "${TEST_LIST[@]}" > "$batch_list"
if [ "${HY_NOBATCH:-0}" != "1" ]; then
    if python3 "$here/批运行.py" --解释器 "$here/../hanyan.py" --目录 测试 --名单 "$batch_list" --前缀 out \
            > "$here/build/批运行.log" 2>&1; then
        batch_ok=1
        echo "# 解释器侧批量就绪（$(tail -1 "$here/build/批运行.log")）"
    else
        echo "# 批运行不可用，退回逐组解释器运行"
    fi
fi
echo "# 批运行段 ${SECONDS} 秒（累计 $((SECONDS - T_BATCH)) 秒）"

for t in "${TEST_LIST[@]}"; do
    if hycc "$here/测试/$t.han" "out/$t"; then
        "./out/$t.bin" > "out/$t.native.txt" 2>&1
        if [ "$batch_ok" != "1" ] || [ ! -f "out/$t.py.txt" ]; then
            python3 ../hanyan.py 运行 "测试/$t.han" > "out/$t.py.txt" 2>&1
        fi
        if diff -q "out/$t.native.txt" "out/$t.py.txt" >/dev/null; then
            echo "✓ $t"
        else
            echo "✗ $t 输出不一致"; fail=1
        fi
    else
        echo "✗ $t 编译失败"; fail=1
    fi
done

# 小数内核：十进制精度必须与解释器一致
if hycc "$here/测试/小数.han" "out/小数"; then
    ./out/小数.bin > out/小数.native.txt 2>&1
    python3 ../hanyan.py 运行 测试/小数.han > out/小数.py.txt 2>&1
    if diff -q out/小数.native.txt out/小数.py.txt >/dev/null; then
        echo "✓ 小数内核"
    else
        echo "✗ 小数内核 输出不一致"
        diff out/小数.native.txt out/小数.py.txt | head -5
        fail=1
    fi
else
    echo "✗ 小数内核 编译失败"
    fail=1
fi

# 运行时错误：行号与错误文本必须与解释器一致（解释器的路径前缀和调用栈不计）
if hycc "$here/测试/错误行号.han" "out/错误行号"; then
    ./out/错误行号.bin > out/错误行号.native.txt 2> out/错误行号.native.err
    ncode=$?
    python3 ../hanyan.py 运行 测试/错误行号.han > out/错误行号.py.txt 2> out/错误行号.py.err
    pcode=$?
    sed -n '1s/^[^:]*: //p' out/错误行号.py.err > out/错误行号.py.norm
    if diff -q out/错误行号.native.err out/错误行号.py.norm >/dev/null \
       && diff -q out/错误行号.native.txt out/错误行号.py.txt >/dev/null \
       && [ "$ncode" -eq "$pcode" ]; then
        echo "✓ 错误行号"
    else
        echo "✗ 错误行号 报错信息不一致"
        diff out/错误行号.native.err out/错误行号.py.norm | head -5
        fail=1
    fi
else
    echo "✗ 错误行号 编译失败"; fail=1
fi

# 退出：进程退出码必须与解释器一致（退出 会绕过 尝试/捕获）
if hycc "$here/测试/退出.han" "out/退出"; then
    ./out/退出.bin > out/退出.native.txt 2>&1
    ncode=$?
    python3 ../hanyan.py 运行 测试/退出.han > out/退出.py.txt 2>&1
    pcode=$?
    if diff -q out/退出.native.txt out/退出.py.txt >/dev/null && [ "$ncode" -eq "$pcode" ]; then
        echo "✓ 退出"
    else
        echo "✗ 退出 不一致（退出码 $ncode / $pcode）"; fail=1
    fi
else
    echo "✗ 退出 编译失败"; fail=1
fi

# 读键（T126）：管道喂同一串字节，两侧逐字节一致
if hycc "$here/测试/读键.han" "out/读键"; then
    printf 'a\033[A\177\023汉\n\033[5~' | ./out/读键.bin > out/读键.native.txt 2>&1
    printf 'a\033[A\177\023汉\n\033[5~' | python3 ../hanyan.py 运行 测试/读键.han > out/读键.py.txt 2>&1
    if diff -q out/读键.native.txt out/读键.py.txt >/dev/null; then
        echo "✓ 读键"
    else
        echo "✗ 读键 输出不一致"; diff out/读键.native.txt out/读键.py.txt | head -5; fail=1
    fi
else
    echo "✗ 读键 编译失败"; fail=1
fi

# 编辑器端到端（T126）：管道喂按键，stdout 与落盘文件都必须与解释器一致
if hycc "$here/../应用/编辑器.han" "out/编辑器应用"; then
    edtmp=$(mktemp -d)
    # 甲：新建 → 输入 → 保存 → 退出
    rm -f "$edtmp/甲.han" "$edtmp/甲p.han"
    printf '说 你好\023\021' | ./out/编辑器应用.bin -- "$edtmp/甲.han" > out/编辑器-甲.native.txt 2>&1
    printf '说 你好\023\021' | python3 ../hanyan.py 运行 ../应用/编辑器.han -- "$edtmp/甲p.han" > out/编辑器-甲.py.txt 2>&1
    sed "s/甲p\.han/甲.han/g" out/编辑器-甲.py.txt > out/编辑器-甲.py.norm
    if diff -q out/编辑器-甲.native.txt out/编辑器-甲.py.norm >/dev/null && cmp -s "$edtmp/甲.han" "$edtmp/甲p.han"; then
        echo "✓ 编辑器-新建保存"
    else
        echo "✗ 编辑器-新建保存"; diff out/编辑器-甲.native.txt out/编辑器-甲.py.norm | head -4; fail=1
    fi
    # 乙：有未保存改动时退出必须被拦截，文件不能落盘
    rm -f "$edtmp/乙.han" "$edtmp/乙p.han"
    printf 'abc\021N' | ./out/编辑器应用.bin -- "$edtmp/乙.han" > out/编辑器-乙.native.txt 2>&1
    printf 'abc\021N' | python3 ../hanyan.py 运行 ../应用/编辑器.han -- "$edtmp/乙p.han" > out/编辑器-乙.py.txt 2>&1
    sed "s/乙p\.han/乙.han/g" out/编辑器-乙.py.txt > out/编辑器-乙.py.norm
    if diff -q out/编辑器-乙.native.txt out/编辑器-乙.py.norm >/dev/null \
       && [ ! -f "$edtmp/乙.han" ] && [ ! -f "$edtmp/乙p.han" ]; then
        echo "✓ 编辑器-未保存拦截"
    else
        echo "✗ 编辑器-未保存拦截"; fail=1
    fi
    # 丙：CRLF 源文件打开后按 LF 保存
    printf '第一行\r\n第二行\r\n' > "$edtmp/丙.han"
    printf '第一行\r\n第二行\r\n' > "$edtmp/丙p.han"
    printf '\023\021' | ./out/编辑器应用.bin -- "$edtmp/丙.han" > out/编辑器-丙.native.txt 2>&1
    printf '\023\021' | python3 ../hanyan.py 运行 ../应用/编辑器.han -- "$edtmp/丙p.han" > out/编辑器-丙.py.txt 2>&1
    sed "s/丙p\.han/丙.han/g" out/编辑器-丙.py.txt > out/编辑器-丙.py.norm
    if diff -q out/编辑器-丙.native.txt out/编辑器-丙.py.norm >/dev/null && cmp -s "$edtmp/丙.han" "$edtmp/丙p.han"; then
        echo "✓ 编辑器-CRLF 归一"
    else
        echo "✗ 编辑器-CRLF 归一"; fail=1
    fi
    rm -rf "$edtmp"
else
    echo "✗ 编辑器 编译失败"; fail=1
fi

# 2048 应用：同一个种子 + 同一串按键，两个引擎必须给出逐字节相同的棋谱
if hycc "$here/../应用/2048.han" "out/游戏2048应用"; then
    printf 'aasdq' | ./out/游戏2048应用.bin -- 种子 20261205 > out/游戏2048应用.native.txt 2>&1
    printf 'aasdq' | python3 ../hanyan.py 运行 ../应用/2048.han -- 种子 20261205 > out/游戏2048应用.py.txt 2>&1
    if diff -q out/游戏2048应用.native.txt out/游戏2048应用.py.txt >/dev/null; then
        echo "✓ 游戏2048-应用"
    else
        echo "✗ 游戏2048-应用 输出不一致"
        diff out/游戏2048应用.native.txt out/游戏2048应用.py.txt | head -4
        fail=1
    fi
else
    echo "✗ 游戏2048-应用 编译失败"; fail=1
fi

# 编辑器 Ctrl-G 跳行（T127）：管道喂 Ctrl-G + 行号 + 回车，两侧状态行必须一致
if hycc "$here/../应用/编辑器.han" "out/编辑器应用2"; then
    printf '第一行\n第二行\n第三行\n第四行\n第五行\n' > out/跳行样例.txt
    printf '\0073\r\023\021' | ./out/编辑器应用2.bin -- out/跳行样例.txt > out/编辑器-跳行.native.txt 2>&1
    printf '\0073\r\023\021' | python3 ../hanyan.py 运行 ../应用/编辑器.han -- out/跳行样例.txt > out/编辑器-跳行.py.txt 2>&1
    if diff -q out/编辑器-跳行.native.txt out/编辑器-跳行.py.txt >/dev/null; then
        echo "✓ 编辑器-跳行"
    else
        echo "✗ 编辑器-跳行 输出不一致"; diff out/编辑器-跳行.native.txt out/编辑器-跳行.py.txt | head -4; fail=1
    fi
else
    echo "✗ 编辑器-跳行 编译失败"; fail=1
fi

# 编辑器高亮开关（T128）：重定向时默认无色，--彩色 才出 ESC
if hycc "$here/../应用/编辑器.han" "out/编辑器应用3"; then
    printf '如果 真\n    说 "彩"\n' > out/彩色样例.han
    printf '\021' | ./out/编辑器应用3.bin -- out/彩色样例.han > out/编辑器-无色.native.txt 2>&1
    printf '\021' | python3 ../hanyan.py 运行 ../应用/编辑器.han -- out/彩色样例.han > out/编辑器-无色.py.txt 2>&1
    printf '\021' | ./out/编辑器应用3.bin -- out/彩色样例.han --彩色 > out/编辑器-彩色.native.txt 2>&1
    printf '\021' | python3 ../hanyan.py 运行 ../应用/编辑器.han -- out/彩色样例.han --彩色 > out/编辑器-彩色.py.txt 2>&1
    if diff -q out/编辑器-无色.native.txt out/编辑器-无色.py.txt >/dev/null && diff -q out/编辑器-彩色.native.txt out/编辑器-彩色.py.txt >/dev/null; then
        if grep -q $'\033' out/编辑器-无色.native.txt; then
            echo "✗ 编辑器-无色 仍含 ESC"; fail=1
        else
            echo "✓ 编辑器-无色"
        fi
        if grep -q $'\033\[36m' out/编辑器-彩色.native.txt; then
            echo "✓ 编辑器-彩色"
        else
            echo "✗ 编辑器-彩色 缺关键字色"; fail=1
        fi
    else
        echo "✗ 编辑器-高亮 输出不一致"; fail=1
    fi
else
    echo "✗ 编辑器-高亮 编译失败"; fail=1
fi
# 常量折叠（T31 + T65）：顶层 `常量 名 = 字面/字面算术` 折成字面值；
# T65 起普通表达式里的整数字面量算术也在编译期折（`乙 + 1` 应由 hy_add(7,1) 变成 hy_int(8LL)）
if "$compiler" -- "$here/../示例/常量折叠样例.han" -o out/常量折叠.c; then
    n42=$(grep -o 'hy_int(42LL)' out/常量折叠.c | wc -l)
    n7=$(grep -o 'hy_int(7LL)' out/常量折叠.c | wc -l)
    n8=$(grep -o 'hy_int(8LL)' out/常量折叠.c | wc -l)
    if [ "$n42" -eq 2 ] && [ "$n7" -eq 1 ] && [ "$n8" -eq 1 ] && ! grep -q 'hy_add(hy_int(' out/常量折叠.c; then
        echo "✓ 常量-折叠"
    else
        echo "✗ 常量-折叠 计数不符（42=$n42 7=$n7 8=$n8）"; fail=1
    fi
else
    echo "✗ 常量-折叠 编译失败"; fail=1
fi


# 关键字实参：内置函数在编译期拒绝（解释器是运行期错误，两边文案一致）
cat > out/关键字内置.han <<'HYKWEOF'
_值 = 长度(文本: "abc")
HYKWEOF
if "$compiler" -- out/关键字内置.han -o out/关键字内置.c > out/关键字内置.native.txt 2>&1; then
    echo "✗ 关键字实参-内置 应该编译失败"; fail=1
elif grep -q "内置函数 “长度” 不支持关键字实参" out/关键字内置.native.txt; then
    if python3 ../hanyan.py 运行 out/关键字内置.han > out/关键字内置.py.txt 2>&1; then
        echo "✗ 关键字实参-内置 解释器应该报错"; fail=1
    elif grep -q "内置函数 “长度” 不支持关键字实参" out/关键字内置.py.txt; then
        echo "✓ 关键字实参-内置"
    else
        echo "✗ 关键字实参-内置 解释器文案不符"; cat out/关键字内置.py.txt; fail=1
    fi
else
    echo "✗ 关键字实参-内置 编译器文案不符"; cat out/关键字内置.native.txt; fail=1
fi

# T78b：缓存命中率统计（驱动逐次追加，一次没命中也会记一行）
if [ -f "${HY_STAT:-}" ]; then
    hits=$(grep -c "^命中 " "$HY_STAT" || true)
    miss=$(grep -c "^未命中 " "$HY_STAT" || true)
    echo "# 缓存统计：命中 $hits / 未命中 $miss（明细 $HY_STAT）"
fi
echo "# 回归总时长 $((SECONDS - T_ALL)) 秒"

exit $fail
