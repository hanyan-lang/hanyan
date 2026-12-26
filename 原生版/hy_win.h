/* 汉言原生运行时 · Windows 平台层 hy_win.h
 *
 * 目的：让 hy_rt.h 在 Windows（PE32+ .exe）上也能编译运行，不依赖任何第三方库。
 * 做法：把 POSIX 那套接口在 Windows 上用 Win32 API 实现一遍，签名与 Linux 版保持一致，
 *       这样 hy_rt.h 主体代码零改动（只在包含头文件处按平台分叉）。
 *
 * 覆盖层级（2026-12-10 起，逐步补齐）：
 *   第一层（已支持）：文本/数值/列表/字典/文件读写/目录遍历/时间/正则式字符串操作/报错退出
 *   第二层（已支持）：互斥锁、条件变量、线程、文件锁、纳秒睡眠、终端判断
 *   第三层（未支持，调用时报“Windows 版暂不支持”）：运行命令、管道、启动进程、socket 网络
 *
 * 交叉编译：用 zig（官方发行版）的 `zig cc -target x86_64-windows-gnu`，产物是真正的 PE32+。
 */
#ifndef HY_WIN_H
#define HY_WIN_H

#ifndef _WIN32
#error "hy_win.h 只在 Windows 目标下使用"
#endif

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <io.h>
#include <direct.h>
#include <process.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <fcntl.h>
#include <errno.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#include <tlhelp32.h>

#ifndef EWOULDBLOCK
#define EWOULDBLOCK EAGAIN
#endif

/* ------------------------------------------------- UTF-8 路径层（T763，2026-12-19）
 *
 * 问题：Windows 的 ANSI 版文件接口（fopen / stat / FindFirstFileA / _mkdir …）按系统
 * 代码页解释路径，简体中文机器上是 GBK；而汉言源码里的路径字符串一律是 UTF-8。
 * 于是「引用 "工具库.han"」这类含中文文件名的引用永远报“找不到要引用的文件”。
 *
 * 做法：所有路径先按 UTF-8 转成宽字符，再调同名宽字符 API（_wfopen / _wstat64 /
 * FindFirstFileW / _wmkdir …）；目录项回传时把宽字符转回 UTF-8，保持语言内部口径统一。
 * 只在 Windows 生效，Linux 侧行为一个字节都不变。
 */
#include <wchar.h>

/* UTF-8 → 宽字符；不是合法 UTF-8 时退回系统代码页（兼容老 .bat 里 GBK 的命令行参数） */
static wchar_t *hy_win_wpath(const char *utf8) {
    if (!utf8) return NULL;
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, NULL, 0);
    UINT cp = CP_UTF8;
    if (n <= 0) {
        cp = CP_ACP;
        n = MultiByteToWideChar(cp, 0, utf8, -1, NULL, 0);
        if (n <= 0) return NULL;
    }
    wchar_t *w = (wchar_t *)malloc((size_t)n * sizeof(wchar_t));
    if (!w) return NULL;
    if (MultiByteToWideChar(cp, 0, utf8, -1, w, n) <= 0) {
        free(w);
        return NULL;
    }
    return w;
}

/* 宽字符 → UTF-8（新分配，调用方 free） */
static char *hy_win_u8(const wchar_t *w) {
    if (!w) return NULL;
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (n <= 0) return NULL;
    char *u = (char *)malloc((size_t)n);
    if (!u) return NULL;
    if (WideCharToMultiByte(CP_UTF8, 0, w, -1, u, n, NULL, NULL) <= 0) {
        free(u);
        return NULL;
    }
    return u;
}

static FILE *hy_win_fopen(const char *path, const char *mode) {
    wchar_t *w = hy_win_wpath(path);
    if (!w) { errno = ENOENT; return NULL; }
    wchar_t wm[8];
    int i = 0;
    for (; mode && mode[i] && i < 7; ++i) wm[i] = (wchar_t)(unsigned char)mode[i];
    wm[i] = 0;
    FILE *f = _wfopen(w, wm);
    free(w);
    return f;
}

