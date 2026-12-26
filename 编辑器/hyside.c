/* 汉言编辑器 hyside —— Dev-C++ 型 Windows 窗口外壳
 *
 * 形态照 Dev-C++（Bloodshed / Embarcadero 5.x、小熊猫 6.x）：
 *   菜单栏：文件 / 编辑 / 搜索 / 视图 / 项目 / 运行 / 工具 / 帮助
 *   工具栏：新建 打开 保存 | 编译 运行 编译运行 | 语法检查 查找
 *   左侧工程面板、右侧带标签的编辑区、下方「编译日志 / 运行输出」页、底部状态栏
 *   快捷键与本机 Dev-C++ 一致：F9 编译、F10 运行、F11 编译运行、F12 全部重新编译、
 *   Ctrl+F9 语法检查、Ctrl+N/O/S/F/H/G/Z/X/C/V/A、F3 查找下一个
 *
 * 零第三方依赖：只用 user32 / gdi32 / comdlg32 / shell32 与系统自带的 RichEdit，
 * 没有 GTK/Qt/Scintilla，也没有任何第三方安装包。
 *
 * 判定逻辑（切词着色、编译错误解析、状态栏、文件树）全在 核心.c，这里只管窗口与消息。
 */
#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <commdlg.h>
#include <richedit.h>
#include <shlobj.h>
#include <shellapi.h>
#include <wchar.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "核心.h"

/* ==================== 常量 ==================== */
#define 主类 L"汉言编辑器主窗"
#define 工具栏类 L"HY工具栏"
#define 文件树类 L"HY工程树"
#define 标签类 L"HY标签条"
#define 状态类 L"HY状态栏"
#define 行号类 L"HY行号槽"
#define 槽宽 46

#define 最大文档 16
#define 输出高 150
#define 工具栏高 32
#define 状态高 24
#define 标签高 24
#define 树宽 190

enum {
    ID_新建 = 100, ID_打开, ID_保存, ID_另存为, ID_关闭, ID_打开文件夹, ID_退出,
    ID_撤销 = 110, ID_剪切, ID_复制, ID_粘贴, ID_全选, ID_查找, ID_替换, ID_转到行, ID_复制全部,
    ID_查找下一个 = 120,
    ID_工程面板 = 130, ID_输出面板, ID_放大, ID_缩小,
    ID_日志全部, ID_日志警告, ID_日志错误,
    ID_编译当前 = 140,
    ID_编译 = 150, ID_运行, ID_编译运行, ID_重新编译, ID_语法检查, ID_运行参数,
    ID_设置种子 = 160, ID_设置编译器, ID_设置头目录, ID_生成C,
    ID_编译链自检 = 175, ID_关于 = 170, ID_快捷键, ID_语法手册, ID_说明文档
};

/* 工具栏按钮 */
typedef struct { int id; const wchar_t *文; int 分隔; } 按钮项;
static const 按钮项 按钮表[] = {
    { ID_新建, L"新建", 0 }, { ID_打开, L"打开", 0 }, { ID_保存, L"保存", 1 },
    { ID_编译, L"编译", 0 }, { ID_运行, L"运行", 0 }, { ID_编译运行, L"编译运行", 0 },
    { ID_重新编译, L"全部重编", 1 }, { ID_语法检查, L"语法检查", 1 }, { ID_查找, L"查找", 0 }
};
#define 按钮数 ((int)(sizeof(按钮表) / sizeof(按钮表[0])))

/* ==================== 全局 ==================== */
typedef struct {
    wchar_t 路径[260];
    int 脏;
    char *文;          /* UTF-8 全文；切到该文档时灌进 RichEdit */
} 文档;

static HINSTANCE 实例;
static HWND 主窗, 工栏, 树, 编签, 编辑, 出签, 输出, 状态栏窗, 行号槽;
static int 行高 = 20;
static WNDPROC 富文本原过程;
static HFONT 界面字体, 编辑字体, 标题字体;
static int 字号 = 16;

static 文档 文档表[最大文档];
static int 文档数 = 0, 当前 = -1;

static char *日志文 = NULL;          /* 编译日志（UTF-8，含映射） */
static char *运行文 = NULL;          /* 运行输出 */
static int 输出页 = 0;               /* 0 编译日志 / 1 运行输出 */
static int 日志行映射[4096];         /* 日志第 N 行 → 错误序号+1（0 = 不是错误行） */
static 编译错误 错误表[64];
static int 错误数 = 0;

static wchar_t 工程目录[260];
static wchar_t 文件表[512][260];
static int 文件数 = 0, 树滚动 = 0;
static int 显示工程 = 1, 显示输出 = 1;
static int 日志级别 = 0;             /* 编译日志分级过滤：0 全部 / 1 警告+错误 / 2 只要错误 */
static HMENU 视图条 = NULL;

static char 种子路径[520] = "";
static char C编译器[260] = "";
static int 编译器主版本 = 0;
static char 头目录[520] = "";

static wchar_t 状态串[512];
static int 高亮还有 = 0;
static int 文件选中 = -1;
static wchar_t 查找词[260] = L"";

/* 宽字符版路径工具（核心层只有 UTF-8 版） */
static const wchar_t *取基名_w(const wchar_t *路径)
{
    const wchar_t *末 = 路径 ? 路径 : L"";
    for (const wchar_t *p = 末; *p; p++) if (*p == L'\\' || *p == L'/') 末 = p + 1;
    return 末;
}

static void 目标名_w(const wchar_t *源, const wchar_t *后缀, wchar_t *出, int 长)
{
    if (!出 || 长 <= 0) return;
    出[0] = 0;
    if (!源) return;
    int n = (int)wcslen(源), 尾 = 0;
    if (n >= 4 && 源[n - 4] == L'.' &&
        (源[n - 3] == L'h' || 源[n - 3] == L'H')) 尾 = 4;
    int 保 = n - 尾;
    if (保 < 0) 保 = 0;
    int 后 = (int)wcslen(后缀 ? 后缀 : L"");
    if (保 > 长 - 1 - 后) 保 = 长 - 1 - 后;
    wmemcpy(出, 源, (size_t)保);
    出[保] = 0;
    wcsncat(出, 后缀 ? 后缀 : L"", (size_t)(长 - 保 - 1));
}

static HFONT 字体标签(void) { return 界面字体; }

/* ==================== 小工具 ==================== */
static void 串接(char **目标, const char *加)
{
    size_t 旧 = 目标 && *目标 ? strlen(*目标) : 0;
    size_t 新 = strlen(加 ? 加 : "");
    char *p = (char *)realloc(*目标, 旧 + 新 + 1);
    if (!p) return;
    if (旧 == 0) p[0] = 0;
    memcpy(p + 旧, 加 ? 加 : "", 新 + 1);
    *目标 = p;
}

static void 释放文(char **p) { if (*p) { free(*p); *p = NULL; } }

