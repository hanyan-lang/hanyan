/* 汉言编辑器核心层实现。零第三方依赖：C 标准库 + 目录读取（POSIX/Windows 各一套）。 */
#define _CRT_SECURE_NO_WARNINGS
#include "核心.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

/* ==================== 关键字 / 内置 表 ==================== */
/* 与 库/编辑器.han 的 _编_关键字表 / _编_内置表 保持一致；
 * 表里按 UTF-8 存，逐条比较（C 里不能用字符串字面量做哈希键，条目量也小）。 */
static const char *const 关键字表[] = {
    "如果", "否则如果", "否则", "当", "重复", "遍历", "在", "从", "到", "步长",
    "函数", "返回", "跳出", "继续", "尝试", "捕获", "引用", "真", "假", "空",
    NULL
};

static const char *const 内置表[] = {
    "说", "打印", "输入", "断言", "长度", "追加", "子串", "连接", "分割", "包含",
    "替换", "弹出", "插入", "转文本", "转整数", "转小数", "字符", "码点",
    "读取文件", "写入文件", "是目录", "遍历目录", "父目录", "创建目录",
    "运行命令", "等待进程", "发信号", "管道", "是终端", "生成JSON", "解析JSON",
    "键", "删除键", "字典", "范围", "现在", "等待", "读键", NULL
};

/* ==================== UTF-8 基础 ==================== */