static int hy_win_stat(const char *path, struct stat *st) {
    wchar_t *w = hy_win_wpath(path);
    if (!w) { errno = ENOENT; return -1; }
    struct _stati64 s;
    int r = _wstati64(w, &s);
    free(w);
    if (r != 0) return -1;
    memset(st, 0, sizeof *st);
    st->st_dev = s.st_dev;
    st->st_ino = s.st_ino;
    st->st_mode = s.st_mode;
    st->st_nlink = s.st_nlink;
    st->st_size = s.st_size;
    st->st_atime = (time_t)s.st_atime;
    st->st_mtime = (time_t)s.st_mtime;
    st->st_ctime = (time_t)s.st_ctime;
    return 0;
}

static int hy_win_rename(const char *from, const char *to) {
    wchar_t *a = hy_win_wpath(from), *b = hy_win_wpath(to);
    if (!a || !b) { free(a); free(b); errno = ENOENT; return -1; }
    int r = _wrename(a, b);
    free(a);
    free(b);
    return r;
}

static int hy_win_unlink(const char *path) {
    wchar_t *w = hy_win_wpath(path);
    if (!w) { errno = ENOENT; return -1; }
    int r = _wunlink(w);
    free(w);
    return r;
}

static int hy_win_mkdir(const char *path) {
    wchar_t *w = hy_win_wpath(path);
    if (!w) { errno = ENOENT; return -1; }
    int r = _wmkdir(w);
    free(w);
    return r;
}

/* 命令行参数：CRT 按系统代码页给出，语言内部一律 UTF-8 */
static void hy_win_fix_argv(int argc, char **argv) {
    for (int i = 0; i < argc; ++i) {
        if (!argv[i]) continue;
        int n = MultiByteToWideChar(CP_ACP, 0, argv[i], -1, NULL, 0);
        if (n <= 0) continue;
        wchar_t *w = (wchar_t *)malloc((size_t)n * sizeof(wchar_t));
        if (!w) continue;
        MultiByteToWideChar(CP_ACP, 0, argv[i], -1, w, n);
        char *u = hy_win_u8(w);
        free(w);
        if (u) argv[i] = u;
    }
}

/* 覆盖 ANSI 版本：函数式宏，不影响 `struct stat` 这类声明（后面不跟括号） */
#define fopen(p, m) hy_win_fopen((p), (m))
#define stat(p, st) hy_win_stat((p), (st))
#define rename(a, b) hy_win_rename((a), (b))
#define unlink(p) hy_win_unlink((p))
#define mkdir(p, m) hy_win_mkdir((p))

/* ---------------------------------------------------------------- 线程与锁 */

typedef struct { CRITICAL_SECTION cs; int inited; } pthread_mutex_t;
typedef struct { CONDITION_VARIABLE cv; int inited; } pthread_cond_t;

#define PTHREAD_MUTEX_INITIALIZER { {0}, 0 }
#define PTHREAD_COND_INITIALIZER { {0}, 0 }
typedef struct { HANDLE h; unsigned long id; } pthread_t;
typedef struct { int _unused; } pthread_attr_t;

typedef struct {
    void *(*fn)(void *);
    void *arg;
} hy_win_thread_start;

static unsigned __stdcall hy_win_thread_tramp(void *p) {
    hy_win_thread_start s = *(hy_win_thread_start *)p;
    free(p);
    s.fn(s.arg);
    return 0;
}

static int pthread_mutex_init(pthread_mutex_t *m, const void *attr) {
    (void)attr;
    if (!m->inited) {
        InitializeCriticalSection(&m->cs);
        m->inited = 1;
    }
    return 0;
}
static int pthread_mutex_destroy(pthread_mutex_t *m) {
    DeleteCriticalSection(&m->cs);
    return 0;
}
static int pthread_mutex_lock(pthread_mutex_t *m) {
    if (!m->inited) pthread_mutex_init(m, 0);
    EnterCriticalSection(&m->cs);
    return 0;
}
static int pthread_mutex_unlock(pthread_mutex_t *m) {
    LeaveCriticalSection(&m->cs);
    return 0;
}