/* UTF-8 文件读写（不猜编码，明确按 UTF-8 走） */
static int 读文件(const wchar_t *路径, char **出)
{
    FILE *f = _wfopen(路径, L"rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = (char *)malloc((size_t)n + 1);
    if (!b) { fclose(f); return -1; }
    size_t r = fread(b, 1, (size_t)n, f);
    b[r] = 0;
    fclose(f);
    /* 去掉 UTF-8 BOM */
    if (r >= 3 && (unsigned char)b[0] == 0xEF && (unsigned char)b[1] == 0xBB && (unsigned char)b[2] == 0xBF) {
        memmove(b, b + 3, r - 3 + 1);
    }
    *出 = b;
    return (int)r;
}

static int 写文件(const wchar_t *路径, const char *文)
{
    FILE *f = _wfopen(路径, L"wb");
    if (!f) return -1;
    size_t n = strlen(文);
    fwrite(文, 1, n, f);
    fclose(f);
    return 0;
}

/* 宽字符 → UTF-8（带结尾 0），定义见「路径探测」一节 */
static void 宽到UTF8(const wchar_t *w, char *出, int 长);

/* ==================== 配置 ini ==================== */
static void 取配置路径(wchar_t *出, int 长)
{
    wchar_t 自身[520];
    GetModuleFileNameW(NULL, 自身, 520);
    wchar_t *点 = wcsrchr(自身, L'.');
    if (点) *点 = 0;
    _snwprintf(出, (size_t)长, L"%s.ini", 自身);
    出[长 - 1] = 0;
}

static void 读配置(void)
{
    wchar_t 配[520], 值[520];
    取配置路径(配, 520);
    char 转[520];
    GetPrivateProfileStringW(L"路径", L"种子", L"", 值, 520, 配);
    if (值[0]) { 宽到UTF8(值, 转, 520); strcpy(种子路径, 转); }
    GetPrivateProfileStringW(L"路径", L"编译器", L"", 值, 520, 配);
    if (值[0]) { 宽到UTF8(值, 转, 520); strcpy(C编译器, 转); }
    GetPrivateProfileStringW(L"路径", L"头目录", L"", 值, 520, 配);
    if (值[0]) { 宽到UTF8(值, 转, 520); strcpy(头目录, 转); }
    字号 = GetPrivateProfileIntW(L"外观", L"字号", 16, 配);
    if (字号 < 10) 字号 = 10;
    if (字号 > 40) 字号 = 40;
}

static void 写配置项(const wchar_t *项, const wchar_t *值)
{
    wchar_t 配[520];
    取配置路径(配, 520);
    WritePrivateProfileStringW(L"路径", 项, 值, 配);
}

/* ==================== 路径探测 ==================== */
static void 取自身目录(wchar_t *出, int 长)
{
    GetModuleFileNameW(NULL, 出, (DWORD)长);
    wchar_t *斜 = wcsrchr(出, L'\\');
    if (斜) 斜[1] = 0;
    出[长 - 1] = 0;
}

/* 在候选位置里找第一个存在的文件，命中则写进 出 */
static int 探测文件(const wchar_t *候选[], int 条, char *出, int 长)
{
    for (int i = 0; i < 条; i++) {
        DWORD 属性 = GetFileAttributesW(候选[i]);
        if (属性 != INVALID_FILE_ATTRIBUTES && !(属性 & FILE_ATTRIBUTE_DIRECTORY)) {
            宽到UTF8(候选[i], 出, 长);
            return 1;
        }
    }
    return 0;
}

/* 宽字符 → UTF-8，保证结尾有 0。
   核心层的 UTF16到UTF8 只返回写入字节数、不写结尾 0，直接 strcpy 会把栈上的垃圾字节带进路径。 */
static void 宽到UTF8(const wchar_t *w, char *出, int 长)
{
    if (!出 || 长 <= 0) return;
    memset(出, 0, (size_t)长);
    if (!w) return;
    UTF16到UTF8((const char *)w, (int)(wcslen(w) * 2), 出, 长 - 1);
    出[长 - 1] = 0;
}

static void 补编译器目录到PATH(const wchar_t *编译器);

/* 问编译器主版本号（gcc -dumpversion / clang --version 首行）。失败返回 0。 */
static int 问编译器版本(const wchar_t *exe)
{
    补编译器目录到PATH(exe); /* MSYS2 的 gcc 找不到自家 DLL 会直接退出，先把目录放进 PATH */
    wchar_t 命令[620];
    _snwprintf(命令, 620, L"\"%s\" -dumpversion", exe);
    命令[619] = 0;
    FILE *p = _wpopen(命令, L"r");
    if (!p) return 0;
    char 行[160];
    行[0] = 0;
    int 成功 = fgets(行, sizeof 行, p) != NULL;
    _pclose(p);
    if (!成功) return 0;
    int 主 = atoi(行);
    return 主 > 0 ? 主 : 0;
}

/* 常见安装位置：Windows 上 gcc 常常装了但没进 PATH。
   汉言头文件里有中文标识符，只有 GCC 10 以上才编得动，所以按版本挑最高的那个。 */
static const wchar_t *常见编译器路径[] = {
    L"C:\\msys64\\mingw64\\bin\\gcc.exe",
    L"D:\\msys64\\mingw64\\bin\\gcc.exe",
    L"C:\\msys64\\ucrt64\\bin\\gcc.exe",
    L"C:\\msys2\\mingw64\\bin\\gcc.exe",
    L"D:\\msys2\\mingw64\\bin\\gcc.exe",
    L"C:\\Program Files\\mingw64\\bin\\gcc.exe",
    L"C:\\Program Files (x86)\\mingw64\\bin\\gcc.exe",
    L"C:\\TDM-GCC-64\\bin\\gcc.exe",
    L"D:\\TDM-GCC-64\\bin\\gcc.exe",
    L"C:\\mingw64\\bin\\gcc.exe",
    L"D:\\mingw64\\bin\\gcc.exe",
    L"C:\\MinGW\\bin\\gcc.exe",
    L"C:\\Program Files\\Dev-Cpp\\MinGW64\\bin\\gcc.exe",
    L"C:\\Program Files (x86)\\Dev-Cpp\\MinGW64\\bin\\gcc.exe",
    L"D:\\Program Files\\Dev-Cpp\\MinGW64\\bin\\gcc.exe",
    L"D:\\Program Files (x86)\\Dev-Cpp\\MinGW64\\bin\\gcc.exe",
    L"C:\\Strawberry\\c\\bin\\gcc.exe",
    L"C:\\Program Files\\LLVM\\bin\\clang.exe",
    L"C:\\Program Files\\zig\\zig.exe",
    L"C:\\zig\\zig.exe",
};

/* 在常见目录里挑版本最高的编译器；返回选中的主版本（0 表示没找到） */
static int 挑选最佳编译器(wchar_t *出, int 长)
{
    int 最佳版 = 0;
    出[0] = 0;
    for (size_t i = 0; i < sizeof 常见编译器路径 / sizeof 常见编译器路径[0]; i++) {
        const wchar_t *路 = 常见编译器路径[i];
        if (GetFileAttributesW(路) == INVALID_FILE_ATTRIBUTES) continue;
        int 版 = 问编译器版本(路);
        if (版 > 最佳版) {
            最佳版 = 版;
            wcsncpy(出, 路, (size_t)长 - 1);
            出[长 - 1] = 0;
        }
    }
    return 最佳版;
}

/* 把编译器所在目录放进本进程 PATH，否则 gcc 找不到自己的 DLL（MSYS2 典型症状：静默退出码 1） */
static void 补编译器目录到PATH(const wchar_t *编译器)
{
    wchar_t 目录[520];
    wcsncpy(目录, 编译器, 519);
    目录[519] = 0;
    wchar_t *斜 = wcsrchr(目录, L'\\');
    if (!斜) return;
    *斜 = 0;
    static wchar_t 旧[4096];
    DWORD n = GetEnvironmentVariableW(L"PATH", 旧, 4096);
    if (n == 0 || n >= 4096) 旧[0] = 0;
    if (wcsstr(旧, 目录)) return;
    wchar_t 新[4600];
    _snwprintf(新, 4600, L"%s;%s", 目录, 旧);
    新[4599] = 0;
    SetEnvironmentVariableW(L"PATH", 新);
}

static void 探测默认路径(void)
{
    wchar_t 目录[520];
    取自身目录(目录, 520);

    if (!种子路径[0]) {
        wchar_t 甲[520], 乙[520], 丙[520], 丁[520], 戊[520], 己[520];
        _snwprintf(甲, 520, L"%s种子.exe", 目录);
        _snwprintf(乙, 520, L"%s..\\示例exe\\种子.exe", 目录);
        _snwprintf(丙, 520, L"%s..\\..\\种子.exe", 目录);
        _snwprintf(丁, 520, L"%s..\\..\\Windows\\示例exe\\种子.exe", 目录);
        /* T763：IDE 放在工程根目录时（用户常这么拷），种子在 Windows\示例exe\ 下 */
        _snwprintf(戊, 520, L"%sWindows\\示例exe\\种子.exe", 目录);
        _snwprintf(己, 520, L"%sWindows\\编辑器\\..\\示例exe\\种子.exe", 目录);
        const wchar_t *候[] = { 甲, 乙, 丙, 丁, 戊, 己 };
        探测文件(候, 6, 种子路径, 520);
    }
    if (!头目录[0]) {
        wchar_t 甲[520], 乙[520], 丙[520], 丁[520];
        _snwprintf(甲, 520, L"%s..\\..\\原生版", 目录);
        _snwprintf(乙, 520, L"%s..\\原生版", 目录);
        _snwprintf(丙, 520, L"%s原生版", 目录);
        _snwprintf(丁, 520, L"%s原生版", 目录);
        const wchar_t *候[] = { 甲, 乙, 丙, 丁 };
        for (int i = 0; i < 4; i++) {
            DWORD 属性 = GetFileAttributesW(候[i]);
            if (属性 != INVALID_FILE_ATTRIBUTES && (属性 & FILE_ATTRIBUTE_DIRECTORY)) {
                char 转[520];
                宽到UTF8(候[i], 转, 520);
                strcpy(头目录, 转);
                break;
            }
        }
    }
    if (!C编译器[0]) {
        /* 1) 先看 PATH；2) 再扫常见安装目录；两边都问版本，取最高的那个 */
        wchar_t 最佳[520];
        最佳[0] = 0;
        int 最佳版 = 0;
        const wchar_t *名[] = { L"gcc.exe", L"zig.exe", L"clang.exe" };
        for (int i = 0; i < 3; i++) {
            wchar_t 找到[520];
            if (SearchPathW(NULL, 名[i], NULL, 520, 找到, NULL)) {
                int 版 = 问编译器版本(找到);
                if (版 > 最佳版) {
                    最佳版 = 版;
                    wcsncpy(最佳, 找到, 519);
                    最佳[519] = 0;
                }
            }
        }
        wchar_t 扫到[520];
        int 扫版 = 挑选最佳编译器(扫到, 520);
        if (扫版 > 最佳版) {
            最佳版 = 扫版;
            wcsncpy(最佳, 扫到, 519);
            最佳[519] = 0;
        }
        if (最佳[0]) {
            char 转[260];
            宽到UTF8(最佳, 转, 260);
            strcpy(C编译器, 转);
            编译器主版本 = 最佳版;
        }
    }
}

/* ==================== 文档管理 ==================== */
static void 同步状态栏(void);
static void 刷新标签(void);
static void 刷新树(void);
static void 请求高亮(void);

static void 取编辑文本(char **出)
{
    int 长 = (int)SendMessageW(编辑, WM_GETTEXTLENGTH, 0, 0);
    wchar_t *w = (wchar_t *)malloc(((size_t)长 + 2) * sizeof(wchar_t));
    if (!w) return;
    SendMessageW(编辑, WM_GETTEXT, (WPARAM)长 + 1, (LPARAM)w);
    char *u = (char *)malloc((size_t)长 * 4 + 8);
    if (u) {
        int n = UTF16到UTF8((const char *)w, 长 * 2, u, (int)((size_t)长 * 4 + 8));
        u[n] = 0;
        *出 = u;
    }
    free(w);
}

static void 存当前文本(void)
{
    if (当前 < 0) return;
    char *u = NULL;
    取编辑文本(&u);
    释放文(&文档表[当前].文);
    文档表[当前].文 = u ? u : (char *)calloc(1, 1);
}

static void 灌入当前文本(void)
{
    if (当前 < 0) {
        SendMessageW(编辑, WM_SETTEXT, 0, (LPARAM)L"");
        return;
    }
    const char *u = 文档表[当前].文 ? 文档表[当前].文 : "";
    int 长 = (int)strlen(u);
    wchar_t *w = (wchar_t *)malloc(((size_t)长 + 2) * sizeof(wchar_t));
    if (!w) return;
    int n = UTF8到UTF16(u, (char *)w, (int)(((size_t)长 + 2) * sizeof(wchar_t)));
    w[n / 2] = 0;
    SendMessageW(编辑, WM_SETTEXT, 0, (LPARAM)w);
    free(w);
}

static int 找文档(const wchar_t *路径)
{
    for (int i = 0; i < 文档数; i++) {
        if (路径[0] && _wcsicmp(文档表[i].路径, 路径) == 0) return i;
    }
    return -1;
}

static void 激活(int 序)
{
    if (序 < 0 || 序 >= 文档数) return;
    if (序 == 当前) return;
    存当前文本();
    当前 = 序;
    灌入当前文本();
    刷新标签();
    同步状态栏();
    请求高亮();
}

static void 新建文档(void)
{
    if (文档数 >= 最大文档) {
        MessageBoxW(主窗, L"标签已满（16 个），请先关闭一个。", L"汉言编辑器", MB_ICONINFORMATION);
        return;
    }
    wchar_t 名[32];
    _snwprintf(名, 32, L"未命名%d", 文档数 + 1);
    文档 *d = &文档表[文档数];
    memset(d, 0, sizeof(*d));
    wcscpy(d->路径, 名);
    d->脏 = 0;
    d->文 = (char *)calloc(1, 1);
    当前 = 文档数;
    文档数++;
    灌入当前文本();
    刷新标签();
    同步状态栏();
    SetFocus(编辑);
}

static void 打开文档(const wchar_t *路径)
{
    int 已 = 找文档(路径);
    if (已 >= 0) { 激活(已); return; }
    if (文档数 >= 最大文档) {
        MessageBoxW(主窗, L"标签已满（16 个），请先关闭一个。", L"汉言编辑器", MB_ICONINFORMATION);
        return;
    }
    char *u = NULL;
    if (读文件(路径, &u) < 0) {
        MessageBoxW(主窗, L"打不开这个文件。", L"汉言编辑器", MB_ICONWARNING);
        return;
    }
    存当前文本();
    文档 *d = &文档表[文档数];
    memset(d, 0, sizeof(*d));
    wcsncpy(d->路径, 路径, 259);
    d->文 = u;
    d->脏 = 0;
    当前 = 文档数;
    文档数++;
    灌入当前文本();
    刷新标签();
    同步状态栏();
    请求高亮();
    SetFocus(编辑);
}

/* 保存：另存为=1 时强制弹另存对话框 */
static int 保存文档(int 另存为)
{
    if (当前 < 0) return 0;
    文档 *d = &文档表[当前];
    wchar_t 路径[520];
    wcscpy(路径, d->路径);

    int 需选 = 另存为 || wcsstr(路径, L"未命名") != NULL || wcschr(路径, L':') == NULL;
    if (需选) {
        wchar_t 名[260];
        wcsncpy(名, 取基名_w(路径), 259);
        OPENFILENAMEW 框;
        memset(&框, 0, sizeof(框));
        框.lStructSize = sizeof(框);
        框.hwndOwner = 主窗;
        框.lpstrFilter = L"汉言源文件 (*.han)\0*.han\0所有文件 (*.*)\0*.*\0";
        框.lpstrFile = 名;
        框.nMaxFile = 260;
        框.lpstrDefExt = L"han";
        框.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
        if (!GetSaveFileNameW(&框)) return 0;
        wcscpy(路径, 名);
    }
    存当前文本();
    if (写文件(路径, d->文 ? d->文 : "") != 0) {
        MessageBoxW(主窗, L"写不进这个文件。", L"汉言编辑器", MB_ICONWARNING);
        return 0;
    }
    wcscpy(d->路径, 路径);
    d->脏 = 0;
    刷新标签();
    同步状态栏();
    return 1;
}

static void 关闭文档(void)
{
    if (当前 < 0) return;
    文档 *d = &文档表[当前];
    if (d->脏) {
        int 答 = MessageBoxW(主窗, L"这份文件有未保存的改动，保存吗？", L"汉言编辑器",
                            MB_YESNOCANCEL | MB_ICONQUESTION);
        if (答 == IDCANCEL) return;
        if (答 == IDYES && !保存文档(0)) return;
    }
    释放文(&d->文);
    for (int i = 当前; i < 文档数 - 1; i++) 文档表[i] = 文档表[i + 1];
    文档数--;
    if (文档数 == 0) { 当前 = -1; 灌入当前文本(); }
    else { 当前 = 当前 < 文档数 ? 当前 : 文档数 - 1; 灌入当前文本(); }
    刷新标签();
    同步状态栏();
}

/* ==================== 着色 ==================== */
static COLORREF 段色(int 类)
{
    switch (类) {
    case 段_关键字: return RGB(0, 0, 192);
    case 段_内置: return RGB(128, 0, 128);
    case 段_文本: return RGB(163, 21, 21);
    case 段_数字: return RGB(0, 128, 128);
    case 段_注释: return RGB(0, 128, 0);
    case 段_运算符: return RGB(96, 96, 96);
    case 段_全角标点: return RGB(192, 96, 0);
    default: return RGB(0, 0, 0);
    }
}

/* 把 UTF-8 前缀折算成 UTF-16 码元数（RichEdit 的 cp 单位） */
static int u16宽(const char *u8, int 字节)
{
    if (字节 <= 0) return 0;
    char 小[512];
    int n = 字节 < (int)sizeof(小) - 2 ? 字节 : (int)sizeof(小) - 2;
    memcpy(小, u8, (size_t)n);
    小[n] = 0;
    char 宽[1024];
    int m = UTF8到UTF16(小, 宽, 1024);
    return m / 2;
}

static void 上色行(int 起始, int 长)
{
    if (长 <= 0) return;
    wchar_t *w = (wchar_t *)malloc(((size_t)长 + 2) * sizeof(wchar_t));
    char *u = (char *)malloc((size_t)长 * 4 + 8);
    if (!w || !u) { free(w); free(u); return; }
    TEXTRANGEW 区;
    区.chrg.cpMin = 起始;
    区.chrg.cpMax = 起始 + 长;
    区.lpstrText = w;
    SendMessageW(编辑, EM_GETTEXTRANGE, 0, (LPARAM)&区);
    int u16长 = (int)wcslen(w);
    int n = UTF16到UTF8((const char *)w, u16长 * 2, u, (int)((size_t)长 * 4 + 8));
    u[n] = 0;

    着色段 段[128];
    int 段数 = 着色行(u, 段, 128);   /* 核心层：UTF-8 行 → 分段 */

    CHARRANGE 原选;
    SendMessageW(编辑, EM_EXGETSEL, 0, (LPARAM)&原选);

    /* 先把整行刷成黑色正文，再上色：避免删字后残留旧色 */
    {
        CHARFORMAT2W cf;
        memset(&cf, 0, sizeof(cf));
        cf.cbSize = sizeof(cf);
        cf.dwMask = CFM_COLOR | CFM_BOLD;
        cf.dwEffects = 0;
        cf.crTextColor = RGB(0, 0, 0);
        CHARRANGE 全 = { 起始, 起始 + u16长 };
        SendMessageW(编辑, EM_EXSETSEL, 0, (LPARAM)&全);
        SendMessageW(编辑, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
    }
    for (int i = 0; i < 段数; i++) {
        int 前 = u16宽(u, 段[i].起);
        int 宽 = u16宽(u + 段[i].起, 段[i].长);
        if (宽 <= 0) continue;
        CHARFORMAT2W cf;
        memset(&cf, 0, sizeof(cf));
        cf.cbSize = sizeof(cf);
        cf.dwMask = CFM_COLOR | CFM_BOLD;
        cf.crTextColor = 段色(段[i].类);
        cf.dwEffects = (段[i].类 == 段_关键字) ? CFE_BOLD : 0;
        CHARRANGE 区2 = { 起始 + 前, 起始 + 前 + 宽 };
        SendMessageW(编辑, EM_EXSETSEL, 0, (LPARAM)&区2);
        SendMessageW(编辑, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
    }
    SendMessageW(编辑, EM_EXSETSEL, 0, (LPARAM)&原选);
    free(w);
    free(u);
}

/* 只刷可见区：整篇重刷在大文件上会卡 */
static void 执行高亮(void)
{
    if (当前 < 0) return;
    RECT rc;
    GetClientRect(编辑, &rc);
    int 行高 = 字号 + 4;
    int 可见 = (rc.bottom - rc.top) / (行高 > 0 ? 行高 : 18) + 3;
    int 首 = (int)SendMessageW(编辑, EM_GETFIRSTVISIBLELINE, 0, 0);
    int 总 = (int)SendMessageW(编辑, EM_GETLINECOUNT, 0, 0);
    int 末 = 首 + 可见;
    if (末 > 总) 末 = 总;
    for (int i = 首; i < 末; i++) {
        int 起 = (int)SendMessageW(编辑, EM_LINEINDEX, (WPARAM)i, 0);
        if (起 < 0) continue;
        int 长 = (int)SendMessageW(编辑, EM_LINELENGTH, (WPARAM)起, 0);
        上色行(起, 长);
    }
    高亮还有 = 0;
}

static void 请求高亮(void) { 高亮还有 = 1; SetTimer(主窗, 1, 120, NULL); }

/* ==================== 状态栏 ==================== */
static void 同步状态栏(void)
{
    int 行 = 1, 列 = 1, 总行 = 1, 选中 = 0;
    CHARRANGE 选;
    SendMessageW(编辑, EM_EXGETSEL, 0, (LPARAM)&选);
    int 光标 = 选.cpMin;
    行 = (int)SendMessageW(编辑, EM_EXLINEFROMCHAR, 0, (LPARAM)光标) + 1;
    int 行起 = (int)SendMessageW(编辑, EM_LINEINDEX, (WPARAM)(行 - 1), 0);
    /* T644：状态栏的「列」改**视觉列**（制表符按制表位跳、汉字按 1 列），口径同 核心.状态文案 / 汉言 光标_状态；
     * 先把本行 UTF-16 文本转成 UTF-8，再用 前缀列宽 算光标左侧的列数（CP_UTF8 下 EM_GETLINE 够用）。 */
    {
        int 前 = 光标 - 行起;
        wchar_t 行u[4096];
        char 行8[16384];
        行u[0] = 4095;
        int n = (int)SendMessageW(编辑, EM_GETLINE, (WPARAM)(行 - 1), (LPARAM)行u);
        if (n < 0) n = 0;
        if (n > 4095) n = 4095;
        行u[n] = 0;
        if (前 < 0) 前 = 0;
        if (前 > n) 前 = n;
        int m = UTF16到UTF8((const char *)行u, 前 * 2, 行8, (int)sizeof(行8));
        if (m < 0) m = 0;
        列 = 前缀列宽(行8, m, 4) + 1;
    }
    总行 = (int)SendMessageW(编辑, EM_GETLINECOUNT, 0, 0);
    选中 = 选.cpMax - 选.cpMin;
    状态 s;
    s.行 = 行; s.列 = 列; s.总行 = 总行; s.选中 = 选中; s.改写 = 0;
    char 名[300];
    名[0] = 0;
    int 脏 = 0;
    if (当前 >= 0) {
        文档 *d = &文档表[当前];
        int n = UTF16到UTF8((const char *)取基名_w(d->路径), (int)(wcslen(取基名_w(d->路径)) * 2), 名, 300);
        名[n] = 0;
        脏 = d->脏;
    }
    char 出[600];
    状态文本(&s, 名[0] ? 名 : "未命名", 脏, 出, 600);
    int w = MultiByteToWideChar(CP_UTF8, 0, 出, -1, 状态串, 512);
    (void)w;
    {
        wchar_t 标题[600];
        if (当前 >= 0) {
            const wchar_t *基 = 取基名_w(文档表[当前].路径);
            _snwprintf(标题, 600, L"汉言编辑器 —— %s%s", 基, 文档表[当前].脏 ? L" *" : L"");
        } else {
            wcsncpy(标题, L"汉言编辑器", 599);
        }
        标题[599] = 0;
        if (主窗) SetWindowTextW(主窗, 标题);
    }
    InvalidateRect(状态栏窗, NULL, TRUE);
}

/* ==================== 标签条 / 工具条 绘制 ==================== */
static void 刷新标签(void)
{
    InvalidateRect(编签, NULL, TRUE);
    InvalidateRect(主窗, NULL, FALSE);
}

static void 刷新树(void)
{
    文件数 = 0;
    if (工程目录[0]) {
        char 目[520];
        int n = UTF16到UTF8((const char *)工程目录, (int)(wcslen(工程目录) * 2), 目, 520);
        目[n] = 0;
        char 表[512][260];
        int 数 = 扫描目录(目, 表, 512);
        for (int i = 0; i < 数 && i < 512; i++) {
            int m = MultiByteToWideChar(CP_UTF8, 0, 表[i], -1, 文件表[i], 260);
            (void)m;
            文件数++;
        }
    }
    树滚动 = 0;
    InvalidateRect(树, NULL, TRUE);
}

/* ==================== 命令执行 ==================== */
static int 执行命令(const wchar_t *命令行, const wchar_t *工作目录, const char *标签)
{
    SECURITY_ATTRIBUTES sa;
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = NULL;
    sa.bInheritHandle = TRUE;
    HANDLE 读端 = NULL, 写端 = NULL;
    if (!CreatePipe(&读端, &写端, &sa, 0)) return -1;
    SetHandleInformation(读端, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = 写端;
    si.hStdError = 写端;
    si.hStdInput = NULL;

    wchar_t 缓冲[2048];
    wcsncpy(缓冲, 命令行, 2047);
    缓冲[2047] = 0;

    char 头[600];
    snprintf(头, sizeof(头), "> %s\n", 标签 ? 标签 : "");
    串接(&日志文, 头);
    日志行映射[0] = 0;

    BOOL 成 = CreateProcessW(NULL, 缓冲, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL,
                             工作目录 && 工作目录[0] ? 工作目录 : NULL, &si, &pi);
    CloseHandle(写端);
    if (!成) {
        char 错[400];
        snprintf(错, sizeof(错), "✗ 启动失败（错误码 %lu）：请检查路径设置（工具 → 设置…）\n",
                 (unsigned long)GetLastError());
        串接(&日志文, 错);
        CloseHandle(读端);
        return -1;
    }

    char 块[4096];
    DWORD 读 = 0;
    while (ReadFile(读端, 块, sizeof(块) - 1, &读, NULL) && 读 > 0) {
        块[读] = 0;
        /* stdout 与 stderr 混在一个管道里，CRLF → LF */
        for (DWORD i = 0; i < 读; i++) if (块[i] == '\r') 块[i] = ' ';
        串接(&日志文, 块);
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD 码 = 0;
    GetExitCodeProcess(pi.hProcess, &码);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(读端);

    char 尾[200];
    snprintf(尾, sizeof(尾), "\n（退出码 %lu）\n", (unsigned long)码);
    串接(&日志文, 尾);
    return (int)码;
}

/* 把日志文灌进输出控件，并按行建立「行号 → 错误」的映射 */
static void 刷新输出(void)
{
    错误数 = 0;
    memset(日志行映射, 0, sizeof(日志行映射));
    const char *文 = 输出页 == 0 ? (日志文 ? 日志文 : "") : (运行文 ? 运行文 : "");
    static char 过滤缓冲[65536];
    char 摘要[128];
    static char 文头[65792];
    if (输出页 == 0 && 日志级别 > 0 && 文[0]) {
        过滤日志(文, 日志级别, 过滤缓冲, (int)sizeof 过滤缓冲);
        日志摘要(文, 摘要, (int)sizeof 摘要);
        snprintf(文头, sizeof 文头, "%s\n%s", 摘要, 过滤缓冲);
        文 = 文头;
    }
    错误数 = 0;
    if (输出页 == 0 && 文[0]) {
        编译错误 全[64];
        int 数 = 解析错误(文, 全, 64);
        for (int i = 0; i < 数; i++) 错误表[i] = 全[i];
        错误数 = 数;
        /* 逐行标注：日志第 k 行若是错误行，记下它在 错误表 里的序号 */
        int 行 = 0;
        const char *p = 文;
        while (*p && 行 < 4096) {
            const char *换 = strchr(p, '\n');
            size_t n = 换 ? (size_t)(换 - p) : strlen(p);
            char 一[400];
            if (n < sizeof(一)) {
                memcpy(一, p, n);
                一[n] = 0;
                编译错误 单[4];
                if (解析错误(一, 单, 4) >= 1) {
                    for (int i = 0; i < 错误数; i++) {
                        if (错误表[i].行 == 单[0].行 && strcmp(错误表[i].文, 单[0].文) == 0) {
                            日志行映射[行] = i + 1;
                            break;
                        }
                    }
                }
            }
            行++;
            p = 换 ? 换 + 1 : p + n;
        }
    }
    if (!输出) return;
    int 长 = (int)strlen(文);
    wchar_t *w = (wchar_t *)malloc(((size_t)长 + 2) * sizeof(wchar_t));
    if (!w) return;
    int m = UTF8到UTF16(文, (char *)w, (int)(((size_t)长 + 2) * sizeof(wchar_t)));
    w[m / 2] = 0;
    SendMessageW(输出, WM_SETTEXT, 0, (LPARAM)w);
    free(w);
    /* 冻结时置灰不可编辑 */
    SendMessageW(输出, EM_SETREADONLY, TRUE, 0);
    InvalidateRect(出签, NULL, TRUE);
}

/* ==================== 编译 / 运行 ==================== */
static void 取目录(const wchar_t *路径, wchar_t *出, int 长)
{
    wcsncpy(出, 路径, (size_t)长 - 1);
    出[长 - 1] = 0;
    wchar_t *斜 = wcsrchr(出, L'\\');
    if (!斜) 斜 = wcsrchr(出, L'/');
    if (斜) 斜[1] = 0;
}

static int 当前源路径(wchar_t *出, int 长)
{
    if (当前 < 0) return 0;
    wcsncpy(出, 文档表[当前].路径, (size_t)长 - 1);
    出[长 - 1] = 0;
    if (!出[0]) return 0;
    /* 命令行/相对路径打开的文件先补成绝对路径，否则会被误判成「没存盘」 */
    if (!(出[0] && 出[1] == L':')) {
        wchar_t 绝对[520];
        DWORD n = GetFullPathNameW(出, 520, 绝对, NULL);
        if (n > 0 && n < 520) {
            wcsncpy(出, 绝对, (size_t)长 - 1);
            出[长 - 1] = 0;
        }
    }
    return 出[0] && 出[1] == L':';
}

static void 报日志(const char *文本)
{
    输出页 = 0;
    串接(&日志文, 文本);
    刷新输出();
}

/* 编译：种子 → 中间 .c → C 编译器 → .exe。返回 0 表示成功出 exe。 */
static int 编译当前(int 只语法)
{
    wchar_t 源[520];
    if (!当前源路径(源, 520)) {
        报日志("✗ 先把文件存盘（文件 → 保存），再编译。\n");
        return -1;
    }
    if (文档表[当前].脏) 保存文档(0);

    if (!种子路径[0]) 探测默认路径();
    if (!种子路径[0]) {
        报日志("✗ 找不到汉言编译器 种子.exe。请用「工具 → 设置编译器路径」指定。\n");
        return -1;
    }

    释放文(&日志文);
    日志文 = NULL;
    输出页 = 0;

    wchar_t 目录[520];
    取目录(源, 目录, 520);

    /* 1. 汉言 → C */
    wchar_t 中间[520];
    目标名_w(源, L".c", 中间, 520);
    {
        wchar_t 种子w[520];
        MultiByteToWideChar(CP_UTF8, 0, 种子路径, -1, 种子w, 520);
        wchar_t 命令行[1400];
        _snwprintf(命令行, 1400, L"\"%s\" -- \"%s\" -o \"%s\"", 种子w, 源, 中间);
        命令行[1399] = 0;
        int 码 = 执行命令(命令行, 目录, "种子 编译");
        if (码 != 0) {
            刷新输出();
            报日志("✗ 汉言编译器报错，见上方日志。\n");
            return -1;
        }
    }
    if (只语法) {
        刷新输出();
        报日志("✓ 语法检查通过。\n");
        return 0;
    }

    /* 2. C → exe */
    if (!C编译器[0]) 探测默认路径();
    if (!C编译器[0]) {
        刷新输出();
        报日志("✗ 找不到 C 编译器（gcc/zig/clang 都没在 PATH 里）。"
               "请用「工具 → 设置编译器」指定，或安装 MinGW-w64（MSYS2 / WinLibs）或 zig；也可先按「工具 → 编译链自检」看缺哪一项。\n");
        return -1;
    }
    wchar_t 编译器w[520];
    MultiByteToWideChar(CP_UTF8, 0, C编译器, -1, 编译器w, 520);

    wchar_t 产物[520];
    目标名_w(源, L".exe", 产物, 520);

    int 是zig = wcsstr(编译器w, L"zig") != NULL;
    int 是clang = wcsstr(编译器w, L"clang") != NULL;
    补编译器目录到PATH(编译器w);
    if (编译器主版本 <= 0) 编译器主版本 = 问编译器版本(编译器w);
    if (编译器主版本 > 0 && 编译器主版本 < 10) {
        char 警[220];
        _snprintf(警, sizeof 警,
                  "⚠ C 编译器主版本 %d 偏旧：汉言头文件含中文标识符，需要 GCC 10 以上（建议 MSYS2 或 WinLibs 新版 MinGW-w64）。\n",
                  编译器主版本);
        警[219] = 0;
        报日志(警);
    }
    wchar_t 命令行[1600];
    wchar_t 头w[520];
    头w[0] = 0;
    if (头目录[0]) MultiByteToWideChar(CP_UTF8, 0, 头目录, -1, 头w, 520);
    if (是zig) {
        _snwprintf(命令行, 1600, L"\"%s\" cc -target x86_64-windows-gnu -O2 %s%s%s -o \"%s\" \"%s\"",
                   编译器w, 头目录[0] ? L"-I\"" : L"", 头w, 头目录[0] ? L"\"" : L"", 产物, 中间);
    } else if (是clang) {
        _snwprintf(命令行, 1600,
                   L"\"%s\" -std=gnu11 -finput-charset=UTF-8 -fexec-charset=UTF-8 -O2 -static %s%s%s -o \"%s\" \"%s\" -lm",
                   编译器w, 头目录[0] ? L"-I\"" : L"", 头w, 头目录[0] ? L"\"" : L"", 产物, 中间);
    } else {
        _snwprintf(命令行, 1600,
                   L"\"%s\" -std=gnu11 -finput-charset=UTF-8 -fexec-charset=UTF-8 -O2 -static %s%s%s -o \"%s\" \"%s\" -lm",
                   编译器w, 头目录[0] ? L"-I\"" : L"", 头w, 头目录[0] ? L"\"" : L"", 产物, 中间);
    }
    命令行[1599] = 0;
    {
        char 提示[900];
        _snprintf(提示, sizeof 提示, "· C 编译器：%s\n· 头目录：%s\n",
                  C编译器, 头目录[0] ? 头目录 : "(未找到)");
        提示[899] = 0;
        报日志(提示);
    }
    int 码 = 执行命令(命令行, 目录, "C 编译");
    刷新输出();
    if (码 != 0) {
        报日志("✗ C 编译器报错（常见原因：编译器版本太旧不支持中文标识符、没装 gcc/zig，或 -I 头目录没指向 原生版）。\n");
        return -1;
    }
    {
        wchar_t 尾文[600];
        _snwprintf(尾文, 600, L"✓ 已生成：%s\n编译结果： 错误: 0    警告: 0\n", 产物);
        char 尾u[600];
        int n = UTF16到UTF8((const char *)尾文, (int)(wcslen(尾文) * 2), 尾u, 600);
        尾u[n] = 0;
        报日志(尾u);
    }
    return 0;
}

static void 运行产物(void)
{
    wchar_t 源[520];
    if (!当前源路径(源, 520)) {
        报日志("✗ 先存盘再运行。\n");
        return;
    }
    wchar_t 产物[520];
    目标名_w(源, L".exe", 产物, 520);
    if (GetFileAttributesW(产物) == INVALID_FILE_ATTRIBUTES) {
        报日志("✗ 还没有生成 exe，先按 F9 编译。\n");
        return;
    }
    char 旧日志[64];
    (void)旧日志;
    释放文(&运行文);
    运行文 = NULL;

    SECURITY_ATTRIBUTES sa;
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = NULL;
    sa.bInheritHandle = TRUE;
    HANDLE 读端 = NULL, 写端 = NULL;
    if (!CreatePipe(&读端, &写端, &sa, 0)) return;
    SetHandleInformation(读端, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW | STARTF_USECOUNTCHARS;
    si.wShowWindow = SW_SHOW;
    si.hStdOutput = 写端;
    si.hStdError = 写端;
    wchar_t 缓冲[600];
    wcsncpy(缓冲, 产物, 599);
    缓冲[599] = 0;
    wchar_t 目录[520];
    取目录(源, 目录, 520);
    BOOL 成 = CreateProcessW(NULL, 缓冲, NULL, NULL, TRUE, 0, NULL, 目录, &si, &pi);
    CloseHandle(写端);
    if (!成) {
        串接(&运行文, "✗ 起不来这个 exe。\n");
        输出页 = 1;
        刷新输出();
        CloseHandle(读端);
        return;
    }
    char 块[4096];
    DWORD 读 = 0;
    while (ReadFile(读端, 块, sizeof(块) - 1, &读, NULL) && 读 > 0) {
        块[读] = 0;
        for (DWORD i = 0; i < 读; i++) if (块[i] == '\r') 块[i] = ' ';
        串接(&运行文, 块);
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD 码 = 0;
    GetExitCodeProcess(pi.hProcess, &码);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(读端);
    char 尾[120];
    snprintf(尾, sizeof(尾), "\n（退出码 %lu）\n", (unsigned long)码);
    串接(&运行文, 尾);
    输出页 = 1;
    刷新输出();
}

/* ==================== 提示框（自绘模态） ==================== */
static wchar_t 提示结果[520];
static HWND 提示编辑;
static int 提示完成;

static LRESULT CALLBACK 提示过程(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_CREATE:
        return 0;
    case WM_COMMAND:
        if (LOWORD(w) == IDOK || LOWORD(w) == IDCANCEL) {
            if (LOWORD(w) == IDOK) GetWindowTextW(提示编辑, 提示结果, 520);
            提示完成 = 1;
            DestroyWindow(h);
            return 0;
        }
        break;
    case WM_CLOSE:
        提示完成 = 1;
        DestroyWindow(h);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static const wchar_t *提示(const wchar_t *标题, const wchar_t *初始)
{
    static int 注册过 = 0;
    if (!注册过) {
        WNDCLASSW wc;
        memset(&wc, 0, sizeof(wc));
        wc.lpfnWndProc = 提示过程;
        wc.hInstance = 实例;
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.lpszClassName = L"HY提示框";
        RegisterClassW(&wc);
        注册过 = 1;
    }
    提示结果[0] = 0;
    提示完成 = 0;
    HWND h = CreateWindowExW(WS_EX_DLGMODALFRAME, L"HY提示框", 标题,
                             WS_POPUP | WS_CAPTION | WS_SYSMENU,
                             CW_USEDEFAULT, CW_USEDEFAULT, 460, 150,
                             主窗, NULL, 实例, NULL);
    if (!h) return L"";
    提示编辑 = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", 初始 ? 初始 : L"",
                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                               16, 16, 420, 24, h, (HMENU)1000, 实例, NULL);
    SendMessageW(提示编辑, WM_SETFONT, (WPARAM)界面字体, TRUE);
    CreateWindowW(L"BUTTON", L"确定", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                  240, 56, 90, 28, h, (HMENU)IDOK, 实例, NULL);
    CreateWindowW(L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                  340, 56, 90, 28, h, (HMENU)IDCANCEL, 实例, NULL);
    SetFocus(提示编辑);
    ShowWindow(h, SW_SHOW);
    MSG msg;
    while (!提示完成 && GetMessageW(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 提示结果;
}

/* ==================== 子窗口过程 ==================== */
static LRESULT CALLBACK 工具栏过程(HWND h, UINT m, WPARAM w, LPARAM l)
{
    static int 悬停 = -1, 按下 = -1;
    switch (m) {
    case WM_CREATE: return 0;
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEMOVE: {
        int x = LOWORD(l), y = HIWORD(l);
        int 新 = -1;
        RECT rc;
        GetClientRect(h, &rc);
        int 左 = 4;
        for (int i = 0; i < 按钮数; i++) {
            const wchar_t *文 = 按钮表[i].文;
            HDC dc = GetDC(h);
            SelectObject(dc, 界面字体);
            SIZE sz;
            GetTextExtentPoint32W(dc, 文, (int)wcslen(文), &sz);
            ReleaseDC(h, dc);
            int 宽 = sz.cx + 18;
            if (x >= 左 && x < 左 + 宽 && y >= 4 && y < rc.bottom - 4) 新 = i;
            左 += 宽;
            if (按钮表[i].分隔) 左 += 10;
        }
        if (新 != 悬停) { 悬停 = 新; InvalidateRect(h, NULL, TRUE); }
        return 0;
    }
    case WM_MOUSELEAVE:
        悬停 = -1;
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_LBUTTONDOWN:
        按下 = 悬停;
        if (悬停 >= 0) SendMessageW(主窗, WM_COMMAND, (WPARAM)按钮表[悬停].id, 0);
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_LBUTTONUP:
        按下 = -1;
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        HBRUSH 背 = CreateSolidBrush(RGB(240, 240, 240));
        FillRect(dc, &rc, 背);
        DeleteObject(背);
        HPEN 线 = CreatePen(PS_SOLID, 1, RGB(200, 200, 200));
        HPEN 旧 = (HPEN)SelectObject(dc, 线);
        MoveToEx(dc, 0, rc.bottom - 1, NULL);
        LineTo(dc, rc.right, rc.bottom - 1);
        SelectObject(dc, 旧);
        DeleteObject(线);

        SelectObject(dc, 界面字体);
        SetBkMode(dc, TRANSPARENT);
        int 左 = 4;
        for (int i = 0; i < 按钮数; i++) {
            const wchar_t *文 = 按钮表[i].文;
            SIZE sz;
            GetTextExtentPoint32W(dc, 文, (int)wcslen(文), &sz);
            int 宽 = sz.cx + 18;
            RECT b = { 左, 4, 左 + 宽, rc.bottom - 5 };
            {
                COLORREF 填充 = RGB(252, 252, 252);
                if (i == 按下) 填充 = RGB(206, 220, 240);
                else if (i == 悬停) 填充 = RGB(228, 238, 250);
                HBRUSH 刷 = CreateSolidBrush(填充);
                FillRect(dc, &b, 刷);
                DeleteObject(刷);
                HPEN 框 = CreatePen(PS_SOLID, 1, i == 悬停 ? RGB(120, 160, 220) : RGB(205, 205, 205));
                HPEN 旧框 = (HPEN)SelectObject(dc, 框);
                Rectangle(dc, b.left, b.top, b.right, b.bottom);
                SelectObject(dc, 旧框);
                DeleteObject(框);
            }
            if (0) {
                HBRUSH 压 = CreateSolidBrush(RGB(206, 220, 240));
                FillRect(dc, &b, 压);
                DeleteObject(压);
            } else if (i == 悬停) {
                HBRUSH 热 = CreateSolidBrush(RGB(228, 238, 250));
                FillRect(dc, &b, 热);
                DeleteObject(热);
            }
            DrawTextW(dc, 文, -1, &b, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            左 += 宽;
            if (按钮表[i].分隔) {
                HPEN 隔 = CreatePen(PS_SOLID, 1, RGB(190, 190, 190));
                HPEN 旧2 = (HPEN)SelectObject(dc, 隔);
                MoveToEx(dc, 左 + 5, 7, NULL);
                LineTo(dc, 左 + 5, rc.bottom - 8);
                SelectObject(dc, 旧2);
                DeleteObject(隔);
                左 += 10;
            }
        }
        EndPaint(h, &ps);
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}

static LRESULT CALLBACK 树过程(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        HBRUSH 背 = CreateSolidBrush(RGB(250, 250, 250));
        FillRect(dc, &rc, 背);
        DeleteObject(背);
        RECT 头 = { 0, 0, rc.right, 22 };
        HBRUSH 头背 = CreateSolidBrush(RGB(232, 232, 232));
        FillRect(dc, &头, 头背);
        DeleteObject(头背);
        SelectObject(dc, 界面字体);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(60, 60, 60));
        RECT 头文 = { 8, 0, rc.right, 22 };
        DrawTextW(dc, L"项目管理", -1, &头文, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        int 行高 = 18;
        int 可见 = (rc.bottom - 26) / 行高;
        for (int i = 树滚动; i < 文件数 && i < 树滚动 + 可见 + 1; i++) {
            int y = 26 + (i - 树滚动) * 行高;
            RECT 项 = { 0, y, rc.right, y + 行高 };
            if (i == 文件选中) {
                HBRUSH 选 = CreateSolidBrush(RGB(210, 228, 250));
                FillRect(dc, &项, 选);
                DeleteObject(选);
            }
            /* 子目录项缩进 */
            int 缩 = wcschr(文件表[i], L'/') ? 20 : 8;
            RECT 文 = { 缩, y, rc.right - 2, y + 行高 };
            SetTextColor(dc, RGB(20, 20, 20));
            DrawTextW(dc, 文件表[i], -1, &文, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
        if (文件数 == 0) {
            RECT 空 = { 8, 30, rc.right, rc.bottom };
            SetTextColor(dc, RGB(130, 130, 130));
            DrawTextW(dc, L"（未打开工程）", -1, &空, DT_LEFT | DT_TOP | DT_SINGLELINE);
        }
        HPEN 边 = CreatePen(PS_SOLID, 1, RGB(210, 210, 210));
        HPEN 旧 = (HPEN)SelectObject(dc, 边);
        MoveToEx(dc, rc.right - 1, 0, NULL);
        LineTo(dc, rc.right - 1, rc.bottom);
        SelectObject(dc, 旧);
        DeleteObject(边);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        int y = HIWORD(l);
        int 序 = 树滚动 + (y - 26) / 18;
        if (y >= 26 && 序 >= 0 && 序 < 文件数) {
            文件选中 = 序;
            InvalidateRect(h, NULL, TRUE);
            wchar_t 全[520];
            _snwprintf(全, 520, L"%s\\%s", 工程目录, 文件表[序]);
            全[519] = 0;
            for (wchar_t *p = 全; *p; p++) if (*p == L'/') *p = L'\\';
            打开文档(全);
        }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        int 转 = GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA;
        树滚动 -= 转 * 3;
        if (树滚动 < 0) 树滚动 = 0;
        if (树滚动 > 文件数 - 1) 树滚动 = 文件数 > 1 ? 文件数 - 1 : 0;
        InvalidateRect(h, NULL, TRUE);
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}

static LRESULT CALLBACK 行号过程(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        HBRUSH 背 = CreateSolidBrush(RGB(246, 246, 246));
        FillRect(dc, &rc, 背);
        DeleteObject(背);
        SetBkMode(dc, TRANSPARENT);
        SelectObject(dc, 界面字体);
        int 首 = (int)SendMessageW(编辑, EM_GETFIRSTVISIBLELINE, 0, 0);
        int 总 = (int)SendMessageW(编辑, EM_GETLINECOUNT, 0, 0);
        int 可见 = rc.bottom / (行高 > 0 ? 行高 : 18) + 2;
        int 当前行 = -1;
        if (当前 >= 0) {
            CHARRANGE 选;
            SendMessageW(编辑, EM_EXGETSEL, 0, (LPARAM)&选);
            当前行 = (int)SendMessageW(编辑, EM_EXLINEFROMCHAR, 0, (LPARAM)选.cpMin);
        }
        for (int i = 首; i < 总 && i < 首 + 可见; i++) {
            int y = (i - 首) * 行高;
            wchar_t 号[16];
            _snwprintf(号, 16, L"%d", i + 1);
            RECT 文 = { 0, y, rc.right - 8, y + 行高 };
            SetTextColor(dc, i == 当前行 ? RGB(20, 60, 160) : RGB(140, 140, 140));
            DrawTextW(dc, 号, -1, &文, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
        HPEN 边 = CreatePen(PS_SOLID, 1, RGB(212, 212, 212));
        HPEN 旧 = (HPEN)SelectObject(dc, 边);
        MoveToEx(dc, rc.right - 1, 0, NULL);
        LineTo(dc, rc.right - 1, rc.bottom);
        SelectObject(dc, 旧);
        DeleteObject(边);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        int 行 = (int)SendMessageW(编辑, EM_GETFIRSTVISIBLELINE, 0, 0) + HIWORD(l) / (行高 > 0 ? 行高 : 18);
        int 起 = (int)SendMessageW(编辑, EM_LINEINDEX, (WPARAM)行, 0);
        if (起 >= 0) {
            SendMessageW(编辑, EM_SETSEL, 起, 起);
            SendMessageW(编辑, EM_SCROLLCARET, 0, 0);
            SetFocus(编辑);
        }
        InvalidateRect(h, NULL, TRUE);
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}

static LRESULT CALLBACK 标签过程(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        HBRUSH 背 = CreateSolidBrush(RGB(236, 236, 236));
        FillRect(dc, &rc, 背);
        DeleteObject(背);
        SelectObject(dc, 字体标签());
        SetBkMode(dc, TRANSPARENT);
        int 左 = 2;
        int 是输出 = (h == 出签);
        int 条数 = 是输出 ? 2 : 文档数;
        for (int i = 0; i < 条数; i++) {
            wchar_t 名[300];
            if (是输出) {
                wcscpy(名, i == 0 ? L"编译日志" : L"运行输出");
            } else {
                wcsncpy(名, 取基名_w(文档表[i].路径), 259);
                名[259] = 0;
                if (文档表[i].脏) wcscat(名, L" *");
            }
            SIZE sz;
            GetTextExtentPoint32W(dc, 名, (int)wcslen(名), &sz);
            int 宽 = sz.cx + 20;
            int 选中页 = 是输出 ? 输出页 : 当前;
            RECT 项 = { 左, 2, 左 + 宽, rc.bottom };
            if (i == 选中页) {
                HBRUSH 白 = CreateSolidBrush(RGB(255, 255, 255));
                FillRect(dc, &项, 白);
                DeleteObject(白);
                SetTextColor(dc, RGB(0, 0, 0));
            } else {
                SetTextColor(dc, RGB(110, 110, 110));
            }
            DrawTextW(dc, 名, -1, &项, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            左 += 宽 + 2;
        }
        HPEN 线 = CreatePen(PS_SOLID, 1, RGB(205, 205, 205));
        HPEN 旧 = (HPEN)SelectObject(dc, 线);
        MoveToEx(dc, 0, rc.bottom - 1, NULL);
        LineTo(dc, rc.right, rc.bottom - 1);
        SelectObject(dc, 旧);
        DeleteObject(线);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        int x = LOWORD(l);
        int 左 = 2;
        int 是输出 = (h == 出签);
        int 条数 = 是输出 ? 2 : 文档数;
        HDC dc = GetDC(h);
        SelectObject(dc, 字体标签());
        for (int i = 0; i < 条数; i++) {
            wchar_t 名[300];
            if (是输出) wcscpy(名, i == 0 ? L"编译日志" : L"运行输出");
            else wcsncpy(名, 取基名_w(文档表[i].路径), 259);
            SIZE sz;
            GetTextExtentPoint32W(dc, 名, (int)wcslen(名), &sz);
            int 宽 = sz.cx + 20;
            if (x >= 左 && x < 左 + 宽) {
                if (是输出) { 输出页 = i; 刷新输出(); }
                else 激活(i);
                InvalidateRect(h, NULL, TRUE);
                break;
            }
            左 += 宽 + 2;
        }
        ReleaseDC(h, dc);
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}

static LRESULT CALLBACK 状态过程(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        HBRUSH 背 = CreateSolidBrush(RGB(240, 240, 240));
        FillRect(dc, &rc, 背);
        DeleteObject(背);
        HPEN 线 = CreatePen(PS_SOLID, 1, RGB(200, 200, 200));
        HPEN 旧 = (HPEN)SelectObject(dc, 线);
        MoveToEx(dc, 0, 0, NULL);
        LineTo(dc, rc.right, 0);
        SelectObject(dc, 旧);
        DeleteObject(线);
        SelectObject(dc, 界面字体);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(30, 30, 30));
        RECT 文 = { 8, 0, rc.right - 6, rc.bottom };
        DrawTextW(dc, 状态串, -1, &文, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        EndPaint(h, &ps);
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}

/* ==================== 布局 ==================== */
/* T635：行号槽宽按「总行数位数 × 字宽」动态算（口径同 核心.行号槽宽）；少于默认值就用默认值。
 * 原先是固定 46 像素，行数上千时行号会被裁、行数很少时又浪费宽度。 */
static int 槽宽计算(void)
{
    int 槽 = 槽宽;
    if (!编辑) return 槽;
    int 总 = (int)SendMessageW(编辑, EM_GETLINECOUNT, 0, 0);
    HWND 源 = 主窗 ? 主窗 : 编辑;
    HDC dc = GetDC(源);
    int 字宽 = 0;
    if (dc) {
        HFONT 旧 = (HFONT)SelectObject(dc, 界面字体);
        SIZE 尺;
        尺.cx = 0;
        尺.cy = 0;
        if (GetTextExtentPoint32W(dc, L"0", 1, &尺)) 字宽 = (int)尺.cx;
        SelectObject(dc, 旧);
        ReleaseDC(源, dc);
    }
    if (字宽 < 1) return 槽;
    int 算 = 行号槽宽(总, 字宽) + 12;   /* 右侧留白 8 + 左侧 4，同 行号过程 的绘制留白 */
    if (算 > 槽) 槽 = 算;
    return 槽;
}

static void 布局(void)
{
    RECT rc;
    GetClientRect(主窗, &rc);
    int 宽 = rc.right - rc.left, 高 = rc.bottom - rc.top;

    MoveWindow(工栏, 0, 0, 宽, 工具栏高, TRUE);
    MoveWindow(状态栏窗, 0, 高 - 状态高, 宽, 状态高, TRUE);

    int 上 = 工具栏高;
    int 下 = 高 - 状态高;

    int 树区宽 = 显示工程 ? 树宽 : 0;
    MoveWindow(树, 0, 上, 树区宽, 下 - 上, TRUE);

    int 编左 = 树区宽;
    int 编宽 = 宽 - 树区宽;
    int 出区高 = 显示输出 ? 输出高 : 0;

    MoveWindow(编签, 编左, 上, 编宽, 标签高, TRUE);
    int 编上 = 上 + 标签高;
    int 编下 = 下 - (显示输出 ? 出区高 + 标签高 : 0);
    if (编下 <= 编上) 编下 = 编上 + 10;
    int 槽 = 槽宽计算();
    MoveWindow(行号槽, 编左, 编上, 槽, 编下 - 编上, TRUE);
    MoveWindow(编辑, 编左 + 槽, 编上, 编宽 - 槽, 编下 - 编上, TRUE);

    int 出签上 = 编下;
    MoveWindow(出签, 编左, 出签上, 编宽, 标签高, TRUE);
    MoveWindow(输出, 编左, 出签上 + 标签高, 编宽, 下 - (出签上 + 标签高), TRUE);

    /* 编辑与输出的字体随字号 */
    if (编辑字体) DeleteObject(编辑字体);
    编辑字体 = CreateFontW(-字号, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                            FIXED_PITCH | FF_MODERN, L"Consolas");
    SendMessageW(编辑, WM_SETFONT, (WPARAM)编辑字体, TRUE);
    SendMessageW(输出, WM_SETFONT, (WPARAM)编辑字体, TRUE);
    {
        HDC dc = GetDC(编辑);
        HFONT 旧字 = (HFONT)SelectObject(dc, 编辑字体);
        TEXTMETRICW tm;
        if (GetTextMetricsW(dc, &tm)) 行高 = tm.tmHeight > 0 ? tm.tmHeight : 20;
        SelectObject(dc, 旧字);
        ReleaseDC(编辑, dc);
    }
    if (行号槽) InvalidateRect(行号槽, NULL, TRUE);
}

/* RichEdit 的双击通知码（richedit.h 里叫 EN_DBLCLK，这里做个别名兜底） */
#ifndef EN_DBLCLK_
#define EN_DBLCLK_ 0x0702
#endif

/* ==================== 富文本子类化（只补通知） ==================== */
static int 回车缩进列 = 0;

/* T603b：换行前算「新行该有的缩进列数」（口径与 库/缩进.han 一致，C 版实现在 核心.c）。
 * RichEdit 的 EM_GETLINE 要求首字写缓冲上限，取回的是该行文本（不含段落符）。 */
static void 算回车缩进列(void)
{
    回车缩进列 = 0;
    if (!编辑) return;
    CHARRANGE 选;
    SendMessageW(编辑, EM_EXGETSEL, 0, (LPARAM)&选);
    int 行 = (int)SendMessageW(编辑, EM_EXLINEFROMCHAR, 0, (LPARAM)选.cpMin);
    int 起 = (int)SendMessageW(编辑, EM_LINEINDEX, (WPARAM)行, 0);
    if (起 < 0) return;
    int 长 = (int)SendMessageW(编辑, EM_LINELENGTH, (WPARAM)起, 0);
    if (长 <= 0 || 长 > 400) return;
    wchar_t 宽[512];
    宽[0] = (wchar_t)(长 < 511 ? 长 : 511);
    int 取长 = (int)SendMessageW(编辑, EM_GETLINE, (WPARAM)行, (LPARAM)宽);
    if (取长 <= 0) return;
    宽[取长] = 0;
    char 文[2048];
    int n = UTF16到UTF8((const char *)宽, 取长 * 2, 文, (int)sizeof 文 - 1);
    文[n] = 0;
    回车缩进列 = 缩进建议(文, 4, 4);
}

static LRESULT CALLBACK 编辑过程(HWND h, UINT m, WPARAM w, LPARAM l)
{
    /* 让 Tab 留在编辑区插缩进，而不是把焦点跳走 */
    if (m == WM_GETDLGCODE) return DLGC_WANTALLKEYS | DLGC_WANTTAB | DLGC_WANTARROWS;
    /* T603b：回车自动缩进——先按本行算列数，再走默认换行，最后一次性插入空白 */
    if (m == WM_CHAR && w == '\r') {
        算回车缩进列();
        LRESULT 行果 = CallWindowProcW(富文本原过程, h, m, w, l);
        if (回车缩进列 > 0) {
            char 空[64];
            int 空长 = 缩进空白(回车缩进列, 4, 0, 空, (int)sizeof 空);
            if (空长 > 0) {
                wchar_t 宽空[80];
                int wn = MultiByteToWideChar(CP_UTF8, 0, 空, 空长, 宽空, 79);
                if (wn > 0) {
                    宽空[wn] = 0;
                    SendMessageW(编辑, EM_REPLACESEL, TRUE, (LPARAM)宽空);
                }
            }
        }
        回车缩进列 = 0;
        if (行号槽) InvalidateRect(行号槽, NULL, TRUE);
        同步状态栏();
        return 行果;
    }
    /* T603c：Tab 插入一个缩进单位（4 空格）；Shift+Tab 把本行前导回删一档（口径见 核心.c 缩进回删数） */
    if (m == WM_CHAR && w == '\t') {
        /* T660：多行选区 → 块缩进 / 块回缩（口径见 核心.块缩进：Tab 补到下一制表位、Shift+Tab 退到上一制表位）。
         * 选区超过 4000 个 UTF-16 码元时不做块处理，退回单行老路径（不静默改坏大段文本）。 */
        {
            CHARRANGE 选;
            SendMessageW(编辑, EM_EXGETSEL, 0, (LPARAM)&选);
            if (选.cpMax > 选.cpMin) {
                int 首行 = (int)SendMessageW(编辑, EM_EXLINEFROMCHAR, 0, (LPARAM)选.cpMin);
                int 末行 = (int)SendMessageW(编辑, EM_EXLINEFROMCHAR, 0, (LPARAM)选.cpMax);
                int 末行起 = (int)SendMessageW(编辑, EM_LINEINDEX, (WPARAM)末行, 0);
                if (末行 > 首行 && 选.cpMax == 末行起) 末行 -= 1; /* 选到下一行行首时不算那一行 */
                if (末行 > 首行) {
                    wchar_t 宽选[4096];
                    int 获 = (int)SendMessageW(编辑, EM_GETSELTEXT, 0, (LPARAM)宽选);
                    if (获 > 0 && 获 < 4000) {
                        char 选文[8192];
                        int n = UTF16到UTF8((const char *)宽选, 获 * 2, 选文, (int)sizeof 选文 - 1);
                        if (n >= 0) {
                            选文[n] = 0;
                            char 新文[16384];
                            int 方向 = (GetKeyState(VK_SHIFT) & 0x8000) ? -1 : 1;
                            int 新长 = 块缩进(选文, 方向, 4, 新文, (int)sizeof 新文 - 1);
                            if (新长 >= 0) {
                                wchar_t 宽新[16384];
                                int wn = MultiByteToWideChar(CP_UTF8, 0, 新文, 新长, 宽新, 16382);
                                if (wn >= 0) {
                                    宽新[wn] = 0;
                                    SendMessageW(编辑, EM_REPLACESEL, TRUE, (LPARAM)宽新);
                                    if (行号槽) InvalidateRect(行号槽, NULL, TRUE);
                                    同步状态栏();
                                    return 0;
                                }
                            }
                        }
                    }
                }
            }
        }
        if (GetKeyState(VK_SHIFT) & 0x8000) {
            CHARRANGE 选;
            SendMessageW(编辑, EM_EXGETSEL, 0, (LPARAM)&选);
            int 行 = (int)SendMessageW(编辑, EM_EXLINEFROMCHAR, 0, (LPARAM)选.cpMin);
            int 行起 = (int)SendMessageW(编辑, EM_LINEINDEX, (WPARAM)行, 0);
            if (行起 >= 0) {
                int 长 = (int)SendMessageW(编辑, EM_LINELENGTH, (WPARAM)行起, 0);
                if (长 > 0 && 长 <= 400) {
                    wchar_t 宽[512];
                    宽[0] = (wchar_t)(长 < 511 ? 长 : 511);
                    int 取长 = (int)SendMessageW(编辑, EM_GETLINE, (WPARAM)行, (LPARAM)宽);
                    if (取长 > 0) {
                        宽[取长] = 0;
                        char 文[2048];
                        int n = UTF16到UTF8((const char *)宽, 取长 * 2, 文, (int)sizeof 文 - 1);
                        文[n] = 0;
                        int 删 = 缩进回删数(文, 4);
                        if (删 > 0) {
                            SendMessageW(编辑, EM_SETSEL, (WPARAM)行起, (LPARAM)(行起 + 删));
                            SendMessageW(编辑, EM_REPLACESEL, TRUE, (LPARAM)L"");
                        }
                    }
                }
            }
        } else {
            /* T636：Tab 从「固定插 4 空格」改成「跳到下一个制表位」。
             * 口径与 库/光标.han、核心.c 前缀列宽/目标制表列 一致：光标左侧这段算视觉列，
             * 插入（目标列 − 当前列）个空格；光标在行首（当前列 0）时就是 4 个。 */
            int 补齐 = 4;
            CHARRANGE 选;
            SendMessageW(编辑, EM_EXGETSEL, 0, (LPARAM)&选);
            int 行 = (int)SendMessageW(编辑, EM_EXLINEFROMCHAR, 0, (LPARAM)选.cpMin);
            int 行起 = (int)SendMessageW(编辑, EM_LINEINDEX, (WPARAM)行, 0);
            if (行起 >= 0 && 选.cpMin >= 行起 && 选.cpMin - 行起 <= 400) {
                int 前缀 = 选.cpMin - 行起;
                if (前缀 > 0) {
                    int 长 = (int)SendMessageW(编辑, EM_LINELENGTH, (WPARAM)行起, 0);
                    if (长 > 0 && 长 <= 400) {
                        wchar_t 宽[512];
                        宽[0] = (wchar_t)(长 < 511 ? 长 : 511);
                        int 取长 = (int)SendMessageW(编辑, EM_GETLINE, (WPARAM)行, (LPARAM)宽);
                        if (取长 > 0 && 前缀 <= 取长) {
                            宽[取长] = 0;
                            char 前[2048];
                            int 前n = UTF16到UTF8((const char *)宽, 前缀 * 2, 前, (int)sizeof 前 - 1);
                            if (前n >= 0) {
                                前[前n] = 0;
                                int 当前列 = 前缀列宽(前, 前n, 4);
                                int 目标 = 目标制表列(当前列, 4);
                                补齐 = 目标 - 当前列;
                            }
                        }
                    }
                }
            }
            if (补齐 < 1) 补齐 = 4;
            char 空[64];
            int 空长 = 缩进空白(补齐, 4, 0, 空, (int)sizeof 空);
            if (空长 > 0) {
                wchar_t 宽空[80];
                int wn = MultiByteToWideChar(CP_UTF8, 0, 空, 空长, 宽空, 79);
                if (wn > 0) {
                    宽空[wn] = 0;
                    SendMessageW(编辑, EM_REPLACESEL, TRUE, (LPARAM)宽空);
                }
            }
        }
        if (行号槽) InvalidateRect(行号槽, NULL, TRUE);
        同步状态栏();
        return 0;
    }
    LRESULT 果 = CallWindowProcW(富文本原过程, h, m, w, l);
    switch (m) {
    case WM_VSCROLL: case WM_HSCROLL: case WM_MOUSEWHEEL:
    case WM_KEYDOWN: case WM_LBUTTONDOWN: case WM_LBUTTONUP:
        if (行号槽) InvalidateRect(行号槽, NULL, TRUE);
        break;
    }
    return 果;
}

/* ==================== 菜单 ==================== */
static void 加项(HMENU m, int id, const wchar_t *文)
{
    AppendMenuW(m, MF_STRING, (UINT_PTR)id, 文);
}

static HMENU 建菜单(void)
{
    HMENU 主条 = CreateMenu();

    HMENU 文件 = CreatePopupMenu();
    加项(文件, ID_新建, L"新建(&N)\tCtrl+N");
    加项(文件, ID_打开, L"打开(&O)…\tCtrl+O");
    加项(文件, ID_打开文件夹, L"打开工程文件夹(&J)…");
    AppendMenuW(文件, MF_SEPARATOR, 0, NULL);
    加项(文件, ID_保存, L"保存(&S)\tCtrl+S");
    加项(文件, ID_另存为, L"另存为(&A)…\tCtrl+Shift+S");
    加项(文件, ID_关闭, L"关闭(&C)\tCtrl+W");
    AppendMenuW(文件, MF_SEPARATOR, 0, NULL);
    加项(文件, ID_退出, L"退出(&X)");
    AppendMenuW(主条, MF_POPUP, (UINT_PTR)文件, L"文件(&F)");

    HMENU 编辑 = CreatePopupMenu();
    加项(编辑, ID_撤销, L"撤销(&U)\tCtrl+Z");
    加项(编辑, ID_剪切, L"剪切(&T)\tCtrl+X");
    加项(编辑, ID_复制, L"复制(&C)\tCtrl+C");
    加项(编辑, ID_粘贴, L"粘贴(&P)\tCtrl+V");
    加项(编辑, ID_全选, L"全选(&L)\tCtrl+A");
    加项(编辑, ID_复制全部, L"复制全部到系统剪贴板(&A)\tCtrl+Shift+C");
    AppendMenuW(编辑, MF_SEPARATOR, 0, NULL);
    加项(编辑, ID_查找, L"查找(&F)…\tCtrl+F");
    加项(编辑, ID_替换, L"替换(&H)…\tCtrl+H");
    加项(编辑, ID_转到行, L"转到行(&G)…\tCtrl+G");
    AppendMenuW(主条, MF_POPUP, (UINT_PTR)编辑, L"编辑(&E)");

    HMENU 搜索 = CreatePopupMenu();
    加项(搜索, ID_查找, L"查找…\tCtrl+F");
    加项(搜索, ID_查找下一个, L"查找下一个\tF3");
    AppendMenuW(主条, MF_POPUP, (UINT_PTR)搜索, L"搜索(&S)");

    视图条 = CreatePopupMenu();
    HMENU 视图 = 视图条;
    加项(视图, ID_工程面板, L"工程面板\tF8");
    加项(视图, ID_输出面板, L"编译日志面板\tF7");
    AppendMenuW(视图, MF_SEPARATOR, 0, NULL);
    加项(视图, ID_日志全部, L"日志：全部");
    加项(视图, ID_日志警告, L"日志：只看警告与错误");
    加项(视图, ID_日志错误, L"日志：只看错误");
    CheckMenuItem(视图, ID_日志全部, MF_BYCOMMAND | MF_CHECKED);
    AppendMenuW(视图, MF_SEPARATOR, 0, NULL);
    加项(视图, ID_放大, L"放大字号\tCtrl+=");
    加项(视图, ID_缩小, L"缩小字号\tCtrl+-");
    AppendMenuW(主条, MF_POPUP, (UINT_PTR)视图, L"视图(&V)");

    HMENU 项目 = CreatePopupMenu();
    加项(项目, ID_打开文件夹, L"打开工程文件夹…");
    加项(项目, ID_生成C, L"只生成 .c 中间文件");
    AppendMenuW(主条, MF_POPUP, (UINT_PTR)项目, L"项目(&P)");

    HMENU 运行 = CreatePopupMenu();
    加项(运行, ID_编译, L"编译(&C)\tF9");
    加项(运行, ID_运行, L"运行(&R)\tF10");
    加项(运行, ID_编译运行, L"编译运行(&O)\tF11");
    加项(运行, ID_重新编译, L"全部重新编译(&U)\tF12");
    AppendMenuW(运行, MF_SEPARATOR, 0, NULL);
    加项(运行, ID_语法检查, L"语法检查(&S)\tCtrl+F9");
    加项(运行, ID_运行参数, L"运行参数(&W)…");
    AppendMenuW(主条, MF_POPUP, (UINT_PTR)运行, L"运行(&R)");

    HMENU 工具 = CreatePopupMenu();
    加项(工具, ID_编译链自检, L"编译链自检（种子 / C 编译器 / 头目录）…");
    AppendMenuW(工具, MF_SEPARATOR, 0, NULL);
    加项(工具, ID_设置种子, L"设置编译器路径（种子.exe）…");
    加项(工具, ID_设置编译器, L"设置 C 编译器（gcc/zig）…");
    加项(工具, ID_设置头目录, L"设置头目录（原生版）…");
    AppendMenuW(主条, MF_POPUP, (UINT_PTR)工具, L"工具(&T)");

    HMENU 帮助 = CreatePopupMenu();
    加项(帮助, ID_快捷键, L"快捷键一览");
    加项(帮助, ID_语法手册, L"打开语法手册");
    加项(帮助, ID_说明文档, L"打开使用说明");
    AppendMenuW(帮助, MF_SEPARATOR, 0, NULL);
    加项(帮助, ID_关于, L"关于(&A)");
    AppendMenuW(主条, MF_POPUP, (UINT_PTR)帮助, L"帮助(&H)");

    return 主条;
}

/* ==================== 主窗口 ==================== */
static void 主循环布局初始化(void)
{
    布局();
    新建文档();
    刷新树();
    刷新标签();
    同步状态栏();
}

static void 打开工程(void)
{
    BROWSEINFOW 框;
    memset(&框, 0, sizeof(框));
    框.hwndOwner = 主窗;
    框.lpszTitle = L"选一个文件夹作为工程（列出里面的 .han）";
    框.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    LPITEMIDLIST 号 = SHBrowseForFolderW(&框);
    if (!号) return;
    SHGetPathFromIDListW(号, 工程目录);
    CoTaskMemFree(号);
    刷新树();
    if (文档数 <= 1 && 文件数 > 0) {
        wchar_t 全[520];
        _snwprintf(全, 520, L"%s\\%s", 工程目录, 文件表[0]);
        全[519] = 0;
        for (wchar_t *p = 全; *p; p++) if (*p == L'/') *p = L'\\';
        打开文档(全);
    }
}

static void 关于(void)
{
    MessageBoxW(主窗,
                L"汉言编辑器 hyside\n\n"
                L"Dev-C++ 形态的汉言 IDE：菜单栏 / 工具栏 / 工程面板 / 标签页 / 编译日志 / 状态栏。\n"
                L"快捷键与 Dev-C++ 一致：F9 编译、F10 运行、F11 编译运行、F12 全部重新编译、Ctrl+F9 语法检查。\n\n"
                L"零第三方依赖：只用 Windows 自带 user32/gdi32/comdlg32/shell32 与 RichEdit。\n"
                L"编译链：种子.exe（汉言 → C）→ gcc/zig（C → exe）。\n"
                L"内核判定逻辑在 核心.c，可用 hyside.exe --自检 在任意 Windows 上跑一遍。",
                L"关于 汉言编辑器", MB_OK | MB_ICONINFORMATION);
}

static void 快捷键说明(void)
{
    MessageBoxW(主窗,
                L"F9   编译          F10  运行\n"
                L"F11  编译并运行    F12  全部重新编译\n"
                L"Ctrl+F9 只做语法检查（只跑到 .c）\n"
                L"F7   显示/隐藏编译日志面板    F8 显示/隐藏工程面板\n"
                L"F3   查找下一个\n"
                L"Ctrl+N 新建  Ctrl+O 打开  Ctrl+S 保存  Ctrl+Shift+S 另存为  Ctrl+W 关闭\n"
                L"Ctrl+Z 撤销  Ctrl+X 剪切  Ctrl+C 复制  Ctrl+Shift+C 复制全部  Ctrl+V 粘贴  Ctrl+A 全选\n"
                L"Ctrl+F 查找  Ctrl+H 替换  Ctrl+G 转到行\n"
                L"Ctrl+= 放大字号  Ctrl+- 缩小字号\n\n"
                L"编译报错后，日志里双击错误行会跳到源码对应行。",
                L"快捷键", MB_OK | MB_ICONINFORMATION);
}

static void 打开文档路径(const wchar_t *路径)
{
    if (!路径 || !路径[0]) return;
    打开文档(路径);
}

/* ---------- 系统剪贴板：UTF-16 文本 ----------
   RichEdit 自带的 WM_COPY 在部分环境（剪贴板被别人占用、远程桌面剪贴板重定向）会静默失败，
   这里自己开剪贴板兜底，并区分「没选中文字」和「写剪贴板失败」两种原因，给用户明确提示。 */
static int 写系统剪贴板(const wchar_t *文)
{
    if (!文) return 0;
    if (!OpenClipboard(主窗)) return 0;
    EmptyClipboard();
    size_t 字节 = (wcslen(文) + 1) * sizeof(wchar_t);
    HGLOBAL 块 = GlobalAlloc(GMEM_MOVEABLE, 字节);
    int 成 = 0;
    if (块) {
        void *p = GlobalLock(块);
        if (p) {
            memcpy(p, 文, 字节);
            GlobalUnlock(块);
            if (SetClipboardData(CF_UNICODETEXT, 块)) 成 = 1;
        }
        if (!成) GlobalFree(块);
    }
    CloseClipboard();
    return 成;
}

/* 返回：1 成功；0 没选中；-1 失败 */
static int 复制选区(HWND 控, int 提示)
{
    CHARRANGE 范;
    范.cpMin = 0;
    范.cpMax = 0;
    SendMessageW(控, EM_EXGETSEL, 0, (LPARAM)&范);
    if (范.cpMax <= 范.cpMin) {
        if (提示) MessageBoxW(主窗,
            L"没有选中文字，所以复制出来是空的。\n\n"
            L"· 用鼠标在编辑区拖选一段，再按 Ctrl+C\n"
            L"· 或者 Ctrl+A 全选后再复制\n"
            L"· 编译日志/运行输出面板同样要先选中",
            L"复制", MB_ICONINFORMATION);
        return 0;
    }
    int 长 = (int)(范.cpMax - 范.cpMin);
    wchar_t *缓 = (wchar_t *)HeapAlloc(GetProcessHeap(), 0, (size_t)(长 + 2) * sizeof(wchar_t));
    if (!缓) return -1;
    TEXTRANGE 取文;
    取文.chrg = 范;
    取文.lpstrText = 缓;
    SendMessageW(控, EM_GETTEXTRANGE, 0, (LPARAM)&取文);
    缓[长] = 0;
    int 成 = 写系统剪贴板(缓);
    HeapFree(GetProcessHeap(), 0, 缓);
    if (!成 && 提示)
        MessageBoxW(主窗,
            L"复制失败：系统剪贴板被其他程序占用（或远程桌面未允许剪贴板同步）。\n"
            L"稍后重试；若在远程桌面/云电脑里，先确认客户端的「剪贴板共享」已打开。",
            L"复制", MB_ICONWARNING);
    return 成 ? 1 : -1;
}

static void 处理命令(int id)
{
    switch (id) {
    case ID_新建: 新建文档(); break;
    case ID_打开: {
        wchar_t 名[520] = L"";
        OPENFILENAMEW 框;
        memset(&框, 0, sizeof(框));
        框.lStructSize = sizeof(框);
        框.hwndOwner = 主窗;
        框.lpstrFilter = L"汉言源文件 (*.han)\0*.han\0所有文件 (*.*)\0*.*\0";
        框.lpstrFile = 名;
        框.nMaxFile = 520;
        框.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
        if (GetOpenFileNameW(&框)) 打开文档(名);
        break;
    }
    case ID_打开文件夹: 打开工程(); break;
    case ID_保存: 保存文档(0); break;
    case ID_另存为: 保存文档(1); break;
    case ID_关闭: 关闭文档(); break;
    case ID_退出: PostMessageW(主窗, WM_CLOSE, 0, 0); break;
    case ID_撤销: SendMessageW(编辑, EM_UNDO, 0, 0); break;
    case ID_剪切:
        复制选区(编辑, 1);
        SendMessageW(编辑, WM_CUT, 0, 0);
        break;
    case ID_复制:
        if (GetFocus() == 输出) 复制选区(输出, 1);
        else 复制选区(编辑, 1);
        break;
    case ID_复制全部: {
        HWND 控 = (GetFocus() == 输出) ? 输出 : 编辑;
        CHARRANGE 旧;
        SendMessageW(控, EM_EXGETSEL, 0, (LPARAM)&旧);
        SendMessageW(控, EM_SETSEL, 0, -1);
        复制选区(控, 1);
        SendMessageW(控, EM_EXSETSEL, 0, (LPARAM)&旧);
        break;
    }
    case ID_粘贴:
        SendMessageW(编辑, WM_PASTE, 0, 0);
        break;
    case ID_全选: SendMessageW(编辑, EM_SETSEL, 0, -1); break;
    case ID_查找:
    case ID_替换: {
        const wchar_t *词 = 提示(id == ID_查找 ? L"查找" : L"替换（只找不换）", 查找词);
        if (词 && 词[0]) {
            wcsncpy(查找词, 词, 259);
            查找词[259] = 0;
            FINDTEXTEXW 找;
            memset(&找, 0, sizeof(找));
            找.chrg.cpMin = 0;
            找.chrg.cpMax = -1;
            找.lpstrText = 词;
            LRESULT 位 = SendMessageW(编辑, EM_FINDTEXTEXW, FR_DOWN, (LPARAM)&找);
            if (位 >= 0) {
                SendMessageW(编辑, EM_EXSETSEL, 0, (LPARAM)&找.chrgText);
                SendMessageW(编辑, EM_SCROLLCARET, 0, 0);
            } else {
                MessageBoxW(主窗, L"没找到这段文字。", L"查找", MB_ICONINFORMATION);
            }
        }
        break;
    }
    case ID_查找下一个: {
        if (!查找词[0]) { 处理命令(ID_查找); break; }
        CHARRANGE 选;
        SendMessageW(编辑, EM_EXGETSEL, 0, (LPARAM)&选);
        FINDTEXTEXW 找;
        memset(&找, 0, sizeof(找));
        找.chrg.cpMin = 选.cpMax;
        找.chrg.cpMax = -1;
        找.lpstrText = 查找词;
        LRESULT 位 = SendMessageW(编辑, EM_FINDTEXTEXW, FR_DOWN, (LPARAM)&找);
        if (位 < 0) {   /* 到结尾就从头绕一圈 */
            找.chrg.cpMin = 0;
            找.chrg.cpMax = -1;
            位 = SendMessageW(编辑, EM_FINDTEXTEXW, FR_DOWN, (LPARAM)&找);
        }
        if (位 >= 0) {
            SendMessageW(编辑, EM_EXSETSEL, 0, (LPARAM)&找.chrgText);
            SendMessageW(编辑, EM_SCROLLCARET, 0, 0);
            同步状态栏();
        } else {
            MessageBoxW(主窗, L"没找到这段文字。", L"查找", MB_ICONINFORMATION);
        }
        break;
    }
    case ID_转到行: {
        const wchar_t *号 = 提示(L"转到行", L"1");
        int n = 号 && 号[0] ? _wtoi(号) : 0;
        if (n > 0) {
            int 起 = (int)SendMessageW(编辑, EM_LINEINDEX, (WPARAM)(n - 1), 0);
            if (起 >= 0) {
                SendMessageW(编辑, EM_SETSEL, 起, 起);
                SendMessageW(编辑, EM_SCROLLCARET, 0, 0);
                同步状态栏();
            }
        }
        break;
    }
    case ID_工程面板:
        显示工程 = !显示工程;
        布局();
        break;
    case ID_输出面板:
        显示输出 = !显示输出;
        布局();
        break;
    case ID_日志全部:
    case ID_日志警告:
    case ID_日志错误:
        日志级别 = id == ID_日志错误 ? 2 : (id == ID_日志警告 ? 1 : 0);
        if (视图条) CheckMenuRadioItem(视图条, ID_日志全部, ID_日志错误, id, MF_BYCOMMAND);
        刷新输出();
        break;
    case ID_放大: 字号 += 2; if (字号 > 40) 字号 = 40; 布局(); 请求高亮(); break;
    case ID_缩小: 字号 -= 2; if (字号 < 10) 字号 = 10; 布局(); 请求高亮(); break;
    case ID_编译: 编译当前(0); break;
    case ID_语法检查: 编译当前(1); break;
    case ID_运行: 运行产物(); break;
    case ID_编译运行:
        if (编译当前(0) == 0) 运行产物();
        break;
    case ID_重新编译: {
        释放文(&日志文);
        日志文 = NULL;
        编译当前(0);
        break;
    }
    case ID_生成C: {
        wchar_t 源[520];
        if (当前源路径(源, 520)) {
            wchar_t 中间[520];
            目标名_w(源, L".c", 中间, 520);
            if (!种子路径[0]) 探测默认路径();
            wchar_t 种w[520];
            MultiByteToWideChar(CP_UTF8, 0, 种子路径, -1, 种w, 520);
            wchar_t 目录[520];
            取目录(源, 目录, 520);
            wchar_t 命令[1400];
            _snwprintf(命令, 1400, L"\"%s\" -- \"%s\" -o \"%s\"", 种w, 源, 中间);
            命令[1399] = 0;
            释放文(&日志文);
            日志文 = NULL;
            执行命令(命令, 目录, "种子 生成 .c");
            刷新输出();
        }
        break;
    }
    case ID_运行参数: {
        const wchar_t *参 = 提示(L"运行参数（暂只记录，不传给程序）", L"");
        if (参 && 参[0]) MessageBoxW(主窗, L"本轮版本还没把参数传给程序。", L"运行参数", MB_ICONINFORMATION);
        break;
    }
    case ID_编译链自检: {
        探测默认路径();
        char 报[1400];
        snprintf(报, sizeof(报),
            "汉言编译链自检\n\n"
            "① 种子.exe（汉言 → C）：%s\n"
            "② C 编译器（C → exe）：%s\n"
            "③ 头目录（hy_rt.h 所在）：%s\n\n"
            "%s",
            种子路径[0] ? 种子路径 : "✗ 没找到（用「工具 → 设置编译器路径」指定）",
            C编译器[0] ? C编译器 : "✗ 没找到 gcc/zig/clang：需要装 MinGW-w64 或 zig，装完重开本程序",
            头目录[0] ? 头目录 : "✗ 没找到 原生版 目录（-I 头目录缺失，C 编译会报 hy_rt.h 找不到）",
            (种子路径[0] && C编译器[0]) ? "结论：三项齐全，F9 应该能编译。" :
            "结论：缺上面标 ✗ 的项。只有 ① 时可以先 Ctrl+F9 只生成 .c；要出 .exe 必须有 ②。");
        报日志(报);
        报日志("\n");
        刷新输出();
        wchar_t 报w[1400];
        MultiByteToWideChar(CP_UTF8, 0, 报, -1, 报w, 1400);
        MessageBoxW(主窗, 报w, L"编译链自检", MB_ICONINFORMATION);
        break;
    }
    case ID_设置种子: {
        const wchar_t *值 = 提示(L"种子.exe 的完整路径", L"");
        if (值 && 值[0]) {
            char 转[520];
            int n = UTF16到UTF8((const char *)值, (int)(wcslen(值) * 2), 转, 520);
            转[n] = 0;
            strcpy(种子路径, 转);
            写配置项(L"种子", 值);
        }
        break;
    }
    case ID_设置编译器: {
        const wchar_t *值 = 提示(L"C 编译器路径（gcc.exe / zig.exe）", L"");
        if (值 && 值[0]) {
            char 转[260];
            int n = UTF16到UTF8((const char *)值, (int)(wcslen(值) * 2), 转, 260);
            转[n] = 0;
            strcpy(C编译器, 转);
            写配置项(L"编译器", 值);
        }
        break;
    }
    case ID_设置头目录: {
        const wchar_t *值 = 提示(L"原生版 目录（含 hy_rt.h）", L"");
        if (值 && 值[0]) {
            char 转[520];
            int n = UTF16到UTF8((const char *)值, (int)(wcslen(值) * 2), 转, 520);
            转[n] = 0;
            strcpy(头目录, 转);
            写配置项(L"头目录", 值);
        }
        break;
    }
    case ID_关于: 关于(); break;
    case ID_快捷键: 快捷键说明(); break;
    case ID_语法手册:
    case ID_说明文档: {
        wchar_t 目录[520];
        取自身目录(目录, 520);
        wchar_t 目标[600];
        _snwprintf(目标, 600, L"%s..\\..\\%s", 目录,
                   id == ID_语法手册 ? L"语法手册.md" : L"Windows\\说明.md");
        ShellExecuteW(主窗, L"open", 目标, NULL, NULL, SW_SHOWNORMAL);
        break;
    }
    }
}

static LRESULT CALLBACK 主过程(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_CREATE: {
        主窗 = h;
        界面字体 = CreateFontW(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                                DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
        标题字体 = CreateFontW(-15, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                               DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
        工栏 = CreateWindowExW(0, 工具栏类, L"", WS_CHILD | WS_VISIBLE,
                               0, 0, 100, 工具栏高, h, NULL, 实例, NULL);
        树 = CreateWindowExW(0, 文件树类, L"", WS_CHILD | WS_VISIBLE,
                             0, 0, 树宽, 100, h, NULL, 实例, NULL);
        编签 = CreateWindowExW(0, 标签类, L"", WS_CHILD | WS_VISIBLE,
                               0, 0, 100, 标签高, h, NULL, 实例, NULL);
        出签 = CreateWindowExW(0, 标签类, L"", WS_CHILD | WS_VISIBLE,
                               0, 0, 100, 标签高, h, NULL, 实例, NULL);

        LoadLibraryW(L"Msftedit.dll");
        行号槽 = CreateWindowExW(0, 行号类, L"", WS_CHILD | WS_VISIBLE,
                                 0, 0, 槽宽, 100, h, NULL, 实例, NULL);
        编辑 = CreateWindowExW(WS_EX_CLIENTEDGE, L"RICHEDIT50W", L"",
                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | WS_HSCROLL |
                               ES_MULTILINE | ES_WANTRETURN | ES_NOHIDESEL | ES_AUTOHSCROLL,
                               0, 0, 100, 100, h, (HMENU)2000, 实例, NULL);
        SendMessageW(编辑, EM_SETTARGETDEVICE, 0, 1);   /* 关掉软换行，行号才与屏幕行一一对应 */
        富文本原过程 = (WNDPROC)SetWindowLongPtrW(编辑, GWLP_WNDPROC, (LONG_PTR)编辑过程);

        输出 = CreateWindowExW(WS_EX_CLIENTEDGE, L"RICHEDIT50W", L"",
                               WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY | WS_VSCROLL,
                               0, 0, 100, 100, h, (HMENU)2001, 实例, NULL);
        SendMessageW(输出, EM_SETBKGNDCOLOR, 0, (LPARAM)RGB(252, 252, 252));

        状态栏窗 = CreateWindowExW(0, 状态类, L"", WS_CHILD | WS_VISIBLE,
                               0, 0, 100, 状态高, h, NULL, 实例, NULL);

        SendMessageW(状态栏窗, WM_SETFONT, (WPARAM)界面字体, FALSE);
        SendMessageW(工栏, WM_SETFONT, (WPARAM)界面字体, FALSE);

        读配置();
        探测默认路径();
        主循环布局初始化();
        return 0;
    }
    case WM_SIZE:
        布局();
        return 0;
    case WM_SETFOCUS:
        SetFocus(编辑);
        return 0;
    case WM_TIMER:
        if (w == 1) {
            KillTimer(h, 1);
            if (高亮还有) 执行高亮();
        }
        return 0;
    case WM_COMMAND:
        if (HIWORD(w) == 0) 处理命令(LOWORD(w));
        return 0;
    case WM_NOTIFY: {
        LPNMHDR 头 = (LPNMHDR)l;
        if (头->hwndFrom == 编辑) {
            if (头->code == EN_CHANGE) {
                if (当前 >= 0 && !文档表[当前].脏) {
                    文档表[当前].脏 = 1;
                    刷新标签();
                }
                请求高亮();
                同步状态栏();
                if (行号槽) InvalidateRect(行号槽, NULL, TRUE);
            } else if (头->code == EN_SELCHANGE || 头->code == EN_UPDATE) {
                同步状态栏();
                if (行号槽) InvalidateRect(行号槽, NULL, TRUE);
            } else if (头->code == EN_DBLCLK_) {
                /* RichEdit 双击一行 → 若该行是错误行就跳 */
                CHARRANGE 选;
                SendMessageW(编辑, EM_EXGETSEL, 0, (LPARAM)&选);
                (void)选;
            }
        } else if (头->hwndFrom == 输出 && 头->code == EN_DBLCLK_) {
            int 光标 = (int)SendMessageW(输出, EM_GETSEL, 0, 0);
            int 行 = (int)SendMessageW(输出, EM_EXLINEFROMCHAR, 0, (LPARAM)光标);
            if (行 >= 0 && 行 < 4096 && 日志行映射[行] > 0) {
                int 序 = 日志行映射[行] - 1;
                int 目标行 = 错误表[序].行;
                int 起 = (int)SendMessageW(编辑, EM_LINEINDEX, (WPARAM)(目标行 - 1), 0);
                if (起 >= 0) {
                    SendMessageW(编辑, EM_SETSEL, 起, 起);
                    SendMessageW(编辑, EM_SCROLLCARET, 0, 0);
                    SetFocus(编辑);
                    同步状态栏();
                }
            }
        }
        return 0;
    }
    case WM_CLOSE: {
        for (int i = 0; i < 文档数; i++) {
            if (文档表[i].脏) {
                激活(i);
                int 答 = MessageBoxW(h, L"还有未保存的改动，退出前保存吗？", L"汉言编辑器",
                                    MB_YESNOCANCEL | MB_ICONQUESTION);
                if (答 == IDCANCEL) return 0;
                if (答 == IDYES && !保存文档(0)) return 0;
            }
        }
        DestroyWindow(h);
        return 0;
    }
    case WM_DESTROY:
        释放文(&日志文);
        释放文(&运行文);
        for (int i = 0; i < 文档数; i++) 释放文(&文档表[i].文);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

/* ==================== 自检模式（无界面，可在任何 Windows 上跑） ==================== */
static int 自检模式(void)
{
    char 报告[8192];
    int 败 = 核心自检(报告, sizeof(报告));
    wchar_t 目录[520];
    取自身目录(目录, 520);
    wchar_t 目标[600];
    _snwprintf(目标, 600, L"%shyside自检.txt", 目录);
    目标[599] = 0;
    FILE *f = _wfopen(目标, L"wb");
    if (f) {
        fputs("\xEF\xBB\xBF", f);
        fprintf(f, "汉言编辑器 hyside 核心自检（版本 %s）\r\n", 核心_版本);
        fputs(报告, f);
        fprintf(f, "\r\n失败 %d 项\r\n", 败);
        fclose(f);
    }
    return 败;
}

/* ==================== 命令行编译（无界面，便于在真机上验证编译链） ==================== */
static int 命令行编译(const wchar_t *源, int 只语法)
{
    实例 = GetModuleHandleW(NULL);
    文档数 = 1;
    当前 = 0;
    memset(&文档表[0], 0, sizeof(文档表[0]));
    wcsncpy(文档表[0].路径, 源, 259);
    if (读文件(源, &文档表[0].文) < 0) return 2;
    读配置();
    探测默认路径();
    释放文(&日志文);
    日志文 = NULL;
    int 码 = 编译当前(只语法);
    wchar_t 目录[520], 目标[600];
    取自身目录(目录, 520);
    _snwprintf(目标, 600, L"%shyside编译.txt", 目录);
    目标[599] = 0;
    FILE *f = _wfopen(目标, L"wb");
    if (f) {
        fputs("\xEF\xBB\xBF", f);
        fputs(日志文 ? 日志文 : "(无输出)\n", f);
        fprintf(f, "\r\n退出码 %d\r\n", 码);
        fclose(f);
    }
    return 码 == 0 ? 0 : 1;
}

/* ==================== 入口 ==================== */
int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE h前, PWSTR 命令行, int 显示)
{
    (void)h前;
    (void)显示;
    实例 = hInst;
    SetProcessDPIAware();

    if (命令行 && wcsstr(命令行, L"--自检")) return 自检模式();
    if (命令行 && (wcsstr(命令行, L"--编译") || wcsstr(命令行, L"--语法检查"))) {
        int 只语法 = wcsstr(命令行, L"--语法检查") != NULL;
        wchar_t 源[520];
        wcsncpy(源, 命令行, 519);
        源[519] = 0;
        wchar_t *p = wcsstr(源, 只语法 ? L"--语法检查" : L"--编译");
        if (p) {
            wmemmove(p, p + wcslen(只语法 ? L"--语法检查" : L"--编译"), wcslen(p) + 1);
        }
        while (*源 == L' ' || *源 == L'"') wmemmove(源, 源 + 1, wcslen(源));
        wchar_t *尾 = 源 + wcslen(源);
        while (尾 > 源 && (尾[-1] == L' ' || 尾[-1] == L'"')) *--尾 = 0;
        if (源[0]) return 命令行编译(源, 只语法);
        return 3;
    }

    WNDCLASSW wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = 主过程;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    wc.hbrBackground = (HBRUSH)(COLOR_APPWORKSPACE + 1);
    wc.lpszClassName = 主类;
    RegisterClassW(&wc);

    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = 工具栏过程;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(NULL, IDC_HAND);
    wc.lpszClassName = 工具栏类;
    RegisterClassW(&wc);

    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = 树过程;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = 文件树类;
    RegisterClassW(&wc);

    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = 行号过程;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = 行号类;
    RegisterClassW(&wc);

    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = 标签过程;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = 标签类;
    RegisterClassW(&wc);

    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = 状态过程;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = 状态类;
    RegisterClassW(&wc);

    HMENU 菜单 = 建菜单();
    HWND 窗 = CreateWindowExW(0, 主类, L"汉言编辑器 —— 未命名1",
                              WS_OVERLAPPEDWINDOW,
                              CW_USEDEFAULT, CW_USEDEFAULT, 1120, 720,
                              NULL, 菜单, hInst, NULL);
    if (!窗) return 1;

    /* 命令行里给了 .han 就直接打开 */
    if (命令行 && 命令行[0]) {
        wchar_t 路径[520];
        wcsncpy(路径, 命令行, 519);
        路径[519] = 0;
        if (路径[0] == L'"') {
            memmove(路径, 路径 + 1, wcslen(路径) * sizeof(wchar_t));
            wchar_t *收 = wcschr(路径, L'"');
            if (收) *收 = 0;
        }
        if (wcsstr(路径, L".han") || wcsstr(路径, L".HAN")) 打开文档(路径);
    }

    ShowWindow(窗, SW_SHOW);
    UpdateWindow(窗);

    ACCEL 加速[] = {
        { FVIRTKEY | FCONTROL, 'N', ID_新建 },
        { FVIRTKEY | FCONTROL, 'O', ID_打开 },
        { FVIRTKEY | FCONTROL, 'S', ID_保存 },
        { FVIRTKEY | FCONTROL | FSHIFT, 'S', ID_另存为 },
        { FVIRTKEY | FCONTROL, 'W', ID_关闭 },
        { FVIRTKEY | FCONTROL, 'Z', ID_撤销 },
        { FVIRTKEY | FCONTROL, 'X', ID_剪切 },
        { FVIRTKEY | FCONTROL, 'C', ID_复制 },
        { FVIRTKEY | FCONTROL | FSHIFT, 'C', ID_复制全部 },
        { FVIRTKEY | FCONTROL, 'V', ID_粘贴 },
        { FVIRTKEY | FCONTROL, 'A', ID_全选 },
        { FVIRTKEY | FCONTROL, 'F', ID_查找 },
        { FVIRTKEY | FCONTROL, 'H', ID_替换 },
        { FVIRTKEY | FCONTROL, 'G', ID_转到行 },
        { FVIRTKEY, VK_F3, ID_查找下一个 },
        { FVIRTKEY, VK_F7, ID_输出面板 },
        { FVIRTKEY, VK_F8, ID_工程面板 },
        { FVIRTKEY, VK_F9, ID_编译 },
        { FVIRTKEY, VK_F10, ID_运行 },
        { FVIRTKEY, VK_F11, ID_编译运行 },
        { FVIRTKEY, VK_F12, ID_重新编译 },
        { FVIRTKEY | FCONTROL, VK_F9, ID_语法检查 },
        { FVIRTKEY | FCONTROL, VK_OEM_PLUS, ID_放大 },
        { FVIRTKEY | FCONTROL, VK_OEM_MINUS, ID_缩小 }
    };
    HACCEL 表 = CreateAcceleratorTableW(加速, (int)(sizeof(加速) / sizeof(加速[0])));

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0)) {
        if (!TranslateAcceleratorW(窗, 表, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    return (int)msg.wParam;
}
