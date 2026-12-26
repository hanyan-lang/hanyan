/* ============================================================================
 * 汉言 · 网页编译器 —— 第一段：十进制小数 + 词法分析
 *
 * 口径与 hanyan.py（Python 版解释器，866 项单测通过）逐条对齐：
 *   · 小数用十进制精确表示，有效数字 28 位，除法 / 乘法超出即按「银行家舍入」收敛
 *     （Python decimal 默认 ROUND_HALF_EVEN）；显示时超过 12 位小数按 ROUND_HALF_UP 收敛
 *   · 整数用 JS 双精度整数（安全范围 ±2^53-1），超界报运行时错误，绝不静默失真
 *   · 关键字切分、全角符号、缩进规则、文本插值都照抄 Python 版词法器
 * ========================================================================== */
(function (全局) {
  'use strict';

  /* --------------------------------------------------------------------------
   * 一、错误与诊断码表（与 hanyan.py 的诊断表同源）
   * ------------------------------------------------------------------------ */
  class 汉言错 extends Error {
    constructor(消息, 行, 列, 类别) {
      super(消息);
      this.__汉言 = true;
      this.消息 = 消息;
      this.行 = 行 || 0;
      this.列 = 列 || 0;
      this.类别 = 类别 || '错误';
      this.码 = 'E999';
      this.未完成 = false;
    }
  }

  function 造错(消息, 行, 列, 类别, 码) {
    const e = new 汉言错(消息, 行, 列, 类别);
    if (码) e.码 = 码;
    else e.码 = 诊断代号(消息);
    return e;
  }
  const 词法错 = (m, l, c) => 造错(m, l, c, '词法错误');
  const 语法错 = (m, l, c, 未完) => {
    const e = 造错(m, l, c, '语法错误');
    e.未完成 = !!未完;
    return e;
  };
  const 编译错 = (m, l) => 造错(m, l, 0, '编译错误');
  const 运行错 = (m, l) => 造错(m, l, 0, '运行时错误');

  // 诊断表：键（消息片段）→ 码 → 改法。与 hanyan.py 的 诊断表 一致
  const 诊断表 = [
    ['不完整的表达式', 'E101', '运算符后面要跟一个值：数字、变量或括号表达式'],
    ['代码还没有写完', 'E101', '把这一行补完整，或先删掉末尾的运算符'],
    ['不能出现', 'E101', '这一行还没写完：看看行尾是不是少了值、括号或运算符右边'],
    ['缩进', 'E102', '同一层的语句左边对齐，子句比父句多 4 个空格'],
    ['配对', 'E103', '括号、引号要成对出现，数一下左右各几个'],
    ['缺少', 'E103', '把缺的符号补上，注意是不是用了全角括号'],
    ['未定义的变量', 'E201', '先用赋值定义变量，再使用'],
    ['未定义的函数', 'E202', '检查函数名拼写，或先 引用 定义它的文件'],
    ['已经定义', 'E203', '换一个名字，或删掉重复的 常量 声明'],
    ['在 尝试 里', 'W204', '放在 尝试 里跑没问题；要是不打算捕获，就把实参个数改对'],
    ['需要', 'E204', '按函数或内置的签名传参，个数和顺序都要对上'],
    ['不支持', 'E205', '换一种写法，或查 语法手册 里的等价内置'],
    ['除数为 0', 'E301', '除法之前先判断除数不为 0'],
    ['没有给它赋过值', 'E302', '拼写检查；要么先赋值，要么 引用 定义它的文件'],
    ['除数不能为 0', 'E301', '除法之前先判断除数不为 0'],
    ['从来没有被用到', 'W101', '删掉这个变量，或者把它真正用起来'],
    ['给全局变量', 'W102', '函数里要放结果就换个名字；汉言的赋值会直接改掉函数外的同名变量'],
    ['自赋值', 'W103', '右边是不是想写别的名字？x = x 什么都不会改变'],
    ['条件写成了常量', 'W104', '这一段条件恒真或恒假，多半是笔误'],
    ['永远执行不到', 'W105', '删掉这一行，或者把 返回 挪到后面'],
    ['循环变量', 'W106', '循环变量由 遍历 自己维护，别在循环体里改它'],
    ['形参', 'W108', '参数没用到就删掉；如果是要留着占位，把名字改成以 _ 开头'],
    ['未知的内置', 'E205', '这个内置函数还没有移植到网页版，见「能力表」'],
    ['超出安全范围', 'E207', '整数超过 ±2^53-1，请改用小数或拆小算式'],
  ];

  function 诊断代号(消息) {
    for (const [键, 码] of 诊断表) if (消息.indexOf(键) >= 0) return 码;
    return 'E999';
  }
  function 诊断改法(码) {
    for (const [, c, 法] of 诊断表) if (c === 码) return 法;
    return '对照 语法手册 检查这一行';
  }
  function 诊断人话(消息) {
    if (消息 === '这里不能出现 “换行”') return '这一行还没写完：行尾还缺一个值';
    if (消息 === '代码还没有写完') return '文件在语句中间就结束了：把没有写完的块补上';
    return 消息;
  }

  /* --------------------------------------------------------------------------
   * 二、十进制小数（对应 Python decimal，28 位有效数字）
   * ------------------------------------------------------------------------ */
  const 十 = 10n;
  function 十的(n) { return 十 ** BigInt(n); }
  function 位数(c) { return c === 0n ? 1 : c.toString().length; }

  class 小数 {
    // 值 = 符号 × 系数 × 10^指数 ；系数非负，末尾零已剥掉
    constructor(符号, 系数, 指数) {
      this.符号 = 符号 < 0 ? -1 : 1;
      this.系数 = 系数 < 0n ? -系数 : 系数;
      this.指数 = 指数 | 0;
      this.规整();
    }
    规整() {
      if (this.系数 === 0n) { this.符号 = 1; this.指数 = 0; return; }
      while (this.系数 % 十 === 0n) { this.系数 /= 十; this.指数 += 1; }
    }
    是零() { return this.系数 === 0n; }
    是整() { return this.是零() || this.指数 >= 0; }

    static 从整数(n) {
      const b = typeof n === 'bigint' ? n : BigInt(Math.trunc(n));
      return new 小数(b < 0n ? -1 : 1, b < 0n ? -b : b, 0);
    }
    static 从文本(s) {
      s = String(s).trim();
      const m = /^([+-]?)(\d*)(?:\.(\d*))?(?:[eE]([+-]?\d+))?$/.exec(s);
      if (!m || (m[2] === '' && (m[3] === undefined || m[3] === ''))) {
        throw new Error('不是合法的小数：' + s);
      }
      const 符 = m[1] === '-' ? -1 : 1;
      const 整部 = m[2] || '';
      const 分部 = m[3] || '';
      const 指 = m[4] ? parseInt(m[4], 10) : 0;
      let c = BigInt((整部 + 分部) || '0');
      let e = 指 - 分部.length;
      return 舍入到有效位(new 小数(符, c, e), 28);
    }
    复制() { return new 小数(this.符号, this.系数, this.指数); }

    加(b) { return 加减(this, b, 1); }
    减(b) { return 加减(this, b, -1); }
    乘(b) {
      const s = this.符号 * b.符号;
      return 舍入到有效位(new 小数(s, this.系数 * b.系数, this.指数 + b.指数), 28);
    }
    除(b) {
      if (b.系数 === 0n) throw new Error('除数不能为 0');
      const 补位 = 40;
      const N = this.系数 * 十的(补位);
      const Q = N / b.系数;
      return 舍入到有效位(new 小数(this.符号 * b.符号, Q, this.指数 - b.指数 - 补位), 28);
    }
    取余(b) {
      // Python Decimal 的 % ：结果的符号跟被除数，按「向零截断」的商算
      if (b.系数 === 0n) throw new Error('取余的除数不能为 0');
      const q = this.除(b);
      // 商向零截断成整数
      let qi;
      if (q.指数 >= 0) qi = q.系数 * 十的(q.指数);
      else qi = q.系数 / 十的(-q.指数);
      const qd = new 小数(q.符号, qi, 0);
      return this.减(qd.乘(b));
    }
    取负() { return new 小数(-this.符号, this.系数, this.指数); }
    绝对值() { return new 小数(1, this.系数, this.指数); }

    比(b) {
      const e = Math.min(this.指数, b.指数);
      const a = BigInt(this.符号) * this.系数 * 十的(this.指数 - e);
      const c = BigInt(b.符号) * b.系数 * 十的(b.指数 - e);
      return a < c ? -1 : (a > c ? 1 : 0);
    }
    等于(b) { return this.比(b) === 0; }

    量化(小数位, 模式) {
      // 量化到 10^-小数位；模式 '半上'（ROUND_HALF_UP）或 '半偶'（默认）
      const 目标指数 = -小数位;
      if (this.指数 >= 目标指数) {
        return 舍入到有效位(new 小数(this.符号, this.系数 * 十的(this.指数 - 目标指数), 目标指数), 28);
      }
      const k = 目标指数 - this.指数;
      const 除数 = 十的(k);
      let q = this.系数 / 除数;
      const r = this.系数 % 除数;
      const 半 = 除数 / 2n;
      if (模式 === '半上') {
        if (r >= 半) q += 1n;
      } else {
        if (r > 半 || (r === 半 && (q % 2n === 1n))) q += 1n;
      }
      return new 小数(this.符号, q, 目标指数);
    }

    文本() { return this.平铺(); }
    平铺() {
      if (this.系数 === 0n) return '0';
      const d = this.系数.toString();
      const 符 = this.符号 < 0 ? '-' : '';
      if (this.指数 >= 0) return 符 + d + '0'.repeat(this.指数);
      const 点 = d.length + this.指数;
      if (点 > 0) return 符 + d.slice(0, 点) + '.' + d.slice(点);
      return 符 + '0.' + '0'.repeat(-点) + d;
    }
  }

  function 舍入到有效位(x, 位) {
    if (x.系数 === 0n) return x;
    let d = 位数(x.系数);
    if (d <= 位) return x;
    const 丢 = d - 位;
    const 除数 = 十的(丢);
    let q = x.系数 / 除数;
    const r = x.系数 % 除数;
    const 半 = 除数 / 2n;
    if (r > 半 || (r === 半 && q % 2n === 1n)) q += 1n;
    return new 小数(x.符号, q, x.指数 + 丢);
  }

  function 加减(a, b, 号) {
    if (a.系数 === 0n) return 号 > 0 ? b : b.取负();
    if (b.系数 === 0n) return a;
    const e = Math.min(a.指数, b.指数);
    const av = BigInt(a.符号) * a.系数 * 十的(a.指数 - e);
    const bv = BigInt(b.符号) * b.系数 * 十的(b.指数 - e) * BigInt(号);
    return 舍入到有效位(new 小数(av + bv < 0n ? -1 : 1, (av + bv) < 0n ? -(av + bv) : (av + bv), e), 28);
  }

  /* --------------------------------------------------------------------------
   * 三、词法（照抄 hanyan.py 的 Lexer）
   * ------------------------------------------------------------------------ */
  const 关键字 = new Set([
    '如果', '否则如果', '否则',
    '当', '重复', '遍历', '在', '从', '到', '步长',
    '函数', '返回', '跳出', '继续', '常量', '只读',
    '尝试', '捕获', '引用',
    '真', '假', '空',
    '且', '或', '非',
    '等于', '不等于', '大于', '小于', '大于等于', '小于等于',
  ]);
  const 运算符词 = new Set(['且', '或', '非', '等于', '不等于', '大于', '小于', '大于等于', '小于等于']);
  const 整词 = new Set(['位或']);
  const 关键字按长 = Array.from(关键字).sort((a, b) => b.length - a.length);
  const 全角 = {
    '，': ',', '；': ';', '：': ':', '（': '(', '）': ')',
    '【': '[', '】': ']', '。': ';', '、': ',', '！': '!',
  };
  const 符号集 = new Set('+-*/%=<>!()[[]{},.:;…'.split(''));
  const 转义表 = { n: '\n', t: '\t', r: '\r', '\\': '\\', '"': '"', "'": "'", '0': '\0', '{': '{', '}': '}' };

  const 是字母 = (ch) => /[\p{L}\p{Nl}]/u.test(ch);
  const 是数字 = (ch) => ch >= '0' && ch <= '9';
  const 是字母数字 = (ch) => /[\p{L}\p{Nl}\p{Nd}\p{No}]/u.test(ch) || ch === '_';

  class 词法器 {
    constructor(源, 文件名) {
      if (源.charCodeAt(0) === 0xfeff) 源 = 源.slice(1);
      this.源 = 源.replace(/\r\n/g, '\n').replace(/\r/g, '\n');
      this.文件名 = 文件名 || '<汉言源码>';
      this.i = 0;
      this.行 = 1;
      this.列 = 1;
      this.缩进栈 = [0];
      this.括号深 = 0;
      this.行首 = true;
    }

    取() {
      const ch = this.源[this.i];
      this.i += 1;
      if (ch === '\n') { this.行 += 1; this.列 = 1; } else { this.列 += 1; }
      return ch;
    }
    看(k = 0) { const j = this.i + k; return j < this.源.length ? this.源[j] : ''; }

    处理缩进(令) {
      const 起行 = this.行;
      let 宽 = 0;
      while (this.i < this.源.length) {
        const ch = this.源[this.i];
        if (ch === ' ') { 宽 += 1; this.取(); }
        else if (ch === '\t') { 宽 += 4; this.取(); }
        else break;
      }
      if (this.i >= this.源.length) return '内容';
      const ch = this.源[this.i];
      if (ch === '\n') { this.取(); return '跳过'; }
      if (ch === '#' || this.源.startsWith('//', this.i)) {
        while (this.i < this.源.length && this.源[this.i] !== '\n') this.取();
        return '跳过';
      }
      const 顶 = this.缩进栈[this.缩进栈.length - 1];
      if (宽 > 顶) {
        this.缩进栈.push(宽);
        令.push({ kind: 'INDENT', value: 宽, line: 起行, col: 1 });
      } else if (宽 < 顶) {
        while (宽 < this.缩进栈[this.缩进栈.length - 1]) {
          this.缩进栈.pop();
          令.push({ kind: 'DEDENT', value: 宽, line: 起行, col: 1 });
        }
        if (宽 !== this.缩进栈[this.缩进栈.length - 1]) {
          throw 语法错(`缩进不匹配：这一行缩进 ${宽} 个空格，与上面任何一级都对不上`, 起行, 1);
        }
      }
      return '内容';
    }

    读文本(引号) {
      const 行 = this.行, 列 = this.列;
      this.取();
      const 收尾 = { '「': '」', '“': '”', '"': '"', "'": "'" }[引号];
      const 段 = [];
      let 缓冲 = '';
      const 落 = () => { if (缓冲) { 段.push(['text', 缓冲]); 缓冲 = ''; } };

      for (;;) {
        if (this.i >= this.源.length) throw 词法错('文本缺少收尾的引号', 行, 列);
        const ch = this.源[this.i];
        if (ch === '\n') throw 词法错('文本不能跨行书写（缺少收尾的引号）', 行, 列);
        if (ch === '\\') {
          this.取();
          if (this.i >= this.源.length) throw 词法错('转义符号后面没有字符', this.行, this.列);
          const 逃 = this.取();
          缓冲 += (逃 in 转义表 ? 转义表[逃] : 逃);
          continue;
        }
        if (ch === 收尾) { this.取(); break; }
        if (ch === '{') {
          if (this.看(1) === '{') { this.取(); this.取(); 缓冲 += '{'; continue; }
          落();
          this.取();
          let 深 = 1;
          let src = '';
          while (深 > 0) {
            if (this.i >= this.源.length) throw 词法错('文本里的 “{” 没有配对的 “}”', 行, 列);
            const c = this.源[this.i];
            if (c === '\n') throw 词法错('文本里的插值不能跨行', 行, 列);
            if (c === '\\' && ['"', "'", '\\'].indexOf(this.看(1)) >= 0) { this.取(); src += this.取(); continue; }
            if (c === '{') 深 += 1;
            else if (c === '}') { 深 -= 1; if (深 === 0) { this.取(); break; } }
            src += this.取();
          }
          段.push(['expr', src]);
          continue;
        }
        if (ch === '}' && this.看(1) === '}') { this.取(); this.取(); 缓冲 += '}'; continue; }
        缓冲 += this.取();
      }
      落();
      if (段.length === 0) 段.push(['text', '']);
      return { kind: 'STR', value: 段, line: 行, col: 列 };
    }

    读数字() {
      const 行 = this.行, 列 = this.列;
      const 起 = this.i;
      while (this.i < this.源.length && 是数字(this.源[this.i])) this.取();
      let 有小数 = false;
      if (this.看() === '.' && 是数字(this.看(1))) {
        有小数 = true;
        this.取();
        while (this.i < this.源.length && 是数字(this.源[this.i])) this.取();
      }
      const 文 = this.源.slice(起, this.i);
      return { kind: 'NUM', value: 有小数 ? 小数.从文本(文) : Number(文), line: 行, col: 列 };
    }

    关键字边界(文, 位, kw) {
      const 末 = 位 + kw.length;
      if (末 >= 文.length) return true;
      const ch = 文[末];
      return 是数字(ch) || ch.charCodeAt(0) < 128;
    }

    切词(文) {
      if (整词.has(文)) return null;
      const 片 = [];
      const n = 文.length;
      const 匹配 = (at) => {
        for (const k of 关键字按长) {
          if (文.startsWith(k, at) && this.关键字边界(文, at, k)) return k;
        }
        return null;
      };
      let pos = 0;
      while (pos < n) {
        const kw = 匹配(pos);
        if (kw) { 片.push(['KW', kw]); pos += kw.length; }
        else {
          let j = pos + 1;
          while (j < n && 匹配(j) === null) j += 1;
          片.push(['NAME', 文.slice(pos, j)]);
          pos = j;
        }
      }
      if (片.length < 2) return null;
      const kws = 片.filter((p) => p[0] === 'KW').map((p) => p[1]);
      const 有数字 = /[0-9]/.test(文);
      if (kws.length >= 2 && (有数字 || kws.length >= 3)) return 片;
      if (kws.length === 1 && 运算符词.has(kws[0])) return 片;
      return null;
    }

    读词() {
      const 行 = this.行, 列 = this.列;
      const 起 = this.i;
      while (this.i < this.源.length && 是字母数字(this.源[this.i])) this.取();
      const 文 = this.源.slice(起, this.i);
      if (关键字.has(文)) return [{ kind: 'KW', value: 文, line: 行, col: 列 }];
      const 片 = this.切词(文);
      if (片 === null) return [{ kind: 'NAME', value: 文, line: 行, col: 列 }];
      const out = [];
      for (const [类, piece] of 片) {
        if (类 === 'KW') out.push({ kind: 'KW', value: piece, line: 行, col: 列 });
        else if (piece && 是数字(piece[0])) {
          const 纯整 = /^[0-9]+$/.test(piece);
          const 纯小 = /^[0-9]*\.[0-9]+$/.test(piece) || /^[0-9]+\.[0-9]*$/.test(piece);
          if (纯整) out.push({ kind: 'NUM', value: Number(piece), line: 行, col: 列 });
          else if (纯小) out.push({ kind: 'NUM', value: 小数.从文本(piece), line: 行, col: 列 });
          else out.push({ kind: 'NAME', value: piece, line: 行, col: 列 });
        } else out.push({ kind: 'NAME', value: piece, line: 行, col: 列 });
      }
      return out;
    }

    记号化() {
      const 令 = [];
      const n = this.源.length;
      while (this.i < n) {
        if (this.行首) {
          const r = this.处理缩进(令);
          if (r === '跳过') continue;
          this.行首 = false;
          continue;
        }
        const ch = this.源[this.i];
        if (ch === ' ' || ch === '\t' || ch === '\v' || ch === '\f') { this.取(); continue; }
        if (ch === '\n') {
          this.取();
          if (this.括号深 === 0) {
            令.push({ kind: 'NL', value: '\n', line: this.行 - 1, col: this.列 });
            this.行首 = true;
          }
          continue;
        }
        if (ch === '#') { while (this.i < n && this.源[this.i] !== '\n') this.取(); continue; }
        if (this.源.startsWith('//', this.i)) { while (this.i < n && this.源[this.i] !== '\n') this.取(); continue; }
        if (ch === '"' || ch === "'" || ch === '「' || ch === '“') { 令.push(this.读文本(ch)); continue; }
        if (是数字(ch)) { 令.push(this.读数字()); continue; }
        if (是字母(ch) || ch === '_') { for (const t of this.读词()) 令.push(t); continue; }
        const 双 = this.源.slice(this.i, this.i + 2);
        if (双 === '==' || 双 === '!=' || 双 === '<=' || 双 === '>=' || 双 === '&&' || 双 === '||') {
          令.push({ kind: 'OP', value: 双, line: this.行, col: this.列 });
          this.取(); this.取();
          continue;
        }
        const op = 全角[ch] || ch;
        if (符号集.has(op)) {
          if (op === '(' || op === '[' || op === '{') this.括号深 += 1;
          else if (op === ')' || op === ']' || op === '}') this.括号深 = Math.max(0, this.括号深 - 1);
          令.push({ kind: 'OP', value: op, line: this.行, col: this.列 });
          this.取();
          continue;
        }
        throw 词法错(`无法识别的字符 “${ch}”`, this.行, this.列);
      }
      while (this.缩进栈.length > 1) {
        this.缩进栈.pop();
        令.push({ kind: 'DEDENT', value: 0, line: this.行, col: this.列 });
      }
      令.push({ kind: 'EOF', value: null, line: this.行, col: this.列 });
      return 令;
    }
  }

  function 词法分析(源, 文件名) { return new 词法器(源, 文件名).记号化(); }
  const 东亚宽表文 = "0,31,0,127,159,0,173,173,0,768,879,0,1155,1161,0,1425,1469,0,1471,1471,0,1473,1474,0,1476,1477,0,1479,1479,0,1536,1541,0,1552,1562,0,1564,1564,0,1611,1631,0,1648,1648,0,1750,1757,0,1759,1764,0,1767,1768,0,1770,1773,0,1807,1807,0,1809,1809,0,1840,1866,0,1958,1968,0,2027,2035,0,2045,2045,0,2070,2073,0,2075,2083,0,2085,2087,0,2089,2093,0,2137,2139,0,2192,2193,0,2200,2207,0,2250,2306,0,2362,2362,0,2364,2364,0,2369,2376,0,2381,2381,0,2385,2391,0,2402,2403,0,2433,2433,0,2492,2492,0,2497,2500,0,2509,2509,0,2530,2531,0,2558,2558,0,2561,2562,0,2620,2620,0,2625,2626,0,2631,2632,0,2635,2637,0,2641,2641,0,2672,2673,0,2677,2677,0,2689,2690,0,2748,2748,0,2753,2757,0,2759,2760,0,2765,2765,0,2786,2787,0,2810,2815,0,2817,2817,0,2876,2876,0,2879,2879,0,2881,2884,0,2893,2893,0,2901,2902,0,2914,2915,0,2946,2946,0,3008,3008,0,3021,3021,0,3072,3072,0,3076,3076,0,3132,3132,0,3134,3136,0,3142,3144,0,3146,3149,0,3157,3158,0,3170,3171,0,3201,3201,0,3260,3260,0,3263,3263,0,3270,3270,0,3276,3277,0,3298,3299,0,3328,3329,0,3387,3388,0,3393,3396,0,3405,3405,0,3426,3427,0,3457,3457,0,3530,3530,0,3538,3540,0,3542,3542,0,3633,3633,0,3636,3642,0,3655,3662,0,3761,3761,0,3764,3772,0,3784,3790,0,3864,3865,0,3893,3893,0,3895,3895,0,3897,3897,0,3953,3966,0,3968,3972,0,3974,3975,0,3981,3991,0,3993,4028,0,4038,4038,0,4141,4144,0,4146,4151,0,4153,4154,0,4157,4158,0,4184,4185,0,4190,4192,0,4209,4212,0,4226,4226,0,4229,4230,0,4237,4237,0,4253,4253,0,4352,4447,2,4957,4959,0,5906,5908,0,5938,5939,0,5970,5971,0,6002,6003,0,6068,6069,0,6071,6077,0,6086,6086,0,6089,6099,0,6109,6109,0,6155,6159,0,6277,6278,0,6313,6313,0,6432,6434,0,6439,6440,0,6450,6450,0,6457,6459,0,6679,6680,0,6683,6683,0,6742,6742,0,6744,6750,0,6752,6752,0,6754,6754,0,6757,6764,0,6771,6780,0,6783,6783,0,6832,6862,0,6912,6915,0,6964,6964,0,6966,6970,0,6972,6972,0,6978,6978,0,7019,7027,0,7040,7041,0,7074,7077,0,7080,7081,0,7083,7085,0,7142,7142,0,7144,7145,0,7149,7149,0,7151,7153,0,7212,7219,0,7222,7223,0,7376,7378,0,7380,7392,0,7394,7400,0,7405,7405,0,7412,7412,0,7416,7417,0,7616,7679,0,8203,8207,0,8232,8238,0,8288,8292,0,8294,8303,0,8400,8432,0,8986,8987,2,9001,9002,2,9193,9196,2,9200,9200,2,9203,9203,2,9725,9726,2,9748,9749,2,9800,9811,2,9855,9855,2,9875,9875,2,9889,9889,2,9898,9899,2,9917,9918,2,9924,9925,2,9934,9934,2,9940,9940,2,9962,9962,2,9970,9971,2,9973,9973,2,9978,9978,2,9981,9981,2,9989,9989,2,9994,9995,2,10024,10024,2,10060,10060,2,10062,10062,2,10067,10069,2,10071,10071,2,10133,10135,2,10160,10160,2,10175,10175,2,11035,11036,2,11088,11088,2,11093,11093,2,11503,11505,0,11647,11647,0,11744,11775,0,11904,11929,2,11931,12019,2,12032,12245,2,12272,12283,2,12288,12329,2,12330,12333,0,12334,12350,2,12353,12438,2,12441,12442,0,12443,12543,2,12549,12591,2,12593,12686,2,12688,12771,2,12784,12830,2,12832,12871,2,12880,19903,2,19968,42124,2,42128,42182,2,42607,42610,0,42612,42621,0,42654,42655,0,42736,42737,0,43010,43010,0,43014,43014,0,43019,43019,0,43045,43046,0,43052,43052,0,43204,43205,0,43232,43249,0,43263,43263,0,43302,43309,0,43335,43345,0,43360,43388,2,43392,43394,0,43443,43443,0,43446,43449,0,43452,43453,0,43493,43493,0,43561,43566,0,43569,43570,0,43573,43574,0,43587,43587,0,43596,43596,0,43644,43644,0,43696,43696,0,43698,43700,0,43703,43704,0,43710,43711,0,43713,43713,0,43756,43757,0,43766,43766,0,44005,44005,0,44008,44008,0,44013,44013,0,44032,55203,2,63744,64255,2,64286,64286,0,65024,65039,0,65040,65049,2,65056,65071,0,65072,65106,2,65108,65126,2,65128,65131,2,65279,65279,0,65281,65376,2,65504,65510,2,65529,65531,0,66045,66045,0,66272,66272,0,66422,66426,0,68097,68099,0,68101,68102,0,68108,68111,0,68152,68154,0,68159,68159,0,68325,68326,0,68900,68903,0,69291,69292,0,69373,69375,0,69446,69456,0,69506,69509,0,69633,69633,0,69688,69702,0,69744,69744,0,69747,69748,0,69759,69761,0,69811,69814,0,69817,69818,0,69821,69821,0,69826,69826,0,69837,69837,0,69888,69890,0,69927,69931,0,69933,69940,0,70003,70003,0,70016,70017,0,70070,70078,0,70089,70092,0,70095,70095,0,70191,70193,0,70196,70196,0,70198,70199,0,70206,70206,0,70209,70209,0,70367,70367,0,70371,70378,0,70400,70401,0,70459,70460,0,70464,70464,0,70502,70508,0,70512,70516,0,70712,70719,0,70722,70724,0,70726,70726,0,70750,70750,0,70835,70840,0,70842,70842,0,70847,70848,0,70850,70851,0,71090,71093,0,71100,71101,0,71103,71104,0,71132,71133,0,71219,71226,0,71229,71229,0,71231,71232,0,71339,71339,0,71341,71341,0,71344,71349,0,71351,71351,0,71453,71455,0,71458,71461,0,71463,71467,0,71727,71735,0,71737,71738,0,71995,71996,0,71998,71998,0,72003,72003,0,72148,72151,0,72154,72155,0,72160,72160,0,72193,72202,0,72243,72248,0,72251,72254,0,72263,72263,0,72273,72278,0,72281,72283,0,72330,72342,0,72344,72345,0,72752,72758,0,72760,72765,0,72767,72767,0,72850,72871,0,72874,72880,0,72882,72883,0,72885,72886,0,73009,73014,0,73018,73018,0,73020,73021,0,73023,73029,0,73031,73031,0,73104,73105,0,73109,73109,0,73111,73111,0,73459,73460,0,73472,73473,0,73526,73530,0,73536,73536,0,73538,73538,0,78896,78912,0,78919,78933,0,92912,92916,0,92976,92982,0,94031,94031,0,94095,94098,0,94176,94179,2,94180,94180,0,94192,94193,2,94208,100343,2,100352,101589,2,101632,101640,2,110576,110579,2,110581,110587,2,110589,110590,2,110592,110882,2,110898,110898,2,110928,110930,2,110933,110933,2,110948,110951,2,110960,111355,2,113821,113822,0,113824,113827,0,118528,118573,0,118576,118598,0,119143,119145,0,119155,119170,0,119173,119179,0,119210,119213,0,119362,119364,0,121344,121398,0,121403,121452,0,121461,121461,0,121476,121476,0,121499,121503,0,121505,121519,0,122880,122886,0,122888,122904,0,122907,122913,0,122915,122916,0,122918,122922,0,123023,123023,0,123184,123190,0,123566,123566,0,123628,123631,0,124140,124143,0,125136,125142,0,125252,125258,0,126980,126980,2,127183,127183,2,127374,127374,2,127377,127386,2,127488,127490,2,127504,127547,2,127552,127560,2,127568,127569,2,127584,127589,2,127744,127776,2,127789,127797,2,127799,127868,2,127870,127891,2,127904,127946,2,127951,127955,2,127968,127984,2,127988,127988,2,127992,128062,2,128064,128064,2,128066,128252,2,128255,128317,2,128331,128334,2,128336,128359,2,128378,128378,2,128405,128406,2,128420,128420,2,128507,128591,2,128640,128709,2,128716,128716,2,128720,128722,2,128725,128727,2,128732,128735,2,128747,128748,2,128756,128764,2,128992,129003,2,129008,129008,2,129292,129338,2,129340,129349,2,129351,129535,2,129648,129660,2,129664,129672,2,129680,129725,2,129727,129733,2,129742,129755,2,129760,129768,2,129776,129784,2,131072,196605,2,196608,262141,2,917505,917505,0,917536,917631,0,917760,917999,0";

  /* --------------------------------------------------------------------------
   * 四、语法分析（照抄 hanyan.py 的 Parser，语法树用普通对象表示）
   * ------------------------------------------------------------------------ */
  const 节点 = (t, 行, 其余) => Object.assign({ t, line: 行 }, 其余 || {});

  class 语法分析器 {
    constructor(令, 文件名) {
      this.令 = 令;
      this.pos = 0;
      this.文件名 = 文件名 || '<汉言源码>';
    }

    看(k = 0) {
      const i = this.pos + k;
      return i < this.令.length ? this.令[i] : this.令[this.令.length - 1];
    }
    前进() { return this.令[this.pos++]; }
    到头() { return this.看().kind === 'EOF'; }
    是类(kind) { return this.看().kind === kind; }
    是字(...词) { const t = this.看(); return t.kind === 'KW' && 词.indexOf(t.value) >= 0; }
    是符(...符) { const t = this.看(); return t.kind === 'OP' && 符.indexOf(t.value) >= 0; }

    要字(词) {
      const t = this.看();
      if (t.kind === 'KW' && t.value === 词) { this.前进(); return t; }
      throw 语法错(`这里应该是 “${词}”，却是 “${this.描述(t)}”`, t.line, t.col, t.kind === 'EOF');
    }
    要符(op, 提示) {
      const t = this.看();
      if (t.kind === 'OP' && t.value === op) { this.前进(); return t; }
      let m = `这里缺少 “${op}”`;
      if (提示) m += `（${提示}）`;
      throw 语法错(m, t.line, t.col, t.kind === 'EOF');
    }
    描述(t) {
      if (t.kind === 'EOF') return '文件结尾';
      if (t.kind === 'NL') return '换行';
      if (t.kind === 'INDENT') return '缩进';
      if (t.kind === 'DEDENT') return '减少缩进';
      if (t.kind === 'NUM') return String(t.value);
      if (t.kind === 'STR') return '文本';
      return String(t.value);
    }
    跳过空行() { while (this.看().kind === 'NL') this.pos += 1; }
    跳过分隔() {
      for (;;) {
        const t = this.看();
        if (t.kind === 'NL' || (t.kind === 'OP' && t.value === ';')) { this.pos += 1; continue; }
        break;
      }
    }
    可选冒号() { if (this.是符(':')) this.前进(); }
    要求行尾() {
      const t = this.看();
      if (t.kind === 'NL' || t.kind === 'EOF' || t.kind === 'DEDENT') return;
      if (t.kind === 'OP' && t.value === ';') { this.pos += 1; return; }
      throw 语法错('一句代码要写在单独的一行里（或用 “;” 分隔）', t.line, t.col);
    }

    解析程序() {
      const 语句们 = [];
      this.跳过空行();
      while (!this.到头()) {
        if (this.是类('INDENT')) {
          const t = this.看();
          throw 语法错('这一行多缩进了：它上面没有需要缩进的语句', t.line, t.col);
        }
        语句们.push(this.解析语句());
        this.跳过分隔();
      }
      const prog = 节点('Program', 1, { statements: 语句们 });
      常量检查域(prog.statements, null);
      只读检查程序(prog.statements, null);
      return prog;
    }

    解析块(名) {
      this.跳过空行();
      if (!this.是类('INDENT')) {
        const t = this.看();
        throw 语法错(`${名}要缩进：下一行开头加 4 个空格`, t.line, t.col, t.kind === 'EOF');
      }
      this.pos += 1;
      const 语句们 = [];
      this.跳过空行();
      while (!this.是类('DEDENT')) {
        if (this.到头()) throw 语法错(`${名}没有正常结束`, this.看().line, this.看().col, true);
        if (this.是类('INDENT')) {
          const t = this.看();
          throw 语法错('这里多了一层缩进，缩进要和同一块里的其他语句对齐', t.line, t.col);
        }
        语句们.push(this.解析语句());
        this.跳过分隔();
      }
      this.pos += 1;
      return 节点('Block', 语句们.length ? 语句们[0].line : 0, { statements: 语句们 });
    }

    解析语句() {
      const t = this.看();
      if (t.kind === 'KW') {
        const v = t.value;
        if (v === '如果') return this.解析如果();
        if (v === '当') return this.解析当();
        if (v === '重复') return this.解析重复();
        if (v === '遍历') return this.解析遍历();
        if (v === '函数') return this.解析函数();
        if (v === '返回') return this.解析返回();
        if (v === '跳出') { this.前进(); return 节点('Break', t.line); }
        if (v === '继续') { this.前进(); return 节点('Continue', t.line); }
        if (v === '尝试') return this.解析尝试();
        if (v === '引用') return this.解析引用();
        if (v === '常量') return this.解析常量();
        if (v === '否则' || v === '否则如果' || v === '捕获') {
          throw 语法错(`这里多了一个 “${v}”，它没有配对的语句`, t.line, t.col);
        }
      }
      if (t.kind === 'NAME' && t.value === '设') throw 语法错('v0.2 已经去掉 “设”，直接写 “名字 = 值” 即可', t.line, t.col);
      if (t.kind === 'NAME' && t.value === '结束') throw 语法错('v0.2 用缩进表示语句块，不再需要 “结束”', t.line, t.col);

      const expr = this.解析表达式();
      if (this.是符('=')) {
        const eq = this.前进();
        if (['Ident', 'Index', 'Attr'].indexOf(expr.t) < 0) {
          throw 语法错('等号左边必须是变量、列表元素或字典的键', eq.line, eq.col);
        }
        return 节点('Assign', eq.line, { target: expr, expr: this.解析表达式(), isConst: false });
      }
      if ((expr.t === 'Ident' || expr.t === 'Attr') && this.能开始表达式(this.看())) {
        const 行 = expr.line || t.line;
        const 实参 = [this.解析表达式()];
        while (this.是符(',')) {
          this.前进();
          if (!this.能开始表达式(this.看())) break;
          实参.push(this.解析表达式());
        }
        return 节点('ExprStmt', 行, { expr: 节点('Call', 行, { callee: expr, args: 实参 }) });
      }
      return 节点('ExprStmt', expr.line || t.line, { expr });
    }

    能开始表达式(t) {
      if (t.kind === 'NUM' || t.kind === 'STR' || t.kind === 'NAME') return true;
      if (t.kind === 'OP' && ['(', '[', '{', '-', '!'].indexOf(t.value) >= 0) return true;
      if (t.kind === 'KW' && ['真', '假', '空', '非'].indexOf(t.value) >= 0) return true;
      return false;
    }

    解析常量() {
      this.前进();
      const nt = this.看();
      if (nt.kind !== 'NAME') throw 语法错(`“常量”后面要跟常量名，却是 “${this.描述(nt)}”`, nt.line, nt.col);
      this.前进();
      if (!this.是符('=')) throw 语法错('常量要写成 “常量 名 = 值”', nt.line, nt.col);
      this.前进();
      return 节点('Assign', nt.line, {
        target: 节点('Ident', nt.line, { name: nt.value }),
        expr: this.解析表达式(),
        isConst: true,
      });
    }

    解析如果() {
      const t = this.前进();
      const 条件 = this.解析表达式();
      this.可选冒号();
      const 分支 = [[条件, this.解析块('“如果”后面的语句块')]];
      let 否则 = null;
      while (this.是字('否则如果')) {
        this.前进();
        const c = this.解析表达式();
        this.可选冒号();
        分支.push([c, this.解析块('“否则如果”后面的语句块')]);
      }
      if (this.是字('否则')) {
        this.前进();
        this.可选冒号();
        否则 = this.解析块('“否则”后面的语句块');
      }
      return 节点('If', t.line, { branches: 分支, orelse: 否则 });
    }

    解析当() {
      const t = this.前进();
      const 条件 = this.解析表达式();
      this.可选冒号();
      return 节点('While', t.line, { cond: 条件, body: this.解析块('“当”循环的语句块') });
    }

    解析重复() {
      const t = this.前进();
      const 次数 = this.解析表达式();
      this.可选冒号();
      return 节点('Repeat', t.line, { count: 次数, body: this.解析块('“重复”的语句块') });
    }

    解析遍历() {
      const t = this.前进();
      const 名 = this.看();
      if (名.kind !== 'NAME') throw 语法错(`“遍历”后面要跟循环变量名，却是 “${this.描述(名)}”`, 名.line, 名.col);
      this.前进();
      if (this.是字('在')) {
        this.前进();
        const it = this.解析表达式();
        this.可选冒号();
        return 节点('ForIn', t.line, { name: 名.value, iterable: it, body: this.解析块('“遍历 … 在 …”的语句块') });
      }
      if (this.是字('从')) {
        this.前进();
        const 起 = this.解析表达式();
        if (!this.是字('到')) {
          const nt = this.看();
          throw 语法错('“从”的起点后面要用 “到” 连接终点', nt.line, nt.col);
        }
        this.前进();
        const 终 = this.解析表达式();
        let 步 = 节点('Literal', t.line, { value: 1 });
        if (this.是字('步长')) { this.前进(); 步 = this.解析表达式(); }
        this.可选冒号();
        return 节点('ForRange', t.line, {
          name: 名.value, start: 起, end: 终, step: 步,
          body: this.解析块('“遍历 … 从 … 到 …”的语句块'),
        });
      }
      throw 语法错('“遍历”后面要用 “在 …” 或 “从 … 到 …”', t.line, t.col);
    }

    解析函数() {
      const t = this.前进();
      const 名 = this.看();
      if (名.kind !== 'NAME') throw 语法错(`“函数”后面要跟函数名，却是 “${this.描述(名)}”`, 名.line, 名.col);
      this.前进();
      const 参数 = [];
      const 只读 = [];
      let 变参 = null;
      if (this.是符('(')) {
        this.前进();
        if (!this.是符(')')) {
          for (;;) {
            let ro = false;
            if (this.看().kind === 'KW' && this.看().value === '只读') { this.前进(); ro = true; }
            const p = this.看();
            if (p.kind !== 'NAME') throw 语法错('参数必须写成变量名', p.line, p.col);
            this.前进();
            参数.push(p.value);
            if (ro) 只读.push(p.value);
            if (this.是符('…')) {
              const t2 = this.前进();
              变参 = p.value;
              if (this.是符(',')) throw 语法错('可变参数只能放在参数列表的最后', t2.line, t2.col);
              break;
            }
            if (this.是符(',')) { this.前进(); continue; }
            break;
          }
        }
        this.要符(')', '参数列表要用 “)” 收尾');
      }
      this.可选冒号();
      const body = this.解析块(`函数 “${名.value}” 的语句块`);
      return 节点('FuncDecl', t.line, {
        name: 名.value, params: 参数, body, readonly: 只读, vararg: 变参,
      });
    }

    解析返回() {
      const t = this.前进();
      const nxt = this.看();
      if (nxt.kind === 'NL' || nxt.kind === 'EOF' || nxt.kind === 'DEDENT'
        || (nxt.kind === 'OP' && nxt.value === ';')
        || (nxt.kind === 'KW' && ['否则', '否则如果', '捕获'].indexOf(nxt.value) >= 0)) {
        return 节点('Return', t.line, { expr: null });
      }
      return 节点('Return', t.line, { expr: this.解析表达式() });
    }

    解析尝试() {
      const t = this.前进();
      this.可选冒号();
      const body = this.解析块('“尝试”后面的语句块');
      let 捕获名 = '错误';
      let handler = 节点('Block', t.line, { statements: [] });
      if (this.是字('捕获')) {
        this.前进();
        const nt = this.看();
        if (nt.kind === 'NAME') { this.前进(); 捕获名 = nt.value; }
        this.可选冒号();
        handler = this.解析块('“捕获”后面的语句块');
      }
      return 节点('TryStmt', t.line, { catchName: 捕获名, body, handler });
    }

    解析引用() {
      const t = this.前进();
      const s = this.看();
      if (s.kind !== 'STR') throw 语法错('“引用”后面要跟文件路径，例如 引用 "工具.han"', s.line, s.col);
      this.前进();
      if (s.value.some(([k]) => k === 'expr')) throw 语法错('“引用”的路径不能包含插值', s.line, s.col);
      return 节点('ImportStmt', t.line, { path: s.value.map(([, x]) => x).join('') });
    }

    解析表达式() { return this.解析或(); }

    解析或() {
      let left = this.解析且();
      while (this.是字('或') || this.是符('||')) {
        const op = this.前进();
        left = 节点('Binary', op.line, { op: '或', left, right: this.解析且() });
      }
      return left;
    }
    解析且() {
      let left = this.解析非();
      while (this.是字('且') || this.是符('&&')) {
        const op = this.前进();
        left = 节点('Binary', op.line, { op: '且', left, right: this.解析非() });
      }
      return left;
    }
    解析非() {
      if (this.是字('非') || this.是符('!')) {
        const op = this.前进();
        return 节点('Unary', op.line, { op: '非', operand: this.解析非() });
      }
      return this.解析比较();
    }
    解析比较() {
      let left = this.解析加减();
      const 词表 = { 等于: '==', 不等于: '!=', 大于: '>', 小于: '<', 大于等于: '>=', 小于等于: '<=' };
      for (;;) {
        const t = this.看();
        let op = null;
        if (t.kind === 'KW' && 词表[t.value]) op = 词表[t.value];
        else if (t.kind === 'OP' && ['==', '!=', '<', '>', '<=', '>='].indexOf(t.value) >= 0) op = t.value;
        if (op === null) break;
        this.前进();
        left = 节点('Binary', t.line, { op, left, right: this.解析加减() });
      }
      return left;
    }
    解析加减() {
      let left = this.解析乘除();
      while (this.是符('+', '-')) {
        const op = this.前进();
        left = 节点('Binary', op.line, { op: op.value, left, right: this.解析乘除() });
      }
      return left;
    }
    解析乘除() {
      let left = this.解析一元();
      while (this.是符('*', '/', '%')) {
        const op = this.前进();
        left = 节点('Binary', op.line, { op: op.value, left, right: this.解析一元() });
      }
      return left;
    }
    解析一元() {
      if (this.是符('-')) {
        const op = this.前进();
        return 节点('Unary', op.line, { op: '-', operand: this.解析一元() });
      }
      return this.解析后缀();
    }
    解析后缀() {
      let expr = this.解析基本();
      for (;;) {
        if (this.是符('(')) {
          const op = this.前进();
          const 实参 = [];
          let 见过命名 = false;
          if (!this.是符(')')) {
            for (;;) {
              const 头 = this.看(), 次 = this.看(1);
              if ((头.kind === 'NAME' || 头.kind === 'KW') && 次.kind === 'OP' && 次.value === ':') {
                this.前进(); this.前进();
                实参.push(节点('NamedArg', 头.line, { name: 头.value, value: this.解析表达式() }));
                见过命名 = true;
              } else {
                if (见过命名) throw 语法错('位置实参不能写在关键字实参之后', 头.line, 头.col);
                实参.push(this.解析表达式());
              }
              if (this.是符(',')) {
                this.前进();
                if (this.是符(')')) break;
                continue;
              }
              break;
            }
          }
          this.要符(')', '函数调用的括号要用 “)” 收尾');
          expr = 节点('Call', op.line, { callee: expr, args: 实参 });
        } else if (this.是符('[')) {
          const op = this.前进();
          const idx = this.解析表达式();
          this.要符(']', '下标要用 “]” 收尾');
          expr = 节点('Index', op.line, { obj: expr, index: idx });
        } else if (this.是符('.')) {
          const op = this.前进();
          const key = this.看();
          if (key.kind !== 'NAME' && key.kind !== 'KW') throw 语法错('“.”后面要跟键名', key.line, key.col);
          this.前进();
          expr = 节点('Attr', op.line, { obj: expr, name: key.value });
        } else break;
      }
      return expr;
    }
    解析基本() {
      const t = this.看();
      if (t.kind === 'NUM') { this.前进(); return 节点('Literal', t.line, { value: t.value }); }
      if (t.kind === 'STR') { this.前进(); return this.构造文本(t); }
      if (t.kind === 'NAME') { this.前进(); return 节点('Ident', t.line, { name: t.value }); }
      if (t.kind === 'KW') {
        if (t.value === '真') { this.前进(); return 节点('Literal', t.line, { value: true }); }
        if (t.value === '假') { this.前进(); return 节点('Literal', t.line, { value: false }); }
        if (t.value === '空') { this.前进(); return 节点('Literal', t.line, { value: null }); }
      }
      if (this.是符('(')) {
        this.前进();
        const e = this.解析表达式();
        this.要符(')', '括号要用 “)” 收尾');
        return e;
      }
      if (this.是符('[')) {
        this.前进();
        const 项 = [];
        if (!this.是符(']')) {
          for (;;) {
            项.push(this.解析表达式());
            if (this.是符(',')) { this.前进(); if (this.是符(']')) break; continue; }
            break;
          }
        }
        this.要符(']', '列表要用 “]” 收尾');
        return 节点('ListLit', t.line, { items: 项 });
      }
      if (this.是符('{')) {
        this.前进();
        const 对 = [];
        if (!this.是符('}')) {
          for (;;) {
            const k = this.解析表达式();
            this.要符(':', '字典的键和值之间要用 “:” 分隔');
            const v = this.解析表达式();
            对.push([k, v]);
            if (this.是符(',')) { this.前进(); if (this.是符('}')) break; continue; }
            break;
          }
        }
        this.要符('}', '字典要用 “}” 收尾');
        return 节点('DictLit', t.line, { pairs: 对 });
      }
      if (t.kind === 'EOF') throw 语法错('代码还没有写完', t.line, t.col, true);
      throw 语法错(`这里不能出现 “${this.描述(t)}”`, t.line, t.col);
    }

    构造文本(tok) {
      const 段 = [];
      for (const [类, 文] of tok.value) {
        if (类 === 'text') { 段.push(文); continue; }
        const src = 文.trim();
        if (!src) throw 语法错('文本里的 {} 中间没有内容', tok.line, tok.col);
        try {
          段.push(解析片段(src));
        } catch (e) {
          throw 语法错(`文本插值里有错：${e.消息 || e.message}`, tok.line, tok.col);
        }
      }
      return 节点('InterpString', tok.line, { parts: 段 });
    }
  }

  function 解析片段(src) {
    const 令 = 词法分析(src, '<文本插值>');
    const p = new 语法分析器(令, '<文本插值>');
    const e = p.解析表达式();
    while (p.看().kind === 'NL') p.pos += 1;
    if (!p.到头()) throw 语法错('插值里只能写一个表达式', p.看().line, p.看().col);
    return e;
  }

  function 语法分析(源, 文件名) {
    return new 语法分析器(词法分析(源, 文件名), 文件名).解析程序();
  }

  /* --------------------------------------------------------------------------
   * 五、编译期检查：常量不许改、只读参数不许改（与 hanyan.py 同口径）
   * ------------------------------------------------------------------------ */
  function 常量子块(st) {
    if (st.t === 'If') {
      const out = st.branches.map(([, b]) => b);
      if (st.orelse) out.push(st.orelse);
      return out;
    }
    if (st.t === 'While' || st.t === 'Repeat' || st.t === 'ForIn' || st.t === 'ForRange') return [st.body];
    if (st.t === 'TryStmt') return [st.body, st.handler];
    return [];
  }

  function 收集常量(语句们, consts) {
    for (const st of 语句们) {
      if (st.t === 'FuncDecl') continue;
      if (st.t === 'Assign' && st.isConst && st.target.t === 'Ident') {
        if (consts.has(st.target.name)) throw 编译错(`常量 “${st.target.name}” 已经定义过`, st.line);
        consts.set(st.target.name, st.line);
      }
      for (const blk of 常量子块(st)) 收集常量(blk.statements, consts);
    }
  }

  function 在常量里(name, consts, outer) {
    if (consts.has(name)) return true;
    if (!outer) return false;
    return 在常量里(name, outer.常, outer.外);
  }

  function 检查常量体(语句们, consts, outer) {
    for (const st of 语句们) {
      if (st.t === 'Assign') {
        if (st.target.t === 'Ident' && !st.isConst && 在常量里(st.target.name, consts, outer)) {
          throw 编译错(`不能给常量 “${st.target.name}” 赋值`, st.line);
        }
        continue;
      }
      if (st.t === 'FuncDecl') { 常量检查域(st.body.statements, { 常: consts, 外: outer }); continue; }
      if ((st.t === 'ForIn' || st.t === 'ForRange') && 在常量里(st.name, consts, outer)) {
        throw 编译错(`不能给常量 “${st.name}” 赋值`, st.line);
      }
      for (const blk of 常量子块(st)) 检查常量体(blk.statements, consts, outer);
    }
  }

  function 常量检查域(语句们, outer) {
    const consts = new Map();
    收集常量(语句们, consts);
    检查常量体(语句们, consts, outer);
  }

  function 在只读里(name, outer) {
    if (!outer) return false;
    if (outer.名.has(name)) return true;
    return 在只读里(name, outer.外);
  }

  function 只读检查体(语句们, ro, outer) {
    for (const st of 语句们) {
      if (st.t === 'Assign') {
        if (st.target.t === 'Ident' && (ro.has(st.target.name) || 在只读里(st.target.name, outer))) {
          throw 编译错(`不能给只读参数 “${st.target.name}” 赋值`, st.line);
        }
        continue;
      }
      if (st.t === 'FuncDecl') { 只读检查域(st, { 名: ro, 外: outer }); continue; }
      if ((st.t === 'ForIn' || st.t === 'ForRange') && (ro.has(st.name) || 在只读里(st.name, outer))) {
        throw 编译错(`不能给只读参数 “${st.name}” 赋值`, st.line);
      }
      for (const blk of 常量子块(st)) 只读检查体(blk.statements, ro, outer);
    }
  }

  function 只读检查域(fn, outer) {
    只读检查体(fn.body.statements, new Set(fn.readonly || []), outer);
  }

  function 只读检查程序(语句们, outer) {
    for (const st of 语句们) {
      if (st.t === 'FuncDecl') 只读检查域(st, outer);
      else for (const blk of 常量子块(st)) 只读检查程序(blk.statements, outer);
    }
  }

  /* --------------------------------------------------------------------------
   * 六、静态检查（照抄 hanyan.py 的 检查器：E301/E302/E204/W101-W108）
   * ------------------------------------------------------------------------ */
  class 域 {
    constructor(父, 名, 是函数) {
      this.父 = 父;
      this.名 = 名;
      this.是函数 = 是函数;
      this.绑定 = new Map();
    }
    找(名) {
      let d = this;
      while (d) { if (d.绑定.has(名)) return d; d = d.父; }
      return null;
    }
    声明(名, 行, 参) {
      if (!this.绑定.has(名)) this.绑定.set(名, { 行, 读: 0, 写: 0, 参: !!参 });
    }
    读(名) {
      const d = this.找(名);
      if (!d) return false;
      d.绑定.get(名).读 += 1;
      return true;
    }
  }

  const 是零值 = (v) => (typeof v === 'number' || v instanceof 小数) && v !== true && v !== false
    && (v instanceof 小数 ? v.是零() : v === 0);

  class 检查器 {
    constructor(源行们, 内置名们) {
      this.源行们 = 源行们;
      this.问题 = [];
      this.函数表 = new Map();
      this.顶层 = null;
      this.尝试深 = 0;
      this.内置名们 = new Set((内置名们 || []).concat(['真', '假', '空', '空值']));
      this.有引用 = false;
    }
    报(行, 码, 消息) { this.问题.push({ 行, 码, 消息 }); }

    跑(program) {
      this.顶层 = new 域(null, '<顶层>', false);
      this.收签名(program.statements);
      this.预扫(program.statements, this.顶层);
      this.走块(program.statements, this.顶层);
      this.收尾(this.顶层);
      this.问题.sort((a, b) => (a.行 - b.行) || (a.码 < b.码 ? -1 : a.码 > b.码 ? 1 : 0));
      return this.问题;
    }

    收签名(语句们) {
      for (const st of 语句们) {
        if (st.t === 'FuncDecl') {
          this.函数表.set(st.name, { 参: st.params.length, 其余: st.vararg !== null, 行: st.line });
        }
        for (const 子 of 常量子块(st)) this.收签名(子.statements);
      }
    }

    预扫(语句们, d) {
      for (const st of 语句们) {
        if (st.t === 'Assign' && st.target.t === 'Ident') d.声明(st.target.name, st.line);
        else if (st.t === 'FuncDecl') d.声明(st.name, st.line);
        else if (st.t === 'ForIn' || st.t === 'ForRange') d.声明(st.name, st.line);
        else if (st.t === 'TryStmt' && st.catchName) d.声明(st.catchName, st.line);
        if (st.t === 'FuncDecl') continue;
        for (const 子 of 常量子块(st)) this.预扫(子.statements, d);
      }
    }

    走块(语句们, d, 禁改) {
      let 已死 = false;
      for (const st of 语句们) {
        if (已死) { this.报(st.line, 'W105', '前面已经 返回 / 跳出 / 继续，这一行永远执行不到'); break; }
        if (st.t === 'Assign') this.走赋值(st, d, 禁改);
        else if (st.t === 'FuncDecl') this.走函数(st, d);
        else if (st.t === 'If') {
          for (const [c, b] of st.branches) { this.走条件(c, d); this.走块(b.statements, d, 禁改); }
          if (st.orelse) this.走块(st.orelse.statements, d, 禁改);
        } else if (st.t === 'While') {
          this.走条件(st.cond, d, true);
          this.走块(st.body.statements, d, 禁改);
        } else if (st.t === 'Repeat') {
          this.走式(st.count, d);
          this.走块(st.body.statements, d, 禁改);
        } else if (st.t === 'ForIn' || st.t === 'ForRange') {
          if (st.t === 'ForIn') this.走式(st.iterable, d);
          else { this.走式(st.start, d); this.走式(st.end, d); this.走式(st.step, d); }
          d.声明(st.name, st.line);
          this.走块(st.body.statements, d, new Set([st.name]));
        } else if (st.t === 'TryStmt') {
          this.尝试深 += 1;
          this.走块(st.body.statements, d, 禁改);
          this.尝试深 -= 1;
          if (st.catchName) d.声明(st.catchName, st.line);
          this.走块(st.handler.statements, d, 禁改);
        } else if (st.t === 'Return') {
          this.走式(st.expr, d);
          已死 = true;
        } else if (st.t === 'Break' || st.t === 'Continue') 已死 = true;
        else if (st.t === 'ImportStmt') this.有引用 = true;
        else if (st.t === 'ExprStmt') this.走式(st.expr, d);
      }
    }

    走赋值(st, d, 禁改) {
      const t = st.target;
      if (t.t === 'Ident') {
        if (禁改 && 禁改.has(t.name)) {
          this.报(st.line, 'W106', `循环变量 “${t.name}” 在循环体里被改了，下一轮会被 遍历 覆盖`);
        }
        if (st.expr.t === 'Ident' && st.expr.name === t.name) {
          this.报(st.line, 'W103', `自赋值：“${t.name} = ${t.name}” 什么都不会改变`);
        }
        if (d.是函数 && !d.绑定.has(t.name) && this.顶层.找(t.name) !== null) {
          this.报(st.line, 'W102', `给全局变量 “${t.name}” 赋值（在函数 “${d.名}” 里），函数外的同名变量会被改掉`);
        }
        let 宿主 = d.找(t.name);
        if (宿主 === null) { d.声明(t.name, st.line); 宿主 = d; }
        宿主.绑定.get(t.name).写 += 1;
      } else {
        this.走式(t.obj, d);
        if (t.t === 'Index') this.走式(t.index, d);
      }
      this.走式(st.expr, d);
    }

    走函数(st, d) {
      const 子 = new 域(d, st.name, true);
      for (const p of st.params) 子.声明(p, st.line, true);
      this.走块(st.body.statements, 子, null);
      this.收尾(子);
    }

    走条件(c, d, 循环) {
      this.走式(c, d);
      if (!(c.t === 'Literal' && typeof c.value === 'boolean')) return;
      if (循环 && c.value === true) return;
      this.报(c.line, 'W104', `条件写成了常量 “${c.value ? '真' : '假'}”，这段分支的结果是固定的`);
    }

    走式(e, d) {
      if (!e) return;
      if (e.t === 'Ident') {
        if (!d.读(e.name) && !this.内置名们.has(e.name) && !this.有引用) {
          this.报(e.line, 'E302', `变量 “${e.name}” 这里要读，但整个文件里没有给它赋过值（拼错了？）`);
        }
      } else if (e.t === 'Binary') {
        this.走式(e.left, d);
        this.走式(e.right, d);
        if ((e.op === '/' || e.op === '%') && e.right.t === 'Literal' && 是零值(e.right.value)) {
          this.报(e.line, 'E301', '除数为 0：右边是常量 0，这一行跑到就一定会报错');
        }
      } else if (e.t === 'Unary') {
        this.走式(e.operand, d);
      } else if (e.t === 'Call') {
        if (e.callee.t === 'Ident') { d.读(e.callee.name); this.查调用(e, e.callee.name, d); }
        else this.走式(e.callee, d);
        for (const a of e.args) this.走式(a.t === 'NamedArg' ? a.value : a, d);
      } else if (e.t === 'Index') {
        this.走式(e.obj, d);
        this.走式(e.index, d);
      } else if (e.t === 'Attr') {
        this.走式(e.obj, d);
      } else if (e.t === 'ListLit') {
        for (const x of e.items) this.走式(x, d);
      } else if (e.t === 'DictLit') {
        for (const [a, b] of e.pairs) { this.走式(a, d); this.走式(b, d); }
      } else if (e.t === 'InterpString') {
        for (const p of e.parts) if (typeof p !== 'string') this.走式(p, d);
      }
    }

    查调用(e, 名, d) {
      const 信 = this.函数表.get(名);
      if (!信) return;
      const 宿主 = d.找(名);
      if (宿主 !== null && 宿主.绑定.get(名).写 > 0) return;
      const 实 = e.args.length;
      let 文 = null;
      if (信.其余) {
        if (实 < 信.参 - 1) 文 = `函数 “${名}” 至少需要 ${信.参 - 1} 个参数，实际传入 ${实} 个`;
      } else if (实 !== 信.参) {
        文 = `函数 “${名}” 需要 ${信.参} 个参数，实际传入 ${实} 个`;
      }
      if (文 === null) return;
      if (this.尝试深 > 0) this.报(e.line, 'W204', 文 + '（在 尝试 里，运行时会报错并可捕获）');
      else this.报(e.line, 'E204', 文);
    }

    收尾(d) {
      for (const [名, 信] of d.绑定) {
        if (名.startsWith('_')) continue;
        if (信.参) {
          if (信.读 === 0) this.报(信.行, 'W108', `形参 “${名}” 没有被用到`);
        } else if (信.读 === 0 && 信.写 > 0) {
          this.报(信.行, 'W101', `变量 “${名}” 赋值之后从来没有被用到`);
        }
      }
    }
  }

  function 静态检查(program, 源行们, 内置名们) {
    return new 检查器(源行们, 内置名们).跑(program);
  }

  /* --------------------------------------------------------------------------
   * 七、中间代码生成（三地址码）—— 网页版真正的「编译」后端
   *   前端：词法 → 语法 → 静态检查
   *   中端：AST 降级成三地址码（每个表达式落一个临时寄存器）
   *   后端：虚拟机执行这三地址码
   * 名字在运行时按词法环境链解析（与解释器同语义），因此闭包改外层变量、函数提升都成立。
   * ------------------------------------------------------------------------ */
  class 函数块 {
    constructor(名, 参数, 变参, 只读) {
      this.名 = 名;
      this.参数 = 参数 || [];
      this.变参 = 变参 === undefined ? null : 变参;
      this.只读 = 只读 || [];
      this.码 = [];
      this.临时数 = 0;
    }
    临时() { return this.临时数++; }
    加(...项) { this.码.push(项); return this.码.length - 1; }
  }

  class 编译器 {
    constructor() { this.循环栈 = []; this.尝试深 = 0; }

    编译程序(prog) {
      const 块 = new 函数块('<主程序>', [], null, []);
      this.编译块(prog.statements, 块);
      return 块;
    }

    编译块(语句们, 块) {
      // 函数提升：先把本块里的 函数 定义全部装上，再按顺序执行语句
      for (const st of 语句们) {
        if (st.t === 'FuncDecl') {
          const 子 = new 函数块(st.name, st.params, st.vararg, st.readonly);
          this.编译块(st.body.statements, 子);
          块.加('函数', st.name, 子);
        }
      }
      for (const st of 语句们) {
        if (st.t === 'FuncDecl') continue;
        this.编译语句(st, 块);
      }
    }

    编译语句(st, 块) {
      switch (st.t) {
        case 'Assign': return this.编译赋值(st, 块);
        case 'ExprStmt': this.编译式(st.expr, 块); return;
        case 'If': return this.编译如果(st, 块);
        case 'While': return this.编译当(st, 块);
        case 'Repeat': return this.编译重复(st, 块);
        case 'ForIn': return this.编译遍历在(st, 块);
        case 'ForRange': return this.编译遍历段(st, 块);
        case 'Return': {
          const r = st.expr ? this.编译式(st.expr, 块) : null;
          块.加('返回', r, st.line);
          return;
        }
        case 'Break': case 'Continue': {
          const 环 = this.循环栈[this.循环栈.length - 1];
          if (!环) {
            块.加('报错', `“${st.t === 'Break' ? '跳出' : '继续'}” 只能写在循环里`, st.line);
            return;
          }
          for (let i = 环.尝试深; i < this.尝试深; i += 1) 块.加('结束尝试');
          块.加('跳', -1);  // 占位，稍后补
          const 占位 = 块.码.length - 1;
          if (st.t === 'Break') 环.跳出.push(占位); else 环.继续.push(占位);
          return;
        }
        case 'TryStmt': return this.编译尝试(st, 块);
        case 'ImportStmt': 块.加('引入', st.path, st.line); return;
        default: throw 编译错(`无法编译的语句：${st.t}`, st.line);
      }
    }

    编译赋值(st, 块) {
      const v = this.编译式(st.expr, 块);
      const t = st.target;
      if (t.t === 'Ident') 块.加('赋值名', t.name, v, st.line);
      else if (t.t === 'Index') {
        const o = this.编译式(t.obj, 块);
        const i = this.编译式(t.index, 块);
        块.加('赋值下标', o, i, v, st.line);
      } else if (t.t === 'Attr') {
        const o = this.编译式(t.obj, 块);
        块.加('赋值键', o, t.name, v, st.line);
      }
    }

    编译如果(st, 块) {
      const 尾跳 = [];
      for (const [c, b] of st.branches) {
        const r = this.编译式(c, 块);
        const 假跳 = 块.加('假则跳', r, -1);
        this.编译块(b.statements, 块);
        const j = 块.加('跳', -1);
        尾跳.push(j);
        块.码[假跳][2] = 块.码.length;
      }
      if (st.orelse) this.编译块(st.orelse.statements, 块);
      for (const j of 尾跳) 块.码[j][1] = 块.码.length;
    }

    编译当(st, 块) {
      const 头 = 块.码.length;
      const r = this.编译式(st.cond, 块);
      const 出 = 块.加('假则跳', r, -1);
      const 环 = { 继续: [], 跳出: [], 尝试深: this.尝试深, 头 };
      this.循环栈.push(环);
      this.编译块(st.body.statements, 块);
      this.循环栈.pop();
      块.加('跳', 头);
      const 尾 = 块.码.length;
      块.码[出][2] = 尾;
      for (const j of 环.跳出) 块.码[j][1] = 尾;
      for (const j of 环.继续) 块.码[j][1] = 头;
    }

    编译重复(st, 块) {
      const n = this.编译式(st.count, 块);
      const 次数 = 块.临时();
      块.加('检查次数', 次数, n, st.line);
      const 计 = 块.临时();
      块.加('常量', 计, 0);
      const 头 = 块.码.length;
      const i2 = 块.临时();
      块.加('小于', i2, 计, 次数);
      const 出 = 块.加('假则跳', i2, -1);
      const 环 = { 继续: [], 跳出: [], 尝试深: this.尝试深, 头 };
      this.循环栈.push(环);
      this.编译块(st.body.statements, 块);
      this.循环栈.pop();
      块.加('自增', 计);
      块.加('跳', 头);
      const 尾 = 块.码.length;
      块.码[出][2] = 尾;
      for (const j of 环.跳出) 块.码[j][1] = 尾;
      for (const j of 环.继续) 块.码[j][1] = 头;
    }

    编译遍历在(st, 块) {
      const src = this.编译式(st.iterable, 块);
      const 列 = 块.临时();
      块.加('序列', 列, src, st.line);
      const 长 = 块.临时();
      块.加('长度', 长, 列, st.line);
      const 计 = 块.临时();
      块.加('常量', 计, 0);
      const 头 = 块.码.length;
      const c2 = 块.临时();
      块.加('小于', c2, 计, 长);
      const 出 = 块.加('假则跳', c2, -1);
      const 项 = 块.临时();
      块.加('取项', 项, 列, 计);
      块.加('赋值名', st.name, 项, st.line);
      const 环 = { 继续: [], 跳出: [], 尝试深: this.尝试深, 头 };
      this.循环栈.push(环);
      this.编译块(st.body.statements, 块);
      this.循环栈.pop();
      const 续 = 块.码.length;
      块.加('自增', 计);
      块.加('跳', 头);
      const 尾 = 块.码.length;
      块.码[出][2] = 尾;
      for (const j of 环.跳出) 块.码[j][1] = 尾;
      for (const j of 环.继续) 块.码[j][1] = 续;
    }

    编译遍历段(st, 块) {
      const a = this.编译式(st.start, 块);
      const b = this.编译式(st.end, 块);
      const s = this.编译式(st.step, 块);
      const 列 = 块.临时();
      块.加('范围', 列, a, b, s, st.line);
      const 长 = 块.临时();
      块.加('长度', 长, 列, st.line);
      const 计 = 块.临时();
      块.加('常量', 计, 0);
      const 头 = 块.码.length;
      const c2 = 块.临时();
      块.加('小于', c2, 计, 长);
      const 出 = 块.加('假则跳', c2, -1);
      const 项 = 块.临时();
      块.加('取项', 项, 列, 计);
      块.加('赋值名', st.name, 项, st.line);
      const 环 = { 继续: [], 跳出: [], 尝试深: this.尝试深, 头 };
      this.循环栈.push(环);
      this.编译块(st.body.statements, 块);
      this.循环栈.pop();
      const 续 = 块.码.length;
      块.加('自增', 计);
      块.加('跳', 头);
      const 尾 = 块.码.length;
      块.码[出][2] = 尾;
      for (const j of 环.跳出) 块.码[j][1] = 尾;
      for (const j of 环.继续) 块.码[j][1] = 续;
    }

    编译尝试(st, 块) {
      const 试 = 块.加('尝试', -1);
      this.尝试深 += 1;
      this.编译块(st.body.statements, 块);
      this.尝试深 -= 1;
      块.加('结束尝试');
      const 跳过 = 块.加('跳', -1);
      const 捕 = 块.码.length;
      块.码[试][1] = 捕;
      块.加('绑定错误', st.catchName);
      this.编译块(st.handler.statements, 块);
      块.码[跳过][1] = 块.码.length;
    }

    编译式(e, 块) {
      switch (e.t) {
        case 'Literal': {
          const r = 块.临时();
          块.加('常量', r, e.value);
          return r;
        }
        case 'Ident': {
          const r = 块.临时();
          块.加('读名', r, e.name, e.line);
          return r;
        }
        case 'InterpString': {
          const 段 = e.parts.map((p) => (typeof p === 'string' ? p : this.编译式(p, 块)));
          const r = 块.临时();
          块.加('插值', r, 段);
          return r;
        }
        case 'ListLit': {
          const rs = e.items.map((x) => this.编译式(x, 块));
          const r = 块.临时();
          块.加('列表', r, rs);
          return r;
        }
        case 'DictLit': {
          const ks = e.pairs.map(([k]) => this.编译式(k, 块));
          const vs = e.pairs.map(([, v]) => this.编译式(v, 块));
          const r = 块.临时();
          块.加('字典', r, ks, vs, e.line);
          return r;
        }
        case 'Unary': {
          const a = this.编译式(e.operand, 块);
          const r = 块.临时();
          块.加('一元', r, e.op, a, e.line);
          return r;
        }
        case 'Binary': {
          if (e.op === '且' || e.op === '或') {
            const a = this.编译式(e.left, 块);
            const r = 块.临时();
            块.加('转存', r, a);
            const 跳 = e.op === '且' ? 块.加('假则跳', r, -1) : 块.加('真则跳', r, -1);
            const b = this.编译式(e.right, 块);
            块.加('转存', r, b);
            块.码[跳][2] = 块.码.length;
            return r;
          }
          const a = this.编译式(e.left, 块);
          const b = this.编译式(e.right, 块);
          const r = 块.临时();
          块.加('二元', r, e.op, a, b, e.line);
          return r;
        }
        case 'Call': {
          const fn = this.编译式(e.callee, 块);
          const rs = [];
          const 名们 = [];
          for (const a of e.args) {
            if (a.t === 'NamedArg') { 名们.push(a.name); rs.push(this.编译式(a.value, 块)); }
            else { 名们.push(null); rs.push(this.编译式(a, 块)); }
          }
          const r = 块.临时();
          块.加('调用', r, fn, rs, 名们, e.line);
          return r;
        }
        case 'Index': {
          const o = this.编译式(e.obj, 块);
          const i = this.编译式(e.index, 块);
          const r = 块.临时();
          块.加('下标', r, o, i, e.line);
          return r;
        }
        case 'Attr': {
          const o = this.编译式(e.obj, 块);
          const r = 块.临时();
          块.加('取键', r, o, e.name, e.line);
          return r;
        }
        default:
          throw 编译错(`无法编译的表达式：${e.t}`, e.line);
      }
    }
  }

  /* --------------------------------------------------------------------------
   * 八、运行时数据
   * ------------------------------------------------------------------------ */
  class 字典 {
    constructor() { this.m = new Map(); }
    static 静态键(k) {
      if (typeof k === 'string') return 's:' + k;
      if (typeof k === 'boolean') return 'b:' + k;
      if (typeof k === 'number') return 'n:' + String(k);
      if (k instanceof 小数) return 'n:' + k.平铺();
      if (k === null) return 'z:空';
      if (Array.isArray(k) || k instanceof 字典) throw new Error('字典的键不能是列表或字典');
      return 'o:' + String(k);
    }
    有(k) { return this.m.has(字典.静态键(k)); }
    取(k) { return this.m.get(字典.静态键(k)).v; }
    设(k, v) { this.m.set(字典.静态键(k), { k, v }); }
    删(k) { const e = this.m.get(字典.静态键(k)); if (!e) return false; this.m.delete(字典.静态键(k)); return e.v; }
    大小() { return this.m.size; }
    键们() { return Array.from(this.m.values()).map((e) => e.k); }
    值们() { return Array.from(this.m.values()).map((e) => e.v); }
  }

  class 环境 {
    constructor(父) { this.变量 = new Map(); this.父 = 父 || null; }
    定义(名, 值) { this.变量.set(名, 值); }
    找(名) {
      let e = this;
      while (e) { if (e.变量.has(名)) return e; e = e.父; }
      return null;
    }
    查(名) {
      const e = this.找(名);
      if (!e) throw new Error('未定义的名字 ' + 名);
      return e.变量.get(名);
    }
    赋(名, 值) {
      const e = this.找(名);
      if (!e) return false;
      e.变量.set(名, 值);
      return true;
    }
  }

  const 是小数 = (v) => v instanceof 小数;
  const 是整数 = (v) => typeof v === 'bigint' || (typeof v === 'number' && Number.isInteger(v));
  // 整数用「安全范围内是 number，超出就自动升为 BigInt」表示，跟 Python 的大整数语义对齐
  const 安全界 = 9007199254740991n;
  function 造整数(b) {
    return (b >= -安全界 && b <= 安全界) ? Number(b) : b;
  }
  function 大整(v) { return typeof v === 'bigint' ? v : BigInt(v); }
  function 整数加(a, b) {
    if (typeof a === 'bigint' || typeof b === 'bigint') return 造整数(大整(a) + 大整(b));
    const r = a + b;
    return Number.isSafeInteger(r) ? r : 造整数(BigInt(a) + BigInt(b));
  }
  function 整数减(a, b) {
    if (typeof a === 'bigint' || typeof b === 'bigint') return 造整数(大整(a) - 大整(b));
    const r = a - b;
    return Number.isSafeInteger(r) ? r : 造整数(BigInt(a) - BigInt(b));
  }
  function 整数乘(a, b) {
    if (typeof a === 'bigint' || typeof b === 'bigint') return 造整数(大整(a) * 大整(b));
    const r = a * b;
    return Number.isSafeInteger(r) ? r : 造整数(BigInt(a) * BigInt(b));
  }
  function 整数取余(a, b) {
    const A = 大整(a), B = 大整(b);
    return 造整数(((A % B) + B) % B);
  }
  const 是数 = (v) => 是整数(v) || 是小数(v);

  function 类型名(v) {
    if (v === null || v === undefined) return '空';
    if (typeof v === 'boolean') return '布尔';
    if (是整数(v)) return '整数';
    if (是小数(v)) return '小数';
    if (typeof v === 'string') return '文本';
    if (Array.isArray(v)) return '列表';
    if (v instanceof 字典) return '字典';
    if (v && v.kind === '函数') return '函数';
    if (v && v.kind === '内置') return '内置函数';
    return typeof v;
  }

  function 安全整数(n, 行) {
    if (typeof n === 'bigint') return 造整数(n);
    if (!Number.isSafeInteger(n)) return 造整数(BigInt(Math.trunc(n)));
    return n;
  }

  function 码点数组(s) { return Array.from(s); }

  function 文本转小数(v, 行) {
    try { return 小数.从文本(v); } catch (e) {
      throw 运行错(`无法把文本 “${v}” 转成小数`, 行);
    }
  }

  function 显示小数(d) {
    if (d.系数 === 0n) return '0';
    if (d.指数 >= 0) return (d.符号 < 0 ? '-' : '') + (d.系数 * 十的(d.指数)).toString();
    if (d.指数 < -12) {
      const q = d.量化(12, '半上');
      if (q.是整()) return (q.符号 < 0 ? '-' : '') + (q.系数 * 十的(q.指数)).toString();
      return q.平铺();
    }
    return d.平铺();
  }

  function 转文本(v) {
    if (v === null || v === undefined) return '空';
    if (v === true) return '真';
    if (v === false) return '假';
    if (是整数(v)) return String(v);
    if (是小数(v)) return 显示小数(v);
    if (typeof v === 'string') return v;
    if (Array.isArray(v)) return '[' + v.map(转表示).join(', ') + ']';
    if (v instanceof 字典) {
      const 部 = v.键们().map((k, i) => 转表示(k) + ': ' + 转表示(v.值们()[i]));
      return '{' + 部.join(', ') + '}';
    }
    if (v && v.kind === '函数') return `<函数 ${v.名}>`;
    if (v && v.kind === '内置') return `<内置函数 ${v.名}>`;
    return String(v);
  }

  function 转表示(v) {
    if (typeof v === 'string') return '「' + v + '」';
    return 转文本(v);
  }

  function 真值(v) {
    if (v === null || v === undefined || v === false) return false;
    if (v === true) return true;
    if (是整数(v)) return typeof v === 'bigint' ? v !== 0n : v !== 0;
    if (是小数(v)) return !v.是零();
    if (typeof v === 'string' || Array.isArray(v)) return v.length > 0;
    if (v instanceof 字典) return v.大小() > 0;
    return true;
  }

  function 数值(v) { return 是小数(v) ? v : 小数.从整数(v); }

  function 相等(a, b) {
    if (typeof a === 'boolean' || typeof b === 'boolean') return a === b;
    if (是整数(a) && 是整数(b)) return 大整(a) === 大整(b);
    if (是数(a) && 是数(b)) return 数值(a).等于(数值(b));
    if (typeof a !== typeof b) return false;
    if (typeof a === 'string') return a === b;
    if (a === null && b === null) return true;
    if (a === null || b === null) return false;
    if (Array.isArray(a) && Array.isArray(b)) {
      if (a.length !== b.length) return false;
      return a.every((x, i) => 相等(x, b[i]));
    }
    if (a instanceof 字典 && b instanceof 字典) {
      if (a.大小() !== b.大小()) return false;
      for (const [k, e] of a.m) {
        if (!b.m.has(k)) return false;
        if (!相等(e.v, b.m.get(k).v)) return false;
      }
      return true;
    }
    if (a && b && a.kind && b.kind) return a === b;
    return a === b;
  }

  function 比码点(a, b) {
    const A = 码点数组(a), B = 码点数组(b);
    const n = Math.min(A.length, B.length);
    for (let i = 0; i < n; i += 1) {
      const x = A[i].codePointAt(0), y = B[i].codePointAt(0);
      if (x !== y) return x < y ? -1 : 1;
    }
    return A.length === B.length ? 0 : (A.length < B.length ? -1 : 1);
  }

  function 比大小(a, b, 行) {
    if (是整数(a) && 是整数(b)) { const A = 大整(a), B = 大整(b); return A < B ? -1 : (A > B ? 1 : 0); }
    if (是数(a) && 是数(b)) return 数值(a).比(数值(b));
    if (typeof a === 'string' && typeof b === 'string') return 比码点(a, b);
    throw 运行错(`${类型名(a)} 和 ${类型名(b)} 不能比较大小`, 行);
  }

  /* --------------------------------------------------------------------------
   * 九、虚拟机（执行三地址码）
   * ------------------------------------------------------------------------ */
  const 深度上限 = 200;

  function 内置(名, 最小, 最大, fn) {
    return { kind: '内置', 名, 最小, 最大: 最大 === undefined ? 最小 : 最大, fn };
  }
  function 函数对象(名, 参数, 变参, 块, 闭包) {
    return { kind: '函数', 名, 参数, 变参, 块, 闭包 };
  }

  function 编辑距离(a, b) {
    if (a === b) return 0;
    const A = 码点数组(a), B = 码点数组(b);
    const la = A.length, lb = B.length;
    if (la === 0 || lb === 0) return Math.max(la, lb);
    let 前 = [];
    for (let j = 0; j <= lb; j += 1) 前.push(j);
    for (let i = 1; i <= la; i += 1) {
      const 现 = [i];
      for (let j = 1; j <= lb; j += 1) {
        现[j] = Math.min(前[j] + 1, 现[j - 1] + 1, 前[j - 1] + (A[i - 1] === B[j - 1] ? 0 : 1));
      }
      前 = 现;
    }
    return 前[lb];
  }

  function 名像(名字, 候选) {
    if (!名字 || !候选 || 名字 === 候选) return false;
    const A = 码点数组(名字), B = 码点数组(候选);
    if (A.length <= 1 || B.length <= 1) return false;
    if (Math.abs(A.length - B.length) > 1) return false;
    if (编辑距离(名字, 候选) > 2) return false;
    return A[0] === B[0] || A[A.length - 1] === B[B.length - 1];
  }

  function 近名们(名字, 候选们, 上限) {
    const 限 = 上限 === undefined ? 3 : 上限;
    const 打分 = [];
    候选们.forEach((名, i) => { if (名像(名字, 名)) 打分.push([编辑距离(名字, 名), i, 名]); });
    打分.sort((x, y) => x[0] - y[0] || x[1] - y[1]);
    return 打分.slice(0, 限).map((x) => x[2]);
  }

  function 规范路径(p) {
    const 绝对 = p.startsWith('/');
    const 段 = [];
    for (const s of p.split('/')) {
      if (s === '' || s === '.') continue;
      if (s === '..') {
        if (段.length && 段[段.length - 1] !== '..') 段.pop();
        else if (!绝对) 段.push('..');
      } else 段.push(s);
    }
    const 结果 = (绝对 ? '/' : '') + 段.join('/');
    return 结果 === '' ? '.' : 结果;
  }

  function 转JSON值(v, vm, 行) {
    if (是小数(v)) {
      if (v.是零()) return 0;
      if (v.是整()) return 造整数(v.系数 * 十的(v.指数) * BigInt(v.符号));
      return Number(v.平铺());
    }
    if (typeof v === 'bigint') return v;
    if (typeof v === 'number' || typeof v === 'string' || typeof v === 'boolean' || v === null) return v;
    if (Array.isArray(v)) return v.map((x) => 转JSON值(x, vm, 行));
    if (v instanceof 字典) {
      const o = {};
      for (const k of v.键们()) {
        const 键 = typeof k === 'string' ? k : 转文本(k);
        o[键] = 转JSON值(v.取(k), vm, 行);
      }
      return o;
    }
    throw 运行错(`${类型名(v)} 不能生成 JSON`, 行);
  }

  function 转JSON(v, 缩) {
    if (v === null) return 'null';
    if (typeof v === 'boolean') return v ? 'true' : 'false';
    if (typeof v === 'bigint') return v.toString();
    if (typeof v === 'number') {
      if (!Number.isFinite(v)) return 'null';
      return String(v);
    }
    if (typeof v === 'string') return JSON.stringify(v);
    if (Array.isArray(v)) {
      if (!v.length) return '[]';
      const 内 = 缩 + '  ';
      return '[\n' + v.map((x) => 内 + 转JSON(x, 内)).join(',\n') + '\n' + 缩 + ']';
    }
    const 键们 = Object.keys(v);
    if (!键们.length) return '{}';
    const 内 = 缩 + '  ';
    return '{\n' + 键们.map((k) => 内 + JSON.stringify(k) + ': ' + 转JSON(v[k], 内)).join(',\n') + '\n' + 缩 + '}';
  }

  function 从JSON(v) {
    if (typeof v === 'number') return Number.isInteger(v) ? v : 小数.从文本(String(v));
    if (Array.isArray(v)) return v.map(从JSON);
    if (v && typeof v === 'object') {
      const d = new 字典();
      for (const k of Object.keys(v)) d.设(k, 从JSON(v[k]));
      return d;
    }
    return v;
  }

  function 转CSV字段(s) {
    if (/[",\r\n]/.test(s)) return '"' + s.split('"').join('""') + '"';
    return s;
  }

  function 解析CSV(t) {
    const 行们 = [];
    let 行 = [], 段 = '', 引号中 = false, i = 0;
    while (i < t.length) {
      const ch = t[i];
      if (引号中) {
        if (ch === '"') {
          if (t[i + 1] === '"') { 段 += '"'; i += 2; continue; }
          引号中 = false; i += 1; continue;
        }
        段 += ch; i += 1; continue;
      }
      if (ch === '"') { 引号中 = true; i += 1; continue; }
      if (ch === ',') { 行.push(段); 段 = ''; i += 1; continue; }
      if (ch === '\r' && t[i + 1] === '\n') { 行.push(段); 行们.push(行); 行 = []; 段 = ''; i += 2; continue; }
      if (ch === '\n') { 行.push(段); 行们.push(行); 行 = []; 段 = ''; i += 1; continue; }
      段 += ch; i += 1;
    }
    if (段 !== '' || 行.length) { 行.push(段); 行们.push(行); }
    return 行们;
  }

  function 整数开方(n) {
    if (n < 2n) return n;
    let x = 1n << BigInt(Math.ceil(n.toString(2).length / 2));
    for (;;) {
      const y = (x + n / x) >> 1n;
      if (y >= x) return x;
      x = y;
    }
  }

  class 虚拟机 {    constructor(选项) {
      const o = 选项 || {};
      this.输出 = [];
      this.错误输出 = [];
      this.文件系统 = o.文件系统 || (() => null);
      this.输入文本 = o.输入 === undefined ? '' : String(o.输入);
      this.输入位置 = 0;
      this.深度 = 0;
      this.步数 = 0;
      this.步数上限 = o.步数上限 || 3000000;
      this.已载入 = new Set();
      this.当前错误 = null;
      this.随机 = o.随机 || Math.random;
      this.全局 = new 环境(null);
      this.主文件 = o.文件名 || 'main.han';
      this.虚拟文件 = new Map();
      if (o.初始文件) for (const k of Object.keys(o.初始文件)) this.虚拟文件.set(规范路径(k), o.初始文件[k]);
      this.安装内置(this.全局);
    }

    写(t) { this.输出.push(t); }
    写错(t) { this.错误输出.push(t); }
    取输入行() {
      if (this.输入位置 >= this.输入文本.length && this.输入文本 === '') return '';
      let nl = this.输入文本.indexOf('\n', this.输入位置);
      if (nl < 0) {
        if (this.输入位置 >= this.输入文本.length) return '';
        const s = this.输入文本.slice(this.输入位置);
        this.输入位置 = this.输入文本.length;
        return s;
      }
      const s = this.输入文本.slice(this.输入位置, nl);
      this.输入位置 = nl + 1;
      return s;
    }

    未定义消息(名, 环境) {
      const 变量们 = [];
      let e = 环境;
      while (e) { for (const k of e.变量.keys()) if (变量们.indexOf(k) < 0) 变量们.push(k); e = e.父; }
      const 内置们 = Array.from(this.全局.变量.keys());
      let msg = `未定义的变量 “${名}”`;
      const 候选 = 近名们(名, 变量们.filter((x) => 内置们.indexOf(x) < 0));
      if (候选.length) return msg + '，你是不是想用 ' + 候选.map((c) => `“${c}”`).join(' / ') + '？';
      const 内置候选 = 近名们(名, 内置们.filter((x) => 变量们.indexOf(x) < 0), 2);
      if (内置候选.length) return msg + `，内置函数 “${内置候选[0]}” 要加括号调用：${内置候选[0]}(…)`;
      return msg + `，第一次使用请先赋值：${名} = …`;
    }

    运行(块) {
      this.执行(块, this.全局);
    }

    执行(块, 环境) {
      const 寄 = new Array(块.临时数).fill(null);
      const 码 = 块.码;
      const 尝试栈 = [];
      let pc = 0;
      while (pc < 码.length) {
        const a = 码[pc];
        this.步数 += 1;
        if (this.步数 > this.步数上限) {
          throw 运行错(`执行步数超过 ${this.步数上限}（可能是死循环），已中止`, 0);
        }
        try {
          switch (a[0]) {
            case '常量': 寄[a[1]] = a[2]; break;
            case '读名': {
              const 名 = a[2];
              const h = 环境.找(名);
              if (!h) throw 运行错(this.未定义消息(名, 环境), a[3]);
              寄[a[1]] = h.变量.get(名);
              break;
            }
            case '转存': 寄[a[1]] = 寄[a[2]]; break;
            case '二元': 寄[a[1]] = this.二元(a[2], 寄[a[3]], 寄[a[4]], a[5]); break;
            case '一元': {
              const v = 寄[a[3]];
              if (a[2] === '-') {
                if (!是数(v)) throw 运行错(`“-” 只能用于数字，不能用 ${类型名(v)} 取负`, a[4]);
                寄[a[1]] = 是小数(v) ? v.取负() : 造整数(-大整(v));
              } else 寄[a[1]] = !真值(v);
              break;
            }
            case '调用': {
              const fn = 寄[a[2]];
              const 实参 = a[3].map((i) => 寄[i]);
              寄[a[1]] = this.调用(fn, 实参, a[4], a[5]);
              break;
            }
            case '下标': 寄[a[1]] = this.取下标(寄[a[2]], 寄[a[3]], a[4]); break;
            case '取键': {
              const o = 寄[a[2]];
              if (!(o instanceof 字典)) throw 运行错(`只有字典可以用 “.” 取键，实际是 ${类型名(o)}`, a[4]);
              if (!o.有(a[3])) throw 运行错(`字典里没有键 “${a[3]}”`, a[4]);
              寄[a[1]] = o.取(a[3]);
              break;
            }
            case '列表': 寄[a[1]] = a[2].map((i) => 寄[i]); break;
            case '字典': {
              const d = new 字典();
              for (let i = 0; i < a[2].length; i += 1) {
                const k = 寄[a[2][i]];
                if (Array.isArray(k) || k instanceof 字典) throw 运行错('字典的键不能是列表或字典', a[4]);
                d.设(k, 寄[a[3][i]]);
              }
              寄[a[1]] = d;
              break;
            }
            case '插值': {
              let s = '';
              for (const p of a[2]) s += typeof p === 'string' ? p : 转文本(寄[p]);
              寄[a[1]] = s;
              break;
            }
            case '赋值名': {
              const 名 = a[1], v = 寄[a[2]];
              if (!环境.赋(名, v)) 环境.定义(名, v);
              break;
            }
            case '赋值下标': {
              const o = 寄[a[1]], i = 寄[a[2]], v = 寄[a[3]];
              this.设下标(o, i, v, a[4]);
              break;
            }
            case '赋值键': {
              const o = 寄[a[1]];
              if (!(o instanceof 字典)) throw 运行错(`只有字典可以用 “.” 赋值，实际是 ${类型名(o)}`, a[4]);
              o.设(a[2], 寄[a[3]]);
              break;
            }
            case '跳': pc = a[1]; continue;
            case '假则跳': if (!真值(寄[a[1]])) { pc = a[2]; continue; } break;
            case '真则跳': if (真值(寄[a[1]])) { pc = a[2]; continue; } break;
            case '返回': return a[1] === null ? null : 寄[a[1]];
            case '函数':
              环境.定义(a[1], 函数对象(a[1], a[2].参数, a[2].变参, a[2], 环境));
              break;
            case '尝试': 尝试栈.push(a[1]); break;
            case '结束尝试': 尝试栈.pop(); break;
            case '绑定错误': {
              const d = new 字典();
              const e = this.当前错误 || 运行错('未知错误', 0);
              d.设('信息', e.消息 || e.message);
              d.设('类型', e.类别 || '错误');
              d.设('行', e.行 || 0);
              环境.定义(a[1], d);
              break;
            }
            case '引入': this.载入(a[1], a[2]); break;
            case '序列': {
              const v = 寄[a[2]];
              if (v instanceof 字典) 寄[a[1]] = v.键们();
              else if (Array.isArray(v)) 寄[a[1]] = v;
              else if (typeof v === 'string') 寄[a[1]] = 码点数组(v);
              else throw 运行错(`${类型名(v)} 不能被 “遍历 … 在 …” 遍历`, a[3]);
              break;
            }
            case '取项': {
              const arr = 寄[a[2]], i = 寄[a[3]];
              寄[a[1]] = Array.isArray(arr) ? arr[i] : 码点数组(arr)[i];
              break;
            }
            case '长度': {
              const v = 寄[a[2]];
              if (Array.isArray(v)) 寄[a[1]] = v.length;
              else if (typeof v === 'string') 寄[a[1]] = 码点数组(v).length;
              else if (v instanceof 字典) 寄[a[1]] = v.大小();
              else throw 运行错(`${类型名(v)} 不能取长度`, a[3]);
              break;
            }
            case '小于': 寄[a[1]] = 寄[a[2]] < 寄[a[3]]; break;
            case '自增': 寄[a[1]] = 整数加(寄[a[1]], 1); break;
            case '范围': {
              const 起 = this.要整数(寄[a[2]], '“从” 的起点', a[5]);
              const 终 = this.要整数(寄[a[3]], '“到” 的终点', a[5]);
              const 步 = this.要整数(寄[a[4]], '“步长”', a[5]);
              if (步 === 0) throw 运行错('“步长” 不能为 0', a[5]);
              const out = [];
              if (步 > 0) { for (let i = 起; i <= 终; i += 步) out.push(i); }
              else { for (let i = 起; i >= 终; i += 步) out.push(i); }
              寄[a[1]] = out;
              break;
            }
            case '检查次数': {
              const n = this.要整数(寄[a[2]], '“重复” 的次数', a[3]);
              if (n < 0) throw 运行错('“重复” 的次数不能是负数', a[3]);
              寄[a[1]] = n;
              break;
            }
            case '报错': throw 运行错(a[1], a[2]);
            default:
              throw 运行错(`未知指令 ${a[0]}`, 0);
          }
        } catch (e) {
          if (e && e.__汉言 && 尝试栈.length) {
            this.当前错误 = e;
            pc = 尝试栈.pop();
            continue;
          }
          throw e;
        }
        pc += 1;
      }
      return null;
    }

    载入(路径, 行) {
      const 候选 = [规范路径(路径)];
      const 基 = 规范路径(this.主文件);
      const i = 基.lastIndexOf('/');
      if (i > 0) 候选.push(规范路径(基.slice(0, i) + '/' + 路径));
      let 全 = null;
      for (const c of 候选) if (this.虚拟文件.has(c)) { 全 = c; break; }
      if (全 === null) throw 运行错(`找不到要引用的文件 “${路径}”`, 行);
      if (this.已载入.has(全)) return;
      this.已载入.add(全);
      const 源 = this.虚拟文件.get(全);
      const 令 = 词法分析(源, 全);
      const ast = new 语法分析器(令, 全).解析程序();
      const 块 = new 编译器().编译程序(ast);
      this.执行(块, this.全局);
    }

    要整数(v, 什么, 行) {
      if (!是整数(v)) throw 运行错(`${什么} 需要整数，实际是 ${类型名(v)}`, 行);
      return typeof v === 'bigint' ? Number(v) : v;
    }
    要数字(v, 什么, 行) {
      if (!是数(v)) throw 运行错(`${什么} 需要数字，实际是 ${类型名(v)}`, 行);
      return v;
    }
    要文本(v, 什么, 行) {
      if (typeof v !== 'string') throw 运行错(`${什么} 需要文本，实际是 ${类型名(v)}`, 行);
      return v;
    }
    要列表(v, 什么, 行) {
      if (!Array.isArray(v)) throw 运行错(`${什么} 需要列表，实际是 ${类型名(v)}`, 行);
      return v;
    }

    取下标(o, i, 行) {
      if (Array.isArray(o) || typeof o === 'string') {
        const 列 = Array.isArray(o) ? o : 码点数组(o);
        let k = this.要整数(i, '下标', 行);
        if (k < 0) k += 列.length;
        if (k < 0 || k >= 列.length) throw 运行错(`下标 ${i} 超出范围（长度 ${列.length}）`, 行);
        return 列[k];
      }
      if (o instanceof 字典) {
        if (o.有(i)) return o.取(i);
        throw 运行错(`字典里没有键 “${转文本(i)}”`, 行);
      }
      throw 运行错(`${类型名(o)} 不能用下标取值`, 行);
    }

    设下标(o, i, v, 行) {
      if (Array.isArray(o)) {
        let k = this.要整数(i, '列表下标', 行);
        if (k < 0) k += o.length;
        if (k < 0 || k >= o.length) throw 运行错(`下标 ${i} 超出范围（长度 ${o.length}）`, 行);
        o[k] = v;
        return;
      }
      if (o instanceof 字典) {
        if (Array.isArray(i) || i instanceof 字典) throw 运行错('字典的键不能是列表或字典', 行);
        o.设(i, v);
        return;
      }
      if (typeof o === 'string') throw 运行错('文本是不可修改的，不能给文本的某个字赋值', 行);
      throw 运行错(`${类型名(o)} 不能按下标赋值`, 行);
    }

    二元(op, L, R, 行) {
      if (op === '+') {
        if (是数(L) && 是数(R)) {
          if (是整数(L) && 是整数(R)) return 整数加(L, R);
          return 数值(L).加(数值(R));
        }
        if (typeof L === 'string' && typeof R === 'string') return L + R;
        if (Array.isArray(L) && Array.isArray(R)) return L.concat(R);
        if (typeof L === 'string' || typeof R === 'string') {
          throw 运行错(`文本不能和 ${类型名(typeof L === 'string' ? R : L)} 相加，可以写成 "共 {n} 个" 这样的插值`, 行);
        }
        throw 运行错(`${类型名(L)} 和 ${类型名(R)} 不能相加`, 行);
      }
      if (op === '-' || op === '*' || op === '/' || op === '%') {
        if (是数(L) && 是数(R)) {
          const 都整 = 是整数(L) && 是整数(R);
          if (op === '-') return 都整 ? 整数减(L, R) : 数值(L).减(数值(R));
          if (op === '*') return 都整 ? 整数乘(L, R) : 数值(L).乘(数值(R));
          if (op === '/') {
            if (是小数(R) ? R.是零() : R === 0) throw 运行错('除数不能为 0', 行);
            return 数值(L).除(数值(R));
          }
          if (是小数(R) ? R.是零() : R === 0) throw 运行错('取余的除数不能为 0', 行);
          if (都整) return 整数取余(L, R);   // Python 的 %：结果符号跟除数
          return 数值(L).取余(数值(R));
        }
        if (op === '*') {
          if (typeof L === 'string' && 是整数(R)) {
            if (R < 0) return '';
            return L.repeat(R);
          }
          if (typeof R === 'string' && 是整数(L)) {
            if (L < 0) return '';
            return R.repeat(L);
          }
          if (Array.isArray(L) && 是整数(R)) {
            let out = [];
            for (let i = 0; i < R; i += 1) out = out.concat(L);
            return out;
          }
        }
        throw 运行错(`${类型名(L)} 和 ${类型名(R)} 不能做 “${op}” 运算`, 行);
      }
      if (op === '==') return 相等(L, R);
      if (op === '!=') return !相等(L, R);
      const c = 比大小(L, R, 行);
      if (op === '>') return c > 0;
      if (op === '<') return c < 0;
      if (op === '>=') return c >= 0;
      if (op === '<=') return c <= 0;
      throw 运行错(`未知的运算符 “${op}”`, 行);
    }

    调用(fn, 实参, 名们, 行) {
      const 有命名 = 名们 && 名们.some((x) => x !== null);
      if (fn && fn.kind === '内置') {
        if (有命名) throw 运行错(`内置函数 “${fn.名}” 不支持关键字实参`, 行);
        if (实参.length < fn.最小 || 实参.length > fn.最大) {
          throw 运行错(`内置函数 “${fn.名}” 需要 ${fn.最小 === fn.最大 ? fn.最小 : fn.最小 + '..' + fn.最大} 个参数，实际传入 ${实参.length} 个`, 行);
        }
        return fn.fn(实参, this, 行);
      }
      if (fn && fn.kind === '函数') {
        let 实 = 实参.slice();
        if (有命名) {
          if (fn.变参 !== null) throw 运行错(`函数 “${fn.名}” 是可变参数函数，不支持关键字实参`, 行);
          const 固定 = fn.参数.length;
          if (实.length > 固定) throw 运行错(`函数 “${fn.名}” 需要 ${固定} 个参数，实际传入 ${实.length} 个`, 行);
          const 值 = 实.concat(new Array(固定 - 实.length).fill(null));
          const 已占 = fn.参数.slice(0, 实.length);
          const 看到 = new Set(已占);
          for (let i = 0; i < 实参.length; i += 1) {
            const nm = 名们[i];
            if (nm === null) continue;
            if (看到.has(nm)) throw 运行错(`参数 “${nm}” 重复给出`, 行);
            if (fn.参数.indexOf(nm) < 0) throw 运行错(`函数 “${fn.名}” 没有名为 “${nm}” 的参数`, 行);
            看到.add(nm);
            值[fn.参数.indexOf(nm)] = 实参[i];
          }
          实 = 值;
        }
        const 固定 = fn.变参 !== null ? fn.参数.length - 1 : fn.参数.length;
        if (fn.变参 === null) {
          if (实.length !== 固定) throw 运行错(`函数 “${fn.名}” 需要 ${固定} 个参数，实际传入 ${实.length} 个`, 行);
        } else if (实.length < 固定) {
          throw 运行错(`函数 “${fn.名}” 需要至少 ${固定} 个参数，实际传入 ${实.length} 个`, 行);
        }
        if (this.深度 >= 深度上限) throw 运行错(`调用层级太深（超过 ${深度上限} 层），可能是无限递归`, 行);
        const 局部 = new 环境(fn.闭包);
        for (let i = 0; i < 固定; i += 1) 局部.定义(fn.参数[i], 实[i]);
        if (fn.变参 !== null) 局部.定义(fn.变参, 实.slice(固定));
        this.深度 += 1;
        try {
          return this.执行(fn.块, 局部);
        } finally {
          this.深度 -= 1;
        }
      }
      throw 运行错(`${类型名(fn)} 不能像函数一样被调用`, 行);
    }

    安装内置(环境) {
      const 登 = (名, 最小, 最大, fn) => 环境.定义(名, 内置(名, 最小, 最大, fn));
      const 说 = (实参, vm) => { vm.写(实参.map(转文本).join(' ') + '\n'); return null; };

      登('打印', 0, 999, 说);
      登('说', 0, 999, 说);
      登('写错误', 0, 999, (实参, vm) => { vm.写错(实参.map(转文本).join(' ') + '\n'); return null; });
      登('输入', 0, 1, (实参, vm) => {
        if (实参.length) vm.写(转文本(实参[0]));
        return vm.取输入行();
      });
      登('输入行', 0, 0, (实参, vm) => {
        if (vm.输入位置 >= vm.输入文本.length && vm.输入文本 !== '') return null;
        return vm.取输入行();
      });
      登('长度', 1, 1, (实参, vm, 行) => {
        const v = 实参[0];
        if (typeof v === 'string') return 码点数组(v).length;
        if (Array.isArray(v)) return v.length;
        if (v instanceof 字典) return v.大小();
        throw 运行错(`${类型名(v)} 没有长度`, 行);
      });
      登('类型', 1, 1, (实参) => 类型名(实参[0]));
      登('转整数', 1, 1, (实参, vm, 行) => {
        const v = 实参[0];
        if (typeof v === 'boolean') return v ? 1 : 0;
        if (是整数(v)) return v;
        if (typeof v === 'bigint') return v;
        if (是小数(v)) {
          const 值 = v.指数 >= 0 ? v.系数 * 十的(v.指数) : v.系数 / 十的(-v.指数);
          return 安全整数(Number(值) * v.符号, 行);
        }
        if (typeof v === 'string') {
          const s = v.trim();
          if (/^[+-]?\d+$/.test(s)) return 造整数(BigInt(s));
          try {
            const d = 小数.从文本(s);
            const 值 = d.指数 >= 0 ? d.系数 * 十的(d.指数) : d.系数 / 十的(-d.指数);
            return 安全整数(Number(值) * d.符号, 行);
          } catch (e) {
            throw 运行错(`无法把文本 “${v}” 转成整数`, 行);
          }
        }
        throw 运行错(`${类型名(v)} 不能转成整数`, 行);
      });
      登('转小数', 1, 1, (实参, vm, 行) => {
        const v = 实参[0];
        if (typeof v === 'boolean') return 小数.从整数(v ? 1 : 0);
        if (是小数(v)) return v;
        if (是整数(v)) return 小数.从整数(v);
        if (typeof v === 'string') return 文本转小数(v.trim(), 行);
        throw 运行错(`${类型名(v)} 不能转成小数`, 行);
      });
      登('转文本', 1, 1, (实参) => 转文本(实参[0]));
      登('转布尔', 1, 1, (实参) => 真值(实参[0]));
      登('范围', 1, 3, (实参, vm, 行) => {
        let a = 1, b;
        if (实参.length === 1) b = vm.要整数(实参[0], '范围 的终点', 行);
        else { a = vm.要整数(实参[0], '范围 的起点', 行); b = vm.要整数(实参[1], '范围 的终点', 行); }
        const 步 = 实参.length > 2 ? vm.要整数(实参[2], '范围 的步长', 行) : 1;
        if (步 === 0) throw 运行错('范围 的步长不能为 0', 行);
        if (Math.floor((b - a) / 步) + 1 > 1000000) throw 运行错('范围 太大（超过 100 万个元素）', 行);
        const out = [];
        if (步 > 0) { for (let i = a; i <= b; i += 步) out.push(i); }
        else { for (let i = a; i >= b; i += 步) out.push(i); }
        return out;
      });

      登('求和', 1, 1, (实参, vm, 行) => {
        const l = vm.要列表(实参[0], '求和', 行);
        let 总 = 0;
        for (const x of l) {
          if (!是数(x)) throw 运行错(`求和 只能用于数字，列表里有 ${类型名(x)}`, 行);
          if (是整数(总) && 是整数(x)) 总 = 整数加(总, x); else 总 = 数值(总).加(数值(x));
        }
        return 总;
      });
      登('平均', 1, 1, (实参, vm, 行) => {
        const l = vm.要列表(实参[0], '平均', 行);
        if (!l.length) throw 运行错('不能对空列表求平均', 行);
        let 总 = 0;
        for (const x of l) {
          if (!是数(x)) throw 运行错(`求和 只能用于数字，列表里有 ${类型名(x)}`, 行);
          if (是整数(总) && 是整数(x)) 总 = 整数加(总, x); else 总 = 数值(总).加(数值(x));
        }
        return 数值(总).除(小数.从整数(l.length));
      });
      登('最大', 1, 1, (实参, vm, 行) => {
        const l = vm.要列表(实参[0], '最大', 行);
        if (!l.length) throw 运行错('不能对空列表求最大', 行);
        let 好 = l[0];
        for (let i = 1; i < l.length; i += 1) if (比大小(l[i], 好, 行) > 0) 好 = l[i];
        return 好;
      });
      登('最小', 1, 1, (实参, vm, 行) => {
        const l = vm.要列表(实参[0], '最小', 行);
        if (!l.length) throw 运行错('不能对空列表求最小', 行);
        let 好 = l[0];
        for (let i = 1; i < l.length; i += 1) if (比大小(l[i], 好, 行) < 0) 好 = l[i];
        return 好;
      });
      登('绝对值', 1, 1, (实参, vm, 行) => {
        const v = vm.要数字(实参[0], '绝对值', 行);
        return 是小数(v) ? v.绝对值() : Math.abs(v);
      });
      登('最大值', 2, 2, (实参, vm, 行) => {
        const a = vm.要数字(实参[0], '最大值', 行), b = vm.要数字(实参[1], '最大值', 行);
        return 比大小(a, b, 行) >= 0 ? a : b;
      });
      登('最小值', 2, 2, (实参, vm, 行) => {
        const a = vm.要数字(实参[0], '最小值', 行), b = vm.要数字(实参[1], '最小值', 行);
        return 比大小(a, b, 行) <= 0 ? a : b;
      });
      登('平方根', 1, 1, (实参, vm, 行) => {
        const v = vm.要数字(实参[0], '平方根', 行);
        if (比大小(v, 0, 行) < 0) throw 运行错('负数没有平方根', 行);
        const d = 数值(v);
        if (d.是零()) return 0;
        let coef = d.系数, exp = d.指数;
        if (exp % 2 !== 0) { coef *= 十; exp -= 1; }
        const m = Math.max(0, Math.ceil((60 - 位数(coef)) / 2));
        const s = 整数开方(coef * 十的(2 * m));
        return 舍入到有效位(new 小数(1, s, exp / 2 - m), 28);
      });
      登('幂', 2, 2, (实参, vm, 行) => {
        const a = vm.要数字(实参[0], '幂', 行), b = vm.要数字(实参[1], '幂', 行);
        if (!是整数(b)) throw 运行错('幂 的指数目前只支持整数（网页版没移植非整数幂）', 行);
        if (b > 10000 || b < -10000) throw 运行错('幂 的指数超出范围（±10000）', 行);
        if (是整数(a) && b >= 0) {
          let r = 1;
          for (let i = 0; i < b; i += 1) r = 整数乘(r, a);
          return r;
        }
        const 底 = 数值(a);
        let r = 小数.从整数(1);
        for (let i = 0; i < Math.abs(b); i += 1) r = r.乘(底);
        return b < 0 ? 小数.从整数(1).除(r) : r;
      });
      登('四舍五入', 1, 1, (实参, vm, 行) => {
        const v = vm.要数字(实参[0], '四舍五入', 行);
        if (!是小数(v)) return v;
        const q = v.量化(0, '半上');
        const 值 = q.指数 >= 0 ? q.系数 * 十的(q.指数) : q.系数;
        return 造整数(q.符号 < 0 ? -值 : 值);
      });
      登('保留', 2, 2, (实参, vm, 行) => {
        const v = vm.要数字(实参[0], '保留', 行);
        const n = vm.要整数(实参[1], '保留 的位数', 行);
        if (n < 0 || n > 28) throw 运行错('保留 的位数要在 0 到 28 之间', 行);
        return 数值(v).量化(n, '半上');
      });
      登('随机整数', 2, 2, (实参, vm, 行) => {
        const a = vm.要整数(实参[0], '随机整数', 行), b = vm.要整数(实参[1], '随机整数', 行);
        if (a > b) throw 运行错('随机整数 的起点不能大于终点', 行);
        return a + Math.floor(vm.随机() * (b - a + 1));
      });
      登('圆周率', 0, 0, () => 小数.从文本('3.141592653589793238462643383'));

      登('分割', 2, 2, (实参, vm, 行) => {
        const s = vm.要文本(实参[0], '分割', 行);
        const sep = vm.要文本(实参[1], '分割 的分隔符', 行);
        if (sep === '') throw 运行错('分割 的分隔符不能是空文本', 行);
        return s.split(sep);
      });
      登('连接', 1, 2, (实参, vm, 行) => {
        const l = vm.要列表(实参[0], '连接', 行);
        const sep = 实参.length > 1 ? 转文本(实参[1]) : '';
        return l.map(转文本).join(sep);
      });
      登('替换', 3, 3, (实参, vm, 行) => {
        const s = vm.要文本(实参[0], '替换', 行);
        const old = vm.要文本(实参[1], '替换 的旧文本', 行);
        const nw = vm.要文本(实参[2], '替换 的新文本', 行);
        if (old === '') throw 运行错('替换 的旧文本不能是空文本', 行);
        return s.split(old).join(nw);
      });
      登('去空格', 1, 1, (实参, vm, 行) => vm.要文本(实参[0], '去空格', 行).trim());
      登('子串', 2, 3, (实参, vm, 行) => {
        const s = 码点数组(vm.要文本(实参[0], '子串', 行));
        const 起 = vm.要整数(实参[1], '子串 的起点', 行);
        const 长 = 实参.length > 2 ? vm.要整数(实参[2], '子串 的长度', 行) : s.length - 起;
        if (起 < 0 || 起 > s.length) throw 运行错(`子串 的起点 ${起} 超出范围（长度 ${s.length}）`, 行);
        if (长 < 0) throw 运行错('子串 的长度不能是负数', 行);
        return s.slice(起, 起 + 长).join('');
      });
      登('子串位置', 3, 3, (实参, vm, 行) => {
        const s = vm.要文本(实参[0], '子串位置 的文本', 行);
        const needle = vm.要文本(实参[1], '子串位置 的 子', 行);
        const 起 = vm.要整数(实参[2], '子串位置 的 起点', 行);
        const A = 码点数组(s), B = 码点数组(needle);
        if (起 < 1 || 起 > A.length + 1) throw 运行错(`子串位置 的 起点 必须在 1..${A.length + 1}，实际是 ${起}`, 行);
        for (let i = 起 - 1; i + B.length <= A.length; i += 1) {
          let ok = true;
          for (let j = 0; j < B.length; j += 1) if (A[i + j] !== B[j]) { ok = false; break; }
          if (ok) return i + 1;
        }
        return 0;
      });
      登('文本重复次', 2, 2, (实参, vm, 行) => {
        const s = vm.要文本(实参[0], '文本重复次 的 文本', 行);
        const n = vm.要整数(实参[1], '文本重复次 的 次数', 行);
        if (n < 0 || n > 1000000) throw 运行错('文本重复次 的 次数 必须在 0..1000000', 行);
        return s.repeat(n);
      });
      登('包含', 2, 2, (实参, vm, 行) => {
        const 容 = 实参[0], 项 = 实参[1];
        if (typeof 容 === 'string') return 容.indexOf(转文本(项)) >= 0;
        if (Array.isArray(容)) return 容.some((x) => 相等(x, 项));
        if (容 instanceof 字典) return 容.有(项);
        throw 运行错(`${类型名(容)} 不支持 “包含” 判断`, 行);
      });
      登('显示宽', 1, 1, (实参, vm, 行) => {
        const s = vm.要文本(实参[0], '显示宽 的 文', 行);
        let w = 0;
        for (const ch of 码点数组(s)) w += 字符宽(ch);
        return w;
      });
      登('字符宽', 1, 1, (实参, vm, 行) => {
        const s = vm.要文本(实参[0], '字符宽 的 字', 行);
        const A = 码点数组(s);
        if (A.length !== 1) throw 运行错(`字符宽 的 字 必须是单个码点，实际是 ${A.length} 个码点`, 行);
        return 字符宽(A[0]);
      });
      登('按行切', 1, 1, (实参, vm, 行) => {
        const t = vm.要文本(实参[0], '按行切 的文本', 行);
        if (t === '') return [];
        const 部 = t.split('\n');
        if (部[部.length - 1] === '') 部.pop();
        return 部.map((p) => (p.endsWith('\r') ? p.slice(0, -1) : p));
      });
      登('行数', 1, 1, (实参, vm, 行) => {
        const t = vm.要文本(实参[0], '行数 的文本', 行);
        if (t === '') return 0;
        const 部 = t.split('\n');
        if (部[部.length - 1] === '') 部.pop();
        return 部.length;
      });

      /* ---- 虚拟文件系统（浏览器里没有真硬盘，用内存文件表代替） ---- */
      登('脚本', 0, 0, (实参, vm) => vm.主文件);
      登('目录', 1, 1, (实参, vm, 行) => {
        const p = vm.要文本(实参[0], '目录 的路径', 行).replace(/\/+$/, '');
        const i = p.lastIndexOf('/');
        return i <= 0 ? '' : p.slice(0, i);
      });
      登('拼接路径', 1, 8, (实参, vm, 行) => {
        const 段 = 实参.map((x) => vm.要文本(x, '拼接路径 的参数', 行)).filter((x) => x !== '');
        return 规范路径(段.join('/'));
      });
      登('文件存在', 1, 1, (实参, vm, 行) => vm.虚拟文件.has(规范路径(vm.要文本(实参[0], '文件存在 的路径', 行))));
      登('读取文件', 1, 1, (实参, vm, 行) => {
        const p = 规范路径(vm.要文本(实参[0], '读取文件 的路径', 行));
        if (!vm.虚拟文件.has(p)) throw 运行错(`读取文件 “${p}” 失败：不存在`, 行);
        return vm.虚拟文件.get(p);
      });
      登('写入文件', 2, 2, (实参, vm, 行) => {
        const p = 规范路径(vm.要文本(实参[0], '写入文件 的路径', 行));
        vm.虚拟文件.set(p, 转文本(实参[1]));
        return null;
      });
      登('追加写入', 2, 2, (实参, vm, 行) => {
        const p = 规范路径(vm.要文本(实参[0], '追加写入 的路径', 行));
        vm.虚拟文件.set(p, (vm.虚拟文件.get(p) || '') + 转文本(实参[1]));
        return null;
      });
      登('文件大小', 1, 1, (实参, vm, 行) => {
        const p = 规范路径(vm.要文本(实参[0], '文件大小 的路径', 行));
        if (!vm.虚拟文件.has(p)) throw 运行错(`文件大小 “${p}” 失败：不存在`, 行);
        return new TextEncoder().encode(vm.虚拟文件.get(p)).length;
      });
      登('生成JSON', 1, 1, (实参, vm, 行) => 转JSON(转JSON值(实参[0], vm, 行), ''));
      登('解析JSON', 1, 1, (实参, vm, 行) => {
        const t = vm.要文本(实参[0], '解析JSON 的文本', 行);
        let v;
        try { v = JSON.parse(t); } catch (e) { throw 运行错(`JSON 格式有误：${e.message}`, 行); }
        return 从JSON(v);
      });
      登('读取CSV', 1, 1, (实参, vm, 行) => {
        const p = 规范路径(vm.要文本(实参[0], '读取CSV 的路径', 行));
        if (!vm.虚拟文件.has(p)) throw 运行错(`读取CSV “${p}” 失败：不存在`, 行);
        let t = vm.虚拟文件.get(p);
        if (t.charCodeAt(0) === 0xfeff) t = t.slice(1);
        return 解析CSV(t);
      });
      登('写入CSV', 2, 2, (实参, vm, 行) => {
        const p = 规范路径(vm.要文本(实参[0], '写入CSV 的路径', 行));
        const 行们 = vm.要列表(实参[1], '写入CSV 的数据', 行);
        const 片段 = [];
        for (const 行 of 行们) {
          if (!Array.isArray(行)) throw 运行错('写入CSV 的每一行都应该是列表', 行);
          片段.push(行.map((x) => 转CSV字段(转文本(x))).join(','));
        }
        vm.虚拟文件.set(p, 片段.length ? 片段.join('\r\n') + '\r\n' : '');
        return null;
      });
      登('追加', 2, 2, (实参, vm, 行) => { vm.要列表(实参[0], '追加', 行).push(实参[1]); return null; });      登('追加全部', 2, 2, (实参, vm, 行) => {
        const 目标 = vm.要列表(实参[0], '追加全部 的 目标', 行);
        const 源 = vm.要列表(实参[1], '追加全部 的 源', 行);
        for (const x of (源 === 目标 ? 源.slice() : 源)) 目标.push(x);
        return null;
      });
      登('弹出', 1, 2, (实参, vm, 行) => {
        const l = vm.要列表(实参[0], '弹出', 行);
        if (!l.length) throw 运行错('不能从空列表中弹出元素', 行);
        if (实参.length > 1) {
          const i = vm.要整数(实参[1], '弹出 的位置', 行);
          if (i < 0 || i >= l.length) throw 运行错(`弹出 的位置 ${i} 超出范围（长度 ${l.length}）`, 行);
          return l.splice(i, 1)[0];
        }
        return l.pop();
      });
      登('插入', 3, 3, (实参, vm, 行) => {
        const l = vm.要列表(实参[0], '插入', 行);
        const i = vm.要整数(实参[1], '插入 的位置', 行);
        if (i < 0 || i > l.length) throw 运行错(`插入 的位置 ${i} 超出范围（长度 ${l.length}）`, 行);
        l.splice(i, 0, 实参[2]);
        return null;
      });
      登('删除', 2, 2, (实参, vm, 行) => {
        const l = vm.要列表(实参[0], '删除', 行);
        let i = vm.要整数(实参[1], '删除 的位置', 行);
        if (i < 0) i += l.length;
        if (i < 0 || i >= l.length) throw 运行错(`删除 的位置 ${实参[1]} 超出范围（长度 ${l.length}）`, 行);
        return l.splice(i, 1)[0];
      });
      登('排序', 1, 3, (实参, vm, 行) => {
        const l = vm.要列表(实参[0], '排序', 行);
        if (实参.length >= 2 && 实参[1] && (实参[1].kind === '函数' || 实参[1].kind === '内置')) {
          const 键 = 实参[1];
          const 倒 = 实参.length > 2 ? 真值(实参[2]) : false;
          const 装 = l.map((x, i) => ({ k: vm.调用(键, [x], [null], 行), i, x }));
          装.sort((p, q) => (倒 ? -比大小(p.k, q.k, 行) : 比大小(p.k, q.k, 行)) || (p.i - q.i));
          for (let i = 0; i < l.length; i += 1) l[i] = 装[i].x;
          return null;
        }
        const 倒 = 实参.length > 1 ? 真值(实参[1]) : false;
        const 装 = l.map((x, i) => ({ x, i }));
        装.sort((p, q) => (倒 ? -比大小(p.x, q.x, 行) : 比大小(p.x, q.x, 行)) || (p.i - q.i));
        for (let i = 0; i < l.length; i += 1) l[i] = 装[i].x;
        return null;
      });
      登('反转', 1, 1, (实参, vm, 行) => { vm.要列表(实参[0], '反转', 行).reverse(); return null; });
      登('键列表', 1, 1, (实参, vm, 行) => {
        if (!(实参[0] instanceof 字典)) throw 运行错(`键列表 需要字典，实际是 ${类型名(实参[0])}`, 行);
        return 实参[0].键们();
      });
      登('值列表', 1, 1, (实参, vm, 行) => {
        if (!(实参[0] instanceof 字典)) throw 运行错(`值列表 需要字典，实际是 ${类型名(实参[0])}`, 行);
        return 实参[0].值们();
      });
      登('删除键', 2, 2, (实参, vm, 行) => {
        if (!(实参[0] instanceof 字典)) throw 运行错(`删除键 需要字典，实际是 ${类型名(实参[0])}`, 行);
        if (!实参[0].有(实参[1])) throw 运行错(`字典里没有键 “${转文本(实参[1])}”`, 行);
        return 实参[0].删(实参[1]);
      });
      登('列表取片', 3, 3, (实参, vm, 行) => {
        const l = vm.要列表(实参[0], '列表取片 的 列表', 行);
        const a = vm.要整数(实参[1], '列表取片 的 起始', 行);
        const b = vm.要整数(实参[2], '列表取片 的 结束', 行);
        if (a < 0 || a > l.length) throw 运行错(`列表取片 的 起始 ${a} 超出范围（长度 ${l.length}）`, 行);
        if (b < a) throw 运行错('列表取片 的 结束 不能小于 起始', 行);
        if (b > l.length) throw 运行错(`列表取片 的 结束 ${b} 超出范围（长度 ${l.length}）`, 行);
        return l.slice(a, b);
      });
      登('列表重复', 2, 2, (实参, vm, 行) => {
        const l = vm.要列表(实参[0], '列表重复 的 列表', 行);
        const n = vm.要整数(实参[1], '列表重复 的 次数', 行);
        if (n < 0 || n > 1000) throw 运行错('列表重复 的 次数 必须在 0..1000', 行);
        let out = [];
        for (let i = 0; i < n; i += 1) out = out.concat(l);
        return out;
      });
    }
  }

  let 宽表缓存 = null;
  function 宽表() {
    if (宽表缓存 === null) {
      const 数 = 东亚宽表文.split(',').map(Number);
      const 起 = [], 止 = [], 值 = [];
      for (let i = 0; i + 2 < 数.length; i += 3) { 起.push(数[i]); 止.push(数[i + 1]); 值.push(数[i + 2]); }
      宽表缓存 = { 起, 止, 值 };
    }
    return 宽表缓存;
  }
  function 字符宽(ch) {
    const { 起, 止, 值 } = 宽表();
    const cp = ch.codePointAt(0);
    let lo = 0, hi = 起.length - 1;
    while (lo <= hi) {
      const mid = (lo + hi) >> 1;
      if (cp < 起[mid]) hi = mid - 1;
      else if (cp > 止[mid]) lo = mid + 1;
      else return 值[mid];
    }
    return 1;
  }

  /* --------------------------------------------------------------------------
   * 十、对外接口
   * ------------------------------------------------------------------------ */
  let 内置名缓存 = null;
  function 内置名清单() {
    if (内置名缓存 === null) {
      const vm = new 虚拟机({});
      内置名缓存 = Array.from(vm.全局.变量.keys());
    }
    return 内置名缓存;
  }

  function 编译(源, 选项) {
    const o = 选项 || {};
    const 文件名 = o.文件名 || 'main.han';
    const 结果 = { 文件名, 源行: 源.split('\n'), tokens: [], ast: null, 块: null, 诊断: [], 错误: null };
    try {
      结果.tokens = 词法分析(源, 文件名);
      结果.ast = new 语法分析器(结果.tokens, 文件名).解析程序();
      结果.块 = new 编译器().编译程序(结果.ast);
      结果.诊断 = 静态检查(结果.ast, 结果.源行, 内置名清单());
    } catch (e) {
      结果.错误 = (e && e.__汉言) ? e : 造错(String(e && e.message || e), 0, 0, '内部错误', 'E999');
      结果.错误.类别 = 结果.错误.类别 || '内部错误';
    }
    return 结果;
  }

  function 运行(源, 选项) {
    const o = 选项 || {};
    const r = 编译(源, o);
    const 出 = { ...r, 输出: '', 错误输出: '', 运行错误: null, 步数: 0 };
    if (r.错误) return 出;
    const vm = new 虚拟机(o);
    try {
      vm.运行(r.块);
    } catch (e) {
      出.运行错误 = (e && e.__汉言) ? e : 造错(String(e && e.message || e), 0, 0, '内部错误', 'E999');
    }
    出.输出 = vm.输出.join('');
    出.错误输出 = vm.错误输出.join('');
    出.步数 = vm.步数;
    出.虚拟文件快照 = {};
    for (const [k, v] of vm.虚拟文件) 出.虚拟文件快照[k] = v;
    return 出;
  }

  // IR 反汇编：给页面「中间代码」面板用
  function 反汇编(块, 前缀) {
    const 缩 = 前缀 || '';
    const 行们 = [];
    const 标签 = new Set();
    for (const a of 块.码) {
      if (a[0] === '跳') 标签.add(a[1]);
      else if (a[0] === '假则跳' || a[0] === '真则跳') 标签.add(a[2]);
      else if (a[0] === '尝试') 标签.add(a[1]);
    }
    const t = (i) => 't' + i;
    const 值 = (i) => (i === null || i === undefined ? '空' : t(i));
    行们.push(`${缩}函数 ${块.名}(${块.参数.join(', ')}${块.变参 ? (块.参数.length ? ', ' : '') + 块.变参 + '…' : ''})  寄存器 ${块.临时数} 个`);
    块.码.forEach((a, i) => {
      if (标签.has(i)) 行们.push(`${缩}L${i}:`);
      let 文;
      switch (a[0]) {
        case '常量': 文 = `${t(a[1])} = ${typeof a[2] === 'string' ? '「' + a[2] + '」' : a[2] instanceof 小数 ? a[2].平铺() : 转文本(a[2])}`; break;
        case '读名': 文 = `${t(a[1])} = ${a[2]}`; break;
        case '转存': 文 = `${t(a[1])} = ${t(a[2])}`; break;
        case '二元': 文 = `${t(a[1])} = ${t(a[3])} ${a[2]} ${t(a[4])}`; break;
        case '一元': 文 = `${t(a[1])} = ${a[2]} ${t(a[3])}`; break;
        case '调用': {
          const 参 = a[3].map((x, k) => (a[4][k] ? a[4][k] + ': ' : '') + t(x)).join(', ');
          文 = `${t(a[1])} = 调用 ${t(a[2])}(${参})`;
          break;
        }
        case '下标': 文 = `${t(a[1])} = ${t(a[2])}[${t(a[3])}]`; break;
        case '取键': 文 = `${t(a[1])} = ${t(a[2])}.${a[3]}`; break;
        case '列表': 文 = `${t(a[1])} = [${a[2].map(t).join(', ')}]`; break;
        case '字典': 文 = `${t(a[1])} = {${a[2].map((k, i2) => t(k) + ': ' + t(a[3][i2])).join(', ')}}`; break;
        case '插值': 文 = `${t(a[1])} = 插值 ${a[2].map((p) => (typeof p === 'string' ? '「' + p + '」' : t(p))).join('')}`; break;
        case '赋值名': 文 = `${a[1]} = ${t(a[2])}`; break;
        case '赋值下标': 文 = `${t(a[1])}[${t(a[2])}] = ${t(a[3])}`; break;
        case '赋值键': 文 = `${t(a[1])}.${a[2]} = ${t(a[3])}`; break;
        case '跳': 文 = `跳到 L${a[1]}`; break;
        case '假则跳': 文 = `若假(${t(a[1])}) 跳到 L${a[2]}`; break;
        case '真则跳': 文 = `若真(${t(a[1])}) 跳到 L${a[2]}`; break;
        case '返回': 文 = a[1] === null ? '返回 空' : `返回 ${t(a[1])}`; break;
        case '函数': 文 = `装函数 ${a[1]}`; break;
        case '尝试': 文 = `尝试开始 捕获到 L${a[1]}`; break;
        case '结束尝试': 文 = '尝试结束'; break;
        case '绑定错误': 文 = `错误 → ${a[1]}`; break;
        case '引入': 文 = `引用 「${a[1]}」`; break;
        case '序列': 文 = `${t(a[1])} = 序列(${t(a[2])})`; break;
        case '取项': 文 = `${t(a[1])} = ${t(a[2])}[${t(a[3])}]`; break;
        case '长度': 文 = `${t(a[1])} = 长度(${t(a[2])})`; break;
        case '小于': 文 = `${t(a[1])} = ${t(a[2])} < ${t(a[3])}`; break;
        case '自增': 文 = `${t(a[1])} += 1`; break;
        case '范围': 文 = `${t(a[1])} = 范围(${t(a[2])}, ${t(a[3])}, ${t(a[4])})`; break;
        case '检查次数': 文 = `${t(a[1])} = 重复次数(${t(a[2])})`; break;
        default: 文 = a.join(' ');
      }
      行们.push(`${缩}  ${String(i).padStart(3, ' ')}  ${文}`);
      if (a[0] === '函数') 行们.push(...反汇编(a[2], 缩 + '    '));
    });
    return 行们;
  }

  const 引擎 = { 编译, 运行, 反汇编, 词法分析, 语法分析, 静态检查, 虚拟机, 小数, 转文本, 类型名, 内置名清单, 诊断改法, 诊断人话, 字符宽 };

  if (typeof module !== 'undefined' && module.exports) module.exports = 引擎;
  全局.汉言引擎 = 引擎;
})(typeof globalThis !== 'undefined' ? globalThis : this);