static int pthread_cond_init(pthread_cond_t *c, const void *attr) {
    (void)attr;
    if (!c->inited) {
        InitializeConditionVariable(&c->cv);
        c->inited = 1;
    }
    return 0;
}
static int pthread_cond_destroy(pthread_cond_t *c) {
    (void)c;
    return 0;
}
static int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m) {
    if (!c->inited) pthread_cond_init(c, 0);
    if (!m->inited) pthread_mutex_init(m, 0);
    SleepConditionVariableCS(&c->cv, &m->cs, INFINITE);
    return 0;
}
static int pthread_cond_signal(pthread_cond_t *c) {
    WakeConditionVariable(&c->cv);
    return 0;
}
static int pthread_cond_broadcast(pthread_cond_t *c) {
    WakeAllConditionVariable(&c->cv);
    return 0;
}

static int pthread_create(pthread_t *t, const void *attr, void *(*fn)(void *), void *arg) {
    (void)attr;
    hy_win_thread_start *s = (hy_win_thread_start *)malloc(sizeof *s);
    if (!s) return -1;
    s->fn = fn;
    s->arg = arg;
    unsigned tid = 0;
    t->h = (HANDLE)_beginthreadex(NULL, 0, hy_win_thread_tramp, s, 0, &tid);
    t->id = tid;
    if (!t->h) {
        free(s);
        return -1;
    }
    return 0;
}
static int pthread_join(pthread_t t, void **ret) {
    (void)ret;
    WaitForSingleObject(t.h, INFINITE);
    CloseHandle(t.h);
    return 0;
}
static int pthread_detach(pthread_t t) {
    CloseHandle(t.h);
    return 0;
}

static _Thread_local pthread_t hy_win_self_;

static pthread_t pthread_self(void) {
    if (!hy_win_self_.h) {
        DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(),
                        &hy_win_self_.h, 0, FALSE, DUPLICATE_SAME_ACCESS);
        hy_win_self_.id = GetCurrentThreadId();
    }
    return hy_win_self_;
}
static int pthread_equal(pthread_t a, pthread_t b) {
    return a.id == b.id;
}

/* ------------------------------------------------------------------ 文件锁 */

#define LOCK_SH 1
#define LOCK_EX 2
#define LOCK_NB 4
#define LOCK_UN 8

/* 用 LockFileEx 的 1 字节区间锁模拟 flock：语义足够（独占/共享/非阻塞/解锁） */
static int flock(int fd, int op) {
    HANDLE h = (HANDLE)_get_osfhandle(fd);
    if (h == INVALID_HANDLE_VALUE || h == NULL) {
        errno = EBADF;
        return -1;
    }
    OVERLAPPED ov;
    memset(&ov, 0, sizeof ov);
    if (op & LOCK_UN) {
        if (!UnlockFileEx(h, 0, 1, 0, &ov)) {
            errno = EINVAL;
            return -1;
        }
        return 0;
    }
    DWORD flags = (op & LOCK_EX) ? LOCKFILE_EXCLUSIVE_LOCK : 0;
    if (op & LOCK_NB) flags |= LOCKFILE_FAIL_IMMEDIATELY;
    if (!LockFileEx(h, flags, 0, 1, 0, &ov)) {
        errno = EWOULDBLOCK;
        return -1;
    }
    return 0;
}

/* -------------------------------------------------------------------- 睡眠 */

static int hy_win_nanosleep(const struct timespec *req, struct timespec *rem) {
    (void)rem;
    if (!req) return 0;
    long long ms = (long long)req->tv_sec * 1000LL + (long long)req->tv_nsec / 1000000LL;
    if (ms <= 0) ms = (req->tv_nsec > 0) ? 1 : 0;
    Sleep((DWORD)ms);
    return 0;
}

#define nanosleep(req, rem) hy_win_nanosleep(req, rem)

/* ------------------------------------------------------------------ 终端态 */

struct termios {
    int c_iflag, c_oflag, c_cflag, c_lflag;
    int c_ispeed, c_ospeed;
    unsigned char c_cc[32];
};
static void cfmakeraw(struct termios *t) {
    (void)t; /* Windows 版没有原始模式：读键功能走行缓冲 */
}

#define TCSANOW 0
#define TCSADRAIN 1
#define TCSAFLUSH 2
#define ISIG 0x0001
#define ICANON 0x0002
#define ECHO 0x0004
#define VMIN 6
#define VTIME 5
#define BRKINT 0x0001
#define ICRNL 0x0002
#define INPCK 0x0004
#define ISTRIP 0x0008
#define IXON 0x0010
#define OPOST 0x0001
#define CS8 0x0001

