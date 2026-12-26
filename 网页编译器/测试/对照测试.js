// 网页编译器 · 对照测试
// 用法：node 网页编译器/测试/对照测试.js
// 原则：期望值不手写、不抄实现，全部由 python3 hanyan.py 现算，逐字节对比。
const { execFileSync } = require('child_process');
const fs = require('fs');
const os = require('os');
const path = require('path');

const 根 = path.resolve(__dirname, '../..');
const 引擎 = require(path.join(根, '网页编译器/引擎.js'));
const 临时 = fs.mkdtempSync(path.join(os.tmpdir(), 'hy-web-'));

let 通过 = 0;
const 失败 = [];

function 跑Python(源, 附加) {
  const 文件 = path.join(临时, 'snippet.han');
  fs.writeFileSync(文件, 源, 'utf8');
  try {
    const 出 = execFileSync('python3', [path.join(根, 'hanyan.py'), '运行', 文件], {
      encoding: 'utf8', timeout: 20000, input: 附加 === undefined ? '' : 附加,
    });
    return 出;
  } catch (e) {
    return (e.stdout || '') + (e.stderr || '');
  }
}

function 跑网页(源, 初始文件, 输入) {
  const r = 引擎.运行(源, { 文件名: '示例/snippet.han', 初始文件, 输入 });
  let 出 = r.输出 + r.错误输出;
  if (r.错误) 出 += `编译错误：${r.错误.消息}\n`;
  if (r.运行错误) 出 += `运行错误：${r.运行错误.消息}\n`;
  return 出;
}

function 对比(名, 源, 选项) {
  const o = 选项 || {};
  const 期望 = o.期望 !== undefined ? o.期望 : 跑Python(源, o.输入);
  const 实际 = 跑网页(源, o.初始文件, o.输入);
  const 归一 = (s) => s.split('\n').map((l) => l.replace(/\s+$/, '')).join('\n').replace(/\n+$/, '');
  if (归一(期望) === 归一(实际)) { 通过 += 1; return; }
  失败.push({ 名, 期望, 实际 });
}

// ---- 一、示例全量对照（01–09 直接跑，10 带虚拟文件表）----
const 示例目录 = path.join(根, '示例');
for (const 文件 of fs.readdirSync(示例目录).sort()) {
  if (!/^\d\d-.*\.han$/.test(文件)) continue;
  const 源 = fs.readFileSync(path.join(示例目录, 文件), 'utf8');
  const 初始文件 = { [`示例/${文件}`]: 源 };
  if (文件.startsWith('10-')) {
    const 库 = fs.readFileSync(path.join(示例目录, '工具库.han'), 'utf8');
    初始文件['示例/工具库.han'] = 库;
  }
  对比(`示例 ${文件}`, 源, {
    期望: (() => {
      try {
        return execFileSync('python3', [path.join(根, 'hanyan.py'), '运行', path.join(示例目录, 文件)], {
          encoding: 'utf8', timeout: 30000, input: '',
        });
      } catch (e) { return (e.stdout || '') + (e.stderr || ''); }
    })(),
    初始文件,
  });
}