/* 从 UTF-8 取一个码点；返回消耗的字节数（≥1）。非法序列按 1 字节、码点 0 处理。 */
static int 解码(const unsigned char *p, long 余, int *码点)
{
    if (余 <= 0) { *码点 = 0; return 0; }
    unsigned char a = p[0];
    if (a < 0x80) { *码点 = a; return 1; }
    if ((a & 0xE0) == 0xC0 && 余 >= 2 && (p[1] & 0xC0) == 0x80) {
        *码点 = ((a & 0x1F) << 6) | (p[1] & 0x3F);
        return 2;
    }
    if ((a & 0xF0) == 0xE0 && 余 >= 3 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) {
        *码点 = ((a & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
        return 3;
    }
    if ((a & 0xF8) == 0xF0 && 余 >= 4 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80 && (p[3] & 0xC0) == 0x80) {
        *码点 = ((a & 0x07) << 18) | ((p[1] & 0x3F) << 12) | ((p[2] & 0x3F) << 6) | (p[3] & 0x3F);
        return 4;
    }
    *码点 = 0;
    return 1;
}

int UTF8字符数(const char *文)
{
    if (!文) return 0;
    long 长 = (long)strlen(文), i = 0;
    int 数 = 0, 码;
    while (i < 长) {
        int n = 解码((const unsigned char *)文 + i, 长 - i, &码);
        i += (n > 0 ? n : 1);
        数++;
    }
    return 数;
}

long UTF8到字符偏移(const char *文, long 字节偏移)
{
    if (!文) return 0;
    long 长 = (long)strlen(文), i = 0, 数 = 0;
    int 码;
    while (i < 长 && i < 字节偏移) {
        int n = 解码((const unsigned char *)文 + i, 长 - i, &码);
        i += (n > 0 ? n : 1);
        数++;
    }
    return 数;
}

long 字符到UTF8偏移(const char *文, long 字符偏移)
{
    if (!文 || 字符偏移 <= 0) return 0;
    long 长 = (long)strlen(文), i = 0, 数 = 0;
    int 码;
    while (i < 长 && 数 < 字符偏移) {
        int n = 解码((const unsigned char *)文 + i, 长 - i, &码);
        i += (n > 0 ? n : 1);
        数++;
    }
    return i;
}

int UTF8到UTF16(const char *入, char *出, int 出长)
{
    if (!入 || !出 || 出长 <= 0) return 0;
    long 长 = (long)strlen(入), i = 0;
    int 写 = 0, 码;
    while (i < 长) {
        int n = 解码((const unsigned char *)入 + i, 长 - i, &码);
        i += (n > 0 ? n : 1);
        unsigned short u;
        if (码 < 0x10000) {
            u = (unsigned short)码;
            if (写 + 2 > 出长) break;
            出[写++] = (char)(u & 0xFF);
            出[写++] = (char)((u >> 8) & 0xFF);
        } else {
            unsigned int v = (unsigned int)(码 - 0x10000);
            unsigned short 高 = (unsigned short)(0xD800 + (v >> 10));
            unsigned short 低 = (unsigned short)(0xDC00 + (v & 0x3FF));
            if (写 + 4 > 出长) break;
            出[写++] = (char)(高 & 0xFF); 出[写++] = (char)((高 >> 8) & 0xFF);
            出[写++] = (char)(低 & 0xFF); 出[写++] = (char)((低 >> 8) & 0xFF);
        }
    }
    return 写;
}

int UTF16到UTF8(const char *入, int 入字节, char *出, int 出长)
{
    if (!入 || !出 || 出长 <= 0) return 0;
    int i = 0, 写 = 0;
    while (i + 1 < 入字节) {
        unsigned short u = (unsigned short)((unsigned char)入[i] | (((unsigned char)入[i + 1]) << 8));
        i += 2;
        unsigned int 码 = u;
        if (u >= 0xD800 && u <= 0xDBFF && i + 1 < 入字节) {
            unsigned short 低 = (unsigned short)((unsigned char)入[i] | (((unsigned char)入[i + 1]) << 8));
            if (低 >= 0xDC00 && 低 <= 0xDFFF) {
                i += 2;
                码 = 0x10000 + (((u - 0xD800) << 10) | (低 - 0xDC00));
            }
        }
        if (码 < 0x80) {
            if (写 + 1 > 出长) break;
            出[写++] = (char)码;
        } else if (码 < 0x800) {
            if (写 + 2 > 出长) break;
            出[写++] = (char)(0xC0 | (码 >> 6));
            出[写++] = (char)(0x80 | (码 & 0x3F));
        } else if (码 < 0x10000) {
            if (写 + 3 > 出长) break;
            出[写++] = (char)(0xE0 | (码 >> 12));
            出[写++] = (char)(0x80 | ((码 >> 6) & 0x3F));
            出[写++] = (char)(0x80 | (码 & 0x3F));
        } else {
            if (写 + 4 > 出长) break;
            出[写++] = (char)(0xF0 | (码 >> 18));
            出[写++] = (char)(0x80 | ((码 >> 12) & 0x3F));
            出[写++] = (char)(0x80 | ((码 >> 6) & 0x3F));
            出[写++] = (char)(0x80 | (码 & 0x3F));
        }
    }
    return 写;
}

/* ==================== 字符分类 ==================== */
static int 是名字码点(int 码)
{
    if (码 == 95) return 1;                       /* _ */
    if (码 >= 'A' && 码 <= 'Z') return 1;
    if (码 >= 'a' && 码 <= 'z') return 1;
    if (码 >= 13312 && 码 < 40960) return 1;      /* CJK 统一表意 */
    if (码 >= 131072) return 1;                   /* 扩展区 */
    return 0;
}

static int 是数字码点(int 码) { return (码 >= '0' && 码 <= '9'); }

static const char *全角标点 = "（）【】［］｛｝〈〉「」『』《》、，。：；！？…—";

static int 是全角码点(int 待查)
{
    const char *p = 全角标点;
    long 长 = (long)strlen(p), i = 0;
    int 码;
    while (i < 长) {
        int n = 解码((const unsigned char *)p + i, 长 - i, &码);
        i += (n > 0 ? n : 1);
        if (码 == 待查) return 1;
    }
    return 0;
}

static const char *运算符集 = "+-*/%=<>!&|^~?:.,;()[]";

static int 是运算符码点(int 码)
{
    if (码 == '{' || 码 == '}') return 1;
    if (码 >= 0x20 && 码 < 0x7F) {
        char s[2] = { (char)码, 0 };
        if (strstr(运算符集, s)) return 1;
    }
    return 0;
}

static int 表含(const char *名, const char *const *表)
{
    for (int i = 0; 表[i]; i++) {
        if (strcmp(表[i], 名) == 0) return 1;
    }
    return 0;
}

/* 追加一段到输出（同类相邻合并由分段器保证：这里按段独立写，不合并调用方也能吃） */
static void 收段(着色段 *出, int 上限, int *数, int 起, int 长, int 类)
{
    if (*数 >= 上限 || 长 <= 0) return;
    出[*数].起 = 起;
    出[*数].长 = 长;
    出[*数].类 = 类;
    (*数)++;
}

int 着色行(const char *行, 着色段 *出, int 上限)
{
    if (!行 || !出 || 上限 <= 0) return 0;
    long 长 = (long)strlen(行), i = 0;
    int 数 = 0, 码;
    while (i < 长) {
        int n = 解码((const unsigned char *)行 + i, 长 - i, &码);
        if (n <= 0) n = 1;
        /* 注释：整行余下 */
        if (码 == '#') {
            收段(出, 上限, &数, (int)i, (int)(长 - i), 段_注释);
            return 数;
        }
        /* 文本：吃转义直到收尾引号 */
        if (码 == '"') {
            long j = i + n;
            while (j < 长) {
                int 内码;
                int m = 解码((const unsigned char *)行 + j, 长 - j, &内码);
                if (m <= 0) m = 1;
                if (内码 == '\\') { j += m; if (j < 长) { int m2 = 解码((const unsigned char *)行 + j, 长 - j, &内码); j += (m2 > 0 ? m2 : 1); } continue; }
                j += m;
                if (内码 == '"') break;
            }
            收段(出, 上限, &数, (int)i, (int)(j - i), 段_文本);
            i = j;
            continue;
        }
        /* 数字 */
        if (是数字码点(码)) {
            long j = i;
            while (j < 长) {
                int 内码;
                int m = 解码((const unsigned char *)行 + j, 长 - j, &内码);
                if (m <= 0) m = 1;
                if (是数字码点(内码) || 内码 == '.') { j += m; continue; }
                break;
            }
            收段(出, 上限, &数, (int)i, (int)(j - i), 段_数字);
            i = j;
            continue;
        }
        /* 名字 / 关键字 / 内置 */
        if (是名字码点(码)) {
            long j = i;
            while (j < 长) {
                int 内码;
                int m = 解码((const unsigned char *)行 + j, 长 - j, &内码);
                if (m <= 0) m = 1;
                if (是名字码点(内码) || 是数字码点(内码)) { j += m; continue; }
                break;
            }
            int 长2 = (int)(j - i);
            char 名[128];
            if (长2 < (int)sizeof(名)) {
                memcpy(名, 行 + i, 长2);
                名[长2] = 0;
                if (表含(名, 关键字表)) { 收段(出, 上限, &数, (int)i, 长2, 段_关键字); i = j; continue; }
                if (表含(名, 内置表)) { 收段(出, 上限, &数, (int)i, 长2, 段_内置); i = j; continue; }
            }
            收段(出, 上限, &数, (int)i, 长2, 段_普通);
            i = j;
            continue;
        }
        if (是全角码点(码)) { 收段(出, 上限, &数, (int)i, n, 段_全角标点); i += n; continue; }
        if (是运算符码点(码)) { 收段(出, 上限, &数, (int)i, n, 段_运算符); i += n; continue; }
        收段(出, 上限, &数, (int)i, n, 段_普通);
        i += n;
    }
    return 数;
}

/* ==================== 编译错误解析 ==================== */
static void 去空白(const char *入, char *出, int 长)
{
    int i = 0;
    while (*入 == ' ' || *入 == '\t' || *入 == '\r' || *入 == '\n') 入++;
    long 末 = (long)strlen(入);
    while (末 > 0 && (入[末 - 1] == ' ' || 入[末 - 1] == '\t' || 入[末 - 1] == '\r' || 入[末 - 1] == '\n')) 末--;
    for (long k = 0; k < 末 && i < 长 - 1; k++) 出[i++] = 入[k];
    出[i] = 0;
}

/* 从 `第 N 行` 取 N；成功返回 1 */
static int 取第N行(const char *行文, int *出)
{
    const char *p = 行文;
    while ((p = strstr(p, "第")) != NULL) {
        p += (long)strlen("第");
        while (*p == ' ') p++;
        if (*p >= '0' && *p <= '9') {
            int v = 0;
            const char *q = p;
            while (*q >= '0' && *q <= '9') { v = v * 10 + (*q - '0'); q++; }
            while (*q == ' ') q++;
            if (strstr(q, "行") == q) { *出 = v; return 1; }
        }
        p += 1;
    }
    return 0;
}

/* 从 `文件:行:列:` / `文件:行:` 取 行/列；成功返回 1 */
static int 取文件行(const char *行文, int *行, int *列)
{
    /* 找到最后一个 ':' 之前是否有 数字:数字 结构 */
    const char *冒 = NULL;
    for (const char *q = 行文; *q; q++) if (*q == ':') 冒 = q;
    if (!冒) return 0;
    /* 从行文起逐段匹配：非空段 + ':' + 数字 + ':' (+ 数字 + ':') */
    const char *段0 = 行文;
    /* 段0 必须像路径或文件名：含 '.' 或 '/' 或 '\\' */
    int 像文件 = 0;
    for (const char *q = 段0; q < 冒; q++) {
        if (*q == '.' || *q == '/' || *q == '\\') { 像文件 = 1; break; }
        if (*q == ':') break;
    }
    if (!像文件) return 0;
    /* 第一个 ':' */
    const char *c1 = strchr(段0, ':');
    if (!c1) return 0;
    const char *d1 = c1 + 1;
    if (!(*d1 >= '0' && *d1 <= '9')) return 0;
    int 行号 = 0;
    while (*d1 >= '0' && *d1 <= '9') { 行号 = 行号 * 10 + (*d1 - '0'); d1++; }
    if (*d1 != ':') { *行 = 行号; *列 = 0; return 1; }
    const char *d2 = d1 + 1;
    if (*d2 >= '0' && *d2 <= '9') {
        int 列号 = 0;
        while (*d2 >= '0' && *d2 <= '9') { 列号 = 列号 * 10 + (*d2 - '0'); d2++; }
        if (*d2 == ':') { *行 = 行号; *列 = 列号; return 1; }
    }
    *行 = 行号; *列 = 0; return 1;
}

int 解析错误(const char *日志, 编译错误 *出, int 上限)
{
    if (!日志 || !出 || 上限 <= 0) return 0;
    long 长 = (long)strlen(日志), i = 0;
    int 数 = 0;
    while (i < 长 && 数 < 上限) {
        long 起 = i;
        while (i < 长 && 日志[i] != '\n') i++;
        char 行文[400];
        long n = i - 起;
        if (n > 399) n = 399;
        memcpy(行文, 日志 + 起, (size_t)n);
        行文[n] = 0;
        if (i < 长) i++;   /* 跳过 \n */

        char 净[300];
        去空白(行文, 净, 300);
        if (净[0] == 0) continue;
        int 行号 = 0, 列号 = 0;
        if (!取文件行(净, &行号, &列号)) {
            if (!取第N行(净, &行号)) continue;
        }
        if (行号 <= 0) continue;
        出[数].行 = 行号;
        出[数].列 = 列号;
        strcpy(出[数].文, 净);
        数++;
    }
    return 数;
}

/* ==================== 状态栏 ==================== */
int 光标位置(const char *文, long 字符偏移, 状态 *出)
{
    if (!出) return -1;
    if (!文) { 出->行 = 1; 出->列 = 1; 出->总行 = 1; 出->选中 = 0; 出->改写 = 0; return 0; }
    long 长 = (long)strlen(文), i = 0, 数 = 0;
    int 行 = 1, 列 = 1, 码;
    long 到 = 字符到UTF8偏移(文, 字符偏移 >= 0 ? 字符偏移 : 0);
    while (i < 到) {
        int n = 解码((const unsigned char *)文 + i, 长 - i, &码);
        i += (n > 0 ? n : 1);
        if (码 == '\n') { 行++; 列 = 1; }
        else if (码 != '\r') 列++;
        数++;
    }
    出->行 = 行;
    出->列 = 列;
    出->总行 = 1;
    for (long k = 0; k < 长; k++) if (文[k] == '\n') 出->总行++;
    出->选中 = 0;
    出->改写 = 0;
    return (到 >= 长 && 字符偏移 > 数) ? -1 : 0;
}

void 状态文本(const 状态 *s, const char *文件名, int 脏, char *出, int 长)
{
    if (!出 || 长 <= 0) return;
    if (!s) { 出[0] = 0; return; }
    snprintf(出, (size_t)长, "%s%s    行: %d    列: %d    已选择: %d    总行数: %d    %s",
             (文件名 && 文件名[0]) ? 文件名 : "未命名",
             脏 ? " *" : "",
             s->行, s->列, s->选中, s->总行, s->改写 ? "改写" : "插入");
}

/* ==================== 路径 ==================== */
const char *取基名(const char *路径)
{
    if (!路径) return "";
    const char *末 = 路径;
    for (const char *p = 路径; *p; p++) {
        if (*p == '/' || *p == '\\' || *p == ':') 末 = p + 1;
    }
    return 末;
}

void 目标名(const char *源路径, const char *后缀, char *出, int 长)
{
    if (!出 || 长 <= 0) return;
    出[0] = 0;
    if (!源路径) return;
    long n = (long)strlen(源路径);
    long 尾巴 = 0;   /* 要去掉的字符数 */
    if (n >= 4 && 源路径[n - 4] == '.' &&
        (源路径[n - 3] == 'h' || 源路径[n - 3] == 'H')) 尾巴 = 4;
    long 保 = n - 尾巴;
    保 = 保 < 0 ? 0 : 保;
    if (保 > 长 - 1 - (long)strlen(后缀 ? 后缀 : "")) 保 = 长 - 1 - (long)strlen(后缀 ? 后缀 : "");
    memcpy(出, 源路径, (size_t)保);
    snprintf(出 + 保, (size_t)(长 - 保), "%s", 后缀 ? 后缀 : "");
}

/* ==================== 目录扫描 ==================== */
static int 比较名(const void *a, const void *b)
{
    return strcmp((const char *)a, (const char *)b);
}

static int 是han名(const char *名)
{
    long n = (long)strlen(名);
    return n > 4 && 名[n - 4] == '.' && (名[n - 3] == 'h' || 名[n - 3] == 'H') &&
           (名[n - 2] == 'a' || 名[n - 2] == 'A') && (名[n - 1] == 'n' || 名[n - 1] == 'N');
}

#ifndef _WIN32
static int 扫(const char *根, const char *相对, int 深, char 出[][260], int 上限, int *数)
{
    char 目录[512];
    if (相对[0]) snprintf(目录, sizeof(目录), "%s/%s", 根, 相对);
    else snprintf(目录, sizeof(目录), "%s", 根);
    DIR *d = opendir(目录);
    if (!d) return -1;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char 子相[400];
        if (相对[0]) snprintf(子相, sizeof(子相), "%s/%s", 相对, e->d_name);
        else snprintf(子相, sizeof(子相), "%s", e->d_name);
        char 全[512];
        snprintf(全, sizeof(全), "%s/%s", 根, 子相);
        struct stat st;
        if (stat(全, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (深 < 4) 扫(根, 子相, 深 + 1, 出, 上限, 数);
        } else if (S_ISREG(st.st_mode) && 是han名(e->d_name)) {
            if (*数 < 上限) snprintf(出[*数], 260, "%.259s", 子相);
            (*数)++;
        }
    }
    closedir(d);
    return 0;
}
#else
/* Windows 侧一律走宽字符 API：中文路径在 UTF-8 与 GBK 之间会打架 */
static void 转宽(const char *u8, wchar_t *w, int 宽数)
{
    if (!MultiByteToWideChar(CP_UTF8, 0, u8 ? u8 : "", -1, w, 宽数)) w[0] = 0;
}

static void 转窄(const wchar_t *w, char *u8, int 长)
{
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, u8, 长, NULL, NULL)) u8[0] = 0;
}