#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2

static int tcgetattr(int fd, struct termios *t) {
    (void)fd;
    (void)t;
    return -1; /* 没有 POSIX 终端属性：调用方据此跳过原始模式切换 */
}
static int tcsetattr(int fd, int act, const struct termios *t) {
    (void)fd;
    (void)act;
    (void)t;
    return 0;
}
#define isatty(fd) _isatty(fd)

/* -------------------------------------------------------------------- poll */

struct pollfd {
    int fd;
    short events;
    short revents;
};

#define POLLIN 0x0001
#define POLLHUP 0x0010
#define POLLERR 0x0020

/* 控制台输入句柄可以用 WaitForSingleObject 等；其它 fd 视为“随时可读”：
 * 目前只有“运行命令/管道”与“读键转义序列”两处调用，第一层不涉及。 */
static int poll(struct pollfd *fds, unsigned n, int timeout) {
    if (n == 0) {
        Sleep(timeout < 0 ? INFINITE : (DWORD)timeout);
        return 0;
    }
    if (fds[0].fd == STDIN_FILENO) {
        HANDLE hin = GetStdHandle(STD_INPUT_HANDLE);
        DWORD r = WaitForSingleObject(hin, timeout < 0 ? INFINITE : (DWORD)timeout);
        if (r == WAIT_OBJECT_0) {
            fds[0].revents = POLLIN;
            return 1;
        }
        fds[0].revents = 0;
        return 0;
    }
    for (unsigned i = 0; i < n; ++i) fds[i].revents = fds[i].events;
    return (int)n;
}

/* -------------------------------------------------------------------- 目录 */

typedef struct {
    HANDLE h;
    WIN32_FIND_DATAW data;
    int first;
    int done;
} DIR;

struct dirent {
    char d_name[1024];   /* 宽字符转回 UTF-8 后最长约 3 倍 */
};

static DIR *opendir(const char *path) {
    wchar_t *wp = hy_win_wpath(path);
    if (!wp) {
        errno = ENOENT;
        return NULL;
    }
    size_t n = wcslen(wp);
    wchar_t *pat = (wchar_t *)malloc((n + 3) * sizeof(wchar_t));
    if (!pat) {
        free(wp);
        errno = ENOMEM;
        return NULL;
    }
    memcpy(pat, wp, n * sizeof(wchar_t));
    pat[n] = L'\\';
    pat[n + 1] = L'*';
    pat[n + 2] = 0;
    free(wp);
    DIR *d = (DIR *)malloc(sizeof *d);
    if (!d) {
        free(pat);
        errno = ENOMEM;
        return NULL;
    }
    d->h = FindFirstFileW(pat, &d->data);
    free(pat);
    if (d->h == INVALID_HANDLE_VALUE) {
        free(d);
        errno = ENOENT;
        return NULL;
    }
    d->first = 1;
    d->done = 0;
    return d;
}

static struct dirent *readdir(DIR *d) {
    static _Thread_local struct dirent ent;
    if (!d || d->done) return NULL;
    if (!d->first) {
        if (!FindNextFileW(d->h, &d->data)) {
            d->done = 1;
            return NULL;
        }
    }
    d->first = 0;
    char *u = hy_win_u8(d->data.cFileName);
    if (!u) return NULL;
    snprintf(ent.d_name, sizeof ent.d_name, "%s", u);
    free(u);
    return &ent;
}

static int closedir(DIR *d) {
    if (!d) return -1;
    if (d->h != INVALID_HANDLE_VALUE) FindClose(d->h);
    free(d);
    return 0;
}

/* ------------------------------------------------------- 进程状态与杂项接口 */

#ifndef WIFEXITED
#define WIFEXITED(st) ((st) == 0)
#define WEXITSTATUS(st) 0
#define WIFSIGNALED(st) 0
#define WTERMSIG(st) 0
#endif


#define _SC_NPROCESSORS_ONLN 0
static long sysconf(int name) {
    (void)name;
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return (long)si.dwNumberOfProcessors;
}