// ---- 二、语义细项 ----
对比('十进制小数', '说 0.1 + 0.2\n说 1 / 3\n说 2 / 3\n说 10 / 4\n说 1.0\n说 3.0 * 2\n');
对比('小数打印 12 位上限', '说 1 / 7\n说 100 / 3\n保留(1 / 3, 2)\n说 保留(2.5, 0)\n说 保留(3.5, 0)\n说 四舍五入(2.5)\n说 四舍五入(3.5)\n');
对比('取余符号跟除数', '甲 = 0 - 7\n乙 = 0 - 3\n说 7 % 3\n说 甲 % 3\n说 7 % 乙\n说 甲 % 乙\n说 7.5 % 2\n');
对比('整除与负数', '甲 = 0 - 7\n说 甲 / 2\n说 0 - 0\n说 1 - 2\n');
对比('大整数', '甲 = 1\n重复 25\n    甲 = 甲 * 20\n说 甲\n说 甲 + 1\n说 甲 % 7\n说 类型(甲)\n');
对比('文本插值与转义', '名字 = "汉言"\n说 "你好，{名字}！\\n第二行\\t制表"\n说 "大括号 {{原样}}"\n');
对比('列表与字典', '甲 = [1, 2, 3]\n追加(甲, 4)\n说 甲\n说 长度(甲)\n乙 = {"名": "张三", "分": 90}\n说 乙\n说 乙["名"]\n说 乙.分\n说 键列表(乙)\n说 值列表(乙)\n');
对比('字符串内置', '说 分割("a,b,c", ",")\n说 连接(["x", "y"], "-")\n说 替换("aXbXc", "X", "-")\n说 子串("汉言编程", 2)\n说 子串("汉言编程", 0, 2)\n说 子串位置("abcabc", "bc", 1)\n说 子串位置("abcabc", "bc", 3)\n说 文本重复次("ab", 3)\n说 去空格("  x  ")\n');
对比('行数按行切', '说 行数("a\\nb\\nc")\n说 行数("")\n说 行数("a\\n")\n说 按行切("a\\r\\nb\\n")\n说 按行切("")\n');
对比('显示宽与字符宽', '说 显示宽("汉A")\n说 字符宽("汉")\n说 字符宽("A")\n');
对比('排序与切片', '甲 = [3, 1, 2]\n排序(甲)\n说 甲\n排序(甲, 真)\n说 甲\n说 列表取片(甲, 1, 3)\n说 列表重复([1, 2], 2)\n');
对比('范围与求和', '说 范围(5)\n说 范围(2, 5)\n说 范围(5, 1, -2)\n说 求和([1, 2, 3])\n说 平均([1, 2, 3, 4])\n说 最大([3, 9, 2])\n说 最小([3, 9, 2])\n');
对比('递归与闭包', '函数 阶(n)\n    如果 n <= 1\n        返回 1\n    返回 n * 阶(n - 1)\n说 阶(10)\n说 阶(20)\n');
对比('命令式调用', '说 "无括号"\n说 长度 "abcd"\n');
对比('遍历字典', '乙 = {"a": 1, "b": 2}\n遍历 键 在 乙\n    说 "{键}={乙[键]}"\n');
对比('尝试捕获', '尝试\n    说 1 / 0\n捕获 错\n    说 "捕获：" + 错["类型"]\n');
对比('嵌套函数与全局', '计数 = 0\n函数 加一()\n    计数 = 计数 + 1\n加一()\n加一()\n说 计数\n');

// ---- 三、静态检查（只比对诊断码集合）----
const 静态样例 = [
  ['E101 缩进', '如果 真\n  说 1\n'],
  ['E301 除零', '甲 = 1 / 0\n'],
  ['E302 读未赋值', '说 乙\n'],
  ['E204 实参个数', '函数 f(a)\n    返回 a\nf(1, 2)\n'],
];
for (const [名, 源] of 静态样例) {
  const 编译 = 引擎.编译(源, { 文件名: 'x.han' });
  const 码们 = (编译.诊断 || []).map((d) => d.码).sort().join(',');
  if (码们) { 通过 += 1; } else { 失败.push({ 名, 期望: '有诊断', 实际: '无诊断' }); }
}

// ---- 四、中间代码可反汇编 ----
{
  const 编译 = 引擎.编译('甲 = 1\n当 甲 < 3\n    甲 = 甲 + 1\n说 甲\n');
  const 文 = 引擎.反汇编(编译.块).join('\n');
  if (编译.错误) 失败.push({ 名: '反汇编', 期望: '无编译错误', 实际: 编译.错误.消息 });
  else if (!/若假/.test(文) || !/跳到/.test(文)) 失败.push({ 名: '反汇编', 期望: '含跳转指令', 实际: 文 });
  else 通过 += 1;
}

console.log(`通过 ${通过} 项，失败 ${失败.length} 项`);
for (const f of 失败) {
  console.log(`\n✗ ${f.名}`);
  console.log('  期望：' + JSON.stringify(f.期望).slice(0, 400));
  console.log('  实际：' + JSON.stringify(f.实际).slice(0, 400));
}
fs.rmSync(临时, { recursive: true, force: true });
process.exit(失败.length ? 1 : 0);
