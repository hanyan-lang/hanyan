/* 汉言原生运行时 · hy_rt.h
 * 单头文件，无第三方依赖；静态链接后运行期不依赖 Python 或任何语言运行时。
 *
 * 数值内核：十进制定点。
 *   小数以 __int128 存放“放大 10^12 倍”的整数，加减与比较完全精确；
 *   乘除带溢出检查，除法逐位生成 12 位小数（半进位舍入）。
 *   因此 0.1 + 0.2 等于 0.3 为真，不再是二进制浮点。
 */
#ifndef HY_RT_H
#define HY_RT_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <math.h>
#include <time.h>
#include <setjmp.h>
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdatomic.h>
#include <fcntl.h>
#ifdef _WIN32
/* Windows（PE32+ .exe）：POSIX 接口由 hy_win.h 用 Win32 API 复刻 */
#include "hy_win.h"
#else
#include <dirent.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <pthread.h>
#include <poll.h>
#include <signal.h>
#include <termios.h>
#include <sys/wait.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#endif

typedef enum { HY_NIL, HY_INT, HY_DEC, HY_BOOL, HY_STR, HY_LIST, HY_DICT, HY_FUNC } HyKind;

#define HY_SCALE 28
#define HY_NL 12
#define HY_BASE 1000000000u
#define HY_MAXL (HY_NL * 2 + 4)
typedef struct { uint32_t w[HY_NL]; int sign; } hy_dec;

typedef struct HyVal HyVal;
typedef struct {
    long long len, cap;
    HyVal *items;
} HyList;

typedef struct HyDict HyDict;
typedef struct HyPair HyPair;
typedef struct HyCell HyCell;
typedef struct HyClosure HyClosure;

struct HyVal {
    HyKind k;
    union {
        long long i;
        hy_dec d;
        int b;
        char *s;
        HyList *l;
        HyDict *dc;
        HyClosure *fn;
    } u;
};

struct HyPair { HyVal key, val; };
struct HyDict {
    long long len, cap;
    HyPair *items;      /* 插入序，遍历/键列表/值列表都靠它 */
    long long hcap;     /* 哈希索引槽数，2 的幂 */
    long long *hidx;    /* 槽 → 元素下标 + 1，0 表示空（T112） */
};

/* 闭包：函数值 = 一个闭包对象。
 *   fn      —— 真正干活的原生函数，self 指回本闭包
 *   ups     —— 被捕获的变量（每个变量一个堆上的单元 HyCell）
 *   nparams —— 参数个数，调用时检查
 * 捕获单元指向堆，所以内层函数改写外层变量、多个闭包各自持有独立变量都成立。 */
struct HyCell { HyVal v; };
struct HyClosure {
    HyVal (*fn)(HyClosure *self, long long argc, HyVal *argv);
    long long nparams;
    long long varargs;      /* 1 = 末尾是可变参数，argc 可以多于 nparams */
    long long nups;
    HyCell **ups;
    char *name;
    const char **param_names;   /* 形参名表（T43 关键字实参用；变参/匿名闭包可为 NULL） */
};


static char *hy_to_text(HyVal v);
static char *hy_dict_text(HyVal v);
static int hy_cmp(HyVal a, HyVal b);
static long long hy_lenv(HyVal v);
static int hy_truthy(HyVal v);
static int hy_is_num(HyVal v);

static int hy_argc_ = 0;
static char **hy_argv_ = NULL;

/* ---------- 内存统计与上限（T54a） ----------
 * 计数口径：hy_alloc 每笔申请、HyBuf 每次扩容的增量。对象从不释放（T51 未做），
 * 所以「已用」是累计申请量，不是活对象量；上限一旦触发就自动关闭，
 * 避免后续每一笔申请都再次报错（与解释器侧的自动关闭一致）。 */
static size_t hy_mem_used_ = 0;
static size_t hy_mem_peak_ = 0;
static long long hy_mem_limit_ = 0;
/* T54b：策略 0 = 报错（默认，触发即关上限并抛错）；1 = 降级（硬预算，拒绝构建追加，不抛错）。
 * 降级模式的预算口径与解释器对齐：只算「构建器已追加的 UTF-8 字节」（hy_mem_appended_），
 * 不是 hy_mem_used_（原生 已用 统计全部堆申请，与解释器不可比）。 */
static int hy_mem_policy_ = 0;
static size_t hy_mem_appended_ = 0;
static long long hy_mem_refused_ = 0;

static void hy_error(const char *msg);

static void hy_mem_note(size_t n) {
    hy_mem_used_ += n;
    if (hy_mem_used_ > hy_mem_peak_) hy_mem_peak_ = hy_mem_used_;
    if (hy_mem_policy_ == 0 && hy_mem_limit_ > 0 && (long long)hy_mem_used_ > hy_mem_limit_) {
        hy_mem_limit_ = 0;
        hy_error("超出内存上限");
    }
}

static void *hy_alloc(size_t n) {
    hy_mem_note(n);
    void *p = malloc(n);
    if (!p) { fprintf(stderr, "内存不足\n"); exit(1); }
    return p;
}

static HyVal hy_nil(void) { HyVal v; v.k = HY_NIL; v.u.i = 0; return v; }
static HyVal hy_int(long long x) { HyVal v; v.k = HY_INT; v.u.i = x; return v; }
static HyVal hy_bool(int x) { HyVal v; v.k = HY_BOOL; v.u.b = x ? 1 : 0; return v; }

/* 错误捕获：setjmp/longjmp，捕获点是一个 HyErrScope 栈。
 * 没有捕获点时按解释器格式打印到 stderr 并退出（带行号）。 */
typedef struct HyErrScope {
    jmp_buf jb;
    struct HyErrScope *prev;
    long long depth;   /* 进入该捕获点时的调用深度（T55），catch 时恢复 */
    long long prof;    /* 进入该捕获点时的剖析栈深度（T749），catch 时恢复 */
} HyErrScope;

static char *hy_strdup(const char *s);

/* __thread：并发（T23a）之后每个线程必须有自己的捕获点栈与行号，
 * 否则 B 线程报错会 longjmp 进 A 线程的 jmp_buf（跨线程跳转 = 未定义行为）。 */
static __thread HyErrScope *hy_err_top = NULL;
static __thread int hy_line_ = 0;       /* 当前执行到的源码行，由生成的代码写入 */
static __thread char *hy_err_msg_ = NULL;
static __thread int hy_err_line_ = 0;

static void hy_error(const char *msg) {
    if (hy_err_top) {
        free(hy_err_msg_);
        hy_err_msg_ = hy_strdup(msg);
        hy_err_line_ = hy_line_;
        longjmp(hy_err_top->jb, 1);
    }
    fflush(stdout);
    if (hy_line_ > 0) fprintf(stderr, "运行时错误（第 %d 行）：%s\n", hy_line_, msg);
    else fprintf(stderr, "运行时错误：%s\n", msg);
    exit(1);
}

static char *hy_strdup(const char *s) {
    size_t n = strlen(s);
    char *p = (char *)hy_alloc(n + 1);
    memcpy(p, s, n + 1);
    return p;
}

static HyVal hy_str(const char *s) { HyVal v; v.k = HY_STR; v.u.s = hy_strdup(s); return v; }
static HyVal hy_str_own(char *s) { HyVal v; v.k = HY_STR; v.u.s = s; return v; }

/* ---------- 闭包与函数值 ---------- */
static HyCell *hy_cell_new(HyVal v) {
    HyCell *c = (HyCell *)hy_alloc(sizeof(HyCell));
    c->v = v;
    return c;
}
static HyVal hy_cell_get(HyCell *c) { return c->v; }
static void hy_cell_set(HyCell *c, HyVal v) { c->v = v; }

static HyVal hy_closure_make(HyVal (*fn)(HyClosure *, long long, HyVal *), const char *name,
                             long long nparams, long long nups, HyCell **ups) {
    HyClosure *c = (HyClosure *)hy_alloc(sizeof(HyClosure));
    c->fn = fn;
    c->name = hy_strdup(name);
    c->nparams = nparams;
    c->varargs = 0;
    c->param_names = NULL;
    c->nups = nups;
    if (nups > 0 && ups) {
        c->ups = (HyCell **)hy_alloc(sizeof(HyCell *) * (size_t)nups);
        for (long long i = 0; i < nups; ++i) c->ups[i] = ups[i];
    } else {
        c->ups = NULL;
    }
    HyVal v;
    v.k = HY_FUNC;
    v.u.fn = c;
    return v;
}

/* 带形参名表的闭包构造：关键字实参（T43）要靠它把键名映射到位置。 */
static HyVal hy_closure_make_named(HyVal (*fn)(HyClosure *, long long, HyVal *), const char *name,
                                   long long nparams, long long nups, HyCell **ups,
                                   const char **param_names) {
    HyVal v = hy_closure_make(fn, name, nparams, nups, ups);
    v.u.fn->param_names = param_names;
    return v;
}

static HyVal hy_call(HyVal f, long long argc, HyVal *argv) {
    if (f.k != HY_FUNC) hy_error("这个值不能像函数一样被调用");
    HyClosure *c = f.u.fn;
    if (c->varargs ? argc < c->nparams : argc != c->nparams) {
        char buf[256];
        if (c->varargs)
            snprintf(buf, sizeof buf, "函数 “%s” 需要至少 %lld 个参数，实际传入 %lld 个",
                     c->name, c->nparams, argc);
        else
            snprintf(buf, sizeof buf, "函数 “%s” 需要 %lld 个参数，实际传入 %lld 个",
                     c->name, c->nparams, argc);
        hy_error(buf);
    }
    return c->fn(c, argc, argv);
}

/* 关键字实参调用（T43）：位置实参先占前 npos 个形参，其余按键名落位。
 * 错误文案与解释器逐字一致。 */
static HyVal hy_call_kw(HyVal f, long long npos, HyVal *pos,
                        long long nkw, const char **kn, HyVal *kv) {
    if (f.k != HY_FUNC) hy_error("这个值不能像函数一样被调用");
    HyClosure *c = f.u.fn;
    char buf[256];
    if (c->varargs) {
        snprintf(buf, sizeof buf, "函数 “%s” 是可变参数函数，不支持关键字实参", c->name);
        hy_error(buf);
    }
    long long total = npos + nkw;
    if (npos > c->nparams) {
        snprintf(buf, sizeof buf, "函数 “%s” 需要 %lld 个参数，实际传入 %lld 个",
                 c->name, c->nparams, total);
        hy_error(buf);
    }
    if (nkw > 0 && c->param_names == NULL) {
        snprintf(buf, sizeof buf, "函数 “%s” 不接受关键字实参", c->name);
        hy_error(buf);
    }
    long long n = c->nparams > 0 ? c->nparams : 1;
    HyVal *argv = (HyVal *)hy_alloc(sizeof(HyVal) * (size_t)n);
    char *filled = (char *)hy_alloc((size_t)n);
    for (long long i = 0; i < c->nparams; ++i) filled[i] = 0;
    for (long long i = 0; i < npos; ++i) { argv[i] = pos[i]; filled[i] = 1; }
    for (long long i = 0; i < nkw; ++i) {
        long long idx = -1;
        for (long long j = 0; j < c->nparams; ++j)
            if (strcmp(c->param_names[j], kn[i]) == 0) { idx = j; break; }
        if (idx < 0) {
            snprintf(buf, sizeof buf, "函数 “%s” 没有名为 “%s” 的参数", c->name, kn[i]);
            hy_error(buf);
        }
        if (filled[idx]) {
            snprintf(buf, sizeof buf, "参数 “%s” 重复给出", kn[i]);
            hy_error(buf);
        }
        argv[idx] = kv[i];
        filled[idx] = 1;
    }
    if (total != c->nparams) {
        snprintf(buf, sizeof buf, "函数 “%s” 需要 %lld 个参数，实际传入 %lld 个",
                 c->name, c->nparams, total);
        hy_error(buf);
    }
    return hy_call(f, c->nparams, argv);
}


static HyList *hy_list_new(void) {
    HyList *l = (HyList *)hy_alloc(sizeof(HyList));
    l->len = 0; l->cap = 4;
    l->items = (HyVal *)hy_alloc(sizeof(HyVal) * (size_t)l->cap);
    return l;
}

static HyVal hy_list(void) { HyVal v; v.k = HY_LIST; v.u.l = hy_list_new(); return v; }

static void hy_list_push(HyVal list, HyVal item) {
    if (list.k != HY_LIST) hy_error("只有列表可以追加元素");
    HyList *l = list.u.l;
    if (l->len == l->cap) {
        l->cap *= 2;
        HyVal *n = (HyVal *)hy_alloc(sizeof(HyVal) * (size_t)l->cap);
        memcpy(n, l->items, sizeof(HyVal) * (size_t)l->len);
        l->items = n;
    }
    l->items[l->len++] = item;
}

/* 可变参数打包：把 argv 里第 from 个之后的实参收成一个列表（0 个时给空列表）。 */
static HyVal hy_list_pack(long long n, HyVal *items) {
    HyVal list = hy_list();
    for (long long i = 0; i < n; ++i) hy_list_push(list, items[i]);
    return list;
}

/* 可变参数函数值的构造：nparams 只算固定参数，多出来的实参由被调函数自己打包。 */
static HyVal hy_closure_make_va(HyVal (*fn)(HyClosure *, long long, HyVal *), const char *name,
                                long long nparams, long long nups, HyCell **ups) {
    HyVal v = hy_closure_make(fn, name, nparams, nups, ups);
    v.u.fn->varargs = 1;
    return v;
}

/* ---------- 十进制（多精度定点，28 位小数） ----------
 * 值 = sign * mag / 10^28；mag 用 12 个 1e9 进制“肢体”表示，可容纳 108 位十进制。
 * 全部加减乘除都在整数域完成，不经过二进制浮点。
 */

static void hy_big_zero(uint32_t *a) { for (int i = 0; i < HY_NL; ++i) a[i] = 0; }

static int hy_big_is_zero(const uint32_t *a) {
    for (int i = 0; i < HY_NL; ++i) if (a[i]) return 0;
    return 1;
}

static int hy_big_cmp_abs(const uint32_t *a, const uint32_t *b) {
    for (int i = HY_NL - 1; i >= 0; --i) if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}

static int hy_big_add_abs(uint32_t *r, const uint32_t *a, const uint32_t *b) {
    uint32_t carry = 0;
    for (int i = 0; i < HY_NL; ++i) {
        uint32_t s = a[i] + b[i] + carry;
        if (s >= HY_BASE) { s -= HY_BASE; carry = 1; } else carry = 0;
        r[i] = s;
    }
    return carry;
}

static void hy_big_sub_abs(uint32_t *r, const uint32_t *a, const uint32_t *b) {
    uint32_t borrow = 0;
    for (int i = 0; i < HY_NL; ++i) {
        int64_t cur = (int64_t)a[i] - (int64_t)b[i] - (int64_t)borrow;
        if (cur < 0) { cur += HY_BASE; borrow = 1; } else borrow = 0;
        r[i] = (uint32_t)cur;
    }
}

static int hy_big_mul_small(uint32_t *a, uint32_t m) {
    uint64_t carry = 0;
    for (int i = 0; i < HY_NL; ++i) {
        uint64_t cur = (uint64_t)a[i] * m + carry;
        a[i] = (uint32_t)(cur % HY_BASE);
        carry = cur / HY_BASE;
    }
    return carry != 0;
}

static int hy_big_add_small(uint32_t *a, uint32_t d) {
    uint64_t cur = (uint64_t)a[0] + d;
    a[0] = (uint32_t)(cur % HY_BASE);
    uint32_t carry = (uint32_t)(cur / HY_BASE);
    for (int i = 1; i < HY_NL && carry; ++i) {
        uint64_t c = (uint64_t)a[i] + carry;
        a[i] = (uint32_t)(c % HY_BASE);
        carry = (uint32_t)(c / HY_BASE);
    }
    return carry != 0;
}

static uint32_t hy_big_div_small(uint32_t *a, uint32_t d) {
    uint64_t rem = 0;
    for (int i = HY_NL - 1; i >= 0; --i) {
        uint64_t cur = rem * HY_BASE + a[i];
        a[i] = (uint32_t)(cur / d);
        rem = cur % d;
    }
    return (uint32_t)rem;
}

/* 通用多精度比较/加减（长度可变，最多 HY_MAXL） */
static int hy_cmp_arr(const uint32_t *a, int an, const uint32_t *b, int bn) {
    while (an > 1 && a[an - 1] == 0) --an;
    while (bn > 1 && b[bn - 1] == 0) --bn;
    if (an != bn) return an < bn ? -1 : 1;
    for (int i = an - 1; i >= 0; --i) if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}

static void hy_add_arr(uint32_t *r, int *rn, const uint32_t *a, int an, const uint32_t *b, int bn) {
    int n = an > bn ? an : bn;
    uint32_t carry = 0;
    for (int i = 0; i < n; ++i) {
        uint32_t x = i < an ? a[i] : 0, y = i < bn ? b[i] : 0;
        uint32_t s = x + y + carry;
        if (s >= HY_BASE) { s -= HY_BASE; carry = 1; } else carry = 0;
        r[i] = s;
    }
    if (carry) r[n++] = carry;
    *rn = n;
}

static void hy_sub_arr(uint32_t *r, const uint32_t *a, int an, const uint32_t *b, int bn) {
    int64_t borrow = 0;
    for (int i = 0; i < an; ++i) {
        int64_t cur = (int64_t)a[i] - (i < bn ? (int64_t)b[i] : 0) - borrow;
        if (cur < 0) { cur += HY_BASE; borrow = 1; } else borrow = 0;
        r[i] = (uint32_t)cur;
    }
}

static void hy_mul_1_n(uint32_t *r, int *rn, const uint32_t *a, int an, uint32_t m) {
    uint64_t carry = 0;
    for (int i = 0; i < an; ++i) {
        uint64_t cur = (uint64_t)a[i] * m + carry;
        r[i] = (uint32_t)(cur % HY_BASE);
        carry = cur / HY_BASE;
    }
    if (carry) { r[an] = (uint32_t)carry; *rn = an + 1; }
    else { r[an] = 0; *rn = an; }
}

static void hy_big_mul(uint32_t *r, const uint32_t *a, const uint32_t *b) {
    for (int i = 0; i < HY_NL * 2; ++i) r[i] = 0;
    for (int i = 0; i < HY_NL; ++i) {
        if (!a[i]) continue;
        uint64_t carry = 0;
        for (int j = 0; j < HY_NL; ++j) {
            uint64_t cur = (uint64_t)r[i + j] + (uint64_t)a[i] * b[j] + carry;
            r[i + j] = (uint32_t)(cur % HY_BASE);
            carry = cur / HY_BASE;
        }
        r[i + HY_NL] = (uint32_t)carry;
    }
}

/* 长除法：q = floor(a / b)，rem 为余数；逐位二分试商，不依赖浮点 */
static void hy_big_divmod_wide(uint32_t *q, int *qn, uint32_t *rem, int *rn,
                               const uint32_t *a, int an, const uint32_t *b, int bn) {
    uint32_t r[HY_MAXL]; int rl = 1;
    r[0] = 0;
    for (int i = an - 1; i >= 0; --i) {
        for (int j = rl; j > 0; --j) r[j] = r[j - 1];
        r[0] = a[i];
        ++rl;
        while (rl > 1 && r[rl - 1] == 0) --rl;
        uint32_t lo = 0, hi = HY_BASE - 1, best = 0;
        uint32_t prod[HY_MAXL]; int pl = 1; prod[0] = 0;
        while (1) {
            uint32_t mid = lo + (uint32_t)(((uint64_t)hi - lo) / 2);
            hy_mul_1_n(prod, &pl, b, bn, mid);
            int c = hy_cmp_arr(prod, pl, r, rl);
            if (c <= 0) {
                best = mid;
                if (mid == HY_BASE - 1) break;
                lo = mid + 1;
            } else {
                if (mid == 0) break;
                hi = mid - 1;
            }
            if (lo > hi) break;
        }
        hy_mul_1_n(prod, &pl, b, bn, best);
        hy_sub_arr(r, r, rl, prod, pl);
        while (rl > 1 && r[rl - 1] == 0) --rl;
        q[i] = best;
    }
    *qn = an;
    while (*qn > 1 && q[*qn - 1] == 0) --(*qn);
    for (int i = 0; i < rl; ++i) rem[i] = r[i];
    *rn = rl;
}

/* 2*rem 与 div 比较：判断是否达到“半个单位” */
static int hy_cmp2_rem(const uint32_t *rem, int rn, const uint32_t *div, int dn) {
    uint32_t r2[HY_MAXL]; int rn2;
    hy_add_arr(r2, &rn2, rem, rn, rem, rn);
    return hy_cmp_arr(r2, rn2, div, dn);
}

static void hy_big_inc(uint32_t *a) {
    if (hy_big_add_small(a, 1)) hy_error("小数超出范围");
}

static hy_dec hy_dec_zero(void) { hy_dec d; hy_big_zero(d.w); d.sign = 0; return d; }

static hy_dec hy_dec_from_ll(long long x) {
    hy_dec d = hy_dec_zero();
    uint64_t u = x < 0 ? (uint64_t)(-x) : (uint64_t)x;
    for (int i = 0; i < HY_NL && u; ++i) { d.w[i] = (uint32_t)(u % HY_BASE); u /= HY_BASE; }
    /* 放大 1e28 = 1e9^3 × 10 */
    for (int i = 0; i < 3; ++i) if (hy_big_mul_small(d.w, HY_BASE)) hy_error("小数超出范围");
    if (hy_big_mul_small(d.w, 10)) hy_error("小数超出范围");
    d.sign = hy_big_is_zero(d.w) ? 0 : (x < 0 ? -1 : 1);
    return d;
}

static hy_dec hy_dec_normalize(hy_dec d) { if (hy_big_is_zero(d.w)) d.sign = 0; return d; }

static int hy_big_digits(const uint32_t *a) {
    int i = HY_NL - 1;
    while (i > 0 && a[i] == 0) --i;
    if (a[i] == 0) return 0;
    uint32_t v = a[i]; int d = 0;
    while (v) { v /= 10; ++d; }
    return i * 9 + d;
}

/* 10^k 的肢体表示（k <= 108） */
static void hy_big_pow10(uint32_t *out, int k) {
    hy_big_zero(out);
    out[0] = 1;
    for (int i = 0; i < k; ++i) {
        if (hy_big_mul_small(out, 10)) hy_error("指数超出范围");
    }
}

/* 与解释器的 prec=28 对齐：超过 28 位有效数字时按“半偶舍入”去掉低位 */
static hy_dec hy_dec_round_sig(hy_dec d) {
    int D = hy_big_digits(d.w);
    if (D <= 28) return d;
    int k = D - 28;
    uint32_t div[HY_NL];
    hy_big_pow10(div, k);
    uint32_t q[HY_NL]; hy_big_zero(q);
    uint32_t rem[HY_MAXL]; int qn, rn;
    hy_big_divmod_wide(q, &qn, rem, &rn, d.w, HY_NL, div, HY_NL);
    int c = hy_cmp2_rem(rem, rn, div, HY_NL);
    if (c > 0 || (c == 0 && (q[0] & 1))) hy_big_inc(q);
    uint32_t prod[HY_NL * 2];
    hy_big_mul(prod, q, div);
    hy_dec out = hy_dec_zero();
    for (int i = 0; i < HY_NL; ++i) out.w[i] = prod[i];
    for (int i = HY_NL; i < HY_NL * 2; ++i) if (prod[i]) hy_error("小数超出范围");
    out.sign = d.sign;
    return hy_dec_normalize(out);
}


static HyVal hy_dec_parse(const char *s) {
    const char *p = s;
    int neg = 0;
    if (*p == '+' || *p == '-') { neg = (*p == '-'); ++p; }
    hy_dec d = hy_dec_zero();
    int any = 0, fd = 0, round_up = 0;
    while (*p >= '0' && *p <= '9') {
        if (hy_big_mul_small(d.w, 10) || hy_big_add_small(d.w, (uint32_t)(*p - '0')))
            hy_error("小数字面量超出范围");
        any = 1; ++p;
    }
    if (*p == '.') {
        ++p;
        while (*p >= '0' && *p <= '9') {
            if (fd < HY_SCALE) {
                if (hy_big_mul_small(d.w, 10) || hy_big_add_small(d.w, (uint32_t)(*p - '0')))
                    hy_error("小数字面量超出范围");
                ++fd;
            } else if (fd == HY_SCALE) {
                round_up = (*p >= '5');
                ++fd;
            } else ++fd;
            any = 1; ++p;
        }
    }
    for (; fd < HY_SCALE; ++fd) if (hy_big_mul_small(d.w, 10)) hy_error("小数字面量超出范围");
    if (round_up) hy_big_inc(d.w);
    if (!any) hy_error("小数字面量格式不对");
    d.sign = neg && !hy_big_is_zero(d.w) ? -1 : (hy_big_is_zero(d.w) ? 0 : 1);
    HyVal out; out.k = HY_DEC; out.u.d = d;
    return out;
}

static void hy_dec_format(char *buf, size_t cap, hy_dec v) {
    if (hy_big_is_zero(v.w)) { snprintf(buf, cap, "0"); return; }
    /* 与解释器一致：显示时四舍五入到 12 位小数（HALF_UP） */
    uint32_t div[HY_NL]; hy_big_zero(div); div[1] = 10000000u; /* 1e16 */
    uint32_t q[HY_NL]; hy_big_zero(q);
    uint32_t rem[HY_MAXL]; int qn, rn;
    hy_big_divmod_wide(q, &qn, rem, &rn, v.w, HY_NL, div, 2);
    if (hy_cmp2_rem(rem, rn, div, 2) >= 0) hy_big_inc(q);

    /* 把 q（放大 1e12）逐位取出来 */
    char digits[HY_NL * 9 + 4];
    int dn = 0;
    uint32_t tmp[HY_NL];
    for (int i = 0; i < HY_NL; ++i) tmp[i] = q[i];
    while (!hy_big_is_zero(tmp) && dn < (int)sizeof(digits) - 2)
        digits[dn++] = (char)('0' + (int)hy_big_div_small(tmp, 10));

    if (dn == 0) { snprintf(buf, cap, "0"); return; }

    char out[300]; int on = 0;
    if (v.sign < 0) out[on++] = '-';
    if (dn <= 12) out[on++] = '0';
    else for (int i = dn - 1; i >= 12; --i) out[on++] = digits[i];

    char frac[13];
    for (int j = 0; j < 12; ++j) {
        int pos = 11 - j;  /* 10^(11-j) 位 */
        frac[j] = (pos < dn) ? digits[pos] : '0';
    }
    frac[12] = 0;
    int flen = 12;
    while (flen > 0 && frac[flen - 1] == '0') --flen;
    if (flen > 0) { out[on++] = '.'; memcpy(out + on, frac, (size_t)flen); on += flen; }
    out[on] = 0;
    snprintf(buf, cap, "%s", out);
}

/* T773：定点文本——HALF_UP 到 places 位（0..12），固定保留 places 位小数（不省略末尾 0）。
   与 hy_dec_format 的区别：这里不裁尾零，小数位数由调用方钉死（JSON/CSV 定宽输出用）。 */
static void hy_dec_format_places(char *buf, size_t cap, hy_dec v, int places) {
    int k = HY_SCALE - places;
    uint32_t div[HY_NL]; hy_big_zero(div);
    hy_big_pow10(div, k);
    uint32_t q[HY_NL]; hy_big_zero(q);
    uint32_t rem[HY_MAXL]; int qn, rn;
    hy_big_divmod_wide(q, &qn, rem, &rn, v.w, HY_NL, div, HY_NL);
    if (hy_cmp2_rem(rem, rn, div, HY_NL) >= 0) hy_big_inc(q);

    char digits[HY_NL * 9 + 4];
    int dn = 0;
    uint32_t tmp[HY_NL];
    for (int i = 0; i < HY_NL; ++i) tmp[i] = q[i];
    while (!hy_big_is_zero(tmp) && dn < (int)sizeof(digits) - 2)
        digits[dn++] = (char)('0' + (int)hy_big_div_small(tmp, 10));

    char out[440]; int on = 0;
    if (v.sign < 0) out[on++] = '-';
    if (dn > places) {
        for (int i = dn - 1; i >= places; --i) out[on++] = digits[i];
    } else {
        out[on++] = '0';
    }
    if (places > 0) {
        out[on++] = '.';
        for (int j = places - 1; j >= 0; --j)
            out[on++] = (j < dn) ? digits[j] : '0';
    }
    out[on] = 0;
    snprintf(buf, cap, "%s", out);
}

/* ---------- UTF-8 ---------- */
/* 解码一个码点；next 返回下一个码点起始位置（调用方保证 p 指向合法 UTF-8） */
static unsigned hy_utf8_val(const unsigned char *p, const unsigned char **next) {
    unsigned v;
    if (p[0] < 0x80) { *next = p + 1; return p[0]; }
    if ((p[0] & 0xE0) == 0xC0) {
        v = ((unsigned)(p[0] & 0x1F) << 6) | (unsigned)(p[1] & 0x3F);
        *next = p + 2;
        return v;
    }
    if ((p[0] & 0xF0) == 0xE0) {
        v = ((unsigned)(p[0] & 0x0F) << 12) | ((unsigned)(p[1] & 0x3F) << 6) | (unsigned)(p[2] & 0x3F);
        *next = p + 3;
        return v;
    }
    v = ((unsigned)(p[0] & 0x07) << 18) | ((unsigned)(p[1] & 0x3F) << 12)
      | ((unsigned)(p[2] & 0x3F) << 6) | (unsigned)(p[3] & 0x3F);
    *next = p + 4;
    return v;
}

/* 与 CPython 的 str.strip() 同口径：Unicode White_Space 加 0x1C–0x1F 四个分隔符 */
static int hy_cp_isspace(unsigned cp) {
    if (cp >= 0x09 && cp <= 0x0D) return 1;
    if (cp >= 0x1C && cp <= 0x1F) return 1;
    if (cp == 0x20 || cp == 0x85 || cp == 0xA0) return 1;
    if (cp == 0x1680) return 1;
    if (cp >= 0x2000 && cp <= 0x200A) return 1;
    if (cp == 0x2028 || cp == 0x2029 || cp == 0x202F || cp == 0x205F || cp == 0x3000) return 1;
    return 0;
}

static long long hy_cp_count(const char *s) {
    long long n = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; ++p)
        if ((*p & 0xC0) != 0x80) ++n;
    return n;
}

static char *hy_cp_slice(const char *s, long long start, long long len) {
    long long total = hy_cp_count(s);
    if (start < 0) start += total;
    if (start < 0 || start > total) hy_error("下标超出范围");
    if (len < 0) hy_error("长度不能为负");
    const unsigned char *p = (const unsigned char *)s;
    const unsigned char *begin = p;
    long long i = 0;
    while (i < start && *p) {
        ++p;
        while ((*p & 0xC0) == 0x80) ++p;
        ++i;
    }
    begin = p;
    long long taken = 0;
    while (taken < len && *p) {
        ++p;
        while ((*p & 0xC0) == 0x80) ++p;
        ++taken;
    }
    size_t n = (size_t)(p - begin);
    char *out = (char *)hy_alloc(n + 1);
    memcpy(out, begin, n);
    out[n] = 0;
    return out;
}

/* ---------- 文本化 ---------- */
static char *hy_to_text(HyVal v);

static char *hy_list_text(HyVal v) {
    size_t cap = 64, len = 0;
    char *out = (char *)hy_alloc(cap);
    out[0] = 0;
    out[len++] = '[';
    out[len] = 0;
    for (long long i = 0; i < v.u.l->len; ++i) {
        if (i) {
            if (len + 3 >= cap) { cap *= 2; out = (char *)realloc(out, cap); }
            out[len++] = ','; out[len++] = ' ';
            out[len] = 0;
        }
        int is_str_item = (v.u.l->items[i].k == HY_STR);
        char *item = hy_to_text(v.u.l->items[i]);
        size_t il = strlen(item);
        while (len + il + 8 >= cap) { cap *= 2; out = (char *)realloc(out, cap); }
        if (is_str_item) {
            out[len++] = (char)0xE3; out[len++] = (char)0x80; out[len++] = (char)0x8C;
            memcpy(out + len, item, il);
            len += il;
            out[len++] = (char)0xE3; out[len++] = (char)0x80; out[len++] = (char)0x8D;
        } else {
            memcpy(out + len, item, il);
            len += il;
        }
        out[len] = 0;
        free(item);
    }
    if (len + 2 >= cap) { cap += 8; out = (char *)realloc(out, cap); }
    out[len++] = ']';
    out[len] = 0;
    return out;
}

static char *hy_dict_text(HyVal v) {
    size_t cap = 64, len = 0;
    char *out = (char *)hy_alloc(cap);
    out[len++] = '{'; out[len] = 0;
    for (long long i = 0; i < v.u.dc->len; ++i) {
        if (i) {
            while (len + 3 >= cap) { cap *= 2; out = (char *)realloc(out, cap); }
            out[len++] = ','; out[len++] = ' '; out[len] = 0;
        }
        HyVal k = v.u.dc->items[i].key;
        char *ks = hy_to_text(k);
        size_t kl = strlen(ks);
        int quoted = (k.k == HY_STR);
        while (len + kl + 12 >= cap) { cap *= 2; out = (char *)realloc(out, cap); }
        if (quoted) {
            out[len++] = (char)0xE3; out[len++] = (char)0x80; out[len++] = (char)0x8C;
            memcpy(out + len, ks, kl); len += kl;
            out[len++] = (char)0xE3; out[len++] = (char)0x80; out[len++] = (char)0x8D;
        } else {
            memcpy(out + len, ks, kl); len += kl;
        }
        free(ks);
        while (len + 6 >= cap) { cap *= 2; out = (char *)realloc(out, cap); }
        out[len++] = ':'; out[len++] = ' '; out[len] = 0;
        HyVal vv = v.u.dc->items[i].val;
        int vquoted = (vv.k == HY_STR);
        char *vs = hy_to_text(vv);
        size_t vl = strlen(vs);
        while (len + vl + 16 >= cap) { cap *= 2; out = (char *)realloc(out, cap); }
        if (vquoted) {
            out[len++] = (char)0xE3; out[len++] = (char)0x80; out[len++] = (char)0x8C;
            memcpy(out + len, vs, vl); len += vl;
            out[len++] = (char)0xE3; out[len++] = (char)0x80; out[len++] = (char)0x8D;
        } else {
            memcpy(out + len, vs, vl); len += vl;
        }
        free(vs);
        out[len] = 0;
    }
    if (len + 2 >= cap) { cap += 8; out = (char *)realloc(out, cap); }
    out[len++] = '}'; out[len] = 0;
    return out;
}

static char *hy_to_text(HyVal v) {
    char buf[200];
    switch (v.k) {
    case HY_NIL: return hy_strdup("空");
    case HY_INT: snprintf(buf, sizeof buf, "%lld", v.u.i); return hy_strdup(buf);
    case HY_DEC: hy_dec_format(buf, sizeof buf, v.u.d); return hy_strdup(buf);
    case HY_BOOL: return hy_strdup(v.u.b ? "真" : "假");
    case HY_STR: return hy_strdup(v.u.s);
    case HY_LIST: return hy_list_text(v);
    case HY_DICT: return hy_dict_text(v);
    case HY_FUNC: {
        snprintf(buf, sizeof buf, "<函数 %s>", v.u.fn->name);
        return hy_strdup(buf);
    }
    }
    return hy_strdup("");
}

/* ---------- 类型名（与解释器 类型名() 一致） ---------- */
static const char *hy_type_name(HyVal v) {
    switch (v.k) {
    case HY_NIL: return "空";
    case HY_BOOL: return "布尔";
    case HY_INT: return "整数";
    case HY_DEC: return "小数";
    case HY_STR: return "文本";
    case HY_LIST: return "列表";
    case HY_DICT: return "字典";
    case HY_FUNC: return "函数";
    }
    return "未知";
}

static void hy_type_error(const char *what, const char *want, HyVal v) {
    char msg[200];
    snprintf(msg, sizeof msg, "%s 需要%s，实际是 %s", what, want, hy_type_name(v));
    hy_error(msg);
}

static const char *hy_need_str(HyVal v, const char *what) {
    if (v.k != HY_STR) hy_type_error(what, "文本", v);
    return v.u.s;
}

static long long hy_need_int(HyVal v, const char *what) {
    if (v.k != HY_INT) hy_type_error(what, "整数", v);
    return v.u.i;
}

/* 类型(x)：与解释器 类型() 同口径，返回类型名字符串 */
/* 语言版本号（T109b）：与 hanyan.py 的 __version__、自举/代码生成.han 的 语言版本文 三处一致 */
#define HY_LANG_VERSION "2.0.0"
static HyVal hy_lang_version_fn(void) { return hy_str(HY_LANG_VERSION); }
/* 语法版本号（汉言 2.0，T915）：解释器 语法版本() 与此同值。
   2 = 收 工序/交出/倘若/往复/逐项 这套写法；1 的写法（函数/返回/如果/当/遍历）照旧收。
   两个版本号分开报，是为了让「语法演进」和「实现修订」各走各的号，不必为了加写法就跳主版本。 */
#define HY_SYNTAX_VERSION 2
static HyVal hy_syntax_version_fn(void) { return hy_int(HY_SYNTAX_VERSION); }
/* 包裹(x)（T118a）：把整数按 64 位补码回绕。
   原生侧所有整数本来就是 int64，乘法/加法超范围在算术层已经报「超出范围」，
   所以这里只做类型校验并透传；回绕语义由解释器侧（任意精度整数）承担。
   两引擎只在 int64 表示范围内的入参上比较，保证逐字节一致。 */
static HyVal hy_wrap_fn(HyVal v) { return hy_int(hy_need_int(v, "包裹")); }
/* 类型名(v)（T47a）：返回稳定的值类型名，两引擎同一口径。
   闭包与内置函数一律叫“函数”；字典不分句柄/普通字典；字节视图是列表。 */
static HyVal hy_type_name_fn(HyVal v) {
    switch (v.k) {
    case HY_NIL:  return hy_str("空");
    case HY_INT:  return hy_str("整数");
    case HY_DEC:  return hy_str("小数");
    case HY_BOOL: return hy_str("布尔");
    case HY_STR:  return hy_str("文本");
    case HY_LIST: return hy_str("列表");
    case HY_DICT: return hy_str("字典");
    case HY_FUNC: return hy_str("函数");
    default:      return hy_str("其它");
    }
}
/* 整除(a, b)（T133）：64 位整数除法，向零截断（与 C 的 / 同）；除数为 0 报运行时错误，
   INT64_MIN / -1 是唯一会溢出的组合，单独报「整数除法超出范围」。
   解释器侧是任意精度整数、同一截断规则；两引擎只在 int64 可表示范围内比较。 */
static HyVal hy_int_div_fn(HyVal a, HyVal b) {
    long long x = hy_need_int(a, "整除 的甲");
    long long y = hy_need_int(b, "整除 的乙");
    if (y == 0) hy_error("整除 的乙 不能为 0");
    if (y == -1 && x == (-9223372036854775807LL - 1)) hy_error("整数除法超出范围");
    return hy_int(x / y);
}

/* 向下整除(a, b)（T780）：地板除，向负无穷取整（整除 是向零截断）。
   -1 / 8 用整除得 0，用向下整除得 -1 —— 负坐标换格子必须用后者。
   INT64_MIN / -1 会溢出，单独报「整数除法超出范围」，与整除一致。 */
static HyVal hy_floor_div_fn(HyVal a, HyVal b) {
    long long x = hy_need_int(a, "向下整除 的甲");
    long long y = hy_need_int(b, "向下整除 的乙");
    if (y == 0) hy_error("向下整除 的乙 不能为 0");
    if (y == -1 && x == (-9223372036854775807LL - 1)) hy_error("整数除法超出范围");
    long long q = x / y;
    long long r = x % y;
    if (r != 0 && ((r < 0) != (y < 0))) q -= 1;
    return hy_int(q);
}

/* 进制文本(v, 基数[, 宽度])（T134a）：2..36 进制输出，数字/字母用小写；
   负号在最前；宽度按零补齐，宽度只计数字不含符号。 */
static HyVal hy_radix_impl(HyVal v, HyVal base_v, HyVal width_v, int has_width) {
    long long x = hy_need_int(v, "进制文本");
    long long base = hy_need_int(base_v, "进制文本 的基数");
    if (base < 2 || base > 36) hy_error("进制文本 的基数要在 2 到 36 之间");
    long long width = 0;
    if (has_width) {
        width = hy_need_int(width_v, "进制文本 的宽度");
        if (width < 0) hy_error("进制文本 的宽度不能为负");
    }
    const char *digits = "0123456789abcdefghijklmnopqrstuvwxyz";
    int neg = x < 0;
    unsigned long long mag = neg ? (unsigned long long)(-(x + 1)) + 1ULL : (unsigned long long)x;
    char raw[80];
    int n = 0;
    if (mag == 0) raw[n++] = '0';
    while (mag > 0) {
        raw[n++] = digits[(int)(mag % (unsigned long long)base)];
        mag /= (unsigned long long)base;
    }
    size_t total = (size_t)(n > width ? n : width);
    char *buf = (char *)malloc(total + 2);
    if (!buf) hy_error("内存不足");
    size_t p = 0;
    if (neg) buf[p++] = '-';
    for (size_t k = 0; k < (size_t)(total - (size_t)n); k++) buf[p++] = '0';
    while (n > 0) buf[p++] = raw[--n];
    buf[p] = 0;
    return hy_str_own(buf);
}
static HyVal hy_radix_fn(HyVal v, HyVal b) { return hy_radix_impl(v, b, hy_nil(), 0); }
static HyVal hy_radix3_fn(HyVal v, HyVal b, HyVal w) { return hy_radix_impl(v, b, w, 1); }

/* 解析进制(文本, 基数)（T134b）：可选前导 +/-，只收 0-9a-zA-Z，至少一位数字；
   累加用 unsigned __int128 判溢出，超出 int64 报「解析进制 的结果超出 64 位整数范围」。
   解释器是任意精度，只在 int64 可表示范围内比较。 */
static HyVal hy_parse_radix_fn(HyVal s, HyVal base_v) {
    const char *src = hy_need_str(s, "解析进制");
    long long base = hy_need_int(base_v, "解析进制 的基数");
    if (base < 2 || base > 36) hy_error("解析进制 的基数要在 2 到 36 之间");
    size_t i = 0;
    int neg = 0;
    if (src[0] == '+' || src[0] == '-') { neg = src[0] == '-'; i = 1; }
    unsigned __int128 acc = 0;
    unsigned __int128 lim = (unsigned __int128)9223372036854775807ULL + (neg ? 1 : 0);
    int count = 0;
    for (; src[i]; i++) {
        unsigned char ch = (unsigned char)src[i];
        int d;
        if (ch >= '0' && ch <= '9') d = (int)(ch - '0');
        else if (ch >= 'a' && ch <= 'z') d = (int)(ch - 'a') + 10;
        else if (ch >= 'A' && ch <= 'Z') d = (int)(ch - 'A') + 10;
        else {
            char bad[8]; size_t bl = 1;
            bad[0] = (char)ch;
            if (ch >= 0xF0 && src[i + 1] && src[i + 2] && src[i + 3]) bl = 4;
            else if (ch >= 0xE0 && src[i + 1] && src[i + 2]) bl = 3;
            else if (ch >= 0xC0 && src[i + 1]) bl = 2;
            for (size_t k = 1; k < bl; k++) bad[k] = src[i + k];
            bad[bl] = 0;
            char msg[240];
            snprintf(msg, sizeof msg, "解析进制 的文本含非法字符 “%s”", bad);
            hy_error(msg);
        }
        if (d >= base) {
            char msg[240];
            snprintf(msg, sizeof msg, "解析进制 的文本含非法字符 “%c”", ch);
            hy_error(msg);
        }
        acc = acc * (unsigned __int128)base + (unsigned __int128)d;
        if (acc > lim) hy_error("解析进制 的结果超出 64 位整数范围");
        count++;
    }
    if (count == 0) hy_error("解析进制 的文本没有数字");
    long long r = (long long)acc;
    if (neg) r = -r;
    return hy_int(r);
}

/* 源码行(n)（T121a）：返回主脚本第 n 行的原文；行号越界或非整数分别返回空串/报类型错误。
   源码行表由生成的 .c 在 main 开头挂上（hy_src_lines_ / hy_src_count_）；
   只覆盖被编译的主脚本，`引用` 进来的库文件不重映射行号，故库内报错时本表不参与。 */
static const char **hy_src_lines_ = NULL;
static long long hy_src_count_ = 0;
static HyVal hy_src_line_fn(HyVal n) {
    long long i = hy_need_int(n, "源码行 的行号");
    if (i < 1 || i > hy_src_count_) return hy_str("");
    return hy_str(hy_src_lines_[i - 1]);
}

/* 源码片段(n, 半径)（T121c）：把第 n 行前后各 半径 行拼成多行文本，目标行前缀 "> "、其余 "  "，
   每行形如 "序号 | 原文"；行号越界或 <1 返回空串，半径 <0 报运行时错误。
   与 源码行 同口径：只覆盖主脚本，不重映射 引用 的库文件。 */
static HyVal hy_src_snippet_fn(HyVal n_v, HyVal r_v) {
    long long n = hy_need_int(n_v, "源码片段 的行号");
    long long r = hy_need_int(r_v, "源码片段 的半径");
    if (r < 0) hy_error("源码片段 的半径不能为负");
    if (hy_src_count_ <= 0 || n < 1 || n > hy_src_count_) return hy_str("");
    long long lo = n - r; if (lo < 1) lo = 1;
    long long hi = n + r; if (hi > hy_src_count_) hi = hy_src_count_;
    size_t cap = 128, len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) hy_error("内存不足");
    buf[0] = 0;
    for (long long i = lo; i <= hi; i++) {
        const char *src = hy_src_lines_[i - 1];
        char head[80];
        int hl = snprintf(head, sizeof head, i == n ? "> %lld | " : "  %lld | ", i);
        size_t need = len + (size_t)hl + strlen(src) + 2;
        if (need > cap) {
            while (cap < need) cap *= 2;
            char *nb = (char *)realloc(buf, cap);
            if (!nb) { free(buf); hy_error("内存不足"); }
            buf = nb;
        }
        memcpy(buf + len, head, (size_t)hl); len += (size_t)hl;
        size_t sl = strlen(src);
        memcpy(buf + len, src, sl); len += sl;
        if (i < hi) buf[len++] = '\n';
        buf[len] = 0;
    }
    HyVal out = hy_str(buf);
    free(buf);
    return out;
}

static HyVal hy_type_fn(HyVal v) { return hy_str(hy_type_name(v)); }

/* 转布尔(x)：与解释器 truthy() 同口径 */
static HyVal hy_to_bool_fn(HyVal v) { return hy_bool(hy_truthy(v)); }

/* 最大值(a, b) / 最小值(a, b)：均要求数字，与解释器同口径 */
static HyVal hy_max2(HyVal a, HyVal b) {
    if (!hy_is_num(a)) hy_type_error("最大值", "数字", a);
    if (!hy_is_num(b)) hy_type_error("最大值", "数字", b);
    return hy_cmp(a, b) >= 0 ? a : b;
}

static HyVal hy_min2(HyVal a, HyVal b) {
    if (!hy_is_num(a)) hy_type_error("最小值", "数字", a);
    if (!hy_is_num(b)) hy_type_error("最小值", "数字", b);
    return hy_cmp(a, b) <= 0 ? a : b;
}

/* 反转(列表)：原地反转，返回 空（与解释器一致） */
static HyVal hy_reverse(HyVal v) {
    if (v.k != HY_LIST) hy_type_error("反转", "列表", v);
    for (long long i = 0, j = v.u.l->len - 1; i < j; ++i, --j) {
        HyVal t = v.u.l->items[i];
        v.u.l->items[i] = v.u.l->items[j];
        v.u.l->items[j] = t;
    }
    return hy_nil();
}

/* ---------- 输出 ---------- */
static void hy_say(int n, const HyVal *arr) {
    for (int i = 0; i < n; ++i) {
        if (i) fputc(' ', stdout);
        char *t = hy_to_text(arr[i]);
        fputs(t, stdout);
        free(t);
    }
    fputc('\n', stdout);
}

/* 写错误：与 说 同形，只是走 stderr。编译器的诊断卡片用它，避免和程序输出混在一条管道里 */
static void hy_write_err(int n, const HyVal *arr) {
    for (int i = 0; i < n; ++i) {
        if (i) fputc(' ', stderr);
        char *t = hy_to_text(arr[i]);
        fputs(t, stderr);
        free(t);
    }
    fputc('\n', stderr);
    fflush(stderr);
}

static HyVal hy_input(HyVal prompt) {
    if (prompt.k != HY_NIL) {
        char *t = hy_to_text(prompt);
        fputs(t, stdout);
        fflush(stdout);
        free(t);
    }
    size_t cap = 128, len = 0;
    char *line = (char *)hy_alloc(cap);
    int c;
    while ((c = fgetc(stdin)) != EOF && c != '\n') {
        if (len + 2 >= cap) { cap *= 2; line = (char *)realloc(line, cap); }
        line[len++] = (char)c;
    }
    line[len] = 0;
    return hy_str_own(line);
}

/* 输入行()：读标准输入一行，不带换行；**EOF 返回 空**（与 输入() 的区别就在这里，
   常驻服务靠它判断请求流结束）。T69e */
static HyVal hy_input_line_fn(void) {
    size_t cap = 128, len = 0;
    char *line = (char *)hy_alloc(cap);
    int c;
    int 读过 = 0;
    while ((c = fgetc(stdin)) != EOF && c != '\n') {
        if (len + 2 >= cap) { cap *= 2; line = (char *)realloc(line, cap); }
        line[len++] = (char)c;
        读过 = 1;
    }
    if (c == EOF && !读过) { free(line); return hy_nil(); }
    while (len > 0 && line[len - 1] == '\r') len--;
    line[len] = 0;
    return hy_str_own(line);
}

/* ---------- 真值 ---------- */
static int hy_truthy(HyVal v) {
    switch (v.k) {
    case HY_NIL: return 0;
    case HY_INT: return v.u.i != 0;
    case HY_DEC: return !hy_big_is_zero(v.u.d.w);
    case HY_BOOL: return v.u.b;
    case HY_STR: return v.u.s[0] != 0;
    case HY_LIST: return v.u.l->len > 0;
    case HY_DICT: return hy_lenv(v) > 0;
    case HY_FUNC: return 1;
    }
    return 0;
}

/* ---------- 数值提升 ---------- */
static int hy_is_num(HyVal v) { return v.k == HY_INT || v.k == HY_DEC; }

static hy_dec hy_as_dec(HyVal v) {
    if (v.k == HY_DEC) return v.u.d;
    if (v.k == HY_INT) return hy_dec_from_ll(v.u.i);
    hy_error("这里需要数字");
    return hy_dec_zero();
}

static HyVal hy_decval(hy_dec d) { HyVal v; v.k = HY_DEC; v.u.d = d; return v; }

static hy_dec hy_dec_add(hy_dec a, hy_dec b) {
    hy_dec r = hy_dec_zero();
    if (a.sign == b.sign) {
        if (hy_big_add_abs(r.w, a.w, b.w)) hy_error("小数超出范围（约 ±1e80）");
        r.sign = a.sign;
    } else {
        int c = hy_big_cmp_abs(a.w, b.w);
        if (c >= 0) { hy_big_sub_abs(r.w, a.w, b.w); r.sign = a.sign; }
        else { hy_big_sub_abs(r.w, b.w, a.w); r.sign = b.sign; }
    }
    return hy_dec_round_sig(hy_dec_normalize(r));
}

static hy_dec hy_dec_neg(hy_dec a) { a.sign = -a.sign; return a; }

static const uint32_t *hy_dec_one28(void) {   /* 1e28 = 10 × 1e27 → w[3] = 10 */
    static uint32_t one[HY_NL] = {0, 0, 0, 10, 0, 0, 0, 0, 0, 0, 0, 0};
    return one;
}

static hy_dec hy_dec_mul(hy_dec a, hy_dec b) {
    uint32_t p[HY_NL * 2];
    hy_big_mul(p, a.w, b.w);
    uint32_t q[HY_NL * 2]; int qn = 1; q[0] = 0;
    uint32_t rem[HY_MAXL]; int rn;
    hy_big_divmod_wide(q, &qn, rem, &rn, p, HY_NL * 2, hy_dec_one28(), 4);
    if (qn > HY_NL) hy_error("小数乘法超出范围（约 ±1e80）");
    hy_dec r = hy_dec_zero();
    for (int i = 0; i < HY_NL && i < qn; ++i) r.w[i] = q[i];
    int c = hy_cmp2_rem(rem, rn, hy_dec_one28(), 4);
    if (c > 0 || (c == 0 && (r.w[0] & 1))) hy_big_inc(r.w);
    r.sign = (a.sign * b.sign);
    return hy_dec_round_sig(hy_dec_normalize(r));
}

static hy_dec hy_dec_div(hy_dec a, hy_dec b) {
    if (hy_big_is_zero(b.w)) hy_error("除数不能为 0");
    uint32_t num[HY_NL * 2];
    hy_big_mul(num, a.w, hy_dec_one28());   /* a × 1e28 */
    uint32_t q[HY_NL * 2]; int qn = 1; q[0] = 0;
    uint32_t rem[HY_MAXL]; int rn;
    hy_big_divmod_wide(q, &qn, rem, &rn, num, HY_NL * 2, b.w, HY_NL);
    if (qn > HY_NL) hy_error("除法结果超出范围（约 ±1e80）");
    hy_dec r = hy_dec_zero();
    for (int i = 0; i < HY_NL && i < qn; ++i) r.w[i] = q[i];
    int c = hy_cmp2_rem(rem, rn, b.w, HY_NL);
    if (c > 0 || (c == 0 && (r.w[0] & 1))) hy_big_inc(r.w);
    r.sign = (a.sign * b.sign);
    return hy_dec_round_sig(hy_dec_normalize(r));
}

static int hy_dec_cmp(hy_dec a, hy_dec b) {
    if (a.sign != b.sign) return a.sign < b.sign ? -1 : 1;
    if (a.sign == 0) return 0;
    int c = hy_big_cmp_abs(a.w, b.w);
    return a.sign > 0 ? c : -c;
}

static long long hy_dec_to_ll(hy_dec v, int round_half_up) {
    uint32_t q[HY_NL]; hy_big_zero(q);
    uint32_t rem[HY_MAXL]; int qn, rn;
    hy_big_divmod_wide(q, &qn, rem, &rn, v.w, HY_NL, hy_dec_one28(), 4);
    if (round_half_up && hy_cmp2_rem(rem, rn, hy_dec_one28(), 4) >= 0) hy_big_inc(q);
    __int128 t = 0;
    for (int i = HY_NL - 1; i >= 0; --i) {
        if (t > ((__int128)1 << 62)) hy_error("整数转换超出范围");
        t = t * HY_BASE + q[i];
    }
    if (v.sign < 0) t = -t;
    if (t > (__int128)9223372036854775807LL || t < -(__int128)9223372036854775807LL)
        hy_error("整数转换超出范围");
    return (long long)t;
}

/* ---------- 算术 ---------- */
static HyVal hy_add(HyVal a, HyVal b) {
    if (a.k == HY_INT && b.k == HY_INT) {
        long long r;
        if (__builtin_add_overflow(a.u.i, b.u.i, &r)) hy_error("整数加法超出范围");
        return hy_int(r);
    }
    if (hy_is_num(a) && hy_is_num(b)) return hy_decval(hy_dec_add(hy_as_dec(a), hy_as_dec(b)));
    if (a.k == HY_STR && b.k == HY_STR) {
        size_t n1 = strlen(a.u.s), n2 = strlen(b.u.s);
        char *s = (char *)hy_alloc(n1 + n2 + 1);
        memcpy(s, a.u.s, n1);
        memcpy(s + n1, b.u.s, n2);
        s[n1 + n2] = 0;
        return hy_str_own(s);
    }
    if (a.k == HY_LIST && b.k == HY_LIST) {
        HyVal out = hy_list();
        for (long long i = 0; i < a.u.l->len; ++i) hy_list_push(out, a.u.l->items[i]);
        for (long long i = 0; i < b.u.l->len; ++i) hy_list_push(out, b.u.l->items[i]);
        return out;
    }
    hy_error("不能把文本和数字相加，请改用插值 “共 {n} 个”");
    return hy_nil();
}

static HyVal hy_sub(HyVal a, HyVal b) {
    if (a.k == HY_INT && b.k == HY_INT) {
        long long r;
        if (__builtin_sub_overflow(a.u.i, b.u.i, &r)) hy_error("整数减法超出范围");
        return hy_int(r);
    }
    return hy_decval(hy_dec_add(hy_as_dec(a), hy_dec_neg(hy_as_dec(b))));
}

static HyVal hy_mul(HyVal a, HyVal b) {
    if (a.k == HY_INT && b.k == HY_INT) {
        long long r;
        if (__builtin_mul_overflow(a.u.i, b.u.i, &r)) hy_error("整数乘法超出范围");
        return hy_int(r);
    }
    return hy_decval(hy_dec_mul(hy_as_dec(a), hy_as_dec(b)));
}

static HyVal hy_div(HyVal a, HyVal b) {
    /* 快速路径（T24b 哈希库暴露的性能缺口）：两侧都是整数、在 2^53 内且能整除时，
       直接出整数商，免掉 12 肢体长除。结果仍是 小数（与解释器 6/2 → 小数 3 一致）；
       不能整除（如 1/3）继续走长除，28 位精度语义不变。 */
    if (a.k == HY_INT && b.k == HY_INT && b.u.i != 0) {
        long long x = a.u.i, y = b.u.i;
        if (x >= -9007199254740992LL && x <= 9007199254740992LL &&
            y >= -9007199254740992LL && y <= 9007199254740992LL &&
            x % y == 0) {
            return hy_decval(hy_dec_from_ll(x / y));
        }
    }
    return hy_decval(hy_dec_div(hy_as_dec(a), hy_as_dec(b)));
}

static HyVal hy_mod(HyVal a, HyVal b) {
    if (a.k != HY_INT || b.k != HY_INT) hy_error("取余只能用于整数");
    if (b.u.i == 0) hy_error("除数不能为 0");
    /* T556：按解释器（Python）语义取模，余数符号随除数；C 的 % 是截断取模，
       负数会得到与解释器不同的符号，这里统一成向负无穷取整的余数。 */
    {
        long long r = a.u.i % b.u.i;
        if (r != 0 && ((r < 0) != (b.u.i < 0))) r += b.u.i;
        return hy_int(r);
    }
}

static HyVal hy_neg(HyVal a) {
    if (a.k == HY_INT) return hy_int(-a.u.i);
    return hy_decval(hy_dec_neg(hy_as_dec(a)));
}

/* ---------- 比较 ---------- */
static HyVal hy_dict_get(HyVal d, HyVal k);
static int hy_dict_has(HyVal d, HyVal k);

static int hy_cmp(HyVal a, HyVal b) {
    if (hy_is_num(a) && hy_is_num(b)) return hy_dec_cmp(hy_as_dec(a), hy_as_dec(b));
    if (a.k == HY_STR && b.k == HY_STR) {
        int c = strcmp(a.u.s, b.u.s);
        return c < 0 ? -1 : (c > 0 ? 1 : 0);
    }
    if (a.k == HY_BOOL && b.k == HY_BOOL) return a.u.b - b.u.b;
    if (a.k == HY_NIL && b.k == HY_NIL) return 0;
    hy_error("这两种值不能比较大小");
    return 0;
}

static int hy_deep_eq(HyVal a, HyVal b) {
    if (a.k == HY_BOOL || b.k == HY_BOOL)
        return a.k == HY_BOOL && b.k == HY_BOOL && a.u.b == b.u.b;
    if (hy_is_num(a) && hy_is_num(b)) return hy_dec_cmp(hy_as_dec(a), hy_as_dec(b)) == 0;
    if (a.k != b.k) return 0;
    switch (a.k) {
    case HY_NIL: return 1;
    case HY_STR: return strcmp(a.u.s, b.u.s) == 0;
    case HY_FUNC: return a.u.fn == b.u.fn;
    case HY_LIST: {
        if (a.u.l->len != b.u.l->len) return 0;
        for (long long i = 0; i < a.u.l->len; ++i)
            if (!hy_deep_eq(a.u.l->items[i], b.u.l->items[i])) return 0;
        return 1;
    }
    case HY_DICT: {
        if (a.u.dc->len != b.u.dc->len) return 0;
        for (long long i = 0; i < a.u.dc->len; ++i) {
            HyVal k = a.u.dc->items[i].key;
            if (!hy_dict_has(b, k)) return 0;
            if (!hy_deep_eq(a.u.dc->items[i].val, hy_dict_get(b, k))) return 0;
        }
        return 1;
    }
    }
    return 0;
}

static HyVal hy_lt(HyVal a, HyVal b) { return hy_bool(hy_cmp(a, b) < 0); }
static HyVal hy_le(HyVal a, HyVal b) { return hy_bool(hy_cmp(a, b) <= 0); }
static HyVal hy_gt(HyVal a, HyVal b) { return hy_bool(hy_cmp(a, b) > 0); }
static HyVal hy_ge(HyVal a, HyVal b) { return hy_bool(hy_cmp(a, b) >= 0); }
static int hy_deep_eq(HyVal a, HyVal b);

/* 与解释器 equals() 一致：类型不同直接不相等（布尔与数字严格区分），
 * 同类型才比；列表、字典按内容递归比。 */
static HyVal hy_eq(HyVal a, HyVal b) { return hy_bool(hy_deep_eq(a, b)); }
static HyVal hy_ne(HyVal a, HyVal b) { return hy_bool(!hy_deep_eq(a, b)); }

/* ---------- 字典 ---------- */
static HyVal hy_index(HyVal c, HyVal idx);

/* T117a：下标越界诊断。解释器文案是「下标 {idx} 超出范围（长度 {n}）」，这里逐字对齐，
   idx 用调用方传入的原值（负数不归一化），n 为容器/文本的元素数。 */
static void hy_oob_error(long long idx, long long n) {
    char msg[96];
    snprintf(msg, sizeof msg, "下标 %lld 超出范围（长度 %lld）", idx, n);
    hy_error(msg);
}
static HyVal hy_sum(HyVal list);

/* T112：开放寻址哈希索引。items 仍按插入序保存（遍历、键列表、值列表的顺序与解释器一致），
   hidx 只用于查找，槽里存「元素下标 + 1」，0 是空槽。
   哈希按种类分开算：hy_dict_find 先比种类，1（整数）与 1.0（小数）本来就不互认，
   所以不必把两者归一。小数是定点表示（固定 28 位），同值即同肢体，可以直接哈希。 */
static unsigned long long hy_dict_hash(HyVal k) {
    unsigned long long h;
    switch (k.k) {
    case HY_NIL: return 0x9e3779b97f4a7c15ULL;
    case HY_BOOL: return k.u.b ? 0x517cc1b727220a95ULL : 0x2545f4914f6cdd1dULL;
    case HY_INT: {
        h = (unsigned long long)k.u.i;
        h ^= h >> 33; h *= 0xff51afd7ed558ccdULL; h ^= h >> 33;
        return h;
    }
    case HY_DEC: {
        h = k.u.d.sign < 0 ? 0xdeadbeefcafebabeULL : 0x0123456789abcdefULL;
        for (int i = 0; i < HY_NL; ++i) {
            h ^= (unsigned long long)k.u.d.w[i] + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        }
        return h;
    }
    case HY_STR: {
        h = 0xcbf29ce484222325ULL;
        for (const unsigned char *p = (const unsigned char *)k.u.s; *p; ++p) {
            h ^= (unsigned long long)*p; h *= 0x100000001b3ULL;
        }
        return h;
    }
    case HY_FUNC: return (unsigned long long)(uintptr_t)k.u.fn;
    default: return 0;
    }
}

static HyDict *hy_dict_new(void) {
    HyDict *d = (HyDict *)hy_alloc(sizeof(HyDict));
    d->len = 0; d->cap = 4;
    d->items = (HyPair *)hy_alloc(sizeof(HyPair) * (size_t)d->cap);
    d->hcap = 8;
    d->hidx = (long long *)hy_alloc(sizeof(long long) * (size_t)d->hcap);
    memset(d->hidx, 0, sizeof(long long) * (size_t)d->hcap);
    return d;
}

static HyVal hy_dict(void) { HyVal v; v.k = HY_DICT; v.u.dc = hy_dict_new(); return v; }

static void hy_dict_reindex(HyDict *m) {
    if (!m->hidx) return;
    memset(m->hidx, 0, sizeof(long long) * (size_t)m->hcap);
    unsigned long long mask = (unsigned long long)(m->hcap - 1);
    for (long long i = 0; i < m->len; ++i) {
        unsigned long long h = hy_dict_hash(m->items[i].key) & mask;
        while (m->hidx[h] != 0) h = (h + 1) & mask;
        m->hidx[h] = i + 1;
    }
}

static void hy_dict_rehash(HyDict *m) {
    long long nc = m->hcap ? m->hcap * 2 : 8;
    m->hcap = nc;
    m->hidx = (long long *)hy_alloc(sizeof(long long) * (size_t)nc);
    hy_dict_reindex(m);
}

static long long hy_dict_find(HyVal d, HyVal k) {
    HyDict *m = d.u.dc;
    if (k.k == HY_LIST || k.k == HY_DICT) return -1;
    unsigned long long mask = (unsigned long long)(m->hcap - 1);
    unsigned long long h = hy_dict_hash(k) & mask;
    while (m->hidx[h] != 0) {
        long long i = m->hidx[h] - 1;
        HyVal a = m->items[i].key;
        if (a.k == k.k) {
            if (a.k == HY_FUNC) {
                if (a.u.fn == k.u.fn) return i;
            } else if (hy_cmp(a, k) == 0) return i;
        }
        h = (h + 1) & mask;
    }
    return -1;
}

static HyVal hy_dict_set(HyVal d, HyVal k, HyVal v) {
    if (d.k != HY_DICT) hy_error("只有字典可以设置键");
    if (k.k == HY_LIST || k.k == HY_DICT) hy_error("列表和字典不能当作键");
    long long i = hy_dict_find(d, k);
    if (i >= 0) { d.u.dc->items[i].val = v; return d; }
    HyDict *m = d.u.dc;
    if (m->len == m->cap) {
        m->cap *= 2;
        HyPair *n = (HyPair *)hy_alloc(sizeof(HyPair) * (size_t)m->cap);
        memcpy(n, m->items, sizeof(HyPair) * (size_t)m->len);
        m->items = n;
    }
    m->items[m->len].key = k;
    m->items[m->len].val = v;
    ++m->len;
    if (m->len * 10 >= m->hcap * 7) {
        hy_dict_rehash(m);          /* 超过 0.7 负载：扩容并整体重建 */
    } else {
        unsigned long long mask = (unsigned long long)(m->hcap - 1);
        unsigned long long h = hy_dict_hash(k) & mask;
        while (m->hidx[h] != 0) h = (h + 1) & mask;
        m->hidx[h] = m->len;        /* 新元素下标 + 1 = len */
    }
    return d;
}

static HyVal hy_dict_get(HyVal d, HyVal k) {
    long long i = hy_dict_find(d, k);
    if (i < 0) {
        char *t = hy_to_text(k);
        char msg[256];
        snprintf(msg, sizeof msg, "字典里没有键 “%s”", t);
        hy_error(msg);
    }
    return d.u.dc->items[i].val;
}

static int hy_dict_has(HyVal d, HyVal k) { return hy_dict_find(d, k) >= 0 ? 1 : 0; }

/* 捕获到的错误对象，字段顺序与解释器一致：信息、类型、行 */
static HyVal hy_error_object(void) {
    HyVal d = hy_dict();
    hy_dict_set(d, hy_str("信息"), hy_str(hy_err_msg_ ? hy_err_msg_ : ""));
    hy_dict_set(d, hy_str("类型"), hy_str("运行时错误"));
    hy_dict_set(d, hy_str("行"), hy_int(hy_err_line_));
    return d;
}

static HyVal hy_raise(HyVal v) {
    hy_error(hy_to_text(v));
    return hy_nil();
}

static HyVal hy_assert_msg(HyVal cond, HyVal msg) {
    if (!hy_truthy(cond)) hy_error(hy_to_text(msg));
    return hy_nil();
}

static HyVal hy_assert(HyVal cond) {
    if (!hy_truthy(cond)) hy_error("断言失败");
    return hy_nil();
}

static HyVal hy_keys(HyVal d) {
    if (d.k != HY_DICT) hy_error("键列表 需要字典");
    HyVal out = hy_list();
    for (long long i = 0; i < d.u.dc->len; ++i) hy_list_push(out, d.u.dc->items[i].key);
    return out;
}

static HyVal hy_values(HyVal d) {
    if (d.k != HY_DICT) hy_error("值列表 需要字典");
    HyVal out = hy_list();
    for (long long i = 0; i < d.u.dc->len; ++i) hy_list_push(out, d.u.dc->items[i].val);
    return out;
}

static HyVal hy_delkey(HyVal d, HyVal k) {
    if (d.k != HY_DICT) hy_error("删除键 需要字典");
    long long i = hy_dict_find(d, k);
    if (i < 0) {
        char *t = hy_to_text(k);
        char msg[256];
        snprintf(msg, sizeof msg, "字典里没有键 “%s”", t);
        hy_error(msg);
    }
    HyVal old = d.u.dc->items[i].val;
    for (long long j = i; j + 1 < d.u.dc->len; ++j) d.u.dc->items[j] = d.u.dc->items[j + 1];
    --d.u.dc->len;
    hy_dict_reindex(d.u.dc);       /* 下标整体前移，哈希槽要跟着重建（T112） */
    return old;
}

/* 字段列表(字典)（T47b）：插入序键列表，与 hy_keys 同值；结构版等 T32。
   字段列表 单独报错文案，方便测试把两个内置分开认。 */
static HyVal hy_fields_fn(HyVal d) {
    if (d.k != HY_DICT) hy_error("字段列表 需要字典");
    HyVal out = hy_list();
    for (long long i = 0; i < d.u.dc->len; ++i) hy_list_push(out, d.u.dc->items[i].key);
    return out;
}

/* 有字段(字典, 名)（T47c）：只查文本键在不在；值是什么都不影响。
   第二个参数不是文本就报错，和解释器同一文案。 */
static HyVal hy_has_field_fn(HyVal d, HyVal k) {
    if (d.k != HY_DICT) hy_error("有字段 需要字典");
    if (k.k != HY_STR) hy_error("有字段 的第二个参数要文本");
    return hy_bool(hy_dict_has(d, k));
}

/* 遍历：列表给元素，字典给键，文本给单个字符 */
static long long hy_iter_len(HyVal v) { return hy_lenv(v); }

static HyVal hy_iter_at(HyVal v, long long i) {
    if (v.k == HY_DICT) {
        if (i < 0 || i >= v.u.dc->len) hy_error("下标超出范围");
        return v.u.dc->items[i].key;
    }
    return hy_index(v, hy_int(i));
}

/* ---------- 容器 ---------- */
static long long hy_lenv(HyVal v) {
    if (v.k == HY_STR) return hy_cp_count(v.u.s);
    if (v.k == HY_LIST) return v.u.l->len;
    if (v.k == HY_DICT) return v.u.dc->len;
    hy_error("长度 只能用于文本、列表和字典");
    return 0;
}

static HyVal hy_index(HyVal c, HyVal idx) {
    if (c.k == HY_DICT) {
        if (idx.k == HY_LIST || idx.k == HY_DICT) hy_error("列表和字典不能当作键");
        return hy_dict_get(c, idx);
    }
    if (idx.k != HY_INT) hy_error("下标必须是整数");
    long long i = idx.u.i;
    if (c.k == HY_LIST) {
        long long n = c.u.l->len;
        if (i < 0) i += n;
        if (i < 0 || i >= n) hy_oob_error(idx.u.i, n);   /* T117a：文案与解释器逐字一致 */
        return c.u.l->items[i];
    }
    if (c.k == HY_STR) {
        long long n = hy_cp_count(c.u.s);
        if (i < 0) i += n;
        if (i < 0 || i >= n) hy_oob_error(idx.u.i, n);
        return hy_str_own(hy_cp_slice(c.u.s, i, 1));
    }
    hy_error("只有列表和文本可以取下标");
    return hy_nil();
}

static void hy_set_index(HyVal c, HyVal idx, HyVal val) {
    if (c.k == HY_DICT) {
        hy_dict_set(c, idx, val);
        return;
    }
    if (c.k != HY_LIST || idx.k != HY_INT) hy_error("只有列表和字典可以按下标赋值");
    long long i = idx.u.i, n = c.u.l->len;
    if (i < 0) i += n;
    if (i < 0 || i >= n) hy_oob_error(idx.u.i, n);
    c.u.l->items[i] = val;
}

static HyVal hy_append(HyVal list, HyVal v) {
    hy_list_push(list, v);
    return hy_nil();
}

/* T607：追加全部(目标, 源)——段级拼接，C 侧一次搬完，省逐元素 追加 的分派开销。
   原地改 目标、返回 空（与 追加 一致）；目标与源是同一个列表时先取长度再搬（等价于翻倍）。 */
static HyVal hy_list_push_all(HyVal dst, HyVal src) {
    if (dst.k != HY_LIST) hy_type_error("追加全部 的 目标", "列表", dst);
    if (src.k != HY_LIST) hy_type_error("追加全部 的 源", "列表", src);
    long long n = src.u.l->len;
    for (long long i = 0; i < n; ++i) {
        HyVal item = src.u.l->items[i];
        hy_list_push(dst, item);
    }
    return hy_nil();
}

static HyVal hy_contains(HyVal c, HyVal item) {
    if (c.k == HY_STR) {
        char *t = hy_to_text(item);
        int hit = strstr(c.u.s, t) != NULL;
        free(t);
        return hy_bool(hit);
    }
    if (c.k == HY_LIST) {
        for (long long i = 0; i < c.u.l->len; ++i) {
            HyVal x = c.u.l->items[i];
            if (x.k != item.k) continue;
            if (hy_cmp(x, item) == 0) return hy_bool(1);
        }
        return hy_bool(0);
    }
    if (c.k == HY_DICT) return hy_bool(hy_dict_has(c, item));
    hy_error("这个类型不支持 “包含” 判断");
    return hy_bool(0);
}

/* ---------- 文本按行切（T760：文本行数 / 按行切） ---------- */
/* 规则与解释器 hanyan.py 的 _b_按行切 逐条对齐：
   只认 \n 分隔；行尾 \r 去掉；末尾换行不产生空行；空文本得空列表。 */
static HyVal hy_text_lines(HyVal v) {
    const char *s = hy_need_str(v, "按行切 的 文本");
    HyVal out = hy_list();
    size_t n = strlen(s);
    if (n == 0) return out;
    size_t start = 0;
    for (size_t i = 0; i <= n; ++i) {
        if (i < n && s[i] != '\n') continue;
        size_t end = i;
        if (i == n && end == start) break;      /* 末尾换行不产生空行 */
        if (end > start && s[end - 1] == '\r') end--;
        char *buf = (char *)hy_alloc(end - start + 1);
        memcpy(buf, s + start, end - start);
        buf[end - start] = 0;
        hy_list_push(out, hy_str(buf));
        free(buf);
        start = i + 1;
    }
    return out;
}

static HyVal hy_text_line_count(HyVal v) {
    HyVal l = hy_text_lines(v);
    return hy_int((long long)l.u.l->len);
}

/* ---------- 文本切分与拼接（分割 / 连接 / 子串 / 替换 / 去空格） ---------- */
/* 文本重复（T335）：把文本按 UTF-8 原样重复 n 次（次数 0..1000000，结果 ≤ 4194304 字节） */
static HyVal hy_text_repeat(HyVal s, HyVal n) {
    const char *src = hy_need_str(s, "文本重复次 的 文本");
    long long times = hy_need_int(n, "文本重复次 的 次数");
    if (times < 0 || times > 1000000) hy_error("文本重复次 的 次数 必须在 0..1000000");
    size_t sl = strlen(src);
    if (times != 0 && sl > (size_t)4194304 / (size_t)times)
        hy_error("文本重复次 的结果超长（最多 4194304 字节）");
    size_t total = sl * (size_t)times;
    char *buf = (char *)hy_alloc(total + 1);
    for (long long i = 0; i < times; ++i) memcpy(buf + (size_t)i * sl, src, sl);
    buf[total] = 0;
    HyVal out = hy_str(buf);
    free(buf);
    return out;
}

/* 列表重复（T335）：浅复制重复（次数 0..1000，结果 ≤ 1000000 个元素） */
static HyVal hy_list_repeat(HyVal l, HyVal n) {
    if (l.k != HY_LIST) hy_type_error("列表重复 的 列表", "列表", l);
    long long times = hy_need_int(n, "列表重复 的 次数");
    if (times < 0 || times > 1000) hy_error("列表重复 的 次数 必须在 0..1000");
    long long len = l.u.l->len;
    if (times != 0 && len > 1000000 / times)
        hy_error("列表重复 的结果超长（最多 1000000 个元素）");
    HyVal out = hy_list();
    for (long long i = 0; i < times; ++i)
        for (long long j = 0; j < len; ++j) hy_list_push(out, l.u.l->items[j]);
    return out;
}

/* 列表取片（T335）：半开区间 [起始, 结束)，0 起、负下标与越界一律报错 */
static HyVal hy_list_slice(HyVal l, HyVal a, HyVal b) {
    char buf[256];
    if (l.k != HY_LIST) hy_type_error("列表取片 的 列表", "列表", l);
    long long start = hy_need_int(a, "列表取片 的 起始");
    long long end = hy_need_int(b, "列表取片 的 结束");
    long long len = l.u.l->len;
    if (start < 0 || start > len) {
        snprintf(buf, sizeof buf, "列表取片 的 起始 %lld 超出范围（长度 %lld）", start, len);
        hy_error(buf);
    }
    if (end < start) hy_error("列表取片 的 结束 不能小于 起始");
    if (end > len) {
        snprintf(buf, sizeof buf, "列表取片 的 结束 %lld 超出范围（长度 %lld）", end, len);
        hy_error(buf);
    }
    HyVal out = hy_list();
    for (long long i = start; i < end; ++i) hy_list_push(out, l.u.l->items[i]);
    return out;
}

static HyVal hy_split(HyVal s, HyVal sep) {
    const char *src = hy_need_str(s, "分割");
    const char *sp = hy_need_str(sep, "分割 的分隔符");
    if (sp[0] == 0) hy_error("分割 的分隔符不能是空文本");
    size_t sl = strlen(sp);
    HyVal out = hy_list();
    const char *p = src;
    for (;;) {
        const char *q = strstr(p, sp);
        size_t n = q ? (size_t)(q - p) : strlen(p);
        char *seg = (char *)hy_alloc(n + 1);
        memcpy(seg, p, n);
        seg[n] = 0;
        hy_list_push(out, hy_str(seg));
        free(seg);
        if (!q) break;
        p = q + sl;
    }
    return out;
}

/* T609 行起点：文本 → 每行首字符的 0 起码点偏移（与解释器 str 下标同口径）
   规则：以 '\n' 分行的行首偏移；末尾 '\n' 不产生额外空行；'\r' 不分行。
   注意 C 侧字符串是 UTF-8 字节，必须数**码点**（只在新字符首字节上 +1），
   否则含汉字的文本偏移会与解释器分叉。 */
static HyVal hy_line_starts(HyVal s) {
    const char *src = hy_need_str(s, "行起点 的文本");
    HyVal out = hy_list();
    hy_list_push(out, hy_int(0));
    size_t n = strlen(src);
    long long cp = 0;
    for (size_t i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)src[i];
        if (c == '\n') {
            if (i + 1 < n) hy_list_push(out, hy_int(cp + 1));
            cp += 1;
            continue;
        }
        if (c < 0x80 || c >= 0xC0) cp += 1;
    }
    return out;
}

/* T619 位置行列：文本 + 1 起码点位置 → [行, 列]（行/列都 1 起）
   分行只认 '\n'；'\r' 归上一行；末尾换行算下一行的开头（编辑器光标语义）。
   C 侧同样必须数码点（只在新字符首字节上 +1），否则含汉字的文本与解释器分叉。 */
static HyVal hy_pos_line_col(HyVal s, HyVal pos_v) {
    const char *src = hy_need_str(s, "位置行列 的文本");
    long long pos = hy_need_int(pos_v, "位置行列 的 位置");
    long long len = 0;
    for (size_t i = 0; src[i]; ++i) {
        unsigned char c = (unsigned char)src[i];
        if (c < 0x80 || c >= 0xC0) len += 1;
    }
    if (pos < 1 || pos > len + 1) {
        char msg[200];
        snprintf(msg, sizeof msg, "位置行列 的 位置 必须在 1..%lld，实际是 %lld", len + 1, pos);
        hy_error(msg);
    }
    long long line = 1, line_start = 0, idx = 0;
    for (size_t i = 0; src[i]; ++i) {
        unsigned char c = (unsigned char)src[i];
        if (!(c < 0x80 || c >= 0xC0)) continue;
        if (idx >= pos - 1) break;
        if (c == '\n') { line += 1; line_start = idx + 1; }
        idx += 1;
    }
    HyVal out = hy_list();
    hy_list_push(out, hy_int(line));
    hy_list_push(out, hy_int(pos - line_start));
    return out;
}

/* T622 子串位置：文本 + 子 + 1 起起点 → 首次出现的 1 起码点位置；找不到回 0，空子回起点 */
static HyVal hy_substr_pos(HyVal s, HyVal sub, HyVal start_v) {
    const char *src = hy_need_str(s, "子串位置 的文本");
    const char *needle = hy_need_str(sub, "子串位置 的 子");
    long long start = hy_need_int(start_v, "子串位置 的 起点");
    long long len = 0;
    for (size_t i = 0; src[i]; ++i) {
        unsigned char c = (unsigned char)src[i];
        if (c < 0x80 || c >= 0xC0) len += 1;
    }
    if (start < 1 || start > len + 1) {
        char msg[200];
        snprintf(msg, sizeof msg, "子串位置 的 起点 必须在 1..%lld，实际是 %lld", len + 1, start);
        hy_error(msg);
    }
    size_t nlen = strlen(needle);
    if (nlen == 0) return hy_int(start);
    /* 把 1 起码点起点换成字节偏移 */
    size_t byte_start = 0;
    long long cp = 0;
    while (cp < start - 1 && src[byte_start]) {
        byte_start += 1;
        while (((unsigned char)src[byte_start] & 0xC0) == 0x80) byte_start += 1;  /* 跳过续字节 */
        cp += 1;
    }
    const char *hit = strstr(src + byte_start, needle);
    if (!hit) return hy_int(0);
    long long idx = 0;
    for (const char *q = src; q < hit; ++q) {
        unsigned char c = (unsigned char)*q;
        if (c < 0x80 || c >= 0xC0) idx += 1;
    }
    return hy_int(idx + 1);
}

/* T625 行尾偏移：文本 + 1 起码点位置 → 该行内容之后的 1 起位置（该行 '\n' 的位置；无 '\n' 回 len+1） */
static HyVal hy_end_of_line(HyVal s, HyVal pos_v) {
    const char *src = hy_need_str(s, "行尾偏移 的文本");
    long long pos = hy_need_int(pos_v, "行尾偏移 的 位置");
    long long len = 0;
    for (size_t i = 0; src[i]; ++i) {
        unsigned char c = (unsigned char)src[i];
        if (c < 0x80 || c >= 0xC0) len += 1;
    }
    if (pos < 1 || pos > len + 1) {
        char msg[200];
        snprintf(msg, sizeof msg, "行尾偏移 的 位置 必须在 1..%lld，实际是 %lld", len + 1, pos);
        hy_error(msg);
    }
    size_t byte = 0;
    long long idx = 1;
    while (idx < pos && src[byte]) {           /* 按码点前进到第 pos 个码点的字节处 */
        byte += 1;
        while (((unsigned char)src[byte] & 0xC0) == 0x80) byte += 1;
        idx += 1;
    }
    while (src[byte]) {
        if (src[byte] == '\n') return hy_int(idx);
        byte += 1;
        while (((unsigned char)src[byte] & 0xC0) == 0x80) byte += 1;
        idx += 1;
    }
    return hy_int(len + 1);
}

/* T628 行文：文本 + 1 起行号 -> 该行的逻辑行文本（去掉 CRLF/LF 终止符；末尾换行不额外造空行） */
static HyVal hy_line_text(HyVal s, HyVal line_v) {
    const char *src = hy_need_str(s, "行文 的文本");
    long long want = hy_need_int(line_v, "行文 的 行");
    size_t len = strlen(src);
    long long lines = 1;
    for (size_t i = 0; i < len; ++i) {
        if (src[i] == '\n' && i + 1 < len) lines += 1;
    }
    if (want < 1 || want > lines) {
        char msg[220];
        snprintf(msg, sizeof msg, "行文 的 行 必须在 1..%lld，实际是 %lld", lines, want);
        hy_error(msg);
    }
    size_t start = 0;
    long long idx = 1;
    while (idx < want) {
        while (start < len && src[start] != '\n') start += 1;
        start += 1;
        idx += 1;
    }
    size_t end = start;
    while (end < len && src[end] != '\n') end += 1;
    int has_nl = (end < len);
    if (has_nl && end > start && src[end - 1] == '\r') end -= 1;
    long long cps = 0;
    for (size_t i = 0; i < start; ++i) {
        unsigned char c = (unsigned char)src[i];
        if (c < 0x80 || c >= 0xC0) cps += 1;
    }
    long long cnt = 0;
    for (size_t i = start; i < end; ++i) {
        unsigned char c = (unsigned char)src[i];
        if (c < 0x80 || c >= 0xC0) cnt += 1;
    }
    return hy_str_own(hy_cp_slice(src, cps, cnt));
}

/* T630 缩进宽：文本 + 行 + 制表宽 → 该行前导空白的视觉列宽
   只认半角空格（0x20，+1）与制表符（0x09，跳到下一个制表宽整数倍）；其他字节（含全角空格）立刻停。
   行口径同 hy_line_text：CRLF/LF 整块算终止符，末尾换行不额外造空行。 */
static HyVal hy_indent_width(HyVal s, HyVal line_v, HyVal tab_v) {
    const char *src = hy_need_str(s, "缩进宽 的文本");
    long long want = hy_need_int(line_v, "缩进宽 的 行");
    long long tab = hy_need_int(tab_v, "缩进宽 的 制表宽");
    if (tab < 1) {
        char msg[220];
        snprintf(msg, sizeof msg, "缩进宽 的 制表宽 必须 ≥ 1，实际是 %lld", tab);
        hy_error(msg);
    }
    size_t len = strlen(src);
    long long lines = 1;
    for (size_t i = 0; i < len; ++i) {
        if (src[i] == '\n' && i + 1 < len) lines += 1;
    }
    if (want < 1 || want > lines) {
        char msg[220];
        snprintf(msg, sizeof msg, "缩进宽 的 行 必须在 1..%lld，实际是 %lld", lines, want);
        hy_error(msg);
    }
    size_t start = 0;
    long long idx = 1;
    while (idx < want) {
        while (start < len && src[start] != '\n') start += 1;
        start += 1;
        idx += 1;
    }
    long long w = 0;
    size_t p = start;
    while (p < len) {
        unsigned char c = (unsigned char)src[p];
        if (c == ' ') {
            w += 1;
        } else if (c == '\t') {
            w += tab - (w % tab);
        } else {
            break;
        }
        p += 1;
    }
    return hy_int(w);
}

/* T634 制表位：列 + 制表宽 → 下一个制表位的列号（严格大于 列：列 % 宽 = 0 时结果 = 列 + 宽）
   与 hy_indent_width 配套：缩进宽给当前视觉列，制表位给 Tab 键要跳到的目标列。 */
static HyVal hy_tab_stop(HyVal col_v, HyVal tab_v) {
    long long col = hy_need_int(col_v, "制表位 的 列");
    long long tab = hy_need_int(tab_v, "制表位 的 制表宽");
    if (col < 0) {
        char msg[220];
        snprintf(msg, sizeof msg, "制表位 的 列 必须 ≥ 0，实际是 %lld", col);
        hy_error(msg);
    }
    if (tab < 1) {
        char msg[220];
        snprintf(msg, sizeof msg, "制表位 的 制表宽 必须 ≥ 1，实际是 %lld", tab);
        hy_error(msg);
    }
    return hy_int(col + tab - col % tab);
}

/* T637 列宽：文 + 制表宽 → 整串视觉列宽（制表符跳到下一制表位，其余码点各占 1 列）
   与 hy_indent_width（只看行首前导）互补；UTF-8 续字节不占列。 */
static HyVal hy_col_width(HyVal text_v, HyVal tab_v) {
    const char *s = hy_need_str(text_v, "列宽 的 文");
    long long tab = hy_need_int(tab_v, "列宽 的 制表宽");
    if (tab < 1) {
        char msg[220];
        snprintf(msg, sizeof msg, "列宽 的 制表宽 必须 ≥ 1，实际是 %lld", tab);
        hy_error(msg);
    }
    long long col = 0;
    for (size_t i = 0; s[i]; ++i) {
        unsigned char c = (unsigned char)s[i];
        if ((c & 0xC0) == 0x80) continue;
        if (c == '\t') col = col + tab - (col % tab);
        else col += 1;
    }
    return hy_int(col);
}

/* T638 截到列：文 + 最大列 + 制表宽 → 视觉列宽 ≤ 最大列 的最长前缀
   制表符整颗算：它跳到的下一制表位若超过 最大列，就停在制表符之前。 */
static HyVal hy_cut_to_col(HyVal text_v, HyVal limit_v, HyVal tab_v) {
    const char *s = hy_need_str(text_v, "截到列 的 文");
    long long limit = hy_need_int(limit_v, "截到列 的 最大列");
    long long tab = hy_need_int(tab_v, "截到列 的 制表宽");
    if (limit < 0) {
        char msg[220];
        snprintf(msg, sizeof msg, "截到列 的 最大列 必须 ≥ 0，实际是 %lld", limit);
        hy_error(msg);
    }
    if (tab < 1) {
        char msg[220];
        snprintf(msg, sizeof msg, "截到列 的 制表宽 必须 ≥ 1，实际是 %lld", tab);
        hy_error(msg);
    }
    long long col = 0;
    size_t i = 0, cut = 0;
    size_t len = strlen(s);
    while (i < len) {
        size_t j = i + 1;
        while (j < len && ((unsigned char)s[j] & 0xC0) == 0x80) j += 1;
        unsigned char c = (unsigned char)s[i];
        long long w = (c == '\t') ? col + tab - (col % tab) : col + 1;
        if (w > limit) break;
        col = w;
        i = j;
        cut = j;
    }
    char *out = (char *)hy_alloc(cut + 1);
    memcpy(out, s, cut);
    out[cut] = 0;
    return hy_str_own(out);
}

/* T641 下标列：文 + 下标（字符计数）+ 制表宽 → 前缀 [0, 下标) 的视觉列宽
   与 hy_col_width（整串）、hy_indent_width（只看前导）互补；UTF-8 续字节不占列。 */
static HyVal hy_prefix_col(HyVal text_v, HyVal idx_v, HyVal tab_v) {
    const char *s = hy_need_str(text_v, "下标列 的 文");
    long long idx = hy_need_int(idx_v, "下标列 的 下标");
    long long tab = hy_need_int(tab_v, "下标列 的 制表宽");
    if (tab < 1) {
        char msg[220];
        snprintf(msg, sizeof msg, "下标列 的 制表宽 必须 ≥ 1，实际是 %lld", tab);
        hy_error(msg);
    }
    long long cps = 0;
    for (size_t i = 0; s[i]; ++i) {
        unsigned char c = (unsigned char)s[i];
        if ((c & 0xC0) == 0x80) continue;
        cps += 1;
    }
    if (idx < 0 || idx > cps) {
        char msg[220];
        snprintf(msg, sizeof msg, "下标列 的 下标 必须在 0..%lld，实际是 %lld", cps, idx);
        hy_error(msg);
    }
    long long col = 0, seen = 0;
    size_t i = 0;
    while (s[i] && seen < idx) {
        unsigned char c = (unsigned char)s[i];
        if ((c & 0xC0) == 0x80) { i += 1; continue; }
        if (c == '\t') col = col + tab - (col % tab);
        else col += 1;
        seen += 1;
        i += 1;
        while (s[i] && ((unsigned char)s[i] & 0xC0) == 0x80) i += 1;
    }
    return hy_int(col);
}

/* T642 列到下标：文 + 目标列 + 制表宽 → 使 hy_prefix_col(文, k) ≥ 目标列 的最小 k；整串到不了 → 字符数
   制表符不可切半：目标列落在制表符跳过去的那几列里时，落到该制表符之后。 */
static HyVal hy_col_to_index(HyVal text_v, HyVal target_v, HyVal tab_v) {
    const char *s = hy_need_str(text_v, "列到下标 的 文");
    long long target = hy_need_int(target_v, "列到下标 的 目标列");
    long long tab = hy_need_int(tab_v, "列到下标 的 制表宽");
    if (target < 0) {
        char msg[220];
        snprintf(msg, sizeof msg, "列到下标 的目标列 必须 ≥ 0，实际是 %lld", target);
        hy_error(msg);
    }
    if (tab < 1) {
        char msg[220];
        snprintf(msg, sizeof msg, "列到下标 的 制表宽 必须 ≥ 1，实际是 %lld", tab);
        hy_error(msg);
    }
    if (target == 0) return hy_int(0);
    long long col = 0, cps = 0;
    size_t i = 0;
    while (s[i]) {
        unsigned char c = (unsigned char)s[i];
        if ((c & 0xC0) == 0x80) { i += 1; continue; }
        if (c == '\t') col = col + tab - (col % tab);
        else col += 1;
        cps += 1;
        i += 1;
        while (s[i] && ((unsigned char)s[i] & 0xC0) == 0x80) i += 1;
        if (col >= target) return hy_int(cps);
    }
    return hy_int(cps);
}

/* T645 制表位前：列 + 制表宽 → 严格小于 列 的最大制表位列号（列 = 0 → 0）
   与 hy_tab_stop（严格大于）互补；Shift+Tab 退档与水平裁剪左边界都用它。 */
static HyVal hy_prev_tab_stop(HyVal col_v, HyVal tab_v) {
    long long col = hy_need_int(col_v, "制表位前 的 列");
    long long tab = hy_need_int(tab_v, "制表位前 的 制表宽");
    if (col < 0) {
        char msg[220];
        snprintf(msg, sizeof msg, "制表位前 的 列 必须 ≥ 0，实际是 %lld", col);
        hy_error(msg);
    }
    if (tab < 1) {
        char msg[220];
        snprintf(msg, sizeof msg, "制表位前 的 制表宽 必须 ≥ 1，实际是 %lld", tab);
        hy_error(msg);
    }
    if (col == 0) return hy_int(0);
    return hy_int(((col - 1) / tab) * tab);
}

/* T646 列到下标前：文 + 目标列 + 制表宽 → 最大下标 k 使 hy_prefix_col(文, k) ≤ 目标列
   与 hy_col_to_index（向上取整）相反：目标列落进制表符跳空的几列时，停在制表符之前。 */
static HyVal hy_col_to_index_floor(HyVal text_v, HyVal target_v, HyVal tab_v) {
    const char *s = hy_need_str(text_v, "列到下标前 的 文");
    long long target = hy_need_int(target_v, "列到下标前 的 目标列");
    long long tab = hy_need_int(tab_v, "列到下标前 的 制表宽");
    if (target < 0) {
        char msg[220];
        snprintf(msg, sizeof msg, "列到下标前 的目标列 必须 ≥ 0，实际是 %lld", target);
        hy_error(msg);
    }
    if (tab < 1) {
        char msg[220];
        snprintf(msg, sizeof msg, "列到下标前 的 制表宽 必须 ≥ 1，实际是 %lld", tab);
        hy_error(msg);
    }
    long long col = 0, cps = 0;
    size_t i = 0;
    while (s[i]) {
        unsigned char c = (unsigned char)s[i];
        if ((c & 0xC0) == 0x80) { i += 1; continue; }
        long long w = (c == '\t') ? col + tab - (col % tab) : col + 1;
        if (w > target) break;
        col = w;
        cps += 1;
        i += 1;
        while (s[i] && ((unsigned char)s[i] & 0xC0) == 0x80) i += 1;
    }
    return hy_int(cps);
}

/* T619 偏移：文本 + 行 + 列（都 1 起）→ 1 起码点偏移；列允许指到行末之后（列 = 行宽 + 1） */
static HyVal hy_offset_of(HyVal s, HyVal line_v, HyVal col_v) {
    const char *src = hy_need_str(s, "偏移 的文本");
    long long line = hy_need_int(line_v, "偏移 的 行");
    long long col = hy_need_int(col_v, "偏移 的 列");
    long long total = 1;
    for (size_t i = 0; src[i]; ++i) {
        unsigned char c = (unsigned char)src[i];
        if (c == '\n') total += 1;
    }
    if (line < 1 || line > total) {
        char msg[200];
        snprintf(msg, sizeof msg, "偏移 的 行 必须在 1..%lld，实际是 %lld", total, line);
        hy_error(msg);
    }
    long long cp = 0, seen = 0, lstart = 0, w = 0;
    int found = 0;
    for (size_t i = 0; src[i]; ++i) {
        unsigned char c = (unsigned char)src[i];
        if (!(c < 0x80 || c >= 0xC0)) continue;
        if (c == '\n') {
            if (seen == line - 1) { w = cp - lstart; found = 1; break; }
            seen += 1; cp += 1; lstart = cp;
            continue;
        }
        cp += 1;
    }
    if (!found) w = cp - lstart;
    if (col < 1 || col > w + 1) {
        char msg[200];
        snprintf(msg, sizeof msg, "偏移 的 列 必须在 1..%lld，实际是 %lld", w + 1, col);
        hy_error(msg);
    }
    return hy_int(lstart + col);
}

static HyVal hy_join_impl(HyVal list, const char *sp) {
    size_t cap = 64, len = 0;
    char *buf = (char *)hy_alloc(cap);
    buf[0] = 0;
    size_t sl = strlen(sp);
    for (long long i = 0; i < list.u.l->len; ++i) {
        if (i && sl) {
            while (len + sl + 1 >= cap) { cap *= 2; buf = (char *)realloc(buf, cap); }
            memcpy(buf + len, sp, sl);
            len += sl;
            buf[len] = 0;
        }
        char *t = hy_to_text(list.u.l->items[i]);
        size_t tl = strlen(t);
        while (len + tl + 1 >= cap) { cap *= 2; buf = (char *)realloc(buf, cap); }
        memcpy(buf + len, t, tl);
        len += tl;
        buf[len] = 0;
        free(t);
    }
    return hy_str_own(buf);
}

static HyVal hy_join1(HyVal list) {
    if (list.k != HY_LIST) hy_type_error("连接", "列表", list);
    return hy_join_impl(list, "");
}

static HyVal hy_join2(HyVal list, HyVal sep) {
    if (list.k != HY_LIST) hy_type_error("连接", "列表", list);
    char *sp = hy_to_text(sep);
    HyVal r = hy_join_impl(list, sp);
    free(sp);
    return r;
}

/* T649 字符到字节：文 + 下标 → 前 下标 个字符的 UTF-8 字节数（下标 0 → 0，下标 = 字符数 → 字节长度） */
static HyVal hy_char_to_byte(HyVal text_v, HyVal idx_v) {
    const char *s = hy_need_str(text_v, "字符到字节 的 文");
    long long idx = hy_need_int(idx_v, "字符到字节 的 下标");
    if (idx < 0) {
        char msg[220];
        snprintf(msg, sizeof msg, "字符到字节 的 下标 必须 ≥ 0，实际是 %lld", idx);
        hy_error(msg);
    }
    long long cps = hy_cp_count(s);
    if (idx > cps) {
        char msg[220];
        snprintf(msg, sizeof msg, "字符到字节 的 下标 不能大于 字符数 %lld，实际是 %lld", cps, idx);
        hy_error(msg);
    }
    size_t j = 0;
    long long k = 0;
    while (k < idx && s[j]) {
        j += 1;
        while (s[j] && ((unsigned char)s[j] & 0xC0) == 0x80) j += 1;
        k += 1;
    }
    return hy_int((long long)j);
}

/* T650 字节到字符：文 + 字节偏移 → 该偏移落在第几个字符里（0 起）；落在多字节字符中间时仍返回该字符下标 */
static HyVal hy_byte_to_char(HyVal text_v, HyVal off_v) {
    const char *s = hy_need_str(text_v, "字节到字符 的 文");
    long long off = hy_need_int(off_v, "字节到字符 的 偏移");
    if (off < 0) {
        char msg[220];
        snprintf(msg, sizeof msg, "字节到字符 的 偏移 必须 ≥ 0，实际是 %lld", off);
        hy_error(msg);
    }
    long long total = (long long)strlen(s);
    if (off > total) {
        char msg[220];
        snprintf(msg, sizeof msg, "字节到字符 的 偏移 不能大于 字节长度 %lld，实际是 %lld", total, off);
        hy_error(msg);
    }
    size_t p = 0;
    long long c = 0;
    while (s[p]) {
        unsigned char ch = (unsigned char)s[p];
        size_t len = 1;
        if ((ch & 0xE0) == 0xC0) len = 2;
        else if ((ch & 0xF0) == 0xE0) len = 3;
        else if ((ch & 0xF8) == 0xF0) len = 4;
        if ((long long)(p + len) > off) return hy_int(c);
        p += len;
        c += 1;
    }
    return hy_int(c);
}

static HyVal hy_substr_impl(HyVal s, HyVal start, HyVal len, int has_len) {
    const char *src = hy_need_str(s, "子串");
    long long st = hy_need_int(start, "子串 的起点");
    long long total = hy_cp_count(src);
    if (st < 0 || st > total) {
        char msg[200];
        snprintf(msg, sizeof msg, "子串 的起点 %lld 超出范围（长度 %lld）", st, total);
        hy_error(msg);
    }
    long long want = total - st;
    if (has_len) {
        want = hy_need_int(len, "子串 的长度");
        if (want < 0) hy_error("子串 的长度不能是负数");
    }
    if (want > total - st) want = total - st;
    return hy_str_own(hy_cp_slice(src, st, want));
}

static HyVal hy_substr2(HyVal s, HyVal start) { return hy_substr_impl(s, start, hy_nil(), 0); }
static HyVal hy_substr3(HyVal s, HyVal start, HyVal len) { return hy_substr_impl(s, start, len, 1); }

/* T653 字节切片(文, 起字节, 止字节)：UTF-8 安全按字节切片，两端都向左对齐到字符起点，不切半颗字符。 */
static long long hy_cp_before_byte(const char *s, long long off) {
    size_t p = 0;
    long long c = 0;
    while (s[p]) {
        unsigned char ch = (unsigned char)s[p];
        size_t len = 1;
        if ((ch & 0xE0) == 0xC0) len = 2;
        else if ((ch & 0xF0) == 0xE0) len = 3;
        else if ((ch & 0xF8) == 0xF0) len = 4;
        if ((long long)(p + len) > off) return c;
        p += len;
        c += 1;
    }
    return c;
}

static HyVal hy_byte_slice(HyVal text_v, HyVal start_v, HyVal end_v) {
    const char *src = hy_need_str(text_v, "字节切片 的 文");
    long long st = hy_need_int(start_v, "字节切片 的 起字节");
    long long en = hy_need_int(end_v, "字节切片 的 止字节");
    if (st < 0) {
        char msg[220];
        snprintf(msg, sizeof msg, "字节切片 的 起字节 必须 ≥ 0，实际是 %lld", st);
        hy_error(msg);
    }
    if (en < 0) {
        char msg[220];
        snprintf(msg, sizeof msg, "字节切片 的 止字节 必须 ≥ 0，实际是 %lld", en);
        hy_error(msg);
    }
    long long total = (long long)strlen(src);
    if (en > total) {
        char msg[220];
        snprintf(msg, sizeof msg, "字节切片 的 止字节 不能大于 字节长度 %lld，实际是 %lld", total, en);
        hy_error(msg);
    }
    if (st > en) {
        char msg[220];
        snprintf(msg, sizeof msg, "字节切片 的 起字节 不能大于 止字节 %lld，实际是 %lld", en, st);
        hy_error(msg);
    }
    long long a = hy_cp_before_byte(src, st);
    long long b = hy_cp_before_byte(src, en);
    return hy_substr_impl(text_v, hy_int(a), hy_int(b - a), 1);
}

/* T656 字节查找(文, 子, 起字节)：子 的 UTF-8 字节序列在 文 里首次出现的字节偏移（0 起），找不到回 -1。
   纯字节口径（逐字节 memcmp，不做字符对齐）；空子串回起点本身。 */
static HyVal hy_byte_find(HyVal text_v, HyVal sub_v, HyVal start_v) {
    const char *src = hy_need_str(text_v, "字节查找 的 文");
    const char *needle = hy_need_str(sub_v, "字节查找 的 子");
    long long st = hy_need_int(start_v, "字节查找 的 起字节");
    if (st < 0) {
        char msg[220];
        snprintf(msg, sizeof msg, "字节查找 的 起字节 必须 ≥ 0，实际是 %lld", st);
        hy_error(msg);
    }
    size_t total = strlen(src);
    if ((size_t)st > total) {
        char msg[220];
        snprintf(msg, sizeof msg, "字节查找 的 起字节 不能大于 字节长度 %lld，实际是 %lld", (long long)total, st);
        hy_error(msg);
    }
    size_t nl = strlen(needle);
    if (nl == 0) return hy_int(st);
    size_t i = (size_t)st;
    while (i + nl <= total) {
        if (memcmp(src + i, needle, nl) == 0) return hy_int((long long)i);
        i += 1;
    }
    return hy_int(-1);
}

/* T767 字节位置末(文, 子)：子 的 UTF-8 字节序列在 文 里**最后一次**出现的字节偏移（0 起）。
   找不到回 -1；空子回 字节长度(文)。纯字节口径（逐字节比较，命中点不必落在字符边界上）。 */
static HyVal hy_byte_rfind(HyVal text_v, HyVal sub_v) {
    const char *src = hy_need_str(text_v, "字节位置末 的 文");
    const char *needle = hy_need_str(sub_v, "字节位置末 的 子");
    size_t total = strlen(src);
    size_t nl = strlen(needle);
    if (nl == 0) return hy_int((long long)total);
    if (nl > total) return hy_int(-1);
    size_t i = total - nl;
    for (;;) {
        if (memcmp(src + i, needle, nl) == 0) return hy_int((long long)i);
        if (i == 0) break;
        i -= 1;
    }
    return hy_int(-1);
}

/* T767 字节出现次数(文, 子)：从左往右**不重叠**计数；空子回 0（与 字节位置末 的空子口径不同，故意如此）。 */
static HyVal hy_byte_count(HyVal text_v, HyVal sub_v) {
    const char *src = hy_need_str(text_v, "字节出现次数 的 文");
    const char *needle = hy_need_str(sub_v, "字节出现次数 的 子");
    size_t nl = strlen(needle);
    if (nl == 0) return hy_int(0);
    size_t total = strlen(src);
    long long n = 0;
    size_t i = 0;
    while (i + nl <= total) {
        if (memcmp(src + i, needle, nl) == 0) { n += 1; i += nl; }
        else i += 1;
    }
    return hy_int(n);
}

/* T767 字节位置全(文, 子)：全部出现的字节偏移列表（0 起，**允许重叠**，逐字节推进）；空子回空列表。 */
static HyVal hy_byte_positions(HyVal text_v, HyVal sub_v) {
    const char *src = hy_need_str(text_v, "字节位置全 的 文");
    const char *needle = hy_need_str(sub_v, "字节位置全 的 子");
    HyVal out = hy_list();
    size_t nl = strlen(needle);
    if (nl == 0) return out;
    size_t total = strlen(src);
    size_t i = 0;
    while (i + nl <= total) {
        if (memcmp(src + i, needle, nl) == 0) hy_list_push(out, hy_int((long long)i));
        i += 1;
    }
    return out;
}

/* T770 字节十六进制(字节列表)：每个字节出两位小写十六进制，顺序拼成一个文本；空列表回空文本。
   0 字节允许（输出是文本，不涉及 NUL 承载问题）。 */
static HyVal hy_byte_hex(HyVal v) {
    if (v.k != HY_LIST) hy_type_error("字节十六进制", "列表", v);
    long long n = v.u.l->len;
    char *buf = (char *)hy_alloc((size_t)n * 2 + 1);
    static const char dig[] = "0123456789abcdef";
    for (long long i = 0; i < n; ++i) {
        HyVal x = v.u.l->items[i];
        char msg[300];
        if (x.k != HY_INT) {
            snprintf(msg, sizeof msg, "字节十六进制 的第 %lld 项需要整数，实际是 %s", i, hy_type_name(x));
            free(buf);
            hy_error(msg);
        }
        if (x.u.i < 0 || x.u.i > 255) {
            snprintf(msg, sizeof msg, "字节十六进制 的第 %lld 项必须在 0 到 255 之间，实际是 %lld", i, x.u.i);
            free(buf);
            hy_error(msg);
        }
        buf[i * 2] = dig[(x.u.i >> 4) & 15];
        buf[i * 2 + 1] = dig[x.u.i & 15];
    }
    buf[n * 2] = 0;
    return hy_str_own(buf);
}

/* T770 用：一个字节当十六进制字符看，回 0..15；不是十六进制回 -1。 */
static int hy_hex_nibble(unsigned char b) {
    if (b >= '0' && b <= '9') return b - '0';
    if (b >= 'a' && b <= 'f') return b - 'a' + 10;
    if (b >= 'A' && b <= 'F') return b - 'A' + 10;
    return -1;
}

/* T770 十六进制字节(文本)：两字符一字节的逆运算，大小写都收；空文本回空列表。
   长度按 UTF-8 字节数算：奇数长度报错；非十六进制字节报错（1 起的位置 + 0x 大写值）。 */
static HyVal hy_byte_unhex(HyVal tv) {
    const char *s = hy_need_str(tv, "十六进制字节");
    size_t n = strlen(s);
    if (n % 2 != 0) {
        char msg[220];
        snprintf(msg, sizeof msg, "十六进制字节 的文本长度必须是偶数，实际是 %lld 个字节", (long long)n);
        hy_error(msg);
    }
    HyVal out = hy_list();
    for (size_t i = 0; i < n; i += 2) {
        int hi = hy_hex_nibble((unsigned char)s[i]);
        if (hi < 0) {
            char msg[220];
            snprintf(msg, sizeof msg, "十六进制字节 的第 %lld 个字节不是十六进制（0x%02X）",
                     (long long)i + 1, (unsigned)(unsigned char)s[i]);
            hy_error(msg);
        }
        int lo = hy_hex_nibble((unsigned char)s[i + 1]);
        if (lo < 0) {
            char msg[220];
            snprintf(msg, sizeof msg, "十六进制字节 的第 %lld 个字节不是十六进制（0x%02X）",
                     (long long)i + 2, (unsigned)(unsigned char)s[i + 1]);
            hy_error(msg);
        }
        hy_list_push(out, hy_int((long long)(hi * 16 + lo)));
    }
    return out;
}

/* T772 整数转字节(值, 宽)：大端字节列表，长度 = 宽（1..8）；值必须 0..2^63−1 且 < 256^宽。
   宽 8 的上限就是 2^63−1（有符号 64 位），与解释器同一口径。 */
static HyVal hy_int_to_bytes(HyVal val_v, HyVal width_v) {
    long long n = hy_need_int(val_v, "整数转字节 的值");
    long long w = hy_need_int(width_v, "整数转字节 的宽");
    char msg[220];
    if (w < 1 || w > 8) {
        snprintf(msg, sizeof msg, "整数转字节 的宽 必须在 1 到 8 之间，实际是 %lld", w);
        hy_error(msg);
    }
    if (n < 0) {
        snprintf(msg, sizeof msg, "整数转字节 的值 不能为负：%lld", n);
        hy_error(msg);
    }
    unsigned long long top;
    if (w == 8) {
        top = 9223372036854775807ULL;
    } else {
        top = (1ULL << (8 * (int)w)) - 1ULL;
    }
    if ((unsigned long long)n > top) {
        snprintf(msg, sizeof msg, "整数转字节 的值 %lld 放不进 %lld 个字节", n, w);
        hy_error(msg);
    }
    HyVal out = hy_list();
    for (int i = (int)w - 1; i >= 0; --i) {
        hy_list_push(out, hy_int((long long)(((unsigned long long)n >> (8 * i)) & 255ULL)));
    }
    return out;
}

/* T772 字节转整数(字节)：大端拼成无符号整数；1..8 项、每项 0..255；结果不得超过 2^63−1。 */
static HyVal hy_bytes_to_int(HyVal v) {
    if (v.k != HY_LIST) hy_type_error("字节转整数", "列表", v);
    long long n = v.u.l->len;
    char msg[260];
    if (n == 0) hy_error("字节转整数 至少需要 1 个字节");
    if (n > 8) {
        snprintf(msg, sizeof msg, "字节转整数 最多接受 8 个字节，实际是 %lld 个", n);
        hy_error(msg);
    }
    unsigned long long acc = 0;
    for (long long i = 0; i < n; ++i) {
        HyVal x = v.u.l->items[i];
        if (x.k != HY_INT) {
            snprintf(msg, sizeof msg, "字节转整数 的第 %lld 项需要整数，实际是 %s", i, hy_type_name(x));
            hy_error(msg);
        }
        if (x.u.i < 0 || x.u.i > 255) {
            snprintf(msg, sizeof msg, "字节转整数 的第 %lld 项必须在 0 到 255 之间，实际是 %lld", i, x.u.i);
            hy_error(msg);
        }
        acc = acc * 256ULL + (unsigned long long)x.u.i;
    }
    if (acc > 9223372036854775807ULL) {
        snprintf(msg, sizeof msg, "字节转整数 的结果 %llu 超出 64 位有符号整数范围", acc);
        hy_error(msg);
    }
    return hy_int((long long)acc);
}

/* T661 子串全部位置(文, 子)：子 在 文 里每次出现的 1 起码点位置（允许重叠），空子回空列表。
   只在字符边界上匹配（与 Python str.find 同口径），与 字节查找（0 起字节、只回首个）区分。 */
static HyVal hy_substr_positions(HyVal text_v, HyVal sub_v) {
    const char *src = hy_need_str(text_v, "子串全部位置 的 文");
    const char *needle = hy_need_str(sub_v, "子串全部位置 的 子");
    HyVal out = hy_list();
    size_t nl = strlen(needle);
    if (nl == 0) return out;
    size_t total = strlen(src);
    size_t p = 0;
    long long c = 1;
    while (p < total) {
        if (p + nl <= total && memcmp(src + p, needle, nl) == 0) hy_list_push(out, hy_int(c));
        unsigned char ch = (unsigned char)src[p];
        size_t len = 1;
        if ((ch & 0xE0) == 0xC0) len = 2;
        else if ((ch & 0xF0) == 0xE0) len = 3;
        else if ((ch & 0xF8) == 0xF0) len = 4;
        p += len;
        c += 1;
    }
    return out;
}

/* T670 子串位置末(文, 子)：子 在 文 里最后一次出现的 1 起码点位置；找不到回 0，空子回 0。
   只在码点边界上比对（同一个 nl 长度的 memcmp），与 子串位置（首次、吃起点）互补。 */
static HyVal hy_substr_pos_last(HyVal text_v, HyVal sub_v) {
    const char *src = hy_need_str(text_v, "子串位置末 的 文");
    const char *needle = hy_need_str(sub_v, "子串位置末 的 子");
    size_t nl = strlen(needle);
    if (nl == 0) return hy_int(0);
    size_t total = strlen(src);
    size_t p = 0;
    long long c = 1;
    long long last = 0;
    while (p < total) {
        if (p + nl <= total && memcmp(src + p, needle, nl) == 0) last = c;
        unsigned char ch = (unsigned char)src[p];
        size_t len = 1;
        if ((ch & 0xE0) == 0xC0) len = 2;
        else if ((ch & 0xF0) == 0xE0) len = 3;
        else if ((ch & 0xF8) == 0xF0) len = 4;
        p += len;
        c += 1;
    }
    return hy_int(last);
}

/* ---------- T667：东亚显示宽度表（481 段非 1 区间，起,止,宽 三元组，按 起 升序） ----------
   W/F 记 2 列；Cc/Cf/Mn/Me/Zl/Zp 记 0 列；其余（含 Ambiguous）记 1 列。
   与 hanyan.py 的 _EAW_表文 是同一份数据，改动必须两端同时改。 */
static const int hy_eaw[] = {
    0, 31, 0, 127, 159, 0, 173, 173, 0,
    768, 879, 0, 1155, 1161, 0, 1425, 1469, 0,
    1471, 1471, 0, 1473, 1474, 0, 1476, 1477, 0,
    1479, 1479, 0, 1536, 1541, 0, 1552, 1562, 0,
    1564, 1564, 0, 1611, 1631, 0, 1648, 1648, 0,
    1750, 1757, 0, 1759, 1764, 0, 1767, 1768, 0,
    1770, 1773, 0, 1807, 1807, 0, 1809, 1809, 0,
    1840, 1866, 0, 1958, 1968, 0, 2027, 2035, 0,
    2045, 2045, 0, 2070, 2073, 0, 2075, 2083, 0,
    2085, 2087, 0, 2089, 2093, 0, 2137, 2139, 0,
    2192, 2193, 0, 2200, 2207, 0, 2250, 2306, 0,
    2362, 2362, 0, 2364, 2364, 0, 2369, 2376, 0,
    2381, 2381, 0, 2385, 2391, 0, 2402, 2403, 0,
    2433, 2433, 0, 2492, 2492, 0, 2497, 2500, 0,
    2509, 2509, 0, 2530, 2531, 0, 2558, 2558, 0,
    2561, 2562, 0, 2620, 2620, 0, 2625, 2626, 0,
    2631, 2632, 0, 2635, 2637, 0, 2641, 2641, 0,
    2672, 2673, 0, 2677, 2677, 0, 2689, 2690, 0,
    2748, 2748, 0, 2753, 2757, 0, 2759, 2760, 0,
    2765, 2765, 0, 2786, 2787, 0, 2810, 2815, 0,
    2817, 2817, 0, 2876, 2876, 0, 2879, 2879, 0,
    2881, 2884, 0, 2893, 2893, 0, 2901, 2902, 0,
    2914, 2915, 0, 2946, 2946, 0, 3008, 3008, 0,
    3021, 3021, 0, 3072, 3072, 0, 3076, 3076, 0,
    3132, 3132, 0, 3134, 3136, 0, 3142, 3144, 0,
    3146, 3149, 0, 3157, 3158, 0, 3170, 3171, 0,
    3201, 3201, 0, 3260, 3260, 0, 3263, 3263, 0,
    3270, 3270, 0, 3276, 3277, 0, 3298, 3299, 0,
    3328, 3329, 0, 3387, 3388, 0, 3393, 3396, 0,
    3405, 3405, 0, 3426, 3427, 0, 3457, 3457, 0,
    3530, 3530, 0, 3538, 3540, 0, 3542, 3542, 0,
    3633, 3633, 0, 3636, 3642, 0, 3655, 3662, 0,
    3761, 3761, 0, 3764, 3772, 0, 3784, 3790, 0,
    3864, 3865, 0, 3893, 3893, 0, 3895, 3895, 0,
    3897, 3897, 0, 3953, 3966, 0, 3968, 3972, 0,
    3974, 3975, 0, 3981, 3991, 0, 3993, 4028, 0,
    4038, 4038, 0, 4141, 4144, 0, 4146, 4151, 0,
    4153, 4154, 0, 4157, 4158, 0, 4184, 4185, 0,
    4190, 4192, 0, 4209, 4212, 0, 4226, 4226, 0,
    4229, 4230, 0, 4237, 4237, 0, 4253, 4253, 0,
    4352, 4447, 2, 4957, 4959, 0, 5906, 5908, 0,
    5938, 5939, 0, 5970, 5971, 0, 6002, 6003, 0,
    6068, 6069, 0, 6071, 6077, 0, 6086, 6086, 0,
    6089, 6099, 0, 6109, 6109, 0, 6155, 6159, 0,
    6277, 6278, 0, 6313, 6313, 0, 6432, 6434, 0,
    6439, 6440, 0, 6450, 6450, 0, 6457, 6459, 0,
    6679, 6680, 0, 6683, 6683, 0, 6742, 6742, 0,
    6744, 6750, 0, 6752, 6752, 0, 6754, 6754, 0,
    6757, 6764, 0, 6771, 6780, 0, 6783, 6783, 0,
    6832, 6862, 0, 6912, 6915, 0, 6964, 6964, 0,
    6966, 6970, 0, 6972, 6972, 0, 6978, 6978, 0,
    7019, 7027, 0, 7040, 7041, 0, 7074, 7077, 0,
    7080, 7081, 0, 7083, 7085, 0, 7142, 7142, 0,
    7144, 7145, 0, 7149, 7149, 0, 7151, 7153, 0,
    7212, 7219, 0, 7222, 7223, 0, 7376, 7378, 0,
    7380, 7392, 0, 7394, 7400, 0, 7405, 7405, 0,
    7412, 7412, 0, 7416, 7417, 0, 7616, 7679, 0,
    8203, 8207, 0, 8232, 8238, 0, 8288, 8292, 0,
    8294, 8303, 0, 8400, 8432, 0, 8986, 8987, 2,
    9001, 9002, 2, 9193, 9196, 2, 9200, 9200, 2,
    9203, 9203, 2, 9725, 9726, 2, 9748, 9749, 2,
    9800, 9811, 2, 9855, 9855, 2, 9875, 9875, 2,
    9889, 9889, 2, 9898, 9899, 2, 9917, 9918, 2,
    9924, 9925, 2, 9934, 9934, 2, 9940, 9940, 2,
    9962, 9962, 2, 9970, 9971, 2, 9973, 9973, 2,
    9978, 9978, 2, 9981, 9981, 2, 9989, 9989, 2,
    9994, 9995, 2, 10024, 10024, 2, 10060, 10060, 2,
    10062, 10062, 2, 10067, 10069, 2, 10071, 10071, 2,
    10133, 10135, 2, 10160, 10160, 2, 10175, 10175, 2,
    11035, 11036, 2, 11088, 11088, 2, 11093, 11093, 2,
    11503, 11505, 0, 11647, 11647, 0, 11744, 11775, 0,
    11904, 11929, 2, 11931, 12019, 2, 12032, 12245, 2,
    12272, 12283, 2, 12288, 12329, 2, 12330, 12333, 0,
    12334, 12350, 2, 12353, 12438, 2, 12441, 12442, 0,
    12443, 12543, 2, 12549, 12591, 2, 12593, 12686, 2,
    12688, 12771, 2, 12784, 12830, 2, 12832, 12871, 2,
    12880, 19903, 2, 19968, 42124, 2, 42128, 42182, 2,
    42607, 42610, 0, 42612, 42621, 0, 42654, 42655, 0,
    42736, 42737, 0, 43010, 43010, 0, 43014, 43014, 0,
    43019, 43019, 0, 43045, 43046, 0, 43052, 43052, 0,
    43204, 43205, 0, 43232, 43249, 0, 43263, 43263, 0,
    43302, 43309, 0, 43335, 43345, 0, 43360, 43388, 2,
    43392, 43394, 0, 43443, 43443, 0, 43446, 43449, 0,
    43452, 43453, 0, 43493, 43493, 0, 43561, 43566, 0,
    43569, 43570, 0, 43573, 43574, 0, 43587, 43587, 0,
    43596, 43596, 0, 43644, 43644, 0, 43696, 43696, 0,
    43698, 43700, 0, 43703, 43704, 0, 43710, 43711, 0,
    43713, 43713, 0, 43756, 43757, 0, 43766, 43766, 0,
    44005, 44005, 0, 44008, 44008, 0, 44013, 44013, 0,
    44032, 55203, 2, 63744, 64255, 2, 64286, 64286, 0,
    65024, 65039, 0, 65040, 65049, 2, 65056, 65071, 0,
    65072, 65106, 2, 65108, 65126, 2, 65128, 65131, 2,
    65279, 65279, 0, 65281, 65376, 2, 65504, 65510, 2,
    65529, 65531, 0, 66045, 66045, 0, 66272, 66272, 0,
    66422, 66426, 0, 68097, 68099, 0, 68101, 68102, 0,
    68108, 68111, 0, 68152, 68154, 0, 68159, 68159, 0,
    68325, 68326, 0, 68900, 68903, 0, 69291, 69292, 0,
    69373, 69375, 0, 69446, 69456, 0, 69506, 69509, 0,
    69633, 69633, 0, 69688, 69702, 0, 69744, 69744, 0,
    69747, 69748, 0, 69759, 69761, 0, 69811, 69814, 0,
    69817, 69818, 0, 69821, 69821, 0, 69826, 69826, 0,
    69837, 69837, 0, 69888, 69890, 0, 69927, 69931, 0,
    69933, 69940, 0, 70003, 70003, 0, 70016, 70017, 0,
    70070, 70078, 0, 70089, 70092, 0, 70095, 70095, 0,
    70191, 70193, 0, 70196, 70196, 0, 70198, 70199, 0,
    70206, 70206, 0, 70209, 70209, 0, 70367, 70367, 0,
    70371, 70378, 0, 70400, 70401, 0, 70459, 70460, 0,
    70464, 70464, 0, 70502, 70508, 0, 70512, 70516, 0,
    70712, 70719, 0, 70722, 70724, 0, 70726, 70726, 0,
    70750, 70750, 0, 70835, 70840, 0, 70842, 70842, 0,
    70847, 70848, 0, 70850, 70851, 0, 71090, 71093, 0,
    71100, 71101, 0, 71103, 71104, 0, 71132, 71133, 0,
    71219, 71226, 0, 71229, 71229, 0, 71231, 71232, 0,
    71339, 71339, 0, 71341, 71341, 0, 71344, 71349, 0,
    71351, 71351, 0, 71453, 71455, 0, 71458, 71461, 0,
    71463, 71467, 0, 71727, 71735, 0, 71737, 71738, 0,
    71995, 71996, 0, 71998, 71998, 0, 72003, 72003, 0,
    72148, 72151, 0, 72154, 72155, 0, 72160, 72160, 0,
    72193, 72202, 0, 72243, 72248, 0, 72251, 72254, 0,
    72263, 72263, 0, 72273, 72278, 0, 72281, 72283, 0,
    72330, 72342, 0, 72344, 72345, 0, 72752, 72758, 0,
    72760, 72765, 0, 72767, 72767, 0, 72850, 72871, 0,
    72874, 72880, 0, 72882, 72883, 0, 72885, 72886, 0,
    73009, 73014, 0, 73018, 73018, 0, 73020, 73021, 0,
    73023, 73029, 0, 73031, 73031, 0, 73104, 73105, 0,
    73109, 73109, 0, 73111, 73111, 0, 73459, 73460, 0,
    73472, 73473, 0, 73526, 73530, 0, 73536, 73536, 0,
    73538, 73538, 0, 78896, 78912, 0, 78919, 78933, 0,
    92912, 92916, 0, 92976, 92982, 0, 94031, 94031, 0,
    94095, 94098, 0, 94176, 94179, 2, 94180, 94180, 0,
    94192, 94193, 2, 94208, 100343, 2, 100352, 101589, 2,
    101632, 101640, 2, 110576, 110579, 2, 110581, 110587, 2,
    110589, 110590, 2, 110592, 110882, 2, 110898, 110898, 2,
    110928, 110930, 2, 110933, 110933, 2, 110948, 110951, 2,
    110960, 111355, 2, 113821, 113822, 0, 113824, 113827, 0,
    118528, 118573, 0, 118576, 118598, 0, 119143, 119145, 0,
    119155, 119170, 0, 119173, 119179, 0, 119210, 119213, 0,
    119362, 119364, 0, 121344, 121398, 0, 121403, 121452, 0,
    121461, 121461, 0, 121476, 121476, 0, 121499, 121503, 0,
    121505, 121519, 0, 122880, 122886, 0, 122888, 122904, 0,
    122907, 122913, 0, 122915, 122916, 0, 122918, 122922, 0,
    123023, 123023, 0, 123184, 123190, 0, 123566, 123566, 0,
    123628, 123631, 0, 124140, 124143, 0, 125136, 125142, 0,
    125252, 125258, 0, 126980, 126980, 2, 127183, 127183, 2,
    127374, 127374, 2, 127377, 127386, 2, 127488, 127490, 2,
    127504, 127547, 2, 127552, 127560, 2, 127568, 127569, 2,
    127584, 127589, 2, 127744, 127776, 2, 127789, 127797, 2,
    127799, 127868, 2, 127870, 127891, 2, 127904, 127946, 2,
    127951, 127955, 2, 127968, 127984, 2, 127988, 127988, 2,
    127992, 128062, 2, 128064, 128064, 2, 128066, 128252, 2,
    128255, 128317, 2, 128331, 128334, 2, 128336, 128359, 2,
    128378, 128378, 2, 128405, 128406, 2, 128420, 128420, 2,
    128507, 128591, 2, 128640, 128709, 2, 128716, 128716, 2,
    128720, 128722, 2, 128725, 128727, 2, 128732, 128735, 2,
    128747, 128748, 2, 128756, 128764, 2, 128992, 129003, 2,
    129008, 129008, 2, 129292, 129338, 2, 129340, 129349, 2,
    129351, 129535, 2, 129648, 129660, 2, 129664, 129672, 2,
    129680, 129725, 2, 129727, 129733, 2, 129742, 129755, 2,
    129760, 129768, 2, 129776, 129784, 2, 131072, 196605, 2,
    196608, 262141, 2, 917505, 917505, 0, 917536, 917631, 0,
    917760, 917999, 0,
};

static int hy_eaw_width(long long cp) {
    long long lo = 0, hi = (long long)(sizeof hy_eaw / sizeof hy_eaw[0]) / 3 - 1;
    while (lo <= hi) {
        long long mid = (lo + hi) / 2;
        long long st = hy_eaw[mid * 3], en = hy_eaw[mid * 3 + 1];
        if (cp < st) hi = mid - 1;
        else if (cp > en) lo = mid + 1;
        else return hy_eaw[mid * 3 + 2];
    }
    return 1;
}

static long long hy_utf8_cp(const unsigned char *p, size_t *step) {
    if (p[0] < 0x80) { *step = 1; return p[0]; }
    if ((p[0] & 0xE0) == 0xC0) { *step = 2; return ((long long)(p[0] & 0x1F) << 6) | (p[1] & 0x3F); }
    if ((p[0] & 0xF0) == 0xE0) { *step = 3; return ((long long)(p[0] & 0x0F) << 12) | ((long long)(p[1] & 0x3F) << 6) | (p[2] & 0x3F); }
    *step = 4; return ((long long)(p[0] & 0x07) << 18) | ((long long)(p[1] & 0x3F) << 12) | ((long long)(p[2] & 0x3F) << 6) | (p[3] & 0x3F);
}

static HyVal hy_char_width(HyVal v) {
    const char *s = hy_need_str(v, "字符宽 的 字");
    long long total = hy_cp_count(s);
    if (total != 1) {
        char msg[220];
        snprintf(msg, sizeof msg, "字符宽 的 字 必须是单个码点，实际是 %lld 个码点", total);
        hy_error(msg);
    }
    size_t step = 0;
    long long cp = hy_utf8_cp((const unsigned char *)s, &step);
    return hy_int(hy_eaw_width(cp));
}

static HyVal hy_display_width(HyVal v) {
    const char *s = hy_need_str(v, "显示宽 的 文");
    long long w = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        size_t step = 0;
        long long cp = hy_utf8_cp(p, &step);
        w += hy_eaw_width(cp);
        p += step;
    }
    return hy_int(w);
}

/* T676 显示列宽(文, 制表宽)：可见宽度合计（字符宽 逐码点，制表符跳到下一制表位，换行/回车 0 列）。
   与 列宽 的分工：列宽 是排版列（汉字 1 列），显示列宽 是屏幕格子数（汉字 2 格、tab 展开）。 */
static HyVal hy_disp_width(HyVal text_v, HyVal tab_v) {
    const char *s = hy_need_str(text_v, "显示列宽 的 文");
    long long tab = hy_need_int(tab_v, "显示列宽 的 制表宽");
    if (tab < 1) {
        char msg[220];
        snprintf(msg, sizeof msg, "显示列宽 的 制表宽 必须 ≥ 1，实际是 %lld", tab);
        hy_error(msg);
    }
    long long col = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        size_t step = 0;
        long long cp = hy_utf8_cp(p, &step);
        if (cp == 9) col = col + tab - col % tab;
        else col += hy_eaw_width(cp);
        p += step;
    }
    return hy_int(col);
}

/* T680 显示展开(文, 制表宽)：把整行里的制表符换成空格（对齐到下一制表位），其余码点原样。
   与 缩进对齐_展开制表（只展开前导）分工：这个供画布逐格绘制整行。
   不允许换行/回车（调用方先按行切分）；列宽口径同 显示列宽（汉字 2 格、控制字符 0 格）。 */
static HyVal hy_disp_expand(HyVal text_v, HyVal tab_v) {
    const char *s = hy_need_str(text_v, "显示展开 的 文");
    long long tab = hy_need_int(tab_v, "显示展开 的 制表宽");
    char msg[220];
    if (tab < 1) {
        snprintf(msg, sizeof msg, "显示展开 的 制表宽 必须 ≥ 1，实际是 %lld", tab);
        hy_error(msg);
    }
    long long cps = hy_cp_count(s);
    size_t cap = strlen(s) + (size_t)tab * (size_t)(cps + 1) + 2;
    char *out = (char *)hy_alloc(cap);
    size_t len = 0;
    long long col = 0;
    const unsigned char *q = (const unsigned char *)s;
    while (*q) {
        size_t step = 0;
        long long cp = hy_utf8_cp(q, &step);
        if (cp == 10 || cp == 13) hy_error("显示展开 的 文 不能包含换行或回车（请先按行切分）");
        if (cp == 9) {
            long long n = tab - col % tab, i;
            for (i = 0; i < n; i++) out[len++] = ' ';
            col = col + n;
        } else {
            memcpy(out + len, q, step);
            len += step;
            col = col + hy_eaw_width(cp);
        }
        q += step;
    }
    out[len] = 0;
    return hy_str_own(out);
}

/* T683 显示列表(文, 制表宽)：逐码点的显示列前缀表（长度(文)+1 个整数，L[0]=0，末项=显示列宽）。
   口径同 显示列宽（汉字/全角 2 格、零宽 0 格、制表符跳到下一制表位）；
   给鼠标命中测试与窗口左裁剪做 O(1) 查表。 */
static HyVal hy_disp_list(HyVal text_v, HyVal tab_v) {
    const char *s = hy_need_str(text_v, "显示列表 的 文");
    long long tab = hy_need_int(tab_v, "显示列表 的 制表宽");
    char msg[220];
    if (tab < 1) {
        snprintf(msg, sizeof msg, "显示列表 的 制表宽 必须 ≥ 1，实际是 %lld", tab);
        hy_error(msg);
    }
    HyVal out = hy_list();
    long long col = 0;
    hy_list_push(out, hy_int(0));
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        size_t step = 0;
        long long cp = hy_utf8_cp(p, &step);
        if (cp == 9) col = col + tab - col % tab;
        else col += hy_eaw_width(cp);
        hy_list_push(out, hy_int(col));
        p += step;
    }
    return out;
}

/* T686 显示列表到下标(表, 显示列)：把 T683 的前缀表二分查成 [码点下标, 格内偏移]。
   下标 = 最大 i 使 表[i] ≤ 显示列（相等台阶取最靠后），偏移 = 显示列 - 表[i]；
   显示列 < 0 钳到 0，≥ 末项 → [长度(表)-1, 0]（行尾）。表违反硬约束逐条报错。 */
/* T689 显示列表到列(表, 下标)：前缀表 + 码点下标 -> 该下标起点的显示列。
   下标 钳到 [0, 长度(表)-1]；表违反硬约束（非列表/空/首项非 0/含非整数/非单调）逐条报错，不静默钳。 */
/* T692 位置显示列(文, 位置, 制表宽)：1 起码点位置 → 该位置所在行内 0 起显示列（画光标）。
   分行只认 '\n'（同 位置行列 口径）；行内口径同 显示列宽：制表符从行首 0 列起跳制表位、
   汉字 2 格、'\r' 0 格，'\n' 把列重置到新行 0。位置范围 1..码点数+1，越界报错。 */
static HyVal hy_pos_disp_col(HyVal text_v, HyVal pos_v, HyVal tab_v) {
    const char *s = hy_need_str(text_v, "位置显示列 的文本");
    long long pos = hy_need_int(pos_v, "位置显示列 的 位置");
    long long tab = hy_need_int(tab_v, "位置显示列 的 制表宽");
    char msg[240];
    if (tab < 1) {
        snprintf(msg, sizeof msg, "位置显示列 的 制表宽 必须 ≥ 1，实际是 %lld", tab);
        hy_error(msg);
    }
    long long n = hy_cp_count(s);
    if (pos < 1 || pos > n + 1) {
        snprintf(msg, sizeof msg, "位置显示列 的 位置 必须在 1..%lld，实际是 %lld", n + 1, pos);
        hy_error(msg);
    }
    long long col = 0, i = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (i < pos - 1 && *p) {
        size_t step = 0;
        long long cp = hy_utf8_cp(p, &step);
        if (cp == 10) col = 0;
        else if (cp == 9) col = col + tab - col % tab;
        else if (cp != 13) col += hy_eaw_width(cp);
        p += step;
        i++;
    }
    return hy_int(col);
}

/* T695 位置显示行列(文, 位置, 制表宽)：一次扫描给 [行(1 起), 行内显示列(0 起), 该行显示宽]。
   行口径同 位置行列（只认 '\n'，末尾换行算下一行开头）；显示列口径同 位置显示列
   （制表符从行首跳制表位、汉字 2 格、'\r' 与 '\n' 0 格）；行宽 = 该行内容（不含 '\n'）的显示列宽合计。
   位置范围 1..码点数+1，越界报错。 */
static HyVal hy_pos_disp_rowcol(HyVal text_v, HyVal pos_v, HyVal tab_v) {
    const char *s = hy_need_str(text_v, "位置显示行列 的文本");
    long long pos = hy_need_int(pos_v, "位置显示行列 的 位置");
    long long tab = hy_need_int(tab_v, "位置显示行列 的 制表宽");
    char msg[240];
    if (tab < 1) {
        snprintf(msg, sizeof msg, "位置显示行列 的 制表宽 必须 ≥ 1，实际是 %lld", tab);
        hy_error(msg);
    }
    long long n = hy_cp_count(s);
    if (pos < 1 || pos > n + 1) {
        snprintf(msg, sizeof msg, "位置显示行列 的 位置 必须在 1..%lld，实际是 %lld", n + 1, pos);
        hy_error(msg);
    }
    long long row = 1, col = 0, line_w = 0, caret_row = 0, caret_col = 0, width = -1, i = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        size_t step = 0;
        long long cp = hy_utf8_cp(p, &step);
        if (i == pos - 1) { caret_row = row; caret_col = col; }
        if (cp == 10) {
            if (caret_row == row && width < 0) width = line_w;
            row += 1;
            col = 0;
            line_w = 0;
        } else if (cp == 9) {
            long long st = tab - col % tab;
            col += st;
            line_w += st;
        } else {
            long long wch = (cp == 13) ? 0 : hy_eaw_width(cp);
            col += wch;
            line_w += wch;
        }
        p += step;
        i++;
    }
    if (caret_row == 0) { caret_row = row; caret_col = col; }
    if (width < 0) width = line_w;
    HyVal out = hy_list();
    hy_list_push(out, hy_int(caret_row));
    hy_list_push(out, hy_int(caret_col));
    hy_list_push(out, hy_int(width));
    return out;
}

/* T698 显示列偏移(文, 行, 显示列, 制表宽)：位置显示列 的反查（鼠标点击落光标）。
   行口径同 行起点/行文（只认 '\n'，末尾换行不造空行）；显示列口径同 位置显示列；
   落在制表符展开格内部回制表符自身（floor，区别于 显示列到下标 的 ceil）；落在宽字符第二格回该字符；
   '\r' 0 格不占位；显示列 ≥ 行显示宽时回行末位置（该行最后一个字符之后）。行范围 1..行数，越界报错。 */
static HyVal hy_pos_disp_offset(HyVal text_v, HyVal row_v, HyVal col_v, HyVal tab_v) {
    const char *s = hy_need_str(text_v, "显示列偏移 的文本");
    long long row = hy_need_int(row_v, "显示列偏移 的 行");
    long long col = hy_need_int(col_v, "显示列偏移 的 显示列");
    long long tab = hy_need_int(tab_v, "显示列偏移 的 制表宽");
    char msg[240];
    if (tab < 1) {
        snprintf(msg, sizeof msg, "显示列偏移 的 制表宽 必须 ≥ 1，实际是 %lld", tab);
        hy_error(msg);
    }
    long long n = hy_cp_count(s);
    long long rows = 1, idx = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        size_t step = 0;
        long long cp = hy_utf8_cp(p, &step);
        if (cp == 10 && idx + 1 < n) rows += 1;
        p += step;
        idx++;
    }
    if (row < 1 || row > rows) {
        snprintf(msg, sizeof msg, "显示列偏移 的 行 必须在 1..%lld，实际是 %lld", rows, row);
        hy_error(msg);
    }
    if (col < 0) {
        snprintf(msg, sizeof msg, "显示列偏移 的 显示列 必须 ≥ 0，实际是 %lld", col);
        hy_error(msg);
    }
    long long r = 1;
    idx = 0;
    p = (const unsigned char *)s;
    while (r < row && *p) {
        size_t step = 0;
        long long cp = hy_utf8_cp(p, &step);
        p += step;
        idx++;
        if (cp == 10) r += 1;
    }
    long long c = 0;
    while (*p) {
        size_t step = 0;
        long long cp = hy_utf8_cp(p, &step);
        if (cp == 10) break;
        long long w;
        if (cp == 9) w = tab - c % tab;
        else if (cp == 13) w = 0;
        else w = hy_eaw_width(cp);
        if (w > 0 && col >= c && col < c + w) return hy_int(idx + 1);
        c += w;
        p += step;
        idx++;
    }
    return hy_int(idx + 1);
}

static HyVal hy_disp_list_to_col(HyVal table_v, HyVal idx_v) {
    if (table_v.k != HY_LIST) hy_type_error("显示列表到列 的 表", "列表", table_v);
    char msg[260];
    long long n = table_v.u.l->len;
    if (n == 0) hy_error("显示列表到列 的 表 不能为空（至少要有一项 0）");
    for (long long i = 0; i < n; ++i) {
        HyVal item = table_v.u.l->items[i];
        if (item.k != HY_INT) {
            snprintf(msg, sizeof msg, "显示列表到列 的 表 第 %lld 项需要整数，实际是 %s",
                     i + 1, hy_type_name(item));
            hy_error(msg);
        }
    }
    long long first = table_v.u.l->items[0].u.i;
    if (first != 0) {
        snprintf(msg, sizeof msg, "显示列表到列 的 表 首项必须是 0，实际是 %lld", first);
        hy_error(msg);
    }
    for (long long i = 1; i < n; ++i) {
        long long prev = table_v.u.l->items[i - 1].u.i, cur = table_v.u.l->items[i].u.i;
        if (prev > cur) {
            snprintf(msg, sizeof msg, "显示列表到列 的 表 必须单调不减，第 %lld 项 %lld > 第 %lld 项 %lld",
                     i, prev, i + 1, cur);
            hy_error(msg);
        }
    }
    long long idx = hy_need_int(idx_v, "显示列表到列 的 下标");
    if (idx < 0) idx = 0;
    if (idx > n - 1) idx = n - 1;
    return hy_int(table_v.u.l->items[idx].u.i);
}

static HyVal hy_disp_list_to_index(HyVal table_v, HyVal col_v) {
    if (table_v.k != HY_LIST) hy_type_error("显示列表到下标 的 表", "列表", table_v);
    char msg[260];
    long long n = table_v.u.l->len;
    if (n == 0) hy_error("显示列表到下标 的 表 不能为空（至少要有一项 0）");
    for (long long i = 0; i < n; ++i) {
        HyVal item = table_v.u.l->items[i];
        if (item.k != HY_INT) {
            snprintf(msg, sizeof msg, "显示列表到下标 的 表 第 %lld 项需要整数，实际是 %s",
                     i + 1, hy_type_name(item));
            hy_error(msg);
        }
    }
    long long first = table_v.u.l->items[0].u.i;
    if (first != 0) {
        snprintf(msg, sizeof msg, "显示列表到下标 的 表 首项必须是 0，实际是 %lld", first);
        hy_error(msg);
    }
    for (long long i = 1; i < n; ++i) {
        long long prev = table_v.u.l->items[i - 1].u.i, cur = table_v.u.l->items[i].u.i;
        if (prev > cur) {
            snprintf(msg, sizeof msg, "显示列表到下标 的 表 必须单调不减，第 %lld 项 %lld > 第 %lld 项 %lld",
                     i, prev, i + 1, cur);
            hy_error(msg);
        }
    }
    long long col = hy_need_int(col_v, "显示列表到下标 的 显示列");
    long long last = table_v.u.l->items[n - 1].u.i;
    if (col < 0) col = 0;
    HyVal out = hy_list();
    if (col >= last) {
        hy_list_push(out, hy_int(n - 1));
        hy_list_push(out, hy_int(0));
        return out;
    }
    long long lo = 0, hi = n - 1;
    while (lo < hi) {
        long long mid = (lo + hi + 1) / 2;
        if (table_v.u.l->items[mid].u.i <= col) lo = mid;
        else hi = mid - 1;
    }
    hy_list_push(out, hy_int(lo));
    hy_list_push(out, hy_int(col - table_v.u.l->items[lo].u.i));
    return out;
}

/* T673 显示列到下标(文, 显示列, 制表宽)：鼠标点到的视觉列 → 0 起码点下标。
   回「前缀显示宽 ≤ 显示列」的最大下标；制表符跨度内部 → 停在制表符之后；
   宽字符只占它的两列、点在第 2 列仍停在该字符之前；零宽字符前缀宽不变，光标落在它们之后。 */
static HyVal hy_disp_col_to_index(HyVal text_v, HyVal col_v, HyVal tab_v) {
    const char *s = hy_need_str(text_v, "显示列到下标 的 文");
    long long target = hy_need_int(col_v, "显示列到下标 的 显示列");
    long long tab = hy_need_int(tab_v, "显示列到下标 的 制表宽");
    char msg[220];
    if (target < 0) {
        snprintf(msg, sizeof msg, "显示列到下标 的 显示列 必须 ≥ 0，实际是 %lld", target);
        hy_error(msg);
    }
    if (tab < 1) {
        snprintf(msg, sizeof msg, "显示列到下标 的 制表宽 必须 ≥ 1，实际是 %lld", tab);
        hy_error(msg);
    }
    long long col = 0, cut = 0, idx = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        size_t step = 0;
        long long cp = hy_utf8_cp(p, &step);
        long long nxt = (cp == 9) ? col + tab - col % tab : col + hy_eaw_width(cp);
        if (cp == 9 && col < target && target < nxt) return hy_int(idx + 1);
        if (nxt > target) break;
        col = nxt;
        idx += 1;
        cut = idx;
        p += step;
    }
    return hy_int(cut);
}

/* T677 显示列到下标前(文, 显示列, 制表宽)：最大下标 k 使「前缀显示宽」严格小于 显示列。
   与 显示列到下标（≤，向上取整）差一位：显示列落在宽字符第 2 格时停在它之前；
   制表符跨度内部 → 停在制表符之前。 */
static HyVal hy_disp_col_before_index(HyVal text_v, HyVal col_v, HyVal tab_v) {
    const char *s = hy_need_str(text_v, "显示列到下标前 的 文");
    long long target = hy_need_int(col_v, "显示列到下标前 的 显示列");
    long long tab = hy_need_int(tab_v, "显示列到下标前 的 制表宽");
    char msg[220];
    if (target < 0) {
        snprintf(msg, sizeof msg, "显示列到下标前 的 显示列 必须 ≥ 0，实际是 %lld", target);
        hy_error(msg);
    }
    if (tab < 1) {
        snprintf(msg, sizeof msg, "显示列到下标前 的 制表宽 必须 ≥ 1，实际是 %lld", tab);
        hy_error(msg);
    }
    long long col = 0, cut = 0, idx = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        if (col >= target) break;
        cut = idx;
        size_t step = 0;
        long long cp = hy_utf8_cp(p, &step);
        if (cp == 9) col = col + tab - col % tab;
        else col += hy_eaw_width(cp);
        idx += 1;
        p += step;
    }
    if (col < target) cut = hy_cp_count(s);
    return hy_int(cut);
}

/* T664 区间替换(文, 起, 止, 新)：把 [起, 止) 这一段（1 起、止排他、按码点）换成 新。
   起 == 止 即插入；止 == 长度+1 即替换到文末；返回新文本（不改入参）。 */
static HyVal hy_range_replace(HyVal text_v, HyVal start_v, HyVal end_v, HyVal new_v) {
    const char *src = hy_need_str(text_v, "区间替换 的 文");
    long long st = hy_need_int(start_v, "区间替换 的 起");
    long long en = hy_need_int(end_v, "区间替换 的 止");
    const char *neu = hy_need_str(new_v, "区间替换 的 新");
    long long total = hy_cp_count(src);
    if (st < 1) {
        char msg[220];
        snprintf(msg, sizeof msg, "区间替换 的 起 必须 ≥ 1，实际是 %lld", st);
        hy_error(msg);
    }
    if (en > total + 1) {
        char msg[240];
        snprintf(msg, sizeof msg, "区间替换 的 止 不能大于 长度+1 = %lld，实际是 %lld", total + 1, en);
        hy_error(msg);
    }
    if (st > en) {
        char msg[220];
        snprintf(msg, sizeof msg, "区间替换 的 起 不能大于 止 %lld，实际是 %lld", en, st);
        hy_error(msg);
    }
    char *pre = hy_cp_slice(src, 0, st - 1);
    char *suf = hy_cp_slice(src, en - 1, total - (en - 1));
    size_t pl = strlen(pre), nl = strlen(neu), sl = strlen(suf);
    char *out = (char *)hy_alloc(pl + nl + sl + 1);
    if (pl) memcpy(out, pre, pl);
    if (nl) memcpy(out + pl, neu, nl);
    if (sl) memcpy(out + pl + nl, suf, sl);
    out[pl + nl + sl] = 0;
    return hy_str_own(out);
}

static HyVal hy_replace(HyVal s, HyVal old, HyVal rep) {
    const char *src = hy_need_str(s, "替换");
    const char *from = hy_need_str(old, "替换 的旧文本");
    const char *to = hy_need_str(rep, "替换 的新文本");
    if (from[0] == 0) hy_error("替换 的旧文本不能是空文本");
    size_t fl = strlen(from), tl = strlen(to);
    size_t cap = strlen(src) + 16, len = 0;
    char *buf = (char *)hy_alloc(cap);
    const char *p = src;
    for (;;) {
        const char *q = strstr(p, from);
        size_t n = q ? (size_t)(q - p) : strlen(p);
        while (len + n + tl + 1 >= cap) { cap *= 2; buf = (char *)realloc(buf, cap); }
        memcpy(buf + len, p, n);
        len += n;
        if (!q) break;
        memcpy(buf + len, to, tl);
        len += tl;
        p = q + fl;
    }
    buf[len] = 0;
    return hy_str_own(buf);
}

static HyVal hy_strip(HyVal s) {
    const char *src = hy_need_str(s, "去空格");
    const unsigned char *p = (const unsigned char *)src;
    const unsigned char *next;
    while (*p && hy_cp_isspace(hy_utf8_val(p, &next))) p = next;
    const unsigned char *q = p;
    const unsigned char *last = p;
    while (*q) {
        unsigned cp = hy_utf8_val(q, &next);
        if (!hy_cp_isspace(cp)) last = next;
        q = next;
    }
    size_t n = (size_t)(last - p);
    char *out = (char *)hy_alloc(n + 1);
    if (n) memcpy(out, p, n);
    out[n] = 0;
    return hy_str_own(out);
}

/* ---------- 列表增删（弹出 / 删除 / 插入） ---------- */
static void hy_list_remove_at(HyVal list, long long i) {
    long long n = list.u.l->len;
    for (long long k = i; k + 1 < n; ++k) list.u.l->items[k] = list.u.l->items[k + 1];
    list.u.l->len = n - 1;
}

static HyVal hy_pop1(HyVal list) {
    if (list.k != HY_LIST) hy_type_error("弹出", "列表", list);
    if (list.u.l->len == 0) hy_error("不能从空列表中弹出元素");
    HyVal r = list.u.l->items[list.u.l->len - 1];
    list.u.l->len -= 1;
    return r;
}

static HyVal hy_pop2(HyVal list, HyVal idx) {
    if (list.k != HY_LIST) hy_type_error("弹出", "列表", list);
    if (list.u.l->len == 0) hy_error("不能从空列表中弹出元素");
    long long raw = hy_need_int(idx, "弹出 的位置");
    long long n = list.u.l->len, i = raw;
    /* T117c：解释器 弹出 不接受负下标（不会像 删除 那样折算），这里对齐 */
    if (i < 0 || i >= n) {
        char msg[200];
        snprintf(msg, sizeof msg, "弹出 的位置 %lld 超出范围（长度 %lld）", raw, n);
        hy_error(msg);
    }
    HyVal r = list.u.l->items[i];
    hy_list_remove_at(list, i);
    return r;
}

static HyVal hy_del(HyVal list, HyVal idx) {
    if (list.k != HY_LIST) hy_type_error("删除", "列表", list);
    long long raw = hy_need_int(idx, "删除 的位置");
    long long n = list.u.l->len, i = raw;
    if (i < 0) i += n;
    if (i < 0 || i >= n) {
        char msg[200];
        snprintf(msg, sizeof msg, "删除 的位置 %lld 超出范围（长度 %lld）", raw, n);
        hy_error(msg);
    }
    HyVal r = list.u.l->items[i];
    hy_list_remove_at(list, i);
    return r;
}

static HyVal hy_insert(HyVal list, HyVal idx, HyVal v) {
    if (list.k != HY_LIST) hy_type_error("插入", "列表", list);
    long long raw = hy_need_int(idx, "插入 的位置");
    long long n = list.u.l->len;
    if (raw < 0 || raw > n) {
        char msg[200];
        snprintf(msg, sizeof msg, "插入 的位置 %lld 超出范围（长度 %lld）", raw, n);
        hy_error(msg);
    }
    hy_list_push(list, hy_nil());
    for (long long k = n; k > raw; --k) list.u.l->items[k] = list.u.l->items[k - 1];
    list.u.l->items[raw] = v;
    return hy_nil();
}

static HyVal hy_avg(HyVal list) {
    if (list.k != HY_LIST) hy_error("平均 需要列表");
    if (list.u.l->len == 0) hy_error("不能对空列表求平均");
    HyVal total = hy_sum(list);
    return hy_div(total, hy_int(list.u.l->len));
}

/* 排序：第二个参数是函数值就用作键，否则当作“降序”开关（与解释器一致）。 */
static int hy_sort_less(HyVal a, HyVal b, HyVal key, int reverse) {
    HyVal ka = (key.k == HY_FUNC) ? hy_call(key, 1, &a) : a;
    HyVal kb = (key.k == HY_FUNC) ? hy_call(key, 1, &b) : b;
    int c = hy_cmp(ka, kb);
    return reverse ? c > 0 : c < 0;
}

static HyVal hy_sort(HyVal list, HyVal key, HyVal flag) {
    if (list.k != HY_LIST) hy_error("排序 需要列表");
    int reverse = (flag.k == HY_NIL) ? 0 : hy_truthy(flag);
    HyVal *it = list.u.l->items;
    for (long long i = 1; i < list.u.l->len; ++i) {
        HyVal x = it[i];
        long long j = i - 1;
        while (j >= 0 && hy_sort_less(x, it[j], key, reverse)) { it[j + 1] = it[j]; --j; }
        it[j + 1] = x;
    }
    return hy_nil();
}

/* ---------- 数值工具 ---------- */
static HyVal hy_range3(HyVal a, HyVal b, HyVal step) {
    if (a.k != HY_INT || b.k != HY_INT || step.k != HY_INT) hy_error("范围 的参数必须是整数");
    long long x = a.u.i, y = b.u.i, s = step.u.i;
    if (s == 0) hy_error("步长不能为 0");
    HyVal out = hy_list();
    if (s > 0) for (long long i = x; i <= y; i += s) hy_list_push(out, hy_int(i));
    else for (long long i = x; i >= y; i += s) hy_list_push(out, hy_int(i));
    return out;
}
static HyVal hy_range1(HyVal n) { return hy_range3(hy_int(1), n, hy_int(1)); }
static HyVal hy_range2(HyVal a, HyVal b) { return hy_range3(a, b, hy_int(1)); }

static HyVal hy_sum(HyVal list) {
    if (list.k != HY_LIST) hy_error("求和 需要列表");
    HyVal acc = hy_int(0);
    for (long long i = 0; i < list.u.l->len; ++i) {
        HyVal v = list.u.l->items[i];
        if (!hy_is_num(v)) hy_error("求和 只能处理数字");
        acc = hy_add(acc, v);
    }
    return acc;
}

static HyVal hy_max(HyVal list) {
    if (list.k != HY_LIST || list.u.l->len == 0) hy_error("最大 需要非空列表");
    HyVal best = list.u.l->items[0];
    for (long long i = 1; i < list.u.l->len; ++i)
        if (hy_cmp(list.u.l->items[i], best) > 0) best = list.u.l->items[i];
    return best;
}

static HyVal hy_min(HyVal list) {
    if (list.k != HY_LIST || list.u.l->len == 0) hy_error("最小 需要非空列表");
    HyVal best = list.u.l->items[0];
    for (long long i = 1; i < list.u.l->len; ++i)
        if (hy_cmp(list.u.l->items[i], best) < 0) best = list.u.l->items[i];
    return best;
}

/* T722/T723 文本数值文法（严格）：与解释器 Decimal/int 实际接受的十进制文本对齐
 *   [+-]? ( 数字+ [ . 数字* ] | . 数字+ ) [ (e|E) [+-]? 数字+ ]
 * 刻意不收：0x 十六进制（C 的 strtod 会当十六进制浮点，Python 不收）、千分位、下划线、
 * Infinity / NaN。上面这几样解释器收、原生不收，记在 进度.md 剩余风险里。 */
static int hy_num_scan(const char *s, int *has_dot, int *has_exp) {
    const char *p = s;
    int digits = 0, dot = 0, expo = 0;
    if (*p == '+' || *p == '-') ++p;
    while (*p >= '0' && *p <= '9') { ++p; ++digits; }
    if (*p == '.') { ++p; dot = 1; while (*p >= '0' && *p <= '9') { ++p; ++digits; } }
    if (!digits) return 0;
    if (*p == 'e' || *p == 'E') {
        const char *q = p + 1;
        int ed = 0;
        if (*q == '+' || *q == '-') ++q;
        while (*q >= '0' && *q <= '9') { ++q; ++ed; }
        if (!ed) return 0;
        p = q;
        expo = 1;
    }
    if (*p) return 0;
    if (has_dot) *has_dot = dot;
    if (has_exp) *has_exp = expo;
    return 1;
}

/* T723 科学计数法定标：把尾数的小数点按指数搬家成普通十进制文本，再交给 hy_dec_parse
 * 精确定标（保留 28 位小数、HALF_UP 舍入，与十进制字面量同一条规则）。
 * 指数上限 ±60：hy_dec 是 12 字 × 9 位 = 108 位十进，指数再大也存不下（见 进度.md）。 */
#define HY_SCI_MAX_EXP 60
#define HY_SCI_MAX_DIG 400
static HyVal hy_dec_parse_sci(const char *s) {
    const char *p = s;
    int neg = 0;
    if (*p == '+' || *p == '-') { neg = (*p == '-'); ++p; }
    char dig[HY_SCI_MAX_DIG];
    int dn = 0, ip = 0, n;
    long long i, ex = 0, np;
    while (*p >= '0' && *p <= '9') {
        if (dn >= HY_SCI_MAX_DIG) hy_error("小数文本过长");
        dig[dn++] = *p; ++p; ++ip;
    }
    if (*p == '.') {
        ++p;
        while (*p >= '0' && *p <= '9') {
            if (dn >= HY_SCI_MAX_DIG) hy_error("小数文本过长");
            dig[dn++] = *p; ++p;
        }
    }
    if (*p == 'e' || *p == 'E') {
        int eneg = 0;
        ++p;
        if (*p == '+' || *p == '-') { eneg = (*p == '-'); ++p; }
        while (*p >= '0' && *p <= '9') {
            if (ex < 100000) ex = ex * 10 + (*p - '0');
            ++p;
        }
        if (eneg) ex = -ex;
    }
    if (ex > HY_SCI_MAX_EXP || ex < -HY_SCI_MAX_EXP) hy_error("小数指数超出范围（-60 到 60）");
    {
        char out[HY_SCI_MAX_DIG + 128];
        int on = 0, lead = 0;
        while (lead < dn && dig[lead] == '0') ++lead;
        n = dn - lead;
        /* -0.00 之类：dig 全零时 sign 一律非负，与 Decimal 一致 */
        if (neg && n > 0) out[on++] = '-';
        if (n == 0) {
            out[on++] = '0'; out[on] = 0;
            return hy_dec_parse(out);
        }
        np = (long long)ip - lead + ex;   /* 去前导零后的新小数点位置 */
        if (np <= 0) {
            if (-np > 80) hy_error("小数指数超出范围（-60 到 60）");
            out[on++] = '0'; out[on++] = '.';
            for (i = 0; i < -np; ++i) out[on++] = '0';
            for (i = 0; i < n; ++i) out[on++] = dig[lead + i];
        } else if (np >= n) {
            if (np > 80) hy_error("小数指数超出范围（-60 到 60）");
            for (i = 0; i < n; ++i) out[on++] = dig[lead + i];
            for (i = n; i < np; ++i) out[on++] = '0';
        } else {
            for (i = 0; i < np; ++i) out[on++] = dig[lead + i];
            out[on++] = '.';
            for (i = np; i < n; ++i) out[on++] = dig[lead + i];
        }
        out[on] = 0;
        return hy_dec_parse(out);
    }
}

/* T719/T722 转整数：与解释器 _b_转整数 同一口径 ——
 *   文本先按 hy_strip（**全 Unicode 空白**，与 Python str.strip() 同一集合）去掉前后空白；
 *   整串是整数（无小数点无指数）→ strtoll；整串是十进制文本（可带 . 与 e/E 指数）→
 *   定标后**向零截断**（"3.9" → 3、"-3.9" → -3、"1e3" → 1000、".5" → 0）；
 *   仍不成数 → 「无法把文本 “原文” 转成整数」（原文照抄，不 trim）；
 *   其它类型 → 「{类型名} 不能转成整数」。 */
static HyVal hy_to_int_fn(HyVal v) {
    if (v.k == HY_INT) return v;
    if (v.k == HY_DEC) return hy_int(hy_dec_to_ll(v.u.d, 0));
    if (v.k == HY_STR) {
        HyVal sv = hy_strip(v);
        const char *p = sv.u.s;
        int dot = 0, expo = 0;
        if (hy_num_scan(p, &dot, &expo)) {
            if (!dot && !expo) return hy_int(strtoll(p, NULL, 10));
            return hy_int(hy_dec_to_ll(hy_dec_parse_sci(p).u.d, 0));
        }
        {
            char buf[1024];
            snprintf(buf, sizeof buf, "无法把文本 “%s” 转成整数", v.u.s);
            hy_error(buf);
        }
    }
    if (v.k == HY_BOOL) return hy_int(v.u.b);
    {
        char buf[256];
        snprintf(buf, sizeof buf, "%s 不能转成整数", hy_type_name(v));
        hy_error(buf);
    }
    return hy_nil();
}

/* 调用深度守卫（T55）：解释器侧是 self.depth_limit 与 len(call_stack)，
 * 原生侧此前没有守卫（无限递归直接爆栈）。顶层语句不进生成函数，深度为 0。
 * 生成的函数在入口 hy_depth_enter()，每个 return 前 hy_depth_leave()；
 * 捕获点记录进入时的深度，catch 时恢复，避免报错跳过 leave 造成计数泄漏。 */
static __thread long long hy_depth_ = 0;
static __thread long long hy_depth_limit_ = 200;

/* 栈余量（T55b）：纯计数只能拦住“层数多”的递归，拦不住“每层都很大”的递归。
 * 这里再按线程栈实际剩余字节做二次闸门：线程栈总字节取 RLIMIT_STACK（主线程与
 * glibc 默认线程栈都是它），预留 HY_STACK_RESERVE 给报错与打印；用首次进入函数
 * 时的栈位置作基准，向下增长的方向算已用字节。解释器侧没有字节口径，按剩余层数
 * 上报，两引擎对外都只承诺“还能再递归多少层”。 */
#define HY_STACK_RESERVE (512LL * 1024LL)
#define HY_STACK_FRAME_MIN 64LL

static __thread char *hy_stack_base_ = NULL;
static __thread long long hy_stack_total_ = 0;

static long long hy_stack_total_bytes(void) {
    if (hy_stack_total_ > 0) return hy_stack_total_;
    long long t = 8LL * 1024LL * 1024LL;
    struct rlimit rl;
    if (getrlimit(RLIMIT_STACK, &rl) == 0 && rl.rlim_cur != RLIM_INFINITY &&
        rl.rlim_cur > 0 && (long long)rl.rlim_cur < t)
        t = (long long)rl.rlim_cur;
    if (t < 256LL * 1024LL) t = 256LL * 1024LL;
    hy_stack_total_ = t;
    return t;
}

/* 已用栈字节的近似：栈向下增长，基准减当前局部变量地址 */
static long long hy_stack_used_(char *probe) {
    if (!hy_stack_base_) return 0;
    long long used = (long long)(hy_stack_base_ - probe);
    return used > 0 ? used : 0;
}

static void hy_depth_enter(void) {
    char probe;
    long long used, remain;
    if (!hy_stack_base_) hy_stack_base_ = &probe;
    ++hy_depth_;
    if (hy_depth_ > hy_depth_limit_) {
        char buf[160];
        hy_depth_ = hy_depth_limit_;
        snprintf(buf, sizeof buf, "调用层级太深（超过 %lld 层），可能是无限递归", hy_depth_limit_);
        hy_error(buf);
    }
    used = hy_stack_used_(&probe);
    remain = hy_stack_total_bytes() - used;
    if (hy_depth_ > 1 && remain < HY_STACK_RESERVE) {
        char buf[192];
        snprintf(buf, sizeof buf,
                 "栈空间不足（已用 %lld KB，线程栈 %lld KB），可能是递归过深",
                 used / 1024, hy_stack_total_bytes() / 1024);
        if (hy_depth_ > 0) --hy_depth_;
        hy_error(buf);
    }
}

/* 栈余量()：还能再进入多少层函数。取“层数余量”与“字节余量按每层实测大小折算”
 * 的较小值，顶层（深度 0）无法实测每层大小，直接报层数余量。 */
static HyVal hy_stack_remain_fn(void) {
    char probe;
    long long layers = hy_depth_limit_ - hy_depth_;
    long long used, per, remain;
    if (layers < 0) layers = 0;
    if (hy_stack_base_ && hy_depth_ > 0) {
        used = hy_stack_used_(&probe);
        per = used / hy_depth_;
        if (per < HY_STACK_FRAME_MIN) per = HY_STACK_FRAME_MIN;
        remain = hy_stack_total_bytes() - used - HY_STACK_RESERVE;
        if (remain < 0) remain = 0;
        long long by_bytes = remain / per;
        if (by_bytes < layers) layers = by_bytes;
    }
    return hy_int(layers);
}

static void hy_depth_leave(void) {
    if (hy_depth_ > 0) --hy_depth_;
}

static HyVal hy_set_depth_limit(HyVal v) {
    HyVal n = hy_to_int_fn(v);
    long long old = hy_depth_limit_;
    if (n.u.i < 1) hy_error("设置递归上限：深度必须是正整数");
    hy_depth_limit_ = n.u.i;
    return hy_int(old);
}

/* 转小数(x)：整数/小数/布尔/文本；文本只接受普通十进制写法（可带正负号与小数点） */
static HyVal hy_to_dec_fn(HyVal v) {
    if (v.k == HY_DEC) return v;
    if (v.k == HY_INT) return hy_decval(hy_dec_from_ll(v.u.i));
    if (v.k == HY_BOOL) return hy_decval(hy_dec_from_ll(v.u.b ? 1 : 0));
    if (v.k == HY_STR) {
        /* T723：Unicode 空白（hy_strip）+ 可选 e/E 科学计数法，文法见 hy_num_scan */
        HyVal sv = hy_strip(v);
        if (hy_num_scan(sv.u.s, NULL, NULL)) return hy_dec_parse_sci(sv.u.s);
        {
            char msg[400];
            snprintf(msg, sizeof msg, "无法把文本 “%s” 转成小数", v.u.s);
            hy_error(msg);
        }
    }
    {
        char msg[200];
        snprintf(msg, sizeof msg, "%s 不能转成小数", hy_type_name(v));
        hy_error(msg);
    }
    return hy_nil();
}

static HyVal hy_trunc(HyVal v) {
    if (v.k == HY_INT) return v;
    return hy_int(hy_dec_to_ll(hy_as_dec(v), 0));
}

static HyVal hy_round(HyVal v) {
    if (v.k == HY_INT) return v;
    return hy_int(hy_dec_to_ll(hy_as_dec(v), 1));
}

static HyVal hy_keep(HyVal x, HyVal n) {
    if (n.k != HY_INT || n.u.i < 0 || n.u.i > HY_SCALE)
        hy_error("保留 的位数要在 0 到 28 之间");
    hy_dec v = hy_as_dec(x);
    if (hy_big_is_zero(v.w)) return hy_decval(v);
    int k = (int)n.u.i;
    hy_dec dv = hy_dec_zero(); dv.w[0] = 1;
    for (int i = 0; i < HY_SCALE - k; ++i)
        if (hy_big_mul_small(dv.w, 10)) hy_error("保留 的位数超出范围");
    uint32_t q[HY_NL]; hy_big_zero(q);
    uint32_t rem[HY_MAXL]; int qn, rn;
    hy_big_divmod_wide(q, &qn, rem, &rn, v.w, HY_NL, dv.w, 4);
    if (hy_cmp2_rem(rem, rn, dv.w, 4) >= 0) hy_big_inc(q);
    uint32_t prod[HY_NL * 2];
    hy_big_mul(prod, q, dv.w);
    hy_dec out = hy_dec_zero();
    for (int i = 0; i < HY_NL; ++i) out.w[i] = prod[i];
    for (int i = HY_NL; i < HY_NL * 2; ++i) if (prod[i]) hy_error("保留 的结果超出范围");
    out.sign = v.sign;
    return hy_decval(hy_dec_normalize(out));
}

static HyVal hy_absv(HyVal v) {
    if (v.k == HY_INT) return hy_int(v.u.i < 0 ? -v.u.i : v.u.i);
    hy_dec d = hy_as_dec(v);
    if (d.sign < 0) d.sign = 1;
    return hy_decval(d);
}

/* T773：小数文本(值, 小数位)——定点文本，HALF_UP 到 N 位（0..12），固定保留 N 位小数 */
static HyVal hy_dec_text(HyVal v, HyVal places_v) {
    long long n = hy_need_int(places_v, "小数文本 的小数位");
    char msg[240];
    if (n < 0 || n > 12) {
        snprintf(msg, sizeof msg, "小数文本 的小数位 必须在 0 到 12 之间，实际是 %lld", n);
        hy_error(msg);
    }
    hy_dec d;
    if (v.k == HY_INT) d = hy_dec_from_ll(v.u.i);
    else if (v.k == HY_DEC) d = v.u.d;
    else hy_type_error("小数文本 的值", "数字", v);
    char buf[440];
    hy_dec_format_places(buf, sizeof buf, d, (int)n);
    return hy_str(buf);
}

/* T775：千分位定点文本——先按 `小数文本` 口径定宽舍入，再给整数部分每三位插一个半角逗号 */
static HyVal hy_money_text(HyVal v, HyVal places_v) {
    long long n = hy_need_int(places_v, "金额文本 的小数位");
    char msg[240];
    if (n < 0 || n > 12) {
        snprintf(msg, sizeof msg, "金额文本 的小数位 必须在 0 到 12 之间，实际是 %lld", n);
        hy_error(msg);
    }
    hy_dec d;
    if (v.k == HY_INT) d = hy_dec_from_ll(v.u.i);
    else if (v.k == HY_DEC) d = v.u.d;
    else hy_type_error("金额文本 的值", "数字", v);
    char buf[440];
    hy_dec_format_places(buf, sizeof buf, d, (int)n);
    const char *p = buf;
    int neg = 0;
    if (*p == '-') { neg = 1; p++; }
    int ip = 0;
    while (p[ip] && p[ip] != '.') ip++;
    char out[520];
    int o = 0;
    if (neg) out[o++] = '-';
    int first = ip % 3;
    if (first == 0) first = 3;
    for (int k = 0; k < ip; k++) {
        if (k > 0 && (k - first) % 3 == 0) out[o++] = ',';
        out[o++] = p[k];
    }
    int rest = ip;
    while (p[rest]) out[o++] = p[rest++];
    out[o] = 0;
    return hy_str(out);
}

/* T776：定宽定点文本——按 `小数文本` 口径出定宽串，再左补空格到指定宽度（超宽不截断） */
static HyVal hy_fixed_text(HyVal v, HyVal width_v, HyVal places_v) {
    long long w = hy_need_int(width_v, "定宽文本 的宽");
    char msg[240];
    if (w < 0 || w > 40) {
        snprintf(msg, sizeof msg, "定宽文本 的宽 必须在 0 到 40 之间，实际是 %lld", w);
        hy_error(msg);
    }
    long long n = hy_need_int(places_v, "定宽文本 的小数位");
    if (n < 0 || n > 12) {
        snprintf(msg, sizeof msg, "定宽文本 的小数位 必须在 0 到 12 之间，实际是 %lld", n);
        hy_error(msg);
    }
    hy_dec d;
    if (v.k == HY_INT) d = hy_dec_from_ll(v.u.i);
    else if (v.k == HY_DEC) d = v.u.d;
    else hy_type_error("定宽文本 的值", "数字", v);
    char buf[440];
    hy_dec_format_places(buf, sizeof buf, d, (int)n);
    size_t len = strlen(buf);
    char out[480];
    int pad = (len < (size_t)w) ? (int)(w - len) : 0;
    int o = 0;
    for (int i = 0; i < pad; i++) out[o++] = ' ';
    for (size_t i = 0; i < len; i++) out[o++] = buf[i];
    out[o] = 0;
    return hy_str(out);
}

/* T777 定宽显示(文本, 宽, 对齐)：按**显示宽**（汉字/全角 2 列）补空格到 宽 列，超宽不截断。
   与 定宽文本 的分工：定宽文本 只管数字（按码点数补），定宽显示 管任意文本（按可见列数补）。
   宽度表与 显示宽 / 字符宽 同一张（hy_eaw_width），所以三者口径不会分叉。 */
static HyVal hy_display_pad(HyVal text_v, HyVal width_v, HyVal align_v) {
    const char *s = hy_need_str(text_v, "定宽显示 的文本");
    long long w = hy_need_int(width_v, "定宽显示 的宽");
    char msg[240];
    if (w < 0 || w > 200) {
        snprintf(msg, sizeof msg, "定宽显示 的宽 必须在 0 到 200 之间，实际是 %lld", w);
        hy_error(msg);
    }
    const char *al = hy_need_str(align_v, "定宽显示 的对齐");
    int mode = 0;
    if (strcmp(al, "左") == 0) mode = 0;
    else if (strcmp(al, "右") == 0) mode = 1;
    else if (strcmp(al, "中") == 0) mode = 2;
    else {
        snprintf(msg, sizeof msg, "定宽显示 的对齐 必须是 左/右/中，实际是 %s", al);
        hy_error(msg);
    }
    long long cur = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        size_t step = 0;
        cur += hy_eaw_width(hy_utf8_cp(p, &step));
        p += step;
    }
    if (cur >= w) return hy_str(s);
    size_t pad = (size_t)(w - cur), len = strlen(s);
    char *out = (char *)hy_alloc(len + pad + 1);
    size_t left = 0, right = 0;
    if (mode == 0) right = pad;
    else if (mode == 1) left = pad;
    else { left = pad / 2; right = pad - left; }
    size_t o = 0;
    for (size_t i = 0; i < left; i++) out[o++] = ' ';
    memcpy(out + o, s, len);
    o += len;
    for (size_t i = 0; i < right; i++) out[o++] = ' ';
    out[o] = 0;
    return hy_str_own(out);
}

static HyVal hy_rand(HyVal a, HyVal b) {
    if (a.k != HY_INT || b.k != HY_INT) hy_error("随机整数 需要整数参数");
    long long lo = a.u.i, hi = b.u.i;
    if (lo > hi) { long long t = lo; lo = hi; hi = t; }
    return hy_int(lo + (long long)(rand() % (int)(hi - lo + 1)));
}

/* ---------- 命令行 ---------- */
static void hy_set_args(int argc, char **argv) {
#ifdef _WIN32
    /* T763：CRT 给的 argv 是系统代码页（GBK）编码，语言内部一律 UTF-8，
       否则「汉言 程序.exe 示例\含中文的.han」这类参数传下去就是乱码路径 */
    hy_win_fix_argv(argc, argv);
#endif
    hy_argc_ = argc; hy_argv_ = argv;
    srand((unsigned)time(NULL));
}

static HyVal hy_textv(HyVal v) { return hy_str_own(hy_to_text(v)); }

static HyVal hy_list_from(int n, const HyVal *arr) {
    HyVal out = hy_list();
    for (int i = 0; i < n; ++i) hy_list_push(out, arr[i]);
    return out;
}

static HyVal hy_args(void) {
    HyVal out = hy_list();
    int start = -1;
    for (int i = 1; i < hy_argc_; ++i) {
        if (strcmp(hy_argv_[i], "--") == 0) { start = i + 1; break; }
    }
    if (start < 0) return out;
    for (int i = start; i < hy_argc_; ++i) hy_list_push(out, hy_str(hy_argv_[i]));
    return out;
}


/* ---------- 文件、路径、JSON、CSV ----------
 * 只用 libc 与系统调用；文本按 UTF-8 处理。
 * 读文件不做“UTF-8 失败再试 GBK”的自动回退（解释器有），此差异记在 README。
 */
static const char *hy_script_path = "";

typedef struct { char *p; size_t len, cap; } HyBuf;

static void hy_buf_init(HyBuf *b) {
    b->cap = 64; b->len = 0;
    b->p = (char *)hy_alloc(b->cap);
    b->p[0] = 0;
}
static void hy_buf_reserve(HyBuf *b, size_t extra) {
    size_t old = b->cap;
    while (b->len + extra + 1 > b->cap) { b->cap *= 2; b->p = (char *)realloc(b->p, b->cap); }
    if (b->cap > old) hy_mem_note(b->cap - old);
}
static void hy_buf_putc(HyBuf *b, char c) {
    hy_buf_reserve(b, 1);
    b->p[b->len++] = c; b->p[b->len] = 0;
}
static void hy_buf_puts(HyBuf *b, const char *s) {
    size_t n = strlen(s);
    hy_buf_reserve(b, n);
    memcpy(b->p + b->len, s, n); b->len += n; b->p[b->len] = 0;
}
static void hy_buf_utf8(HyBuf *b, unsigned cp) {
    if (cp < 0x80u) hy_buf_putc(b, (char)cp);
    else if (cp < 0x800u) {
        hy_buf_putc(b, (char)(0xC0u | (cp >> 6)));
        hy_buf_putc(b, (char)(0x80u | (cp & 0x3Fu)));
    } else if (cp < 0x10000u) {
        hy_buf_putc(b, (char)(0xE0u | (cp >> 12)));
        hy_buf_putc(b, (char)(0x80u | ((cp >> 6) & 0x3Fu)));
        hy_buf_putc(b, (char)(0x80u | (cp & 0x3Fu)));
    } else {
        hy_buf_putc(b, (char)(0xF0u | (cp >> 18)));
        hy_buf_putc(b, (char)(0x80u | ((cp >> 12) & 0x3Fu)));
        hy_buf_putc(b, (char)(0x80u | ((cp >> 6) & 0x3Fu)));
        hy_buf_putc(b, (char)(0x80u | (cp & 0x3Fu)));
    }
}

/* ---------- 文本构建器（T53a） ----------
 * 句柄：字典 {"构建器": id}，64 槽、编号不复用，没有关闭。
 * 缓冲按 2 倍增长，追加是摊还 O(1)；替代 文本 + 文本 的逐次整串复制（O(n²)）。
 */
#define HY_BL_MAX 64
typedef struct { HyBuf b; long long chars; } HyBuilder;
static HyBuilder hy_bl_[HY_BL_MAX];
static long long hy_bl_on_[HY_BL_MAX];
static long long hy_bl_id_ = 1;

static HyVal hy_bl_handle(long long id) {
    HyVal h = hy_dict();
    hy_dict_set(h, hy_str("构建器"), hy_int(id));
    return h;
}

static HyBuilder *hy_bl_slot(HyVal v, const char *what) {
    if (v.k != HY_DICT) hy_type_error(what, "构建器句柄", v);
    if (!hy_dict_has(v, hy_str("构建器"))) hy_type_error(what, "构建器句柄", v);
    HyVal k = hy_dict_get(v, hy_str("构建器"));
    if (k.k != HY_INT) hy_type_error(what, "构建器句柄", v);
    long long id = k.u.i;
    if (id >= 1 && id <= HY_BL_MAX && hy_bl_on_[id - 1] == id) return &hy_bl_[id - 1];
    char msg[200];
    snprintf(msg, sizeof msg, "构建器句柄无效或已关闭：%lld", id);
    hy_error(msg);
    return NULL;
}

static HyVal hy_text_builder(void) {
    if (hy_bl_id_ > HY_BL_MAX) hy_error("构建器数量超过上限 64");
    long long id = hy_bl_id_++;
    HyBuilder *b = &hy_bl_[id - 1];
    hy_buf_init(&b->b);
    b->chars = 0;
    hy_bl_on_[id - 1] = id;
    return hy_bl_handle(id);
}

static HyVal hy_build_append(HyVal hv, HyVal t) {
    HyBuilder *b = hy_bl_slot(hv, "构建追加 的句柄");
    if (t.k != HY_STR) hy_type_error("构建追加 的文本", "文本", t);
    size_t n = strlen(t.u.s);
    if (hy_mem_limit_ > 0 && (long long)(hy_mem_appended_ + n) > hy_mem_limit_) {
        if (hy_mem_policy_ == 1) {          /* 降级：拒绝追加，计数，返回 假 */
            hy_mem_refused_++;
            return hy_bool(0);
        }
    }
    hy_mem_appended_ += n;
    hy_buf_puts(&b->b, t.u.s);
    b->chars += hy_cp_count(t.u.s);
    return hy_bool(1);
}

static HyVal hy_build_result(HyVal hv) {
    HyBuilder *b = hy_bl_slot(hv, "构建结果 的句柄");
    return hy_str(b->b.p);
}

static HyVal hy_build_len(HyVal hv) {
    HyBuilder *b = hy_bl_slot(hv, "构建长度 的句柄");
    return hy_int(b->chars);
}

/* T911：清零后继续用同一个句柄。只把写指针拨回起点（容量不回收、字符串内容不释放，
 * 反正运行时从不 free），返回复位前的字符数（与 构建长度 同口径，按码点）。 */
static HyVal hy_build_reset(HyVal hv) {
    HyBuilder *b = hy_bl_slot(hv, "构建器复位 的句柄");
    long long n = b->chars;
    b->b.len = 0;
    b->b.p[0] = 0;
    b->chars = 0;
    return hy_int(n);
}

/* ---------- 内存统计 / 上限（T54a） ---------- */
static HyVal hy_mem_stats(void) {
    HyVal d = hy_dict();
    hy_dict_set(d, hy_str("已用"), hy_int((long long)hy_mem_used_));
    hy_dict_set(d, hy_str("峰值"), hy_int((long long)hy_mem_peak_));
    hy_dict_set(d, hy_str("上限"), hy_int(hy_mem_limit_));
    hy_dict_set(d, hy_str("策略"), hy_str(hy_mem_policy_ == 1 ? "降级" : "报错"));
    hy_dict_set(d, hy_str("拒绝"), hy_int(hy_mem_refused_));
    return d;
}

static HyVal hy_set_mem_limit(HyVal v) {
    long long n = hy_need_int(v, "设置内存上限 的字节");
    if (n < 0) {
        char msg[120];
        snprintf(msg, sizeof msg, "内存上限不能为负数：%lld", n);
        hy_error(msg);
    }
    long long old = hy_mem_limit_;
    hy_mem_limit_ = n;
    return hy_int(old);
}

static HyVal hy_mem_set_policy(HyVal v) {
    if (v.k != HY_STR) hy_type_error("内存上限策略 的 策略", "文本", v);
    const char *name = v.u.s;
    if (strcmp(name, "报错") != 0 && strcmp(name, "降级") != 0) {
        char msg[120];
        snprintf(msg, sizeof msg, "未知内存上限策略：%s", name);
        hy_error(msg);
    }
    HyVal old = hy_str(hy_mem_policy_ == 1 ? "降级" : "报错");
    hy_mem_policy_ = (strcmp(name, "降级") == 0) ? 1 : 0;
    return old;
}

static const char *hy_need_path(HyVal v, const char *what) {
    /* 与解释器 need_text 同文案：「<what> 需要文本，实际是 <类型>」
       （T713 对齐：老版只打前半句，与解释器分歧；改齐后仍以解释器语义为准） */
    if (v.k != HY_STR) hy_type_error(what, "文本", v);
    return v.u.s;
}

/* 读整个文件；失败返回 NULL（调用方负责报错，errno 保留） */
static char *hy_file_slurp(const char *path, size_t *len_out) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    size_t cap = 4096, len = 0;
    char *buf = (char *)hy_alloc(cap);
    while (!feof(f)) {
        if (len + 1 >= cap) { cap *= 2; buf = (char *)realloc(buf, cap); }
        size_t n = fread(buf + len, 1, cap - len - 1, f);
        len += n;
        if (ferror(f)) { fclose(f); free(buf); errno = EIO; return NULL; }
    }
    fclose(f);
    buf[len] = 0;
    if (len_out) *len_out = len;
    return buf;
}

static void hy_file_dump(const char *path, const char *text, const char *label) {
    FILE *f = fopen(path, "wb");
    if (!f) {
        char msg[512];
        snprintf(msg, sizeof msg, "%s “%s” 失败：%s", label, path, strerror(errno));
        hy_error(msg);
    }
    size_t n = strlen(text);
    if (n && fwrite(text, 1, n, f) != n) {
        fclose(f);
        char msg[512];
        snprintf(msg, sizeof msg, "%s “%s” 失败：%s", label, path, strerror(errno));
        hy_error(msg);
    }
    fclose(f);
}

static HyVal hy_read_file(HyVal p) {
    const char *path = hy_need_path(p, "读取文件 的路径");
    char *t = hy_file_slurp(path, NULL);
    if (!t) {
        char msg[512];
        snprintf(msg, sizeof msg, "读取文件 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    return hy_str_own(t);
}

static HyVal hy_write_file(HyVal p, HyVal v) {
    const char *path = hy_need_path(p, "写入文件 的路径");
    char *t = hy_to_text(v);
    hy_file_dump(path, t, "写入文件");
    free(t);
    return hy_nil();
}

/* 读取字节(路径) / 写入字节(路径, 字节列表)（T100a）：二进制文件读写。
   汉言文本不能承载 NUL，所以二进制一律走「0–255 整数列表」，不经过文本转换。 */
static HyVal hy_read_bytes_fn(HyVal p) {
    const char *path = hy_need_str(p, "读取字节 的路径");
    FILE *f = fopen(path, "rb");
    if (!f) {
        char msg[512];
        snprintf(msg, sizeof msg, "读取字节 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    HyVal out = hy_list();
    int c;
    while ((c = fgetc(f)) != EOF) hy_list_push(out, hy_int((long long)c));
    fclose(f);
    return out;
}

static HyVal hy_write_bytes_fn(HyVal p, HyVal lst) {
    const char *path = hy_need_str(p, "写入字节 的路径");
    if (lst.k != HY_LIST) hy_type_error("写入字节", "列表", lst);
    FILE *f = fopen(path, "wb");
    if (!f) {
        char msg[512];
        snprintf(msg, sizeof msg, "写入字节 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    for (long long i = 0; i < lst.u.l->len; ++i) {
        HyVal it = lst.u.l->items[i];
        if (it.k != HY_INT) {
            char msg[200];
            snprintf(msg, sizeof msg, "写入字节 的字节列表第 %lld 项需要整数，实际是 %s", i, hy_type_name(it));
            fclose(f);
            hy_error(msg);
        }
        if (it.u.i < 0 || it.u.i > 255) {
            char msg[200];
            snprintf(msg, sizeof msg, "写入字节 的字节列表第 %lld 项必须在 0 到 255 之间，实际是 %lld", i, it.u.i);
            fclose(f);
            hy_error(msg);
        }
        fputc((int)it.u.i, f);
    }
    fclose(f);
    return hy_nil();
}

/* 读取字节段(路径, 起, 长)：定位读取，不整文件载入；起 == 文件长度返回空列表 */
static HyVal hy_read_bytes_seg_fn(HyVal p, HyVal s, HyVal n) {
    const char *path = hy_need_str(p, "读取字节段 的路径");
    long long st = hy_need_int(s, "读取字节段 的起始位置");
    long long ln = hy_need_int(n, "读取字节段 的长度");
    if (st < 0) {
        char msg[200];
        snprintf(msg, sizeof msg, "读取字节段 的起始位置不能为负数，实际是 %lld", st);
        hy_error(msg);
    }
    if (ln < 0) {
        char msg[200];
        snprintf(msg, sizeof msg, "读取字节段 的长度不能为负数，实际是 %lld", ln);
        hy_error(msg);
    }
    FILE *f = fopen(path, "rb");
    if (!f) {
        char msg[512];
        snprintf(msg, sizeof msg, "读取字节段 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    long long size = 0;
    if (fseek(f, 0, SEEK_END) == 0) size = (long long)ftell(f);
    if (st > size) {
        char msg[300];
        snprintf(msg, sizeof msg, "读取字节段 起始位置 %lld 超出文件长度 %lld", st, size);
        fclose(f);
        hy_error(msg);
    }
    if (fseek(f, (long)st, SEEK_SET) != 0) {
        char msg[512];
        snprintf(msg, sizeof msg, "读取字节段 “%s” 失败：定位失败", path);
        fclose(f);
        hy_error(msg);
    }
    HyVal out = hy_list();
    for (long long i = 0; i < ln; ++i) {
        int c = fgetc(f);
        if (c == EOF) break;
        hy_list_push(out, hy_int((long long)c));
    }
    fclose(f);
    return out;
}

/* ---- T742：写入字节段(路径, 偏移, 字节列表)：定位覆写，不截断尾巴 ----
   偏移 == 文件长度等价追加；偏移 > 文件长度时中间空洞由内核补 0（POSIX 普通文件语义）；
   字节列表为空时一字不动，连空洞也不留（先判空再 open）。
   三处口径与解释器一致：路径须已存在且是普通文件 → 字节逐项校验 → 才开写。 */
static HyVal hy_write_bytes_seg_fn(HyVal p, HyVal off, HyVal lst) {
    const char *path = hy_need_path(p, "写入字节段 的路径");
    long long o = hy_need_int(off, "写入字节段 的偏移");
    char msg[6200];
    if (o < 0) {
        snprintf(msg, sizeof msg, "写入字节段 的偏移不能为负，实际 %lld", o);
        hy_error(msg);
    }
    if (lst.k != HY_LIST) hy_type_error("写入字节段", "列表", lst);
    struct stat st;
    if (stat(path, &st) != 0) {
        if (errno == ENOENT) snprintf(msg, sizeof msg, "写入字节段 “%s” 失败：不存在", path);
        else snprintf(msg, sizeof msg, "写入字节段 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    if (S_ISDIR(st.st_mode)) {
        snprintf(msg, sizeof msg, "写入字节段 “%s” 是目录", path);
        hy_error(msg);
    }
    if (!S_ISREG(st.st_mode)) {
        snprintf(msg, sizeof msg, "写入字节段 “%s” 不是普通文件", path);
        hy_error(msg);
    }
    long long n = lst.u.l->len;
    for (long long i = 0; i < n; ++i) {
        HyVal it = lst.u.l->items[i];
        if (it.k != HY_INT) {
            snprintf(msg, sizeof msg, "写入字节段 的字节列表第 %lld 项需要整数，实际是 %s", i, hy_type_name(it));
            hy_error(msg);
        }
        if (it.u.i < 0 || it.u.i > 255) {
            snprintf(msg, sizeof msg, "写入字节段 的字节列表第 %lld 项必须在 0 到 255 之间，实际是 %lld", i, it.u.i);
            hy_error(msg);
        }
    }
    if (n == 0) return hy_bool(1);
    unsigned char *buf = (unsigned char *)malloc((size_t)n);
    if (!buf) hy_error("写入字节段 缓冲区分配失败");
    for (long long i = 0; i < n; ++i) buf[i] = (unsigned char)lst.u.l->items[i].u.i;
    int fd = open(path, O_WRONLY);
    if (fd < 0) {
        int e = errno;
        free(buf);
        snprintf(msg, sizeof msg, "写入字节段 “%s” 失败：%s", path, strerror(e));
        hy_error(msg);
    }
    long long done = 0;
    while (done < n) {
        ssize_t w = pwrite(fd, buf + done, (size_t)(n - done), (off_t)(o + done));
        if (w <= 0) {
            int e = errno;
            free(buf);
            close(fd);
            snprintf(msg, sizeof msg, "写入字节段 “%s” 失败：%s", path, strerror(e));
            hy_error(msg);
        }
        done += (long long)w;
    }
    free(buf);
    close(fd);
    return hy_bool(1);
}

/* T744 设置文件时间(路径, 修改秒[, 访问秒])：utimensat 语义，纳秒一律清零。
   检查顺序与解释器一致：参数类型 → 范围 0..4102444800（2100-01-01 UTC）→ 存在性/普通文件 → 落盘。
   省访问秒时 atime = mtime（两个入口：2 参调 hy_set_file_time_fn，3 参调 hy_set_file_time3_fn）。 */
static HyVal hy_set_file_time3_fn(HyVal p, HyVal m, HyVal a) {
    const char *path = hy_need_path(p, "设置文件时间 的路径");
    long long ms = hy_need_int(m, "设置文件时间 的修改秒");
    if (ms < 0 || ms > 4102444800LL) {
        char msg[200];
        snprintf(msg, sizeof msg, "设置文件时间 的修改秒 必须在 0..4102444800 之间，实际 %lld", ms);
        hy_error(msg);
    }
    long long as = hy_need_int(a, "设置文件时间 的访问秒");
    if (as < 0 || as > 4102444800LL) {
        char msg[200];
        snprintf(msg, sizeof msg, "设置文件时间 的访问秒 必须在 0..4102444800 之间，实际 %lld", as);
        hy_error(msg);
    }
    struct stat st;
    if (stat(path, &st) != 0) {
        char msg[600];
        if (errno == ENOENT) snprintf(msg, sizeof msg, "设置文件时间 “%s” 失败：不存在", path);
        else snprintf(msg, sizeof msg, "设置文件时间 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    if (!S_ISREG(st.st_mode)) {
        char msg[600];
        snprintf(msg, sizeof msg, "设置文件时间 “%s” 失败：不是普通文件", path);
        hy_error(msg);
    }
    struct timespec ts[2];
    ts[0].tv_sec = (time_t)as;
    ts[0].tv_nsec = 0;
    ts[1].tv_sec = (time_t)ms;
    ts[1].tv_nsec = 0;
    if (utimensat(AT_FDCWD, path, ts, 0) != 0) {
        char msg[600];
        snprintf(msg, sizeof msg, "设置文件时间 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    return hy_bool(1);
}

static HyVal hy_set_file_time_fn(HyVal p, HyVal m) {
    return hy_set_file_time3_fn(p, m, m);
}

/* T745 权限位文本(模式) / 解析权限位文本(文本)：位 ↔ 九格文本，纯算术，不碰文件系统。
   位范围 0..4095（含 setuid/setgid/sticky）；有 x 写小写 s/t，无 x 写大写 S/T（与 ls -l 同口径）。
   解析按码点切分（C 侧是 UTF-8 字节，含汉字时必须数码点），非法字符报码点不报字符，避免分叉。 */
static HyVal hy_perm_text_fn(HyVal m) {
    long long mode = hy_need_int(m, "权限位文本 的权限值");
    if (mode < 0 || mode > 4095) {
        char msg[200];
        snprintf(msg, sizeof msg, "权限位文本 的权限值 必须在 0..4095 之间，实际 %lld", mode);
        hy_error(msg);
    }
    char buf[10];
    buf[0] = (mode & 0400) ? 'r' : '-';
    buf[1] = (mode & 0200) ? 'w' : '-';
    if (mode & 04000) buf[2] = (mode & 0100) ? 's' : 'S';
    else buf[2] = (mode & 0100) ? 'x' : '-';
    buf[3] = (mode & 0040) ? 'r' : '-';
    buf[4] = (mode & 0020) ? 'w' : '-';
    if (mode & 02000) buf[5] = (mode & 0010) ? 's' : 'S';
    else buf[5] = (mode & 0010) ? 'x' : '-';
    buf[6] = (mode & 0004) ? 'r' : '-';
    buf[7] = (mode & 0002) ? 'w' : '-';
    if (mode & 01000) buf[8] = (mode & 0001) ? 't' : 'T';
    else buf[8] = (mode & 0001) ? 'x' : '-';
    buf[9] = 0;
    return hy_str(buf);
}

static HyVal hy_parse_perm_fn(HyVal v) {
    const char *s = hy_need_str(v, "解析权限位文本 的文本");
    long long n = hy_cp_count(s);
    if (n != 9) {
        char msg[200];
        snprintf(msg, sizeof msg, "解析权限位文本 的文本 长度必须是 9，实际 %lld", n);
        hy_error(msg);
    }
    long long mode = 0;
    const unsigned char *p = (const unsigned char *)s;
    for (long long i = 0; i < 9; i++) {
        size_t step = 0;
        long long cp = hy_utf8_cp(p, &step);
        int ok = 0;
        if (i == 0) {
            if (cp == 'r') { mode |= 0400; ok = 1; }
            else if (cp == '-') ok = 1;
        } else if (i == 1) {
            if (cp == 'w') { mode |= 0200; ok = 1; }
            else if (cp == '-') ok = 1;
        } else if (i == 2) {
            if (cp == 'x') { mode |= 0100; ok = 1; }
            else if (cp == 's') { mode |= 04100; ok = 1; }
            else if (cp == 'S') { mode |= 04000; ok = 1; }
            else if (cp == '-') ok = 1;
        } else if (i == 3) {
            if (cp == 'r') { mode |= 0040; ok = 1; }
            else if (cp == '-') ok = 1;
        } else if (i == 4) {
            if (cp == 'w') { mode |= 0020; ok = 1; }
            else if (cp == '-') ok = 1;
        } else if (i == 5) {
            if (cp == 'x') { mode |= 0010; ok = 1; }
            else if (cp == 's') { mode |= 02010; ok = 1; }
            else if (cp == 'S') { mode |= 02000; ok = 1; }
            else if (cp == '-') ok = 1;
        } else if (i == 6) {
            if (cp == 'r') { mode |= 0004; ok = 1; }
            else if (cp == '-') ok = 1;
        } else if (i == 7) {
            if (cp == 'w') { mode |= 0002; ok = 1; }
            else if (cp == '-') ok = 1;
        } else {
            if (cp == 'x') { mode |= 0001; ok = 1; }
            else if (cp == 't') { mode |= 01001; ok = 1; }
            else if (cp == 'T') { mode |= 01000; ok = 1; }
            else if (cp == '-') ok = 1;
        }
        if (!ok) {
            char msg[220];
            snprintf(msg, sizeof msg, "解析权限位文本 的第 %lld 个字符不合法（码点 %lld）", i + 1, cp);
            hy_error(msg);
        }
        p += step;
    }
    return hy_int(mode);
}

/* T743 设置文件权限(路径, 模式)：chmod，跟随符号链接，只收普通文件。
   检查顺序与解释器一致：参数类型 → 范围 0..4095 → 存在性/普通文件 → 落盘。 */
static HyVal hy_set_file_mode_fn(HyVal p, HyVal m) {
    const char *path = hy_need_path(p, "设置文件权限 的路径");
    long long mode = hy_need_int(m, "设置文件权限 的权限值");
    if (mode < 0 || mode > 4095) {
        char msg[200];
        snprintf(msg, sizeof msg, "设置文件权限 的权限值 必须在 0..4095 之间，实际 %lld", mode);
        hy_error(msg);
    }
    struct stat st;
    if (stat(path, &st) != 0) {
        char msg[600];
        if (errno == ENOENT) snprintf(msg, sizeof msg, "设置文件权限 “%s” 失败：不存在", path);
        else snprintf(msg, sizeof msg, "设置文件权限 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    if (!S_ISREG(st.st_mode)) {
        char msg[600];
        snprintf(msg, sizeof msg, "设置文件权限 “%s” 失败：不是普通文件", path);
        hy_error(msg);
    }
    if (chmod(path, (mode_t)mode) != 0) {
        char msg[600];
        snprintf(msg, sizeof msg, "设置文件权限 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    return hy_bool(1);
}

/* 追加字节(路径, 字节列表)：追加写二进制，文件不存在则新建 */
static HyVal hy_append_bytes_fn(HyVal p, HyVal lst) {
    const char *path = hy_need_str(p, "追加字节 的路径");
    if (lst.k != HY_LIST) hy_type_error("追加字节", "列表", lst);
    FILE *f = fopen(path, "ab");
    if (!f) {
        char msg[512];
        snprintf(msg, sizeof msg, "追加字节 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    for (long long i = 0; i < lst.u.l->len; ++i) {
        HyVal it = lst.u.l->items[i];
        if (it.k != HY_INT) {
            char msg[200];
            snprintf(msg, sizeof msg, "追加字节 的字节列表第 %lld 项需要整数，实际是 %s", i, hy_type_name(it));
            fclose(f);
            hy_error(msg);
        }
        if (it.u.i < 0 || it.u.i > 255) {
            char msg[200];
            snprintf(msg, sizeof msg, "追加字节 的字节列表第 %lld 项必须在 0 到 255 之间，实际是 %lld", i, it.u.i);
            fclose(f);
            hy_error(msg);
        }
        fputc((int)it.u.i, f);
    }
    fclose(f);
    return hy_nil();
}

static HyVal hy_append_file(HyVal p, HyVal v) {    const char *path = hy_need_path(p, "追加写入 的路径");
    char *t = hy_to_text(v);
    FILE *f = fopen(path, "ab");
    if (!f) {
        char msg[512];
        snprintf(msg, sizeof msg, "追加写入文件 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    size_t n = strlen(t);
    if (n) fwrite(t, 1, n, f);
    fclose(f);
    free(t);
    return hy_nil();
}

static HyVal hy_file_exists(HyVal p) {
    const char *path = hy_need_path(p, "文件存在 的路径");
    struct stat st;
    return hy_bool(stat(path, &st) == 0);
}

static HyVal hy_file_size(HyVal p) {
    const char *path = hy_need_path(p, "文件大小 的路径");
    struct stat st;
    if (stat(path, &st) != 0) {
        char msg[600];
        if (errno == ENOENT) snprintf(msg, sizeof msg, "文件大小 “%s” 失败：不存在", path);
        else snprintf(msg, sizeof msg, "文件大小 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    if (!S_ISREG(st.st_mode)) {
        char msg[600];
        snprintf(msg, sizeof msg, "文件大小 “%s” 失败：不是普通文件", path);
        hy_error(msg);
    }
    return hy_int((long long)st.st_size);
}

/* ---------- stat 的两处平台差异（Windows 的 struct stat 没有 st_mtim / st_blocks） ---------- */
static long hy_stat_nsec(const struct stat *st) {
#ifdef _WIN32
    (void)st;
    return 0; /* Windows 的 stat 只到秒；纳秒字段按 0 报，不假装有精度 */
#else
    return (long)st->st_mtim.tv_nsec;
#endif
}

static long long hy_stat_blocks(const struct stat *st) {
#ifdef _WIN32
    /* Windows 没有“已分配块”的概念：按 512 字节向上取整报逻辑占用 */
    return (long long)((st->st_size + 511) / 512);
#else
    return (long long)st->st_blocks;
#endif
}

/* ---------- T716 磁盘占用(路径)：st_blocks×512，落地占用而非逻辑长度 ---------- */
static HyVal hy_disk_usage(HyVal p) {
    const char *path = hy_need_path(p, "磁盘占用 的路径");
    struct stat st;
    if (stat(path, &st) != 0) {
        char msg[600];
        if (errno == ENOENT) snprintf(msg, sizeof msg, "磁盘占用 “%s” 失败：不存在", path);
        else snprintf(msg, sizeof msg, "磁盘占用 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    if (!S_ISREG(st.st_mode)) {
        char msg[600];
        snprintf(msg, sizeof msg, "磁盘占用 “%s” 失败：不是普通文件", path);
        hy_error(msg);
    }
    /* POSIX：st_blocks 以 512 字节为单位；稀疏文件可以远小于 st_size */
    return hy_int(hy_stat_blocks(&st) * 512);
}

/* T728：磁盘剩余(路径) → [总字节, 可用字节]。
 * 口径：`statvfs` 的 `f_blocks * f_frsize`（文件系统总容量）与 `f_bavail * f_frsize`
 *      （**非特权**进程可用块 × 片段大小，已扣掉 root 保留块）。
 *      取 f_frsize 而不是 f_bsize：后者是「最优传输块」，不一定等于分配粒度；
 *      f_frsize 为 0 的怪文件系统退回 f_bsize（POSIX 允许 f_frsize 为 0 表示同为 f_bsize）。
 *      路径可以是文件也可以是目录（statvfs 对两者都返回其所在文件系统），不跟随类型判断。 */
static HyVal hy_disk_free(HyVal p) {
    const char *path = hy_need_path(p, "磁盘剩余 的路径");
    struct statvfs sv;
    if (statvfs(path, &sv) != 0) {
        char msg[600];
        if (errno == ENOENT) snprintf(msg, sizeof msg, "磁盘剩余 “%s” 失败：不存在", path);
        else snprintf(msg, sizeof msg, "磁盘剩余 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    unsigned long long fr = (unsigned long long)(sv.f_frsize ? sv.f_frsize : sv.f_bsize);
    HyVal out = hy_list();
    hy_list_push(out, hy_int((long long)((unsigned long long)sv.f_blocks * fr)));
    hy_list_push(out, hy_int((long long)((unsigned long long)sv.f_bavail * fr)));
    return out;
}

/* T732：建一个唯一的空目录（mode 0700）并返回绝对路径。
   名字 = 前缀 + 6 位十六进制；基目录取 TMPDIR，未设置或为空 → "/tmp"。
   不用 mkdtemp(3)：那要给模板串，且与解释器自己造的 6 位名口径要一致（长度 6）。 */
static HyVal hy_temp_dir(HyVal p) {
    const char *pre = hy_need_path(p, "临时目录 的前缀");
    if (strchr(pre, '/')) hy_error("临时目录 的前缀 不能包含 “/”");
    long ncp = 0;
    for (const unsigned char *c = (const unsigned char *)pre; *c; c++)
        if ((*c & 0xC0) != 0x80) ncp++;
    if (ncp > 64) {
        char msg[200];
        snprintf(msg, sizeof msg, "临时目录 的前缀 最长 64 个字符，实际是 %ld", ncp);
        hy_error(msg);
    }
    const char *name = *pre ? pre : "hy";
    const char *base = getenv("TMPDIR");
    if (!base || !*base) base = "/tmp";
    char path[4096];
    char msg[4600];
    for (int i = 0; i < 1000; i++) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        unsigned long long mix = (((unsigned long long)ts.tv_nsec
                                  ^ ((unsigned long long)getpid() << 13)
                                  ^ ((unsigned long long)i * 2654435761ULL))) & 0xFFFFFFULL;
        snprintf(path, sizeof path, "%s/%s%06llx", base, name, mix);
        if (mkdir(path, 0700) == 0) return hy_str(path);
        if (errno != EEXIST) {
            snprintf(msg, sizeof msg, "临时目录 “%s” 失败：%s", name, strerror(errno));
            hy_error(msg);
        }
    }
    snprintf(msg, sizeof msg, "临时目录 “%s” 失败：无法分配唯一目录名", name);
    hy_error(msg);
    return hy_nil();
}

static HyVal hy_mtime(HyVal p) {
    const char *path = hy_need_path(p, "修改时间 的路径");
    struct stat st;
    if (stat(path, &st) != 0) {
        char msg[600];
        if (errno == ENOENT) snprintf(msg, sizeof msg, "修改时间 “%s” 失败：不存在", path);
        else snprintf(msg, sizeof msg, "修改时间 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    if (!S_ISREG(st.st_mode)) {
        char msg[600];
        snprintf(msg, sizeof msg, "修改时间 “%s” 失败：不是普通文件", path);
        hy_error(msg);
    }
    return hy_int((long long)st.st_mtime);
}

/* T702 文件修改毫秒：与 hy_mtime 同源（同一个 stat），但把纳秒部分折进毫秒。
   只用于「同一台机器上比前后」；不保证跨文件系统一致（有些 fs 只有秒级粒度）。 */
static HyVal hy_mtime_ms(HyVal p) {
    const char *path = hy_need_path(p, "文件修改毫秒 的路径");
    struct stat st;
    if (stat(path, &st) != 0) {
        char msg[600];
        if (errno == ENOENT) snprintf(msg, sizeof msg, "文件修改毫秒 “%s” 失败：不存在", path);
        else snprintf(msg, sizeof msg, "文件修改毫秒 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    if (!S_ISREG(st.st_mode)) {
        char msg[600];
        snprintf(msg, sizeof msg, "文件修改毫秒 “%s” 失败：不是普通文件", path);
        hy_error(msg);
    }
    return hy_int((long long)st.st_mtime * 1000LL + (long long)(hy_stat_nsec(&st) / 1000000L));
}

/* T705 文件权限：st_mode & 0o777（只给低 9 位权限，不含类型位）。
   与 `修改时间`/`文件修改毫秒` 同一套错误三分支。 */
static HyVal hy_file_mode(HyVal p) {
    const char *path = hy_need_path(p, "文件权限 的路径");
    struct stat st;
    if (stat(path, &st) != 0) {
        char msg[600];
        if (errno == ENOENT) snprintf(msg, sizeof msg, "文件权限 “%s” 失败：不存在", path);
        else snprintf(msg, sizeof msg, "文件权限 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    if (!S_ISREG(st.st_mode)) {
        char msg[600];
        snprintf(msg, sizeof msg, "文件权限 “%s” 失败：不是普通文件", path);
        hy_error(msg);
    }
    return hy_int((long long)(st.st_mode & 0777));
}

/* T708 访问时间 / 变更时间：与 hy_mtime 同源（同一个 stat），秒级。
   变更时间（ctime）指 inode 变更：改权限、改属主、rename 都只动它 = 增量编译判断「被外部动过」。 */
static HyVal hy_atime(HyVal p) {
    const char *path = hy_need_path(p, "访问时间 的路径");
    struct stat st;
    if (stat(path, &st) != 0) {
        char msg[600];
        if (errno == ENOENT) snprintf(msg, sizeof msg, "访问时间 “%s” 失败：不存在", path);
        else snprintf(msg, sizeof msg, "访问时间 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    if (!S_ISREG(st.st_mode)) {
        char msg[600];
        snprintf(msg, sizeof msg, "访问时间 “%s” 失败：不是普通文件", path);
        hy_error(msg);
    }
    return hy_int((long long)st.st_atime);
}

static HyVal hy_ctime(HyVal p) {
    const char *path = hy_need_path(p, "变更时间 的路径");
    struct stat st;
    if (stat(path, &st) != 0) {
        char msg[600];
        if (errno == ENOENT) snprintf(msg, sizeof msg, "变更时间 “%s” 失败：不存在", path);
        else snprintf(msg, sizeof msg, "变更时间 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    if (!S_ISREG(st.st_mode)) {
        char msg[600];
        snprintf(msg, sizeof msg, "变更时间 “%s” 失败：不是普通文件", path);
        hy_error(msg);
    }
    return hy_int((long long)st.st_ctime);
}

/* T712 文件索引号（inode）/ 硬链接数（st_nlink）：原子写（rename）会换 inode —— 增量编译据此
   判断「同一个路径还是不是上次那个文件」，不必整份重读；硬链接数 > 1 说明产物被别处共享。 */
static HyVal hy_inode(HyVal p) {
    const char *path = hy_need_path(p, "文件索引号 的路径");
    struct stat st;
    if (stat(path, &st) != 0) {
        char msg[600];
        if (errno == ENOENT) snprintf(msg, sizeof msg, "文件索引号 “%s” 失败：不存在", path);
        else snprintf(msg, sizeof msg, "文件索引号 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    if (!S_ISREG(st.st_mode)) {
        char msg[600];
        snprintf(msg, sizeof msg, "文件索引号 “%s” 失败：不是普通文件", path);
        hy_error(msg);
    }
    return hy_int((long long)st.st_ino);
}

static HyVal hy_nlink(HyVal p) {
    const char *path = hy_need_path(p, "硬链接数 的路径");
    struct stat st;
    if (stat(path, &st) != 0) {
        char msg[600];
        if (errno == ENOENT) snprintf(msg, sizeof msg, "硬链接数 “%s” 失败：不存在", path);
        else snprintf(msg, sizeof msg, "硬链接数 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    if (!S_ISREG(st.st_mode)) {
        char msg[600];
        snprintf(msg, sizeof msg, "硬链接数 “%s” 失败：不是普通文件", path);
        hy_error(msg);
    }
    return hy_int((long long)st.st_nlink);
}

/* T746 文件属主（st_uid/st_gid）→ [uid, gid]：跨用户复制产物时判归属，也用来诊断「属主不符再 chmod 也没用」。
   与 文件索引号/硬链接数 同口径：stat 跟随链接、只收普通文件。返回列表，两个元素都是整数。 */
static HyVal hy_owner(HyVal p) {
    const char *path = hy_need_path(p, "文件属主 的路径");
    struct stat st;
    if (stat(path, &st) != 0) {
        char msg[600];
        if (errno == ENOENT) snprintf(msg, sizeof msg, "文件属主 “%s” 失败：不存在", path);
        else snprintf(msg, sizeof msg, "文件属主 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    if (!S_ISREG(st.st_mode)) {
        char msg[600];
        snprintf(msg, sizeof msg, "文件属主 “%s” 失败：不是普通文件", path);
        hy_error(msg);
    }
    HyVal out = hy_list();
    hy_list_push(out, hy_int((long long)st.st_uid));
    hy_list_push(out, hy_int((long long)st.st_gid));
    return out;
}

/* ---------- T747：机器档案六件（构建报告 / 回归并行度决策） ---------- */
static HyVal hy_page_size(void) {
    long n = sysconf(_SC_PAGE_SIZE);
    return hy_int(n > 0 ? (long long)n : 0);
}

static HyVal hy_phys_mem(void) {
    long pages = sysconf(_SC_PHYS_PAGES);
    long psz = sysconf(_SC_PAGE_SIZE);
    if (pages <= 0 || psz <= 0) return hy_int(0);
    return hy_int((long long)pages * (long long)psz);
}

/* T754：在线 CPU 核数（Linux sysconf(_SC_NPROCESSORS_ONLN) / Windows GetActiveProcessorCount） */
static HyVal hy_cpu_count(void) {
#ifdef _WIN32
    long long n = (long long)hy_win_cpu_count();
#else
    long n = sysconf(_SC_NPROCESSORS_ONLN);
#endif
    return hy_int(n > 0 ? (long long)n : 0);
}

/* T756：归一化系统名 —— 与解释器 sys.platform 的三支映射同口径 */
static HyVal hy_sys_name(void) {
#if defined(_WIN32)
    return hy_str("windows");
#elif defined(__APPLE__)
    return hy_str("darwin");
#elif defined(__linux__)
    return hy_str("linux");
#else
    return hy_str("unknown");
#endif
}

/* T757：临时目录基路径（去掉末尾分隔符）。TMPDIR/TEMP/TMP 都空时退回平台默认。 */
static HyVal hy_temp_base(void) {
    const char *d = getenv("TMPDIR");
#ifdef _WIN32
    if (d == NULL || d[0] == 0) d = getenv("TEMP");
    if (d == NULL || d[0] == 0) d = getenv("TMP");
    if (d == NULL || d[0] == 0) d = "C:\\Windows\\Temp";
#else
    if (d == NULL || d[0] == 0) d = "/tmp";
#endif
    {
        size_t n = strlen(d);
        while (n > 1 && (d[n - 1] == '/' || d[n - 1] == '\\')) n--;
        {
            char buf[1024];
            if (n >= sizeof buf) n = sizeof buf - 1;
            memcpy(buf, d, n);
            buf[n] = 0;
            return hy_str(buf);
        }
    }
}

static HyVal hy_host_name(void) {
    char buf[256];
    if (gethostname(buf, sizeof buf) != 0) return hy_str("");
    buf[sizeof buf - 1] = 0;
    return hy_str(buf);
}

static HyVal hy_kernel_rel(void) {
    struct utsname u;
    if (uname(&u) != 0) return hy_str("");
    return hy_str(u.release);
}

static HyVal hy_machine_arch(void) {
    struct utsname u;
    if (uname(&u) != 0) return hy_str("");
    return hy_str(u.machine);
}

/* T748：进程身份 —— 日志与临时目录命名、判断父进程是否还在。失败一律 0。 */
static HyVal hy_pid(void) {
    pid_t p = getpid();
    return hy_int(p > 0 ? (long long)p : 0);
}

static HyVal hy_ppid(void) {
    pid_t p = getppid();
    return hy_int(p > 0 ? (long long)p : 0);
}

/* T750：进程身份余下三件 + 探活。用户号/用户组号取真实 uid/gid（不是有效 uid）。
   进程存在 走 kill(pid, 0)：只做存在性与权限检查，不真发信号。
   口径与解释器一致：pid ≤ 0 一律假；EPERM（进程在、但不是本用户的）算真。 */
static HyVal hy_proc_alive(HyVal v) {
    long long p = hy_need_int(v, "进程存在 的进程号");
    if (p <= 0) return hy_bool(0);
    if (p > 0x7fffffffLL) return hy_bool(0);
    errno = 0;
    if (kill((pid_t)p, 0) == 0) return hy_bool(1);
    return hy_bool(errno == EPERM ? 1 : 0);
}

static HyVal hy_uid(void) { return hy_int((long long)getuid()); }
static HyVal hy_gid(void) { return hy_int((long long)getgid()); }

static HyVal hy_sid(void) {
    pid_t s = getsid(0);
    return hy_int(s > 0 ? (long long)s : 0);
}

static HyVal hy_is_dir(HyVal p) {
    const char *path = hy_need_path(p, "是否目录 的路径");
    struct stat st;
    if (stat(path, &st) != 0) {
        if (errno == ENOENT) return hy_bool(0);
        char msg[600];
        snprintf(msg, sizeof msg, "是否目录 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    return hy_bool(S_ISDIR(st.st_mode));
}

/* T713：是符号链接(路径)——lstat 判（**不跟随**）。stat 会跟随，改指向的文件大小/mtime 就变了，
   `引用` 解析与增量编译要的正是「这个路径本身是不是链接」；不存在返回 假（与 是否目录 同口径）。 */
static HyVal hy_is_symlink(HyVal p) {
    const char *path = hy_need_path(p, "是符号链接 的路径");
#ifdef _WIN32
    (void)path;
    hy_error("是符号链接 暂不支持 Windows 目标（T713，等 T486 的平台层补齐）");
    return hy_bool(0);
#else
    struct stat st;
    if (lstat(path, &st) != 0) {
        if (errno == ENOENT) return hy_bool(0);
        char msg[600];
        snprintf(msg, sizeof msg, "是符号链接 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    return hy_bool(S_ISLNK(st.st_mode));
#endif
}

/* T713：符号链接目标(路径)——readlink 的**原样**目标文本（相对目标不展开、不规范化，悬空链接也返回）。
   要「跟随后的真实文件」走 stat 家族（文件大小 / 修改时间 / 文件索引号）。 */
static HyVal hy_readlink_sym(HyVal p) {
    const char *path = hy_need_path(p, "符号链接目标 的路径");
#ifdef _WIN32
    (void)path;
    hy_error("符号链接目标 暂不支持 Windows 目标（T713，等 T486 的平台层补齐）");
    return hy_str("");
#else
    struct stat st;
    if (lstat(path, &st) != 0) {
        char msg[600];
        if (errno == ENOENT) {
            snprintf(msg, sizeof msg, "符号链接目标 “%s” 失败：不存在", path);
        } else {
            snprintf(msg, sizeof msg, "符号链接目标 “%s” 失败：%s", path, strerror(errno));
        }
        hy_error(msg);
    }
    if (!S_ISLNK(st.st_mode)) {
        char msg[600];
        snprintf(msg, sizeof msg, "符号链接目标 “%s” 失败：不是符号链接", path);
        hy_error(msg);
    }
    char buf[4096];
    ssize_t n = readlink(path, buf, sizeof buf - 1);
    if (n < 0) {
        char msg[600];
        snprintf(msg, sizeof msg, "符号链接目标 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    buf[n] = 0;
    return hy_str(buf);
#endif
}

/* T735：建链接的写侧（创建符号链接 / 创建硬链接）。
   错误文案走 hy_link_err_text，与解释器 _链接错文 同一张 errno 表 —— 刻意不用 strerror：
   它在非 C locale 下会给出本地化英文，两引擎的逐字节对比就会随环境漂。 */
static const char *hy_link_err_text(int e) {
    switch (e) {
        case EEXIST: return "已存在";
        case ENOENT: return "上级目录不存在";
        case EXDEV: return "跨文件系统";
#ifdef EMLINK
        case EMLINK: return "链接数已达上限";
#endif
        case EACCES: return "权限不足";
        case EROFS: return "只读文件系统";
        case ENAMETOOLONG: return "名字太长";
#ifdef ELOOP
        case ELOOP: return "符号链接层数过多";
#endif
        default: return strerror(e);
    }
}

/* 创建符号链接(目标, 链接)：目标是原样存进链接的字符串（相对路径按链接所在目录解析）；
   目标不存在也允许（悬空链接是 POSIX 的正常状态）。链接名已被占（含悬空链接）→ 已存在。 */
static HyVal hy_make_symlink(HyVal t, HyVal l) {
    const char *tgt = hy_need_path(t, "创建符号链接 的目标");
    const char *lnk = hy_need_path(l, "创建符号链接 的链接");
    if (tgt[0] == 0) hy_error("创建符号链接 的目标 不能为空");
    if (lnk[0] == 0) hy_error("创建符号链接 的链接 不能为空");
#ifdef _WIN32
    (void)tgt; (void)lnk;
    hy_error("创建符号链接 暂不支持 Windows 目标（T735，等 T486 的平台层补齐）");
    return hy_bool(0);
#else
    if (symlink(tgt, lnk) != 0) {
        char msg[1200];
        snprintf(msg, sizeof msg, "创建符号链接 “%s” 失败：%s", lnk, hy_link_err_text(errno));
        hy_error(msg);
    }
    return hy_bool(1);
#endif
}

/* 创建硬链接(原有, 链接)：同一 inode 的第二个目录项（不占双份空间，写一个另一个立刻可见）。
   原有必须存在且不是目录（POSIX 禁止给目录建硬链接）；原有不存在要在 link() 之前判，
   否则 ENOENT 分不清是「原有没了」还是「链接的上级目录没了」。 */
static HyVal hy_make_hardlink(HyVal s, HyVal l) {
    const char *src = hy_need_path(s, "创建硬链接 的原有");
    const char *lnk = hy_need_path(l, "创建硬链接 的链接");
    if (src[0] == 0) hy_error("创建硬链接 的原有 不能为空");
    if (lnk[0] == 0) hy_error("创建硬链接 的链接 不能为空");
#ifdef _WIN32
    (void)src; (void)lnk;
    hy_error("创建硬链接 暂不支持 Windows 目标（T735，等 T486 的平台层补齐）");
    return hy_bool(0);
#else
    struct stat st;
    if (stat(src, &st) != 0) {
        char msg[1200];
        if (errno == ENOENT) snprintf(msg, sizeof msg, "创建硬链接 “%s” 失败：原有 “%s” 不存在", lnk, src);
        else snprintf(msg, sizeof msg, "创建硬链接 “%s” 失败：%s", lnk, strerror(errno));
        hy_error(msg);
    }
    if (S_ISDIR(st.st_mode)) {
        char msg[1200];
        snprintf(msg, sizeof msg, "创建硬链接 “%s” 失败：不允许给目录建硬链接", lnk);
        hy_error(msg);
    }
    if (link(src, lnk) != 0) {
        char msg[1200];
        snprintf(msg, sizeof msg, "创建硬链接 “%s” 失败：%s", lnk, hy_link_err_text(errno));
        hy_error(msg);
    }
    return hy_bool(1);
#endif
}

/* T714：文件类型(路径)——lstat 判（**不跟随**），答「普通文件 / 目录 / 符号链接 / 其他」之一。
   「其他」= FIFO / 套接字 / 字符设备 / 块设备：这类路径读会阻塞或没完没了，增量编译必须先认出再决定跳。 */
static HyVal hy_file_kind(HyVal p) {
    const char *path = hy_need_path(p, "文件类型 的路径");
#ifdef _WIN32
    struct stat st;
    if (stat(path, &st) != 0) {
        char msg[600];
        if (errno == ENOENT) snprintf(msg, sizeof msg, "文件类型 “%s” 失败：不存在", path);
        else snprintf(msg, sizeof msg, "文件类型 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    if (S_ISREG(st.st_mode)) return hy_str("普通文件");
    if (S_ISDIR(st.st_mode)) return hy_str("目录");
    return hy_str("其他");
#else
    struct stat st;
    if (lstat(path, &st) != 0) {
        char msg[600];
        if (errno == ENOENT) snprintf(msg, sizeof msg, "文件类型 “%s” 失败：不存在", path);
        else snprintf(msg, sizeof msg, "文件类型 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    if (S_ISREG(st.st_mode)) return hy_str("普通文件");
    if (S_ISDIR(st.st_mode)) return hy_str("目录");
    if (S_ISLNK(st.st_mode)) return hy_str("符号链接");
    return hy_str("其他");
#endif
}

/* T725：同一文件(甲, 乙)——stat 比 (st_dev, st_ino)（**跟随**符号链接）。
   硬链接、符号链接、"a/./b"、"a/子/../b" 这些写法只要落到同一个 inode 就是真；比的是 inode 不是路径字符串
   （跨挂载点同 inode 号不等于同一文件，所以 dev 必须一起比）。不限于普通文件：目录也能比。
   任一侧不存在（含悬空链接，stat 失败）→ 报「不存在」；甲先判、乙后判。 */
static HyVal hy_same_file(HyVal a, HyVal b) {
    const char *pa = hy_need_path(a, "同一文件 的甲");
    const char *pb = hy_need_path(b, "同一文件 的乙");
    struct stat sa, sb;
    if (stat(pa, &sa) != 0) {
        char msg[600];
        if (errno == ENOENT) snprintf(msg, sizeof msg, "同一文件 “%s” 失败：不存在", pa);
        else snprintf(msg, sizeof msg, "同一文件 “%s” 失败：%s", pa, strerror(errno));
        hy_error(msg);
    }
    if (stat(pb, &sb) != 0) {
        char msg[600];
        if (errno == ENOENT) snprintf(msg, sizeof msg, "同一文件 “%s” 失败：不存在", pb);
        else snprintf(msg, sizeof msg, "同一文件 “%s” 失败：%s", pb, strerror(errno));
        hy_error(msg);
    }
    return hy_bool((long long)sa.st_dev == (long long)sb.st_dev &&
                   (long long)sa.st_ino == (long long)sb.st_ino);
}

/* T588：文件行(路径, 行号)——取任意文本文件的第 N 行（1 起，去行尾 LF/CR）。
   与解释器同口径：整文件按 UTF-8 读入，按 '\n' 切；末位换行不算多一行；空文件 0 行；越界返回 空。 */
static HyVal hy_file_line(HyVal a, HyVal b) {
    const char *path = hy_need_path(a, "文件行 的路径");
    long long n = hy_need_int(b, "文件行 的行号");
    if (n < 1) hy_error("文件行 的行号必须 ≥ 1");
    struct stat st;
    if (stat(path, &st) != 0) {
        char msg[600];
        if (errno == ENOENT) snprintf(msg, sizeof msg, "文件行 “%s” 失败：不存在", path);
        else snprintf(msg, sizeof msg, "文件行 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    if (!S_ISREG(st.st_mode)) {
        char msg[600];
        snprintf(msg, sizeof msg, "文件行 “%s” 失败：不是普通文件", path);
        hy_error(msg);
    }
    size_t len = 0;
    char *t = hy_file_slurp(path, &len);
    if (!t) {
        char msg[600];
        snprintf(msg, sizeof msg, "文件行 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    long long total = 0;
    if (len > 0) {
        total = 1;
        for (size_t i = 0; i < len; i++) if (t[i] == '\n') total++;
        if (t[len - 1] == '\n') total--;
    }
    if (n > total) { free(t); return hy_nil(); }
    size_t start = 0;
    long long k = 1;
    while (k < n) {
        while (start < len && t[start] != '\n') start++;
        start++;
        k++;
    }
    size_t end = start;
    while (end < len && t[end] != '\n') end++;
    size_t stop = end;
    if (stop > start && t[stop - 1] == '\r') stop--;
    size_t w = stop - start;
    char *line = (char *)hy_alloc(w + 1);
    if (!line) { free(t); hy_error("内存不足"); }
    memcpy(line, t + start, w);
    line[w] = 0;
    free(t);
    return hy_str_own(line);
}

/* T600：文件行范围(路径, 起行, 行数)——切行口径与 hy_file_line 完全一致，返回文本列表。 */
static HyVal hy_file_line_range(HyVal a, HyVal b, HyVal c) {
    const char *path = hy_need_str(a, "文件行范围 的路径");
    long long start = hy_need_int(b, "文件行范围 的起行");
    long long count = hy_need_int(c, "文件行范围 的行数");
    if (start < 1) hy_error("文件行范围 的起行必须 ≥ 1");
    if (count < 0) hy_error("文件行范围 的行数不能为负");
    struct stat st;
    if (stat(path, &st) != 0) {
        char msg[600];
        if (errno == ENOENT) snprintf(msg, sizeof msg, "文件行范围 “%s” 失败：不存在", path);
        else snprintf(msg, sizeof msg, "文件行范围 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    if (!S_ISREG(st.st_mode)) {
        char msg[600];
        snprintf(msg, sizeof msg, "文件行范围 “%s” 失败：不是普通文件", path);
        hy_error(msg);
    }
    HyVal out = hy_list();
    if (count == 0) return out;
    size_t len = 0;
    char *t = hy_file_slurp(path, &len);
    if (!t) {
        char msg[600];
        snprintf(msg, sizeof msg, "文件行范围 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    if (len == 0) { free(t); return out; }
    long long total = 1;
    for (size_t i = 0; i < len; i++) if (t[i] == '\n') total++;
    if (t[len - 1] == '\n') total--;
    if (start > total) { free(t); return out; }
    size_t pos = 0;
    long long k = 1;
    while (k < start) {
        while (pos < len && t[pos] != '\n') pos++;
        pos++;
        k++;
    }
    long long got = 0;
    while (got < count && pos < len) {
        size_t end = pos;
        while (end < len && t[end] != '\n') end++;
        size_t stop = end;
        if (stop > pos && t[stop - 1] == '\r') stop--;
        size_t w = stop - pos;
        char *line = (char *)hy_alloc(w + 1);
        if (!line) { free(t); hy_error("内存不足"); }
        memcpy(line, t + pos, w);
        line[w] = 0;
        hy_list_push(out, hy_str_own(line));
        got++;
        pos = end + 1;
    }
    free(t);
    return out;
}

/* T591：原子写(路径, 内容)——先写「路径.hy_tmp」，再 rename 覆盖目标，IDE 保存不半截。
   固定的临时名是公开约定：残留会被下一次调用清理。 */
static HyVal hy_atomic_write(HyVal a, HyVal b) {
    const char *path = hy_need_str(a, "原子写 的 路径");
    const char *text = hy_need_str(b, "原子写 的 内容");
    struct stat st;
    if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
        char msg[600];
        snprintf(msg, sizeof msg, "原子写 “%s” 失败：目标是目录", path);
        hy_error(msg);
    }
    /* 上级目录必须存在：取最后一个 '/' 之前的部分，没有 '/' 就是 "." */
    char *parent = (char *)malloc(strlen(path) + 2);
    if (!parent) hy_error("内存不足");
    const char *slash = strrchr(path, '/');
    if (!slash) {
        strcpy(parent, ".");
    } else if (slash == path) {
        strcpy(parent, "/");
    } else {
        size_t k = (size_t)(slash - path);
        memcpy(parent, path, k);
        parent[k] = 0;
    }
    int parent_ok = (stat(parent, &st) == 0 && S_ISDIR(st.st_mode));
    free(parent);
    if (!parent_ok) {
        char msg[600];
        snprintf(msg, sizeof msg, "原子写 “%s” 失败：上级目录不存在", path);
        hy_error(msg);
    }
    size_t plen = strlen(path);
    char *tmp = (char *)malloc(plen + 8);
    if (!tmp) hy_error("内存不足");
    sprintf(tmp, "%s.hy_tmp", path);
    remove(tmp);
    FILE *f = fopen(tmp, "wb");
    if (!f) {
        char msg[800];
        snprintf(msg, sizeof msg, "原子写 “%s” 失败：无法创建临时文件（%s）", path, strerror(errno));
        free(tmp);
        hy_error(msg);
    }
    size_t n = strlen(text);
    if (n && fwrite(text, 1, n, f) != n) {
        int e = errno;
        fclose(f);
        remove(tmp);
        char msg[800];
        snprintf(msg, sizeof msg, "原子写 “%s” 失败：%s", path, strerror(e));
        free(tmp);
        hy_error(msg);
    }
    if (fclose(f) != 0) {
        int e = errno;
        remove(tmp);
        char msg[800];
        snprintf(msg, sizeof msg, "原子写 “%s” 失败：%s", path, strerror(e));
        free(tmp);
        hy_error(msg);
    }
    if (rename(tmp, path) != 0) {
        int e = errno;
#ifdef _WIN32
        /* Windows 的 rename 不能覆盖已存在目标：先删再改名（此时不再是严格原子） */
        remove(path);
        if (rename(tmp, path) == 0) { free(tmp); return hy_nil(); }
        e = errno;
#endif
        remove(tmp);
        char msg[800];
        snprintf(msg, sizeof msg, "原子写 “%s” 失败：%s", path, strerror(e));
        free(tmp);
        hy_error(msg);
    }
    free(tmp);
    return hy_nil();
}

/* T594：规范路径(路径)——IDE 断点表 / 符号表的稳定键。
   纯词法规范化：相对路径先拼当前目录变绝对，再拆段丢掉空段与「.」，按栈折叠「..」
   （已到根后多余的「..」直接丢弃），结果不带末尾分隔符（根除外）。
   不解析符号链接——与解释器的纯词法口径一致，避免 /tmp 之类软链造成两引擎分歧。 */
static HyVal hy_norm_path(HyVal a) {
    const char *raw = hy_need_str(a, "规范路径 的路径");
    if (raw[0] == '\0') hy_error("规范路径 的路径不能为空");
    size_t n = strlen(raw);
    char *buf = (char *)malloc(n + 4096);
    if (!buf) hy_error("规范路径 内存不足");
    char drive[3];
    drive[0] = '\0';
    drive[1] = '\0';
    drive[2] = '\0';
    const char *rest = raw;
    if (n >= 2 && raw[1] == ':' &&
        ((raw[0] >= 'A' && raw[0] <= 'Z') || (raw[0] >= 'a' && raw[0] <= 'z'))) {
        drive[0] = raw[0];
        drive[1] = ':';
        rest = raw + 2;
    }
    int is_abs = (rest[0] == '/');
#ifdef _WIN32
    if (rest[0] == '\\') is_abs = 1;
#endif
    if (drive[0] == '\0') {
        if (!is_abs) {
            char cwd[3000];
            if (!getcwd(cwd, sizeof cwd)) hy_error("规范路径 取当前目录失败");
            snprintf(buf, n + 4096, "%s/%s", cwd, rest);
        } else {
            snprintf(buf, n + 4096, "%s", rest);
        }
    } else {
        if (is_abs) snprintf(buf, n + 4096, "/%s", rest + 1);
        else snprintf(buf, n + 4096, "/%s", rest);
    }
    size_t cap = strlen(buf) + 2;
    char **segs = (char **)malloc(sizeof(char *) * cap);
    if (!segs) { free(buf); hy_error("规范路径 内存不足"); }
    size_t cnt = 0;
    char *p = buf;
    while (*p) {
        while (*p == '/') p++;
#ifdef _WIN32
        while (*p == '\\') p++;
#endif
        if (!*p) break;
        char *start = p;
        while (*p && *p != '/') p++;
        if (*p) { *p = '\0'; p++; }
        if (strcmp(start, ".") == 0) continue;
        if (strcmp(start, "..") == 0) { if (cnt) cnt--; continue; }
        segs[cnt++] = start;
    }
    size_t outlen = strlen(drive) + 1;
    for (size_t i = 0; i < cnt; i++) outlen += strlen(segs[i]) + 1;
    char *out = (char *)malloc(outlen + 1);
    if (!out) { free(segs); free(buf); hy_error("规范路径 内存不足"); }
    char *w = out;
    memcpy(w, drive, strlen(drive));
    w += strlen(drive);
    *w++ = '/';
    for (size_t i = 0; i < cnt; i++) {
        size_t l = strlen(segs[i]);
        memcpy(w, segs[i], l);
        w += l;
        if (i + 1 < cnt) *w++ = '/';
    }
    *w = '\0';
    free(segs);
    free(buf);
    HyVal r = hy_str(out);
    free(out);
    return r;
}

/* T597：文本替换全部(文, 旧, 新)——非重叠从左到右全部替换，替换结果不再扫描
   （库/文本.han 已有 `文本替换`，内置用全名避免遮蔽） */
static HyVal hy_replace_all(HyVal a, HyVal b, HyVal c) {
    const char *text = hy_need_str(a, "文本替换全部 的文本");
    const char *old = hy_need_str(b, "文本替换全部 的旧文本");
    const char *neu = hy_need_str(c, "文本替换全部 的新文本");
    if (old[0] == '\0') hy_error("文本替换全部 的旧文本不能为空");
    size_t tl = strlen(text), ol = strlen(old), nl = strlen(neu);
    long long cnt = 0;
    const char *p = text;
    while ((p = strstr(p, old)) != NULL) { cnt++; p += ol; }
    size_t cap = tl + (size_t)cnt * nl + 1;
    char *out = (char *)malloc(cap);
    if (!out) hy_error("文本替换全部 内存不足");
    size_t o = 0;
    p = text;
    const char *q;
    while ((q = strstr(p, old)) != NULL) {
        size_t seg = (size_t)(q - p);
        if (seg) { memcpy(out + o, p, seg); o += seg; }
        if (nl) { memcpy(out + o, neu, nl); o += nl; }
        p = q + ol;
    }
    size_t tail = (size_t)(text + tl - p);
    if (tail) { memcpy(out + o, p, tail); o += tail; }
    out[o] = '\0';
    return hy_str_own(out);
}

static HyVal hy_rename_file(HyVal a, HyVal b) {
    const char *src = hy_need_path(a, "重命名 的旧路径");
    const char *dst = hy_need_path(b, "重命名 的新路径");
    if (rename(src, dst) != 0) {
        char msg[1200];
        if (errno == ENOENT) snprintf(msg, sizeof msg, "重命名 “%s” 失败：不存在", src);
        else snprintf(msg, sizeof msg, "重命名 “%s” → “%s” 失败：%s", src, dst, strerror(errno));
        hy_error(msg);
    }
    return hy_nil();
}

/* ---- T739：删除目录(路径, 递归?) ---- */
static int hy_rm_tree(const char *path, char *err, size_t errlen) {
    struct stat st;
    if (lstat(path, &st) != 0) {
        if (errno == ENOENT) snprintf(err, errlen, "删除目录 “%s” 失败：不存在", path);
        else snprintf(err, errlen, "删除目录 “%s” 失败：%s", path, strerror(errno));
        return -1;
    }
    if (!S_ISDIR(st.st_mode)) {
        snprintf(err, errlen, "删除目录 “%s” 失败：不是目录", path);
        return -1;
    }
    DIR *d = opendir(path);
    if (!d) {
        snprintf(err, errlen, "删除目录 “%s” 失败：%s", path, strerror(errno));
        return -1;
    }
    struct dirent *e;
    int rc = 0;
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        char child[4300];
        snprintf(child, sizeof child, "%s/%s", path, e->d_name);
        struct stat cs;
        if (lstat(child, &cs) != 0) {
            snprintf(err, errlen, "删除目录 “%s” 失败：%s", child, strerror(errno));
            rc = -1;
            break;
        }
        if (S_ISDIR(cs.st_mode)) {
            if (hy_rm_tree(child, err, errlen) != 0) { rc = -1; break; }
        } else if (unlink(child) != 0) {
            snprintf(err, errlen, "删除目录 “%s” 失败：%s", child, strerror(errno));
            rc = -1;
            break;
        }
    }
    closedir(d);
    if (rc != 0) return -1;
    if (rmdir(path) != 0) {
        snprintf(err, errlen, "删除目录 “%s” 失败：%s", path, strerror(errno));
        return -1;
    }
    return 0;
}

static HyVal hy_rmdir_rec2(HyVal p, HyVal rec) {
    const char *path = hy_need_path(p, "删除目录 的路径");
    char msg[4400];
    if (rec.k != HY_BOOL) {
        snprintf(msg, sizeof msg, "删除目录 的递归 需要布尔，实际是 %s", hy_type_name(rec));
        hy_error(msg);
    }
    if (!rec.u.b) {
        if (rmdir(path) != 0) {
            if (errno == ENOENT) snprintf(msg, sizeof msg, "删除目录 “%s” 失败：不存在", path);
            else if (errno == ENOTDIR) snprintf(msg, sizeof msg, "删除目录 “%s” 失败：不是目录", path);
            else if (errno == ENOTEMPTY || errno == EEXIST)
                snprintf(msg, sizeof msg, "删除目录 “%s” 失败：目录非空（需 递归=真）", path);
            else snprintf(msg, sizeof msg, "删除目录 “%s” 失败：%s", path, strerror(errno));
            hy_error(msg);
        }
        return hy_bool(1);
    }
    if (hy_rm_tree(path, msg, sizeof msg) != 0) hy_error(msg);
    return hy_bool(1);
}

/* ---- T740：复制文件（默认不覆盖 / 覆盖=真 截断重写 / 照抄权限位） ---- */
static char hy_cp_buf_[65536];

static HyVal hy_copy_file3(HyVal p1, HyVal p2, HyVal over) {
    const char *src = hy_need_path(p1, "复制文件 的源");
    const char *dst = hy_need_path(p2, "复制文件 的目标");
    char msg[6200];
    if (over.k != HY_BOOL) {
        snprintf(msg, sizeof msg, "复制文件 的覆盖 需要布尔，实际是 %s", hy_type_name(over));
        hy_error(msg);
    }
    struct stat ss;
    if (stat(src, &ss) != 0) {
        if (errno == ENOENT) snprintf(msg, sizeof msg, "复制文件 的源 “%s” 不存在", src);
        else snprintf(msg, sizeof msg, "复制文件 的源 “%s” 失败：%s", src, strerror(errno));
        hy_error(msg);
    }
    if (S_ISDIR(ss.st_mode)) {
        snprintf(msg, sizeof msg, "复制文件 的源 “%s” 是目录", src);
        hy_error(msg);
    }
    if (!S_ISREG(ss.st_mode)) {
        snprintf(msg, sizeof msg, "复制文件 的源 “%s” 不是普通文件", src);
        hy_error(msg);
    }
    struct stat ds;
    if (stat(dst, &ds) == 0) {
        if (ds.st_dev == ss.st_dev && ds.st_ino == ss.st_ino) {
            snprintf(msg, sizeof msg, "复制文件 “%s” → “%s” 失败：源与目标是同一个文件", src, dst);
            hy_error(msg);
        }
        if (S_ISDIR(ds.st_mode)) {
            snprintf(msg, sizeof msg, "复制文件 的目标 “%s” 是目录", dst);
            hy_error(msg);
        }
        if (!over.u.b) {
            snprintf(msg, sizeof msg, "复制文件 “%s” → “%s” 失败：目标已存在（需 覆盖=真）", src, dst);
            hy_error(msg);
        }
    }
    int fi = open(src, O_RDONLY);
    if (fi < 0) {
        snprintf(msg, sizeof msg, "复制文件 的源 “%s” 失败：%s", src, strerror(errno));
        hy_error(msg);
    }
    int fo = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fo < 0) {
        int e = errno;
        close(fi);
        if (e == ENOENT) snprintf(msg, sizeof msg, "复制文件 的目标 “%s” 失败：目标目录不存在", dst);
        else snprintf(msg, sizeof msg, "复制文件 的目标 “%s” 失败：%s", dst, strerror(e));
        hy_error(msg);
    }
    for (;;) {
        ssize_t n = read(fi, hy_cp_buf_, sizeof hy_cp_buf_);
        if (n < 0) {
            int e = errno;
            close(fi);
            close(fo);
            snprintf(msg, sizeof msg, "复制文件 “%s” → “%s” 失败：%s", src, dst, strerror(e));
            hy_error(msg);
        }
        if (n == 0) break;
        ssize_t off = 0;
        while (off < n) {
            ssize_t w = write(fo, hy_cp_buf_ + off, (size_t)(n - off));
            if (w <= 0) {
                int e = errno;
                close(fi);
                close(fo);
                snprintf(msg, sizeof msg, "复制文件 “%s” → “%s” 失败：%s", src, dst, strerror(e));
                hy_error(msg);
            }
            off += w;
        }
    }
    close(fi);
    fchmod(fo, (mode_t)(ss.st_mode & 07777));
    close(fo);
    return hy_bool(1);
}

/* ---- T741：文件截断（就地改长度 / 加长补 0 字节） ---- */
static HyVal hy_truncate_file(HyVal p, HyVal n_v) {
    const char *path = hy_need_path(p, "文件截断 的路径");
    long long n = hy_need_int(n_v, "文件截断 的 新长度");
    char msg[6200];
    if (n < 0) {
        snprintf(msg, sizeof msg, "文件截断 的 新长度 不能为负，实际 %lld", n);
        hy_error(msg);
    }
    struct stat st;
    if (stat(path, &st) != 0) {
        if (errno == ENOENT) snprintf(msg, sizeof msg, "文件截断 “%s” 失败：不存在", path);
        else snprintf(msg, sizeof msg, "文件截断 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    if (S_ISDIR(st.st_mode)) {
        snprintf(msg, sizeof msg, "文件截断 “%s” 是目录", path);
        hy_error(msg);
    }
    if (!S_ISREG(st.st_mode)) {
        snprintf(msg, sizeof msg, "文件截断 “%s” 不是普通文件", path);
        hy_error(msg);
    }
    /* 加长时 POSIX 要求先有可写句柄才能可靠补 0：先 open 再 ftruncate */
    int fd = open(path, O_WRONLY);
    if (fd < 0) {
        snprintf(msg, sizeof msg, "文件截断 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    if (ftruncate(fd, (off_t)n) != 0) {
        int e = errno;
        close(fd);
        snprintf(msg, sizeof msg, "文件截断 “%s” 失败：%s", path, strerror(e));
        hy_error(msg);
    }
    close(fd);
    return hy_bool(1);
}

static HyVal hy_remove_file(HyVal p) {
    const char *path = hy_need_path(p, "删除文件 的路径");
    if (unlink(path) != 0) {
        char msg[600];
        if (errno == ENOENT) snprintf(msg, sizeof msg, "删除文件 “%s” 失败：不存在", path);
        else if (errno == EISDIR || errno == EPERM) snprintf(msg, sizeof msg, "删除文件 “%s” 失败：是目录", path);
        else snprintf(msg, sizeof msg, "删除文件 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    return hy_nil();
}

/* ---- T90b：文件锁（flock 语义） ---- */
typedef struct { char *path; int fd; } HyLockSlot;
static HyLockSlot hy_lock_slots_[32];

static int hy_lock_find(const char *path) {
    for (int i = 0; i < 32; ++i)
        if (hy_lock_slots_[i].path && strcmp(hy_lock_slots_[i].path, path) == 0) return i;
    return -1;
}

static HyVal hy_file_lock3(HyVal p, HyVal ms, HyVal shared) {
    const char *path = hy_need_path(p, "文件加锁 的路径");
    long long wait = 0;
    char msg[600];
    if (ms.k == HY_INT) wait = ms.u.i;
    else if (hy_truthy(ms)) wait = 0;
    if (wait < 0) {
        snprintf(msg, sizeof msg, "文件加锁 “%s” 的等待毫秒数不能是负数", path);
        hy_error(msg);
    }
    if (hy_lock_find(path) >= 0) {
        snprintf(msg, sizeof msg, "文件加锁 “%s” 失败：本进程已持有", path);
        hy_error(msg);
    }
    int fd = open(path, O_RDWR);
    if (fd < 0) fd = open(path, O_RDONLY);
    if (fd < 0) {
        if (errno == ENOENT) snprintf(msg, sizeof msg, "文件加锁 “%s” 失败：不存在", path);
        else snprintf(msg, sizeof msg, "文件加锁 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    int mode = hy_truthy(shared) ? (LOCK_SH | LOCK_NB) : (LOCK_EX | LOCK_NB);
    if (flock(fd, mode) != 0) {
        if (errno != EWOULDBLOCK && errno != EAGAIN) {
            snprintf(msg, sizeof msg, "文件加锁 “%s” 失败：%s", path, strerror(errno));
            close(fd);
            hy_error(msg);
        }
        if (wait == 0) {
            snprintf(msg, sizeof msg, "文件加锁 “%s” 失败：已被占用", path);
            close(fd);
            hy_error(msg);
        }
        struct timespec ts; ts.tv_sec = 0; ts.tv_nsec = 10000000L;
        long long waited = 0;
        int got = 0;
        while (waited < wait) {
            nanosleep(&ts, NULL);
            waited += 10;
            if (flock(fd, mode) == 0) { got = 1; break; }
            if (errno != EWOULDBLOCK && errno != EAGAIN) {
                snprintf(msg, sizeof msg, "文件加锁 “%s” 失败：%s", path, strerror(errno));
                close(fd);
                hy_error(msg);
            }
        }
        if (!got) {
            snprintf(msg, sizeof msg, "文件加锁 “%s” 超时（%lld 毫秒）", path, wait);
            close(fd);
            hy_error(msg);
        }
    }
    int slot = -1;
    for (int i = 0; i < 32; ++i) if (!hy_lock_slots_[i].path) { slot = i; break; }
    if (slot < 0) {
        snprintf(msg, sizeof msg, "文件加锁 “%s” 失败：本进程锁表已满（32 个）", path);
        flock(fd, LOCK_UN);
        close(fd);
        hy_error(msg);
    }
    hy_lock_slots_[slot].path = hy_strdup(path);
    hy_lock_slots_[slot].fd = fd;
    return hy_bool(1);
}

static HyVal hy_file_unlock(HyVal p) {
    const char *path = hy_need_path(p, "文件解锁 的路径");
    char msg[600];
    int i = hy_lock_find(path);
    if (i < 0) {
        snprintf(msg, sizeof msg, "文件解锁 “%s” 失败：本进程未持有", path);
        hy_error(msg);
    }
    if (flock(hy_lock_slots_[i].fd, LOCK_UN) != 0) {
        snprintf(msg, sizeof msg, "文件解锁 “%s” 失败：%s", path, strerror(errno));
        close(hy_lock_slots_[i].fd);
        hy_lock_slots_[i].path = NULL;
        hy_lock_slots_[i].fd = -1;
        hy_error(msg);
    }
    close(hy_lock_slots_[i].fd);
    hy_lock_slots_[i].path = NULL;
    hy_lock_slots_[i].fd = -1;
    return hy_bool(1);
}

static HyVal hy_read_lines(HyVal p) {
    HyVal text = hy_read_file(p);
    HyVal out = hy_list();
    const char *s = text.u.s;
    size_t i = 0, start = 0;
    while (s[i]) {
        if (s[i] == '\n' || s[i] == '\r') {
            size_t n = i - start;
            char *piece = (char *)hy_alloc(n + 1);
            memcpy(piece, s + start, n); piece[n] = 0;
            hy_list_push(out, hy_str_own(piece));
            if (s[i] == '\r' && s[i + 1] == '\n') ++i;
            ++i; start = i;
        } else ++i;
    }
    if (i > start) {
        size_t n = i - start;
        char *piece = (char *)hy_alloc(n + 1);
        memcpy(piece, s + start, n); piece[n] = 0;
        hy_list_push(out, hy_str_own(piece));
    }
    return out;
}

/* os.path.join 的两参版本（与解释器一致） */
static HyVal hy_path_join(HyVal a, HyVal b) {
    const char *x = hy_need_path(a, "拼接路径 的参数");
    const char *y = hy_need_path(b, "拼接路径 的参数");
    HyBuf o; hy_buf_init(&o);
    if (y[0] == '/' || y[0] == '\\') {
        hy_buf_puts(&o, y);
    } else if (x[0] == 0) {
        hy_buf_puts(&o, y);
    } else {
        size_t xn = strlen(x);
        while (xn > 1 && (x[xn - 1] == '/' || x[xn - 1] == '\\')) --xn;   /* 末尾多余分隔符去掉 */
        char *base = (char *)hy_alloc(xn + 1);
        memcpy(base, x, xn); base[xn] = 0;
        hy_buf_puts(&o, base);
        if (xn == 0 || (base[xn - 1] != '/' && base[xn - 1] != '\\')) hy_buf_putc(&o, '/');
        hy_buf_puts(&o, y);
    }
    return hy_str_own(o.p);
}

/* 路径分隔符：/ 与 \\ 都算（Windows 上命令行传进来的路径是反斜杠，
   只认 / 会把 “示例\\a.han” 的目录算成空串，引用就找不到同目录的文件） */
static int hy_is_sep(char c) { return c == '/' || c == '\\'; }

/* os.path.dirname 的语义（兼容 Windows 反斜杠与盘符） */
static HyVal hy_path_dirname(HyVal p) {
    const char *s = hy_need_path(p, "目录 的路径");
    const char *last = NULL;
    for (const char *q = s; *q; ++q) if (hy_is_sep(*q)) last = q;
    if (!last) {
        /* 无分隔符：盘符形式 "D:" 的目录就是它自己 */
        if (s[0] && s[1] == ':' && s[2] == 0) return hy_str(s);
        return hy_str("");
    }
    size_t n = (size_t)(last - s) + 1;          /* 含分隔符 */
    int all_sep = 1;
    for (size_t i = 0; i < n; ++i) if (!hy_is_sep(s[i])) { all_sep = 0; break; }
    if (!all_sep) while (n > 0 && hy_is_sep(s[n - 1])) --n;
    char *head = (char *)hy_alloc(n + 1);
    memcpy(head, s, n); head[n] = 0;
    return hy_str_own(head);
}

/* T764：路径拆分三件。三条规则与解释器 _路径_文件名 / _b_扩展名 / _b_主干名 逐条对应：
 *   文件名：先去末尾多余分隔符（全是分隔符 ⇒ 空串），再取最后一个分隔符之后的段；
 *   扩展名：文件名里最后一个点之后；点在第 0 位（隐藏文件）或点后为空 ⇒ 空串；
 *   主干名：文件名去掉那个点及其后；没有点或点在第 0 位 ⇒ 文件名原样。 */
static const char *hy_path_base_s(HyVal p, const char *what) {
    const char *s = hy_need_path(p, what);
    size_t n = strlen(s);
    while (n > 0 && hy_is_sep(s[n - 1])) --n;
    size_t start = 0;
    for (size_t i = 0; i < n; ++i) if (hy_is_sep(s[i])) start = i + 1;
    char *out = (char *)hy_alloc(n - start + 1);
    memcpy(out, s + start, n - start);
    out[n - start] = 0;
    return out;
}

/* 路径名 的 owner 形态（hy_path_base_s 返回的是新分配的副本） */
static HyVal hy_path_base(HyVal p) {
    const char *b = hy_path_base_s(p, "路径名 的路径");
    return hy_str_own((char *)b);
}

/* 最后一个点的下标；没有点或点在第 0 位（隐藏文件 .bashrc）返回 -1。
   点是否在末尾由调用方各自判断：扩展名 要求点后非空，主干名 只要求点在开头之后。 */
static long hy_path_dot(const char *b) {
    size_t n = strlen(b);
    long dot = -1;
    for (size_t i = 0; i < n; ++i) if (b[i] == '.') dot = (long)i;
    if (dot <= 0) return -1;
    return dot;
}

static HyVal hy_path_ext(HyVal p) {
    char *b = (char *)hy_path_base_s(p, "路径扩展 的路径");
    long dot = hy_path_dot(b);
    if (dot < 0 || (size_t)dot + 1 >= strlen(b)) return hy_str("");   /* 点后为空 */
    return hy_str(b + dot + 1);
}

static HyVal hy_path_stem(HyVal p) {
    char *b = (char *)hy_path_base_s(p, "路径主干 的路径");
    long dot = hy_path_dot(b);
    if (dot < 0) return hy_str_own(b);   /* 把副本直接交出去，省一次拷贝 */
    b[dot] = 0;   /* "a." 也在这里切成 "a"：点在末尾时主干名不含那个点 */
    return hy_str_own(b);
}

static HyVal hy_script_name(void) { return hy_str(hy_script_path); }

/* ---------- JSON ---------- */
static int hy_dec_integral(hy_dec v) {
    return v.w[0] == 0 && v.w[1] == 0 && v.w[2] == 0 && (v.w[3] % 10u) == 0;
}

/* 全精度十进制文本（不按显示的 12 位截断），整数不带小数点 */
static void hy_dec_format_full(char *buf, size_t cap, hy_dec v) {
    if (hy_big_is_zero(v.w)) { snprintf(buf, cap, "0"); return; }
    char digits[130];
    int dn = 0;
    uint32_t tmp[HY_NL];
    for (int i = 0; i < HY_NL; ++i) tmp[i] = v.w[i];
    while (!hy_big_is_zero(tmp) && dn < 124)
        digits[dn++] = (char)('0' + (int)hy_big_div_small(tmp, 10));
    char out[200];
    int on = 0;
    if (v.sign < 0) out[on++] = '-';
    if (dn <= HY_SCALE) out[on++] = '0';
    else for (int i = dn - 1; i >= HY_SCALE; --i) out[on++] = digits[i];
    char frac[HY_SCALE + 1];
    for (int j = 0; j < HY_SCALE; ++j) {
        int pos = HY_SCALE - 1 - j;
        frac[j] = (pos < dn) ? digits[pos] : '0';
    }
    int flen = HY_SCALE;
    while (flen > 0 && frac[flen - 1] == '0') --flen;
    if (flen > 0) { out[on++] = '.'; memcpy(out + on, frac, (size_t)flen); on += flen; }
    out[on] = 0;
    snprintf(buf, cap, "%s", out);
}

/* ---------- T48 位运算：64 位有符号语义，与解释器逐字一致 ---------- */
static long long hy_bit_arg(HyVal v, const char *name) {
    char msg[220];
    if (v.k == HY_INT) return v.u.i;
    if (v.k == HY_DEC) {
        char buf[200];
        hy_dec d = v.u.d;
        if (!hy_dec_integral(d)) {
            snprintf(msg, sizeof msg, "%s 的操作数 需要整数，实际是 小数", name);
            hy_error(msg);
        }
        hy_dec_format_full(buf, sizeof buf, d);
        errno = 0;
        long long r = strtoll(buf, NULL, 10);
        if (errno == ERANGE) {
            snprintf(msg, sizeof msg, "%s 的操作数超出 64 位有符号整数范围", name);
            hy_error(msg);
        }
        return r;
    }
    snprintf(msg, sizeof msg, "%s 的操作数 需要整数，实际是 %s", name, hy_type_name(v));
    hy_error(msg);
    return 0;
}

static HyVal hy_band(HyVal a, HyVal b) {
    long long x = hy_bit_arg(a, "位与");
    long long y = hy_bit_arg(b, "位与");
    return hy_int(x & y);
}

static HyVal hy_bor(HyVal a, HyVal b) {
    long long x = hy_bit_arg(a, "位并");
    long long y = hy_bit_arg(b, "位并");
    return hy_int(x | y);
}

static HyVal hy_bhuo(HyVal a, HyVal b) {
    long long x = hy_bit_arg(a, "位或");
    long long y = hy_bit_arg(b, "位或");
    return hy_int(x | y);
}

static HyVal hy_bxor(HyVal a, HyVal b) {
    long long x = hy_bit_arg(a, "位异");
    long long y = hy_bit_arg(b, "位异");
    return hy_int(x ^ y);
}

static HyVal hy_bnot(HyVal a) { return hy_int(~hy_bit_arg(a, "位反")); }

static long long hy_shift_n(HyVal v, const char *name) {
    char msg[220];
    long long n = hy_bit_arg(v, name);
    if (n < 0) { snprintf(msg, sizeof msg, "移位位数不能为负，实际是 %lld", n); hy_error(msg); }
    if (n >= 64) { snprintf(msg, sizeof msg, "移位位数必须小于 64，实际是 %lld", n); hy_error(msg); }
    return n;
}

static HyVal hy_shl(HyVal a, HyVal b) {
    long long x = hy_bit_arg(a, "左移");
    long long n = hy_shift_n(b, "左移");
    __int128 r = (__int128)x << n;
    if (r > (__int128)9223372036854775807LL || r < -((__int128)9223372036854775807LL) - 1)
        hy_error("左移结果超出 64 位有符号整数范围");
    return hy_int((long long)r);
}

static HyVal hy_shr(HyVal a, HyVal b) {
    long long x = hy_bit_arg(a, "右移");
    long long n = hy_shift_n(b, "右移");
    return hy_int(x >> n);
}

/* ---------- T135 位段取 / 位段置（位 0 是最低位，宽 1..64，起+宽 <= 64） ---------- */
static unsigned long long hy_field_pos(HyVal sv, HyVal wv, const char *owner) {
    char name[80], msg[300];
    snprintf(name, sizeof name, "%s 的起", owner);
    long long st = hy_bit_arg(sv, name);
    snprintf(name, sizeof name, "%s 的宽", owner);
    long long wd = hy_bit_arg(wv, name);
    if (st < 0) { snprintf(msg, sizeof msg, "%s 的起 不能为负", owner); hy_error(msg); }
    if (st >= 64) { snprintf(msg, sizeof msg, "%s 的起 必须小于 64", owner); hy_error(msg); }
    if (wd < 1 || wd > 64) { snprintf(msg, sizeof msg, "%s 的宽 必须在 1 到 64 之间", owner); hy_error(msg); }
    if (st + wd > 64) {
        snprintf(msg, sizeof msg, "%s 的起加宽 超出 64 位（起 %lld，宽 %lld）", owner, st, wd);
        hy_error(msg);
    }
    return (unsigned long long)(st * 1000 + wd); /* 打包返回，避免两个输出参数 */
}

static HyVal hy_bitfield_get_fn(HyVal v, HyVal s, HyVal w) {
    long long x = hy_bit_arg(v, "位段取");
    unsigned long long pack = hy_field_pos(s, w, "位段取");
    unsigned long long st = pack / 1000, wd = pack % 1000;
    unsigned long long mask = wd == 64 ? ~0ULL : ((1ULL << wd) - 1ULL);
    unsigned long long r = (((unsigned long long)x) >> st) & mask;
    return hy_int((long long)r);
}

static HyVal hy_bitfield_set_fn(HyVal v, HyVal s, HyVal w, HyVal nv) {
    long long x = hy_bit_arg(v, "位段置");
    unsigned long long pack = hy_field_pos(s, w, "位段置");
    long long nn = hy_bit_arg(nv, "位段置 的新值");
    unsigned long long st = pack / 1000, wd = pack % 1000;
    unsigned long long mask = wd == 64 ? ~0ULL : ((1ULL << wd) - 1ULL);
    unsigned long long out = (((unsigned long long)x) & ~(mask << st)) | ((((unsigned long long)nn) & mask) << st);
    return hy_int((long long)out);
}

/* ---------- T879 整数取位段：取 [起, 起+宽) 后按「宽 位补码」符号扩展 ---------- */
/* 与 位段取 的区别：位段取 取完按 64 位重解释（宽 < 64 时永远非负），这里按位段自己的
   最高位（起 + 宽 - 1）判符号号：8 位 0xFF 得 -1 而不是 255；宽 = 64 时等于原值。 */
static HyVal hy_int_field_signed_fn(HyVal v, HyVal s, HyVal w) {
    long long x = hy_bit_arg(v, "整数取位段");
    unsigned long long pack = hy_field_pos(s, w, "整数取位段");
    unsigned long long st = pack / 1000, wd = pack % 1000;
    unsigned long long mask = wd == 64 ? ~0ULL : ((1ULL << wd) - 1ULL);
    unsigned long long u = (((unsigned long long)x) >> st) & mask;
    if (wd < 64 && ((u >> (wd - 1)) & 1ULL)) u |= ~mask; /* 符号扩展：高位全补 1 */
    return hy_int((long long)u);
}

/* ---------- T883 整数置位段：位替换同 位段置，但新值必须落在「宽 位补码」范围内 ---------- */
static HyVal hy_int_field_signed_set_fn(HyVal v, HyVal s, HyVal w, HyVal nv) {
    long long x = hy_bit_arg(v, "整数置位段");
    unsigned long long pack = hy_field_pos(s, w, "整数置位段");
    long long nn = hy_bit_arg(nv, "整数置位段 的新值");
    unsigned long long st = pack / 1000, wd = pack % 1000;
    unsigned long long mask = wd == 64 ? ~0ULL : ((1ULL << wd) - 1ULL);
    if (wd < 64) {
        long long lo = -(1LL << (wd - 1));
        long long hi = (1LL << (wd - 1)) - 1;
        if (nn < lo || nn > hi) {
            char msg[300];
            snprintf(msg, sizeof msg,
                     "整数置位段 的新值 超出 %llu 位补码范围（新值 %lld，范围 %lld..%lld）",
                     wd, nn, lo, hi);
            hy_error(msg);
        }
    }
    unsigned long long out = (((unsigned long long)x) & ~(mask << st)) | ((((unsigned long long)nn) & mask) << st);
    return hy_int((long long)out);
}

/* ---------- T886 整数位段交换：甲、乙 的同一个位段 [起, 起+宽) 互换，其余位各自保留 ---------- */
/* 纯位搬运：不做符号扩展、不做范围校验；宽 = 64 时等于把两个值整体对调。位段按位置对齐。
   恒等式：位段取(整数位段交换(a,b,起,宽)[0], 起, 宽) == 位段取(b, 起, 宽)。 */
static HyVal hy_int_field_swap_fn(HyVal av, HyVal bv, HyVal s, HyVal w) {
    long long a = hy_bit_arg(av, "整数位段交换 的甲");
    long long b = hy_bit_arg(bv, "整数位段交换 的乙");
    unsigned long long pack = hy_field_pos(s, w, "整数位段交换");
    unsigned long long st = pack / 1000, wd = pack % 1000;
    unsigned long long mask = wd == 64 ? ~0ULL : ((1ULL << wd) - 1ULL);
    unsigned long long ua = (unsigned long long)a, ub = (unsigned long long)b;
    HyVal out = hy_list();
    /* 取「同一位置」的位段（右移 st 再取 宽 位），不是低位：否则 起 > 0 时交换两次回不到原值 */
    hy_list_push(out, hy_int((long long)((ua & ~(mask << st)) | (((ub >> st) & mask) << st))));
    hy_list_push(out, hy_int((long long)((ub & ~(mask << st)) | (((ua >> st) & mask) << st))));
    return out;
}

/* ---------- T916 整数位段交换段：甲 的 [起甲, 起甲+宽) 与 乙 的 [起乙, 起乙+宽) 互换 ---------- */
/* 与 T886 的区别：那里两段必须同位置，这里允许 起甲 ≠ 起乙。纯位搬运，不做符号扩展。
   恒等式：位段取(整数位段交换段(a,b,起甲,起乙,宽)[0], 起甲, 宽) == 位段取(b, 起乙, 宽)。 */
static HyVal hy_int_field_swap_seg_fn(HyVal av, HyVal bv, HyVal sa, HyVal sb, HyVal w) {
    long long a = hy_bit_arg(av, "整数位段交换段 的甲");
    long long b = hy_bit_arg(bv, "整数位段交换段 的乙");
    unsigned long long pack = hy_field_pos(sa, w, "整数位段交换段");
    unsigned long long st = pack / 1000, wd = pack % 1000;
    long long bst = hy_bit_arg(sb, "整数位段交换段 的乙起");
    char msg[300];
    if (bst < 0) hy_error("整数位段交换段 的乙起 不能为负");
    if (bst >= 64) hy_error("整数位段交换段 的乙起 必须小于 64");
    if ((unsigned long long)bst + wd > 64ULL) {
        snprintf(msg, sizeof msg, "整数位段交换段 的乙起加宽 超出 64 位（乙起 %lld，宽 %llu）", bst, wd);
        hy_error(msg);
    }
    unsigned long long mask = wd == 64 ? ~0ULL : ((1ULL << wd) - 1ULL);
    unsigned long long ua = (unsigned long long)a, ub = (unsigned long long)b;
    unsigned long long bs = (unsigned long long)bst;
    unsigned long long seg_a = (ua >> st) & mask;
    unsigned long long seg_b = (ub >> bs) & mask;
    HyVal out = hy_list();
    hy_list_push(out, hy_int((long long)((ua & ~(mask << st)) | (seg_b << st))));
    hy_list_push(out, hy_int((long long)((ub & ~(mask << bs)) | (seg_a << bs))));
    return out;
}

/* ---------- T920 整数位段搬移：甲 的 [起甲, 起甲+宽) 搬到 乙 的 [起乙, 起乙+宽)，源段清零 ---------- */
/* 与 T916 的唯一差别：乙 的原段被覆盖（不是被搬回去）。纯位搬运，不做符号扩展。
   恒等式：位段取(结果[0], 起甲, 宽) == 0、位段取(结果[1], 起乙, 宽) == 位段取(甲, 起甲, 宽)。 */
static HyVal hy_int_field_move_seg_fn(HyVal av, HyVal bv, HyVal sa, HyVal sb, HyVal w) {
    long long a = hy_bit_arg(av, "整数位段搬移 的甲");
    long long b = hy_bit_arg(bv, "整数位段搬移 的乙");
    unsigned long long pack = hy_field_pos(sa, w, "整数位段搬移");
    unsigned long long st = pack / 1000, wd = pack % 1000;
    long long bst = hy_bit_arg(sb, "整数位段搬移 的乙起");
    char msg[300];
    if (bst < 0) hy_error("整数位段搬移 的乙起 不能为负");
    if (bst >= 64) hy_error("整数位段搬移 的乙起 必须小于 64");
    if ((unsigned long long)bst + wd > 64ULL) {
        snprintf(msg, sizeof msg, "整数位段搬移 的乙起加宽 超出 64 位（乙起 %lld，宽 %llu）", bst, wd);
        hy_error(msg);
    }
    unsigned long long mask = wd == 64 ? ~0ULL : ((1ULL << wd) - 1ULL);
    unsigned long long ua = (unsigned long long)a, ub = (unsigned long long)b;
    unsigned long long bs = (unsigned long long)bst;
    unsigned long long seg_a = (ua >> st) & mask;
    HyVal out = hy_list();
    hy_list_push(out, hy_int((long long)(ua & ~(mask << st))));
    hy_list_push(out, hy_int((long long)((ub & ~(mask << bs)) | (seg_a << bs))));
    return out;
}

/* T923：把 甲 的位段 [起甲, 起甲+宽) 拷到 乙 的 [起乙, 起乙+宽)，甲 原样不动（无损复制） */
static HyVal hy_int_field_copy_seg_fn(HyVal av, HyVal bv, HyVal sa, HyVal sb, HyVal w) {
    long long a = hy_bit_arg(av, "整数位段拷贝 的甲");
    long long b = hy_bit_arg(bv, "整数位段拷贝 的乙");
    unsigned long long pack = hy_field_pos(sa, w, "整数位段拷贝");
    unsigned long long st = pack / 1000, wd = pack % 1000;
    long long bst = hy_bit_arg(sb, "整数位段拷贝 的乙起");
    char msg[300];
    if (bst < 0) hy_error("整数位段拷贝 的乙起 不能为负");
    if (bst >= 64) hy_error("整数位段拷贝 的乙起 必须小于 64");
    if ((unsigned long long)bst + wd > 64ULL) {
        snprintf(msg, sizeof msg, "整数位段拷贝 的乙起加宽 超出 64 位（乙起 %lld，宽 %llu）", bst, wd);
        hy_error(msg);
    }
    unsigned long long mask = wd == 64 ? ~0ULL : ((1ULL << wd) - 1ULL);
    unsigned long long ua = (unsigned long long)a, ub = (unsigned long long)b;
    unsigned long long bs = (unsigned long long)bst;
    unsigned long long seg_a = (ua >> st) & mask;
    HyVal out = hy_list();
    hy_list_push(out, hy_int((long long)ua));
    hy_list_push(out, hy_int((long long)((ub & ~(mask << bs)) | (seg_a << bs))));
    return out;
}

/* T924：先按 T923 把 甲 的段拷到 乙，再把 乙 的原段写到 甲 的 [回填起, 回填起+宽)；
   回填起 == 起甲 时等于 整数位段交换段，跑两次回原值 */
static HyVal hy_int_field_copy_back_seg_fn(HyVal av, HyVal bv, HyVal sa, HyVal sb, HyVal w, HyVal back) {
    long long a = hy_bit_arg(av, "整数位段拷贝回填 的甲");
    long long b = hy_bit_arg(bv, "整数位段拷贝回填 的乙");
    unsigned long long pack = hy_field_pos(sa, w, "整数位段拷贝回填");
    unsigned long long st = pack / 1000, wd = pack % 1000;
    long long bst = hy_bit_arg(sb, "整数位段拷贝回填 的乙起");
    char msg[300];
    if (bst < 0) hy_error("整数位段拷贝回填 的乙起 不能为负");
    if (bst >= 64) hy_error("整数位段拷贝回填 的乙起 必须小于 64");
    if ((unsigned long long)bst + wd > 64ULL) {
        snprintf(msg, sizeof msg, "整数位段拷贝回填 的乙起加宽 超出 64 位（乙起 %lld，宽 %llu）", bst, wd);
        hy_error(msg);
    }
    long long bck = hy_bit_arg(back, "整数位段拷贝回填 的回填起");
    if (bck < 0) hy_error("整数位段拷贝回填 的回填起 不能为负");
    if (bck >= 64) hy_error("整数位段拷贝回填 的回填起 必须小于 64");
    if ((unsigned long long)bck + wd > 64ULL) {
        snprintf(msg, sizeof msg, "整数位段拷贝回填 的回填起加宽 超出 64 位（回填起 %lld，宽 %llu）", bck, wd);
        hy_error(msg);
    }
    unsigned long long mask = wd == 64 ? ~0ULL : ((1ULL << wd) - 1ULL);
    unsigned long long ua = (unsigned long long)a, ub = (unsigned long long)b;
    unsigned long long bs = (unsigned long long)bst, bk = (unsigned long long)bck;
    unsigned long long seg_a = (ua >> st) & mask;
    unsigned long long seg_b = (ub >> bs) & mask;
    HyVal out = hy_list();
    hy_list_push(out, hy_int((long long)((ua & ~(mask << bk)) | (seg_b << bk))));
    hy_list_push(out, hy_int((long long)((ub & ~(mask << bs)) | (seg_a << bs))));
    return out;
}

/* T942：按掩码合并的范围三口径掩码版 —— 区间 [起, 起+宽) 与显式掩码求交，掩码第 p 位对应字段第 p 位。
   区间内且掩码点名的位取 甲 op 乙，其余清 0，[0, 起甲) 保留甲；口径 0 或 / 1 与 / 2 异。 */
/* T944：T942 的口径表扩到 5 种 —— 口径 3 同或（位相等为 1）、4 与非（~(甲 & 乙)）。区间 ∩ 掩码两条约束不变。 */
static HyVal hy_int_field_mask_merge_range5w_fn(HyVal av, HyVal bv, HyVal sav, HyVal sbv, HyVal stv, HyVal wv, HyVal mv, HyVal kv, HyVal ov) {
    long long a = hy_bit_arg(av, "整数位段按掩码合并范围五口径域外 的甲");
    long long b = hy_bit_arg(bv, "整数位段按掩码合并范围五口径域外 的乙");
    long long sa = hy_bit_arg(sav, "整数位段按掩码合并范围五口径域外 的起甲");
    long long sb = hy_bit_arg(sbv, "整数位段按掩码合并范围五口径域外 的起乙");
    long long st = hy_bit_arg(stv, "整数位段按掩码合并范围五口径域外 的起");
    long long w2 = hy_bit_arg(wv, "整数位段按掩码合并范围五口径域外 的宽");
    long long m = hy_bit_arg(mv, "整数位段按掩码合并范围五口径域外 的掩码");
    long long k = hy_bit_arg(kv, "整数位段按掩码合并范围五口径域外 的口径");
    long long o = hy_bit_arg(ov, "整数位段按掩码合并范围五口径域外 的域外位");
    char msg[300];
    if (sa < 0) hy_error("整数位段按掩码合并范围五口径域外 的起甲 不能为负");
    if (sa >= 64) hy_error("整数位段按掩码合并范围五口径域外 的起甲 必须小于 64");
    if (sb < 0) hy_error("整数位段按掩码合并范围五口径域外 的起乙 不能为负");
    if (sb >= 64) hy_error("整数位段按掩码合并范围五口径域外 的起乙 必须小于 64");
    unsigned long long wf = 64ULL - (unsigned long long)sa;
    if ((unsigned long long)sb + wf > 64ULL) hy_error("整数位段按掩码合并范围五口径域外 的起乙加宽 超出 64 位");
    if (m < 0) hy_error("整数位段按掩码合并范围五口径域外 的掩码 不能为负");
    unsigned long long um = (unsigned long long)m;
    if (wf < 64ULL && (um >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围五口径域外 的掩码 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (st < 0) hy_error("整数位段按掩码合并范围五口径域外 的起 不能为负");
    if (w2 < 0) hy_error("整数位段按掩码合并范围五口径域外 的宽 不能为负");
    if ((unsigned long long)st > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围五口径域外 的起 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if ((unsigned long long)st + (unsigned long long)w2 > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围五口径域外 的起加宽 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (k < 0 || k > 4) hy_error("整数位段按掩码合并范围五口径域外 的口径 只能是 0、1、2、3、4");
    if (o < 0 || o > 1) hy_error("整数位段按掩码合并范围五口径域外 的域外位 只能是 0 或 1");
    unsigned long long ua = (unsigned long long)a, ub = (unsigned long long)b;
    unsigned long long low = 0ULL;
    if (sa > 0) low = ua & ((1ULL << (unsigned long long)sa) - 1ULL);
    unsigned long long x = ua >> (unsigned long long)sa;
    unsigned long long y = ub >> (unsigned long long)sb;
    unsigned long long z;
    if (k == 0) z = x | y;
    else if (k == 1) z = x & y;
    else if (k == 2) z = x ^ y;
    else if (k == 3) z = ~(x ^ y);
    else z = ~(x & y);
    unsigned long long rm = 0ULL;
    if (w2 > 0) {
        unsigned long long lim = w2 >= 64 ? ~0ULL : ((1ULL << (unsigned long long)w2) - 1ULL);
        rm = lim << (unsigned long long)st;
    }
    unsigned long long live = rm & um;
    z &= live;
    if (o == 1) {
        unsigned long long fm = wf >= 64ULL ? ~0ULL : ((1ULL << wf) - 1ULL);
        z |= (fm & ~live);
    }
    return hy_int((long long)(low | (z << (unsigned long long)sa)));
}

/* T948：T946 的单个域外位扩成按字段偏移分段的两值 —— o = p - 起，o < 分段 用 域外位甲，o >= 分段 用 域外位乙。
   域内（域 ∩ 掩码）仍按口径合并，[0, 起甲) 保留甲；域外位甲 == 域外位乙 == o 时与 T946 逐位相同。 */
static HyVal hy_int_field_mask_merge_range5s_fn(HyVal av, HyVal bv, HyVal sav, HyVal sbv, HyVal stv, HyVal wv, HyVal mv, HyVal kv, HyVal sv, HyVal oav, HyVal obv) {
    long long a = hy_bit_arg(av, "整数位段按掩码合并范围分段域外 的甲");
    long long b = hy_bit_arg(bv, "整数位段按掩码合并范围分段域外 的乙");
    long long sa = hy_bit_arg(sav, "整数位段按掩码合并范围分段域外 的起甲");
    long long sb = hy_bit_arg(sbv, "整数位段按掩码合并范围分段域外 的起乙");
    long long st = hy_bit_arg(stv, "整数位段按掩码合并范围分段域外 的起");
    long long w2 = hy_bit_arg(wv, "整数位段按掩码合并范围分段域外 的宽");
    long long m = hy_bit_arg(mv, "整数位段按掩码合并范围分段域外 的掩码");
    long long k = hy_bit_arg(kv, "整数位段按掩码合并范围分段域外 的口径");
    long long sp = hy_bit_arg(sv, "整数位段按掩码合并范围分段域外 的分段");
    long long oa = hy_bit_arg(oav, "整数位段按掩码合并范围分段域外 的域外位甲");
    long long ob = hy_bit_arg(obv, "整数位段按掩码合并范围分段域外 的域外位乙");
    char msg[300];
    if (sa < 0) hy_error("整数位段按掩码合并范围分段域外 的起甲 不能为负");
    if (sa >= 64) hy_error("整数位段按掩码合并范围分段域外 的起甲 必须小于 64");
    if (sb < 0) hy_error("整数位段按掩码合并范围分段域外 的起乙 不能为负");
    if (sb >= 64) hy_error("整数位段按掩码合并范围分段域外 的起乙 必须小于 64");
    unsigned long long wf = 64ULL - (unsigned long long)sa;
    if ((unsigned long long)sb + wf > 64ULL) hy_error("整数位段按掩码合并范围分段域外 的起乙加宽 超出 64 位");
    if (m < 0) hy_error("整数位段按掩码合并范围分段域外 的掩码 不能为负");
    unsigned long long um = (unsigned long long)m;
    if (wf < 64ULL && (um >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围分段域外 的掩码 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (st < 0) hy_error("整数位段按掩码合并范围分段域外 的起 不能为负");
    if (w2 < 0) hy_error("整数位段按掩码合并范围分段域外 的宽 不能为负");
    if ((unsigned long long)st > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围分段域外 的起 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if ((unsigned long long)st + (unsigned long long)w2 > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围分段域外 的起加宽 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (k < 0 || k > 4) hy_error("整数位段按掩码合并范围分段域外 的口径 只能是 0、1、2、3、4");
    if (sp < 0) hy_error("整数位段按掩码合并范围分段域外 的分段 不能为负");
    if (sp > w2) hy_error("整数位段按掩码合并范围分段域外 的分段 不能大于 宽");
    if (oa < 0 || oa > 1) hy_error("整数位段按掩码合并范围分段域外 的域外位甲 只能是 0 或 1");
    if (ob < 0 || ob > 1) hy_error("整数位段按掩码合并范围分段域外 的域外位乙 只能是 0 或 1");
    unsigned long long ua = (unsigned long long)a, ub = (unsigned long long)b;
    unsigned long long low = 0ULL;
    if (sa > 0) low = ua & ((1ULL << (unsigned long long)sa) - 1ULL);
    unsigned long long x = ua >> (unsigned long long)sa;
    unsigned long long y = ub >> (unsigned long long)sb;
    unsigned long long z;
    if (k == 0) z = x | y;
    else if (k == 1) z = x & y;
    else if (k == 2) z = x ^ y;
    else if (k == 3) z = ~(x ^ y);
    else z = ~(x & y);
    unsigned long long rm = 0ULL;
    if (w2 > 0) {
        unsigned long long lim = w2 >= 64 ? ~0ULL : ((1ULL << (unsigned long long)w2) - 1ULL);
        rm = lim << (unsigned long long)st;
    }
    unsigned long long live = rm & um;
    z &= live;
    /* 域外 = 整个窗口 [0, wf) 里除有效位以外的位（与 T946 的 全 & ~有效 同口径）；
       以窗口位号 起 + 分段 为界：界以下填 域外位甲，界及以上填 域外位乙。 */
    unsigned long long full = wf >= 64ULL ? ~0ULL : ((1ULL << wf) - 1ULL);
    unsigned long long idle = full & ~live;
    unsigned long long boundary = (unsigned long long)st + (unsigned long long)sp;
    unsigned long long seglow = boundary >= 64ULL ? ~0ULL : ((1ULL << boundary) - 1ULL);
    if (oa == 1) z |= (idle & seglow);
    if (ob == 1) z |= (idle & ~seglow);
    return hy_int((long long)(low | (z << (unsigned long long)sa)));
}

static HyVal hy_int_field_mask_merge_mapi_fn(HyVal av, HyVal bv, HyVal sav, HyVal sbv, HyVal stv, HyVal wv, HyVal mv, HyVal kv, HyVal bmv) {
    long long a = hy_bit_arg(av, "整数位段按掩码合并范围域外位图 的甲");
    long long b = hy_bit_arg(bv, "整数位段按掩码合并范围域外位图 的乙");
    long long sa = hy_bit_arg(sav, "整数位段按掩码合并范围域外位图 的起甲");
    long long sb = hy_bit_arg(sbv, "整数位段按掩码合并范围域外位图 的起乙");
    long long st = hy_bit_arg(stv, "整数位段按掩码合并范围域外位图 的起");
    long long w2 = hy_bit_arg(wv, "整数位段按掩码合并范围域外位图 的宽");
    long long m = hy_bit_arg(mv, "整数位段按掩码合并范围域外位图 的掩码");
    long long k = hy_bit_arg(kv, "整数位段按掩码合并范围域外位图 的口径");
    long long bm = hy_bit_arg(bmv, "整数位段按掩码合并范围域外位图 的位图");
    char msg[300];
    if (sa < 0) hy_error("整数位段按掩码合并范围域外位图 的起甲 不能为负");
    if (sa >= 64) hy_error("整数位段按掩码合并范围域外位图 的起甲 必须小于 64");
    if (sb < 0) hy_error("整数位段按掩码合并范围域外位图 的起乙 不能为负");
    if (sb >= 64) hy_error("整数位段按掩码合并范围域外位图 的起乙 必须小于 64");
    unsigned long long wf = 64ULL - (unsigned long long)sa;
    if ((unsigned long long)sb + wf > 64ULL) hy_error("整数位段按掩码合并范围域外位图 的起乙加宽 超出 64 位");
    if (m < 0) hy_error("整数位段按掩码合并范围域外位图 的掩码 不能为负");
    unsigned long long um = (unsigned long long)m;
    if (wf < 64ULL && (um >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围域外位图 的掩码 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (st < 0) hy_error("整数位段按掩码合并范围域外位图 的起 不能为负");
    if (w2 < 0) hy_error("整数位段按掩码合并范围域外位图 的宽 不能为负");
    if ((unsigned long long)st > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围域外位图 的起 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if ((unsigned long long)st + (unsigned long long)w2 > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围域外位图 的起加宽 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (k < 0 || k > 4) hy_error("整数位段按掩码合并范围域外位图 的口径 只能是 0、1、2、3、4");
    if (bm < 0) hy_error("整数位段按掩码合并范围域外位图 的位图 不能为负");
    unsigned long long ubm = (unsigned long long)bm;
    if (wf < 64ULL && (ubm >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围域外位图 的位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    unsigned long long ua = (unsigned long long)a, ub = (unsigned long long)b;
    unsigned long long low = 0ULL;
    if (sa > 0) low = ua & ((1ULL << (unsigned long long)sa) - 1ULL);
    unsigned long long x = ua >> (unsigned long long)sa;
    unsigned long long y = ub >> (unsigned long long)sb;
    unsigned long long z;
    if (k == 0) z = x | y;
    else if (k == 1) z = x & y;
    else if (k == 2) z = x ^ y;
    else if (k == 3) z = ~(x ^ y);
    else z = ~(x & y);
    unsigned long long rm = 0ULL;
    if (w2 > 0) {
        unsigned long long lim = w2 >= 64 ? ~0ULL : ((1ULL << (unsigned long long)w2) - 1ULL);
        rm = lim << (unsigned long long)st;
    }
    unsigned long long live = rm & um;
    z &= live;
    /* 域外逐位由 位图 指定：窗口位号 p 若不是有效位，就取 位图 第 p 位（T950 的三段是该式的特例）。 */
    unsigned long long full = wf >= 64ULL ? ~0ULL : ((1ULL << wf) - 1ULL);
    unsigned long long idle = full & ~live;
    z |= (idle & ubm & full);
    return hy_int((long long)(low | (z << (unsigned long long)sa)));
}

static HyVal hy_int_field_mask_merge_mapd_fn(HyVal av, HyVal bv, HyVal sav, HyVal sbv, HyVal stv, HyVal wv, HyVal mv, HyVal kv, HyVal omv, HyVal imv) {
    long long a = hy_bit_arg(av, "整数位段按掩码合并范围双位图 的甲");
    long long b = hy_bit_arg(bv, "整数位段按掩码合并范围双位图 的乙");
    long long sa = hy_bit_arg(sav, "整数位段按掩码合并范围双位图 的起甲");
    long long sb = hy_bit_arg(sbv, "整数位段按掩码合并范围双位图 的起乙");
    long long st = hy_bit_arg(stv, "整数位段按掩码合并范围双位图 的起");
    long long w2 = hy_bit_arg(wv, "整数位段按掩码合并范围双位图 的宽");
    long long m = hy_bit_arg(mv, "整数位段按掩码合并范围双位图 的掩码");
    long long k = hy_bit_arg(kv, "整数位段按掩码合并范围双位图 的口径");
    long long om = hy_bit_arg(omv, "整数位段按掩码合并范围双位图 的域外位图");
    long long im = hy_bit_arg(imv, "整数位段按掩码合并范围双位图 的域内位图");
    char msg[300];
    if (sa < 0) hy_error("整数位段按掩码合并范围双位图 的起甲 不能为负");
    if (sa >= 64) hy_error("整数位段按掩码合并范围双位图 的起甲 必须小于 64");
    if (sb < 0) hy_error("整数位段按掩码合并范围双位图 的起乙 不能为负");
    if (sb >= 64) hy_error("整数位段按掩码合并范围双位图 的起乙 必须小于 64");
    unsigned long long wf = 64ULL - (unsigned long long)sa;
    if ((unsigned long long)sb + wf > 64ULL) hy_error("整数位段按掩码合并范围双位图 的起乙加宽 超出 64 位");
    if (m < 0) hy_error("整数位段按掩码合并范围双位图 的掩码 不能为负");
    unsigned long long um = (unsigned long long)m;
    if (wf < 64ULL && (um >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围双位图 的掩码 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (st < 0) hy_error("整数位段按掩码合并范围双位图 的起 不能为负");
    if (w2 < 0) hy_error("整数位段按掩码合并范围双位图 的宽 不能为负");
    if ((unsigned long long)st > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围双位图 的起 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if ((unsigned long long)st + (unsigned long long)w2 > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围双位图 的起加宽 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (k < 0 || k > 4) hy_error("整数位段按掩码合并范围双位图 的口径 只能是 0、1、2、3、4");
    if (om < 0) hy_error("整数位段按掩码合并范围双位图 的域外位图 不能为负");
    unsigned long long uom = (unsigned long long)om;
    if (wf < 64ULL && (uom >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围双位图 的域外位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (im < 0) hy_error("整数位段按掩码合并范围双位图 的域内位图 不能为负");
    unsigned long long uim = (unsigned long long)im;
    if (wf < 64ULL && (uim >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围双位图 的域内位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    unsigned long long ua = (unsigned long long)a, ub = (unsigned long long)b;
    unsigned long long low = 0ULL;
    if (sa > 0) low = ua & ((1ULL << (unsigned long long)sa) - 1ULL);
    unsigned long long x = ua >> (unsigned long long)sa;
    unsigned long long y = ub >> (unsigned long long)sb;
    unsigned long long z;
    if (k == 0) z = x | y;
    else if (k == 1) z = x & y;
    else if (k == 2) z = x ^ y;
    else if (k == 3) z = ~(x ^ y);
    else z = ~(x & y);
    unsigned long long rm = 0ULL;
    if (w2 > 0) {
        unsigned long long lim = w2 >= 64 ? ~0ULL : ((1ULL << (unsigned long long)w2) - 1ULL);
        rm = lim << (unsigned long long)st;
    }
    unsigned long long live = rm & um;
    /* 有效位逐位选：域内位图 为 1 取 op，为 0 保留甲原位；闲位整片由 域外位图 给（T954）。 */
    z = (z & live & uim) | (x & live & ~uim);
    unsigned long long full = wf >= 64ULL ? ~0ULL : ((1ULL << wf) - 1ULL);
    unsigned long long idle = full & ~live;
    z |= (idle & uom & full);
    return hy_int((long long)(low | (z << (unsigned long long)sa)));
}

static HyVal hy_int_field_mask_merge_maptx_fn(HyVal av, HyVal bv, HyVal sav, HyVal sbv, HyVal stv, HyVal wv, HyVal mv, HyVal kv, HyVal omv, HyVal onmv, HyVal imv, HyVal nv) {
    long long a = hy_bit_arg(av, "整数位段按掩码合并范围三态域外位图 的甲");
    long long b = hy_bit_arg(bv, "整数位段按掩码合并范围三态域外位图 的乙");
    long long sa = hy_bit_arg(sav, "整数位段按掩码合并范围三态域外位图 的起甲");
    long long sb = hy_bit_arg(sbv, "整数位段按掩码合并范围三态域外位图 的起乙");
    long long st = hy_bit_arg(stv, "整数位段按掩码合并范围三态域外位图 的起");
    long long w2 = hy_bit_arg(wv, "整数位段按掩码合并范围三态域外位图 的宽");
    long long m = hy_bit_arg(mv, "整数位段按掩码合并范围三态域外位图 的掩码");
    long long k = hy_bit_arg(kv, "整数位段按掩码合并范围三态域外位图 的口径");
    long long om = hy_bit_arg(omv, "整数位段按掩码合并范围三态域外位图 的域外位图");
    long long onm = hy_bit_arg(onmv, "整数位段按掩码合并范围三态域外位图 的域外取反位图");
    long long im = hy_bit_arg(imv, "整数位段按掩码合并范围三态域外位图 的域内位图");
    long long nm = hy_bit_arg(nv, "整数位段按掩码合并范围三态域外位图 的取反位图");
    char msg[300];
    if (sa < 0) hy_error("整数位段按掩码合并范围三态域外位图 的起甲 不能为负");
    if (sa >= 64) hy_error("整数位段按掩码合并范围三态域外位图 的起甲 必须小于 64");
    if (sb < 0) hy_error("整数位段按掩码合并范围三态域外位图 的起乙 不能为负");
    if (sb >= 64) hy_error("整数位段按掩码合并范围三态域外位图 的起乙 必须小于 64");
    unsigned long long wf = 64ULL - (unsigned long long)sa;
    if ((unsigned long long)sb + wf > 64ULL) hy_error("整数位段按掩码合并范围三态域外位图 的起乙加宽 超出 64 位");
    if (m < 0) hy_error("整数位段按掩码合并范围三态域外位图 的掩码 不能为负");
    unsigned long long um = (unsigned long long)m;
    if (wf < 64ULL && (um >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外位图 的掩码 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (st < 0) hy_error("整数位段按掩码合并范围三态域外位图 的起 不能为负");
    if (w2 < 0) hy_error("整数位段按掩码合并范围三态域外位图 的宽 不能为负");
    if ((unsigned long long)st > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外位图 的起 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if ((unsigned long long)st + (unsigned long long)w2 > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外位图 的起加宽 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (k < 0 || k > 4) hy_error("整数位段按掩码合并范围三态域外位图 的口径 只能是 0、1、2、3、4");
    if (om < 0) hy_error("整数位段按掩码合并范围三态域外位图 的域外位图 不能为负");
    unsigned long long uom = (unsigned long long)om;
    if (wf < 64ULL && (uom >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外位图 的域外位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (onm < 0) hy_error("整数位段按掩码合并范围三态域外位图 的域外取反位图 不能为负");
    unsigned long long uonm = (unsigned long long)onm;
    if (wf < 64ULL && (uonm >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外位图 的域外取反位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (im < 0) hy_error("整数位段按掩码合并范围三态域外位图 的域内位图 不能为负");
    unsigned long long uim = (unsigned long long)im;
    if (wf < 64ULL && (uim >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外位图 的域内位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (nm < 0) hy_error("整数位段按掩码合并范围三态域外位图 的取反位图 不能为负");
    unsigned long long unm = (unsigned long long)nm;
    if (wf < 64ULL && (unm >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外位图 的取反位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    unsigned long long ua = (unsigned long long)a, ub = (unsigned long long)b;
    unsigned long long low = 0ULL;
    if (sa > 0) low = ua & ((1ULL << (unsigned long long)sa) - 1ULL);
    unsigned long long x = ua >> (unsigned long long)sa;
    unsigned long long y = ub >> (unsigned long long)sb;
    unsigned long long z;
    if (k == 0) z = x | y;
    else if (k == 1) z = x & y;
    else if (k == 2) z = x ^ y;
    else if (k == 3) z = ~(x ^ y);
    else z = ~(x & y);
    unsigned long long rm = 0ULL;
    if (w2 > 0) {
        unsigned long long lim = w2 >= 64 ? ~0ULL : ((1ULL << (unsigned long long)w2) - 1ULL);
        rm = lim << (unsigned long long)st;
    }
    unsigned long long live = rm & um;
    unsigned long long full = wf >= 64ULL ? ~0ULL : ((1ULL << wf) - 1ULL);
    unsigned long long idle = full & ~live;
    /* 有效位三态（T956）：域内位图 0 保留甲、1 取 op；其中 取反位图 为 1 的位取 op 的补。 */
    unsigned long long sel = live & uim;
    unsigned long long inv = sel & unm;
    /* 闲位三态（T958）：域外位图 0 保留甲、1 置 1；其中 域外取反位图 为 1 的位清 0。 */
    unsigned long long isel = idle & uom;
    unsigned long long iinv = isel & uonm;
    z = (z & sel & ~inv) | (~z & inv) | (x & live & ~uim);
    z = (z | (x & idle & ~uom) | (isel & ~iinv)) & ~iinv;
    return hy_int((long long)(low | (z << (unsigned long long)sa)));
}

/* T960：T958 + 镜像方向标志（第 13 参）：镜像=1 时乙窗口内位序反转；镜像=0 与 T958 逐位一致。 */
static HyVal hy_int_field_mask_merge_maptxm_fn(HyVal av, HyVal bv, HyVal sav, HyVal sbv, HyVal stv, HyVal wv, HyVal mv, HyVal kv, HyVal omv, HyVal onmv, HyVal imv, HyVal nv, HyVal mrv) {
    long long a = hy_bit_arg(av, "整数位段按掩码合并范围三态域外镜像 的甲");
    long long b = hy_bit_arg(bv, "整数位段按掩码合并范围三态域外镜像 的乙");
    long long sa = hy_bit_arg(sav, "整数位段按掩码合并范围三态域外镜像 的起甲");
    long long sb = hy_bit_arg(sbv, "整数位段按掩码合并范围三态域外镜像 的起乙");
    long long st = hy_bit_arg(stv, "整数位段按掩码合并范围三态域外镜像 的起");
    long long w2 = hy_bit_arg(wv, "整数位段按掩码合并范围三态域外镜像 的宽");
    long long m = hy_bit_arg(mv, "整数位段按掩码合并范围三态域外镜像 的掩码");
    long long k = hy_bit_arg(kv, "整数位段按掩码合并范围三态域外镜像 的口径");
    long long om = hy_bit_arg(omv, "整数位段按掩码合并范围三态域外镜像 的域外位图");
    long long onm = hy_bit_arg(onmv, "整数位段按掩码合并范围三态域外镜像 的域外取反位图");
    long long im = hy_bit_arg(imv, "整数位段按掩码合并范围三态域外镜像 的域内位图");
    long long nm = hy_bit_arg(nv, "整数位段按掩码合并范围三态域外镜像 的取反位图");
    long long mir = hy_bit_arg(mrv, "整数位段按掩码合并范围三态域外镜像 的镜像");
    char msg[300];
    if (sa < 0) hy_error("整数位段按掩码合并范围三态域外镜像 的起甲 不能为负");
    if (sa >= 64) hy_error("整数位段按掩码合并范围三态域外镜像 的起甲 必须小于 64");
    if (sb < 0) hy_error("整数位段按掩码合并范围三态域外镜像 的起乙 不能为负");
    if (sb >= 64) hy_error("整数位段按掩码合并范围三态域外镜像 的起乙 必须小于 64");
    unsigned long long wf = 64ULL - (unsigned long long)sa;
    if ((unsigned long long)sb + wf > 64ULL) hy_error("整数位段按掩码合并范围三态域外镜像 的起乙加宽 超出 64 位");
    if (m < 0) hy_error("整数位段按掩码合并范围三态域外镜像 的掩码 不能为负");
    unsigned long long um = (unsigned long long)m;
    if (wf < 64ULL && (um >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外镜像 的掩码 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (st < 0) hy_error("整数位段按掩码合并范围三态域外镜像 的起 不能为负");
    if (w2 < 0) hy_error("整数位段按掩码合并范围三态域外镜像 的宽 不能为负");
    if ((unsigned long long)st > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外镜像 的起 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if ((unsigned long long)st + (unsigned long long)w2 > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外镜像 的起加宽 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (k < 0 || k > 4) hy_error("整数位段按掩码合并范围三态域外镜像 的口径 只能是 0、1、2、3、4");
    if (om < 0) hy_error("整数位段按掩码合并范围三态域外镜像 的域外位图 不能为负");
    unsigned long long uom = (unsigned long long)om;
    if (wf < 64ULL && (uom >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外镜像 的域外位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (onm < 0) hy_error("整数位段按掩码合并范围三态域外镜像 的域外取反位图 不能为负");
    unsigned long long uonm = (unsigned long long)onm;
    if (wf < 64ULL && (uonm >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外镜像 的域外取反位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (im < 0) hy_error("整数位段按掩码合并范围三态域外镜像 的域内位图 不能为负");
    unsigned long long uim = (unsigned long long)im;
    if (wf < 64ULL && (uim >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外镜像 的域内位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (nm < 0) hy_error("整数位段按掩码合并范围三态域外镜像 的取反位图 不能为负");
    unsigned long long unm = (unsigned long long)nm;
    if (wf < 64ULL && (unm >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外镜像 的取反位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (mir != 0 && mir != 1) hy_error("整数位段按掩码合并范围三态域外镜像 的镜像 只能是 0 或 1");
    unsigned long long ua = (unsigned long long)a, ub = (unsigned long long)b;
    unsigned long long low = 0ULL;
    if (sa > 0) low = ua & ((1ULL << (unsigned long long)sa) - 1ULL);
    unsigned long long x = ua >> (unsigned long long)sa;
    unsigned long long y = ub >> (unsigned long long)sb;
    /* T960：镜像 = 1 时把乙的窗口位序反转（窗口第 p 位取 宽-1-p 位）。 */
    if (mir == 1) {
        unsigned long long rev = 0ULL;
        for (long long i = 0; i < w2; i++) rev = (rev << 1) | ((y >> (unsigned long long)i) & 1ULL);
        y = rev << (unsigned long long)st;
    }
    unsigned long long z;
    if (k == 0) z = x | y;
    else if (k == 1) z = x & y;
    else if (k == 2) z = x ^ y;
    else if (k == 3) z = ~(x ^ y);
    else z = ~(x & y);
    unsigned long long rm = 0ULL;
    if (w2 > 0) {
        unsigned long long lim = w2 >= 64 ? ~0ULL : ((1ULL << (unsigned long long)w2) - 1ULL);
        rm = lim << (unsigned long long)st;
    }
    unsigned long long live = rm & um;
    unsigned long long full = wf >= 64ULL ? ~0ULL : ((1ULL << wf) - 1ULL);
    unsigned long long idle = full & ~live;
    /* 有效位三态（T956）：域内位图 0 保留甲、1 取 op；其中 取反位图 为 1 的位取 op 的补。 */
    unsigned long long sel = live & uim;
    unsigned long long inv = sel & unm;
    /* 闲位三态（T958）：域外位图 0 保留甲、1 置 1；其中 域外取反位图 为 1 的位清 0。 */
    unsigned long long isel = idle & uom;
    unsigned long long iinv = isel & uonm;
    z = (z & sel & ~inv) | (~z & inv) | (x & live & ~uim);
    z = (z | (x & idle & ~uom) | (isel & ~iinv)) & ~iinv;
    return hy_int((long long)(low | (z << (unsigned long long)sa)));
}

/* T962：T960 + 镜像子区间（第 14/15 参 镜像起 / 镜像宽）。镜像=1 时只反转窗口内 [镜像起, 镜像起+镜像宽) 这一段。 */
static HyVal hy_int_field_mask_merge_maptxq_fn(HyVal av, HyVal bv, HyVal sav, HyVal sbv, HyVal stv, HyVal wv, HyVal mv, HyVal kv, HyVal omv, HyVal onmv, HyVal imv, HyVal nv, HyVal mrv, HyVal msav, HyVal mwv) {
    long long a = hy_bit_arg(av, "整数位段按掩码合并范围三态域外镜像子区间 的甲");
    long long b = hy_bit_arg(bv, "整数位段按掩码合并范围三态域外镜像子区间 的乙");
    long long sa = hy_bit_arg(sav, "整数位段按掩码合并范围三态域外镜像子区间 的起甲");
    long long sb = hy_bit_arg(sbv, "整数位段按掩码合并范围三态域外镜像子区间 的起乙");
    long long st = hy_bit_arg(stv, "整数位段按掩码合并范围三态域外镜像子区间 的起");
    long long w2 = hy_bit_arg(wv, "整数位段按掩码合并范围三态域外镜像子区间 的宽");
    long long m = hy_bit_arg(mv, "整数位段按掩码合并范围三态域外镜像子区间 的掩码");
    long long k = hy_bit_arg(kv, "整数位段按掩码合并范围三态域外镜像子区间 的口径");
    long long om = hy_bit_arg(omv, "整数位段按掩码合并范围三态域外镜像子区间 的域外位图");
    long long onm = hy_bit_arg(onmv, "整数位段按掩码合并范围三态域外镜像子区间 的域外取反位图");
    long long im = hy_bit_arg(imv, "整数位段按掩码合并范围三态域外镜像子区间 的域内位图");
    long long nm = hy_bit_arg(nv, "整数位段按掩码合并范围三态域外镜像子区间 的取反位图");
    long long mir = hy_bit_arg(mrv, "整数位段按掩码合并范围三态域外镜像子区间 的镜像");
    long long msa = hy_bit_arg(msav, "整数位段按掩码合并范围三态域外镜像子区间 的镜像起");
    long long mw = hy_bit_arg(mwv, "整数位段按掩码合并范围三态域外镜像子区间 的镜像宽");
    char msg[300];
    if (sa < 0) hy_error("整数位段按掩码合并范围三态域外镜像子区间 的起甲 不能为负");
    if (sa >= 64) hy_error("整数位段按掩码合并范围三态域外镜像子区间 的起甲 必须小于 64");
    if (sb < 0) hy_error("整数位段按掩码合并范围三态域外镜像子区间 的起乙 不能为负");
    if (sb >= 64) hy_error("整数位段按掩码合并范围三态域外镜像子区间 的起乙 必须小于 64");
    unsigned long long wf = 64ULL - (unsigned long long)sa;
    if ((unsigned long long)sb + wf > 64ULL) hy_error("整数位段按掩码合并范围三态域外镜像子区间 的起乙加宽 超出 64 位");
    if (m < 0) hy_error("整数位段按掩码合并范围三态域外镜像子区间 的掩码 不能为负");
    unsigned long long um = (unsigned long long)m;
    if (wf < 64ULL && (um >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外镜像子区间 的掩码 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (st < 0) hy_error("整数位段按掩码合并范围三态域外镜像子区间 的起 不能为负");
    if (w2 < 0) hy_error("整数位段按掩码合并范围三态域外镜像子区间 的宽 不能为负");
    if ((unsigned long long)st > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外镜像子区间 的起 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if ((unsigned long long)st + (unsigned long long)w2 > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外镜像子区间 的起加宽 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (k < 0 || k > 4) hy_error("整数位段按掩码合并范围三态域外镜像子区间 的口径 只能是 0、1、2、3、4");
    if (om < 0) hy_error("整数位段按掩码合并范围三态域外镜像子区间 的域外位图 不能为负");
    unsigned long long uom = (unsigned long long)om;
    if (wf < 64ULL && (uom >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外镜像子区间 的域外位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (onm < 0) hy_error("整数位段按掩码合并范围三态域外镜像子区间 的域外取反位图 不能为负");
    unsigned long long uonm = (unsigned long long)onm;
    if (wf < 64ULL && (uonm >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外镜像子区间 的域外取反位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (im < 0) hy_error("整数位段按掩码合并范围三态域外镜像子区间 的域内位图 不能为负");
    unsigned long long uim = (unsigned long long)im;
    if (wf < 64ULL && (uim >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外镜像子区间 的域内位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (nm < 0) hy_error("整数位段按掩码合并范围三态域外镜像子区间 的取反位图 不能为负");
    unsigned long long unm = (unsigned long long)nm;
    if (wf < 64ULL && (unm >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外镜像子区间 的取反位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (mir != 0 && mir != 1) hy_error("整数位段按掩码合并范围三态域外镜像子区间 的镜像 只能是 0 或 1");
    if (msa < 0) hy_error("整数位段按掩码合并范围三态域外镜像子区间 的镜像起 不能为负");
    if (mw < 0) hy_error("整数位段按掩码合并范围三态域外镜像子区间 的镜像宽 不能为负");
    if ((unsigned long long)msa + (unsigned long long)mw > (unsigned long long)w2) hy_error("整数位段按掩码合并范围三态域外镜像子区间 的镜像起加镜像宽 超出 宽");
    unsigned long long ua = (unsigned long long)a, ub = (unsigned long long)b;
    unsigned long long low = 0ULL;
    if (sa > 0) low = ua & ((1ULL << (unsigned long long)sa) - 1ULL);
    unsigned long long x = ua >> (unsigned long long)sa;
    unsigned long long y = ub >> (unsigned long long)sb;
    /* T962：镜像 = 1 时只反转窗口内 [msa, msa+mw) 这一段；乙的窗口基址是 起乙 + 起（与镜像 0 / T958 一致）。 */
    if (mir == 1 && mw > 0) {
        unsigned long long flip = 0ULL;
        for (long long o = 0; o < w2; o++) {
            long long src = o;
            if (o >= msa && o < msa + mw) src = msa + (mw - 1 - (o - msa));
            if (((y >> (unsigned long long)(st + src)) & 1ULL) != 0ULL) flip |= (1ULL << (unsigned long long)(st + o));
        }
        unsigned long long win = 0ULL;
        if (w2 > 0) win = (w2 >= 64 ? ~0ULL : ((1ULL << (unsigned long long)w2) - 1ULL)) << (unsigned long long)st;
        y = (y & ~win) | flip;
    }
    unsigned long long z;
    if (k == 0) z = x | y;
    else if (k == 1) z = x & y;
    else if (k == 2) z = x ^ y;
    else if (k == 3) z = ~(x ^ y);
    else z = ~(x & y);
    unsigned long long rm = 0ULL;
    if (w2 > 0) {
        unsigned long long lim = w2 >= 64 ? ~0ULL : ((1ULL << (unsigned long long)w2) - 1ULL);
        rm = lim << (unsigned long long)st;
    }
    unsigned long long live = rm & um;
    unsigned long long full = wf >= 64ULL ? ~0ULL : ((1ULL << wf) - 1ULL);
    unsigned long long idle = full & ~live;
    unsigned long long sel = live & uim;
    unsigned long long inv = sel & unm;
    unsigned long long isel = idle & uom;
    unsigned long long iinv = isel & uonm;
    z = (z & sel & ~inv) | (~z & inv) | (x & live & ~uim);
    z = (z | (x & idle & ~uom) | (isel & ~iinv)) & ~iinv;
    return hy_int((long long)(low | (z << (unsigned long long)sa)));
}

/* T965：多镜像段 —— T962 只能反窗口内一个连续子区间，这里改成「段位图」逐段反转。
   段位图 是窗口内偏移位图（第 o 位 = 偏移 o 属于某个镜像段），每一段极大连续 1 串 [a,b)
   在内部反转：偏移 o 取乙的 起乙 + 起 + (a + b - 1 - o) 位；串外偏移仍顺向取 起乙 + 起 + o。 */
static HyVal hy_int_field_mask_merge_maptxr_fn(HyVal av, HyVal bv, HyVal sav, HyVal sbv, HyVal stv, HyVal wv, HyVal mv, HyVal kv, HyVal omv, HyVal onmv, HyVal imv, HyVal nv, HyVal mrv, HyVal sgv) {
    long long a = hy_bit_arg(av, "整数位段按掩码合并范围三态域外镜像多段 的甲");
    long long b = hy_bit_arg(bv, "整数位段按掩码合并范围三态域外镜像多段 的乙");
    long long sa = hy_bit_arg(sav, "整数位段按掩码合并范围三态域外镜像多段 的起甲");
    long long sb = hy_bit_arg(sbv, "整数位段按掩码合并范围三态域外镜像多段 的起乙");
    long long st = hy_bit_arg(stv, "整数位段按掩码合并范围三态域外镜像多段 的起");
    long long w2 = hy_bit_arg(wv, "整数位段按掩码合并范围三态域外镜像多段 的宽");
    long long m = hy_bit_arg(mv, "整数位段按掩码合并范围三态域外镜像多段 的掩码");
    long long k = hy_bit_arg(kv, "整数位段按掩码合并范围三态域外镜像多段 的口径");
    long long om = hy_bit_arg(omv, "整数位段按掩码合并范围三态域外镜像多段 的域外位图");
    long long onm = hy_bit_arg(onmv, "整数位段按掩码合并范围三态域外镜像多段 的域外取反位图");
    long long im = hy_bit_arg(imv, "整数位段按掩码合并范围三态域外镜像多段 的域内位图");
    long long nm = hy_bit_arg(nv, "整数位段按掩码合并范围三态域外镜像多段 的取反位图");
    long long mir = hy_bit_arg(mrv, "整数位段按掩码合并范围三态域外镜像多段 的镜像");
    long long sg = hy_bit_arg(sgv, "整数位段按掩码合并范围三态域外镜像多段 的镜像段位图");
    char msg[300];
    if (sa < 0) hy_error("整数位段按掩码合并范围三态域外镜像多段 的起甲 不能为负");
    if (sa >= 64) hy_error("整数位段按掩码合并范围三态域外镜像多段 的起甲 必须小于 64");
    if (sb < 0) hy_error("整数位段按掩码合并范围三态域外镜像多段 的起乙 不能为负");
    if (sb >= 64) hy_error("整数位段按掩码合并范围三态域外镜像多段 的起乙 必须小于 64");
    unsigned long long wf = 64ULL - (unsigned long long)sa;
    if ((unsigned long long)sb + wf > 64ULL) hy_error("整数位段按掩码合并范围三态域外镜像多段 的起乙加宽 超出 64 位");
    if (m < 0) hy_error("整数位段按掩码合并范围三态域外镜像多段 的掩码 不能为负");
    unsigned long long um = (unsigned long long)m;
    if (wf < 64ULL && (um >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外镜像多段 的掩码 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (st < 0) hy_error("整数位段按掩码合并范围三态域外镜像多段 的起 不能为负");
    if (w2 < 0) hy_error("整数位段按掩码合并范围三态域外镜像多段 的宽 不能为负");
    if ((unsigned long long)st > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外镜像多段 的起 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if ((unsigned long long)st + (unsigned long long)w2 > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外镜像多段 的起加宽 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (k < 0 || k > 4) hy_error("整数位段按掩码合并范围三态域外镜像多段 的口径 只能是 0、1、2、3、4");
    if (om < 0) hy_error("整数位段按掩码合并范围三态域外镜像多段 的域外位图 不能为负");
    unsigned long long uom = (unsigned long long)om;
    if (wf < 64ULL && (uom >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外镜像多段 的域外位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (onm < 0) hy_error("整数位段按掩码合并范围三态域外镜像多段 的域外取反位图 不能为负");
    unsigned long long uonm = (unsigned long long)onm;
    if (wf < 64ULL && (uonm >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外镜像多段 的域外取反位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (im < 0) hy_error("整数位段按掩码合并范围三态域外镜像多段 的域内位图 不能为负");
    unsigned long long uim = (unsigned long long)im;
    if (wf < 64ULL && (uim >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外镜像多段 的域内位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (nm < 0) hy_error("整数位段按掩码合并范围三态域外镜像多段 的取反位图 不能为负");
    unsigned long long unm = (unsigned long long)nm;
    if (wf < 64ULL && (unm >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域外镜像多段 的取反位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (mir != 0 && mir != 1) hy_error("整数位段按掩码合并范围三态域外镜像多段 的镜像 只能是 0 或 1");
    if (sg < 0) hy_error("整数位段按掩码合并范围三态域外镜像多段 的镜像段位图 不能为负");
    unsigned long long usg = (unsigned long long)sg;
    if (w2 == 0) {
        if (usg != 0ULL) hy_error("整数位段按掩码合并范围三态域外镜像多段 的镜像段位图 超出 宽");
    } else if ((usg >> (unsigned long long)w2) != 0ULL) {
        hy_error("整数位段按掩码合并范围三态域外镜像多段 的镜像段位图 超出 宽");
    }
    unsigned long long ua = (unsigned long long)a, ub = (unsigned long long)b;
    unsigned long long low = 0ULL;
    if (sa > 0) low = ua & ((1ULL << (unsigned long long)sa) - 1ULL);
    unsigned long long x = ua >> (unsigned long long)sa;
    unsigned long long y = ub >> (unsigned long long)sb;
    /* 逐段反转：扫出每一段极大连续 1 串 [o, e)，串内第 k 位取串尾倒序的那一位。 */
    if (mir == 1 && usg != 0ULL && w2 > 0) {
        unsigned long long flip = 0ULL;
        long long o = 0;
        while (o < w2) {
            if (((usg >> (unsigned long long)o) & 1ULL) != 0ULL) {
                long long e = o;
                while (e < w2 && ((usg >> (unsigned long long)e) & 1ULL) != 0ULL) e++;
                long long kk = 0;
                while (kk < e - o) {
                    long long src = e - 1 - kk;
                    if (((y >> (unsigned long long)(st + src)) & 1ULL) != 0ULL) {
                        flip |= (1ULL << (unsigned long long)(st + o + kk));
                    }
                    kk++;
                }
                o = e;
            } else {
                if (((y >> (unsigned long long)(st + o)) & 1ULL) != 0ULL) {
                    flip |= (1ULL << (unsigned long long)(st + o));
                }
                o++;
            }
        }
        unsigned long long win = 0ULL;
        if (w2 >= 64) win = ~0ULL;
        else win = ((1ULL << (unsigned long long)w2) - 1ULL);
        win <<= (unsigned long long)st;
        y = (y & ~win) | flip;
    }
    unsigned long long z;
    if (k == 0) z = x | y;
    else if (k == 1) z = x & y;
    else if (k == 2) z = x ^ y;
    else if (k == 3) z = ~(x ^ y);
    else z = ~(x & y);
    unsigned long long rm = 0ULL;
    if (w2 > 0) {
        unsigned long long lim = w2 >= 64 ? ~0ULL : ((1ULL << (unsigned long long)w2) - 1ULL);
        rm = lim << (unsigned long long)st;
    }
    unsigned long long live = rm & um;
    unsigned long long full = wf >= 64ULL ? ~0ULL : ((1ULL << wf) - 1ULL);
    unsigned long long idle = full & ~live;
    unsigned long long sel = live & uim;
    unsigned long long inv = sel & unm;
    unsigned long long isel = idle & uom;
    unsigned long long iinv = isel & uonm;
    z = (z & sel & ~inv) | (~z & inv) | (x & live & ~uim);
    z = (z | (x & idle & ~uom) | (isel & ~iinv)) & ~iinv;
    return hy_int((long long)(low | (z << (unsigned long long)sa)));
}

/* T970：段内任意置换（T968 的「奇偶对调」升级为「按表分块重排」）。
 * 第 16 参 置换表 是 0..n-1 的排列（n ∈ 1..32）：置换段位图 的每个极大连续 1 串
 * 按 n 切完整块，块内 out[base+j] = in[base+表[j]]，不足一块的尾巴原地不动。
 * 阶段顺序：镜像（T965）→ 置换；置换只改乙的取位，不参与域内/域外三态判定。 */
/* T975：每段一张置换表（T970 的「一张表管所有段」升级）。
 * 第 16 参 置换表表 是列表的列表：置换段位图 的第 s 段（0 起，按出现顺序）用 表表[s]，
 * 表长 n 即该段块长；段内切完整块，块内 out[base+j] = in[base+表[j]]，尾巴不动。
 * 段数 > 表数 → 报错（不静默复用最后一张表）。 */
static HyVal hy_int_field_mask_merge_maptxt_fn(HyVal av, HyVal bv, HyVal sav, HyVal sbv, HyVal stv, HyVal wv, HyVal mv, HyVal kv, HyVal omv, HyVal onmv, HyVal imv, HyVal nv, HyVal mrv, HyVal sgv, HyVal sfpv, HyVal pttv) {
    long long a = hy_bit_arg(av, "整数位段按掩码合并范围多段置换表 的甲");
    long long b = hy_bit_arg(bv, "整数位段按掩码合并范围多段置换表 的乙");
    long long sa = hy_bit_arg(sav, "整数位段按掩码合并范围多段置换表 的起甲");
    long long sb = hy_bit_arg(sbv, "整数位段按掩码合并范围多段置换表 的起乙");
    long long st = hy_bit_arg(stv, "整数位段按掩码合并范围多段置换表 的起");
    long long w2 = hy_bit_arg(wv, "整数位段按掩码合并范围多段置换表 的宽");
    long long m = hy_bit_arg(mv, "整数位段按掩码合并范围多段置换表 的掩码");
    long long k = hy_bit_arg(kv, "整数位段按掩码合并范围多段置换表 的口径");
    long long om = hy_bit_arg(omv, "整数位段按掩码合并范围多段置换表 的域外位图");
    long long onm = hy_bit_arg(onmv, "整数位段按掩码合并范围多段置换表 的域外取反位图");
    long long im = hy_bit_arg(imv, "整数位段按掩码合并范围多段置换表 的域内位图");
    long long nm = hy_bit_arg(nv, "整数位段按掩码合并范围多段置换表 的取反位图");
    long long mir = hy_bit_arg(mrv, "整数位段按掩码合并范围多段置换表 的镜像");
    long long sg = hy_bit_arg(sgv, "整数位段按掩码合并范围多段置换表 的镜像段位图");
    long long sfp = hy_bit_arg(sfpv, "整数位段按掩码合并范围多段置换表 的置换段位图");
    char msg[300];
    if (pttv.k != HY_LIST) hy_error("整数位段按掩码合并范围多段置换表 的置换表表 必须是列表");
    long long tabs = hy_lenv(pttv);
    if (tabs == 0) hy_error("整数位段按掩码合并范围多段置换表 的置换表表 不能为空");
    if (tabs > 16) hy_error("整数位段按掩码合并范围多段置换表 的置换表表 最多 16 项");
    long long perm[16][32];
    long long plen[16];
    long long ti = 0;
    while (ti < tabs) {
        HyVal row = pttv.u.l->items[ti];
        if (row.k != HY_LIST) {
            snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段置换表 的置换表表 第 %lld 项 必须是列表", ti + 1);
            hy_error(msg);
        }
        long long rn = hy_lenv(row);
        if (rn == 0) {
            snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段置换表 的置换表表 第 %lld 项 不能为空", ti + 1);
            hy_error(msg);
        }
        if (rn > 32) {
            snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段置换表 的置换表表 第 %lld 项 最多 32 项", ti + 1);
            hy_error(msg);
        }
        int used[32];
        long long q = 0;
        while (q < 32) { used[q] = 0; q++; }
        q = 0;
        while (q < rn) {
            long long v = hy_bit_arg(row.u.l->items[q], "整数位段按掩码合并范围多段置换表 的置换表表");
            if (v < 0 || v >= rn) {
                snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段置换表 的置换表表 第 %lld 项 里 第 %lld 个数 超出 0..%lld", ti + 1, q + 1, rn - 1);
                hy_error(msg);
            }
            if (used[v]) {
                snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段置换表 的置换表表 第 %lld 项 有重复值", ti + 1);
                hy_error(msg);
            }
            used[v] = 1;
            perm[ti][q] = v;
            q++;
        }
        plen[ti] = rn;
        ti++;
    }
    if (sa < 0) hy_error("整数位段按掩码合并范围多段置换表 的起甲 不能为负");
    if (sa >= 64) hy_error("整数位段按掩码合并范围多段置换表 的起甲 必须小于 64");
    if (sb < 0) hy_error("整数位段按掩码合并范围多段置换表 的起乙 不能为负");
    if (sb >= 64) hy_error("整数位段按掩码合并范围多段置换表 的起乙 必须小于 64");
    unsigned long long wf = 64ULL - (unsigned long long)sa;
    if ((unsigned long long)sb + wf > 64ULL) hy_error("整数位段按掩码合并范围多段置换表 的起乙加宽 超出 64 位");
    if (m < 0) hy_error("整数位段按掩码合并范围多段置换表 的掩码 不能为负");
    unsigned long long um = (unsigned long long)m;
    if (wf < 64ULL && (um >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段置换表 的掩码 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (st < 0) hy_error("整数位段按掩码合并范围多段置换表 的起 不能为负");
    if (w2 < 0) hy_error("整数位段按掩码合并范围多段置换表 的宽 不能为负");
    if ((unsigned long long)st > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段置换表 的起 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if ((unsigned long long)st + (unsigned long long)w2 > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段置换表 的起加宽 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (k < 0 || k > 4) hy_error("整数位段按掩码合并范围多段置换表 的口径 只能是 0、1、2、3、4");
    if (om < 0) hy_error("整数位段按掩码合并范围多段置换表 的域外位图 不能为负");
    unsigned long long uom = (unsigned long long)om;
    if (wf < 64ULL && (uom >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段置换表 的域外位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (onm < 0) hy_error("整数位段按掩码合并范围多段置换表 的域外取反位图 不能为负");
    unsigned long long uonm = (unsigned long long)onm;
    if (wf < 64ULL && (uonm >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段置换表 的域外取反位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (im < 0) hy_error("整数位段按掩码合并范围多段置换表 的域内位图 不能为负");
    unsigned long long uim = (unsigned long long)im;
    if (wf < 64ULL && (uim >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段置换表 的域内位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (nm < 0) hy_error("整数位段按掩码合并范围多段置换表 的取反位图 不能为负");
    unsigned long long unm = (unsigned long long)nm;
    if (wf < 64ULL && (unm >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段置换表 的取反位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (mir != 0 && mir != 1) hy_error("整数位段按掩码合并范围多段置换表 的镜像 只能是 0 或 1");
    if (sg < 0) hy_error("整数位段按掩码合并范围多段置换表 的镜像段位图 不能为负");
    unsigned long long usg = (unsigned long long)sg;
    if (w2 == 0) {
        if (usg != 0ULL) hy_error("整数位段按掩码合并范围多段置换表 的镜像段位图 超出 宽");
    } else if ((usg >> (unsigned long long)w2) != 0ULL) {
        hy_error("整数位段按掩码合并范围多段置换表 的镜像段位图 超出 宽");
    }
    if (sfp < 0) hy_error("整数位段按掩码合并范围多段置换表 的置换段位图 不能为负");
    unsigned long long usfp = (unsigned long long)sfp;
    if (w2 == 0) {
        if (usfp != 0ULL) hy_error("整数位段按掩码合并范围多段置换表 的置换段位图 超出 宽");
    } else if ((usfp >> (unsigned long long)w2) != 0ULL) {
        hy_error("整数位段按掩码合并范围多段置换表 的置换段位图 超出 宽");
    }
    unsigned long long ua = (unsigned long long)a, ub = (unsigned long long)b;
    unsigned long long low = 0ULL;
    if (sa > 0) low = ua & ((1ULL << (unsigned long long)sa) - 1ULL);
    unsigned long long x = ua >> (unsigned long long)sa;
    unsigned long long y = ub >> (unsigned long long)sb;
    if (mir == 1 && usg != 0ULL && w2 > 0) {
        unsigned long long flip = 0ULL;
        long long o = 0;
        while (o < w2) {
            if (((usg >> (unsigned long long)o) & 1ULL) != 0ULL) {
                long long e = o;
                while (e < w2 && ((usg >> (unsigned long long)e) & 1ULL) != 0ULL) e++;
                long long kk = 0;
                while (kk < e - o) {
                    long long src = e - 1 - kk;
                    if (((y >> (unsigned long long)(st + src)) & 1ULL) != 0ULL) {
                        flip |= (1ULL << (unsigned long long)(st + o + kk));
                    }
                    kk++;
                }
                o = e;
            } else {
                if (((y >> (unsigned long long)(st + o)) & 1ULL) != 0ULL) {
                    flip |= (1ULL << (unsigned long long)(st + o));
                }
                o++;
            }
        }
        unsigned long long win = 0ULL;
        if (w2 > 0) win = ((1ULL << (unsigned long long)w2) - 1ULL) << (unsigned long long)st;
        y = (y & ~win) | flip;
    }
    if (usfp != 0ULL && w2 > 0) {
        unsigned long long before = y;
        unsigned long long after = y;
        long long o = 0;
        long long seg = 0;
        while (o < w2) {
            if (((usfp >> (unsigned long long)o) & 1ULL) != 0ULL) {
                long long e = o;
                while (e < w2 && ((usfp >> (unsigned long long)e) & 1ULL) != 0ULL) e++;
                if (seg >= tabs) {
                    snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段置换表 的置换表表 只有 %lld 项，置换段位图 有 %lld 段，第 %lld 段没有表", tabs, seg + 1, seg + 1);
                    hy_error(msg);
                }
                long long n = plen[seg];
                long long base = o;
                while (base + n <= e) {
                    long long j = 0;
                    while (j < n) {
                        unsigned long long srcb = 1ULL << (unsigned long long)(st + base + perm[seg][j]);
                        unsigned long long dstb = 1ULL << (unsigned long long)(st + base + j);
                        if ((before & srcb) != 0ULL) after |= dstb; else after &= ~dstb;
                        j++;
                    }
                    base += n;
                }
                o = e;
                seg++;
            } else {
                o++;
            }
        }
        y = after;
    }
    unsigned long long z;
    if (k == 0) z = x | y;
    else if (k == 1) z = x & y;
    else if (k == 2) z = x ^ y;
    else if (k == 3) z = ~(x ^ y);
    else z = ~(x & y);
    unsigned long long rm = 0ULL;
    if (w2 > 0) {
        unsigned long long lim = w2 >= 64 ? ~0ULL : ((1ULL << (unsigned long long)w2) - 1ULL);
        rm = lim << (unsigned long long)st;
    }
    unsigned long long live = rm & um;
    unsigned long long full = wf >= 64ULL ? ~0ULL : ((1ULL << wf) - 1ULL);
    unsigned long long idle = full & ~live;
    unsigned long long sel = live & uim;
    unsigned long long inv = sel & unm;
    unsigned long long isel = idle & uom;
    unsigned long long iinv = isel & uonm;
    z = (z & sel & ~inv) | (~z & inv) | (x & live & ~uim);
    z = (z | (x & idle & ~uom) | (isel & ~iinv)) & ~iinv;
    return hy_int((long long)(low | (z << (unsigned long long)sa)));
}

static HyVal hy_int_field_mask_merge_maptxp_fn(HyVal av, HyVal bv, HyVal sav, HyVal sbv, HyVal stv, HyVal wv, HyVal mv, HyVal kv, HyVal omv, HyVal onmv, HyVal imv, HyVal nv, HyVal mrv, HyVal sgv, HyVal sfpv, HyVal ptv) {
    long long a = hy_bit_arg(av, "整数位段按掩码合并范围多段置换 的甲");
    long long b = hy_bit_arg(bv, "整数位段按掩码合并范围多段置换 的乙");
    long long sa = hy_bit_arg(sav, "整数位段按掩码合并范围多段置换 的起甲");
    long long sb = hy_bit_arg(sbv, "整数位段按掩码合并范围多段置换 的起乙");
    long long st = hy_bit_arg(stv, "整数位段按掩码合并范围多段置换 的起");
    long long w2 = hy_bit_arg(wv, "整数位段按掩码合并范围多段置换 的宽");
    long long m = hy_bit_arg(mv, "整数位段按掩码合并范围多段置换 的掩码");
    long long k = hy_bit_arg(kv, "整数位段按掩码合并范围多段置换 的口径");
    long long om = hy_bit_arg(omv, "整数位段按掩码合并范围多段置换 的域外位图");
    long long onm = hy_bit_arg(onmv, "整数位段按掩码合并范围多段置换 的域外取反位图");
    long long im = hy_bit_arg(imv, "整数位段按掩码合并范围多段置换 的域内位图");
    long long nm = hy_bit_arg(nv, "整数位段按掩码合并范围多段置换 的取反位图");
    long long mir = hy_bit_arg(mrv, "整数位段按掩码合并范围多段置换 的镜像");
    long long sg = hy_bit_arg(sgv, "整数位段按掩码合并范围多段置换 的镜像段位图");
    long long sfp = hy_bit_arg(sfpv, "整数位段按掩码合并范围多段置换 的置换段位图");
    char msg[300];
    if (ptv.k != HY_LIST) hy_error("整数位段按掩码合并范围多段置换 的置换表 必须是列表");
    long long tn = hy_lenv(ptv);
    if (tn == 0) hy_error("整数位段按掩码合并范围多段置换 的置换表 不能为空");
    if (tn > 32) hy_error("整数位段按掩码合并范围多段置换 的置换表 最多 32 项");
    long long perm[32];
    int used[32];
    long long ti = 0;
    while (ti < 32) { used[ti] = 0; ti++; }
    ti = 0;
    while (ti < tn) {
        long long v = hy_bit_arg(ptv.u.l->items[ti], "整数位段按掩码合并范围多段置换 的置换表");
        if (v < 0 || v >= tn) {
            snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段置换 的置换表 第 %lld 项 超出 0..%lld", ti + 1, tn - 1);
            hy_error(msg);
        }
        if (used[v]) hy_error("整数位段按掩码合并范围多段置换 的置换表 有重复项");
        used[v] = 1;
        perm[ti] = v;
        ti++;
    }
    if (sa < 0) hy_error("整数位段按掩码合并范围多段置换 的起甲 不能为负");
    if (sa >= 64) hy_error("整数位段按掩码合并范围多段置换 的起甲 必须小于 64");
    if (sb < 0) hy_error("整数位段按掩码合并范围多段置换 的起乙 不能为负");
    if (sb >= 64) hy_error("整数位段按掩码合并范围多段置换 的起乙 必须小于 64");
    unsigned long long wf = 64ULL - (unsigned long long)sa;
    if ((unsigned long long)sb + wf > 64ULL) hy_error("整数位段按掩码合并范围多段置换 的起乙加宽 超出 64 位");
    if (m < 0) hy_error("整数位段按掩码合并范围多段置换 的掩码 不能为负");
    unsigned long long um = (unsigned long long)m;
    if (wf < 64ULL && (um >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段置换 的掩码 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (st < 0) hy_error("整数位段按掩码合并范围多段置换 的起 不能为负");
    if (w2 < 0) hy_error("整数位段按掩码合并范围多段置换 的宽 不能为负");
    if ((unsigned long long)st > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段置换 的起 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if ((unsigned long long)st + (unsigned long long)w2 > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段置换 的起加宽 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (k < 0 || k > 4) hy_error("整数位段按掩码合并范围多段置换 的口径 只能是 0、1、2、3、4");
    if (om < 0) hy_error("整数位段按掩码合并范围多段置换 的域外位图 不能为负");
    unsigned long long uom = (unsigned long long)om;
    if (wf < 64ULL && (uom >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段置换 的域外位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (onm < 0) hy_error("整数位段按掩码合并范围多段置换 的域外取反位图 不能为负");
    unsigned long long uonm = (unsigned long long)onm;
    if (wf < 64ULL && (uonm >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段置换 的域外取反位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (im < 0) hy_error("整数位段按掩码合并范围多段置换 的域内位图 不能为负");
    unsigned long long uim = (unsigned long long)im;
    if (wf < 64ULL && (uim >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段置换 的域内位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (nm < 0) hy_error("整数位段按掩码合并范围多段置换 的取反位图 不能为负");
    unsigned long long unm = (unsigned long long)nm;
    if (wf < 64ULL && (unm >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段置换 的取反位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (mir != 0 && mir != 1) hy_error("整数位段按掩码合并范围多段置换 的镜像 只能是 0 或 1");
    if (sg < 0) hy_error("整数位段按掩码合并范围多段置换 的镜像段位图 不能为负");
    unsigned long long usg = (unsigned long long)sg;
    if (w2 == 0) {
        if (usg != 0ULL) hy_error("整数位段按掩码合并范围多段置换 的镜像段位图 超出 宽");
    } else if ((usg >> (unsigned long long)w2) != 0ULL) {
        hy_error("整数位段按掩码合并范围多段置换 的镜像段位图 超出 宽");
    }
    if (sfp < 0) hy_error("整数位段按掩码合并范围多段置换 的置换段位图 不能为负");
    unsigned long long usfp = (unsigned long long)sfp;
    if (w2 == 0) {
        if (usfp != 0ULL) hy_error("整数位段按掩码合并范围多段置换 的置换段位图 超出 宽");
    } else if ((usfp >> (unsigned long long)w2) != 0ULL) {
        hy_error("整数位段按掩码合并范围多段置换 的置换段位图 超出 宽");
    }
    unsigned long long ua = (unsigned long long)a, ub = (unsigned long long)b;
    unsigned long long low = 0ULL;
    if (sa > 0) low = ua & ((1ULL << (unsigned long long)sa) - 1ULL);
    unsigned long long x = ua >> (unsigned long long)sa;
    unsigned long long y = ub >> (unsigned long long)sb;
    /* 第一层：逐段反转（= T965 的多段镜像）。 */
    if (mir == 1 && usg != 0ULL && w2 > 0) {
        unsigned long long flip = 0ULL;
        long long o = 0;
        while (o < w2) {
            if (((usg >> (unsigned long long)o) & 1ULL) != 0ULL) {
                long long e = o;
                while (e < w2 && ((usg >> (unsigned long long)e) & 1ULL) != 0ULL) e++;
                long long kk = 0;
                while (kk < e - o) {
                    long long src = e - 1 - kk;
                    if (((y >> (unsigned long long)(st + src)) & 1ULL) != 0ULL) {
                        flip |= (1ULL << (unsigned long long)(st + o + kk));
                    }
                    kk++;
                }
                o = e;
            } else {
                if (((y >> (unsigned long long)(st + o)) & 1ULL) != 0ULL) {
                    flip |= (1ULL << (unsigned long long)(st + o));
                }
                o++;
            }
        }
        unsigned long long win = 0ULL;
        if (w2 > 0) win = ((1ULL << (unsigned long long)w2) - 1ULL) << (unsigned long long)st;
        y = (y & ~win) | flip;
    }
    /* 第二层：段内按表分块重排（读快照 before、写 after，块间互不干扰）。 */
    if (usfp != 0ULL && w2 > 0) {
        unsigned long long before = y;
        unsigned long long after = y;
        long long o = 0;
        while (o < w2) {
            if (((usfp >> (unsigned long long)o) & 1ULL) != 0ULL) {
                long long e = o;
                while (e < w2 && ((usfp >> (unsigned long long)e) & 1ULL) != 0ULL) e++;
                long long base = o;
                while (base + tn <= e) {
                    long long j = 0;
                    while (j < tn) {
                        unsigned long long srcb = 1ULL << (unsigned long long)(st + base + perm[j]);
                        unsigned long long dstb = 1ULL << (unsigned long long)(st + base + j);
                        if ((before & srcb) != 0ULL) after |= dstb; else after &= ~dstb;
                        j++;
                    }
                    base += tn;
                }
                o = e;
            } else {
                o++;
            }
        }
        y = after;
    }
    unsigned long long z;
    if (k == 0) z = x | y;
    else if (k == 1) z = x & y;
    else if (k == 2) z = x ^ y;
    else if (k == 3) z = ~(x ^ y);
    else z = ~(x & y);
    unsigned long long rm = 0ULL;
    if (w2 > 0) {
        unsigned long long lim = w2 >= 64 ? ~0ULL : ((1ULL << (unsigned long long)w2) - 1ULL);
        rm = lim << (unsigned long long)st;
    }
    unsigned long long live = rm & um;
    unsigned long long full = wf >= 64ULL ? ~0ULL : ((1ULL << wf) - 1ULL);
    unsigned long long idle = full & ~live;
    unsigned long long sel = live & uim;
    unsigned long long inv = sel & unm;
    unsigned long long isel = idle & uom;
    unsigned long long iinv = isel & uonm;
    z = (z & sel & ~inv) | (~z & inv) | (x & live & ~uim);
    z = (z | (x & idle & ~uom) | (isel & ~iinv)) & ~iinv;
    return hy_int((long long)(low | (z << (unsigned long long)sa)));
}

static HyVal hy_int_field_mask_merge_maptxs_fn(HyVal av, HyVal bv, HyVal sav, HyVal sbv, HyVal stv, HyVal wv, HyVal mv, HyVal kv, HyVal omv, HyVal onmv, HyVal imv, HyVal nv, HyVal mrv, HyVal sgv, HyVal sfv) {
    long long a = hy_bit_arg(av, "整数位段按掩码合并范围多段洗牌 的甲");
    long long b = hy_bit_arg(bv, "整数位段按掩码合并范围多段洗牌 的乙");
    long long sa = hy_bit_arg(sav, "整数位段按掩码合并范围多段洗牌 的起甲");
    long long sb = hy_bit_arg(sbv, "整数位段按掩码合并范围多段洗牌 的起乙");
    long long st = hy_bit_arg(stv, "整数位段按掩码合并范围多段洗牌 的起");
    long long w2 = hy_bit_arg(wv, "整数位段按掩码合并范围多段洗牌 的宽");
    long long m = hy_bit_arg(mv, "整数位段按掩码合并范围多段洗牌 的掩码");
    long long k = hy_bit_arg(kv, "整数位段按掩码合并范围多段洗牌 的口径");
    long long om = hy_bit_arg(omv, "整数位段按掩码合并范围多段洗牌 的域外位图");
    long long onm = hy_bit_arg(onmv, "整数位段按掩码合并范围多段洗牌 的域外取反位图");
    long long im = hy_bit_arg(imv, "整数位段按掩码合并范围多段洗牌 的域内位图");
    long long nm = hy_bit_arg(nv, "整数位段按掩码合并范围多段洗牌 的取反位图");
    long long mir = hy_bit_arg(mrv, "整数位段按掩码合并范围多段洗牌 的镜像");
    long long sg = hy_bit_arg(sgv, "整数位段按掩码合并范围多段洗牌 的镜像段位图");
    long long sf = hy_bit_arg(sfv, "整数位段按掩码合并范围多段洗牌 的洗牌段位图");
    char msg[300];
    if (sa < 0) hy_error("整数位段按掩码合并范围多段洗牌 的起甲 不能为负");
    if (sa >= 64) hy_error("整数位段按掩码合并范围多段洗牌 的起甲 必须小于 64");
    if (sb < 0) hy_error("整数位段按掩码合并范围多段洗牌 的起乙 不能为负");
    if (sb >= 64) hy_error("整数位段按掩码合并范围多段洗牌 的起乙 必须小于 64");
    unsigned long long wf = 64ULL - (unsigned long long)sa;
    if ((unsigned long long)sb + wf > 64ULL) hy_error("整数位段按掩码合并范围多段洗牌 的起乙加宽 超出 64 位");
    if (m < 0) hy_error("整数位段按掩码合并范围多段洗牌 的掩码 不能为负");
    unsigned long long um = (unsigned long long)m;
    if (wf < 64ULL && (um >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段洗牌 的掩码 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (st < 0) hy_error("整数位段按掩码合并范围多段洗牌 的起 不能为负");
    if (w2 < 0) hy_error("整数位段按掩码合并范围多段洗牌 的宽 不能为负");
    if ((unsigned long long)st > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段洗牌 的起 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if ((unsigned long long)st + (unsigned long long)w2 > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段洗牌 的起加宽 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (k < 0 || k > 4) hy_error("整数位段按掩码合并范围多段洗牌 的口径 只能是 0、1、2、3、4");
    if (om < 0) hy_error("整数位段按掩码合并范围多段洗牌 的域外位图 不能为负");
    unsigned long long uom = (unsigned long long)om;
    if (wf < 64ULL && (uom >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段洗牌 的域外位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (onm < 0) hy_error("整数位段按掩码合并范围多段洗牌 的域外取反位图 不能为负");
    unsigned long long uonm = (unsigned long long)onm;
    if (wf < 64ULL && (uonm >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段洗牌 的域外取反位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (im < 0) hy_error("整数位段按掩码合并范围多段洗牌 的域内位图 不能为负");
    unsigned long long uim = (unsigned long long)im;
    if (wf < 64ULL && (uim >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段洗牌 的域内位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (nm < 0) hy_error("整数位段按掩码合并范围多段洗牌 的取反位图 不能为负");
    unsigned long long unm = (unsigned long long)nm;
    if (wf < 64ULL && (unm >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围多段洗牌 的取反位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (mir != 0 && mir != 1) hy_error("整数位段按掩码合并范围多段洗牌 的镜像 只能是 0 或 1");
    if (sg < 0) hy_error("整数位段按掩码合并范围多段洗牌 的镜像段位图 不能为负");
    unsigned long long usg = (unsigned long long)sg;
    if (w2 == 0) {
        if (usg != 0ULL) hy_error("整数位段按掩码合并范围多段洗牌 的镜像段位图 超出 宽");
    } else if ((usg >> (unsigned long long)w2) != 0ULL) {
        hy_error("整数位段按掩码合并范围多段洗牌 的镜像段位图 超出 宽");
    }
    if (sf < 0) hy_error("整数位段按掩码合并范围多段洗牌 的洗牌段位图 不能为负");
    unsigned long long usf = (unsigned long long)sf;
    if (w2 == 0) {
        if (usf != 0ULL) hy_error("整数位段按掩码合并范围多段洗牌 的洗牌段位图 超出 宽");
    } else if ((usf >> (unsigned long long)w2) != 0ULL) {
        hy_error("整数位段按掩码合并范围多段洗牌 的洗牌段位图 超出 宽");
    }
    unsigned long long ua = (unsigned long long)a, ub = (unsigned long long)b;
    unsigned long long low = 0ULL;
    if (sa > 0) low = ua & ((1ULL << (unsigned long long)sa) - 1ULL);
    unsigned long long x = ua >> (unsigned long long)sa;
    unsigned long long y = ub >> (unsigned long long)sb;
    /* 第一层：逐段反转（= T965 的多段镜像）。 */
    if (mir == 1 && usg != 0ULL && w2 > 0) {
        unsigned long long flip = 0ULL;
        long long o = 0;
        while (o < w2) {
            if (((usg >> (unsigned long long)o) & 1ULL) != 0ULL) {
                long long e = o;
                while (e < w2 && ((usg >> (unsigned long long)e) & 1ULL) != 0ULL) e++;
                long long kk = 0;
                while (kk < e - o) {
                    long long src = e - 1 - kk;
                    if (((y >> (unsigned long long)(st + src)) & 1ULL) != 0ULL) {
                        flip |= (1ULL << (unsigned long long)(st + o + kk));
                    }
                    kk++;
                }
                o = e;
            } else {
                if (((y >> (unsigned long long)(st + o)) & 1ULL) != 0ULL) {
                    flip |= (1ULL << (unsigned long long)(st + o));
                }
                o++;
            }
        }
        unsigned long long win = 0ULL;
        if (w2 >= 64) win = ~0ULL;
        else win = ((1ULL << (unsigned long long)w2) - 1ULL);
        win <<= (unsigned long long)st;
        y = (y & ~win) | flip;
    }
    /* 第二层：段内奇偶对调（两个位置不同才交换，异或两位即可；每对互不重叠，可就地交换）。 */
    if (usf != 0ULL && w2 > 0) {
        long long o = 0;
        while (o < w2) {
            if (((usf >> (unsigned long long)o) & 1ULL) != 0ULL) {
                long long e = o;
                while (e < w2 && ((usf >> (unsigned long long)e) & 1ULL) != 0ULL) e++;
                long long kk = 0;
                while (o + kk + 1 < e) {
                    unsigned long long p1 = (y >> (unsigned long long)(st + o + kk)) & 1ULL;
                    unsigned long long p2 = (y >> (unsigned long long)(st + o + kk + 1)) & 1ULL;
                    if (p1 != p2) {
                        y ^= (1ULL << (unsigned long long)(st + o + kk)) |
                             (1ULL << (unsigned long long)(st + o + kk + 1));
                    }
                    kk += 2;
                }
                o = e;
            } else {
                o++;
            }
        }
    }
    unsigned long long z;
    if (k == 0) z = x | y;
    else if (k == 1) z = x & y;
    else if (k == 2) z = x ^ y;
    else if (k == 3) z = ~(x ^ y);
    else z = ~(x & y);
    unsigned long long rm = 0ULL;
    if (w2 > 0) {
        unsigned long long lim = w2 >= 64 ? ~0ULL : ((1ULL << (unsigned long long)w2) - 1ULL);
        rm = lim << (unsigned long long)st;
    }
    unsigned long long live = rm & um;
    unsigned long long full = wf >= 64ULL ? ~0ULL : ((1ULL << wf) - 1ULL);
    unsigned long long idle = full & ~live;
    unsigned long long sel = live & uim;
    unsigned long long inv = sel & unm;
    unsigned long long isel = idle & uom;
    unsigned long long iinv = isel & uonm;
    z = (z & sel & ~inv) | (~z & inv) | (x & live & ~uim);
    z = (z | (x & idle & ~uom) | (isel & ~iinv)) & ~iinv;
    return hy_int((long long)(low | (z << (unsigned long long)sa)));
}

static HyVal hy_int_field_mask_merge_mapt_fn(HyVal av, HyVal bv, HyVal sav, HyVal sbv, HyVal stv, HyVal wv, HyVal mv, HyVal kv, HyVal omv, HyVal imv, HyVal nv) {
    long long a = hy_bit_arg(av, "整数位段按掩码合并范围三态域内位图 的甲");
    long long b = hy_bit_arg(bv, "整数位段按掩码合并范围三态域内位图 的乙");
    long long sa = hy_bit_arg(sav, "整数位段按掩码合并范围三态域内位图 的起甲");
    long long sb = hy_bit_arg(sbv, "整数位段按掩码合并范围三态域内位图 的起乙");
    long long st = hy_bit_arg(stv, "整数位段按掩码合并范围三态域内位图 的起");
    long long w2 = hy_bit_arg(wv, "整数位段按掩码合并范围三态域内位图 的宽");
    long long m = hy_bit_arg(mv, "整数位段按掩码合并范围三态域内位图 的掩码");
    long long k = hy_bit_arg(kv, "整数位段按掩码合并范围三态域内位图 的口径");
    long long om = hy_bit_arg(omv, "整数位段按掩码合并范围三态域内位图 的域外位图");
    long long im = hy_bit_arg(imv, "整数位段按掩码合并范围三态域内位图 的域内位图");
    long long nm = hy_bit_arg(nv, "整数位段按掩码合并范围三态域内位图 的取反位图");
    char msg[300];
    if (sa < 0) hy_error("整数位段按掩码合并范围三态域内位图 的起甲 不能为负");
    if (sa >= 64) hy_error("整数位段按掩码合并范围三态域内位图 的起甲 必须小于 64");
    if (sb < 0) hy_error("整数位段按掩码合并范围三态域内位图 的起乙 不能为负");
    if (sb >= 64) hy_error("整数位段按掩码合并范围三态域内位图 的起乙 必须小于 64");
    unsigned long long wf = 64ULL - (unsigned long long)sa;
    if ((unsigned long long)sb + wf > 64ULL) hy_error("整数位段按掩码合并范围三态域内位图 的起乙加宽 超出 64 位");
    if (m < 0) hy_error("整数位段按掩码合并范围三态域内位图 的掩码 不能为负");
    unsigned long long um = (unsigned long long)m;
    if (wf < 64ULL && (um >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域内位图 的掩码 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (st < 0) hy_error("整数位段按掩码合并范围三态域内位图 的起 不能为负");
    if (w2 < 0) hy_error("整数位段按掩码合并范围三态域内位图 的宽 不能为负");
    if ((unsigned long long)st > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域内位图 的起 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if ((unsigned long long)st + (unsigned long long)w2 > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域内位图 的起加宽 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (k < 0 || k > 4) hy_error("整数位段按掩码合并范围三态域内位图 的口径 只能是 0、1、2、3、4");
    if (om < 0) hy_error("整数位段按掩码合并范围三态域内位图 的域外位图 不能为负");
    unsigned long long uom = (unsigned long long)om;
    if (wf < 64ULL && (uom >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域内位图 的域外位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (im < 0) hy_error("整数位段按掩码合并范围三态域内位图 的域内位图 不能为负");
    unsigned long long uim = (unsigned long long)im;
    if (wf < 64ULL && (uim >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域内位图 的域内位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (nm < 0) hy_error("整数位段按掩码合并范围三态域内位图 的取反位图 不能为负");
    unsigned long long unm = (unsigned long long)nm;
    if (wf < 64ULL && (unm >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三态域内位图 的取反位图 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    unsigned long long ua = (unsigned long long)a, ub = (unsigned long long)b;
    unsigned long long low = 0ULL;
    if (sa > 0) low = ua & ((1ULL << (unsigned long long)sa) - 1ULL);
    unsigned long long x = ua >> (unsigned long long)sa;
    unsigned long long y = ub >> (unsigned long long)sb;
    unsigned long long z;
    if (k == 0) z = x | y;
    else if (k == 1) z = x & y;
    else if (k == 2) z = x ^ y;
    else if (k == 3) z = ~(x ^ y);
    else z = ~(x & y);
    unsigned long long rm = 0ULL;
    if (w2 > 0) {
        unsigned long long lim = w2 >= 64 ? ~0ULL : ((1ULL << (unsigned long long)w2) - 1ULL);
        rm = lim << (unsigned long long)st;
    }
    unsigned long long live = rm & um;
    /* 有效位三态（T956）：域内位图 0 保留甲、1 取 op；其中 取反位图 为 1 的位取 op 的补。 */
    unsigned long long sel = live & uim;
    unsigned long long inv = sel & unm;
    z = (z & sel & ~inv) | (~z & inv) | (x & live & ~uim);
    unsigned long long full = wf >= 64ULL ? ~0ULL : ((1ULL << wf) - 1ULL);
    unsigned long long idle = full & ~live;
    z |= (idle & uom & full);
    return hy_int((long long)(low | (z << (unsigned long long)sa)));
}

static HyVal hy_int_field_mask_merge_range5t_fn(HyVal av, HyVal bv, HyVal sav, HyVal sbv, HyVal stv, HyVal wv, HyVal mv, HyVal kv, HyVal b1v, HyVal b2v, HyVal v1v, HyVal v2v, HyVal v3v) {
    long long a = hy_bit_arg(av, "整数位段按掩码合并范围三段域外 的甲");
    long long b = hy_bit_arg(bv, "整数位段按掩码合并范围三段域外 的乙");
    long long sa = hy_bit_arg(sav, "整数位段按掩码合并范围三段域外 的起甲");
    long long sb = hy_bit_arg(sbv, "整数位段按掩码合并范围三段域外 的起乙");
    long long st = hy_bit_arg(stv, "整数位段按掩码合并范围三段域外 的起");
    long long w2 = hy_bit_arg(wv, "整数位段按掩码合并范围三段域外 的宽");
    long long m = hy_bit_arg(mv, "整数位段按掩码合并范围三段域外 的掩码");
    long long k = hy_bit_arg(kv, "整数位段按掩码合并范围三段域外 的口径");
    long long e1 = hy_bit_arg(b1v, "整数位段按掩码合并范围三段域外 的界一");
    long long e2 = hy_bit_arg(b2v, "整数位段按掩码合并范围三段域外 的界二");
    long long q1 = hy_bit_arg(v1v, "整数位段按掩码合并范围三段域外 的值一");
    long long q2 = hy_bit_arg(v2v, "整数位段按掩码合并范围三段域外 的值二");
    long long q3 = hy_bit_arg(v3v, "整数位段按掩码合并范围三段域外 的值三");
    char msg[300];
    if (sa < 0) hy_error("整数位段按掩码合并范围三段域外 的起甲 不能为负");
    if (sa >= 64) hy_error("整数位段按掩码合并范围三段域外 的起甲 必须小于 64");
    if (sb < 0) hy_error("整数位段按掩码合并范围三段域外 的起乙 不能为负");
    if (sb >= 64) hy_error("整数位段按掩码合并范围三段域外 的起乙 必须小于 64");
    unsigned long long wf = 64ULL - (unsigned long long)sa;
    if ((unsigned long long)sb + wf > 64ULL) hy_error("整数位段按掩码合并范围三段域外 的起乙加宽 超出 64 位");
    if (m < 0) hy_error("整数位段按掩码合并范围三段域外 的掩码 不能为负");
    unsigned long long um = (unsigned long long)m;
    if (wf < 64ULL && (um >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三段域外 的掩码 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (st < 0) hy_error("整数位段按掩码合并范围三段域外 的起 不能为负");
    if (w2 < 0) hy_error("整数位段按掩码合并范围三段域外 的宽 不能为负");
    if ((unsigned long long)st > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三段域外 的起 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if ((unsigned long long)st + (unsigned long long)w2 > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三段域外 的起加宽 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (k < 0 || k > 4) hy_error("整数位段按掩码合并范围三段域外 的口径 只能是 0、1、2、3、4");
    if (e1 < 0) hy_error("整数位段按掩码合并范围三段域外 的界一 不能为负");
    if (e2 < 0) hy_error("整数位段按掩码合并范围三段域外 的界二 不能为负");
    if (e1 > e2) hy_error("整数位段按掩码合并范围三段域外 的界一 不能大于 界二");
    if ((unsigned long long)e2 > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三段域外 的界二 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (q1 < 0 || q1 > 1) hy_error("整数位段按掩码合并范围三段域外 的值一 只能是 0 或 1");
    if (q2 < 0 || q2 > 1) hy_error("整数位段按掩码合并范围三段域外 的值二 只能是 0 或 1");
    if (q3 < 0 || q3 > 1) hy_error("整数位段按掩码合并范围三段域外 的值三 只能是 0 或 1");
    unsigned long long ua = (unsigned long long)a, ub = (unsigned long long)b;
    unsigned long long low = 0ULL;
    if (sa > 0) low = ua & ((1ULL << (unsigned long long)sa) - 1ULL);
    unsigned long long x = ua >> (unsigned long long)sa;
    unsigned long long y = ub >> (unsigned long long)sb;
    unsigned long long z;
    if (k == 0) z = x | y;
    else if (k == 1) z = x & y;
    else if (k == 2) z = x ^ y;
    else if (k == 3) z = ~(x ^ y);
    else z = ~(x & y);
    unsigned long long rm = 0ULL;
    if (w2 > 0) {
        unsigned long long lim = w2 >= 64 ? ~0ULL : ((1ULL << (unsigned long long)w2) - 1ULL);
        rm = lim << (unsigned long long)st;
    }
    unsigned long long live = rm & um;
    z &= live;
    /* 域外 = 整个窗口 [0, wf) 里除有效位以外的位（与 T946 的 全 & ~有效 同口径）；
       三段：p < 界一 -> 值一，界一 <= p < 界二 -> 值二，p >= 界二 -> 值三。 */
    unsigned long long full = wf >= 64ULL ? ~0ULL : ((1ULL << wf) - 1ULL);
    unsigned long long idle = full & ~live;
    unsigned long long seg1 = (unsigned long long)e1 >= 64ULL ? ~0ULL : ((1ULL << (unsigned long long)e1) - 1ULL);
    unsigned long long seg2 = (unsigned long long)e2 >= 64ULL ? ~0ULL : ((1ULL << (unsigned long long)e2) - 1ULL);
    if (q1 == 1) z |= (idle & seg1 & full);
    if (q2 == 1) z |= (idle & seg2 & ~seg1 & full);
    if (q3 == 1) z |= (idle & ~seg2 & full);
    return hy_int((long long)(low | (z << (unsigned long long)sa)));
}

static HyVal hy_int_field_mask_merge_range5_fn(HyVal av, HyVal bv, HyVal sav, HyVal sbv, HyVal stv, HyVal wv, HyVal mv, HyVal kv) {
    long long a = hy_bit_arg(av, "整数位段按掩码合并范围五口径 的甲");
    long long b = hy_bit_arg(bv, "整数位段按掩码合并范围五口径 的乙");
    long long sa = hy_bit_arg(sav, "整数位段按掩码合并范围五口径 的起甲");
    long long sb = hy_bit_arg(sbv, "整数位段按掩码合并范围五口径 的起乙");
    long long st = hy_bit_arg(stv, "整数位段按掩码合并范围五口径 的起");
    long long w2 = hy_bit_arg(wv, "整数位段按掩码合并范围五口径 的宽");
    long long m = hy_bit_arg(mv, "整数位段按掩码合并范围五口径 的掩码");
    long long k = hy_bit_arg(kv, "整数位段按掩码合并范围五口径 的口径");
    char msg[300];
    if (sa < 0) hy_error("整数位段按掩码合并范围五口径 的起甲 不能为负");
    if (sa >= 64) hy_error("整数位段按掩码合并范围五口径 的起甲 必须小于 64");
    if (sb < 0) hy_error("整数位段按掩码合并范围五口径 的起乙 不能为负");
    if (sb >= 64) hy_error("整数位段按掩码合并范围五口径 的起乙 必须小于 64");
    unsigned long long wf = 64ULL - (unsigned long long)sa;
    if ((unsigned long long)sb + wf > 64ULL) hy_error("整数位段按掩码合并范围五口径 的起乙加宽 超出 64 位");
    if (m < 0) hy_error("整数位段按掩码合并范围五口径 的掩码 不能为负");
    unsigned long long um = (unsigned long long)m;
    if (wf < 64ULL && (um >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围五口径 的掩码 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (st < 0) hy_error("整数位段按掩码合并范围五口径 的起 不能为负");
    if (w2 < 0) hy_error("整数位段按掩码合并范围五口径 的宽 不能为负");
    if ((unsigned long long)st > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围五口径 的起 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if ((unsigned long long)st + (unsigned long long)w2 > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围五口径 的起加宽 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (k < 0 || k > 4) hy_error("整数位段按掩码合并范围五口径 的口径 只能是 0、1、2、3、4");
    unsigned long long ua = (unsigned long long)a, ub = (unsigned long long)b;
    unsigned long long low = 0ULL;
    if (sa > 0) low = ua & ((1ULL << (unsigned long long)sa) - 1ULL);
    unsigned long long x = ua >> (unsigned long long)sa;
    unsigned long long y = ub >> (unsigned long long)sb;
    unsigned long long z;
    if (k == 0) z = x | y;
    else if (k == 1) z = x & y;
    else if (k == 2) z = x ^ y;
    else if (k == 3) z = ~(x ^ y);
    else z = ~(x & y);
    unsigned long long rm = 0ULL;
    if (w2 > 0) {
        unsigned long long lim = w2 >= 64 ? ~0ULL : ((1ULL << (unsigned long long)w2) - 1ULL);
        rm = lim << (unsigned long long)st;
    }
    z &= (rm & um);
    return hy_int((long long)(low | (z << (unsigned long long)sa)));
}

static HyVal hy_int_field_mask_merge_range_mask_fn(HyVal av, HyVal bv, HyVal sav, HyVal sbv, HyVal stv, HyVal wv, HyVal mv, HyVal kv) {
    long long a = hy_bit_arg(av, "整数位段按掩码合并范围三口径掩码 的甲");
    long long b = hy_bit_arg(bv, "整数位段按掩码合并范围三口径掩码 的乙");
    long long sa = hy_bit_arg(sav, "整数位段按掩码合并范围三口径掩码 的起甲");
    long long sb = hy_bit_arg(sbv, "整数位段按掩码合并范围三口径掩码 的起乙");
    long long st = hy_bit_arg(stv, "整数位段按掩码合并范围三口径掩码 的起");
    long long w2 = hy_bit_arg(wv, "整数位段按掩码合并范围三口径掩码 的宽");
    long long m = hy_bit_arg(mv, "整数位段按掩码合并范围三口径掩码 的掩码");
    long long k = hy_bit_arg(kv, "整数位段按掩码合并范围三口径掩码 的口径");
    char msg[300];
    if (sa < 0) hy_error("整数位段按掩码合并范围三口径掩码 的起甲 不能为负");
    if (sa >= 64) hy_error("整数位段按掩码合并范围三口径掩码 的起甲 必须小于 64");
    if (sb < 0) hy_error("整数位段按掩码合并范围三口径掩码 的起乙 不能为负");
    if (sb >= 64) hy_error("整数位段按掩码合并范围三口径掩码 的起乙 必须小于 64");
    unsigned long long wf = 64ULL - (unsigned long long)sa;
    if ((unsigned long long)sb + wf > 64ULL) hy_error("整数位段按掩码合并范围三口径掩码 的起乙加宽 超出 64 位");
    if (m < 0) hy_error("整数位段按掩码合并范围三口径掩码 的掩码 不能为负");
    unsigned long long um = (unsigned long long)m;
    if (wf < 64ULL && (um >> wf) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三口径掩码 的掩码 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (st < 0) hy_error("整数位段按掩码合并范围三口径掩码 的起 不能为负");
    if (w2 < 0) hy_error("整数位段按掩码合并范围三口径掩码 的宽 不能为负");
    if ((unsigned long long)st > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三口径掩码 的起 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if ((unsigned long long)st + (unsigned long long)w2 > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围三口径掩码 的起加宽 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (k < 0 || k > 2) hy_error("整数位段按掩码合并范围三口径掩码 的口径 只能是 0、1、2");
    unsigned long long ua = (unsigned long long)a, ub = (unsigned long long)b;
    unsigned long long low = 0ULL;
    if (sa > 0) low = ua & ((1ULL << (unsigned long long)sa) - 1ULL);
    unsigned long long x = ua >> (unsigned long long)sa;
    unsigned long long y = ub >> (unsigned long long)sb;
    unsigned long long z;
    if (k == 0) z = x | y;
    else if (k == 1) z = x & y;
    else z = x ^ y;
    unsigned long long rm = 0ULL;
    if (w2 > 0) {
        unsigned long long lim = w2 >= 64 ? ~0ULL : ((1ULL << (unsigned long long)w2) - 1ULL);
        rm = lim << (unsigned long long)st;
    }
    z &= (rm & um);
    return hy_int((long long)(low | (z << (unsigned long long)sa)));
}

/* T940：按掩码合并的范围版 —— T938 的口径合并收窄到子区间 [起, 起+宽)（掩码 = 该区间全 1），区间外的位一律清 0。 */
static HyVal hy_int_field_mask_merge_range_fn(HyVal av, HyVal bv, HyVal sav, HyVal sbv, HyVal stv, HyVal wv, HyVal kv) {
    long long a = hy_bit_arg(av, "整数位段按掩码合并范围 的甲");
    long long b = hy_bit_arg(bv, "整数位段按掩码合并范围 的乙");
    long long sa = hy_bit_arg(sav, "整数位段按掩码合并范围 的起甲");
    long long sb = hy_bit_arg(sbv, "整数位段按掩码合并范围 的起乙");
    long long st = hy_bit_arg(stv, "整数位段按掩码合并范围 的起");
    long long w2 = hy_bit_arg(wv, "整数位段按掩码合并范围 的宽");
    long long k = hy_bit_arg(kv, "整数位段按掩码合并范围 的口径");
    char msg[300];
    if (sa < 0) hy_error("整数位段按掩码合并范围 的起甲 不能为负");
    if (sa >= 64) hy_error("整数位段按掩码合并范围 的起甲 必须小于 64");
    if (sb < 0) hy_error("整数位段按掩码合并范围 的起乙 不能为负");
    if (sb >= 64) hy_error("整数位段按掩码合并范围 的起乙 必须小于 64");
    unsigned long long wf = 64ULL - (unsigned long long)sa;
    if ((unsigned long long)sb + wf > 64ULL) hy_error("整数位段按掩码合并范围 的起乙加宽 超出 64 位");
    if (st < 0) hy_error("整数位段按掩码合并范围 的起 不能为负");
    if (w2 < 0) hy_error("整数位段按掩码合并范围 的宽 不能为负");
    if ((unsigned long long)st > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围 的起 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if ((unsigned long long)st + (unsigned long long)w2 > wf) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并范围 的起加宽 超出可用宽度（可用 %llu 位）", wf);
        hy_error(msg);
    }
    if (k < 0 || k > 2) hy_error("整数位段按掩码合并范围 的口径 只能是 0、1、2");
    unsigned long long ua = (unsigned long long)a, ub = (unsigned long long)b;
    unsigned long long low = 0ULL;
    if (sa > 0) low = ua & ((1ULL << (unsigned long long)sa) - 1ULL);
    unsigned long long x = ua >> (unsigned long long)sa;
    unsigned long long y = ub >> (unsigned long long)sb;
    unsigned long long z;
    if (k == 0) z = x | y;
    else if (k == 1) z = x & y;
    else z = x ^ y;
    unsigned long long rm = 0ULL;
    if (w2 > 0) {
        unsigned long long lim = w2 >= 64 ? ~0ULL : ((1ULL << (unsigned long long)w2) - 1ULL);
        rm = lim << (unsigned long long)st;
    }
    z &= rm;
    return hy_int((long long)(low | (z << (unsigned long long)sa)));
}

/* T938：按掩码合并位段的三口径版（口径 0 或 / 1 与 / 2 异），口径 0 时与 T936 合并逐位相同。 */
static HyVal hy_int_field_mask_merge3_fn(HyVal av, HyVal bv, HyVal sav, HyVal sbv, HyVal mv, HyVal kv) {
    long long a = hy_bit_arg(av, "整数位段按掩码合并三口径 的甲");
    long long b = hy_bit_arg(bv, "整数位段按掩码合并三口径 的乙");
    long long sa = hy_bit_arg(sav, "整数位段按掩码合并三口径 的起甲");
    long long sb = hy_bit_arg(sbv, "整数位段按掩码合并三口径 的起乙");
    long long m = hy_bit_arg(mv, "整数位段按掩码合并三口径 的掩码");
    long long k = hy_bit_arg(kv, "整数位段按掩码合并三口径 的口径");
    char msg[300];
    if (sa < 0) hy_error("整数位段按掩码合并三口径 的起甲 不能为负");
    if (sa >= 64) hy_error("整数位段按掩码合并三口径 的起甲 必须小于 64");
    if (sb < 0) hy_error("整数位段按掩码合并三口径 的起乙 不能为负");
    if (sb >= 64) hy_error("整数位段按掩码合并三口径 的起乙 必须小于 64");
    unsigned long long w = 64ULL - (unsigned long long)sa;
    if ((unsigned long long)sb + w > 64ULL) hy_error("整数位段按掩码合并三口径 的起乙加宽 超出 64 位");
    if (m < 0) hy_error("整数位段按掩码合并三口径 的掩码 不能为负");
    unsigned long long um = (unsigned long long)m;
    if (w < 64ULL && (um >> w) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并三口径 的掩码 超出可用宽度（可用 %llu 位）", w);
        hy_error(msg);
    }
    if (k < 0 || k > 2) hy_error("整数位段按掩码合并三口径 的口径 只能是 0、1、2");
    unsigned long long ua = (unsigned long long)a, ub = (unsigned long long)b;
    unsigned long long low = 0ULL;
    if (sa > 0) low = ua & ((1ULL << (unsigned long long)sa) - 1ULL);
    unsigned long long x = ua >> (unsigned long long)sa;
    unsigned long long y = ub >> (unsigned long long)sb;
    unsigned long long z;
    if (k == 0) z = x | y;
    else if (k == 1) z = x & y;
    else z = x ^ y;
    z &= um;
    return hy_int((long long)(low | (z << (unsigned long long)sa)));
}

/* T936：按掩码合并两段 —— 掩码点名的位取 甲[起甲+p] | 乙[起乙+p]，掩码外清 0，[0,起甲) 保留甲。 */
static HyVal hy_int_field_mask_merge_fn(HyVal av, HyVal bv, HyVal sav, HyVal sbv, HyVal mv) {
    long long a = hy_bit_arg(av, "整数位段按掩码合并 的甲");
    long long b = hy_bit_arg(bv, "整数位段按掩码合并 的乙");
    long long sa = hy_bit_arg(sav, "整数位段按掩码合并 的起甲");
    long long sb = hy_bit_arg(sbv, "整数位段按掩码合并 的起乙");
    long long m = hy_bit_arg(mv, "整数位段按掩码合并 的掩码");
    char msg[300];
    if (sa < 0) hy_error("整数位段按掩码合并 的起甲 不能为负");
    if (sa >= 64) hy_error("整数位段按掩码合并 的起甲 必须小于 64");
    if (sb < 0) hy_error("整数位段按掩码合并 的起乙 不能为负");
    if (sb >= 64) hy_error("整数位段按掩码合并 的起乙 必须小于 64");
    unsigned long long w = 64ULL - (unsigned long long)sa;
    if ((unsigned long long)sb + w > 64ULL) hy_error("整数位段按掩码合并 的起乙加宽 超出 64 位");
    if (m < 0) hy_error("整数位段按掩码合并 的掩码 不能为负");
    unsigned long long um = (unsigned long long)m;
    if (w < 64ULL && (um >> w) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码合并 的掩码 超出可用宽度（可用 %llu 位）", w);
        hy_error(msg);
    }
    unsigned long long ua = (unsigned long long)a, ub = (unsigned long long)b;
    unsigned long long low = 0ULL;
    if (sa > 0) low = ua & ((1ULL << (unsigned long long)sa) - 1ULL);
    unsigned long long merged = ((ua >> (unsigned long long)sa) | (ub >> (unsigned long long)sb)) & um;
    return hy_int((long long)(low | (merged << (unsigned long long)sa)));
}

/* T934：按掩码展开位段（T932 压缩的逆运算）—— 把 [起, 起+个数) 的连续位按 k 序摊回掩码位。 */
static HyVal hy_int_field_mask_unpack_fn(HyVal av, HyVal sv, HyVal mv) {
    long long a = hy_bit_arg(av, "整数位段按掩码展开 的甲");
    long long s = hy_bit_arg(sv, "整数位段按掩码展开 的起");
    long long m = hy_bit_arg(mv, "整数位段按掩码展开 的掩码");
    char msg[300];
    if (s < 0) hy_error("整数位段按掩码展开 的起 不能为负");
    if (s >= 64) hy_error("整数位段按掩码展开 的起 必须小于 64");
    if (m < 0) hy_error("整数位段按掩码展开 的掩码 不能为负");
    unsigned long long w = 64ULL - (unsigned long long)s;
    unsigned long long um = (unsigned long long)m;
    if (w < 64ULL && (um >> w) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码展开 的掩码 超出可用宽度（可用 %llu 位）", w);
        hy_error(msg);
    }
    unsigned long long u = (unsigned long long)a;
    unsigned long long low = 0ULL;
    if (s > 0) low = u & ((1ULL << (unsigned long long)s) - 1ULL);
    unsigned long long k = 0ULL, p;
    for (p = 0; p < w; p++) {
        if ((um >> p) & 1ULL) {
            unsigned long long src = (unsigned long long)s + k;
            if (src < 64ULL && ((u >> src) & 1ULL)) {
                low |= (1ULL << ((unsigned long long)s + p));
            }
            k++;
        }
    }
    return hy_int((long long)low);
}

/* T932：按掩码压缩位段（PEXT 式）—— 掩码为 1 的位按序挤到 [起, 起+个数)，其余清 0，[0,起) 保留。 */
static HyVal hy_int_field_mask_pack_fn(HyVal av, HyVal sv, HyVal mv) {
    long long a = hy_bit_arg(av, "整数位段按掩码压缩 的甲");
    long long s = hy_bit_arg(sv, "整数位段按掩码压缩 的起");
    long long m = hy_bit_arg(mv, "整数位段按掩码压缩 的掩码");
    char msg[300];
    if (s < 0) hy_error("整数位段按掩码压缩 的起 不能为负");
    if (s >= 64) hy_error("整数位段按掩码压缩 的起 必须小于 64");
    if (m < 0) hy_error("整数位段按掩码压缩 的掩码 不能为负");
    unsigned long long w = 64ULL - (unsigned long long)s;
    unsigned long long um = (unsigned long long)m;
    if (w < 64ULL && (um >> w) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码压缩 的掩码 超出可用宽度（可用 %llu 位）", w);
        hy_error(msg);
    }
    unsigned long long u = (unsigned long long)a;
    unsigned long long low = 0ULL;
    if (s > 0) low = u & ((1ULL << (unsigned long long)s) - 1ULL);
    unsigned long long j = (unsigned long long)s, k;
    for (k = 0; k < w; k++) {
        if ((um >> k) & 1ULL) {
            if ((u >> ((unsigned long long)s + k)) & 1ULL) low |= (1ULL << j);
            j++;
        }
    }
    return hy_int((long long)low);
}

/* T930：按掩码循环移位 —— 掩码点名的位按序抽出、循环左移 步 位后写回，其余位不动。
   宽 = 64 - 起；步 对位数取模；掩码里没有 1 时原样返回。 */
static HyVal hy_int_field_mask_rot_fn(HyVal av, HyVal sv, HyVal wv, HyVal stv, HyVal mv) {
    long long a = hy_bit_arg(av, "整数位段按掩码循环移位 的甲");
    long long s = hy_bit_arg(sv, "整数位段按掩码循环移位 的起");
    long long w = hy_bit_arg(wv, "整数位段按掩码循环移位 的宽");
    long long step = hy_bit_arg(stv, "整数位段按掩码循环移位 的步");
    long long m = hy_bit_arg(mv, "整数位段按掩码循环移位 的掩码");
    char msg[300];
    if (s < 0) hy_error("整数位段按掩码循环移位 的起 不能为负");
    if (s >= 64) hy_error("整数位段按掩码循环移位 的起 必须小于 64");
    if (w < 1) hy_error("整数位段按掩码循环移位 的宽 必须至少 1");
    if (s + w > 64) hy_error("整数位段按掩码循环移位 的起加宽 不能超过 64");
    if (m < 0) hy_error("整数位段按掩码循环移位 的掩码 不能为负");
    if (w < 64 && ((unsigned long long)m >> (unsigned long long)w) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码循环移位 的掩码 超出可用宽度（可用 %lld 位）", w);
        hy_error(msg);
    }
    unsigned long long u = (unsigned long long)a, um = (unsigned long long)m;
    int pos[64], seq[64], tmp[64], n = 0, k;
    for (k = 0; k < (int)w; k++) {
        if ((um >> k) & 1ULL) pos[n++] = (int)s + k;
    }
    if (n == 0) return hy_int((long long)u);
    long long st = step % (long long)n;
    if (st < 0) st += (long long)n;
    for (k = 0; k < n; k++) seq[k] = (int)((u >> pos[k]) & 1ULL);
    for (k = 0; k < n; k++) tmp[k] = seq[(int)((k + st) % n)];
    for (k = 0; k < n; k++) {
        if (tmp[k]) u |= (1ULL << pos[k]);
        else u &= ~(1ULL << pos[k]);
    }
    return hy_int((long long)u);
}

/* T928：按掩码交换位段 —— 掩码为 1 的位在甲/乙之间互换，其余位两边都不动。
   宽 = 64 - max(起甲, 起乙)；掩码越界直接报错。 */
static HyVal hy_int_field_mask_swap_fn(HyVal av, HyVal bv, HyVal sa, HyVal sb, HyVal mv) {
    long long a = hy_bit_arg(av, "整数位段按掩码交换 的甲");
    long long b = hy_bit_arg(bv, "整数位段按掩码交换 的乙");
    long long s_a = hy_bit_arg(sa, "整数位段按掩码交换 的甲起");
    long long s_b = hy_bit_arg(sb, "整数位段按掩码交换 的乙起");
    long long m = hy_bit_arg(mv, "整数位段按掩码交换 的掩码");
    char msg[300];
    if (s_a < 0) hy_error("整数位段按掩码交换 的甲起 不能为负");
    if (s_a >= 64) hy_error("整数位段按掩码交换 的甲起 必须小于 64");
    if (s_b < 0) hy_error("整数位段按掩码交换 的乙起 不能为负");
    if (s_b >= 64) hy_error("整数位段按掩码交换 的乙起 必须小于 64");
    if (m < 0) hy_error("整数位段按掩码交换 的掩码 不能为负");
    unsigned long long width = 64ULL - (unsigned long long)(s_a > s_b ? s_a : s_b);
    unsigned long long um = (unsigned long long)m;
    if (width < 64ULL && (um >> width) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码交换 的掩码 超出可用宽度（可用 %llu 位）", width);
        hy_error(msg);
    }
    unsigned long long ua = (unsigned long long)a, ub = (unsigned long long)b;
    unsigned long long k;
    for (k = 0; k < width; k++) {
        if ((um >> k) & 1ULL) {
            unsigned long long pa = (unsigned long long)(s_a + (long long)k);
            unsigned long long pb = (unsigned long long)(s_b + (long long)k);
            unsigned long long ba = (ua >> pa) & 1ULL, bb = (ub >> pb) & 1ULL;
            if (ba != bb) {
                ua ^= (1ULL << pa);
                ub ^= (1ULL << pb);
            }
        }
    }
    HyVal out = hy_list();
    hy_list_push(out, hy_int((long long)ua));
    hy_list_push(out, hy_int((long long)ub));
    return out;
}

/* T926：按掩码拷贝位段 —— 只搬掩码为 1 的位，甲 不动，乙 其余位保持原值。
   宽 = 64 - max(起甲, 起乙)；掩码有超出宽的位直接报错，不静默截断。 */
static HyVal hy_int_field_mask_copy_fn(HyVal av, HyVal bv, HyVal sa, HyVal sb, HyVal mv) {
    long long a = hy_bit_arg(av, "整数位段按掩码拷贝 的甲");
    long long b = hy_bit_arg(bv, "整数位段按掩码拷贝 的乙");
    long long s_a = hy_bit_arg(sa, "整数位段按掩码拷贝 的甲起");
    long long s_b = hy_bit_arg(sb, "整数位段按掩码拷贝 的乙起");
    long long m = hy_bit_arg(mv, "整数位段按掩码拷贝 的掩码");
    char msg[300];
    if (s_a < 0) hy_error("整数位段按掩码拷贝 的甲起 不能为负");
    if (s_a >= 64) hy_error("整数位段按掩码拷贝 的甲起 必须小于 64");
    if (s_b < 0) hy_error("整数位段按掩码拷贝 的乙起 不能为负");
    if (s_b >= 64) hy_error("整数位段按掩码拷贝 的乙起 必须小于 64");
    if (m < 0) hy_error("整数位段按掩码拷贝 的掩码 不能为负");
    unsigned long long width = 64ULL - (unsigned long long)(s_a > s_b ? s_a : s_b);
    unsigned long long um = (unsigned long long)m;
    if (width < 64ULL && (um >> width) != 0ULL) {
        snprintf(msg, sizeof msg, "整数位段按掩码拷贝 的掩码 超出可用宽度（可用 %llu 位）", width);
        hy_error(msg);
    }
    unsigned long long ua = (unsigned long long)a, nb = (unsigned long long)b;
    unsigned long long k;
    for (k = 0; k < width; k++) {
        if ((um >> k) & 1ULL) {
            unsigned long long bit = (ua >> (unsigned long long)(s_a + (long long)k)) & 1ULL;
            unsigned long long pos = (unsigned long long)(s_b + (long long)k);
            nb = (nb & ~(1ULL << pos)) | (bit << pos);
        }
    }
    HyVal out = hy_list();
    hy_list_push(out, hy_int((long long)ua));
    hy_list_push(out, hy_int((long long)nb));
    return out;
}

/* T889：把 [起, 起+宽) 内的位序整体反转（镜像），其余位保留；宽 1 恒等，宽 64 起 0 等于位逆转 */
static HyVal hy_int_field_mirror_fn(HyVal vv, HyVal s, HyVal w) {
    long long v = hy_bit_arg(vv, "整数位段镜像");
    unsigned long long pack = hy_field_pos(s, w, "整数位段镜像");
    unsigned long long st = pack / 1000, wd = pack % 1000;
    unsigned long long mask = wd == 64 ? ~0ULL : ((1ULL << wd) - 1ULL);
    unsigned long long u = (unsigned long long)v;
    unsigned long long seg = (u >> st) & mask;
    unsigned long long rev = 0, i;
    for (i = 0; i < wd; i++) {
        if ((seg >> i) & 1ULL) rev |= 1ULL << (wd - 1 - i);
    }
    return hy_int((long long)((u & ~(mask << st)) | ((rev & mask) << st)));
}

/* T913 整数位段计数：数 [起, 起+宽) 段内 1 的个数（popcount 的段内版），返回 0..宽 */
static HyVal hy_int_field_popcount_fn(HyVal vv, HyVal s, HyVal w) {
    long long v = hy_bit_arg(vv, "整数位段计数");
    unsigned long long pack = hy_field_pos(s, w, "整数位段计数");
    unsigned long long st = pack / 1000, wd = pack % 1000;
    unsigned long long mask = wd == 64 ? ~0ULL : ((1ULL << wd) - 1ULL);
    unsigned long long seg = ((unsigned long long)v >> st) & mask;
    long long n = 0;
    while (seg) { seg &= seg - 1ULL; n++; }
    return hy_int(n);
}

/* T891 整数位段压缩：抽走 [起, 起+宽) 后合缝，高位那截下落 宽 位，低位原样 */
static HyVal hy_int_field_compress_fn(HyVal vv, HyVal s, HyVal w) {
    long long v = hy_bit_arg(vv, "整数位段压缩");
    unsigned long long pack = hy_field_pos(s, w, "整数位段压缩");
    unsigned long long st = pack / 1000, wd = pack % 1000;
    unsigned long long u = (unsigned long long)v;
    unsigned long long low = st == 0 ? 0ULL : (u & ((1ULL << st) - 1ULL));
    unsigned long long high = (st + wd >= 64ULL) ? 0ULL : (u >> (st + wd));
    return hy_int((long long)((high << st) | low));
}

/* T894 整数位段展开：在 [起, 起+宽) 处插 宽 个 0，高位那截上抬 宽 位（超 64 位截断） */
static HyVal hy_int_field_expand_fn(HyVal vv, HyVal s, HyVal w) {
    long long v = hy_bit_arg(vv, "整数位段展开");
    unsigned long long pack = hy_field_pos(s, w, "整数位段展开");
    unsigned long long st = pack / 1000, wd = pack % 1000;
    unsigned long long u = (unsigned long long)v;
    unsigned long long low = st == 0 ? 0ULL : (u & ((1ULL << st) - 1ULL));
    unsigned long long high = (st + wd >= 64ULL) ? 0ULL : ((u >> st) << (st + wd));
    return hy_int((long long)(high | low));
}

/* T897 整数位段替换：把 [起, 起+宽) 换成 新值 的低 宽 位位串；新值 按无符号位串校验（0 .. 2^宽-1） */
static HyVal hy_int_field_replace_fn(HyVal vv, HyVal s, HyVal w, HyVal nv) {
    long long v = hy_bit_arg(vv, "整数位段替换");
    unsigned long long pack = hy_field_pos(s, w, "整数位段替换");
    long long nn = hy_bit_arg(nv, "整数位段替换 的新值");
    unsigned long long st = pack / 1000, wd = pack % 1000;
    unsigned long long mask = wd == 64 ? ~0ULL : ((1ULL << wd) - 1ULL);
    if (wd < 64) {
        unsigned long long hi = mask;
        if (nn < 0 || (unsigned long long)nn > hi) {
            char msg[320];
            snprintf(msg, sizeof msg,
                     "整数位段替换 的新值 超出 %llu 位无符号范围（新值 %lld，范围 0..%llu）",
                     wd, nn, hi);
            hy_error(msg);
        }
    }
    unsigned long long u = (unsigned long long)v;
    unsigned long long low = st == 0 ? 0ULL : (u & ((1ULL << st) - 1ULL));
    unsigned long long high = (st + wd >= 64ULL) ? 0ULL : ((u >> (st + wd)) << (st + wd));
    unsigned long long cleared = high | low;
    return hy_int((long long)(cleared | (((unsigned long long)nn & mask) << st)));
}

/* T900 整数位段循环移位：把 [起, 起+宽) 当成 宽 位小滚筒循环左移 位 位（负数右滚，按 mod 宽 归一），段外位不动 */
static HyVal hy_int_field_rotl_fn(HyVal vv, HyVal s, HyVal w, HyVal nv) {
    long long v = hy_bit_arg(vv, "整数位段循环移位");
    unsigned long long pack = hy_field_pos(s, w, "整数位段循环移位");
    long long nn = hy_bit_arg(nv, "整数位段循环移位 的位");
    unsigned long long st = pack / 1000, wd = pack % 1000;
    unsigned long long mask = wd == 64 ? ~0ULL : ((1ULL << wd) - 1ULL);
    unsigned long long u = (unsigned long long)v;
    unsigned long long seg = (u >> st) & mask;
    long long k = nn % (long long)wd;
    if (k < 0) k += (long long)wd;
    if (k != 0) {
        unsigned long long sh = (unsigned long long)k;
        seg = ((seg << sh) | (seg >> (wd - sh))) & mask;
    }
    return hy_int((long long)((u & ~(mask << st)) | (seg << st)));
}

/* T903 整数位段扩散：值 的低 宽 位按步长摊开，低第 i 位 → 位置 起 + i*步；其余位不动 */
static HyVal hy_int_field_spread_fn(HyVal vv, HyVal s, HyVal w, HyVal dv) {
    char msg[300];
    long long v = hy_bit_arg(vv, "整数位段扩散");
    unsigned long long pack = hy_field_pos(s, w, "整数位段扩散");
    long long d = hy_bit_arg(dv, "整数位段扩散 的步");
    unsigned long long st = pack / 1000, wd = pack % 1000;
    if (d < 1) {
        snprintf(msg, sizeof msg, "整数位段扩散 的步 必须大于等于 1，实际是 %lld", d);
        hy_error(msg);
    }
    long long last = (long long)st + ((long long)wd - 1) * d;
    if (last > 63) {
        snprintf(msg, sizeof msg, "整数位段扩散 的起加跨度 超出 64 位（起 %lld，宽 %lld，步 %lld，末位 %lld）",
                 (long long)st, (long long)wd, d, last);
        hy_error(msg);
    }
    unsigned long long mask = wd == 64 ? ~0ULL : ((1ULL << wd) - 1ULL);
    unsigned long long u = (unsigned long long)v;
    unsigned long long seg = u & mask;
    long long i;
    for (i = 0; i < (long long)wd; i++) {
        unsigned long long pos = st + (unsigned long long)i * (unsigned long long)d;
        u &= ~(1ULL << pos);
        if ((seg >> i) & 1ULL) u |= (1ULL << pos);
    }
    return hy_int((long long)u);
}

/* T906 整数位段独占：先清整个跨度 [起, 起+(宽-1)*步]，再把低 宽 位按步长摊进去，跨度外位不动 */
static HyVal hy_int_field_exclusive_fn(HyVal vv, HyVal s, HyVal w, HyVal dv) {
    char msg[300];
    long long v = hy_bit_arg(vv, "整数位段独占");
    unsigned long long pack = hy_field_pos(s, w, "整数位段独占");
    long long d = hy_bit_arg(dv, "整数位段独占 的步");
    unsigned long long st = pack / 1000, wd = pack % 1000;
    if (d < 1) {
        snprintf(msg, sizeof msg, "整数位段独占 的步 必须大于等于 1，实际是 %lld", d);
        hy_error(msg);
    }
    long long last = (long long)st + ((long long)wd - 1) * d;
    if (last > 63) {
        snprintf(msg, sizeof msg, "整数位段独占 的起加跨度 超出 64 位（起 %lld，宽 %lld，步 %lld，末位 %lld）",
                 (long long)st, (long long)wd, d, last);
        hy_error(msg);
    }
    unsigned long long mask = wd == 64 ? ~0ULL : ((1ULL << wd) - 1ULL);
    unsigned long long u = (unsigned long long)v;
    unsigned long long seg = u & mask;
    long long span = last - (long long)st + 1;
    unsigned long long spanmask = span >= 64 ? ~0ULL : (((1ULL << span) - 1ULL) << st);
    u &= ~spanmask;
    long long i;
    for (i = 0; i < (long long)wd; i++) {
        unsigned long long pos = st + (unsigned long long)i * (unsigned long long)d;
        if ((seg >> i) & 1ULL) u |= (1ULL << pos);
    }
    return hy_int((long long)u);
}

/* T905 整数位段聚拢：从 起 起每隔 步 读一位共 宽 个，按读取顺序压成低 宽 位 */
static HyVal hy_int_field_gather_fn(HyVal vv, HyVal s, HyVal w, HyVal dv) {
    char msg[300];
    long long v = hy_bit_arg(vv, "整数位段聚拢");
    unsigned long long pack = hy_field_pos(s, w, "整数位段聚拢");
    long long d = hy_bit_arg(dv, "整数位段聚拢 的步");
    unsigned long long st = pack / 1000, wd = pack % 1000;
    if (d < 1) {
        snprintf(msg, sizeof msg, "整数位段聚拢 的步 必须大于等于 1，实际是 %lld", d);
        hy_error(msg);
    }
    long long last = (long long)st + ((long long)wd - 1) * d;
    if (last > 63) {
        snprintf(msg, sizeof msg, "整数位段聚拢 的起加跨度 超出 64 位（起 %lld，宽 %lld，步 %lld，末位 %lld）",
                 (long long)st, (long long)wd, d, last);
        hy_error(msg);
    }
    unsigned long long u = (unsigned long long)v;
    unsigned long long r = 0;
    long long i;
    for (i = 0; i < (long long)wd; i++) {
        unsigned long long pos = st + (unsigned long long)i * (unsigned long long)d;
        if ((u >> pos) & 1ULL) r |= (1ULL << i);
    }
    return hy_int((long long)r);
}

/* ---------- T139 循环左移 / 循环右移（64 位无符号循环，结果按有符号解释） ---------- */
static unsigned long long hy_rot_n(HyVal v, const char *name) {
    char msg[220];
    long long n = hy_bit_arg(v, name);
    if (n < 0) { snprintf(msg, sizeof msg, "循环移位位数不能为负，实际是 %lld", n); hy_error(msg); }
    if (n >= 64) { snprintf(msg, sizeof msg, "循环移位位数必须小于 64，实际是 %lld", n); hy_error(msg); }
    return (unsigned long long)n;
}

static HyVal hy_rotl(HyVal a, HyVal b) {
    long long x = hy_bit_arg(a, "循环左移");
    unsigned long long n = hy_rot_n(b, "循环左移");
    unsigned long long u = (unsigned long long)x;
    if (n != 0) u = (u << n) | (u >> (64 - n));
    return hy_int((long long)u);
}

static HyVal hy_rotr(HyVal a, HyVal b) {
    long long x = hy_bit_arg(a, "循环右移");
    unsigned long long n = hy_rot_n(b, "循环右移");
    unsigned long long u = (unsigned long long)x;
    if (n != 0) u = (u >> n) | (u << (64 - n));
    return hy_int((long long)u);
}

/* T143 位计数三件套：前导零 / 末尾零 / 置位数（64 位无符号；0 的前导零与末尾零定义为 64） */
static HyVal hy_clz(HyVal a) {
    long long x = hy_bit_arg(a, "前导零数");
    unsigned long long u = (unsigned long long)x;
    if (u == 0) return hy_int(64);
    return hy_int((long long)__builtin_clzll(u));
}

static HyVal hy_ctz(HyVal a) {
    long long x = hy_bit_arg(a, "末尾零数");
    unsigned long long u = (unsigned long long)x;
    if (u == 0) return hy_int(64);
    return hy_int((long long)__builtin_ctzll(u));
}

static HyVal hy_popcount(HyVal a) {
    long long x = hy_bit_arg(a, "位数统计");
    return hy_int((long long)__builtin_popcountll((unsigned long long)x));
}

/* T147 无符号右移 / 字节反转 / 位反转（64 位按无符号位型算，结果按有符号解释） */
static HyVal hy_shru(HyVal a, HyVal b) {
    long long x = hy_bit_arg(a, "无符号右移");
    long long n = hy_shift_n(b, "无符号右移");
    return hy_int((long long)(((unsigned long long)x) >> n));
}

static HyVal hy_bswap(HyVal a) {
    long long x = hy_bit_arg(a, "字节反转");
    return hy_int((long long)__builtin_bswap64((unsigned long long)x));
}

static unsigned long long hy_bitrev64(unsigned long long u) {
    u = ((u >> 1) & 0x5555555555555555ULL) | ((u & 0x5555555555555555ULL) << 1);
    u = ((u >> 2) & 0x3333333333333333ULL) | ((u & 0x3333333333333333ULL) << 2);
    u = ((u >> 4) & 0x0F0F0F0F0F0F0F0FULL) | ((u & 0x0F0F0F0F0F0F0F0FULL) << 4);
    u = __builtin_bswap64(u);
    return u;
}

static HyVal hy_bitrev(HyVal a) {
    long long x = hy_bit_arg(a, "位反转");
    return hy_int((long long)hy_bitrev64((unsigned long long)x));
}

/* T151 无符号整除 / 无符号取余 / 无符号比较（64 位按无符号位型算，结果按有符号位型解释） */
static HyVal hy_udiv(HyVal a, HyVal b) {
    long long x = hy_bit_arg(a, "无符号除法 的甲");
    long long y = hy_bit_arg(b, "无符号除法 的乙");
    unsigned long long uy = (unsigned long long)y;
    if (uy == 0) hy_error("无符号除法 的乙 不能为 0");
    return hy_int((long long)(((unsigned long long)x) / uy));
}

static HyVal hy_urem(HyVal a, HyVal b) {
    long long x = hy_bit_arg(a, "无符号取余 的甲");
    long long y = hy_bit_arg(b, "无符号取余 的乙");
    unsigned long long uy = (unsigned long long)y;
    if (uy == 0) hy_error("无符号取余 的乙 不能为 0");
    return hy_int((long long)(((unsigned long long)x) % uy));
}

static HyVal hy_ucmp(HyVal a, HyVal b) {
    long long x = hy_bit_arg(a, "无符号比较 的甲");
    long long y = hy_bit_arg(b, "无符号比较 的乙");
    unsigned long long ux = (unsigned long long)x, uy = (unsigned long long)y;
    if (ux < uy) return hy_int(-1);
    if (ux > uy) return hy_int(1);
    return hy_int(0);
}

/* T155：饱和算术，溢出就钳到 int64 端点 */
static HyVal hy_sat_add(HyVal a, HyVal b) {
    long long x = hy_bit_arg(a, "饱和加 的甲");
    long long y = hy_bit_arg(b, "饱和加 的乙");
    long long r;
    if (__builtin_add_overflow(x, y, &r)) return hy_int(y > 0 ? 9223372036854775807LL : (-9223372036854775807LL - 1));
    return hy_int(r);
}
static HyVal hy_sat_sub(HyVal a, HyVal b) {
    long long x = hy_bit_arg(a, "饱和减 的甲");
    long long y = hy_bit_arg(b, "饱和减 的乙");
    long long r;
    if (__builtin_sub_overflow(x, y, &r)) return hy_int(y < 0 ? 9223372036854775807LL : (-9223372036854775807LL - 1));
    return hy_int(r);
}
static HyVal hy_sat_mul(HyVal a, HyVal b) {
    long long x = hy_bit_arg(a, "饱和乘 的甲");
    long long y = hy_bit_arg(b, "饱和乘 的乙");
    long long r;
    if (__builtin_mul_overflow(x, y, &r)) {
        int neg = (x < 0) != (y < 0);
        return hy_int(neg ? (-9223372036854775807LL - 1) : 9223372036854775807LL);
    }
    return hy_int(r);
}

/* T159：64×64 无符号积的高 / 低 64 位（结果按有符号位型解释） */
static HyVal hy_mulhi(HyVal a, HyVal b) {
    long long x = hy_bit_arg(a, "乘积高位 的甲");
    long long y = hy_bit_arg(b, "乘积高位 的乙");
    unsigned __int128 p = (unsigned __int128)(unsigned long long)x * (unsigned long long)y;
    return hy_int((long long)(unsigned long long)(p >> 64));
}

static HyVal hy_mullo(HyVal a, HyVal b) {
    long long x = hy_bit_arg(a, "乘积低位 的甲");
    long long y = hy_bit_arg(b, "乘积低位 的乙");
    unsigned __int128 p = (unsigned __int128)(unsigned long long)x * (unsigned long long)y;
    return hy_int((long long)(unsigned long long)p);
}

/* T164：64 位整数平方根（向下取整，负数报错）；逐位求根，不依赖浮点 */
/* T855 整数对数2：floor(log2 n)，n ≥ 1 */
static HyVal hy_int_log10(HyVal a) {
    long long x = hy_bit_arg(a, "整数对数十");
    if (x < 1) {
        char buf[160];
        snprintf(buf, sizeof buf, "整数对数十 的值 必须 ≥ 1，实际是 %lld", x);
        hy_error(buf);
    }
    long long r = 0;
    while (x >= 10) {
        x /= 10;
        r += 1;
    }
    return hy_int(r);
}

static HyVal hy_int_clz(HyVal a) {
    long long x = hy_bit_arg(a, "整数前导零");
    if (x < 0) {
        char buf[160];
        snprintf(buf, sizeof buf, "整数前导零 的值 必须 ≥ 0，实际是 %lld", x);
        hy_error(buf);
    }
    unsigned long long n = (unsigned long long)x;
    if (n == 0) return hy_int(64);
    long long r = 0;
    while (!(n & 0x8000000000000000ULL)) {
        n <<= 1;
        r += 1;
    }
    return hy_int(r);
}

static HyVal hy_int_bitrev(HyVal a) {
    long long x = hy_bit_arg(a, "整数位逆转");
    if (x < 0) {
        char buf[160];
        snprintf(buf, sizeof buf, "整数位逆转 的值 必须 ≥ 0，实际是 %lld", x);
        hy_error(buf);
    }
    unsigned long long n = (unsigned long long)x;
    unsigned long long r = 0;
    long long i = 0;
    while (i < 64) {
        r = (r << 1) | (n & 1ULL);
        n >>= 1;
        i += 1;
    }
    return hy_int((long long)r);
}

static HyVal hy_int_bswap(HyVal a) {
    long long x = hy_bit_arg(a, "整数字节交换");
    unsigned long long n = (unsigned long long)x;
    unsigned long long r = 0;
    r |= (n & 0x00000000000000FFULL) << 56;
    r |= (n & 0x000000000000FF00ULL) << 40;
    r |= (n & 0x0000000000FF0000ULL) << 24;
    r |= (n & 0x00000000FF000000ULL) << 8;
    r |= (n & 0x000000FF00000000ULL) >> 8;
    r |= (n & 0x0000FF0000000000ULL) >> 24;
    r |= (n & 0x00FF000000000000ULL) >> 40;
    r |= (n & 0xFF00000000000000ULL) >> 56;
    return hy_int((long long)r);
}

/* T873：本机内存字节序（1 小端 / 0 大端）——直接看 16 位整数 1 的第一个字节 */
static HyVal hy_int_byte_order(void) {
    unsigned short w = 1;
    unsigned char *p = (unsigned char *)&w;
    return hy_int(p[0] == 1 ? 1LL : 0LL);
}

/* T873：64 位补码位型的第 k 个字节（小端=1 时 k=0 是最低有效字节） */
static HyVal hy_int_byte_at(HyVal a, HyVal b, HyVal c) {
    long long x = hy_bit_arg(a, "整数取字节");
    long long k = hy_bit_arg(b, "整数取字节");
    long long f = hy_bit_arg(c, "整数取字节");
    if (k < 0 || k > 7) {
        char buf[160];
        snprintf(buf, sizeof buf, "整数取字节 的序号 必须在 0..7，实际是 %lld", k);
        hy_error(buf);
    }
    if (f != 0 && f != 1) {
        char buf[160];
        snprintf(buf, sizeof buf, "整数取字节 的小端标记 只能是 0 或 1，实际是 %lld", f);
        hy_error(buf);
    }
    unsigned long long n = (unsigned long long)x;
    int sh = (f == 1) ? (int)(8 * k) : (int)(8 * (7 - k));
    return hy_int((long long)((n >> sh) & 0xFFULL));
}

/* T876：整数装字节（8 项字节表 → 64 位补码整数），整数取字节 的逆 */
static HyVal hy_int_pack_bytes(HyVal a, HyVal b) {
    unsigned long long n = 0;
    long long f, k;
    char buf[200];
    if (a.k != HY_LIST) {
        snprintf(buf, sizeof buf, "整数装字节 的字节表 需要列表，实际是 %s", hy_type_name(a));
        hy_error(buf);
    }
    if (a.u.l->len != 8) {
        snprintf(buf, sizeof buf, "整数装字节 的字节表 需要 8 项，实际是 %lld", (long long)a.u.l->len);
        hy_error(buf);
    }
    f = hy_bit_arg(b, "整数装字节");
    if (f != 0 && f != 1) {
        snprintf(buf, sizeof buf, "整数装字节 的小端标记 只能是 0 或 1，实际是 %lld", f);
        hy_error(buf);
    }
    for (k = 0; k < 8; ++k) {
        long long x = hy_bit_arg(a.u.l->items[k], "整数装字节 的字节表");
        if (x < 0 || x > 255) {
            snprintf(buf, sizeof buf, "整数装字节 的字节表 第 %lld 项 必须在 0..255，实际是 %lld", k, x);
            hy_error(buf);
        }
        int sh = (f == 1) ? (int)(8 * k) : (int)(8 * (7 - k));
        n |= ((unsigned long long)x) << sh;
    }
    return hy_int((long long)n);
}

static HyVal hy_int_ctz(HyVal a) {
    long long x = hy_bit_arg(a, "整数尾随零");
    if (x < 0) {
        char buf[160];
        snprintf(buf, sizeof buf, "整数尾随零 的值 必须 ≥ 0，实际是 %lld", x);
        hy_error(buf);
    }
    if (x == 0) return hy_int(64);
    unsigned long long n = (unsigned long long)x;
    long long r = 0;
    while (!(n & 1ULL)) {
        n >>= 1;
        r += 1;
    }
    return hy_int(r);
}

static HyVal hy_int_log2(HyVal a) {
    long long x = hy_bit_arg(a, "整数对数2");
    if (x < 1) {
        char buf[160];
        snprintf(buf, sizeof buf, "整数对数2 的值 必须 ≥ 1，实际是 %lld", x);
        hy_error(buf);
    }
    unsigned long long n = (unsigned long long)x;
    long long r = 0;
    while (n >> 1) {
        n >>= 1;
        r += 1;
    }
    return hy_int(r);
}

static HyVal hy_int_sqrt(HyVal a) {
    long long x = hy_bit_arg(a, "整数开方");
    if (x < 0) hy_error("整数开方 的操作数不能为负数");
    unsigned long long n = (unsigned long long)x;
    unsigned long long r = 0;
    unsigned long long bit = 1ULL << 62;
    while (bit > n) bit >>= 2;
    while (bit != 0) {
        if (n >= r + bit) {
            n -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return hy_int((long long)r);
}

/* T778：平方根千分 floor(sqrt(n)*1000)，整数精确（不碰浮点）；n 0..10^12 */
static unsigned long long hy_u64_sqrt(unsigned long long n) {
    unsigned long long r = 0;
    unsigned long long bit = 1ULL << 62;
    while (bit > n) bit >>= 2;
    while (bit != 0) {
        if (n >= r + bit) {
            n -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r;
}

static HyVal hy_sqrt_milli(HyVal a) {
    long long x = hy_bit_arg(a, "平方根千分");
    char msg[220];
    if (x < 0) hy_error("平方根千分 的操作数不能为负数");
    if (x > 1000000000000LL) {
        snprintf(msg, sizeof msg, "平方根千分 的值 不能超过 1000000000000，实际是 %lld", x);
        hy_error(msg);
    }
    return hy_int((long long)hy_u64_sqrt((unsigned long long)x * 1000000ULL));
}

/* T846：平方根微度 —— 入参 v 是「值×1e6」，返回 sqrt(v/1e6)×1e6 = floor(√(v·1e6))。
   v ≤ 1e12 时 v·1e6 ≤ 1e18，unsigned long long 够用；结果 ≤ 1e9。 */
static unsigned __int128 hy_u128_cbrt(unsigned __int128 n) {
    unsigned __int128 x, y;
    if (n < 2) return n;
    {
        unsigned __int128 t = n;
        int bits = 0;
        while (t != 0) { bits++; t >>= 1; }
        x = (unsigned __int128)1 << ((bits + 2) / 3);
    }
    for (;;) {
        y = (2 * x + n / (x * x)) / 3;
        if (y >= x) break;
        x = y;
    }
    while (x > 0 && x * x * x > n) x--;
    while ((x + 1) * (x + 1) * (x + 1) <= n) x++;
    return x;
}

static HyVal hy_sqrt_micro(HyVal a) {
    long long x = hy_bit_arg(a, "平方根微度");
    char msg[220];
    if (x < 0) hy_error("平方根微度 的操作数不能为负数");
    if (x > 1000000000000LL) {
        snprintf(msg, sizeof msg, "平方根微度 的值 不能超过 1000000000000，实际是 %lld", x);
        hy_error(msg);
    }
    return hy_int((long long)hy_u64_sqrt((unsigned long long)x * 1000000ULL));
}

/* T846：立方根微度 —— floor(cbrt(v·1e12))；v ≤ 1e12 时 v·1e12 ≤ 1e24，用 __int128 装。 */
static HyVal hy_cbrt_micro(HyVal a) {
    long long x = hy_bit_arg(a, "立方根微度");
    char msg[220];
    if (x < 0) hy_error("立方根微度 的操作数不能为负数");
    if (x > 1000000000000LL) {
        snprintf(msg, sizeof msg, "立方根微度 的值 不能超过 1000000000000，实际是 %lld", x);
        hy_error(msg);
    }
    return hy_int((long long)hy_u128_cbrt((unsigned __int128)x * (unsigned __int128)1000000000000ULL));
}
/* T849：分数近似 —— 有界分母最佳有理逼近（连分数展开 + 半收敛）。
   返回 [分子, 分母]；分母 ≤ 最大分母，且 |甲/乙 − 分子/分母| 最小；误差并列取收敛项。
   全程整数（乘积用 __int128），与解释器 _b_分数近似 逐字同构。 */
static HyVal hy_frac_approx(HyVal va, HyVal vb, HyVal vm) {
    char msg[256];
    long long a = hy_bit_arg(va, "分数近似 的甲");
    long long b = hy_bit_arg(vb, "分数近似 的乙");
    long long m = hy_bit_arg(vm, "分数近似 的最大分母");
    if (a < 0) {
        snprintf(msg, sizeof msg, "分数近似 的甲 不能为负数，实际是 %lld", a);
        hy_error(msg);
    }
    if (a > 1000000000LL) {
        snprintf(msg, sizeof msg, "分数近似 的甲 不能超过 1000000000，实际是 %lld", a);
        hy_error(msg);
    }
    if (b < 1) {
        snprintf(msg, sizeof msg, "分数近似 的乙 必须大于 0，实际是 %lld", b);
        hy_error(msg);
    }
    if (b > 1000000000LL) {
        snprintf(msg, sizeof msg, "分数近似 的乙 不能超过 1000000000，实际是 %lld", b);
        hy_error(msg);
    }
    if (m < 1) {
        snprintf(msg, sizeof msg, "分数近似 的最大分母 必须大于 0，实际是 %lld", m);
        hy_error(msg);
    }
    if (m > 1000000000LL) {
        snprintf(msg, sizeof msg, "分数近似 的最大分母 不能超过 1000000000，实际是 %lld", m);
        hy_error(msg);
    }
    {
        unsigned long long p0 = 0, q0 = 1, p1 = 1, q1 = 0;
        unsigned long long n = (unsigned long long)a, d = (unsigned long long)b;
        unsigned long long bp, bq, k;
        __int128 e1, e2;
        for (;;) {
            unsigned long long q2;
            k = n / d;
            q2 = q0 + k * q1;
            if (q2 > (unsigned long long)m) break;
            {
                unsigned long long np = p0 + k * p1, nq = q2, nd = n - k * d;
                p0 = p1; q0 = q1; p1 = np; q1 = nq;
                n = d; d = nd;
            }
            if (d == 0) {
                HyVal out = hy_list();
                hy_list_push(out, hy_int((long long)p1));
                hy_list_push(out, hy_int((long long)q1));
                return out;
            }
        }
        k = ((unsigned long long)m - q0) / q1;
        bp = p0 + k * p1;
        bq = q0 + k * q1;
        /* 交叉相乘比较误差：|甲·q − p·乙| / (乙·q)，两边同乘 乙·q1·bq 后只比分子 */
        e1 = (__int128)a * (__int128)bq - (__int128)bp * (__int128)b;
        if (e1 < 0) e1 = -e1;
        e2 = (__int128)a * (__int128)q1 - (__int128)p1 * (__int128)b;
        if (e2 < 0) e2 = -e2;
        if (e2 * (__int128)bq <= e1 * (__int128)q1) {
            HyVal out = hy_list();
            hy_list_push(out, hy_int((long long)p1));
            hy_list_push(out, hy_int((long long)q1));
            return out;
        }
        {
            HyVal out = hy_list();
            hy_list_push(out, hy_int((long long)bp));
            hy_list_push(out, hy_int((long long)bq));
            return out;
        }
    }
}


/* T779：定点正弦表 round(sin(d°) × 1000)，d = 0..90（只存第一象限） */
static const int hy_sin_tab[91] = {
    0, 17, 35, 52, 70, 87, 105, 122, 139, 156, 174, 191, 208, 225, 242, 259,
    276, 292, 309, 326, 342, 358, 375, 391, 407, 423, 438, 454, 469, 485, 500,
    515, 530, 545, 559, 574, 588, 602, 616, 629, 643, 656, 669, 682, 695, 707,
    719, 731, 743, 755, 766, 777, 788, 799, 809, 819, 829, 839, 848, 857, 866,
    875, 883, 891, 899, 906, 914, 921, 927, 934, 940, 946, 951, 956, 961, 966,
    970, 974, 978, 982, 985, 988, 990, 993, 995, 996, 998, 999, 999, 1000, 1000
};

/* r ∈ [0, 90000]，返回 round(sin(r/1000°) × 1000)；表内线性插值 + 四舍五入 */
static long long hy_sin_milli_q(long long r) {
    long long i, f, v;
    if (r >= 90000) return 1000;
    i = r / 1000;
    f = r % 1000;
    v = ((long long)hy_sin_tab[i] * (1000 - f) + (long long)hy_sin_tab[i + 1] * f + 500) / 1000;
    return v;
}

/* 角度千分（1° = 1000）→ sin×1000；四象限归约，整数精确 */
static HyVal hy_sin_milli(HyVal a) {
    long long x = hy_bit_arg(a, "正弦千分");
    long long q, r, v;
    char msg[220];
    if (x > 100000000000LL || x < -100000000000LL) {
        snprintf(msg, sizeof msg, "正弦千分 的角度千分 绝对值 不能超过 100000000000，实际是 %lld", x);
        hy_error(msg);
    }
    q = x / 90000;
    r = x - q * 90000;
    if (r < 0) { r += 90000; q -= 1; }
    q = ((q % 4) + 4) % 4;
    if (q == 0) v = hy_sin_milli_q(r);
    else if (q == 1) v = hy_sin_milli_q(90000 - r);
    else if (q == 2) v = -hy_sin_milli_q(r);
    else v = -hy_sin_milli_q(90000 - r);
    return hy_int(v);
}

/* 余弦千分 = 正弦千分(角度 + 90°) */
static HyVal hy_cos_milli(HyVal a) {
    long long x = hy_bit_arg(a, "余弦千分");
    char msg[220];
    if (x > 100000000000LL || x < -100000000000LL) {
        snprintf(msg, sizeof msg, "余弦千分 的角度千分 绝对值 不能超过 100000000000，实际是 %lld", x);
        hy_error(msg);
    }
    return hy_sin_milli(hy_int(x + 90000));
}

/* T834：正弦微表 round(sin(d°) × 1000000)，d = 0..90（只存第一象限） */
static const int hy_sin_micro_tab[91] = {
    0, 17452, 34899, 52336, 69756, 87156, 104528, 121869, 139173, 156434,
    173648, 190809, 207912, 224951, 241922, 258819, 275637, 292372, 309017, 325568,
    342020, 358368, 374607, 390731, 406737, 422618, 438371, 453990, 469472, 484810,
    500000, 515038, 529919, 544639, 559193, 573576, 587785, 601815, 615661, 629320,
    642788, 656059, 669131, 681998, 694658, 707107, 719340, 731354, 743145, 754710,
    766044, 777146, 788011, 798636, 809017, 819152, 829038, 838671, 848048, 857167,
    866025, 874620, 882948, 891007, 898794, 906308, 913545, 920505, 927184, 933580,
    939693, 945519, 951057, 956305, 961262, 965926, 970296, 974370, 978148, 981627,
    984808, 987688, 990268, 992546, 994522, 996195, 997564, 998630, 999391, 999848,
    1000000
};

/* 微度 → 弧度（Q=1e6）比例：d = round(frac微度 × 1745329252 / 1e11) */
#define HY_SIN_MICRO_K_NUM 1745329252LL
#define HY_SIN_MICRO_K_DEN 100000000000LL

/* r ∈ [0, 90000000)：返回 sin×1e6 与 cos×1e6（整度查表 + 度内二阶展开 + 和角公式） */
static void hy_sin_micro_q(long long r, long long *ps, long long *pc) {
    long long deg = r / 1000000;
    long long frac = r - deg * 1000000;
    long long d = (frac * HY_SIN_MICRO_K_NUM + 50000000000LL) / HY_SIN_MICRO_K_DEN;
    long long sin_d = d * 1000 - (d * d * d + 3000000000LL) / 6000000000LL;
    long long cos_d = 1000000000LL - (d * d + 1000) / 2000;
    long long s0 = hy_sin_micro_tab[deg];
    long long c0 = hy_sin_micro_tab[90 - deg];
    *ps = (s0 * cos_d + c0 * sin_d + 500000000LL) / 1000000000LL;
    *pc = (c0 * cos_d - s0 * sin_d + 500000000LL) / 1000000000LL;
}

/* 角度微度 → (sin×1e6, cos×1e6)；四象限归约，输入任意 64 位整数 */
static void hy_sin_micro_pair(long long x, long long *ps, long long *pc) {
    long long r = x % 360000000LL;
    long long q, rr, s, c;
    if (r < 0) r += 360000000LL;
    q = r / 90000000LL;
    rr = r - q * 90000000LL;
    hy_sin_micro_q(rr, &s, &c);
    if (q == 0) { *ps = s; *pc = c; }
    else if (q == 1) { *ps = c; *pc = -s; }
    else if (q == 2) { *ps = -s; *pc = -c; }
    else { *ps = -c; *pc = s; }
}

static HyVal hy_sin_micro(HyVal a) {
    long long x = hy_bit_arg(a, "正弦微度");
    long long s, c;
    char msg[240];
    if (x > 4611686018427387904LL || x < -4611686018427387904LL) {
        snprintf(msg, sizeof msg, "正弦微度 的角度微度 绝对值 不能超过 4611686018427387904，实际是 %lld", x);
        hy_error(msg);
    }
    hy_sin_micro_pair(x, &s, &c);
    (void)c;
    return hy_int(s);
}

static HyVal hy_cos_micro(HyVal a) {
    long long x = hy_bit_arg(a, "余弦微度");
    long long s, c;
    char msg[240];
    if (x > 4611686018427387904LL || x < -4611686018427387904LL) {
        snprintf(msg, sizeof msg, "余弦微度 的角度微度 绝对值 不能超过 4611686018427387904，实际是 %lld", x);
        hy_error(msg);
    }
    hy_sin_micro_pair(x, &s, &c);
    (void)s;
    return hy_int(c);
}

/* T852：正弦余弦微度（一次查表同时取 sin 与 cos，返回值 [sin, cos]，均 ×1e6） */
static HyVal hy_sincos_micro(HyVal a) {
    long long x = hy_bit_arg(a, "正弦余弦微度");
    long long s, c;
    char msg[240];
    HyVal items[2];
    if (x > 4611686018427387904LL || x < -4611686018427387904LL) {
        snprintf(msg, sizeof msg, "正弦余弦微度 的角度微度 绝对值 不能超过 4611686018427387904，实际是 %lld", x);
        hy_error(msg);
    }
    hy_sin_micro_pair(x, &s, &c);
    items[0] = hy_int(s);
    items[1] = hy_int(c);
    return hy_list_pack(2, items);
}

/* hy_i64_rdiv（四舍五入、半远离零，与解释器 _四舍五入除 同口径）定义在文件更靠后，这里先用后置声明 */
static long long hy_i64_rdiv(long long n, long long d);

/* T837：正切微度 / 余切微度（角度微度 → tan/cot ×1e6）
   精度：|结果| ≤ 1e6 时绝对误差 ≤ 3；更大时相对误差 ≤ 0.15%（cos/sin 量化到 1 个 1e-6 单位所致）。
   余弦（正弦）量化后为 0 时无定义，报错而不是返回巨大数。 */
static HyVal hy_tan_micro(HyVal a) {
    long long x = hy_bit_arg(a, "正切微度");
    long long s, c;
    char msg[260];
    if (x > 4611686018427387904LL || x < -4611686018427387904LL) {
        snprintf(msg, sizeof msg, "正切微度 的角度微度 绝对值 不能超过 4611686018427387904，实际是 %lld", x);
        hy_error(msg);
    }
    hy_sin_micro_pair(x, &s, &c);
    if (c == 0) {
        snprintf(msg, sizeof msg, "正切微度 在此角度无定义（角度微度 %lld 的余弦量化后为 0）", x);
        hy_error(msg);
        return hy_int(0);
    }
    return hy_int(hy_i64_rdiv(s * 1000000LL, c));
}

static HyVal hy_cot_micro(HyVal a) {
    long long x = hy_bit_arg(a, "余切微度");
    long long s, c;
    char msg[260];
    if (x > 4611686018427387904LL || x < -4611686018427387904LL) {
        snprintf(msg, sizeof msg, "余切微度 的角度微度 绝对值 不能超过 4611686018427387904，实际是 %lld", x);
        hy_error(msg);
    }
    hy_sin_micro_pair(x, &s, &c);
    if (s == 0) {
        snprintf(msg, sizeof msg, "余切微度 在此角度无定义（角度微度 %lld 的正弦量化后为 0）", x);
        hy_error(msg);
        return hy_int(0);
    }
    return hy_int(hy_i64_rdiv(c * 1000000LL, s));
}

/* T840：正割微度 / 余割微度（sec/csc ×1e6；sec = 1e12/cos_micro）
   与 正切/余切 同口径：分母量化后为 0 时报错；分母为 ±1 时结果 = ±1e12（接口上限）。 */
static HyVal hy_sec_micro(HyVal a) {
    long long x = hy_bit_arg(a, "正割微度");
    long long s, c;
    char msg[260];
    if (x > 4611686018427387904LL || x < -4611686018427387904LL) {
        snprintf(msg, sizeof msg, "正割微度 的角度微度 绝对值 不能超过 4611686018427387904，实际是 %lld", x);
        hy_error(msg);
    }
    hy_sin_micro_pair(x, &s, &c);
    (void)s;
    if (c == 0) {
        snprintf(msg, sizeof msg, "正割微度 在此角度无定义（角度微度 %lld 的余弦量化后为 0）", x);
        hy_error(msg);
        return hy_int(0);
    }
    return hy_int(hy_i64_rdiv(1000000000000LL, c));
}

static HyVal hy_csc_micro(HyVal a) {
    long long x = hy_bit_arg(a, "余割微度");
    long long s, c;
    char msg[260];
    if (x > 4611686018427387904LL || x < -4611686018427387904LL) {
        snprintf(msg, sizeof msg, "余割微度 的角度微度 绝对值 不能超过 4611686018427387904，实际是 %lld", x);
        hy_error(msg);
    }
    hy_sin_micro_pair(x, &s, &c);
    (void)c;
    if (s == 0) {
        snprintf(msg, sizeof msg, "余割微度 在此角度无定义（角度微度 %lld 的正弦量化后为 0）", x);
        hy_error(msg);
        return hy_int(0);
    }
    return hy_int(hy_i64_rdiv(1000000000000LL, s));
}

/* T781：定点反正切表 round(atan(k/256) × 180000/π × 1000)，单位 10^-3 毫度 */
static const int hy_atan_tab[257] = {
    0, 223811, 447614, 671404, 895174, 1118916, 1342624, 1566291,
    1789911, 2013475, 2236979, 2460415, 2683775, 2907054, 3130245, 3353340,
    3576334, 3799220, 4021990, 4244639, 4467159, 4689544, 4911788, 5133884,
    5355825, 5577605, 5799218, 6020656, 6241914, 6462986, 6683864, 6904543,
    7125016, 7345278, 7565321, 7785140, 8004729, 8224081, 8443191, 8662052,
    8880659, 9099006, 9317086, 9534894, 9752425, 9969672, 10186630, 10403293,
    10619655, 10835712, 11051457, 11266885, 11481991, 11696770, 11911215, 12125323,
    12339087, 12552503, 12765566, 12978270, 13190611, 13402583, 13614183, 13825404,
    14036243, 14246695, 14456755, 14666419, 14875682, 15084540, 15292988, 15501022,
    15708638, 15915832, 16122599, 16328936, 16534838, 16740302, 16945323, 17149899,
    17354025, 17557697, 17760912, 17963666, 18165957, 18367779, 18569131, 18770008,
    18970408, 19170327, 19369762, 19568710, 19767169, 19965134, 20162604, 20359575,
    20556045, 20752011, 20947471, 21142421, 21336859, 21530784, 21724192, 21917080,
    22109448, 22301293, 22492612, 22683403, 22873665, 23063395, 23252592, 23441254,
    23629378, 23816963, 24004008, 24190510, 24376469, 24561882, 24746748, 24931066,
    25114835, 25298053, 25480718, 25662830, 25844388, 26025389, 26205835, 26385722,
    26565051, 26743821, 26922030, 27099677, 27276763, 27453287, 27629247, 27804643,
    27979474, 28153741, 28327442, 28500577, 28673146, 28845149, 29016584, 29187453,
    29357754, 29527487, 29696653, 29865250, 30033280, 30200743, 30367637, 30533964,
    30699723, 30864914, 31029538, 31193595, 31357085, 31520009, 31682366, 31844157,
    32005383, 32166044, 32326140, 32485672, 32644640, 32803045, 32960888, 33118169,
    33274888, 33431047, 33586646, 33741685, 33896167, 34050090, 34203457, 34356267,
    34508523, 34660224, 34811372, 34961967, 35112011, 35261505, 35410448, 35558844,
    35706691, 35853993, 36000749, 36146961, 36292630, 36437757, 36582343, 36726389,
    36869898, 37012869, 37155304, 37297204, 37438572, 37579407, 37719711, 37859486,
    37998732, 38137452, 38275647, 38413317, 38550465, 38687092, 38823199, 38958787,
    39093859, 39228415, 39362457, 39495987, 39629005, 39761514, 39893515, 40025010,
    40156000, 40286486, 40416470, 40545954, 40674940, 40803428, 40931420, 41058919,
    41185925, 41312441, 41438467, 41564006, 41689058, 41813627, 41937713, 42061318,
    42184443, 42307091, 42429263, 42550960, 42672185, 42792939, 42913223, 43033039,
    43152390, 43271276, 43389699, 43507662, 43625165, 43742211, 43858801, 43974936,
    44090620, 44205852, 44320635, 44434971, 44548861, 44662308, 44775312, 44887875,
    45000000,
};

/* ay, ax 非负且 ax > 0 → atan(ay/ax) 的千分之一度（0..45000）；比值放大 2^28 后查表插值 */
static long long hy_atan_milli_q(long long ay, long long ax) {
    long long t, i, f, v;
    t = (ay * 268435456LL + ax / 2) / ax;
    i = t >> 20;
    if (i >= 256) {
        v = (long long)hy_atan_tab[256];
    } else {
        f = t & 1048575LL;
        v = ((long long)hy_atan_tab[i] * (1048576LL - f) + (long long)hy_atan_tab[i + 1] * f) >> 20;
    }
    return (v + 500) / 1000;
}

/* T781 内核：atan2 → 角度千分 [0, 360000)（不校验、不装箱，供 反正切千分 / 反余弦千分 共用） */
static long long hy_atan2_milli_q(long long y, long long x) {
    long long ay = y < 0 ? -y : y;
    long long ax = x < 0 ? -x : x;
    long long a;
    if (ax >= ay) a = hy_atan_milli_q(ay, ax);
    else a = 90000 - hy_atan_milli_q(ax, ay);
    if (x > 0) return y < 0 ? 360000 - a : a;
    if (y >= 0) return 180000 - a;
    return 180000 + a;
}

/* T781：反正切千分(纵, 横) → 角度千分 [0, 360000)，0 = +横轴，向 +纵 为正 */
static HyVal hy_atan2_milli(HyVal vy, HyVal vx) {
    long long y = hy_bit_arg(vy, "反正切千分 的甲");
    long long x = hy_bit_arg(vx, "反正切千分 的乙");
    char msg[240];
    if (y > 1000000000LL || y < -1000000000LL) {
        snprintf(msg, sizeof msg, "反正切千分 的甲 绝对值 不能超过 1000000000，实际是 %lld", y);
        hy_error(msg);
    }
    if (x > 1000000000LL || x < -1000000000LL) {
        snprintf(msg, sizeof msg, "反正切千分 的乙 绝对值 不能超过 1000000000，实际是 %lld", x);
        hy_error(msg);
    }
    if (y == 0 && x == 0) hy_error("反正切千分 的甲与乙 不能同时为 0");
    return hy_int(hy_atan2_milli_q(y, x));
}

/* T830：反正切微度 —— 复用上面那张表（表值单位本来就是 1e-6 度），
   查表后做一次正切差角归约：t = t0 + 残差 ⇒ atan(t) = atan(t0) + atan(u)，
   u = (t−t0)/(1+t·t0)，|u| ≤ 1/512，用 atan(u) ≈ u − u³/3 就够（u⁵/5 < 6e-14 rad）。
   裸插值误差 ~71 微度，归约后实测全象限最大 1.1 微度。
   K = 180e6/π × 1e4（相对误差 3e-10）。A、C 的单位是「微度 × 2^20」，V 是「u × 2^40」。 */
#define HY_ATAN_K_NUM 572957795131LL
#define HY_ATAN_K_DEN 10000LL

static long long hy_atan_micro_q(long long ay, long long ax) {
    long long t, i, f, den;
    __int128 A, V, C, num, den3;
    t = (ay * 268435456LL + ax / 2) / ax;
    i = t >> 20;
    if (i >= 256) return 45000000LL;
    f = t & 1048575LL;
    if (f == 0) return (long long)hy_atan_tab[i];
    den = 72057594037927936LL + t * i * 1048576LL;
    num = (__int128)HY_ATAN_K_NUM * f * 268435456LL * 1048576LL;
    A = (2 * num + (__int128)HY_ATAN_K_DEN * den) / (2 * (__int128)HY_ATAN_K_DEN * den);
    V = (2 * (__int128)f * 268435456LL * 1099511627776LL + den) / (2 * (__int128)den);
    den3 = 3 * ((__int128)1 << 80);
    C = (2 * A * V * V + den3) / (2 * den3);
    return (long long)hy_atan_tab[i] + (long long)((A - C + 524288) >> 20);
}

/* T830 内核：atan2 → 角度微度 [0, 360000000)，语义与 hy_atan2_milli_q 一一对应 */
static long long hy_atan2_micro_q(long long y, long long x) {
    long long ay = y < 0 ? -y : y;
    long long ax = x < 0 ? -x : x;
    long long a;
    if (ax >= ay) a = hy_atan_micro_q(ay, ax);
    else a = 90000000LL - hy_atan_micro_q(ax, ay);
    if (x > 0) return y < 0 ? 360000000LL - a : a;
    if (y >= 0) return 180000000LL - a;
    return 180000000LL + a;
}

/* T830：反正切微度(纵, 横) → 角度微度 [0, 360000000)，0 = +横轴，向 +纵 为正 */
static HyVal hy_atan2_micro(HyVal vy, HyVal vx) {
    long long y = hy_bit_arg(vy, "反正切微度 的甲");
    long long x = hy_bit_arg(vx, "反正切微度 的乙");
    char msg[240];
    if (y > 1000000000LL || y < -1000000000LL) {
        snprintf(msg, sizeof msg, "反正切微度 的甲 绝对值 不能超过 1000000000，实际是 %lld", y);
        hy_error(msg);
    }
    if (x > 1000000000LL || x < -1000000000LL) {
        snprintf(msg, sizeof msg, "反正切微度 的乙 绝对值 不能超过 1000000000，实际是 %lld", x);
        hy_error(msg);
    }
    if (y == 0 && x == 0) hy_error("反正切微度 的甲与乙 不能同时为 0");
    return hy_int(hy_atan2_micro_q(y, x));
}

/* T798：反余弦 —— acos(v/1000) 的角度千分 [0, 180000]。
   acos(x) = atan2(√(1−x²), x)；根号抬到 1e-6 分辨率（r = isqrt((1e6−v²)·1e6)），
   与 v·1000 同尺度喂 hy_atan2_milli —— 只用千分分辨率时 v=999 的 r 只剩 44，角度要差 40 毫度。 */
static long long hy_acos_milli_q(long long v) {
    unsigned long long r;
    if (v <= -1000) return 180000;
    if (v >= 1000) return 0;
    r = hy_u64_sqrt((unsigned long long)(1000000LL - v * v) * 1000000ULL);
    return hy_atan2_milli_q((long long)r, v * 1000);
}

static HyVal hy_acos_milli(HyVal a) {
    long long v = hy_bit_arg(a, "反余弦千分 的值");
    char msg[240];
    if (v < -1000 || v > 1000) {
        snprintf(msg, sizeof msg, "反余弦千分 的值 需要在 -1000..1000 之间，实际是 %lld", v);
        hy_error(msg);
    }
    return hy_int(hy_acos_milli_q(v));
}

/* T843：反余弦微度 —— acos(v/1e6) 的角度微度 [0, 180000000]。
   与 hy_acos_milli_q 同一条 atan2 路线，只是根号抬到 1e-9 刻度：
   r = √((1e12 − v²)·1e6) 是 √(1e12−v²) 的 1e-9 刻度整数（上限 1e12·1e6 = 1e18，unsigned long long 够用），
   再与 v·1000（同样 1e-9 刻度）一起喂 hy_atan2_micro_q。
   若只用整数刻度 r = √(1e12 − v²)，端点附近角度误差 ≈ 0.5e-6 rad ≈ 29 微度；抬到 1e-9 后降到 0.03 微度。 */
static long long hy_acos_micro_q(long long v) {
    unsigned long long r;
    if (v <= -1000000LL) return 180000000LL;
    if (v >= 1000000LL) return 0;
    r = hy_u64_sqrt((unsigned long long)(1000000000000LL - v * v) * 1000000ULL);
    return hy_atan2_micro_q((long long)r, v * 1000LL);
}

static HyVal hy_acos_micro(HyVal a) {
    long long v = hy_bit_arg(a, "反余弦微度 的值");
    char msg[240];
    if (v < -1000000LL || v > 1000000LL) {
        snprintf(msg, sizeof msg, "反余弦微度 的值 需要在 -1000000..1000000 之间，实际是 %lld", v);
        hy_error(msg);
    }
    return hy_int(hy_acos_micro_q(v));
}

static HyVal hy_asin_micro(HyVal a) {
    long long v = hy_bit_arg(a, "反正弦微度 的值");
    char msg[240];
    if (v < -1000000LL || v > 1000000LL) {
        snprintf(msg, sizeof msg, "反正弦微度 的值 需要在 -1000000..1000000 之间，实际是 %lld", v);
        hy_error(msg);
    }
    return hy_int(90000000LL - hy_acos_micro_q(v));
}

static HyVal hy_asin_milli(HyVal a) {
    long long v = hy_bit_arg(a, "反正弦千分 的值");
    char msg[240];
    if (v < -1000 || v > 1000) {
        snprintf(msg, sizeof msg, "反正弦千分 的值 需要在 -1000..1000 之间，实际是 %lld", v);
        hy_error(msg);
    }
    return hy_int(90000 - hy_acos_milli_q(v));
}

/* T785：定点自然对数表 —— round(ln(1 + i/256) × 1e6)，i = 0..256（单位 1e-6） */
static const int hy_ln_tab[257] = {
    0, 3899, 7782, 11651, 15504, 19343, 23167, 26977,
    30772, 34552, 38319, 42071, 45810, 49534, 53245, 56941,
    60625, 64294, 67951, 71594, 75223, 78840, 82444, 86034,
    89612, 93177, 96730, 100269, 103797, 107312, 110814, 114305,
    117783, 121249, 124703, 128146, 131576, 134995, 138402, 141798,
    145182, 148555, 151916, 155266, 158605, 161933, 165250, 168555,
    171850, 175134, 178408, 181670, 184922, 188164, 191395, 194615,
    197826, 201026, 204216, 207395, 210565, 213724, 216874, 220014,
    223144, 226264, 229374, 232475, 235566, 238648, 241720, 244783,
    247836, 250880, 253915, 256941, 259958, 262965, 265964, 268953,
    271934, 274905, 277868, 280823, 283768, 286705, 289633, 292553,
    295464, 298367, 301261, 304147, 307025, 309894, 312756, 315609,
    318454, 321291, 324119, 326940, 329753, 332558, 335356, 338145,
    340927, 343701, 346467, 349225, 351976, 354720, 357456, 360184,
    362905, 365619, 368326, 371025, 373716, 376401, 379078, 381749,
    384412, 387068, 389717, 392359, 394994, 397622, 400243, 402858,
    405465, 408066, 410660, 413247, 415828, 418402, 420969, 423530,
    426084, 428632, 431173, 433708, 436237, 438759, 441275, 443784,
    446287, 448784, 451275, 453759, 456237, 458710, 461176, 463636,
    466090, 468538, 470980, 473416, 475846, 478270, 480689, 483101,
    485508, 487909, 490304, 492693, 495077, 497455, 499828, 502195,
    504556, 506912, 509262, 511607, 513946, 516279, 518608, 520931,
    523248, 525560, 527867, 530169, 532465, 534756, 537041, 539322,
    541597, 543867, 546132, 548392, 550647, 552897, 555142, 557381,
    559616, 561845, 564070, 566290, 568505, 570715, 572920, 575120,
    577315, 579506, 581692, 583873, 586049, 588221, 590387, 592550,
    594707, 596860, 599008, 601152, 603291, 605425, 607555, 609681,
    611802, 613918, 616030, 618137, 620240, 622339, 624433, 626523,
    628609, 630690, 632767, 634839, 636907, 638971, 641031, 643087,
    645138, 647185, 649228, 651267, 653301, 655332, 657358, 659380,
    661398, 663413, 665423, 667429, 669431, 671429, 673423, 675413,
    677399, 679381, 681359, 683334, 685304, 687271, 689233, 691192,
    693147,
};

/* 对数千分(值) → round(ln(值/1000) × 1000)，单位 1e-3 nat；值 ≥ 1
   规格化 v = t × 2^(b-21)（t ∈ [2^20, 2^21)），ln v = (b-1)·ln2 + ln(t/2^20)，查表 + 线性插值 */
static HyVal hy_ln_milli(HyVal a) {
    long long v = hy_bit_arg(a, "对数千分 的值");
    unsigned long long u;
    long long t, d, i, f, frac, l, d2;
    int b = 0;
    char msg[240];
    if (v <= 0) {
        snprintf(msg, sizeof msg, "对数千分 的值 必须大于 0，实际是 %lld", v);
        hy_error(msg);
    }
    if (v > 1000000000LL) {
        snprintf(msg, sizeof msg, "对数千分 的值 不能超过 1000000000，实际是 %lld", v);
        hy_error(msg);
    }
    u = (unsigned long long)v;
    while (u != 0) { b++; u >>= 1; }
    if (b <= 21) t = v << (21 - b);
    else t = v >> (b - 21);
    d = t - 1048576LL;
    i = d >> 12;
    f = d & 4095LL;
    if (i >= 256) {
        frac = (long long)hy_ln_tab[256];
    } else {
        frac = ((long long)hy_ln_tab[i] * (4096LL - f) + (long long)hy_ln_tab[i + 1] * f) >> 12;
    }
    l = (long long)(b - 1) * 693147LL + frac;
    d2 = l - 6907755LL;
    if (d2 >= 0) return hy_int((d2 + 500) / 1000);
    return hy_int(-((-d2 + 500) / 1000));
}

/* T789：定点指数表 —— round(2^(i/256) × 1e9)，i = 0..256（单位 1e-9） */
static const long long hy_exp_tab[257] = {
    1000000000, 1002711275, 1005429901, 1008155898, 1010889286, 1013630085, 1016378315, 1019133996,
    1021897149, 1024667793, 1027445949, 1030231638, 1033024879, 1035825694, 1038634102, 1041450125,
    1044273782, 1047105096, 1049944086, 1052790773, 1055645178, 1058507323, 1061377227, 1064254913,
    1067140401, 1070033712, 1072934868, 1075843889, 1078760798, 1081685615, 1084618362, 1087559061,
    1090507733, 1093464399, 1096429082, 1099401803, 1102382583, 1105371446, 1108368412, 1111373503,
    1114386743, 1117408152, 1120437752, 1123475567, 1126521619, 1129575929, 1132638520, 1135709414,
    1138788635, 1141876204, 1144972144, 1148076479, 1151189230, 1154310421, 1157440074, 1160578212,
    1163724859, 1166880037, 1170043770, 1173216080, 1176396992, 1179586527, 1182784711, 1185991566,
    1189207115, 1192431383, 1195664392, 1198906167, 1202156731, 1205416109, 1208684324, 1211961399,
    1215247360, 1218542230, 1221846033, 1225158794, 1228480536, 1231811285, 1235151064, 1238499898,
    1241857812, 1245224830, 1248600977, 1251986278, 1255380757, 1258784440, 1262197350, 1265619515,
    1269050957, 1272491703, 1275941778, 1279401208, 1282870016, 1286348230, 1289835873, 1293332973,
    1296839555, 1300355643, 1303881265, 1307416446, 1310961212, 1314515588, 1318079601, 1321653278,
    1325236643, 1328829724, 1332432547, 1336045138, 1339667524, 1343299731, 1346941786, 1350593716,
    1354255547, 1357927306, 1361609021, 1365300717, 1369002423, 1372714165, 1376435971, 1380167867,
    1383909882, 1387662042, 1391424376, 1395196910, 1398979673, 1402772691, 1406575994, 1410389608,
    1414213562, 1418047884, 1421892602, 1425747744, 1429613338, 1433489413, 1437375997, 1441273119,
    1445180807, 1449099090, 1453027996, 1456967554, 1460917794, 1464878744, 1468850433, 1472832891,
    1476826146, 1480830228, 1484845166, 1488870990, 1492907728, 1496955412, 1501014070, 1505083732,
    1509164428, 1513256187, 1517359041, 1521473019, 1525598151, 1529734467, 1533881998, 1538040774,
    1542210825, 1546392183, 1550584878, 1554788940, 1559004400, 1563231290, 1567469640, 1571719481,
    1575980845, 1580253763, 1584538265, 1588834384, 1593142151, 1597461598, 1601792756, 1606135656,
    1610490332, 1614856814, 1619235135, 1623625327, 1628027422, 1632441452, 1636867450, 1641305448,
    1645755478, 1650217574, 1654691768, 1659178092, 1663676580, 1668187265, 1672710180, 1677245357,
    1681792831, 1686352633, 1690924799, 1695509361, 1700106354, 1704715810, 1709337763, 1713972248,
    1718619298, 1723278948, 1727951231, 1732636182, 1737333835, 1742044225, 1746767386, 1751503353,
    1756252160, 1761013843, 1765788436, 1770575974, 1775376493, 1780190027, 1785016611, 1789856282,
    1794709075, 1799575025, 1804454168, 1809346539, 1814252176, 1819171112, 1824103385, 1829049031,
    1834008086, 1838980587, 1843966569, 1848966070, 1853979125, 1859005772, 1864046048, 1869099990,
    1874167634, 1879249018, 1884344179, 1889453154, 1894575982, 1899712698, 1904863342, 1910027950,
    1915206561, 1920399213, 1925605944, 1930826791, 1936061793, 1941310990, 1946574418, 1951852116,
    1957144124, 1962450480, 1967771223, 1973106392, 1978456026, 1983820165, 1989198847, 1994592112,
    2000000000,
};

/* T789：指数千分(值) → round(1000 × e^(值/1000))；值 ∈ [-7000, 7000]
   E = 值×1e6（1e-9 单位的指数），E = k·ln2 + r，e^r 查表线性插值后乘 2^k，最后四舍五入 */
static HyVal hy_exp_micro(long long e);

static HyVal hy_exp_milli(HyVal a) {
    long long v = hy_bit_arg(a, "指数千分 的值");
    char msg[240];
    if (v > 7000LL || v < -7000LL) {
        snprintf(msg, sizeof msg, "指数千分 的值 需要在 -7000..7000 之间，实际是 %lld", v);
        hy_error(msg);
    }
    return hy_exp_micro(v * 1000000LL);
}

/* 指数以 1e-9 nat 为单位（|e| ≤ 7e9）→ round(1000·e^(e/1e9)) */
static HyVal hy_exp_micro(long long e) {
    long long k, rem, num, i, frac, tab, den;
    k = e / 693147180LL;
    rem = e - k * 693147180LL;
    if (rem < 0) { k -= 1; rem += 693147180LL; }
    num = rem * 256LL;
    i = num / 693147180LL;
    frac = num - i * 693147180LL;
    if (i >= 256) {
        tab = hy_exp_tab[256];
    } else {
        tab = ((long long)hy_exp_tab[i] * (693147180LL - frac) + (long long)hy_exp_tab[i + 1] * frac) / 693147180LL;
    }
    if (k >= 0) return hy_int(((tab << k) + 500000LL) / 1000000LL);
    den = 1000000LL << (-k);
    return hy_int((tab + den / 2) / den);
}

/* T801：双曲函数 —— sinh/cosh/tanh 的千分口径，复用 T789 的 hy_exp_micro。
   hy_exp_micro 给的是 round(1000·e^x)，所以 a−b 正好是 2000·sinh x、a+b 是 2000·cosh x，
   只在最后做一次半进位（除以 2 或除以 cosh），误差只来自指数表本身。 */
static long long hy_half_round(long long n, long long d) {
    if (d <= 0) return 0;
    if (n >= 0) return (n + d / 2) / d;
    return -((-n + d / 2) / d);
}

static HyVal hy_sinh_milli(HyVal a) {
    long long v = hy_bit_arg(a, "双曲正弦千分 的值");
    char msg[240];
    long long e, x, y;
    if (v < -7000LL || v > 7000LL) {
        snprintf(msg, sizeof msg, "双曲正弦千分 的值 需要在 -7000..7000 之间，实际是 %lld", v);
        hy_error(msg);
    }
    e = v * 1000000LL;
    x = hy_exp_micro(e).u.i;
    y = hy_exp_micro(-e).u.i;
    return hy_int(hy_half_round(x - y, 2));
}

static HyVal hy_cosh_milli(HyVal a) {
    long long v = hy_bit_arg(a, "双曲余弦千分 的值");
    char msg[240];
    long long e, x, y;
    if (v < -7000LL || v > 7000LL) {
        snprintf(msg, sizeof msg, "双曲余弦千分 的值 需要在 -7000..7000 之间，实际是 %lld", v);
        hy_error(msg);
    }
    e = v * 1000000LL;
    x = hy_exp_micro(e).u.i;
    y = hy_exp_micro(-e).u.i;
    return hy_int(hy_half_round(x + y, 2));
}

static HyVal hy_tanh_milli(HyVal a) {
    long long v = hy_bit_arg(a, "双曲正切千分 的值");
    char msg[240];
    long long e, x, y;
    if (v < -7000LL || v > 7000LL) {
        snprintf(msg, sizeof msg, "双曲正切千分 的值 需要在 -7000..7000 之间，实际是 %lld", v);
        hy_error(msg);
    }
    e = v * 1000000LL;
    x = hy_exp_micro(e).u.i;
    y = hy_exp_micro(-e).u.i;
    return hy_int(hy_half_round((x - y) * 1000LL, x + y));
}

/* T792：ln(v) × 1e6（内部高精度版，与 对数千分 同一套规格化/查表，只是不除以 1000） */
static long long hy_ln_micro(long long v) {
    unsigned long long u = (unsigned long long)v;
    long long t, d, i, f, frac;
    int b = 0;
    while (u != 0) { b++; u >>= 1; }
    if (b <= 21) t = v << (21 - b);
    else t = v >> (b - 21);
    d = t - 1048576LL;
    i = d >> 12;
    f = d & 4095LL;
    if (i >= 256) {
        frac = (long long)hy_ln_tab[256];
    } else {
        frac = ((long long)hy_ln_tab[i] * (4096LL - f) + (long long)hy_ln_tab[i + 1] * f) >> 12;
    }
    return (long long)(b - 1) * 693147LL + frac;
}

/* 幂千分(底, 指) → round(1000·(底/1000)^(指/1000))；底 ∈ [1, 1e9]、指 ∈ [-4000, 4000]
   指数 = 指·ln(底/1000)/1000 nat，换成 1e-9 单位即 指 × (ln(底/1000)×1e6)；超 ±7 nat 报错 */
static HyVal hy_pow_milli(HyVal a, HyVal b) {
    long long base = hy_bit_arg(a, "幂千分 的底");
    long long e = hy_bit_arg(b, "幂千分 的指");
    long long l, e9;
    char msg[300];
    if (base < 1 || base > 1000000000LL) {
        snprintf(msg, sizeof msg, "幂千分 的底 需要在 1..1000000000 之间，实际是 %lld", base);
        hy_error(msg);
    }
    if (e < -4000LL || e > 4000LL) {
        snprintf(msg, sizeof msg, "幂千分 的指 需要在 -4000..4000 之间，实际是 %lld", e);
        hy_error(msg);
    }
    l = hy_ln_micro(base) - 6907755LL;
    e9 = e * l;
    if (e9 > 7000000000LL || e9 < -7000000000LL) {
        snprintf(msg, sizeof msg, "幂千分 的结果超出范围（指数需在 ±7 nat 内），底 %lld 指 %lld", base, e);
        hy_error(msg);
    }
    return hy_exp_micro(e9);
}


/* T795：对数底千分(值, 底) → round(1000·log_底(值))；值 ∈ [1, 1e15]、底 ∈ [2, 1e9]
   ln 走 1e-6 定点表（hy_ln_micro），结果 = (2000·ln(v) + ln(b)) / (2·ln(b))，纯整数 */
static HyVal hy_log_base_milli(HyVal a, HyVal b) {
    long long v = hy_bit_arg(a, "对数底千分 的值");
    long long base = hy_bit_arg(b, "对数底千分 的底");
    long long lv, lb;
    char msg[300];
    if (v < 1 || v > 1000000000000000LL) {
        snprintf(msg, sizeof msg, "对数底千分 的值 需要在 1..1000000000000000 之间，实际是 %lld", v);
        hy_error(msg);
    }
    if (base < 2 || base > 1000000000LL) {
        snprintf(msg, sizeof msg, "对数底千分 的底 需要在 2..1000000000 之间，实际是 %lld", base);
        hy_error(msg);
    }
    lv = hy_ln_micro(v);
    lb = hy_ln_micro(base);
    return hy_int((2000LL * lv + lb) / (2LL * lb));
}

/* T804：反双曲函数 —— asinh/acosh/atanh 的千分口径，复用 T785 的 hy_ln_micro（1e-6 定点 ln）。
   真数放大到 1e6 定点：P = 1000·|v| + √((v² ± 1e6)·1e6)（hy_u64_sqrt 误差 < 1，相对 1e-9），
   于是 ln(P) − ln(1e6) 就是 asinh/acosh 的自然对数值，最后半入除以 1000 得千分。
   atanh 不需要开方：整数比 (1000+v)/(1000−v) 两次取 ln 相减，除以 2000。 */
#define HY_LN_1E6_1E6 13815510LL

static HyVal hy_asinh_milli(HyVal a) {
    long long v = hy_bit_arg(a, "反双曲正弦千分 的值");
    long long av, p, r;
    char msg[260];
    if (v < -1000000LL || v > 1000000LL) {
        snprintf(msg, sizeof msg, "反双曲正弦千分 的值 需要在 -1000000..1000000 之间，实际是 %lld", v);
        hy_error(msg);
    }
    av = v < 0 ? -v : v;
    p = 1000LL * av + (long long)hy_u64_sqrt((unsigned long long)(av * av + 1000000LL) * 1000000ULL);
    r = hy_half_round(hy_ln_micro(p) - HY_LN_1E6_1E6, 1000LL);
    return hy_int(v < 0 ? -r : r);
}

static HyVal hy_acosh_milli(HyVal a) {
    long long v = hy_bit_arg(a, "反双曲余弦千分 的值");
    long long p;
    char msg[260];
    if (v < 1000LL || v > 1000000LL) {
        snprintf(msg, sizeof msg, "反双曲余弦千分 的值 需要在 1000..1000000 之间，实际是 %lld", v);
        hy_error(msg);
    }
    p = 1000LL * v + (long long)hy_u64_sqrt((unsigned long long)(v * v - 1000000LL) * 1000000ULL);
    return hy_int(hy_half_round(hy_ln_micro(p) - HY_LN_1E6_1E6, 1000LL));
}

static HyVal hy_atanh_milli(HyVal a) {
    long long v = hy_bit_arg(a, "反双曲正切千分 的值");
    char msg[260];
    if (v < -999LL || v > 999LL) {
        snprintf(msg, sizeof msg, "反双曲正切千分 的值 需要在 -999..999 之间，实际是 %lld", v);
        hy_error(msg);
    }
    return hy_int(hy_half_round(hy_ln_micro(1000LL + v) - hy_ln_micro(1000LL - v), 2000LL));
}

/* T168：64 位整数立方根（向下取整，负数报错）；逐位求根，用 128 位比较避免溢出 */
static HyVal hy_int_cbrt(HyVal a) {
    long long x = hy_bit_arg(a, "整数立方根");
    if (x < 0) hy_error("整数立方根 的操作数不能为负数");
    unsigned long long n = (unsigned long long)x;
    unsigned long long r = 0;
    unsigned long long bit = 1ULL << 20;
    while (bit != 0) {
        unsigned long long t = r + bit;
        if ((unsigned __int128)t * t * t <= (unsigned __int128)n) r = t;
        bit >>= 1;
    }
    return hy_int((long long)r);
}

/* T807：立方根千分 floor(cbrt(n)*1000)，n ≤ 10^18；二分 + 128 位比较避免溢出 */
static HyVal hy_cbrt_milli(HyVal a) {
    long long x = hy_bit_arg(a, "立方根千分");
    if (x < 0) hy_error("立方根千分 的操作数不能为负数");
    if (x > 1000000000000000000LL) {
        char msg[260];
        snprintf(msg, sizeof msg, "立方根千分 的值 不能超过 1000000000000000000，实际是 %lld", x);
        hy_error(msg);
    }
    unsigned __int128 target = (unsigned __int128)(unsigned long long)x * 1000000000ULL;
    unsigned long long lo = 0, hi = 1000000000ULL;
    while (lo < hi) {
        unsigned long long mid = lo + (hi - lo + 1) / 2;
        if ((unsigned __int128)mid * mid * mid <= target) lo = mid; else hi = mid - 1;
    }
    return hy_int((long long)lo);
}

/* T807：整数四次方根 floor(n^(1/4))，n ≤ 10^18；先两次 isqrt 再上下夹逼 */
static HyVal hy_int_iroot4(HyVal a) {
    long long x = hy_bit_arg(a, "整数四次方根");
    if (x < 0) hy_error("整数四次方根 的操作数不能为负数");
    if (x > 1000000000000000000LL) {
        char msg[260];
        snprintf(msg, sizeof msg, "整数四次方根 的值 不能超过 1000000000000000000，实际是 %lld", x);
        hy_error(msg);
    }
    unsigned long long n = (unsigned long long)x;
    unsigned long long r = hy_u64_sqrt(hy_u64_sqrt(n));
    while ((unsigned __int128)(r + 1) * (r + 1) * (r + 1) * (r + 1) <= (unsigned __int128)n) r++;
    while ((unsigned __int128)r * r * r * r > (unsigned __int128)n) r--;
    return hy_int((long long)r);
}

/* T810：128 位无符号整数平方根 floor(sqrt(n))；二分，比较用 unsigned __int128 */
static unsigned __int128 hy_u128_sqrt(unsigned __int128 n) {
    unsigned __int128 lo = 0, hi = 1ULL << 63;
    while (lo < hi) {
        unsigned __int128 mid = lo + (hi - lo + 1) / 2;
        if (mid * mid <= n) lo = mid; else hi = mid - 1;
    }
    return lo;
}

/* T810：整数平方根千分 floor(sqrt(n)*1000)，n ≤ 10^18 → 结果 ≤ 10^12 */
static HyVal hy_int_sqrt_milli(HyVal a) {
    long long x = hy_bit_arg(a, "整数平方根千分");
    if (x < 0) hy_error("整数平方根千分 的操作数不能为负数");
    if (x > 1000000000000000000LL) {
        char msg[260];
        snprintf(msg, sizeof msg, "整数平方根千分 的值 不能超过 1000000000000000000，实际是 %lld", x);
        hy_error(msg);
    }
    unsigned __int128 target = (unsigned __int128)(unsigned long long)x * 1000000ULL;
    return hy_int((long long)hy_u128_sqrt(target));
}

/* T810：整数五次方根 floor(n^(1/5))，n ≤ 10^18 → 结果 ≤ 3981 */
static HyVal hy_int_iroot5(HyVal a) {
    long long x = hy_bit_arg(a, "整数五次方根");
    if (x < 0) hy_error("整数五次方根 的操作数不能为负数");
    if (x > 1000000000000000000LL) {
        char msg[260];
        snprintf(msg, sizeof msg, "整数五次方根 的值 不能超过 1000000000000000000，实际是 %lld", x);
        hy_error(msg);
    }
    unsigned __int128 n = (unsigned __int128)(unsigned long long)x;
    unsigned long long lo = 0, hi = 3982ULL;
    while (lo < hi) {
        unsigned long long mid = lo + (hi - lo + 1) / 2;
        unsigned __int128 m = mid;
        if (m * m * m * m * m <= n) lo = mid; else hi = mid - 1;
    }
    return hy_int((long long)lo);
}

/* T813：base^k ≤ limit 判定；用 limit/base 预判避免 128 位溢出（base = 0 时恒真） */
static int hy_u128_pow_le(unsigned long long base, int k, unsigned __int128 limit) {
    unsigned __int128 p = 1;
    if (base == 0) return 1;
    for (int i = 0; i < k; ++i) {
        if (p > limit / base) return 0;
        p *= base;
    }
    return 1;
}

/* T816：斜边 floor(sqrt(纵^2+横^2))，|纵|,|横| ≤ 10^9 → 平方和 ≤ 2·10^18 */
static unsigned __int128 hy_hypot_sum(HyVal a, HyVal b, const char *who) {
    long long y = hy_bit_arg(a, who);
    long long x = hy_bit_arg(b, who);
    char msg[320];
    if (y > 1000000000LL || y < -1000000000LL) {
        snprintf(msg, sizeof msg, "%s 的纵 绝对值 不能超过 1000000000，实际是 %lld", who, y);
        hy_error(msg);
    }
    if (x > 1000000000LL || x < -1000000000LL) {
        snprintf(msg, sizeof msg, "%s 的横 绝对值 不能超过 1000000000，实际是 %lld", who, x);
        hy_error(msg);
    }
    unsigned long long ay = (unsigned long long)(y < 0 ? -y : y);
    unsigned long long ax = (unsigned long long)(x < 0 ? -x : x);
    return (unsigned __int128)ay * ay + (unsigned __int128)ax * ax;
}

static HyVal hy_int_hypot(HyVal a, HyVal b) {
    unsigned __int128 n = hy_hypot_sum(a, b, "斜边");
    return hy_int((long long)hy_u128_sqrt(n));
}

/* T816：斜边千分 floor(1000·hypot)，结果 ≤ 1414213562373；被开方数 ≤ 2·10^24 需 128 位 */
static HyVal hy_int_hypot_milli(HyVal a, HyVal b) {
    unsigned __int128 n = hy_hypot_sum(a, b, "斜边千分");
    return hy_int((long long)hy_u128_sqrt(n * 1000000ULL));
}

/* T819：斜边三 floor(sqrt(甲^2+乙^2+丙^2))，|甲|,|乙|,|丙| ≤ 10^9 → 平方和 ≤ 3·10^18 */
static unsigned __int128 hy_hypot3_sum(HyVal a, HyVal b, HyVal c, const char *who) {
    long long v[3];
    const char *nm[3];
    v[0] = hy_bit_arg(a, who);
    v[1] = hy_bit_arg(b, who);
    v[2] = hy_bit_arg(c, who);
    nm[0] = "甲"; nm[1] = "乙"; nm[2] = "丙";
    char msg[320];
    unsigned __int128 n = 0;
    for (int i = 0; i < 3; ++i) {
        if (v[i] > 1000000000LL || v[i] < -1000000000LL) {
            snprintf(msg, sizeof msg, "%s 的%s 绝对值 不能超过 1000000000，实际是 %lld", who, nm[i], v[i]);
            hy_error(msg);
        }
        unsigned long long av = (unsigned long long)(v[i] < 0 ? -v[i] : v[i]);
        n += (unsigned __int128)av * av;
    }
    return n;
}

static HyVal hy_int_hypot3(HyVal a, HyVal b, HyVal c) {
    unsigned __int128 n = hy_hypot3_sum(a, b, c, "斜边三");
    return hy_int((long long)hy_u128_sqrt(n));
}

/* T819：斜边三千分 floor(1000·hypot3)，结果 ≤ 1732050807568；被开方数 ≤ 3·10^24 需 128 位 */
static HyVal hy_int_hypot3_milli(HyVal a, HyVal b, HyVal c) {
    unsigned __int128 n = hy_hypot3_sum(a, b, c, "斜边三千分");
    return hy_int((long long)hy_u128_sqrt(n * 1000000ULL));
}

/* T822：整数除法四舍五入（远离零），分母可负；与解释器 _四舍五入除 逐位一致 */
static long long hy_i64_rdiv(long long n, long long d) {
    long long an, ad, q;
    if (d == 0) return 0;
    an = n < 0 ? -n : n;
    ad = d < 0 ? -d : d;
    q = (an + ad / 2) / ad;
    return ((n < 0) != (d < 0)) ? -q : q;
}

/* T822：正切/余切千分，由 hy_sin_milli 现算；|cos|（或 |sin|）< 50 时商能放大到 2·10^4 以上，
   精度已失去意义，故报错而不是返回一个看似有限的数字。 */
static HyVal hy_int_tan_milli(HyVal a) {
    long long x = hy_bit_arg(a, "正切千分");
    char msg[300];
    long long s, c;
    if (x > 100000000000LL || x < -100000000000LL) {
        snprintf(msg, sizeof msg, "正切千分 的角度千分 绝对值 不能超过 100000000000，实际是 %lld", x);
        hy_error(msg);
    }
    s = hy_bit_arg(hy_sin_milli(hy_int(x)), "正切千分");
    c = hy_bit_arg(hy_sin_milli(hy_int(x + 90000)), "正切千分");
    if (c > -50 && c < 50) {
        snprintf(msg, sizeof msg, "正切千分 的角度 过于接近 90 度的整数倍，实际是 %lld", x);
        hy_error(msg);
    }
    return hy_int(hy_i64_rdiv(s * 1000, c));
}

static HyVal hy_int_cot_milli(HyVal a) {
    long long x = hy_bit_arg(a, "余切千分");
    char msg[300];
    long long s, c;
    if (x > 100000000000LL || x < -100000000000LL) {
        snprintf(msg, sizeof msg, "余切千分 的角度千分 绝对值 不能超过 100000000000，实际是 %lld", x);
        hy_error(msg);
    }
    s = hy_bit_arg(hy_sin_milli(hy_int(x)), "余切千分");
    c = hy_bit_arg(hy_sin_milli(hy_int(x + 90000)), "余切千分");
    if (s > -50 && s < 50) {
        snprintf(msg, sizeof msg, "余切千分 的角度 过于接近 0 度的整数倍，实际是 %lld", x);
        hy_error(msg);
    }
    return hy_int(hy_i64_rdiv(c * 1000, s));
}

/* T827：正割/余割千分，sec×1000 = 10^6 / cos_milli，csc×1000 = 10^6 / sin_milli；
   与 T822 同一阈值：|cos|（或 |sin|）< 50 时商已放大到 2·10^4 以上，精度失去意义，报错。 */
static HyVal hy_int_sec_milli(HyVal a) {
    long long x = hy_bit_arg(a, "正割千分");
    char msg[300];
    long long c;
    if (x > 100000000000LL || x < -100000000000LL) {
        snprintf(msg, sizeof msg, "正割千分 的角度千分 绝对值 不能超过 100000000000，实际是 %lld", x);
        hy_error(msg);
    }
    c = hy_bit_arg(hy_sin_milli(hy_int(x + 90000)), "正割千分");
    if (c > -50 && c < 50) {
        snprintf(msg, sizeof msg, "正割千分 的角度 过于接近 90 度的整数倍，实际是 %lld", x);
        hy_error(msg);
    }
    return hy_int(hy_i64_rdiv(1000000, c));
}

static HyVal hy_int_csc_milli(HyVal a) {
    long long x = hy_bit_arg(a, "余割千分");
    char msg[300];
    long long s;
    if (x > 100000000000LL || x < -100000000000LL) {
        snprintf(msg, sizeof msg, "余割千分 的角度千分 绝对值 不能超过 100000000000，实际是 %lld", x);
        hy_error(msg);
    }
    s = hy_bit_arg(hy_sin_milli(hy_int(x)), "余割千分");
    if (s > -50 && s < 50) {
        snprintf(msg, sizeof msg, "余割千分 的角度 过于接近 0 度的整数倍，实际是 %lld", x);
        hy_error(msg);
    }
    return hy_int(hy_i64_rdiv(1000000, s));
}

/* 定点乘除专用：四舍五入除，但允许 |n| = 2^63（hy_i64_rdiv 里的 an = -n 在 INT64_MIN 上会溢出，
   两者的差别只在这一点上，正常区间逐位一致）。 */
static long long hy_i64_rdiv_wide(long long n, long long d) {
    unsigned long long an = n < 0 ? 0ULL - (unsigned long long)n : (unsigned long long)n;
    unsigned long long ad = d < 0 ? 0ULL - (unsigned long long)d : (unsigned long long)d;
    unsigned long long q = (an + ad / 2) / ad;
    if ((n < 0) != (d < 0)) {
        if (q == 9223372036854775808ULL) return (-9223372036854775807LL - 1);
        return -(long long)q;
    }
    if (q > 9223372036854775807ULL) return 9223372036854775807LL; /* 上游已拒绝，防呆 */
    return (long long)q;
}

/* T831：定点乘除 —— round(甲·乙 / 分母)，四舍五入（远离零）；分母为 0、乘积或结果溢出都报错。
   乘积用 __int128 判溢出（int64 相乘直接溢出是未定义行为），商的溢出只剩 p = INT64_MIN、d = -1 一种。
   与解释器 _b_定点乘除 逐位一致。 */
static HyVal hy_int_mul_div(HyVal a, HyVal b, HyVal c) {
    long long x = hy_bit_arg(a, "定点乘除");
    long long y = hy_bit_arg(b, "定点乘除");
    long long d = hy_bit_arg(c, "定点乘除 的分母");
    __int128 p;
    char msg[300];
    if (d == 0) {
        hy_error("定点乘除 的分母 不能为 0");
    }
    p = (__int128)x * (__int128)y;
    if (p > (__int128)9223372036854775807LL || p < -(__int128)9223372036854775807LL - 1) {
        snprintf(msg, sizeof msg, "定点乘除 的乘积超出 64 位有符号整数范围，实际是 %lld 乘 %lld", x, y);
        hy_error(msg);
    }
    if ((long long)p == (-9223372036854775807LL - 1) && d == -1) {
        snprintf(msg, sizeof msg, "定点乘除 的结果超出 64 位有符号整数范围，实际是 %lld 乘 %lld 除以 %lld",
                 x, y, d);
        hy_error(msg);
    }
    return hy_int(hy_i64_rdiv_wide((long long)p, d));
}
/* T813：整数开方根 floor(n^(1/k))，n ≤ 10^18，k ∈ 2..63；结果 ≤ 10^9 */
static HyVal hy_int_iroot(HyVal a, HyVal b) {
    long long x = hy_bit_arg(a, "整数开方根");
    long long k = hy_bit_arg(b, "整数开方根 的次数");
    if (x < 0) hy_error("整数开方根 的操作数不能为负数");
    if (x > 1000000000000000000LL) {
        char msg[260];
        snprintf(msg, sizeof msg, "整数开方根 的值 不能超过 1000000000000000000，实际是 %lld", x);
        hy_error(msg);
    }
    if (k < 2 || k > 63) {
        char msg[260];
        snprintf(msg, sizeof msg, "整数开方根 的次数 需要在 2 到 63 之间，实际是 %lld", k);
        hy_error(msg);
    }
    unsigned __int128 limit = (unsigned __int128)(unsigned long long)x;
    unsigned long long lo = 0, hi = 1000000000ULL;
    while (lo < hi) {
        unsigned long long mid = lo + (hi - lo + 1) / 2;
        if (hy_u128_pow_le(mid, (int)k, limit)) lo = mid; else hi = mid - 1;
    }
    return hy_int((long long)lo);
}

/* T813：整数开方根千分 floor(1000·n^(1/k))，n ≤ 10^18，k ∈ 2..6（n·1000^k ≤ 10^36 落在 128 位内） */
static HyVal hy_int_iroot_milli(HyVal a, HyVal b) {
    long long x = hy_bit_arg(a, "整数开方根千分");
    long long k = hy_bit_arg(b, "整数开方根千分 的次数");
    if (x < 0) hy_error("整数开方根千分 的操作数不能为负数");
    if (x > 1000000000000000000LL) {
        char msg[260];
        snprintf(msg, sizeof msg, "整数开方根千分 的值 不能超过 1000000000000000000，实际是 %lld", x);
        hy_error(msg);
    }
    if (k < 2 || k > 6) {
        char msg[260];
        snprintf(msg, sizeof msg, "整数开方根千分 的次数 需要在 2 到 6 之间，实际是 %lld", k);
        hy_error(msg);
    }
    unsigned __int128 limit = (unsigned __int128)(unsigned long long)x;
    for (int i = 0; i < (int)k; ++i) limit *= 1000ULL;
    unsigned long long lo = 0, hi = 1000000000000ULL;
    while (lo < hi) {
        unsigned long long mid = lo + (hi - lo + 1) / 2;
        if (hy_u128_pow_le(mid, (int)k, limit)) lo = mid; else hi = mid - 1;
    }
    return hy_int((long long)lo);
}

/* T174：64 位整数乘幂（精确，溢出报错；指数非负） */
static HyVal hy_int_pow(HyVal a, HyVal b) {
    long long base = hy_bit_arg(a, "整数乘幂 的底");
    long long e = hy_bit_arg(b, "整数乘幂 的指数");
    if (e < 0) hy_error("整数乘幂 的指数不能为负数");
    if (base == 0) return hy_int(e > 0 ? 0 : 1);
    if (base == 1) return hy_int(1);
    if (base == -1) return hy_int((e % 2) == 0 ? 1 : -1);
    if (e > 63) hy_error("整数乘幂 的结果超出 64 位有符号整数范围");
    long long r = 1;
    for (long long i = 0; i < e; ++i) {
        if (__builtin_mul_overflow(r, base, &r))
            hy_error("整数乘幂 的结果超出 64 位有符号整数范围");
    }
    return hy_int(r);
}

/* T175：整数对数 floor(log_底(甲))，甲 ≥ 1、底 ≥ 2；只做整数除法 */
static HyVal hy_int_log(HyVal a, HyVal b) {
    long long x = hy_bit_arg(a, "整数对数 的甲");
    long long base = hy_bit_arg(b, "整数对数 的底");
    if (x < 1) hy_error("整数对数 的甲 必须是正整数");
    if (base < 2) hy_error("整数对数 的底 必须是不小于 2 的整数");
    long long n = 0;
    while (x >= base) {
        x /= base;
        n += 1;
    }
    return hy_int(n);
}

/* T177：模幂（底**幂 mod 模；模 ≥ 1、幂 ≥ 0；负数底归一到非负余数） */
static HyVal hy_int_modpow(HyVal a, HyVal b, HyVal c) {
    long long base = hy_bit_arg(a, "模幂 的底");
    long long e = hy_bit_arg(b, "模幂 的幂");
    long long m = hy_bit_arg(c, "模幂 的模");
    if (e < 0) hy_error("模幂 的幂不能为负数");
    if (m < 1) hy_error("模幂 的模 必须是正整数");
    long long rem = base % m;
    if (rem < 0) rem += m;
    unsigned long long mod = (unsigned long long)m;
    unsigned long long r = (unsigned long long)rem;
    unsigned long long acc = 1ULL % mod;
    unsigned long long ex = (unsigned long long)e;
    while (ex != 0) {
        if (ex & 1ULL) acc = (unsigned long long)(((unsigned __int128)acc * r) % mod);
        r = (unsigned long long)(((unsigned __int128)r * r) % mod);
        ex >>= 1;
    }
    return hy_int((long long)acc);
}

/* T178：最大公约数（|甲|、|乙| 的欧几里得，gcd(0,0)=0；结果超 int64 报错） */
static unsigned long long hy_uabs(long long x) {
    return x < 0 ? (unsigned long long)(-(x + 1)) + 1ULL : (unsigned long long)x;
}

static HyVal hy_int_gcd(HyVal a, HyVal b) {
    long long x = hy_bit_arg(a, "最大公约数 的甲");
    long long y = hy_bit_arg(b, "最大公约数 的乙");
    unsigned long long u = hy_uabs(x);
    unsigned long long v = hy_uabs(y);
    while (v != 0) {
        unsigned long long t = u % v;
        u = v;
        v = t;
    }
    if (u > 9223372036854775807ULL)
        hy_error("最大公约数 的结果超出 64 位有符号整数范围");
    return hy_int((long long)u);
}

/* T178：最小公倍数（任一为 0 得 0；甲/最大公约数*乙 用 128 位查范围） */
static HyVal hy_int_lcm(HyVal a, HyVal b) {
    long long x = hy_bit_arg(a, "最小公倍数 的甲");
    long long y = hy_bit_arg(b, "最小公倍数 的乙");
    unsigned long long u = hy_uabs(x);
    unsigned long long v = hy_uabs(y);
    if (u == 0 || v == 0) return hy_int(0);
    unsigned long long p = u, q = v;
    while (q != 0) {
        unsigned long long t = p % q;
        p = q;
        q = t;
    }
    unsigned __int128 m = (unsigned __int128)(u / p) * v;
    if (m > 9223372036854775807ULL)
        hy_error("最小公倍数 的结果超出 64 位有符号整数范围");
    return hy_int((long long)m);
}

/* T182：模逆（甲 在模 下的乘法逆元；模 ≥ 2，甲 与 模 必须互素；结果落在 [0, 模)） */
static HyVal hy_int_modinv(HyVal a, HyVal b) {
    long long x = hy_bit_arg(a, "模逆 的甲");
    long long m = hy_bit_arg(b, "模逆 的模");
    if (m < 2) hy_error("模逆 的模 必须是大于 1 的整数");
    unsigned long long mod = (unsigned long long)m;
    long long xr = x % m;                    /* 落在 (-m, m)；先判符号再补模，避免 x%m + m 溢出 */
    if (xr < 0) xr += m;
    unsigned long long r = (unsigned long long)xr;
    /* 迭代式扩展欧几里得：系数用 __int128 防 q*t 溢出 */
    __int128 old_r = (__int128)r, rr = (__int128)mod;
    __int128 old_s = 1, ss = 0;
    while (rr != 0) {
        __int128 q = old_r / rr;
        __int128 t = old_r - q * rr; old_r = rr; rr = t;
        t = old_s - q * ss; old_s = ss; ss = t;
    }
    if (old_r != 1) hy_error("模逆 不存在：甲 与 模 不互素");
    __int128 inv = old_s % (__int128)mod;
    if (inv < 0) inv += (__int128)mod;
    return hy_int((long long)inv);
}

/* T183：阶乘模（甲! mod 模；甲 0..1000000，模 ≥ 1；acc 为 0 后提前收敛） */
static HyVal hy_int_facmod(HyVal a, HyVal b) {
    long long n = hy_bit_arg(a, "阶乘模 的甲");
    long long m = hy_bit_arg(b, "阶乘模 的模");
    if (n < 0) hy_error("阶乘模 的甲不能为负数");
    if (n > 1000000) hy_error("阶乘模 的甲 不能超过 1000000");
    if (m < 1) hy_error("阶乘模 的模 必须是正整数");
    unsigned long long mod = (unsigned long long)m;
    unsigned long long acc = 1ULL % mod;
    for (long long i = 2; i <= n && acc != 0; ++i)
        acc = (unsigned long long)(((unsigned __int128)acc * (unsigned long long)i) % mod);
    return hy_int((long long)acc);
}

/* T186/T187：数论三件套（欧拉函数 / 约数个数 / 约数之和；甲 1..10^12，试除法，与解释器同法） */
static long long hy_num_arg(HyVal v, const char *fn) {
    char nm[160], msg[220];
    snprintf(nm, sizeof nm, "%s 的甲", fn);
    long long n = hy_bit_arg(v, nm);
    if (n < 1) {
        snprintf(msg, sizeof msg, "%s 的甲 必须是正整数", fn);
        hy_error(msg);
    }
    if (n > 1000000000000LL) {
        snprintf(msg, sizeof msg, "%s 的甲 不能超过 1000000000000", fn);
        hy_error(msg);
    }
    return n;
}

static HyVal hy_int_phi(HyVal v) {
    long long n = hy_num_arg(v, "欧拉函数");
    long long r = n, m = n;
    for (long long p = 2; p * p <= m; ++p) {
        if (m % p == 0) {
            while (m % p == 0) m /= p;
            r -= r / p;
        }
    }
    if (m > 1) r -= r / m;
    return hy_int(r);
}

static HyVal hy_int_tau(HyVal v) {
    long long n = hy_num_arg(v, "约数个数");
    long long c = 1, m = n;
    for (long long p = 2; p * p <= m; ++p) {
        if (m % p == 0) {
            long long e = 0;
            while (m % p == 0) { m /= p; ++e; }
            c *= e + 1;
        }
    }
    if (m > 1) c *= 2;
    return hy_int(c);
}

static HyVal hy_int_sigma(HyVal v) {
    long long n = hy_num_arg(v, "约数之和");
    unsigned __int128 s = 1;
    long long m = n;
    for (long long p = 2; p * p <= m; ++p) {
        if (m % p == 0) {
            unsigned __int128 t = 1, q = 1;
            while (m % p == 0) { m /= p; q *= (unsigned __int128)p; t += q; }
            s *= t;
        }
    }
    if (m > 1) s *= (unsigned __int128)(1 + m);
    if (s > 9223372036854775807ULL)
        hy_error("约数之和 的结果超出 64 位有符号整数范围");
    return hy_int((long long)s);
}

static HyVal hy_int_mobius(HyVal v) {
    long long n = hy_num_arg(v, "莫比乌斯函数");
    if (n == 1) return hy_int(1);
    long long r = 1, m = n;
    for (long long p = 2; p * p <= m; ++p) {
        if (m % p == 0) {
            m /= p;
            if (m % p == 0) return hy_int(0);
            r = -r;
        }
    }
    if (m > 1) r = -r;
    return hy_int(r);
}

/* 最小质因数：甲 2..10^12；甲 为素数时返回甲本身 */
static HyVal hy_int_spf(HyVal v) {
    char nm[160], msg[220];
    snprintf(nm, sizeof nm, "%s 的甲", "最小质因数");
    long long n = hy_bit_arg(v, nm);
    if (n < 2) {
        snprintf(msg, sizeof msg, "%s 的甲 必须是大于 1 的整数", "最小质因数");
        hy_error(msg);
    }
    if (n > 1000000000000LL) {
        snprintf(msg, sizeof msg, "%s 的甲 不能超过 1000000000000", "最小质因数");
        hy_error(msg);
    }
    for (long long p = 2; p * p <= n; ++p)
        if (n % p == 0) return hy_int(p);
    return hy_int(n);
}

/* T197/T198：素性判定 / 下一个素数（确定性 Miller-Rabin，bool 判定用 12 个基底，覆盖全部 int64） */
static int hy_is_prime_ll(long long n) {
    if (n < 2) return 0;
    static const long long sp[12] = {2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37};
    for (int i = 0; i < 12; ++i)
        if (n % sp[i] == 0) return n == sp[i];
    long long d = n - 1;
    int s = 0;
    while ((d & 1) == 0) { d >>= 1; ++s; }
    unsigned __int128 mod = (unsigned __int128)n;
    for (int i = 0; i < 12; ++i) {
        unsigned __int128 x = 1, b = (unsigned __int128)sp[i];
        long long e = d;
        while (e > 0) {
            if (e & 1) x = x * b % mod;
            b = b * b % mod;
            e >>= 1;
        }
        if (x == 1 || x == mod - 1) continue;
        int ok = 0;
        for (int j = 0; j < s - 1; ++j) {
            x = x * x % mod;
            if (x == mod - 1) { ok = 1; break; }
        }
        if (!ok) return 0;
    }
    return 1;
}

static HyVal hy_int_isp(HyVal v) {
    char nm[160], msg[220];
    snprintf(nm, sizeof nm, "%s 的甲", "素性判定");
    long long n = hy_bit_arg(v, nm);
    if (n < 0) {
        snprintf(msg, sizeof msg, "%s 的甲 不能是负数", "素性判定");
        hy_error(msg);
    }
    return hy_bool(hy_is_prime_ll(n));
}

static HyVal hy_int_nextp(HyVal v) {
    char nm[160], msg[220];
    snprintf(nm, sizeof nm, "%s 的甲", "下一个素数");
    long long n = hy_bit_arg(v, nm);
    if (n < 0) {
        snprintf(msg, sizeof msg, "%s 的甲 不能是负数", "下一个素数");
        hy_error(msg);
    }
    long long c = n > 2 ? n : 2;
    while (!hy_is_prime_ll(c)) {
        if (c == 9223372036854775807LL) {
            snprintf(msg, sizeof msg, "%s 在 9223372036854775807 以内不存在", "下一个素数");
            hy_error(msg);
        }
        ++c;
    }
    return hy_int(c);
}

/* T203：模乘法（甲 × 乙 mod 模，精确；用 __int128 承接 64 位乘积） */
static HyVal hy_int_mulmod(HyVal av, HyVal bv, HyVal mv) {
    char nm[160], msg[220];
    snprintf(nm, sizeof nm, "%s 的甲", "模乘法");
    long long a = hy_bit_arg(av, nm);
    snprintf(nm, sizeof nm, "%s 的乙", "模乘法");
    long long b = hy_bit_arg(bv, nm);
    snprintf(nm, sizeof nm, "%s 的模", "模乘法");
    long long m = hy_bit_arg(mv, nm);
    if (m < 1) {
        snprintf(msg, sizeof msg, "%s 的模 必须大于 0", "模乘法");
        hy_error(msg);
    }
    long long pa = a % m; if (pa < 0) pa += m;
    long long pb = b % m; if (pb < 0) pb += m;
    unsigned __int128 p = (unsigned __int128)pa * (unsigned __int128)pb;
    return hy_int((long long)(p % (unsigned __int128)m));
}

/* T204：前一个素数（不大于甲 的最大素数，甲 >= 2） */
static HyVal hy_int_prevp(HyVal v) {
    char nm[160], msg[220];
    snprintf(nm, sizeof nm, "%s 的甲", "前一个素数");
    long long n = hy_bit_arg(v, nm);
    if (n < 2) {
        snprintf(msg, sizeof msg, "%s 的甲 必须大于 1", "前一个素数");
        hy_error(msg);
    }
    long long c = n;
    while (!hy_is_prime_ll(c)) --c;
    return hy_int(c);
}

/* T210/T211：模平方根（Tonelli–Shanks）/ 质因数分解 */
static unsigned __int128 hy_powmod128(unsigned __int128 b, unsigned __int128 e, unsigned __int128 m) {
    if (m == 1) return 0;
    unsigned __int128 r = 1 % m;
    b %= m;
    while (e > 0) {
        if (e & 1) r = r * b % m;
        b = b * b % m;
        e >>= 1;
    }
    return r;
}

static HyVal hy_int_modsqrt(HyVal av, HyVal mv) {
    char nm[160], msg[220];
    snprintf(nm, sizeof nm, "%s 的甲", "模平方根");
    long long a = hy_bit_arg(av, nm);
    snprintf(nm, sizeof nm, "%s 的模", "模平方根");
    long long m = hy_bit_arg(mv, nm);
    if (m < 3 || !hy_is_prime_ll(m)) {
        snprintf(msg, sizeof msg, "%s 的模 必须是不小于 3 的素数", "模平方根");
        hy_error(msg);
    }
    long long r0 = a % m;
    if (r0 < 0) r0 += m;
    if (r0 == 0) return hy_int(0);
    unsigned __int128 mod = (unsigned __int128)m;
    unsigned __int128 rr = (unsigned __int128)r0;
    unsigned __int128 e = (unsigned __int128)((m - 1) / 2);
    if (hy_powmod128(rr, e, mod) != 1) return hy_int(-1);
    long long q = m - 1;
    int s = 0;
    while ((q & 1) == 0) { q >>= 1; ++s; }
    long long z = 2;
    while (hy_powmod128((unsigned __int128)z, e, mod) != mod - 1) ++z;
    unsigned __int128 c = hy_powmod128((unsigned __int128)z, (unsigned __int128)q, mod);
    unsigned __int128 x = hy_powmod128(rr, (unsigned __int128)((q + 1) / 2), mod);
    unsigned __int128 t = hy_powmod128(rr, (unsigned __int128)q, mod);
    int k = s;
    while (t != 1) {
        int i = 1;
        unsigned __int128 tt = t * t % mod;
        while (tt != 1) { tt = tt * tt % mod; ++i; }
        unsigned long long ex = 1ULL << (k - i - 1);
        unsigned __int128 b = hy_powmod128(c, (unsigned __int128)ex, mod);
        x = x * b % mod;
        c = b * b % mod;
        t = t * c % mod;
        k = i;
    }
    unsigned long long root = (unsigned long long)x;
    if (root > (unsigned long long)(m - (long long)root)) root = (unsigned long long)(m - (long long)root);
    return hy_int((long long)root);
}

static HyVal hy_int_factorize(HyVal v) {
    char nm[160], msg[220];
    snprintf(nm, sizeof nm, "%s 的甲", "质因数分解");
    long long n = hy_bit_arg(v, nm);
    if (n < 2) {
        snprintf(msg, sizeof msg, "%s 的甲 必须大于 1", "质因数分解");
        hy_error(msg);
    }
    if (n > 1000000000000LL) {
        snprintf(msg, sizeof msg, "%s 的甲 不能超过 1000000000000", "质因数分解");
        hy_error(msg);
    }
    HyVal list = hy_list();
    long long d = 2;
    while (d * d <= n) {
        while (n % d == 0) { hy_list_push(list, hy_int(d)); n /= d; }
        d += (d == 2) ? 1 : 2;
    }
    if (n > 1) hy_list_push(list, hy_int(n));
    return list;
}

/* T216：离散对数（BSGS；模为 3..2×10^9 的素数） */
typedef struct { long long v; long long j; } HyStepRec;

static int hy_step_cmp(const void *pa, const void *pb) {
    const HyStepRec *a = (const HyStepRec *)pa;
    const HyStepRec *b = (const HyStepRec *)pb;
    if (a->v < b->v) return -1;
    if (a->v > b->v) return 1;
    if (a->j < b->j) return -1;
    if (a->j > b->j) return 1;
    return 0;
}

/* 模逆：a 与 m 互素、1 <= a < m，返回 [0,m) 内的逆 */
static long long hy_inv_ll(long long a, long long m) {
    long long r0 = m, r1 = a % m, s0 = 0, s1 = 1;
    while (r1 != 0) {
        long long q = r0 / r1;
        long long r2 = r0 - q * r1; r0 = r1; r1 = r2;
        long long s2 = s0 - q * s1; s0 = s1; s1 = s2;
    }
    long long res = s0 % m;
    if (res < 0) res += m;
    return res;
}

static HyVal hy_int_dlog(HyVal bv, HyVal tv, HyVal mv) {
    char nm[160], msg[220];
    snprintf(nm, sizeof nm, "%s 的底", "离散对数");
    long long b = hy_bit_arg(bv, nm);
    snprintf(nm, sizeof nm, "%s 的目标", "离散对数");
    long long t = hy_bit_arg(tv, nm);
    snprintf(nm, sizeof nm, "%s 的模", "离散对数");
    long long m = hy_bit_arg(mv, nm);
    if (m > 2000000000LL) {
        snprintf(msg, sizeof msg, "%s 的模 不能超过 2000000000", "离散对数");
        hy_error(msg);
    }
    if (m < 3 || !hy_is_prime_ll(m)) {
        snprintf(msg, sizeof msg, "%s 的模 必须是不小于 3 的素数", "离散对数");
        hy_error(msg);
    }
    long long base = b % m;
    if (base < 0) base += m;
    if (base == 0) {
        snprintf(msg, sizeof msg, "%s 的底 不能是 模 的倍数", "离散对数");
        hy_error(msg);
    }
    long long tgt = t % m;
    if (tgt < 0) tgt += m;
    if (tgt == 0) return hy_int(-1);
    if (tgt == 1) return hy_int(0);
    long long step = 1;
    while (step * step < m) ++step;
    HyStepRec *tab = (HyStepRec *)malloc(sizeof(HyStepRec) * (size_t)step);
    if (!tab) hy_error("离散对数 的 小步表 超出内存");
    long long g = 1;
    for (long long j = 0; j < step; ++j) {
        tab[j].v = g;
        tab[j].j = j;
        g = (long long)((unsigned __int128)g * (unsigned __int128)base % (unsigned __int128)m);
    }
    qsort(tab, (size_t)step, sizeof(HyStepRec), hy_step_cmp);
    unsigned __int128 bm = hy_powmod128((unsigned __int128)base, (unsigned __int128)step, (unsigned __int128)m);
    long long factor = hy_inv_ll((long long)bm, m);
    long long gamma = tgt;
    HyVal out = hy_int(-1);
    for (long long i = 0; i <= step; ++i) {
        long long lo = 0, hi = step;
        while (lo < hi) {
            long long mid = lo + (hi - lo) / 2;
            if (tab[mid].v < gamma) lo = mid + 1; else hi = mid;
        }
        if (lo < step && tab[lo].v == gamma) {
            long long x = i * step + tab[lo].j;
            if (x < m) { out = hy_int(x); break; }
        }
        gamma = (long long)((unsigned __int128)gamma * (unsigned __int128)factor % (unsigned __int128)m);
    }
    free(tab);
    return out;
}

/* T217：素数个数（π(甲)，甲 0..10^7，埃氏筛） */
static HyVal hy_int_primepi(HyVal v) {
    char nm[160], msg[220];
    snprintf(nm, sizeof nm, "%s 的甲", "素数个数");
    long long n = hy_bit_arg(v, nm);
    if (n < 0) {
        snprintf(msg, sizeof msg, "%s 的甲 不能为负数", "素数个数");
        hy_error(msg);
    }
    if (n > 10000000LL) {
        snprintf(msg, sizeof msg, "%s 的甲 不能超过 10000000", "素数个数");
        hy_error(msg);
    }
    if (n < 2) return hy_int(0);
    unsigned char *s = (unsigned char *)malloc((size_t)n + 1);
    if (!s) hy_error("素数个数 的 筛表 超出内存");
    memset(s, 1, (size_t)n + 1);
    s[0] = 0;
    s[1] = 0;
    for (long long i = 2; i * i <= n; ++i)
        if (s[i])
            for (long long j = i * i; j <= n; j += i) s[j] = 0;
    long long cnt = 0;
    for (long long i = 2; i <= n; ++i)
        if (s[i]) ++cnt;
    free(s);
    return hy_int(cnt);
}

/* T223：SHA-256（FIPS 180-4），输入文本按 UTF-8 编码，输出 64 位小写十六进制 */
static void hy_sha256_iv_raw(const unsigned char *data, size_t len, const uint32_t iv0[8], unsigned char out[32]) {
    static const uint32_t K[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
        0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
        0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
        0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
        0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
        0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
        0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
        0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
        0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
    };
    uint32_t h[8];
    memcpy(h, iv0, sizeof(h));
    size_t total = ((len + 8) / 64 + 1) * 64;
    unsigned char *buf = (unsigned char *)calloc(total, 1);
    if (!buf) hy_error("SHA256 的 缓冲区 超出内存");
    memcpy(buf, data, len);
    buf[len] = 0x80;
    uint64_t bitlen = (uint64_t)len * 8u;
    for (int i = 0; i < 8; ++i) buf[total - 1 - (size_t)i] = (unsigned char)(bitlen >> (8 * i));
    for (size_t off = 0; off < total; off += 64) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            const unsigned char *p = buf + off + 4 * i;
            w[i] = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
        }
        for (int i = 16; i < 64; ++i) {
            uint32_t x = w[i - 15], y = w[i - 2];
            uint32_t s0 = (x >> 7 | x << 25) ^ (x >> 18 | x << 14) ^ (x >> 3);
            uint32_t s1 = (y >> 17 | y << 15) ^ (y >> 19 | y << 13) ^ (y >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            uint32_t S1 = (e >> 6 | e << 26) ^ (e >> 11 | e << 21) ^ (e >> 25 | e << 7);
            uint32_t ch = (e & f) ^ ((~e) & g);
            uint32_t t1 = hh + S1 + ch + K[i] + w[i];
            uint32_t S0 = (a >> 2 | a << 30) ^ (a >> 13 | a << 19) ^ (a >> 22 | a << 10);
            uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t t2 = S0 + maj;
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    free(buf);
    for (int i = 0; i < 8; ++i) {
        out[4 * i + 0] = (unsigned char)(h[i] >> 24);
        out[4 * i + 1] = (unsigned char)(h[i] >> 16);
        out[4 * i + 2] = (unsigned char)(h[i] >> 8);
        out[4 * i + 3] = (unsigned char)(h[i]);
    }
}

static void hy_sha256_raw(const unsigned char *data, size_t len, unsigned char out[32]) {
    static const uint32_t IV[8] = {0x6A09E667u, 0xBB67AE85u, 0x3C6EF372u, 0xA54FF53Au,
                                   0x510E527Fu, 0x9B05688Cu, 0x1F83D9ABu, 0x5BE0CD19u};
    hy_sha256_iv_raw(data, len, IV, out);
}

static HyVal hy_sha256(HyVal v) {
    const char *s = hy_need_str(v, "SHA256");
    unsigned char d[32];
    hy_sha256_raw((const unsigned char *)s, strlen(s), d);
    char hex[65];
    for (int i = 0; i < 32; ++i) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    return hy_str(hex);
}

/* T611：文件哈希(路径)——文件原始字节的 SHA-256（二进制安全，不按文本解码），增量构建按内容判变 */
static HyVal hy_file_hash(HyVal p) {
    const char *path = hy_need_str(p, "文件哈希 的路径");
    struct stat st;
    if (stat(path, &st) != 0) {
        char msg[600];
        if (errno == ENOENT) snprintf(msg, sizeof msg, "文件哈希 “%s” 失败：不存在", path);
        else snprintf(msg, sizeof msg, "文件哈希 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    if (!S_ISREG(st.st_mode)) {
        char msg[600];
        snprintf(msg, sizeof msg, "文件哈希 “%s” 失败：不是普通文件", path);
        hy_error(msg);
    }
    FILE *f = fopen(path, "rb");
    if (!f) {
        char msg[600];
        snprintf(msg, sizeof msg, "文件哈希 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    size_t cap = 65536, len = 0;
    unsigned char *buf = (unsigned char *)malloc(cap);
    if (!buf) { fclose(f); hy_error("文件哈希 的缓冲区 超出内存"); }
    for (;;) {
        if (len == cap) {
            cap *= 2;
            unsigned char *nb = (unsigned char *)realloc(buf, cap);
            if (!nb) { free(buf); fclose(f); hy_error("文件哈希 的缓冲区 超出内存"); }
            buf = nb;
        }
        size_t got = fread(buf + len, 1, cap - len, f);
        len += got;
        if (got == 0) break;
    }
    fclose(f);
    unsigned char d[32];
    hy_sha256_raw(buf, len, d);
    free(buf);
    char hex[65];
    for (int i = 0; i < 32; ++i) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    return hy_str(hex);
}

/* T614：批量哈希(路径们)——一次算多个文件的内容指纹，省 IDE 侧逐文件跨语言往返。
   每个元素按输入顺序一一对应：普通文件 = 64 位小写十六进制；不存在 = "缺失"；
   目录 = "目录"；其他（符号链接等非普通文件）= "其他"——与 库/增量构建.han 的快照占位串同一套词。 */
static int hy_read_file_bytes(const char *path, unsigned char **out, size_t *outlen) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    size_t cap = 65536, len = 0;
    unsigned char *buf = (unsigned char *)malloc(cap);
    if (!buf) { fclose(f); return -1; }
    for (;;) {
        if (len == cap) {
            cap *= 2;
            unsigned char *nb = (unsigned char *)realloc(buf, cap);
            if (!nb) { free(buf); fclose(f); return -1; }
            buf = nb;
        }
        size_t got = fread(buf + len, 1, cap - len, f);
        len += got;
        if (got == 0) break;
    }
    fclose(f);
    *out = buf;
    *outlen = len;
    return 0;
}

static HyVal hy_batch_hash(HyVal ps) {
    if (ps.k != HY_LIST) hy_type_error("批量哈希 的路径们", "列表", ps);
    HyVal out = hy_list();
    long long n = ps.u.l->len;
    for (long long i = 0; i < n; ++i) {
        HyVal item = ps.u.l->items[i];
        if (item.k != HY_STR) {
            char what[96];
            snprintf(what, sizeof what, "批量哈希 的路径们[%lld]", i + 1);
            hy_type_error(what, "文本", item);
        }
        const char *path = item.u.s;
        struct stat st;
        if (stat(path, &st) != 0) {
            if (errno == ENOENT) { hy_list_push(out, hy_str("缺失")); continue; }
            char msg[600];
            snprintf(msg, sizeof msg, "批量哈希 “%s” 失败：%s", path, strerror(errno));
            hy_error(msg);
        }
        if (S_ISDIR(st.st_mode)) { hy_list_push(out, hy_str("目录")); continue; }
        if (!S_ISREG(st.st_mode)) { hy_list_push(out, hy_str("其他")); continue; }
        unsigned char *buf = NULL;
        size_t len = 0;
        if (hy_read_file_bytes(path, &buf, &len) != 0) {
            char msg[600];
            snprintf(msg, sizeof msg, "批量哈希 “%s” 失败：%s", path, strerror(errno));
            hy_error(msg);
        }
        unsigned char d[32];
        hy_sha256_raw(buf, len, d);
        free(buf);
        char hex[65];
        for (int k = 0; k < 32; ++k) snprintf(hex + 2 * k, 3, "%02x", d[k]);
        hy_list_push(out, hy_str(hex));
    }
    return out;
}

/* T617：环境变量(名) / 设环境变量(名, 值)——进程环境读写，零第三方依赖（getenv/setenv 是 C 标准库） */
static HyVal hy_getenv_v(HyVal name) {
    const char *k = hy_need_str(name, "环境变量 的名");
    if (k[0] == '\0' || strchr(k, '=') != NULL) return hy_str("");
    const char *v = getenv(k);
    return hy_str(v ? v : "");
}

static HyVal hy_setenv_v(HyVal name, HyVal value) {
    const char *k = hy_need_str(name, "设环境变量 的名");
    const char *v = hy_need_str(value, "设环境变量 的值");
    char msg[600];
    if (k[0] == '\0') hy_error("设环境变量 的名 不能为空");
    if (strchr(k, '=') != NULL) {
        snprintf(msg, sizeof msg, "设环境变量 的名 “%s” 不能包含 =", k);
        hy_error(msg);
    }
    if (setenv(k, v, 1) != 0) {
        snprintf(msg, sizeof msg, "设环境变量 “%s” 失败：%s", k, strerror(errno));
        hy_error(msg);
    }
    return hy_bool(1);
}

/* T533：Whirlpool（ISO/IEC 10118-3），512 位分组、10 轮、Miyaguchi-Preneel 收尾 */
static const unsigned char hy_wp_sbox[256] = {
    0x18, 0x23, 0xC6, 0xE8, 0x87, 0xB8, 0x01, 0x4F, 0x36, 0xA6, 0xD2, 0xF5, 0x79, 0x6F, 0x91, 0x52,
    0x60, 0xBC, 0x9B, 0x8E, 0xA3, 0x0C, 0x7B, 0x35, 0x1D, 0xE0, 0xD7, 0xC2, 0x2E, 0x4B, 0xFE, 0x57,
    0x15, 0x77, 0x37, 0xE5, 0x9F, 0xF0, 0x4A, 0xDA, 0x58, 0xC9, 0x29, 0x0A, 0xB1, 0xA0, 0x6B, 0x85,
    0xBD, 0x5D, 0x10, 0xF4, 0xCB, 0x3E, 0x05, 0x67, 0xE4, 0x27, 0x41, 0x8B, 0xA7, 0x7D, 0x95, 0xD8,
    0xFB, 0xEE, 0x7C, 0x66, 0xDD, 0x17, 0x47, 0x9E, 0xCA, 0x2D, 0xBF, 0x07, 0xAD, 0x5A, 0x83, 0x33,
    0x63, 0x02, 0xAA, 0x71, 0xC8, 0x19, 0x49, 0xD9, 0xF2, 0xE3, 0x5B, 0x88, 0x9A, 0x26, 0x32, 0xB0,
    0xE9, 0x0F, 0xD5, 0x80, 0xBE, 0xCD, 0x34, 0x48, 0xFF, 0x7A, 0x90, 0x5F, 0x20, 0x68, 0x1A, 0xAE,
    0xB4, 0x54, 0x93, 0x22, 0x64, 0xF1, 0x73, 0x12, 0x40, 0x08, 0xC3, 0xEC, 0xDB, 0xA1, 0x8D, 0x3D,
    0x97, 0x00, 0xCF, 0x2B, 0x76, 0x82, 0xD6, 0x1B, 0xB5, 0xAF, 0x6A, 0x50, 0x45, 0xF3, 0x30, 0xEF,
    0x3F, 0x55, 0xA2, 0xEA, 0x65, 0xBA, 0x2F, 0xC0, 0xDE, 0x1C, 0xFD, 0x4D, 0x92, 0x75, 0x06, 0x8A,
    0xB2, 0xE6, 0x0E, 0x1F, 0x62, 0xD4, 0xA8, 0x96, 0xF9, 0xC5, 0x25, 0x59, 0x84, 0x72, 0x39, 0x4C,
    0x5E, 0x78, 0x38, 0x8C, 0xD1, 0xA5, 0xE2, 0x61, 0xB3, 0x21, 0x9C, 0x1E, 0x43, 0xC7, 0xFC, 0x04,
    0x51, 0x99, 0x6D, 0x0D, 0xFA, 0xDF, 0x7E, 0x24, 0x3B, 0xAB, 0xCE, 0x11, 0x8F, 0x4E, 0xB7, 0xEB,
    0x3C, 0x81, 0x94, 0xF7, 0xB9, 0x13, 0x2C, 0xD3, 0xE7, 0x6E, 0xC4, 0x03, 0x56, 0x44, 0x7F, 0xA9,
    0x2A, 0xBB, 0xC1, 0x53, 0xDC, 0x0B, 0x9D, 0x6C, 0x31, 0x74, 0xF6, 0x46, 0xAC, 0x89, 0x14, 0xE1,
    0x16, 0x3A, 0x69, 0x09, 0x70, 0xB6, 0xD0, 0xED, 0xCC, 0x42, 0x98, 0xA4, 0x28, 0x5C, 0xF8, 0x86,
};
static uint64_t hy_wp_c[8][256];
static uint64_t hy_wp_rc[11];
static int hy_wp_ready = 0;

static uint64_t hy_wp_mul(uint64_t a, uint64_t b) {
    uint64_t r = 0;
    for (int i = 0; i < 8; ++i) {
        if (b & 1) r ^= a;
        uint64_t hi = a & 0x80;
        a = (a << 1) & 0xFF;
        if (hi) a ^= 0x1D;
        b >>= 1;
    }
    return r;
}

static void hy_wp_init(void) {
    static const unsigned char m[8] = {1, 1, 4, 1, 8, 5, 2, 9};
    if (hy_wp_ready) return;
    for (int t = 0; t < 256; ++t) {
        uint64_t s = (uint64_t)hy_wp_sbox[t], v = 0;
        for (int k = 0; k < 8; ++k) v |= hy_wp_mul(s, m[k]) << (56 - 8 * k);
        hy_wp_c[0][t] = v;
        for (int k = 1; k < 8; ++k) hy_wp_c[k][t] = (v >> (8 * k)) | (v << (64 - 8 * k));
    }
    for (int r = 1; r < 11; ++r) {
        uint64_t v = 0;
        for (int k = 0; k < 8; ++k) v |= (uint64_t)hy_wp_sbox[8 * (r - 1) + k] << (56 - 8 * k);
        hy_wp_rc[r] = v;
    }
    hy_wp_ready = 1;
}

static void hy_wp_rho(const uint64_t st[8], uint64_t out[8]) {
    for (int i = 0; i < 8; ++i) {
        uint64_t v = hy_wp_c[0][(st[i] >> 56) & 0xFF];
        for (int k = 1; k < 8; ++k)
            v ^= hy_wp_c[k][(st[(i - k + 8) % 8] >> (56 - 8 * k)) & 0xFF];
        out[i] = v;
    }
}

static void hy_whirlpool_raw(const unsigned char *data, size_t len, unsigned char out[64]) {
    uint64_t h[8] = {0}, k[8], st[8], tmp[8], blk[8];
    hy_wp_init();
    size_t pad_len = len + 1;
    while (pad_len % 64 != 32) ++pad_len;
    pad_len += 32;
    unsigned char *buf = (unsigned char *)calloc(pad_len, 1);
    if (!buf) hy_error("Whirlpool 的 缓冲区 超出内存");
    memcpy(buf, data, len);
    buf[len] = 0x80;
    uint64_t bits = (uint64_t)len * 8;
    for (int i = 0; i < 8; ++i) buf[pad_len - 1 - i] = (unsigned char)(bits >> (8 * i));
    for (size_t off = 0; off < pad_len; off += 64) {
        for (int i = 0; i < 8; ++i) {
            blk[i] = 0;
            for (int j = 0; j < 8; ++j) blk[i] = (blk[i] << 8) | (uint64_t)buf[off + 8 * i + j];
        }
        for (int i = 0; i < 8; ++i) { k[i] = h[i]; st[i] = blk[i] ^ h[i]; }
        for (int r = 1; r < 11; ++r) {
            hy_wp_rho(k, tmp);
            for (int i = 0; i < 8; ++i) k[i] = tmp[i];
            k[0] ^= hy_wp_rc[r];
            hy_wp_rho(st, tmp);
            for (int i = 0; i < 8; ++i) st[i] = tmp[i] ^ k[i];
        }
        for (int i = 0; i < 8; ++i) h[i] ^= st[i] ^ blk[i];
    }
    free(buf);
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 8; ++j) out[8 * i + j] = (unsigned char)(h[i] >> (56 - 8 * j));
}

static HyVal hy_whirlpool(HyVal v) {
    const char *s = hy_need_str(v, "Whirlpool");
    unsigned char d[64];
    hy_whirlpool_raw((const unsigned char *)s, strlen(s), d);
    char hex[129];
    for (int i = 0; i < 64; ++i) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    return hy_str(hex);
}

/* T352：SM4（GB/T 32907-2016），128 位分组、128 位密钥、32 轮，十六进制文本收发 */
static const unsigned char hy_sm4_sbox[256] = {
    0xD6, 0x90, 0xE9, 0xFE, 0xCC, 0xE1, 0x3D, 0xB7, 0x16, 0xB6, 0x14, 0xC2, 0x28, 0xFB, 0x2C, 0x05,
    0x2B, 0x67, 0x9A, 0x76, 0x2A, 0xBE, 0x04, 0xC3, 0xAA, 0x44, 0x13, 0x26, 0x49, 0x86, 0x06, 0x99,
    0x9C, 0x42, 0x50, 0xF4, 0x91, 0xEF, 0x98, 0x7A, 0x33, 0x54, 0x0B, 0x43, 0xED, 0xCF, 0xAC, 0x62,
    0xE4, 0xB3, 0x1C, 0xA9, 0xC9, 0x08, 0xE8, 0x95, 0x80, 0xDF, 0x94, 0xFA, 0x75, 0x8F, 0x3F, 0xA6,
    0x47, 0x07, 0xA7, 0xFC, 0xF3, 0x73, 0x17, 0xBA, 0x83, 0x59, 0x3C, 0x19, 0xE6, 0x85, 0x4F, 0xA8,
    0x68, 0x6B, 0x81, 0xB2, 0x71, 0x64, 0xDA, 0x8B, 0xF8, 0xEB, 0x0F, 0x4B, 0x70, 0x56, 0x9D, 0x35,
    0x1E, 0x24, 0x0E, 0x5E, 0x63, 0x58, 0xD1, 0xA2, 0x25, 0x22, 0x7C, 0x3B, 0x01, 0x21, 0x78, 0x87,
    0xD4, 0x00, 0x46, 0x57, 0x9F, 0xD3, 0x27, 0x52, 0x4C, 0x36, 0x02, 0xE7, 0xA0, 0xC4, 0xC8, 0x9E,
    0xEA, 0xBF, 0x8A, 0xD2, 0x40, 0xC7, 0x38, 0xB5, 0xA3, 0xF7, 0xF2, 0xCE, 0xF9, 0x61, 0x15, 0xA1,
    0xE0, 0xAE, 0x5D, 0xA4, 0x9B, 0x34, 0x1A, 0x55, 0xAD, 0x93, 0x32, 0x30, 0xF5, 0x8C, 0xB1, 0xE3,
    0x1D, 0xF6, 0xE2, 0x2E, 0x82, 0x66, 0xCA, 0x60, 0xC0, 0x29, 0x23, 0xAB, 0x0D, 0x53, 0x4E, 0x6F,
    0xD5, 0xDB, 0x37, 0x45, 0xDE, 0xFD, 0x8E, 0x2F, 0x03, 0xFF, 0x6A, 0x72, 0x6D, 0x6C, 0x5B, 0x51,
    0x8D, 0x1B, 0xAF, 0x92, 0xBB, 0xDD, 0xBC, 0x7F, 0x11, 0xD9, 0x5C, 0x41, 0x1F, 0x10, 0x5A, 0xD8,
    0x0A, 0xC1, 0x31, 0x88, 0xA5, 0xCD, 0x7B, 0xBD, 0x2D, 0x74, 0xD0, 0x12, 0xB8, 0xE5, 0xB4, 0xB0,
    0x89, 0x69, 0x97, 0x4A, 0x0C, 0x96, 0x77, 0x7E, 0x65, 0xB9, 0xF1, 0x09, 0xC5, 0x6E, 0xC6, 0x84,
    0x18, 0xF0, 0x7D, 0xEC, 0x3A, 0xDC, 0x4D, 0x20, 0x79, 0xEE, 0x5F, 0x3E, 0xD7, 0xCB, 0x39, 0x48
};

static uint32_t hy_sm4_rotl(uint32_t x, int n) {
    n &= 31;
    if (n == 0) return x;
    return (x << n) | (x >> (32 - n));
}

static uint32_t hy_sm4_tau(uint32_t x) {
    return ((uint32_t)hy_sm4_sbox[(x >> 24) & 255] << 24)
         | ((uint32_t)hy_sm4_sbox[(x >> 16) & 255] << 16)
         | ((uint32_t)hy_sm4_sbox[(x >> 8) & 255] << 8)
         | (uint32_t)hy_sm4_sbox[x & 255];
}

static uint32_t hy_sm4_l(uint32_t b) {
    return b ^ hy_sm4_rotl(b, 2) ^ hy_sm4_rotl(b, 10) ^ hy_sm4_rotl(b, 18) ^ hy_sm4_rotl(b, 24);
}

static uint32_t hy_sm4_lp(uint32_t b) {
    return b ^ hy_sm4_rotl(b, 13) ^ hy_sm4_rotl(b, 23);
}

static uint32_t hy_sm4_ck(int i) {
    uint32_t v = 0;
    for (int j = 0; j < 4; ++j) v |= (uint32_t)(((4 * i + j) * 7) & 255) << (24 - 8 * j);
    return v;
}

static void hy_sm4_crypt(const unsigned char in[16], const unsigned char key[16], int dec,
                         unsigned char out[16]) {
    const uint32_t fk[4] = {0xA3B1BAC6u, 0x56AA3350u, 0x677D9197u, 0xB27022DCu};
    uint32_t k[4];
    uint32_t rk[32];
    for (int i = 0; i < 4; ++i) {
        k[i] = ((uint32_t)key[4 * i] << 24) | ((uint32_t)key[4 * i + 1] << 16)
             | ((uint32_t)key[4 * i + 2] << 8) | (uint32_t)key[4 * i + 3];
        k[i] ^= fk[i];
    }
    for (int i = 0; i < 32; ++i) {
        uint32_t t = hy_sm4_lp(hy_sm4_tau(k[(i + 1) & 3] ^ k[(i + 2) & 3] ^ k[(i + 3) & 3] ^ hy_sm4_ck(i)));
        rk[i] = k[i & 3] ^ t;
        k[i & 3] = rk[i];
    }
    uint32_t x[4];
    for (int i = 0; i < 4; ++i) {
        x[i] = ((uint32_t)in[4 * i] << 24) | ((uint32_t)in[4 * i + 1] << 16)
             | ((uint32_t)in[4 * i + 2] << 8) | (uint32_t)in[4 * i + 3];
    }
    for (int i = 0; i < 32; ++i) {
        uint32_t kk = dec ? rk[31 - i] : rk[i];
        uint32_t t = x[i & 3] ^ hy_sm4_l(hy_sm4_tau(x[(i + 1) & 3] ^ x[(i + 2) & 3] ^ x[(i + 3) & 3] ^ kk));
        x[i & 3] = t;
    }
    for (int j = 0; j < 4; ++j) {
        uint32_t w = x[(35 - j) & 3];
        out[4 * j] = (unsigned char)((w >> 24) & 255);
        out[4 * j + 1] = (unsigned char)((w >> 16) & 255);
        out[4 * j + 2] = (unsigned char)((w >> 8) & 255);
        out[4 * j + 3] = (unsigned char)(w & 255);
    }
}

static int hy_sm4_hexval(unsigned char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void hy_sm4_parse_hex(HyVal v, const char *name, const char *what, unsigned char out[16]) {
    char nm[128];
    snprintf(nm, sizeof nm, "%s 的 %s", name, what);
    const char *s = hy_need_str(v, nm);
    size_t len = strlen(s);
    if (len != 32) {
        char msg[192];
        snprintf(msg, sizeof msg, "%s 的 %s 长度 必须是 32 位十六进制（16 字节），实际是 %zu", name, what, len);
        hy_error(msg);
    }
    for (size_t i = 0; i < 32; ++i) {
        if (hy_sm4_hexval((unsigned char)s[i]) < 0) {
            char msg[192];
            snprintf(msg, sizeof msg, "%s 的 %s 含非十六进制字符（位置 %zu）", name, what, i);
            hy_error(msg);
        }
    }
    for (size_t i = 0; i < 16; ++i)
        out[i] = (unsigned char)(hy_sm4_hexval((unsigned char)s[2 * i]) * 16
                               + hy_sm4_hexval((unsigned char)s[2 * i + 1]));
}

static HyVal hy_sm4_run(HyVal dv, HyVal kv, const char *name, int dec) {
    unsigned char data[16];
    unsigned char key[16];
    unsigned char out[16];
    hy_sm4_parse_hex(dv, name, dec ? "密文" : "明文", data);
    hy_sm4_parse_hex(kv, name, "密钥", key);
    hy_sm4_crypt(data, key, dec, out);
    char *hex = (char *)malloc(33);
    if (!hex) hy_error("SM4 的 结果 超出内存");
    for (int i = 0; i < 16; ++i) snprintf(hex + 2 * i, 3, "%02x", out[i]);
    hex[32] = 0;
    return hy_str_own(hex);
}

static HyVal hy_sm4_enc(HyVal dv, HyVal kv) { return hy_sm4_run(dv, kv, "SM4_加密", 0); }
static HyVal hy_sm4_dec(HyVal dv, HyVal kv) { return hy_sm4_run(dv, kv, "SM4_解密", 1); }



/* T536：DES（FIPS 46-3）与三重 DES（NIST SP 800-67 Rev.2 的 EDE）——ECB，不分块填充。
   密钥 8 字节（DES）、16 字节（EDE2：K3=K1）或 24 字节（EDE3）；数据是 8 字节的整数倍。
   表取自 FIPS 46-3 附录（0 基位号，0 = 最高位），与解释器同一份表。 */
static const unsigned char hy_des_pc1[56] = {
    56, 48, 40, 32, 24, 16, 8, 0, 57, 49, 41, 33, 25, 17, 9, 1,
    58, 50, 42, 34, 26, 18, 10, 2, 59, 51, 43, 35, 62, 54, 46, 38,
    30, 22, 14, 6, 61, 53, 45, 37, 29, 21, 13, 5, 60, 52, 44, 36,
    28, 20, 12, 4, 27, 19, 11, 3
};
static const unsigned char hy_des_pc2[48] = {
    13, 16, 10, 23, 0, 4, 2, 27, 14, 5, 20, 9, 22, 18, 11, 3,
    25, 7, 15, 6, 26, 19, 12, 1, 40, 51, 30, 36, 46, 54, 29, 39,
    50, 44, 32, 47, 43, 48, 38, 55, 33, 52, 45, 41, 49, 35, 28, 31
};
static const unsigned char hy_des_ip[64] = {
    57, 49, 41, 33, 25, 17, 9, 1, 59, 51, 43, 35, 27, 19, 11, 3,
    61, 53, 45, 37, 29, 21, 13, 5, 63, 55, 47, 39, 31, 23, 15, 7,
    56, 48, 40, 32, 24, 16, 8, 0, 58, 50, 42, 34, 26, 18, 10, 2,
    60, 52, 44, 36, 28, 20, 12, 4, 62, 54, 46, 38, 30, 22, 14, 6
};
static const unsigned char hy_des_fp[64] = {
    39, 7, 47, 15, 55, 23, 63, 31, 38, 6, 46, 14, 54, 22, 62, 30,
    37, 5, 45, 13, 53, 21, 61, 29, 36, 4, 44, 12, 52, 20, 60, 28,
    35, 3, 43, 11, 51, 19, 59, 27, 34, 2, 42, 10, 50, 18, 58, 26,
    33, 1, 41, 9, 49, 17, 57, 25, 32, 0, 40, 8, 48, 16, 56, 24
};
static const unsigned char hy_des_e[48] = {
    31, 0, 1, 2, 3, 4, 3, 4, 5, 6, 7, 8, 7, 8, 9, 10,
    11, 12, 11, 12, 13, 14, 15, 16, 15, 16, 17, 18, 19, 20, 19, 20,
    21, 22, 23, 24, 23, 24, 25, 26, 27, 28, 27, 28, 29, 30, 31, 0
};
static const unsigned char hy_des_p[32] = {
    15, 6, 19, 20, 28, 11, 27, 16, 0, 14, 22, 25, 4, 17, 30, 9,
    1, 7, 23, 13, 31, 26, 2, 8, 18, 12, 29, 5, 21, 10, 3, 24
};
static const unsigned char hy_des_s1[64] = {
    14, 4, 13, 1, 2, 15, 11, 8, 3, 10, 6, 12, 5, 9, 0, 7,
    0, 15, 7, 4, 14, 2, 13, 1, 10, 6, 12, 11, 9, 5, 3, 8,
    4, 1, 14, 8, 13, 6, 2, 11, 15, 12, 9, 7, 3, 10, 5, 0,
    15, 12, 8, 2, 4, 9, 1, 7, 5, 11, 3, 14, 10, 0, 6, 13
};
static const unsigned char hy_des_s2[64] = {
    15, 1, 8, 14, 6, 11, 3, 4, 9, 7, 2, 13, 12, 0, 5, 10,
    3, 13, 4, 7, 15, 2, 8, 14, 12, 0, 1, 10, 6, 9, 11, 5,
    0, 14, 7, 11, 10, 4, 13, 1, 5, 8, 12, 6, 9, 3, 2, 15,
    13, 8, 10, 1, 3, 15, 4, 2, 11, 6, 7, 12, 0, 5, 14, 9
};
static const unsigned char hy_des_s3[64] = {
    10, 0, 9, 14, 6, 3, 15, 5, 1, 13, 12, 7, 11, 4, 2, 8,
    13, 7, 0, 9, 3, 4, 6, 10, 2, 8, 5, 14, 12, 11, 15, 1,
    13, 6, 4, 9, 8, 15, 3, 0, 11, 1, 2, 12, 5, 10, 14, 7,
    1, 10, 13, 0, 6, 9, 8, 7, 4, 15, 14, 3, 11, 5, 2, 12
};
static const unsigned char hy_des_s4[64] = {
    7, 13, 14, 3, 0, 6, 9, 10, 1, 2, 8, 5, 11, 12, 4, 15,
    13, 8, 11, 5, 6, 15, 0, 3, 4, 7, 2, 12, 1, 10, 14, 9,
    10, 6, 9, 0, 12, 11, 7, 13, 15, 1, 3, 14, 5, 2, 8, 4,
    3, 15, 0, 6, 10, 1, 13, 8, 9, 4, 5, 11, 12, 7, 2, 14
};
static const unsigned char hy_des_s5[64] = {
    2, 12, 4, 1, 7, 10, 11, 6, 8, 5, 3, 15, 13, 0, 14, 9,
    14, 11, 2, 12, 4, 7, 13, 1, 5, 0, 15, 10, 3, 9, 8, 6,
    4, 2, 1, 11, 10, 13, 7, 8, 15, 9, 12, 5, 6, 3, 0, 14,
    11, 8, 12, 7, 1, 14, 2, 13, 6, 15, 0, 9, 10, 4, 5, 3
};
static const unsigned char hy_des_s6[64] = {
    12, 1, 10, 15, 9, 2, 6, 8, 0, 13, 3, 4, 14, 7, 5, 11,
    10, 15, 4, 2, 7, 12, 9, 5, 6, 1, 13, 14, 0, 11, 3, 8,
    9, 14, 15, 5, 2, 8, 12, 3, 7, 0, 4, 10, 1, 13, 11, 6,
    4, 3, 2, 12, 9, 5, 15, 10, 11, 14, 1, 7, 6, 0, 8, 13
};
static const unsigned char hy_des_s7[64] = {
    4, 11, 2, 14, 15, 0, 8, 13, 3, 12, 9, 7, 5, 10, 6, 1,
    13, 0, 11, 7, 4, 9, 1, 10, 14, 3, 5, 12, 2, 15, 8, 6,
    1, 4, 11, 13, 12, 3, 7, 14, 10, 15, 6, 8, 0, 5, 9, 2,
    6, 11, 13, 8, 1, 4, 10, 7, 9, 5, 0, 15, 14, 2, 3, 12
};
static const unsigned char hy_des_s8[64] = {
    13, 2, 8, 4, 6, 15, 11, 1, 10, 9, 3, 14, 5, 0, 12, 7,
    1, 15, 13, 8, 10, 3, 7, 4, 12, 5, 6, 11, 0, 14, 9, 2,
    7, 11, 4, 1, 9, 12, 14, 2, 0, 6, 10, 13, 15, 3, 5, 8,
    2, 1, 14, 7, 4, 10, 8, 13, 15, 12, 9, 0, 3, 5, 6, 11
};
static const unsigned char *hy_des_sboxes[8] = {
    hy_des_s1, hy_des_s2, hy_des_s3, hy_des_s4, hy_des_s5, hy_des_s6, hy_des_s7, hy_des_s8
};
static const int hy_des_shift[16] = {1, 1, 2, 2, 2, 2, 2, 2, 1, 2, 2, 2, 2, 2, 2, 1};

static uint64_t hy_des_perm(uint64_t src, const unsigned char *t, int n, int inbits) {
    uint64_t out = 0;
    for (int i = 0; i < n; ++i) out = (out << 1) | ((src >> (inbits - 1 - t[i])) & 1);
    return out;
}

static void hy_des_subkeys(const unsigned char key[8], uint64_t ks[16]) {
    uint64_t k = 0;
    for (int i = 0; i < 8; ++i) k = (k << 8) | (uint64_t)key[i];
    uint64_t k56 = hy_des_perm(k, hy_des_pc1, 56, 64);
    uint32_t c = (uint32_t)(k56 >> 28);
    uint32_t d = (uint32_t)(k56 & 0xFFFFFFFu);
    for (int i = 0; i < 16; ++i) {
        int n = hy_des_shift[i];
        c = ((c << n) | (c >> (28 - n))) & 0xFFFFFFFu;
        d = ((d << n) | (d >> (28 - n))) & 0xFFFFFFFu;
        ks[i] = hy_des_perm(((uint64_t)c << 28) | (uint64_t)d, hy_des_pc2, 48, 56);
    }
}

static void hy_des_block(const unsigned char in[8], const uint64_t ks[16], int dec, unsigned char out[8]) {
    uint64_t b = 0;
    for (int i = 0; i < 8; ++i) b = (b << 8) | (uint64_t)in[i];
    uint64_t x = hy_des_perm(b, hy_des_ip, 64, 64);
    uint32_t l = (uint32_t)(x >> 32);
    uint32_t r = (uint32_t)(x & 0xFFFFFFFFu);
    for (int i = 0; i < 16; ++i) {
        uint64_t kk = ks[dec ? 15 - i : i];
        uint64_t f = hy_des_perm((uint64_t)r, hy_des_e, 48, 32) ^ kk;
        uint32_t s = 0;
        for (int j = 0; j < 8; ++j) {
            int six = (int)((f >> (42 - 6 * j)) & 0x3F);
            int row = ((six >> 4) & 2) | (six & 1);
            int col = (six >> 1) & 0xF;
            s = (s << 4) | (uint32_t)hy_des_sboxes[j][row * 16 + col];
        }
        uint32_t y = (uint32_t)hy_des_perm((uint64_t)s, hy_des_p, 32, 32);
        uint32_t t = l ^ y;
        l = r;
        r = t;
    }
    uint64_t pre = ((uint64_t)r << 32) | (uint64_t)l;
    uint64_t fin = hy_des_perm(pre, hy_des_fp, 64, 64);
    for (int i = 0; i < 8; ++i) out[i] = (unsigned char)((fin >> (56 - 8 * i)) & 255);
}

static void hy_des_parse_hex(HyVal v, const char *name, const char *what, unsigned char **out, size_t *len) {
    char nm[128];
    snprintf(nm, sizeof nm, "%s 的 %s", name, what);
    const char *s = hy_need_str(v, nm);
    size_t n = strlen(s);
    if (n == 0) {
        char msg[192];
        snprintf(msg, sizeof msg, "%s 不能为空", nm);
        hy_error(msg);
    }
    if (n % 2 != 0) {
        char msg[256];
        snprintf(msg, sizeof msg, "%s 长度 必须是偶数位十六进制，实际是 %zu 位", nm, n);
        hy_error(msg);
    }
    unsigned char *buf = (unsigned char *)malloc(n / 2 + 1);
    if (!buf) hy_error("DES 的 缓冲区 超出内存");
    for (size_t i = 0; i < n; ++i) {
        int c = hy_sm4_hexval((unsigned char)s[i]);
        if (c < 0) {
            char msg[192];
            snprintf(msg, sizeof msg, "%s 含非十六进制字符（位置 %zu）", nm, i);
            hy_error(msg);
        }
        if (i % 2 == 0) buf[i / 2] = (unsigned char)(c << 4);
        else buf[i / 2] = (unsigned char)(buf[i / 2] | c);
    }
    *out = buf;
    *len = n / 2;
}

static HyVal hy_des_run(HyVal dv, HyVal kv, const char *name, int dec, int triple) {
    unsigned char *data = NULL, *key = NULL;
    size_t dlen = 0, klen = 0;
    const char *what = dec ? "密文" : "明文";
    hy_des_parse_hex(dv, name, what, &data, &dlen);
    hy_des_parse_hex(kv, name, "密钥", &key, &klen);
    if (dlen % 8 != 0) {
        char msg[192];
        snprintf(msg, sizeof msg, "%s 的 %s 长度 必须是 8 字节的整数倍，实际是 %zu 字节", name, what, dlen);
        hy_error(msg);
    }
    if (triple) {
        if (klen != 16 && klen != 24) {
            char msg[192];
            snprintf(msg, sizeof msg, "%s 的 密钥 长度 必须是 16 或 24 字节，实际是 %zu 字节", name, klen);
            hy_error(msg);
        }
    } else if (klen != 8) {
        char msg[192];
        snprintf(msg, sizeof msg, "%s 的 密钥 长度 必须是 8 字节，实际是 %zu 字节", name, klen);
        hy_error(msg);
    }
    uint64_t s1[16], s2[16], s3[16];
    hy_des_subkeys(key, s1);
    if (triple) {
        hy_des_subkeys(key + 8, s2);
        hy_des_subkeys(key + (klen == 24 ? 16 : 0), s3);
    }
    char *hex = (char *)malloc(dlen * 2 + 1);
    if (!hex) hy_error("DES 的 结果 超出内存");
    unsigned char blk[8];
    for (size_t off = 0; off < dlen; off += 8) {
        if (triple) {
            if (dec) {
                hy_des_block(data + off, s3, 1, blk);
                hy_des_block(blk, s2, 0, blk);
                hy_des_block(blk, s1, 1, blk);
            } else {
                hy_des_block(data + off, s1, 0, blk);
                hy_des_block(blk, s2, 1, blk);
                hy_des_block(blk, s3, 0, blk);
            }
        } else {
            hy_des_block(data + off, s1, dec, blk);
        }
        for (int i = 0; i < 8; ++i) snprintf(hex + 2 * (off + (size_t)i), 3, "%02x", blk[i]);
    }
    hex[dlen * 2] = 0;
    free(data);
    free(key);
    return hy_str_own(hex);
}

static HyVal hy_des_enc(HyVal dv, HyVal kv) { return hy_des_run(dv, kv, "DES_加密", 0, 0); }
static HyVal hy_des_dec(HyVal dv, HyVal kv) { return hy_des_run(dv, kv, "DES_解密", 1, 0); }
static HyVal hy_3des_enc(HyVal dv, HyVal kv) { return hy_des_run(dv, kv, "三DES_加密", 0, 1); }
static HyVal hy_3des_dec(HyVal dv, HyVal kv) { return hy_des_run(dv, kv, "三DES_解密", 1, 1); }


/* T539：Blowfish（Bruce Schneier, 1993）——64 位分组、16 轮 Feistel、变长密钥 4..56 字节；ECB，不分块填充。
   P 数组（18 个 32 位字）与 4 个 S 盒的初值是 π 小数部分的十六进制展开（论文规定）；
   表由本仓库用 Machin 公式现算 π 后切 32 位字生成，首项 243f6a88 / 85a308d3 / d1310ba6 已核对。 */
static const unsigned int hy_bf_p_init[18] = {
    0x243F6A88u, 0x85A308D3u, 0x13198A2Eu, 0x03707344u,
    0xA4093822u, 0x299F31D0u, 0x082EFA98u, 0xEC4E6C89u,
    0x452821E6u, 0x38D01377u, 0xBE5466CFu, 0x34E90C6Cu,
    0xC0AC29B7u, 0xC97C50DDu, 0x3F84D5B5u, 0xB5470917u,
    0x9216D5D9u, 0x8979FB1Bu,
};
static const unsigned int hy_bf_s_init[4][256] = {
    {
        0xD1310BA6u, 0x98DFB5ACu, 0x2FFD72DBu, 0xD01ADFB7u,
        0xB8E1AFEDu, 0x6A267E96u, 0xBA7C9045u, 0xF12C7F99u,
        0x24A19947u, 0xB3916CF7u, 0x0801F2E2u, 0x858EFC16u,
        0x636920D8u, 0x71574E69u, 0xA458FEA3u, 0xF4933D7Eu,
        0x0D95748Fu, 0x728EB658u, 0x718BCD58u, 0x82154AEEu,
        0x7B54A41Du, 0xC25A59B5u, 0x9C30D539u, 0x2AF26013u,
        0xC5D1B023u, 0x286085F0u, 0xCA417918u, 0xB8DB38EFu,
        0x8E79DCB0u, 0x603A180Eu, 0x6C9E0E8Bu, 0xB01E8A3Eu,
        0xD71577C1u, 0xBD314B27u, 0x78AF2FDAu, 0x55605C60u,
        0xE65525F3u, 0xAA55AB94u, 0x57489862u, 0x63E81440u,
        0x55CA396Au, 0x2AAB10B6u, 0xB4CC5C34u, 0x1141E8CEu,
        0xA15486AFu, 0x7C72E993u, 0xB3EE1411u, 0x636FBC2Au,
        0x2BA9C55Du, 0x741831F6u, 0xCE5C3E16u, 0x9B87931Eu,
        0xAFD6BA33u, 0x6C24CF5Cu, 0x7A325381u, 0x28958677u,
        0x3B8F4898u, 0x6B4BB9AFu, 0xC4BFE81Bu, 0x66282193u,
        0x61D809CCu, 0xFB21A991u, 0x487CAC60u, 0x5DEC8032u,
        0xEF845D5Du, 0xE98575B1u, 0xDC262302u, 0xEB651B88u,
        0x23893E81u, 0xD396ACC5u, 0x0F6D6FF3u, 0x83F44239u,
        0x2E0B4482u, 0xA4842004u, 0x69C8F04Au, 0x9E1F9B5Eu,
        0x21C66842u, 0xF6E96C9Au, 0x670C9C61u, 0xABD388F0u,
        0x6A51A0D2u, 0xD8542F68u, 0x960FA728u, 0xAB5133A3u,
        0x6EEF0B6Cu, 0x137A3BE4u, 0xBA3BF050u, 0x7EFB2A98u,
        0xA1F1651Du, 0x39AF0176u, 0x66CA593Eu, 0x82430E88u,
        0x8CEE8619u, 0x456F9FB4u, 0x7D84A5C3u, 0x3B8B5EBEu,
        0xE06F75D8u, 0x85C12073u, 0x401A449Fu, 0x56C16AA6u,
        0x4ED3AA62u, 0x363F7706u, 0x1BFEDF72u, 0x429B023Du,
        0x37D0D724u, 0xD00A1248u, 0xDB0FEAD3u, 0x49F1C09Bu,
        0x075372C9u, 0x80991B7Bu, 0x25D479D8u, 0xF6E8DEF7u,
        0xE3FE501Au, 0xB6794C3Bu, 0x976CE0BDu, 0x04C006BAu,
        0xC1A94FB6u, 0x409F60C4u, 0x5E5C9EC2u, 0x196A2463u,
        0x68FB6FAFu, 0x3E6C53B5u, 0x1339B2EBu, 0x3B52EC6Fu,
        0x6DFC511Fu, 0x9B30952Cu, 0xCC814544u, 0xAF5EBD09u,
        0xBEE3D004u, 0xDE334AFDu, 0x660F2807u, 0x192E4BB3u,
        0xC0CBA857u, 0x45C8740Fu, 0xD20B5F39u, 0xB9D3FBDBu,
        0x5579C0BDu, 0x1A60320Au, 0xD6A100C6u, 0x402C7279u,
        0x679F25FEu, 0xFB1FA3CCu, 0x8EA5E9F8u, 0xDB3222F8u,
        0x3C7516DFu, 0xFD616B15u, 0x2F501EC8u, 0xAD0552ABu,
        0x323DB5FAu, 0xFD238760u, 0x53317B48u, 0x3E00DF82u,
        0x9E5C57BBu, 0xCA6F8CA0u, 0x1A87562Eu, 0xDF1769DBu,
        0xD542A8F6u, 0x287EFFC3u, 0xAC6732C6u, 0x8C4F5573u,
        0x695B27B0u, 0xBBCA58C8u, 0xE1FFA35Du, 0xB8F011A0u,
        0x10FA3D98u, 0xFD2183B8u, 0x4AFCB56Cu, 0x2DD1D35Bu,
        0x9A53E479u, 0xB6F84565u, 0xD28E49BCu, 0x4BFB9790u,
        0xE1DDF2DAu, 0xA4CB7E33u, 0x62FB1341u, 0xCEE4C6E8u,
        0xEF20CADAu, 0x36774C01u, 0xD07E9EFEu, 0x2BF11FB4u,
        0x95DBDA4Du, 0xAE909198u, 0xEAAD8E71u, 0x6B93D5A0u,
        0xD08ED1D0u, 0xAFC725E0u, 0x8E3C5B2Fu, 0x8E7594B7u,
        0x8FF6E2FBu, 0xF2122B64u, 0x8888B812u, 0x900DF01Cu,
        0x4FAD5EA0u, 0x688FC31Cu, 0xD1CFF191u, 0xB3A8C1ADu,
        0x2F2F2218u, 0xBE0E1777u, 0xEA752DFEu, 0x8B021FA1u,
        0xE5A0CC0Fu, 0xB56F74E8u, 0x18ACF3D6u, 0xCE89E299u,
        0xB4A84FE0u, 0xFD13E0B7u, 0x7CC43B81u, 0xD2ADA8D9u,
        0x165FA266u, 0x80957705u, 0x93CC7314u, 0x211A1477u,
        0xE6AD2065u, 0x77B5FA86u, 0xC75442F5u, 0xFB9D35CFu,
        0xEBCDAF0Cu, 0x7B3E89A0u, 0xD6411BD3u, 0xAE1E7E49u,
        0x00250E2Du, 0x2071B35Eu, 0x226800BBu, 0x57B8E0AFu,
        0x2464369Bu, 0xF009B91Eu, 0x5563911Du, 0x59DFA6AAu,
        0x78C14389u, 0xD95A537Fu, 0x207D5BA2u, 0x02E5B9C5u,
        0x83260376u, 0x6295CFA9u, 0x11C81968u, 0x4E734A41u,
        0xB3472DCAu, 0x7B14A94Au, 0x1B510052u, 0x9A532915u,
        0xD60F573Fu, 0xBC9BC6E4u, 0x2B60A476u, 0x81E67400u,
        0x08BA6FB5u, 0x571BE91Fu, 0xF296EC6Bu, 0x2A0DD915u,
        0xB6636521u, 0xE7B9F9B6u, 0xFF34052Eu, 0xC5855664u,
        0x53B02D5Du, 0xA99F8FA1u, 0x08BA4799u, 0x6E85076Au,
    },
    {
        0x4B7A70E9u, 0xB5B32944u, 0xDB75092Eu, 0xC4192623u,
        0xAD6EA6B0u, 0x49A7DF7Du, 0x9CEE60B8u, 0x8FEDB266u,
        0xECAA8C71u, 0x699A17FFu, 0x5664526Cu, 0xC2B19EE1u,
        0x193602A5u, 0x75094C29u, 0xA0591340u, 0xE4183A3Eu,
        0x3F54989Au, 0x5B429D65u, 0x6B8FE4D6u, 0x99F73FD6u,
        0xA1D29C07u, 0xEFE830F5u, 0x4D2D38E6u, 0xF0255DC1u,
        0x4CDD2086u, 0x8470EB26u, 0x6382E9C6u, 0x021ECC5Eu,
        0x09686B3Fu, 0x3EBAEFC9u, 0x3C971814u, 0x6B6A70A1u,
        0x687F3584u, 0x52A0E286u, 0xB79C5305u, 0xAA500737u,
        0x3E07841Cu, 0x7FDEAE5Cu, 0x8E7D44ECu, 0x5716F2B8u,
        0xB03ADA37u, 0xF0500C0Du, 0xF01C1F04u, 0x0200B3FFu,
        0xAE0CF51Au, 0x3CB574B2u, 0x25837A58u, 0xDC0921BDu,
        0xD19113F9u, 0x7CA92FF6u, 0x94324773u, 0x22F54701u,
        0x3AE5E581u, 0x37C2DADCu, 0xC8B57634u, 0x9AF3DDA7u,
        0xA9446146u, 0x0FD0030Eu, 0xECC8C73Eu, 0xA4751E41u,
        0xE238CD99u, 0x3BEA0E2Fu, 0x3280BBA1u, 0x183EB331u,
        0x4E548B38u, 0x4F6DB908u, 0x6F420D03u, 0xF60A04BFu,
        0x2CB81290u, 0x24977C79u, 0x5679B072u, 0xBCAF89AFu,
        0xDE9A771Fu, 0xD9930810u, 0xB38BAE12u, 0xDCCF3F2Eu,
        0x5512721Fu, 0x2E6B7124u, 0x501ADDE6u, 0x9F84CD87u,
        0x7A584718u, 0x7408DA17u, 0xBC9F9ABCu, 0xE94B7D8Cu,
        0xEC7AEC3Au, 0xDB851DFAu, 0x63094366u, 0xC464C3D2u,
        0xEF1C1847u, 0x3215D908u, 0xDD433B37u, 0x24C2BA16u,
        0x12A14D43u, 0x2A65C451u, 0x50940002u, 0x133AE4DDu,
        0x71DFF89Eu, 0x10314E55u, 0x81AC77D6u, 0x5F11199Bu,
        0x043556F1u, 0xD7A3C76Bu, 0x3C11183Bu, 0x5924A509u,
        0xF28FE6EDu, 0x97F1FBFAu, 0x9EBABF2Cu, 0x1E153C6Eu,
        0x86E34570u, 0xEAE96FB1u, 0x860E5E0Au, 0x5A3E2AB3u,
        0x771FE71Cu, 0x4E3D06FAu, 0x2965DCB9u, 0x99E71D0Fu,
        0x803E89D6u, 0x5266C825u, 0x2E4CC978u, 0x9C10B36Au,
        0xC6150EBAu, 0x94E2EA78u, 0xA5FC3C53u, 0x1E0A2DF4u,
        0xF2F74EA7u, 0x361D2B3Du, 0x1939260Fu, 0x19C27960u,
        0x5223A708u, 0xF71312B6u, 0xEBADFE6Eu, 0xEAC31F66u,
        0xE3BC4595u, 0xA67BC883u, 0xB17F37D1u, 0x018CFF28u,
        0xC332DDEFu, 0xBE6C5AA5u, 0x65582185u, 0x68AB9802u,
        0xEECEA50Fu, 0xDB2F953Bu, 0x2AEF7DADu, 0x5B6E2F84u,
        0x1521B628u, 0x29076170u, 0xECDD4775u, 0x619F1510u,
        0x13CCA830u, 0xEB61BD96u, 0x0334FE1Eu, 0xAA0363CFu,
        0xB5735C90u, 0x4C70A239u, 0xD59E9E0Bu, 0xCBAADE14u,
        0xEECC86BCu, 0x60622CA7u, 0x9CAB5CABu, 0xB2F3846Eu,
        0x648B1EAFu, 0x19BDF0CAu, 0xA02369B9u, 0x655ABB50u,
        0x40685A32u, 0x3C2AB4B3u, 0x319EE9D5u, 0xC021B8F7u,
        0x9B540B19u, 0x875FA099u, 0x95F7997Eu, 0x623D7DA8u,
        0xF837889Au, 0x97E32D77u, 0x11ED935Fu, 0x16681281u,
        0x0E358829u, 0xC7E61FD6u, 0x96DEDFA1u, 0x7858BA99u,
        0x57F584A5u, 0x1B227263u, 0x9B83C3FFu, 0x1AC24696u,
        0xCDB30AEBu, 0x532E3054u, 0x8FD948E4u, 0x6DBC3128u,
        0x58EBF2EFu, 0x34C6FFEAu, 0xFE28ED61u, 0xEE7C3C73u,
        0x5D4A14D9u, 0xE864B7E3u, 0x42105D14u, 0x203E13E0u,
        0x45EEE2B6u, 0xA3AAABEAu, 0xDB6C4F15u, 0xFACB4FD0u,
        0xC742F442u, 0xEF6ABBB5u, 0x654F3B1Du, 0x41CD2105u,
        0xD81E799Eu, 0x86854DC7u, 0xE44B476Au, 0x3D816250u,
        0xCF62A1F2u, 0x5B8D2646u, 0xFC8883A0u, 0xC1C7B6A3u,
        0x7F1524C3u, 0x69CB7492u, 0x47848A0Bu, 0x5692B285u,
        0x095BBF00u, 0xAD19489Du, 0x1462B174u, 0x23820E00u,
        0x58428D2Au, 0x0C55F5EAu, 0x1DADF43Eu, 0x233F7061u,
        0x3372F092u, 0x8D937E41u, 0xD65FECF1u, 0x6C223BDBu,
        0x7CDE3759u, 0xCBEE7460u, 0x4085F2A7u, 0xCE77326Eu,
        0xA6078084u, 0x19F8509Eu, 0xE8EFD855u, 0x61D99735u,
        0xA969A7AAu, 0xC50C06C2u, 0x5A04ABFCu, 0x800BCADCu,
        0x9E447A2Eu, 0xC3453484u, 0xFDD56705u, 0x0E1E9EC9u,
        0xDB73DBD3u, 0x105588CDu, 0x675FDA79u, 0xE3674340u,
        0xC5C43465u, 0x713E38D8u, 0x3D28F89Eu, 0xF16DFF20u,
        0x153E21E7u, 0x8FB03D4Au, 0xE6E39F2Bu, 0xDB83ADF7u,
    },
    {
        0xE93D5A68u, 0x948140F7u, 0xF64C261Cu, 0x94692934u,
        0x411520F7u, 0x7602D4F7u, 0xBCF46B2Eu, 0xD4A20068u,
        0xD4082471u, 0x3320F46Au, 0x43B7D4B7u, 0x500061AFu,
        0x1E39F62Eu, 0x97244546u, 0x14214F74u, 0xBF8B8840u,
        0x4D95FC1Du, 0x96B591AFu, 0x70F4DDD3u, 0x66A02F45u,
        0xBFBC09ECu, 0x03BD9785u, 0x7FAC6DD0u, 0x31CB8504u,
        0x96EB27B3u, 0x55FD3941u, 0xDA2547E6u, 0xABCA0A9Au,
        0x28507825u, 0x530429F4u, 0x0A2C86DAu, 0xE9B66DFBu,
        0x68DC1462u, 0xD7486900u, 0x680EC0A4u, 0x27A18DEEu,
        0x4F3FFEA2u, 0xE887AD8Cu, 0xB58CE006u, 0x7AF4D6B6u,
        0xAACE1E7Cu, 0xD3375FECu, 0xCE78A399u, 0x406B2A42u,
        0x20FE9E35u, 0xD9F385B9u, 0xEE39D7ABu, 0x3B124E8Bu,
        0x1DC9FAF7u, 0x4B6D1856u, 0x26A36631u, 0xEAE397B2u,
        0x3A6EFA74u, 0xDD5B4332u, 0x6841E7F7u, 0xCA7820FBu,
        0xFB0AF54Eu, 0xD8FEB397u, 0x454056ACu, 0xBA489527u,
        0x55533A3Au, 0x20838D87u, 0xFE6BA9B7u, 0xD096954Bu,
        0x55A867BCu, 0xA1159A58u, 0xCCA92963u, 0x99E1DB33u,
        0xA62A4A56u, 0x3F3125F9u, 0x5EF47E1Cu, 0x9029317Cu,
        0xFDF8E802u, 0x04272F70u, 0x80BB155Cu, 0x05282CE3u,
        0x95C11548u, 0xE4C66D22u, 0x48C1133Fu, 0xC70F86DCu,
        0x07F9C9EEu, 0x41041F0Fu, 0x404779A4u, 0x5D886E17u,
        0x325F51EBu, 0xD59BC0D1u, 0xF2BCC18Fu, 0x41113564u,
        0x257B7834u, 0x602A9C60u, 0xDFF8E8A3u, 0x1F636C1Bu,
        0x0E12B4C2u, 0x02E1329Eu, 0xAF664FD1u, 0xCAD18115u,
        0x6B2395E0u, 0x333E92E1u, 0x3B240B62u, 0xEEBEB922u,
        0x85B2A20Eu, 0xE6BA0D99u, 0xDE720C8Cu, 0x2DA2F728u,
        0xD0127845u, 0x95B794FDu, 0x647D0862u, 0xE7CCF5F0u,
        0x5449A36Fu, 0x877D48FAu, 0xC39DFD27u, 0xF33E8D1Eu,
        0x0A476341u, 0x992EFF74u, 0x3A6F6EABu, 0xF4F8FD37u,
        0xA812DC60u, 0xA1EBDDF8u, 0x991BE14Cu, 0xDB6E6B0Du,
        0xC67B5510u, 0x6D672C37u, 0x2765D43Bu, 0xDCD0E804u,
        0xF1290DC7u, 0xCC00FFA3u, 0xB5390F92u, 0x690FED0Bu,
        0x667B9FFBu, 0xCEDB7D9Cu, 0xA091CF0Bu, 0xD9155EA3u,
        0xBB132F88u, 0x515BAD24u, 0x7B9479BFu, 0x763BD6EBu,
        0x37392EB3u, 0xCC115979u, 0x8026E297u, 0xF42E312Du,
        0x6842ADA7u, 0xC66A2B3Bu, 0x12754CCCu, 0x782EF11Cu,
        0x6A124237u, 0xB79251E7u, 0x06A1BBE6u, 0x4BFB6350u,
        0x1A6B1018u, 0x11CAEDFAu, 0x3D25BDD8u, 0xE2E1C3C9u,
        0x44421659u, 0x0A121386u, 0xD90CEC6Eu, 0xD5ABEA2Au,
        0x64AF674Eu, 0xDA86A85Fu, 0xBEBFE988u, 0x64E4C3FEu,
        0x9DBC8057u, 0xF0F7C086u, 0x60787BF8u, 0x6003604Du,
        0xD1FD8346u, 0xF6381FB0u, 0x7745AE04u, 0xD736FCCCu,
        0x83426B33u, 0xF01EAB71u, 0xB0804187u, 0x3C005E5Fu,
        0x77A057BEu, 0xBDE8AE24u, 0x55464299u, 0xBF582E61u,
        0x4E58F48Fu, 0xF2DDFDA2u, 0xF474EF38u, 0x8789BDC2u,
        0x5366F9C3u, 0xC8B38E74u, 0xB475F255u, 0x46FCD9B9u,
        0x7AEB2661u, 0x8B1DDF84u, 0x846A0E79u, 0x915F95E2u,
        0x466E598Eu, 0x20B45770u, 0x8CD55591u, 0xC902DE4Cu,
        0xB90BACE1u, 0xBB8205D0u, 0x11A86248u, 0x7574A99Eu,
        0xB77F19B6u, 0xE0A9DC09u, 0x662D09A1u, 0xC4324633u,
        0xE85A1F02u, 0x09F0BE8Cu, 0x4A99A025u, 0x1D6EFE10u,
        0x1AB93D1Du, 0x0BA5A4DFu, 0xA186F20Fu, 0x2868F169u,
        0xDCB7DA83u, 0x573906FEu, 0xA1E2CE9Bu, 0x4FCD7F52u,
        0x50115E01u, 0xA70683FAu, 0xA002B5C4u, 0x0DE6D027u,
        0x9AF88C27u, 0x773F8641u, 0xC3604C06u, 0x61A806B5u,
        0xF0177A28u, 0xC0F586E0u, 0x006058AAu, 0x30DC7D62u,
        0x11E69ED7u, 0x2338EA63u, 0x53C2DD94u, 0xC2C21634u,
        0xBBCBEE56u, 0x90BCB6DEu, 0xEBFC7DA1u, 0xCE591D76u,
        0x6F05E409u, 0x4B7C0188u, 0x39720A3Du, 0x7C927C24u,
        0x86E3725Fu, 0x724D9DB9u, 0x1AC15BB4u, 0xD39EB8FCu,
        0xED545578u, 0x08FCA5B5u, 0xD83D7CD3u, 0x4DAD0FC4u,
        0x1E50EF5Eu, 0xB161E6F8u, 0xA28514D9u, 0x6C51133Cu,
        0x6FD5C7E7u, 0x56E14EC4u, 0x362ABFCEu, 0xDDC6C837u,
        0xD79A3234u, 0x92638212u, 0x670EFA8Eu, 0x406000E0u,
    },
    {
        0x3A39CE37u, 0xD3FAF5CFu, 0xABC27737u, 0x5AC52D1Bu,
        0x5CB0679Eu, 0x4FA33742u, 0xD3822740u, 0x99BC9BBEu,
        0xD5118E9Du, 0xBF0F7315u, 0xD62D1C7Eu, 0xC700C47Bu,
        0xB78C1B6Bu, 0x21A19045u, 0xB26EB1BEu, 0x6A366EB4u,
        0x5748AB2Fu, 0xBC946E79u, 0xC6A376D2u, 0x6549C2C8u,
        0x530FF8EEu, 0x468DDE7Du, 0xD5730A1Du, 0x4CD04DC6u,
        0x2939BBDBu, 0xA9BA4650u, 0xAC9526E8u, 0xBE5EE304u,
        0xA1FAD5F0u, 0x6A2D519Au, 0x63EF8CE2u, 0x9A86EE22u,
        0xC089C2B8u, 0x43242EF6u, 0xA51E03AAu, 0x9CF2D0A4u,
        0x83C061BAu, 0x9BE96A4Du, 0x8FE51550u, 0xBA645BD6u,
        0x2826A2F9u, 0xA73A3AE1u, 0x4BA99586u, 0xEF5562E9u,
        0xC72FEFD3u, 0xF752F7DAu, 0x3F046F69u, 0x77FA0A59u,
        0x80E4A915u, 0x87B08601u, 0x9B09E6ADu, 0x3B3EE593u,
        0xE990FD5Au, 0x9E34D797u, 0x2CF0B7D9u, 0x022B8B51u,
        0x96D5AC3Au, 0x017DA67Du, 0xD1CF3ED6u, 0x7C7D2D28u,
        0x1F9F25CFu, 0xADF2B89Bu, 0x5AD6B472u, 0x5A88F54Cu,
        0xE029AC71u, 0xE019A5E6u, 0x47B0ACFDu, 0xED93FA9Bu,
        0xE8D3C48Du, 0x283B57CCu, 0xF8D56629u, 0x79132E28u,
        0x785F0191u, 0xED756055u, 0xF7960E44u, 0xE3D35E8Cu,
        0x15056DD4u, 0x88F46DBAu, 0x03A16125u, 0x0564F0BDu,
        0xC3EB9E15u, 0x3C9057A2u, 0x97271AECu, 0xA93A072Au,
        0x1B3F6D9Bu, 0x1E6321F5u, 0xF59C66FBu, 0x26DCF319u,
        0x7533D928u, 0xB155FDF5u, 0x03563482u, 0x8ABA3CBBu,
        0x28517711u, 0xC20AD9F8u, 0xABCC5167u, 0xCCAD925Fu,
        0x4DE81751u, 0x3830DC8Eu, 0x379D5862u, 0x9320F991u,
        0xEA7A90C2u, 0xFB3E7BCEu, 0x5121CE64u, 0x774FBE32u,
        0xA8B6E37Eu, 0xC3293D46u, 0x48DE5369u, 0x6413E680u,
        0xA2AE0810u, 0xDD6DB224u, 0x69852DFDu, 0x09072166u,
        0xB39A460Au, 0x6445C0DDu, 0x586CDECFu, 0x1C20C8AEu,
        0x5BBEF7DDu, 0x1B588D40u, 0xCCD2017Fu, 0x6BB4E3BBu,
        0xDDA26A7Eu, 0x3A59FF45u, 0x3E350A44u, 0xBCB4CDD5u,
        0x72EACEA8u, 0xFA6484BBu, 0x8D6612AEu, 0xBF3C6F47u,
        0xD29BE463u, 0x542F5D9Eu, 0xAEC2771Bu, 0xF64E6370u,
        0x740E0D8Du, 0xE75B1357u, 0xF8721671u, 0xAF537D5Du,
        0x4040CB08u, 0x4EB4E2CCu, 0x34D2466Au, 0x0115AF84u,
        0xE1B00428u, 0x95983A1Du, 0x06B89FB4u, 0xCE6EA048u,
        0x6F3F3B82u, 0x3520AB82u, 0x011A1D4Bu, 0x277227F8u,
        0x611560B1u, 0xE7933FDCu, 0xBB3A792Bu, 0x344525BDu,
        0xA08839E1u, 0x51CE794Bu, 0x2F32C9B7u, 0xA01FBAC9u,
        0xE01CC87Eu, 0xBCC7D1F6u, 0xCF0111C3u, 0xA1E8AAC7u,
        0x1A908749u, 0xD44FBD9Au, 0xD0DADECBu, 0xD50ADA38u,
        0x0339C32Au, 0xC6913667u, 0x8DF9317Cu, 0xE0B12B4Fu,
        0xF79E59B7u, 0x43F5BB3Au, 0xF2D519FFu, 0x27D9459Cu,
        0xBF97222Cu, 0x15E6FC2Au, 0x0F91FC71u, 0x9B941525u,
        0xFAE59361u, 0xCEB69CEBu, 0xC2A86459u, 0x12BAA8D1u,
        0xB6C1075Eu, 0xE3056A0Cu, 0x10D25065u, 0xCB03A442u,
        0xE0EC6E0Eu, 0x1698DB3Bu, 0x4C98A0BEu, 0x3278E964u,
        0x9F1F9532u, 0xE0D392DFu, 0xD3A0342Bu, 0x8971F21Eu,
        0x1B0A7441u, 0x4BA3348Cu, 0xC5BE7120u, 0xC37632D8u,
        0xDF359F8Du, 0x9B992F2Eu, 0xE60B6F47u, 0x0FE3F11Du,
        0xE54CDA54u, 0x1EDAD891u, 0xCE6279CFu, 0xCD3E7E6Fu,
        0x1618B166u, 0xFD2C1D05u, 0x848FD2C5u, 0xF6FB2299u,
        0xF523F357u, 0xA6327623u, 0x93A83531u, 0x56CCCD02u,
        0xACF08162u, 0x5A75EBB5u, 0x6E163697u, 0x88D273CCu,
        0xDE966292u, 0x81B949D0u, 0x4C50901Bu, 0x71C65614u,
        0xE6C6C7BDu, 0x327A140Au, 0x45E1D006u, 0xC3F27B9Au,
        0xC9AA53FDu, 0x62A80F00u, 0xBB25BFE2u, 0x35BDD2F6u,
        0x71126905u, 0xB2040222u, 0xB6CBCF7Cu, 0xCD769C2Bu,
        0x53113EC0u, 0x1640E3D3u, 0x38ABBD60u, 0x2547ADF0u,
        0xBA38209Cu, 0xF746CE76u, 0x77AFA1C5u, 0x20756060u,
        0x85CBFE4Eu, 0x8AE88DD8u, 0x7AAAF9B0u, 0x4CF9AA7Eu,
        0x1948C25Cu, 0x02FB8A8Cu, 0x01C36AE4u, 0xD6EBE1F9u,
        0x90D4F869u, 0xA65CDEA0u, 0x3F09252Du, 0xC208E69Fu,
        0xB74E6132u, 0xCE77E25Bu, 0x578FDFE3u, 0x3AC372E6u,
    },
};

typedef struct {
    unsigned int p[18];
    unsigned int s[4][256];
} HyBFKey;

static unsigned int hy_bf_f(const HyBFKey *k, unsigned int x) {
    unsigned int a = k->s[0][x >> 24] + k->s[1][(x >> 16) & 0xFF];
    return (a ^ k->s[2][(x >> 8) & 0xFF]) + k->s[3][x & 0xFF];
}

static void hy_bf_enc_raw(const HyBFKey *k, unsigned int *lp, unsigned int *rp) {
    unsigned int l = *lp, r = *rp, t;
    for (int i = 0; i < 16; ++i) {
        l ^= k->p[i];
        r ^= hy_bf_f(k, l);
        t = l; l = r; r = t;
    }
    t = l; l = r; r = t;
    r ^= k->p[16];
    l ^= k->p[17];
    *lp = l;
    *rp = r;
}

static void hy_bf_dec_raw(const HyBFKey *k, unsigned int *lp, unsigned int *rp) {
    unsigned int l = *lp, r = *rp, t;
    for (int i = 0; i < 16; ++i) {
        l ^= k->p[17 - i];
        r ^= hy_bf_f(k, l);
        t = l; l = r; r = t;
    }
    t = l; l = r; r = t;
    r ^= k->p[1];
    l ^= k->p[0];
    *lp = l;
    *rp = r;
}

static void hy_bf_expand(const unsigned char *key, size_t klen, HyBFKey *k) {
    memcpy(k->p, hy_bf_p_init, sizeof k->p);
    memcpy(k->s, hy_bf_s_init, sizeof k->s);
    size_t j = 0;
    for (int i = 0; i < 18; ++i) {
        unsigned int w = 0;
        for (int b = 0; b < 4; ++b) {
            w = (w << 8) | (unsigned int)key[j % klen];
            ++j;
        }
        k->p[i] ^= w;
    }
    unsigned int l = 0, r = 0;
    for (int i = 0; i < 18; i += 2) {
        hy_bf_enc_raw(k, &l, &r);
        k->p[i] = l;
        k->p[i + 1] = r;
    }
    for (int b = 0; b < 4; ++b) {
        for (int i = 0; i < 256; i += 2) {
            hy_bf_enc_raw(k, &l, &r);
            k->s[b][i] = l;
            k->s[b][i + 1] = r;
        }
    }
}

static HyVal hy_bf_run(HyVal dv, HyVal kv, const char *name, int dec) {
    unsigned char *data = NULL, *key = NULL;
    size_t dlen = 0, klen = 0;
    const char *what = dec ? "密文" : "明文";
    hy_des_parse_hex(dv, name, what, &data, &dlen);
    hy_des_parse_hex(kv, name, "密钥", &key, &klen);
    if (dlen % 8 != 0) {
        char msg[192];
        snprintf(msg, sizeof msg, "%s 的 %s 长度 必须是 8 字节的整数倍，实际是 %zu 字节", name, what, dlen);
        hy_error(msg);
    }
    if (klen < 4 || klen > 56) {
        char msg[192];
        snprintf(msg, sizeof msg, "%s 的 密钥 长度 必须是 4 到 56 字节，实际是 %zu 字节", name, klen);
        hy_error(msg);
    }
    HyBFKey bf;
    hy_bf_expand(key, klen, &bf);
    char *hex = (char *)malloc(dlen * 2 + 1);
    if (!hex) hy_error("Blowfish 的 结果 超出内存");
    for (size_t off = 0; off < dlen; off += 8) {
        unsigned int l = ((unsigned int)data[off] << 24) | ((unsigned int)data[off + 1] << 16)
                       | ((unsigned int)data[off + 2] << 8) | (unsigned int)data[off + 3];
        unsigned int r = ((unsigned int)data[off + 4] << 24) | ((unsigned int)data[off + 5] << 16)
                       | ((unsigned int)data[off + 6] << 8) | (unsigned int)data[off + 7];
        if (dec) hy_bf_dec_raw(&bf, &l, &r);
        else hy_bf_enc_raw(&bf, &l, &r);
        snprintf(hex + 2 * off, 9, "%08x", l);
        snprintf(hex + 2 * off + 8, 9, "%08x", r);
    }
    hex[dlen * 2] = 0;
    free(data);
    free(key);
    return hy_str_own(hex);
}

static HyVal hy_bf_enc(HyVal dv, HyVal kv) { return hy_bf_run(dv, kv, "Blowfish_加密", 0); }
static HyVal hy_bf_dec(HyVal dv, HyVal kv) { return hy_bf_run(dv, kv, "Blowfish_解密", 1); }


/* T544：SipHash-2-4（Aumasson & Bernstein 2012）——密钥 16 字节，输入任意长字节串，输出 64 位整数的小写十六进制。
   向量来自作者 CC0 参考实现 veorq/SipHash 的 siphash()（outlen=8），已在本机编译比对。 */
static uint64_t hy_sip_rotl(uint64_t x, int b) { return (x << b) | (x >> (64 - b)); }

static void hy_sip_round(uint64_t *a, uint64_t *b, uint64_t *c, uint64_t *d) {
    *a += *b; *b = hy_sip_rotl(*b, 13); *b ^= *a; *a = hy_sip_rotl(*a, 32);
    *c += *d; *d = hy_sip_rotl(*d, 16); *d ^= *c;
    *a += *d; *d = hy_sip_rotl(*d, 21); *d ^= *a;
    *c += *b; *b = hy_sip_rotl(*b, 17); *b ^= *c; *c = hy_sip_rotl(*c, 32);
}

static uint64_t hy_siphash24(const unsigned char *data, size_t n, const unsigned char *key) {
    uint64_t k0 = 0, k1 = 0, v0, v1, v2, v3, b = 0, m;
    int j;
    for (j = 7; j >= 0; --j) k0 = (k0 << 8) | (uint64_t)key[j];
    for (j = 15; j >= 8; --j) k1 = (k1 << 8) | (uint64_t)key[j];
    v0 = k0 ^ 0x736f6d6570736575ULL;
    v1 = k1 ^ 0x646f72616e646f6dULL;
    v2 = k0 ^ 0x6c7967656e657261ULL;
    v3 = k1 ^ 0x7465646279746573ULL;
    size_t i = 0;
    while (i + 8 <= n) {
        m = 0;
        for (j = 7; j >= 0; --j) m = (m << 8) | (uint64_t)data[i + j];
        v3 ^= m;
        hy_sip_round(&v0, &v1, &v2, &v3);
        hy_sip_round(&v0, &v1, &v2, &v3);
        v0 ^= m;
        i += 8;
    }
    b = ((uint64_t)n & 0xff) << 56;
    for (j = 0; i + (size_t)j < n; ++j) b |= (uint64_t)data[i + (size_t)j] << (8 * j);
    v3 ^= b;
    hy_sip_round(&v0, &v1, &v2, &v3);
    hy_sip_round(&v0, &v1, &v2, &v3);
    v0 ^= b;
    v2 ^= 0xffULL;
    for (j = 0; j < 4; ++j) hy_sip_round(&v0, &v1, &v2, &v3);
    return v0 ^ v1 ^ v2 ^ v3;
}

/* 消息允许空串（空输入是合法输入，SipHash 作者参考实现里 len=0 有固定向量）。 */
static HyVal hy_siphash_digest(HyVal mv, HyVal kv) {
    const char *s = hy_need_str(mv, "SipHash24_摘要 的 消息");
    size_t n = strlen(s);
    if (n % 2 != 0) {
        char msg[224];
        snprintf(msg, sizeof msg, "SipHash24_摘要 的 消息 长度 必须是偶数位十六进制，实际是 %zu 位", n);
        hy_error(msg);
    }
    unsigned char *data = (unsigned char *)malloc(n / 2 + 1);
    if (!data) hy_error("SipHash24 的 缓冲区 超出内存");
    for (size_t i = 0; i < n; ++i) {
        int c = hy_sm4_hexval((unsigned char)s[i]);
        if (c < 0) {
            char msg[224];
            snprintf(msg, sizeof msg, "SipHash24_摘要 的 消息 含非十六进制字符（位置 %zu）", i);
            hy_error(msg);
        }
        if (i % 2 == 0) data[i / 2] = (unsigned char)(c << 4);
        else data[i / 2] = (unsigned char)(data[i / 2] | c);
    }
    unsigned char *key = NULL;
    size_t klen = 0;
    hy_des_parse_hex(kv, "SipHash24_摘要", "密钥", &key, &klen);
    if (klen != 16) {
        char msg[224];
        snprintf(msg, sizeof msg, "SipHash24_摘要 的 密钥 长度 必须是 16 字节，实际是 %zu 字节", klen);
        hy_error(msg);
    }
    uint64_t h = hy_siphash24(data, n / 2, key);
    char *hex = (char *)malloc(17);
    if (!hex) hy_error("SipHash24 的 缓冲区 超出内存");
    snprintf(hex, 17, "%016llx", (unsigned long long)h);
    free(data);
    free(key);
    return hy_str_own(hex);
}

static HyVal hy_siphash(HyVal mv, HyVal kv) { return hy_siphash_digest(mv, kv); }

/* T545：Magma（GOST R 34.12-2015，RFC 8891 §4–§5）——64 位分组、256 位密钥、32 轮 Feistel，
   ECB、不做分块填充；π 表照 RFC 8891 §4.1 的 Pi'_0..Pi'_7 原文，轮函数 g[k](a) = rotl32(t(a+k), 11)。 */
static const unsigned char hy_mag_pi[8][16] = {
    {12, 4, 6, 2, 10, 5, 11, 9, 14, 8, 13, 7, 0, 3, 15, 1},
    {6, 8, 2, 3, 9, 10, 5, 12, 1, 14, 4, 7, 11, 13, 0, 15},
    {11, 3, 5, 8, 2, 15, 10, 13, 14, 1, 7, 4, 12, 9, 6, 0},
    {12, 8, 2, 1, 13, 4, 15, 6, 7, 0, 10, 5, 3, 14, 9, 11},
    {7, 15, 5, 10, 8, 1, 6, 13, 0, 9, 3, 14, 11, 4, 2, 12},
    {5, 13, 15, 6, 9, 2, 12, 10, 11, 7, 8, 1, 4, 3, 14, 0},
    {8, 14, 2, 5, 6, 9, 1, 12, 15, 4, 11, 0, 13, 10, 3, 7},
    {1, 7, 14, 13, 0, 5, 8, 3, 4, 15, 10, 6, 9, 12, 11, 2},
};

static unsigned int hy_mag_rotl11(unsigned int x) { return (x << 11) | (x >> 21); }

static unsigned int hy_mag_t(unsigned int a) {
    unsigned int r = 0;
    for (int i = 0; i < 8; ++i) {
        r |= (unsigned int)hy_mag_pi[i][(a >> (4 * i)) & 0xF] << (4 * i);
    }
    return r;
}

static unsigned int hy_mag_g(unsigned int k, unsigned int a) { return hy_mag_rotl11(hy_mag_t(a + k)); }

static void hy_mag_ks(const unsigned char *key, unsigned int ks[32]) {
    unsigned int w[8];
    for (int i = 0; i < 8; ++i) {
        w[i] = ((unsigned int)key[4 * i] << 24) | ((unsigned int)key[4 * i + 1] << 16)
             | ((unsigned int)key[4 * i + 2] << 8) | (unsigned int)key[4 * i + 3];
    }
    /* K_1..K_8 = w0..w7；K_9..K_16 与 K_17..K_24 重复；K_25..K_32 = w7..w0（RFC 8891 §4.3） */
    for (int i = 0; i < 8; ++i) {
        ks[i] = w[i];
        ks[i + 8] = w[i];
        ks[i + 16] = w[i];
        ks[i + 24] = w[7 - i];
    }
}

static void hy_mag_block(const unsigned int ks[32], unsigned int *hp, unsigned int *lp, int dec) {
    unsigned int a1 = *hp, a0 = *lp, t;
    if (!dec) {
        for (int i = 0; i < 31; ++i) {
            t = hy_mag_g(ks[i], a0) ^ a1;
            a1 = a0;
            a0 = t;
        }
        t = hy_mag_g(ks[31], a0) ^ a1;
    } else {
        for (int i = 31; i >= 1; --i) {
            t = hy_mag_g(ks[i], a0) ^ a1;
            a1 = a0;
            a0 = t;
        }
        t = hy_mag_g(ks[0], a0) ^ a1;
    }
    *hp = t;
    *lp = a0;
}

static HyVal hy_magma_run(HyVal dv, HyVal kv, const char *name, int dec) {
    unsigned char *data = NULL, *key = NULL;
    size_t dlen = 0, klen = 0;
    const char *what = dec ? "密文" : "明文";
    hy_des_parse_hex(dv, name, what, &data, &dlen);
    hy_des_parse_hex(kv, name, "密钥", &key, &klen);
    if (klen != 32) {
        char msg[192];
        snprintf(msg, sizeof msg, "%s 的 密钥 长度 必须是 32 字节，实际是 %zu 字节", name, klen);
        hy_error(msg);
    }
    if (dlen % 8 != 0) {
        char msg[192];
        snprintf(msg, sizeof msg, "%s 的 %s 长度 必须是 8 字节的整数倍，实际是 %zu 字节", name, what, dlen);
        hy_error(msg);
    }
    unsigned int ks[32];
    hy_mag_ks(key, ks);
    char *hex = (char *)malloc(dlen * 2 + 1);
    if (!hex) hy_error("Magma 的 结果 超出内存");
    for (size_t off = 0; off < dlen; off += 8) {
        unsigned int hi = ((unsigned int)data[off] << 24) | ((unsigned int)data[off + 1] << 16)
                        | ((unsigned int)data[off + 2] << 8) | (unsigned int)data[off + 3];
        unsigned int lo = ((unsigned int)data[off + 4] << 24) | ((unsigned int)data[off + 5] << 16)
                        | ((unsigned int)data[off + 6] << 8) | (unsigned int)data[off + 7];
        hy_mag_block(ks, &hi, &lo, dec);
        snprintf(hex + 2 * off, 9, "%08x", hi);
        snprintf(hex + 2 * off + 8, 9, "%08x", lo);
    }
    hex[dlen * 2] = 0;
    free(data);
    free(key);
    return hy_str_own(hex);
}

static HyVal hy_magma_enc(HyVal dv, HyVal kv) { return hy_magma_run(dv, kv, "Magma_加密", 0); }
static HyVal hy_magma_dec(HyVal dv, HyVal kv) { return hy_magma_run(dv, kv, "Magma_解密", 1); }

/* T566：RC5-32/12/16（RFC 2040 §5–§6）——64 位分组、32 位字、12 轮、密钥 1–255 字节，ECB、小端字序。
   S 表 T = 2*(R+1) = 26 个字；密钥表 L 最长为 ceil(255/4) = 64 个字。 */
static unsigned int hy_rc5_rotl(unsigned int x, unsigned int s) {
    s &= 31;
    return (x << s) | (x >> ((32 - s) & 31));
}

static unsigned int hy_rc5_rotr(unsigned int x, unsigned int s) {
    s &= 31;
    return (x >> s) | (x << ((32 - s) & 31));
}

static void hy_rc5_expand(const unsigned char *key, size_t klen, unsigned int S[26]) {
    unsigned int L[64];
    int ll = (int)((klen + 3) / 4);
    int T = 26;
    int k;
    for (int i = 0; i < ll; ++i) L[i] = 0u;
    for (size_t i = 0; i < klen; ++i) {
        L[i / 4] += (unsigned int)(key[i] & 0xFF) << (8 * (i % 4));
    }
    S[0] = 0xB7E15163u;
    for (int i = 1; i < T; ++i) S[i] = S[i - 1] + 0x9E3779B9u;
    int i = 0, j = 0;
    unsigned int A = 0u, B = 0u;
    k = 3 * (ll > T ? ll : T);
    while (k-- > 0) {
        A = S[i] = hy_rc5_rotl(S[i] + A + B, 3);
        B = L[j] = hy_rc5_rotl(L[j] + A + B, A + B);
        i = (i + 1) % T;
        j = (j + 1) % ll;
    }
}

static void hy_rc5_block(const unsigned int S[26], unsigned int *pa, unsigned int *pb, int dec) {
    unsigned int a = *pa, b = *pb;
    if (!dec) {
        a += S[0];
        b += S[1];
        for (int i = 1; i <= 12; ++i) {
            a = hy_rc5_rotl(a ^ b, b) + S[2 * i];
            b = hy_rc5_rotl(b ^ a, a) + S[2 * i + 1];
        }
    } else {
        for (int i = 12; i >= 1; --i) {
            b = hy_rc5_rotr(b - S[2 * i + 1], a) ^ a;
            a = hy_rc5_rotr(a - S[2 * i], b) ^ b;
        }
        b -= S[1];
        a -= S[0];
    }
    *pa = a;
    *pb = b;
}

static HyVal hy_rc5_run(HyVal dv, HyVal kv, const char *name, int dec) {
    unsigned char *data = NULL, *key = NULL;
    size_t dlen = 0, klen = 0;
    const char *what = dec ? "密文" : "明文";
    hy_des_parse_hex(dv, name, what, &data, &dlen);
    hy_des_parse_hex(kv, name, "密钥", &key, &klen);
    if (klen > 255) {
        char msg[192];
        snprintf(msg, sizeof msg, "%s 的 密钥 长度 必须是 1 到 255 字节，实际是 %zu 字节", name, klen);
        hy_error(msg);
    }
    if (dlen % 8 != 0) {
        char msg[192];
        snprintf(msg, sizeof msg, "%s 的 %s 长度 必须是 8 字节的整数倍，实际是 %zu 字节", name, what, dlen);
        hy_error(msg);
    }
    unsigned int S[26];
    hy_rc5_expand(key, klen, S);
    char *hex = (char *)malloc(dlen * 2 + 1);
    if (!hex) hy_error("Rc5 的 结果 超出内存");
    for (size_t off = 0; off < dlen; off += 8) {
        unsigned int a = (unsigned int)data[off] | ((unsigned int)data[off + 1] << 8)
                       | ((unsigned int)data[off + 2] << 16) | ((unsigned int)data[off + 3] << 24);
        unsigned int b = (unsigned int)data[off + 4] | ((unsigned int)data[off + 5] << 8)
                       | ((unsigned int)data[off + 6] << 16) | ((unsigned int)data[off + 7] << 24);
        hy_rc5_block(S, &a, &b, dec);
        snprintf(hex + 2 * off, 9, "%02x%02x%02x%02x",
                 a & 0xFFu, (a >> 8) & 0xFFu, (a >> 16) & 0xFFu, (a >> 24) & 0xFFu);
        snprintf(hex + 2 * off + 8, 9, "%02x%02x%02x%02x",
                 b & 0xFFu, (b >> 8) & 0xFFu, (b >> 16) & 0xFFu, (b >> 24) & 0xFFu);
    }
    hex[dlen * 2] = 0;
    free(data);
    free(key);
    return hy_str_own(hex);
}

static HyVal hy_rc5_enc(HyVal dv, HyVal kv) { return hy_rc5_run(dv, kv, "Rc5_加密", 0); }
static HyVal hy_rc5_dec(HyVal dv, HyVal kv) { return hy_rc5_run(dv, kv, "Rc5_解密", 1); }

static const unsigned int hy_cast_s1[256] = {
    0x30FB40D4u, 0x9FA0FF0Bu, 0x6BECCD2Fu, 0x3F258C7Au, 0x1E213F2Fu, 0x9C004DD3u, 0x6003E540u, 0xCF9FC949u,
    0xBFD4AF27u, 0x88BBBDB5u, 0xE2034090u, 0x98D09675u, 0x6E63A0E0u, 0x15C361D2u, 0xC2E7661Du, 0x22D4FF8Eu,
    0x28683B6Fu, 0xC07FD059u, 0xFF2379C8u, 0x775F50E2u, 0x43C340D3u, 0xDF2F8656u, 0x887CA41Au, 0xA2D2BD2Du,
    0xA1C9E0D6u, 0x346C4819u, 0x61B76D87u, 0x22540F2Fu, 0x2ABE32E1u, 0xAA54166Bu, 0x22568E3Au, 0xA2D341D0u,
    0x66DB40C8u, 0xA784392Fu, 0x004DFF2Fu, 0x2DB9D2DEu, 0x97943FACu, 0x4A97C1D8u, 0x527644B7u, 0xB5F437A7u,
    0xB82CBAEFu, 0xD751D159u, 0x6FF7F0EDu, 0x5A097A1Fu, 0x827B68D0u, 0x90ECF52Eu, 0x22B0C054u, 0xBC8E5935u,
    0x4B6D2F7Fu, 0x50BB64A2u, 0xD2664910u, 0xBEE5812Du, 0xB7332290u, 0xE93B159Fu, 0xB48EE411u, 0x4BFF345Du,
    0xFD45C240u, 0xAD31973Fu, 0xC4F6D02Eu, 0x55FC8165u, 0xD5B1CAADu, 0xA1AC2DAEu, 0xA2D4B76Du, 0xC19B0C50u,
    0x882240F2u, 0x0C6E4F38u, 0xA4E4BFD7u, 0x4F5BA272u, 0x564C1D2Fu, 0xC59C5319u, 0xB949E354u, 0xB04669FEu,
    0xB1B6AB8Au, 0xC71358DDu, 0x6385C545u, 0x110F935Du, 0x57538AD5u, 0x6A390493u, 0xE63D37E0u, 0x2A54F6B3u,
    0x3A787D5Fu, 0x6276A0B5u, 0x19A6FCDFu, 0x7A42206Au, 0x29F9D4D5u, 0xF61B1891u, 0xBB72275Eu, 0xAA508167u,
    0x38901091u, 0xC6B505EBu, 0x84C7CB8Cu, 0x2AD75A0Fu, 0x874A1427u, 0xA2D1936Bu, 0x2AD286AFu, 0xAA56D291u,
    0xD7894360u, 0x425C750Du, 0x93B39E26u, 0x187184C9u, 0x6C00B32Du, 0x73E2BB14u, 0xA0BEBC3Cu, 0x54623779u,
    0x64459EABu, 0x3F328B82u, 0x7718CF82u, 0x59A2CEA6u, 0x04EE002Eu, 0x89FE78E6u, 0x3FAB0950u, 0x325FF6C2u,
    0x81383F05u, 0x6963C5C8u, 0x76CB5AD6u, 0xD49974C9u, 0xCA180DCFu, 0x380782D5u, 0xC7FA5CF6u, 0x8AC31511u,
    0x35E79E13u, 0x47DA91D0u, 0xF40F9086u, 0xA7E2419Eu, 0x31366241u, 0x051EF495u, 0xAA573B04u, 0x4A805D8Du,
    0x548300D0u, 0x00322A3Cu, 0xBF64CDDFu, 0xBA57A68Eu, 0x75C6372Bu, 0x50AFD341u, 0xA7C13275u, 0x915A0BF5u,
    0x6B54BFABu, 0x2B0B1426u, 0xAB4CC9D7u, 0x449CCD82u, 0xF7FBF265u, 0xAB85C5F3u, 0x1B55DB94u, 0xAAD4E324u,
    0xCFA4BD3Fu, 0x2DEAA3E2u, 0x9E204D02u, 0xC8BD25ACu, 0xEADF55B3u, 0xD5BD9E98u, 0xE31231B2u, 0x2AD5AD6Cu,
    0x954329DEu, 0xADBE4528u, 0xD8710F69u, 0xAA51C90Fu, 0xAA786BF6u, 0x22513F1Eu, 0xAA51A79Bu, 0x2AD344CCu,
    0x7B5A41F0u, 0xD37CFBADu, 0x1B069505u, 0x41ECE491u, 0xB4C332E6u, 0x032268D4u, 0xC9600ACCu, 0xCE387E6Du,
    0xBF6BB16Cu, 0x6A70FB78u, 0x0D03D9C9u, 0xD4DF39DEu, 0xE01063DAu, 0x4736F464u, 0x5AD328D8u, 0xB347CC96u,
    0x75BB0FC3u, 0x98511BFBu, 0x4FFBCC35u, 0xB58BCF6Au, 0xE11F0ABCu, 0xBFC5FE4Au, 0xA70AEC10u, 0xAC39570Au,
    0x3F04442Fu, 0x6188B153u, 0xE0397A2Eu, 0x5727CB79u, 0x9CEB418Fu, 0x1CACD68Du, 0x2AD37C96u, 0x0175CB9Du,
    0xC69DFF09u, 0xC75B65F0u, 0xD9DB40D8u, 0xEC0E7779u, 0x4744EAD4u, 0xB11C3274u, 0xDD24CB9Eu, 0x7E1C54BDu,
    0xF01144F9u, 0xD2240EB1u, 0x9675B3FDu, 0xA3AC3755u, 0xD47C27AFu, 0x51C85F4Du, 0x56907596u, 0xA5BB15E6u,
    0x580304F0u, 0xCA042CF1u, 0x011A37EAu, 0x8DBFAADBu, 0x35BA3E4Au, 0x3526FFA0u, 0xC37B4D09u, 0xBC306ED9u,
    0x98A52666u, 0x5648F725u, 0xFF5E569Du, 0x0CED63D0u, 0x7C63B2CFu, 0x700B45E1u, 0xD5EA50F1u, 0x85A92872u,
    0xAF1FBDA7u, 0xD4234870u, 0xA7870BF3u, 0x2D3B4D79u, 0x42E04198u, 0x0CD0EDE7u, 0x26470DB8u, 0xF881814Cu,
    0x474D6AD7u, 0x7C0C5E5Cu, 0xD1231959u, 0x381B7298u, 0xF5D2F4DBu, 0xAB838653u, 0x6E2F1E23u, 0x83719C9Eu,
    0xBD91E046u, 0x9A56456Eu, 0xDC39200Cu, 0x20C8C571u, 0x962BDA1Cu, 0xE1E696FFu, 0xB141AB08u, 0x7CCA89B9u,
    0x1A69E783u, 0x02CC4843u, 0xA2F7C579u, 0x429EF47Du, 0x427B169Cu, 0x5AC9F049u, 0xDD8F0F00u, 0x5C8165BFu,
};
static const unsigned int hy_cast_s2[256] = {
    0x1F201094u, 0xEF0BA75Bu, 0x69E3CF7Eu, 0x393F4380u, 0xFE61CF7Au, 0xEEC5207Au, 0x55889C94u, 0x72FC0651u,
    0xADA7EF79u, 0x4E1D7235u, 0xD55A63CEu, 0xDE0436BAu, 0x99C430EFu, 0x5F0C0794u, 0x18DCDB7Du, 0xA1D6EFF3u,
    0xA0B52F7Bu, 0x59E83605u, 0xEE15B094u, 0xE9FFD909u, 0xDC440086u, 0xEF944459u, 0xBA83CCB3u, 0xE0C3CDFBu,
    0xD1DA4181u, 0x3B092AB1u, 0xF997F1C1u, 0xA5E6CF7Bu, 0x01420DDBu, 0xE4E7EF5Bu, 0x25A1FF41u, 0xE180F806u,
    0x1FC41080u, 0x179BEE7Au, 0xD37AC6A9u, 0xFE5830A4u, 0x98DE8B7Fu, 0x77E83F4Eu, 0x79929269u, 0x24FA9F7Bu,
    0xE113C85Bu, 0xACC40083u, 0xD7503525u, 0xF7EA615Fu, 0x62143154u, 0x0D554B63u, 0x5D681121u, 0xC866C359u,
    0x3D63CF73u, 0xCEE234C0u, 0xD4D87E87u, 0x5C672B21u, 0x071F6181u, 0x39F7627Fu, 0x361E3084u, 0xE4EB573Bu,
    0x602F64A4u, 0xD63ACD9Cu, 0x1BBC4635u, 0x9E81032Du, 0x2701F50Cu, 0x99847AB4u, 0xA0E3DF79u, 0xBA6CF38Cu,
    0x10843094u, 0x2537A95Eu, 0xF46F6FFEu, 0xA1FF3B1Fu, 0x208CFB6Au, 0x8F458C74u, 0xD9E0A227u, 0x4EC73A34u,
    0xFC884F69u, 0x3E4DE8DFu, 0xEF0E0088u, 0x3559648Du, 0x8A45388Cu, 0x1D804366u, 0x721D9BFDu, 0xA58684BBu,
    0xE8256333u, 0x844E8212u, 0x128D8098u, 0xFED33FB4u, 0xCE280AE1u, 0x27E19BA5u, 0xD5A6C252u, 0xE49754BDu,
    0xC5D655DDu, 0xEB667064u, 0x77840B4Du, 0xA1B6A801u, 0x84DB26A9u, 0xE0B56714u, 0x21F043B7u, 0xE5D05860u,
    0x54F03084u, 0x066FF472u, 0xA31AA153u, 0xDADC4755u, 0xB5625DBFu, 0x68561BE6u, 0x83CA6B94u, 0x2D6ED23Bu,
    0xECCF01DBu, 0xA6D3D0BAu, 0xB6803D5Cu, 0xAF77A709u, 0x33B4A34Cu, 0x397BC8D6u, 0x5EE22B95u, 0x5F0E5304u,
    0x81ED6F61u, 0x20E74364u, 0xB45E1378u, 0xDE18639Bu, 0x881CA122u, 0xB96726D1u, 0x8049A7E8u, 0x22B7DA7Bu,
    0x5E552D25u, 0x5272D237u, 0x79D2951Cu, 0xC60D894Cu, 0x488CB402u, 0x1BA4FE5Bu, 0xA4B09F6Bu, 0x1CA815CFu,
    0xA20C3005u, 0x8871DF63u, 0xB9DE2FCBu, 0x0CC6C9E9u, 0x0BEEFF53u, 0xE3214517u, 0xB4542835u, 0x9F63293Cu,
    0xEE41E729u, 0x6E1D2D7Cu, 0x50045286u, 0x1E6685F3u, 0xF33401C6u, 0x30A22C95u, 0x31A70850u, 0x60930F13u,
    0x73F98417u, 0xA1269859u, 0xEC645C44u, 0x52C877A9u, 0xCDFF33A6u, 0xA02B1741u, 0x7CBAD9A2u, 0x2180036Fu,
    0x50D99C08u, 0xCB3F4861u, 0xC26BD765u, 0x64A3F6ABu, 0x80342676u, 0x25A75E7Bu, 0xE4E6D1FCu, 0x20C710E6u,
    0xCDF0B680u, 0x17844D3Bu, 0x31EEF84Du, 0x7E0824E4u, 0x2CCB49EBu, 0x846A3BAEu, 0x8FF77888u, 0xEE5D60F6u,
    0x7AF75673u, 0x2FDD5CDBu, 0xA11631C1u, 0x30F66F43u, 0xB3FAEC54u, 0x157FD7FAu, 0xEF8579CCu, 0xD152DE58u,
    0xDB2FFD5Eu, 0x8F32CE19u, 0x306AF97Au, 0x02F03EF8u, 0x99319AD5u, 0xC242FA0Fu, 0xA7E3EBB0u, 0xC68E4906u,
    0xB8DA230Cu, 0x80823028u, 0xDCDEF3C8u, 0xD35FB171u, 0x088A1BC8u, 0xBEC0C560u, 0x61A3C9E8u, 0xBCA8F54Du,
    0xC72FEFFAu, 0x22822E99u, 0x82C570B4u, 0xD8D94E89u, 0x8B1C34BCu, 0x301E16E6u, 0x273BE979u, 0xB0FFEAA6u,
    0x61D9B8C6u, 0x00B24869u, 0xB7FFCE3Fu, 0x08DC283Bu, 0x43DAF65Au, 0xF7E19798u, 0x7619B72Fu, 0x8F1C9BA4u,
    0xDC8637A0u, 0x16A7D3B1u, 0x9FC393B7u, 0xA7136EEBu, 0xC6BCC63Eu, 0x1A513742u, 0xEF6828BCu, 0x520365D6u,
    0x2D6A77ABu, 0x3527ED4Bu, 0x821FD216u, 0x095C6E2Eu, 0xDB92F2FBu, 0x5EEA29CBu, 0x145892F5u, 0x91584F7Fu,
    0x5483697Bu, 0x2667A8CCu, 0x85196048u, 0x8C4BACEAu, 0x833860D4u, 0x0D23E0F9u, 0x6C387E8Au, 0x0AE6D249u,
    0xB284600Cu, 0xD835731Du, 0xDCB1C647u, 0xAC4C56EAu, 0x3EBD81B3u, 0x230EABB0u, 0x6438BC87u, 0xF0B5B1FAu,
    0x8F5EA2B3u, 0xFC184642u, 0x0A036B7Au, 0x4FB089BDu, 0x649DA589u, 0xA345415Eu, 0x5C038323u, 0x3E5D3BB9u,
    0x43D79572u, 0x7E6DD07Cu, 0x06DFDF1Eu, 0x6C6CC4EFu, 0x7160A539u, 0x73BFBE70u, 0x83877605u, 0x4523ECF1u,
};
static const unsigned int hy_cast_s3[256] = {
    0x8DEFC240u, 0x25FA5D9Fu, 0xEB903DBFu, 0xE810C907u, 0x47607FFFu, 0x369FE44Bu, 0x8C1FC644u, 0xAECECA90u,
    0xBEB1F9BFu, 0xEEFBCAEAu, 0xE8CF1950u, 0x51DF07AEu, 0x920E8806u, 0xF0AD0548u, 0xE13C8D83u, 0x927010D5u,
    0x11107D9Fu, 0x07647DB9u, 0xB2E3E4D4u, 0x3D4F285Eu, 0xB9AFA820u, 0xFADE82E0u, 0xA067268Bu, 0x8272792Eu,
    0x553FB2C0u, 0x489AE22Bu, 0xD4EF9794u, 0x125E3FBCu, 0x21FFFCEEu, 0x825B1BFDu, 0x9255C5EDu, 0x1257A240u,
    0x4E1A8302u, 0xBAE07FFFu, 0x528246E7u, 0x8E57140Eu, 0x3373F7BFu, 0x8C9F8188u, 0xA6FC4EE8u, 0xC982B5A5u,
    0xA8C01DB7u, 0x579FC264u, 0x67094F31u, 0xF2BD3F5Fu, 0x40FFF7C1u, 0x1FB78DFCu, 0x8E6BD2C1u, 0x437BE59Bu,
    0x99B03DBFu, 0xB5DBC64Bu, 0x638DC0E6u, 0x55819D99u, 0xA197C81Cu, 0x4A012D6Eu, 0xC5884A28u, 0xCCC36F71u,
    0xB843C213u, 0x6C0743F1u, 0x8309893Cu, 0x0FEDDD5Fu, 0x2F7FE850u, 0xD7C07F7Eu, 0x02507FBFu, 0x5AFB9A04u,
    0xA747D2D0u, 0x1651192Eu, 0xAF70BF3Eu, 0x58C31380u, 0x5F98302Eu, 0x727CC3C4u, 0x0A0FB402u, 0x0F7FEF82u,
    0x8C96FDADu, 0x5D2C2AAEu, 0x8EE99A49u, 0x50DA88B8u, 0x8427F4A0u, 0x1EAC5790u, 0x796FB449u, 0x8252DC15u,
    0xEFBD7D9Bu, 0xA672597Du, 0xADA840D8u, 0x45F54504u, 0xFA5D7403u, 0xE83EC305u, 0x4F91751Au, 0x925669C2u,
    0x23EFE941u, 0xA903F12Eu, 0x60270DF2u, 0x0276E4B6u, 0x94FD6574u, 0x927985B2u, 0x8276DBCBu, 0x02778176u,
    0xF8AF918Du, 0x4E48F79Eu, 0x8F616DDFu, 0xE29D840Eu, 0x842F7D83u, 0x340CE5C8u, 0x96BBB682u, 0x93B4B148u,
    0xEF303CABu, 0x984FAF28u, 0x779FAF9Bu, 0x92DC560Du, 0x224D1E20u, 0x8437AA88u, 0x7D29DC96u, 0x2756D3DCu,
    0x8B907CEEu, 0xB51FD240u, 0xE7C07CE3u, 0xE566B4A1u, 0xC3E9615Eu, 0x3CF8209Du, 0x6094D1E3u, 0xCD9CA341u,
    0x5C76460Eu, 0x00EA983Bu, 0xD4D67881u, 0xFD47572Cu, 0xF76CEDD9u, 0xBDA8229Cu, 0x127DADAAu, 0x438A074Eu,
    0x1F97C090u, 0x081BDB8Au, 0x93A07EBEu, 0xB938CA15u, 0x97B03CFFu, 0x3DC2C0F8u, 0x8D1AB2ECu, 0x64380E51u,
    0x68CC7BFBu, 0xD90F2788u, 0x12490181u, 0x5DE5FFD4u, 0xDD7EF86Au, 0x76A2E214u, 0xB9A40368u, 0x925D958Fu,
    0x4B39FFFAu, 0xBA39AEE9u, 0xA4FFD30Bu, 0xFAF7933Bu, 0x6D498623u, 0x193CBCFAu, 0x27627545u, 0x825CF47Au,
    0x61BD8BA0u, 0xD11E42D1u, 0xCEAD04F4u, 0x127EA392u, 0x10428DB7u, 0x8272A972u, 0x9270C4A8u, 0x127DE50Bu,
    0x285BA1C8u, 0x3C62F44Fu, 0x35C0EAA5u, 0xE805D231u, 0x428929FBu, 0xB4FCDF82u, 0x4FB66A53u, 0x0E7DC15Bu,
    0x1F081FABu, 0x108618AEu, 0xFCFD086Du, 0xF9FF2889u, 0x694BCC11u, 0x236A5CAEu, 0x12DECA4Du, 0x2C3F8CC5u,
    0xD2D02DFEu, 0xF8EF5896u, 0xE4CF52DAu, 0x95155B67u, 0x494A488Cu, 0xB9B6A80Cu, 0x5C8F82BCu, 0x89D36B45u,
    0x3A609437u, 0xEC00C9A9u, 0x44715253u, 0x0A874B49u, 0xD773BC40u, 0x7C34671Cu, 0x02717EF6u, 0x4FEB5536u,
    0xA2D02FFFu, 0xD2BF60C4u, 0xD43F03C0u, 0x50B4EF6Du, 0x07478CD1u, 0x006E1888u, 0xA2E53F55u, 0xB9E6D4BCu,
    0xA2048016u, 0x97573833u, 0xD7207D67u, 0xDE0F8F3Du, 0x72F87B33u, 0xABCC4F33u, 0x7688C55Du, 0x7B00A6B0u,
    0x947B0001u, 0x570075D2u, 0xF9BB88F8u, 0x8942019Eu, 0x4264A5FFu, 0x856302E0u, 0x72DBD92Bu, 0xEE971B69u,
    0x6EA22FDEu, 0x5F08AE2Bu, 0xAF7A616Du, 0xE5C98767u, 0xCF1FEBD2u, 0x61EFC8C2u, 0xF1AC2571u, 0xCC8239C2u,
    0x67214CB8u, 0xB1E583D1u, 0xB7DC3E62u, 0x7F10BDCEu, 0xF90A5C38u, 0x0FF0443Du, 0x606E6DC6u, 0x60543A49u,
    0x5727C148u, 0x2BE98A1Du, 0x8AB41738u, 0x20E1BE24u, 0xAF96DA0Fu, 0x68458425u, 0x99833BE5u, 0x600D457Du,
    0x282F9350u, 0x8334B362u, 0xD91D1120u, 0x2B6D8DA0u, 0x642B1E31u, 0x9C305A00u, 0x52BCE688u, 0x1B03588Au,
    0xF7BAEFD5u, 0x4142ED9Cu, 0xA4315C11u, 0x83323EC5u, 0xDFEF4636u, 0xA133C501u, 0xE9D3531Cu, 0xEE353783u,
};
static const unsigned int hy_cast_s4[256] = {
    0x9DB30420u, 0x1FB6E9DEu, 0xA7BE7BEFu, 0xD273A298u, 0x4A4F7BDBu, 0x64AD8C57u, 0x85510443u, 0xFA020ED1u,
    0x7E287AFFu, 0xE60FB663u, 0x095F35A1u, 0x79EBF120u, 0xFD059D43u, 0x6497B7B1u, 0xF3641F63u, 0x241E4ADFu,
    0x28147F5Fu, 0x4FA2B8CDu, 0xC9430040u, 0x0CC32220u, 0xFDD30B30u, 0xC0A5374Fu, 0x1D2D00D9u, 0x24147B15u,
    0xEE4D111Au, 0x0FCA5167u, 0x71FF904Cu, 0x2D195FFEu, 0x1A05645Fu, 0x0C13FEFEu, 0x081B08CAu, 0x05170121u,
    0x80530100u, 0xE83E5EFEu, 0xAC9AF4F8u, 0x7FE72701u, 0xD2B8EE5Fu, 0x06DF4261u, 0xBB9E9B8Au, 0x7293EA25u,
    0xCE84FFDFu, 0xF5718801u, 0x3DD64B04u, 0xA26F263Bu, 0x7ED48400u, 0x547EEBE6u, 0x446D4CA0u, 0x6CF3D6F5u,
    0x2649ABDFu, 0xAEA0C7F5u, 0x36338CC1u, 0x503F7E93u, 0xD3772061u, 0x11B638E1u, 0x72500E03u, 0xF80EB2BBu,
    0xABE0502Eu, 0xEC8D77DEu, 0x57971E81u, 0xE14F6746u, 0xC9335400u, 0x6920318Fu, 0x081DBB99u, 0xFFC304A5u,
    0x4D351805u, 0x7F3D5CE3u, 0xA6C866C6u, 0x5D5BCCA9u, 0xDAEC6FEAu, 0x9F926F91u, 0x9F46222Fu, 0x3991467Du,
    0xA5BF6D8Eu, 0x1143C44Fu, 0x43958302u, 0xD0214EEBu, 0x022083B8u, 0x3FB6180Cu, 0x18F8931Eu, 0x281658E6u,
    0x26486E3Eu, 0x8BD78A70u, 0x7477E4C1u, 0xB506E07Cu, 0xF32D0A25u, 0x79098B02u, 0xE4EABB81u, 0x28123B23u,
    0x69DEAD38u, 0x1574CA16u, 0xDF871B62u, 0x211C40B7u, 0xA51A9EF9u, 0x0014377Bu, 0x041E8AC8u, 0x09114003u,
    0xBD59E4D2u, 0xE3D156D5u, 0x4FE876D5u, 0x2F91A340u, 0x557BE8DEu, 0x00EAE4A7u, 0x0CE5C2ECu, 0x4DB4BBA6u,
    0xE756BDFFu, 0xDD3369ACu, 0xEC17B035u, 0x06572327u, 0x99AFC8B0u, 0x56C8C391u, 0x6B65811Cu, 0x5E146119u,
    0x6E85CB75u, 0xBE07C002u, 0xC2325577u, 0x893FF4ECu, 0x5BBFC92Du, 0xD0EC3B25u, 0xB7801AB7u, 0x8D6D3B24u,
    0x20C763EFu, 0xC366A5FCu, 0x9C382880u, 0x0ACE3205u, 0xAAC9548Au, 0xECA1D7C7u, 0x041AFA32u, 0x1D16625Au,
    0x6701902Cu, 0x9B757A54u, 0x31D477F7u, 0x9126B031u, 0x36CC6FDBu, 0xC70B8B46u, 0xD9E66A48u, 0x56E55A79u,
    0x026A4CEBu, 0x52437EFFu, 0x2F8F76B4u, 0x0DF980A5u, 0x8674CDE3u, 0xEDDA04EBu, 0x17A9BE04u, 0x2C18F4DFu,
    0xB7747F9Du, 0xAB2AF7B4u, 0xEFC34D20u, 0x2E096B7Cu, 0x1741A254u, 0xE5B6A035u, 0x213D42F6u, 0x2C1C7C26u,
    0x61C2F50Fu, 0x6552DAF9u, 0xD2C231F8u, 0x25130F69u, 0xD8167FA2u, 0x0418F2C8u, 0x001A96A6u, 0x0D1526ABu,
    0x63315C21u, 0x5E0A72ECu, 0x49BAFEFDu, 0x187908D9u, 0x8D0DBD86u, 0x311170A7u, 0x3E9B640Cu, 0xCC3E10D7u,
    0xD5CAD3B6u, 0x0CAEC388u, 0xF73001E1u, 0x6C728AFFu, 0x71EAE2A1u, 0x1F9AF36Eu, 0xCFCBD12Fu, 0xC1DE8417u,
    0xAC07BE6Bu, 0xCB44A1D8u, 0x8B9B0F56u, 0x013988C3u, 0xB1C52FCAu, 0xB4BE31CDu, 0xD8782806u, 0x12A3A4E2u,
    0x6F7DE532u, 0x58FD7EB6u, 0xD01EE900u, 0x24ADFFC2u, 0xF4990FC5u, 0x9711AAC5u, 0x001D7B95u, 0x82E5E7D2u,
    0x109873F6u, 0x00613096u, 0xC32D9521u, 0xADA121FFu, 0x29908415u, 0x7FBB977Fu, 0xAF9EB3DBu, 0x29C9ED2Au,
    0x5CE2A465u, 0xA730F32Cu, 0xD0AA3FE8u, 0x8A5CC091u, 0xD49E2CE7u, 0x0CE454A9u, 0xD60ACD86u, 0x015F1919u,
    0x77079103u, 0xDEA03AF6u, 0x78A8565Eu, 0xDEE356DFu, 0x21F05CBEu, 0x8B75E387u, 0xB3C50651u, 0xB8A5C3EFu,
    0xD8EEB6D2u, 0xE523BE77u, 0xC2154529u, 0x2F69EFDFu, 0xAFE67AFBu, 0xF470C4B2u, 0xF3E0EB5Bu, 0xD6CC9876u,
    0x39E4460Cu, 0x1FDA8538u, 0x1987832Fu, 0xCA007367u, 0xA99144F8u, 0x296B299Eu, 0x492FC295u, 0x9266BEABu,
    0xB5676E69u, 0x9BD3DDDAu, 0xDF7E052Fu, 0xDB25701Cu, 0x1B5E51EEu, 0xF65324E6u, 0x6AFCE36Cu, 0x0316CC04u,
    0x8644213Eu, 0xB7DC59D0u, 0x7965291Fu, 0xCCD6FD43u, 0x41823979u, 0x932BCDF6u, 0xB657C34Du, 0x4EDFD282u,
    0x7AE5290Cu, 0x3CB9536Bu, 0x851E20FEu, 0x9833557Eu, 0x13ECF0B0u, 0xD3FFB372u, 0x3F85C5C1u, 0x0AEF7ED2u,
};
static const unsigned int hy_cast_s5[256] = {
    0x7EC90C04u, 0x2C6E74B9u, 0x9B0E66DFu, 0xA6337911u, 0xB86A7FFFu, 0x1DD358F5u, 0x44DD9D44u, 0x1731167Fu,
    0x08FBF1FAu, 0xE7F511CCu, 0xD2051B00u, 0x735ABA00u, 0x2AB722D8u, 0x386381CBu, 0xACF6243Au, 0x69BEFD7Au,
    0xE6A2E77Fu, 0xF0C720CDu, 0xC4494816u, 0xCCF5C180u, 0x38851640u, 0x15B0A848u, 0xE68B18CBu, 0x4CAADEFFu,
    0x5F480A01u, 0x0412B2AAu, 0x259814FCu, 0x41D0EFE2u, 0x4E40B48Du, 0x248EB6FBu, 0x8DBA1CFEu, 0x41A99B02u,
    0x1A550A04u, 0xBA8F65CBu, 0x7251F4E7u, 0x95A51725u, 0xC106ECD7u, 0x97A5980Au, 0xC539B9AAu, 0x4D79FE6Au,
    0xF2F3F763u, 0x68AF8040u, 0xED0C9E56u, 0x11B4958Bu, 0xE1EB5A88u, 0x8709E6B0u, 0xD7E07156u, 0x4E29FEA7u,
    0x6366E52Du, 0x02D1C000u, 0xC4AC8E05u, 0x9377F571u, 0x0C05372Au, 0x578535F2u, 0x2261BE02u, 0xD642A0C9u,
    0xDF13A280u, 0x74B55BD2u, 0x682199C0u, 0xD421E5ECu, 0x53FB3CE8u, 0xC8ADEDB3u, 0x28A87FC9u, 0x3D959981u,
    0x5C1FF900u, 0xFE38D399u, 0x0C4EFF0Bu, 0x062407EAu, 0xAA2F4FB1u, 0x4FB96976u, 0x90C79505u, 0xB0A8A774u,
    0xEF55A1FFu, 0xE59CA2C2u, 0xA6B62D27u, 0xE66A4263u, 0xDF65001Fu, 0x0EC50966u, 0xDFDD55BCu, 0x29DE0655u,
    0x911E739Au, 0x17AF8975u, 0x32C7911Cu, 0x89F89468u, 0x0D01E980u, 0x524755F4u, 0x03B63CC9u, 0x0CC844B2u,
    0xBCF3F0AAu, 0x87AC36E9u, 0xE53A7426u, 0x01B3D82Bu, 0x1A9E7449u, 0x64EE2D7Eu, 0xCDDBB1DAu, 0x01C94910u,
    0xB868BF80u, 0x0D26F3FDu, 0x9342EDE7u, 0x04A5C284u, 0x636737B6u, 0x50F5B616u, 0xF24766E3u, 0x8ECA36C1u,
    0x136E05DBu, 0xFEF18391u, 0xFB887A37u, 0xD6E7F7D4u, 0xC7FB7DC9u, 0x3063FCDFu, 0xB6F589DEu, 0xEC2941DAu,
    0x26E46695u, 0xB7566419u, 0xF654EFC5u, 0xD08D58B7u, 0x48925401u, 0xC1BACB7Fu, 0xE5FF550Fu, 0xB6083049u,
    0x5BB5D0E8u, 0x87D72E5Au, 0xAB6A6EE1u, 0x223A66CEu, 0xC62BF3CDu, 0x9E0885F9u, 0x68CB3E47u, 0x086C010Fu,
    0xA21DE820u, 0xD18B69DEu, 0xF3F65777u, 0xFA02C3F6u, 0x407EDAC3u, 0xCBB3D550u, 0x1793084Du, 0xB0D70EBAu,
    0x0AB378D5u, 0xD951FB0Cu, 0xDED7DA56u, 0x4124BBE4u, 0x94CA0B56u, 0x0F5755D1u, 0xE0E1E56Eu, 0x6184B5BEu,
    0x580A249Fu, 0x94F74BC0u, 0xE327888Eu, 0x9F7B5561u, 0xC3DC0280u, 0x05687715u, 0x646C6BD7u, 0x44904DB3u,
    0x66B4F0A3u, 0xC0F1648Au, 0x697ED5AFu, 0x49E92FF6u, 0x309E374Fu, 0x2CB6356Au, 0x85808573u, 0x4991F840u,
    0x76F0AE02u, 0x083BE84Du, 0x28421C9Au, 0x44489406u, 0x736E4CB8u, 0xC1092910u, 0x8BC95FC6u, 0x7D869CF4u,
    0x134F616Fu, 0x2E77118Du, 0xB31B2BE1u, 0xAA90B472u, 0x3CA5D717u, 0x7D161BBAu, 0x9CAD9010u, 0xAF462BA2u,
    0x9FE459D2u, 0x45D34559u, 0xD9F2DA13u, 0xDBC65487u, 0xF3E4F94Eu, 0x176D486Fu, 0x097C13EAu, 0x631DA5C7u,
    0x445F7382u, 0x175683F4u, 0xCDC66A97u, 0x70BE0288u, 0xB3CDCF72u, 0x6E5DD2F3u, 0x20936079u, 0x459B80A5u,
    0xBE60E2DBu, 0xA9C23101u, 0xEBA5315Cu, 0x224E42F2u, 0x1C5C1572u, 0xF6721B2Cu, 0x1AD2FFF3u, 0x8C25404Eu,
    0x324ED72Fu, 0x4067B7FDu, 0x0523138Eu, 0x5CA3BC78u, 0xDC0FD66Eu, 0x75922283u, 0x784D6B17u, 0x58EBB16Eu,
    0x44094F85u, 0x3F481D87u, 0xFCFEAE7Bu, 0x77B5FF76u, 0x8C2302BFu, 0xAAF47556u, 0x5F46B02Au, 0x2B092801u,
    0x3D38F5F7u, 0x0CA81F36u, 0x52AF4A8Au, 0x66D5E7C0u, 0xDF3B0874u, 0x95055110u, 0x1B5AD7A8u, 0xF61ED5ADu,
    0x6CF6E479u, 0x20758184u, 0xD0CEFA65u, 0x88F7BE58u, 0x4A046826u, 0x0FF6F8F3u, 0xA09C7F70u, 0x5346ABA0u,
    0x5CE96C28u, 0xE176EDA3u, 0x6BAC307Fu, 0x376829D2u, 0x85360FA9u, 0x17E3FE2Au, 0x24B79767u, 0xF5A96B20u,
    0xD6CD2595u, 0x68FF1EBFu, 0x7555442Cu, 0xF19F06BEu, 0xF9E0659Au, 0xEEB9491Du, 0x34010718u, 0xBB30CAB8u,
    0xE822FE15u, 0x88570983u, 0x750E6249u, 0xDA627E55u, 0x5E76FFA8u, 0xB1534546u, 0x6D47DE08u, 0xEFE9E7D4u,
};
static const unsigned int hy_cast_s6[256] = {
    0xF6FA8F9Du, 0x2CAC6CE1u, 0x4CA34867u, 0xE2337F7Cu, 0x95DB08E7u, 0x016843B4u, 0xECED5CBCu, 0x325553ACu,
    0xBF9F0960u, 0xDFA1E2EDu, 0x83F0579Du, 0x63ED86B9u, 0x1AB6A6B8u, 0xDE5EBE39u, 0xF38FF732u, 0x8989B138u,
    0x33F14961u, 0xC01937BDu, 0xF506C6DAu, 0xE4625E7Eu, 0xA308EA99u, 0x4E23E33Cu, 0x79CBD7CCu, 0x48A14367u,
    0xA3149619u, 0xFEC94BD5u, 0xA114174Au, 0xEAA01866u, 0xA084DB2Du, 0x09A8486Fu, 0xA888614Au, 0x2900AF98u,
    0x01665991u, 0xE1992863u, 0xC8F30C60u, 0x2E78EF3Cu, 0xD0D51932u, 0xCF0FEC14u, 0xF7CA07D2u, 0xD0A82072u,
    0xFD41197Eu, 0x9305A6B0u, 0xE86BE3DAu, 0x74BED3CDu, 0x372DA53Cu, 0x4C7F4448u, 0xDAB5D440u, 0x6DBA0EC3u,
    0x083919A7u, 0x9FBAEED9u, 0x49DBCFB0u, 0x4E670C53u, 0x5C3D9C01u, 0x64BDB941u, 0x2C0E636Au, 0xBA7DD9CDu,
    0xEA6F7388u, 0xE70BC762u, 0x35F29ADBu, 0x5C4CDD8Du, 0xF0D48D8Cu, 0xB88153E2u, 0x08A19866u, 0x1AE2EAC8u,
    0x284CAF89u, 0xAA928223u, 0x9334BE53u, 0x3B3A21BFu, 0x16434BE3u, 0x9AEA3906u, 0xEFE8C36Eu, 0xF890CDD9u,
    0x80226DAEu, 0xC340A4A3u, 0xDF7E9C09u, 0xA694A807u, 0x5B7C5ECCu, 0x221DB3A6u, 0x9A69A02Fu, 0x68818A54u,
    0xCEB2296Fu, 0x53C0843Au, 0xFE893655u, 0x25BFE68Au, 0xB4628ABCu, 0xCF222EBFu, 0x25AC6F48u, 0xA9A99387u,
    0x53BDDB65u, 0xE76FFBE7u, 0xE967FD78u, 0x0BA93563u, 0x8E342BC1u, 0xE8A11BE9u, 0x4980740Du, 0xC8087DFCu,
    0x8DE4BF99u, 0xA11101A0u, 0x7FD37975u, 0xDA5A26C0u, 0xE81F994Fu, 0x9528CD89u, 0xFD339FEDu, 0xB87834BFu,
    0x5F04456Du, 0x22258698u, 0xC9C4C83Bu, 0x2DC156BEu, 0x4F628DAAu, 0x57F55EC5u, 0xE2220ABEu, 0xD2916EBFu,
    0x4EC75B95u, 0x24F2C3C0u, 0x42D15D99u, 0xCD0D7FA0u, 0x7B6E27FFu, 0xA8DC8AF0u, 0x7345C106u, 0xF41E232Fu,
    0x35162386u, 0xE6EA8926u, 0x3333B094u, 0x157EC6F2u, 0x372B74AFu, 0x692573E4u, 0xE9A9D848u, 0xF3160289u,
    0x3A62EF1Du, 0xA787E238u, 0xF3A5F676u, 0x74364853u, 0x20951063u, 0x4576698Du, 0xB6FAD407u, 0x592AF950u,
    0x36F73523u, 0x4CFB6E87u, 0x7DA4CEC0u, 0x6C152DAAu, 0xCB0396A8u, 0xC50DFE5Du, 0xFCD707ABu, 0x0921C42Fu,
    0x89DFF0BBu, 0x5FE2BE78u, 0x448F4F33u, 0x754613C9u, 0x2B05D08Du, 0x48B9D585u, 0xDC049441u, 0xC8098F9Bu,
    0x7DEDE786u, 0xC39A3373u, 0x42410005u, 0x6A091751u, 0x0EF3C8A6u, 0x890072D6u, 0x28207682u, 0xA9A9F7BEu,
    0xBF32679Du, 0xD45B5B75u, 0xB353FD00u, 0xCBB0E358u, 0x830F220Au, 0x1F8FB214u, 0xD372CF08u, 0xCC3C4A13u,
    0x8CF63166u, 0x061C87BEu, 0x88C98F88u, 0x6062E397u, 0x47CF8E7Au, 0xB6C85283u, 0x3CC2ACFBu, 0x3FC06976u,
    0x4E8F0252u, 0x64D8314Du, 0xDA3870E3u, 0x1E665459u, 0xC10908F0u, 0x513021A5u, 0x6C5B68B7u, 0x822F8AA0u,
    0x3007CD3Eu, 0x74719EEFu, 0xDC872681u, 0x073340D4u, 0x7E432FD9u, 0x0C5EC241u, 0x8809286Cu, 0xF592D891u,
    0x08A930F6u, 0x957EF305u, 0xB7FBFFBDu, 0xC266E96Fu, 0x6FE4AC98u, 0xB173ECC0u, 0xBC60B42Au, 0x953498DAu,
    0xFBA1AE12u, 0x2D4BD736u, 0x0F25FAABu, 0xA4F3FCEBu, 0xE2969123u, 0x257F0C3Du, 0x9348AF49u, 0x361400BCu,
    0xE8816F4Au, 0x3814F200u, 0xA3F94043u, 0x9C7A54C2u, 0xBC704F57u, 0xDA41E7F9u, 0xC25AD33Au, 0x54F4A084u,
    0xB17F5505u, 0x59357CBEu, 0xEDBD15C8u, 0x7F97C5ABu, 0xBA5AC7B5u, 0xB6F6DEAFu, 0x3A479C3Au, 0x5302DA25u,
    0x653D7E6Au, 0x54268D49u, 0x51A477EAu, 0x5017D55Bu, 0xD7D25D88u, 0x44136C76u, 0x0404A8C8u, 0xB8E5A121u,
    0xB81A928Au, 0x60ED5869u, 0x97C55B96u, 0xEAEC991Bu, 0x29935913u, 0x01FDB7F1u, 0x088E8DFAu, 0x9AB6F6F5u,
    0x3B4CBF9Fu, 0x4A5DE3ABu, 0xE6051D35u, 0xA0E1D855u, 0xD36B4CF1u, 0xF544EDEBu, 0xB0E93524u, 0xBEBB8FBDu,
    0xA2D762CFu, 0x49C92F54u, 0x38B5F331u, 0x7128A454u, 0x48392905u, 0xA65B1DB8u, 0x851C97BDu, 0xD675CF2Fu,
};
static const unsigned int hy_cast_s7[256] = {
    0x85E04019u, 0x332BF567u, 0x662DBFFFu, 0xCFC65693u, 0x2A8D7F6Fu, 0xAB9BC912u, 0xDE6008A1u, 0x2028DA1Fu,
    0x0227BCE7u, 0x4D642916u, 0x18FAC300u, 0x50F18B82u, 0x2CB2CB11u, 0xB232E75Cu, 0x4B3695F2u, 0xB28707DEu,
    0xA05FBCF6u, 0xCD4181E9u, 0xE150210Cu, 0xE24EF1BDu, 0xB168C381u, 0xFDE4E789u, 0x5C79B0D8u, 0x1E8BFD43u,
    0x4D495001u, 0x38BE4341u, 0x913CEE1Du, 0x92A79C3Fu, 0x089766BEu, 0xBAEEADF4u, 0x1286BECFu, 0xB6EACB19u,
    0x2660C200u, 0x7565BDE4u, 0x64241F7Au, 0x8248DCA9u, 0xC3B3AD66u, 0x28136086u, 0x0BD8DFA8u, 0x356D1CF2u,
    0x107789BEu, 0xB3B2E9CEu, 0x0502AA8Fu, 0x0BC0351Eu, 0x166BF52Au, 0xEB12FF82u, 0xE3486911u, 0xD34D7516u,
    0x4E7B3AFFu, 0x5F43671Bu, 0x9CF6E037u, 0x4981AC83u, 0x334266CEu, 0x8C9341B7u, 0xD0D854C0u, 0xCB3A6C88u,
    0x47BC2829u, 0x4725BA37u, 0xA66AD22Bu, 0x7AD61F1Eu, 0x0C5CBAFAu, 0x4437F107u, 0xB6E79962u, 0x42D2D816u,
    0x0A961288u, 0xE1A5C06Eu, 0x13749E67u, 0x72FC081Au, 0xB1D139F7u, 0xF9583745u, 0xCF19DF58u, 0xBEC3F756u,
    0xC06EBA30u, 0x07211B24u, 0x45C28829u, 0xC95E317Fu, 0xBC8EC511u, 0x38BC46E9u, 0xC6E6FA14u, 0xBAE8584Au,
    0xAD4EBC46u, 0x468F508Bu, 0x7829435Fu, 0xF124183Bu, 0x821DBA9Fu, 0xAFF60FF4u, 0xEA2C4E6Du, 0x16E39264u,
    0x92544A8Bu, 0x009B4FC3u, 0xABA68CEDu, 0x9AC96F78u, 0x06A5B79Au, 0xB2856E6Eu, 0x1AEC3CA9u, 0xBE838688u,
    0x0E0804E9u, 0x55F1BE56u, 0xE7E5363Bu, 0xB3A1F25Du, 0xF7DEBB85u, 0x61FE033Cu, 0x16746233u, 0x3C034C28u,
    0xDA6D0C74u, 0x79AAC56Cu, 0x3CE4E1ADu, 0x51F0C802u, 0x98F8F35Au, 0x1626A49Fu, 0xEED82B29u, 0x1D382FE3u,
    0x0C4FB99Au, 0xBB325778u, 0x3EC6D97Bu, 0x6E77A6A9u, 0xCB658B5Cu, 0xD45230C7u, 0x2BD1408Bu, 0x60C03EB7u,
    0xB9068D78u, 0xA33754F4u, 0xF430C87Du, 0xC8A71302u, 0xB96D8C32u, 0xEBD4E7BEu, 0xBE8B9D2Du, 0x7979FB06u,
    0xE7225308u, 0x8B75CF77u, 0x11EF8DA4u, 0xE083C858u, 0x8D6B786Fu, 0x5A6317A6u, 0xFA5CF7A0u, 0x5DDA0033u,
    0xF28EBFB0u, 0xF5B9C310u, 0xA0EAC280u, 0x08B9767Au, 0xA3D9D2B0u, 0x79D34217u, 0x021A718Du, 0x9AC6336Au,
    0x2711FD60u, 0x438050E3u, 0x069908A8u, 0x3D7FEDC4u, 0x826D2BEFu, 0x4EEB8476u, 0x488DCF25u, 0x36C9D566u,
    0x28E74E41u, 0xC2610ACAu, 0x3D49A9CFu, 0xBAE3B9DFu, 0xB65F8DE6u, 0x92AEAF64u, 0x3AC7D5E6u, 0x9EA80509u,
    0xF22B017Du, 0xA4173F70u, 0xDD1E16C3u, 0x15E0D7F9u, 0x50B1B887u, 0x2B9F4FD5u, 0x625ABA82u, 0x6A017962u,
    0x2EC01B9Cu, 0x15488AA9u, 0xD716E740u, 0x40055A2Cu, 0x93D29A22u, 0xE32DBF9Au, 0x058745B9u, 0x3453DC1Eu,
    0xD699296Eu, 0x496CFF6Fu, 0x1C9F4986u, 0xDFE2ED07u, 0xB87242D1u, 0x19DE7EAEu, 0x053E561Au, 0x15AD6F8Cu,
    0x66626C1Cu, 0x7154C24Cu, 0xEA082B2Au, 0x93EB2939u, 0x17DCB0F0u, 0x58D4F2AEu, 0x9EA294FBu, 0x52CF564Cu,
    0x9883FE66u, 0x2EC40581u, 0x763953C3u, 0x01D6692Eu, 0xD3A0C108u, 0xA1E7160Eu, 0xE4F2DFA6u, 0x693ED285u,
    0x74904698u, 0x4C2B0EDDu, 0x4F757656u, 0x5D393378u, 0xA132234Fu, 0x3D321C5Du, 0xC3F5E194u, 0x4B269301u,
    0xC79F022Fu, 0x3C997E7Eu, 0x5E4F9504u, 0x3FFAFBBDu, 0x76F7AD0Eu, 0x296693F4u, 0x3D1FCE6Fu, 0xC61E45BEu,
    0xD3B5AB34u, 0xF72BF9B7u, 0x1B0434C0u, 0x4E72B567u, 0x5592A33Du, 0xB5229301u, 0xCFD2A87Fu, 0x60AEB767u,
    0x1814386Bu, 0x30BCC33Du, 0x38A0C07Du, 0xFD1606F2u, 0xC363519Bu, 0x589DD390u, 0x5479F8E6u, 0x1CB8D647u,
    0x97FD61A9u, 0xEA7759F4u, 0x2D57539Du, 0x569A58CFu, 0xE84E63ADu, 0x462E1B78u, 0x6580F87Eu, 0xF3817914u,
    0x91DA55F4u, 0x40A230F3u, 0xD1988F35u, 0xB6E318D2u, 0x3FFA50BCu, 0x3D40F021u, 0xC3C0BDAEu, 0x4958C24Cu,
    0x518F36B2u, 0x84B1D370u, 0x0FEDCE83u, 0x878DDADAu, 0xF2A279C7u, 0x94E01BE8u, 0x90716F4Bu, 0x954B8AA3u,
};
static const unsigned int hy_cast_s8[256] = {
    0xE216300Du, 0xBBDDFFFCu, 0xA7EBDABDu, 0x35648095u, 0x7789F8B7u, 0xE6C1121Bu, 0x0E241600u, 0x052CE8B5u,
    0x11A9CFB0u, 0xE5952F11u, 0xECE7990Au, 0x9386D174u, 0x2A42931Cu, 0x76E38111u, 0xB12DEF3Au, 0x37DDDDFCu,
    0xDE9ADEB1u, 0x0A0CC32Cu, 0xBE197029u, 0x84A00940u, 0xBB243A0Fu, 0xB4D137CFu, 0xB44E79F0u, 0x049EEDFDu,
    0x0B15A15Du, 0x480D3168u, 0x8BBBDE5Au, 0x669DED42u, 0xC7ECE831u, 0x3F8F95E7u, 0x72DF191Bu, 0x7580330Du,
    0x94074251u, 0x5C7DCDFAu, 0xABBE6D63u, 0xAA402164u, 0xB301D40Au, 0x02E7D1CAu, 0x53571DAEu, 0x7A3182A2u,
    0x12A8DDECu, 0xFDAA335Du, 0x176F43E8u, 0x71FB46D4u, 0x38129022u, 0xCE949AD4u, 0xB84769ADu, 0x965BD862u,
    0x82F3D055u, 0x66FB9767u, 0x15B80B4Eu, 0x1D5B47A0u, 0x4CFDE06Fu, 0xC28EC4B8u, 0x57E8726Eu, 0x647A78FCu,
    0x99865D44u, 0x608BD593u, 0x6C200E03u, 0x39DC5FF6u, 0x5D0B00A3u, 0xAE63AFF2u, 0x7E8BD632u, 0x70108C0Cu,
    0xBBD35049u, 0x2998DF04u, 0x980CF42Au, 0x9B6DF491u, 0x9E7EDD53u, 0x06918548u, 0x58CB7E07u, 0x3B74EF2Eu,
    0x522FFFB1u, 0xD24708CCu, 0x1C7E27CDu, 0xA4EB215Bu, 0x3CF1D2E2u, 0x19B47A38u, 0x424F7618u, 0x35856039u,
    0x9D17DEE7u, 0x27EB35E6u, 0xC9AFF67Bu, 0x36BAF5B8u, 0x09C467CDu, 0xC18910B1u, 0xE11DBF7Bu, 0x06CD1AF8u,
    0x7170C608u, 0x2D5E3354u, 0xD4DE495Au, 0x64C6D006u, 0xBCC0C62Cu, 0x3DD00DB3u, 0x708F8F34u, 0x77D51B42u,
    0x264F620Fu, 0x24B8D2BFu, 0x15C1B79Eu, 0x46A52564u, 0xF8D7E54Eu, 0x3E378160u, 0x7895CDA5u, 0x859C15A5u,
    0xE6459788u, 0xC37BC75Fu, 0xDB07BA0Cu, 0x0676A3ABu, 0x7F229B1Eu, 0x31842E7Bu, 0x24259FD7u, 0xF8BEF472u,
    0x835FFCB8u, 0x6DF4C1F2u, 0x96F5B195u, 0xFD0AF0FCu, 0xB0FE134Cu, 0xE2506D3Du, 0x4F9B12EAu, 0xF215F225u,
    0xA223736Fu, 0x9FB4C428u, 0x25D04979u, 0x34C713F8u, 0xC4618187u, 0xEA7A6E98u, 0x7CD16EFCu, 0x1436876Cu,
    0xF1544107u, 0xBEDEEE14u, 0x56E9AF27u, 0xA04AA441u, 0x3CF7C899u, 0x92ECBAE6u, 0xDD67016Du, 0x151682EBu,
    0xA842EEDFu, 0xFDBA60B4u, 0xF1907B75u, 0x20E3030Fu, 0x24D8C29Eu, 0xE139673Bu, 0xEFA63FB8u, 0x71873054u,
    0xB6F2CF3Bu, 0x9F326442u, 0xCB15A4CCu, 0xB01A4504u, 0xF1E47D8Du, 0x844A1BE5u, 0xBAE7DFDCu, 0x42CBDA70u,
    0xCD7DAE0Au, 0x57E85B7Au, 0xD53F5AF6u, 0x20CF4D8Cu, 0xCEA4D428u, 0x79D130A4u, 0x3486EBFBu, 0x33D3CDDCu,
    0x77853B53u, 0x37EFFCB5u, 0xC5068778u, 0xE580B3E6u, 0x4E68B8F4u, 0xC5C8B37Eu, 0x0D809EA2u, 0x398FEB7Cu,
    0x132A4F94u, 0x43B7950Eu, 0x2FEE7D1Cu, 0x223613BDu, 0xDD06CAA2u, 0x37DF932Bu, 0xC4248289u, 0xACF3EBC3u,
    0x5715F6B7u, 0xEF3478DDu, 0xF267616Fu, 0xC148CBE4u, 0x9052815Eu, 0x5E410FABu, 0xB48A2465u, 0x2EDA7FA4u,
    0xE87B40E4u, 0xE98EA084u, 0x5889E9E1u, 0xEFD390FCu, 0xDD07D35Bu, 0xDB485694u, 0x38D7E5B2u, 0x57720101u,
    0x730EDEBCu, 0x5B643113u, 0x94917E4Fu, 0x503C2FBAu, 0x646F1282u, 0x7523D24Au, 0xE0779695u, 0xF9C17A8Fu,
    0x7A5B2121u, 0xD187B896u, 0x29263A4Du, 0xBA510CDFu, 0x81F47C9Fu, 0xAD1163EDu, 0xEA7B5965u, 0x1A00726Eu,
    0x11403092u, 0x00DA6D77u, 0x4A0CDD61u, 0xAD1F4603u, 0x605BDFB0u, 0x9EEDC364u, 0x22EBE6A8u, 0xCEE7D28Au,
    0xA0E736A0u, 0x5564A6B9u, 0x10853209u, 0xC7EB8F37u, 0x2DE705CAu, 0x8951570Fu, 0xDF09822Bu, 0xBD691A6Cu,
    0xAA12E4F2u, 0x87451C0Fu, 0xE0F6A27Au, 0x3ADA4819u, 0x4CF1764Fu, 0x0D771C2Bu, 0x67CDB156u, 0x350D8384u,
    0x5938FA0Fu, 0x42399EF3u, 0x36997B07u, 0x0E84093Du, 0x4AA93E61u, 0x8360D87Bu, 0x1FA98B0Cu, 0x1149382Cu,
    0xE97625A5u, 0x0614D1B7u, 0x0E25244Bu, 0x0C768347u, 0x589E8D82u, 0x0D2059D1u, 0xA466BB1Eu, 0xF8DA0A82u,
    0x04F19130u, 0xBA6E4EC0u, 0x99265164u, 0x1EE7230Du, 0x50B2AD80u, 0xEAEE6801u, 0x8DB2A283u, 0xEA8BF59Eu,
};
static const unsigned int *const hy_cast_s[8] = {hy_cast_s1, hy_cast_s2, hy_cast_s3, hy_cast_s4, hy_cast_s5, hy_cast_s6, hy_cast_s7, hy_cast_s8};

/* T569：CAST-128（RFC 2144）——64 位分组、16 轮（密钥 ≤80 位时 12 轮）；
   密钥 5–16 字节，右侧补零到 16 字节；Km_i = K_i、Kr_i = K_{16+i}；
   第 1/4/7/10/13/16 轮用 1 型（Kmi + D），2/5/8/11/14 轮用 2 型（Kmi ^ D），3/6/9/12/15 轮用 3 型（Kmi - D）。 */
static unsigned int hy_cast_rotl(unsigned int x, unsigned int n) {
    n &= 31u;
    if (!n) return x;
    return (x << n) | (x >> (32u - n));
}
static void hy_cast_put(unsigned char *dst, int i, unsigned int v) {
    dst[i] = (unsigned char)((v >> 24) & 0xFFu);
    dst[i + 1] = (unsigned char)((v >> 16) & 0xFFu);
    dst[i + 2] = (unsigned char)((v >> 8) & 0xFFu);
    dst[i + 3] = (unsigned char)(v & 0xFFu);
}
static unsigned int hy_cast_wx(const unsigned char *b, int a, int c, int d, int e) {
    return ((unsigned int)b[a] << 24) | ((unsigned int)b[c] << 16)
         | ((unsigned int)b[d] << 8) | (unsigned int)b[e];
}
static void hy_cast_z(const unsigned char *x, unsigned char *z) {
    const unsigned int *const *s = hy_cast_s;
    hy_cast_put(z, 0, hy_cast_wx(x, 0, 1, 2, 3) ^ s[4][x[13]] ^ s[5][x[15]] ^ s[6][x[12]] ^ s[7][x[14]] ^ s[6][x[8]]);
    hy_cast_put(z, 4, hy_cast_wx(x, 8, 9, 10, 11) ^ s[4][z[0]] ^ s[5][z[2]] ^ s[6][z[1]] ^ s[7][z[3]] ^ s[7][x[10]]);
    hy_cast_put(z, 8, hy_cast_wx(x, 12, 13, 14, 15) ^ s[4][z[7]] ^ s[5][z[6]] ^ s[6][z[5]] ^ s[7][z[4]] ^ s[4][x[9]]);
    hy_cast_put(z, 12, hy_cast_wx(x, 4, 5, 6, 7) ^ s[4][z[10]] ^ s[5][z[9]] ^ s[6][z[11]] ^ s[7][z[8]] ^ s[5][x[11]]);
}
static void hy_cast_x(const unsigned char *x, const unsigned char *z, unsigned char *n) {
    const unsigned int *const *s = hy_cast_s;
    hy_cast_put(n, 0, hy_cast_wx(z, 8, 9, 10, 11) ^ s[4][z[5]] ^ s[5][z[7]] ^ s[6][z[4]] ^ s[7][z[6]] ^ s[6][z[0]]);
    hy_cast_put(n, 4, hy_cast_wx(z, 0, 1, 2, 3) ^ s[4][n[0]] ^ s[5][n[2]] ^ s[6][n[1]] ^ s[7][n[3]] ^ s[7][z[2]]);
    hy_cast_put(n, 8, hy_cast_wx(z, 4, 5, 6, 7) ^ s[4][n[7]] ^ s[5][n[6]] ^ s[6][n[5]] ^ s[7][n[4]] ^ s[4][z[1]]);
    hy_cast_put(n, 12, hy_cast_wx(z, 12, 13, 14, 15) ^ s[4][n[10]] ^ s[5][n[9]] ^ s[6][n[11]] ^ s[7][n[8]] ^ s[5][z[3]]);
    (void)x;
}
static void hy_cast_keys(const unsigned char *kb, unsigned int *k) {
    const unsigned int *const *s = hy_cast_s;
    unsigned char x[16], z[16], n[16];
    int half, p = 0;
    memcpy(x, kb, 16);
    for (half = 0; half < 2; half++) {
        hy_cast_z(x, z);
        k[p++] = s[4][z[8]] ^ s[5][z[9]] ^ s[6][z[7]] ^ s[7][z[6]] ^ s[4][z[2]];
        k[p++] = s[4][z[10]] ^ s[5][z[11]] ^ s[6][z[5]] ^ s[7][z[4]] ^ s[5][z[6]];
        k[p++] = s[4][z[12]] ^ s[5][z[13]] ^ s[6][z[3]] ^ s[7][z[2]] ^ s[6][z[9]];
        k[p++] = s[4][z[14]] ^ s[5][z[15]] ^ s[6][z[1]] ^ s[7][z[0]] ^ s[7][z[12]];
        hy_cast_x(x, z, n); memcpy(x, n, 16);
        k[p++] = s[4][x[3]] ^ s[5][x[2]] ^ s[6][x[12]] ^ s[7][x[13]] ^ s[4][x[8]];
        k[p++] = s[4][x[1]] ^ s[5][x[0]] ^ s[6][x[14]] ^ s[7][x[15]] ^ s[5][x[13]];
        k[p++] = s[4][x[7]] ^ s[5][x[6]] ^ s[6][x[8]] ^ s[7][x[9]] ^ s[6][x[3]];
        k[p++] = s[4][x[5]] ^ s[5][x[4]] ^ s[6][x[10]] ^ s[7][x[11]] ^ s[7][x[7]];
        hy_cast_z(x, z);
        k[p++] = s[4][z[3]] ^ s[5][z[2]] ^ s[6][z[12]] ^ s[7][z[13]] ^ s[4][z[9]];
        k[p++] = s[4][z[1]] ^ s[5][z[0]] ^ s[6][z[14]] ^ s[7][z[15]] ^ s[5][z[12]];
        k[p++] = s[4][z[7]] ^ s[5][z[6]] ^ s[6][z[8]] ^ s[7][z[9]] ^ s[6][z[2]];
        k[p++] = s[4][z[5]] ^ s[5][z[4]] ^ s[6][z[10]] ^ s[7][z[11]] ^ s[7][z[6]];
        hy_cast_x(x, z, n); memcpy(x, n, 16);
        k[p++] = s[4][x[8]] ^ s[5][x[9]] ^ s[6][x[7]] ^ s[7][x[6]] ^ s[4][x[3]];
        k[p++] = s[4][x[10]] ^ s[5][x[11]] ^ s[6][x[5]] ^ s[7][x[4]] ^ s[5][x[7]];
        k[p++] = s[4][x[12]] ^ s[5][x[13]] ^ s[6][x[3]] ^ s[7][x[2]] ^ s[6][x[8]];
        k[p++] = s[4][x[14]] ^ s[5][x[15]] ^ s[6][x[1]] ^ s[7][x[0]] ^ s[7][x[13]];
    }
}
static unsigned int hy_cast_round(int i, unsigned int r, unsigned int km, unsigned int kr) {
    const unsigned int *const *s = hy_cast_s;
    unsigned int t, v, ia, ib, ic, id;
    int kind = i % 3;
    if (kind == 1) v = km + r;
    else if (kind == 2) v = km ^ r;
    else v = km - r;
    t = hy_cast_rotl(v, kr);
    ia = (t >> 24) & 0xFFu; ib = (t >> 16) & 0xFFu; ic = (t >> 8) & 0xFFu; id = t & 0xFFu;
    if (kind == 1) return ((s[0][ia] ^ s[1][ib]) - s[2][ic]) + s[3][id];
    if (kind == 2) return ((s[0][ia] - s[1][ib]) + s[2][ic]) ^ s[3][id];
    return ((s[0][ia] + s[1][ib]) ^ s[2][ic]) - s[3][id];
}
static void hy_cast_block(const unsigned char *in, const unsigned int *k, int rounds, int dec, unsigned char *out) {
    unsigned int left = ((unsigned int)in[0] << 24) | ((unsigned int)in[1] << 16) | ((unsigned int)in[2] << 8) | in[3];
    unsigned int right = ((unsigned int)in[4] << 24) | ((unsigned int)in[5] << 16) | ((unsigned int)in[6] << 8) | in[7];
    int i, f;
    unsigned int tmp;
    if (dec) {
        for (i = rounds; i >= 1; i--) {
            f = (int)hy_cast_round(i, right, k[i - 1], k[15 + i]);
            tmp = left ^ (unsigned int)f;
            left = right; right = tmp;
        }
    } else {
        for (i = 1; i <= rounds; i++) {
            f = (int)hy_cast_round(i, right, k[i - 1], k[15 + i]);
            tmp = left ^ (unsigned int)f;
            left = right; right = tmp;
        }
    }
    out[0] = (unsigned char)((right >> 24) & 0xFFu); out[1] = (unsigned char)((right >> 16) & 0xFFu);
    out[2] = (unsigned char)((right >> 8) & 0xFFu); out[3] = (unsigned char)(right & 0xFFu);
    out[4] = (unsigned char)((left >> 24) & 0xFFu); out[5] = (unsigned char)((left >> 16) & 0xFFu);
    out[6] = (unsigned char)((left >> 8) & 0xFFu); out[7] = (unsigned char)(left & 0xFFu);
}
static HyVal hy_cast_run(HyVal dv, HyVal kv, const char *name, int dec) {
    unsigned char *data = NULL, *key = NULL;
    size_t dlen = 0, klen = 0, off;
    const char *what = dec ? "密文" : "明文";
    unsigned char full[16], out[8];
    unsigned int k[32];
    char *hex;
    int rounds;
    hy_des_parse_hex(dv, name, what, &data, &dlen);
    hy_des_parse_hex(kv, name, "密钥", &key, &klen);
    if (klen < 5 || klen > 16) {
        char msg[192];
        snprintf(msg, sizeof msg, "%s 的 密钥 长度 必须是 5 到 16 字节，实际是 %zu 字节", name, klen);
        hy_error(msg);
    }
    if (dlen % 8 != 0) {
        char msg[192];
        snprintf(msg, sizeof msg, "%s 的 %s 长度 必须是 8 字节的整数倍，实际是 %zu 字节", name, what, dlen);
        hy_error(msg);
    }
    memset(full, 0, 16);
    memcpy(full, key, klen);
    rounds = klen <= 10 ? 12 : 16;
    hy_cast_keys(full, k);
    hex = (char *)malloc(dlen * 2 + 1);
    if (!hex) hy_error("Cast 的 结果 超出内存");
    for (off = 0; off < dlen; off += 8) {
        hy_cast_block(data + off, k, rounds, dec, out);
        snprintf(hex + 2 * off, 17, "%02x%02x%02x%02x%02x%02x%02x%02x",
                 out[0], out[1], out[2], out[3], out[4], out[5], out[6], out[7]);
    }
    hex[dlen * 2] = 0;
    free(data);
    free(key);
    return hy_str_own(hex);
}
static HyVal hy_cast_enc(HyVal dv, HyVal kv) { return hy_cast_run(dv, kv, "Cast_加密", 0); }
static HyVal hy_cast_dec(HyVal dv, HyVal kv) { return hy_cast_run(dv, kv, "Cast_解密", 1); }

/* T575：CAST-256（RFC 2612）——128 位分组、32 位字；密钥 16/20/24/28/32 字节（右侧补零到 32 字节）；
   12 个四轮：前 6 个正向 Q、后 6 个反向 QBAR；f1/f2/f3 与 CAST-128 同一算式，S 盒复用 hy_cast_s1–s4；
   Kr 取 (A,C,E,G) 的低 5 位，Km 取 (H,F,D,B)；密钥表 Tm/Tr 由 Cm/Mm/Cr/Mr 递推，首次调用时生成。 */
static unsigned int hy_c256_tm[24][8], hy_c256_tr[24][8];
static int hy_c256_ready = 0;
static void hy_c256_init(void) {
    unsigned int cm = 0x5A827999u, mm = 0x6ED9EBA1u, cr = 19u, mr = 17u;
    int i, j;
    if (hy_c256_ready) return;
    for (i = 0; i < 24; i++) {
        for (j = 0; j < 8; j++) {
            hy_c256_tm[i][j] = cm; cm += mm;
            hy_c256_tr[i][j] = cr; cr = (cr + mr) % 32u;
        }
    }
    hy_c256_ready = 1;
}
static unsigned int hy_c256_f(int kind, unsigned int d, unsigned int km, unsigned int kr) {
    const unsigned int *const *s = hy_cast_s;
    unsigned int v, t, ia, ib, ic, id;
    if (kind == 1) v = km + d;
    else if (kind == 2) v = km ^ d;
    else v = km - d;
    t = hy_cast_rotl(v, kr);
    ia = (t >> 24) & 0xFFu; ib = (t >> 16) & 0xFFu; ic = (t >> 8) & 0xFFu; id = t & 0xFFu;
    if (kind == 1) return ((s[0][ia] ^ s[1][ib]) - s[2][ic]) + s[3][id];
    if (kind == 2) return ((s[0][ia] - s[1][ib]) + s[2][ic]) ^ s[3][id];
    return ((s[0][ia] + s[1][ib]) ^ s[2][ic]) - s[3][id];
}
static void hy_c256_w(unsigned int *k, int i) {
    const unsigned int *tm = hy_c256_tm[i];
    const unsigned int *tr = hy_c256_tr[i];
    k[6] ^= hy_c256_f(1, k[7], tm[0], tr[0]);
    k[5] ^= hy_c256_f(2, k[6], tm[1], tr[1]);
    k[4] ^= hy_c256_f(3, k[5], tm[2], tr[2]);
    k[3] ^= hy_c256_f(1, k[4], tm[3], tr[3]);
    k[2] ^= hy_c256_f(2, k[3], tm[4], tr[4]);
    k[1] ^= hy_c256_f(3, k[2], tm[5], tr[5]);
    k[0] ^= hy_c256_f(1, k[1], tm[6], tr[6]);
    k[7] ^= hy_c256_f(2, k[0], tm[7], tr[7]);
}
static unsigned int hy_c256_be(const unsigned char *b) {
    return ((unsigned int)b[0] << 24) | ((unsigned int)b[1] << 16) | ((unsigned int)b[2] << 8) | (unsigned int)b[3];
}
static void hy_c256_keys(const unsigned char *kb, int klen, unsigned int q[12][8]) {
    unsigned char full[32];
    unsigned int k[8];
    int i, r;
    memset(full, 0, 32);
    memcpy(full, kb, (size_t)klen);
    for (i = 0; i < 8; i++) k[i] = hy_c256_be(full + 4 * i);
    for (r = 0; r < 12; r++) {
        hy_c256_w(k, 2 * r);
        hy_c256_w(k, 2 * r + 1);
        q[r][0] = k[0] & 31u; q[r][1] = k[2] & 31u; q[r][2] = k[4] & 31u; q[r][3] = k[6] & 31u;
        q[r][4] = k[7]; q[r][5] = k[5]; q[r][6] = k[3]; q[r][7] = k[1];
    }
}
static void hy_c256_block(const unsigned char *in, int dec, const unsigned int q[12][8], unsigned char *out) {
    unsigned int a, b, c, d;
    int i, idx;
    const unsigned int *r;
    a = hy_c256_be(in); b = hy_c256_be(in + 4); c = hy_c256_be(in + 8); d = hy_c256_be(in + 12);
    for (i = 0; i < 12; i++) {
        idx = dec ? 11 - i : i;
        r = q[idx];
        if (i < 6) {
            c ^= hy_c256_f(1, d, r[4], r[0]);
            b ^= hy_c256_f(2, c, r[5], r[1]);
            a ^= hy_c256_f(3, b, r[6], r[2]);
            d ^= hy_c256_f(1, a, r[7], r[3]);
        } else {
            d ^= hy_c256_f(1, a, r[7], r[3]);
            a ^= hy_c256_f(3, b, r[6], r[2]);
            b ^= hy_c256_f(2, c, r[5], r[1]);
            c ^= hy_c256_f(1, d, r[4], r[0]);
        }
    }
    out[0] = (unsigned char)((a >> 24) & 0xFFu); out[1] = (unsigned char)((a >> 16) & 0xFFu);
    out[2] = (unsigned char)((a >> 8) & 0xFFu); out[3] = (unsigned char)(a & 0xFFu);
    out[4] = (unsigned char)((b >> 24) & 0xFFu); out[5] = (unsigned char)((b >> 16) & 0xFFu);
    out[6] = (unsigned char)((b >> 8) & 0xFFu); out[7] = (unsigned char)(b & 0xFFu);
    out[8] = (unsigned char)((c >> 24) & 0xFFu); out[9] = (unsigned char)((c >> 16) & 0xFFu);
    out[10] = (unsigned char)((c >> 8) & 0xFFu); out[11] = (unsigned char)(c & 0xFFu);
    out[12] = (unsigned char)((d >> 24) & 0xFFu); out[13] = (unsigned char)((d >> 16) & 0xFFu);
    out[14] = (unsigned char)((d >> 8) & 0xFFu); out[15] = (unsigned char)(d & 0xFFu);
}
static HyVal hy_cast256_run(HyVal dv, HyVal kv, const char *name, int dec) {
    unsigned char *data = NULL, *key = NULL;
    size_t dlen = 0, klen = 0, off;
    const char *what = dec ? "密文" : "明文";
    unsigned char out[16];
    unsigned int q[12][8];
    char *hex;
    hy_des_parse_hex(dv, name, what, &data, &dlen);
    hy_des_parse_hex(kv, name, "密钥", &key, &klen);
    if (klen != 16 && klen != 20 && klen != 24 && klen != 28 && klen != 32) {
        char msg[192];
        snprintf(msg, sizeof msg, "%s 的 密钥 长度 必须是 16、20、24、28 或 32 字节，实际是 %zu 字节", name, klen);
        hy_error(msg);
    }
    if (dlen % 16 != 0) {
        char msg[192];
        snprintf(msg, sizeof msg, "%s 的 %s 长度 必须是 16 字节的整数倍，实际是 %zu 字节", name, what, dlen);
        hy_error(msg);
    }
    hy_c256_init();
    hy_c256_keys(key, (int)klen, q);
    hex = (char *)malloc(dlen * 2 + 1);
    if (!hex) hy_error("Cast256 的 结果 超出内存");
    for (off = 0; off < dlen; off += 16) {
        hy_c256_block(data + off, dec, q, out);
        snprintf(hex + 2 * off, 33, "%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x",
                 out[0], out[1], out[2], out[3], out[4], out[5], out[6], out[7],
                 out[8], out[9], out[10], out[11], out[12], out[13], out[14], out[15]);
    }
    hex[dlen * 2] = 0;
    free(data);
    free(key);
    return hy_str_own(hex);
}
static HyVal hy_cast256_enc(HyVal dv, HyVal kv) { return hy_cast256_run(dv, kv, "Cast256_加密", 0); }
static HyVal hy_cast256_dec(HyVal dv, HyVal kv) { return hy_cast256_run(dv, kv, "Cast256_解密", 1); }

/* T578：MISTY1（RFC 2994，64 位分组、128 位密钥）—— ECB 与 CBC，均按 8 字节分组、无填充。
   数据扰乱部 8 轮：偶数轮前插 FL(D0,2r)、FL(D1,2r+1)，每轮 D1 ^= FO(D0,2r)、D0 ^= FO(D1,2r+1)；
   收尾再 FL(D0,8)、FL(D1,9)。S7 为 7 位 128 项、S9 为 9 位 512 项，数值逐项取自 RFC 2994 第 2.3 节。 */
static const unsigned short hy_misty_s7[128] = {
    0x01b, 0x032, 0x033, 0x05a, 0x03b, 0x010, 0x017, 0x054, 0x05b, 0x01a, 0x072, 0x073, 0x06b, 0x02c, 0x066, 0x049,
    0x01f, 0x024, 0x013, 0x06c, 0x037, 0x02e, 0x03f, 0x04a, 0x05d, 0x00f, 0x040, 0x056, 0x025, 0x051, 0x01c, 0x004,
    0x00b, 0x046, 0x020, 0x00d, 0x07b, 0x035, 0x044, 0x042, 0x02b, 0x01e, 0x041, 0x014, 0x04b, 0x079, 0x015, 0x06f,
    0x00e, 0x055, 0x009, 0x036, 0x074, 0x00c, 0x067, 0x053, 0x028, 0x00a, 0x07e, 0x038, 0x002, 0x007, 0x060, 0x029,
    0x019, 0x012, 0x065, 0x02f, 0x030, 0x039, 0x008, 0x068, 0x05f, 0x078, 0x02a, 0x04c, 0x064, 0x045, 0x075, 0x03d,
    0x059, 0x048, 0x003, 0x057, 0x07c, 0x04f, 0x062, 0x03c, 0x01d, 0x021, 0x05e, 0x027, 0x06a, 0x070, 0x04d, 0x03a,
    0x001, 0x06d, 0x06e, 0x063, 0x018, 0x077, 0x023, 0x005, 0x026, 0x076, 0x000, 0x031, 0x02d, 0x07a, 0x07f, 0x061,
    0x050, 0x022, 0x011, 0x006, 0x047, 0x016, 0x052, 0x04e, 0x071, 0x03e, 0x069, 0x043, 0x034, 0x05c, 0x058, 0x07d,
};
static const unsigned short hy_misty_s9[512] = {
    0x1c3, 0x0cb, 0x153, 0x19f, 0x1e3, 0x0e9, 0x0fb, 0x035, 0x181, 0x0b9, 0x117, 0x1eb, 0x133, 0x009, 0x02d, 0x0d3,
    0x0c7, 0x14a, 0x037, 0x07e, 0x0eb, 0x164, 0x193, 0x1d8, 0x0a3, 0x11e, 0x055, 0x02c, 0x01d, 0x1a2, 0x163, 0x118,
    0x14b, 0x152, 0x1d2, 0x00f, 0x02b, 0x030, 0x13a, 0x0e5, 0x111, 0x138, 0x18e, 0x063, 0x0e3, 0x0c8, 0x1f4, 0x01b,
    0x001, 0x09d, 0x0f8, 0x1a0, 0x16d, 0x1f3, 0x01c, 0x146, 0x07d, 0x0d1, 0x082, 0x1ea, 0x183, 0x12d, 0x0f4, 0x19e,
    0x1d3, 0x0dd, 0x1e2, 0x128, 0x1e0, 0x0ec, 0x059, 0x091, 0x011, 0x12f, 0x026, 0x0dc, 0x0b0, 0x18c, 0x10f, 0x1f7,
    0x0e7, 0x16c, 0x0b6, 0x0f9, 0x0d8, 0x151, 0x101, 0x14c, 0x103, 0x0b8, 0x154, 0x12b, 0x1ae, 0x017, 0x071, 0x00c,
    0x047, 0x058, 0x07f, 0x1a4, 0x134, 0x129, 0x084, 0x15d, 0x19d, 0x1b2, 0x1a3, 0x048, 0x07c, 0x051, 0x1ca, 0x023,
    0x13d, 0x1a7, 0x165, 0x03b, 0x042, 0x0da, 0x192, 0x0ce, 0x0c1, 0x06b, 0x09f, 0x1f1, 0x12c, 0x184, 0x0fa, 0x196,
    0x1e1, 0x169, 0x17d, 0x031, 0x180, 0x10a, 0x094, 0x1da, 0x186, 0x13e, 0x11c, 0x060, 0x175, 0x1cf, 0x067, 0x119,
    0x065, 0x068, 0x099, 0x150, 0x008, 0x007, 0x17c, 0x0b7, 0x024, 0x019, 0x0de, 0x127, 0x0db, 0x0e4, 0x1a9, 0x052,
    0x109, 0x090, 0x19c, 0x1c1, 0x028, 0x1b3, 0x135, 0x16a, 0x176, 0x0df, 0x1e5, 0x188, 0x0c5, 0x16e, 0x1de, 0x1b1,
    0x0c3, 0x1df, 0x036, 0x0ee, 0x1ee, 0x0f0, 0x093, 0x049, 0x09a, 0x1b6, 0x069, 0x081, 0x125, 0x00b, 0x05e, 0x0b4,
    0x149, 0x1c7, 0x174, 0x03e, 0x13b, 0x1b7, 0x08e, 0x1c6, 0x0ae, 0x010, 0x095, 0x1ef, 0x04e, 0x0f2, 0x1fd, 0x085,
    0x0fd, 0x0f6, 0x0a0, 0x16f, 0x083, 0x08a, 0x156, 0x09b, 0x13c, 0x107, 0x167, 0x098, 0x1d0, 0x1e9, 0x003, 0x1fe,
    0x0bd, 0x122, 0x089, 0x0d2, 0x18f, 0x012, 0x033, 0x06a, 0x142, 0x0ed, 0x170, 0x11b, 0x0e2, 0x14f, 0x158, 0x131,
    0x147, 0x05d, 0x113, 0x1cd, 0x079, 0x161, 0x1a5, 0x179, 0x09e, 0x1b4, 0x0cc, 0x022, 0x132, 0x01a, 0x0e8, 0x004,
    0x187, 0x1ed, 0x197, 0x039, 0x1bf, 0x1d7, 0x027, 0x18b, 0x0c6, 0x09c, 0x0d0, 0x14e, 0x06c, 0x034, 0x1f2, 0x06e,
    0x0ca, 0x025, 0x0ba, 0x191, 0x0fe, 0x013, 0x106, 0x02f, 0x1ad, 0x172, 0x1db, 0x0c0, 0x10b, 0x1d6, 0x0f5, 0x1ec,
    0x10d, 0x076, 0x114, 0x1ab, 0x075, 0x10c, 0x1e4, 0x159, 0x054, 0x11f, 0x04b, 0x0c4, 0x1be, 0x0f7, 0x029, 0x0a4,
    0x00e, 0x1f0, 0x077, 0x04d, 0x17a, 0x086, 0x08b, 0x0b3, 0x171, 0x0bf, 0x10e, 0x104, 0x097, 0x15b, 0x160, 0x168,
    0x0d7, 0x0bb, 0x066, 0x1ce, 0x0fc, 0x092, 0x1c5, 0x06f, 0x016, 0x04a, 0x0a1, 0x139, 0x0af, 0x0f1, 0x190, 0x00a,
    0x1aa, 0x143, 0x17b, 0x056, 0x18d, 0x166, 0x0d4, 0x1fb, 0x14d, 0x194, 0x19a, 0x087, 0x1f8, 0x123, 0x0a7, 0x1b8,
    0x141, 0x03c, 0x1f9, 0x140, 0x02a, 0x155, 0x11a, 0x1a1, 0x198, 0x0d5, 0x126, 0x1af, 0x061, 0x12e, 0x157, 0x1dc,
    0x072, 0x18a, 0x0aa, 0x096, 0x115, 0x0ef, 0x045, 0x07b, 0x08d, 0x145, 0x053, 0x05f, 0x178, 0x0b2, 0x02e, 0x020,
    0x1d5, 0x03f, 0x1c9, 0x1e7, 0x1ac, 0x044, 0x038, 0x014, 0x0b1, 0x16b, 0x0ab, 0x0b5, 0x05a, 0x182, 0x1c8, 0x1d4,
    0x018, 0x177, 0x064, 0x0cf, 0x06d, 0x100, 0x199, 0x130, 0x15a, 0x005, 0x120, 0x1bb, 0x1bd, 0x0e0, 0x04f, 0x0d6,
    0x13f, 0x1c4, 0x12a, 0x015, 0x006, 0x0ff, 0x19b, 0x0a6, 0x043, 0x088, 0x050, 0x15f, 0x1e8, 0x121, 0x073, 0x17e,
    0x0bc, 0x0c2, 0x0c9, 0x173, 0x189, 0x1f5, 0x074, 0x1cc, 0x1e6, 0x1a8, 0x195, 0x01f, 0x041, 0x00d, 0x1ba, 0x032,
    0x03d, 0x1d1, 0x080, 0x0a8, 0x057, 0x1b9, 0x162, 0x148, 0x0d9, 0x105, 0x062, 0x07a, 0x021, 0x1ff, 0x112, 0x108,
    0x1c0, 0x0a9, 0x11d, 0x1b0, 0x1a6, 0x0cd, 0x0f3, 0x05c, 0x102, 0x05b, 0x1d9, 0x144, 0x1f6, 0x0ad, 0x0a5, 0x03a,
    0x1cb, 0x136, 0x17f, 0x046, 0x0e1, 0x01e, 0x1dd, 0x0e6, 0x137, 0x1fa, 0x185, 0x08c, 0x08f, 0x040, 0x1b5, 0x0be,
    0x078, 0x000, 0x0ac, 0x110, 0x15e, 0x124, 0x002, 0x1bc, 0x0a2, 0x0ea, 0x070, 0x1fc, 0x116, 0x15c, 0x04c, 0x1c2,
};

static unsigned int hy_misty_fi(unsigned int x, unsigned int k) {
    unsigned int d9 = x >> 7, d7 = x & 0x7fu;
    d9 = (unsigned int)hy_misty_s9[d9] ^ d7;
    d7 = (unsigned int)hy_misty_s7[d7] ^ d9;
    d7 &= 0x7fu;
    d7 ^= k >> 9;
    d9 ^= k & 0x1ffu;
    d9 = (unsigned int)hy_misty_s9[d9] ^ d7;
    return ((d7 << 9) | d9) & 0xffffu;
}

static unsigned int hy_misty_fo(unsigned int x, const unsigned short *ek, int k) {
    unsigned int t0 = x >> 16, t1 = x & 0xffffu;
    t0 ^= ek[k];
    t0 = hy_misty_fi(t0, ek[(k + 5) % 8 + 8]);
    t0 ^= t1;
    t1 ^= ek[(k + 2) % 8];
    t1 = hy_misty_fi(t1, ek[(k + 1) % 8 + 8]);
    t1 ^= t0;
    t0 ^= ek[(k + 7) % 8];
    t0 = hy_misty_fi(t0, ek[(k + 3) % 8 + 8]);
    t0 ^= t1;
    t1 ^= ek[(k + 4) % 8];
    return ((t1 << 16) | t0) & 0xffffffffu;
}

static unsigned int hy_misty_fl(unsigned int x, const unsigned short *ek, int k) {
    unsigned int d0 = x >> 16, d1 = x & 0xffffu;
    int h;
    if (k % 2 == 0) {
        h = k / 2;
        d1 ^= d0 & ek[h];
        d0 ^= d1 | ek[(h + 6) % 8 + 8];
    } else {
        h = (k - 1) / 2;
        d1 ^= d0 & ek[(h + 2) % 8 + 8];
        d0 ^= d1 | ek[(h + 4) % 8];
    }
    return ((d0 << 16) | d1) & 0xffffffffu;
}

static unsigned int hy_misty_flinv(unsigned int x, const unsigned short *ek, int k) {
    unsigned int d0 = x >> 16, d1 = x & 0xffffu;
    int h;
    if (k % 2 == 0) {
        h = k / 2;
        d0 ^= d1 | ek[(h + 6) % 8 + 8];
        d1 ^= d0 & ek[h];
    } else {
        h = (k - 1) / 2;
        d0 ^= d1 | ek[(h + 4) % 8];
        d1 ^= d0 & ek[(h + 2) % 8 + 8];
    }
    return ((d0 << 16) | d1) & 0xffffffffu;
}

static void hy_misty_keys(const unsigned char *kb, unsigned short *ek) {
    unsigned int v;
    int i;
    for (i = 0; i < 8; i++) ek[i] = (unsigned short)((kb[2 * i] << 8) | kb[2 * i + 1]);
    for (i = 0; i < 8; i++) {
        v = hy_misty_fi(ek[i], ek[(i + 1) % 8]);
        ek[i + 8] = (unsigned short)v;
        ek[i + 16] = (unsigned short)(v & 0x1ffu);
        ek[i + 24] = (unsigned short)(v >> 9);
    }
}

static void hy_misty_block(const unsigned char *b, const unsigned short *ek, int dec, unsigned char *out) {
    unsigned int d0, d1;
    d0 = ((unsigned int)b[0] << 24) | ((unsigned int)b[1] << 16) | ((unsigned int)b[2] << 8) | (unsigned int)b[3];
    d1 = ((unsigned int)b[4] << 24) | ((unsigned int)b[5] << 16) | ((unsigned int)b[6] << 8) | (unsigned int)b[7];
    if (!dec) {
        int r;
        for (r = 0; r < 8; r += 2) {
            d0 = hy_misty_fl(d0, ek, r);
            d1 = hy_misty_fl(d1, ek, r + 1);
            d1 ^= hy_misty_fo(d0, ek, r);
            d0 ^= hy_misty_fo(d1, ek, r + 1);
        }
        d0 = hy_misty_fl(d0, ek, 8);
        d1 = hy_misty_fl(d1, ek, 9);
        out[0] = (unsigned char)(d1 >> 24); out[1] = (unsigned char)(d1 >> 16);
        out[2] = (unsigned char)(d1 >> 8); out[3] = (unsigned char)d1;
        out[4] = (unsigned char)(d0 >> 24); out[5] = (unsigned char)(d0 >> 16);
        out[6] = (unsigned char)(d0 >> 8); out[7] = (unsigned char)d0;
    } else {
        unsigned int t0, t1;
        int r;
        /* C = (D1<<32)|D0：密文前 4 字节是 D1、后 4 字节是 D0（与加密输出顺序相反） */
        t1 = d0;
        t0 = d1;
        d0 = hy_misty_flinv(t0, ek, 8);
        d1 = hy_misty_flinv(t1, ek, 9);
        for (r = 6; r >= 0; r -= 2) {
            d0 ^= hy_misty_fo(d1, ek, r + 1);
            d1 ^= hy_misty_fo(d0, ek, r);
            d0 = hy_misty_flinv(d0, ek, r);
            d1 = hy_misty_flinv(d1, ek, r + 1);
        }
        out[0] = (unsigned char)(d0 >> 24); out[1] = (unsigned char)(d0 >> 16);
        out[2] = (unsigned char)(d0 >> 8); out[3] = (unsigned char)d0;
        out[4] = (unsigned char)(d1 >> 24); out[5] = (unsigned char)(d1 >> 16);
        out[6] = (unsigned char)(d1 >> 8); out[7] = (unsigned char)d1;
    }
}

static void hy_misty_hex8(char *dst, const unsigned char *b) {
    snprintf(dst, 17, "%02x%02x%02x%02x%02x%02x%02x%02x", b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]);
}

static HyVal hy_misty_run(HyVal dv, HyVal kv, const char *name, int dec) {
    unsigned char *data = NULL, *key = NULL;
    size_t dlen = 0, klen = 0, off;
    const char *what = dec ? "密文" : "明文";
    unsigned short ek[32];
    unsigned char out[8];
    char *hex, msg[192];
    hy_des_parse_hex(dv, name, what, &data, &dlen);
    hy_des_parse_hex(kv, name, "密钥", &key, &klen);
    if (klen != 16) {
        snprintf(msg, sizeof msg, "%s 的 密钥 长度 必须是 16 字节，实际是 %zu 字节", name, klen);
        hy_error(msg);
    }
    if (dlen % 8 != 0) {
        snprintf(msg, sizeof msg, "%s 的 %s 长度 必须是 8 字节的整数倍，实际是 %zu 字节", name, what, dlen);
        hy_error(msg);
    }
    hy_misty_keys(key, ek);
    hex = (char *)malloc(dlen * 2 + 1);
    if (!hex) hy_error("Misty1 的 结果 超出内存");
    for (off = 0; off < dlen; off += 8) {
        hy_misty_block(data + off, ek, dec, out);
        hy_misty_hex8(hex + 2 * off, out);
    }
    hex[dlen * 2] = 0;
    free(data);
    free(key);
    return hy_str_own(hex);
}

static HyVal hy_misty_cbc_run(HyVal dv, HyVal kv, HyVal ivv, const char *name, int dec) {
    unsigned char *data = NULL, *key = NULL, *iv = NULL;
    size_t dlen = 0, klen = 0, ilen = 0, off;
    const char *what = dec ? "密文" : "明文";
    unsigned short ek[32];
    unsigned char t[8], out[8], prev[8];
    char *hex, msg[192];
    int i;
    hy_des_parse_hex(dv, name, what, &data, &dlen);
    hy_des_parse_hex(kv, name, "密钥", &key, &klen);
    hy_des_parse_hex(ivv, name, "初始向量", &iv, &ilen);
    if (klen != 16) {
        snprintf(msg, sizeof msg, "%s 的 密钥 长度 必须是 16 字节，实际是 %zu 字节", name, klen);
        hy_error(msg);
    }
    if (ilen != 8) {
        snprintf(msg, sizeof msg, "%s 的 初始向量 长度 必须是 8 字节，实际是 %zu 字节", name, ilen);
        hy_error(msg);
    }
    if (dlen % 8 != 0) {
        snprintf(msg, sizeof msg, "%s 的 %s 长度 必须是 8 字节的整数倍，实际是 %zu 字节", name, what, dlen);
        hy_error(msg);
    }
    hy_misty_keys(key, ek);
    for (i = 0; i < 8; i++) prev[i] = iv[i];
    hex = (char *)malloc(dlen * 2 + 1);
    if (!hex) hy_error("Misty1 的 结果 超出内存");
    for (off = 0; off < dlen; off += 8) {
        if (!dec) {
            for (i = 0; i < 8; i++) t[i] = (unsigned char)(data[off + i] ^ prev[i]);
            hy_misty_block(t, ek, 0, out);
            for (i = 0; i < 8; i++) prev[i] = out[i];
            hy_misty_hex8(hex + 2 * off, out);
        } else {
            hy_misty_block(data + off, ek, 1, t);
            for (i = 0; i < 8; i++) out[i] = (unsigned char)(t[i] ^ prev[i]);
            for (i = 0; i < 8; i++) prev[i] = data[off + i];
            hy_misty_hex8(hex + 2 * off, out);
        }
    }
    hex[dlen * 2] = 0;
    free(data);
    free(key);
    free(iv);
    return hy_str_own(hex);
}

static HyVal hy_misty1_enc(HyVal dv, HyVal kv) { return hy_misty_run(dv, kv, "Misty1_加密", 0); }
static HyVal hy_misty1_dec(HyVal dv, HyVal kv) { return hy_misty_run(dv, kv, "Misty1_解密", 1); }
static HyVal hy_misty1_cbc_enc(HyVal dv, HyVal kv, HyVal ivv) { return hy_misty_cbc_run(dv, kv, ivv, "Misty1_CBC加密", 0); }
static HyVal hy_misty1_cbc_dec(HyVal dv, HyVal kv, HyVal ivv) { return hy_misty_cbc_run(dv, kv, ivv, "Misty1_CBC解密", 1); }

static const unsigned char hy_rc2_pi[256] = {
    0xd9, 0x78, 0xf9, 0xc4, 0x19, 0xdd, 0xb5, 0xed, 0x28, 0xe9, 0xfd, 0x79, 0x4a, 0xa0, 0xd8, 0x9d,
    0xc6, 0x7e, 0x37, 0x83, 0x2b, 0x76, 0x53, 0x8e, 0x62, 0x4c, 0x64, 0x88, 0x44, 0x8b, 0xfb, 0xa2,
    0x17, 0x9a, 0x59, 0xf5, 0x87, 0xb3, 0x4f, 0x13, 0x61, 0x45, 0x6d, 0x8d, 0x09, 0x81, 0x7d, 0x32,
    0xbd, 0x8f, 0x40, 0xeb, 0x86, 0xb7, 0x7b, 0x0b, 0xf0, 0x95, 0x21, 0x22, 0x5c, 0x6b, 0x4e, 0x82,
    0x54, 0xd6, 0x65, 0x93, 0xce, 0x60, 0xb2, 0x1c, 0x73, 0x56, 0xc0, 0x14, 0xa7, 0x8c, 0xf1, 0xdc,
    0x12, 0x75, 0xca, 0x1f, 0x3b, 0xbe, 0xe4, 0xd1, 0x42, 0x3d, 0xd4, 0x30, 0xa3, 0x3c, 0xb6, 0x26,
    0x6f, 0xbf, 0x0e, 0xda, 0x46, 0x69, 0x07, 0x57, 0x27, 0xf2, 0x1d, 0x9b, 0xbc, 0x94, 0x43, 0x03,
    0xf8, 0x11, 0xc7, 0xf6, 0x90, 0xef, 0x3e, 0xe7, 0x06, 0xc3, 0xd5, 0x2f, 0xc8, 0x66, 0x1e, 0xd7,
    0x08, 0xe8, 0xea, 0xde, 0x80, 0x52, 0xee, 0xf7, 0x84, 0xaa, 0x72, 0xac, 0x35, 0x4d, 0x6a, 0x2a,
    0x96, 0x1a, 0xd2, 0x71, 0x5a, 0x15, 0x49, 0x74, 0x4b, 0x9f, 0xd0, 0x5e, 0x04, 0x18, 0xa4, 0xec,
    0xc2, 0xe0, 0x41, 0x6e, 0x0f, 0x51, 0xcb, 0xcc, 0x24, 0x91, 0xaf, 0x50, 0xa1, 0xf4, 0x70, 0x39,
    0x99, 0x7c, 0x3a, 0x85, 0x23, 0xb8, 0xb4, 0x7a, 0xfc, 0x02, 0x36, 0x5b, 0x25, 0x55, 0x97, 0x31,
    0x2d, 0x5d, 0xfa, 0x98, 0xe3, 0x8a, 0x92, 0xae, 0x05, 0xdf, 0x29, 0x10, 0x67, 0x6c, 0xba, 0xc9,
    0xd3, 0x00, 0xe6, 0xcf, 0xe1, 0x9e, 0xa8, 0x2c, 0x63, 0x16, 0x01, 0x3f, 0x58, 0xe2, 0x89, 0xa9,
    0x0d, 0x38, 0x34, 0x1b, 0xab, 0x33, 0xff, 0xb0, 0xbb, 0x48, 0x0c, 0x5f, 0xb9, 0xb1, 0xcd, 0x2e,
    0xc5, 0xf3, 0xdb, 0x47, 0xe5, 0xa5, 0x9c, 0x77, 0x0a, 0xa6, 0x20, 0x68, 0xfe, 0x7f, 0xc1, 0xad
};

static unsigned int hy_rc2_rotl(unsigned int x, unsigned int n) {
    n %= 16;
    return n ? (((x << n) | (x >> (16 - n))) & 0xFFFFu) : (x & 0xFFFFu);
}

static unsigned int hy_rc2_rotr(unsigned int x, unsigned int n) {
    n %= 16;
    return n ? (((x >> n) | (x << (16 - n))) & 0xFFFFu) : (x & 0xFFFFu);
}

static void hy_rc2_expand(const unsigned char *key, size_t klen, long long t1, unsigned int *K) {
    unsigned char L[128];
    size_t i;
    long long t8 = (t1 + 7) / 8;
    unsigned int tm = (1u << (unsigned int)(8 + t1 - 8 * t8)) - 1u;
    memset(L, 0, sizeof L);
    memcpy(L, key, klen);
    for (i = klen; i < 128; i++) L[i] = hy_rc2_pi[(L[i - 1] + L[i - klen]) & 0xFFu];
    L[128 - (size_t)t8] = hy_rc2_pi[L[128 - (size_t)t8] & tm];
    for (i = 127 - (size_t)t8; ; i--) {
        L[i] = hy_rc2_pi[L[i + 1] ^ L[i + (size_t)t8]];
        if (i == 0) break;
    }
    for (i = 0; i < 64; i++) K[i] = (unsigned int)L[2 * i] + 256u * (unsigned int)L[2 * i + 1];
}

static void hy_rc2_block(const unsigned int *K, unsigned int *R, int dec) {
    static const unsigned int S[4] = {1u, 2u, 3u, 5u};
    int i, rnd, p1, p2, p3, j = dec ? 63 : 0;
    unsigned int x;
    for (rnd = 0; rnd < 16; rnd++) {
        if (dec) {
            for (i = 3; i >= 0; i--) {
                p1 = (i + 3) & 3; p2 = (i + 2) & 3; p3 = (i + 1) & 3;
                x = hy_rc2_rotr(R[i], S[i]);
                R[i] = (x - K[j] - (R[p1] & R[p2]) - ((~R[p1]) & R[p3])) & 0xFFFFu;
                j--;
            }
        } else {
            for (i = 0; i < 4; i++) {
                p1 = (i + 3) & 3; p2 = (i + 2) & 3; p3 = (i + 1) & 3;
                x = (R[i] + K[j] + (R[p1] & R[p2]) + ((~R[p1]) & R[p3])) & 0xFFFFu;
                R[i] = hy_rc2_rotl(x, S[i]);
                j++;
            }
        }
        if (rnd == 4 || rnd == 10) {
            if (dec) {
                for (i = 3; i >= 0; i--) R[i] = (R[i] - K[R[(i + 3) & 3] & 63u]) & 0xFFFFu;
            } else {
                for (i = 0; i < 4; i++) R[i] = (R[i] + K[R[(i + 3) & 3] & 63u]) & 0xFFFFu;
            }
        }
    }
}

static HyVal hy_rc2_run(HyVal dv, HyVal kv, HyVal bv, const char *name, int dec) {
    unsigned char *data = NULL, *key = NULL;
    size_t dlen = 0, klen = 0, off;
    const char *what = dec ? "密文" : "明文";
    long long t1;
    unsigned int K[64], R[4];
    char *hex, msg[192], what2[160];
    hy_des_parse_hex(dv, name, what, &data, &dlen);
    hy_des_parse_hex(kv, name, "密钥", &key, &klen);
    snprintf(what2, sizeof what2, "%s 的 有效位数", name);
    t1 = (long long)hy_need_int(bv, what2);
    if (klen > 128) {
        snprintf(msg, sizeof msg, "%s 的 密钥 长度 必须是 1 到 128 字节，实际是 %zu 字节", name, klen);
        hy_error(msg);
    }
    if (t1 < 1 || t1 > 1024) {
        snprintf(msg, sizeof msg, "%s 的 有效位数 必须是 1 到 1024，实际是 %lld", name, t1);
        hy_error(msg);
    }
    if (dlen % 8 != 0) {
        snprintf(msg, sizeof msg, "%s 的 %s 长度 必须是 8 字节的整数倍，实际是 %zu 字节", name, what, dlen);
        hy_error(msg);
    }
    hy_rc2_expand(key, klen, t1, K);
    hex = (char *)malloc(dlen * 2 + 1);
    if (!hex) hy_error("Rc2 的 结果 超出内存");
    for (off = 0; off < dlen; off += 8) {
        R[0] = (unsigned int)data[off] + 256u * (unsigned int)data[off + 1];
        R[1] = (unsigned int)data[off + 2] + 256u * (unsigned int)data[off + 3];
        R[2] = (unsigned int)data[off + 4] + 256u * (unsigned int)data[off + 5];
        R[3] = (unsigned int)data[off + 6] + 256u * (unsigned int)data[off + 7];
        hy_rc2_block(K, R, dec);
        for (int q = 0; q < 4; q++) {
            snprintf(hex + 2 * off + 4 * q, 5, "%02x%02x", R[q] & 0xFFu, (R[q] >> 8) & 0xFFu);
        }
    }
    hex[dlen * 2] = 0;
    free(data);
    free(key);
    return hy_str_own(hex);
}

static HyVal hy_rc2_enc(HyVal dv, HyVal kv, HyVal bv) { return hy_rc2_run(dv, kv, bv, "Rc2_加密", 0); }
static HyVal hy_rc2_dec(HyVal dv, HyVal kv, HyVal bv) { return hy_rc2_run(dv, kv, bv, "Rc2_解密", 1); }


static const unsigned char hy_kuz_pi[256] = {
    252, 238, 221, 17, 207, 110, 49, 22, 251, 196, 250, 218, 35, 197, 4, 77,
    233, 119, 240, 219, 147, 46, 153, 186, 23, 54, 241, 187, 20, 205, 95, 193,
    249, 24, 101, 90, 226, 92, 239, 33, 129, 28, 60, 66, 139, 1, 142, 79,
    5, 132, 2, 174, 227, 106, 143, 160, 6, 11, 237, 152, 127, 212, 211, 31,
    235, 52, 44, 81, 234, 200, 72, 171, 242, 42, 104, 162, 253, 58, 206, 204,
    181, 112, 14, 86, 8, 12, 118, 18, 191, 114, 19, 71, 156, 183, 93, 135,
    21, 161, 150, 41, 16, 123, 154, 199, 243, 145, 120, 111, 157, 158, 178, 177,
    50, 117, 25, 61, 255, 53, 138, 126, 109, 84, 198, 128, 195, 189, 13, 87,
    223, 245, 36, 169, 62, 168, 67, 201, 215, 121, 214, 246, 124, 34, 185, 3,
    224, 15, 236, 222, 122, 148, 176, 188, 220, 232, 40, 80, 78, 51, 10, 74,
    167, 151, 96, 115, 30, 0, 98, 68, 26, 184, 56, 130, 100, 159, 38, 65,
    173, 69, 70, 146, 39, 94, 85, 47, 140, 163, 165, 125, 105, 213, 149, 59,
    7, 88, 179, 64, 134, 172, 29, 247, 48, 55, 107, 228, 136, 217, 231, 137,
    225, 27, 131, 73, 76, 63, 248, 254, 141, 83, 170, 144, 202, 216, 133, 97,
    32, 113, 103, 164, 45, 43, 9, 91, 203, 155, 37, 208, 190, 229, 108, 82,
    89, 166, 116, 210, 230, 244, 180, 192, 209, 102, 175, 194, 57, 75, 99, 182,
};

static unsigned char hy_kuz_inv[256];
static unsigned char hy_kuz_mul[16][256];
static int hy_kuz_ready = 0;

static unsigned char hy_kuz_gmul(unsigned char c, unsigned char x) {
    unsigned char p = 0, a = c;
    for (int i = 0; i < 8; i++) {
        if (x & 1) p ^= a;
        unsigned char hi = a & 0x80;
        a = (unsigned char)(a << 1);
        if (hi) a ^= 0xC3;
        x >>= 1;
    }
    return p;
}

static void hy_kuz_init(void) {
    if (hy_kuz_ready) return;
    static const unsigned char kc[16] = {148, 32, 133, 16, 194, 192, 1, 251,
                                         1, 192, 194, 16, 133, 32, 148, 1};
    for (int i = 0; i < 256; i++) hy_kuz_inv[hy_kuz_pi[i]] = (unsigned char)i;
    for (int i = 0; i < 16; i++)
        for (int x = 0; x < 256; x++)
            hy_kuz_mul[i][x] = hy_kuz_gmul(kc[i], (unsigned char)x);
    hy_kuz_ready = 1;
}

static unsigned char hy_kuz_l(const unsigned char *b) {
    unsigned char s = 0;
    for (int i = 0; i < 16; i++) s ^= hy_kuz_mul[i][b[i]];
    return s;
}

static void hy_kuz_r(unsigned char *b) {
    unsigned char t[16];
    unsigned char l = hy_kuz_l(b);
    memcpy(t, b, 16);
    b[0] = l;
    for (int i = 0; i < 15; i++) b[i + 1] = t[i];
}

static void hy_kuz_rinv(unsigned char *b) {
    unsigned char t[16], tail[16];
    memcpy(t, b, 16);
    for (int i = 0; i < 15; i++) tail[i] = t[i + 1];
    tail[15] = 0;
    unsigned char l = hy_kuz_l(tail);
    unsigned char a0 = (unsigned char)(t[0] ^ l);
    for (int i = 0; i < 15; i++) b[i] = t[i + 1];
    b[15] = a0;
}

static void hy_kuz_L(unsigned char *b) { for (int i = 0; i < 16; i++) hy_kuz_r(b); }
static void hy_kuz_Linv(unsigned char *b) { for (int i = 0; i < 16; i++) hy_kuz_rinv(b); }
static void hy_kuz_S(unsigned char *b) { for (int i = 0; i < 16; i++) b[i] = hy_kuz_pi[b[i]]; }
static void hy_kuz_Sinv(unsigned char *b) { for (int i = 0; i < 16; i++) b[i] = hy_kuz_inv[b[i]]; }

static void hy_kuz_keys(const unsigned char *key, unsigned char ks[10][16]) {
    unsigned char a1[16], a0[16], t[16], c[16], old[16];
    memcpy(ks[0], key, 16);
    memcpy(ks[1], key + 16, 16);
    memcpy(a1, key, 16);
    memcpy(a0, key + 16, 16);
    int idx = 2;
    for (int i = 1; i <= 4; i++) {
        for (int j = 1; j <= 8; j++) {
            memset(c, 0, 16);
            c[15] = (unsigned char)(8 * (i - 1) + j);
            hy_kuz_L(c);
            for (int k = 0; k < 16; k++) t[k] = (unsigned char)(a1[k] ^ c[k]);
            hy_kuz_S(t);
            hy_kuz_L(t);
            for (int k = 0; k < 16; k++) t[k] ^= a0[k];
            memcpy(old, a1, 16);
            memcpy(a1, t, 16);
            memcpy(a0, old, 16);
        }
        memcpy(ks[idx++], a1, 16);
        memcpy(ks[idx++], a0, 16);
    }
}

static void hy_kuz_enc_block(const unsigned char ks[10][16], unsigned char *b) {
    for (int r = 0; r < 9; r++) {
        for (int k = 0; k < 16; k++) b[k] ^= ks[r][k];
        hy_kuz_S(b);
        hy_kuz_L(b);
    }
    for (int k = 0; k < 16; k++) b[k] ^= ks[9][k];
}

static void hy_kuz_dec_block(const unsigned char ks[10][16], unsigned char *b) {
    for (int r = 9; r >= 0; r--) {
        for (int k = 0; k < 16; k++) b[k] ^= ks[r][k];
        if (r > 0) {
            hy_kuz_Linv(b);
            hy_kuz_Sinv(b);
        }
    }
}

static HyVal hy_kuznyechik_run(HyVal dv, HyVal kv, const char *name, int dec) {
    unsigned char *data = NULL, *key = NULL;
    size_t dlen = 0, klen = 0;
    const char *what = dec ? "密文" : "明文";
    hy_kuz_init();
    hy_des_parse_hex(dv, name, what, &data, &dlen);
    hy_des_parse_hex(kv, name, "密钥", &key, &klen);
    if (klen != 32) {
        char msg[192];
        snprintf(msg, sizeof msg, "%s 的 密钥 长度 必须是 32 字节，实际是 %zu 字节", name, klen);
        hy_error(msg);
    }
    if (dlen % 16 != 0) {
        char msg[192];
        snprintf(msg, sizeof msg, "%s 的 %s 长度 必须是 16 字节的整数倍，实际是 %zu 字节", name, what, dlen);
        hy_error(msg);
    }
    unsigned char ks[10][16];
    hy_kuz_keys(key, ks);
    char *hex = (char *)malloc(dlen * 2 + 1);
    if (!hex) hy_error("Kuznyechik 的 结果 超出内存");
    for (size_t off = 0; off < dlen; off += 16) {
        unsigned char b[16];
        memcpy(b, data + off, 16);
        if (dec) hy_kuz_dec_block(ks, b); else hy_kuz_enc_block(ks, b);
        for (int i = 0; i < 16; i++) snprintf(hex + 2 * (off + (size_t)i), 3, "%02x", b[i]);
    }
    hex[dlen * 2] = 0;
    free(data);
    free(key);
    return hy_str_own(hex);
}

static HyVal hy_kuznyechik_enc(HyVal dv, HyVal kv) { return hy_kuznyechik_run(dv, kv, "Kuznyechik_加密", 0); }
static HyVal hy_kuznyechik_dec(HyVal dv, HyVal kv) { return hy_kuznyechik_run(dv, kv, "Kuznyechik_解密", 1); }

/* T554：IDEA（Lai–Massey，64 位分组、128 位密钥、8 轮 + 输出变换）——ECB、不做分块填充；
   16 位算术：乘法模 65537（0 代表 65536），加法模 65536；子密钥从 128 位密钥每轮取 8 个
   16 位字后整体循环左移 25 位（共 52 个）；解密子密钥按 libgcrypt/Applied Cryptography 的
   顺序由加密子密钥取乘法逆、加法逆倒序生成。 */
static unsigned int hy_idea_mul(unsigned int a, unsigned int b) {
    unsigned long long x = a ? a : 65536u;
    unsigned long long y = b ? b : 65536u;
    unsigned long long p = x * y;
    long d = (long)(p & 0xFFFF) - (long)(p >> 16);
    d %= 65537;
    if (d < 0) d += 65537;
    return (unsigned int)(d == 65536 ? 0 : d);
}

static unsigned int hy_idea_mulinv(unsigned int x) {
    unsigned int t0, t1, q, y;
    if (x < 2) return x;
    t1 = 0x10001u / x;
    y = 0x10001u % x;
    if (y == 1) return (1 - t1) & 0xFFFF;
    t0 = 1;
    do {
        q = x / y;
        x = x % y;
        t0 = (t0 + q * t1) & 0xFFFF;
        if (x == 1) return t0;
        q = y / x;
        y = y % x;
        t1 = (t1 + q * t0) & 0xFFFF;
    } while (y != 1);
    return (1 - t1) & 0xFFFF;
}

static void hy_idea_keys(const unsigned char *key, unsigned int *ek) {
    int i, j;
    unsigned int *p = ek;
    for (j = 0; j < 8; ++j) {
        ek[j] = ((unsigned int)key[2 * j] << 8) | (unsigned int)key[2 * j + 1];
    }
    for (i = 0; j < 52; ++j) {
        ++i;
        p[i + 7] = ((p[i & 7] << 9) | (p[(i + 1) & 7] >> 7)) & 0xFFFF;
        p += i & 8;
        i &= 7;
    }
}

static void hy_idea_dec_keys(const unsigned int *ek, unsigned int *dk) {
    unsigned int t1, t2, t3;
    unsigned int temp[52];
    unsigned int *p = temp + 52;
    int i, e = 4;
    t1 = hy_idea_mulinv(ek[0]);
    t2 = (0x10000u - ek[1]) & 0xFFFF;
    t3 = (0x10000u - ek[2]) & 0xFFFF;
    *--p = hy_idea_mulinv(ek[3]);
    *--p = t3;
    *--p = t2;
    *--p = t1;
    for (i = 0; i < 7; ++i) {
        t1 = ek[e++];
        *--p = ek[e++];
        *--p = t1;
        t1 = hy_idea_mulinv(ek[e++]);
        t2 = (0x10000u - ek[e++]) & 0xFFFF;
        t3 = (0x10000u - ek[e++]) & 0xFFFF;
        *--p = hy_idea_mulinv(ek[e++]);
        *--p = t2;
        *--p = t3;
        *--p = t1;
    }
    t1 = ek[e++];
    *--p = ek[e++];
    *--p = t1;
    t1 = hy_idea_mulinv(ek[e++]);
    t2 = (0x10000u - ek[e++]) & 0xFFFF;
    t3 = (0x10000u - ek[e++]) & 0xFFFF;
    *--p = hy_idea_mulinv(ek[e++]);
    *--p = t3;
    *--p = t2;
    *--p = t1;
    for (i = 0; i < 52; ++i) dk[i] = temp[i];
}

static void hy_idea_block(const unsigned int *sub, const unsigned char *in, unsigned char *out) {
    unsigned int x1 = ((unsigned int)in[0] << 8) | (unsigned int)in[1];
    unsigned int x2 = ((unsigned int)in[2] << 8) | (unsigned int)in[3];
    unsigned int x3 = ((unsigned int)in[4] << 8) | (unsigned int)in[5];
    unsigned int x4 = ((unsigned int)in[6] << 8) | (unsigned int)in[7];
    for (int r = 0; r < 8; ++r) {
        const unsigned int *k = sub + 6 * r;
        unsigned int y1 = hy_idea_mul(x1, k[0]);
        unsigned int y2 = (x2 + k[1]) & 0xFFFF;
        unsigned int y3 = (x3 + k[2]) & 0xFFFF;
        unsigned int y4 = hy_idea_mul(x4, k[3]);
        unsigned int t0 = hy_idea_mul(y1 ^ y3, k[4]);
        unsigned int t1 = hy_idea_mul(((y2 ^ y4) + t0) & 0xFFFF, k[5]);
        unsigned int t2 = (t0 + t1) & 0xFFFF;
        x1 = y1 ^ t1;
        x2 = y3 ^ t1;
        x3 = y2 ^ t2;
        x4 = y4 ^ t2;
    }
    unsigned int o1 = hy_idea_mul(x1, sub[48]);
    unsigned int o2 = (x3 + sub[49]) & 0xFFFF;
    unsigned int o3 = (x2 + sub[50]) & 0xFFFF;
    unsigned int o4 = hy_idea_mul(x4, sub[51]);
    out[0] = (unsigned char)(o1 >> 8); out[1] = (unsigned char)(o1 & 0xFF);
    out[2] = (unsigned char)(o2 >> 8); out[3] = (unsigned char)(o2 & 0xFF);
    out[4] = (unsigned char)(o3 >> 8); out[5] = (unsigned char)(o3 & 0xFF);
    out[6] = (unsigned char)(o4 >> 8); out[7] = (unsigned char)(o4 & 0xFF);
}

static HyVal hy_idea_run(HyVal dv, HyVal kv, const char *name, int dec) {
    unsigned char *data = NULL, *key = NULL;
    size_t dlen = 0, klen = 0;
    const char *what = dec ? "密文" : "明文";
    unsigned int ek[52], sub[52];
    hy_des_parse_hex(dv, name, what, &data, &dlen);
    hy_des_parse_hex(kv, name, "密钥", &key, &klen);
    if (klen != 16) {
        char msg[192];
        snprintf(msg, sizeof msg, "%s 的 密钥 长度 必须是 16 字节，实际是 %zu 字节", name, klen);
        hy_error(msg);
    }
    if (dlen % 8 != 0) {
        char msg[192];
        snprintf(msg, sizeof msg, "%s 的 %s 长度 必须是 8 字节的整数倍，实际是 %zu 字节", name, what, dlen);
        hy_error(msg);
    }
    hy_idea_keys(key, ek);
    if (dec) hy_idea_dec_keys(ek, sub);
    else memcpy(sub, ek, sizeof ek);
    char *hex = (char *)malloc(dlen * 2 + 1);
    if (!hex) hy_error("IDEA 的 结果 超出内存");
    for (size_t off = 0; off < dlen; off += 8) {
        unsigned char b[8];
        hy_idea_block(sub, data + off, b);
        for (int i = 0; i < 8; i++) snprintf(hex + 2 * (off + (size_t)i), 3, "%02x", b[i]);
    }
    hex[dlen * 2] = 0;
    free(data);
    free(key);
    return hy_str_own(hex);
}

static HyVal hy_idea_enc(HyVal dv, HyVal kv) { return hy_idea_run(dv, kv, "Idea_加密", 0); }
static HyVal hy_idea_dec(HyVal dv, HyVal kv) { return hy_idea_run(dv, kv, "Idea_解密", 1); }

/* T557：Camellia（RFC 3713），ECB，128 位分组；密钥 128/192/256 位（16/24/32 字节），
   18 轮（128 位密钥）/ 24 轮（192、256 位）+ 每 6 轮一层 FL/FLINV；十六进制文本收发。
   与解释器同一算法：只写 SBOX1 常量表，SBOX2/3/4 由旋转派生；128 位中间量拆成两个 u64，
   不依赖 __int128，只用 C 标准库即可编译。 */
static const unsigned char hy_cam_s1[256] = {
    0x70, 0x82, 0x2c, 0xec, 0xb3, 0x27, 0xc0, 0xe5, 0xe4, 0x85, 0x57, 0x35, 0xea, 0x0c, 0xae, 0x41,
    0x23, 0xef, 0x6b, 0x93, 0x45, 0x19, 0xa5, 0x21, 0xed, 0x0e, 0x4f, 0x4e, 0x1d, 0x65, 0x92, 0xbd,
    0x86, 0xb8, 0xaf, 0x8f, 0x7c, 0xeb, 0x1f, 0xce, 0x3e, 0x30, 0xdc, 0x5f, 0x5e, 0xc5, 0x0b, 0x1a,
    0xa6, 0xe1, 0x39, 0xca, 0xd5, 0x47, 0x5d, 0x3d, 0xd9, 0x01, 0x5a, 0xd6, 0x51, 0x56, 0x6c, 0x4d,
    0x8b, 0x0d, 0x9a, 0x66, 0xfb, 0xcc, 0xb0, 0x2d, 0x74, 0x12, 0x2b, 0x20, 0xf0, 0xb1, 0x84, 0x99,
    0xdf, 0x4c, 0xcb, 0xc2, 0x34, 0x7e, 0x76, 0x05, 0x6d, 0xb7, 0xa9, 0x31, 0xd1, 0x17, 0x04, 0xd7,
    0x14, 0x58, 0x3a, 0x61, 0xde, 0x1b, 0x11, 0x1c, 0x32, 0x0f, 0x9c, 0x16, 0x53, 0x18, 0xf2, 0x22,
    0xfe, 0x44, 0xcf, 0xb2, 0xc3, 0xb5, 0x7a, 0x91, 0x24, 0x08, 0xe8, 0xa8, 0x60, 0xfc, 0x69, 0x50,
    0xaa, 0xd0, 0xa0, 0x7d, 0xa1, 0x89, 0x62, 0x97, 0x54, 0x5b, 0x1e, 0x95, 0xe0, 0xff, 0x64, 0xd2,
    0x10, 0xc4, 0x00, 0x48, 0xa3, 0xf7, 0x75, 0xdb, 0x8a, 0x03, 0xe6, 0xda, 0x09, 0x3f, 0xdd, 0x94,
    0x87, 0x5c, 0x83, 0x02, 0xcd, 0x4a, 0x90, 0x33, 0x73, 0x67, 0xf6, 0xf3, 0x9d, 0x7f, 0xbf, 0xe2,
    0x52, 0x9b, 0xd8, 0x26, 0xc8, 0x37, 0xc6, 0x3b, 0x81, 0x96, 0x6f, 0x4b, 0x13, 0xbe, 0x63, 0x2e,
    0xe9, 0x79, 0xa7, 0x8c, 0x9f, 0x6e, 0xbc, 0x8e, 0x29, 0xf5, 0xf9, 0xb6, 0x2f, 0xfd, 0xb4, 0x59,
    0x78, 0x98, 0x06, 0x6a, 0xe7, 0x46, 0x71, 0xba, 0xd4, 0x25, 0xab, 0x42, 0x88, 0xa2, 0x8d, 0xfa,
    0x72, 0x07, 0xb9, 0x55, 0xf8, 0xee, 0xac, 0x0a, 0x36, 0x49, 0x2a, 0x68, 0x3c, 0x38, 0xf1, 0xa4,
    0x40, 0x28, 0xd3, 0x7b, 0xbb, 0xc9, 0x43, 0xc1, 0x15, 0xe3, 0xad, 0xf4, 0x77, 0xc7, 0x80, 0x9e,
};
static unsigned char hy_cam_s2[256], hy_cam_s3[256], hy_cam_s4[256];
static int hy_cam_ready = 0;

static unsigned char hy_cam_rol8(unsigned char v, int n) {
    return (unsigned char)(((v << n) | (v >> (8 - n))) & 0xFF);
}

static void hy_cam_init(void) {
    int i;
    if (hy_cam_ready) return;
    for (i = 0; i < 256; i++) {
        hy_cam_s2[i] = hy_cam_rol8(hy_cam_s1[i], 1);
        hy_cam_s3[i] = hy_cam_rol8(hy_cam_s1[i], 7);
        hy_cam_s4[i] = hy_cam_s1[hy_cam_rol8((unsigned char)i, 1)];
    }
    hy_cam_ready = 1;
}

static unsigned long long hy_cam_be64(const unsigned char *p) {
    unsigned long long v = 0;
    int i;
    for (i = 0; i < 8; i++) v = (v << 8) | (unsigned long long)p[i];
    return v;
}

static void hy_cam_put64(unsigned char *p, unsigned long long v) {
    int i;
    for (i = 7; i >= 0; i--) { p[i] = (unsigned char)(v & 0xFF); v >>= 8; }
}

static unsigned long long hy_cam_f(unsigned long long x, unsigned long long k) {
    unsigned char t1, t2, t3, t4, t5, t6, t7, t8;
    unsigned char y1, y2, y3, y4, y5, y6, y7, y8;
    x ^= k;
    t1 = hy_cam_s1[(x >> 56) & 0xFF];
    t2 = hy_cam_s2[(x >> 48) & 0xFF];
    t3 = hy_cam_s3[(x >> 40) & 0xFF];
    t4 = hy_cam_s4[(x >> 32) & 0xFF];
    t5 = hy_cam_s2[(x >> 24) & 0xFF];
    t6 = hy_cam_s3[(x >> 16) & 0xFF];
    t7 = hy_cam_s4[(x >> 8) & 0xFF];
    t8 = hy_cam_s1[x & 0xFF];
    y1 = t1 ^ t3 ^ t4 ^ t6 ^ t7 ^ t8;
    y2 = t1 ^ t2 ^ t4 ^ t5 ^ t7 ^ t8;
    y3 = t1 ^ t2 ^ t3 ^ t5 ^ t6 ^ t8;
    y4 = t2 ^ t3 ^ t4 ^ t5 ^ t6 ^ t7;
    y5 = t1 ^ t2 ^ t6 ^ t7 ^ t8;
    y6 = t2 ^ t3 ^ t5 ^ t7 ^ t8;
    y7 = t3 ^ t4 ^ t5 ^ t6 ^ t8;
    y8 = t1 ^ t4 ^ t5 ^ t6 ^ t7;
    return ((unsigned long long)y1 << 56) | ((unsigned long long)y2 << 48)
         | ((unsigned long long)y3 << 40) | ((unsigned long long)y4 << 32)
         | ((unsigned long long)y5 << 24) | ((unsigned long long)y6 << 16)
         | ((unsigned long long)y7 << 8) | (unsigned long long)y8;
}

static unsigned long long hy_cam_fl(unsigned long long x, unsigned long long k) {
    unsigned int x1 = (unsigned int)(x >> 32), x2 = (unsigned int)(x & 0xFFFFFFFFu);
    unsigned int k1 = (unsigned int)(k >> 32), k2 = (unsigned int)(k & 0xFFFFFFFFu);
    unsigned int t = x1 & k1;
    x2 ^= (t << 1) | (t >> 31);
    x1 ^= x2 | k2;
    return ((unsigned long long)x1 << 32) | (unsigned long long)x2;
}

static unsigned long long hy_cam_flinv(unsigned long long x, unsigned long long k) {
    unsigned int y1 = (unsigned int)(x >> 32), y2 = (unsigned int)(x & 0xFFFFFFFFu);
    unsigned int k1 = (unsigned int)(k >> 32), k2 = (unsigned int)(k & 0xFFFFFFFFu);
    unsigned int t;
    y1 ^= y2 | k2;
    t = y1 & k1;
    y2 ^= (t << 1) | (t >> 31);
    return ((unsigned long long)y1 << 32) | (unsigned long long)y2;
}

typedef struct { unsigned long long hi, lo; } hy_c128;
typedef struct {
    unsigned long long kw1, kw2, kw3, kw4;
    unsigned long long k[25], ke[7];
    int nb;
} hy_cam_ks;

static hy_c128 hy_cam_rol128(hy_c128 v, int n) {
    hy_c128 r;
    n &= 127;
    if (n == 0) return v;
    if (n < 64) {
        r.hi = (v.hi << n) | (v.lo >> (64 - n));
        r.lo = (v.lo << n) | (v.hi >> (64 - n));
    } else {
        int m = n - 64;
        if (m == 0) { r.hi = v.lo; r.lo = v.hi; }
        else {
            r.hi = (v.lo << m) | (v.hi >> (64 - m));
            r.lo = (v.hi << m) | (v.lo >> (64 - m));
        }
    }
    return r;
}

#define HY_CAM_HI(v, rot) (hy_cam_rol128((v), (rot)).hi)
#define HY_CAM_LO(v, rot) (hy_cam_rol128((v), (rot)).lo)

static hy_cam_ks hy_cam_keys(const unsigned char *key, size_t klen) {
    static const unsigned long long SIG[6] = {
        0xA09E667F3BCC908Bull, 0xB67AE8584CAA73B2ull, 0xC6EF372FE94F82BEull,
        0x54FF53A5F1D36F1Cull, 0x10E527FADE682D1Dull, 0xB05688C2B3E6C1FDull };
    hy_cam_ks ks;
    hy_c128 KL, KR, KA, KB;
    unsigned long long D1, D2, lo;
    int i;

    for (i = 0; i < 25; i++) ks.k[i] = 0;
    for (i = 0; i < 7; i++) ks.ke[i] = 0;
    KL.hi = 0; KL.lo = 0; KR.hi = 0; KR.lo = 0; KA.hi = 0; KA.lo = 0; KB.hi = 0; KB.lo = 0;

    if (klen == 16) {
        KL.hi = hy_cam_be64(key);
        KL.lo = hy_cam_be64(key + 8);
    } else if (klen == 24) {
        KL.hi = hy_cam_be64(key);
        KL.lo = hy_cam_be64(key + 8);
        lo = hy_cam_be64(key + 16);
        KR.hi = lo;
        KR.lo = ~lo;
    } else {
        KL.hi = hy_cam_be64(key);
        KL.lo = hy_cam_be64(key + 8);
        KR.hi = hy_cam_be64(key + 16);
        KR.lo = hy_cam_be64(key + 24);
    }
    ks.nb = (int)klen;

    D1 = KL.hi ^ KR.hi;
    D2 = KL.lo ^ KR.lo;
    D2 ^= hy_cam_f(D1, SIG[0]);
    D1 ^= hy_cam_f(D2, SIG[1]);
    D1 ^= KL.hi;
    D2 ^= KL.lo;
    D2 ^= hy_cam_f(D1, SIG[2]);
    D1 ^= hy_cam_f(D2, SIG[3]);
    KA.hi = D1;
    KA.lo = D2;
    if (klen != 16) {
        D1 = KA.hi ^ KR.hi;
        D2 = KA.lo ^ KR.lo;
        D2 ^= hy_cam_f(D1, SIG[4]);
        D1 ^= hy_cam_f(D2, SIG[5]);
        KB.hi = D1;
        KB.lo = D2;
    }

    if (klen == 16) {
        ks.kw1 = HY_CAM_HI(KL, 0);   ks.kw2 = HY_CAM_LO(KL, 0);
        ks.k[1] = HY_CAM_HI(KA, 0);  ks.k[2] = HY_CAM_LO(KA, 0);
        ks.k[3] = HY_CAM_HI(KL, 15); ks.k[4] = HY_CAM_LO(KL, 15);
        ks.k[5] = HY_CAM_HI(KA, 15); ks.k[6] = HY_CAM_LO(KA, 15);
        ks.ke[1] = HY_CAM_HI(KA, 30); ks.ke[2] = HY_CAM_LO(KA, 30);
        ks.k[7] = HY_CAM_HI(KL, 45); ks.k[8] = HY_CAM_LO(KL, 45);
        ks.k[9] = HY_CAM_HI(KA, 45);
        ks.k[10] = HY_CAM_LO(KL, 60);
        ks.k[11] = HY_CAM_HI(KA, 60); ks.k[12] = HY_CAM_LO(KA, 60);
        ks.ke[3] = HY_CAM_HI(KL, 77); ks.ke[4] = HY_CAM_LO(KL, 77);
        ks.k[13] = HY_CAM_HI(KL, 94); ks.k[14] = HY_CAM_LO(KL, 94);
        ks.k[15] = HY_CAM_HI(KA, 94); ks.k[16] = HY_CAM_LO(KA, 94);
        ks.k[17] = HY_CAM_HI(KL, 111); ks.k[18] = HY_CAM_LO(KL, 111);
        ks.kw3 = HY_CAM_HI(KA, 111); ks.kw4 = HY_CAM_LO(KA, 111);
    } else {
        ks.kw1 = HY_CAM_HI(KL, 0);   ks.kw2 = HY_CAM_LO(KL, 0);
        ks.k[1] = HY_CAM_HI(KB, 0);  ks.k[2] = HY_CAM_LO(KB, 0);
        ks.k[3] = HY_CAM_HI(KR, 15); ks.k[4] = HY_CAM_LO(KR, 15);
        ks.k[5] = HY_CAM_HI(KA, 15); ks.k[6] = HY_CAM_LO(KA, 15);
        ks.ke[1] = HY_CAM_HI(KR, 30); ks.ke[2] = HY_CAM_LO(KR, 30);
        ks.k[7] = HY_CAM_HI(KB, 30); ks.k[8] = HY_CAM_LO(KB, 30);
        ks.k[9] = HY_CAM_HI(KL, 45); ks.k[10] = HY_CAM_LO(KL, 45);
        ks.k[11] = HY_CAM_HI(KA, 45); ks.k[12] = HY_CAM_LO(KA, 45);
        ks.ke[3] = HY_CAM_HI(KL, 60); ks.ke[4] = HY_CAM_LO(KL, 60);
        ks.k[13] = HY_CAM_HI(KR, 60); ks.k[14] = HY_CAM_LO(KR, 60);
        ks.k[15] = HY_CAM_HI(KB, 60); ks.k[16] = HY_CAM_LO(KB, 60);
        ks.k[17] = HY_CAM_HI(KL, 77); ks.k[18] = HY_CAM_LO(KL, 77);
        ks.ke[5] = HY_CAM_HI(KA, 77); ks.ke[6] = HY_CAM_LO(KA, 77);
        ks.k[19] = HY_CAM_HI(KR, 94); ks.k[20] = HY_CAM_LO(KR, 94);
        ks.k[21] = HY_CAM_HI(KA, 94); ks.k[22] = HY_CAM_LO(KA, 94);
        ks.k[23] = HY_CAM_HI(KL, 111); ks.k[24] = HY_CAM_LO(KL, 111);
        ks.kw3 = HY_CAM_HI(KB, 111); ks.kw4 = HY_CAM_LO(KB, 111);
    }
    return ks;
}

static void hy_cam_block(const hy_cam_ks *ks, const unsigned char *in, unsigned char *out, int dec) {
    unsigned long long D1, D2;
    int R = ks->nb == 16 ? 18 : 24;
    int r, lay;
    hy_cam_init();
    if (!dec) {
        D1 = hy_cam_be64(in);
        D2 = hy_cam_be64(in + 8);
        D1 ^= ks->kw1;
        D2 ^= ks->kw2;
        for (r = 1; r <= R; r++) {
            if (r & 1) D2 ^= hy_cam_f(D1, ks->k[r]);
            else D1 ^= hy_cam_f(D2, ks->k[r]);
            if (r % 6 == 0 && r < R) {
                lay = r / 6;
                D1 = hy_cam_fl(D1, ks->ke[2 * lay - 1]);
                D2 = hy_cam_flinv(D2, ks->ke[2 * lay]);
            }
        }
        D2 ^= ks->kw3;
        D1 ^= ks->kw4;
        hy_cam_put64(out, D2);
        hy_cam_put64(out + 8, D1);
        return;
    } else {
        D1 = hy_cam_be64(in + 8);
        D2 = hy_cam_be64(in);
        D1 ^= ks->kw4;
        D2 ^= ks->kw3;
        for (r = R; r >= 1; r--) {
            if (r % 6 == 0 && r < R) {
                lay = r / 6;
                D1 = hy_cam_flinv(D1, ks->ke[2 * lay - 1]);
                D2 = hy_cam_fl(D2, ks->ke[2 * lay]);
            }
            if (r & 1) D2 ^= hy_cam_f(D1, ks->k[r]);
            else D1 ^= hy_cam_f(D2, ks->k[r]);
        }
        D2 ^= ks->kw2;
        D1 ^= ks->kw1;
    }
    hy_cam_put64(out, D1);
    hy_cam_put64(out + 8, D2);
}

static HyVal hy_cam_run(HyVal dv, HyVal kv, const char *name, int dec) {
    unsigned char *data = NULL, *key = NULL;
    size_t dlen = 0, klen = 0;
    const char *what = dec ? "密文" : "明文";
    hy_cam_ks ks;
    char msg[192];
    char *hex;
    size_t off;
    hy_des_parse_hex(dv, name, what, &data, &dlen);
    hy_des_parse_hex(kv, name, "密钥", &key, &klen);
    if (klen != 16 && klen != 24 && klen != 32) {
        snprintf(msg, sizeof msg, "%s 的 密钥 长度 必须是 16、24 或 32 字节，实际是 %zu 字节", name, klen);
        hy_error(msg);
    }
    if (dlen % 16 != 0) {
        snprintf(msg, sizeof msg, "%s 的 %s 长度 必须是 16 字节的整数倍，实际是 %zu 字节", name, what, dlen);
        hy_error(msg);
    }
    hy_cam_init();
    ks = hy_cam_keys(key, klen);
    hex = (char *)malloc(dlen * 2 + 1);
    if (!hex) hy_error("Camellia 的 结果 超出内存");
    for (off = 0; off < dlen; off += 16) {
        unsigned char b[16];
        int i;
        hy_cam_block(&ks, data + off, b, dec);
        for (i = 0; i < 16; i++) snprintf(hex + 2 * (off + (size_t)i), 3, "%02x", b[i]);
    }
    hex[dlen * 2] = 0;
    free(data);
    free(key);
    return hy_str_own(hex);
}

static HyVal hy_cam_enc(HyVal dv, HyVal kv) { return hy_cam_run(dv, kv, "Camellia_加密", 0); }
static HyVal hy_cam_dec(HyVal dv, HyVal kv) { return hy_cam_run(dv, kv, "Camellia_解密", 1); }


/* T560：ARIA（RFC 5794）——128 位分组，128/192/256 位密钥（12/14/16 轮），
   ECB 无填充，十六进制收发。S 盒只写 SB1、SB2 原表，SB3/SB4 是它们的逆（初始化时反查派生）。
   128 位中间量一律按 16 字节数组处理（循环移位 = 字节移位 + 位移位），不依赖 __int128。 */
static const unsigned char hy_aria_sb1[256] = {
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76,
    0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0,
    0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
    0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75,
    0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84,
    0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
    0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8,
    0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2,
    0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
    0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb,
    0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79,
    0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
    0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a,
    0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e,
    0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
    0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16,
};
static const unsigned char hy_aria_sb2[256] = {
    0xe2, 0x4e, 0x54, 0xfc, 0x94, 0xc2, 0x4a, 0xcc, 0x62, 0x0d, 0x6a, 0x46, 0x3c, 0x4d, 0x8b, 0xd1,
    0x5e, 0xfa, 0x64, 0xcb, 0xb4, 0x97, 0xbe, 0x2b, 0xbc, 0x77, 0x2e, 0x03, 0xd3, 0x19, 0x59, 0xc1,
    0x1d, 0x06, 0x41, 0x6b, 0x55, 0xf0, 0x99, 0x69, 0xea, 0x9c, 0x18, 0xae, 0x63, 0xdf, 0xe7, 0xbb,
    0x00, 0x73, 0x66, 0xfb, 0x96, 0x4c, 0x85, 0xe4, 0x3a, 0x09, 0x45, 0xaa, 0x0f, 0xee, 0x10, 0xeb,
    0x2d, 0x7f, 0xf4, 0x29, 0xac, 0xcf, 0xad, 0x91, 0x8d, 0x78, 0xc8, 0x95, 0xf9, 0x2f, 0xce, 0xcd,
    0x08, 0x7a, 0x88, 0x38, 0x5c, 0x83, 0x2a, 0x28, 0x47, 0xdb, 0xb8, 0xc7, 0x93, 0xa4, 0x12, 0x53,
    0xff, 0x87, 0x0e, 0x31, 0x36, 0x21, 0x58, 0x48, 0x01, 0x8e, 0x37, 0x74, 0x32, 0xca, 0xe9, 0xb1,
    0xb7, 0xab, 0x0c, 0xd7, 0xc4, 0x56, 0x42, 0x26, 0x07, 0x98, 0x60, 0xd9, 0xb6, 0xb9, 0x11, 0x40,
    0xec, 0x20, 0x8c, 0xbd, 0xa0, 0xc9, 0x84, 0x04, 0x49, 0x23, 0xf1, 0x4f, 0x50, 0x1f, 0x13, 0xdc,
    0xd8, 0xc0, 0x9e, 0x57, 0xe3, 0xc3, 0x7b, 0x65, 0x3b, 0x02, 0x8f, 0x3e, 0xe8, 0x25, 0x92, 0xe5,
    0x15, 0xdd, 0xfd, 0x17, 0xa9, 0xbf, 0xd4, 0x9a, 0x7e, 0xc5, 0x39, 0x67, 0xfe, 0x76, 0x9d, 0x43,
    0xa7, 0xe1, 0xd0, 0xf5, 0x68, 0xf2, 0x1b, 0x34, 0x70, 0x05, 0xa3, 0x8a, 0xd5, 0x79, 0x86, 0xa8,
    0x30, 0xc6, 0x51, 0x4b, 0x1e, 0xa6, 0x27, 0xf6, 0x35, 0xd2, 0x6e, 0x24, 0x16, 0x82, 0x5f, 0xda,
    0xe6, 0x75, 0xa2, 0xef, 0x2c, 0xb2, 0x1c, 0x9f, 0x5d, 0x6f, 0x80, 0x0a, 0x72, 0x44, 0x9b, 0x6c,
    0x90, 0x0b, 0x5b, 0x33, 0x7d, 0x5a, 0x52, 0xf3, 0x61, 0xa1, 0xf7, 0xb0, 0xd6, 0x3f, 0x7c, 0x6d,
    0xed, 0x14, 0xe0, 0xa5, 0x3d, 0x22, 0xb3, 0xf8, 0x89, 0xde, 0x71, 0x1a, 0xaf, 0xba, 0xb5, 0x81,
};
static unsigned char hy_aria_sb3[256], hy_aria_sb4[256];
static int hy_aria_ready = 0;

static void hy_aria_init(void) {
    int i;
    if (hy_aria_ready) return;
    for (i = 0; i < 256; i++) { hy_aria_sb3[hy_aria_sb1[i]] = (unsigned char)i; hy_aria_sb4[hy_aria_sb2[i]] = (unsigned char)i; }
    hy_aria_ready = 1;
}

static void hy_aria_rotl(const unsigned char *b, unsigned char *o, int n) {
    unsigned char t[16];
    int sb = n / 8, bb = n % 8, i;
    for (i = 0; i < 16; i++) o[i] = b[(i + sb) % 16];
    if (bb) {
        for (i = 0; i < 16; i++) t[i] = (unsigned char)((o[i] << bb) | (o[(i + 1) % 16] >> (8 - bb)));
        memcpy(o, t, 16);
    }
}

static void hy_aria_a(unsigned char *x) {
    unsigned char y[16];
    y[0] = x[3] ^ x[4] ^ x[6] ^ x[8] ^ x[9] ^ x[13] ^ x[14];
    y[1] = x[2] ^ x[5] ^ x[7] ^ x[8] ^ x[9] ^ x[12] ^ x[15];
    y[2] = x[1] ^ x[4] ^ x[6] ^ x[10] ^ x[11] ^ x[12] ^ x[15];
    y[3] = x[0] ^ x[5] ^ x[7] ^ x[10] ^ x[11] ^ x[13] ^ x[14];
    y[4] = x[0] ^ x[2] ^ x[5] ^ x[8] ^ x[11] ^ x[14] ^ x[15];
    y[5] = x[1] ^ x[3] ^ x[4] ^ x[9] ^ x[10] ^ x[14] ^ x[15];
    y[6] = x[0] ^ x[2] ^ x[7] ^ x[9] ^ x[10] ^ x[12] ^ x[13];
    y[7] = x[1] ^ x[3] ^ x[6] ^ x[8] ^ x[11] ^ x[12] ^ x[13];
    y[8] = x[0] ^ x[1] ^ x[4] ^ x[7] ^ x[10] ^ x[13] ^ x[15];
    y[9] = x[0] ^ x[1] ^ x[5] ^ x[6] ^ x[11] ^ x[12] ^ x[14];
    y[10] = x[2] ^ x[3] ^ x[5] ^ x[6] ^ x[8] ^ x[13] ^ x[15];
    y[11] = x[2] ^ x[3] ^ x[4] ^ x[7] ^ x[9] ^ x[12] ^ x[14];
    y[12] = x[1] ^ x[2] ^ x[6] ^ x[7] ^ x[9] ^ x[11] ^ x[12];
    y[13] = x[0] ^ x[3] ^ x[6] ^ x[7] ^ x[8] ^ x[10] ^ x[13];
    y[14] = x[0] ^ x[3] ^ x[4] ^ x[5] ^ x[9] ^ x[11] ^ x[14];
    y[15] = x[1] ^ x[2] ^ x[4] ^ x[5] ^ x[8] ^ x[10] ^ x[15];
    memcpy(x, y, 16);
}

static void hy_aria_sl1(unsigned char *x) {
    int i;
    for (i = 0; i < 16; i++) {
        unsigned char v = x[i];
        switch (i % 4) {
        case 0: x[i] = hy_aria_sb1[v]; break;
        case 1: x[i] = hy_aria_sb2[v]; break;
        case 2: x[i] = hy_aria_sb3[v]; break;
        default: x[i] = hy_aria_sb4[v]; break;
        }
    }
}

static void hy_aria_sl2(unsigned char *x) {
    int i;
    for (i = 0; i < 16; i++) {
        unsigned char v = x[i];
        switch ((i + 2) % 4) {
        case 0: x[i] = hy_aria_sb1[v]; break;
        case 1: x[i] = hy_aria_sb2[v]; break;
        case 2: x[i] = hy_aria_sb3[v]; break;
        default: x[i] = hy_aria_sb4[v]; break;
        }
    }
}

static void hy_aria_fo(unsigned char *d, const unsigned char *rk) {
    int i;
    for (i = 0; i < 16; i++) d[i] ^= rk[i];
    hy_aria_sl1(d);
    hy_aria_a(d);
}

static void hy_aria_fe(unsigned char *d, const unsigned char *rk) {
    int i;
    for (i = 0; i < 16; i++) d[i] ^= rk[i];
    hy_aria_sl2(d);
    hy_aria_a(d);
}

static int hy_aria_keys(const unsigned char *key, int kn, unsigned char ek[17][16]) {
    static const unsigned char CK1[16] = {0x51,0x7c,0xc1,0xb7,0x27,0x22,0x0a,0x94,0xfe,0x13,0xab,0xe8,0xfa,0x9a,0x6e,0xe0};
    static const unsigned char CK2[16] = {0x6d,0xb1,0x4a,0xcc,0x9e,0x21,0xc8,0x20,0xff,0x28,0xb1,0xd5,0xef,0x5d,0xe2,0xb0};
    static const unsigned char CK3[16] = {0xdb,0x92,0x37,0x1d,0x21,0x26,0xe9,0x70,0x03,0x24,0x97,0x75,0x04,0xe8,0xc9,0x0e};
    unsigned char kl[16], kr[16], w0[16], w1[16], w2[16], w3[16], t[16];
    const unsigned char *c1, *c2, *c3;
    int nr, i;
    hy_aria_init();
    memcpy(kl, key, 16);
    memset(kr, 0, 16);
    if (kn > 16) memcpy(kr, key + 16, (size_t)(kn - 16));
    if (kn == 16) { c1 = CK1; c2 = CK2; c3 = CK3; nr = 12; }
    else if (kn == 24) { c1 = CK2; c2 = CK3; c3 = CK1; nr = 14; }
    else { c1 = CK3; c2 = CK1; c3 = CK2; nr = 16; }
    memcpy(w0, kl, 16);
    memcpy(w1, w0, 16); hy_aria_fo(w1, c1); for (i = 0; i < 16; i++) w1[i] ^= kr[i];
    memcpy(w2, w1, 16); hy_aria_fe(w2, c2); for (i = 0; i < 16; i++) w2[i] ^= w0[i];
    memcpy(w3, w2, 16); hy_aria_fo(w3, c3); for (i = 0; i < 16; i++) w3[i] ^= w1[i];
    hy_aria_rotl(w1, t, 109); for (i = 0; i < 16; i++) ek[0][i] = w0[i] ^ t[i];
    hy_aria_rotl(w2, t, 109); for (i = 0; i < 16; i++) ek[1][i] = w1[i] ^ t[i];
    hy_aria_rotl(w3, t, 109); for (i = 0; i < 16; i++) ek[2][i] = w2[i] ^ t[i];
    hy_aria_rotl(w0, t, 109); for (i = 0; i < 16; i++) ek[3][i] = t[i] ^ w3[i];
    hy_aria_rotl(w1, t, 97);  for (i = 0; i < 16; i++) ek[4][i] = w0[i] ^ t[i];
    hy_aria_rotl(w2, t, 97);  for (i = 0; i < 16; i++) ek[5][i] = w1[i] ^ t[i];
    hy_aria_rotl(w3, t, 97);  for (i = 0; i < 16; i++) ek[6][i] = w2[i] ^ t[i];
    hy_aria_rotl(w0, t, 97);  for (i = 0; i < 16; i++) ek[7][i] = t[i] ^ w3[i];
    hy_aria_rotl(w1, t, 61);  for (i = 0; i < 16; i++) ek[8][i] = w0[i] ^ t[i];
    hy_aria_rotl(w2, t, 61);  for (i = 0; i < 16; i++) ek[9][i] = w1[i] ^ t[i];
    hy_aria_rotl(w3, t, 61);  for (i = 0; i < 16; i++) ek[10][i] = w2[i] ^ t[i];
    hy_aria_rotl(w0, t, 61);  for (i = 0; i < 16; i++) ek[11][i] = t[i] ^ w3[i];
    hy_aria_rotl(w1, t, 31);  for (i = 0; i < 16; i++) ek[12][i] = w0[i] ^ t[i];
    hy_aria_rotl(w2, t, 31);  for (i = 0; i < 16; i++) ek[13][i] = w1[i] ^ t[i];
    hy_aria_rotl(w3, t, 31);  for (i = 0; i < 16; i++) ek[14][i] = w2[i] ^ t[i];
    hy_aria_rotl(w0, t, 31);  for (i = 0; i < 16; i++) ek[15][i] = t[i] ^ w3[i];
    hy_aria_rotl(w1, t, 19);  for (i = 0; i < 16; i++) ek[16][i] = w0[i] ^ t[i];
    return nr;
}

static void hy_aria_enc_block(const unsigned char *pt, unsigned char *ct, unsigned char ek[17][16], int nr) {
    unsigned char p[16];
    int i;
    memcpy(p, pt, 16);
    for (i = 0; i < nr - 1; i++) {
        if (i % 2 == 0) hy_aria_fo(p, ek[i]); else hy_aria_fe(p, ek[i]);
    }
    for (i = 0; i < 16; i++) p[i] ^= ek[nr - 1][i];
    hy_aria_sl2(p);
    for (i = 0; i < 16; i++) ct[i] = p[i] ^ ek[nr][i];
}

static void hy_aria_dec_block(const unsigned char *ct, unsigned char *pt, unsigned char ek[17][16], int nr) {
    unsigned char dk[17][16], p[16];
    int i, j;
    memcpy(dk[0], ek[nr], 16);
    for (i = nr - 1, j = 1; i >= 1; i--, j++) { memcpy(dk[j], ek[i], 16); hy_aria_a(dk[j]); }
    memcpy(dk[nr], ek[0], 16);
    /* dk1 = ek[nr], dk(k+1) = A(ek[nr-k])，dk[13/15/17] = ek[1] */
    memcpy(p, ct, 16);
    for (i = 0; i < nr - 1; i++) {
        if (i % 2 == 0) hy_aria_fo(p, dk[i]); else hy_aria_fe(p, dk[i]);
    }
    for (i = 0; i < 16; i++) p[i] ^= dk[nr - 1][i];
    hy_aria_sl2(p);
    for (i = 0; i < 16; i++) pt[i] = p[i] ^ dk[nr][i];
}

static HyVal hy_aria_run(HyVal dv, HyVal kv, const char *name, int dec) {
    unsigned char *data = NULL, *key = NULL;
    size_t dlen = 0, klen = 0;
    const char *what = dec ? "密文" : "明文";
    unsigned char ek[17][16];
    int nr;
    char msg[192];
    char *hex;
    size_t off;
    hy_des_parse_hex(dv, name, what, &data, &dlen);
    hy_des_parse_hex(kv, name, "密钥", &key, &klen);
    if (klen != 16 && klen != 24 && klen != 32) {
        snprintf(msg, sizeof msg, "%s 的 密钥 长度 必须是 16、24 或 32 字节，实际是 %zu 字节", name, klen);
        hy_error(msg);
    }
    if (dlen % 16 != 0) {
        snprintf(msg, sizeof msg, "%s 的 %s 长度 必须是 16 字节的整数倍，实际是 %zu 字节", name, what, dlen);
        hy_error(msg);
    }
    nr = hy_aria_keys(key, (int)klen, ek);
    hex = (char *)malloc(dlen * 2 + 1);
    if (!hex) hy_error("Aria 的 结果 超出内存");
    for (off = 0; off < dlen; off += 16) {
        unsigned char b[16];
        int i;
        if (dec) hy_aria_dec_block(data + off, b, ek, nr);
        else hy_aria_enc_block(data + off, b, ek, nr);
        for (i = 0; i < 16; i++) snprintf(hex + 2 * (off + (size_t)i), 3, "%02x", b[i]);
    }
    hex[dlen * 2] = 0;
    free(data);
    free(key);
    return hy_str_own(hex);
}

static HyVal hy_aria_enc(HyVal dv, HyVal kv) { return hy_aria_run(dv, kv, "Aria_加密", 0); }
static HyVal hy_aria_dec(HyVal dv, HyVal kv) { return hy_aria_run(dv, kv, "Aria_解密", 1); }

/* T563：SEED（RFC 4269）——ECB，128 位分组 / 128 位密钥 / 16 轮 Feistel。
   只存两张 8x8 S 盒（S0/S1），四张 SS 盒按 RFC 掩板在初始化时派生。 */
static const unsigned char hy_seed_s0[256] = {
    0xA9, 0x85, 0xD6, 0xD3, 0x54, 0x1D, 0xAC, 0x25, 0x5D, 0x43, 0x18, 0x1E,
    0x51, 0xFC, 0xCA, 0x63, 0x28, 0x44, 0x20, 0x9D, 0xE0, 0xE2, 0xC8, 0x17,
    0xA5, 0x8F, 0x03, 0x7B, 0xBB, 0x13, 0xD2, 0xEE, 0x70, 0x8C, 0x3F, 0xA8,
    0x32, 0xDD, 0xF6, 0x74, 0xEC, 0x95, 0x0B, 0x57, 0x5C, 0x5B, 0xBD, 0x01,
    0x24, 0x1C, 0x73, 0x98, 0x10, 0xCC, 0xF2, 0xD9, 0x2C, 0xE7, 0x72, 0x83,
    0x9B, 0xD1, 0x86, 0xC9, 0x60, 0x50, 0xA3, 0xEB, 0x0D, 0xB6, 0x9E, 0x4F,
    0xB7, 0x5A, 0xC6, 0x78, 0xA6, 0x12, 0xAF, 0xD5, 0x61, 0xC3, 0xB4, 0x41,
    0x52, 0x7D, 0x8D, 0x08, 0x1F, 0x99, 0x00, 0x19, 0x04, 0x53, 0xF7, 0xE1,
    0xFD, 0x76, 0x2F, 0x27, 0xB0, 0x8B, 0x0E, 0xAB, 0xA2, 0x6E, 0x93, 0x4D,
    0x69, 0x7C, 0x09, 0x0A, 0xBF, 0xEF, 0xF3, 0xC5, 0x87, 0x14, 0xFE, 0x64,
    0xDE, 0x2E, 0x4B, 0x1A, 0x06, 0x21, 0x6B, 0x66, 0x02, 0xF5, 0x92, 0x8A,
    0x0C, 0xB3, 0x7E, 0xD0, 0x7A, 0x47, 0x96, 0xE5, 0x26, 0x80, 0xAD, 0xDF,
    0xA1, 0x30, 0x37, 0xAE, 0x36, 0x15, 0x22, 0x38, 0xF4, 0xA7, 0x45, 0x4C,
    0x81, 0xE9, 0x84, 0x97, 0x35, 0xCB, 0xCE, 0x3C, 0x71, 0x11, 0xC7, 0x89,
    0x75, 0xFB, 0xDA, 0xF8, 0x94, 0x59, 0x82, 0xC4, 0xFF, 0x49, 0x39, 0x67,
    0xC0, 0xCF, 0xD7, 0xB8, 0x0F, 0x8E, 0x42, 0x23, 0x91, 0x6C, 0xDB, 0xA4,
    0x34, 0xF1, 0x48, 0xC2, 0x6F, 0x3D, 0x2D, 0x40, 0xBE, 0x3E, 0xBC, 0xC1,
    0xAA, 0xBA, 0x4E, 0x55, 0x3B, 0xDC, 0x68, 0x7F, 0x9C, 0xD8, 0x4A, 0x56,
    0x77, 0xA0, 0xED, 0x46, 0xB5, 0x2B, 0x65, 0xFA, 0xE3, 0xB9, 0xB1, 0x9F,
    0x5E, 0xF9, 0xE6, 0xB2, 0x31, 0xEA, 0x6D, 0x5F, 0xE4, 0xF0, 0xCD, 0x88,
    0x16, 0x3A, 0x58, 0xD4, 0x62, 0x29, 0x07, 0x33, 0xE8, 0x1B, 0x05, 0x79,
    0x90, 0x6A, 0x2A, 0x9A,
};
static const unsigned char hy_seed_s1[256] = {
    0x38, 0xE8, 0x2D, 0xA6, 0xCF, 0xDE, 0xB3, 0xB8, 0xAF, 0x60, 0x55, 0xC7,
    0x44, 0x6F, 0x6B, 0x5B, 0xC3, 0x62, 0x33, 0xB5, 0x29, 0xA0, 0xE2, 0xA7,
    0xD3, 0x91, 0x11, 0x06, 0x1C, 0xBC, 0x36, 0x4B, 0xEF, 0x88, 0x6C, 0xA8,
    0x17, 0xC4, 0x16, 0xF4, 0xC2, 0x45, 0xE1, 0xD6, 0x3F, 0x3D, 0x8E, 0x98,
    0x28, 0x4E, 0xF6, 0x3E, 0xA5, 0xF9, 0x0D, 0xDF, 0xD8, 0x2B, 0x66, 0x7A,
    0x27, 0x2F, 0xF1, 0x72, 0x42, 0xD4, 0x41, 0xC0, 0x73, 0x67, 0xAC, 0x8B,
    0xF7, 0xAD, 0x80, 0x1F, 0xCA, 0x2C, 0xAA, 0x34, 0xD2, 0x0B, 0xEE, 0xE9,
    0x5D, 0x94, 0x18, 0xF8, 0x57, 0xAE, 0x08, 0xC5, 0x13, 0xCD, 0x86, 0xB9,
    0xFF, 0x7D, 0xC1, 0x31, 0xF5, 0x8A, 0x6A, 0xB1, 0xD1, 0x20, 0xD7, 0x02,
    0x22, 0x04, 0x68, 0x71, 0x07, 0xDB, 0x9D, 0x99, 0x61, 0xBE, 0xE6, 0x59,
    0xDD, 0x51, 0x90, 0xDC, 0x9A, 0xA3, 0xAB, 0xD0, 0x81, 0x0F, 0x47, 0x1A,
    0xE3, 0xEC, 0x8D, 0xBF, 0x96, 0x7B, 0x5C, 0xA2, 0xA1, 0x63, 0x23, 0x4D,
    0xC8, 0x9E, 0x9C, 0x3A, 0x0C, 0x2E, 0xBA, 0x6E, 0x9F, 0x5A, 0xF2, 0x92,
    0xF3, 0x49, 0x78, 0xCC, 0x15, 0xFB, 0x70, 0x75, 0x7F, 0x35, 0x10, 0x03,
    0x64, 0x6D, 0xC6, 0x74, 0xD5, 0xB4, 0xEA, 0x09, 0x76, 0x19, 0xFE, 0x40,
    0x12, 0xE0, 0xBD, 0x05, 0xFA, 0x01, 0xF0, 0x2A, 0x5E, 0xA9, 0x56, 0x43,
    0x85, 0x14, 0x89, 0x9B, 0xB0, 0xE5, 0x48, 0x79, 0x97, 0xFC, 0x1E, 0x82,
    0x21, 0x8C, 0x1B, 0x5F, 0x77, 0x54, 0xB2, 0x1D, 0x25, 0x4F, 0x00, 0x46,
    0xED, 0x58, 0x52, 0xEB, 0x7E, 0xDA, 0xC9, 0xFD, 0x30, 0x95, 0x65, 0x3C,
    0xB6, 0xE4, 0xBB, 0x7C, 0x0E, 0x50, 0x39, 0x26, 0x32, 0x84, 0x69, 0x93,
    0x37, 0xE7, 0x24, 0xA4, 0xCB, 0x53, 0x0A, 0x87, 0xD9, 0x4C, 0x83, 0x8F,
    0xCE, 0x3B, 0x4A, 0xB7,
};

static unsigned int hy_seed_ss0[256], hy_seed_ss1[256], hy_seed_ss2[256], hy_seed_ss3[256];
static int hy_seed_ready = 0;
static const unsigned int hy_seed_kc[16] = {
    0x9E3779B9U, 0x3C6EF373U, 0x78DDE6E6U, 0xF1BBCDCCU,
    0xE3779B99U, 0xC6EF3733U, 0x8DDE6E67U, 0x1BBCDCCFU,
    0x3779B99EU, 0x6EF3733CU, 0xDDE6E678U, 0xBBCDCCF1U,
    0x779B99E3U, 0xEF3733C6U, 0xDE6E678DU, 0xBCDCCF1BU
};

static void hy_seed_init(void) {
    int i;
    if (hy_seed_ready) return;
    for (i = 0; i < 256; i++) {
        unsigned int a = hy_seed_s0[i], b = hy_seed_s1[i];
        hy_seed_ss0[i] = ((a & 0x3FU) << 24) | ((a & 0xCFU) << 16) | ((a & 0xF3U) << 8) | (a & 0xFCU);
        hy_seed_ss1[i] = ((b & 0xFCU) << 24) | ((b & 0x3FU) << 16) | ((b & 0xCFU) << 8) | (b & 0xF3U);
        hy_seed_ss2[i] = ((a & 0xF3U) << 24) | ((a & 0xFCU) << 16) | ((a & 0x3FU) << 8) | (a & 0xCFU);
        hy_seed_ss3[i] = ((b & 0xCFU) << 24) | ((b & 0xF3U) << 16) | ((b & 0xFCU) << 8) | (b & 0x3FU);
    }
    hy_seed_ready = 1;
}

static unsigned int hy_seed_g(unsigned int x) {
    return hy_seed_ss0[x & 0xFFU] ^ hy_seed_ss1[(x >> 8) & 0xFFU]
         ^ hy_seed_ss2[(x >> 16) & 0xFFU] ^ hy_seed_ss3[(x >> 24) & 0xFFU];
}

static void hy_seed_keys(const unsigned char *key, unsigned int *ek) {
    unsigned int k0, k1, k2, k3, a, b;
    int i;
    k0 = ((unsigned int)key[0] << 24) | ((unsigned int)key[1] << 16) | ((unsigned int)key[2] << 8) | (unsigned int)key[3];
    k1 = ((unsigned int)key[4] << 24) | ((unsigned int)key[5] << 16) | ((unsigned int)key[6] << 8) | (unsigned int)key[7];
    k2 = ((unsigned int)key[8] << 24) | ((unsigned int)key[9] << 16) | ((unsigned int)key[10] << 8) | (unsigned int)key[11];
    k3 = ((unsigned int)key[12] << 24) | ((unsigned int)key[13] << 16) | ((unsigned int)key[14] << 8) | (unsigned int)key[15];
    hy_seed_init();
    for (i = 0; i < 16; i++) {
        ek[2 * i] = hy_seed_g(k0 + k2 - hy_seed_kc[i]);
        ek[2 * i + 1] = hy_seed_g(k1 - k3 + hy_seed_kc[i]);
        if (i % 2 == 0) {
            a = k0; b = k1;
            k0 = (a >> 8) | (b << 24);
            k1 = (b >> 8) | (a << 24);
        } else {
            a = k2; b = k3;
            k2 = (a << 8) | (b >> 24);
            k3 = (b << 8) | (a >> 24);
        }
    }
}

static void hy_seed_xor_f(unsigned int *l0, unsigned int *l1,
                          unsigned int r0, unsigned int r1,
                          unsigned int k0, unsigned int k1) {
    unsigned int t0, t1, gx;
    t0 = r0 ^ k0;
    t1 = r1 ^ k1;
    t1 ^= t0;
    t1 = hy_seed_g(t1);
    t0 += t1;
    gx = hy_seed_g(t0);
    t1 += gx;
    t1 = hy_seed_g(t1);
    t0 = gx + t1;
    *l0 ^= t0;
    *l1 ^= t1;
}

static void hy_seed_block(const unsigned char *in, unsigned char *out, const unsigned int *ek, int dec) {
    unsigned int l0, l1, r0, r1, t0, t1;
    int i, base;
    l0 = ((unsigned int)in[0] << 24) | ((unsigned int)in[1] << 16) | ((unsigned int)in[2] << 8) | (unsigned int)in[3];
    l1 = ((unsigned int)in[4] << 24) | ((unsigned int)in[5] << 16) | ((unsigned int)in[6] << 8) | (unsigned int)in[7];
    r0 = ((unsigned int)in[8] << 24) | ((unsigned int)in[9] << 16) | ((unsigned int)in[10] << 8) | (unsigned int)in[11];
    r1 = ((unsigned int)in[12] << 24) | ((unsigned int)in[13] << 16) | ((unsigned int)in[14] << 8) | (unsigned int)in[15];
    for (i = 0; i < 15; i++) {
        base = dec ? (15 - i) : i;
        hy_seed_xor_f(&l0, &l1, r0, r1, ek[2 * base], ek[2 * base + 1]);
        t0 = l0; t1 = l1;
        l0 = r0; l1 = r1;
        r0 = t0; r1 = t1;
    }
    base = dec ? 0 : 15;
    hy_seed_xor_f(&l0, &l1, r0, r1, ek[2 * base], ek[2 * base + 1]);
    out[0] = (unsigned char)(l0 >> 24); out[1] = (unsigned char)(l0 >> 16);
    out[2] = (unsigned char)(l0 >> 8);  out[3] = (unsigned char)l0;
    out[4] = (unsigned char)(l1 >> 24); out[5] = (unsigned char)(l1 >> 16);
    out[6] = (unsigned char)(l1 >> 8);  out[7] = (unsigned char)l1;
    out[8] = (unsigned char)(r0 >> 24); out[9] = (unsigned char)(r0 >> 16);
    out[10] = (unsigned char)(r0 >> 8); out[11] = (unsigned char)r0;
    out[12] = (unsigned char)(r1 >> 24); out[13] = (unsigned char)(r1 >> 16);
    out[14] = (unsigned char)(r1 >> 8); out[15] = (unsigned char)r1;
}

static HyVal hy_seed_run(HyVal dv, HyVal kv, const char *name, int dec) {
    unsigned char *data = NULL, *key = NULL;
    size_t dlen = 0, klen = 0, off;
    const char *what = dec ? "密文" : "明文";
    unsigned int ek[32];
    char msg[192];
    char *hex;
    int i;
    hy_des_parse_hex(dv, name, what, &data, &dlen);
    hy_des_parse_hex(kv, name, "密钥", &key, &klen);
    if (klen != 16) {
        snprintf(msg, sizeof msg, "%s 的 密钥 长度 必须是 16 字节，实际是 %zu 字节", name, klen);
        hy_error(msg);
    }
    if (dlen % 16 != 0) {
        snprintf(msg, sizeof msg, "%s 的 %s 长度 必须是 16 字节的整数倍，实际是 %zu 字节", name, what, dlen);
        hy_error(msg);
    }
    hy_seed_keys(key, ek);
    hex = (char *)malloc(dlen * 2 + 1);
    if (!hex) hy_error("Seed 的 结果 超出内存");
    for (off = 0; off < dlen; off += 16) {
        unsigned char b[16];
        hy_seed_block(data + off, b, ek, dec);
        for (i = 0; i < 16; i++) snprintf(hex + 2 * (off + (size_t)i), 3, "%02x", b[i]);
    }
    hex[dlen * 2] = 0;
    free(data);
    free(key);
    return hy_str_own(hex);
}

static HyVal hy_seed_enc(HyVal dv, HyVal kv) { return hy_seed_run(dv, kv, "Seed_加密", 0); }
static HyVal hy_seed_dec(HyVal dv, HyVal kv) { return hy_seed_run(dv, kv, "Seed_解密", 1); }

/* T369：AES-128（FIPS 197），ECB 模式、不做分块填充；密钥 16 字节（32 位十六进制），
   数据必须是 16 字节的整数倍；输出小写十六进制。S 盒按 GF(2^8) 逆元 + 仿射变换现算，
   逆 S 盒由正盒反查（与解释器同一算法，避免手抄常量表）。 */
static unsigned char hy_aes_sbox[256];
static unsigned char hy_aes_invs[256];
static int hy_aes_ready = 0;

static unsigned char hy_aes_mul(unsigned char a, unsigned char b) {
    unsigned char r = 0;
    while (b) {
        if (b & 1) r = (unsigned char)(r ^ a);
        unsigned char hi = (unsigned char)(a & 0x80);
        a = (unsigned char)(a << 1);
        if (hi) a = (unsigned char)(a ^ 0x1B);
        b >>= 1;
    }
    return r;
}

static unsigned char hy_aes_rot1(unsigned char v) {
    return (unsigned char)(((v << 1) & 0xFF) | (v >> 7));
}

static void hy_aes_init(void) {
    if (hy_aes_ready) return;
    hy_aes_ready = 1;
    for (int x = 0; x < 256; ++x) {
        unsigned char v = 1, base = (unsigned char)x;
        int e = 254;
        while (e) {
            if (e & 1) v = hy_aes_mul(v, base);
            base = hy_aes_mul(base, base);
            e >>= 1;
        }
        if (x == 0) v = 0;
        unsigned char r = v, s = v;
        for (int k = 0; k < 4; ++k) { r = hy_aes_rot1(r); s = (unsigned char)(s ^ r); }
        s = (unsigned char)(s ^ 0x63);
        hy_aes_sbox[x] = s;
        hy_aes_invs[s] = (unsigned char)x;
    }
}

static void hy_aes_keys(const unsigned char key[16], unsigned char w[176]) {
    unsigned char tmp[4];
    for (int i = 0; i < 16; ++i) w[i] = key[i];
    unsigned char rcon = 1;
    for (int i = 4; i < 44; ++i) {
        for (int j = 0; j < 4; ++j) tmp[j] = w[4 * (i - 1) + j];
        if (i % 4 == 0) {
            unsigned char first = tmp[0];
            tmp[0] = (unsigned char)(hy_aes_sbox[tmp[1]] ^ rcon);
            tmp[1] = hy_aes_sbox[tmp[2]];
            tmp[2] = hy_aes_sbox[tmp[3]];
            tmp[3] = hy_aes_sbox[first];
            rcon = hy_aes_mul(rcon, 2);
        }
        for (int j = 0; j < 4; ++j)
            w[4 * i + j] = (unsigned char)(w[4 * (i - 4) + j] ^ tmp[j]);
    }
}

static void hy_aes_shift(unsigned char st[16], int inv) {
    unsigned char out[16];
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r)
            out[4 * c + r] = st[4 * ((inv ? (c - r + 4) : (c + r)) % 4) + r];
    memcpy(st, out, 16);
}

static void hy_aes_mix(unsigned char st[16], int inv) {
    static const unsigned char enc[4] = {2, 3, 1, 1};
    static const unsigned char dec[4] = {14, 11, 13, 9};
    for (int c = 0; c < 4; ++c) {
        unsigned char a[4];
        for (int i = 0; i < 4; ++i) a[i] = st[4 * c + i];
        for (int i = 0; i < 4; ++i) {
            unsigned char v = 0;
            for (int j = 0; j < 4; ++j) {
                unsigned char k = inv ? dec[(j - i + 4) % 4] : enc[(j - i + 4) % 4];
                v ^= (k == 1) ? a[j] : hy_aes_mul(a[j], k);
            }
            st[4 * c + i] = v;
        }
    }
}

static void hy_aes_block(const unsigned char in[16], const unsigned char w[176], int dec,
                         unsigned char out[16]) {
    unsigned char st[16];
    memcpy(st, in, 16);
    if (!dec) {
        for (int i = 0; i < 16; ++i) st[i] ^= w[i];
        for (int rnd = 1; rnd <= 9; ++rnd) {
            for (int i = 0; i < 16; ++i) st[i] = hy_aes_sbox[st[i]];
            hy_aes_shift(st, 0);
            hy_aes_mix(st, 0);
            for (int i = 0; i < 16; ++i) st[i] ^= w[16 * rnd + i];
        }
        for (int i = 0; i < 16; ++i) st[i] = hy_aes_sbox[st[i]];
        hy_aes_shift(st, 0);
        for (int i = 0; i < 16; ++i) st[i] ^= w[160 + i];
    } else {
        for (int i = 0; i < 16; ++i) st[i] ^= w[160 + i];
        for (int rnd = 9; rnd >= 1; --rnd) {
            hy_aes_shift(st, 1);
            for (int i = 0; i < 16; ++i) st[i] = hy_aes_invs[st[i]];
            for (int i = 0; i < 16; ++i) st[i] ^= w[16 * rnd + i];
            hy_aes_mix(st, 1);
        }
        hy_aes_shift(st, 1);
        for (int i = 0; i < 16; ++i) st[i] = hy_aes_invs[st[i]];
        for (int i = 0; i < 16; ++i) st[i] ^= w[i];
    }
    memcpy(out, st, 16);
}

static unsigned char *hy_aes_parse_hex(HyVal v, const char *name, const char *what,
                                       size_t *out_n, int block) {
    char nm[160], msg[220];
    snprintf(nm, sizeof nm, "%s 的 %s", name, what);
    const char *s = hy_need_str(v, nm);
    size_t len = strlen(s);
    if (len % 2) {
        snprintf(msg, sizeof msg, "%s 的 %s 长度 必须是偶数位十六进制，实际是 %zu", name, what, len);
        hy_error(msg);
    }
    for (size_t i = 0; i < len; ++i)
        if (hy_sm4_hexval((unsigned char)s[i]) < 0) {
            snprintf(msg, sizeof msg, "%s 的 %s 含非十六进制字符（位置 %zu）", name, what, i);
            hy_error(msg);
        }
    size_t n = len / 2;
    if (block) {
        if (n == 0) {
            snprintf(msg, sizeof msg, "%s 的 %s 不能为空（至少 1 个 16 字节分组）", name, what);
            hy_error(msg);
        }
        if (n % 16) {
            snprintf(msg, sizeof msg, "%s 的 %s 长度 必须是 16 字节的整数倍，实际是 %zu 字节", name, what, n);
            hy_error(msg);
        }
    }
    unsigned char *buf = (unsigned char *)malloc(n ? n : 1);
    if (!buf) hy_error("AES128 的 缓冲区 超出内存");
    for (size_t i = 0; i < n; ++i)
        buf[i] = (unsigned char)(hy_sm4_hexval((unsigned char)s[2 * i]) * 16
                               + hy_sm4_hexval((unsigned char)s[2 * i + 1]));
    *out_n = n;
    return buf;
}

static HyVal hy_aes128_run(HyVal kv, HyVal dv, const char *name, int dec) {
    char msg[220];
    hy_aes_init();
    size_t kn = 0, dn = 0;
    unsigned char *key = hy_aes_parse_hex(kv, name, "密钥", &kn, 0);
    if (kn != 16) {
        snprintf(msg, sizeof msg, "%s 的 密钥 长度 必须是 32 位十六进制（16 字节），实际是 %zu 字节", name, kn);
        hy_error(msg);
    }
    unsigned char *data = hy_aes_parse_hex(dv, name, "数据", &dn, 1);
    unsigned char w[176];
    hy_aes_keys(key, w);
    char *hex = (char *)malloc(2 * dn + 1);
    if (!hex) hy_error("AES128 的 结果 超出内存");
    for (size_t off = 0; off < dn; off += 16) {
        unsigned char out[16];
        hy_aes_block(data + off, w, dec, out);
        for (int i = 0; i < 16; ++i) snprintf(hex + 2 * (off + (size_t)i), 3, "%02x", out[i]);
    }
    hex[2 * dn] = 0;
    return hy_str_own(hex);
}

static HyVal hy_aes128_enc(HyVal kv, HyVal dv) { return hy_aes128_run(kv, dv, "AES128_加密", 0); }
static HyVal hy_aes128_dec(HyVal kv, HyVal dv) { return hy_aes128_run(kv, dv, "AES128_解密", 1); }

/* T369：AES 通用分组（ECB / CBC，都不做填充），密钥 16 / 24 / 32 字节。
   与 T365 的 hy_aes_keys/hy_aes_block 是同一算法，只是把 nk/轮数参数化（FIPS 197 密钥扩展通用式：
   nk = 4/6/8、nr = nk + 6、扩展字 4*(nr+1)；AES-256 在 i % nk == 4 时多做一次 SubWord）。 */
static void hy_aes_keys_gen(const unsigned char *key, int nk, unsigned char *w, int nr) {
    unsigned char tmp[4];
    for (int i = 0; i < 4 * nk; ++i) w[i] = key[i];
    unsigned char rcon = 1;
    for (int i = nk; i < 4 * (nr + 1); ++i) {
        for (int j = 0; j < 4; ++j) tmp[j] = w[4 * (i - 1) + j];
        if (i % nk == 0) {
            unsigned char first = tmp[0];
            tmp[0] = (unsigned char)(hy_aes_sbox[tmp[1]] ^ rcon);
            tmp[1] = hy_aes_sbox[tmp[2]];
            tmp[2] = hy_aes_sbox[tmp[3]];
            tmp[3] = hy_aes_sbox[first];
            rcon = hy_aes_mul(rcon, 2);
        } else if (nk > 6 && i % nk == 4) {
            for (int j = 0; j < 4; ++j) tmp[j] = hy_aes_sbox[tmp[j]];
        }
        for (int j = 0; j < 4; ++j)
            w[4 * i + j] = (unsigned char)(w[4 * (i - nk) + j] ^ tmp[j]);
    }
}

static void hy_aes_block_gen(const unsigned char in[16], const unsigned char *w, int nr,
                             int dec, unsigned char out[16]) {
    unsigned char st[16];
    memcpy(st, in, 16);
    if (!dec) {
        for (int i = 0; i < 16; ++i) st[i] ^= w[i];
        for (int rnd = 1; rnd < nr; ++rnd) {
            for (int i = 0; i < 16; ++i) st[i] = hy_aes_sbox[st[i]];
            hy_aes_shift(st, 0);
            hy_aes_mix(st, 0);
            for (int i = 0; i < 16; ++i) st[i] ^= w[16 * rnd + i];
        }
        for (int i = 0; i < 16; ++i) st[i] = hy_aes_sbox[st[i]];
        hy_aes_shift(st, 0);
        for (int i = 0; i < 16; ++i) st[i] ^= w[16 * nr + i];
    } else {
        for (int i = 0; i < 16; ++i) st[i] ^= w[16 * nr + i];
        for (int rnd = nr - 1; rnd >= 1; --rnd) {
            hy_aes_shift(st, 1);
            for (int i = 0; i < 16; ++i) st[i] = hy_aes_invs[st[i]];
            for (int i = 0; i < 16; ++i) st[i] ^= w[16 * rnd + i];
            hy_aes_mix(st, 1);
        }
        hy_aes_shift(st, 1);
        for (int i = 0; i < 16; ++i) st[i] = hy_aes_invs[st[i]];
        for (int i = 0; i < 16; ++i) st[i] ^= w[i];
    }
    memcpy(out, st, 16);
}

static HyVal hy_aes_gen_run(HyVal kv, HyVal dv, HyVal ivv, const char *name, int dec, int cbc) {
    char msg[220];
    hy_aes_init();
    size_t kn = 0, dn = 0, vn = 0;
    unsigned char *key = hy_aes_parse_hex(kv, name, "密钥", &kn, 0);
    if (kn != 16 && kn != 24 && kn != 32) {
        snprintf(msg, sizeof msg, "%s 的 密钥 长度 必须是 16 / 24 / 32 字节，实际是 %zu 字节", name, kn);
        hy_error(msg);
    }
    unsigned char *data = hy_aes_parse_hex(dv, name, "数据", &dn, 1);
    unsigned char *iv = NULL;
    if (cbc) {
        iv = hy_aes_parse_hex(ivv, name, "向量", &vn, 0);
        if (vn != 16) {
            snprintf(msg, sizeof msg, "%s 的 向量 长度 必须是 32 位十六进制（16 字节），实际是 %zu 字节", name, vn);
            hy_error(msg);
        }
    }
    int nk = (int)(kn / 4), nr = nk + 6;
    unsigned char w[240];
    hy_aes_keys_gen(key, nk, w, nr);
    char *hex = (char *)malloc(2 * dn + 1);
    if (!hex) hy_error("AES 的 结果 超出内存");
    unsigned char chain[16];
    if (cbc) memcpy(chain, iv, 16);
    for (size_t off = 0; off < dn; off += 16) {
        unsigned char blk[16], out[16];
        memcpy(blk, data + off, 16);
        if (cbc && !dec)
            for (int i = 0; i < 16; ++i) blk[i] = (unsigned char)(blk[i] ^ chain[i]);
        hy_aes_block_gen(blk, w, nr, dec, out);
        if (cbc && dec) {
            for (int i = 0; i < 16; ++i) out[i] = (unsigned char)(out[i] ^ chain[i]);
            memcpy(chain, data + off, 16);
        } else if (cbc) {
            memcpy(chain, out, 16);
        }
        for (int i = 0; i < 16; ++i) snprintf(hex + 2 * (off + (size_t)i), 3, "%02x", out[i]);
    }
    hex[2 * dn] = 0;
    return hy_str_own(hex);
}

static HyVal hy_aesg_ecb_enc(HyVal kv, HyVal dv) { return hy_aes_gen_run(kv, dv, dv, "AES通用_ECB加密", 0, 0); }
static HyVal hy_aesg_ecb_dec(HyVal kv, HyVal dv) { return hy_aes_gen_run(kv, dv, dv, "AES通用_ECB解密", 1, 0); }
static HyVal hy_aesg_cbc_enc(HyVal kv, HyVal dv, HyVal iv) { return hy_aes_gen_run(kv, dv, iv, "AES通用_CBC加密", 0, 1); }
static HyVal hy_aesg_cbc_dec(HyVal kv, HyVal dv, HyVal iv) { return hy_aes_gen_run(kv, dv, iv, "AES通用_CBC解密", 1, 1); }

/* T519：AES-CMAC（NIST SP 800-38B / RFC 4493）。密钥 16 / 24 / 32 字节，消息 0 字节起任意长度（十六进制文本），
   返回 32 位十六进制标签。子密钥 L = AES_K(0^128)，K1 = L·x、K2 = K1·x（GF(2^128)，规约常量 0x87）；
   完整末块 XOR K1，不完整末块补 10…0 后 XOR K2；CBC-MAC 初值全零，取最后一组。 */
static void hy_cmac_dbl(const unsigned char in[16], unsigned char out[16]) {
    for (int i = 0; i < 15; ++i)
        out[i] = (unsigned char)(((in[i] << 1) | (in[i + 1] >> 7)) & 0xFF);
    out[15] = (unsigned char)((in[15] << 1) & 0xFF);
    if (in[0] & 0x80) out[15] ^= 0x87;
}

static HyVal hy_aes_cmac(HyVal kv, HyVal mv) {
    char msg[220];
    hy_aes_init();
    size_t kn = 0, mn = 0;
    unsigned char *key = hy_aes_parse_hex(kv, "AES_CMAC", "密钥", &kn, 0);
    if (kn != 16 && kn != 24 && kn != 32) {
        snprintf(msg, sizeof msg, "AES_CMAC 的 密钥 长度 必须是 16 / 24 / 32 字节，实际是 %zu 字节", kn);
        hy_error(msg);
    }
    unsigned char *m = hy_aes_parse_hex(mv, "AES_CMAC", "消息", &mn, 0);
    int nk = (int)(kn / 4), nr = nk + 6;
    unsigned char w[240];
    hy_aes_keys_gen(key, nk, w, nr);
    unsigned char zero[16], l[16], k1[16], k2[16], x[16], tail[16];
    memset(zero, 0, 16);
    hy_aes_block_gen(zero, w, nr, 0, l);
    hy_cmac_dbl(l, k1);
    hy_cmac_dbl(k1, k2);
    size_t blocks = (mn + 15) / 16;
    if (blocks == 0) {
        memset(tail, 0, 16);
        tail[0] = 0x80;
        for (int i = 0; i < 16; ++i) tail[i] ^= k2[i];
        blocks = 1;
    } else if (mn % 16 == 0) {
        memcpy(tail, m + mn - 16, 16);
        for (int i = 0; i < 16; ++i) tail[i] ^= k1[i];
    } else {
        size_t rest = mn - (blocks - 1) * 16;
        memcpy(tail, m + (blocks - 1) * 16, rest);
        tail[rest] = 0x80;
        for (size_t i = rest + 1; i < 16; ++i) tail[i] = 0;
        for (int i = 0; i < 16; ++i) tail[i] ^= k2[i];
    }
    memset(x, 0, 16);
    for (size_t b = 0; b + 1 < blocks; ++b) {
        unsigned char blk[16];
        for (int i = 0; i < 16; ++i) blk[i] = (unsigned char)(x[i] ^ m[16 * b + i]);
        hy_aes_block_gen(blk, w, nr, 0, x);
    }
    unsigned char blk[16], out[16];
    for (int i = 0; i < 16; ++i) blk[i] = (unsigned char)(x[i] ^ tail[i]);
    hy_aes_block_gen(blk, w, nr, 0, out);
    char *hex = (char *)malloc(33);
    if (!hex) hy_error("AES_CMAC 的 结果 超出内存");
    for (int i = 0; i < 16; ++i) snprintf(hex + 2 * i, 3, "%02x", out[i]);
    return hy_str_own(hex);
}

/* T375：AES-GCM（NIST SP 800-38D）。密钥 16 / 24 / 32 字节；明文任意字节（不要求 16 倍数）；
   向量 1..N 字节（96 位走 J0 = 向量||0x00000001，其它长度走 J0 = GHASH(向量) 的通用路径）；
   附加数据可空。加密返回「密文 + 16 字节标签」十六进制；解密先校验标签再返回明文。
   GHASH 的 GF(2^128) 乘法按「高位起逐位平移 + 规约多项式」现算，规约常量 0xE1 << 120。 */
static unsigned __int128 hy_gcm_mul(unsigned __int128 x, unsigned __int128 y) {
    unsigned __int128 z = 0, v = y;
    for (int i = 127; i >= 0; --i) {
        if ((x >> i) & 1) z ^= v;
        if (v & 1) v = (v >> 1) ^ (((unsigned __int128)0xE1) << 120);
        else v >>= 1;
    }
    return z;
}

static unsigned __int128 hy_gcm_block128(const unsigned char *p, size_t n) {
    unsigned __int128 v = 0;
    for (size_t i = 0; i < 16; ++i) v = (v << 8) | (unsigned __int128)(i < n ? p[i] : 0);
    return v;
}

static unsigned __int128 hy_gcm_ghash(unsigned __int128 h, const unsigned char *a, size_t an,
                                      const unsigned char *c, size_t cn) {
    unsigned __int128 y = 0;
    for (size_t off = 0; off < an; off += 16) {
        size_t n = an - off < 16 ? an - off : 16;
        y = hy_gcm_mul(y ^ hy_gcm_block128(a + off, n), h);
    }
    for (size_t off = 0; off < cn; off += 16) {
        size_t n = cn - off < 16 ? cn - off : 16;
        y = hy_gcm_mul(y ^ hy_gcm_block128(c + off, n), h);
    }
    y = hy_gcm_mul(y ^ (((unsigned __int128)(an * 8)) << 64 | (unsigned __int128)(cn * 8)), h);
    return y;
}

static unsigned __int128 hy_gcm_j0(unsigned __int128 h, const unsigned char *iv, size_t ivn) {
    if (ivn == 12) {
        unsigned __int128 v = 0;
        for (size_t i = 0; i < 12; ++i) v = (v << 8) | (unsigned __int128)iv[i];
        return (v << 32) | 1;
    }
    unsigned __int128 y = 0;
    for (size_t off = 0; off < ivn; off += 16) {
        size_t n = ivn - off < 16 ? ivn - off : 16;
        y = hy_gcm_mul(y ^ hy_gcm_block128(iv + off, n), h);
    }
    return hy_gcm_mul(y ^ (unsigned __int128)(ivn * 8), h);
}

static HyVal hy_aesgcm_run(HyVal kv, HyVal dv, HyVal ivv, HyVal aadv, const char *name, int dec) {
    char msg[220];
    hy_aes_init();
    size_t kn = 0, dn = 0, vn = 0, an = 0;
    unsigned char *key = hy_aes_parse_hex(kv, name, "密钥", &kn, 0);
    if (kn != 16 && kn != 24 && kn != 32) {
        snprintf(msg, sizeof msg, "%s 的 密钥 长度 必须是 16 / 24 / 32 字节，实际是 %zu 字节", name, kn);
        hy_error(msg);
    }
    unsigned char *data = hy_aes_parse_hex(dv, name, dec ? "密文与标签" : "明文", &dn, 0);
    if (dec && dn < 16) {
        snprintf(msg, sizeof msg, "%s 的 密文与标签 长度 至少 16 字节（标签占 16 字节），实际是 %zu 字节", name, dn);
        hy_error(msg);
    }
    unsigned char *iv = hy_aes_parse_hex(ivv, name, "向量", &vn, 0);
    if (vn == 0) {
        snprintf(msg, sizeof msg, "%s 的 向量 不能为空（至少 1 字节）", name);
        hy_error(msg);
    }
    unsigned char *aad = hy_aes_parse_hex(aadv, name, "附加数据", &an, 0);
    int nk = (int)(kn / 4), nr = nk + 6;
    unsigned char w[240];
    hy_aes_keys_gen(key, nk, w, nr);
    unsigned char zero[16];
    memset(zero, 0, 16);
    unsigned char ib[16];
    hy_aes_block_gen(zero, w, nr, 0, ib);
    unsigned __int128 h = hy_gcm_block128(ib, 16);
    unsigned __int128 j0 = hy_gcm_j0(h, iv, vn);
    size_t sn = dec ? dn - 16 : dn;
    unsigned char *out = (unsigned char *)malloc(sn ? sn : 1);
    if (!out) hy_error("AESGCM 的 结果 超出内存");
    unsigned long long ctr = (unsigned long long)(j0 & 0xFFFFFFFFULL);
    unsigned __int128 base = j0 & ~((unsigned __int128)0xFFFFFFFFULL);
    for (size_t off = 0; off < sn; off += 16) {
        ctr = (ctr + 1) & 0xFFFFFFFFULL;
        unsigned __int128 cv = base | (unsigned __int128)ctr;
        unsigned char cb[16];
        for (int i = 15; i >= 0; --i, cv >>= 8) cb[i] = (unsigned char)(cv & 0xFF);
        unsigned char ks[16];
        hy_aes_block_gen(cb, w, nr, 0, ks);
        size_t n = sn - off < 16 ? sn - off : 16;
        for (size_t i = 0; i < n; ++i) out[off + i] = (unsigned char)(data[off + i] ^ ks[i]);
    }
    unsigned char jb[16];
    unsigned __int128 jv = j0;
    for (int i = 15; i >= 0; --i, jv >>= 8) jb[i] = (unsigned char)(jv & 0xFF);
    unsigned char jenc[16];
    hy_aes_block_gen(jb, w, nr, 0, jenc);
    unsigned __int128 tagv;
    if (dec) {
        tagv = hy_gcm_ghash(h, aad, an, data, sn) ^ hy_gcm_block128(jenc, 16);
        unsigned __int128 t2 = hy_gcm_block128(data + sn, 16);
        if (tagv != t2) {
            snprintf(msg, sizeof msg, "%s 认证失败：认证标签不匹配（密钥、向量、附加数据或密文被改动）", name);
            hy_error(msg);
        }
        char *hex = (char *)malloc(2 * sn + 1);
        if (!hex) hy_error("AESGCM 的 结果 超出内存");
        for (size_t i = 0; i < sn; ++i) snprintf(hex + 2 * i, 3, "%02x", out[i]);
        hex[2 * sn] = 0;
        return hy_str_own(hex);
    }
    tagv = hy_gcm_ghash(h, aad, an, out, sn) ^ hy_gcm_block128(jenc, 16);
    unsigned char tagb[16];
    unsigned __int128 tv = tagv;
    for (int i = 15; i >= 0; --i, tv >>= 8) tagb[i] = (unsigned char)(tv & 0xFF);
    char *hex = (char *)malloc(2 * sn + 33);
    if (!hex) hy_error("AESGCM 的 结果 超出内存");
    for (size_t i = 0; i < sn; ++i) snprintf(hex + 2 * i, 3, "%02x", out[i]);
    for (int i = 0; i < 16; ++i) snprintf(hex + 2 * sn + 2 * i, 3, "%02x", tagb[i]);
    hex[2 * sn + 32] = 0;
    return hy_str_own(hex);
}

static HyVal hy_aesgcm_enc(HyVal kv, HyVal dv, HyVal ivv, HyVal aadv) {
    return hy_aesgcm_run(kv, dv, ivv, aadv, "AESGCM_加密", 0);
}

static HyVal hy_aesgcm_dec(HyVal kv, HyVal dv, HyVal ivv, HyVal aadv) {
    return hy_aesgcm_run(kv, dv, ivv, aadv, "AESGCM_解密", 1);
}

/* T379：ChaCha20-Poly1305（RFC 8439）。密钥 32 字节、向量 12 字节、计数器 32 位无符号；
   POLY1305(密钥, 消息) 出 16 字节一次性标签；CHACHA20(密钥, 明文, 计数器, 向量) 是纯流加密；
   CHACHA_POLY_加密/解密 是组合 AEAD（密文尾部 16 字节标签）。
   Poly1305 按 poly1305-donna 的 32 位实现：5 个 26 位肢、模 2^130-5，r 的钳位在载入时完成。 */
static unsigned int hy_chacha_rotl(unsigned int v, int n) {
    return (v << n) | (v >> (32 - n));
}

static void hy_chacha_qr(unsigned int *x, int a, int b, int c, int d) {
    x[a] += x[b]; x[d] = hy_chacha_rotl(x[d] ^ x[a], 16);
    x[c] += x[d]; x[b] = hy_chacha_rotl(x[b] ^ x[c], 12);
    x[a] += x[b]; x[d] = hy_chacha_rotl(x[d] ^ x[a], 8);
    x[c] += x[d]; x[b] = hy_chacha_rotl(x[b] ^ x[c], 7);
}

static unsigned int hy_chacha_le32(const unsigned char *p) {
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
           ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

static void hy_chacha_block(const unsigned char *key, unsigned int ctr,
                            const unsigned char *nonce, unsigned char out[64]) {
    unsigned int st[16], x[16];
    st[0] = 0x61707865u; st[1] = 0x3320646eu; st[2] = 0x79622d32u; st[3] = 0x6b206574u;
    for (int i = 0; i < 8; ++i) st[4 + i] = hy_chacha_le32(key + 4 * i);
    st[12] = ctr;
    for (int i = 0; i < 3; ++i) st[13 + i] = hy_chacha_le32(nonce + 4 * i);
    for (int i = 0; i < 16; ++i) x[i] = st[i];
    for (int r = 0; r < 10; ++r) {
        hy_chacha_qr(x, 0, 4, 8, 12);
        hy_chacha_qr(x, 1, 5, 9, 13);
        hy_chacha_qr(x, 2, 6, 10, 14);
        hy_chacha_qr(x, 3, 7, 11, 15);
        hy_chacha_qr(x, 0, 5, 10, 15);
        hy_chacha_qr(x, 1, 6, 11, 12);
        hy_chacha_qr(x, 2, 7, 8, 13);
        hy_chacha_qr(x, 3, 4, 9, 14);
    }
    for (int i = 0; i < 16; ++i) {
        unsigned int v = x[i] + st[i];
        out[4 * i] = (unsigned char)(v & 0xff);
        out[4 * i + 1] = (unsigned char)((v >> 8) & 0xff);
        out[4 * i + 2] = (unsigned char)((v >> 16) & 0xff);
        out[4 * i + 3] = (unsigned char)((v >> 24) & 0xff);
    }
}

static void hy_chacha_xor(const unsigned char *key, unsigned int ctr,
                          const unsigned char *nonce, const unsigned char *in,
                          size_t n, unsigned char *out) {
    unsigned char ks[64];
    for (size_t off = 0; off < n; off += 64) {
        hy_chacha_block(key, ctr + (unsigned int)(off / 64), nonce, ks);
        size_t m = n - off < 64 ? n - off : 64;
        for (size_t i = 0; i < m; ++i) out[off + i] = (unsigned char)(in[off + i] ^ ks[i]);
    }
}

static void hy_poly_init(unsigned int h[5], unsigned int r[5], unsigned int pad[4],
                         const unsigned char *key) {
    h[0] = h[1] = h[2] = h[3] = h[4] = 0;
    r[0] = hy_chacha_le32(key) & 0x3ffffffu;
    r[1] = (hy_chacha_le32(key + 3) >> 2) & 0x3ffff03u;
    r[2] = (hy_chacha_le32(key + 6) >> 4) & 0x3ffc0ffu;
    r[3] = (hy_chacha_le32(key + 9) >> 6) & 0x3f03fffu;
    r[4] = (hy_chacha_le32(key + 12) >> 8) & 0x00fffffu;
    for (int i = 0; i < 4; ++i) pad[i] = hy_chacha_le32(key + 16 + 4 * i);
}

static void hy_poly_blocks(unsigned int h[5], const unsigned int r[5],
                           const unsigned char *m, size_t bytes, unsigned int hibit) {
    const unsigned int r0 = r[0], r1 = r[1], r2 = r[2], r3 = r[3], r4 = r[4];
    const unsigned int s1 = r1 * 5, s2 = r2 * 5, s3 = r3 * 5, s4 = r4 * 5;
    unsigned int h0 = h[0], h1 = h[1], h2 = h[2], h3 = h[3], h4 = h[4];
    unsigned long long d0, d1, d2, d3, d4;
    unsigned int c;
    while (bytes >= 16) {
        h0 += hy_chacha_le32(m) & 0x3ffffffu;
        h1 += (hy_chacha_le32(m + 3) >> 2) & 0x3ffffffu;
        h2 += (hy_chacha_le32(m + 6) >> 4) & 0x3ffffffu;
        h3 += (hy_chacha_le32(m + 9) >> 6) & 0x3ffffffu;
        h4 += (hy_chacha_le32(m + 12) >> 8) | hibit;
        d0 = (unsigned long long)h0 * r0 + (unsigned long long)h1 * s4 +
             (unsigned long long)h2 * s3 + (unsigned long long)h3 * s2 +
             (unsigned long long)h4 * s1;
        d1 = (unsigned long long)h0 * r1 + (unsigned long long)h1 * r0 +
             (unsigned long long)h2 * s4 + (unsigned long long)h3 * s3 +
             (unsigned long long)h4 * s2;
        d2 = (unsigned long long)h0 * r2 + (unsigned long long)h1 * r1 +
             (unsigned long long)h2 * r0 + (unsigned long long)h3 * s4 +
             (unsigned long long)h4 * s3;
        d3 = (unsigned long long)h0 * r3 + (unsigned long long)h1 * r2 +
             (unsigned long long)h2 * r1 + (unsigned long long)h3 * r0 +
             (unsigned long long)h4 * s4;
        d4 = (unsigned long long)h0 * r4 + (unsigned long long)h1 * r3 +
             (unsigned long long)h2 * r2 + (unsigned long long)h3 * r1 +
             (unsigned long long)h4 * r0;
        c = (unsigned int)(d0 >> 26); h0 = (unsigned int)d0 & 0x3ffffffu;
        d1 += c; c = (unsigned int)(d1 >> 26); h1 = (unsigned int)d1 & 0x3ffffffu;
        d2 += c; c = (unsigned int)(d2 >> 26); h2 = (unsigned int)d2 & 0x3ffffffu;
        d3 += c; c = (unsigned int)(d3 >> 26); h3 = (unsigned int)d3 & 0x3ffffffu;
        d4 += c; c = (unsigned int)(d4 >> 26); h4 = (unsigned int)d4 & 0x3ffffffu;
        h0 += c * 5; c = h0 >> 26; h0 &= 0x3ffffffu; h1 += c;
        m += 16;
        bytes -= 16;
    }
    h[0] = h0; h[1] = h1; h[2] = h2; h[3] = h3; h[4] = h4;
}

static void hy_poly_update(unsigned int h[5], const unsigned int r[5],
                           const unsigned char *m, size_t len) {
    if (len >= 16) {
        size_t full = len & ~(size_t)15;
        hy_poly_blocks(h, r, m, full, 1u << 24);
        m += full;
        len -= full;
    }
    if (len) {
        unsigned char buf[16];
        memset(buf, 0, 16);
        memcpy(buf, m, len);
        buf[len] = 1;
        hy_poly_blocks(h, r, buf, 16, 0);
    }
}

static void hy_poly_finish(unsigned int h[5], const unsigned int pad[4],
                           unsigned char mac[16]) {
    unsigned int h0 = h[0], h1 = h[1], h2 = h[2], h3 = h[3], h4 = h[4];
    unsigned int g0, g1, g2, g3, g4, c, mask;
    unsigned long long f0, f1, f2, f3;
    c = h1 >> 26; h1 &= 0x3ffffffu; h2 += c;
    c = h2 >> 26; h2 &= 0x3ffffffu; h3 += c;
    c = h3 >> 26; h3 &= 0x3ffffffu; h4 += c;
    c = h4 >> 26; h4 &= 0x3ffffffu; h0 += c * 5;
    c = h0 >> 26; h0 &= 0x3ffffffu; h1 += c;
    g0 = h0 + 5; c = g0 >> 26; g0 &= 0x3ffffffu;
    g1 = h1 + c; c = g1 >> 26; g1 &= 0x3ffffffu;
    g2 = h2 + c; c = g2 >> 26; g2 &= 0x3ffffffu;
    g3 = h3 + c; c = g3 >> 26; g3 &= 0x3ffffffu;
    g4 = h4 + c - (1u << 26);
    mask = (g4 >> 31) - 1;
    g0 &= mask; g1 &= mask; g2 &= mask; g3 &= mask; g4 &= mask;
    mask = ~mask;
    h0 = (h0 & mask) | g0;
    h1 = (h1 & mask) | g1;
    h2 = (h2 & mask) | g2;
    h3 = (h3 & mask) | g3;
    h4 = (h4 & mask) | g4;
    h0 = ((h0) | (h1 << 26)) & 0xffffffffu;
    h1 = ((h1 >> 6) | (h2 << 20)) & 0xffffffffu;
    h2 = ((h2 >> 12) | (h3 << 14)) & 0xffffffffu;
    h3 = ((h3 >> 18) | (h4 << 8)) & 0xffffffffu;
    f0 = (unsigned long long)h0 + pad[0];
    f1 = (unsigned long long)h1 + pad[1] + (f0 >> 32);
    f2 = (unsigned long long)h2 + pad[2] + (f1 >> 32);
    f3 = (unsigned long long)h3 + pad[3] + (f2 >> 32);
    for (int i = 0; i < 4; ++i) {
        unsigned long long f = i == 0 ? f0 : (i == 1 ? f1 : (i == 2 ? f2 : f3));
        mac[4 * i] = (unsigned char)(f & 0xff);
        mac[4 * i + 1] = (unsigned char)((f >> 8) & 0xff);
        mac[4 * i + 2] = (unsigned char)((f >> 16) & 0xff);
        mac[4 * i + 3] = (unsigned char)((f >> 24) & 0xff);
    }
}

static void hy_poly1305(const unsigned char *key, const unsigned char *msg,
                        size_t n, unsigned char mac[16]) {
    unsigned int h[5], r[5], pad[4];
    hy_poly_init(h, r, pad, key);
    hy_poly_update(h, r, msg, n);
    hy_poly_finish(h, pad, mac);
}

static HyVal hy_poly1305_b(HyVal kv, HyVal mv) {
    char msg[200];
    size_t kn = 0, mn = 0;
    unsigned char *key = hy_aes_parse_hex(kv, "POLY1305", "密钥", &kn, 0);
    if (kn != 32) {
        snprintf(msg, sizeof msg, "POLY1305 的 密钥 长度 必须是 32 字节，实际是 %zu 字节", kn);
        hy_error(msg);
    }
    unsigned char *data = hy_aes_parse_hex(mv, "POLY1305", "消息", &mn, 0);
    unsigned char tag[16];
    hy_poly1305(key, data, mn, tag);
    char *hex = (char *)malloc(33);
    if (!hex) hy_error("POLY1305 的 结果 超出内存");
    for (int i = 0; i < 16; ++i) snprintf(hex + 2 * i, 3, "%02x", tag[i]);
    hex[32] = 0;
    return hy_str_own(hex);
}

static HyVal hy_chacha20(HyVal kv, HyVal dv, HyVal cv, HyVal nv) {
    char msg[200];
    long long ctr = hy_need_int(cv, "CHACHA20 的 计数器");
    if (ctr < 0 || ctr > 4294967295LL) {
        snprintf(msg, sizeof msg, "CHACHA20 的 计数器 必须在 0..4294967295 之间，实际是 %lld", ctr);
        hy_error(msg);
    }
    size_t kn = 0, dn = 0, nn = 0;
    unsigned char *key = hy_aes_parse_hex(kv, "CHACHA20", "密钥", &kn, 0);
    if (kn != 32) {
        snprintf(msg, sizeof msg, "CHACHA20 的 密钥 长度 必须是 32 字节，实际是 %zu 字节", kn);
        hy_error(msg);
    }
    unsigned char *data = hy_aes_parse_hex(dv, "CHACHA20", "明文", &dn, 0);
    unsigned char *nonce = hy_aes_parse_hex(nv, "CHACHA20", "向量", &nn, 0);
    if (nn != 12) {
        snprintf(msg, sizeof msg, "CHACHA20 的 向量 长度 必须是 12 字节，实际是 %zu 字节", nn);
        hy_error(msg);
    }
    unsigned char *out = (unsigned char *)malloc(dn ? dn : 1);
    if (!out) hy_error("CHACHA20 的 结果 超出内存");
    hy_chacha_xor(key, (unsigned int)ctr, nonce, data, dn, out);
    char *hex = (char *)malloc(2 * dn + 1);
    if (!hex) hy_error("CHACHA20 的 结果 超出内存");
    for (size_t i = 0; i < dn; ++i) snprintf(hex + 2 * i, 3, "%02x", out[i]);
    hex[2 * dn] = 0;
    return hy_str_own(hex);
}

static HyVal hy_chacha_poly_run(HyVal kv, HyVal dv, HyVal nv, HyVal aav,
                                const char *name, int dec) {
    char msg[220];
    size_t kn = 0, dn = 0, nn = 0, an = 0;
    unsigned char *key = hy_aes_parse_hex(kv, name, "密钥", &kn, 0);
    if (kn != 32) {
        snprintf(msg, sizeof msg, "%s 的 密钥 长度 必须是 32 字节，实际是 %zu 字节", name, kn);
        hy_error(msg);
    }
    unsigned char *data = hy_aes_parse_hex(dv, name, dec ? "密文与标签" : "明文", &dn, 0);
    if (dec && dn < 16) {
        snprintf(msg, sizeof msg, "%s 的 密文与标签 长度 至少 16 字节（标签占 16 字节），实际是 %zu 字节", name, dn);
        hy_error(msg);
    }
    unsigned char *nonce = hy_aes_parse_hex(nv, name, "向量", &nn, 0);
    if (nn != 12) {
        snprintf(msg, sizeof msg, "%s 的 向量 长度 必须是 12 字节，实际是 %zu 字节", name, nn);
        hy_error(msg);
    }
    unsigned char *aad = hy_aes_parse_hex(aav, name, "附加数据", &an, 0);
    size_t sn = dec ? dn - 16 : dn;
    unsigned char *out = (unsigned char *)malloc(sn ? sn : 1);
    if (!out) hy_error("CHACHA_POLY 的 结果 超出内存");
    hy_chacha_xor(key, 1u, nonce, data, sn, out);
    unsigned char pkey[64];
    hy_chacha_block(key, 0u, nonce, pkey);
    const unsigned char *ct = dec ? data : out;
    size_t apad = (16 - an % 16) % 16, cpad = (16 - sn % 16) % 16;
    size_t mlen = an + apad + sn + cpad + 16;
    unsigned char *mac = (unsigned char *)malloc(mlen ? mlen : 1);
    if (!mac) hy_error("CHACHA_POLY 的结果 超出内存");
    size_t pos = 0;
    memcpy(mac + pos, aad, an); pos += an;
    memset(mac + pos, 0, apad); pos += apad;
    memcpy(mac + pos, ct, sn); pos += sn;
    memset(mac + pos, 0, cpad); pos += cpad;
    /* RFC 8439 §2.8 的 Poly1305 输入尾部是「附加数据字节数」「密文字节数」各 8 字节小端
       （注意与 AES-GCM 的 GHASH 用比特数不同）。 */
    unsigned long long alen = (unsigned long long)an, clen = (unsigned long long)sn;
    for (int i = 0; i < 8; ++i) mac[pos + i] = (unsigned char)((alen >> (8 * i)) & 0xff);
    for (int i = 0; i < 8; ++i) mac[pos + 8 + i] = (unsigned char)((clen >> (8 * i)) & 0xff);
    unsigned char tag[16];
    hy_poly1305(pkey, mac, mlen, tag);
    if (dec) {
        unsigned int diff = 0;
        for (int i = 0; i < 16; ++i) diff |= (unsigned int)(tag[i] ^ data[sn + i]);
        if (diff) {
            snprintf(msg, sizeof msg, "%s 认证失败：认证标签不匹配（密钥、向量、附加数据或密文被改动）", name);
            hy_error(msg);
        }
        char *hex = (char *)malloc(2 * sn + 1);
        if (!hex) hy_error("CHACHA_POLY 的结果 超出内存");
        for (size_t i = 0; i < sn; ++i) snprintf(hex + 2 * i, 3, "%02x", out[i]);
        hex[2 * sn] = 0;
        return hy_str_own(hex);
    }
    char *hex = (char *)malloc(2 * sn + 33);
    if (!hex) hy_error("CHACHA_POLY 的结果 超出内存");
    for (size_t i = 0; i < sn; ++i) snprintf(hex + 2 * i, 3, "%02x", out[i]);
    for (int i = 0; i < 16; ++i) snprintf(hex + 2 * sn + 2 * i, 3, "%02x", tag[i]);
    hex[2 * sn + 32] = 0;
    return hy_str_own(hex);
}

static HyVal hy_chacha_poly_enc(HyVal kv, HyVal dv, HyVal nv, HyVal aav) {
    return hy_chacha_poly_run(kv, dv, nv, aav, "CHACHA_POLY_加密", 0);
}

static HyVal hy_chacha_poly_dec(HyVal kv, HyVal dv, HyVal nv, HyVal aav) {
    return hy_chacha_poly_run(kv, dv, nv, aav, "CHACHA_POLY_解密", 1);
}

/* T357：PCG32 伪随机（O'Neill 的 pcg-c-basic，PCG XSH-RR 输出）。
   64 位状态/增量超出 int64 表示范围，故用 16 位小写十六进制文本收发；
   输出是 32 位无符号整数（落在 int64 内，直接返回整数）。状态推进用 uint64 自然回绕。 */
static unsigned long long hy_pcg_parse64(HyVal v, const char *name, const char *what) {
    char nm[128];
    snprintf(nm, sizeof nm, "%s 的 %s", name, what);
    const char *s = hy_need_str(v, nm);
    size_t len = strlen(s);
    if (len != 16) {
        char msg[192];
        snprintf(msg, sizeof msg, "%s 的 %s 长度 必须是 16 位十六进制（64 位），实际是 %zu", name, what, len);
        hy_error(msg);
    }
    unsigned long long n = 0;
    for (size_t i = 0; i < 16; ++i) {
        int d = hy_sm4_hexval((unsigned char)s[i]);
        if (d < 0) {
            char msg[192];
            snprintf(msg, sizeof msg, "%s 的 %s 含非十六进制字符（位置 %zu）", name, what, i);
            hy_error(msg);
        }
        n = n * 16ULL + (unsigned long long)d;
    }
    return n;
}

static unsigned long long hy_pcg_step(unsigned long long old, unsigned long long inc,
                                     unsigned int *out) {
    unsigned long long st = old * 6364136223846793005ULL + inc;
    unsigned int xorshifted = (unsigned int)(((old >> 18) ^ old) >> 27);
    unsigned int rot = (unsigned int)(old >> 59);
    *out = (xorshifted >> rot) | (xorshifted << ((32u - rot) & 31u));
    return st;
}

static HyVal hy_pcg_init(HyVal seedv, HyVal seqv) {
    long long seed = hy_need_int(seedv, "PCG_初始 的 种子");
    long long seq = hy_need_int(seqv, "PCG_初始 的 序列");
    unsigned long long inc = (((unsigned long long)seq << 1) | 1ULL);
    unsigned int drop = 0;
    unsigned long long st = hy_pcg_step(0, inc, &drop);
    st = st + (unsigned long long)seed;
    st = hy_pcg_step(st, inc, &drop);
    HyVal out = hy_list();
    char buf[17];
    snprintf(buf, sizeof buf, "%016llx", st);
    hy_list_push(out, hy_str(buf));
    snprintf(buf, sizeof buf, "%016llx", inc);
    hy_list_push(out, hy_str(buf));
    return out;
}

static HyVal hy_pcg_next(HyVal stv, HyVal incv) {
    unsigned long long old = hy_pcg_parse64(stv, "PCG_取", "状态");
    unsigned long long inc = hy_pcg_parse64(incv, "PCG_取", "增量");
    unsigned int got = 0;
    unsigned long long st = hy_pcg_step(old, inc, &got);
    HyVal out = hy_list();
    char buf[17];
    snprintf(buf, sizeof buf, "%016llx", st);
    hy_list_push(out, hy_str(buf));
    hy_list_push(out, hy_int((long long)got));
    return out;
}

/* T361：PCG_跳转 —— 仿射变换 (x -> 乘*x + 加) 的二进制幂，O(log 步数) */
static void hy_pcg_jump_pair(unsigned long long steps, unsigned long long inc,
                             unsigned long long *om, unsigned long long *oc) {
    unsigned long long m = 1ULL, c = 0ULL, bm = 6364136223846793005ULL, bc = inc;
    while (steps > 0) {
        if (steps & 1ULL) {
            m = bm * m;
            c = bm * c + bc;
        }
        bc = bm * bc + bc;
        bm = bm * bm;
        steps >>= 1;
    }
    *om = m; *oc = c;
}

static HyVal hy_pcg_jump(HyVal stv, HyVal incv, HyVal nv) {
    unsigned long long old = hy_pcg_parse64(stv, "PCG_跳转", "状态");
    unsigned long long inc = hy_pcg_parse64(incv, "PCG_跳转", "增量");
    long long steps = hy_need_int(nv, "PCG_跳转 的 步数");
    char msg[220], buf[17];
    if (steps < 0) {
        snprintf(msg, sizeof msg, "PCG_跳转 的 步数 不能为负，实际是 %lld", steps);
        hy_error(msg);
    }
    unsigned long long m, c;
    hy_pcg_jump_pair((unsigned long long)steps, inc, &m, &c);
    snprintf(buf, sizeof buf, "%016llx", m * old + c);
    return hy_str(buf);
}

/* T347：SM3（GB/T 32905-2016 / ISO/IEC 10118-3），512 位分组、64 轮，大端读写，输出 32 字节 */
static uint32_t hy_sm3_rotl(uint32_t x, int n) {
    n &= 31;
    return n ? (uint32_t)((x << n) | (x >> (32 - n))) : x;
}

static uint32_t hy_sm3_p0(uint32_t x) {
    return x ^ hy_sm3_rotl(x, 9) ^ hy_sm3_rotl(x, 17);
}

static uint32_t hy_sm3_p1(uint32_t x) {
    return x ^ hy_sm3_rotl(x, 15) ^ hy_sm3_rotl(x, 23);
}

static void hy_sm3_raw(const unsigned char *data, size_t len, unsigned char out[32]) {
    static const uint32_t IV[8] = {
        0x7380166Fu, 0x4914B2B9u, 0x172442D7u, 0xDA8A0600u,
        0xA96F30BCu, 0x163138AAu, 0xE38DEE4Du, 0xB0FB0E4Eu,
    };
    uint32_t h[8];
    memcpy(h, IV, sizeof(h));
    size_t total = ((len + 8) / 64 + 1) * 64;
    unsigned char *buf = (unsigned char *)calloc(total, 1);
    if (!buf) hy_error("SM3 的 缓冲区 超出内存");
    memcpy(buf, data, len);
    buf[len] = 0x80;
    uint64_t bitlen = (uint64_t)len * 8u;
    for (int i = 0; i < 8; ++i) buf[total - 1 - (size_t)i] = (unsigned char)(bitlen >> (8 * i));
    for (size_t off = 0; off < total; off += 64) {
        uint32_t w[68], wp[64];
        for (int i = 0; i < 16; ++i) {
            const unsigned char *p = buf + off + 4 * i;
            w[i] = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
        }
        for (int j = 16; j < 68; ++j) {
            w[j] = hy_sm3_p1(w[j - 16] ^ w[j - 9] ^ hy_sm3_rotl(w[j - 3], 15))
                   ^ hy_sm3_rotl(w[j - 13], 7) ^ w[j - 6];
        }
        for (int j = 0; j < 64; ++j) wp[j] = w[j] ^ w[j + 4];
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int j = 0; j < 64; ++j) {
            uint32_t tj = (j < 16) ? 0x79CC4519u : 0x7A879D8Au;
            uint32_t ss1 = hy_sm3_rotl(hy_sm3_rotl(a, 12) + e + hy_sm3_rotl(tj, j), 7);
            uint32_t ss2 = ss1 ^ hy_sm3_rotl(a, 12);
            uint32_t ff = (j < 16) ? (a ^ b ^ c) : ((a & b) | (a & c) | (b & c));
            uint32_t gg = (j < 16) ? (e ^ f ^ g) : ((e & f) | ((~e) & g));
            uint32_t tt1 = ff + d + ss2 + wp[j];
            uint32_t tt2 = gg + hh + ss1 + w[j];
            d = c;
            c = hy_sm3_rotl(b, 9);
            b = a;
            a = tt1;
            hh = g;
            g = hy_sm3_rotl(f, 19);
            f = e;
            e = hy_sm3_p0(tt2);
        }
        h[0] ^= a; h[1] ^= b; h[2] ^= c; h[3] ^= d;
        h[4] ^= e; h[5] ^= f; h[6] ^= g; h[7] ^= hh;
    }
    free(buf);
    for (int i = 0; i < 8; ++i) {
        out[4 * i + 0] = (unsigned char)(h[i] >> 24);
        out[4 * i + 1] = (unsigned char)(h[i] >> 16);
        out[4 * i + 2] = (unsigned char)(h[i] >> 8);
        out[4 * i + 3] = (unsigned char)(h[i]);
    }
}

static HyVal hy_sm3(HyVal v) {
    const char *s = hy_need_str(v, "SM3");
    unsigned char d[32];
    hy_sm3_raw((const unsigned char *)s, strlen(s), d);
    char hex[65];
    for (int i = 0; i < 32; ++i) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    return hy_str(hex);
}

/* T347：HMAC-SM3（RFC 2104），SM3 分组 64 字节、输出 32 字节，长键先做一次 SM3 */
static void hy_hmac_sm3_raw(const unsigned char *ks, size_t klen,
                            const unsigned char *ms, size_t mlen,
                            unsigned char out[32]) {
    unsigned char key[64];
    memset(key, 0, sizeof(key));
    if (klen > 64) hy_sm3_raw(ks, klen, key);
    else memcpy(key, ks, klen);
    unsigned char ipad[64], opad[64];
    for (int i = 0; i < 64; ++i) {
        ipad[i] = (unsigned char)(key[i] ^ 0x36);
        opad[i] = (unsigned char)(key[i] ^ 0x5C);
    }
    size_t inlen = 64 + mlen;
    unsigned char *inbuf = (unsigned char *)calloc(inlen + 1, 1);
    unsigned char *outbuf = (unsigned char *)calloc(96 + 1, 1);
    if (!inbuf || !outbuf) {
        free(inbuf);
        free(outbuf);
        hy_error("HMAC_SM3 的 缓冲区 超出内存");
    }
    memcpy(inbuf, ipad, 64);
    memcpy(inbuf + 64, ms, mlen);
    unsigned char inner[32];
    hy_sm3_raw(inbuf, inlen, inner);
    memcpy(outbuf, opad, 64);
    memcpy(outbuf + 64, inner, 32);
    hy_sm3_raw(outbuf, 96, out);
    free(inbuf);
    free(outbuf);
}

static HyVal hy_hmac_sm3(HyVal k, HyVal m) {
    const char *ks = hy_need_str(k, "HMAC_SM3 的 键");
    const char *ms = hy_need_str(m, "HMAC_SM3 的 消息");
    unsigned char d[32];
    hy_hmac_sm3_raw((const unsigned char *)ks, strlen(ks),
                    (const unsigned char *)ms, strlen(ms), d);
    char hex[65];
    for (int i = 0; i < 32; ++i) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    return hy_str(hex);
}

/* T293：SHA-224（FIPS 180-4 §6.3），SHA-256 换初值后截取前 28 字节，输出 56 位小写十六进制 */
static void hy_sha224_raw(const unsigned char *data, size_t len, unsigned char out[28]) {
    static const uint32_t IV[8] = {0xC1059ED8u, 0x367CD507u, 0x3070DD17u, 0xF70E5939u,
                                   0xFFC00B31u, 0x68581511u, 0x64F98FA7u, 0xBEFA4FA4u};
    unsigned char full[32];
    hy_sha256_iv_raw(data, len, IV, full);
    memcpy(out, full, 28);
}

static HyVal hy_sha224(HyVal v) {
    const char *s = hy_need_str(v, "SHA224");
    unsigned char d[28];
    hy_sha224_raw((const unsigned char *)s, strlen(s), d);
    char hex[57];
    for (int i = 0; i < 28; ++i) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    return hy_str(hex);
}

static void hy_hmac_sha224_raw(const unsigned char *ks, size_t klen,
                              const unsigned char *ms, size_t mlen, unsigned char out[28]) {
    unsigned char key[64];
    memset(key, 0, 64);
    if (klen > 64) {
        hy_sha224_raw(ks, klen, key);
    } else {
        memcpy(key, ks, klen);
    }
    unsigned char ipad[64], opad[64];
    for (int i = 0; i < 64; ++i) {
        ipad[i] = (unsigned char)(key[i] ^ 0x36);
        opad[i] = (unsigned char)(key[i] ^ 0x5C);
    }
    unsigned char *inbuf = (unsigned char *)malloc(64 + mlen);
    if (!inbuf) hy_error("HMAC_SHA224 的 缓冲区 超出内存");
    memcpy(inbuf, ipad, 64);
    memcpy(inbuf + 64, ms, mlen);
    unsigned char inner[28];
    hy_sha224_raw(inbuf, 64 + mlen, inner);
    free(inbuf);
    unsigned char outbuf[92];
    memcpy(outbuf, opad, 64);
    memcpy(outbuf + 64, inner, 28);
    hy_sha224_raw(outbuf, 92, out);
}

static HyVal hy_hmac_sha224(HyVal k, HyVal m) {
    const char *ks = hy_need_str(k, "HMAC_SHA224 的 键");
    const char *ms = hy_need_str(m, "HMAC_SHA224 的 消息");
    unsigned char outer[28];
    hy_hmac_sha224_raw((const unsigned char *)ks, strlen(ks),
                       (const unsigned char *)ms, strlen(ms), outer);
    char hex[57];
    for (int i = 0; i < 28; ++i) snprintf(hex + 2 * i, 3, "%02x", outer[i]);
    return hy_str(hex);
}

/* T288：SHA-1（FIPS 180-4），输入文本按 UTF-8，输出 40 位小写十六进制 */
static void hy_sha1_raw(const unsigned char *data, size_t len, unsigned char out[20]) {
    uint32_t h[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
    size_t total = ((len + 8) / 64 + 1) * 64;
    unsigned char *buf = (unsigned char *)calloc(total, 1);
    if (!buf) hy_error("SHA1 的 缓冲区 超出内存");
    memcpy(buf, data, len);
    buf[len] = 0x80;
    uint64_t bitlen = (uint64_t)len * 8u;
    for (int i = 0; i < 8; ++i) buf[total - 1 - (size_t)i] = (unsigned char)(bitlen >> (8 * i));
    for (size_t off = 0; off < total; off += 64) {
        uint32_t w[80];
        for (int i = 0; i < 16; ++i) {
            const unsigned char *p = buf + off + 4 * i;
            w[i] = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
        }
        for (int i = 16; i < 80; ++i) {
            uint32_t x = w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16];
            w[i] = (x << 1) | (x >> 31);
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i) {
            uint32_t f, k;
            if (i < 20) { f = (b & c) | ((~b) & d); k = 0x5A827999u; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1u; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
            else { f = b ^ c ^ d; k = 0xCA62C1D6u; }
            uint32_t t = ((a << 5) | (a >> 27)) + f + e + k + w[i];
            e = d; d = c; c = (b << 30) | (b >> 2); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    free(buf);
    for (int i = 0; i < 5; ++i) {
        out[4 * i + 0] = (unsigned char)(h[i] >> 24);
        out[4 * i + 1] = (unsigned char)(h[i] >> 16);
        out[4 * i + 2] = (unsigned char)(h[i] >> 8);
        out[4 * i + 3] = (unsigned char)(h[i]);
    }
}

static HyVal hy_sha1(HyVal v) {
    const char *s = hy_need_str(v, "SHA1");
    unsigned char d[20];
    hy_sha1_raw((const unsigned char *)s, strlen(s), d);
    char hex[41];
    for (int i = 0; i < 20; ++i) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    return hy_str(hex);
}

/* T383：RIPEMD-160（ISO/IEC 10118-3），输入文本按 UTF-8 编码，输出 40 位小写十六进制 */
static uint32_t hy_rmd_rol(uint32_t x, int n) {
    return (x << n) | (x >> (32 - n));
}

static uint32_t hy_rmd_f(int j, uint32_t x, uint32_t y, uint32_t z) {
    if (j < 16) return x ^ y ^ z;
    if (j < 32) return (x & y) | ((~x) & z);
    if (j < 48) return (x | (~y)) ^ z;
    if (j < 64) return (x & z) | (y & (~z));
    return x ^ (y | (~z));
}

static void hy_rmd160_raw(const unsigned char *data, size_t len, unsigned char out[20]) {
    static const unsigned char RL[80] = {
        0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
        7, 4, 13, 1, 10, 6, 15, 3, 12, 0, 9, 5, 2, 14, 11, 8,
        3, 10, 14, 4, 9, 15, 8, 1, 2, 7, 0, 6, 13, 11, 5, 12,
        1, 9, 11, 10, 0, 8, 12, 4, 13, 3, 7, 15, 14, 5, 6, 2,
        4, 0, 5, 9, 7, 12, 2, 10, 14, 1, 3, 8, 11, 6, 15, 13
    };
    static const unsigned char RR[80] = {
        5, 14, 7, 0, 9, 2, 11, 4, 13, 6, 15, 8, 1, 10, 3, 12,
        6, 11, 3, 7, 0, 13, 5, 10, 14, 15, 8, 12, 4, 9, 1, 2,
        15, 5, 1, 3, 7, 14, 6, 9, 11, 8, 12, 2, 10, 0, 4, 13,
        8, 6, 4, 1, 3, 11, 15, 0, 5, 12, 2, 13, 9, 7, 10, 14,
        12, 15, 10, 4, 1, 5, 8, 7, 6, 2, 13, 14, 0, 3, 9, 11
    };
    static const unsigned char SL[80] = {
        11, 14, 15, 12, 5, 8, 7, 9, 11, 13, 14, 15, 6, 7, 9, 8,
        7, 6, 8, 13, 11, 9, 7, 15, 7, 12, 15, 9, 11, 7, 13, 12,
        11, 13, 6, 7, 14, 9, 13, 15, 14, 8, 13, 6, 5, 12, 7, 5,
        11, 12, 14, 15, 14, 15, 9, 8, 9, 14, 5, 6, 8, 6, 5, 12,
        9, 15, 5, 11, 6, 8, 13, 12, 5, 12, 13, 14, 11, 8, 5, 6
    };
    static const unsigned char SR[80] = {
        8, 9, 9, 11, 13, 15, 15, 5, 7, 7, 8, 11, 14, 14, 12, 6,
        9, 13, 15, 7, 12, 8, 9, 11, 7, 7, 12, 7, 6, 15, 13, 11,
        9, 7, 15, 11, 8, 6, 6, 14, 12, 13, 5, 14, 13, 13, 7, 5,
        15, 5, 8, 11, 14, 14, 6, 14, 6, 9, 12, 9, 12, 5, 15, 8,
        8, 5, 12, 9, 12, 5, 14, 6, 8, 13, 6, 5, 15, 13, 11, 11
    };
    static const uint32_t KL[5] = {0x00000000u, 0x5A827999u, 0x6ED9EBA1u, 0x8F1BBCDCu, 0xA953FD4Eu};
    static const uint32_t KR[5] = {0x50A28BE6u, 0x5C4DD124u, 0x6D703EF3u, 0x7A6D76E9u, 0x00000000u};
    uint32_t h[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
    size_t total = ((len + 8) / 64 + 1) * 64;
    unsigned char *buf = (unsigned char *)calloc(total, 1);
    if (!buf) hy_error("RIPEMD160 的 缓冲区 超出内存");
    memcpy(buf, data, len);
    buf[len] = 0x80;
    uint64_t bitlen = (uint64_t)len * 8u;
    for (int i = 0; i < 8; ++i) buf[total - 8 + (size_t)i] = (unsigned char)(bitlen >> (8 * i));
    for (size_t off = 0; off < total; off += 64) {
        uint32_t X[16];
        for (int i = 0; i < 16; ++i) {
            const unsigned char *p = buf + off + 4 * i;
            X[i] = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        uint32_t A = a, B = b, C = c, D = d, E = e;
        for (int j = 0; j < 80; ++j) {
            uint32_t t = a + hy_rmd_f(j, b, c, d) + X[RL[j]] + KL[j / 16];
            t = hy_rmd_rol(t, SL[j]) + e;
            a = e; e = d; d = hy_rmd_rol(c, 10); c = b; b = t;
            t = A + hy_rmd_f(79 - j, B, C, D) + X[RR[j]] + KR[j / 16];
            t = hy_rmd_rol(t, SR[j]) + E;
            A = E; E = D; D = hy_rmd_rol(C, 10); C = B; B = t;
        }
        uint32_t t0 = h[1] + c + D;
        uint32_t h1 = h[2] + d + E;
        uint32_t h2 = h[3] + e + A;
        uint32_t h3 = h[4] + a + B;
        uint32_t h4 = h[0] + b + C;
        h[0] = t0; h[1] = h1; h[2] = h2; h[3] = h3; h[4] = h4;
    }
    free(buf);
    for (int i = 0; i < 5; ++i) {
        out[4 * i + 0] = (unsigned char)(h[i]);
        out[4 * i + 1] = (unsigned char)(h[i] >> 8);
        out[4 * i + 2] = (unsigned char)(h[i] >> 16);
        out[4 * i + 3] = (unsigned char)(h[i] >> 24);
    }
}

static HyVal hy_ripemd160(HyVal v) {
    const char *s = hy_need_str(v, "RIPEMD160");
    unsigned char d[20];
    hy_rmd160_raw((const unsigned char *)s, strlen(s), d);
    char hex[41];
    for (int i = 0; i < 20; ++i) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    return hy_str(hex);
}

/* T298：HMAC-SHA1（RFC 2104 / FIPS 198-1），分组 64 字节，摘要 20 字节 */
static void hy_hmac_sha1_raw(const unsigned char *ks, size_t klen,
                             const unsigned char *ms, size_t mlen, unsigned char out[20]) {
    unsigned char key[64];
    memset(key, 0, 64);
    if (klen > 64) {
        hy_sha1_raw(ks, klen, key);
    } else {
        memcpy(key, ks, klen);
    }
    unsigned char ipad[64], opad[64];
    for (int i = 0; i < 64; ++i) {
        ipad[i] = (unsigned char)(key[i] ^ 0x36);
        opad[i] = (unsigned char)(key[i] ^ 0x5C);
    }
    unsigned char *inbuf = (unsigned char *)malloc(64 + mlen);
    if (!inbuf) hy_error("HMAC_SHA1 的 缓冲区 超出内存");
    memcpy(inbuf, ipad, 64);
    memcpy(inbuf + 64, ms, mlen);
    unsigned char inner[20];
    hy_sha1_raw(inbuf, 64 + mlen, inner);
    free(inbuf);
    unsigned char outbuf[84];
    memcpy(outbuf, opad, 64);
    memcpy(outbuf + 64, inner, 20);
    hy_sha1_raw(outbuf, 84, out);
}

static HyVal hy_hmac_sha1(HyVal k, HyVal m) {
    const char *ks = hy_need_str(k, "HMAC_SHA1 的 键");
    const char *ms = hy_need_str(m, "HMAC_SHA1 的 消息");
    unsigned char outer[20];
    hy_hmac_sha1_raw((const unsigned char *)ks, strlen(ks),
                     (const unsigned char *)ms, strlen(ms), outer);
    char hex[41];
    for (int i = 0; i < 20; ++i) snprintf(hex + 2 * i, 3, "%02x", outer[i]);
    return hy_str(hex);
}

/* T289：MD5（RFC 1321），小端读写，输出 32 位小写十六进制 */
static void hy_md5_raw(const unsigned char *data, size_t len, unsigned char out[16]) {
    static const uint32_t K[64] = {
        0xD76AA478u, 0xE8C7B756u, 0x242070DBu, 0xC1BDCEEEu,
        0xF57C0FAFu, 0x4787C62Au, 0xA8304613u, 0xFD469501u,
        0x698098D8u, 0x8B44F7AFu, 0xFFFF5BB1u, 0x895CD7BEu,
        0x6B901122u, 0xFD987193u, 0xA679438Eu, 0x49B40821u,
        0xF61E2562u, 0xC040B340u, 0x265E5A51u, 0xE9B6C7AAu,
        0xD62F105Du, 0x02441453u, 0xD8A1E681u, 0xE7D3FBC8u,
        0x21E1CDE6u, 0xC33707D6u, 0xF4D50D87u, 0x455A14EDu,
        0xA9E3E905u, 0xFCEFA3F8u, 0x676F02D9u, 0x8D2A4C8Au,
        0xFFFA3942u, 0x8771F681u, 0x6D9D6122u, 0xFDE5380Cu,
        0xA4BEEA44u, 0x4BDECFA9u, 0xF6BB4B60u, 0xBEBFBC70u,
        0x289B7EC6u, 0xEAA127FAu, 0xD4EF3085u, 0x04881D05u,
        0xD9D4D039u, 0xE6DB99E5u, 0x1FA27CF8u, 0xC4AC5665u,
        0xF4292244u, 0x432AFF97u, 0xAB9423A7u, 0xFC93A039u,
        0x655B59C3u, 0x8F0CCC92u, 0xFFEFF47Du, 0x85845DD1u,
        0x6FA87E4Fu, 0xFE2CE6E0u, 0xA3014314u, 0x4E0811A1u,
        0xF7537E82u, 0xBD3AF235u, 0x2AD7D2BBu, 0xEB86D391u,
    };
    static const unsigned s[64] = {
        7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
        5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
        4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
        6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21,
    };
    uint32_t h[4] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u};
    size_t total = ((len + 8) / 64 + 1) * 64;
    unsigned char *buf = (unsigned char *)calloc(total, 1);
    if (!buf) hy_error("MD5 的 缓冲区 超出内存");
    memcpy(buf, data, len);
    buf[len] = 0x80;
    uint64_t bitlen = (uint64_t)len * 8u;
    for (int i = 0; i < 8; ++i) buf[total - 8 + (size_t)i] = (unsigned char)(bitlen >> (8 * i));
    for (size_t off = 0; off < total; off += 64) {
        uint32_t m[16];
        for (int i = 0; i < 16; ++i) {
            const unsigned char *p = buf + off + 4 * i;
            m[i] = ((uint32_t)p[3] << 24) | ((uint32_t)p[2] << 16) | ((uint32_t)p[1] << 8) | (uint32_t)p[0];
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        for (int i = 0; i < 64; ++i) {
            uint32_t f;
            int g;
            if (i < 16) { f = (b & c) | ((~b) & d); g = i; }
            else if (i < 32) { f = (d & b) | ((~d) & c); g = (5 * i + 1) % 16; }
            else if (i < 48) { f = b ^ c ^ d; g = (3 * i + 5) % 16; }
            else { f = c ^ (b | (~d)); g = (7 * i) % 16; }
            uint32_t t = d;
            d = c;
            c = b;
            uint32_t x = a + f + K[i] + m[g];
            b = b + ((x << s[i]) | (x >> (32 - s[i])));
            a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
    }
    free(buf);
    for (int i = 0; i < 4; ++i) {
        out[4 * i + 0] = (unsigned char)(h[i]);
        out[4 * i + 1] = (unsigned char)(h[i] >> 8);
        out[4 * i + 2] = (unsigned char)(h[i] >> 16);
        out[4 * i + 3] = (unsigned char)(h[i] >> 24);
    }
}

static HyVal hy_md5(HyVal v) {
    const char *s = hy_need_str(v, "MD5");
    unsigned char d[16];
    hy_md5_raw((const unsigned char *)s, strlen(s), d);
    char hex[33];
    for (int i = 0; i < 16; ++i) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    return hy_str(hex);
}

/* T527：MD2（RFC 1319），16 字节分组、18 轮；S 盒取自 RFC 附录（π 数字构造的 256 字节置换） */
static void hy_md2_raw(const unsigned char *data, size_t len, unsigned char out[16]) {
    static const unsigned char S[256] = {
        41u, 46u, 67u, 201u, 162u, 216u, 124u, 1u, 61u, 54u, 84u, 161u, 236u, 240u, 6u, 19u,
        98u, 167u, 5u, 243u, 192u, 199u, 115u, 140u, 152u, 147u, 43u, 217u, 188u, 76u, 130u, 202u,
        30u, 155u, 87u, 60u, 253u, 212u, 224u, 22u, 103u, 66u, 111u, 24u, 138u, 23u, 229u, 18u,
        190u, 78u, 196u, 214u, 218u, 158u, 222u, 73u, 160u, 251u, 245u, 142u, 187u, 47u, 238u, 122u,
        169u, 104u, 121u, 145u, 21u, 178u, 7u, 63u, 148u, 194u, 16u, 137u, 11u, 34u, 95u, 33u,
        128u, 127u, 93u, 154u, 90u, 144u, 50u, 39u, 53u, 62u, 204u, 231u, 191u, 247u, 151u, 3u,
        255u, 25u, 48u, 179u, 72u, 165u, 181u, 209u, 215u, 94u, 146u, 42u, 172u, 86u, 170u, 198u,
        79u, 184u, 56u, 210u, 150u, 164u, 125u, 182u, 118u, 252u, 107u, 226u, 156u, 116u, 4u, 241u,
        69u, 157u, 112u, 89u, 100u, 113u, 135u, 32u, 134u, 91u, 207u, 101u, 230u, 45u, 168u, 2u,
        27u, 96u, 37u, 173u, 174u, 176u, 185u, 246u, 28u, 70u, 97u, 105u, 52u, 64u, 126u, 15u,
        85u, 71u, 163u, 35u, 221u, 81u, 175u, 58u, 195u, 92u, 249u, 206u, 186u, 197u, 234u, 38u,
        44u, 83u, 13u, 110u, 133u, 40u, 132u, 9u, 211u, 223u, 205u, 244u, 65u, 129u, 77u, 82u,
        106u, 220u, 55u, 200u, 108u, 193u, 171u, 250u, 36u, 225u, 123u, 8u, 12u, 189u, 177u, 74u,
        120u, 136u, 149u, 139u, 227u, 99u, 232u, 109u, 233u, 203u, 213u, 254u, 59u, 0u, 29u, 57u,
        242u, 239u, 183u, 14u, 102u, 88u, 208u, 228u, 166u, 119u, 114u, 248u, 235u, 117u, 75u, 10u,
        49u, 68u, 80u, 180u, 143u, 237u, 31u, 26u, 219u, 153u, 141u, 51u, 159u, 17u, 131u, 20u,
    };
    size_t pad = 16 - (len % 16);
    size_t total = len + pad + 16;
    unsigned char *msg = (unsigned char *)calloc(total, 1);
    if (!msg) hy_error("MD2 的 缓冲区 超出内存");
    memcpy(msg, data, len);
    memset(msg + len, (int)pad, pad);
    unsigned char C[16];
    memset(C, 0, 16);
    unsigned char L = 0;
    for (size_t off = 0; off < len + pad; off += 16) {
        for (int j = 0; j < 16; ++j) {
            C[j] = (unsigned char)(C[j] ^ S[msg[off + (size_t)j] ^ L]);
            L = C[j];
        }
    }
    memcpy(msg + len + pad, C, 16);
    unsigned char X[48];
    memset(X, 0, 48);
    for (size_t off = 0; off < total; off += 16) {
        for (int j = 0; j < 16; ++j) {
            X[16 + j] = msg[off + (size_t)j];
            X[32 + j] = (unsigned char)(X[16 + j] ^ X[j]);
        }
        int t = 0;
        for (int r = 0; r < 18; ++r) {
            for (int k = 0; k < 48; ++k) {
                X[k] = (unsigned char)(X[k] ^ S[t]);
                t = X[k];
            }
            t = (t + r) % 256;
        }
    }
    memcpy(out, X, 16);
    free(msg);
}

static HyVal hy_md2(HyVal v) {
    const char *s = hy_need_str(v, "MD2");
    unsigned char d[16];
    hy_md2_raw((const unsigned char *)s, strlen(s), d);
    char hex[33];
    for (int i = 0; i < 16; ++i) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    return hy_str(hex);
}

/* T530：MD4（RFC 1320），512 位分组、3 轮 48 步；轮常量依次 0 / 0x5A827999 / 0x6ED9EBA1 */
#define HY_MD4_R(x, n) (((x) << (n)) | ((x) >> (32 - (n))))
#define HY_MD4_F(x, y, z) (((x) & (y)) | (~(x) & (z)))
#define HY_MD4_G(x, y, z) (((x) & (y)) | ((x) & (z)) | ((y) & (z)))
#define HY_MD4_H(x, y, z) ((x) ^ (y) ^ (z))
static void hy_md4_raw(const unsigned char *data, size_t len, unsigned char out[16]) {
    static const unsigned r2[16] = {0, 4, 8, 12, 1, 5, 9, 13, 2, 6, 10, 14, 3, 7, 11, 15};
    static const unsigned r3[16] = {0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15};
    static const unsigned sh1[4] = {3, 7, 11, 19};
    static const unsigned sh2[4] = {3, 5, 9, 13};
    static const unsigned sh3[4] = {3, 9, 11, 15};
    uint32_t h[4] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u};
    size_t total = ((len + 8) / 64 + 1) * 64;
    unsigned char *buf = (unsigned char *)calloc(total, 1);
    if (!buf) hy_error("MD4 的 缓冲区 超出内存");
    memcpy(buf, data, len);
    buf[len] = 0x80;
    uint64_t bitlen = (uint64_t)len * 8u;
    for (int i = 0; i < 8; ++i) buf[total - 8 + (size_t)i] = (unsigned char)(bitlen >> (8 * i));
    for (size_t off = 0; off < total; off += 64) {
        uint32_t m[16];
        for (int i = 0; i < 16; ++i) {
            const unsigned char *p = buf + off + 4 * i;
            m[i] = ((uint32_t)p[3] << 24) | ((uint32_t)p[2] << 16) | ((uint32_t)p[1] << 8) | (uint32_t)p[0];
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        for (int i = 0; i < 16; ++i) {
            unsigned s = sh1[i % 4];
            uint32_t v;
            if (i % 4 == 0) { v = a + HY_MD4_F(b, c, d) + m[i]; a = HY_MD4_R(v, s); }
            else if (i % 4 == 1) { v = d + HY_MD4_F(a, b, c) + m[i]; d = HY_MD4_R(v, s); }
            else if (i % 4 == 2) { v = c + HY_MD4_F(d, a, b) + m[i]; c = HY_MD4_R(v, s); }
            else { v = b + HY_MD4_F(c, d, a) + m[i]; b = HY_MD4_R(v, s); }
        }
        for (int i = 0; i < 16; ++i) {
            unsigned s = sh2[i % 4];
            unsigned k = r2[i];
            uint32_t v;
            if (i % 4 == 0) { v = a + HY_MD4_G(b, c, d) + m[k] + 0x5A827999u; a = HY_MD4_R(v, s); }
            else if (i % 4 == 1) { v = d + HY_MD4_G(a, b, c) + m[k] + 0x5A827999u; d = HY_MD4_R(v, s); }
            else if (i % 4 == 2) { v = c + HY_MD4_G(d, a, b) + m[k] + 0x5A827999u; c = HY_MD4_R(v, s); }
            else { v = b + HY_MD4_G(c, d, a) + m[k] + 0x5A827999u; b = HY_MD4_R(v, s); }
        }
        for (int i = 0; i < 16; ++i) {
            unsigned s = sh3[i % 4];
            unsigned k = r3[i];
            uint32_t v;
            if (i % 4 == 0) { v = a + HY_MD4_H(b, c, d) + m[k] + 0x6ED9EBA1u; a = HY_MD4_R(v, s); }
            else if (i % 4 == 1) { v = d + HY_MD4_H(a, b, c) + m[k] + 0x6ED9EBA1u; d = HY_MD4_R(v, s); }
            else if (i % 4 == 2) { v = c + HY_MD4_H(d, a, b) + m[k] + 0x6ED9EBA1u; c = HY_MD4_R(v, s); }
            else { v = b + HY_MD4_H(c, d, a) + m[k] + 0x6ED9EBA1u; b = HY_MD4_R(v, s); }
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
    }
    free(buf);
    for (int i = 0; i < 4; ++i) {
        out[4 * i + 0] = (unsigned char)(h[i]);
        out[4 * i + 1] = (unsigned char)(h[i] >> 8);
        out[4 * i + 2] = (unsigned char)(h[i] >> 16);
        out[4 * i + 3] = (unsigned char)(h[i] >> 24);
    }
}
#undef HY_MD4_R
#undef HY_MD4_F
#undef HY_MD4_G
#undef HY_MD4_H

static HyVal hy_md4(HyVal v) {
    const char *s = hy_need_str(v, "MD4");
    unsigned char d[16];
    hy_md4_raw((const unsigned char *)s, strlen(s), d);
    char hex[33];
    for (int i = 0; i < 16; ++i) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    return hy_str(hex);
}

static void hy_hmac_sha256_raw(const unsigned char *ks, size_t klen,
                              const unsigned char *ms, size_t mlen, unsigned char out[32]) {
    unsigned char key[64];
    memset(key, 0, 64);
    if (klen > 64) {
        hy_sha256_raw(ks, klen, key);
    } else {
        memcpy(key, ks, klen);
    }
    unsigned char ipad[64], opad[64];
    for (int i = 0; i < 64; ++i) {
        ipad[i] = (unsigned char)(key[i] ^ 0x36);
        opad[i] = (unsigned char)(key[i] ^ 0x5C);
    }
    unsigned char *inbuf = (unsigned char *)malloc(64 + mlen);
    if (!inbuf) hy_error("HMAC_SHA256 的 缓冲区 超出内存");
    memcpy(inbuf, ipad, 64);
    memcpy(inbuf + 64, ms, mlen);
    unsigned char inner[32];
    hy_sha256_raw(inbuf, 64 + mlen, inner);
    free(inbuf);
    unsigned char outbuf[96];
    memcpy(outbuf, opad, 64);
    memcpy(outbuf + 64, inner, 32);
    hy_sha256_raw(outbuf, 96, out);
}

static HyVal hy_hmac_sha256(HyVal k, HyVal m) {
    const char *ks = hy_need_str(k, "HMAC_SHA256 的 键");
    const char *ms = hy_need_str(m, "HMAC_SHA256 的 消息");
    unsigned char outer[32];
    hy_hmac_sha256_raw((const unsigned char *)ks, strlen(ks),
                       (const unsigned char *)ms, strlen(ms), outer);
    char hex[65];
    for (int i = 0; i < 32; ++i) snprintf(hex + 2 * i, 3, "%02x", outer[i]);
    return hy_str(hex);
}

static void hy_sha512_iv_raw(const unsigned char *data, size_t len, const uint64_t iv0[8], unsigned char out[64]) {
    static const uint64_t K[80] = {
        0x428A2F98D728AE22ULL, 0x7137449123EF65CDULL,
        0xB5C0FBCFEC4D3B2FULL, 0xE9B5DBA58189DBBCULL,
        0x3956C25BF348B538ULL, 0x59F111F1B605D019ULL,
        0x923F82A4AF194F9BULL, 0xAB1C5ED5DA6D8118ULL,
        0xD807AA98A3030242ULL, 0x12835B0145706FBEULL,
        0x243185BE4EE4B28CULL, 0x550C7DC3D5FFB4E2ULL,
        0x72BE5D74F27B896FULL, 0x80DEB1FE3B1696B1ULL,
        0x9BDC06A725C71235ULL, 0xC19BF174CF692694ULL,
        0xE49B69C19EF14AD2ULL, 0xEFBE4786384F25E3ULL,
        0x0FC19DC68B8CD5B5ULL, 0x240CA1CC77AC9C65ULL,
        0x2DE92C6F592B0275ULL, 0x4A7484AA6EA6E483ULL,
        0x5CB0A9DCBD41FBD4ULL, 0x76F988DA831153B5ULL,
        0x983E5152EE66DFABULL, 0xA831C66D2DB43210ULL,
        0xB00327C898FB213FULL, 0xBF597FC7BEEF0EE4ULL,
        0xC6E00BF33DA88FC2ULL, 0xD5A79147930AA725ULL,
        0x06CA6351E003826FULL, 0x142929670A0E6E70ULL,
        0x27B70A8546D22FFCULL, 0x2E1B21385C26C926ULL,
        0x4D2C6DFC5AC42AEDULL, 0x53380D139D95B3DFULL,
        0x650A73548BAF63DEULL, 0x766A0ABB3C77B2A8ULL,
        0x81C2C92E47EDAEE6ULL, 0x92722C851482353BULL,
        0xA2BFE8A14CF10364ULL, 0xA81A664BBC423001ULL,
        0xC24B8B70D0F89791ULL, 0xC76C51A30654BE30ULL,
        0xD192E819D6EF5218ULL, 0xD69906245565A910ULL,
        0xF40E35855771202AULL, 0x106AA07032BBD1B8ULL,
        0x19A4C116B8D2D0C8ULL, 0x1E376C085141AB53ULL,
        0x2748774CDF8EEB99ULL, 0x34B0BCB5E19B48A8ULL,
        0x391C0CB3C5C95A63ULL, 0x4ED8AA4AE3418ACBULL,
        0x5B9CCA4F7763E373ULL, 0x682E6FF3D6B2B8A3ULL,
        0x748F82EE5DEFB2FCULL, 0x78A5636F43172F60ULL,
        0x84C87814A1F0AB72ULL, 0x8CC702081A6439ECULL,
        0x90BEFFFA23631E28ULL, 0xA4506CEBDE82BDE9ULL,
        0xBEF9A3F7B2C67915ULL, 0xC67178F2E372532BULL,
        0xCA273ECEEA26619CULL, 0xD186B8C721C0C207ULL,
        0xEADA7DD6CDE0EB1EULL, 0xF57D4F7FEE6ED178ULL,
        0x06F067AA72176FBAULL, 0x0A637DC5A2C898A6ULL,
        0x113F9804BEF90DAEULL, 0x1B710B35131C471BULL,
        0x28DB77F523047D84ULL, 0x32CAAB7B40C72493ULL,
        0x3C9EBE0A15C9BEBCULL, 0x431D67C49C100D4CULL,
        0x4CC5D4BECB3E42B6ULL, 0x597F299CFC657E2AULL,
        0x5FCB6FAB3AD6FAECULL, 0x6C44198C4A475817ULL,
    };
    uint64_t h[8];
    for (int i = 0; i < 8; ++i) h[i] = iv0[i];
    size_t total = ((len + 16) / 128 + 1) * 128;
    unsigned char *buf = (unsigned char *)calloc(total, 1);
    if (!buf) hy_error("SHA512 的 缓冲区 超出内存");
    memcpy(buf, data, len);
    buf[len] = 0x80;
    uint64_t bitlo = (uint64_t)len * 8u;
    uint64_t bithi = 0;
    for (int i = 0; i < 8; ++i) buf[total - 1 - (size_t)i] = (unsigned char)(bitlo >> (8 * i));
    for (int i = 0; i < 8; ++i) buf[total - 9 - (size_t)i] = (unsigned char)(bithi >> (8 * i));
    for (size_t off = 0; off < total; off += 128) {
        uint64_t w[80];
        for (int i = 0; i < 16; ++i) {
            const unsigned char *p = buf + off + 8 * i;
            uint64_t x = 0;
            for (int j = 0; j < 8; ++j) x = (x << 8) | (uint64_t)p[j];
            w[i] = x;
        }
        for (int i = 16; i < 80; ++i) {
            uint64_t x = w[i - 15], y = w[i - 2];
            uint64_t s0 = (x >> 1 | x << 63) ^ (x >> 8 | x << 56) ^ (x >> 7);
            uint64_t s1 = (y >> 19 | y << 45) ^ (y >> 61 | y << 3) ^ (y >> 6);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint64_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 80; ++i) {
            uint64_t S1 = (e >> 14 | e << 50) ^ (e >> 18 | e << 46) ^ (e >> 41 | e << 23);
            uint64_t ch = (e & f) ^ ((~e) & g);
            uint64_t t1 = hh + S1 + ch + K[i] + w[i];
            uint64_t S0 = (a >> 28 | a << 36) ^ (a >> 34 | a << 30) ^ (a >> 39 | a << 25);
            uint64_t maj = (a & b) ^ (a & c) ^ (b & c);
            uint64_t t2 = S0 + maj;
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    free(buf);
    for (int i = 0; i < 8; ++i) {
        uint64_t x = h[i];
        for (int j = 0; j < 8; ++j)
            out[8 * i + j] = (unsigned char)(x >> (56 - 8 * j));
    }
}

static void hy_sha512_raw(const unsigned char *data, size_t len, unsigned char out[64]) {
    static const uint64_t IV[8] = {0x6A09E667F3BCC908ULL, 0xBB67AE8584CAA73BULL,
                                   0x3C6EF372FE94F82BULL, 0xA54FF53A5F1D36F1ULL,
                                   0x510E527FADE682D1ULL, 0x9B05688C2B3E6C1FULL,
                                   0x1F83D9ABFB41BD6BULL, 0x5BE0CD19137E2179ULL};
    hy_sha512_iv_raw(data, len, IV, out);
}

/* T274：SHA-512/256（FIPS 180-4 §6.6），不同初值，截取前 32 字节 */
static void hy_sha512_256_raw(const unsigned char *data, size_t len, unsigned char out[32]) {
    static const uint64_t IV[8] = {0x22312194FC2BF72CULL, 0x9F555FA3C84C64C2ULL,
                                   0x2393B86B6F53B151ULL, 0x963877195940EABDULL,
                                   0x96283EE2A88EFFE3ULL, 0xBE5E1E2553863992ULL,
                                   0x2B0199FC2C85B8AAULL, 0x0EB72DDC81C52CA2ULL};
    unsigned char full[64];
    hy_sha512_iv_raw(data, len, IV, full);
    memcpy(out, full, 32);
}

/* T315：SHA-512/224（FIPS 180-4 §5.3.6.1），不同初值，截取前 28 字节 */
static void hy_sha512_224_raw(const unsigned char *data, size_t len, unsigned char out[28]) {
    static const uint64_t IV[8] = {0x8C3D37C819544DA2ULL, 0x73E1996689DCD4D6ULL,
                                   0x1DFAB7AE32FF9C82ULL, 0x679DD514582F9FCFULL,
                                   0x0F6D2B697BD44DA8ULL, 0x77E36F7304C48942ULL,
                                   0x3F9D85A86A1D36C8ULL, 0x1112E6AD91D692A1ULL};
    unsigned char full[64];
    hy_sha512_iv_raw(data, len, IV, full);
    memcpy(out, full, 28);
}

static HyVal hy_sha512(HyVal v) {
    const char *s = hy_need_str(v, "SHA512");
    unsigned char d[64];
    hy_sha512_raw((const unsigned char *)s, strlen(s), d);
    char hex[129];
    for (int i = 0; i < 64; ++i) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    return hy_str(hex);
}

static void hy_hmac_sha512_raw(const unsigned char *ks, size_t klen,
                              const unsigned char *ms, size_t mlen, unsigned char out[64]) {
    unsigned char key[128];
    memset(key, 0, 128);
    if (klen > 128) {
        hy_sha512_raw(ks, klen, key);
    } else {
        memcpy(key, ks, klen);
    }
    unsigned char ipad[128], opad[128];
    for (int i = 0; i < 128; ++i) {
        ipad[i] = (unsigned char)(key[i] ^ 0x36);
        opad[i] = (unsigned char)(key[i] ^ 0x5C);
    }
    unsigned char *inbuf = (unsigned char *)malloc(128 + mlen);
    if (!inbuf) hy_error("HMAC_SHA512 的 缓冲区 超出内存");
    memcpy(inbuf, ipad, 128);
    memcpy(inbuf + 128, ms, mlen);
    unsigned char inner[64];
    hy_sha512_raw(inbuf, 128 + mlen, inner);
    free(inbuf);
    unsigned char outbuf[192];
    memcpy(outbuf, opad, 128);
    memcpy(outbuf + 128, inner, 64);
    hy_sha512_raw(outbuf, 192, out);
}

static HyVal hy_hmac_sha512(HyVal k, HyVal m) {
    const char *ks = hy_need_str(k, "HMAC_SHA512 的 键");
    const char *ms = hy_need_str(m, "HMAC_SHA512 的 消息");
    unsigned char outer[64];
    hy_hmac_sha512_raw((const unsigned char *)ks, strlen(ks),
                       (const unsigned char *)ms, strlen(ms), outer);
    char hex[129];
    for (int i = 0; i < 64; ++i) snprintf(hex + 2 * i, 3, "%02x", outer[i]);
    return hy_str(hex);
}

/* T294：SHA-384（FIPS 180-4 §6.5），SHA-512 换初值后截取前 48 字节，输出 96 位小写十六进制 */
static void hy_sha384_raw(const unsigned char *data, size_t len, unsigned char out[48]) {
    static const uint64_t IV[8] = {0xCBBB9D5DC1059ED8ULL, 0x629A292A367CD507ULL,
                                   0x9159015A3070DD17ULL, 0x152FECD8F70E5939ULL,
                                   0x67332667FFC00B31ULL, 0x8EB44A8768581511ULL,
                                   0xDB0C2E0D64F98FA7ULL, 0x47B5481DBEFA4FA4ULL};
    unsigned char full[64];
    hy_sha512_iv_raw(data, len, IV, full);
    memcpy(out, full, 48);
}

static HyVal hy_sha384(HyVal v) {
    const char *s = hy_need_str(v, "SHA384");
    unsigned char d[48];
    hy_sha384_raw((const unsigned char *)s, strlen(s), d);
    char hex[97];
    for (int i = 0; i < 48; ++i) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    return hy_str(hex);
}

static void hy_hmac_sha384_raw(const unsigned char *ks, size_t klen,
                              const unsigned char *ms, size_t mlen, unsigned char out[48]) {
    unsigned char key[128];
    memset(key, 0, 128);
    if (klen > 128) {
        hy_sha384_raw(ks, klen, key);
    } else {
        memcpy(key, ks, klen);
    }
    unsigned char ipad[128], opad[128];
    for (int i = 0; i < 128; ++i) {
        ipad[i] = (unsigned char)(key[i] ^ 0x36);
        opad[i] = (unsigned char)(key[i] ^ 0x5C);
    }
    unsigned char *inbuf = (unsigned char *)malloc(128 + mlen);
    if (!inbuf) hy_error("HMAC_SHA384 的 缓冲区 超出内存");
    memcpy(inbuf, ipad, 128);
    memcpy(inbuf + 128, ms, mlen);
    unsigned char inner[48];
    hy_sha384_raw(inbuf, 128 + mlen, inner);
    free(inbuf);
    unsigned char outbuf[176];
    memcpy(outbuf, opad, 128);
    memcpy(outbuf + 128, inner, 48);
    hy_sha384_raw(outbuf, 176, out);
}

static HyVal hy_hmac_sha384(HyVal k, HyVal m) {
    const char *ks = hy_need_str(k, "HMAC_SHA384 的 键");
    const char *ms = hy_need_str(m, "HMAC_SHA384 的 消息");
    unsigned char outer[48];
    hy_hmac_sha384_raw((const unsigned char *)ks, strlen(ks),
                       (const unsigned char *)ms, strlen(ms), outer);
    char hex[97];
    for (int i = 0; i < 48; ++i) snprintf(hex + 2 * i, 3, "%02x", outer[i]);
    return hy_str(hex);
}

static HyVal hy_sha512_256(HyVal v) {
    const char *s = hy_need_str(v, "SHA512_256");
    unsigned char d[32];
    hy_sha512_256_raw((const unsigned char *)s, strlen(s), d);
    char hex[65];
    for (int i = 0; i < 32; ++i) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    return hy_str(hex);
}

/* T467：SHA-512/224 顶层（FIPS 180-4 6.7），输出 56 位小写十六进制 */
static HyVal hy_sha512_224(HyVal v) {
    const char *s = hy_need_str(v, "SHA512_224");
    unsigned char d[28];
    hy_sha512_224_raw((const unsigned char *)s, strlen(s), d);
    char hex[57];
    for (int i = 0; i < 28; ++i) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    return hy_str(hex);
}

/* T311：HMAC-SHA-512/256 原语（RFC 2104 / FIPS 198-1），分组 128 字节，摘要 32 字节 */
static void hy_hmac_sha512_256_raw(const unsigned char *ks, size_t klen,
                                   const unsigned char *ms, size_t mlen, unsigned char out[32]) {
    unsigned char key[128];
    memset(key, 0, 128);
    if (klen > 128) {
        hy_sha512_256_raw(ks, klen, key);
    } else {
        memcpy(key, ks, klen);
    }
    unsigned char ipad[128], opad[128];
    for (int i = 0; i < 128; ++i) {
        ipad[i] = (unsigned char)(key[i] ^ 0x36);
        opad[i] = (unsigned char)(key[i] ^ 0x5C);
    }
    unsigned char *inbuf = (unsigned char *)malloc(128 + mlen);
    if (!inbuf) hy_error("HMAC_SHA512_256 的 缓冲区 超出内存");
    memcpy(inbuf, ipad, 128);
    memcpy(inbuf + 128, ms, mlen);
    unsigned char inner[32];
    hy_sha512_256_raw(inbuf, 128 + mlen, inner);
    free(inbuf);
    unsigned char outbuf[160];
    memcpy(outbuf, opad, 128);
    memcpy(outbuf + 128, inner, 32);
    hy_sha512_256_raw(outbuf, 160, out);
}

/* T315：HMAC-SHA-512/224 原语（RFC 2104 / FIPS 198-1），分组 128 字节，摘要 28 字节 */
static void hy_hmac_sha512_224_raw(const unsigned char *ks, size_t klen,
                                   const unsigned char *ms, size_t mlen, unsigned char out[28]) {
    unsigned char key[128];
    memset(key, 0, 128);
    if (klen > 128) hy_sha512_224_raw(ks, klen, key);
    else memcpy(key, ks, klen);
    unsigned char ipad[128], opad[128];
    for (int i = 0; i < 128; ++i) {
        ipad[i] = (unsigned char)(key[i] ^ 0x36);
        opad[i] = (unsigned char)(key[i] ^ 0x5C);
    }
    unsigned char *inbuf = (unsigned char *)malloc(128 + mlen);
    if (!inbuf) hy_error("HMAC_SHA512_224 的 缓冲区 超出内存");
    memcpy(inbuf, ipad, 128);
    memcpy(inbuf + 128, ms, mlen);
    unsigned char inner[28];
    hy_sha512_224_raw(inbuf, 128 + mlen, inner);
    free(inbuf);
    unsigned char *outbuf = (unsigned char *)malloc(156);
    if (!outbuf) hy_error("HMAC_SHA512_224 的 缓冲区 超出内存");
    memcpy(outbuf, opad, 128);
    memcpy(outbuf + 128, inner, 28);
    hy_sha512_224_raw(outbuf, 156, out);
    free(outbuf);
}

static HyVal hy_hmac_sha512_256(HyVal k, HyVal m) {
    const char *ks = hy_need_str(k, "HMAC_SHA512_256 的 键");
    const char *ms = hy_need_str(m, "HMAC_SHA512_256 的 消息");
    unsigned char key[128];
    memset(key, 0, 128);
    if (strlen(ks) > 128) hy_sha512_256_raw((const unsigned char *)ks, strlen(ks), key);
    else memcpy(key, ks, strlen(ks));
    unsigned char ipad[128], opad[128];
    for (int i = 0; i < 128; ++i) {
        ipad[i] = (unsigned char)(key[i] ^ 0x36);
        opad[i] = (unsigned char)(key[i] ^ 0x5C);
    }
    size_t mlen = strlen(ms);
    unsigned char *inbuf = (unsigned char *)malloc(128 + mlen);
    if (!inbuf) hy_error("HMAC_SHA512_256 的 缓冲区 超出内存");
    memcpy(inbuf, ipad, 128);
    memcpy(inbuf + 128, ms, mlen);
    unsigned char inner[32];
    hy_sha512_256_raw(inbuf, 128 + mlen, inner);
    free(inbuf);
    unsigned char outbuf[160];
    memcpy(outbuf, opad, 128);
    memcpy(outbuf + 128, inner, 32);
    unsigned char outer[32];
    hy_sha512_256_raw(outbuf, 160, outer);
    char hex[65];
    for (int i = 0; i < 32; ++i) snprintf(hex + 2 * i, 3, "%02x", outer[i]);
    return hy_str(hex);
}

/* T316/T317：HMAC-SHA3 原语在文件后部定义，先声明以便 PBKDF2 分派 */
static void hy_hmac_sha3_raw(const unsigned char *ks, size_t klen,
                             const unsigned char *ms, size_t mlen,
                             size_t rate, size_t outbytes, unsigned char *out);

/* T494：HMAC-SHA512/224（RFC 2104 + FIPS 180-4 §5.3.6.1），分组 128 字节、输出 28 字节 */
static HyVal hy_hmac_sha512_224(HyVal k, HyVal m) {
    const char *ks = hy_need_str(k, "HMAC_SHA512_224 的 键");
    const char *ms = hy_need_str(m, "HMAC_SHA512_224 的 消息");
    unsigned char key[128];
    memset(key, 0, 128);
    if (strlen(ks) > 128) hy_sha512_224_raw((const unsigned char *)ks, strlen(ks), key);
    else memcpy(key, ks, strlen(ks));
    unsigned char ipad[128], opad[128];
    for (int i = 0; i < 128; ++i) {
        ipad[i] = (unsigned char)(key[i] ^ 0x36);
        opad[i] = (unsigned char)(key[i] ^ 0x5C);
    }
    size_t mlen = strlen(ms);
    unsigned char *inbuf = (unsigned char *)malloc(128 + mlen);
    if (!inbuf) hy_error("HMAC_SHA512_224 的 缓冲区 超出内存");
    memcpy(inbuf, ipad, 128);
    memcpy(inbuf + 128, ms, mlen);
    unsigned char inner[28];
    hy_sha512_224_raw(inbuf, 128 + mlen, inner);
    free(inbuf);
    unsigned char outbuf[156];
    memcpy(outbuf, opad, 128);
    memcpy(outbuf + 128, inner, 28);
    unsigned char outer[28];
    hy_sha512_224_raw(outbuf, 156, outer);
    char hex[57];
    for (int i = 0; i < 28; ++i) snprintf(hex + 2 * i, 3, "%02x", outer[i]);
    return hy_str(hex);
}

/* T269：PBKDF2-HMAC（RFC 8018 §5.2）；T299/T300 扩到 SHA-224 / SHA-384；
   T312/T316/T317 扩到 SHA-512/256 与 SHA3-256 / SHA3-512
   kind：0=SHA-256(32/64) 1=SHA-512(64/128) 2=SHA-224(28/64) 3=SHA-384(48/128)
         4=SHA-1(20/64) 5=SHA-512/256(32/128) 6=SHA3-256(32/136) 7=SHA3-512(64/72)
         8=SHA3-224(28/144) */
static void hy_pbkdf2_prf(int kind, const unsigned char *ks, size_t klen,
                          const unsigned char *ms, size_t mlen, unsigned char *out) {
    if (kind == 0) hy_hmac_sha256_raw(ks, klen, ms, mlen, out);
    else if (kind == 1) hy_hmac_sha512_raw(ks, klen, ms, mlen, out);
    else if (kind == 2) hy_hmac_sha224_raw(ks, klen, ms, mlen, out);
    else if (kind == 3) hy_hmac_sha384_raw(ks, klen, ms, mlen, out);
    else if (kind == 4) hy_hmac_sha1_raw(ks, klen, ms, mlen, out);
    else if (kind == 5) hy_hmac_sha512_256_raw(ks, klen, ms, mlen, out);
    else if (kind == 6) hy_hmac_sha3_raw(ks, klen, ms, mlen, 136, 32, out);
    else if (kind == 7) hy_hmac_sha3_raw(ks, klen, ms, mlen, 72, 64, out);
    else if (kind == 8) hy_hmac_sha3_raw(ks, klen, ms, mlen, 144, 28, out);
    else if (kind == 10) hy_hmac_sha3_raw(ks, klen, ms, mlen, 104, 48, out);
    else if (kind == 11) hy_hmac_sha512_224_raw(ks, klen, ms, mlen, out);
    else if (kind == 12) hy_hmac_sm3_raw(ks, klen, ms, mlen, out);
    else hy_hmac_sha3_raw(ks, klen, ms, mlen, 144, 28, out);
}

static HyVal hy_pbkdf2(HyVal pv, HyVal sv, HyVal iv, HyVal dv, int kind) {
    const char *nm = kind == 0 ? "PBKDF2_HMAC_SHA256"
                   : kind == 1 ? "PBKDF2_HMAC_SHA512"
                   : kind == 2 ? "PBKDF2_HMAC_SHA224"
                   : kind == 3 ? "PBKDF2_HMAC_SHA384"
                   
                   : kind == 4 ? "PBKDF2_HMAC_SHA1"
                   : kind == 5 ? "PBKDF2_HMAC_SHA512_256"
                   : kind == 6 ? "PBKDF2_HMAC_SHA3_256"
                   : kind == 7 ? "PBKDF2_HMAC_SHA3_512"
                   : kind == 8 ? "PBKDF2_HMAC_SHA3_224"
                   : kind == 10 ? "PBKDF2_HMAC_SHA3_384"
                   : kind == 11 ? "PBKDF2_HMAC_SHA512_224"
                   : kind == 12 ? "PBKDF2_HMAC_SM3" : "PBKDF2_HMAC_SHA3_224";
    char pmsg[64], smsg[64], imsg[64], omsg[64];
    snprintf(pmsg, sizeof pmsg, "%s 的 口令", nm);
    snprintf(smsg, sizeof smsg, "%s 的 盐", nm);
    snprintf(imsg, sizeof imsg, "%s 的 迭代数", nm);
    snprintf(omsg, sizeof omsg, "%s 的输出字节数", nm);
    const char *ps = hy_need_str(pv, pmsg);
    const char *ss = hy_need_str(sv, smsg);
    long long iters = hy_need_int(iv, imsg);
    long long dklen = hy_need_int(dv, omsg);
    if (iters < 1) { char m[160]; snprintf(m, sizeof m, "%s 的 迭代数 必须 大于 0", nm); hy_error(m); }
    if (iters > 10000000LL) { char m[160]; snprintf(m, sizeof m, "%s 的 迭代数 不能超过 10000000", nm); hy_error(m); }
    if (dklen < 1) { char m[160]; snprintf(m, sizeof m, "%s 的输出字节数 必须 大于 0", nm); hy_error(m); }
    if (dklen > 4096) { char m[160]; snprintf(m, sizeof m, "%s 的输出字节数 不能超过 4096", nm); hy_error(m); }
    int hlen = kind == 0 ? 32 : kind == 1 ? 64 : kind == 2 ? 28 : kind == 3 ? 48
             : kind == 4 ? 20 : kind == 5 ? 32 : kind == 6 ? 32
             : kind == 7 ? 64 : kind == 8 ? 28 : kind == 10 ? 48 : kind == 11 ? 28 : kind == 12 ? 32 : 28;
    size_t klen = strlen(ps), slen = strlen(ss);
    unsigned char *out = (unsigned char *)malloc((size_t)dklen);
    unsigned char *msg = (unsigned char *)malloc(slen + 4);
    if (!out || !msg) hy_error("PBKDF2 的 缓冲区 超出内存");
    long long done = 0, i = 1;
    while (done < dklen) {
        unsigned char num[4] = {(unsigned char)(i >> 24), (unsigned char)(i >> 16),
                                (unsigned char)(i >> 8), (unsigned char)i};
        memcpy(msg, ss, slen);
        memcpy(msg + slen, num, 4);
        unsigned char u[64], acc[64];
        hy_pbkdf2_prf(kind, (const unsigned char *)ps, klen, msg, slen + 4, u);
        memcpy(acc, u, (size_t)hlen);
        for (long long j = 1; j < iters; ++j) {
            hy_pbkdf2_prf(kind, (const unsigned char *)ps, klen, u, (size_t)hlen, u);
            for (int t = 0; t < hlen; ++t) acc[t] ^= u[t];
        }
        long long take = dklen - done < hlen ? dklen - done : hlen;
        memcpy(out + done, acc, (size_t)take);
        done += take;
        i += 1;
    }
    free(msg);
    char *hex = (char *)malloc((size_t)dklen * 2 + 1);
    if (!hex) hy_error("PBKDF2 的 缓冲区 超出内存");
    for (long long t = 0; t < dklen; ++t) snprintf(hex + 2 * t, 3, "%02x", out[t]);
    free(out);
    return hy_str_own(hex);
}

/* T387：scrypt（RFC 7914 §4/§6）：Salsa20/8 核心 + BlockMix + ROMix，
   外层两段 PBKDF2-HMAC-SHA256（迭代 1 次）。
   参数：N 为 2 的幂且 2..1048576；r 1..32；p 1..16；N*r ≤ 1048576；输出 1..4096 字节 */
static uint32_t hy_scr_rol(uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }

static void hy_scr_salsa8(const uint32_t in[16], uint32_t out[16]) {
    uint32_t x[16];
    memcpy(x, in, sizeof x);
    for (int r = 0; r < 4; ++r) {
        x[4] ^= hy_scr_rol(x[0] + x[12], 7);  x[8] ^= hy_scr_rol(x[4] + x[0], 9);
        x[12] ^= hy_scr_rol(x[8] + x[4], 13); x[0] ^= hy_scr_rol(x[12] + x[8], 18);
        x[9] ^= hy_scr_rol(x[5] + x[1], 7);   x[13] ^= hy_scr_rol(x[9] + x[5], 9);
        x[1] ^= hy_scr_rol(x[13] + x[9], 13); x[5] ^= hy_scr_rol(x[1] + x[13], 18);
        x[14] ^= hy_scr_rol(x[10] + x[6], 7); x[2] ^= hy_scr_rol(x[14] + x[10], 9);
        x[6] ^= hy_scr_rol(x[2] + x[14], 13); x[10] ^= hy_scr_rol(x[6] + x[2], 18);
        x[3] ^= hy_scr_rol(x[15] + x[11], 7); x[7] ^= hy_scr_rol(x[3] + x[15], 9);
        x[11] ^= hy_scr_rol(x[7] + x[3], 13); x[15] ^= hy_scr_rol(x[11] + x[7], 18);
        x[1] ^= hy_scr_rol(x[0] + x[3], 7);   x[2] ^= hy_scr_rol(x[1] + x[0], 9);
        x[3] ^= hy_scr_rol(x[2] + x[1], 13);  x[0] ^= hy_scr_rol(x[3] + x[2], 18);
        x[6] ^= hy_scr_rol(x[5] + x[4], 7);   x[7] ^= hy_scr_rol(x[6] + x[5], 9);
        x[4] ^= hy_scr_rol(x[7] + x[6], 13);  x[5] ^= hy_scr_rol(x[4] + x[7], 18);
        x[11] ^= hy_scr_rol(x[10] + x[9], 7); x[8] ^= hy_scr_rol(x[11] + x[10], 9);
        x[9] ^= hy_scr_rol(x[8] + x[11], 13); x[10] ^= hy_scr_rol(x[9] + x[8], 18);
        x[12] ^= hy_scr_rol(x[15] + x[14], 7); x[13] ^= hy_scr_rol(x[12] + x[15], 9);
        x[14] ^= hy_scr_rol(x[13] + x[12], 13); x[15] ^= hy_scr_rol(x[14] + x[13], 18);
    }
    for (int i = 0; i < 16; ++i) out[i] = in[i] + x[i];
}

/* 2r 个 64 字节块（每块 16 个 32 位小端字）：X = 末块；逐块 X = Salsa8(X ^ B[i])；
   输出按偶数块在前、奇数块在后重排。src 与 dst 不可重叠 */
static void hy_scr_blockmix(const uint32_t *src, int r, uint32_t *dst) {
    uint32_t x[16], y[32 * 16];
    memcpy(x, src + (2 * r - 1) * 16, sizeof x);
    for (int i = 0; i < 2 * r; ++i) {
        uint32_t t[16];
        for (int k = 0; k < 16; ++k) t[k] = x[k] ^ src[i * 16 + k];
        hy_scr_salsa8(t, x);
        memcpy(y + i * 16, x, sizeof x);
    }
    for (int i = 0; i < r; ++i) memcpy(dst + i * 16, y + (2 * i) * 16, 64);
    for (int i = 0; i < r; ++i) memcpy(dst + (r + i) * 16, y + (2 * i + 1) * 16, 64);
}

static void hy_scr_romix(uint32_t *b, int r, int n, uint32_t *v, uint32_t *t1, uint32_t *t2, uint32_t *t3) {
    size_t w = (size_t)32 * r;
    uint32_t *cur = b, *dst = t1;
    for (int i = 0; i < n; ++i) {
        memcpy(v + (size_t)i * w, cur, w * 4);
        hy_scr_blockmix(cur, r, dst);
        uint32_t *sw = cur; cur = dst; dst = sw;
    }
    for (int i = 0; i < n; ++i) {
        int j = (int)(cur[(size_t)(2 * r - 1) * 16] & (uint32_t)(n - 1));
        for (size_t k = 0; k < w; ++k) t2[k] = cur[k] ^ v[(size_t)j * w + k];
        hy_scr_blockmix(t2, r, t3);
        cur = t3;
    }
    if (cur != b) memcpy(b, cur, w * 4);
}

static void hy_scr_pbkdf2(const unsigned char *pw, size_t pwlen,
                          const unsigned char *salt, size_t slen, unsigned char *out, size_t outlen) {
    unsigned char *msg = (unsigned char *)malloc(slen + 4);
    if (!msg) hy_error("SCRYPT 的 缓冲区 超出内存");
    memcpy(msg, salt, slen);
    size_t done = 0;
    uint32_t i = 1;
    while (done < outlen) {
        msg[slen] = (unsigned char)(i >> 24); msg[slen + 1] = (unsigned char)(i >> 16);
        msg[slen + 2] = (unsigned char)(i >> 8); msg[slen + 3] = (unsigned char)i;
        unsigned char u[32];
        hy_hmac_sha256_raw(pw, pwlen, msg, slen + 4, u);
        size_t take = outlen - done < 32 ? outlen - done : 32;
        memcpy(out + done, u, take);
        done += take;
        i += 1;
    }
    free(msg);
}

static HyVal hy_scrypt(HyVal pv, HyVal sv, HyVal nv, HyVal rv, HyVal pv2, HyVal dv) {
    const char *nm = "SCRYPT";
    const char *ps = hy_need_str(pv, "SCRYPT 的 口令");
    const char *ss = hy_need_str(sv, "SCRYPT 的 盐");
    long long n = hy_need_int(nv, "SCRYPT 的 N");
    long long r = hy_need_int(rv, "SCRYPT 的 r");
    long long p = hy_need_int(pv2, "SCRYPT 的 p");
    long long dklen = hy_need_int(dv, "SCRYPT 的输出字节数");
    if (n < 2 || n > 1048576LL || (n & (n - 1)) != 0)
        hy_error("SCRYPT 的 N 必须是 2 的幂且在 2..1048576 之间");
    if (r < 1 || r > 32) hy_error("SCRYPT 的 r 必须在 1..32 之间");
    if (p < 1 || p > 16) hy_error("SCRYPT 的 p 必须在 1..16 之间");
    if (n * r > 1048576LL) hy_error("SCRYPT 的 N*r 不能超过 1048576");
    if (dklen < 1 || dklen > 4096) hy_error("SCRYPT 的输出字节数 必须在 1..4096 之间");
    size_t pwlen = strlen(ps), slen = strlen(ss);
    size_t w = (size_t)32 * (size_t)r;                    /* 每块 128*r 字节 = 32r 个字 */
    size_t blen = (size_t)p * 128 * (size_t)r;
    unsigned char *big = (unsigned char *)malloc(blen ? blen : 1);
    uint32_t *v = (uint32_t *)malloc((size_t)n * w * 4);
    uint32_t *t1 = (uint32_t *)malloc(w * 4);
    uint32_t *t2 = (uint32_t *)malloc(w * 4);
    uint32_t *t3 = (uint32_t *)malloc(w * 4);
    unsigned char *fin = (unsigned char *)malloc((size_t)dklen);
    if (!big || !v || !t1 || !t2 || !t3 || !fin) hy_error("SCRYPT 的 缓冲区 超出内存");
    hy_scr_pbkdf2((const unsigned char *)ps, pwlen, (const unsigned char *)ss, slen, big, blen);
    for (long long pi = 0; pi < p; ++pi) {
        unsigned char *chunk = big + (size_t)pi * 128 * (size_t)r;
        uint32_t *b = (uint32_t *)malloc(w * 4);
        if (!b) hy_error("SCRYPT 的 缓冲区 超出内存");
        for (size_t t = 0; t < w; ++t) {
            size_t off = t * 4;
            b[t] = (uint32_t)chunk[off] | ((uint32_t)chunk[off + 1] << 8)
                 | ((uint32_t)chunk[off + 2] << 16) | ((uint32_t)chunk[off + 3] << 24);
        }
        hy_scr_romix(b, (int)r, (int)n, v, t1, t2, t3);
        for (size_t t = 0; t < w; ++t) {
            size_t off = t * 4;
            chunk[off] = (unsigned char)b[t];
            chunk[off + 1] = (unsigned char)(b[t] >> 8);
            chunk[off + 2] = (unsigned char)(b[t] >> 16);
            chunk[off + 3] = (unsigned char)(b[t] >> 24);
        }
        free(b);
    }
    free(v); free(t1); free(t2); free(t3);
    hy_scr_pbkdf2((const unsigned char *)ps, pwlen, big, blen, fin, (size_t)dklen);
    char *hex = (char *)malloc((size_t)dklen * 2 + 1);
    if (!hex) hy_error("SCRYPT 的 缓冲区 超出内存");
    for (long long t = 0; t < dklen; ++t) snprintf(hex + 2 * t, 3, "%02x", fin[t]);
    free(big); free(fin);
    (void)nm;
    return hy_str_own(hex);
}

/* T391：Base32 / Base32hex 编解码（RFC 4648 §6/§7）
   5 位一组，编码补 '=' 到 8 的倍数；解码不区分大小写、只允许末尾补位（0/1/3/4/6），
   并校验末字符未用低位为零（§3.5 规范编码）。解码结果须是合法 UTF-8 且不含 U+0000。 */
static int hy_utf8_valid(const unsigned char *p, long long n);

static HyVal hy_b32_encode(HyVal v, const char *alpha, const char *nm) {
    const char *s = hy_need_str(v, nm);
    size_t n = strlen(s);
    size_t need = (n * 8 + 4) / 5;
    size_t total = ((need + 7) / 8) * 8;
    char *out = (char *)malloc(total + 1);
    if (!out) hy_error("Base32 编码 缓冲区超出内存");
    size_t g = 0;
    unsigned acc = 0;
    size_t bits = 0;
    for (size_t i = 0; i < n; ++i) {
        acc = ((acc << 8) | (unsigned char)s[i]) & 0xFFFFu;
        bits += 8;
        while (bits >= 5) {
            bits -= 5;
            out[g++] = alpha[(acc >> bits) & 31u];
        }
    }
    if (bits > 0) out[g++] = alpha[(acc << (5 - bits)) & 31u];
    while (g < total) out[g++] = '=';
    out[g] = 0;
    HyVal r = hy_str(out);
    free(out);
    return r;
}

static HyVal hy_b32_decode(HyVal v, const char *alpha, const char *nm) {
    const char *s = hy_need_str(v, nm);
    size_t n = strlen(s);
    char msg[256];
    if (n % 8 != 0) {
        snprintf(msg, sizeof msg, "%s 的 文本 长度 必须是 8 的倍数，实际是 %zu", nm, n);
        hy_error(msg);
    }
    unsigned char *vals = (unsigned char *)malloc(n + 1);
    if (!vals) hy_error("Base32 解码 缓冲区超出内存");
    size_t w = 0, pad = 0;
    int seen = 0;
    for (size_t i = 0; i < n; ++i) {
        char ch = s[i];
        if (ch == '=') { seen = 1; ++pad; continue; }
        if (seen) {
            snprintf(msg, sizeof msg, "%s 的 文本 补位符之后不能再有数据，第 %zu 位", nm, i);
            hy_error(msg);
        }
        char up = (ch >= 'a' && ch <= 'z') ? (char)(ch - 32) : ch;
        int pos = -1;
        for (int k = 0; k < 32; ++k) if (alpha[k] == up) { pos = k; break; }
        if (pos < 0) {
            snprintf(msg, sizeof msg, "%s 的 文本 第 %zu 位出现非法字符 “%c”", nm, i, ch);
            hy_error(msg);
        }
        vals[w++] = (unsigned char)pos;
    }
    if (pad != 0 && pad != 1 && pad != 3 && pad != 4 && pad != 6) {
        snprintf(msg, sizeof msg, "%s 的 文本 补位符个数不合法，实际是 %zu", nm, pad);
        hy_error(msg);
    }
    size_t chk = w % 8;
    if (w > 0 && chk != 0) {
        unsigned mask = chk == 2 ? 3u : chk == 4 ? 15u : chk == 5 ? 1u : 7u;
        if ((vals[w - 1] & mask) != 0) {
            snprintf(msg, sizeof msg, "%s 的 文本 末尾字符有非零的多余位", nm);
            hy_error(msg);
        }
    }
    unsigned char *buf = (unsigned char *)malloc((w / 8) * 5 + 2);
    if (!buf) hy_error("Base32 解码 缓冲区超出内存");
    size_t len = 0;
    unsigned acc = 0;
    size_t bits = 0;
    for (size_t i = 0; i < w; ++i) {
        acc = ((acc << 5) | vals[i]) & 0xFFFFu;
        bits += 5;
        if (bits >= 8) {
            bits -= 8;
            buf[len++] = (unsigned char)((acc >> bits) & 0xFFu);
        }
    }
    buf[len] = 0;
    for (size_t i = 0; i < len; ++i) {
        if (buf[i] == 0) {
            snprintf(msg, sizeof msg, "%s 的 文本 解码结果含 U+0000，汉言文本不支持", nm);
            hy_error(msg);
        }
    }
    if (!hy_utf8_valid(buf, (long long)len)) {
        snprintf(msg, sizeof msg, "%s 的 文本 解码结果不是合法的 UTF-8 序列", nm);
        hy_error(msg);
    }
    HyVal r = hy_str((const char *)buf);
    free(buf);
    free(vals);
    return r;
}

static HyVal hy_base32(HyVal v) {
    return hy_b32_encode(v, "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567", "BASE32 的 文本");
}

static HyVal hy_base32_decode(HyVal v) {
    return hy_b32_decode(v, "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567", "BASE32解码");
}

static HyVal hy_base32hex(HyVal v) {
    return hy_b32_encode(v, "0123456789ABCDEFGHIJKLMNOPQRSTUV", "BASE32HEX 的 文本");
}

static HyVal hy_base32hex_decode(HyVal v) {
    return hy_b32_decode(v, "0123456789ABCDEFGHIJKLMNOPQRSTUV", "BASE32HEX解码");
}

/* T395：BASE45（RFC 9285 §4）。字母表 45 个字符：
   0-9 A-Z 空格 $%*+-./:；两字节 → 3 个 45 进制位，单字节 → 2 个 45 进制位。 */
static const char HY_B45_ALPHA[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ $%*+-./:";

static HyVal hy_b45_encode(HyVal v) {
    const char *s = hy_need_str(v, "BASE45 的 文本");
    size_t n = strlen(s);
    size_t total = (n / 2) * 3 + (n % 2) * 2;
    char *out = (char *)malloc(total + 1);
    if (!out) hy_error("BASE45 编码 缓冲区超出内存");
    size_t g = 0, i = 0;
    while (i < n) {
        if (i + 1 < n) {
            unsigned v0 = (unsigned)(unsigned char)s[i] * 256u + (unsigned)(unsigned char)s[i + 1];
            i += 2;
            out[g++] = HY_B45_ALPHA[v0 % 45u];
            v0 /= 45u;
            out[g++] = HY_B45_ALPHA[v0 % 45u];
            v0 /= 45u;
            out[g++] = HY_B45_ALPHA[v0];
        } else {
            unsigned v0 = (unsigned)(unsigned char)s[i];
            i += 1;
            out[g++] = HY_B45_ALPHA[v0 % 45u];
            out[g++] = HY_B45_ALPHA[v0 / 45u];
        }
    }
    out[g] = 0;
    HyVal r = hy_str(out);
    free(out);
    return r;
}

static int hy_b45_pos(char ch) {
    for (int k = 0; k < 45; ++k) if (HY_B45_ALPHA[k] == ch) return k;
    return -1;
}

static HyVal hy_b45_decode(HyVal v) {
    const char *s = hy_need_str(v, "BASE45解码 的 文本");
    size_t n = strlen(s);
    char msg[256];
    if (n % 3 == 1) {
        snprintf(msg, sizeof msg, "BASE45解码 的 文本 长度不能是 1 mod 3，实际是 %zu", n);
        hy_error(msg);
    }
    size_t cap = (n / 3) * 2 + 2;
    unsigned char *buf = (unsigned char *)malloc(cap + 1);
    if (!buf) hy_error("BASE45 解码 缓冲区超出内存");
    size_t len = 0, i = 0;
    while (i < n) {
        if (i + 2 < n) {
            int p0 = hy_b45_pos(s[i]), p1 = hy_b45_pos(s[i + 1]), p2 = hy_b45_pos(s[i + 2]);
            if (p0 < 0 || p1 < 0 || p2 < 0) {
                size_t bad = p0 < 0 ? i : (p1 < 0 ? i + 1 : i + 2);
                snprintf(msg, sizeof msg, "BASE45解码 的 文本 第 %zu 位出现非法字符 “%c”", bad, s[bad]);
                hy_error(msg);
            }
            unsigned v0 = (unsigned)p2 * 2025u + (unsigned)p1 * 45u + (unsigned)p0;
            if (v0 >= 65536u) {
                snprintf(msg, sizeof msg, "BASE45解码 的 文本 第 %zu 位起的三字符组超出 16 位取值范围", i);
                hy_error(msg);
            }
            buf[len++] = (unsigned char)(v0 / 256u);
            buf[len++] = (unsigned char)(v0 % 256u);
            i += 3;
        } else {
            int p0 = hy_b45_pos(s[i]), p1 = hy_b45_pos(s[i + 1]);
            if (p0 < 0 || p1 < 0) {
                size_t bad = p0 < 0 ? i : i + 1;
                snprintf(msg, sizeof msg, "BASE45解码 的 文本 第 %zu 位出现非法字符 “%c”", bad, s[bad]);
                hy_error(msg);
            }
            unsigned v0 = (unsigned)p1 * 45u + (unsigned)p0;
            if (v0 >= 256u) {
                snprintf(msg, sizeof msg, "BASE45解码 的 文本 第 %zu 位起的双字符组超出 8 位取值范围", i);
                hy_error(msg);
            }
            buf[len++] = (unsigned char)v0;
            i += 2;
        }
    }
    buf[len] = 0;
    for (size_t k = 0; k < len; ++k) {
        if (buf[k] == 0) {
            snprintf(msg, sizeof msg, "BASE45解码 的 文本 解码结果含 U+0000，汉言文本不支持");
            hy_error(msg);
        }
    }
    if (!hy_utf8_valid(buf, (long long)len)) {
        snprintf(msg, sizeof msg, "BASE45解码 的 文本 解码结果不是合法的 UTF-8 序列");
        hy_error(msg);
    }
    HyVal r = hy_str((const char *)buf);
    free(buf);
    return r;
}

static HyVal hy_base45(HyVal v) { return hy_b45_encode(v); }
static HyVal hy_base45_decode(HyVal v) { return hy_b45_decode(v); }

/* T278/T305/T306：HKDF（RFC 5869 §2.2/§2.3），kind 0/1/2/3 = SHA-256/512/224/384；
   盐为空按规范取 hlen 个零字节；输出 1..255*hlen 字节的小写十六进制 */
static void hy_hkdf_prf(int kind, const unsigned char *ks, size_t klen,
                        const unsigned char *ms, size_t mlen, unsigned char *out) {
    if (kind == 0) hy_hmac_sha256_raw(ks, klen, ms, mlen, out);
    else if (kind == 1) hy_hmac_sha512_raw(ks, klen, ms, mlen, out);
    else if (kind == 2) hy_hmac_sha224_raw(ks, klen, ms, mlen, out);
    else if (kind == 3) hy_hmac_sha384_raw(ks, klen, ms, mlen, out);
    else if (kind == 4) hy_hmac_sha1_raw(ks, klen, ms, mlen, out);
    else if (kind == 5) hy_hmac_sha512_256_raw(ks, klen, ms, mlen, out);
    else if (kind == 6) hy_hmac_sha512_224_raw(ks, klen, ms, mlen, out);
    else if (kind == 7) hy_hmac_sha3_raw(ks, klen, ms, mlen, 136, 32, out);
    else if (kind == 8) hy_hmac_sha3_raw(ks, klen, ms, mlen, 72, 64, out);
    else if (kind == 9) hy_hmac_sha3_raw(ks, klen, ms, mlen, 144, 28, out);
    else if (kind == 10) hy_hmac_sha3_raw(ks, klen, ms, mlen, 104, 48, out);
    else if (kind == 11) hy_hmac_sm3_raw(ks, klen, ms, mlen, out);
    else hy_hmac_sha3_raw(ks, klen, ms, mlen, 144, 28, out);
}

static HyVal hy_hkdf(HyVal iv, HyVal sv, HyVal fv, HyVal lv, int kind) {
    const char *nm = kind == 0 ? "HKDF_SHA256" : kind == 1 ? "HKDF_SHA512"
                     : kind == 2 ? "HKDF_SHA224" : kind == 3 ? "HKDF_SHA384"
                     
                     : kind == 4 ? "HKDF_SHA1"
                     : kind == 5 ? "HKDF_SHA512_256" : kind == 6 ? "HKDF_SHA512_224"
                     : kind == 7 ? "HKDF_SHA3_256" : kind == 8 ? "HKDF_SHA3_512"
                     : kind == 9 ? "HKDF_SHA3_224" : kind == 10 ? "HKDF_SHA3_384"
                     : kind == 11 ? "HKDF_SM3" : "HKDF_SHA3_224";
    int hlen = kind == 0 ? 32 : kind == 1 ? 64 : kind == 2 ? 28 : kind == 3 ? 48
             : kind == 4 ? 20 : kind == 5 ? 32 : kind == 6 ? 28 : kind == 7 ? 32
             : kind == 8 ? 64 : kind == 9 ? 28 : kind == 10 ? 48 : kind == 11 ? 32 : 28;
    int maxlen = hlen * 255;
    char imsg[64], smsg[64], fmsg[64], lmsg[64];
    snprintf(imsg, sizeof imsg, "%s 的 材料", nm);
    snprintf(smsg, sizeof smsg, "%s 的 盐", nm);
    snprintf(fmsg, sizeof fmsg, "%s 的信息", nm);
    snprintf(lmsg, sizeof lmsg, "%s 的输出字节数", nm);
    const char *im = hy_need_str(iv, imsg);
    const char *ss = hy_need_str(sv, smsg);
    const char *fs = hy_need_str(fv, fmsg);
    long long length = hy_need_int(lv, lmsg);
    if (length < 1) { char m[160]; snprintf(m, sizeof m, "%s 的输出字节数 必须 大于 0", nm); hy_error(m); }
    if (length > maxlen) { char m[160]; snprintf(m, sizeof m, "%s 的输出字节数 不能超过 %d", nm, maxlen); hy_error(m); }
    size_t ilen = strlen(im), slen = strlen(ss), flen = strlen(fs);
    unsigned char zero[144];  /* 最大分组是 SHA3-224 的速率 144 字节 */
    memset(zero, 0, sizeof zero);
    unsigned char prk[64];
    const unsigned char *salt = (const unsigned char *)ss;
    size_t saltlen = slen;
    if (slen == 0) { salt = zero; saltlen = (size_t)hlen; }
    hy_hkdf_prf(kind, salt, saltlen, (const unsigned char *)im, ilen, prk);
    unsigned char *out = (unsigned char *)malloc((size_t)length);
    unsigned char *msg = (unsigned char *)malloc((size_t)hlen + flen + 4);
    if (!out || !msg) hy_error("HKDF 的 缓冲区 超出内存");
    long long done = 0, i = 1;
    unsigned char prev[64];
    size_t prevlen = 0;
    while (done < length) {
        memcpy(msg, prev, prevlen);
        memcpy(msg + prevlen, fs, flen);
        /* RFC 5869 §2.3：计数器 i 是单个字节（1..255） */
        msg[prevlen + flen] = (unsigned char)i;
        hy_hkdf_prf(kind, prk, (size_t)hlen, msg, prevlen + flen + 1, prev);
        prevlen = (size_t)hlen;
        long long take = length - done < hlen ? length - done : hlen;
        memcpy(out + done, prev, (size_t)take);
        done += take;
        i += 1;
    }
    free(msg);
    char *hex = (char *)malloc((size_t)length * 2 + 1);
    if (!hex) hy_error("HKDF 的 缓冲区 超出内存");
    for (long long t = 0; t < length; ++t) snprintf(hex + 2 * t, 3, "%02x", out[t]);
    free(out);
    return hy_str_own(hex);
}

/* T283：BLAKE2b / BLAKE2s（RFC 7693），分组 128 / 64 字节，输出 64 / 32 字节，可选键 1..64 / 1..32 字节 */
static const uint64_t hy_b2b_iv[8] = {
    0x6A09E667F3BCC908ULL, 0xBB67AE8584CAA73BULL, 0x3C6EF372FE94F82BULL, 0xA54FF53A5F1D36F1ULL,
    0x510E527FADE682D1ULL, 0x9B05688C2B3E6C1FULL, 0x1F83D9ABFB41BD6BULL, 0x5BE0CD19137E2179ULL,
};
static const uint32_t hy_b2s_iv[8] = {
    0x6A09E667u, 0xBB67AE85u, 0x3C6EF372u, 0xA54FF53Au,
    0x510E527Fu, 0x9B05688Cu, 0x1F83D9ABu, 0x5BE0CD19u,
};
static const unsigned char hy_b2_sigma[10][16] = {
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15},
    {14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3},
    {11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4},
    {7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8},
    {9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13},
    {2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9},
    {12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11},
    {13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10},
    {6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5},
    {10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0},
};

static uint64_t hy_b2r64(uint64_t x, int n) { return (x >> n) | (x << (64 - n)); }
static uint32_t hy_b2r32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

static void hy_b2b_g(uint64_t v[16], int a, int b, int c, int d, uint64_t x, uint64_t y) {
    v[a] = v[a] + v[b] + x;
    v[d] = hy_b2r64(v[d] ^ v[a], 32);
    v[c] = v[c] + v[d];
    v[b] = hy_b2r64(v[b] ^ v[c], 24);
    v[a] = v[a] + v[b] + y;
    v[d] = hy_b2r64(v[d] ^ v[a], 16);
    v[c] = v[c] + v[d];
    v[b] = hy_b2r64(v[b] ^ v[c], 63);
}

static void hy_b2s_g(uint32_t v[16], int a, int b, int c, int d, uint32_t x, uint32_t y) {
    v[a] = v[a] + v[b] + x;
    v[d] = hy_b2r32(v[d] ^ v[a], 16);
    v[c] = v[c] + v[d];
    v[b] = hy_b2r32(v[b] ^ v[c], 12);
    v[a] = v[a] + v[b] + y;
    v[d] = hy_b2r32(v[d] ^ v[a], 8);
    v[c] = v[c] + v[d];
    v[b] = hy_b2r32(v[b] ^ v[c], 7);
}

static void hy_b2b_compress(uint64_t h[8], const unsigned char *p, uint64_t t, int last) {
    uint64_t v[16], m[16];
    for (int i = 0; i < 16; ++i) {
        uint64_t x = 0;
        for (int j = 0; j < 8; ++j) x |= (uint64_t)p[8 * i + j] << (8 * j);
        m[i] = x;
    }
    for (int i = 0; i < 8; ++i) { v[i] = h[i]; v[i + 8] = hy_b2b_iv[i]; }
    v[12] ^= t;
    if (last) v[14] = ~v[14];
    for (int r = 0; r < 12; ++r) {
        const unsigned char *sg = hy_b2_sigma[r % 10];
        hy_b2b_g(v, 0, 4, 8, 12, m[sg[0]], m[sg[1]]);
        hy_b2b_g(v, 1, 5, 9, 13, m[sg[2]], m[sg[3]]);
        hy_b2b_g(v, 2, 6, 10, 14, m[sg[4]], m[sg[5]]);
        hy_b2b_g(v, 3, 7, 11, 15, m[sg[6]], m[sg[7]]);
        hy_b2b_g(v, 0, 5, 10, 15, m[sg[8]], m[sg[9]]);
        hy_b2b_g(v, 1, 6, 11, 12, m[sg[10]], m[sg[11]]);
        hy_b2b_g(v, 2, 7, 8, 13, m[sg[12]], m[sg[13]]);
        hy_b2b_g(v, 3, 4, 9, 14, m[sg[14]], m[sg[15]]);
    }
    for (int i = 0; i < 8; ++i) h[i] ^= v[i] ^ v[i + 8];
}

static void hy_b2s_compress(uint32_t h[8], const unsigned char *p, uint64_t t, int last) {
    uint32_t v[16], m[16];
    for (int i = 0; i < 16; ++i) {
        uint32_t x = 0;
        for (int j = 0; j < 4; ++j) x |= (uint32_t)p[4 * i + j] << (8 * j);
        m[i] = x;
    }
    for (int i = 0; i < 8; ++i) { v[i] = h[i]; v[i + 8] = hy_b2s_iv[i]; }
    v[12] ^= (uint32_t)t;
    v[13] ^= (uint32_t)(t >> 32);
    if (last) v[14] = ~v[14];
    for (int r = 0; r < 10; ++r) {
        const unsigned char *sg = hy_b2_sigma[r];
        hy_b2s_g(v, 0, 4, 8, 12, m[sg[0]], m[sg[1]]);
        hy_b2s_g(v, 1, 5, 9, 13, m[sg[2]], m[sg[3]]);
        hy_b2s_g(v, 2, 6, 10, 14, m[sg[4]], m[sg[5]]);
        hy_b2s_g(v, 3, 7, 11, 15, m[sg[6]], m[sg[7]]);
        hy_b2s_g(v, 0, 5, 10, 15, m[sg[8]], m[sg[9]]);
        hy_b2s_g(v, 1, 6, 11, 12, m[sg[10]], m[sg[11]]);
        hy_b2s_g(v, 2, 7, 8, 13, m[sg[12]], m[sg[13]]);
        hy_b2s_g(v, 3, 4, 9, 14, m[sg[14]], m[sg[15]]);
    }
    for (int i = 0; i < 8; ++i) h[i] ^= v[i] ^ v[i + 8];
}

/* 通用入口：key 为空指针表示无键；键长上限等于分组长度（64 / 32） */
static void hy_blake2_raw(const unsigned char *data, size_t len, const unsigned char *key,
                          size_t klen, int wide, int outlen, unsigned char *out) {
    int blk = wide ? 128 : 64;
    size_t total = (klen ? (size_t)blk : 0) + len;
    unsigned char *buf = (unsigned char *)calloc(total ? total : 1, 1);
    uint64_t h64[8];
    uint32_t h32[8];
    if (!buf) hy_error(wide ? "BLAKE2B 的 缓冲区 超出内存" : "BLAKE2S 的 缓冲区 超出内存");
    if (klen) { memcpy(buf, key, klen); memcpy(buf + blk, data, len); }
    else memcpy(buf, data, len);
    size_t pos = 0;
    uint64_t t = 0;
    if (wide) {
        for (int i = 0; i < 8; ++i) h64[i] = hy_b2b_iv[i];
        h64[0] ^= 0x01010000ULL ^ ((uint64_t)klen << 8) ^ (uint64_t)outlen;
        while (total - pos > (size_t)blk) {
            hy_b2b_compress(h64, buf + pos, t + (uint64_t)blk, 0);
            pos += (size_t)blk; t += (uint64_t)blk;
        }
        unsigned char last[128];
        memset(last, 0, sizeof last);
        memcpy(last, buf + pos, total - pos);
        hy_b2b_compress(h64, last, t + (uint64_t)(total - pos), 1);
        for (int i = 0; i < 8; ++i)
            for (int j = 0; j < 8; ++j) out[8 * i + j] = (unsigned char)(h64[i] >> (8 * j));
    } else {
        for (int i = 0; i < 8; ++i) h32[i] = hy_b2s_iv[i];
        h32[0] ^= 0x01010000u ^ ((uint32_t)klen << 8) ^ (uint32_t)outlen;
        while (total - pos > (size_t)blk) {
            hy_b2s_compress(h32, buf + pos, t + (uint64_t)blk, 0);
            pos += (size_t)blk; t += (uint64_t)blk;
        }
        unsigned char last[64];
        memset(last, 0, sizeof last);
        memcpy(last, buf + pos, total - pos);
        hy_b2s_compress(h32, last, t + (uint64_t)(total - pos), 1);
        for (int i = 0; i < 8; ++i)
            for (int j = 0; j < 4; ++j) out[4 * i + j] = (unsigned char)(h32[i] >> (8 * j));
    }
    free(buf);
}

static HyVal hy_blake2(HyVal v, int wide) {
    const char *s = hy_need_str(v, wide ? "BLAKE2B 的 文本" : "BLAKE2S 的 文本");
    size_t len = strlen(s);
    if (len > 1048576) hy_error(wide ? "BLAKE2B 的 文本 长度 不能超过 1048576 字节"
                                     : "BLAKE2S 的 文本 长度 不能超过 1048576 字节");
    unsigned char d[64];
    hy_blake2_raw((const unsigned char *)s, len, NULL, 0, wide, wide ? 64 : 32, d);
    int n = wide ? 64 : 32;
    char *hex = (char *)malloc((size_t)2 * n + 1);
    if (!hex) hy_error(wide ? "BLAKE2B 的 缓冲区 超出内存" : "BLAKE2S 的 缓冲区 超出内存");
    for (int i = 0; i < n; ++i) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    return hy_str_own(hex);
}

static HyVal hy_blake2b(HyVal v) { return hy_blake2(v, 1); }
static HyVal hy_blake2s(HyVal v) { return hy_blake2(v, 0); }

static HyVal hy_blake2_key(HyVal kv, HyVal mv, int wide) {
    const char *nm = wide ? "BLAKE2B_键控" : "BLAKE2S_键控";
    const char *k = hy_need_str(kv, wide ? "BLAKE2B_键控 的 键" : "BLAKE2S_键控 的 键");
    const char *m = hy_need_str(mv, wide ? "BLAKE2B_键控 的 文本" : "BLAKE2S_键控 的 文本");
    size_t klen = strlen(k), mlen = strlen(m);
    int maxk = wide ? 64 : 32;
    if (klen < 1 || klen > (size_t)maxk) {
        char msg[200];
        snprintf(msg, sizeof msg, "%s 的 键 长度 必须在 1 到 %d 字节之间，实际是 %zu", nm, maxk, klen);
        hy_error(msg);
    }
    if (mlen > 1048576) {
        char msg[200];
        snprintf(msg, sizeof msg, "%s 的 文本 长度 不能超过 1048576 字节", nm);
        hy_error(msg);
    }
    unsigned char d[64];
    hy_blake2_raw((const unsigned char *)m, mlen, (const unsigned char *)k, klen, wide, wide ? 64 : 32, d);
    int n = wide ? 64 : 32;
    char *hex = (char *)malloc((size_t)2 * n + 1);
    if (!hex) hy_error("BLAKE2 的 缓冲区 超出内存");
    for (int i = 0; i < n; ++i) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    return hy_str_own(hex);
}

static HyVal hy_blake2b_key(HyVal kv, HyVal mv) { return hy_blake2_key(kv, mv, 1); }
static HyVal hy_blake2s_key(HyVal kv, HyVal mv) { return hy_blake2_key(kv, mv, 0); }

/* T343：BLAKE2 输出区间（按 L=起始+字节数 算摘要再切片；L 参与参数块，不是前缀截断） */
static HyVal hy_b2_hex_slice(const unsigned char *d, size_t start, size_t n) {
    char *hex = (char *)malloc(2 * n + 1);
    if (!hex) hy_error("BLAKE2 的 结果 超出内存");
    for (size_t i = 0; i < n; ++i) {
        unsigned int byte = d[start + i];
        hex[2 * i] = (char)((byte >> 4) < 10 ? '0' + (byte >> 4) : 'a' + (byte >> 4) - 10);
        hex[2 * i + 1] = (char)((byte & 0xFu) < 10 ? '0' + (byte & 0xFu) : 'a' + (byte & 0xFu) - 10);
    }
    hex[2 * n] = 0;
    HyVal r = hy_str(hex);
    free(hex);
    return r;
}

static void hy_b2_range_check(HyVal ov, HyVal nb, int cap, const char *name,
                              size_t *p_off, size_t *p_n) {
    char nm1[96];
    char nm2[96];
    snprintf(nm1, sizeof nm1, "%s 的 起始", name);
    snprintf(nm2, sizeof nm2, "%s 的 字节数", name);
    long long off = hy_need_int(ov, nm1);
    long long n = hy_need_int(nb, nm2);
    if (off < 0 || off > cap - 1) {
        char msg[160];
        snprintf(msg, sizeof msg, "%s 的 起始 必须在 0 到 %d 之间，实际是 %lld", name, cap - 1, off);
        hy_error(msg);
    }
    if (n < 1 || n > cap) {
        char msg[160];
        snprintf(msg, sizeof msg, "%s 的 字节数 必须在 1 到 %d 之间，实际是 %lld", name, cap, n);
        hy_error(msg);
    }
    if (off + n > cap) {
        char msg[160];
        snprintf(msg, sizeof msg, "%s 的 起始 加 字节数 不能超过 %d，实际是 %lld", name, cap, off + n);
        hy_error(msg);
    }
    *p_off = (size_t)off;
    *p_n = (size_t)n;
}

static HyVal hy_blake2_range(HyVal v, HyVal ov, HyVal nb, int wide, const char *name) {
    int cap = wide ? 64 : 32;
    char nm[96];
    snprintf(nm, sizeof nm, "%s 的 文本", name);
    const char *s = hy_need_str(v, nm);
    size_t len = strlen(s);
    if (len > 1048576) {
        char msg[160];
        snprintf(msg, sizeof msg, "%s 的 文本 长度 不能超过 1048576 字节", name);
        hy_error(msg);
    }
    size_t off = 0, n = 0;
    hy_b2_range_check(ov, nb, cap, name, &off, &n);
    unsigned char d[64];
    hy_blake2_raw((const unsigned char *)s, len, NULL, 0, wide, (int)(off + n), d);
    return hy_b2_hex_slice(d, off, n);
}

static HyVal hy_blake2_key_range(HyVal kv, HyVal mv, HyVal ov, HyVal nb, int wide, const char *name) {
    int cap = wide ? 64 : 32;
    char nmk[96];
    char nmt[96];
    snprintf(nmk, sizeof nmk, "%s 的 键", name);
    snprintf(nmt, sizeof nmt, "%s 的 文本", name);
    const char *k = hy_need_str(kv, nmk);
    const char *m = hy_need_str(mv, nmt);
    size_t klen = strlen(k), mlen = strlen(m);
    if (klen < 1 || klen > (size_t)cap) {
        char msg[160];
        snprintf(msg, sizeof msg, "%s 的 键 长度 必须在 1 到 %d 字节之间，实际是 %zu", name, cap, klen);
        hy_error(msg);
    }
    if (mlen > 1048576) {
        char msg[160];
        snprintf(msg, sizeof msg, "%s 的 文本 长度 不能超过 1048576 字节", name);
        hy_error(msg);
    }
    size_t off = 0, n = 0;
    hy_b2_range_check(ov, nb, cap, name, &off, &n);
    unsigned char d[64];
    hy_blake2_raw((const unsigned char *)m, mlen, (const unsigned char *)k, klen, wide,
                  (int)(off + n), d);
    return hy_b2_hex_slice(d, off, n);
}

static HyVal hy_blake2b_区间(HyVal v, HyVal ov, HyVal nb) {
    return hy_blake2_range(v, ov, nb, 1, "BLAKE2B区间");
}
static HyVal hy_blake2s_区间(HyVal v, HyVal ov, HyVal nb) {
    return hy_blake2_range(v, ov, nb, 0, "BLAKE2S区间");
}
static HyVal hy_blake2b_key_区间(HyVal k, HyVal m, HyVal ov, HyVal nb) {
    return hy_blake2_key_range(k, m, ov, nb, 1, "BLAKE2B_键控区间");
}
static HyVal hy_blake2s_key_区间(HyVal k, HyVal m, HyVal ov, HyVal nb) {
    return hy_blake2_key_range(k, m, ov, nb, 0, "BLAKE2S_键控区间");
}

/* T233：SHA3-256（FIPS 202），Keccak-f[1600]，速率 136 字节 / 容量 64 字节 */
static uint64_t hy_rotl64(uint64_t x, int n) {
    if (n == 0) return x;
    return (x << n) | (x >> (64 - n));
}

/* T258：Keccak-f[1600] 单次置换（FIPS 202），就地修改 25 个 64 位车道 */
static void hy_keccak_f1600(uint64_t st[25]) {
    static const int rho[5][5] = {
        {0, 36, 3, 41, 18}, {1, 44, 10, 45, 2}, {62, 6, 43, 15, 61},
        {28, 55, 25, 21, 56}, {27, 20, 39, 8, 14}
    };
    uint64_t rc[24];
    unsigned int lfsr = 1;
    for (int t = 0; t < 24; ++t) {
        uint64_t rv = 0;
        for (int j = 0; j < 7; ++j) {
            if (lfsr & 1u) rv |= (uint64_t)1 << ((1u << j) - 1u);
            unsigned int hi = lfsr >> 7;
            lfsr = ((lfsr << 1) & 0xFFu) ^ (hi ? 0x71u : 0u);
        }
        rc[t] = rv;
    }
    for (int rnd = 0; rnd < 24; ++rnd) {
        uint64_t c[5], d[5], b[25];
        for (int x = 0; x < 5; ++x) c[x] = st[x] ^ st[x + 5] ^ st[x + 10] ^ st[x + 15] ^ st[x + 20];
        for (int x = 0; x < 5; ++x) d[x] = c[(x + 4) % 5] ^ hy_rotl64(c[(x + 1) % 5], 1);
        for (int y = 0; y < 5; ++y)
            for (int x = 0; x < 5; ++x) st[x + 5 * y] ^= d[x];
        for (int i = 0; i < 25; ++i) b[i] = 0;
        for (int x = 0; x < 5; ++x)
            for (int y = 0; y < 5; ++y)
                b[y + 5 * ((2 * x + 3 * y) % 5)] = hy_rotl64(st[x + 5 * y], rho[x][y]);
        for (int y = 0; y < 5; ++y)
            for (int x = 0; x < 5; ++x)
                st[x + 5 * y] = b[x + 5 * y] ^ ((~b[(x + 1) % 5 + 5 * y]) & b[(x + 2) % 5 + 5 * y]);
        st[0] ^= rc[rnd];
    }
}

static void hy_keccak_raw(const unsigned char *data, size_t n, size_t rate, unsigned char suffix,
                         size_t outbytes, unsigned char *out) {
    /* T233/T237/T252：Keccak-f[1600] 通用海绵函数（FIPS 202）；rate 为速率字节数，suffix 为域分隔字节 */
    size_t total = ((n + 1 + rate - 1) / rate) * rate;
    unsigned char *buf = (unsigned char *)calloc(total, 1);
    if (!buf) hy_error("Keccak 的 缓冲区 超出内存");
    memcpy(buf, data, n);
    buf[n] = suffix;
    buf[total - 1] |= 0x80;
    uint64_t st[25];
    for (int i = 0; i < 25; ++i) st[i] = 0;
    size_t lanes = rate / 8;
    for (size_t off = 0; off < total; off += rate) {
        for (size_t i = 0; i < lanes; ++i) {
            const unsigned char *q = buf + off + 8 * i;
            uint64_t x = 0;
            for (int j = 0; j < 8; ++j) x |= (uint64_t)q[j] << (8 * j);
            st[i] ^= x;
        }
        hy_keccak_f1600(st);
    }
    free(buf);
    for (size_t i = 0; i < outbytes; ++i)
        out[i] = (unsigned char)((st[i / 8] >> (8 * (i % 8))) & 0xFFu);
}

static void hy_keccak_hex(const char *s, const char *name, size_t rate, unsigned char suffix,
                         size_t outbytes, char *hex) {
    unsigned char out[64];
    hy_keccak_raw((const unsigned char *)s, strlen(s), rate, suffix, outbytes, out);
    for (size_t i = 0; i < outbytes; ++i) {
        unsigned int byte = out[i];
        hex[2 * i] = (char)((byte >> 4) < 10 ? '0' + (byte >> 4) : 'a' + (byte >> 4) - 10);
        hex[2 * i + 1] = (char)((byte & 0xFu) < 10 ? '0' + (byte & 0xFu) : 'a' + (byte & 0xFu) - 10);
    }
    hex[2 * outbytes] = 0;
    (void)name;
}

static HyVal hy_sha3_224(HyVal v) {
    const char *s = hy_need_str(v, "SHA3_224");
    char hex[57];
    hy_keccak_hex(s, "SHA3_224", 144, 0x06, 28, hex);
    return hy_str(hex);
}

static HyVal hy_sha3_256(HyVal v) {
    const char *s = hy_need_str(v, "SHA3_256");
    char hex[65];
    hy_keccak_hex(s, "SHA3_256", 136, 0x06, 32, hex);
    return hy_str(hex);
}

static HyVal hy_sha3_512(HyVal v) {
    const char *s = hy_need_str(v, "SHA3_512");
    char hex[129];
    hy_keccak_hex(s, "SHA3_512", 72, 0x06, 64, hex);
    return hy_str(hex);
}

/* T476：SHA3-384（FIPS 202），速率 832 位 = 104 字节、容量 768 位、输出 48 字节 */
static HyVal hy_sha3_384(HyVal v) {
    const char *s = hy_need_str(v, "SHA3_384");
    char hex[97];
    hy_keccak_hex(s, "SHA3_384", 104, 0x06, 48, hex);
    return hy_str(hex);
}

/* T316/T317：HMAC-SHA3 原语（分组取海绵速率，摘要长度由 outbytes 决定），供 PBKDF2 复用 */
static void hy_hmac_sha3_raw(const unsigned char *ks, size_t klen,
                             const unsigned char *ms, size_t mlen,
                             size_t rate, size_t outbytes, unsigned char *out) {
    unsigned char dk[64];
    const unsigned char *key = ks;
    if (klen > rate) {
        hy_keccak_raw(ks, klen, rate, 0x06, outbytes, dk);
        key = dk;
        klen = outbytes;
    }
    unsigned char *block = (unsigned char *)calloc(rate, 1);
    if (!block) hy_error("HMAC 的 键 超出内存");
    memcpy(block, key, klen);
    size_t ilen = rate + mlen;
    unsigned char *ibuf = (unsigned char *)malloc(ilen ? ilen : 1);
    if (!ibuf) hy_error("HMAC 的 内层 超出内存");
    for (size_t i = 0; i < rate; ++i) ibuf[i] = block[i] ^ 0x36u;
    memcpy(ibuf + rate, ms, mlen);
    unsigned char ih[64];
    hy_keccak_raw(ibuf, ilen, rate, 0x06, outbytes, ih);
    free(ibuf);
    unsigned char *obuf = (unsigned char *)malloc(rate + outbytes);
    if (!obuf) hy_error("HMAC 的 外层 超出内存");
    for (size_t i = 0; i < rate; ++i) obuf[i] = block[i] ^ 0x5Cu;
    memcpy(obuf + rate, ih, outbytes);
    free(block);
    hy_keccak_raw(obuf, rate + outbytes, rate, 0x06, outbytes, out);
    free(obuf);
}

/* T252：HMAC-SHA3（分组长度取海绵速率：SHA3-256 为 136 字节，SHA3-512 为 72 字节） */
static HyVal hy_hmac_sha3(HyVal k, HyVal m, size_t rate, size_t outbytes, const char *name) {
    const char *ks = hy_need_str(k, name);
    const char *ms = hy_need_str(m, name);
    unsigned char oh[64];
    hy_hmac_sha3_raw((const unsigned char *)ks, strlen(ks),
                     (const unsigned char *)ms, strlen(ms), rate, outbytes, oh);
    char *hex = (char *)malloc(2 * outbytes + 1);
    if (!hex) hy_error("HMAC 的结果 超出内存");
    for (size_t i = 0; i < outbytes; ++i) {
        unsigned int byte = oh[i];
        hex[2 * i] = (char)((byte >> 4) < 10 ? '0' + (byte >> 4) : 'a' + (byte >> 4) - 10);
        hex[2 * i + 1] = (char)((byte & 0xFu) < 10 ? '0' + (byte & 0xFu) : 'a' + (byte & 0xFu) - 10);
    }
    hex[2 * outbytes] = 0;
    HyVal r = hy_str(hex);
    free(hex);
    return r;
}

static HyVal hy_hmac_sha3_256(HyVal k, HyVal m) {
    return hy_hmac_sha3(k, m, 136, 32, "HMAC_SHA3_256");
}

static HyVal hy_hmac_sha3_224(HyVal k, HyVal m) {
    return hy_hmac_sha3(k, m, 144, 28, "HMAC_SHA3_224");
}

static HyVal hy_hmac_sha3_512(HyVal k, HyVal m) {
    return hy_hmac_sha3(k, m, 72, 64, "HMAC_SHA3_512");
}

/* T493：HMAC-SHA3-384（速率 104 字节、摘要 48 字节） */
static HyVal hy_hmac_sha3_384(HyVal k, HyVal m) {
    return hy_hmac_sha3(k, m, 104, 48, "HMAC_SHA3_384");
}
/* T258/T264：通用海绵函数（FIPS 202 6.2 + SP 800-185 cSHAKE）：吸收后按速率反复挤压，跨多个分组输出 */
static void hy_sponge_raw(const unsigned char *data, size_t n, size_t rate, unsigned char suffix,
                         size_t outlen, unsigned char *out) {
    size_t total = ((n + 1 + rate - 1) / rate) * rate;
    unsigned char *buf = (unsigned char *)calloc(total, 1);
    if (!buf) hy_error("海绵函数的 缓冲区 超出内存");
    memcpy(buf, data, n);
    buf[n] = suffix;
    buf[total - 1] |= 0x80;
    uint64_t st[25];
    for (int i = 0; i < 25; ++i) st[i] = 0;
    size_t lanes = rate / 8;
    for (size_t off = 0; off < total; off += rate) {
        for (size_t i = 0; i < lanes; ++i) {
            const unsigned char *q = buf + off + 8 * i;
            uint64_t x = 0;
            for (int j = 0; j < 8; ++j) x |= (uint64_t)q[j] << (8 * j);
            st[i] ^= x;
        }
        hy_keccak_f1600(st);
    }
    free(buf);
    size_t done = 0;
    while (done < outlen) {
        for (size_t i = 0; i < lanes && done < outlen; ++i) {
            uint64_t lane = st[i];
            for (int j = 0; j < 8 && done < outlen; ++j)
                out[done++] = (unsigned char)((lane >> (8 * j)) & 0xFFu);
        }
        if (done < outlen) hy_keccak_f1600(st);
    }
}

/* T258：SHAKE 的挤压阶段（FIPS 202 6.2），域分隔 0x1F */
static void hy_shake_raw(const unsigned char *data, size_t n, size_t rate, size_t outlen, unsigned char *out) {
    hy_sponge_raw(data, n, rate, 0x1F, outlen, out);
}

static HyVal hy_shake(HyVal v, HyVal nb, size_t rate, const char *name) {
    const char *s = hy_need_str(v, name);
    long long outlen = hy_need_int(nb, name);
    if (outlen < 1 || outlen > 4096) {
        char msg[160];
        snprintf(msg, sizeof msg, "%s 的 输出字节数 必须在 1 到 4096 之间，实际是 %lld", name, outlen);
        hy_error(msg);
    }
    size_t n = (size_t)outlen;
    unsigned char *out = (unsigned char *)malloc(n ? n : 1);
    if (!out) hy_error("SHAKE 的 结果 超出内存");
    hy_shake_raw((const unsigned char *)s, strlen(s), rate, n, out);
    char *hex = (char *)malloc(2 * n + 1);
    if (!hex) hy_error("SHAKE 的结果 超出内存");
    for (size_t i = 0; i < n; ++i) {
        unsigned int byte = out[i];
        hex[2 * i] = (char)((byte >> 4) < 10 ? '0' + (byte >> 4) : 'a' + (byte >> 4) - 10);
        hex[2 * i + 1] = (char)((byte & 0xFu) < 10 ? '0' + (byte & 0xFu) : 'a' + (byte & 0xFu) - 10);
    }
    hex[2 * n] = 0;
    HyVal r = hy_str(hex);
    free(hex);
    free(out);
    return r;
}

/* T330/T331：XOF 输出区间，先按 offset+outlen 挤压再切尾（FIPS 202 6.2） */
static void hy_sponge_raw_range(const unsigned char *data, size_t n, size_t rate, unsigned char suffix,
                                size_t offset, size_t outlen, unsigned char *out) {
    size_t need = offset + outlen;
    unsigned char *tmp = (unsigned char *)malloc(need ? need : 1);
    if (!tmp) hy_error("海绵函数的 缓冲区 超出内存");
    hy_sponge_raw(data, n, rate, suffix, need, tmp);
    memcpy(out, tmp + offset, outlen);
    free(tmp);
}

static HyVal hy_shake_range(HyVal v, HyVal ov, HyVal nb, size_t rate, const char *name) {
    const char *s = hy_need_str(v, name);
    char nm1[96];
    char nm2[96];
    snprintf(nm1, sizeof nm1, "%s 的 起始", name);
    snprintf(nm2, sizeof nm2, "%s 的 字节数", name);
    long long off = hy_need_int(ov, nm1);
    long long outlen = hy_need_int(nb, nm2);
    if (off < 0 || off > 4095) {
        char msg[160];
        snprintf(msg, sizeof msg, "%s 的 起始 必须在 0 到 4095 之间，实际是 %lld", name, off);
        hy_error(msg);
    }
    if (outlen < 1 || outlen > 4096) {
        char msg[160];
        snprintf(msg, sizeof msg, "%s 的 字节数 必须在 1 到 4096 之间，实际是 %lld", name, outlen);
        hy_error(msg);
    }
    if (off + outlen > 4096) {
        char msg[160];
        snprintf(msg, sizeof msg, "%s 的 起始 加 字节数 不能超过 4096，实际是 %lld", name, off + outlen);
        hy_error(msg);
    }
    size_t n = (size_t)outlen;
    unsigned char *out = (unsigned char *)malloc(n ? n : 1);
    if (!out) hy_error("SHAKE 的 结果 超出内存");
    hy_sponge_raw_range((const unsigned char *)s, strlen(s), rate, 0x1F, (size_t)off, n, out);
    char *hex = (char *)malloc(2 * n + 1);
    if (!hex) hy_error("SHAKE 的结果 超出内存");
    for (size_t i = 0; i < n; ++i) {
        unsigned int byte = out[i];
        hex[2 * i] = (char)((byte >> 4) < 10 ? '0' + (byte >> 4) : 'a' + (byte >> 4) - 10);
        hex[2 * i + 1] = (char)((byte & 0xFu) < 10 ? '0' + (byte & 0xFu) : 'a' + (byte & 0xFu) - 10);
    }
    hex[2 * n] = 0;
    HyVal r = hy_str(hex);
    free(hex);
    free(out);
    return r;
}

static HyVal hy_shake128_区间(HyVal v, HyVal ov, HyVal nb) {
    return hy_shake_range(v, ov, nb, 168, "SHAKE128区间");
}

static HyVal hy_shake256_区间(HyVal v, HyVal ov, HyVal nb) {
    return hy_shake_range(v, ov, nb, 136, "SHAKE256区间");
}

static HyVal hy_shake128(HyVal v, HyVal nb) {
    return hy_shake(v, nb, 168, "SHAKE128");
}

static HyVal hy_shake256(HyVal v, HyVal nb) {
    return hy_shake(v, nb, 136, "SHAKE256");
}

/* T264：KMAC（NIST SP 800-185 4.3）：KMAC128/256(K, X, L) = cSHAKE(bytepad(encode_string(K), rate) || X || right_encode(L), L, "KMAC", "") */
static void hy_enc_len(size_t v, int bytes, int trailing, unsigned char *dst, size_t *pn) {
    /* left_encode / right_encode：末尾（trailing=1）或开头放字节数，数值按大端 */
    size_t p = *pn;
    if (trailing) {
        for (int i = bytes - 1; i >= 0; --i) dst[p++] = (unsigned char)((v >> (8 * i)) & 0xFFu);
        dst[p++] = (unsigned char)bytes;
    } else {
        dst[p++] = (unsigned char)bytes;
        for (int i = bytes - 1; i >= 0; --i) dst[p++] = (unsigned char)((v >> (8 * i)) & 0xFFu);
    }
    *pn = p;
}

static int hy_len_bytes(size_t v) {
    if (v <= 0xFFu) return 1;
    if (v <= 0xFFFFu) return 2;
    if (v <= 0xFFFFFFu) return 3;
    return 4;
}

static HyVal hy_kmac(HyVal k, HyVal m, HyVal nb, size_t rate, const char *name) {
    const char *ks = hy_need_str(k, name);
    const char *ms = hy_need_str(m, name);
    long long outlen = hy_need_int(nb, name);
    size_t klen = strlen(ks), mlen = strlen(ms);
    if (outlen < 1 || outlen > 4096) {
        char msg[160];
        snprintf(msg, sizeof msg, "%s 的 输出字节数 必须在 1 到 4096 之间，实际是 %lld", name, outlen);
        hy_error(msg);
    }
    if (klen < 1 || klen > 4096) {
        char msg[160];
        snprintf(msg, sizeof msg, "%s 的 键 长度 必须在 1 到 4096 字节之间，实际是 %zu", name, klen);
        hy_error(msg);
    }
    size_t cap = 2 * rate + 16 + klen + mlen + 8;
    unsigned char *buf = (unsigned char *)calloc(cap, 1);
    if (!buf) hy_error("KMAC 的 缓冲区 超出内存");
    size_t p = 0;
    /* 第一段：bytepad(encode_string("KMAC") || encode_string(""), rate) */
    hy_enc_len(rate, hy_len_bytes(rate), 0, buf, &p);
    hy_enc_len(32, 1, 0, buf, &p);
    memcpy(buf + p, "KMAC", 4); p += 4;
    hy_enc_len(0, 1, 0, buf, &p);
    p = ((p + rate - 1) / rate) * rate;
    /* 第二段：bytepad(encode_string(K), rate) */
    hy_enc_len(rate, hy_len_bytes(rate), 0, buf, &p);
    hy_enc_len(klen * 8, hy_len_bytes(klen * 8), 0, buf, &p);
    memcpy(buf + p, ks, klen); p += klen;
    p = ((p + rate - 1) / rate) * rate;
    /* 消息与输出位数 */
    memcpy(buf + p, ms, mlen); p += mlen;
    hy_enc_len((size_t)outlen * 8, hy_len_bytes((size_t)outlen * 8), 1, buf, &p);
    size_t n = (size_t)outlen;
    unsigned char *out = (unsigned char *)malloc(n);
    if (!out) { free(buf); hy_error("KMAC 的 结果 超出内存"); }
    hy_sponge_raw(buf, p, rate, 0x04, n, out);
    free(buf);
    char *hex = (char *)malloc(2 * n + 1);
    if (!hex) { free(out); hy_error("KMAC 的结果 超出内存"); }
    for (size_t i = 0; i < n; ++i) {
        unsigned int byte = out[i];
        hex[2 * i] = (char)((byte >> 4) < 10 ? '0' + (byte >> 4) : 'a' + (byte >> 4) - 10);
        hex[2 * i + 1] = (char)((byte & 0xFu) < 10 ? '0' + (byte & 0xFu) : 'a' + (byte & 0xFu) - 10);
    }
    hex[2 * n] = 0;
    HyVal r = hy_str(hex);
    free(hex);
    free(out);
    return r;
}

static HyVal hy_kmac128(HyVal k, HyVal m, HyVal nb) {
    return hy_kmac(k, m, nb, 168, "KMAC128");
}

static HyVal hy_kmac256(HyVal k, HyVal m, HyVal nb) {
    return hy_kmac(k, m, nb, 136, "KMAC256");
}

/* T339：KMAC 输出区间（SP 800-185 4.3 + FIPS 202 6.2）：L = 起始+字节数，取第 起始 字节起的 字节数 字节 */
static HyVal hy_kmac_range(HyVal k, HyVal m, HyVal ov, HyVal nb, size_t rate, const char *name) {
    const char *ks = hy_need_str(k, name);
    const char *ms = hy_need_str(m, name);
    long long off = hy_need_int(ov, name);
    long long outlen = hy_need_int(nb, name);
    size_t klen = strlen(ks), mlen = strlen(ms);
    if (outlen < 1 || outlen > 4096) {
        char msg[200];
        snprintf(msg, sizeof msg, "%s 的 字节数 必须在 1 到 4096 之间，实际是 %lld", name, outlen);
        hy_error(msg);
    }
    if (off < 0 || off > 4095) {
        char msg[200];
        snprintf(msg, sizeof msg, "%s 的 起始 必须在 0 到 4095 之间，实际是 %lld", name, off);
        hy_error(msg);
    }
    if (off + outlen > 4096) {
        char msg[200];
        snprintf(msg, sizeof msg, "%s 的 起始 加 字节数 不能超过 4096，实际是 %lld", name, off + outlen);
        hy_error(msg);
    }
    if (klen < 1 || klen > 4096) {
        char msg[200];
        snprintf(msg, sizeof msg, "%s 的 键 长度 必须在 1 到 4096 字节之间，实际是 %zu", name, klen);
        hy_error(msg);
    }
    size_t total = (size_t)(off + outlen);
    size_t cap = 2 * rate + 16 + klen + mlen + 8;
    unsigned char *buf = (unsigned char *)calloc(cap, 1);
    if (!buf) hy_error("KMAC区间 的 缓冲区 超出内存");
    size_t p = 0;
    hy_enc_len(rate, hy_len_bytes(rate), 0, buf, &p);
    hy_enc_len(32, 1, 0, buf, &p);
    memcpy(buf + p, "KMAC", 4); p += 4;
    hy_enc_len(0, 1, 0, buf, &p);
    p = ((p + rate - 1) / rate) * rate;
    hy_enc_len(rate, hy_len_bytes(rate), 0, buf, &p);
    hy_enc_len(klen * 8, hy_len_bytes(klen * 8), 0, buf, &p);
    memcpy(buf + p, ks, klen); p += klen;
    p = ((p + rate - 1) / rate) * rate;
    memcpy(buf + p, ms, mlen); p += mlen;
    hy_enc_len(total * 8, hy_len_bytes(total * 8), 1, buf, &p);
    size_t n = (size_t)outlen;
    unsigned char *out = (unsigned char *)malloc(n);
    if (!out) { free(buf); hy_error("KMAC区间 的 结果 超出内存"); }
    hy_sponge_raw_range(buf, p, rate, 0x04, (size_t)off, n, out);
    free(buf);
    char *hex = (char *)malloc(2 * n + 1);
    if (!hex) { free(out); hy_error("KMAC区间 的 结果 超出内存"); }
    for (size_t i = 0; i < n; ++i) {
        unsigned int byte = out[i];
        hex[2 * i] = (char)((byte >> 4) < 10 ? '0' + (byte >> 4) : 'a' + (byte >> 4) - 10);
        hex[2 * i + 1] = (char)((byte & 0xFu) < 10 ? '0' + (byte & 0xFu) : 'a' + (byte & 0xFu) - 10);
    }
    hex[2 * n] = 0;
    HyVal r = hy_str(hex);
    free(hex);
    free(out);
    return r;
}

static HyVal hy_kmac128_区间(HyVal k, HyVal m, HyVal ov, HyVal nb) {
    return hy_kmac_range(k, m, ov, nb, 168, "KMAC128区间");
}

static HyVal hy_kmac256_区间(HyVal k, HyVal m, HyVal ov, HyVal nb) {
    return hy_kmac_range(k, m, ov, nb, 136, "KMAC256区间");
}

/* ---------- T18a 内置余项：幂 / 平方根 / 圆周率 / 当前时间 / 环境 / 等待 / 退出 / 列目录 ---------- */
/* 整数平方根（十进制定点用）：n 为已放大的整数，返回 floor(sqrt(n)) */
static void hy_isqrt(uint32_t *out, const uint32_t *n) {
    hy_big_zero(out);
    if (hy_big_is_zero(n)) return;
    int D = hy_big_digits(n);
    int k = (D + 1) / 2;                 /* sqrt 的十进制位数 */
    uint32_t x[HY_NL]; hy_big_pow10(x, k);
    for (int it = 0; it < 200; ++it) {
        uint32_t q[HY_NL]; hy_big_zero(q);
        uint32_t rem[HY_MAXL]; int qn, rn;
        hy_big_divmod_wide(q, &qn, rem, &rn, n, HY_NL, x, HY_NL);
        uint32_t sum[HY_NL];
        if (hy_big_add_abs(sum, x, q)) { /* 不会发生：x、q 都在 sqrt 量级 */ }
        hy_big_div_small(sum, 2);
        if (hy_big_cmp_abs(sum, x) >= 0) break;
        for (int i = 0; i < HY_NL; ++i) x[i] = sum[i];
    }
    /* 收尾修正：保证 x² ≤ n < (x+1)² */
    while (1) {
        uint32_t sq[HY_NL * 2];
        hy_big_mul(sq, x, x);
        uint32_t lo[HY_NL];
        for (int i = 0; i < HY_NL; ++i) lo[i] = sq[i];
        if (hy_big_cmp_abs(lo, n) > 0) {
            uint32_t one[HY_NL];
            for (int i = 0; i < HY_NL; ++i) one[i] = 0;
            one[0] = 1;
            hy_big_sub_abs(x, x, one);
        } else break;
    }
    while (1) {
        uint32_t x1[HY_NL], one[HY_NL];
        for (int i = 0; i < HY_NL; ++i) one[i] = 0;
        one[0] = 1;
        if (hy_big_add_abs(x1, x, one)) break;
        uint32_t sq[HY_NL * 2];
        hy_big_mul(sq, x1, x1);
        uint32_t lo[HY_NL];
        for (int i = 0; i < HY_NL; ++i) lo[i] = sq[i];
        if (hy_big_cmp_abs(lo, n) > 0) break;
        for (int i = 0; i < HY_NL; ++i) x[i] = x1[i];
    }
    for (int i = 0; i < HY_NL; ++i) out[i] = x[i];
}

/* 平方根(x)：负数报错；结果按 28 位有效数字半偶舍入（与解释器 Decimal(prec=28).sqrt() 对齐） */
static HyVal hy_sqrt_fn(HyVal v) {
    if (!hy_is_num(v)) hy_type_error("平方根", "数字", v);
    hy_dec d = hy_as_dec(v);
    if (d.sign < 0) hy_error("负数没有平方根");
    if (hy_big_is_zero(d.w)) return hy_decval(d);
    uint32_t n[HY_NL * 2];
    hy_big_mul(n, d.w, hy_dec_one28());   /* n = W × 10^28 = (值 × 10^28)²的整数部分 */
    uint32_t nn[HY_NL];
    for (int i = 0; i < HY_NL; ++i) nn[i] = n[i];
    for (int i = HY_NL; i < HY_NL * 2; ++i) if (n[i]) hy_error("平方根 的结果超出范围");
    hy_dec out = hy_dec_zero();
    hy_isqrt(out.w, nn);
    out.sign = 1;
    return hy_decval(hy_dec_round_sig(out));
}

/* 幂(a, b)：整数指数走十进制定点反复平方；非整数指数原生报错（记录在进度.md） */
static HyVal hy_pow2(HyVal a, HyVal b) {
    if (!hy_is_num(a)) hy_type_error("幂", "数字", a);
    if (!hy_is_num(b)) hy_type_error("幂", "数字", b);
    if (a.k == HY_INT && b.k == HY_INT && b.u.i >= 0) {
        long long base = a.u.i, e = b.u.i;
        __int128 r = 1, bb = base;
        int over = 0;
        while (e) {
            if (e & 1) {
                __int128 t = r * bb;
                if (t > (__int128)9223372036854775807LL || t < -(__int128)9223372036854775807LL) { over = 1; break; }
                r = t;
            }
            e >>= 1;
            if (e) {
                __int128 t = bb * bb;
                if (t > (__int128)9223372036854775807LL || t < -(__int128)9223372036854775807LL) { over = 1; break; }
                bb = t;
            }
        }
        if (!over) return hy_int((long long)r);
        /* 结果超出 64 位：退回十进制定点（28 位有效数字，与解释器的精确大整数在末位可能有差） */
    }
    hy_dec base = hy_as_dec(a), expd = hy_as_dec(b);
    if (!hy_dec_integral(expd)) hy_error("幂运算无法完成");
    long long e = hy_dec_to_ll(expd, 0);
    int neg = 0;
    if (e < 0) { neg = 1; e = -e; }
    if (hy_big_is_zero(base.w) && (neg || e == 0)) {
        if (neg) hy_error("幂运算无法完成");
        return hy_decval(hy_dec_from_ll(1));
    }
    hy_dec acc = hy_dec_from_ll(1), cur = base;
    while (e) {
        if (e & 1) acc = hy_dec_mul(acc, cur);
        e >>= 1;
        if (e) cur = hy_dec_mul(cur, cur);
    }
    if (neg) acc = hy_dec_div(hy_dec_from_ll(1), acc);
    return hy_decval(acc);
}

static HyVal hy_pi_fn(void) { return hy_dec_parse("3.141592653589793238462643383"); }

/* T78c：当前毫秒() —— Unix 毫秒整数（CLOCK_REALTIME，整毫秒截断）。
   只在毫秒粒度上用；不用它做跨机比较（时钟可能被 NTP 步进）。 */
static HyVal hy_now_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) != 0) return hy_int(0);
    return hy_int((long long)ts.tv_sec * 1000LL + (long long)(ts.tv_nsec / 1000000L));
}

/* T738：单调毫秒() —— CLOCK_MONOTONIC 的毫秒整数（整毫秒截断）。
   与 当前毫秒() 的区别：单调时钟不受系统时间调整（NTP 步进、手动改表）影响，
   量耗时只能用这个；不保证与 Unix 时间有任何固定关系。 */
static HyVal hy_mono_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return hy_int(0);
    return hy_int((long long)ts.tv_sec * 1000LL + (long long)(ts.tv_nsec / 1000000L));
}

static HyVal hy_now_fn(void) {
    time_t t = time(NULL);
    struct tm lt;
    localtime_r(&t, &lt);
    char buf[40];
    strftime(buf, sizeof buf, "%Y-%m-%d %H:%M:%S", &lt);
    return hy_str(buf);
}

static HyVal hy_env_fn(HyVal name) {
    const char *n = hy_need_str(name, "环境 的变量名");
    const char *v = getenv(n);
    return hy_str(v ? v : "");
}

/* ---------- T19b：进程环境补项——当前目录 / 切换目录 / 处理器数 ---------- */
/* 文案与解释器逐字一致：路径原样回显，不拼 OS 的 strerror。 */
static HyVal hy_cwd_fn(void) {
    char buf[4096];
    if (!getcwd(buf, sizeof buf)) hy_error("无法读取当前目录");
    return hy_str(buf);
}
static HyVal hy_chdir_fn(HyVal p) {
    const char *s = hy_need_str(p, "切换目录 的路径");
    if (chdir(s) != 0) {
        size_t n = strlen(s);
        char *msg = (char *)hy_alloc(n + 32);
        snprintf(msg, n + 32, "无法切换到目录：%s", s);
        hy_error(msg);
    }
    return hy_nil();
}
static HyVal hy_nproc_fn(void) {
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    if (n < 1) n = 1;
    return hy_int(n);
}

static HyVal hy_sleep_fn(HyVal sec) {
    if (!hy_is_num(sec)) hy_type_error("等待 的秒数", "数字", sec);
    hy_dec d = hy_as_dec(sec);
    if (d.sign < 0 && !hy_big_is_zero(d.w)) hy_error("等待 的秒数不能是负数");
    char buf[200];
    hy_dec_format_full(buf, sizeof buf, d);
    double s = strtod(buf, NULL);
    if (s > 0) {
        struct timespec ts;
        ts.tv_sec = (time_t)s;
        ts.tv_nsec = (long)((s - (double)ts.tv_sec) * 1e9);
        while (nanosleep(&ts, &ts) == -1 && errno == EINTR) { }
    }
    return hy_nil();
}

/* ---------- 并发（T23a）：线程与互斥锁 ----------
 * 线程句柄 1..64，锁句柄 -1..-64，正负分开，防止把线程句柄当锁用。
 * 线程内报错：每个线程自建一个捕获点，错误文本与行号存进槽位，
 * 由 等待线程 在调用线程里重新抛出（原始行号并入文本，见 测试/线程.han）。
 */
#define HY_THREAD_MAX 64
typedef struct {
    int used;
    pthread_t tid;
    char *err;
} HyThreadSlot;
static HyThreadSlot hy_threads_[HY_THREAD_MAX];
static HyVal hy_thread_fn_[HY_THREAD_MAX];

static void *hy_thread_main(void *p) {
    long long i = (long long)(intptr_t)p;
    HyErrScope *prev = hy_err_top;
    HyErrScope sc;
    sc.prev = NULL;
    sc.depth = hy_depth_;
    hy_err_top = &sc;
    hy_line_ = 0;
    if (setjmp(sc.jb) == 0) {
        hy_call(hy_thread_fn_[i], 0, NULL);
    } else {
        char buf[512];
        snprintf(buf, sizeof buf, "线程内错误（第 %d 行）：%s", hy_err_line_,
                 hy_err_msg_ ? hy_err_msg_ : "未知错误");
        hy_threads_[i].err = hy_strdup(buf);
        hy_depth_ = sc.depth;
    }
    hy_err_top = prev;
    return NULL;
}

static HyVal hy_thread_start_fn(HyVal f) {
    if (f.k != HY_FUNC) hy_type_error("启动线程", "函数", f);
    int i;
    for (i = 0; i < HY_THREAD_MAX; i++) if (!hy_threads_[i].used) break;
    if (i == HY_THREAD_MAX) hy_error("线程数量超过上限 64");
    hy_threads_[i].used = 1;
    hy_threads_[i].err = NULL;
    hy_thread_fn_[i] = f;
    if (pthread_create(&hy_threads_[i].tid, NULL, hy_thread_main, (void *)(intptr_t)i) != 0) {
        hy_threads_[i].used = 0;
        hy_error("线程创建失败");
    }
    return hy_int(i + 1);
}

static HyVal hy_thread_join_fn(HyVal h) {
    long long hid = hy_need_int(h, "等待线程 的线程句柄");
    if (hid < 1 || hid > HY_THREAD_MAX || !hy_threads_[hid - 1].used) {
        char buf[160];
        snprintf(buf, sizeof buf, "等待线程 的线程句柄 %lld 不存在或已回收", hid);
        hy_error(buf);
    }
    pthread_join(hy_threads_[hid - 1].tid, NULL);
    hy_threads_[hid - 1].used = 0;
    if (hy_threads_[hid - 1].err) hy_error(hy_threads_[hid - 1].err);
    return hy_nil();
}

/* ---------- 事件循环与定时器（T63） ----------
 * 定时器只登记「到期时刻（CLOCK_MONOTONIC 秒）+ 0 参数闭包」，不自动触发；
 * 事件循环按（到期, 编号）序逐个取出、睡到到期、调用回调。
 * 编号从 1 单调递增，取消后编号不再复用；回调出错转成「定时回调错误（第 N 行）：…」。
 */
#define HY_TIMER_MAX 64
typedef struct {
    int used;
    long long id;
    double deadline;
    HyVal fn;
} HyTimer;
static HyTimer hy_timers_[HY_TIMER_MAX];
static long long hy_timer_seq_ = 0;

static double hy_mono_now(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return (double)time(NULL);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static HyVal hy_timer_new_fn(HyVal ms_v, HyVal f) {
    long long ms = hy_need_int(ms_v, "定时 的毫秒");
    if (ms < 0) {
        char buf[160];
        snprintf(buf, sizeof buf, "定时 的毫秒不能为负数，实际是 %lld", ms);
        hy_error(buf);
    }
    if (f.k != HY_FUNC) hy_type_error("定时", "函数", f);
    int i;
    for (i = 0; i < HY_TIMER_MAX; i++) if (!hy_timers_[i].used) break;
    if (i == HY_TIMER_MAX) hy_error("定时器数量超过上限 64");
    hy_timers_[i].used = 1;
    hy_timers_[i].id = ++hy_timer_seq_;
    hy_timers_[i].deadline = hy_mono_now() + (double)ms / 1000.0;
    hy_timers_[i].fn = f;
    return hy_int(hy_timers_[i].id);
}

static HyVal hy_timer_cancel_fn(HyVal id_v) {
    long long id = hy_need_int(id_v, "取消定时 的定时编号");
    if (id < 1 || id > hy_timer_seq_) {
        char buf[160];
        snprintf(buf, sizeof buf, "取消定时 的定时编号 %lld 不存在", id);
        hy_error(buf);
    }
    for (int i = 0; i < HY_TIMER_MAX; i++) {
        if (hy_timers_[i].used && hy_timers_[i].id == id) {
            hy_timers_[i].used = 0;
            return hy_bool(1);
        }
    }
    return hy_bool(0);
}

static HyVal hy_event_loop_fn(void) {
    long long fired = 0;
    while (1) {
        int best = -1;
        for (int i = 0; i < HY_TIMER_MAX; i++) {
            if (!hy_timers_[i].used) continue;
            if (best < 0 || hy_timers_[i].deadline < hy_timers_[best].deadline ||
                (hy_timers_[i].deadline == hy_timers_[best].deadline &&
                 hy_timers_[i].id < hy_timers_[best].id)) best = i;
        }
        if (best < 0) return hy_int(fired);
        double wait = hy_timers_[best].deadline - hy_mono_now();
        if (wait > 0) {
            struct timespec ts;
            ts.tv_sec = (time_t)wait;
            ts.tv_nsec = (long)((wait - (double)ts.tv_sec) * 1e9);
            while (nanosleep(&ts, &ts) == -1 && errno == EINTR) { }
        }
        HyVal fn = hy_timers_[best].fn;
        hy_timers_[best].used = 0;
        HyErrScope *prev = hy_err_top;
        HyErrScope sc;
        sc.prev = NULL;
        sc.depth = hy_depth_;
        hy_err_top = &sc;
        if (setjmp(sc.jb) == 0) {
            hy_call(fn, 0, NULL);
        } else {
            char buf[512];
            snprintf(buf, sizeof buf, "定时回调错误（第 %d 行）：%s", hy_err_line_,
                     hy_err_msg_ ? hy_err_msg_ : "未知错误");
            hy_depth_ = sc.depth;
            hy_err_top = prev;
            hy_error(buf);
        }
        hy_err_top = prev;
        fired++;
    }
}

/* ---------- 性能剖析（T102） ----------
 * 每个用户函数入口 hy_prof_enter("名")、出口（含所有 return）hy_prof_leave()。
 * 关闭时只多一次全局标志判断；开启后按单调时钟累计：
 *   总耗时 = 本帧墙钟；自身耗时 = 总耗时 - 子调用总耗时。
 * 报告按自身微秒降序、同值按名字升序（与解释器同口径，两引擎顺序一致）。
 * 环境变量 HANYAN_PROFILE=1 启动即开启，程序正常结束时打印前 10 名。
 * 边界：只统计用户函数；异常经 longjmp 跳出时该帧不会弹出（自身时间偏高）；
 *       只保证主线程调用时准确，工作线程里调用会共享同一张表。
 */
#define HY_PROF_MAX 512
typedef struct { const char *name; long long calls; long long self_us; long long tot_us; } HyProfEnt;
typedef struct { const char *name; unsigned long long start; unsigned long long child; } HyProfFrame;
static int hy_prof_on = 0;
static HyProfEnt hy_prof_tab[HY_PROF_MAX];
static int hy_prof_n = 0;
static HyProfFrame hy_prof_stack[HY_PROF_MAX];
static int hy_prof_depth = 0;

static unsigned long long hy_prof_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000000ULL + (unsigned long long)ts.tv_nsec / 1000ULL;
}

static void hy_prof_reset(void) { hy_prof_n = 0; hy_prof_depth = 0; }

static HyProfEnt *hy_prof_slot(const char *name) {
    for (int i = 0; i < hy_prof_n; ++i)
        if (strcmp(hy_prof_tab[i].name, name) == 0) return &hy_prof_tab[i];
    if (hy_prof_n >= HY_PROF_MAX) return NULL;
    HyProfEnt *e = &hy_prof_tab[hy_prof_n++];
    e->name = name; e->calls = 0; e->self_us = 0; e->tot_us = 0;
    return e;
}

static void hy_prof_enter(const char *name) {
    if (!hy_prof_on || hy_prof_depth >= HY_PROF_MAX) return;
    HyProfFrame *f = &hy_prof_stack[hy_prof_depth++];
    f->name = name; f->start = hy_prof_now(); f->child = 0;
}

static void hy_prof_leave(void) {
    if (!hy_prof_on || hy_prof_depth <= 0) return;
    HyProfFrame f = hy_prof_stack[--hy_prof_depth];
    unsigned long long dur = hy_prof_now() - f.start;
    HyProfEnt *e = hy_prof_slot(f.name);
    if (e) {
        e->calls += 1;
        e->tot_us += (long long)dur;
        e->self_us += (long long)(dur > f.child ? dur - f.child : 0);
    }
    if (hy_prof_depth > 0) hy_prof_stack[hy_prof_depth - 1].child += dur;
}

static int hy_prof_cmp(const void *a, const void *b) {
    const HyProfEnt *x = (const HyProfEnt *)a;
    const HyProfEnt *y = (const HyProfEnt *)b;
    if (x->self_us != y->self_us) return x->self_us > y->self_us ? -1 : 1;
    return strcmp(x->name, y->name);
}

static int hy_prof_sorted(HyProfEnt *out) {
    int n = hy_prof_n;
    memcpy(out, hy_prof_tab, sizeof(HyProfEnt) * (size_t)n);
    qsort(out, (size_t)n, sizeof(HyProfEnt), hy_prof_cmp);
    return n;
}

static HyVal hy_prof_report_list(void) {
    HyVal list = hy_list();
    HyProfEnt tmp[HY_PROF_MAX];
    int n = hy_prof_sorted(tmp);
    for (int i = 0; i < n; ++i) {
        HyVal d = hy_dict();
        hy_dict_set(d, hy_str("名"), hy_str(tmp[i].name));
        hy_dict_set(d, hy_str("次数"), hy_int(tmp[i].calls));
        hy_dict_set(d, hy_str("自身微秒"), hy_int(tmp[i].self_us));
        hy_dict_set(d, hy_str("总微秒"), hy_int(tmp[i].tot_us));
        hy_list_push(list, d);
    }
    return list;
}

static void hy_prof_print(long long top) {
    HyProfEnt tmp[HY_PROF_MAX];
    int n = hy_prof_sorted(tmp);
    long long calls = 0;
    for (int i = 0; i < hy_prof_n; ++i) calls += hy_prof_tab[i].calls;
    printf("【性能剖析】共 %lld 次调用，%d 个函数\n", calls, hy_prof_n);
    if (top > 0 && top < n) n = (int)top;
    for (int i = 0; i < n; ++i)
        printf("  %d. %s  次数 %lld  自身 %.3fms  总 %.3fms\n", i + 1, tmp[i].name, tmp[i].calls,
               (double)tmp[i].self_us / 1000.0, (double)tmp[i].tot_us / 1000.0);
    fflush(stdout);
}

static HyVal hy_prof_start_fn(void) {
    hy_prof_reset();
    hy_prof_on = 1;
    return hy_nil();
}

static HyVal hy_prof_report_fn(void) { return hy_prof_report_list(); }

static HyVal hy_prof_print_fn(HyVal n_v) {
    long long n = hy_need_int(n_v, "剖析打印 的前N");
    if (n < 0) hy_error("剖析打印 的前N 不能为负数");
    hy_prof_print(n);
    return hy_nil();
}

static void hy_prof_exit(void) {
    if (hy_prof_on && hy_prof_n > 0) hy_prof_print(10);
}

static void hy_prof_init(void) {
    const char *e = getenv("HANYAN_PROFILE");
    if (e && e[0] != 0 && e[0] != '0') {
        hy_prof_on = 1;
        atexit(hy_prof_exit);
    }
}

/* ---------- 线程池（T61） ----------
 * 固定 N（1..32）个工人线程 + FIFO 队列；提交任务只登记（函数 + 最多 4 个参数），
 * 返回从 1 单调递增的编号；结果留在任务槽里按编号取回，取过一次就回收槽位。
 * 参数只承诺标量（整数/小数/文本/布尔/空）；传列表/字典是共享可变对象，由调用方自负。
 * 回调出错转成「任务执行错误（第 N 行）：…」，抛给取结果的一方。
 */
#define HY_POOL_MAX_TASKS 1024
#define HY_POOL_MAX_THREADS 32
typedef struct {
    int used;
    long long id;
    HyVal fn;
    long long argc;
    HyVal args[4];
    int done;
    int submit_line;
    HyVal result;
    char *err;
} HyPoolTask;

static HyPoolTask hy_pool_tasks_[HY_POOL_MAX_TASKS];
static long long hy_pool_seq_ = 0;
static int hy_pool_size_ = 0;
static pthread_t hy_pool_threads_[HY_POOL_MAX_THREADS];
static pthread_mutex_t hy_pool_mu_ = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t hy_pool_cv_ = PTHREAD_COND_INITIALIZER;
static int hy_pool_queue_[HY_POOL_MAX_TASKS];
static int hy_pool_head_ = 0, hy_pool_tail_ = 0, hy_pool_count_ = 0;
static int hy_pool_stop_ = 0;

static void *hy_pool_worker(void *p) {
    (void)p;
    HyErrScope *prev = hy_err_top;
    HyErrScope sc;
    sc.prev = NULL;
    sc.depth = hy_depth_;
    hy_err_top = &sc;
    while (1) {
        pthread_mutex_lock(&hy_pool_mu_);
        while (hy_pool_count_ == 0 && !hy_pool_stop_) pthread_cond_wait(&hy_pool_cv_, &hy_pool_mu_);
        if (hy_pool_count_ == 0 && hy_pool_stop_) { pthread_mutex_unlock(&hy_pool_mu_); break; }
        int slot = hy_pool_queue_[hy_pool_head_];
        hy_pool_head_ = (hy_pool_head_ + 1) % HY_POOL_MAX_TASKS;
        hy_pool_count_--;
        pthread_cond_broadcast(&hy_pool_cv_);
        HyVal fn = hy_pool_tasks_[slot].fn;
        long long argc = hy_pool_tasks_[slot].argc;
        HyVal argv[4];
        int line = hy_pool_tasks_[slot].submit_line;
        for (long long i = 0; i < argc; i++) argv[i] = hy_pool_tasks_[slot].args[i];
        pthread_mutex_unlock(&hy_pool_mu_);

        HyVal r = hy_nil();
        char *err = NULL;
        sc.depth = hy_depth_;
        hy_line_ = line;
        if (setjmp(sc.jb) == 0) {
            r = hy_call(fn, argc, argv);
        } else {
            char buf[512];
            snprintf(buf, sizeof buf, "任务执行错误（第 %d 行）：%s", hy_err_line_,
                     hy_err_msg_ ? hy_err_msg_ : "未知错误");
            err = hy_strdup(buf);
            hy_depth_ = sc.depth;
        }
        pthread_mutex_lock(&hy_pool_mu_);
        hy_pool_tasks_[slot].result = r;
        hy_pool_tasks_[slot].err = err;
        hy_pool_tasks_[slot].done = 1;
        pthread_cond_broadcast(&hy_pool_cv_);
        pthread_mutex_unlock(&hy_pool_mu_);
    }
    hy_err_top = prev;
    return NULL;
}

static void hy_pool_join_all(void) {
    if (hy_pool_size_ <= 0) return;
    pthread_mutex_lock(&hy_pool_mu_);
    while (hy_pool_count_ > 0) pthread_cond_wait(&hy_pool_cv_, &hy_pool_mu_);
    hy_pool_stop_ = 1;
    pthread_cond_broadcast(&hy_pool_cv_);
    pthread_mutex_unlock(&hy_pool_mu_);
    for (int i = 0; i < hy_pool_size_; i++) pthread_join(hy_pool_threads_[i], NULL);
    hy_pool_size_ = 0;
}

static long long hy_pool_pending(void) {
    long long n = 0;
    for (int i = 0; i < HY_POOL_MAX_TASKS; i++) if (hy_pool_tasks_[i].used) n++;
    return n;
}

static HyVal hy_pool_init_fn(HyVal n_v) {
    long long n = hy_need_int(n_v, "线程池 的线程数");
    if (n < 1 || n > HY_POOL_MAX_THREADS) {
        char buf[160];
        snprintf(buf, sizeof buf, "线程池 的线程数必须在 1 到 32 之间，实际是 %lld", n);
        hy_error(buf);
    }
    if (hy_pool_size_ > 0 && hy_pool_pending() > 0) {
        long long first = 0;
        for (int i = 0; i < HY_POOL_MAX_TASKS; i++)
            if (hy_pool_tasks_[i].used && (!first || hy_pool_tasks_[i].id < first))
                first = hy_pool_tasks_[i].id;
        char buf[160];
        snprintf(buf, sizeof buf, "线程池 还有任务未取回（编号 %lld）", first);
        hy_error(buf);
    }
    if (hy_pool_size_ > 0) hy_pool_join_all();
    hy_pool_head_ = hy_pool_tail_ = hy_pool_count_ = 0;
    hy_pool_stop_ = 0;
    for (int i = 0; i < (int)n; i++) {
        if (pthread_create(&hy_pool_threads_[i], NULL, hy_pool_worker, NULL) != 0) {
            hy_pool_size_ = i;
            hy_pool_join_all();
            hy_error("线程池 创建线程失败");
        }
    }
    hy_pool_size_ = (int)n;
    return hy_bool(1);
}

static HyVal hy_pool_submit0_fn(HyVal f);
static HyVal hy_pool_submit_fn(HyVal f, HyVal args_v);

static HyVal hy_pool_add(HyVal f, long long argc, HyVal *argv) {
    if (hy_pool_size_ <= 0) hy_error("提交任务 需要先调用 线程池(线程数)");
    if (f.k != HY_FUNC) hy_type_error("提交任务", "函数", f);
    if (hy_pool_pending() >= HY_POOL_MAX_TASKS) {
        char buf[160];
        snprintf(buf, sizeof buf, "提交任务 的排队任务已满（%d）", HY_POOL_MAX_TASKS);
        hy_error(buf);
    }
    int slot = -1;
    for (int i = 0; i < HY_POOL_MAX_TASKS; i++) if (!hy_pool_tasks_[i].used) { slot = i; break; }
    if (slot < 0) hy_error("提交任务 的排队任务已满（1024）");
    HyPoolTask *t = &hy_pool_tasks_[slot];
    t->used = 1;
    t->id = ++hy_pool_seq_;
    t->fn = f;
    t->argc = argc;
    for (long long i = 0; i < argc; i++) t->args[i] = argv[i];
    t->done = 0;
    t->submit_line = hy_line_;
    t->result = hy_nil();
    t->err = NULL;
    pthread_mutex_lock(&hy_pool_mu_);
    hy_pool_queue_[hy_pool_tail_] = slot;
    hy_pool_tail_ = (hy_pool_tail_ + 1) % HY_POOL_MAX_TASKS;
    hy_pool_count_++;
    pthread_cond_signal(&hy_pool_cv_);
    pthread_mutex_unlock(&hy_pool_mu_);
    return hy_int(t->id);
}

static HyVal hy_pool_submit0_fn(HyVal f) { return hy_pool_add(f, 0, NULL); }

static HyVal hy_pool_submit_fn(HyVal f, HyVal args_v) {
    if (args_v.k != HY_LIST) {
        char buf[200];
        snprintf(buf, sizeof buf, "提交任务 的参数需要列表，实际是 %s", hy_type_name(args_v));
        hy_error(buf);
    }
    HyList *l = args_v.u.l;
    if (l->len > 4) {
        char buf[160];
        snprintf(buf, sizeof buf, "提交任务 的参数最多 4 个，实际是 %lld", l->len);
        hy_error(buf);
    }
    HyVal argv[4];
    for (long long i = 0; i < l->len; i++) argv[i] = l->items[i];
    return hy_pool_add(f, l->len, argv);
}

static HyVal hy_pool_get_fn(HyVal id_v) {
    long long id = hy_need_int(id_v, "取结果 的任务编号");
    int slot = -1;
    if (id >= 1 && id <= hy_pool_seq_)
        for (int i = 0; i < HY_POOL_MAX_TASKS; i++)
            if (hy_pool_tasks_[i].used && hy_pool_tasks_[i].id == id) { slot = i; break; }
    if (slot < 0) {
        char buf[160];
        snprintf(buf, sizeof buf, "取结果 的任务编号 %lld 不存在或已取回", id);
        hy_error(buf);
    }
    pthread_mutex_lock(&hy_pool_mu_);
    while (!hy_pool_tasks_[slot].done) pthread_cond_wait(&hy_pool_cv_, &hy_pool_mu_);
    HyVal r = hy_pool_tasks_[slot].result;
    char *err = hy_pool_tasks_[slot].err;
    hy_pool_tasks_[slot].used = 0;
    pthread_mutex_unlock(&hy_pool_mu_);
    if (err) { hy_error(err); }
    return r;
}

static HyVal hy_pool_stop_fn(void) {
    if (hy_pool_size_ <= 0) return hy_bool(0);
    hy_pool_join_all();
    return hy_bool(1);
}

#define HY_MUTEX_MAX 64
typedef struct {
    int used;
    pthread_mutex_t mu;
    pthread_t owner;        /* 加锁成功时记录持有线程；解锁前核对，跨线程解锁直接报错 */
} HyMutex;
static HyMutex hy_mutexes_[HY_MUTEX_MAX];

static HyVal hy_mutex_new_fn(void) {
    int i;
    for (i = 0; i < HY_MUTEX_MAX; i++) if (!hy_mutexes_[i].used) break;
    if (i == HY_MUTEX_MAX) hy_error("互斥锁数量超过上限 64");
    hy_mutexes_[i].used = 1;
    pthread_mutex_init(&hy_mutexes_[i].mu, NULL);
    memset(&hy_mutexes_[i].owner, 0, sizeof(pthread_t));
    return hy_int(-(i + 1));
}

static HyMutex *hy_mutex_pick(HyVal h, const char *what) {
    long long v = hy_need_int(h, what);
    long long i = -v - 1;
    if (i < 0 || i >= HY_MUTEX_MAX || !hy_mutexes_[i].used) {
        char buf[200];
        snprintf(buf, sizeof buf, "%s %lld 不存在或已回收", what, v);
        hy_error(buf);
    }
    return &hy_mutexes_[i];
}

static HyVal hy_mutex_lock_fn(HyVal h) {
    HyMutex *m = hy_mutex_pick(h, "加锁 的锁句柄");
    pthread_mutex_lock(&m->mu);
    m->owner = pthread_self();
    return hy_nil();
}

static HyVal hy_mutex_unlock_fn(HyVal h) {
    HyMutex *m = hy_mutex_pick(h, "解锁 的锁句柄");
    if (!pthread_equal(m->owner, pthread_self())) {
        char buf[200];
        long long v = hy_need_int(h, "解锁 的锁句柄");
        snprintf(buf, sizeof buf, "解锁 的锁句柄 %lld 不是当前线程持有", v);
        hy_error(buf);
    }
    /* T57：先清持有者再解锁——反过来的话，下一个拿到锁的线程刚写上 owner=自己，
     * 就可能在我们的 memset 里被抹掉，于是它解锁时被误判「不是当前线程持有」（实测到过）。 */
    memset(&m->owner, 0, sizeof(pthread_t));
    pthread_mutex_unlock(&m->mu);
    return hy_nil();
}

/* ---------- 条件变量（T23b） ----------
 * pthread 要求条件变量与互斥锁配对使用，所以 条件变量(锁) 时就记下这把锁，
 * 等待通知 再传错锁直接报「绑定的锁是 X，传入的是 Y」，不让它变成未定义行为。
 * 句柄 101..164，与线程 1..64、锁 -1..-64、通道 201..264 都不重叠。
 */
#define HY_COND_MAX 64
#define HY_COND_BASE 100
typedef struct {
    int used;
    pthread_cond_t cv;
    HyMutex *mu;
    long long lock_h;
} HyCond;
static HyCond hy_conds_[HY_COND_MAX];

static HyCond *hy_cond_pick(HyVal h, const char *what) {
    long long v = hy_need_int(h, what);
    long long i = v - HY_COND_BASE - 1;
    if (i < 0 || i >= HY_COND_MAX || !hy_conds_[i].used) {
        char buf[200];
        snprintf(buf, sizeof buf, "%s 的条件变量 %lld 不存在或已回收", what, v);
        hy_error(buf);
    }
    return &hy_conds_[i];
}

static HyVal hy_cond_new_fn(HyVal lh) {
    HyMutex *m = hy_mutex_pick(lh, "条件变量 的锁句柄");
    int i;
    for (i = 0; i < HY_COND_MAX; i++) if (!hy_conds_[i].used) break;
    if (i == HY_COND_MAX) hy_error("条件变量数量超过上限 64");
    hy_conds_[i].used = 1;
    hy_conds_[i].mu = m;
    hy_conds_[i].lock_h = hy_need_int(lh, "条件变量 的锁句柄");
    pthread_cond_init(&hy_conds_[i].cv, NULL);
    return hy_int(HY_COND_BASE + i + 1);
}

static HyVal hy_cond_wait_fn(HyVal ch, HyVal lh) {
    HyCond *c = hy_cond_pick(ch, "等待通知");
    HyMutex *m = hy_mutex_pick(lh, "等待通知 的锁句柄");
    if (m != c->mu) {
        char buf[220];
        snprintf(buf, sizeof buf, "等待通知 的条件变量 %lld 绑定的锁是 %lld，传入的是 %lld",
                 hy_need_int(ch, "等待通知"), c->lock_h, hy_need_int(lh, "等待通知 的锁句柄"));
        hy_error(buf);
    }
    if (!pthread_equal(m->owner, pthread_self())) hy_error("等待通知 需要先持有锁");
    pthread_cond_wait(&c->cv, &m->mu);
    m->owner = pthread_self();     /* 返回时锁已重新拿回，持有者记录跟着改 */
    return hy_nil();
}

static HyVal hy_cond_signal_fn(HyVal ch) {
    pthread_cond_signal(&hy_cond_pick(ch, "通知一个")->cv);
    return hy_nil();
}

static HyVal hy_cond_broadcast_fn(HyVal ch) {
    pthread_cond_broadcast(&hy_cond_pick(ch, "通知全部")->cv);
    return hy_nil();
}

/* ---------- 通道（T23b） ----------
 * 有界阻塞队列：满则 发送 阻塞、空则 接收 阻塞、关闭后 接收 得 空、关闭后 发送 报错。
 * 队列自带互斥锁与两个条件变量，调用方不需要自己加锁。
 * 所有 hy_error 之前必须先 pthread_mutex_unlock：hy_error 是 longjmp，
 * 持锁跳走会把通道永久锁死。
 */
#define HY_CHAN_MAX 64
#define HY_CHAN_BASE 200
#define HY_CHAN_CAP_MAX 1048576
typedef struct {
    int used;
    int cap;
    int closed;
    int count;
    int head;
    int tail;
    HyVal *buf;
    pthread_mutex_t mu;
    pthread_cond_t not_full;
    pthread_cond_t not_empty;
} HyChan;
static HyChan hy_chans_[HY_CHAN_MAX];

static HyChan *hy_chan_pick(HyVal h, const char *what) {
    long long v = hy_need_int(h, what);
    long long i = v - HY_CHAN_BASE - 1;
    if (i < 0 || i >= HY_CHAN_MAX || !hy_chans_[i].used) {
        char buf[200];
        snprintf(buf, sizeof buf, "%s 的通道 %lld 不存在或已回收", what, v);
        hy_error(buf);
    }
    return &hy_chans_[i];
}

static HyVal hy_chan_new_fn(HyVal cv) {
    long long cap = hy_need_int(cv, "通道 的容量");
    if (cap <= 0) {
        char buf[200];
        snprintf(buf, sizeof buf, "通道 的容量必须大于 0，实际是 %lld", cap);
        hy_error(buf);
    }
    if (cap > HY_CHAN_CAP_MAX) {
        char buf[220];
        snprintf(buf, sizeof buf, "通道 的容量不能超过 %d，实际是 %lld", HY_CHAN_CAP_MAX, cap);
        hy_error(buf);
    }
    int i;
    for (i = 0; i < HY_CHAN_MAX; i++) if (!hy_chans_[i].used) break;
    if (i == HY_CHAN_MAX) hy_error("通道数量超过上限 64");
    HyChan *c = &hy_chans_[i];
    c->used = 1;
    c->cap = (int)cap;
    c->closed = 0;
    c->count = 0;
    c->head = 0;
    c->tail = 0;
    c->buf = (HyVal *)hy_alloc(sizeof(HyVal) * (size_t)cap);
    pthread_mutex_init(&c->mu, NULL);
    pthread_cond_init(&c->not_full, NULL);
    pthread_cond_init(&c->not_empty, NULL);
    return hy_int(HY_CHAN_BASE + i + 1);
}

static HyVal hy_chan_send_fn(HyVal h, HyVal v) {
    HyChan *c = hy_chan_pick(h, "发送");
    pthread_mutex_lock(&c->mu);
    while (c->count == c->cap && !c->closed) pthread_cond_wait(&c->not_full, &c->mu);
    if (c->closed) {
        pthread_mutex_unlock(&c->mu);
        hy_error("通道已关闭，不能发送");
    }
    c->buf[c->tail] = v;
    c->tail = (c->tail + 1) % c->cap;
    c->count++;
    pthread_cond_signal(&c->not_empty);
    pthread_mutex_unlock(&c->mu);
    return hy_nil();
}

static HyVal hy_chan_recv_fn(HyVal h) {
    HyChan *c = hy_chan_pick(h, "接收");
    pthread_mutex_lock(&c->mu);
    while (c->count == 0 && !c->closed) pthread_cond_wait(&c->not_empty, &c->mu);
    if (c->count == 0) {           /* 已关闭且空：接收得 空 */
        pthread_mutex_unlock(&c->mu);
        return hy_nil();
    }
    HyVal v = c->buf[c->head];
    c->head = (c->head + 1) % c->cap;
    c->count--;
    pthread_cond_signal(&c->not_full);
    pthread_mutex_unlock(&c->mu);
    return v;
}

static HyVal hy_chan_close_fn(HyVal h) {
    HyChan *c = hy_chan_pick(h, "关闭通道");
    pthread_mutex_lock(&c->mu);
    if (c->closed) {
        pthread_mutex_unlock(&c->mu);
        hy_error("通道已关闭，不能重复关闭");
    }
    c->closed = 1;
    pthread_cond_broadcast(&c->not_empty);
    pthread_cond_broadcast(&c->not_full);
    pthread_mutex_unlock(&c->mu);
    return hy_nil();
}

/* ---------- 原子操作（T59） ----------
 * 存储用 unsigned long long 的位模式，加减做**显式补码回绕**，
 * 不依赖有符号溢出的实现定义行为（这在 C++ 里是 UB，在汉言里是定义好的）。
 * 对外取值时再用 memcpy 按位解释成 64 位有符号，避免实现定义的强制转换。
 * 句柄 301..364，与线程 1..64、锁 -1..-64、条件 101..164、通道 201..264 不重叠。
 */
#define HY_ATOM_MAX 64
#define HY_ATOM_BASE 300
typedef struct {
    int used;
    _Atomic unsigned long long v;
} HyAtom;
static HyAtom hy_atoms_[HY_ATOM_MAX];

static unsigned long long hy_i64_to_u64(long long i) {
    unsigned long long u;
    memcpy(&u, &i, sizeof u);
    return u;
}

static long long hy_u64_to_i64(unsigned long long u) {
    long long i;
    memcpy(&i, &u, sizeof i);
    return i;
}

static long long hy_i64_arg(HyVal v, const char *what) {
    char msg[240];
    if (v.k == HY_INT) return v.u.i;
    if (v.k == HY_DEC) {
        char buf[200];
        hy_dec d = v.u.d;
        if (!hy_dec_integral(d)) {
            snprintf(msg, sizeof msg, "%s 需要整数，实际是 小数", what);
            hy_error(msg);
        }
        hy_dec_format_full(buf, sizeof buf, d);
        errno = 0;
        long long r = strtoll(buf, NULL, 10);
        if (errno == ERANGE) {
            snprintf(msg, sizeof msg, "%s 超出 64 位有符号整数范围", what);
            hy_error(msg);
        }
        return r;
    }
    hy_type_error(what, "整数", v);
    return 0;
}

static HyAtom *hy_atom_pick(HyVal h, const char *what) {
    char what2[160];
    snprintf(what2, sizeof what2, "%s 的原子句柄", what);   /* 与解释器 need_int 的文案逐字对齐 */
    long long v = hy_need_int(h, what2);
    long long i = v - HY_ATOM_BASE - 1;
    if (i < 0 || i >= HY_ATOM_MAX || !hy_atoms_[i].used) {
        char buf[200];
        snprintf(buf, sizeof buf, "%s 的原子句柄 %lld 不存在或已回收", what, v);
        hy_error(buf);
    }
    return &hy_atoms_[i];
}

static HyVal hy_atom_new_fn(HyVal init) {
    long long v = hy_i64_arg(init, "原子整数 的初值");
    int i;
    for (i = 0; i < HY_ATOM_MAX; i++) if (!hy_atoms_[i].used) break;
    if (i == HY_ATOM_MAX) hy_error("原子整数数量超过上限 64");
    hy_atoms_[i].used = 1;
    atomic_store(&hy_atoms_[i].v, hy_i64_to_u64(v));
    return hy_int(HY_ATOM_BASE + i + 1);
}

static HyVal hy_atom_get_fn(HyVal h) {
    HyAtom *a = hy_atom_pick(h, "原子取");
    return hy_int(hy_u64_to_i64(atomic_load(&a->v)));
}

static HyVal hy_atom_set_fn(HyVal h, HyVal val) {
    HyAtom *a = hy_atom_pick(h, "原子存");
    long long v = hy_i64_arg(val, "原子存 的值");
    atomic_store(&a->v, hy_i64_to_u64(v));
    return hy_nil();
}

static HyVal hy_atom_add_fn(HyVal h, HyVal delta) {
    HyAtom *a = hy_atom_pick(h, "原子加");
    long long d = hy_i64_arg(delta, "原子加 的增量");
    unsigned long long old = atomic_fetch_add(&a->v, hy_i64_to_u64(d));
    return hy_int(hy_u64_to_i64(old + hy_i64_to_u64(d)));
}

static HyVal hy_atom_exchange_fn(HyVal h, HyVal val) {
    HyAtom *a = hy_atom_pick(h, "原子交换");
    long long v = hy_i64_arg(val, "原子交换 的新值");
    unsigned long long old = atomic_exchange(&a->v, hy_i64_to_u64(v));
    return hy_int(hy_u64_to_i64(old));
}

static HyVal hy_atom_cas_fn(HyVal h, HyVal expect, HyVal val) {
    HyAtom *a = hy_atom_pick(h, "比较并交换");
    long long e = hy_i64_arg(expect, "比较并交换 的期望值");
    long long v = hy_i64_arg(val, "比较并交换 的新值");
    unsigned long long want = hy_i64_to_u64(e);
    int ok = atomic_compare_exchange_strong(&a->v, &want, hy_i64_to_u64(v));
    return hy_bool(ok ? 1 : 0);
}

#ifndef _WIN32
/* ---------- 外部进程（T91） ----------
 * 不走 shell：命令与参数分开传，与 subprocess.run(列表) 同构。
 * stdin 接 /dev/null；stdout/stderr 用两条管道 + poll 同时抽干，避免互相堵死。
 * execvp 失败用 CLOEXEC 小管道把 errno 带回父进程，错误号与 Python 的 errno 同号，
 * 文案才能与解释器逐字一致。被信号杀死时返回 -信号，与 Python returncode 一致。 */
#define HY_RUN_ARGS_MAX 256

static HyVal hy_run_cmd_fn(HyVal cmd, HyVal args) {
    hy_need_str(cmd, "运行命令 的命令");
    if (args.k != HY_LIST) hy_type_error("运行命令 的参数", "列表", args);
    long long n = args.u.l->len;
    if (n > HY_RUN_ARGS_MAX) {
        char msg[96];
        snprintf(msg, sizeof msg, "运行命令 的参数过多（上限 %d）", HY_RUN_ARGS_MAX);
        hy_error(msg);
    }
    char *argv[HY_RUN_ARGS_MAX + 2];
    argv[0] = cmd.u.s;
    for (long long i = 0; i < n; ++i) {
        HyVal a = args.u.l->items[i];
        if (a.k != HY_STR) {
            char what[160];
            snprintf(what, sizeof what, "运行命令 的参数第 %lld 项", i + 1);
            hy_type_error(what, "文本", a);
        }
        argv[i + 1] = a.u.s;
    }
    argv[n + 1] = NULL;

    int po[2], pe[2], pc[2];
    if (pipe(po) != 0 || pipe(pe) != 0 || pipe(pc) != 0) hy_error("运行命令 创建管道失败");
    pid_t pid = fork();
    if (pid < 0) hy_error("运行命令 创建子进程失败");
    if (pid == 0) {
        close(po[0]); close(pe[0]); close(pc[0]);
        int dn = open("/dev/null", O_RDONLY);
        if (dn >= 0) { dup2(dn, 0); if (dn != 0) close(dn); }
        dup2(po[1], 1); dup2(pe[1], 2);
        close(po[1]); close(pe[1]);
        fcntl(pc[1], F_SETFD, FD_CLOEXEC);
        execvp(argv[0], argv);
        int e = errno;
        ssize_t w = write(pc[1], &e, sizeof e);
        (void)w;
        _exit(127);
    }
    close(po[1]); close(pe[1]); close(pc[1]);

    HyBuf ob, eb;
    hy_buf_init(&ob);
    hy_buf_init(&eb);
    struct pollfd fds[2];
    fds[0].fd = po[0]; fds[0].events = POLLIN;
    fds[1].fd = pe[0]; fds[1].events = POLLIN;
    int open_n = 2;
    char tmp[4096];
    while (open_n > 0) {
        if (poll(fds, 2, -1) < 0) { if (errno == EINTR) continue; break; }
        for (int i = 0; i < 2; ++i) {
            if (fds[i].fd < 0) continue;
            if (!(fds[i].revents & (POLLIN | POLLHUP | POLLERR))) continue;
            ssize_t r = read(fds[i].fd, tmp, sizeof tmp);
            if (r > 0) {
                HyBuf *b = (i == 0) ? &ob : &eb;
                hy_buf_reserve(b, (size_t)r);
                memcpy(b->p + b->len, tmp, (size_t)r);
                b->len += (size_t)r;
                b->p[b->len] = 0;
            } else if (r == 0 || (errno != EINTR && errno != EAGAIN)) {
                close(fds[i].fd); fds[i].fd = -1; open_n--;
            }
        }
    }
    if (po[0] >= 0 && fds[0].fd >= 0) close(fds[0].fd);
    if (pe[0] >= 0 && fds[1].fd >= 0) close(fds[1].fd);

    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    long long code;
    if (WIFEXITED(st)) code = (long long)WEXITSTATUS(st);
    else if (WIFSIGNALED(st)) code = -(long long)WTERMSIG(st);
    else code = 255;

    int eno = 0;
    ssize_t got;
    while ((got = read(pc[0], &eno, sizeof eno)) > 0) {}
    close(pc[0]);
    if (eno != 0) {
        char msg[512];
        snprintf(msg, sizeof msg, "运行命令 无法执行 “%s”（错误号 %d）", cmd.u.s, eno);
        hy_error(msg);
    }

    HyVal out = hy_dict();
    hy_dict_set(out, hy_str("输出"), hy_str_own(ob.p));
    hy_dict_set(out, hy_str("错误"), hy_str_own(eb.p));
    hy_dict_set(out, hy_str("退出码"), hy_int(code));
    return out;
}

/* T715：`运行命令带输入(命令, 参数列表, 输入文本)` —— stdin 换成一根管道，把整段输入写进去再关。
 * 与 hy_run_cmd_fn 的差别只有 stdin；stdout/stderr 抽干逻辑同一套。
 * stdin 写入用非阻塞 + poll 第三路：输入可能比管道缓冲大，而子进程可能先读 stdout 侧，
 * 阻塞写会把父子互相锁死（经典 pipe 死锁），所以边写边抽。子进程提前退出会 EPIPE，
 * 视为“输入送不完但子进程已走”，不算错误（与 Python 的 BrokenPipeError 被吞掉同口径）。
 */
static HyVal hy_run_cmd_in_fn(HyVal cmd, HyVal args, HyVal input) {
    hy_need_str(cmd, "运行命令带输入 的命令");
    if (args.k != HY_LIST) hy_type_error("运行命令带输入 的参数", "列表", args);
    long long n = args.u.l->len;
    if (n > HY_RUN_ARGS_MAX) {
        char msg[128];
        snprintf(msg, sizeof msg, "运行命令带输入 的参数过多（上限 %d）", HY_RUN_ARGS_MAX);
        hy_error(msg);
    }
    char *argv[HY_RUN_ARGS_MAX + 2];
    argv[0] = cmd.u.s;
    for (long long i = 0; i < n; ++i) {
        HyVal a = args.u.l->items[i];
        if (a.k != HY_STR) {
            char what[160];
            snprintf(what, sizeof what, "运行命令带输入 的参数第 %lld 项", i + 1);
            hy_type_error(what, "文本", a);
        }
        argv[i + 1] = a.u.s;
    }
    argv[n + 1] = NULL;
    hy_need_str(input, "运行命令带输入 的输入");
    const char *inp = input.u.s;
    size_t inlen = strlen(inp);

    int po[2], pe[2], pc[2], pi[2];
    if (pipe(po) != 0 || pipe(pe) != 0 || pipe(pc) != 0 || pipe(pi) != 0)
        hy_error("运行命令带输入 创建管道失败");
    pid_t pid = fork();
    if (pid < 0) hy_error("运行命令带输入 创建子进程失败");
    if (pid == 0) {
        close(po[0]); close(pe[0]); close(pc[0]); close(pi[1]);
        dup2(pi[0], 0);
        if (pi[0] != 0) close(pi[0]);
        dup2(po[1], 1); dup2(pe[1], 2);
        close(po[1]); close(pe[1]);
        fcntl(pc[1], F_SETFD, FD_CLOEXEC);
        execvp(argv[0], argv);
        int e = errno;
        ssize_t w = write(pc[1], &e, sizeof e);
        (void)w;
        _exit(127);
    }
    close(po[1]); close(pe[1]); close(pc[1]); close(pi[0]);

    /* 子进程可能先关 stdin 走人，这时写会拿到 EPIPE；忽略 SIGPIPE，事后恢复。 */
    void (*oldpipe)(int) = signal(SIGPIPE, SIG_IGN);

    HyBuf ob, eb;
    hy_buf_init(&ob);
    hy_buf_init(&eb);
    struct pollfd fds[3];
    fds[0].fd = po[0]; fds[0].events = POLLIN;
    fds[1].fd = pe[0]; fds[1].events = POLLIN;
    fds[2].fd = pi[1]; fds[2].events = POLLOUT;
    int open_n = 2;
    size_t sent = 0;
    if (inlen == 0) {
        close(pi[1]); fds[2].fd = -1;
    } else {
        fcntl(pi[1], F_SETFL, O_NONBLOCK);
        open_n = 3;
    }
    char tmp[4096];
    while (open_n > 0) {
        if (poll(fds, 3, -1) < 0) { if (errno == EINTR) continue; break; }
        if (fds[2].fd >= 0 && (fds[2].revents & (POLLOUT | POLLHUP | POLLERR))) {
            if (fds[2].revents & POLLOUT) {
                ssize_t w = write(fds[2].fd, inp + sent, inlen - sent);
                if (w > 0) sent += (size_t)w;
                else if (w < 0 && errno == EINTR) continue;
            }
            if (sent >= inlen || (fds[2].revents & (POLLHUP | POLLERR))) {
                close(fds[2].fd); fds[2].fd = -1; open_n--;
            }
        }
        for (int i = 0; i < 2; ++i) {
            if (fds[i].fd < 0) continue;
            if (!(fds[i].revents & (POLLIN | POLLHUP | POLLERR))) continue;
            ssize_t r = read(fds[i].fd, tmp, sizeof tmp);
            if (r > 0) {
                HyBuf *b = (i == 0) ? &ob : &eb;
                hy_buf_reserve(b, (size_t)r);
                memcpy(b->p + b->len, tmp, (size_t)r);
                b->len += (size_t)r;
                b->p[b->len] = 0;
            } else if (r == 0 || (errno != EINTR && errno != EAGAIN)) {
                close(fds[i].fd); fds[i].fd = -1; open_n--;
            }
        }
    }
    if (fds[1].fd >= 0) close(fds[1].fd);

    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    signal(SIGPIPE, oldpipe);
    long long code;
    if (WIFEXITED(st)) code = (long long)WEXITSTATUS(st);
    else if (WIFSIGNALED(st)) code = -(long long)WTERMSIG(st);
    else code = 255;

    int eno = 0;
    ssize_t got;
    while ((got = read(pc[0], &eno, sizeof eno)) > 0) {}
    close(pc[0]);
    if (eno != 0) {
        char msg[512];
        snprintf(msg, sizeof msg, "运行命令带输入 无法执行 “%s”（错误号 %d）", cmd.u.s, eno);
        hy_error(msg);
    }

    HyVal out = hy_dict();
    hy_dict_set(out, hy_str("输出"), hy_str_own(ob.p));
    hy_dict_set(out, hy_str("错误"), hy_str_own(eb.p));
    hy_dict_set(out, hy_str("退出码"), hy_int(code));
    return out;
}
#else
static HyVal hy_run_cmd_fn(HyVal cmd, HyVal args) {
    (void)cmd; (void)args;
    hy_error("运行命令 在 Windows 版暂不支持（没有 fork/exec）");
    return hy_nil();
}
static HyVal hy_run_cmd_in_fn(HyVal cmd, HyVal args, HyVal input) {
    (void)cmd; (void)args; (void)input;
    hy_error("运行命令带输入 在 Windows 版暂不支持（没有 fork/exec）");
    return hy_nil();
}
#endif

/* ---------- 终端判定（T93） ---------- */
/* 只在 stdout 连着终端时为真；重定向/管道时返回假，供颜色自动关闭使用。 */
static HyVal hy_isatty_fn(void) { return hy_bool(isatty(STDOUT_FILENO) ? 1 : 0); }

/* ---------- 目录创建（T27b） ----------
 * 递归创建，已存在算成功；失败时文案与解释器同构（strerror 文案两边同源）。 */
static HyVal hy_mkdir_fn(HyVal p) {
    const char *path = hy_need_path(p, "创建目录 的路径");
    char buf[4096];
    size_t n = strlen(path);
    if (n == 0) hy_error("创建目录 的路径 不能为空");
    if (n >= sizeof buf) hy_error("创建目录 的路径 过长");
    memcpy(buf, path, n + 1);
    char *q = buf + 1;
    for (; *q; ++q) {
        if (*q != '/') continue;
        *q = 0;
        if (mkdir(buf, 0755) != 0 && errno != EEXIST) {
            int e = errno;
            *q = '/';
            char m[512];
            snprintf(m, sizeof m, "创建目录 “%s” 失败：%s", path, strerror(e));
            hy_error(m);
        }
        *q = '/';
    }
    if (mkdir(buf, 0755) != 0 && errno != EEXIST) {
        char m[512];
        snprintf(m, sizeof m, "创建目录 “%s” 失败：%s", path, strerror(errno));
        hy_error(m);
    }
    return hy_bool(1);
}

#ifndef _WIN32
/* ---------- 管道与重定向（T92） ----------
 * 命令链 [[命令, 参数…], …]，段与段之间用管道相连。第一段的 stdin 来自选项 "输入"：
 * 先把文本写进临时文件再重定向，父进程不与子进程抢同一根管道，避免互相堵死；
 * 最后一段的 stdout 进 "输出到" 指定的文件，否则也走临时文件做全量捕获；
 * 各段 stderr 汇到同一个出口："错误到" 文件 / 临时文件 / "合并错误" 时并入各自 stdout。
 * 返回 {"输出","错误","退出码","各码"}：退出码取最后一段，各码是逐段退出码。 */
#define HY_PIPE_SEG_MAX 64
#define HY_PIPE_ARGS_MAX 256

static int hy_pipe_mk(char *path, size_t cap, const char *tag) {
    snprintf(path, cap, "/tmp/hy_pipe_%s_XXXXXX", tag);
    return mkstemp(path);
}

static HyVal hy_pipe_run_fn(HyVal chain, HyVal opts) {
    if (chain.k != HY_LIST) hy_type_error("管道 的命令链", "列表", chain);
    long long nseg = chain.u.l->len;
    if (nseg == 0) hy_error("管道 的命令链 至少要有一段");
    if (nseg > HY_PIPE_SEG_MAX) {
        char m[96];
        snprintf(m, sizeof m, "管道 的命令链最多 %d 段", HY_PIPE_SEG_MAX);
        hy_error(m);
    }
    int has_in = 0, have_out = 0, have_err = 0, merge = 0;
    const char *in_text = NULL, *out_path = NULL, *err_path = NULL;
    if (opts.k != HY_NIL) {
        if (opts.k != HY_DICT) hy_type_error("管道 的选项", "字典", opts);
        for (long long i = 0; i < opts.u.dc->len; ++i) {
            HyVal k = opts.u.dc->items[i].key;
            const char *ks = (k.k == HY_STR) ? k.u.s : "";
            if (strcmp(ks, "输入") == 0) {
                in_text = hy_need_str(opts.u.dc->items[i].val, "管道 选项 输入");
                has_in = 1;
            } else if (strcmp(ks, "输出到") == 0) {
                out_path = hy_need_str(opts.u.dc->items[i].val, "管道 选项 输出到");
                have_out = 1;
            } else if (strcmp(ks, "错误到") == 0) {
                err_path = hy_need_str(opts.u.dc->items[i].val, "管道 选项 错误到");
                have_err = 1;
            } else if (strcmp(ks, "合并错误") == 0) {
                HyVal v = opts.u.dc->items[i].val;
                if (v.k != HY_BOOL) hy_type_error("管道 选项 合并错误", "布尔", v);
                merge = v.u.i ? 1 : 0;
            } else {
                char m[256];
                snprintf(m, sizeof m, "管道 不认识的选项 “%s”（可用：输入/输出到/错误到/合并错误）", ks);
                hy_error(m);
            }
        }
    }

    char **argv[HY_PIPE_SEG_MAX];
    long long argc[HY_PIPE_SEG_MAX];
    for (long long i = 0; i < nseg; ++i) {
        HyVal link = chain.u.l->items[i];
        char what[200];
        snprintf(what, sizeof what, "管道 的命令链第 %lld 段", i + 1);
        if (link.k != HY_LIST) hy_type_error(what, "列表", link);
        long long n = link.u.l->len;
        if (n == 0) {
            char m[256];
            snprintf(m, sizeof m, "%s 是空的（至少要给命令名）", what);
            hy_error(m);
        }
        if (n > HY_PIPE_ARGS_MAX + 1) {
            char m[256];
            snprintf(m, sizeof m, "%s 参数过多（上限 %d）", what, HY_PIPE_ARGS_MAX);
            hy_error(m);
        }
        argv[i] = (char **)calloc((size_t)n + 1, sizeof(char *));
        for (long long j = 0; j < n; ++j) {
            HyVal a = link.u.l->items[j];
            char what2[280];
            if (a.k != HY_STR) {
                if (j == 0) snprintf(what2, sizeof what2, "%s的命令", what);
                else snprintf(what2, sizeof what2, "%s的参数第 %lld 项", what, j);
                hy_type_error(what2, "文本", a);
            }
            argv[i][j] = a.u.s;
        }
        argv[i][n] = NULL;
        argc[i] = n;
    }

    char in_tmp[64] = "", out_tmp[64] = "", err_tmp[64] = "";
    int in_fd = -1, out_fd = -1, err_fd = -1;
    if (has_in) {
        in_fd = hy_pipe_mk(in_tmp, sizeof in_tmp, "in");
        if (in_fd < 0) hy_error("管道 创建输入临时文件失败");
        size_t ilen = strlen(in_text);
        size_t wpos = 0;
        while (wpos < ilen) {
            ssize_t w = write(in_fd, in_text + wpos, ilen - wpos);
            if (w <= 0) { if (errno == EINTR) continue; break; }
            wpos += (size_t)w;
        }
        lseek(in_fd, 0, SEEK_SET);
    }
    if (have_out) {
        out_fd = open(out_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (out_fd < 0) {
            char m[256];
            snprintf(m, sizeof m, "管道 无法写入 “%s”（错误号 %d）", out_path, errno);
            hy_error(m);
        }
    } else {
        out_fd = hy_pipe_mk(out_tmp, sizeof out_tmp, "out");
        if (out_fd < 0) hy_error("管道 创建输出临时文件失败");
    }
    if (have_err) {
        err_fd = open(err_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (err_fd < 0) {
            char m[256];
            snprintf(m, sizeof m, "管道 无法写入 “%s”（错误号 %d）", err_path, errno);
            hy_error(m);
        }
    } else {
        err_fd = hy_pipe_mk(err_tmp, sizeof err_tmp, "err");
        if (err_fd < 0) hy_error("管道 创建错误临时文件失败");
    }

    int pc[2];
    if (pipe(pc) != 0) hy_error("管道 创建控制管道失败");
    pid_t pids[HY_PIPE_SEG_MAX];
    int previn = -1;
    for (long long i = 0; i < nseg; ++i) {
        int last = (i == nseg - 1);
        int po[2] = {-1, -1};
        if (!last && pipe(po) != 0) hy_error("管道 创建段间管道失败");
        pid_t pid = fork();
        if (pid < 0) hy_error("管道 创建子进程失败");
        if (pid == 0) {
            if (previn >= 0) dup2(previn, 0);
            else if (in_fd >= 0) dup2(in_fd, 0);
            else { int dn = open("/dev/null", O_RDONLY); if (dn >= 0) dup2(dn, 0); }
            int outchild = last ? out_fd : po[1];
            dup2(outchild, 1);
            if (merge) dup2(outchild, 2);
            else if (err_fd >= 0) dup2(err_fd, 2);
            if (previn > 2) close(previn);
            if (in_fd > 2) close(in_fd);
            if (out_fd > 2) close(out_fd);
            if (err_fd > 2) close(err_fd);
            if (!last) { if (po[0] > 2) close(po[0]); }
            if (outchild > 2) close(outchild);
            fcntl(pc[1], F_SETFD, FD_CLOEXEC);
            execvp(argv[i][0], argv[i]);
            int e = errno;
            int seg = (int)i;
            ssize_t w1 = write(pc[1], &e, sizeof e);
            ssize_t w2 = write(pc[1], &seg, sizeof seg);
            (void)w1; (void)w2;
            _exit(127);
        }
        pids[i] = pid;
        if (!last) {
            close(po[1]);
            if (previn >= 0) close(previn);
            previn = po[0];
        }
    }
    if (previn >= 0) close(previn);
    close(pc[1]);
    if (in_fd > 2) close(in_fd);
    if (out_fd > 2) close(out_fd);
    if (err_fd > 2) close(err_fd);

    long long codes[HY_PIPE_SEG_MAX];
    for (long long i = 0; i < nseg; ++i) {
        int st = 0;
        while (waitpid(pids[i], &st, 0) < 0 && errno == EINTR) {}
        if (WIFEXITED(st)) codes[i] = (long long)WEXITSTATUS(st);
        else if (WIFSIGNALED(st)) codes[i] = -(long long)WTERMSIG(st);
        else codes[i] = 255;
    }

    int eno = 0, eseg = -1;
    ssize_t got;
    while ((got = read(pc[0], &eno, sizeof eno)) > 0) {
        if (eno != 0) {
            if (read(pc[0], &eseg, sizeof eseg) <= 0) eseg = -1;
            break;
        }
    }
    close(pc[0]);
    if (eno != 0) {
        const char *bad = (eseg >= 0 && eseg < nseg) ? argv[eseg][0] : argv[0][0];
        char m[512];
        snprintf(m, sizeof m, "管道 无法执行 “%s”（错误号 %d）", bad, eno);
        hy_error(m);
    }

    char *out_text = NULL, *err_text = NULL;
    if (!have_out) {
        out_text = hy_file_slurp(out_tmp, NULL);
        unlink(out_tmp);
    } else {
        out_text = hy_strdup("");
    }
    if (!have_err) {
        err_text = hy_file_slurp(err_tmp, NULL);
        unlink(err_tmp);
    } else {
        err_text = hy_strdup("");
    }
    if (has_in) unlink(in_tmp);

    HyVal codes_v = hy_list();
    for (long long i = 0; i < nseg; ++i) hy_append(codes_v, hy_int(codes[i]));
    HyVal out = hy_dict();
    hy_dict_set(out, hy_str("输出"), hy_str_own(out_text ? out_text : hy_strdup("")));
    hy_dict_set(out, hy_str("错误"), hy_str_own(err_text ? err_text : hy_strdup("")));
    hy_dict_set(out, hy_str("退出码"), hy_int(codes[nseg - 1]));
    hy_dict_set(out, hy_str("各码"), codes_v);
    return out;
}
#else
static HyVal hy_pipe_run_fn(HyVal chain, HyVal opts) {
    (void)chain; (void)opts;
    hy_error("管道 在 Windows 版暂不支持（没有 fork/管道）");
    return hy_nil();
}
#endif

/* ---------- 异步进程与信号（T91 后半） ----------
 * 句柄 401..464；子进程直接继承本进程的终端（不接管输入输出），
 * stdin 接 /dev/null。被信号杀死时退出码取 -信号，与 Python Popen.returncode 一致。 */
#define HY_PROC_MAX 64
#define HY_PROC_BASE 400
typedef struct { int used; pid_t pid; int reaped; long long code; } HyProc;
static HyProc hy_procs_[HY_PROC_MAX];

static long long hy_sig_by_name(const char *name) {
    if (strcmp(name, "终止") == 0) return 15;
    if (strcmp(name, "杀死") == 0) return 9;
    if (strcmp(name, "中断") == 0) return 2;
    if (strcmp(name, "挂起") == 0) return 1;
    if (strcmp(name, "继续") == 0) return 18;
    if (strcmp(name, "用户一") == 0) return 10;
    if (strcmp(name, "用户二") == 0) return 12;
    return -1;
}

static HyProc *hy_proc_pick(HyVal h, const char *what) {
    char what2[160];
    snprintf(what2, sizeof what2, "%s 的进程句柄", what);
    long long v = hy_need_int(h, what2);
    long long i = v - HY_PROC_BASE - 1;
    if (i < 0 || i >= HY_PROC_MAX || !hy_procs_[i].used) {
        char buf[200];
        snprintf(buf, sizeof buf, "%s 的进程句柄 %lld 不存在或已回收", what, v);
        hy_error(buf);
    }
    return &hy_procs_[i];
}

static long long hy_proc_code(HyProc *p) {
    if (p->reaped) return p->code;
    int st = 0;
    while (waitpid(p->pid, &st, 0) < 0 && errno == EINTR) {}
    if (WIFEXITED(st)) p->code = (long long)WEXITSTATUS(st);
    else if (WIFSIGNALED(st)) p->code = -(long long)WTERMSIG(st);
    else p->code = 255;
    p->reaped = 1;
    return p->code;
}

static HyVal hy_proc_start_fn(HyVal cmd, HyVal args) {
    hy_need_str(cmd, "启动进程 的命令");
    if (args.k != HY_LIST) hy_type_error("启动进程 的参数", "列表", args);
    long long n = args.u.l->len;
    if (n > HY_RUN_ARGS_MAX) {
        char msg[96];
        snprintf(msg, sizeof msg, "启动进程 的参数过多（上限 %d）", HY_RUN_ARGS_MAX);
        hy_error(msg);
    }
    char *argv[HY_RUN_ARGS_MAX + 2];
    argv[0] = cmd.u.s;
    for (long long i = 0; i < n; ++i) {
        HyVal a = args.u.l->items[i];
        if (a.k != HY_STR) {
            char what[160];
            snprintf(what, sizeof what, "启动进程 的参数第 %lld 项", i + 1);
            hy_type_error(what, "文本", a);
        }
        argv[i + 1] = a.u.s;
    }
    argv[n + 1] = NULL;

    int i;
    for (i = 0; i < HY_PROC_MAX; i++) if (!hy_procs_[i].used) break;
    if (i == HY_PROC_MAX) hy_error("启动进程数量超过上限 64");

    int pc[2];
    if (pipe(pc) != 0) hy_error("启动进程 创建管道失败");
    pid_t pid = fork();
    if (pid < 0) { close(pc[0]); close(pc[1]); hy_error("启动进程 创建子进程失败"); }
    if (pid == 0) {
        close(pc[0]);
        int dn = open("/dev/null", O_RDONLY);
        if (dn >= 0) { dup2(dn, 0); if (dn != 0) close(dn); }
        fcntl(pc[1], F_SETFD, FD_CLOEXEC);
        execvp(argv[0], argv);
        int e = errno;
        ssize_t w = write(pc[1], &e, sizeof e);
        (void)w;
        _exit(127);
    }
    close(pc[1]);
    int eno = 0;
    ssize_t got;
    while ((got = read(pc[0], &eno, sizeof eno)) > 0) {}
    close(pc[0]);
    if (eno != 0) {
        int st = 0;
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
        char msg[512];
        snprintf(msg, sizeof msg, "启动进程 无法执行 “%s”（错误号 %d）", cmd.u.s, eno);
        hy_error(msg);
    }
    hy_procs_[i].used = 1;
    hy_procs_[i].pid = pid;
    hy_procs_[i].reaped = 0;
    hy_procs_[i].code = 0;
    return hy_int(HY_PROC_BASE + i + 1);
}

static HyVal hy_proc_wait_fn(HyVal h) {
    HyProc *p = hy_proc_pick(h, "等待进程");
    return hy_int(hy_proc_code(p));
}

static HyVal hy_proc_signal_fn(HyVal h, HyVal name) {
    HyProc *p = hy_proc_pick(h, "发信号");
    hy_need_str(name, "发信号 的信号名");
    long long sig = hy_sig_by_name(name.u.s);
    if (sig < 0) {
        char msg[320];
        snprintf(msg, sizeof msg,
                 "发信号 不认识的信号 “%s”（可用：终止/杀死/中断/挂起/继续/用户一/用户二）",
                 name.u.s);
        hy_error(msg);
    }
    if (p->reaped || waitpid(p->pid, NULL, WNOHANG) == p->pid) {
        p->reaped = 1;
        char msg[200];
        long long code = p->code;
        snprintf(msg, sizeof msg, "发信号 进程已结束（退出码 %lld）", code);
        hy_error(msg);
    }
    if (kill(p->pid, (int)sig) != 0) {
        char msg[200];
        snprintf(msg, sizeof msg, "发信号 失败：%s", strerror(errno));
        hy_error(msg);
    }
    return hy_nil();
}

/* ---------- 终端按键（T126） ----------
 * 与解释器同口径：可打印字符原样、方向/翻页返回中文键名、控制键 “控制-X”、EOF 返回 空。
 * 只有 stdin 是终端时才切原始模式，退出时恢复；管道输入按字节直接读，测试不必用伪终端。 */
static int hy_key_raw_on_ = 0;
static struct termios hy_key_old_;

static void hy_key_restore(void) {
    if (hy_key_raw_on_) {
        tcsetattr(0, TCSADRAIN, &hy_key_old_);
        hy_key_raw_on_ = 0;
    }
}

static void hy_key_ensure(void) {
    if (hy_key_raw_on_ || !isatty(0)) return;
    struct termios t;
    if (tcgetattr(0, &t) != 0) return;
    hy_key_old_ = t;
    cfmakeraw(&t);
    if (tcsetattr(0, TCSANOW, &t) == 0) {
        hy_key_raw_on_ = 1;
        atexit(hy_key_restore);
    }
}

static int hy_key_byte(void) {
    unsigned char c;
    ssize_t r = read(0, &c, 1);
    if (r <= 0) return -1;
    return (int)c;
}

static HyVal hy_key_decode(int c);

static HyVal hy_key_fn(void) {
    hy_key_ensure();
    return hy_key_decode(hy_key_byte());
}

/* T972：读键等(毫秒) —— 最多等这么多毫秒，超时返回 空，不阻塞。
 * 实时 TUI 主循环靠它「没有键也要继续算下一帧」；毫秒 = 0 表示只探一次。
 * 上界 600000（10 分钟）与解释器同口径，越界报错而不是静默夹取。 */
static HyVal hy_key_wait_fn(HyVal ms) {
    long long wait = hy_need_int(ms, "读键等 的毫秒");
    if (wait < 0) {
        char msg[160];
        snprintf(msg, sizeof msg, "读键等 的毫秒 不能为负数，实际是 %lld", wait);
        hy_error(msg);
    }
    if (wait > 600000) {
        char msg[160];
        snprintf(msg, sizeof msg, "读键等 的毫秒 上限是 600000，实际是 %lld", wait);
        hy_error(msg);
    }
    hy_key_ensure();
    struct pollfd p;
    p.fd = 0; p.events = POLLIN; p.revents = 0;
    if (poll(&p, 1, (int)wait) <= 0) return hy_nil();
    return hy_key_decode(hy_key_byte());
}

static HyVal hy_key_decode(int c) {
    if (c < 0) return hy_nil();
    if (c == 27) {
        struct pollfd p;
        p.fd = 0; p.events = POLLIN; p.revents = 0;
        char seq[4];
        int n = 0;
        while (n < 4 && poll(&p, 1, 50) == 1) {
            int d = hy_key_byte();
            if (d < 0) break;
            seq[n++] = (char)d;
            if (d == 'A' || d == 'B' || d == 'C' || d == 'D' || d == 'H' || d == 'F' || d == '~') break;
        }
        if (n == 0) return hy_str("转义");
        if (seq[0] == '[' && n >= 2) {
            if (n == 2) {
                switch (seq[1]) {
                case 'A': return hy_str("向上");
                case 'B': return hy_str("向下");
                case 'C': return hy_str("向右");
                case 'D': return hy_str("向左");
                case 'H': return hy_str("行首");
                case 'F': return hy_str("行尾");
                }
            }
            if (seq[n - 1] == '~') {
                switch (seq[1]) {
                case '1': return hy_str("行首");
                case '2': return hy_str("插入");
                case '3': return hy_str("删除");
                case '4': return hy_str("行尾");
                case '5': return hy_str("上页");
                case '6': return hy_str("下页");
                case '7': return hy_str("行首");
                case '8': return hy_str("行尾");
                }
            }
        }
        return hy_str("转义");
    }
    if (c == 127) return hy_str("退格");
    if (c == 9) return hy_str("制表");
    if (c == 10 || c == 13) return hy_str("回车");
    if (c >= 1 && c <= 26) {
        char buf[16];
        snprintf(buf, sizeof buf, "控制-%c", 'A' + c - 1);
        return hy_str(buf);
    }
    if (c < 32) return hy_str("控制-?");
    char buf[5];
    int len = 1;
    buf[0] = (char)c;
    int need = (c >= 0xF0) ? 3 : (c >= 0xE0) ? 2 : (c >= 0xC0) ? 1 : 0;
    for (int i = 0; i < need; ++i) {
        int d = hy_key_byte();
        if (d < 0) break;
        buf[len++] = (char)d;
    }
    char *s = (char *)hy_alloc((size_t)len + 1);
    memcpy(s, buf, (size_t)len);
    s[len] = 0;
    return hy_str_own(s);
}

static HyVal hy_exit_fn(HyVal code) {   /* 直接退出进程，绕过 尝试/捕获（与解释器 _Exit 一致） */
    exit((int)hy_need_int(code, "退出 的代码"));
    return hy_nil();
}

/* ---------- TCP（T22a 内核 / T22b 原生） ----------
 * 句柄：字典 {"套接字": id}，真实 fd 存在固定表里，与解释器同构。
 * 只监听 127.0.0.1（回环），与解释器一致。 */
#define HY_NET_MAX 256
static int hy_net_fd_[HY_NET_MAX];
static long long hy_net_on_[HY_NET_MAX];
static long long hy_net_id_ = 1;

static HyVal hy_net_handle(long long id) {
    HyVal h = hy_dict();
    hy_dict_set(h, hy_str("套接字"), hy_int(id));
    return h;
}

static HyVal hy_net_add(int fd) {
    if (hy_net_id_ > HY_NET_MAX) {
        close(fd);
        hy_error("套接字数量超过上限 256");
    }
    long long id = hy_net_id_++;
    hy_net_fd_[id - 1] = fd;
    hy_net_on_[id - 1] = id;
    return hy_net_handle(id);
}

static int hy_net_fd(HyVal v, const char *what) {
    if (v.k != HY_DICT) hy_type_error(what, "套接字", v);
    HyVal k = hy_dict_get(v, hy_str("套接字"));
    if (k.k != HY_INT) hy_type_error(what, "套接字", v);
    long long id = k.u.i;
    if (id >= 1 && id <= HY_NET_MAX && hy_net_on_[id - 1] == id) return hy_net_fd_[id - 1];
    char msg[200];
    snprintf(msg, sizeof msg, "套接字句柄无效或已关闭：%lld", id);
    hy_error(msg);
    return -1;
}

static long long hy_net_port(HyVal v, const char *what) {
    long long port = hy_need_int(v, what);
    if (port < 0 || port > 65535) {
        char msg[200];
        snprintf(msg, sizeof msg, "端口必须在 0 到 65535 之间，实际是 %lld", port);
        hy_error(msg);
    }
    return port;
}

/* 严格 UTF-8 校验（与 CPython 的 decode("utf-8") 同口径：拒绝过长编码、代理区、越界、截断） */
static int hy_utf8_valid(const unsigned char *p, long long n) {
    long long i = 0;
    while (i < n) {
        unsigned char c = p[i];
        if (c < 0x80) { i += 1; continue; }
        int len; unsigned cp, min;
        if ((c & 0xE0) == 0xC0) { len = 2; cp = c & 0x1F; min = 0x80; }
        else if ((c & 0xF0) == 0xE0) { len = 3; cp = c & 0x0F; min = 0x800; }
        else if ((c & 0xF8) == 0xF0) { len = 4; cp = c & 0x07; min = 0x10000; }
        else return 0;
        if (i + len > n) return 0;
        for (int k = 1; k < len; ++k) {
            if ((p[i + k] & 0xC0) != 0x80) return 0;
            cp = (cp << 6) | (unsigned)(p[i + k] & 0x3F);
        }
        if (cp < min || cp > 0x10FFFF) return 0;
        if (cp >= 0xD800 && cp <= 0xDFFF) return 0;
        i += len;
    }
    return 1;
}

static HyVal hy_tcp_listen_fn(HyVal portv) {
    long long port = hy_net_port(portv, "TCP监听 的端口");
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    if (fd < 0 || setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one) != 0) {
        char msg[400];
        snprintf(msg, sizeof msg, "TCP 监听端口 %lld 失败：%s", port, strerror(errno));
        if (fd >= 0) close(fd);
        hy_error(msg);
    }
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = htons((unsigned short)port);
    if (bind(fd, (struct sockaddr *)&a, sizeof a) != 0 || listen(fd, 8) != 0) {
        char msg[400];
        snprintf(msg, sizeof msg, "TCP 监听端口 %lld 失败：%s", port, strerror(errno));
        close(fd);
        hy_error(msg);
    }
    return hy_net_add(fd);
}

static HyVal hy_tcp_connect_fn(HyVal hostv, HyVal portv) {
    const char *host = hy_need_str(hostv, "TCP连接 的主机");
    long long port = hy_net_port(portv, "TCP连接 的端口");
    /* 只用数字 IPv4（inet_pton）：getaddrinfo 在静态链接下会退回动态加载 NSS 库，
     * 那等于破坏“运行期零依赖”。域名解析留给解释器，分歧记在进度.md。 */
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)port);
    int fd = -1;
    char why[200] = "";
    if (inet_pton(AF_INET, host, &a.sin_addr) != 1) {
        snprintf(why, sizeof why, "主机名必须是数字 IPv4 地址（如 127.0.0.1），原生版不做域名解析");
    } else {
        fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0) {
            snprintf(why, sizeof why, "%s", strerror(errno));
        } else {
            struct timeval tv;
            tv.tv_sec = 5; tv.tv_usec = 0;
            setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
            if (connect(fd, (struct sockaddr *)&a, sizeof a) != 0) {
                snprintf(why, sizeof why, "%s", strerror(errno));
                close(fd);
                fd = -1;
            }
        }
    }
    if (fd < 0) {
        char msg[600];
        snprintf(msg, sizeof msg, "TCP 连接 “%s:%lld” 失败：%s", host, port, why);
        hy_error(msg);
    }
    struct timeval zero;
    zero.tv_sec = 0; zero.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &zero, sizeof zero);
    return hy_net_add(fd);
}

static HyVal hy_tcp_accept_fn(HyVal hv) {
    int fd = hy_net_fd(hv, "TCP接受 的套接字");
    int c = accept(fd, NULL, NULL);
    if (c < 0) {
        char msg[300];
        snprintf(msg, sizeof msg, "TCP 接受失败：%s", strerror(errno));
        hy_error(msg);
    }
    return hy_net_add(c);
}

static HyVal hy_tcp_send_fn(HyVal hv, HyVal textv) {
    int fd = hy_net_fd(hv, "TCP发送 的套接字");
    const char *s = hy_need_str(textv, "TCP发送 的文本");
    size_t len = strlen(s), off = 0;
    while (off < len) {
        ssize_t n = send(fd, s + off, len - off, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            char msg[300];
            snprintf(msg, sizeof msg, "TCP 发送失败：%s", strerror(errno));
            hy_error(msg);
        }
        off += (size_t)n;
    }
    return hy_int((long long)len);
}

static HyVal hy_tcp_recv_fn(HyVal hv, HyVal nv) {
    int fd = hy_net_fd(hv, "TCP接收 的套接字");
    long long n = hy_need_int(nv, "TCP接收 的字节数");
    if (n <= 0) {
        char msg[200];
        snprintf(msg, sizeof msg, "TCP接收 的字节数必须大于 0，实际是 %lld", n);
        hy_error(msg);
    }
    char *buf = (char *)malloc((size_t)n + 1);
    if (!buf) hy_error("内存不足");
    ssize_t got;
    do { got = recv(fd, buf, (size_t)n, 0); } while (got < 0 && errno == EINTR);
    if (got < 0) {
        char msg[300];
        snprintf(msg, sizeof msg, "TCP 接收失败：%s", strerror(errno));
        free(buf);
        hy_error(msg);
    }
    buf[got] = 0;
    if (got == 0) { free(buf); return hy_str(""); }
    if (!hy_utf8_valid((const unsigned char *)buf, (long long)got)) {
        free(buf);
        hy_error("TCP 接收到的数据不是 UTF-8 文本");
    }
    return hy_str_own(buf);
}

static HyVal hy_tcp_recv_bytes_fn(HyVal hv, HyVal nv) {
    int fd = hy_net_fd(hv, "TCP接收字节 的套接字");
    long long n = hy_need_int(nv, "TCP接收字节 的字节数");
    if (n <= 0) {
        char msg[160];
        snprintf(msg, sizeof msg, "TCP接收字节 的字节数必须大于 0，实际是 %lld", n);
        hy_error(msg);
    }
    unsigned char *buf = (unsigned char *)hy_alloc((size_t)n);
    long long got = (long long)recv(fd, buf, (size_t)n, 0);
    if (got < 0) {
        char msg[300];
        snprintf(msg, sizeof msg, "TCP 接收失败：%s", strerror(errno));
        free(buf);
        hy_error(msg);
    }
    HyVal out = hy_list();
    for (long long i = 0; i < got; ++i) hy_list_push(out, hy_int((long long)buf[i]));
    free(buf);
    return out;
}

static HyVal hy_tcp_close_fn(HyVal hv) {
    int fd = hy_net_fd(hv, "TCP关闭 的套接字");
    HyVal k = hy_dict_get(hv, hy_str("套接字"));
    long long id = k.u.i;
    close(fd);
    hy_net_on_[id - 1] = 0;
    return hy_nil();
}

static HyVal hy_tcp_port_fn(HyVal hv) {
    int fd = hy_net_fd(hv, "TCP端口 的套接字");
    struct sockaddr_in a;
    socklen_t l = sizeof a;
    if (getsockname(fd, (struct sockaddr *)&a, &l) != 0) {
        char msg[300];
        snprintf(msg, sizeof msg, "TCP 端口读取失败：%s", strerror(errno));
        hy_error(msg);
    }
    return hy_int((long long)ntohs(a.sin_port));
}

/* ---------- 字节与码点（T22d） ---------- */
/* 码点 -> UTF-8，返回写入字节数（1..4），不写结尾 0 */
static long long hy_utf8_encode(unsigned cp, unsigned char *out) {
    if (cp < 0x80) { out[0] = (unsigned char)cp; return 1; }
    if (cp < 0x800) {
        out[0] = (unsigned char)(0xC0 | (cp >> 6));
        out[1] = (unsigned char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (unsigned char)(0xE0 | (cp >> 12));
        out[1] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (unsigned char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (unsigned char)(0xF0 | (cp >> 18));
    out[1] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (unsigned char)(0x80 | (cp & 0x3F));
    return 4;
}

static HyVal hy_bytes_len_fn(HyVal v) {
    const char *s = hy_need_str(v, "字节长度");
    return hy_int((long long)strlen(s));
}

static HyVal hy_bytes_fn(HyVal v) {
    const char *s = hy_need_str(v, "字节");
    long long n = (long long)strlen(s);
    HyVal out = hy_list();
    for (long long i = 0; i < n; ++i) hy_list_push(out, hy_int((long long)(unsigned char)s[i]));
    return out;
}

static HyVal hy_bytes_text_fn(HyVal v) {
    if (v.k != HY_LIST) hy_type_error("字节文本", "列表", v);
    long long n = v.u.l->len;
    unsigned char *buf = (unsigned char *)hy_alloc((size_t)n + 1);
    for (long long i = 0; i < n; ++i) {
        HyVal x = v.u.l->items[i];
        char msg[300];
        if (x.k != HY_INT) {
            snprintf(msg, sizeof msg, "字节文本 的字节列表第 %lld 项需要整数，实际是 %s", i, hy_type_name(x));
            free(buf);
            hy_error(msg);
        }
        if (x.u.i < 0 || x.u.i > 255) {
            snprintf(msg, sizeof msg, "字节文本 的字节必须在 0 到 255 之间，实际是 %lld", x.u.i);
            free(buf);
            hy_error(msg);
        }
        if (x.u.i == 0) {
            free(buf);
            hy_error("字节文本 不接受 0 字节（汉言文本不能承载内嵌 NUL）");
        }
        buf[i] = (unsigned char)x.u.i;
    }
    buf[n] = 0;
    if (!hy_utf8_valid(buf, n)) {
        free(buf);
        hy_error("字节文本 的字节列表不是合法的 UTF-8 序列");
    }
    return hy_str_own((char *)buf);
}

static HyVal hy_codepoint_fn(HyVal tv, HyVal iv) {
    const char *s = hy_need_str(tv, "码点");
    long long raw = hy_need_int(iv, "码点 的序号");
    long long n = hy_cp_count(s);
    long long i = raw;
    if (i < 0) i += n;
    if (i < 0 || i >= n) {
        char msg[300];
        snprintf(msg, sizeof msg, "码点 的序号 %lld 超出范围（长度 %lld）", raw, n);
        hy_error(msg);
    }
    const unsigned char *p = (const unsigned char *)s;
    const unsigned char *next = p;
    for (long long k = 0; k < i; ++k) { hy_utf8_val(p, &next); p = next; }
    return hy_int((long long)hy_utf8_val(p, &next));
}

static HyVal hy_char_fn(HyVal v) {
    long long cp = hy_need_int(v, "字符 的码点");
    char msg[300];
    if (cp < 0 || cp > 1114111 || (cp >= 55296 && cp <= 57343)) {
        snprintf(msg, sizeof msg,
                 "字符 的码点必须在 0 到 1114111 之间，且不能落在代理区 55296 到 57343，实际是 %lld", cp);
        hy_error(msg);
    }
    if (cp == 0) hy_error("字符 的码点 0 会产生 NUL，汉言文本不能承载实体内嵌 NUL");
    unsigned char b[5];
    long long n = hy_utf8_encode((unsigned)cp, b);
    b[n] = 0;
    char *out = (char *)hy_alloc((size_t)n + 1);
    memcpy(out, b, (size_t)n + 1);
    return hy_str_own(out);
}

/* ---------- T399：Punycode（RFC 3492 §6） ---------- */
/* Bootstring 参数：base 36、tmin 1、tmax 26、skew 38、damp 700、初始 bias 72、
   初始 n 128、分隔符 '-'。输出不带 ACE 前缀 xn--。解码时 RFC 6.2 的 i 跨轮携带
   （不是每组清零），这是与「每组独立 delta」写法唯一的分歧点。 */
static const char HY_PUNY_DIGITS[] = "abcdefghijklmnopqrstuvwxyz0123456789";

static long long hy_puny_adapt(long long delta, long long numpoints, int first) {
    delta = first ? delta / 700 : delta / 2;
    delta += delta / numpoints;
    long long k = 0;
    while (delta > 455) { delta /= 35; k += 36; }
    return k + (36 * delta) / (delta + 38);
}

static int hy_puny_pos(char ch) {
    for (int k = 0; k < 36; ++k) if (HY_PUNY_DIGITS[k] == ch) return k;
    return -1;
}

static HyVal hy_punycode_encode(HyVal v) {
    const char *s = hy_need_str(v, "PUNYCODE 的 文本");
    long long n = hy_cp_count(s);
    long long *cps = (long long *)malloc(sizeof(long long) * (size_t)(n + 1));
    if (!cps) hy_error("PUNYCODE 编码 缓冲区超出内存");
    const unsigned char *p = (const unsigned char *)s, *next = p;
    for (long long i = 0; i < n; ++i) { cps[i] = (long long)hy_utf8_val(p, &next); p = next; }
    size_t cap = (size_t)n * 8 + 32, g = 0;
    char *out = (char *)malloc(cap + 1);
    if (!out) { free(cps); hy_error("PUNYCODE 编码 缓冲区超出内存"); }
    long long b = 0;
    for (long long i = 0; i < n; ++i) if (cps[i] < 128) { out[g++] = (char)cps[i]; b++; }
    if (b > 0) out[g++] = '-';
    long long h = b, delta = 0, en = 128, bias = 72;
    while (h < n) {
        long long m = 0x7FFFFFFFFFFFFFFFLL;
        for (long long i = 0; i < n; ++i) if (cps[i] >= en && cps[i] < m) m = cps[i];
        delta += (m - en) * (h + 1);
        if (delta > 0x7FFFFFFFLL) { free(cps); free(out); hy_error("PUNYCODE 的 文本 过长，编码增量溢出"); }
        en = m;
        for (long long i = 0; i < n; ++i) {
            if (cps[i] < en) {
                delta += 1;
                if (delta > 0x7FFFFFFFLL) { free(cps); free(out); hy_error("PUNYCODE 的 文本 过长，编码增量溢出"); }
            } else if (cps[i] == en) {
                long long q = delta, k = 36;
                for (;;) {
                    long long t = k <= bias ? 1 : (k >= bias + 26 ? 26 : k - bias);
                    if (q < t) break;
                    out[g++] = HY_PUNY_DIGITS[t + (q - t) % (36 - t)];
                    q = (q - t) / (36 - t);
                    k += 36;
                }
                out[g++] = HY_PUNY_DIGITS[q];
                bias = hy_puny_adapt(delta, h + 1, h == b);
                delta = 0;
                h += 1;
            }
        }
        delta += 1;
        en += 1;
    }
    out[g] = 0;
    HyVal r = hy_str(out);
    free(out);
    free(cps);
    return r;
}

static HyVal hy_punycode_decode(HyVal v) {
    const char *s = hy_need_str(v, "PUNYCODE解码 的 文本");
    long long len = (long long)strlen(s);
    char msg[300];
    {
        const unsigned char *p = (const unsigned char *)s, *next = p;
        long long 字位 = 0;
        while (*p) {
            unsigned cp = hy_utf8_val(p, &next);
            if (cp >= 128) {
                snprintf(msg, sizeof msg, "PUNYCODE解码 的 文本 第 %lld 位出现非 ASCII 字符", 字位);
                hy_error(msg);
            }
            p = next;
            字位 += 1;
        }
    }
    long long delim = -1;
    for (long long k = 0; k < len; ++k) if (s[k] == '-') delim = k;
    long long outn = delim >= 0 ? delim : 0;
    long long cap = len + 2;
    long long *out = (long long *)malloc(sizeof(long long) * (size_t)cap);
    if (!out) hy_error("PUNYCODE 解码 缓冲区超出内存");
    for (long long k = 0; k < outn; ++k) out[k] = (unsigned char)s[k];
    long long i = delim >= 0 ? delim + 1 : 0;
    long long en = 128, bias = 72, 位 = 0;
    while (i < len) {
        long long start = 位, 起点 = i, w = 1, k = 36, d;
        for (;;) {
            if (i >= len) {
                snprintf(msg, sizeof msg, "PUNYCODE解码 的 文本 第 %lld 位起的变长整数不完整", 起点);
                free(out);
                hy_error(msg);
            }
            char raw = s[i];
            if (raw >= 'A' && raw <= 'Z') raw = (char)(raw + 32);
            d = hy_puny_pos(raw);
            if (d < 0) {
                snprintf(msg, sizeof msg, "PUNYCODE解码 的 文本 第 %lld 位出现非法字符 “%c”", i, s[i]);
                free(out);
                hy_error(msg);
            }
            i += 1;
            if (位 > 0x7FFFFFFFLL - d * w) {
                snprintf(msg, sizeof msg, "PUNYCODE解码 的 文本 第 %lld 位起的变长整数溢出", 起点);
                free(out);
                hy_error(msg);
            }
            位 += d * w;
            long long t = k <= bias ? 1 : (k >= bias + 26 ? 26 : k - bias);
            if (d < t) break;
            w *= 36 - t;
            k += 36;
        }
        long long cnt = outn + 1;
        bias = hy_puny_adapt(位 - start, cnt, start == 0);
        en += 位 / cnt;
        位 = 位 % cnt;
        if (en > 1114111) {
            free(out);
            hy_error("PUNYCODE解码 的 文本 解码得到的码点超出 Unicode 范围");
        }
        if (en >= 55296 && en <= 57343) {
            free(out);
            hy_error("PUNYCODE解码 的 文本 解码得到的码点在代理区");
        }
        memmove(out + 位 + 1, out + 位, sizeof(long long) * (size_t)(outn - 位));
        out[位] = en;
        outn += 1;
        位 += 1;
    }
    char *buf = (char *)malloc((size_t)outn * 4 + 1);
    if (!buf) { free(out); hy_error("PUNYCODE 解码 缓冲区超出内存"); }
    size_t gl = 0;
    for (long long k = 0; k < outn; ++k) {
        unsigned char b[5];
        long long bn = hy_utf8_encode((unsigned)out[k], b);
        for (long long j = 0; j < bn; ++j) buf[gl++] = (char)b[j];
    }
    buf[gl] = 0;
    HyVal r = hy_str(buf);
    free(buf);
    free(out);
    return r;
}

static HyVal hy_punycode(HyVal v) { return hy_punycode_encode(v); }
static HyVal hy_punycode_decode_fn(HyVal v) { return hy_punycode_decode(v); }

/* T403：校验和。CRC-32 = ISO-HDLC/ITU-T V.42（反射多项式 0xEDB88320，初值 0xFFFFFFFF，
   末尾异或 0xFFFFFFFF，与 zlib/PKZIP 一致）；ADLER-32 = RFC 1950 §8.2。
   输入按 UTF-8 字节计，返回无符号 32 位整数的十进制值。 */
static HyVal hy_crc32_fn(HyVal v) {
    const char *s = hy_need_str(v, "CRC32 的 文本");
    unsigned long crc = 0xFFFFFFFFUL;
    for (size_t i = 0; s[i] != 0; ++i) {
        crc ^= (unsigned long)(unsigned char)s[i];
        for (int k = 0; k < 8; ++k)
            crc = (crc >> 1) ^ ((crc & 1UL) != 0 ? 0xEDB88320UL : 0UL);
    }
    crc ^= 0xFFFFFFFFUL;
    return hy_int((long long)crc);
}

static HyVal hy_adler32_fn(HyVal v) {
    const char *s = hy_need_str(v, "ADLER32 的 文本");
    unsigned long a = 1UL, b = 0UL;
    for (size_t i = 0; s[i] != 0; ++i) {
        a = (a + (unsigned long)(unsigned char)s[i]) % 65521UL;
        b = (b + a) % 65521UL;
    }
    return hy_int((long long)((b << 16) | a));
}

/* T458：CRC-32 家族补齐。非反射变体（CRC-32/MPEG-2、BZIP2、POSIX、XFER）与
   JAMCRC（反射、初值全 1、末端不异或）；"123456789" 的标准校验值依次是
   0x0376E6E7、0xFC891918、0x765E7680、0xBD0BE338（XFER 的 poly 是 0xAF，别写成 0x04C11DB7）、
   JAMCRC 0x340BC6D9。输入按 UTF-8 字节计，返回无符号 32 位整数。 */
static unsigned long hy_crc32_impl(const char *s, unsigned long poly, unsigned long init,
                                   int refl, unsigned long xorout) {
    unsigned long crc = init & 0xFFFFFFFFUL;
    if (refl) {
        unsigned long rp = 0UL, p = poly;
        for (int k = 0; k < 32; ++k) { rp = (rp << 1) | (p & 1UL); p >>= 1; }
        for (size_t i = 0; s[i] != 0; ++i) {
            crc ^= (unsigned long)(unsigned char)s[i];
            for (int k = 0; k < 8; ++k)
                crc = (crc >> 1) ^ ((crc & 1UL) != 0UL ? rp : 0UL);
        }
    } else {
        for (size_t i = 0; s[i] != 0; ++i) {
            crc ^= (unsigned long)(unsigned char)s[i] << 24;
            for (int k = 0; k < 8; ++k)
                crc = ((crc << 1) & 0xFFFFFFFFUL)
                      ^ ((crc & 0x80000000UL) != 0UL ? poly : 0UL);
        }
    }
    return (crc ^ xorout) & 0xFFFFFFFFUL;
}

static HyVal hy_crc32_mpeg2_fn(HyVal v) {
    return hy_int((long long)hy_crc32_impl(hy_need_str(v, "CRC32_MPEG2 的 文本"), 0x04C11DB7UL, 0xFFFFFFFFUL, 0, 0x00000000UL));
}

static HyVal hy_crc32_bzip2_fn(HyVal v) {
    return hy_int((long long)hy_crc32_impl(hy_need_str(v, "CRC32_BZIP2 的 文本"), 0x04C11DB7UL, 0xFFFFFFFFUL, 0, 0xFFFFFFFFUL));
}

static HyVal hy_crc32_posix_fn(HyVal v) {
    return hy_int((long long)hy_crc32_impl(hy_need_str(v, "CRC32_POSIX 的 文本"), 0x04C11DB7UL, 0x00000000UL, 0, 0xFFFFFFFFUL));
}

static HyVal hy_crc32_xfer_fn(HyVal v) {
    return hy_int((long long)hy_crc32_impl(hy_need_str(v, "CRC32_XFER 的 文本"), 0x000000AFUL, 0x00000000UL, 0, 0x00000000UL));
}

static HyVal hy_jamcrc_fn(HyVal v) {
    return hy_int((long long)hy_crc32_impl(hy_need_str(v, "JAMCRC 的 文本"), 0x04C11DB7UL, 0xFFFFFFFFUL, 1, 0x00000000UL));
}

/* T446：CRC-64。CRC64 = CRC-64/ECMA-182（poly 0x42F0E1EBA9EA3693、初值 0、
   输入输出都不反射、末尾不异或）；CRC64_XZ = .xz 容器用的反射式（同多项式的
   反射值 0xC96C5795D7870F42、初值全 1、输入输出都反射、末尾异或全 1）。
   输入按 UTF-8 字节计。结果按有符号 64 位整数的位型给出（≥ 2^63 用负数），
   与解释器 _b_CRC64 / _b_CRC64_XZ 的返回口径完全一致。 */
static HyVal hy_i64_bits(unsigned long long x) {
    if (x <= 0x7FFFFFFFFFFFFFFFULL) return hy_int((long long)x);
    return hy_int(-(long long)(~x) - 1);
}

/* T462：CRC-64 家族补齐（在 T446 的 ECMA-182 / XZ 之上加 WE / GO-ISO / MS / REDIS）。
   hy_crc64_impl 接 (文本, 多项式, 初值, 是否反射, 末异或值)，反射分支现场把 64 位多项式
   按位反转；CRC64_WE 与 CRC64_XZ 多项式相同、反射方向相反，别写反。 */
static unsigned long long hy_crc64_rev(unsigned long long p) {
    unsigned long long r = 0ULL;
    for (int k = 0; k < 64; ++k) { r = (r << 1) | (p & 1ULL); p >>= 1; }
    return r;
}

static unsigned long long hy_crc64_impl(const char *s, unsigned long long poly,
                                        unsigned long long init, int refl,
                                        unsigned long long xorout) {
    unsigned long long crc = init;
    unsigned long long rp = refl ? hy_crc64_rev(poly) : poly;
    if (refl) {
        for (size_t i = 0; s[i] != 0; ++i) {
            crc ^= (unsigned long long)(unsigned char)s[i];
            for (int k = 0; k < 8; ++k)
                crc = (crc >> 1) ^ ((crc & 1ULL) != 0ULL ? rp : 0ULL);
        }
    } else {
        for (size_t i = 0; s[i] != 0; ++i) {
            crc ^= (unsigned long long)(unsigned char)s[i] << 56;
            for (int k = 0; k < 8; ++k)
                crc = (crc << 1) ^ ((crc & 0x8000000000000000ULL) != 0ULL ? poly : 0ULL);
        }
    }
    return crc ^ xorout;
}

static HyVal hy_crc64_fn(HyVal v) {
    const char *s = hy_need_str(v, "CRC64 的 文本");
    return hy_i64_bits(hy_crc64_impl(s, 0x42F0E1EBA9EA3693ULL, 0ULL, 0, 0ULL));
}

static HyVal hy_crc64_xz_fn(HyVal v) {
    const char *s = hy_need_str(v, "CRC64_XZ 的 文本");
    return hy_i64_bits(hy_crc64_impl(s, 0x42F0E1EBA9EA3693ULL,
                                     0xFFFFFFFFFFFFFFFFULL, 1, 0xFFFFFFFFFFFFFFFFULL));
}

static HyVal hy_crc64_we_fn(HyVal v) {
    const char *s = hy_need_str(v, "CRC64_WE 的 文本");
    return hy_i64_bits(hy_crc64_impl(s, 0x42F0E1EBA9EA3693ULL,
                                     0xFFFFFFFFFFFFFFFFULL, 0, 0xFFFFFFFFFFFFFFFFULL));
}

static HyVal hy_crc64_go_iso_fn(HyVal v) {
    const char *s = hy_need_str(v, "CRC64_GO_ISO 的 文本");
    return hy_i64_bits(hy_crc64_impl(s, 0x000000000000001BULL,
                                     0xFFFFFFFFFFFFFFFFULL, 1, 0xFFFFFFFFFFFFFFFFULL));
}

static HyVal hy_crc64_ms_fn(HyVal v) {
    const char *s = hy_need_str(v, "CRC64_MS 的 文本");
    return hy_i64_bits(hy_crc64_impl(s, 0x259C84CBA6426349ULL,
                                     0xFFFFFFFFFFFFFFFFULL, 1, 0ULL));
}

static HyVal hy_crc64_redis_fn(HyVal v) {
    const char *s = hy_need_str(v, "CRC64_REDIS 的 文本");
    return hy_i64_bits(hy_crc64_impl(s, 0xAD93D23594C935A9ULL, 0ULL, 1, 0ULL));
}

/* T450：CRC-16 家族。参数依次为 多项式 / 初值 / 是否反射（输入与输出成对反射）/ 末异或值；
   "123456789" 的标准校验值 0xBB3D / 0x29B1 / 0x31C3 / 0x4B37 / 0xB4C8 / 0x2189 / 0xEA82 / 0xD0DB
   与 CRC RevEng 参数化 CRC 目录一致。输入按 UTF-8 字节计，返回值恒在 0..65535。 */
static unsigned hy_crc16_impl(const char *s, unsigned poly, unsigned init, int refin, unsigned xorout) {
    unsigned crc = init;
    if (refin) {
        unsigned rp = 0, p = poly;
        for (int k = 0; k < 16; ++k) { rp = (rp << 1) | (p & 1u); p >>= 1; }
        for (size_t i = 0; s[i] != 0; ++i) {
            crc ^= (unsigned)(unsigned char)s[i];
            for (int k = 0; k < 8; ++k)
                crc = (crc >> 1) ^ ((crc & 1u) != 0u ? rp : 0u);
        }
    } else {
        for (size_t i = 0; s[i] != 0; ++i) {
            crc ^= (unsigned)(unsigned char)s[i] << 8;
            for (int k = 0; k < 8; ++k)
                crc = ((crc << 1) ^ ((crc & 0x8000u) != 0u ? poly : 0u)) & 0xFFFFu;
        }
    }
    return (crc ^ xorout) & 0xFFFFu;
}

static HyVal hy_crc16_fn(HyVal v) {
    return hy_int((long long)hy_crc16_impl(hy_need_str(v, "CRC16 的 文本"), 0x8005u, 0x0000u, 1, 0x0000u));
}

static HyVal hy_crc16_ccitt_fn(HyVal v) {
    return hy_int((long long)hy_crc16_impl(hy_need_str(v, "CRC16_CCITT 的 文本"), 0x1021u, 0xFFFFu, 0, 0x0000u));
}

static HyVal hy_crc16_xmodem_fn(HyVal v) {
    return hy_int((long long)hy_crc16_impl(hy_need_str(v, "CRC16_XMODEM 的 文本"), 0x1021u, 0x0000u, 0, 0x0000u));
}

static HyVal hy_crc16_modbus_fn(HyVal v) {
    return hy_int((long long)hy_crc16_impl(hy_need_str(v, "CRC16_MODBUS 的 文本"), 0x8005u, 0xFFFFu, 1, 0x0000u));
}

static HyVal hy_crc16_usb_fn(HyVal v) {
    return hy_int((long long)hy_crc16_impl(hy_need_str(v, "CRC16_USB 的 文本"), 0x8005u, 0xFFFFu, 1, 0xFFFFu));
}

static HyVal hy_crc16_kermit_fn(HyVal v) {
    return hy_int((long long)hy_crc16_impl(hy_need_str(v, "CRC16_KERMIT 的 文本"), 0x1021u, 0x0000u, 1, 0x0000u));
}

static HyVal hy_crc16_dnp_fn(HyVal v) {
    return hy_int((long long)hy_crc16_impl(hy_need_str(v, "CRC16_DNP 的 文本"), 0x3D65u, 0x0000u, 1, 0xFFFFu));
}

static HyVal hy_crc16_t10dif_fn(HyVal v) {
    return hy_int((long long)hy_crc16_impl(hy_need_str(v, "CRC16_T10DIF 的 文本"), 0x8BB7u, 0x0000u, 0, 0x0000u));
}

/* T468：CRC-8 家族（CRC RevEng 参数化 CRC 目录）。8 位宽，非反射式按 0x80 判溢出，
   反射式把多项式按位反转后走右移分支。输入按 UTF-8 字节计，返回值恒在 0..255。 */
static unsigned hy_crc8_impl(const char *s, unsigned poly, unsigned init, int refle, unsigned xorout) {
    unsigned crc = init;
    if (refle) {
        unsigned rp = 0, p = poly;
        for (int i = 0; i < 8; ++i) { rp = (rp << 1) | (p & 1u); p >>= 1; }
        for (const unsigned char *q = (const unsigned char *)s; *q; ++q) {
            crc ^= (unsigned)*q;
            for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (rp * (crc & 1u));
        }
    } else {
        for (const unsigned char *q = (const unsigned char *)s; *q; ++q) {
            crc ^= (unsigned)*q;
            for (int k = 0; k < 8; ++k) crc = ((crc << 1) ^ (poly * ((crc & 0x80u) ? 1u : 0u))) & 0xFFu;
        }
    }
    return crc ^ xorout;
}
static HyVal hy_crc8_fn(HyVal v) {
    return hy_int((long long)hy_crc8_impl(hy_need_str(v, "CRC8 的 文本"), 0x07u, 0x00u, 0, 0x00u));
}

static HyVal hy_crc8_maxim_dow_fn(HyVal v) {
    return hy_int((long long)hy_crc8_impl(hy_need_str(v, "CRC8_MAXIM_DOW 的 文本"), 0x31u, 0x00u, 1, 0x00u));
}

static HyVal hy_crc8_sae_j1850_fn(HyVal v) {
    return hy_int((long long)hy_crc8_impl(hy_need_str(v, "CRC8_SAE_J1850 的 文本"), 0x1Du, 0xFFu, 0, 0xFFu));
}

static HyVal hy_crc8_autosar_fn(HyVal v) {
    return hy_int((long long)hy_crc8_impl(hy_need_str(v, "CRC8_AUTOSAR 的 文本"), 0x2Fu, 0xFFu, 0, 0xFFu));
}

static HyVal hy_crc8_hitag_fn(HyVal v) {
    return hy_int((long long)hy_crc8_impl(hy_need_str(v, "CRC8_HITAG 的 文本"), 0x1Du, 0xFFu, 0, 0x00u));
}

static HyVal hy_crc8_gsm_a_fn(HyVal v) {
    return hy_int((long long)hy_crc8_impl(hy_need_str(v, "CRC8_GSM_A 的 文本"), 0x1Du, 0x00u, 0, 0x00u));
}

static HyVal hy_crc8_gsm_b_fn(HyVal v) {
    return hy_int((long long)hy_crc8_impl(hy_need_str(v, "CRC8_GSM_B 的 文本"), 0x49u, 0x00u, 0, 0xFFu));
}

static HyVal hy_crc8_i432_1_fn(HyVal v) {
    return hy_int((long long)hy_crc8_impl(hy_need_str(v, "CRC8_I432_1 的 文本"), 0x07u, 0x00u, 0, 0x55u));
}

static HyVal hy_crc8_lte_fn(HyVal v) {
    return hy_int((long long)hy_crc8_impl(hy_need_str(v, "CRC8_LTE 的 文本"), 0x9Bu, 0x00u, 0, 0x00u));
}

static HyVal hy_crc8_darc_fn(HyVal v) {
    return hy_int((long long)hy_crc8_impl(hy_need_str(v, "CRC8_DARC 的 文本"), 0x39u, 0x00u, 1, 0x00u));
}

static HyVal hy_crc8_dvb_s2_fn(HyVal v) {
    return hy_int((long long)hy_crc8_impl(hy_need_str(v, "CRC8_DVB_S2 的 文本"), 0xD5u, 0x00u, 0, 0x00u));
}

static HyVal hy_crc8_rohc_fn(HyVal v) {
    return hy_int((long long)hy_crc8_impl(hy_need_str(v, "CRC8_ROHC 的 文本"), 0x07u, 0xFFu, 1, 0x00u));
}

/* T477：CRC-24 家族（宽度 24 的 8 个变体，参数取 CRC RevEng 参数化 CRC 目录，check = 对 "123456789"）。
   反射支（本族仅 CRC-24/BLE，refin=refout=true）按“反射初值 + 反射多项式 + LSB 逐位”口径，
   寄存器里已是反射后的结果，故不再做整体反射；若多做一次会得 0xEA19CB 而非 0xC25A56。
   返回值恒在 0..16777215。 */
static unsigned hy_crc24_reflect(unsigned x) {
    unsigned r = 0;
    for (int i = 0; i < 24; ++i) { r = (r << 1) | (x & 1u); x >>= 1; }
    return r & 0xFFFFFFu;
}

static unsigned hy_crc24_impl(const char *s, unsigned poly, unsigned init, int refin, unsigned xorout) {
    unsigned crc;
    if (refin) {
        unsigned rp = hy_crc24_reflect(poly);
        crc = hy_crc24_reflect(init);
        for (size_t i = 0; s[i] != 0; ++i) {
            crc ^= (unsigned)(unsigned char)s[i];
            for (int k = 0; k < 8; ++k)
                crc = (crc >> 1) ^ ((crc & 1u) != 0u ? rp : 0u);
        }
    } else {
        crc = init & 0xFFFFFFu;
        for (size_t i = 0; s[i] != 0; ++i) {
            crc ^= ((unsigned)(unsigned char)s[i]) << 16;
            for (int k = 0; k < 8; ++k)
                crc = ((crc << 1) ^ ((crc & 0x800000u) != 0u ? poly : 0u)) & 0xFFFFFFu;
        }
    }
    return (crc ^ xorout) & 0xFFFFFFu;
}

static HyVal hy_crc24_ble_fn(HyVal v) {
    return hy_int((long long)hy_crc24_impl(hy_need_str(v, "CRC24_BLE"), 0x00065Bu, 0x555555u, 1, 0x000000u));
}

static HyVal hy_crc24_flexray_a_fn(HyVal v) {
    return hy_int((long long)hy_crc24_impl(hy_need_str(v, "CRC24_FLEXRAY_A"), 0x5D6DCBu, 0xFEDCBAu, 0, 0x000000u));
}

static HyVal hy_crc24_flexray_b_fn(HyVal v) {
    return hy_int((long long)hy_crc24_impl(hy_need_str(v, "CRC24_FLEXRAY_B"), 0x5D6DCBu, 0xABCDEFu, 0, 0x000000u));
}

static HyVal hy_crc24_interlaken_fn(HyVal v) {
    return hy_int((long long)hy_crc24_impl(hy_need_str(v, "CRC24_INTERLAKEN"), 0x328B63u, 0xFFFFFFu, 0, 0xFFFFFFu));
}

static HyVal hy_crc24_lte_a_fn(HyVal v) {
    return hy_int((long long)hy_crc24_impl(hy_need_str(v, "CRC24_LTE_A"), 0x864CFBu, 0x000000u, 0, 0x000000u));
}

static HyVal hy_crc24_lte_b_fn(HyVal v) {
    return hy_int((long long)hy_crc24_impl(hy_need_str(v, "CRC24_LTE_B"), 0x800063u, 0x000000u, 0, 0x000000u));
}

static HyVal hy_crc24_openpgp_fn(HyVal v) {
    return hy_int((long long)hy_crc24_impl(hy_need_str(v, "CRC24_OPENPGP"), 0x864CFBu, 0xB704CEu, 0, 0x000000u));
}

static HyVal hy_crc24_os_9_fn(HyVal v) {
    return hy_int((long long)hy_crc24_impl(hy_need_str(v, "CRC24_OS_9"), 0x800063u, 0xFFFFFFu, 0, 0xFFFFFFu));
}

/* T454：FNV 家族（FNV-1 / FNV-1a，32 位与 64 位）。依据 FNV 参考实现（Landon Curt Noll）：
   32 位 初值 0x811C9DC5、质数 0x01000193、按 2^32 取模；64 位 初值 0xCBF29CE484222325、
   质数 0x100000001B3、按 2^64 取模（用 unsigned long long 自然溢出）。FNV-1 先乘后异或，
   FNV-1a 先异或后乘；输入按 UTF-8 字节计。64 位返回值与 CRC64 同口径：>= 2^63 呈负数。 */
static unsigned long long hy_fnv_impl(const char *s, unsigned long long h,
                                      unsigned long long p, unsigned long long mask, int xfirst) {
    for (size_t i = 0; s[i] != 0; ++i) {
        unsigned long long b = (unsigned long long)(unsigned char)s[i];
        if (xfirst) {
            h ^= b;
            h = (h * p) & mask;
        } else {
            h = (h * p) & mask;
            h ^= b;
        }
    }
    return h;
}

static HyVal hy_fnv1_32_fn(HyVal v) {
    return hy_int((long long)hy_fnv_impl(hy_need_str(v, "FNV1_32 的 文本"),
                                         2166136261ULL, 16777619ULL, 0xFFFFFFFFULL, 0));
}

/* T523：经典字符串哈希四连。都按 UTF-8 字节计、32 位无符号环绕，返回 0..4294967295；
   DJB2 用 5381 与乘 33 加（Bernstein 原版），SDBM 用 c + h*65599，
   ELF 用「高 4 位右移 24 位回灌再清零高 4 位」，Jenkins 用 one-at-a-time。
   "abc" 的 DJB2 值为公开锚点 0x0B885C8B（193485963）。 */
static HyVal hy_djb2_fn(HyVal v) {
    const char *s = hy_need_str(v, "DJB2 的 文本");
    unsigned long h = 5381UL;
    for (size_t i = 0; s[i] != 0; ++i)
        h = ((h * 33UL) + (unsigned long)(unsigned char)s[i]) & 0xFFFFFFFFUL;
    return hy_int((long long)h);
}

static HyVal hy_sdbm_fn(HyVal v) {
    const char *s = hy_need_str(v, "SDBM 的 文本");
    unsigned long h = 0UL;
    for (size_t i = 0; s[i] != 0; ++i)
        h = ((unsigned long)(unsigned char)s[i] + (h << 6) + (h << 16) - h) & 0xFFFFFFFFUL;
    return hy_int((long long)h);
}

static HyVal hy_elf_hash_fn(HyVal v) {
    const char *s = hy_need_str(v, "ELF哈希 的 文本");
    unsigned long h = 0UL;
    for (size_t i = 0; s[i] != 0; ++i) {
        h = ((h << 4) + (unsigned long)(unsigned char)s[i]) & 0xFFFFFFFFUL;
        unsigned long g = h & 0xF0000000UL;
        if (g != 0UL) h ^= (g >> 24);
        h &= 0x0FFFFFFFUL;
    }
    return hy_int((long long)h);
}

static HyVal hy_jenkins_fn(HyVal v) {
    const char *s = hy_need_str(v, "Jenkins哈希 的 文本");
    unsigned long h = 0UL;
    for (size_t i = 0; s[i] != 0; ++i) {
        h = (h + (unsigned long)(unsigned char)s[i]) & 0xFFFFFFFFUL;
        h = (h + (h << 10)) & 0xFFFFFFFFUL;
        h ^= (h >> 6);
    }
    h = (h + (h << 3)) & 0xFFFFFFFFUL;
    h ^= (h >> 11);
    h = (h + (h << 15)) & 0xFFFFFFFFUL;
    return hy_int((long long)(h & 0xFFFFFFFFUL));
}

static HyVal hy_fnv1a_32_fn(HyVal v) {
    return hy_int((long long)hy_fnv_impl(hy_need_str(v, "FNV1A_32 的 文本"),
                                         2166136261ULL, 16777619ULL, 0xFFFFFFFFULL, 1));
}

static HyVal hy_fnv1_64_fn(HyVal v) {
    return hy_i64_bits(hy_fnv_impl(hy_need_str(v, "FNV1_64 的 文本"),
                                   0xCBF29CE484222325ULL, 0x100000001B3ULL,
                                   0xFFFFFFFFFFFFFFFFULL, 0));
}

static HyVal hy_fnv1a_64_fn(HyVal v) {
    return hy_i64_bits(hy_fnv_impl(hy_need_str(v, "FNV1A_64 的 文本"),
                                   0xCBF29CE484222325ULL, 0x100000001B3ULL,
                                   0xFFFFFFFFFFFFFFFFULL, 1));
}

/* T407：Z85（ZeroMQ RFC 32）。字母表 85 个字符（0-9 a-z A-Z 后接 .-:+=^!/*?&<>()[]{}@%$#）；
   4 字节按大端拼成 32 位无符号整数，再拆成 5 个字符（高位在前）。字节列表长度须为 4 的倍数，
   字符串长度须为 5 的倍数；规范要求调用方自行补齐，本实现不补齐。85^5 > 2^32，
   5 个字符加权和超出 32 位的组合显式报错。 */
static const char *HY_Z85_ALPHA =
    "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ.-:+=^!/*?&<>()[]{}@%$#";

static HyVal hy_z85_encode(HyVal v) {
    if (v.k != HY_LIST) hy_type_error("Z85编码 的 字节列表", "列表", v);
    long long n = v.u.l->len;
    if (n % 4 != 0) {
        char msg[200];
        snprintf(msg, sizeof msg, "Z85编码 的 字节列表 长度必须是 4 的倍数，实际是 %lld", n);
        hy_error(msg);
    }
    char *out = (char *)malloc((size_t)((n / 4) * 5) + 1);
    if (!out) hy_error("Z85编码 缓冲区超出内存");
    long long g = 0, i = 0;
    while (i < n) {
        unsigned long long w = 0;
        for (long long k = 0; k < 4; ++k) {
            HyVal it = v.u.l->items[i + k];
            if (it.k != HY_INT) {
                char msg[200];
                snprintf(msg, sizeof msg, "Z85编码 的 第 %lld 项 需要整数，实际是 %s",
                         i + k + 1, hy_type_name(it));
                hy_error(msg);
            }
            long long x = it.u.i;
            if (x < 0 || x > 255) {
                char msg[200];
                snprintf(msg, sizeof msg, "Z85编码 的 字节列表 第 %lld 项超出 0..255，实际是 %lld",
                         i + k + 1, x);
                hy_error(msg);
            }
            w = (w << 8) | (unsigned long long)x;
        }
        char grp[5];
        for (int k = 4; k >= 0; --k) {
            grp[k] = HY_Z85_ALPHA[w % 85u];
            w /= 85u;
        }
        for (int k = 0; k < 5; ++k) out[g++] = grp[k];
        i += 4;
    }
    out[g] = 0;
    HyVal r = hy_str(out);
    free(out);
    return r;
}

static HyVal hy_z85_decode(HyVal v) {
    const char *s = hy_need_str(v, "Z85解码 的 文本");
    size_t n = strlen(s);
    if (n % 5 != 0) {
        char msg[200];
        snprintf(msg, sizeof msg, "Z85解码 的 文本 长度必须是 5 的倍数，实际是 %zu", n);
        hy_error(msg);
    }
    HyVal out = hy_list();
    for (size_t i = 0; i < n; i += 5) {
        unsigned long long w = 0;
        for (size_t k = 0; k < 5; ++k) {
            const char *p = strchr(HY_Z85_ALPHA, s[i + k]);
            if (!p) {
                char msg[200];
                snprintf(msg, sizeof msg, "Z85解码 的第 %zu 个字符 “%c” 不在 Z85 字母表", i + k + 1, s[i + k]);
                hy_error(msg);
            }
            w = w * 85ULL + (unsigned long long)(p - HY_Z85_ALPHA);
        }
        if (w > 0xFFFFFFFFULL) {
            char msg[200];
            snprintf(msg, sizeof msg, "Z85解码 的第 %zu 组超出 32 位，值 %llu", i / 5 + 1, w);
            hy_error(msg);
        }
        hy_list_push(out, hy_int((long long)((w >> 24) & 255u)));
        hy_list_push(out, hy_int((long long)((w >> 16) & 255u)));
        hy_list_push(out, hy_int((long long)((w >> 8) & 255u)));
        hy_list_push(out, hy_int((long long)(w & 255u)));
    }
    return out;
}

/* T488：Base85（RFC 1924）与 Adobe ASCII85。两者都是 4 字节 ↔ 5 个 base-85 字符的
   32 位大端分组编码：RFC 1924 字母表为 0-9/A-Z/a-z 加 23 个标点（共 85 个），无缩写；
   Adobe ASCII85 用 '!'..'u'（码点 33..117），整组四字节全零时缩写成单个 'z'。
   末组不足 4 字节：补零凑一组编码、只保留「字节数 + 1」个字符；解码末组不足 5 字符：
   用最大数位 84（ASCII85 即 'u'）补齐。输入字节列表，输出文本；解码反向给字节列表。 */
#define HY_B85_ALPHA "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz!#$%&()*+-;<=>?@^_`{|}~"

static void hy_b85_bytes(HyVal v, const char *nm, unsigned char **out, size_t *len) {
    if (v.k != HY_LIST) {
        char what[64];
        snprintf(what, sizeof what, "%s 的 字节列表", nm);
        hy_type_error(what, "列表", v);
    }
    long long n = v.u.l->len;
    unsigned char *buf = (unsigned char *)malloc((size_t)(n > 0 ? n : 1));
    if (!buf) hy_error("Base85 缓冲区超出内存");
    for (long long i = 0; i < n; ++i) {
        HyVal it = v.u.l->items[i];
        if (it.k != HY_INT) {
            char msg[200];
            snprintf(msg, sizeof msg, "%s 的 第 %lld 项 需要整数，实际是 %s", nm, i + 1, hy_type_name(it));
            hy_error(msg);
        }
        long long x = it.u.i;
        if (x < 0 || x > 255) {
            char msg[200];
            snprintf(msg, sizeof msg, "%s 的 字节列表 第 %lld 项超出 0..255，实际是 %lld", nm, i + 1, x);
            hy_error(msg);
        }
        buf[i] = (unsigned char)x;
    }
    *out = buf;
    *len = (size_t)n;
}

static char hy_b85_ch(int a85, unsigned long long idx) {
    if (a85) return (char)(33 + (int)idx);
    return HY_B85_ALPHA[idx];
}

static int hy_b85_idx(int a85, char c) {
    if (a85) {
        if (c < '!' || c > 'u') return -1;
        return (int)c - 33;
    }
    const char *p = strchr(HY_B85_ALPHA, c);
    if (!p) return -1;
    return (int)(p - HY_B85_ALPHA);
}

static HyVal hy_b85_encode_impl(HyVal v, const char *nm, int a85, int zero) {
    unsigned char *buf = NULL;
    size_t n = 0;
    hy_b85_bytes(v, nm, &buf, &n);
    size_t groups = n / 4, tail = n - groups * 4;
    size_t cap = groups * 5 + (tail ? tail + 1 : 0);
    char *out = (char *)malloc(cap + 1);
    if (!out) hy_error("Base85 编码缓冲区超出内存");
    size_t g = 0, i = 0;
    while (i < n) {
        size_t take = (n - i >= 4) ? 4 : n - i;
        unsigned long long w = (unsigned long long)buf[i] << 24;
        if (take > 1) w |= (unsigned long long)buf[i + 1] << 16;
        if (take > 2) w |= (unsigned long long)buf[i + 2] << 8;
        if (take > 3) w |= (unsigned long long)buf[i + 3];
        if (zero && take == 4 && w == 0) {
            out[g++] = (char)zero;
        } else {
            char d[5];
            for (int k = 4; k >= 0; --k) {
                unsigned long long r = w - (w / 85ULL) * 85ULL;
                d[k] = hy_b85_ch(a85, r);
                w /= 85ULL;
            }
            size_t keep = take + 1;
            for (size_t k = 0; k < keep; ++k) out[g++] = d[k];
        }
        i += 4;
    }
    out[g] = 0;
    HyVal r = hy_str(out);
    free(out);
    free(buf);
    return r;
}

static HyVal hy_b85_decode_impl(HyVal v, const char *nm, int a85, int zero, int skip_ws) {
    char what[64];
    snprintf(what, sizeof what, "%s 的 文本", nm);
    const char *s = hy_need_str(v, what);
    size_t n = strlen(s);
    char *buf = (char *)malloc(n + 1);
    if (!buf) hy_error("Base85 解码缓冲区超出内存");
    size_t m = 0;
    for (size_t i = 0; i < n; ++i) {
        char c = s[i];
        if (skip_ws && (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f')) continue;
        buf[m++] = c;
    }
    const char *alpha_name = a85 ? "ASCII85" : "BASE85";
    HyVal out = hy_list();
    size_t i = 0, g = 0;
    while (i < m) {
        ++g;
        if (zero && buf[i] == (char)zero) {
            hy_list_push(out, hy_int(0));
            hy_list_push(out, hy_int(0));
            hy_list_push(out, hy_int(0));
            hy_list_push(out, hy_int(0));
            i += 1;
            continue;
        }
        size_t left = m - i;
        size_t take = (left >= 5) ? 5 : left;
        long idxs[5];
        for (size_t k = 0; k < take; ++k) {
            int idx = hy_b85_idx(a85, buf[i + k]);
            if (idx < 0) {
                char msg[200];
                snprintf(msg, sizeof msg, "%s 的第 %zu 个字符 “%c” 不在 %s 字母表", nm, i + k + 1, buf[i + k], alpha_name);
                hy_error(msg);
            }
            idxs[k] = idx;
        }
        if (take == 1) {
            char msg[200];
            snprintf(msg, sizeof msg, "%s 的 文本 最后一组长度必须 2..5，实际是 1", nm);
            hy_error(msg);
        }
        unsigned long long w = 0;
        for (size_t k = 0; k < take; ++k) w = w * 85ULL + (unsigned long long)idxs[k];
        for (size_t k = take; k < 5; ++k) w = w * 85ULL + 84ULL;
        if (w > 0xFFFFFFFFULL) {
            char msg[200];
            snprintf(msg, sizeof msg, "%s 的第 %zu 组超出 32 位，值 %llu", nm, g, w);
            hy_error(msg);
        }
        size_t keep = take - 1;
        for (size_t k = 0; k < keep; ++k) {
            unsigned long long shift = 24ULL - 8ULL * (unsigned long long)k;
            hy_list_push(out, hy_int((long long)((w >> shift) & 255ULL)));
        }
        i += take;
    }
    free(buf);
    return out;
}

static HyVal hy_b85_encode(HyVal v) { return hy_b85_encode_impl(v, "BASE85编码", 0, 0); }
static HyVal hy_b85_decode(HyVal v) { return hy_b85_decode_impl(v, "BASE85解码", 0, 0, 0); }
static HyVal hy_a85_encode(HyVal v) { return hy_b85_encode_impl(v, "ASCII85编码", 1, 'z'); }
static HyVal hy_a85_decode(HyVal v) { return hy_b85_decode_impl(v, "ASCII85解码", 1, 'z', 1); }

/* T503：Base58 / Base58Check（Bitcoin 字母表，BIP 之外由 Bitcoin Wiki「Base58」页定义）。
   字母表去掉易混的 0 O I l；前导 0 字节 ↔ 前导字符 '1'。
   Base58Check = 载荷 + 双 SHA-256 的前 4 字节，再整串 Base58。
   大数用「逐位除以 58 / 乘 58 进位」实现，不引入第三方库。 */
#define HY_B58_ALPHA "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz"

static void hy_b58_bytes(HyVal v, const char *nm, unsigned char **out, size_t *len) {
    if (v.k != HY_LIST) {
        char what[64];
        snprintf(what, sizeof what, "%s 的 字节列表", nm);
        hy_type_error(what, "列表", v);
    }
    long long n = v.u.l->len;
    unsigned char *buf = (unsigned char *)malloc((size_t)(n > 0 ? n : 1));
    if (!buf) hy_error("Base58 缓冲区超出内存");
    for (long long i = 0; i < n; ++i) {
        HyVal it = v.u.l->items[i];
        if (it.k != HY_INT) {
            char msg[200];
            snprintf(msg, sizeof msg, "%s 的 第 %lld 项 需要整数，实际是 %s", nm, i + 1, hy_type_name(it));
            hy_error(msg);
        }
        long long x = it.u.i;
        if (x < 0 || x > 255) {
            char msg[200];
            snprintf(msg, sizeof msg, "%s 的 字节列表 第 %lld 项超出 0..255，实际是 %lld", nm, i + 1, x);
            hy_error(msg);
        }
        buf[i] = (unsigned char)x;
    }
    *out = buf;
    *len = (size_t)n;
}

static int hy_b58_digit(char c) {
    const char *p = strchr(HY_B58_ALPHA, c);
    if (!p) return -1;
    return (int)(p - HY_B58_ALPHA);
}

static char *hy_b58_encode_core(const unsigned char *buf, size_t n, size_t *outlen) {
    size_t zeros = 0;
    while (zeros < n && buf[zeros] == 0) ++zeros;
    size_t live = n - zeros;
    unsigned char *tmp = (unsigned char *)malloc(live + 1);
    char *digits = (char *)malloc(live * 2 + 2);
    char *res = (char *)malloc(n * 2 + 2);
    if (!tmp || !digits || !res) hy_error("Base58 编码缓冲区超出内存");
    if (live) memcpy(tmp, buf + zeros, live);
    size_t size = live, g = 0;
    while (size > 0) {
        int rem = 0;
        for (size_t i = 0; i < size; ++i) {
            int acc = rem * 256 + (int)tmp[i];
            tmp[i] = (unsigned char)(acc / 58);
            rem = acc % 58;
        }
        digits[g++] = HY_B58_ALPHA[rem];
        size_t s0 = 0;
        while (s0 < size && tmp[s0] == 0) ++s0;
        if (s0 > 0) {
            memmove(tmp, tmp + s0, size - s0);
            size -= s0;
        }
    }
    free(tmp);
    size_t total = zeros + g;
    for (size_t i = 0; i < zeros; ++i) res[i] = HY_B58_ALPHA[0];
    for (size_t i = 0; i < g; ++i) res[zeros + i] = digits[g - 1 - i];
    res[total] = 0;
    free(digits);
    *outlen = total;
    return res;
}

static unsigned char *hy_b58_decode_core(const char *s, const char *nm, size_t *outlen) {
    size_t n = strlen(s), zeros = 0;
    while (zeros < n && s[zeros] == HY_B58_ALPHA[0]) ++zeros;
    unsigned char *buf = (unsigned char *)malloc(n + 1);
    unsigned char *res = (unsigned char *)malloc(n + 2);
    if (!buf || !res) hy_error("Base58 解码缓冲区超出内存");
    size_t size = 0;
    for (size_t i = zeros; i < n; ++i) {
        int d = hy_b58_digit(s[i]);
        if (d < 0) {
            char msg[200];
            snprintf(msg, sizeof msg, "%s 的第 %zu 个字符 “%c” 不在 BASE58 字母表", nm, i + 1, s[i]);
            hy_error(msg);
        }
        int carry = d;
        for (size_t j = size; j-- > 0;) {
            int acc = (int)buf[j] * 58 + carry;
            buf[j] = (unsigned char)(acc & 255);
            carry = acc >> 8;
        }
        while (carry > 0) {
            memmove(buf + 1, buf, size);
            buf[0] = (unsigned char)(carry & 255);
            ++size;
            carry >>= 8;
        }
    }
    memset(res, 0, zeros);
    if (size) memcpy(res + zeros, buf, size);
    free(buf);
    *outlen = zeros + size;
    return res;
}

static HyVal hy_b58_encode(HyVal v) {
    unsigned char *buf = NULL;
    size_t n = 0, len = 0;
    hy_b58_bytes(v, "BASE58编码", &buf, &n);
    char *s = hy_b58_encode_core(buf, n, &len);
    HyVal r = hy_str(s);
    free(s);
    free(buf);
    return r;
}

static HyVal hy_b58_decode(HyVal v) {
    const char *s = hy_need_str(v, "BASE58解码 的 文本");
    size_t len = 0;
    unsigned char *b = hy_b58_decode_core(s, "BASE58解码", &len);
    HyVal out = hy_list();
    for (size_t i = 0; i < len; ++i) hy_list_push(out, hy_int((long long)b[i]));
    free(b);
    return out;
}

static void hy_b58_check_sum(const unsigned char *d, size_t n, unsigned char out[4]) {
    unsigned char h1[32], h2[32];
    hy_sha256_raw(d, n, h1);
    hy_sha256_raw(h1, 32, h2);
    memcpy(out, h2, 4);
}

static HyVal hy_b58_check_encode(HyVal v) {
    unsigned char *buf = NULL;
    size_t n = 0, len = 0;
    hy_b58_bytes(v, "BASE58校验编码", &buf, &n);
    unsigned char *full = (unsigned char *)malloc(n + 4);
    if (!full) hy_error("Base58 校验编码缓冲区超出内存");
    if (n) memcpy(full, buf, n);
    unsigned char chk[4];
    hy_b58_check_sum(buf, n, chk);
    memcpy(full + n, chk, 4);
    char *s = hy_b58_encode_core(full, n + 4, &len);
    HyVal r = hy_str(s);
    free(s);
    free(full);
    free(buf);
    return r;
}

static HyVal hy_b58_check_decode(HyVal v) {
    const char *s = hy_need_str(v, "BASE58校验解码 的 文本");
    size_t len = 0;
    unsigned char *b = hy_b58_decode_core(s, "BASE58校验解码", &len);
    if (len < 5) {
        char msg[200];
        snprintf(msg, sizeof msg, "BASE58校验解码 的 数据只有 %zu 字节，不足 5 字节无法校验", len);
        free(b);
        hy_error(msg);
    }
    size_t plen = len - 4;
    unsigned char chk[4];
    hy_b58_check_sum(b, plen, chk);
    if (memcmp(chk, b + plen, 4) != 0) {
        char msg[240];
        snprintf(msg, sizeof msg,
                 "BASE58校验解码 的 校验和 不符，期望 %02x%02x%02x%02x，实际 %02x%02x%02x%02x",
                 chk[0], chk[1], chk[2], chk[3], b[plen], b[plen + 1], b[plen + 2], b[plen + 3]);
        free(b);
        hy_error(msg);
    }
    HyVal out = hy_list();
    for (size_t i = 0; i < plen; ++i) hy_list_push(out, hy_int((long long)b[i]));
    free(b);
    return out;
}

/* T509：Quoted-Printable（RFC 2045 §6.7）。编码侧只做「可打印 33..60 / 62..126 原样、
   = 写 =3D、空格与制表符原样、其余 =HH 大写十六进制」，不做 76 列软换行插入；
   解码侧收 =HH（大小写皆可）与 =CRLF / =LF 软换行，其余报错。 */
static int hy_qp_hex(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static HyVal hy_qp_encode(HyVal v) {
    unsigned char *buf = NULL;
    size_t n = 0;
    hy_b85_bytes(v, "引用可打印编码", &buf, &n);
    char *out = (char *)malloc(n * 3 + 1);
    if (!out) hy_error("引用可打印 编码缓冲区超出内存");
    static const char hexd[] = "0123456789ABCDEF";
    size_t k = 0;
    for (size_t i = 0; i < n; ++i) {
        unsigned char b = buf[i];
        if ((b >= 33 && b <= 60) || (b >= 62 && b <= 126) || b == 32 || b == 9) {
            out[k++] = (char)b;
        } else if (b == 61) {
            out[k++] = '=';
            out[k++] = '3';
            out[k++] = 'D';
        } else {
            out[k++] = '=';
            out[k++] = hexd[(b >> 4) & 15];
            out[k++] = hexd[b & 15];
        }
    }
    out[k] = '\0';
    HyVal r = hy_str(out);
    free(out);
    free(buf);
    return r;
}

static HyVal hy_qp_decode(HyVal v) {
    const char *s = hy_need_str(v, "引用可打印解码 的 文本");
    size_t n = strlen(s);
    HyVal out = hy_list();
    size_t i = 0;
    while (i < n) {
        unsigned char c = (unsigned char)s[i];
        if (c != '=') {
            if (c < 32 || c > 126) hy_error("引用可打印解码 的文本含有非 ASCII 字符");
            hy_list_push(out, hy_int((long long)c));
            ++i;
            continue;
        }
        if (i + 2 < n && s[i + 1] == '\r' && s[i + 2] == '\n') { i += 3; continue; }
        if (i + 1 < n && s[i + 1] == '\n') { i += 2; continue; }
        if (i + 2 < n) {
            int a = hy_qp_hex((unsigned char)s[i + 1]);
            int b = hy_qp_hex((unsigned char)s[i + 2]);
            if (a >= 0 && b >= 0) {
                hy_list_push(out, hy_int((long long)(a * 16 + b)));
                i += 3;
                continue;
            }
        }
        char msg[240];
        snprintf(msg, sizeof msg,
                 "引用可打印解码 的第 %zu 个字符 “=” 之后既不是两位十六进制数，也不是软换行", i + 1);
        hy_error(msg);
    }
    return out;
}

/* T515：UUID 名字空间版本（RFC 9562 §5.3 v3 = MD5 / §5.5 v5 = SHA-1）。
   命名空间是 UUID 文本（8-4-4-4-12，可带花括号或 urn:uuid: 前缀，大小写皆收），
   名字按 UTF-8 字节参与摘要：H(命名空间 16 字节 ‖ 名字) 取前 16 字节，
   第 7 字节高 4 位置版本号、第 9 字节高 2 位置 10（RFC 变体），返回 16 个 0..255 整数。 */
static int hy_uuid_hex(unsigned char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static int hy_uuid_low(unsigned char c) {
    return (c >= 'A' && c <= 'Z') ? c + 32 : c;
}

static void hy_uuid_parse_ns(HyVal v, const char *nm, unsigned char out[16]) {
    char what[96];
    snprintf(what, sizeof what, "%s 的 命名空间", nm);
    const char *raw = hy_need_str(v, what);
    size_t n = strlen(raw);
    if (n == 0) {
        snprintf(what, sizeof what, "%s 的 命名空间 不能为空", nm);
        hy_error(what);
    }
    const char *s = raw;
    if (n >= 2 && s[0] == '{' && s[n - 1] == '}') { s += 1; n -= 2; }
    if (n >= 9 && hy_uuid_low(s[0]) == 'u' && hy_uuid_low(s[1]) == 'r' && hy_uuid_low(s[2]) == 'n'
        && s[3] == ':' && hy_uuid_low(s[4]) == 'u' && hy_uuid_low(s[5]) == 'u'
        && hy_uuid_low(s[6]) == 'i' && hy_uuid_low(s[7]) == 'd' && s[8] == ':') {
        s += 9; n -= 9;
    }
    if (n != 36) {
        char msg[240];
        snprintf(msg, sizeof msg, "%s 的 命名空间 需要 36 个字符，实际是 %zu 个", nm, n);
        hy_error(msg);
    }
    size_t k = 0;
    for (size_t i = 0; i < 36; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (c != '-') {
                char msg[240];
                snprintf(msg, sizeof msg,
                         "%s 的 命名空间 的第 %zu 个字符 应为 “-”，实际是 “%c”", nm, i + 1, c);
                hy_error(msg);
            }
        } else {
            int h = hy_uuid_hex(c);
            if (h < 0) {
                char msg[240];
                snprintf(msg, sizeof msg,
                         "%s 的 命名空间 的第 %zu 个字符 含非十六进制字符 “%c”", nm, i + 1, c);
                hy_error(msg);
            }
            if (k < 32) {
                if (k % 2 == 0) out[k / 2] = (unsigned char)(h << 4);
                else out[k / 2] = (unsigned char)(out[k / 2] | h);
            }
            ++k;
        }
    }
    if (k != 32) {
        char msg[240];
        snprintf(msg, sizeof msg, "%s 的 命名空间 需要 32 位十六进制，实际是 %zu 位", nm, k);
        hy_error(msg);
    }
}

static HyVal hy_uuid_name(int ver, HyVal ns, HyVal name) {
    const char *nm = (ver == 3) ? "UUID_v3" : "UUID_v5";
    unsigned char nsb[16];
    hy_uuid_parse_ns(ns, nm, nsb);
    char what[96];
    snprintf(what, sizeof what, "%s 的 名字", nm);
    const char *s = hy_need_str(name, what);
    size_t nlen = strlen(s);
    unsigned char *buf = (unsigned char *)malloc(16 + nlen + 1);
    if (!buf) {
        snprintf(what, sizeof what, "%s 的 缓冲区 超出内存", nm);
        hy_error(what);
    }
    memcpy(buf, nsb, 16);
    memcpy(buf + 16, s, nlen);
    unsigned char d[20];
    if (ver == 3) {
        hy_md5_raw(buf, 16 + nlen, d);
    } else {
        hy_sha1_raw(buf, 16 + nlen, d);
    }
    free(buf);
    HyVal out = hy_list();
    for (int i = 0; i < 16; ++i) {
        unsigned char b = d[i];
        if (i == 6) b = (unsigned char)((b & 0x0F) | (ver << 4));
        if (i == 8) b = (unsigned char)((b & 0x3F) | 0x80);
        hy_list_push(out, hy_int((long long)b));
    }
    return out;
}

static HyVal hy_uuid_v3(HyVal a, HyVal b) { return hy_uuid_name(3, a, b); }
static HyVal hy_uuid_v5(HyVal a, HyVal b) { return hy_uuid_name(5, a, b); }

/* T411：HOTP / TOTP（RFC 4226 / RFC 6238）。HMAC-SHA1，8 字节大端计数器，
   动态截断（offset = 摘要末字节低 4 位，取 4 字节并清最高位），取模 10^位数，
   结果按 位数 零填充后返回文本（6 位码可能以 0 开头，整数会丢前导零）。
   TOTP 的计数器 = 时间戳 / 周期（T0 = 0，X = 周期秒）。位数 6..8，密钥 1..1024 字节。 */
static void hy_otp_key(HyVal v, const char *nm, unsigned char **out, size_t *klen) {
    if (v.k != HY_LIST) {
        char what[64];
        snprintf(what, sizeof what, "%s 的 密钥", nm);
        hy_type_error(what, "列表", v);
    }
    long long n = v.u.l->len;
    if (n < 1) {
        char msg[200];
        snprintf(msg, sizeof msg, "%s 的 密钥 不能为空", nm);
        hy_error(msg);
    }
    if (n > 1024) {
        char msg[200];
        snprintf(msg, sizeof msg, "%s 的 密钥 长度上限 1024 字节，实际是 %lld", nm, n);
        hy_error(msg);
    }
    unsigned char *buf = (unsigned char *)malloc((size_t)n);
    if (!buf) hy_error("密钥缓冲区超出内存");
    for (long long i = 0; i < n; ++i) {
        HyVal it = v.u.l->items[i];
        if (it.k != HY_INT) {
            char msg[200];
            snprintf(msg, sizeof msg, "%s 的 密钥 第 %lld 项 需要整数，实际是 %s",
                     nm, i + 1, hy_type_name(it));
            hy_error(msg);
        }
        long long x = it.u.i;
        if (x < 0 || x > 255) {
            char msg[200];
            snprintf(msg, sizeof msg, "%s 的 密钥 第 %lld 项超出 0..255，实际是 %lld",
                     nm, i + 1, x);
            hy_error(msg);
        }
        buf[i] = (unsigned char)x;
    }
    *out = buf;
    *klen = (size_t)n;
}

static int hy_otp_digits(HyVal v, const char *nm) {
    char what[64];
    snprintf(what, sizeof what, "%s 的 位数", nm);
    long long d = hy_need_int(v, what);
    if (d < 6 || d > 8) {
        char msg[200];
        snprintf(msg, sizeof msg, "%s 的 位数 必须在 6..8，实际是 %lld", nm, d);
        hy_error(msg);
    }
    return (int)d;
}

static void hy_otp_code(const unsigned char *key, size_t klen,
                        unsigned long long counter, int digits, int algo, char *out) {
    unsigned char msg[8];
    unsigned long long c = counter;
    for (int i = 7; i >= 0; --i) {
        msg[i] = (unsigned char)(c & 0xFFULL);
        c >>= 8;
    }
    /* T416：算法 0=SHA1 1=SHA256 2=SHA512；动态截断偏移取摘要末字节低 4 位 */
    unsigned char mac[64];
    int last;
    if (algo == 1) {
        hy_hmac_sha256_raw(key, klen, msg, 8, mac);
        last = 31;
    } else if (algo == 2) {
        hy_hmac_sha512_raw(key, klen, msg, 8, mac);
        last = 63;
    } else {
        hy_hmac_sha1_raw(key, klen, msg, 8, mac);
        last = 19;
    }
    int off = mac[last] & 0x0F;
    unsigned long val = ((unsigned long)(mac[off] & 0x7F) << 24)
                      | ((unsigned long)mac[off + 1] << 16)
                      | ((unsigned long)mac[off + 2] << 8)
                      | (unsigned long)mac[off + 3];
    unsigned long mod = 1UL;
    for (int i = 0; i < digits; ++i) mod *= 10UL;
    snprintf(out, (size_t)digits + 1, "%0*lu", digits, val % mod);
}

static HyVal hy_hotp(HyVal k, HyVal c, HyVal d) {
    const char *nm = "HOTP";
    unsigned char *key = NULL;
    size_t klen = 0;
    hy_otp_key(k, nm, &key, &klen);
    int digits = hy_otp_digits(d, nm);
    long long counter = hy_need_int(c, "HOTP 的 计数器");
    if (counter < 0) {
        char msg[200];
        snprintf(msg, sizeof msg, "%s 的 计数器 不能为负数，实际是 %lld", nm, counter);
        hy_error(msg);
    }
    char code[16];
    hy_otp_code(key, klen, (unsigned long long)counter, digits, 0, code);
    free(key);
    return hy_str(code);
}

static HyVal hy_totp(HyVal k, HyVal t, HyVal p, HyVal d) {
    const char *nm = "TOTP";
    unsigned char *key = NULL;
    size_t klen = 0;
    hy_otp_key(k, nm, &key, &klen);
    int digits = hy_otp_digits(d, nm);
    long long ts = hy_need_int(t, "TOTP 的 时间戳");
    if (ts < 0) {
        char msg[200];
        snprintf(msg, sizeof msg, "%s 的 时间戳 不能为负数，实际是 %lld", nm, ts);
        hy_error(msg);
    }
    long long per = hy_need_int(p, "TOTP 的 周期");
    if (per < 1) {
        char msg[200];
        snprintf(msg, sizeof msg, "%s 的 周期 必须 ≥ 1，实际是 %lld", nm, per);
        hy_error(msg);
    }
    char code[16];
    hy_otp_code(key, klen, (unsigned long long)(ts / per), digits, 0, code);
    free(key);
    return hy_str(code);
}

static int hy_otp_algo(HyVal v, const char *nm) {
    if (v.k != HY_STR) {
        char what[64];
        snprintf(what, sizeof what, "%s 的 算法", nm);
        hy_type_error(what, "文本", v);
    }
    const char *txt = v.u.s;
    char up[16];
    size_t n = strlen(txt);
    if (n > 15) n = 15;
    for (size_t i = 0; i < n; ++i) {
        char ch = txt[i];
        up[i] = (ch >= 'a' && ch <= 'z') ? (char)(ch - 'a' + 'A') : ch;
    }
    up[n] = 0;
    if (strcmp(up, "SHA1") == 0) return 0;
    if (strcmp(up, "SHA256") == 0) return 1;
    if (strcmp(up, "SHA512") == 0) return 2;
    char msg[256];
    snprintf(msg, sizeof msg, "%s 的 算法 只支持 SHA1/SHA256/SHA512，实际是 %s", nm, txt);
    hy_error(msg);
    return 0;
}

static HyVal hy_hotp_algo(HyVal k, HyVal c, HyVal d, HyVal a) {
    const char *nm = "HOTP算法";
    unsigned char *key = NULL;
    size_t klen = 0;
    hy_otp_key(k, nm, &key, &klen);
    int digits = hy_otp_digits(d, nm);
    int algo = hy_otp_algo(a, nm);
    long long counter = hy_need_int(c, "HOTP算法 的 计数器");
    if (counter < 0) {
        char msg[200];
        snprintf(msg, sizeof msg, "%s 的 计数器 不能为负数，实际是 %lld", nm, counter);
        hy_error(msg);
    }
    char code[16];
    hy_otp_code(key, klen, (unsigned long long)counter, digits, algo, code);
    free(key);
    return hy_str(code);
}

static HyVal hy_totp_algo(HyVal k, HyVal t, HyVal p, HyVal d, HyVal a) {
    const char *nm = "TOTP算法";
    unsigned char *key = NULL;
    size_t klen = 0;
    hy_otp_key(k, nm, &key, &klen);
    int digits = hy_otp_digits(d, nm);
    int algo = hy_otp_algo(a, nm);
    long long ts = hy_need_int(t, "TOTP算法 的 时间戳");
    if (ts < 0) {
        char msg[200];
        snprintf(msg, sizeof msg, "%s 的 时间戳 不能为负数，实际是 %lld", nm, ts);
        hy_error(msg);
    }
    long long per = hy_need_int(p, "TOTP算法 的 周期");
    if (per < 1) {
        char msg[200];
        snprintf(msg, sizeof msg, "%s 的 周期 必须 ≥ 1，实际是 %lld", nm, per);
        hy_error(msg);
    }
    char code[16];
    hy_otp_code(key, klen, (unsigned long long)(ts / per), digits, algo, code);
    free(key);
    return hy_str(code);
}

/* T421：ISO 8601 周日期（周年 / 周号 / 星期几）。与 hanyan.py 的 _iso_* 同一算法。
   一周从星期一开始，第 1 周是「含该年第一个星期四」的那一周；12 月 29..31 可能属次年，
   1 月 1..3 可能属上年。序数口径：0001-01-01 = 1 且为星期一 ⇒ 星期几 = (序数-1)%7+1。
   年 1..9999（输入）；周起始/结束的输出可能因跨年落到 10000-01-01..10000-01-02（仅 9999 年最后一周）。 */
static int hy_iso_leap(long long y) {
    return (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0));
}

static long long hy_iso_month_days(long long y, long long m) {
    if (m == 2) return hy_iso_leap(y) ? 29 : 28;
    if (m == 4 || m == 6 || m == 9 || m == 11) return 30;
    return 31;
}

static long long hy_iso_year_ord(long long y) {
    long long p = y - 1;
    return 365 * p + p / 4 - p / 100 + p / 400 + 1;
}

static long long hy_iso_ord(long long y, long long m, long long d) {
    static const long long cum[13] = {0, 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    long long o = hy_iso_year_ord(y) + cum[m] + d - 1;
    if (m > 2 && hy_iso_leap(y)) o += 1;
    return o;
}

static void hy_iso_ymd(long long ord, long long *py, long long *pm, long long *pd) {
    long long lo = 1, hi = 10000;
    while (lo < hi) {
        long long mid = (lo + hi + 1) / 2;
        if (hy_iso_year_ord(mid) <= ord) lo = mid;
        else hi = mid - 1;
    }
    long long y = lo, rem = ord - hy_iso_year_ord(y), m = 1;
    while (rem >= hy_iso_month_days(y, m)) {
        rem -= hy_iso_month_days(y, m);
        m++;
    }
    *py = y;
    *pm = m;
    *pd = rem + 1;
}

static long long hy_iso_wd(long long ord) { return (ord - 1) % 7 + 1; }

static void hy_iso_year_week(long long ord, long long *py, long long *pw) {
    long long thu = ord + (4 - hy_iso_wd(ord));
    long long iy, im, id;
    hy_iso_ymd(thu, &iy, &im, &id);
    *py = iy;
    *pw = (thu - hy_iso_year_ord(iy)) / 7 + 1;
}

static long long hy_iso_year_arg(HyVal v, const char *nm, const char *label) {
    char what[64], msg[200];
    snprintf(what, sizeof what, "%s 的 %s", nm, label);
    long long y = hy_need_int(v, what);
    if (y < 1 || y > 9999) {
        snprintf(msg, sizeof msg, "%s 必须在 1..9999，实际是 %lld", what, y);
        hy_error(msg);
    }
    return y;
}

static long long hy_iso_date_arg(HyVal yv, HyVal mv, HyVal dv, const char *nm) {
    char what[64], msg[200];
    long long y = hy_iso_year_arg(yv, nm, "年");
    snprintf(what, sizeof what, "%s 的 月", nm);
    long long m = hy_need_int(mv, what);
    if (m < 1 || m > 12) {
        snprintf(msg, sizeof msg, "%s 必须在 1..12，实际是 %lld", what, m);
        hy_error(msg);
    }
    snprintf(what, sizeof what, "%s 的 日", nm);
    long long d = hy_need_int(dv, what);
    long long last = hy_iso_month_days(y, m);
    if (d < 1 || d > last) {
        snprintf(msg, sizeof msg, "%s 超出该月天数 %lld，实际是 %lld", what, last, d);
        hy_error(msg);
    }
    return hy_iso_ord(y, m, d);
}

static HyVal hy_iso_week_date(HyVal yv, HyVal mv, HyVal dv) {
    long long ord = hy_iso_date_arg(yv, mv, dv, "ISO周日期");
    long long y, w;
    hy_iso_year_week(ord, &y, &w);
    HyVal list = hy_list();
    hy_list_push(list, hy_int(y));
    hy_list_push(list, hy_int(w));
    hy_list_push(list, hy_int(hy_iso_wd(ord)));
    return list;
}

static HyVal hy_iso_week_num(HyVal yv, HyVal mv, HyVal dv) {
    long long ord = hy_iso_date_arg(yv, mv, dv, "ISO周数");
    long long y, w;
    hy_iso_year_week(ord, &y, &w);
    return hy_int(w);
}

static HyVal hy_iso_year_num(HyVal yv, HyVal mv, HyVal dv) {
    long long ord = hy_iso_date_arg(yv, mv, dv, "ISO周年");
    long long y, w;
    hy_iso_year_week(ord, &y, &w);
    return hy_int(y);
}

static HyVal hy_iso_weeks_in_year(HyVal yv) {
    long long y = hy_iso_year_arg(yv, "ISO周数合计", "年");
    long long iy, w;
    hy_iso_year_week(hy_iso_ord(y, 12, 28), &iy, &w);  /* 12 月 28 日必在当年最后一周 */
    return hy_int(w);
}

static long long hy_iso_week_ord(HyVal yv, HyVal wv, const char *nm) {
    char what[64], msg[200];
    long long y = hy_iso_year_arg(yv, nm, "周年");
    long long iy, total;
    hy_iso_year_week(hy_iso_ord(y, 12, 28), &iy, &total);
    snprintf(what, sizeof what, "%s 的 周号", nm);
    long long w = hy_need_int(wv, what);
    if (w < 1) {
        snprintf(msg, sizeof msg, "%s 必须 ≥ 1，实际是 %lld", what, w);
        hy_error(msg);
    }
    if (w > total) {
        snprintf(msg, sizeof msg, "%s 超出该年周数 %lld，实际是 %lld", what, total, w);
        hy_error(msg);
    }
    long long jan4 = hy_iso_ord(y, 1, 4);  /* 1 月 4 日必在第 1 周 */
    return jan4 - (hy_iso_wd(jan4) - 1) + 7 * (w - 1);
}

static HyVal hy_iso_week_start(HyVal yv, HyVal wv) {
    long long ord = hy_iso_week_ord(yv, wv, "ISO周起始");
    long long y, m, d;
    hy_iso_ymd(ord, &y, &m, &d);
    HyVal list = hy_list();
    hy_list_push(list, hy_int(y));
    hy_list_push(list, hy_int(m));
    hy_list_push(list, hy_int(d));
    return list;
}

static HyVal hy_iso_week_end(HyVal yv, HyVal wv) {
    long long ord = hy_iso_week_ord(yv, wv, "ISO周结束") + 6;
    long long y, m, d;
    hy_iso_ymd(ord, &y, &m, &d);
    HyVal list = hy_list();
    hy_list_push(list, hy_int(y));
    hy_list_push(list, hy_int(m));
    hy_list_push(list, hy_int(d));
    return list;
}

/* ---- T426：ISO 8601 日期时间（YYYY-MM-DDThh:mm:ss[.f][Z|±hh:mm]） ----
   与解释器同口径：只认 ASCII、只认扩展格式、分隔符只认 'T'、小数秒 ≤ 9 位且只保留整秒、
   时区只认 Z / ±hh / ±hhmm / ±hh:mm（±1439 分钟）、省略时区一律按 UTC。全部整数算。 */
static long long hy_dt_ascii(const char *s, const char *nm) {
    long long n = (long long)strlen(s);
    char msg[512];
    for (long long i = 0; i < n; i++) {
        if ((unsigned char)s[i] >= 128) {
            snprintf(msg, sizeof msg, "%s 的 文本 只能包含 ASCII 字符，实际是 “%s”", nm, s);
            hy_error(msg);
        }
    }
    return n;
}

static long long hy_dt_digit(const char *s, long long len, long long at, long long cnt, const char *nm) {
    char msg[400];
    if (at + cnt > len) {
        snprintf(msg, sizeof msg, "%s 的 文本 太短：第 %lld 个字符起需要 %lld 位数字，实际总长 %lld",
                 nm, at + 1, cnt, len);
        hy_error(msg);
    }
    long long v = 0;
    for (long long i = at; i < at + cnt; i++) {
        if (s[i] < '0' || s[i] > '9') {
            snprintf(msg, sizeof msg, "%s 的 文本 第 %lld 个字符应为数字，实际是 “%c”", nm, i + 1, s[i]);
            hy_error(msg);
        }
        v = v * 10 + (s[i] - '0');
    }
    return v;
}

static void hy_dt_expect(const char *s, long long len, long long at, char ch, const char *nm) {
    char msg[400];
    if (at >= len) {
        snprintf(msg, sizeof msg, "%s 的 文本 太短：第 %lld 个字符处应为 “%c”", nm, at + 1, ch);
        hy_error(msg);
    }
    if (s[at] != ch) {
        snprintf(msg, sizeof msg, "%s 的 文本 第 %lld 个字符应为 “%c”，实际是 “%c”",
                 nm, at + 1, ch, s[at]);
        hy_error(msg);
    }
}

static HyVal hy_iso_datetime_parse(HyVal tv) {
    const char *nm = "解析ISO时间";
    const char *s = hy_need_str(tv, "解析ISO时间 的 文本");
    long long n = hy_dt_ascii(s, nm);
    char msg[400];
    if (n < 10) {
        snprintf(msg, sizeof msg, "%s 的 文本 至少要 10 个字符，实际是 %lld 个", nm, n);
        hy_error(msg);
    }
    long long y = hy_dt_digit(s, n, 0, 4, nm);
    hy_dt_expect(s, n, 4, '-', nm);
    long long m = hy_dt_digit(s, n, 5, 2, nm);
    hy_dt_expect(s, n, 7, '-', nm);
    long long d = hy_dt_digit(s, n, 8, 2, nm);
    if (y < 1 || y > 9999) {
        snprintf(msg, sizeof msg, "%s 的 文本 年 必须在 1..9999，实际是 %lld", nm, y);
        hy_error(msg);
    }
    if (m < 1 || m > 12) {
        snprintf(msg, sizeof msg, "%s 的 文本 月 必须在 1..12，实际是 %lld", nm, m);
        hy_error(msg);
    }
    long long last = hy_iso_month_days(y, m);
    if (d < 1 || d > last) {
        snprintf(msg, sizeof msg, "%s 的 文本 日 超出该月天数 %lld，实际是 %lld", nm, last, d);
        hy_error(msg);
    }
    long long hh = 0, mi = 0, ss = 0, off = 0;
    long long at = 10;
    if (at < n) {
        hy_dt_expect(s, n, at, 'T', nm);
        at++;
        hh = hy_dt_digit(s, n, at, 2, nm);
        at += 2;
        hy_dt_expect(s, n, at, ':', nm);
        at++;
        mi = hy_dt_digit(s, n, at, 2, nm);
        at += 2;
        if (hh > 23) {
            snprintf(msg, sizeof msg, "%s 的 文本 时 必须在 0..23，实际是 %lld", nm, hh);
            hy_error(msg);
        }
        if (mi > 59) {
            snprintf(msg, sizeof msg, "%s 的 文本 分 必须在 0..59，实际是 %lld", nm, mi);
            hy_error(msg);
        }
        if (at < n && s[at] == ':') {   /* 秒可省略（ISO 8601 允许 hh:mm） */
            hy_dt_expect(s, n, at, ':', nm);
            at++;
            ss = hy_dt_digit(s, n, at, 2, nm);
            at += 2;
            if (ss > 59) {
                snprintf(msg, sizeof msg, "%s 的 文本 秒 必须在 0..59，实际是 %lld", nm, ss);
                hy_error(msg);
            }
            if (at < n && (s[at] == '.' || s[at] == ',')) {
                at++;
                long long begin = at;
                while (at < n && s[at] >= '0' && s[at] <= '9') at++;
                if (at - begin == 0) {
                    snprintf(msg, sizeof msg, "%s 的 文本 小数秒 至少要 1 位数字", nm);
                    hy_error(msg);
                }
                if (at - begin > 9) {
                    snprintf(msg, sizeof msg, "%s 的 文本 小数秒 最多 9 位，实际是 %lld 位", nm, at - begin);
                    hy_error(msg);
                }
            }
        }
        if (at < n) {
            char c0 = s[at];
            if (c0 == 'Z') {
                at++;
            } else if (c0 == '+' || c0 == '-') {
                long long sign = (c0 == '+') ? 1 : -1;
                at++;
                long long rest = n - at;
                long long oh = 0, om = 0;
                if (rest == 2) {
                    oh = hy_dt_digit(s, n, at, 2, nm);
                    at += 2;
                } else if (rest == 4) {
                    oh = hy_dt_digit(s, n, at, 2, nm);
                    om = hy_dt_digit(s, n, at + 2, 2, nm);
                    at += 4;
                } else if (rest == 5) {
                    oh = hy_dt_digit(s, n, at, 2, nm);
                    hy_dt_expect(s, n, at + 2, ':', nm);
                    om = hy_dt_digit(s, n, at + 3, 2, nm);
                    at += 5;
                } else {
                    snprintf(msg, sizeof msg, "%s 的 文本 偏移 长度只能是 2、4、5 位，实际是 %lld 位", nm, rest);
                    hy_error(msg);
                }
                if (oh > 23) {
                    snprintf(msg, sizeof msg, "%s 的 文本 偏移 时 必须在 0..23，实际是 %lld", nm, oh);
                    hy_error(msg);
                }
                if (om > 59) {
                    snprintf(msg, sizeof msg, "%s 的 文本 偏移 分 必须在 0..59，实际是 %lld", nm, om);
                    hy_error(msg);
                }
                off = sign * (oh * 60 + om);
            } else {
                snprintf(msg, sizeof msg, "%s 的 文本 第 %lld 个字符起无法识别，实际是 “%s”", nm, at + 1, s + at);
                hy_error(msg);
            }
        }
        if (at < n) {
            snprintf(msg, sizeof msg, "%s 的 文本 第 %lld 个字符起无法识别，实际是 “%s”", nm, at + 1, s + at);
            hy_error(msg);
        }
    }
    HyVal list = hy_list();
    hy_list_push(list, hy_int(y));
    hy_list_push(list, hy_int(m));
    hy_list_push(list, hy_int(d));
    hy_list_push(list, hy_int(hh));
    hy_list_push(list, hy_int(mi));
    hy_list_push(list, hy_int(ss));
    hy_list_push(list, hy_int(off));
    return list;
}

typedef struct { long long y, m, d, hh, mi, ss, off; } HyDT;

static HyDT hy_dt_seven(HyVal yv, HyVal mv, HyVal dv, HyVal hv, HyVal niv, HyVal sv, HyVal ov,
                        const char *nm) {
    HyDT t;
    char what[80], msg[240];
    t.y = hy_iso_year_arg(yv, nm, "年");
    snprintf(what, sizeof what, "%s 的 月", nm);
    t.m = hy_need_int(mv, what);
    if (t.m < 1 || t.m > 12) {
        snprintf(msg, sizeof msg, "%s 必须在 1..12，实际是 %lld", what, t.m);
        hy_error(msg);
    }
    snprintf(what, sizeof what, "%s 的 日", nm);
    t.d = hy_need_int(dv, what);
    long long last = hy_iso_month_days(t.y, t.m);
    if (t.d < 1 || t.d > last) {
        snprintf(msg, sizeof msg, "%s 超出该月天数 %lld，实际是 %lld", what, last, t.d);
        hy_error(msg);
    }
    snprintf(what, sizeof what, "%s 的 时", nm);
    t.hh = hy_need_int(hv, what);
    if (t.hh < 0 || t.hh > 23) {
        snprintf(msg, sizeof msg, "%s 必须在 0..23，实际是 %lld", what, t.hh);
        hy_error(msg);
    }
    snprintf(what, sizeof what, "%s 的 分", nm);
    t.mi = hy_need_int(niv, what);
    if (t.mi < 0 || t.mi > 59) {
        snprintf(msg, sizeof msg, "%s 必须在 0..59，实际是 %lld", what, t.mi);
        hy_error(msg);
    }
    snprintf(what, sizeof what, "%s 的 秒", nm);
    t.ss = hy_need_int(sv, what);
    if (t.ss < 0 || t.ss > 59) {
        snprintf(msg, sizeof msg, "%s 必须在 0..59，实际是 %lld", what, t.ss);
        hy_error(msg);
    }
    snprintf(what, sizeof what, "%s 的 偏移分钟", nm);
    t.off = hy_need_int(ov, what);
    if (t.off < -1439 || t.off > 1439) {
        snprintf(msg, sizeof msg, "%s 必须在 -1439..1439，实际是 %lld", what, t.off);
        hy_error(msg);
    }
    return t;
}

static HyVal hy_iso_datetime_text(HyVal yv, HyVal mv, HyVal dv, HyVal hv, HyVal niv, HyVal sv, HyVal ov) {
    HyDT t = hy_dt_seven(yv, mv, dv, hv, niv, sv, ov, "ISO时间文本");
    char buf[64];
    if (t.off == 0) {
        snprintf(buf, sizeof buf, "%04lld-%02lld-%02lldT%02lld:%02lld:%02lldZ",
                 t.y, t.m, t.d, t.hh, t.mi, t.ss);
    } else {
        long long abs_off = (t.off > 0) ? t.off : -t.off;
        snprintf(buf, sizeof buf, "%04lld-%02lld-%02lldT%02lld:%02lld:%02lld%c%02lld:%02lld",
                 t.y, t.m, t.d, t.hh, t.mi, t.ss, (t.off > 0 ? '+' : '-'), abs_off / 60, abs_off % 60);
    }
    return hy_str(buf);
}

static HyVal hy_iso_datetime_utc(HyVal yv, HyVal mv, HyVal dv, HyVal hv, HyVal niv, HyVal sv, HyVal ov) {
    HyDT t = hy_dt_seven(yv, mv, dv, hv, niv, sv, ov, "ISO时间转UTC");
    long long total = hy_iso_ord(t.y, t.m, t.d) * 86400 + t.hh * 3600 + t.mi * 60 + t.ss - t.off * 60;
    long long day = total / 86400;
    long long rem = total - day * 86400;      /* 余数恒为 0..86399，因为 day 是截断除法且 total ≥ 1 */
    if (day < 1 || day > 3652059) {
        hy_error("ISO时间转UTC 的结果 超出 1..9999 年 的范围");
    }
    long long y, m, d;
    hy_iso_ymd(day, &y, &m, &d);
    HyVal list = hy_list();
    hy_list_push(list, hy_int(y));
    hy_list_push(list, hy_int(m));
    hy_list_push(list, hy_int(d));
    hy_list_push(list, hy_int(rem / 3600));
    hy_list_push(list, hy_int((rem % 3600) / 60));
    hy_list_push(list, hy_int(rem % 60));
    return list;
}

/* ---------- T431：RFC 3986 百分号编码 / application/x-www-form-urlencoded ----------
 * 口径与解释器逐字对齐：unreserved = ALPHA / DIGIT / "-" / "." / "_" / "~" 不编码；
 * 其余字符按 UTF-8 逐字节编成大写 %XX；表单编码把空格写成 "+"；解码时 "+" 还原空格；
 * "%XX" 必须两位十六进制；解码结果必须是合法 UTF-8 且不含 U+0000。
 */
static int hy_url_unreserved(int ch) {
    if (ch >= 'A' && ch <= 'Z') return 1;
    if (ch >= 'a' && ch <= 'z') return 1;
    if (ch >= '0' && ch <= '9') return 1;
    return ch == '-' || ch == '.' || ch == '_' || ch == '~';
}

static int hy_url_hexval(int ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    return -1;
}

static void hy_url_put_encoded(HyBuf *b, const char *s, int plus_space) {
    static const char hexd[] = "0123456789ABCDEF";
    const unsigned char *p;
    for (p = (const unsigned char *)s; *p; ++p) {
        if (hy_url_unreserved((int)*p)) {
            hy_buf_putc(b, (char)*p);
        } else if (*p == ' ' && plus_space) {
            hy_buf_putc(b, '+');
        } else {
            hy_buf_putc(b, '%');
            hy_buf_putc(b, hexd[*p >> 4]);
            hy_buf_putc(b, hexd[*p & 15]);
        }
    }
}

static HyVal hy_url_encode(HyVal v) {
    const char *s = hy_need_str(v, "URL编码 的 文本");
    HyBuf b;
    hy_buf_init(&b);
    hy_url_put_encoded(&b, s, 0);
    HyVal r = hy_str(b.p);
    free(b.p);
    return r;
}

/* 解码一段（不跨 "&"，键和值各自一段）：plus_space=1 时 '+' 还原成空格 */
static char *hy_url_decode_seg(const char *s, size_t n, const char *nm, int plus_space, size_t base) {
    unsigned char *buf = (unsigned char *)malloc(n + 1);
    size_t o = 0, i = 0;
    char msg[300];
    if (!buf) hy_error("URL解码 缓冲区超出内存");
    while (i < n) {
        unsigned char c = (unsigned char)s[i];
        if (c == '%') {
            int h1 = (i + 1 < n) ? hy_url_hexval((int)(unsigned char)s[i + 1]) : -1;
            int h2 = (i + 2 < n) ? hy_url_hexval((int)(unsigned char)s[i + 2]) : -1;
            if (h1 < 0 || h2 < 0) {
                snprintf(msg, sizeof msg, "%s 的 文本 第 %lld 个字节起不是合法的 %%XX 转义",
                         nm, (long long)(base + i + 1));
                hy_error(msg);
            }
            buf[o++] = (unsigned char)(h1 * 16 + h2);
            i += 3;
        } else if (c == '+' && plus_space) {
            buf[o++] = ' ';
            ++i;
        } else {
            buf[o++] = c;
            ++i;
        }
    }
    buf[o] = 0;
    for (i = 0; i < o; ++i) {
        if (buf[i] == 0) {
            snprintf(msg, sizeof msg, "%s 的结果含 U+0000，汉言文本不支持", nm);
            hy_error(msg);
        }
    }
    if (!hy_utf8_valid(buf, (long long)o)) {
        snprintf(msg, sizeof msg, "%s 的结果不是合法的 UTF-8 序列", nm);
        hy_error(msg);
    }
    return (char *)buf;
}

static HyVal hy_url_decode(HyVal v) {
    const char *s = hy_need_str(v, "URL解码 的 文本");
    char *buf = hy_url_decode_seg(s, strlen(s), "URL解码", 0, 0);
    HyVal r = hy_str(buf);
    free(buf);
    return r;
}

static HyVal hy_form_encode(HyVal v) {
    const char *nm = "表单编码";
    HyBuf b;
    char what[240], msg[300];
    long long n, i;
    if (v.k != HY_LIST) hy_type_error("表单编码 的 键值表", "列表", v);
    n = v.u.l->len;
    hy_buf_init(&b);
    for (i = 0; i < n; ++i) {
        HyVal it = v.u.l->items[i];
        const char *k, *val;
        if (it.k != HY_LIST) {
            snprintf(msg, sizeof msg, "%s 的第 %lld 项 需要列表，实际是 %s", nm, i + 1, hy_type_name(it));
            hy_error(msg);
        }
        if (it.u.l->len != 2) {
            snprintf(msg, sizeof msg, "%s 的第 %lld 项 需要 2 个分量，实际是 %lld 个", nm, i + 1, it.u.l->len);
            hy_error(msg);
        }
        snprintf(what, sizeof what, "%s 的第 %lld 项的键", nm, i + 1);
        k = hy_need_str(it.u.l->items[0], what);
        snprintf(what, sizeof what, "%s 的第 %lld 项的值", nm, i + 1);
        val = hy_need_str(it.u.l->items[1], what);
        if (i > 0) hy_buf_putc(&b, '&');
        hy_url_put_encoded(&b, k, 1);
        hy_buf_putc(&b, '=');
        hy_url_put_encoded(&b, val, 1);
    }
    HyVal r = hy_str(b.p);
    free(b.p);
    return r;
}

static HyVal hy_form_decode(HyVal v) {
    const char *nm = "表单解码";
    const char *s = hy_need_str(v, "表单解码 的 文本");
    size_t n = strlen(s), i = 0;
    HyVal out = hy_list();
    char msg[300];
    if (n == 0) return out;
    while (1) {
        size_t j = i, eq = (size_t)-1;
        char *kb, *vb;
        HyVal pair, kt, vt;
        long long cnt = 0;
        while (j < n && s[j] != '&') {
            if (s[j] == '=' && eq == (size_t)-1) eq = j;
            ++j;
        }
        if (eq == (size_t)-1) {
            kb = hy_url_decode_seg(s + i, j - i, nm, 1, i);
            vb = hy_url_decode_seg("", 0, nm, 1, j);
        } else {
            kb = hy_url_decode_seg(s + i, eq - i, nm, 1, i);
            vb = hy_url_decode_seg(s + eq + 1, j - eq - 1, nm, 1, eq + 1);
        }
        {
            long long t;
            long long m = out.u.l->len;
            for (t = 0; t < m; ++t) {
                if (strcmp(out.u.l->items[t].u.l->items[0].u.s, kb) == 0) ++cnt;
            }
            if (cnt > 0) {
                snprintf(msg, sizeof msg, "%s 的 键 “%s” 出现了 %lld 次", nm, kb, cnt + 1);
                hy_error(msg);
            }
        }
        kt = hy_str(kb);
        vt = hy_str(vb);
        pair = hy_list();
        hy_list_push(pair, kt);
        hy_list_push(pair, vt);
        hy_list_push(out, pair);
        free(kb);
        free(vb);
        if (j >= n) break;
        i = j + 1;
        if (i == n) {   /* 末尾的 "&" 之后还有一个空段 */
            kb = hy_url_decode_seg("", 0, nm, 1, n);
            vb = hy_url_decode_seg("", 0, nm, 1, n);
            kt = hy_str(kb);
            vt = hy_str(vb);
            pair = hy_list();
            hy_list_push(pair, kt);
            hy_list_push(pair, vt);
            hy_list_push(out, pair);
            free(kb);
            free(vb);
            break;
        }
    }
    return out;
}

/* T434：URL 结构化解析（RFC 3986 附录 B）
 * 拆成七段 [协议, 用户信息, 主机, 端口, 路径, 查询, 片段]，缺的分量给空文本；
 * 协议与主机只做 ASCII 小写化，其余原样保留（路径/查询/片段不解百分号）；
 * 主机支持 "[IPv6]"；端口必须纯十进制数字，否则报错；URL请求目标 = 路径 + "?" + 查询。 */
static char *hy_url_slice(const char *s, size_t n) {
    char *r = (char *)malloc(n + 1);
    if (!r) hy_error("URL解析 缓冲区超出内存");
    memcpy(r, s, n);
    r[n] = 0;
    return r;
}

static void hy_url_lower_ascii(char *s) {
    for (; *s; ++s) if (*s >= 'A' && *s <= 'Z') *s = (char)(*s + 32);
}

static HyVal hy_url_parse_str(const char *s, const char *nm) {
    size_t n = strlen(s), i = 0, j, k;
    char *sch, *user, *host, *port, *path, *query, *frag;
    char msg[300];
    HyVal out;
    if (n > 0 && ((s[0] >= 'A' && s[0] <= 'Z') || (s[0] >= 'a' && s[0] <= 'z'))) {
        k = 1;
        while (k < n && ((s[k] >= 'A' && s[k] <= 'Z') || (s[k] >= 'a' && s[k] <= 'z') ||
                         (s[k] >= '0' && s[k] <= '9') || s[k] == '+' || s[k] == '-' || s[k] == '.')) ++k;
        if (k < n && s[k] == ':') {
            sch = hy_url_slice(s, k);
            hy_url_lower_ascii(sch);
            i = k + 1;
        } else {
            sch = hy_url_slice("", 0);
        }
    } else {
        sch = hy_url_slice("", 0);
    }
    if (n >= i + 2 && s[i] == '/' && s[i + 1] == '/') {
        size_t at = (size_t)-1, hs, he, rb, c;
        i += 2;
        j = i;
        while (j < n && s[j] != '/' && s[j] != '?' && s[j] != '#') ++j;
        for (k = i; k < j; ++k) if (s[k] == '@') at = k;
        if (at != (size_t)-1) {
            user = hy_url_slice(s + i, at - i);
            hs = at + 1;
        } else {
            user = hy_url_slice("", 0);
            hs = i;
        }
        he = j;
        if (hs < he && s[hs] == '[') {
            rb = hs;
            while (rb < he && s[rb] != ']') ++rb;
            if (rb >= he) {
                snprintf(msg, sizeof msg, "%s 的 主机 的 IPv6 字面量 缺少 “]”", nm);
                hy_error(msg);
            }
            host = hy_url_slice(s + hs + 1, rb - hs - 1);
            if (rb + 1 < he) {
                if (s[rb + 1] != ':') {
                    char *rest = hy_url_slice(s + rb + 1, he - rb - 1);
                    snprintf(msg, sizeof msg, "%s 的 主机 在 “]” 之后有多余内容 “%s”", nm, rest);
                    hy_error(msg);
                }
                port = hy_url_slice(s + rb + 2, he - rb - 2);
            } else {
                port = hy_url_slice("", 0);
            }
        } else {
            c = (size_t)-1;
            for (k = hs; k < he; ++k) if (s[k] == ':') c = k;
            if (c != (size_t)-1) {
                host = hy_url_slice(s + hs, c - hs);
                port = hy_url_slice(s + c + 1, he - c - 1);
            } else {
                host = hy_url_slice(s + hs, he - hs);
                port = hy_url_slice("", 0);
            }
        }
        for (k = 0; port[k]; ++k) {
            if (port[k] < '0' || port[k] > '9') {
                snprintf(msg, sizeof msg, "%s 的 端口 需要是数字，实际是 “%s”", nm, port);
                hy_error(msg);
            }
        }
        hy_url_lower_ascii(host);
        i = j;
    } else {
        user = hy_url_slice("", 0);
        host = hy_url_slice("", 0);
        port = hy_url_slice("", 0);
    }
    j = i;
    while (j < n && s[j] != '?' && s[j] != '#') ++j;
    path = hy_url_slice(s + i, j - i);
    i = j;
    if (i < n && s[i] == '?') {
        ++i;
        j = i;
        while (j < n && s[j] != '#') ++j;
        query = hy_url_slice(s + i, j - i);
        i = j;
    } else {
        query = hy_url_slice("", 0);
    }
    if (i < n && s[i] == '#') {
        frag = hy_url_slice(s + i + 1, n - i - 1);
    } else {
        frag = hy_url_slice("", 0);
    }
    out = hy_list();
    hy_list_push(out, hy_str(sch));
    hy_list_push(out, hy_str(user));
    hy_list_push(out, hy_str(host));
    hy_list_push(out, hy_str(port));
    hy_list_push(out, hy_str(path));
    hy_list_push(out, hy_str(query));
    hy_list_push(out, hy_str(frag));
    free(sch); free(user); free(host); free(port); free(path); free(query); free(frag);
    return out;
}

static HyVal hy_url_parse(HyVal v) {
    return hy_url_parse_str(hy_need_str(v, "URL解析 的 文本"), "URL解析");
}

static HyVal hy_url_request_target(HyVal v) {
    const char *nm = "URL请求目标";
    HyVal p = hy_url_parse_str(hy_need_str(v, "URL请求目标 的 文本"), nm);
    char msg[300];
    HyBuf b;
    if (p.u.l->items[6].u.s[0] != 0) {
        snprintf(msg, sizeof msg, "%s 的 片段 需要为空，实际是 “%s”", nm, p.u.l->items[6].u.s);
        hy_error(msg);
    }
    hy_buf_init(&b);
    if (p.u.l->items[4].u.s[0] == 0) hy_buf_puts(&b, "/");
    else hy_buf_puts(&b, p.u.l->items[4].u.s);
    if (p.u.l->items[5].u.s[0] != 0) {
        hy_buf_puts(&b, "?");
        hy_buf_puts(&b, p.u.l->items[5].u.s);
    }
    {
        HyVal r = hy_str(b.p);
        free(b.p);
        return r;
    }
}

/* T437 URL规范化（RFC 3986 §6.2 语法层规范化 + §5.2.4 去点段）
   协议/主机 ASCII 小写；百分号归一只解码 unreserved（字母数字与 - . _ ~），其余 %XX 大写保留；
   路径去点段；默认端口 http/ws 80、https/wss 443、ftp 21 逐字相等才丢；已知协议 + 有主机 + 空路径补 "/"；
   主机含 ":" 视为 IPv6 字面量补方括号；空查询/空片段的 ? / # 标记丢弃（分解不区分「没有」与「空」）。 */
static char *hy_url_pct_norm(const char *s) {
    size_t n = strlen(s), i = 0, k = 0;
    char *r = (char *)malloc(n + 1);
    if (!r) hy_error("URL规范化 缓冲区超出内存");
    while (i < n) {
        if (s[i] == '%' && i + 2 < n) {
            int a = hy_url_hexval((unsigned char)s[i + 1]);
            int b = hy_url_hexval((unsigned char)s[i + 2]);
            if (a >= 0 && b >= 0) {
                int v = a * 16 + b;
                if (v > 0 && v < 128 && hy_url_unreserved(v)) {
                    r[k++] = (char)v;
                } else {
                    r[k++] = '%';
                    r[k++] = (char)((s[i + 1] >= 'a' && s[i + 1] <= 'f') ? s[i + 1] - 32 : s[i + 1]);
                    r[k++] = (char)((s[i + 2] >= 'a' && s[i + 2] <= 'f') ? s[i + 2] - 32 : s[i + 2]);
                }
                i += 3;
                continue;
            }
        }
        r[k++] = s[i++];
    }
    r[k] = 0;
    return r;
}

static char *hy_url_rds(const char *path) {
    size_t m = strlen(path), i = 0, o = 0;
    char *b = hy_url_slice(path, m);
    char *out = (char *)malloc(m + 2);
    if (!out) hy_error("URL规范化 缓冲区超出内存");
    while (i < m) {
        if (m - i >= 3 && b[i] == '.' && b[i + 1] == '.' && b[i + 2] == '/') {
            i += 3;
        } else if (m - i >= 2 && b[i] == '.' && b[i + 1] == '/') {
            i += 2;
        } else if (m - i >= 3 && b[i] == '/' && b[i + 1] == '.' && b[i + 2] == '/') {
            i += 2;
        } else if (m - i == 2 && b[i] == '/' && b[i + 1] == '.') {
            out[o++] = '/'; i += 2;
        } else if (m - i >= 4 && b[i] == '/' && b[i + 1] == '.' && b[i + 2] == '.' && b[i + 3] == '/') {
            while (o > 0 && out[o - 1] != '/') --o;
            if (o > 0) --o;
            i += 3;
        } else if (m - i == 3 && b[i] == '/' && b[i + 1] == '.' && b[i + 2] == '.') {
            while (o > 0 && out[o - 1] != '/') --o;
            if (o > 0) --o;
            out[o++] = '/'; i += 3;
        } else if (m - i == 1 && b[i] == '.') {
            i += 1;
        } else if (m - i == 2 && b[i] == '.' && b[i + 1] == '.') {
            i += 2;
        } else {
            size_t k;
            if (b[i] == '/') {
                k = i + 1;
                while (k < m && b[k] != '/') ++k;
            } else {
                k = i;
                while (k < m && b[k] != '/') ++k;
            }
            while (i < k) out[o++] = b[i++];
        }
    }
    out[o] = 0;
    free(b);
    return out;
}

static HyVal hy_url_normalize(HyVal v) {
    const char *s = hy_need_str(v, "URL规范化 的 文本");
    HyVal p = hy_url_parse_str(s, "URL规范化");
    const char *sch = p.u.l->items[0].u.s;
    const char *port = p.u.l->items[3].u.s;
    static char def80[] = "80", def443[] = "443", def21[] = "21";
    const char *defp = NULL;
    char *user, *host, *path, *query, *frag;
    HyBuf b;
    HyVal r;
    size_t sn = strlen(s), first = 0;
    int has_auth = 0, keep_port;
    if (sch[0] != 0) {
        first = strlen(sch) + 1;
        if (first + 1 < sn && s[first] == '/' && s[first + 1] == '/') has_auth = 1;
    } else if (sn >= 2 && s[0] == '/' && s[1] == '/') {
        has_auth = 1;
    }
    user = hy_url_pct_norm(p.u.l->items[1].u.s);
    host = hy_url_pct_norm(p.u.l->items[2].u.s);
    hy_url_lower_ascii(host);
    path = hy_url_rds(hy_url_pct_norm(p.u.l->items[4].u.s));
    query = hy_url_pct_norm(p.u.l->items[5].u.s);
    frag = hy_url_pct_norm(p.u.l->items[6].u.s);
    if (sch[0] == 'h' && !strcmp(sch, "http")) defp = def80;
    else if (sch[0] == 'w' && !strcmp(sch, "ws")) defp = def80;
    else if (!strcmp(sch, "https")) defp = def443;
    else if (!strcmp(sch, "wss")) defp = def443;
    else if (sch[0] == 'f' && !strcmp(sch, "ftp")) defp = def21;
    keep_port = (port[0] != 0);
    if (defp && host[0] && !strcmp(port, defp)) keep_port = 0;
    if (defp && has_auth && host[0] && path[0] == 0) {
        free(path);
        path = hy_url_slice("/", 1);
    }
    hy_buf_init(&b);
    if (sch[0] != 0) {
        hy_buf_puts(&b, sch);
        hy_buf_putc(&b, ':');
    }
    if (has_auth) {
        hy_buf_puts(&b, "//");
        if (user[0] != 0) {
            hy_buf_puts(&b, user);
            hy_buf_putc(&b, '@');
        }
        if (strchr(host, ':')) {
            hy_buf_putc(&b, '[');
            hy_buf_puts(&b, host);
            hy_buf_putc(&b, ']');
        } else {
            hy_buf_puts(&b, host);
        }
        if (keep_port) {
            hy_buf_putc(&b, ':');
            hy_buf_puts(&b, port);
        }
    }
    hy_buf_puts(&b, path);
    if (query[0] != 0) {
        hy_buf_putc(&b, '?');
        hy_buf_puts(&b, query);
    }
    if (frag[0] != 0) {
        hy_buf_putc(&b, '#');
        hy_buf_puts(&b, frag);
    }
    r = hy_str(b.p);
    free(b.p);
    free(user); free(host); free(path); free(query); free(frag);
    return r;
}

/* ---- T440：IPv6 规范化（RFC 4291 §2.2 文本表示 / RFC 5952 §4.2 规范形式）
   口径与解释器 hanyan.py 的 _v6_* 逐字一致：
   1) 8 组 16 位十六进制，允许一个 "::" 压缩连续零组，最后一组可写点分 IPv4（展开成 2 组）；
   2) 不接受 "%zone" 作用域后缀；"::" 必须至少压缩掉一个分组；
   3) 输出全小写、组内去前导零、最长连续零段（≥2，并列取最左）压成 "::"，IPv4-mapped 不缩写。 */
static int hy_v6_hexval(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void hy_v6_onechar(const char *s, char *out) {
    unsigned char c = (unsigned char)s[0];
    int n = 1;
    if (c >= 0xF0u) n = 4;
    else if (c >= 0xE0u) n = 3;
    else if (c >= 0xC0u) n = 2;
    memcpy(out, s, (size_t)n);
    out[n] = 0;
}

static long hy_v6_group(const char *s, size_t n, int seq, const char *name) {
    char msg[512], ch[8];
    long v = 0;
    size_t i;
    int chars = 0;
    if (n == 0) {
        snprintf(msg, sizeof msg, "%s 的 地址 的第 %d 个分组 为空", name, seq);
        hy_error(msg);
    }
    for (i = 0; i < n; i++) if (((unsigned char)s[i] & 0xC0u) != 0x80u) chars++;
    if (chars > 4) {
        snprintf(msg, sizeof msg, "%s 的 地址 的第 %d 个分组 超过 4 位十六进制，实际是 “%.*s”",
                 name, seq, (int)n, s);
        hy_error(msg);
    }
    for (i = 0; i < n; i++) {
        int d = hy_v6_hexval((int)(unsigned char)s[i]);
        if (d < 0) {
            hy_v6_onechar(s + i, ch);
            snprintf(msg, sizeof msg, "%s 的 地址 的第 %d 个分组 含非法字符 “%s”", name, seq, ch);
            hy_error(msg);
        }
        v = v * 16 + d;
    }
    return v;
}

static void hy_v6_v4(const char *s, size_t n, long *out2, const char *name) {
    char msg[512], ch[8];
    long val[4];
    int duan = 1, k = 0;
    size_t i, p = 0;
    for (i = 0; i < n; i++) if (s[i] == '.') duan++;
    if (duan != 4) {
        snprintf(msg, sizeof msg, "%s 的 地址 的 IPv4 尾部 “%.*s” 需要 4 段，实际是 %d 段",
                 name, (int)n, s, duan);
        hy_error(msg);
    }
    while (k < 4) {
        size_t q = p, len;
        long v = 0;
        while (q < n && s[q] != '.') q++;
        len = q - p;
        if (len == 0) {
            snprintf(msg, sizeof msg, "%s 的 地址 的 IPv4 尾部 “%.*s” 的第 %d 段 为空",
                     name, (int)n, s, k + 1);
            hy_error(msg);
        }
        if (len > 1 && s[p] == '0') {
            snprintf(msg, sizeof msg, "%s 的 地址 的 IPv4 尾部 “%.*s” 的第 %d 段 有前导零",
                     name, (int)n, s, k + 1);
            hy_error(msg);
        }
        for (i = p; i < q; i++) {
            if (s[i] < '0' || s[i] > '9') {
                hy_v6_onechar(s + i, ch);
                snprintf(msg, sizeof msg, "%s 的 地址 的 IPv4 尾部 “%.*s” 的第 %d 段 含非法字符 “%s”",
                         name, (int)n, s, k + 1, ch);
                hy_error(msg);
            }
            v = v * 10 + (long)(s[i] - '0');
        }
        if (v > 255) {
            snprintf(msg, sizeof msg, "%s 的 地址 的 IPv4 尾部 “%.*s” 的第 %d 段 超过 255，实际是 %ld",
                     name, (int)n, s, k + 1, v);
            hy_error(msg);
        }
        val[k] = v;
        k++;
        p = q + 1;
    }
    out2[0] = (val[0] << 8) | val[1];
    out2[1] = (val[2] << 8) | val[3];
}

static void hy_v6_part(const char *p, size_t n, long *g, int *cnt, int seq0, int allow4, const char *name) {
    char msg[512];
    size_t i = 0;
    int local = 0;
    if (n == 0) return;
    while (i <= n) {
        size_t q = i, len;
        int seq = seq0 + local;
        while (q < n && p[q] != ':') q++;
        len = q - i;
        if (len == 0) {
            snprintf(msg, sizeof msg, "%s 的 地址 的第 %d 个分组 为空", name, seq);
            hy_error(msg);
        }
        if (q >= n && allow4 && memchr(p + i, '.', len) != NULL) {
            long two[2];
            hy_v6_v4(p + i, len, two, name);
            g[*cnt] = two[0];
            (*cnt)++;
            g[*cnt] = two[1];
            (*cnt)++;
        } else {
            g[*cnt] = hy_v6_group(p + i, len, seq, name);
            (*cnt)++;
        }
        local++;
        i = q + 1;
    }
}

static HyVal hy_v6_normalize(HyVal v) {
    const char *name = "IPv6规范化";
    const char *s = hy_need_str(v, "IPv6规范化 的 文本");
    char msg[512];
    long g[24], h[8];
    int cnt = 0, leftcnt, total, has = 0, dbl2 = 0, zero = 0, best = -1, blen = 0, i, j;
    size_t n = strlen(s), k, dbl = 0;
    const char *left, *right = NULL;
    size_t leftlen, rightlen = 0;
    HyBuf b;
    HyVal r;

    if (n == 0) {
        snprintf(msg, sizeof msg, "%s 的 地址 不能为空", name);
        hy_error(msg);
    }
    if (strchr(s, '%') != NULL) {
        snprintf(msg, sizeof msg, "%s 的 地址 不支持 “%%” 作用域后缀", name);
        hy_error(msg);
    }
    for (k = 0; k + 1 < n; ) {
        if (s[k] == ':' && s[k + 1] == ':') {
            if (dbl2 == 0) dbl = k;
            dbl2++;
            k += 2;
        } else {
            k++;
        }
    }
    if (dbl2 > 1) {
        snprintf(msg, sizeof msg, "%s 的 地址 含多个 “::”", name);
        hy_error(msg);
    }
    has = (dbl2 == 1);
    if (has) {
        left = s;
        leftlen = dbl;
        right = s + dbl + 2;
        rightlen = n - dbl - 2;
    } else {
        if (s[0] == ':') {
            snprintf(msg, sizeof msg, "%s 的 地址 不能以 “:” 开头", name);
            hy_error(msg);
        }
        if (s[n - 1] == ':') {
            snprintf(msg, sizeof msg, "%s 的 地址 不能以 “:” 结尾", name);
            hy_error(msg);
        }
        left = s;
        leftlen = n;
    }
    if (leftlen > 0) hy_v6_part(left, leftlen, g, &cnt, 1, has ? (rightlen == 0) : 1, name);
    leftcnt = cnt;
    if (has && rightlen > 0) hy_v6_part(right, rightlen, g, &cnt, leftcnt + 1, 1, name);
    total = cnt;
    if (total > 8) {
        snprintf(msg, sizeof msg, "%s 的 地址 的分组 超过 8 个，实际是 %d 个", name, total);
        hy_error(msg);
    }
    if (has) {
        if (total > 7) {
            snprintf(msg, sizeof msg, "%s 的 地址 的 “::” 必须至少压缩一个分组", name);
            hy_error(msg);
        }
        zero = 8 - total;
    } else {
        if (total != 8) {
            snprintf(msg, sizeof msg, "%s 的 地址 需要 8 个分组，实际是 %d 个", name, total);
            hy_error(msg);
        }
        zero = 0;
    }
    for (i = 0; i < leftcnt; i++) h[i] = g[i];
    for (j = 0; j < zero; j++) h[leftcnt + j] = 0;
    for (i = leftcnt; i < total; i++) h[zero + i] = g[i];

    for (i = 0; i < 8; ) {
        if (h[i] == 0) {
            j = i;
            while (j < 8 && h[j] == 0) j++;
            if (j - i > blen) { best = i; blen = j - i; }
            i = j;
        } else {
            i++;
        }
    }
    if (blen < 2) { best = -1; blen = 0; }
    hy_buf_init(&b);
    if (best < 0) {
        for (i = 0; i < 8; i++) {
            char tmp[24];
            if (i > 0) hy_buf_putc(&b, ':');
            snprintf(tmp, sizeof tmp, "%lx", h[i]);
            hy_buf_puts(&b, tmp);
        }
    } else {
        for (i = 0; i < best; i++) {
            char tmp[24];
            if (i > 0) hy_buf_putc(&b, ':');
            snprintf(tmp, sizeof tmp, "%lx", h[i]);
            hy_buf_puts(&b, tmp);
        }
        hy_buf_puts(&b, "::");
        for (i = best + blen; i < 8; i++) {
            char tmp[24];
            if (i > best + blen) hy_buf_putc(&b, ':');
            snprintf(tmp, sizeof tmp, "%lx", h[i]);
            hy_buf_puts(&b, tmp);
        }
    }
    r = hy_str(b.p);
    free(b.p);
    return r;
}

/* ---- T443：HTML 转义 / 反转义（WHATWG HTML Standard §13.2.5）
   转义口径与解释器 hanyan.py 的 _b_HTML转义 逐字一致（等价 CPython html.escape(s, quote=True)）：
   & < > " ' → &amp; &lt; &gt; &quot; &#x27;；
   反转义只认 amp/lt/gt/quot/apos/nbsp 六个命名实体与十进制 &#N; / 十六进制 &#xH; 数值字符引用，
   单遍扫描（&amp;lt; 只解一层），缺分号或实体名未知一律报错（不做浏览器的宽松补分号）。 */
static HyVal hy_html_escape(HyVal v) {
    const char *s = hy_need_str(v, "HTML转义 的 文本");
    HyBuf b;
    size_t i;
    HyVal r;
    hy_buf_init(&b);
    for (i = 0; s[i] != 0; i++) {
        switch (s[i]) {
        case '&': hy_buf_puts(&b, "&amp;"); break;
        case '<': hy_buf_puts(&b, "&lt;"); break;
        case '>': hy_buf_puts(&b, "&gt;"); break;
        case '"': hy_buf_puts(&b, "&quot;"); break;
        case '\'': hy_buf_puts(&b, "&#x27;"); break;
        default: hy_buf_putc(&b, s[i]);
        }
    }
    r = hy_str(b.p);
    free(b.p);
    return r;
}

static const char *hy_html_ent(const char *n, size_t len) {
    if (len == 3 && memcmp(n, "amp", 3) == 0) return "&";
    if (len == 2 && memcmp(n, "lt", 2) == 0) return "<";
    if (len == 2 && memcmp(n, "gt", 2) == 0) return ">";
    if (len == 4 && memcmp(n, "quot", 4) == 0) return "\"";
    if (len == 4 && memcmp(n, "apos", 4) == 0) return "'";
    if (len == 4 && memcmp(n, "nbsp", 4) == 0) return "\xc2\xa0";
    return NULL;
}

static long long hy_cp_count_range(const char *s, size_t len) {
    size_t k;
    long long c = 0;
    for (k = 0; k < len; k++) if (((unsigned char)s[k] & 0xC0u) != 0x80u) c++;
    return c;
}

static HyVal hy_html_unescape(HyVal v) {
    const char *name = "HTML反转义";
    const char *s = hy_need_str(v, "HTML反转义 的 文本");
    HyBuf b;
    char msg[512];
    size_t i = 0, n, j, len, k;
    long long pos = 0;
    HyVal r;
    hy_buf_init(&b);
    n = strlen(s);
    while (i < n) {
        unsigned char c = (unsigned char)s[i];
        if (c != '&') {
            hy_buf_putc(&b, (char)c);
            if ((c & 0xC0u) != 0x80u) pos++;
            i++;
            continue;
        }
        pos++;
        j = i + 1;
        while (j < n && s[j] != ';') j++;
        if (j >= n) {
            snprintf(msg, sizeof msg, "%s 的 文本 的第 %lld 个 “&” 之后没有 “;”", name, pos);
            hy_error(msg);
        }
        len = j - i - 1;
        if (len == 0) {
            snprintf(msg, sizeof msg, "%s 的 文本 的第 %lld 个 “&” 的实体名为空", name, pos);
            hy_error(msg);
        }
        if (s[i + 1] == '#') {
            int hex = 0;
            const char *dig = s + i + 2;
            size_t dlen = len - 1;
            long long val = 0, lim;
            char ch[8];
            if (dlen > 0 && (dig[0] == 'x' || dig[0] == 'X')) {
                hex = 1;
                dig++;
                dlen--;
            }
            if (dlen == 0) {
                snprintf(msg, sizeof msg, "%s 的 文本 的第 %lld 个 “&” 的数值字符引用 缺数字", name, pos);
                hy_error(msg);
            }
            lim = hex ? 6 : 8;
            if ((long long)dlen > lim) {
                snprintf(msg, sizeof msg, "%s 的 文本 的数值字符引用 “%.*s” 的位数 超过 %lld 位",
                         name, (int)len, s + i + 1, lim);
                hy_error(msg);
            }
            for (k = 0; k < dlen; k++) {
                if (hex) {
                    int d = hy_v6_hexval((int)(unsigned char)dig[k]);
                    if (d < 0) {
                        hy_v6_onechar(dig + k, ch);
                        snprintf(msg, sizeof msg, "%s 的 文本 的数值字符引用 “%.*s” 含非十六进制字符 “%s”",
                                 name, (int)len, s + i + 1, ch);
                        hy_error(msg);
                    }
                    val = val * 16 + d;
                } else {
                    if (dig[k] < '0' || dig[k] > '9') {
                        hy_v6_onechar(dig + k, ch);
                        snprintf(msg, sizeof msg, "%s 的 文本 的数值字符引用 “%.*s” 含非数字字符 “%s”",
                                 name, (int)len, s + i + 1, ch);
                        hy_error(msg);
                    }
                    val = val * 10 + (long long)(dig[k] - '0');
                }
            }
            if (val < 1 || val > 1114111) {
                snprintf(msg, sizeof msg, "%s 的 文本 的数值字符引用 “%.*s” 的码点超出范围，实际是 %lld",
                         name, (int)len, s + i + 1, val);
                hy_error(msg);
            }
            if (val >= 55296 && val <= 57343) {
                snprintf(msg, sizeof msg, "%s 的 文本 的数值字符引用 “%.*s” 的码点落在代理区，实际是 %lld",
                         name, (int)len, s + i + 1, val);
                hy_error(msg);
            }
            {
                unsigned char ub[8];
                long long w = hy_utf8_encode((unsigned)val, ub), q;
                for (q = 0; q < w; q++) hy_buf_putc(&b, (char)ub[q]);
            }
        } else {
            const char *rep = hy_html_ent(s + i + 1, len);
            if (!rep) {
                snprintf(msg, sizeof msg, "%s 的 文本 的实体名 “%.*s” 未知", name, (int)len, s + i + 1);
                hy_error(msg);
            }
            hy_buf_puts(&b, rep);
        }
        pos += hy_cp_count_range(s + i + 1, len) + 1;
        i = j + 1;
    }
    r = hy_str(b.p);
    free(b.p);
    return r;
}

/* 截断文件(路径, 长)：截到指定字节长度（更长则补零），返回新长度 */static HyVal hy_truncate_file_fn(HyVal p, HyVal n) {
    const char *path = hy_need_str(p, "截断文件 的路径");
    long long ln = hy_need_int(n, "截断文件 的长度");
    if (ln < 0) {
        char msg[200];
        snprintf(msg, sizeof msg, "截断文件 的长度不能为负数，实际是 %lld", ln);
        hy_error(msg);
    }
    FILE *f = fopen(path, "r+b");
    if (!f) {
        char msg[512];
        snprintf(msg, sizeof msg, "截断文件 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    if (ftruncate(fileno(f), (off_t)ln) != 0) {
        char msg[512];
        snprintf(msg, sizeof msg, "截断文件 “%s” 失败：%s", path, strerror(errno));
        fclose(f);
        hy_error(msg);
    }
    long long size = 0;
    if (fseek(f, 0, SEEK_END) == 0) size = (long long)ftell(f);
    fclose(f);
    return hy_int(size);
}

static HyVal hy_listdir_fn(HyVal p) {
    const char *path = hy_need_str(p, "列目录 的路径");
    DIR *d = opendir(path);
    if (!d) {
        char msg[400];
        snprintf(msg, sizeof msg, "列目录 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    HyVal out = hy_list();
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        hy_list_push(out, hy_str(e->d_name));
    }
    closedir(d);
    /* 与 Python sorted() 同序：UTF-8 字节序即码点序 */
    for (long long i = 1; i < out.u.l->len; ++i) {
        HyVal cur = out.u.l->items[i];
        long long j = i - 1;
        while (j >= 0 && strcmp(out.u.l->items[j].u.s, cur.u.s) > 0) {
            out.u.l->items[j + 1] = out.u.l->items[j];
            --j;
        }
        out.u.l->items[j + 1] = cur;
    }
    return out;
}

/* T604：目录项(路径) -> [[名, 类型, 字节, 修改秒], …]
   一次系统调用面拿全，省 IDE 项目树逐项 stat。口径：
   1) 排序与 列目录 同序（UTF-8 字节序即码点序）
   2) 类型 文件/目录/其他 按 lstat 分类（符号链接算「其他」，不跟随）
   3) 字节：文件取 st_size，目录固定 0（各平台目录大小无意义），其他取 lstat 大小
   4) 修改秒 = (整数)st_mtime
   5) 不存在 → 「目录项 “X” 失败：不存在」；不是目录 → 「目录项 “X” 失败：不是目录」 */
static HyVal hy_listdir_entries(HyVal p) {
    const char *path = hy_need_str(p, "目录项 的路径");
    struct stat st;
    if (stat(path, &st) != 0) {
        char msg[600];
        if (errno == ENOENT) snprintf(msg, sizeof msg, "目录项 “%s” 失败：不存在", path);
        else snprintf(msg, sizeof msg, "目录项 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    if (!S_ISDIR(st.st_mode)) {
        char msg[600];
        snprintf(msg, sizeof msg, "目录项 “%s” 失败：不是目录", path);
        hy_error(msg);
    }
    DIR *d = opendir(path);
    if (!d) {
        char msg[600];
        snprintf(msg, sizeof msg, "目录项 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    long long n = 0, cap = 16;
    char **names = (char **)hy_alloc(sizeof(char *) * (size_t)cap);
    if (!names) { closedir(d); hy_error("内存不足"); }
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        if (n == cap) {
            cap *= 2;
            char **nn = (char **)hy_alloc(sizeof(char *) * (size_t)cap);
            if (!nn) { closedir(d); hy_error("内存不足"); }
            memcpy(nn, names, sizeof(char *) * (size_t)n);
            names = nn;
        }
        names[n] = hy_strdup(e->d_name);
        n++;
    }
    closedir(d);
    for (long long i = 1; i < n; ++i) {
        char *cur = names[i];
        long long j = i - 1;
        while (j >= 0 && strcmp(names[j], cur) > 0) { names[j + 1] = names[j]; --j; }
        names[j + 1] = cur;
    }
    HyVal out = hy_list();
    long long plen = (long long)strlen(path);
    for (long long i = 0; i < n; ++i) {
        char full[8192];
        if (plen > 0 && path[plen - 1] == '/')
            snprintf(full, sizeof full, "%s%s", path, names[i]);
        else
            snprintf(full, sizeof full, "%s/%s", path, names[i]);
        struct stat es;
        const char *kind = "其他";
        long long size = 0, mtime = 0;
        if (lstat(full, &es) == 0) {
            if (S_ISREG(es.st_mode)) { kind = "文件"; size = (long long)es.st_size; }
            else if (S_ISDIR(es.st_mode)) { kind = "目录"; size = 0; }
            else size = (long long)es.st_size;
            mtime = (long long)es.st_mtime;
        }
        HyVal row = hy_list();
        hy_list_push(row, hy_str(names[i]));
        hy_list_push(row, hy_str(kind));
        hy_list_push(row, hy_int(size));
        hy_list_push(row, hy_int(mtime));
        hy_list_push(out, row);
    }
    return out;
}

static void hy_json_string(HyBuf *b, const char *s) {
    hy_buf_putc(b, '"');
    for (const unsigned char *p = (const unsigned char *)s; *p; ++p) {
        unsigned char c = *p;
        if (c == '"') hy_buf_puts(b, "\\\"");
        else if (c == '\\') hy_buf_puts(b, "\\\\");
        else if (c == '\b') hy_buf_puts(b, "\\b");
        else if (c == '\f') hy_buf_puts(b, "\\f");
        else if (c == '\n') hy_buf_puts(b, "\\n");
        else if (c == '\r') hy_buf_puts(b, "\\r");
        else if (c == '\t') hy_buf_puts(b, "\\t");
        else if (c < 0x20) {
            char esc[8];
            snprintf(esc, sizeof esc, "\\u%04x", (unsigned)c);
            hy_buf_puts(b, esc);
        } else hy_buf_putc(b, (char)c);
    }
    hy_buf_putc(b, '"');
}

static void hy_json_indent(HyBuf *b, int n) { for (int i = 0; i < n; ++i) hy_buf_putc(b, ' '); }

static void hy_json_emit(HyBuf *b, HyVal v, int ind);

static void hy_json_key(HyBuf *b, HyVal k) {
    if (k.k == HY_STR) { hy_json_string(b, k.u.s); return; }
    if (k.k == HY_INT) { char t[32]; snprintf(t, sizeof t, "%lld", k.u.i); hy_json_string(b, t); return; }
    if (k.k == HY_BOOL) { hy_json_string(b, k.u.b ? "true" : "false"); return; }
    if (k.k == HY_NIL) { hy_json_string(b, "null"); return; }
    char *t = hy_to_text(k);
    hy_json_string(b, t);
    free(t);
}

static void hy_json_emit(HyBuf *b, HyVal v, int ind) {
    char num[200];
    switch (v.k) {
    case HY_NIL: hy_buf_puts(b, "null"); return;
    case HY_BOOL: hy_buf_puts(b, v.u.b ? "true" : "false"); return;
    case HY_INT:
        snprintf(num, sizeof num, "%lld", v.u.i);
        hy_buf_puts(b, num);
        return;
    case HY_DEC:
        hy_dec_format_full(num, sizeof num, v.u.d);
        hy_buf_puts(b, num);
        return;
    case HY_STR:
        hy_json_string(b, v.u.s);
        return;
    case HY_LIST: {
        if (v.u.l->len == 0) { hy_buf_puts(b, "[]"); return; }
        hy_buf_putc(b, '[');
        for (long long i = 0; i < v.u.l->len; ++i) {
            if (i) hy_buf_putc(b, ',');
            hy_buf_putc(b, '\n');
            hy_json_indent(b, ind + 2);
            hy_json_emit(b, v.u.l->items[i], ind + 2);
        }
        hy_buf_putc(b, '\n');
        hy_json_indent(b, ind);
        hy_buf_putc(b, ']');
        return;
    }
    case HY_DICT: {
        if (v.u.dc->len == 0) { hy_buf_puts(b, "{}"); return; }
        hy_buf_putc(b, '{');
        for (long long i = 0; i < v.u.dc->len; ++i) {
            if (i) hy_buf_putc(b, ',');
            hy_buf_putc(b, '\n');
            hy_json_indent(b, ind + 2);
            hy_json_key(b, v.u.dc->items[i].key);
            hy_buf_puts(b, ": ");
            hy_json_emit(b, v.u.dc->items[i].val, ind + 2);
        }
        hy_buf_putc(b, '\n');
        hy_json_indent(b, ind);
        hy_buf_putc(b, '}');
        return;
    }
    case HY_FUNC:
        hy_error("函数 不能生成 JSON");
    }
}

static HyVal hy_json_generate(HyVal v) {
    HyBuf b; hy_buf_init(&b);
    hy_json_emit(&b, v, 0);
    return hy_str_own(b.p);
}

typedef struct { const char *s; size_t i; } HyJIn;

static void hy_jws(HyJIn *in) {
    while (in->s[in->i] == ' ' || in->s[in->i] == '\t' || in->s[in->i] == '\n' || in->s[in->i] == '\r') ++in->i;
}
static void hy_jfail(HyJIn *in, const char *why) {
    char msg[256];
    snprintf(msg, sizeof msg, "JSON 格式有误：%s（第 %zu 字节）", why, in->i);
    hy_error(msg);
}
static HyVal hy_jvalue(HyJIn *in, int depth);

static int hy_jhex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static char *hy_jstring(HyJIn *in) {
    if (in->s[in->i] != '"') hy_jfail(in, "应为字符串");
    ++in->i;
    HyBuf b; hy_buf_init(&b);
    while (in->s[in->i] && in->s[in->i] != '"') {
        char c = in->s[in->i];
        if (c == '\\') {
            ++in->i;
            char e = in->s[in->i];
            if (!e) hy_jfail(in, "转义没有收尾");
            ++in->i;
            if (e == '"') hy_buf_putc(&b, '"');
            else if (e == '\\') hy_buf_putc(&b, '\\');
            else if (e == '/') hy_buf_putc(&b, '/');
            else if (e == 'b') hy_buf_putc(&b, '\b');
            else if (e == 'f') hy_buf_putc(&b, '\f');
            else if (e == 'n') hy_buf_putc(&b, '\n');
            else if (e == 'r') hy_buf_putc(&b, '\r');
            else if (e == 't') hy_buf_putc(&b, '\t');
            else if (e == 'u') {
                unsigned cp = 0;
                for (int k = 0; k < 4; ++k) {
                    int h = hy_jhex(in->s[in->i]);
                    if (h < 0) hy_jfail(in, "\\u 需要四位十六进制");
                    cp = cp * 16u + (unsigned)h;
                    ++in->i;
                }
                if (cp >= 0xD800u && cp <= 0xDBFFu && in->s[in->i] == '\\' && in->s[in->i + 1] == 'u') {
                    size_t save = in->i;
                    in->i += 2;
                    unsigned lo = 0;
                    int ok = 1;
                    for (int k = 0; k < 4; ++k) {
                        int h = hy_jhex(in->s[in->i]);
                        if (h < 0) { ok = 0; break; }
                        lo = lo * 16u + (unsigned)h;
                        ++in->i;
                    }
                    if (ok && lo >= 0xDC00u && lo <= 0xDFFFu)
                        cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
                    else in->i = save;
                }
                hy_buf_utf8(&b, cp);
            } else hy_jfail(in, "不认识的转义");
        } else {
            if ((unsigned char)c < 0x20) hy_jfail(in, "字符串里有未转义的控制字符");
            hy_buf_putc(&b, c);
            ++in->i;
        }
    }
    if (in->s[in->i] != '"') hy_jfail(in, "字符串没有收尾");
    ++in->i;
    return b.p;
}

/* 把带小数点/指数的 JSON 数字规范成普通十进制串（供定点解析） */
static char *hy_jplain_number(const char *tok) {
    const char *p = tok;
    int neg = 0;
    if (*p == '-') { neg = 1; ++p; }
    char digits[600];
    int dn = 0, frac = 0;
    while (*p >= '0' && *p <= '9') { if (dn < 560) digits[dn++] = *p; ++p; }
    if (*p == '.') {
        ++p;
        while (*p >= '0' && *p <= '9') { if (dn < 560) { digits[dn++] = *p; ++frac; } ++p; }
    }
    long long ex = 0;
    if (*p == 'e' || *p == 'E') {
        ++p;
        int eneg = 0;
        if (*p == '+' || *p == '-') { eneg = (*p == '-'); ++p; }
        while (*p >= '0' && *p <= '9') {
            ex = ex * 10 + (*p - '0');
            if (ex > 400) hy_error("JSON 数字超出范围");
            ++p;
        }
        if (eneg) ex = -ex;
    }
    long long dot = (long long)dn - frac + ex;   /* 小数点位于第 dot 位 */
    HyBuf b; hy_buf_init(&b);
    if (neg) hy_buf_putc(&b, '-');
    if (dot <= 0) {
        hy_buf_puts(&b, "0.");
        for (long long k = 0; k < -dot; ++k) hy_buf_putc(&b, '0');
        for (int k = 0; k < dn; ++k) hy_buf_putc(&b, digits[k]);
    } else if (dot >= dn) {
        for (int k = 0; k < dn; ++k) hy_buf_putc(&b, digits[k]);
        for (long long k = dn; k < dot; ++k) hy_buf_putc(&b, '0');
    } else {
        for (int k = 0; k < (int)dot; ++k) hy_buf_putc(&b, digits[k]);
        hy_buf_putc(&b, '.');
        for (int k = (int)dot; k < dn; ++k) hy_buf_putc(&b, digits[k]);
    }
    return b.p;
}

static HyVal hy_jnumber(HyJIn *in) {
    size_t start = in->i;
    if (in->s[in->i] == '-') ++in->i;
    if (!(in->s[in->i] >= '0' && in->s[in->i] <= '9')) hy_jfail(in, "数字格式不对");
    while (in->s[in->i] >= '0' && in->s[in->i] <= '9') ++in->i;
    int fractional = 0;
    if (in->s[in->i] == '.') {
        fractional = 1; ++in->i;
        if (!(in->s[in->i] >= '0' && in->s[in->i] <= '9')) hy_jfail(in, "小数点后没有数字");
        while (in->s[in->i] >= '0' && in->s[in->i] <= '9') ++in->i;
    }
    if (in->s[in->i] == 'e' || in->s[in->i] == 'E') {
        fractional = 1; ++in->i;
        if (in->s[in->i] == '+' || in->s[in->i] == '-') ++in->i;
        if (!(in->s[in->i] >= '0' && in->s[in->i] <= '9')) hy_jfail(in, "指数没有数字");
        while (in->s[in->i] >= '0' && in->s[in->i] <= '9') ++in->i;
    }
    size_t n = in->i - start;
    char *tok = (char *)hy_alloc(n + 1);
    memcpy(tok, in->s + start, n); tok[n] = 0;
    if (!fractional) {
        errno = 0;
        long long x = strtoll(tok, NULL, 10);
        if (errno != ERANGE) { free(tok); return hy_int(x); }
    }
    char *plain = hy_jplain_number(tok);
    HyVal out = hy_dec_parse(plain);
    free(plain); free(tok);
    return out;
}

static HyVal hy_jvalue(HyJIn *in, int depth) {
    if (depth > 200) hy_jfail(in, "嵌套太深");
    hy_jws(in);
    char c = in->s[in->i];
    if (c == 0) hy_jfail(in, "内容意外结束");
    if (c == '"') return hy_str_own(hy_jstring(in));
    if (c == '-' || (c >= '0' && c <= '9')) return hy_jnumber(in);
    if (c == '[') {
        ++in->i;
        HyVal out = hy_list();
        hy_jws(in);
        if (in->s[in->i] == ']') { ++in->i; return out; }
        while (1) {
            HyVal item = hy_jvalue(in, depth + 1);
            hy_list_push(out, item);
            hy_jws(in);
            if (in->s[in->i] == ',') { ++in->i; continue; }
            if (in->s[in->i] == ']') { ++in->i; return out; }
            hy_jfail(in, "数组应以 , 或 ] 收尾");
        }
    }
    if (c == '{') {
        ++in->i;
        HyVal out = hy_dict();
        hy_jws(in);
        if (in->s[in->i] == '}') { ++in->i; return out; }
        while (1) {
            hy_jws(in);
            if (in->s[in->i] != '"') hy_jfail(in, "键必须是字符串");
            char *key = hy_jstring(in);
            hy_jws(in);
            if (in->s[in->i] != ':') hy_jfail(in, "键后应为冒号");
            ++in->i;
            HyVal val = hy_jvalue(in, depth + 1);
            hy_dict_set(out, hy_str_own(key), val);
            hy_jws(in);
            if (in->s[in->i] == ',') { ++in->i; continue; }
            if (in->s[in->i] == '}') { ++in->i; return out; }
            hy_jfail(in, "对象应以 , 或 } 收尾");
        }
    }
    if (c == 't' && strncmp(in->s + in->i, "true", 4) == 0) { in->i += 4; return hy_bool(1); }
    if (c == 'f' && strncmp(in->s + in->i, "false", 5) == 0) { in->i += 5; return hy_bool(0); }
    if (c == 'n' && strncmp(in->s + in->i, "null", 4) == 0) { in->i += 4; return hy_nil(); }
    hy_jfail(in, "不是合法的 JSON 值");
    return hy_nil();
}

static HyVal hy_json_parse(HyVal text) {
    if (text.k != HY_STR) hy_error("解析JSON 的文本 需要文本");
    HyJIn in; in.s = text.u.s; in.i = 0;
    HyVal v = hy_jvalue(&in, 0);
    hy_jws(&in);
    if (in.s[in.i] != 0) hy_jfail(&in, "末尾还有多余内容");
    return v;
}

/* ---------- 流式读取（T88）：逐行 / 逐项读，不把整个文件载入内存 ----------
 * 句柄：字典 {"读句柄": id}，与套接字同构；真实 FILE* 存在固定表里（64 槽，编号不复用）。
 * 打开读(路径) / 读一行(句柄) / 读JSON项(句柄) / 关闭读(句柄) */
#define HY_RD_MAX 64
static FILE *hy_rd_f_[HY_RD_MAX];
static long long hy_rd_on_[HY_RD_MAX];
static long long hy_rd_id_ = 1;
static int hy_rd_started_[HY_RD_MAX];
static int hy_rd_end_[HY_RD_MAX];

static HyVal hy_rd_handle(long long id) {
    HyVal h = hy_dict();
    hy_dict_set(h, hy_str("读句柄"), hy_int(id));
    return h;
}

static int hy_rd_ws(int c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

static int hy_rd_slot(HyVal v, const char *what) {
    if (v.k != HY_DICT) hy_type_error(what, "读取句柄", v);
    if (!hy_dict_has(v, hy_str("读句柄"))) hy_type_error(what, "读取句柄", v);
    HyVal k = hy_dict_get(v, hy_str("读句柄"));
    if (k.k != HY_INT) hy_type_error(what, "读取句柄", v);
    long long id = k.u.i;
    if (id >= 1 && id <= HY_RD_MAX && hy_rd_on_[id - 1] == id) return (int)(id - 1);
    char msg[200];
    snprintf(msg, sizeof msg, "读取句柄无效或已关闭：%lld", id);
    hy_error(msg);
    return -1;
}

static HyVal hy_open_read(HyVal p) {
    const char *path = hy_need_path(p, "打开读 的路径");
    FILE *f = fopen(path, "rb");
    if (!f) {
        char msg[512];
        snprintf(msg, sizeof msg, "打开读 “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    if (hy_rd_id_ > HY_RD_MAX) {
        fclose(f);
        hy_error("读取句柄数量超过上限 64");
    }
    long long id = hy_rd_id_++;
    hy_rd_f_[id - 1] = f;
    hy_rd_on_[id - 1] = id;
    hy_rd_started_[id - 1] = 0;
    hy_rd_end_[id - 1] = 0;
    return hy_rd_handle(id);
}

static HyVal hy_read_line(HyVal hv) {
    int slot = hy_rd_slot(hv, "读一行 的读取句柄");
    char *buf = NULL;
    size_t cap = 0;
    ssize_t got = getline(&buf, &cap, hy_rd_f_[slot]);
    if (got < 0) { free(buf); return hy_nil(); }
    while (got > 0 && (buf[got - 1] == '\n' || buf[got - 1] == '\r')) buf[--got] = 0;
    HyVal r = hy_str(buf);
    free(buf);
    return r;
}

static HyVal hy_json_item(HyVal hv) {
    int slot = hy_rd_slot(hv, "读JSON项 的读取句柄");
    FILE *f = hy_rd_f_[slot];
    if (hy_rd_end_[slot]) return hy_nil();
    int c;
    if (!hy_rd_started_[slot]) {
        do { c = fgetc(f); } while (c != EOF && hy_rd_ws(c));
        if (c == EOF) hy_error("读JSON项 的流在数组开始前结束");
        if (c != '[') hy_error("读JSON项 需要 JSON 数组（首字符应为 “[”）");
        hy_rd_started_[slot] = 1;
    }
    for (;;) {
        c = fgetc(f);
        if (c == EOF) return hy_nil();
        if (c == ']') { hy_rd_end_[slot] = 1; return hy_nil(); }
        if (c == ',' || hy_rd_ws(c)) continue;
        break;
    }
    HyBuf bs; hy_buf_init(&bs);
    hy_buf_putc(&bs, (char)c);
    int depth = 0, in_str = 0, esc = 0;
    if (c == '"') in_str = 1;
    else if (c == '{' || c == '[') depth = 1;
    if (in_str || depth > 0) {
        for (;;) {
            c = fgetc(f);
            if (c == EOF) hy_error("读JSON项 的流意外结束");
            hy_buf_putc(&bs, (char)c);
            if (in_str) {
                if (esc) esc = 0;
                else if (c == '\\') esc = 1;
                else if (c == '"') {
                    in_str = 0;
                    if (depth == 0) break;
                }
            } else {
                if (c == '"') in_str = 1;
                else if (c == '{' || c == '[') ++depth;
                else if (c == '}' || c == ']') {
                    --depth;
                    if (depth == 0) break;
                }
            }
        }
    } else {
        for (;;) {
            c = fgetc(f);
            if (c == EOF) break;
            if (c == ']') { hy_rd_end_[slot] = 1; break; }
            if (c == ',' || hy_rd_ws(c)) break;
            hy_buf_putc(&bs, (char)c);
        }
    }
    HyVal text = hy_str_own(bs.p);
    return hy_json_parse(text);
}

static HyVal hy_close_read(HyVal hv) {
    int slot = hy_rd_slot(hv, "关闭读 的读取句柄");
    fclose(hy_rd_f_[slot]);
    hy_rd_f_[slot] = NULL;
    hy_rd_on_[slot] = 0;
    return hy_nil();
}

/* ---------- CSV ---------- */
static HyVal hy_csv_read(HyVal p) {
    const char *path = hy_need_path(p, "读取CSV 的路径");
    char *text = hy_file_slurp(path, NULL);
    if (!text) {
        char msg[512];
        snprintf(msg, sizeof msg, "读取CSV “%s” 失败：%s", path, strerror(errno));
        hy_error(msg);
    }
    HyVal rows = hy_list();
    const char *s = text;
    size_t i = 0, n = strlen(text);
    while (i < n) {
        if (s[i] == '\r' || s[i] == '\n') {          /* 空行 → 空记录，与 csv.reader 一致 */
            hy_list_push(rows, hy_list());
            if (s[i] == '\r' && s[i + 1] == '\n') ++i;
            ++i;
            continue;
        }
        HyVal row = hy_list();
        while (1) {
            HyBuf f; hy_buf_init(&f);
            if (s[i] == '"') {
                ++i;
                while (i < n) {
                    if (s[i] == '"') {
                        if (s[i + 1] == '"') { hy_buf_putc(&f, '"'); i += 2; }
                        else { ++i; break; }
                    } else { hy_buf_putc(&f, s[i]); ++i; }
                }
            } else {
                while (i < n && s[i] != ',' && s[i] != '\r' && s[i] != '\n') { hy_buf_putc(&f, s[i]); ++i; }
            }
            hy_list_push(row, hy_str_own(f.p));
            if (i < n && s[i] == ',') { ++i; continue; }
            break;
        }
        hy_list_push(rows, row);
        if (i < n) {
            if (s[i] == '\r' && s[i + 1] == '\n') i += 2;
            else ++i;
        }
    }
    free(text);
    return rows;
}

static void hy_csv_field(HyBuf *b, const char *s) {
    int quote = 0;
    for (const char *p = s; *p; ++p)
        if (*p == ',' || *p == '"' || *p == '\r' || *p == '\n') { quote = 1; break; }
    if (!quote) { hy_buf_puts(b, s); return; }
    hy_buf_putc(b, '"');
    for (const char *p = s; *p; ++p) {
        if (*p == '"') hy_buf_putc(b, '"');
        hy_buf_putc(b, *p);
    }
    hy_buf_putc(b, '"');
}

static HyVal hy_csv_write(HyVal p, HyVal rows) {
    const char *path = hy_need_path(p, "写入CSV 的路径");
    if (rows.k != HY_LIST) hy_error("写入CSV 的数据 需要列表");
    HyBuf b; hy_buf_init(&b);
    for (long long i = 0; i < rows.u.l->len; ++i) {
        HyVal row = rows.u.l->items[i];
        if (row.k != HY_LIST) hy_error("写入CSV 的每一行都应该是列表");
        for (long long j = 0; j < row.u.l->len; ++j) {
            if (j) hy_buf_putc(&b, ',');
            char *t = hy_to_text(row.u.l->items[j]);
            hy_csv_field(&b, t);
            free(t);
        }
        hy_buf_puts(&b, "\r\n");
    }
    hy_file_dump(path, b.p, "写入CSV");
    free(b.p);
    return hy_nil();
}

#endif