/* POSIX getline：Windows 未提供，这里用 fgets 循环拼出同样的语义 */
static long long hy_win_getline(char **line, size_t *cap, FILE *fp) {
    if (!line || !cap || !fp) return -1;
    size_t len = 0;
    if (!*line) {
        *cap = 128;
        *line = (char *)malloc(*cap);
        if (!*line) return -1;
    }
    (*line)[0] = 0;
    for (;;) {
        if (!fgets(*line + len, (int)(*cap - len), fp)) {
            if (len == 0) return -1;
            break;
        }
        len += strlen(*line + len);
        if (len > 0 && (*line)[len - 1] == '\n') break;
        if (len + 1 >= *cap) {
            size_t ncap = *cap * 2;
            char *nl = (char *)realloc(*line, ncap);
            if (!nl) return -1;
            *line = nl;
            *cap = ncap;
        }
    }
    return (long long)len;
}
#define getline(l, c, f) hy_win_getline(l, c, f)

static void localtime_r(const time_t *t, struct tm *out) {
    struct tm *p = localtime(t);
    if (p) *out = *p;
}

/* --------------------------------------------------------------- 资源上限 */

struct rlimit {
    long rlim_cur;
    long rlim_max;
};
#define RLIMIT_STACK 0
#define RLIM_INFINITY (-1L)

static int getrlimit(int res, struct rlimit *rl) {
    (void)res;
    (void)rl;
    return -1; /* 交给调用方按默认 8MB 处理 */
}

/* ----------------------------------------------- 未支持：进程、管道、网络 */

#ifndef WNOHANG
#define WNOHANG 1
#endif

static int fork(void) {
    errno = ENOSYS;
    return -1;
}
static int hy_win_execvp(const char *file, char *const argv[]) {
    (void)file;
    (void)argv;
    errno = ENOSYS;
    return -1;
}
#define execvp(f, a) hy_win_execvp(f, a)

static int waitpid(pid_t pid, int *st, int opt) {
    (void)pid;
    (void)st;
    (void)opt;
    errno = ENOSYS;
    return -1;
}
static int kill(pid_t pid, int sig) {
    (void)pid;
    (void)sig;
    errno = ENOSYS;
    return -1;
}
static int pipe(int fds[2]) {
    (void)fds;
    errno = ENOSYS;
    return -1;
}
#define F_SETFD 2
#define FD_CLOEXEC 1
static int fcntl(int fd, int cmd, ...) {
    (void)fd;
    (void)cmd;
    errno = ENOSYS;
    return -1;
}

/* socket 一族：Windows 版暂不支持（会把错误回给汉言层的报错文案） */
struct in_addr { unsigned long s_addr; };
struct sockaddr { unsigned short sa_family; char sa_data[14]; };
struct sockaddr_in {
    unsigned short sin_family;
    unsigned short sin_port;
    struct in_addr sin_addr;
    char sin_zero[8];
};
#define AF_INET 2
#define SOCK_STREAM 1
#define INADDR_ANY 0

static unsigned short htons(unsigned short v) { return (unsigned short)((v << 8) | (v >> 8)); }
static unsigned short ntohs(unsigned short v) { return htons(v); }

static int socket(int d, int t, int p) {
    (void)d;
    (void)t;
    (void)p;
    errno = ENOSYS;
    return -1;
}
static int bind(int fd, const struct sockaddr *a, int l) {
    (void)fd;
    (void)a;
    (void)l;
    errno = ENOSYS;
    return -1;
}
static int listen(int fd, int n) {
    (void)fd;
    (void)n;
    errno = ENOSYS;
    return -1;
}
static int accept(int fd, struct sockaddr *a, int *l) {
    (void)fd;
    (void)a;
    (void)l;
    errno = ENOSYS;
    return -1;
}
static int connect(int fd, const struct sockaddr *a, int l) {
    (void)fd;
    (void)a;
    (void)l;
    errno = ENOSYS;
    return -1;
}
static long long send(int fd, const void *b, size_t n, int f) {
    (void)fd;
    (void)b;
    (void)n;
    (void)f;
    errno = ENOSYS;
    return -1;
}
static long long recv(int fd, void *b, size_t n, int f) {
    (void)fd;
    (void)b;
    (void)n;
    (void)f;
    errno = ENOSYS;
    return -1;
}
static int getsockname(int fd, struct sockaddr *a, int *l) {
    (void)fd;
    (void)a;
    (void)l;
    errno = ENOSYS;
    return -1;
}
typedef int socklen_t;
#define SOL_SOCKET 1
#define SO_REUSEADDR 2
#define SO_SNDTIMEO 3
#define INADDR_LOOPBACK 0x7f000000UL
static unsigned long htonl(unsigned long v) {
    return ((v & 0xFFUL) << 24) | ((v & 0xFF00UL) << 8) | ((v & 0xFF0000UL) >> 8) | ((v & 0xFF000000UL) >> 24);
}
static int setsockopt(int fd, int lvl, int opt, const void *v, int len) {
    (void)fd;
    (void)lvl;
    (void)opt;
    (void)v;
    (void)len;
    errno = ENOSYS;
    return -1;
}