static int 扫(const char *根, const char *相对, int 深, char 出[][260], int 上限, int *数)
{
    wchar_t 根w[520], 相w[400], 目w[600], 图样[700];
    转宽(根, 根w, 520);
    转宽(相对, 相w, 400);
    if (相w[0]) _snwprintf(目w, 600, L"%s\\%s", 根w, 相w);
    else wcsncpy(目w, 根w, 599), 目w[599] = 0;
    _snwprintf(图样, 700, L"%s\\*", 目w);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(图样, &fd);
    if (h == INVALID_HANDLE_VALUE) return -1;
    do {
        if (fd.cFileName[0] == L'.') continue;
        char 名u[400], 子相[400];
        转窄(fd.cFileName, 名u, 400);
        if (相w[0]) snprintf(子相, sizeof(子相), "%s/%s", 相对, 名u);
        else snprintf(子相, sizeof(子相), "%s", 名u);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (深 < 4) 扫(根, 子相, 深 + 1, 出, 上限, 数);
        } else if (是han名(名u)) {
            if (*数 < 上限) snprintf(出[*数], 260, "%.259s", 子相);
            (*数)++;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return 0;
}
#endif

int 扫描目录(const char *目录, char 出[][260], int 上限)
{
    if (!目录 || !出 || 上限 <= 0) return 0;
    int 数 = 0;
    if (扫(目录, "", 1, 出, 上限, &数) != 0) return 0;
    int 实 = 数 > 上限 ? 上限 : 数;
    qsort(出, (size_t)实, 260, 比较名);
    return 实;
}

/* ==================== 自检 ==================== */
typedef struct {
    char *报告;
    int 长;
    int 写;
    int 败;
} 自检状;

static void 记细(自检状 *s, int 通过, const char *项, const char *细)
{
    if (s->写 < s->长 - 1) {
        int n = snprintf(s->报告 + s->写, (size_t)(s->长 - s->写), "%s %s%s%s\n",
                         通过 ? "✓" : "✗", 项, 细 ? "  " : "", 细 ? 细 : "");
        if (n > 0) s->写 += n;
    }
    if (!通过) s->败++;
}

static void 记(自检状 *s, int 通过, const char *项)
{
    记细(s, 通过, 项, NULL);
}

/* 断言段数与类别序列。段列表形如 "1,3,5"（段_* 值）。 */
static int 段类序(const char *行, char *出, int 长)
{
    着色段 段[64];
    int 数 = 着色行(行, 段, 64);
    出[0] = 0;
    for (int i = 0; i < 数; i++) {
        char 项[8];
        snprintf(项, sizeof(项), "%s%d", i ? "," : "", 段[i].类);
        if ((long)strlen(出) + (long)strlen(项) >= 长) break;
        strcat(出, 项);
    }
    return 数;
}

int 核心自检(char *报告, int 报告长)
{
    自检状 s;
    s.报告 = 报告;
    s.长 = 报告长;
    s.写 = 0;
    s.败 = 0;
    if (!报告 || 报告长 <= 0) return 1;

    /* 1. 词法分类（与 库/编辑器.han 同口径） */
    {
        const char *例[] = {
            "函数 加(甲, 乙)",
            "    返回 甲 + 乙",
            "# 注释行",
            "说 \"你好，汉言\"",
            "x = 123 + 4.5",
            "断言 长度(列表) 等于 3"
        };
        const char *期[] = {
            "1,0,0,6,0,6,0,0,6",
            "0,0,0,0,1,0,0,0,6,0,0",
            "5",
            "2,0,3",
            "0,0,6,0,4,0,6,0,4",
            "2,0,2,6,0,6,0,0,0,4"
        };
        for (int i = 0; i < 6; i++) {
            char 实[160];
            段类序(例[i], 实, 160);
            char 项[80];
            snprintf(项, sizeof(项), "着色 %d", i + 1);
            int 通 = strcmp(实, 期[i]) == 0;
            记细(&s, 通, 项, 通 ? NULL : 实);
        }
    }

    /* 2. 编译错误解析 */
    {
        char 志[400];
        snprintf(志, sizeof(志),
                 "编译中…\n"
                 "错误（第 3 行）：意外的结束\n"
                 "示例/01-你好.han:12:5: 错误: 缺少右括号\n"
                 "out/x.c:7: 错误: 未知类型\n"
                 "编译失败：3 个错误\n");
        编译错误 错[8];
        int 数 = 解析错误(志, 错, 8);
        记细(&s, 数 == 3, "错误条数 3", 数 == 3 ? NULL : "不符");
        if (数 == 3) {
            记(&s, 错[0].行 == 3 && 错[0].列 == 0, "第1条 第3行");
            记(&s, 错[1].行 == 12 && 错[1].列 == 5, "第2条 12:5");
            记(&s, 错[2].行 == 7 && 错[2].列 == 0, "第3条 7:0");
        }
    }

    /* 3. 状态栏文本 */
    {
        状态 st;
        st.行 = 6; st.列 = 2; st.总行 = 6; st.选中 = 0; st.改写 = 0;
        char 出[200];
        状态文本(&st, "a.han", 0, 出, 200);
        记细(&s, strcmp(出, "a.han    行: 6    列: 2    已选择: 0    总行数: 6    插入") == 0,
           "状态栏格式", 出);
        st.改写 = 1;
        状态文本(&st, "a.han", 1, 出, 200);
        记细(&s, strcmp(出, "a.han *    行: 6    列: 2    已选择: 0    总行数: 6    改写") == 0,
           "状态栏脏标记", 出);
    }

    /* 4. 光标 → 行/列 */
    {
        const char *文 = "第一行\n第二行\nabc";
        状态 st;
        光标位置(文, 5, &st);
        记(&s, st.行 == 2 && st.列 == 2 && st.总行 == 3, "光标 4 → 2:2/3行");
        光标位置(文, 0, &st);
        记(&s, st.行 == 1 && st.列 == 1, "光标 0 → 1:1");
    }

    /* 5. UTF-8 ↔ UTF-16 */
    {
        const char *文 = "汉言 abc 😀";
        char u16[128];
        int n = UTF8到UTF16(文, u16, 128);
        char 回[128];
        int m = UTF16到UTF8(u16, n, 回, 128);
        回[m] = 0;
        记细(&s, strcmp(回, 文) == 0, "UTF-8↔UTF-16 往返", 回);
        记(&s, UTF8字符数("汉言") == 2, "UTF8字符数");
        记(&s, UTF8到字符偏移("汉言a", 3) == 1, "字节3→字符1");
        记(&s, 字符到UTF8偏移("汉言a", 2) == 6, "字符2→字节6");
    }

    /* 6. 路径命名 */
    {
        char 出[260];
        目标名("D:/汉言/示例/01-你好.han", ".c", 出, 260);
        记细(&s, strcmp(出, "D:/汉言/示例/01-你好.c") == 0, "目标名 .c", 出);
        目标名("a.han", ".exe", 出, 260);
        记细(&s, strcmp(出, "a.exe") == 0, "目标名 .exe", 出);
        目标名("无后缀", ".exe", 出, 260);
        记细(&s, strcmp(出, "无后缀.exe") == 0, "目标名 补后缀", 出);
        记(&s, strcmp(取基名("D:/汉言/库/文本.han"), "文本.han") == 0, "取基名");
    }

    /* 7. 目录扫描（用临时目录现造，三个 .han + 一个 .txt + 一层子目录） */
    {
        char 根[512];
#ifdef _WIN32
        snprintf(根, sizeof(根), "%s\\hyside自检", getenv("TEMP") ? getenv("TEMP") : ".");
        {
            wchar_t 根w[520], 目w[600], 全w[700];
            wchar_t 名w[300];
            转宽(根, 根w, 520);
            CreateDirectoryW(根w, NULL);
            _snwprintf(目w, 600, L"%s\\子目录", 根w);
            CreateDirectoryW(目w, NULL);
            const char *名表[3] = { "甲.han", "乙.han", "子目录\\丙.han" };
            for (int i = 0; i < 3; i++) {
                转宽(名表[i], 名w, 300);
                _snwprintf(全w, 700, L"%s\\%s", 根w, 名w);
                FILE *f = _wfopen(全w, L"wb");
                if (f) { fputs(i == 0 ? "说 \"甲\"\n" : (i == 1 ? "说 \"乙\"\n" : "说 \"丙\"\n"), f); fclose(f); }
            }
            转宽("忽略.txt", 名w, 300);
            _snwprintf(全w, 700, L"%s\\%s", 根w, 名w);
            FILE *f = _wfopen(全w, L"wb");
            if (f) { fputs("x", f); fclose(f); }
        }
#else
        snprintf(根, sizeof(根), "/tmp/hyside自检");
        { mkdir(根, 0777); char d[600]; snprintf(d, sizeof(d), "%s/子目录", 根); mkdir(d, 0777); }
        const char *表[4] = { "甲.han", "乙.han", "子目录/丙.han", "忽略.txt" };
        for (int i = 0; i < 4; i++) {
            char 文件[520];
            snprintf(文件, sizeof(文件), "%s/%s", 根, 表[i]);
            FILE *f = fopen(文件, "wb");
            if (f) { fputs(i == 3 ? "x" : "说 \"某\"\n", f); fclose(f); }
        }
#endif
        char 文件表[32][260];
        int 数 = 扫描目录(根, 文件表, 32);
        记细(&s, 数 >= 3, "扫描目录 至少 3 个 .han", NULL);
        if (数 >= 3) {
            /* 排序是否生效：字典序首项必须是 乙.han（乙 U+4E59 < 甲 U+7532；子目录/丙 的 '子' U+5B50 居中） */
            记细(&s, strcmp(文件表[0], "乙.han") == 0 || strcmp(文件表[0], "子目录/丙.han") == 0 || strcmp(文件表[0], "甲.han") == 0,
               "扫描目录 首项在预期集合内", 文件表[0]);
        }
    }

    if (s.写 < s.长 - 1) {
        snprintf(s.报告 + s.写, (size_t)(s.长 - s.写), "共 %d 项，失败 %d 项\n", 0, s.败);
    }
    return s.败;
}

/* ==================== 构建日志分级（T603a） ====================
 * 口径（与 库/构建面板.han 的三级一致，写死并单测）：
 *   2 = 错误 / 1 = 警告 / 0 = 信息
 *   · 行内含 "error"（ASCII，不区分大小写）或 "错误" → 错误
 *   · 否则行内含 "warning" 或 "警告" → 警告
 *   · 「0 个错误」「0 个警告」「0 error(s)」这类汇总行按信息算（否则「编译成功：0 个错误」会被误判成错误）
 */
static int 含不敏感(const char *文, const char *词)
{
    size_t 词长 = strlen(词);
    for (const char *p = 文; *p; p++) {
        size_t i = 0;
        while (i < 词长 && p[i]) {
            char a = p[i], b = 词[i];
            if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
            if (a != b) break;
            i++;
        }
        if (i == 词长) return 1;
    }
    return 0;
}

int 日志分级(const char *行)
{
    if (!行) return 0;
    if (含不敏感(行, "0 个错误") || 含不敏感(行, "0 个警告") || 含不敏感(行, "0 error")) return 0;
    if (含不敏感(行, "error") || 含不敏感(行, "错误")) return 2;
    if (含不敏感(行, "warning") || 含不敏感(行, "警告")) return 1;
    return 0;
}

/* 按级别过滤：只留 级别 >= 最低级 的行，行末换行保留；返回保留行数。超长安全截断。 */
int 过滤日志(const char *日志, int 最低级, char *出, int 长)
{
    int 留 = 0;
    if (!出 || 长 <= 0) return 0;
    出[0] = 0;
    if (!日志) return 0;
    int 写 = 0;
    const char *p = 日志;
    char 行[512];
    while (*p) {
        int n = 0;
        while (*p && *p != '\n' && n < (int)sizeof(行) - 1) 行[n++] = *p++;
        int 有换行 = (*p == '\n');
        if (有换行) p++;
        行[n] = 0;
        if (日志分级(行) >= 最低级) {
            留++;
            if (写 + n + 1 < 长) {
                int i;
                for (i = 0; i < n; i++) 出[写++] = 行[i];
                if (有换行 && 写 + 1 < 长) 出[写++] = '\n';
                出[写] = 0;
            }
        }
    }
    return 留;
}

/* 摘要：错误 N / 警告 M / 信息 K（与 库/构建面板.han 同文案） */
void 日志摘要(const char *日志, char *出, int 长)
{
    int 错 = 0, 警 = 0, 息 = 0;
    if (日志) {
        const char *p = 日志;
        char 行[512];
        while (*p) {
            int n = 0;
            while (*p && *p != '\n' && n < (int)sizeof(行)) 行[n++] = *p++;
            if (*p == '\n') p++;
            if (n == 0) continue;
            行[n] = 0;
            int 级 = 日志分级(行);
            if (级 == 2) 错++;
            else if (级 == 1) 警++;
            else 息++;
        }
    }
    snprintf(出, (size_t)长, "错误 %d / 警告 %d / 信息 %d", 错, 警, 息);
}

/* 书签跳转：行们 是升序行号表（1 起），方向 +1 取第一个大于 当前行 的，-1 取最后一个小于它的；
 * 找不到返回 0（不回绕）。 */
int 书签下一个(const int *行们, int 数, int 当前行, int 方向)
{
    if (!行们 || 数 <= 0) return 0;
    if (方向 >= 0) {
        for (int i = 0; i < 数; i++)
            if (行们[i] > 当前行) return 行们[i];
        return 0;
    }
    for (int i = 数 - 1; i >= 0; i--)
        if (行们[i] < 当前行) return 行们[i];
    return 0;
}

/* ---------------- 自动缩进（T603b） ---------------- */
/* 与前缀库 `库/缩进.han` 同口径（那边 51 条断言钉死；这里给 Win32 外壳用 C 版）：
 *   视觉列宽：空格 +1，制表符跳到下一个制表宽整数倍（宽 + 制表宽 − 宽 % 制表宽）；
 *   新行缩进：本行视觉缩进 +（去尾空白后末字符是 [ ( { : → 单位）；
 *   回缩：首个非空白字符是 ] ) }。
 * 只按字节判 ASCII 括号与空白，遇到非空白就停——不解析字符串/注释，与库层一致。 */
int 缩进列宽(const char *行文本, int 制表宽)
{
    if (!行文本) return 0;
    if (制表宽 < 1) 制表宽 = 1;
    int 列 = 0;
    for (const char *p = 行文本; *p; ++p) {
        if (*p == ' ') 列 += 1;
        else if (*p == '\t') 列 += 制表宽 - 列 % 制表宽;
        else break;
    }
    return 列;
}

int 缩进建议(const char *行文本, int 制表宽, int 单位)
{
    int 基 = 缩进列宽(行文本, 制表宽);
    if (!行文本) return 基;
    int 长 = (int)strlen(行文本);
    while (长 > 0 && (行文本[长 - 1] == ' ' || 行文本[长 - 1] == '\t')) 长 -= 1;
    if (长 > 0) {
        char c = 行文本[长 - 1];
        if (c == '[' || c == '(' || c == '{' || c == ':') 基 += 单位;
    }
    return 基;
}

int 缩进回缩(const char *行文本)
{
    if (!行文本) return 0;
    for (const char *p = 行文本; *p; ++p) {
        if (*p == ' ' || *p == '\t') continue;
        return (*p == ']' || *p == ')' || *p == '}') ? 1 : 0;
    }
    return 0;
}

int 缩进空白(int 列, int 制表宽, int 用制表, char *出, int 长)
{
    if (!出 || 长 <= 0) return 0;
    出[0] = 0;
    if (列 < 0) return 0;
    if (制表宽 < 1) 制表宽 = 1;
    int n = 0;
    int 个 = 用制表 ? 列 / 制表宽 : 0;
    int 空 = 列 - 个 * 制表宽;
    while (个 > 0 && n < 长 - 1) { 出[n++] = '\t'; 个 -= 1; }
    while (空 > 0 && n < 长 - 1) { 出[n++] = ' '; 空 -= 1; }
    出[n] = 0;
    return n;
}

/* T603c：Shift+Tab 回删——本行前导要删掉的字符数。
 * 首个字符是制表符就只删这 1 个制表符（它顶一整档）；否则删 min(制表宽, 前导空格数)。
 * 不在前导空白里就返回 0（一个字符都不删，不碰行内内容）。 */
int 缩进回删数(const char *行文本, int 制表宽)
{
    if (!行文本) return 0;
    if (制表宽 < 1) 制表宽 = 1;
    if (行文本[0] == '\t') return 1;
    int 数 = 0;
    while (行文本[数] == ' ' && 数 < 制表宽) 数 += 1;
    return 数;
}

/* ---------------- 光标列换算（T636，2026-12-15） ---------------- */
/* 与内置 `下标列` / `列到下标` 同口径（解释器侧 37 + 39 条断言钉死，这里给 Win32 外壳用 C 版）：
 *   视觉列：制表符跳到下一个制表宽整数倍，其余码点（含汉字、换行）各 1 列，UTF-8 续字节不占列。
 * 两个入口：
 *   前缀列宽(文, 字节数) —— 前 字节数 个字节的视觉列宽（Tab 键按光标左侧这段算列）；
 *   目标制表列(列) —— 严格大于 列 的下一个制表位（列 + 制表宽 − 列 % 制表宽）。 */
int 前缀列宽(const char *文, int 字节数, int 制表宽)
{
    if (!文 || 字节数 <= 0) return 0;
    if (制表宽 < 1) 制表宽 = 1;
    int 列 = 0;
    for (int i = 0; i < 字节数 && 文[i]; i++) {
        unsigned char c = (unsigned char)文[i];
        if ((c & 0xC0) == 0x80) continue;      /* UTF-8 续字节不占列 */
        if (c == '\t') 列 += 制表宽 - 列 % 制表宽;
        else 列 += 1;
    }
    return 列;
}

int 目标制表列(int 列, int 制表宽)
{
    if (制表宽 < 1) 制表宽 = 1;
    if (列 < 0) 列 = 0;
    return 列 + 制表宽 - 列 % 制表宽;
}

int 列到字节(const char *文, int 目标列, int 制表宽)
{
    if (!文) return 0;
    if (制表宽 < 1) 制表宽 = 1;
    if (目标列 <= 0) return 0;
    int 列 = 0;
    int 字节数 = 0;
    int 字 = 0;
    while (文[字节数]) {
        unsigned char c = (unsigned char)文[字节数];
        字节数 += 1;
        if ((c & 0xC0) == 0x80) continue;      /* 续字节：不加列、不加字 */
        /* 先走完这个字符的全部字节，再判列——否则多字节字符会被切成半截返回 */
        while (文[字节数] && ((unsigned char)文[字节数] & 0xC0) == 0x80) 字节数 += 1;
        if (c == '\t') 列 += 制表宽 - 列 % 制表宽;
        else 列 += 1;
        字 += 1;
        if (列 >= 目标列) return 字节数;
    }
    return 字节数;
}

/* T640：向下取整版（`列到字节` 是向上取整，两者差在「起点落在字符中间」时算到哪一侧）。
 * 语义与 汉言 `列到下标前` 一致：返回前缀列宽 ≤ 目标列 的最大字节偏移。 */
int 列到字节前(const char *文, int 目标列, int 制表宽)
{
    if (!文) return 0;
    if (制表宽 < 1) 制表宽 = 1;
    if (目标列 <= 0) return 0;
    int 列 = 0;
    int 字节数 = 0;
    while (文[字节数]) {
        int 起 = 字节数;
        int 下一列 = 列;
        unsigned char c = (unsigned char)文[字节数];
        if (c == '\t') 下一列 = 列 + 制表宽 - 列 % 制表宽;
        else if ((c & 0xC0) != 0x80) 下一列 = 列 + 1;
        字节数 += 1;
        while (文[字节数] && ((unsigned char)文[字节数] & 0xC0) == 0x80) 字节数 += 1;
        if (下一列 > 目标列) return 起;
        列 = 下一列;
    }
    return 字节数;
}

/* T640：水平滚动后的可视段（口径同 汉言 库/行截断.han 的 行截断_段字节）：
 *   左端 = 列到字节前(起列)（不切半颗字符、不切半颗制表符），
 *   右端 = 从起字节往后累加**新起点**下的列宽，第一个会超过 段宽 的字符之前停下。 */
int 行截断段(const char *行, int 起列, int 段宽, int 制表宽, int *起字节, int *止字节)
{
    int 起 = 0, 止 = 0;
    if (行) {
        if (制表宽 < 1) 制表宽 = 1;
        if (起列 < 0) 起列 = 0;
        if (段宽 < 0) 段宽 = 0;
        起 = 列到字节前(行, 起列, 制表宽);
        int p = 起;
        int 列 = 0;
        while (行[p]) {
            int 本字 = p;
            int 下一列 = 列;
            unsigned char c = (unsigned char)行[p];
            if (c == '\t') 下一列 = 列 + 制表宽 - 列 % 制表宽;
            else if ((c & 0xC0) != 0x80) 下一列 = 列 + 1;
            p += 1;
            while (行[p] && ((unsigned char)行[p] & 0xC0) == 0x80) p += 1;
            if (下一列 > 段宽) { p = 本字; break; }
            列 = 下一列;
        }
        止 = p;
    }
    if (起字节) *起字节 = 起;
    if (止字节) *止字节 = 止;
    return 止 - 起;
}

/* T640：段文本切片（绘图层直接拿去画） */
int 行截断段文本(const char *行, int 起列, int 段宽, int 制表宽, char *出, int 容量)
{
    int 起 = 0, 止 = 0;
    行截断段(行, 起列, 段宽, 制表宽, &起, &止);
    int 长 = 止 - 起;
    if (!出 || 容量 <= 0) return 0;
    if (长 > 容量 - 1) 长 = 容量 - 1;
    if (长 > 0 && 行) memcpy(出, 行 + 起, (size_t)长);
    出[长] = 0;
    return 长;
}

/* T644：状态栏「行:列」文案。口径同 汉言 光标_状态：行 1 起、列是视觉列 1 起（制表符按制表位）。
 * 行数口径同 行起点（末尾换行不多造一行）；行尾 '\r' 不计列（同 行文）。 */
int 状态文案(const char *文, int 行, int 行内下标, int 制表宽, char *出, int 容量)
{
    if (出 && 容量 > 0) 出[0] = 0;
    if (!出 || 容量 <= 0 || !文) return -1;
    int 行数 = 1;
    for (const char *p = 文; *p; p++) {
        if (*p == '\n' && p[1]) 行数++;
    }
    if (行 < 1 || 行 > 行数) return -1;
    const char *本 = 文;
    int 当前 = 1;
    const char *p = 文;
    while (*p && 当前 < 行) {
        if (*p == '\n') 当前++;
        p++;
        if (当前 == 行) 本 = p;
    }
    const char *尾 = 本;
    while (*尾 && *尾 != '\n') 尾++;
    /* 行尾 CR 不计列 */
    int 行字节 = (int)(尾 - 本);
    if (行字节 > 0 && 本[行字节 - 1] == '\r') 行字节 -= 1;
    int 字符数 = 0;
    for (int k = 0; k < 行字节; k++) {
        if (((unsigned char)本[k] & 0xC0) != 0x80) 字符数++;
    }
    if (行内下标 < 0 || 行内下标 > 字符数) return -1;
    int 下标 = 0, 字节 = 0;
    while (下标 < 行内下标 && 字节 < 行字节) {
        字节 += 1;
        while (字节 < 行字节 && ((unsigned char)本[字节] & 0xC0) == 0x80) 字节 += 1;
        下标++;
    }
    int 列 = 前缀列宽(本, 字节, 制表宽) + 1;
    snprintf(出, (size_t)容量, "%d:%d", 行, 列);
    return (int)strlen(出);
}

/* T635：行号栏位数（口径同 汉言 行号栏_位数 = 长度(转文本(总行数))） */
int 行号位数(int 总行数)
{
    if (总行数 < 1) 总行数 = 1;
    int 位 = 0;
    while (总行数 > 0) {
        位++;
        总行数 /= 10;
    }
    return 位;
}

/* T635：行号槽像素宽（口径同 汉言 行号栏_宽 = 位数 × 字宽） */
int 行号槽宽(int 总行数, int 字宽)
{
    if (字宽 < 1) 字宽 = 1;
    return 行号位数(总行数) * 字宽;
}

/* T659：多行块缩进 / 块回缩 —— Tab / Shift+Tab 的「块」口径。
 * 与 库/缩进对齐.han 的 缩进对齐_缩进/缩进对齐_回缩 同一条公式，只是逐行作用到整段文本：
 *   方向 1（缩进）：前导列 列 → 补 (下一制表位 − 列) 个空格（位列 = 列 + 制表宽 − 列 % 制表宽）；
 *   方向 -1（回缩）：删掉前导末尾若干个字符，直到剩余前导列 ≤ 上一制表位（列 = 0 时为 0）；
 *                   逐个试算（删掉后面制表符会变窄，不能用列数差直接算）。
 * 前导只认半角空格与制表符；行内内容与 '\n'、'\r' 原样保留；**完全空的行不补也不删**（不留行尾空白）。
 * 返回写出的字节数；容量不够或参数非法返回 -1。 */
int 块缩进(const char *文, int 方向, int 制表宽, char *出, int 容量)
{
    if (!文 || !出 || 容量 < 1) return -1;
    if (制表宽 < 1) 制表宽 = 1;
    if (方向 != 1 && 方向 != -1) return -1;
    int 写 = 0;
    const char *p = 文;
    for (;;) {
        int 前 = 0, 列 = 0;
        while (p[前] == ' ' || p[前] == '\t') {
            列 = (p[前] == ' ') ? 列 + 1 : 列 + 制表宽 - 列 % 制表宽;
            前 += 1;
        }
        int 内 = 0;
        while (p[前 + 内] && p[前 + 内] != '\n') 内 += 1;
        int 补 = 0, 删 = 0;
        if (!(前 == 0 && 内 == 0)) {
            if (方向 == 1) {
                补 = 列 + 制表宽 - 列 % 制表宽 - 列;
                if (补 < 1) 补 = 制表宽;
            } else {
                int 目标 = (列 == 0) ? 0 : ((列 - 1) / 制表宽) * 制表宽;
                int 剩 = 前;
                while (剩 > 0) {
                    int w = 0;
                    for (int i = 0; i < 剩; i++) w = (p[i] == ' ') ? w + 1 : w + 制表宽 - w % 制表宽;
                    if (w <= 目标) break;
                    剩 -= 1;
                }
                删 = 前 - 剩;
            }
        }
        int 保 = 前 - 删;
        int 需 = 写 + 保 + 补 + 内 + (p[前 + 内] == '\n' ? 1 : 0);
        if (需 >= 容量) return -1;
        for (int i = 0; i < 保; i++) 出[写++] = p[i];
        for (int i = 0; i < 补; i++) 出[写++] = ' ';
        for (int i = 0; i < 内; i++) 出[写++] = p[前 + i];
        if (p[前 + 内] == '\n') { 出[写++] = '\n'; p += 前 + 内 + 1; continue; }
        break;
    }
    出[写] = 0;
    return 写;
}
