// 构建：把 引擎.js 与 示例/*.han 内联进 模板.html，产出单文件 index.html
// 用法：node 网页编译器/构建.js
const fs = require('fs');
const path = require('path');

const 目录 = __dirname;
const 模板 = fs.readFileSync(path.join(目录, '模板.html'), 'utf8');
const 引擎 = fs.readFileSync(path.join(目录, '引擎.js'), 'utf8');

const 示例目录 = path.join(目录, '..', '示例');
const 示例 = {};
const 要的 = ['工具库.han'].concat(
  fs.readdirSync(示例目录).filter((f) => /^\d\d-.*\.han$/.test(f)).sort()
);
for (const 名 of 要的) {
  const 全 = path.join(示例目录, 名);
  if (fs.existsSync(全)) 示例[名] = fs.readFileSync(全, 'utf8');
}

const 时间 = new Date().toISOString().slice(0, 19).replace('T', ' ');
const 页面 = 模板
  .replace('/*__引擎__*/', () => 引擎)
  .replace('/*__示例__*/', () => JSON.stringify(示例))
  .replace('__构建时间__', () => 时间);

if (页面.indexOf('/*__引擎__*/') >= 0 || 页面.indexOf('/*__示例__*/') >= 0) {
  console.error('模板占位符没有被替换干净');
  process.exit(1);
}

fs.writeFileSync(path.join(目录, 'index.html'), 页面, 'utf8');
console.log(`index.html 已生成：${(Buffer.byteLength(页面) / 1024).toFixed(1)} KB，示例 ${Object.keys(示例).length} 个，构建时间 ${时间}`);