static int inet_pton(int fam, const char *src, void *dst) {
    (void)fam;
    (void)src;
    (void)dst;
    errno = ENOSYS;
    return -1;
}

/* ---------------------------------------------------------------- POSIX 兼容层
 * T750 之后 hy_rt.h 又用到一批 POSIX 接口（进程身份、机器档案、磁盘容量、
 * 定位写、文件时间、stat 的纳秒/块数字段）。Windows 侧在这里逐一复刻，
 * 保证同一份 hy_rt.h 两个平台都能编。口径尽量诚实：
 *   · 用户号/用户组号/会话号：Windows 没有这些概念，恒 0（与 Linux 的 root=0 不同，文档里写明）
 *   · 父进程号：走 Toolhelp 快照真实查
 *   · 进程存在：OpenProcess + GetExitCodeProcess，STILL_ACTIVE 算在
 */

#ifndef AT_FDCWD
#define AT_FDCWD (-100)
#endif

/* --- 主机名 --- */
static int hy_win_hostname(char *buf, size_t len) {
    DWORD n = (DWORD)len;
    if (!GetComputerNameA(buf, &n)) {
        if (len) buf[0] = 0;
        return -1;
    }
    return 0;
}
#define gethostname(b, l) hy_win_hostname((b), (l))

/* --- uname --- */
struct hy_utsname {
    char sysname[65];
    char nodename[65];
    char release[65];
    char version[65];
    char machine[65];
};
static int hy_uname(struct hy_utsname *u) {
    DWORD v = GetVersion();
    snprintf(u->sysname, sizeof u->sysname, "%s", "Windows");
    hy_win_hostname(u->nodename, sizeof u->nodename);
    snprintf(u->release, sizeof u->release, "%lu.%lu", (unsigned long)((v >> 8) & 0xFFu), (unsigned long)(v & 0xFFu));
    snprintf(u->version, sizeof u->version, "%s", "Windows");
#ifdef _M_X64
    snprintf(u->machine, sizeof u->machine, "%s", "AMD64");
#elif defined(_M_ARM64)
    snprintf(u->machine, sizeof u->machine, "%s", "ARM64");
#else
    snprintf(u->machine, sizeof u->machine, "%s", "x86");
#endif
    return 0;
}
#define utsname hy_utsname
#define uname(p) hy_uname(p)

/* --- 进程身份 --- */
static pid_t hy_win_ppid(void) {
    DWORD me = GetCurrentProcessId();
    DWORD pp = 0;
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (s == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32 pe;
    pe.dwSize = sizeof pe;
    if (Process32First(s, &pe)) {
        do {
            if (pe.th32ProcessID == me) { pp = pe.th32ParentProcessID; break; }
        } while (Process32Next(s, &pe));
    }
    CloseHandle(s);
    return (pid_t)pp;
}
#define getppid() hy_win_ppid()

#define getuid() 0
#define getgid() 0
static pid_t hy_win_getsid(pid_t p) { (void)p; return 0; }
#define getsid(p) hy_win_getsid(p)

static int hy_win_kill(pid_t p, int sig) {
    (void)sig;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)p);
    if (!h) { errno = EPERM; return -1; }
    DWORD code = 0;
    int ok = GetExitCodeProcess(h, &code);
    CloseHandle(h);
    if (!ok) return -1;
    return (code == STILL_ACTIVE) ? 0 : -1;
}
#define kill(p, s) hy_win_kill((p), (s))

/* --- sysconf --- */
#ifndef _SC_PAGE_SIZE
#define _SC_PAGE_SIZE 30
#endif
#ifndef _SC_PHYS_PAGES
#define _SC_PHYS_PAGES 85
#endif
static long hy_win_sysconf(int name) {
    SYSTEM_INFO si;
    if (name == _SC_PAGE_SIZE) {
        GetSystemInfo(&si);
        return (long)si.dwPageSize;
    }
    if (name == _SC_PHYS_PAGES) {
        MEMORYSTATUSEX m;
        m.dwLength = sizeof m;
        if (!GlobalMemoryStatusEx(&m)) return 0;
        GetSystemInfo(&si);
        if (!si.dwPageSize) return 0;
        return (long)(m.ullTotalPhys / si.dwPageSize);
    }
    return -1;
}
#define sysconf(n) hy_win_sysconf(n)

/* --- statvfs --- */
struct statvfs {
    unsigned long f_bsize;
    unsigned long f_frsize;
    unsigned long f_blocks;
    unsigned long f_bfree;
    unsigned long f_bavail;
};
static int statvfs(const char *path, struct statvfs *out) {
    ULARGE_INTEGER avail, total, freeb;
    if (!GetDiskFreeSpaceExA(path, &avail, &total, &freeb)) return -1;
    DWORD spc = 0, bps = 0, fc = 0, tc = 0;
    if (!GetDiskFreeSpaceA(path, &spc, &bps, &fc, &tc)) { spc = 1; bps = 4096; }
    unsigned long long frs = (unsigned long long)spc * (unsigned long long)bps;
    if (frs == 0) frs = 4096;
    out->f_frsize = (unsigned long)frs;
    out->f_bsize = (unsigned long)frs;
    out->f_blocks = (unsigned long)(total.QuadPart / frs);
    out->f_bfree = (unsigned long)(freeb.QuadPart / frs);
    out->f_bavail = (unsigned long)(avail.QuadPart / frs);
    return 0;
}

#ifndef HY_RUN_ARGS_MAX
#define HY_RUN_ARGS_MAX 256
#endif

/* --- 缺啥补啥 --- */
#define lstat(p, s) stat((p), (s))
static int hy_win_fchmod(int fd, int mode) { (void)fd; (void)mode; return 0; }
#define fchmod(f, m) hy_win_fchmod((f), (m))
#define setenv(k, v, o) _putenv_s((k), (v))

/* --- 定位写 --- */
static long long hy_win_pwrite(int fd, const void *buf, size_t n, long long off) {
    if (_lseeki64(fd, off, SEEK_SET) < 0) return -1;
    return (long long)_write(fd, buf, (unsigned)n);
}
#define pwrite(fd, buf, n, off) hy_win_pwrite((fd), (buf), (n), (off))

/* --- 文件时间 --- */
static void hy_win_filetime(time_t sec, long nsec, FILETIME *ft) {
    unsigned long long t = ((unsigned long long)(sec + 11644473600LL)) * 10000000ULL +
                           (unsigned long long)(nsec / 100);
    ft->dwLowDateTime = (DWORD)(t & 0xFFFFFFFFULL);
    ft->dwHighDateTime = (DWORD)(t >> 32);
}
static int hy_win_utimensat(int dirfd, const char *path, const struct timespec ts[2], int flags) {
    (void)dirfd;
    (void)flags;
    HANDLE h = CreateFileA(path, FILE_WRITE_ATTRIBUTES,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h == INVALID_HANDLE_VALUE) return -1;
    FILETIME at, mt;
    hy_win_filetime(ts[0].tv_sec, ts[0].tv_nsec, &at);
    hy_win_filetime(ts[1].tv_sec, ts[1].tv_nsec, &mt);
    BOOL ok = SetFileTime(h, NULL, &at, &mt);
    CloseHandle(h);
    return ok ? 0 : -1;
}
#define utimensat(a, b, c, d) hy_win_utimensat((a), (b), (c), (d))


#endif /* HY_WIN_H */

/* T754：在线 CPU 核数（含 >64 核的多处理器组） */
static long long hy_win_cpu_count(void) {
    DWORD n = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    return (long long)n;
}
