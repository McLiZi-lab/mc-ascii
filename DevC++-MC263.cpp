// =====================================================================
//  请打开：工具[T] 编译选项[C] [√]编译时加入以下命令: 输入：-std=c++14 点击:确定[O] 并运行 
//  我的世界 · 26.3 双引擎单文件版（ASCII 经典 + 高清真彩）
//    开头选择渲染模式：
//      [1] ASCII 经典版 —— 16 色 ASCII 字符渲染（Windows Vista+ / macOS / Linux）
//      [2] 高清版       —— Minecraft 26.3 方块贴图(玩家自有安装导出,base64 内嵌)
//                          24 位真彩 + 半块字符(垂直分辨率x2) + 昼夜天空渐变/
//                          星空/日月盘/雾。仅限个人使用,勿再分发(含 Mojang 素材)。
//    标题界面(全景旋转) → 选择世界 → 创建世界(名称/种子/模式/规则)
//    → 加载动画 → 游戏；ESC 暂停菜单；存档(区块差异保存)；
//    生命/饥饿/氧气/摔落伤害/死亡重生；F3 调试屏；/gamerule
//
//  编译（源码须为 UTF-8）：
//    Windows: g++ -O2 -std=c++17 -static -D_WIN32_WINNT=0x0600 -o mc.exe mc263.cpp
//    Windows Visual Studio(MSVC): cl /O2 /std:c++17 /utf-8 /D_WIN32_WINNT=0x0600 mc263.cpp
//      (VS2022 亦可在"解决方案资源管理器→属性→C/C++→命令行"加 /utf-8)
//    macOS/Linux: g++ -O2 -std=c++17 -o mc263 mc263.cpp
//  运行：mc263 [ascii|hd]（或环境变量 MC_GFX=hd）；控制台字体建议 8~10pt。
// =====================================================================
// =====================================================================
//  MSVC 兼容:sprintf/fopen 等安全函数弃用告警静默(仅 Visual Studio 生效)
#ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#endif
#if defined(_MSC_VER)
#define _CRT_SECURE_NO_WARNINGS
#pragma warning(disable: 4996)          // 'function': 被声明为已弃用
#pragma warning(disable: 4305)          // double→float 截断(纹理/几何常量,无损语义)
#pragma warning(disable: 4244)          // int→float 转换(索引/参数,有意为之)
#pragma warning(disable: 4018)          // 有符号/无符号比较(size_t 循环,安全)
#endif
// =====================================================================
//  平台层：三路分发
//    _WIN32     → 真实 windows.h（Vista+ ASCII / Win10+ VT 真彩高清）
//    MC_USE_STUB→ macOS 回归测试桩（-I stubs 编译，见 stubs/windows.h）
//    其余       → POSIX 原生层（macOS/Linux 终端真机运行）：在本文件内
//                 实现 Win32 风格控制台 API（termios + ANSI/SGR 鼠标）
// =====================================================================
// 终端实际尺寸/输出居中偏移(POSIX 每帧刷新;Windows 用控制台缓冲区无需偏移)
static int g_ofsX = 0, g_ofsY = 0, g_termCols = 0, g_termRows = 0;
static bool g_termSmall = false;
#if defined(_WIN32)
#define NOMINMAX                 // 防 windows.h 的 min/max 宏污染 std::min/max
#define WIN32_LEAN_AND_MEAN      // 精简 windows.h,提速并减少冲突
#include <cstdlib>               // system("cls")
#include <windows.h>
#elif defined(MC_USE_STUB)
#include "windows.h"
#else
#include <termios.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/time.h>
#include <poll.h>
#include <sys/stat.h>
#include <cerrno>
#include <cctype>
#include <deque>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

typedef void* HANDLE;
typedef unsigned short WORD;
typedef unsigned long DWORD;
typedef short SHORT;
typedef int BOOL;
typedef wchar_t WCHAR;
struct COORD { SHORT X, Y; };
struct SMALL_RECT { SHORT Left, Top, Right, Bottom; };
struct CONSOLE_CURSOR_INFO { DWORD dwSize; BOOL bVisible; };
struct KEY_EVENT_RECORD {
    BOOL bKeyDown;
    WORD wVirtualKeyCode;
    struct { WCHAR UnicodeChar; } uChar;
};
struct MOUSE_EVENT_RECORD {
    DWORD dwEventFlags;
    DWORD dwButtonState;
    COORD dwMousePosition;
};
#define MOUSE_MOVED 1
#define MOUSE_WHEELED 4
#define FROM_LEFT_1ST_BUTTON_PRESSED 0x0001
#define RIGHTMOST_BUTTON_PRESSED 0x0002
struct INPUT_RECORD {
    WORD EventType;
    union {
        struct { KEY_EVENT_RECORD KeyEvent; } KeyEventU;
        struct { MOUSE_EVENT_RECORD MouseEvent; } MouseEventU;
    } EventU;
    struct { KEY_EVENT_RECORD KeyEvent; MOUSE_EVENT_RECORD MouseEvent; } Event;
};
#define KEY_EVENT 0x0001
#define MOUSE_EVENT 0x0002
#define STD_OUTPUT_HANDLE ((DWORD)-11)
#define STD_INPUT_HANDLE  ((DWORD)-10)
#define TRUE 1
#define FALSE 0
#define VK_SHIFT   0x10
#define VK_CONTROL 0x11
#define VK_ESCAPE  0x1B
#define VK_SPACE   0x20
#define VK_LEFT    0x25
#define VK_UP      0x26
#define VK_RIGHT   0x27
#define VK_DOWN    0x28
#define VK_BACK    0x08
#define VK_RETURN  0x0D
#define VK_F1      0x70
#define VK_F3      0x72
#define ENABLE_EXTENDED_FLAGS 0x0080
#define ENABLE_MOUSE_INPUT    0x0010

// ------------------------- POSIX 控制台实现 --------------------------
namespace posixplat {
    static termios g_saved;
    static bool g_raw = false;
    static unsigned char g_inBuf[4096];
    static int g_inLen = 0;                 // 未解析的输入字节
    static DWORD g_buttons = 0;             // 当前按住的鼠标键（1左 2右 4中）

    static void writeAnsi(const char* s, size_t n) {
        while (n > 0) {                              // 写全:部分写/被中断须续写
            ssize_t w = ::write(STDOUT_FILENO, s, n);
            if (w > 0) { s += w; n -= (size_t)w; continue; }
            if (w < 0 && (errno == EINTR || errno == EAGAIN)) {
                struct pollfd p = { STDOUT_FILENO, POLLOUT, 0 };
                poll(&p, 1, 100);
                continue;
            }
            break;                                   // 真错误:放弃本帧剩余
        }
    }
    // UTF-16(wchar) → UTF-8：中文存档名/标题正确落盘/显示
    static int wcToUtf8(wchar_t c, char* out) {
        unsigned v = (unsigned)c;
        if (v < 0x80) { out[0] = (char)v; return 1; }
        if (v < 0x800) { out[0] = (char)(0xC0 | (v >> 6)); out[1] = (char)(0x80 | (v & 63)); return 2; }
        if (v < 0x10000) { out[0] = (char)(0xE0 | (v >> 12)); out[1] = (char)(0x80 | ((v >> 6) & 63)); out[2] = (char)(0x80 | (v & 63)); return 3; }
        out[0] = (char)(0xF0 | (v >> 18)); out[1] = (char)(0x80 | ((v >> 12) & 63));
        out[2] = (char)(0x80 | ((v >> 6) & 63)); out[3] = (char)(0x80 | (v & 63)); return 4;
    }
    static void wstrToUtf8(const wchar_t* s, char* out, int cap) {
        int p = 0;
        for (; *s && p < cap - 5; s++) p += wcToUtf8(*s, out + p);
        out[p] = 0;
    }
    static void enterRaw() {                 // termios 原始模式 + 备用屏 + 全运动鼠标
        if (g_raw) return;
        tcgetattr(STDIN_FILENO, &g_saved);
        termios t = g_saved;
        t.c_lflag &= ~(ECHO | ICANON | ISIG);
        t.c_iflag &= ~(IXON | ICRNL);
        t.c_cc[VMIN] = 0; t.c_cc[VTIME] = 0;
        tcsetattr(STDIN_FILENO, TCSANOW, &t);
        writeAnsi("\x1b[?1049h\x1b[?25l\x1b[?1002h\x1b[?1006h\x1b[2J\x1b[H", 33);
        g_raw = true;
    }
    static void restore() {
        if (!g_raw) return;
        tcsetattr(STDIN_FILENO, TCSANOW, &g_saved);
        writeAnsi("\x1b[?1006l\x1b[?1002l\x1b[?25h\x1b[?1049l", 25);
        g_raw = false;
    }
    // 终端实际尺寸(TIOCGWINSZ,失败回退环境变量)
    static void termSize(int& cols, int& rows) {
        struct winsize ws;
        if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
            cols = ws.ws_col; rows = ws.ws_row; return;
        }
        const char* c = getenv("COLUMNS"); const char* r = getenv("LINES");
        cols = c ? atoi(c) : 0; rows = r ? atoi(r) : 0;
    }
    // ---- 输入解析：SGR 鼠标 + 转义序列 + UTF-8 字符 → INPUT_RECORD ----
    static void pushKey(std::deque<INPUT_RECORD>& q, WORD vk, wchar_t ch, bool down) {
        INPUT_RECORD r{}; r.EventType = KEY_EVENT;
        r.Event.KeyEvent.bKeyDown = down ? TRUE : FALSE;
        r.Event.KeyEvent.wVirtualKeyCode = vk;
        r.Event.KeyEvent.uChar.UnicodeChar = ch;
        q.push_back(r);
    }
    static void fillInput(std::deque<INPUT_RECORD>& q) {
        int n = read(STDIN_FILENO, g_inBuf + g_inLen, sizeof g_inBuf - g_inLen);
        if (n > 0) g_inLen += n;
        int i = 0;
        while (i < g_inLen) {
            unsigned char c = g_inBuf[i];
            if (c == 0x1b) {                                    // 转义序列
                if (i + 1 >= g_inLen) {                         // 孤立 ESC=ESC 键
                    if (g_inLen == 1) { pushKey(q, VK_ESCAPE, 0, true); pushKey(q, VK_ESCAPE, 0, false); i = 1; }
                    break;                                      // 序列不完整，等下帧
                }
                if (g_inBuf[i + 1] == '[') {
                    if (g_inBuf[i + 2] == '<') {                // SGR 鼠标 \x1b[<b;x;yM/m
                        int j = i + 3, b = 0, x = 0, y = 0, part = 0;
                        char act = 0;
                        while (j < g_inLen && (g_inBuf[j] >= '0' && g_inBuf[j] <= '9')) { b = b * 10 + g_inBuf[j] - '0'; j++; }
                        if (j < g_inLen && g_inBuf[j] == ';') {
                            j++; part = 1;
                            while (j < g_inLen && (g_inBuf[j] >= '0' && g_inBuf[j] <= '9')) { x = x * 10 + g_inBuf[j] - '0'; j++; }
                        }
                        if (j < g_inLen && g_inBuf[j] == ';') {
                            j++; part = 2;
                            while (j < g_inLen && (g_inBuf[j] >= '0' && g_inBuf[j] <= '9')) { y = y * 10 + g_inBuf[j] - '0'; j++; }
                        }
                        if (j < g_inLen && (g_inBuf[j] == 'M' || g_inBuf[j] == 'm')) { act = g_inBuf[j]; j++; }
                        if (part != 2 || !act) break;            // 不完整
                        int type = b & 3, motion = b & 32, wheel = b & 64;
                        INPUT_RECORD r{}; r.EventType = MOUSE_EVENT;
                        r.Event.MouseEvent.dwMousePosition = { (SHORT)(x - 1), (SHORT)(y - 1) };
                        if (wheel) {
                            r.Event.MouseEvent.dwEventFlags = MOUSE_WHEELED;
                            r.Event.MouseEvent.dwButtonState = (type == 1) ? 0x80000000 : 1;
                        }
                        else if (motion) {
                            r.Event.MouseEvent.dwEventFlags = MOUSE_MOVED;
                            r.Event.MouseEvent.dwButtonState = g_buttons;
                        }
                        else {
                            r.Event.MouseEvent.dwEventFlags = 0;
                            if (act == 'M') g_buttons |= (1 << type);
                            else g_buttons &= ~(1 << type);
                            r.Event.MouseEvent.dwButtonState = g_buttons;
                        }
                        q.push_back(r);
                        i = j; continue;
                    }
                    // CSI 序列：A-D 方向 / n~ 功能键
                    int j = i + 2;
                    while (j < g_inLen && !(g_inBuf[j] >= '@' && g_inBuf[j] <= '~')) j++;
                    if (j >= g_inLen) break;                     // 不完整
                    char fin = g_inBuf[j]; j++;
                    WORD vk = 0;
                    if (fin == 'A') vk = VK_UP; else if (fin == 'B') vk = VK_DOWN;
                    else if (fin == 'C') vk = VK_RIGHT; else if (fin == 'D') vk = VK_LEFT;
                    else if (fin == '~') {
                        int num = 0; for (int k = i + 2; k < j - 1; k++)
                            if (g_inBuf[k] >= '0' && g_inBuf[k] <= '9') num = num * 10 + g_inBuf[k] - '0';
                        if (num == 13 || num == 15) vk = VK_F3;  // F3:两种报法
                        else if (num == 11) vk = VK_F1;
                    }
                    if (vk) { pushKey(q, vk, 0, true); pushKey(q, vk, 0, false); }
                    i = j; continue;
                }
                if (g_inBuf[i + 1] == 'O' && i + 2 < g_inLen) {  // ESC O P/R = F1/F3
                    WORD vk = 0;
                    if (g_inBuf[i + 2] == 'P') vk = VK_F1;
                    if (g_inBuf[i + 2] == 'R') vk = VK_F3;
                    if (vk) { pushKey(q, vk, 0, true); pushKey(q, vk, 0, false); }
                    i += 3; continue;
                }
                i += 2; continue;                                // 其余 ESC 序列丢弃
            }
            if (c == 0x0d || c == 0x0a) { pushKey(q, VK_RETURN, L'\r', true); pushKey(q, VK_RETURN, L'\r', false); i++; continue; }
            if (c == 0x08 || c == 0x7f) { pushKey(q, VK_BACK, L'\b', true); pushKey(q, VK_BACK, L'\b', false); i++; continue; }
            if (c == 0x09) { pushKey(q, 0x09, L'\t', true); pushKey(q, 0x09, L'\t', false); i++; continue; }
            if (c < 0x20) { i++; continue; }                     // 其余控制字符忽略
            // UTF-8 多字节（含粘贴的中文指令）
            int len = 1;
            if ((c & 0xE0) == 0xC0) len = 2; else if ((c & 0xF0) == 0xE0) len = 3;
            else if ((c & 0xF8) == 0xF0) len = 4;
            if (i + len > g_inLen) break;                        // 不完整
            wchar_t ch = 0;
            if (len == 1) ch = c;
            else if (len == 2) ch = ((c & 0x1F) << 6) | (g_inBuf[i + 1] & 0x3F);
            else if (len == 3) ch = ((c & 0x0F) << 12) | ((g_inBuf[i + 1] & 0x3F) << 6) | (g_inBuf[i + 2] & 0x3F);
            else ch = 0xFFFD;
            WORD vk = (ch < 128) ? (WORD)toupper((int)ch) : 0;
            pushKey(q, vk, ch, true); pushKey(q, vk, ch, false);
            i += len; continue;
        }
        g_inLen -= i;
        if (g_inLen > 0) memmove(g_inBuf, g_inBuf + i, g_inLen);
    }
}   // namespace posixplat

static std::deque<INPUT_RECORD> g_posixEvents;
static WORD g_posixAttr = 7;
static COORD g_posixPos = { 0, 0 };
static char g_posixOut[65536];
static int g_posixOutN = 0;

inline DWORD GetTickCount() {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (DWORD)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}
inline void Sleep(DWORD ms) {
    struct timespec ts { (time_t)(ms / 1000), (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, 0);
}
inline HANDLE GetStdHandle(DWORD) { return (HANDLE)1; }
inline BOOL GetConsoleMode(HANDLE, DWORD* m) { *m = 0; return 1; }
inline BOOL SetConsoleMode(HANDLE, DWORD) { posixplat::enterRaw(); return 1; }
inline BOOL SetConsoleTextAttribute(HANDLE, WORD a) {
    g_posixAttr = a;
    int br = (a & 8) ? 90 : 30;
    int c = a & 7;
    g_posixOutN += snprintf(g_posixOut + g_posixOutN, sizeof g_posixOut - g_posixOutN,
        "\x1b[0m\x1b[%dm", br + (c & 7));
    return 1;
}
inline BOOL SetConsoleCursorPosition(HANDLE, COORD c) {
    g_posixPos = c;
    g_posixOutN += snprintf(g_posixOut + g_posixOutN, sizeof g_posixOut - g_posixOutN,
        "\x1b[%d;%dH", c.Y + 1 + g_ofsY, c.X + 1 + g_ofsX);
    return 1;
}
inline BOOL WriteConsoleW(HANDLE, const void* buf, DWORD len, DWORD* wr, void*) {
    const wchar_t* s = (const wchar_t*)buf;
    for (DWORD i = 0; i < len && g_posixOutN < (int)sizeof g_posixOut - 8; i++)
        g_posixOutN += posixplat::wcToUtf8(s[i], g_posixOut + g_posixOutN);
    if (wr) *wr = len;
    return 1;
}
inline BOOL SetConsoleOutputCP(DWORD) { return 1; }
inline BOOL SetConsoleTitleW(const wchar_t*) { return 1; }
inline BOOL GetConsoleCursorInfo(HANDLE, CONSOLE_CURSOR_INFO*) { return 1; }
inline BOOL SetConsoleCursorInfo(HANDLE, const CONSOLE_CURSOR_INFO*) { return 1; }
inline BOOL SetConsoleScreenBufferSize(HANDLE, COORD) { return 1; }
inline BOOL SetConsoleWindowInfo(HANDLE, BOOL, const SMALL_RECT*) { return 1; }
inline BOOL FlushConsoleInputBuffer(HANDLE) { return 1; }
inline BOOL GetNumberOfConsoleInputEvents(HANDLE, DWORD* n) {
    if (g_posixEvents.empty()) posixplat::fillInput(g_posixEvents);
    *n = (DWORD)g_posixEvents.size();
    return 1;
}
inline BOOL ReadConsoleInputW(HANDLE, INPUT_RECORD* rec, DWORD, DWORD* got) {
    if (g_posixEvents.empty()) posixplat::fillInput(g_posixEvents);
    if (g_posixEvents.empty()) { *got = 0; return 1; }
    *rec = g_posixEvents.front();
    g_posixEvents.pop_front();
    *got = 1;
    return 1;
}
inline DWORD GetModuleFileNameW(void*, wchar_t* buf, DWORD n) {
    char path[1024] = { 0 };
    ssize_t sz = 0;
#if defined(__APPLE__)
    uint32_t asz = sizeof path - 1;
    if (_NSGetExecutablePath(path, &asz) != 0) return 0;
#else
    sz = readlink("/proc/self/exe", path, sizeof path - 1);
    if (sz <= 0) return 0;
#endif
    char* slash = strrchr(path, '/');
    if (slash) *slash = 0;                                   // 目录（与 Win 版语义一致）
    int i = 0;
    for (; path[i] && i < (int)n - 1; i++) buf[i] = (wchar_t)(unsigned char)path[i];
    buf[i] = 0;
    return (DWORD)i;
}
inline FILE* _wfopen(const wchar_t* path, const wchar_t* mode) {
    char p[1024], m[32];
    posixplat::wstrToUtf8(path, p, sizeof p);
    posixplat::wstrToUtf8(mode, m, sizeof m);
    for (char* q = m; *q; q++) if (*q == ',') { *q = 0; break; }   // 截掉 ", ccs=..."
    return fopen(p, m);
}
inline int _wremove(const wchar_t* path) {
    char p[1024]; posixplat::wstrToUtf8(path, p, sizeof p);
    return remove(p);
}
inline BOOL CreateDirectoryA(const char* p, void*) {
    mkdir(p, 0777);
    return errno == EEXIST ? 1 : 1;
}
inline BOOL CreateDirectoryW(const wchar_t* p, void*) {
    char q[1024]; posixplat::wstrToUtf8(p, q, sizeof q);
    mkdir(q, 0777);
    return 1;
}
// ANSI 输出通道（高清渲染用：真彩半块像素流）
static void platWriteAnsi(const char* s, size_t n) { posixplat::writeAnsi(s, n); }
static void platClearScreen() {
    posixplat::writeAnsi("\x1b[2J\x1b[H", 8);
    if (g_posixOutN) { posixplat::writeAnsi(g_posixOut, g_posixOutN); g_posixOutN = 0; }
}
static void platFlushText() {                                // 冲刷 ASCII 模式缓存
    if (g_posixOutN) { posixplat::writeAnsi(g_posixOut, g_posixOutN); g_posixOutN = 0; }
}
static void platRestoreConsole() { posixplat::restore(); }
static void platInitVT() {}                                 // POSIX：ANSI 原生可用
#endif  // 平台层

// ---- Windows / 测试桩 分支的平台辅助 ----
#if defined(_WIN32)
static void platWriteAnsi(const char* s, size_t n) {
    DWORD w = 0;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)n, &w, NULL);
}
static void platClearScreen() { system("cls"); }
static void platFlushText() {}
static void platRestoreConsole() {}
static void platInitVT() {                                  // Win10+ 启用 VT(高清真彩)
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD m = 0;
    if (GetConsoleMode(h, &m))
        SetConsoleMode(h, m | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
}
#elif defined(MC_USE_STUB)
extern void stubAnsiCapture(const char* s, size_t n);       // stub_dump.cpp：帧捕获
static void platWriteAnsi(const char* s, size_t n) { stubAnsiCapture(s, n); }
static void platClearScreen() {}
static void platFlushText() {}
static void platRestoreConsole() {}
static void platInitVT() {}
#endif
// 显式标准库头（替代 bits/stdc++.h —— MSVC 无该头，且旧 g++ 亦可编译）
#include <algorithm>     // min/max/remove_if
#include <cmath>         // floorf/sqrtf/cosf/sinf/expf/fabsf/pow
#include <cstdio>        // FILE/fprintf/fgets/_wfopen
#include <cstdlib>       // rand/srand/system
#include <cstring>       // memset/memcpy
#include <ctime>         // time
#include <cwchar>        // swscanf
#include <map>
#include <set>
#include <sstream>       // wostringstream
#include <string>        // wstring/to_wstring
#include <unordered_map>
#include <utility>       // pair
#include <vector>
using namespace std;

// ------------------------- 屏幕 --------------------------------------
static const int SW = 120, SH = 40;
static const int VIEW_H = 29;             // 3D 视口（0~28）
static const int HORIZON = 14;

// 每帧开头刷新终端尺寸/居中偏移(POSIX);窗口小于 120×40 时置 g_termSmall
static void platFrameBegin() {
    g_ofsX = 0; g_ofsY = 0; g_termSmall = false;
#if !defined(_WIN32) && !defined(MC_USE_STUB)
    posixplat::termSize(g_termCols, g_termRows);
    if (g_termCols > 0 && g_termRows > 0) {
        if (g_termCols < SW || g_termRows < SH) g_termSmall = true;
        g_ofsX = (g_termCols - SW) / 2; if (g_ofsX < 0) g_ofsX = 0;
        g_ofsY = (g_termRows - SH) / 2; if (g_ofsY < 0) g_ofsY = 0;
    }
#endif
}
// 太小提示帧(只在状态变化时重画,避免闪烁)
static bool platSmallWarn() {
    static bool drawn = false;
    static int lastCols = -1, lastRows = -1;
    if (!g_termSmall) { drawn = false; return false; }
    if (drawn && lastCols == g_termCols && lastRows == g_termRows) return true;
    drawn = true; lastCols = g_termCols; lastRows = g_termRows;
    char b[128];
    int n = snprintf(b, sizeof b,
        "\x1b[2J\x1b[H\r\n"
        "  \x1b[1;33m终端窗口太小!\x1b[0m\r\n"
        "  当前 %d 列 x %d 行,游戏需要至少 \x1b[1m120 x 40\x1b[0m\r\n"
        "  请放大窗口(拖右下角或 ?+)后自动继续\r\n",
        g_termCols, g_termRows);
    if (n > 0) platWriteAnsi(b, (size_t)n);
    return true;
}

// ------------------------- 颜色 --------------------------------------
static const WORD A_DARK = 0x08, A_GRAY = 0x07, A_WHITE = 0x0F, A_RED = 0x0C, A_DRED = 0x04;
static const WORD A_YEL = 0x0E, A_DYEL = 0x06, A_CYAN = 0x0B, A_DCYAN = 0x03;
static const WORD A_GREEN = 0x0A, A_DGREEN = 0x02, A_MAG = 0x0D, A_DMAG = 0x05, A_DBLUE = 0x09;

// ------------------------- 画布 + 高清像素帧 --------------------------------
struct Cell { wchar_t ch; WORD attr; bool cont; };
static Cell g_canvas[SH][SW];
static Cell g_canvasPrev[SH][SW];        // 上一帧文本(行级差分,防文字闪烁)
static void canvasInvalidate() {         // 下一帧强制全量重发
    for (int y = 0; y < SH; y++)
        for (int x = 0; x < SW; x++) g_canvasPrev[y][x].ch = 0xFFFF;
}
// 高清模式（26.3 素材）：半块字符渲染——视口 29 字符行 = 58 像素行，
// 每像素 24 位真彩；g_pixValid 标记本帧像素是否有效（菜单/标题纯文本帧为否）。
enum { GFX_ASCII = 0, GFX_HD = 1 };
static int g_gfx = GFX_ASCII;
static const int HDPH = VIEW_H * 2;                       // 58 像素行
static unsigned g_pix[HDPH][SW];                          // 0x00RRGGBB
static unsigned g_pixPrev[HDPH][SW];                      // 差分帧缓存
static float g_zbuf[HDPH][SW];                            // 世界射线距离(生物遮挡)
static unsigned g_skyRow[HDPH];                           // 各行天空色(生物雾)
static int g_nMobTexe = 0;
static bool g_pixValid = false;                           // 本帧是否为高清 3D 帧
static void clearBuffer() {
    g_pixValid = false;                                   // 每帧先失效，HD 渲染时置回
    canvasInvalidate();                                   // 行差分失效 → 全量重发
    for (int y = 0; y < SH; y++)
        for (int x = 0; x < SW; x++) {
            g_canvas[y][x].ch = L' '; g_canvas[y][x].attr = A_GRAY; g_canvas[y][x].cont = false;
        }
}
static bool isWideChar(wchar_t c) {
    return (c >= 0x2E80 && c <= 0x9FFF) || (c >= 0xFF00 && c <= 0xFFEF) || c == 0x3000;
}
static void put(int x, int y, wchar_t c, WORD attr = A_GRAY) {
    if (y < 0 || y >= SH || x < 0 || x >= SW) return;
    if (isWideChar(c)) {
        if (x + 1 >= SW) return;
        g_canvas[y][x].ch = c;       g_canvas[y][x].attr = attr; g_canvas[y][x].cont = false;
        g_canvas[y][x + 1].ch = L' '; g_canvas[y][x + 1].attr = attr; g_canvas[y][x + 1].cont = true;
    }
    else {
        g_canvas[y][x].ch = c; g_canvas[y][x].attr = attr; g_canvas[y][x].cont = false;
    }
}
static int textWidth(const wstring& s) {
    int w = 0; for (wchar_t c : s) w += isWideChar(c) ? 2 : 1; return w;
}
static void drawText(int x, int y, const wstring& s, WORD attr = A_GRAY) {
    int cx = x;
    for (wchar_t c : s) { put(cx, y, c, attr); cx += isWideChar(c) ? 2 : 1; }
}
static void centerText(int y, const wstring& s, WORD attr = A_GRAY) {
    drawText((SW - textWidth(s)) / 2, y, s, attr);
}
static void drawBox(int x, int y, int w, int h, WORD attr) {
    for (int i = 0; i < w; i++) { put(x + i, y, L'-', attr); put(x + i, y + h - 1, L'-', attr); }
    for (int j = 0; j < h; j++) { put(x, y + j, L'|', attr); put(x + w - 1, y + j, L'|', attr); }
    put(x, y, L'+', attr); put(x + w - 1, y, L'+', attr);
    put(x, y + h - 1, L'+', attr); put(x + w - 1, y + h - 1, L'+', attr);
}
static void presentHD();
static void presentASCII();
static void present() {                    // 分发：ASCII / 高清
    if (g_gfx == GFX_HD) presentHD();
    else presentASCII();
}
// ---- 高清呈现辅助 ----
static int utf8enc(wchar_t c, char* out) {
    unsigned v = (unsigned)c;
    if (v < 0x80) { out[0] = (char)v; return 1; }
    if (v < 0x800) { out[0] = (char)(0xC0 | (v >> 6)); out[1] = (char)(0x80 | (v & 63)); return 2; }
    if (v < 0x10000) { out[0] = (char)(0xE0 | (v >> 12)); out[1] = (char)(0x80 | ((v >> 6) & 63)); out[2] = (char)(0x80 | (v & 63)); return 3; }
    out[0] = (char)(0xF0 | (v >> 18)); out[1] = (char)(0x80 | ((v >> 12) & 63));
    out[2] = (char)(0x80 | ((v >> 6) & 63)); out[3] = (char)(0x80 | (v & 63)); return 4;
}
// 控制台 16 色 → 真彩 RGB（文本单元格）
static const unsigned ATTR_RGB[16] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF
};
static void hdEmitPos(string& out, int row, int col) {
    char b[24];
    int n = snprintf(b, sizeof b, "\x1b[%d;%dH", row + 1 + g_ofsY, col + 1 + g_ofsX);
    out.append(b, n);
}
static void hdEmitFg(string& out, unsigned rgb) {
    char b[32];
    int n = snprintf(b, sizeof b, "\x1b[38;2;%u;%u;%um",
        (rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255);
    out.append(b, n);
}
static void hdEmitPix(string& out, unsigned fg, unsigned bg) {
    char b[48];
    int n = snprintf(b, sizeof b, "\x1b[38;2;%u;%u;%u;48;2;%u;%u;%um\xE2\x96\x80",
        (fg >> 16) & 255, (fg >> 8) & 255, fg & 255,
        (bg >> 16) & 255, (bg >> 8) & 255, bg & 255);
    out.append(b, n);
}
static void hdEmitTextRun(string& out, int row, int col, WORD a) {
    hdEmitPos(out, row, col);
    out += "\x1b[49m";
    hdEmitFg(out, ATTR_RGB[a & 15]);
}
// 高清呈现：视口行=半块像素对(差分)；文本覆盖单元格=真彩字符；其余行=真彩文本。
static bool g_ovlPrev[VIEW_H][SW];
static void presentHD() {
    platFrameBegin();
    if (platSmallWarn()) {                          // 太小:跳过本帧,恢复后全量重画
        memset(g_pixPrev, 0xFF, sizeof g_pixPrev);
        memset(g_ovlPrev, 1, sizeof g_ovlPrev);
        return;
    }
    string out;
    out.reserve(200000);
    if (!g_pixValid) {                                   // 纯文本帧（标题/菜单/加载）
        for (int y = 0; y < SH; y++) {
            if (memcmp(&g_canvas[y][0], &g_canvasPrev[y][0], sizeof g_canvas[y]) == 0)
                continue;                                // 行未变:跳过(防文字闪烁)
            int x = 0;
            while (x < SW) {
                if (g_canvas[y][x].cont) { x++; continue; }
                WORD a = g_canvas[y][x].attr;
                int col = x;
                hdEmitTextRun(out, y, col, a);
                while (x < SW && !g_canvas[y][x].cont && g_canvas[y][x].attr == a) {
                    char b[8];
                    int n = utf8enc(g_canvas[y][x].ch, b);
                    out.append(b, n);
                    x++;
                    if (x < SW && g_canvas[y][x].cont) x++;   // 宽字符占位格
                }
            }
            memcpy(&g_canvasPrev[y][0], &g_canvas[y][0], sizeof g_canvas[y]);
        }
    }
    else {
        for (int r = 0; r < VIEW_H; r++) {               // 3D 视口：像素+文本覆盖
            for (int x = 0; x < SW; x++) {
                bool ovl = !g_canvas[r][x].cont && g_canvas[r][x].ch != L' ' && g_canvas[r][x].ch != 0;
                if (ovl) {
                    hdEmitTextRun(out, r, x, g_canvas[r][x].attr);
                    char b[8];
                    int n = utf8enc(g_canvas[r][x].ch, b);
                    out.append(b, n);
                    if (x + 1 < SW && g_canvas[r][x + 1].cont) x++;  // 宽字符
                }
                else {
                    unsigned t = g_pix[2 * r][x], bm = g_pix[2 * r + 1][x];
                    if (t != g_pixPrev[2 * r][x] || bm != g_pixPrev[2 * r + 1][x]
                        || g_ovlPrev[r][x]) {
                        hdEmitPos(out, r, x);
                        hdEmitPix(out, t, bm);
                    }
                }
                g_ovlPrev[r][x] = ovl;
            }
        }
        for (int y = VIEW_H; y < SH; y++) {              // HUD/底部行：真彩文本(行差分)
            if (memcmp(&g_canvas[y][0], &g_canvasPrev[y][0], sizeof g_canvas[y]) == 0)
                continue;
            int x = 0;
            while (x < SW) {
                if (g_canvas[y][x].cont) { x++; continue; }
                WORD a = g_canvas[y][x].attr;
                int col = x;
                hdEmitTextRun(out, y, col, a);
                while (x < SW && !g_canvas[y][x].cont && g_canvas[y][x].attr == a) {
                    char b[8];
                    int n = utf8enc(g_canvas[y][x].ch, b);
                    out.append(b, n);
                    x++;
                    if (x < SW && g_canvas[y][x].cont) x++;
                }
            }
            memcpy(&g_canvasPrev[y][0], &g_canvas[y][0], sizeof g_canvas[y]);
        }
        memcpy(g_pixPrev, g_pix, sizeof g_pix);
    }
    platWriteAnsi(out.data(), out.size());
}
static void presentASCII() {
    platFrameBegin();
    if (platSmallWarn()) return;
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD wr = 0;
    for (int y = 0; y < SH; y++) {
        if (memcmp(&g_canvas[y][0], &g_canvasPrev[y][0], sizeof g_canvas[y]) == 0)
            continue;                                // 行未变:跳过(防整屏闪烁)
        int x = 0, col = 0;
        while (x < SW) {
            if (g_canvas[y][x].cont) { x++; continue; }
            WORD a = g_canvas[y][x].attr;
            wstring s;
            int colStart = col;
            while (x < SW && !g_canvas[y][x].cont && g_canvas[y][x].attr == a) {
                wchar_t c = g_canvas[y][x].ch;
                s += c; x++;
                col += isWideChar(c) ? 2 : 1;
                if (x < SW && g_canvas[y][x].cont) x++;
            }
            SetConsoleTextAttribute(h, a);
            COORD pos = { (SHORT)colStart, (SHORT)y };
            SetConsoleCursorPosition(h, pos);
            WriteConsoleW(h, s.data(), (DWORD)s.size(), &wr, NULL);
        }
        memcpy(&g_canvasPrev[y][0], &g_canvas[y][0], sizeof g_canvas[y]);
    }
    platFlushText();
}
static void initConsole() {
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    SetConsoleOutputCP(65001);
    SetConsoleTitleW(L"我的世界 · ASCII 3D");
    CONSOLE_CURSOR_INFO ci; GetConsoleCursorInfo(hOut, &ci);
    ci.bVisible = FALSE; SetConsoleCursorInfo(hOut, &ci);
    SMALL_RECT tmp = { 0, 0, (SHORT)(SW - 1), (SHORT)(SH - 1) };
    SetConsoleWindowInfo(hOut, TRUE, &tmp);
    COORD sz = { (SHORT)SW, (SHORT)SH };
    SetConsoleScreenBufferSize(hOut, sz);
    SetConsoleWindowInfo(hOut, TRUE, &tmp);
    // 原版式鼠标操作:开启鼠标输入,关闭快速编辑(否则点击会选中文本暂停输出)
    HANDLE hIn = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    GetConsoleMode(hIn, &mode);
    SetConsoleMode(hIn, ENABLE_EXTENDED_FLAGS | ENABLE_MOUSE_INPUT);
    platClearScreen();
}

// ------------------------- 键盘 + 鼠标（原版操作） --------------------
static bool g_held[256];
static DWORD g_time = 0;
static bool g_mouseL = false, g_mouseR = false;    // 鼠标按键状态
static int g_lastMX = -1, g_lastMY = -1;           // 上一帧鼠标位置
static int g_mouseDX = 0, g_mouseDY = 0;           // 本帧位移（视角转动）
static int g_wheel = 0;                            // 滚轮步进（切热键栏）
static bool g_mouseClickR = false;                 // 右键单击事件
static void onKey(WORD vk, wchar_t ch);
static void onMouseClick(int button);              // 左=1 右=2(定义在放置逻辑后)
static void pollInput() {
    HANDLE hIn = GetStdHandle(STD_INPUT_HANDLE);
    DWORD n = 0;
    GetNumberOfConsoleInputEvents(hIn, &n);
    INPUT_RECORD rec;
    while (n-- > 0) {
        DWORD got = 0;
        ReadConsoleInputW(hIn, &rec, 1, &got);
        if (rec.EventType == KEY_EVENT) {
            WORD vk = rec.Event.KeyEvent.wVirtualKeyCode;
            wchar_t ch = rec.Event.KeyEvent.uChar.UnicodeChar;
            if (rec.Event.KeyEvent.bKeyDown) {
                if (!g_held[vk]) onKey(vk, ch);
                g_held[vk] = true;
            }
            else g_held[vk] = false;
        }
        else if (rec.EventType == MOUSE_EVENT) {
            MOUSE_EVENT_RECORD& m = rec.Event.MouseEvent;
            int x = m.dwMousePosition.X, y = m.dwMousePosition.Y;
            if (m.dwEventFlags == MOUSE_MOVED) {           // 视角转动
                if (g_lastMX >= 0) { g_mouseDX += x - g_lastMX; g_mouseDY += y - g_lastMY; }
                g_lastMX = x; g_lastMY = y;
            }
            else if (m.dwEventFlags == 0) {              // 按键按下/抬起
                bool L = (m.dwButtonState & FROM_LEFT_1ST_BUTTON_PRESSED) != 0;
                bool R = (m.dwButtonState & RIGHTMOST_BUTTON_PRESSED) != 0;
                if (L && !g_mouseL) onMouseClick(1);
                if (R && !g_mouseR) onMouseClick(2);
                if (!L && g_mouseL) g_mouseL = false;
                if (!R && g_mouseR) g_mouseR = false;
                g_mouseL = L; g_mouseR = R;
                g_lastMX = x; g_lastMY = y;
            }
            else if (m.dwEventFlags == MOUSE_WHEELED) {  // 滚轮切热键栏
                g_wheel += (m.dwButtonState & 0x80000000) ? -1 : 1;
            }
        }
    }
}

// ------------------------- 消息日志 ----------------------------------
static vector<pair<wstring, WORD>> g_log;
static void addMsg(const wstring& s, WORD c = A_GRAY) {
    g_log.push_back({ s, c });
    if (g_log.size() > 3) g_log.erase(g_log.begin());
}// =====================================================================
//  Part 2：方块注册表（1.12.2 视觉方块 ~190 种）+ 世界生成 + 存档
//  X 宏表：enum 值、英文名(指令用)、中文名、图案、颜色 一行一种。
// =====================================================================
enum Pattern {
    PT_SPECK, PT_COBBLE, PT_BRICK, PT_PLANK, PT_LOG, PT_LOGTOP, PT_ORE, PT_WOOL,
    PT_GLASS, PT_SAND, PT_GRAVEL, PT_SOLID, PT_LAMP, PT_ICE, PT_QUARTZ, PT_GLZ,
    PT_HAY, PT_BONE, PT_MELON, PT_TNT, PT_SOUL, PT_MYCEL, PT_PATH, PT_FARMLAND,
    PT_SHELF, PT_SLIME, PT_WEB, PT_SHROOM, PT_PUMPKIN
};

#define BLOCK_LIST \
    X(B_STONE,       "stone",             L"石头",        PT_SPECK,  A_GRAY)   \
    X(B_GRANITE,     "granite",           L"花岗岩",      PT_SPECK,  A_DRED)   \
    X(B_PGRANITE,    "polished_granite",  L"磨制花岗岩",  PT_SOLID,  A_DRED)   \
    X(B_DIORITE,     "diorite",           L"闪长岩",      PT_SPECK,  A_GRAY)   \
    X(B_PDIORITE,    "polished_diorite",  L"磨制闪长岩",  PT_SOLID,  A_WHITE)  \
    X(B_ANDESITE,    "andesite",          L"安山岩",      PT_SPECK,  A_GRAY)   \
    X(B_PANDESITE,   "polished_andesite", L"磨制安山岩",  PT_SOLID,  A_GRAY)   \
    X(B_GRASS,       "grass",             L"草方块",      PT_SPECK,  A_GREEN)  \
    X(B_DIRT,        "dirt",              L"泥土",        PT_SPECK,  A_DYEL)   \
    X(B_COARSE,      "coarse_dirt",       L"砂土",        PT_GRAVEL, A_DYEL)   \
    X(B_PODZOL,      "podzol",            L"灰化土",      PT_SPECK,  A_DYEL)   \
    X(B_COBBLE,      "cobblestone",       L"圆石",        PT_COBBLE, A_GRAY)   \
    X(B_MOSSCOB,     "mossy_cobblestone", L"苔石",        PT_COBBLE, A_DGREEN) \
    X(B_SAND,        "sand",              L"沙子",        PT_SAND,   A_YEL)    \
    X(B_REDSAND,     "red_sand",          L"红沙",        PT_SAND,   A_DRED)   \
    X(B_GRAVEL,      "gravel",            L"沙砾",        PT_GRAVEL, A_GRAY)   \
    X(B_CLAY,        "clay",              L"黏土块",      PT_SAND,   A_CYAN)   \
    X(B_BEDROCK,     "bedrock",           L"基岩",        PT_SPECK,  A_DARK)   \
    X(B_WATER,       "water",             L"水",          PT_SOLID,  A_CYAN)   \
    X(B_COAL_ORE,    "coal_ore",          L"煤矿石",      PT_ORE,    A_GRAY)   \
    X(B_IRON_ORE,    "iron_ore",          L"铁矿石",      PT_ORE,    A_GRAY)   \
    X(B_GOLD_ORE,    "gold_ore",          L"金矿石",      PT_ORE,    A_DYEL)   \
    X(B_DIAMOND_ORE, "diamond_ore",       L"钻石矿石",    PT_ORE,    A_CYAN)   \
    X(B_EMERALD_ORE, "emerald_ore",       L"绿宝石矿石",  PT_ORE,    A_GREEN)  \
    X(B_REDSTONE_ORE,"redstone_ore",      L"红石矿石",    PT_ORE,    A_RED)    \
    X(B_LAPIS_ORE,   "lapis_ore",         L"青金石矿石",  PT_ORE,    A_DBLUE)  \
    X(B_OAK_LOG,     "log",               L"橡木原木",    PT_LOG,    A_DYEL)   \
    X(B_OAK_PLANK,   "planks",            L"橡木木板",    PT_PLANK,  A_YEL)    \
    X(B_OAK_LEAF,    "leaves",            L"橡树树叶",    PT_SHELF,  A_DGREEN) \
    X(B_SPRUCE_LOG,  "spruce_log",        L"云杉原木",    PT_LOG,    A_DYEL)   \
    X(B_SPRUCE_PLANK,"spruce_planks",     L"云杉木板",    PT_PLANK,  A_DYEL)   \
    X(B_SPRUCE_LEAF, "spruce_leaves",     L"云杉树叶",    PT_SHELF,  A_DGREEN) \
    X(B_BIRCH_LOG,   "birch_log",         L"白桦原木",    PT_LOG,    A_WHITE)  \
    X(B_BIRCH_PLANK, "birch_planks",      L"白桦木板",    PT_PLANK,  A_WHITE)  \
    X(B_BIRCH_LEAF,  "birch_leaves",      L"白桦树叶",    PT_SHELF,  A_GREEN)  \
    X(B_JUNGLE_LOG,  "jungle_log",        L"丛林原木",    PT_LOG,    A_DYEL)   \
    X(B_JUNGLE_PLANK,"jungle_planks",     L"丛林木板",    PT_PLANK,  A_YEL)    \
    X(B_JUNGLE_LEAF, "jungle_leaves",     L"丛林树叶",    PT_SHELF,  A_GREEN)  \
    X(B_ACACIA_LOG,  "acacia_log",        L"金合欢原木",  PT_LOG,    A_DRED)   \
    X(B_ACACIA_PLANK,"acacia_planks",     L"金合欢木板",  PT_PLANK,  A_DRED)   \
    X(B_ACACIA_LEAF, "acacia_leaves",     L"金合欢树叶",  PT_SHELF,  A_GREEN)  \
    X(B_DARK_LOG,    "dark_oak_log",      L"深色橡木原木",PT_LOG,    A_DYEL)   \
    X(B_DARK_PLANK,  "dark_oak_planks",   L"深色橡木木板",PT_PLANK,  A_DYEL)   \
    X(B_DARK_LEAF,   "dark_oak_leaves",   L"深色橡树树叶",PT_SHELF,  A_DGREEN) \
    X(B_SBRICK,      "stone_bricks",      L"石砖",        PT_BRICK,  A_GRAY)   \
    X(B_MOSSBRICK,   "mossy_stone_bricks",L"苔石砖",      PT_BRICK,  A_DGREEN) \
    X(B_CRACKBRICK,  "cracked_stone_bricks",L"裂纹石砖",  PT_BRICK,  A_DARK)   \
    X(B_CHISELBRICK, "chiseled_stone_bricks",L"錾制石砖", PT_BRICK,  A_WHITE)  \
    X(B_SANDSTONE,   "sandstone",         L"砂岩",        PT_SAND,   A_YEL)    \
    X(B_CSANDSTONE,  "chiseled_sandstone",L"錾制砂岩",    PT_BRICK,  A_YEL)    \
    X(B_SSANDSTONE,  "smooth_sandstone",  L"平滑砂岩",    PT_SOLID,  A_YEL)    \
    X(B_RSANDSTONE,  "red_sandstone",     L"红砂岩",      PT_SAND,   A_DRED)   \
    X(B_CRSAND,      "chiseled_red_sandstone",L"錾制红砂岩",PT_BRICK,A_DRED)   \
    X(B_SRSAND,      "smooth_red_sandstone",L"平滑红砂岩",PT_SOLID,  A_DRED)   \
    X(B_BRICKS,      "brick_block",       L"砖块",        PT_BRICK,  A_DRED)   \
    X(B_NETHERBRICK, "nether_brick",      L"下界砖",      PT_BRICK,  A_DARK)   \
    X(B_QUARTZ,      "quartz_block",      L"石英块",      PT_QUARTZ, A_WHITE)  \
    X(B_CQUARTZ,     "chiseled_quartz_block",L"錾制石英块",PT_BRICK, A_WHITE)  \
    X(B_QPILLAR,     "quartz_pillar",     L"石英柱",      PT_LOG,    A_WHITE)  \
    X(B_PURPUR,      "purpur_block",      L"紫珀块",      PT_QUARTZ, A_MAG)    \
    X(B_PURPURP,     "purpur_pillar",     L"紫珀柱",      PT_LOG,    A_MAG)    \
    X(B_ENDSTONE,    "end_stone",         L"末地石",      PT_SPECK,  A_YEL)    \
    X(B_ENDBRICK,    "end_stone_bricks",  L"末地石砖",    PT_BRICK,  A_YEL)    \
    X(B_NETHERRACK,  "netherrack",        L"下界岩",      PT_SPECK,  A_DRED)   \
    X(B_SOULSAND,    "soul_sand",         L"灵魂沙",      PT_SOUL,   A_DYEL)   \
    X(B_GLOWSTONE,   "glowstone",         L"荧石",        PT_LAMP,   A_YEL)    \
    X(B_MAGMA,       "magma",             L"岩浆块",      PT_ORE,    A_RED)    \
    X(B_PRISMARINE,  "prismarine",        L"海磷石",      PT_COBBLE, A_GREEN)  \
    X(B_PRIBRICK,    "prismarine_bricks", L"海磷石砖",    PT_BRICK,  A_CYAN)   \
    X(B_DPRISMARINE, "dark_prismarine",   L"暗海磷石",    PT_BRICK,  A_DGREEN) \
    X(B_SEALANTERN,  "sea_lantern",       L"海晶灯",      PT_LAMP,   A_CYAN)   \
    X(B_IRONBLOCK,   "iron_block",        L"铁块",        PT_SOLID,  A_GRAY)   \
    X(B_GOLDBLOCK,   "gold_block",        L"金块",        PT_SOLID,  A_YEL)    \
    X(B_DIAMONDBLOCK,"diamond_block",     L"钻石块",      PT_SOLID,  A_CYAN)   \
    X(B_EMERALDBLOCK,"emerald_block",     L"绿宝石块",    PT_SOLID,  A_GREEN)  \
    X(B_LAPISBLOCK,  "lapis_block",       L"青金石块",    PT_SOLID,  A_DBLUE)  \
    X(B_REDBLOCK,    "redstone_block",    L"红石块",      PT_SOLID,  A_RED)    \
    X(B_COALBLOCK,   "coal_block",        L"煤炭块",      PT_SOLID,  A_DARK)   \
    X(B_SPONGE,      "sponge",            L"海绵",        PT_WOOL,   A_YEL)    \
    X(B_WETSPONGE,   "wet_sponge",        L"湿海绵",      PT_WOOL,   A_DYEL)   \
    X(B_GLASS,       "glass",             L"玻璃",        PT_GLASS,  A_CYAN)   \
    X(B_ICE,         "ice",               L"冰",          PT_ICE,    A_CYAN)   \
    X(B_PACKEDICE,   "packed_ice",        L"浮冰",        PT_ICE,    A_WHITE)  \
    X(B_SNOW,        "snow",              L"雪块",        PT_SOLID,  A_WHITE)  \
    X(B_MYCELIUM,    "mycelium",          L"菌丝体",      PT_MYCEL,  A_DMAG)   \
    X(B_FARM,        "farmland",          L"耕地",        PT_FARMLAND,A_DYEL)  \
    X(B_PATH,        "grass_path",        L"土径",        PT_PATH,   A_DYEL)   \
    X(B_TNT,         "tnt",               L"TNT",         PT_TNT,    A_RED)    \
    X(B_BOOKSHELF,   "bookshelf",         L"书架",        PT_SHELF,  A_YEL)    \
    X(B_BENCH,       "crafting_table",    L"工作台",      PT_BRICK,  A_YEL)    \
    X(B_FURNACE,     "furnace",           L"熔炉",        PT_COBBLE, A_GRAY)   \
    X(B_MELON,       "melon_block",       L"西瓜",        PT_MELON,  A_GREEN)  \
    X(B_PUMPKIN,     "pumpkin",           L"南瓜",        PT_PUMPKIN,A_YEL)    \
    X(B_JACKO,       "lit_pumpkin",       L"南瓜灯",      PT_PUMPKIN,A_YEL)    \
    X(B_HAY,         "hay_block",         L"干草块",      PT_HAY,    A_DYEL)   \
    X(B_BONEBLOCK,   "bone_block",        L"骨块",        PT_BONE,   A_WHITE)  \
    X(B_SLIME,       "slime",             L"黏液块",      PT_SLIME,  A_GREEN)  \
    X(B_WEB,         "web",               L"蜘蛛网",      PT_WEB,    A_GRAY)   \
    X(B_REDMUSH,     "red_mushroom_block",L"红色蘑菇方块",PT_SHROOM, A_RED)    \
    X(B_BROWNMUSH,   "brown_mushroom_block",L"棕色蘑菇方块",PT_SHROOM,A_DYEL)  \
    X(B_WARTBLOCK,   "nether_wart_block", L"下界疣块",    PT_WOOL,   A_DRED)   \
    X(B_OBSIDIAN,    "obsidian",          L"黑曜石",      PT_QUARTZ, A_DARK)   \
    X(B_IRONBARS,    "iron_bars",         L"铁栏杆",      PT_WEB,    A_GRAY)   \
    X(B_REDLAMP,     "lit_redstone_lamp", L"红石灯",      PT_LAMP,   A_RED)    \
    X(B_JUKEBOX,     "jukebox",           L"唱片机",      PT_PLANK,  A_DYEL)   \
    X(B_NOTEBLOCK,   "noteblock",         L"音符盒",      PT_PLANK,  A_DYEL)   \
    X(B_DISPENSER,   "dispenser",         L"发射器",      PT_COBBLE, A_GRAY)   \
    X(B_DROPPER,     "dropper",           L"投掷器",      PT_COBBLE, A_GRAY)   \
    X(B_HOPPER,      "hopper",            L"漏斗",        PT_COBBLE, A_DARK)   \
    X(B_OBSERVER,    "observer",          L"侦测器",      PT_COBBLE, A_GRAY)   \
    X(B_LADDER,      "ladder",            L"梯子",        PT_WEB,    A_DYEL)   \
    X(B_GLAZEDBASE,  "glazed_terracotta", L"带釉陶瓦",    PT_GLZ,    A_WHITE)  \
    X(B_WOOL_W,      "wool",              L"白色羊毛",    PT_WOOL,   A_WHITE)  \
    X(B_WOOL_O,      "orange_wool",       L"橙色羊毛",    PT_WOOL,   A_DYEL)   \
    X(B_WOOL_M,      "magenta_wool",      L"品红色羊毛",  PT_WOOL,   A_MAG)    \
    X(B_WOOL_LB,     "light_blue_wool",   L"淡蓝色羊毛",  PT_WOOL,   A_CYAN)   \
    X(B_WOOL_Y,      "yellow_wool",       L"黄色羊毛",    PT_WOOL,   A_YEL)    \
    X(B_WOOL_L,      "lime_wool",         L"黄绿色羊毛",  PT_WOOL,   A_GREEN)  \
    X(B_WOOL_P,      "pink_wool",         L"粉红色羊毛",  PT_WOOL,   A_MAG)    \
    X(B_WOOL_G,      "gray_wool",         L"灰色羊毛",    PT_WOOL,   A_DARK)   \
    X(B_WOOL_LG,     "light_gray_wool",   L"淡灰色羊毛",  PT_WOOL,   A_GRAY)   \
    X(B_WOOL_C,      "cyan_wool",         L"青色羊毛",    PT_WOOL,   A_CYAN)   \
    X(B_WOOL_PP,     "purple_wool",       L"紫色羊毛",    PT_WOOL,   A_MAG)    \
    X(B_WOOL_B,      "blue_wool",         L"蓝色羊毛",    PT_WOOL,   A_DBLUE)  \
    X(B_WOOL_BR,     "brown_wool",        L"棕色羊毛",    PT_WOOL,   A_DYEL)   \
    X(B_WOOL_GR,     "green_wool",        L"绿色羊毛",    PT_WOOL,   A_DGREEN) \
    X(B_WOOL_R,      "red_wool",          L"红色羊毛",    PT_WOOL,   A_RED)    \
    X(B_WOOL_BK,     "black_wool",        L"黑色羊毛",    PT_WOOL,   A_DARK)   \
    X(B_TERRA,       "hardened_clay",     L"陶瓦",        PT_SAND,   A_DRED)   \
    X(B_TERRA_W,     "white_terracotta",  L"白色陶瓦",    PT_SAND,   A_WHITE)  \
    X(B_TERRA_O,     "orange_terracotta", L"橙色陶瓦",    PT_SAND,   A_DYEL)   \
    X(B_TERRA_M,     "magenta_terracotta",L"品红色陶瓦",  PT_SAND,   A_MAG)    \
    X(B_TERRA_LB,    "light_blue_terracotta",L"淡蓝色陶瓦",PT_SAND,  A_CYAN)   \
    X(B_TERRA_Y,     "yellow_terracotta", L"黄色陶瓦",    PT_SAND,   A_YEL)    \
    X(B_TERRA_L,     "lime_terracotta",   L"黄绿色陶瓦",  PT_SAND,   A_GREEN)  \
    X(B_TERRA_P,     "pink_terracotta",   L"粉红色陶瓦",  PT_SAND,   A_MAG)    \
    X(B_TERRA_G,     "gray_terracotta",   L"灰色陶瓦",    PT_SAND,   A_DARK)   \
    X(B_TERRA_LG,    "light_gray_terracotta",L"淡灰色陶瓦",PT_SAND,  A_GRAY)   \
    X(B_TERRA_C,     "cyan_terracotta",   L"青色陶瓦",    PT_SAND,   A_CYAN)   \
    X(B_TERRA_PP,    "purple_terracotta", L"紫色陶瓦",    PT_SAND,   A_MAG)    \
    X(B_TERRA_B,     "blue_terracotta",   L"蓝色陶瓦",    PT_SAND,   A_DBLUE)  \
    X(B_TERRA_BR,    "brown_terracotta",  L"棕色陶瓦",    PT_SAND,   A_DYEL)   \
    X(B_TERRA_GR,    "green_terracotta",  L"绿色陶瓦",    PT_SAND,   A_DGREEN) \
    X(B_TERRA_R,     "red_terracotta",    L"红色陶瓦",    PT_SAND,   A_RED)    \
    X(B_TERRA_BK,    "black_terracotta",  L"黑色陶瓦",    PT_SAND,   A_DARK)   \
    X(B_GLZ_W,       "white_glazed_terracotta",L"白色带釉陶瓦",PT_GLZ,A_WHITE) \
    X(B_GLZ_O,       "orange_glazed_terracotta",L"橙色带釉陶瓦",PT_GLZ,A_DYEL) \
    X(B_GLZ_M,       "magenta_glazed_terracotta",L"品红色带釉陶瓦",PT_GLZ,A_MAG) \
    X(B_GLZ_LB,      "light_blue_glazed_terracotta",L"淡蓝色带釉陶瓦",PT_GLZ,A_CYAN) \
    X(B_GLZ_Y,       "yellow_glazed_terracotta",L"黄色带釉陶瓦",PT_GLZ,A_YEL)  \
    X(B_GLZ_L,       "lime_glazed_terracotta",L"黄绿色带釉陶瓦",PT_GLZ,A_GREEN)\
    X(B_GLZ_P,       "pink_glazed_terracotta",L"粉红色带釉陶瓦",PT_GLZ,A_MAG)  \
    X(B_GLZ_G,       "gray_glazed_terracotta",L"灰色带釉陶瓦",PT_GLZ,A_DARK)   \
    X(B_GLZ_LG,      "light_gray_glazed_terracotta",L"淡灰色带釉陶瓦",PT_GLZ,A_GRAY) \
    X(B_GLZ_C,       "cyan_glazed_terracotta",L"青色带釉陶瓦",PT_GLZ,A_CYAN)   \
    X(B_GLZ_PP,      "purple_glazed_terracotta",L"紫色带釉陶瓦",PT_GLZ,A_MAG)  \
    X(B_GLZ_B,       "blue_glazed_terracotta",L"蓝色带釉陶瓦",PT_GLZ,A_DBLUE)  \
    X(B_GLZ_BR,      "brown_glazed_terracotta",L"棕色带釉陶瓦",PT_GLZ,A_DYEL)  \
    X(B_GLZ_GR,      "green_glazed_terracotta",L"绿色带釉陶瓦",PT_GLZ,A_DGREEN)\
    X(B_GLZ_R,       "red_glazed_terracotta",L"红色带釉陶瓦",PT_GLZ,A_RED)     \
    X(B_GLZ_BK,      "black_glazed_terracotta",L"黑色带釉陶瓦",PT_GLZ,A_DARK)  \
    X(B_CON_W,       "concrete",          L"白色混凝土",  PT_SOLID,  A_WHITE)  \
    X(B_CON_O,       "orange_concrete",   L"橙色混凝土",  PT_SOLID,  A_DYEL)   \
    X(B_CON_M,       "magenta_concrete",  L"品红色混凝土",PT_SOLID,  A_MAG)    \
    X(B_CON_LB,      "light_blue_concrete",L"淡蓝色混凝土",PT_SOLID, A_CYAN)   \
    X(B_CON_Y,       "yellow_concrete",   L"黄色混凝土",  PT_SOLID,  A_YEL)    \
    X(B_CON_L,       "lime_concrete",     L"黄绿色混凝土",PT_SOLID,  A_GREEN)  \
    X(B_CON_P,       "pink_concrete",     L"粉红色混凝土",PT_SOLID,  A_MAG)    \
    X(B_CON_G,       "gray_concrete",     L"灰色混凝土",  PT_SOLID,  A_DARK)   \
    X(B_CON_LG,      "light_gray_concrete",L"淡灰色混凝土",PT_SOLID, A_GRAY)   \
    X(B_CON_C,       "cyan_concrete",     L"青色混凝土",  PT_SOLID,  A_CYAN)   \
    X(B_CON_PP,      "purple_concrete",   L"紫色混凝土",  PT_SOLID,  A_MAG)    \
    X(B_CON_B,       "blue_concrete",     L"蓝色混凝土",  PT_SOLID,  A_DBLUE)  \
    X(B_CON_BR,      "brown_concrete",    L"棕色混凝土",  PT_SOLID,  A_DYEL)   \
    X(B_CON_GR,      "green_concrete",    L"绿色混凝土",  PT_SOLID,  A_DGREEN) \
    X(B_CON_R,       "red_concrete",      L"红色混凝土",  PT_SOLID,  A_RED)    \
    X(B_CON_BK,      "black_concrete",    L"黑色混凝土",  PT_SOLID,  A_DARK)   \
    X(B_POW_W,       "concrete_powder",   L"白色混凝土粉末",PT_SAND, A_WHITE)  \
    X(B_POW_O,       "orange_concrete_powder",L"橙色混凝土粉末",PT_SAND,A_DYEL)\
    X(B_POW_M,       "magenta_concrete_powder",L"品红色混凝土粉末",PT_SAND,A_MAG) \
    X(B_POW_LB,      "light_blue_concrete_powder",L"淡蓝色混凝土粉末",PT_SAND,A_CYAN) \
    X(B_POW_Y,       "yellow_concrete_powder",L"黄色混凝土粉末",PT_SAND,A_YEL) \
    X(B_POW_L,       "lime_concrete_powder",L"黄绿色混凝土粉末",PT_SAND,A_GREEN) \
    X(B_POW_P,       "pink_concrete_powder",L"粉红色混凝土粉末",PT_SAND,A_MAG) \
    X(B_POW_G,       "gray_concrete_powder",L"灰色混凝土粉末",PT_SAND,A_DARK)  \
    X(B_POW_LG,      "light_gray_concrete_powder",L"淡灰色混凝土粉末",PT_SAND,A_GRAY) \
    X(B_POW_C,       "cyan_concrete_powder",L"青色混凝土粉末",PT_SAND,A_CYAN)  \
    X(B_POW_PP,      "purple_concrete_powder",L"紫色混凝土粉末",PT_SAND,A_MAG) \
    X(B_POW_B,       "blue_concrete_powder",L"蓝色混凝土粉末",PT_SAND,A_DBLUE) \
    X(B_POW_BR,      "brown_concrete_powder",L"棕色混凝土粉末",PT_SAND,A_DYEL)\
    X(B_POW_GR,      "green_concrete_powder",L"绿色混凝土粉末",PT_SAND,A_DGREEN) \
    X(B_POW_R,       "red_concrete_powder",L"红色混凝土粉末",PT_SAND,A_RED)    \
    X(B_POW_BK,      "black_concrete_powder",L"黑色混凝土粉末",PT_SAND,A_DARK) \
    X(B_GLASS_W,     "white_stained_glass",L"白色染色玻璃",PT_GLASS,A_WHITE)   \
    X(B_GLASS_O,     "orange_stained_glass",L"橙色染色玻璃",PT_GLASS,A_DYEL)   \
    X(B_GLASS_M,     "magenta_stained_glass",L"品红色染色玻璃",PT_GLASS,A_MAG) \
    X(B_GLASS_LB,    "light_blue_stained_glass",L"淡蓝色染色玻璃",PT_GLASS,A_CYAN) \
    X(B_GLASS_Y,     "yellow_stained_glass",L"黄色染色玻璃",PT_GLASS,A_YEL)    \
    X(B_GLASS_L,     "lime_stained_glass",L"黄绿色染色玻璃",PT_GLASS,A_GREEN)  \
    X(B_GLASS_P,     "pink_stained_glass",L"粉红色染色玻璃",PT_GLASS,A_MAG)    \
    X(B_GLASS_G,     "gray_stained_glass",L"灰色染色玻璃",PT_GLASS,A_DARK)     \
    X(B_GLASS_LG,    "light_gray_stained_glass",L"淡灰色染色玻璃",PT_GLASS,A_GRAY) \
    X(B_GLASS_C,     "cyan_stained_glass",L"青色染色玻璃",PT_GLASS,A_CYAN)     \
    X(B_GLASS_PP,    "purple_stained_glass",L"紫色染色玻璃",PT_GLASS,A_MAG)    \
    X(B_GLASS_B,     "blue_stained_glass",L"蓝色染色玻璃",PT_GLASS,A_DBLUE)    \
    X(B_GLASS_BR,    "brown_stained_glass",L"棕色染色玻璃",PT_GLASS,A_DYEL)    \
    X(B_GLASS_GR,    "green_stained_glass",L"绿色染色玻璃",PT_GLASS,A_DGREEN)  \
    X(B_GLASS_R,     "red_stained_glass", L"红色染色玻璃",PT_GLASS, A_RED)     \
    X(B_GLASS_BK,    "black_stained_glass",L"黑色染色玻璃",PT_GLASS,A_DARK)    \
    X(B_CHEST,       "chest",            L"箱子",        PT_COBBLE, A_DYEL)   \
    X(B_TRAPCHEST,   "trapped_chest",    L"陷阱箱",      PT_COBBLE, A_RED)    \
    X(B_ENDERCHEST,  "ender_chest",      L"末影箱",      PT_COBBLE, A_MAG)    \
    X(B_SPAWNER,     "mob_spawner",      L"刷怪笼",      PT_WEB,    A_DARK)   \
    X(B_PISTON,      "piston",           L"活塞",        PT_COBBLE, A_DYEL)   \
    X(B_STPISTON,    "sticky_piston",    L"黏性活塞",    PT_COBBLE, A_GREEN)  \
    X(B_CMDBLOCK,    "command_block",    L"命令方块",    PT_BRICK,  A_DRED)   \
    X(B_BEACON,      "beacon",           L"信标",        PT_LAMP,   A_CYAN)   \
    X(B_ENCHANT,     "enchanting_table", L"附魔台",      PT_SHELF,  A_DRED)   \
    X(B_MUSHSTEM,    "mushroom_stem",    L"蘑菇柄",      PT_SHROOM, A_DYEL)   \
    X(B_ENDFRAME,    "end_portal_frame", L"末地传送门框架",PT_BRICK,A_GREEN)  \
    X(B_SHULKER_W,   "shulker_box",      L"白色潜影盒",  PT_BRICK,A_WHITE) \
    X(B_SHULKER_O,   "orange_shulker_box",L"橙色潜影盒", PT_BRICK,A_DYEL)  \
    X(B_SHULKER_M,   "magenta_shulker_box",L"品红色潜影盒",PT_BRICK,A_MAG) \
    X(B_SHULKER_LB,  "light_blue_shulker_box",L"淡蓝色潜影盒",PT_BRICK,A_CYAN) \
    X(B_SHULKER_Y,   "yellow_shulker_box",L"黄色潜影盒", PT_BRICK,A_YEL)  \
    X(B_SHULKER_L,   "lime_shulker_box", L"黄绿色潜影盒",PT_BRICK,A_GREEN)\
    X(B_SHULKER_P,   "pink_shulker_box", L"粉红色潜影盒",PT_BRICK,A_MAG)  \
    X(B_SHULKER_G,   "gray_shulker_box", L"灰色潜影盒",  PT_BRICK,A_DARK)  \
    X(B_SHULKER_LG,  "light_gray_shulker_box",L"淡灰色潜影盒",PT_BRICK,A_GRAY) \
    X(B_SHULKER_C,   "cyan_shulker_box", L"青色潜影盒",  PT_BRICK,A_CYAN)  \
    X(B_SHULKER_PP,  "purple_shulker_box",L"紫色潜影盒", PT_BRICK,A_MAG)  \
    X(B_SHULKER_B,   "blue_shulker_box", L"蓝色潜影盒",  PT_BRICK,A_DBLUE) \
    X(B_SHULKER_BR,  "brown_shulker_box",L"棕色潜影盒",  PT_BRICK,A_DYEL) \
    X(B_LAVA,        "lava",             L"岩浆",        PT_SOLID, A_RED)   \
    X(B_PORTAL,      "portal",           L"下界传送门",  PT_GLZ,   A_MAG)   \
    X(B_ENDPORTAL,   "end_portal",       L"末地传送门",  PT_LAMP,  A_DMAG) \
    X(B_FIRE,        "fire",             L"火",          PT_LAMP,  A_RED)   \
    X(B_BED,         "bed",              L"床",          PT_WOOL,   A_RED)   \
    X(B_QRTZORE,     "quartz_ore",       L"下界石英矿石", PT_ORE,    A_WHITE)   \
    X(B_ENDROD,      "end_rod",          L"末地烛",      PT_LAMP,   A_WHITE)   \
    X(B_DRGEGG,      "dragon_egg",       L"龙蛋",        PT_ORE,    A_DMAG)
enum {
    B_AIR = 0,
#define X(e, en, cn, pat, col) e,
    BLOCK_LIST
#undef X
    B_COUNT
};
struct BlockDef { const char* en; const wchar_t* cn; int pat; WORD color; };
static const BlockDef BLOCKS[] = {
#define X(e, en, cn, pat, col) { en, cn, pat, col },
    BLOCK_LIST
#undef X
};
static const int N_BLOCKS = B_COUNT - 1;
// 快捷访问（id 1..N_BLOCKS）
static const BlockDef& def(unsigned char b) { return BLOCKS[b - 1]; }
static const wchar_t* BNAME_CN(unsigned char b) { return b ? BLOCKS[b - 1].cn : L"空气"; }
static const char* BNAME_EN(unsigned char b) { return b ? BLOCKS[b - 1].en : "air"; }

static const int CH = 16, WH = 48, WATER_LEVEL = 8;
static unsigned g_seed = 1;

struct Chunk { unsigned char b[WH][CH][CH]; };
static unordered_map<long long, Chunk*> g_chunks;
// —— 维度：0 主世界 1 下界 2 末地 ——
static int g_dim = 0;
struct DimPos { float x, y, z, yaw, pitch; bool set; };
static DimPos g_dimPos[3];
// 区块键：dim 2位(0-1) | cy 32位(2-33) | cx 30位偏移(34-63)，跨维度共存一表
static long long makeChunkKey(int dim, int cx, int cy) {
    return (((long long)((cx + 0x20000000) & 0x3FFFFFFF)) << 34)
        | (((long long)(unsigned int)cy) << 2) | (long long)(dim & 3);
}
static long long chunkKey(int cx, int cy) { return makeChunkKey(g_dim, cx, cy); }
static void decodeChunkKey(long long k, int& dim, int& cx, int& cy) {
    dim = (int)(k & 3);
    cx = (int)(((unsigned long long)k >> 34) & 0x3FFFFFFF) - 0x20000000;
    cy = (int)((unsigned long long)k >> 2) & 0xFFFFFFFFu;
}

struct EditRec { int x, y, z; unsigned char b; };
static unordered_map<long long, vector<EditRec>> g_edits;

// --------------------- 流动水覆盖层（1.12.2 官方流体模型） ---------------------
// 官方规则（minecraft.wiki / Java 1.12.2，13 重写前经典流体）：
//   · 水源 = level 0（满）；流动水 = level 1~7（7 为最浅边缘）
//   · 下落水柱 = level 8（满高）；水优先向下无限流
//   · 平地上自水源水平扩散 7 格；落水着地后自落点再扩散 7 格
//   · 水不可挖掘/采集——只能放方块占据流路（堵住使上游回流消失），
//     或用指令（/setblock /fill /give 后放置）放置、清除水源
// 实现约定：区块数据与 edits 中的 B_WATER 一律视为"水源"（海洋生成水即
// 无限水源）；流动水只存于 g_flowLevel 覆盖层、不写入区块——每次 tick 用
// BFS 自全部水源重算，不可达的流动水自动消失（= 被方块堵住/水源被清除）。
static unordered_map<long long, int> g_flowLevel;   // pos -> level(1..7流动 8下落)
static bool g_flowValid = false;
static int g_flowMin[3], g_flowMax[3];              // 覆盖层包围盒(getBlock 快速剔除)
static bool g_waterDirty = true;
static DWORD g_lastSpawnerT = 0;    // 刷怪笼节拍
static bool pendingSpawners = false;
struct SpnS { int x, y, z; };
static vector<SpnS> g_spawners;     // 区域内刷怪笼(tickWater 扫描填充)
// 流体格值：低 4 位 = level(水源0/流动1..7/下落8)，位4 = 流体(0水 1岩浆)
// 岩浆(官方)：源 level 0；流动 1~3(平地扩散 3 格)；下落 8。
static long long flowKey(int x, int y, int z) {     // dim2|z6|y26|x26, |x|,|y|<33M
    return (((long long)((x + 0x2000000) & 0x3FFFFFF)) << 34)
        | (((long long)((y + 0x2000000) & 0x3FFFFFF)) << 8)
        | (((long long)(z & 0x3F)) << 2) | (long long)(g_dim & 3);
}
static void decodeFlowKey(long long k, int& x, int& y, int& z) {
    x = (int)(((unsigned long long)k >> 34) & 0x3FFFFFF) - 0x2000000;
    y = (int)(((unsigned long long)k >> 8) & 0x3FFFFFF) - 0x2000000;
    z = (int)((k >> 2) & 0x3F);
}
static bool flowInBox(int x, int y, int z) {
    return g_flowValid
        && x >= g_flowMin[0] && x <= g_flowMax[0]
        && y >= g_flowMin[1] && y <= g_flowMax[1]
        && z >= g_flowMin[2] && z <= g_flowMax[2];
}
static int flowLevelAt(int x, int y, int z) {       // 水位深(仅水格调用):0=源 1~7流 8落
    if (!flowInBox(x, y, z)) return 0;
    auto it = g_flowLevel.find(flowKey(x, y, z));
    return (it == g_flowLevel.end()) ? 0 : (it->second & 15);
}

// ------------------------- 种子噪声 ----------------------------------
static unsigned hashW(int x, int y, int z) {
    unsigned h = g_seed;
    h = h * 668265263u + (unsigned)x * 374761393u;
    h = h * 2246822519u + (unsigned)y * 3266489917u;
    h = h * 668265263u + (unsigned)z * 374761393u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
    return h;
}
static float vnoise(float x, float y) {
    int xi = (int)floorf(x), yi = (int)floorf(y);
    float xf = x - xi, yf = y - yi;
    xf = xf * xf * (3 - 2 * xf); yf = yf * yf * (3 - 2 * yf);
    float a = (hashW(xi, yi, 77) & 1023) / 1023.0f, b = (hashW(xi + 1, yi, 77) & 1023) / 1023.0f;
    float c = (hashW(xi, yi + 1, 77) & 1023) / 1023.0f, d = (hashW(xi + 1, yi + 1, 77) & 1023) / 1023.0f;
    return (a + (b - a) * xf) * (1 - yf) + (c + (d - c) * xf) * yf;
}
static int terrainHeight(int x, int y) {
    float h = 6 + vnoise(x * 0.045f, y * 0.045f) * 9
        + vnoise(x * 0.15f, y * 0.15f) * 3
        + vnoise(x * 0.012f, y * 0.012f) * 4;
    return (int)h;
}
// 地区噪声：决定树种 / 红沙区 / 石头变种
static int biomeNoise(int x, int y) { return (int)(vnoise(x * 0.03f, y * 0.03f) * 8); }
static bool treeAt(int x, int y) {
    if (hashW(x * 7, y * 11, 555) % 100 != 42) return false;
    int h = terrainHeight(x, y);
    return h > WATER_LEVEL + 1 && h < WH - 10;
}
static void treeTypes(int biome, unsigned char& log, unsigned char& leaf) {
    switch (biome % 6) {
    case 0: log = B_OAK_LOG;     leaf = B_OAK_LEAF; break;
    case 1: log = B_SPRUCE_LOG;  leaf = B_SPRUCE_LEAF; break;
    case 2: log = B_BIRCH_LOG;   leaf = B_BIRCH_LEAF; break;
    case 3: log = B_JUNGLE_LOG;  leaf = B_JUNGLE_LEAF; break;
    case 4: log = B_ACACIA_LOG;  leaf = B_ACACIA_LEAF; break;
    default: log = B_DARK_LOG;   leaf = B_DARK_LEAF; break;
    }
}

static void setBlockInChunk(Chunk* c, int cx, int cy, int wx, int wy, int wz, unsigned char b, bool onlyAir = false);
static Chunk* applyEditsToChunk(Chunk* c, int cx, int cy) {
    auto it = g_edits.find(chunkKey(cx, cy));
    if (it != g_edits.end())
        for (auto& e : it->second)
            setBlockInChunk(c, cx, cy, e.x, e.y, e.z, e.b);
    return c;
}
// —— 下界：洞穴岩层 + 岩浆海(低洼) + 灵魂沙/岩浆块地表 + 顶部荧石 ——
static int netherFloorH(int x, int y) {
    return (int)(4 + vnoise(x * 0.05f, y * 0.05f) * 11 + vnoise(x * 0.15f, y * 0.15f) * 4);
}
static Chunk* genChunkNether(int cx, int cy) {
    Chunk* c = new Chunk();
    memset(c, 0, sizeof(Chunk));
    for (int ly = 0; ly < CH; ly++)
        for (int lx = 0; lx < CH; lx++) {
            int wx = cx * CH + lx, wy = cy * CH + ly;
            int h = netherFloorH(wx, wy);
            int ceil = 38 - (int)(vnoise(wx * 0.06f, wy * 0.06f) * 7);   // 31..38 顶部
            int surf = (int)(vnoise(wx * 0.09f, wy * 0.09f) * 8);        // 地表材质
            for (int z = 0; z < WH; z++) {
                unsigned char b = B_AIR;
                if (z == 0 || z == WH - 1) b = B_BEDROCK;                // 底/顶基岩
                else if (z <= h) {
                    b = B_NETHERRACK;
                    if (z == h) {                                        // 地表:灵魂沙/岩浆块
                        if (surf == 7) b = B_SOULSAND;
                        else if (surf == 0 && h < 12) b = B_MAGMA;
                    }
                }
                else if (z <= 11) b = B_LAVA;                          // 岩浆海(低洼)
                else if (z >= ceil) b = B_NETHERRACK;                    // 顶部岩层
                c->b[z][ly][lx] = b;
            }
            if (hashW(wx, wy, 991) % 173 == 0) {                         // 顶部垂荧石
                c->b[ceil - 1][ly][lx] = B_GLOWSTONE;
                if (hashW(wx, wy, 992) % 3 == 0) c->b[ceil - 2][ly][lx] = B_GLOWSTONE;
            }
            if (hashW(wx, wy, 993) % 97 == 0 && h > 12)                  // 地面石英堆
                c->b[h + 1][ly][lx] = B_QUARTZ;
            if (hashW(wx, wy, 994) % 61 == 0)                            // 岩层内石英矿
                c->b[min(h, 3 + (int)(hashW(wx, wy, 995) % 8))][ly][lx] = B_QRTZORE;
        }
    return applyEditsToChunk(c, cx, cy);
}
// —— 末地：虚空中的末地石主岛 + 黑曜石柱 + 中央返回门 + 外侧黑曜石平台 ——
static Chunk* genChunkEnd(int cx, int cy) {
    Chunk* c = new Chunk();
    memset(c, 0, sizeof(Chunk));
    static const float PILLAR[6][2] = { {25,0},{12.5f,21.7f},{-12.5f,21.7f},{-25,0},{-12.5f,-21.7f},{12.5f,21.7f} };
    for (int ly = 0; ly < CH; ly++)
        for (int lx = 0; lx < CH; lx++) {
            int wx = cx * CH + lx, wy = cy * CH + ly;
            float r = sqrtf((float)(wx * wx + wy * wy));
            float edge = 43 + vnoise(wx * 0.05f, wy * 0.05f) * 5;        // 岛缘
            int top = 20 + (int)(vnoise(wx * 0.08f, wy * 0.08f) * 3);
            if (r < edge)
                for (int z = 12; z <= top; z++) c->b[z][ly][lx] = B_ENDSTONE;
            for (int k = 0; k < 6; k++) {                                // 黑曜石柱
                float dx = wx - PILLAR[k][0], dy = wy - PILLAR[k][1];
                if (dx * dx + dy * dy < 2.3f) {
                    int pTop = 26 + (k % 3) * 3;
                    for (int z = top; z <= pTop; z++) c->b[z][ly][lx] = B_OBSIDIAN;
                    if (wx == (int)PILLAR[k][0] && wy == (int)PILLAR[k][1]) {
                        c->b[pTop + 1][ly][lx] = B_PURPUR;               // 紫珀柱顶(末地城风)
                        c->b[pTop + 2][ly][lx] = B_ENDROD;               // 末地烛
                    }
                }
            }
            if (wx >= -3 && wx <= 3 && wy >= -3 && wy <= 3) {           // 中央基岩台
                for (int z = 18; z <= 20; z++) c->b[z][ly][lx] = B_BEDROCK;
            }
            if (abs(wx) <= 1 && abs(wy) <= 1) c->b[21][ly][lx] = B_ENDPORTAL;   // 返回门
            if (wx >= 55 && wx <= 59 && wy >= -2 && wy <= 2) {          // 入口平台
                c->b[24][ly][lx] = B_OBSIDIAN;
            }
        }
    return applyEditsToChunk(c, cx, cy);
}
static Chunk* genChunk(int cx, int cy) {
    if (g_dim == 1) return genChunkNether(cx, cy);
    if (g_dim == 2) return genChunkEnd(cx, cy);
    Chunk* c = new Chunk();
    memset(c, 0, sizeof(Chunk));
    for (int ly = 0; ly < CH; ly++)
        for (int lx = 0; lx < CH; lx++) {
            int wx = cx * CH + lx, wy = cy * CH + ly;
            int h = terrainHeight(wx, wy);
            int biome = biomeNoise(wx, wy);
            for (int z = 0; z <= h; z++) {
                unsigned char b;
                if (z == 0) b = B_BEDROCK;
                else if (z > h - 4) b = B_DIRT;
                else {
                    b = B_STONE;                        // 石头变种成层
                    int v = (int)(vnoise(wx * 0.08f, wy * 0.08f) * 12);
                    if (v == 1) b = B_GRANITE;
                    else if (v == 2) b = B_DIORITE;
                    else if (v == 3) b = B_ANDESITE;
                    unsigned r = hashW(wx, wy, z * 13);  // 矿脉
                    if (r % 89 == 0) b = B_COAL_ORE;
                    else if (r % 211 == 0) b = B_IRON_ORE;
                    else if (r % 401 == 0) b = B_GOLD_ORE;
                    else if (r % 701 == 0) b = B_GLOWSTONE;
                    else if (r % 907 == 0 && z < 9) b = B_DIAMOND_ORE;
                    else if (r % 617 == 0 && z < 7) b = B_EMERALD_ORE;
                    else if (r % 523 == 0) b = B_LAPIS_ORE;
                    else if (r % 397 == 0) b = B_GRAVEL;
                    else if (r % 503 == 0) b = B_REDSAND;
                }
                if (z == h) {
                    if (h <= WATER_LEVEL + 1) b = B_SAND;
                    else if (biome == 7) b = B_PODZOL;          // 灰化土地区
                    else b = B_GRASS;
                }
                c->b[z][ly][lx] = b;
            }
            for (int z = h + 1; z <= WATER_LEVEL; z++)          // 海水+水底黏土/沙砾
                c->b[z][ly][lx] = B_WATER;
            if (h < WATER_LEVEL) c->b[h][ly][lx] = (hashW(wx, wy, 3) % 3 == 0) ? B_CLAY : B_GRAVEL;
            for (int z = max(h, WATER_LEVEL) + 1; z < WH; z++) c->b[z][ly][lx] = B_AIR;
        }
    // 树（跨区块一致；树种随生物群系）
    for (int ay = cy * CH - 3; ay < cy * CH + CH + 3; ay++)
        for (int ax = cx * CH - 3; ax < cx * CH + CH + 3; ax++) {
            if (!treeAt(ax, ay)) continue;
            int h = terrainHeight(ax, ay);
            int th = 4 + hashW(ax, ay, 999) % 2;
            unsigned char log, leaf;
            treeTypes(biomeNoise(ax, ay), log, leaf);
            for (int z = h + 1; z <= h + th; z++) setBlockInChunk(c, cx, cy, ax, ay, z, log);
            for (int dy = -2; dy <= 2; dy++)
                for (int dx = -2; dx <= 2; dx++) {
                    if (dx * dx + dy * dy > 5) continue;
                    for (int dz = 0; dz <= 1; dz++)
                        setBlockInChunk(c, cx, cy, ax + dx, ay + dy, h + th - 1 + dz, leaf, true);
                }
            setBlockInChunk(c, cx, cy, ax, ay, h + th + 1, leaf, true);
        }
    auto it = g_edits.find(chunkKey(cx, cy));
    if (it != g_edits.end())
        for (auto& e : it->second)
            setBlockInChunk(c, cx, cy, e.x, e.y, e.z, e.b);
    return c;
}
static void setBlockInChunk(Chunk* c, int cx, int cy, int wx, int wy, int wz, unsigned char b, bool onlyAir) {
    int lx = wx - cx * CH, ly = wy - cy * CH;
    if (lx < 0 || lx >= CH || ly < 0 || ly >= CH) return;
    if (wz < 0 || wz >= WH) return;
    if (onlyAir && c->b[wz][ly][lx] != B_AIR) return;
    c->b[wz][ly][lx] = b;
}

static Chunk* g_cc = nullptr;
static int g_ccCX = 0x7fffffff, g_ccCY = 0;
static Chunk* getChunk(int cx, int cy) {
    if (g_cc && cx == g_ccCX && cy == g_ccCY) return g_cc;
    long long k = chunkKey(cx, cy);
    auto it = g_chunks.find(k);
    Chunk* c = (it == g_chunks.end()) ? (g_chunks[k] = genChunk(cx, cy)) : it->second;
    g_cc = c; g_ccCX = cx; g_ccCY = cy;
    return c;
}
static unsigned char getBlock(int x, int y, int z) {
    if (z < 0) return g_dim == 2 ? B_AIR : B_BEDROCK;    // 末地之下是虚空
    if (z >= WH) return B_AIR;
    if (flowInBox(x, y, z)) {
        auto it = g_flowLevel.find(flowKey(x, y, z));
        if (it != g_flowLevel.end()) return (it->second & 16) ? B_LAVA : B_WATER;
    }
    return getChunk(x >> 4, y >> 4)->b[z][y & 15][x & 15];
}
static float g_borderX = 8, g_borderY = 8, g_borderR = 1e9f;   // /worldborder
static bool insideBorder(int x, int y) {
    if (g_borderR > 1e8f) return true;             // 未设置
    return fabsf((float)x - g_borderX) <= g_borderR && fabsf((float)y - g_borderY) <= g_borderR;
}
static void setBlock(int x, int y, int z, unsigned char b);
static void igniteTNT(int x, int y, int z);
struct TNTS { int x, y, z; DWORD fuseAt; };
static vector<TNTS> g_tnt;                     // 已点燃的 TNT
static unordered_map<long long, DWORD> g_fireBorn;   // 火焰出生时刻(自然熄灭)

// --------------------- 下界传送门（原版 4x5 黑曜石框架） ---------------------
// 框架完成后自动点燃(简化打火石步骤；拆掉任一必需框石即熄灭)。
static bool netherFrameOK(int x, int y, int z, int o) {   // (x,y,z)=内腔最小角
    int ux = o ? 0 : 1, uy = o ? 1 : 0;                  // o=0 内腔沿x排布, 1 沿y
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < 3; j++) {
            unsigned char c = getBlock(x + ux * i, y + uy * i, z + j);
            if (c != B_AIR && c != B_PORTAL && c != B_FIRE) return false;
        }
    for (int i = 0; i < 2; i++)                          // 上下框(角可缺=原版规则)
        if (getBlock(x + ux * i, y + uy * i, z - 1) != B_OBSIDIAN
            || getBlock(x + ux * i, y + uy * i, z + 3) != B_OBSIDIAN) return false;
    for (int j = 0; j < 3; j++)                          // 两侧框
        if (getBlock(x - ux, y - uy, z + j) != B_OBSIDIAN
            || getBlock(x + ux * 2, y + uy * 2, z + j) != B_OBSIDIAN) return false;
    return true;
}
static bool portalCellSupported(int x, int y, int z) {   // 该门格仍被完整框架支撑
    for (int o = 0; o < 2; o++) {
        int ux = o ? 0 : 1, uy = o ? 1 : 0;
        for (int i = 0; i < 2; i++)
            for (int j = 0; j < 3; j++)
                if (netherFrameOK(x - ux * i, y - uy * i, z - j, o)) return true;
    }
    return false;
}
static void igniteNetherPortal(int x, int y, int z) {    // 打火石(火)点燃完整框架
    for (int X = x - 4; X <= x + 2; X++)
        for (int Y = y - 4; Y <= y + 2; Y++)
            for (int Z = z - 4; Z <= z + 4; Z++)
                for (int o = 0; o < 2; o++)
                    if (netherFrameOK(X, Y, Z, o)) {
                        int ux = o ? 0 : 1, uy = o ? 1 : 0;
                        for (int i = 0; i < 2; i++)
                            for (int j = 0; j < 3; j++)
                                setBlock(X + ux * i, Y + uy * i, Z + j, B_PORTAL);
                        addMsg(L"下界传送门已被点燃(紫色的漩涡...)", A_MAG);
                        return;
                    }
}
static void hintNetherFrame(int x, int y, int z) {       // 框架搭好但未点燃
    for (int X = x - 4; X <= x + 2; X++)
        for (int Y = y - 4; Y <= y + 2; Y++)
            for (int Z = z - 4; Z <= z + 4; Z++)
                for (int o = 0; o < 2; o++)
                    if (netherFrameOK(X, Y, Z, o)) {
                        addMsg(L"黑曜石框架已搭建完成(需要点燃:/give @p fire 取打火石)",
                            A_DARK);
                        return;
                    }
}
static void invalidateNetherPortal(int x, int y, int z) { // 框架被拆:熄灭失去支撑的门格
    for (int X = x - 3; X <= x + 3; X++)
        for (int Y = y - 3; Y <= y + 3; Y++)
            for (int Z = z - 3; Z <= z + 3; Z++)
                if (getBlock(X, Y, Z) == B_PORTAL && !portalCellSupported(X, Y, Z))
                    setBlock(X, Y, Z, B_AIR);
}
// --------------------- 末地传送门（12 框架环，原版布局） ---------------------
static bool endRingOK(int cx, int cy, int z) {           // 5x5 去角环=12 框架
    for (int dx = -2; dx <= 2; dx++)
        for (int dy = -2; dy <= 2; dy++) {
            bool ring = (abs(dx) == 2 || abs(dy) == 2) && !(abs(dx) == 2 && abs(dy) == 2);
            if (ring && getBlock(cx + dx, cy + dy, z) != B_ENDFRAME) return false;
        }
    return true;
}
static void tryEndPortalNear(int x, int y, int z) {      // 框架刚放置:查环成形
    for (int X = x - 2; X <= x + 2; X++)
        for (int Y = y - 2; Y <= y + 2; Y++)
            if (endRingOK(X, Y, z)) {
                for (int dx = -1; dx <= 1; dx++)
                    for (int dy = -1; dy <= 1; dy++)
                        setBlock(X + dx, Y + dy, z, B_ENDPORTAL);
                addMsg(L"末地传送门已激活(漆黑的星空...)", A_DMAG);
                return;
            }
    for (int X = x - 4; X <= x + 4; X++)                // 拆框架:失效的门格熄灭
        for (int Y = y - 4; Y <= y + 4; Y++)
            if (getBlock(X, Y, z) == B_ENDPORTAL) {
                bool ok = false;
                for (int dx = -1; dx <= 1 && !ok; dx++)
                    for (int dy = -1; dy <= 1 && !ok; dy++)
                        if (endRingOK(X + dx, Y + dy, z)) ok = true;
                if (!ok) setBlock(X, Y, z, B_AIR);
            }
}
static void setBlock(int x, int y, int z, unsigned char b) {
    if (z < 0 || z >= WH) return;
    if (!insideBorder(x, y)) return;             // 界外静默拒绝(指令层负责报错)
    int cx = x >> 4, cy = y >> 4;
    unsigned char old = getChunk(cx, cy)->b[z][y & 15][x & 15];
    getChunk(cx, cy)->b[z][y & 15][x & 15] = b;
    // 实体方块占据流路（堵水）/放置水源/清除：该处旧流动水一律清掉，
    // BFS 下一次重算决定周边是回流消失还是从新水源扩散。
    g_flowLevel.erase(flowKey(x, y, z));
    g_waterDirty = true;
    // 传送门:火=点燃(打火石);黑曜石=完成提示;拆除=熄灭校验
    if (b == B_FIRE) {
        g_fireBorn[flowKey(x, y, z)] = g_time;
        igniteNetherPortal(x, y, z);
        static const int NX[6] = { 1,-1,0,0,0,0 }, NY[6] = { 0,0,1,-1,0,0 }, NZ[6] = { 0,0,0,0,1,-1 };
        for (int d = 0; d < 6; d++)                      // 火点燃相邻 TNT(原版)
            if (getBlock(x + NX[d], y + NY[d], z + NZ[d]) == B_TNT) igniteTNT(x + NX[d], y + NY[d], z + NZ[d]);
    }
    if (b == B_OBSIDIAN) hintNetherFrame(x, y, z);
    if (b == B_AIR && (old == B_OBSIDIAN || old == B_PORTAL)) invalidateNetherPortal(x, y, z);
    if (b == B_ENDFRAME || (b == B_AIR && (old == B_ENDFRAME || old == B_ENDPORTAL)))
        tryEndPortalNear(x, y, z);
    auto& v = g_edits[chunkKey(cx, cy)];
    for (auto& e : v)
        if (e.x == x && e.y == y && e.z == z) { e.b = b; return; }
    v.push_back({ x, y, z, b });
}
// 非实体(可穿过/可被流体占据): 空气、水、岩浆、两种传送门
static bool isSolid(unsigned char b) {
    return b != B_AIR && b != B_WATER && b != B_LAVA && b != B_PORTAL
        && b != B_ENDPORTAL && b != B_FIRE;
}
struct Mob {
    int kind; float x, y, z, hp; DWORD lastAI, lastAtk, lastHurt, fuseStart, born;
    bool aggro, burning; int wander; DWORD wanderUntil;
    float yaw = 0, walkPhase = 0, prevX = 0, prevY = 0;   // 模型朝向与步态(高清)
    DWORD lastMove = 0;                                   // 最近移动时刻(步态起伏衰减)
    DWORD freezeUntil = 0;                                // 移动冻结(如末影人泡水等瞬移)
};
static vector<Mob> g_mobs;
struct ArrowS { float x, y, z, vx, vy, vz; DWORD born; int dmg; bool fire; };
static vector<ArrowS> g_arrows;
static DWORD g_lastMobSpawn = 0, g_lastMobAI = 0, g_lastAtkT = 0, g_lastLightning = 0;
static vector<pair<wstring, DWORD>> g_sched;             // /schedule 排程(函数名,到期时刻)
static void resetWorld(unsigned seed, bool clearEdits = true) {
    for (auto& kv : g_chunks) delete kv.second;
    g_chunks.clear();
    g_mobs.clear(); g_arrows.clear();
    g_flowLevel.clear(); g_flowValid = false;
    if (clearEdits) { g_edits.clear(); g_dim = 0; memset(g_dimPos, 0, sizeof(g_dimPos)); }
    g_cc = nullptr; g_ccCX = 0x7fffffff;
    g_seed = seed;
    g_waterDirty = true;
}
static void unloadFar(int px, int py) {
    int pcx = px >> 4, pcy = py >> 4;
    for (auto it = g_chunks.begin(); it != g_chunks.end(); ) {
        int dim, cx, cy;
        decodeChunkKey(it->first, dim, cx, cy);
        if (dim != g_dim) { ++it; continue; }          // 其他维度的区块保留
        if (abs(cx - pcx) + abs(cy - pcy) > 28) { delete it->second; it = g_chunks.erase(it); }
        else ++it;
    }
    g_cc = nullptr; g_ccCX = 0x7fffffff;
}

// ------------------------- 流体 tick（BFS 自水源重算） -------------------------
// 水源种子 = 玩家周边区块(曼哈顿≤6)内所有 B_WATER（海洋水/放置的水源）。
// 只注入"原方块为空气"的格子；扩散规则见上方官方注释。区外旧流动水冻结保留
// （对应原版区块卸载后液体不 tick 的语义），区内不可达的流动水回流消失。
static void flowUpdateBox() {
    g_flowValid = !g_flowLevel.empty();
    if (!g_flowValid) return;
    bool first = true;
    for (auto& kv : g_flowLevel) {
        int x, y, z;
        decodeFlowKey(kv.first, x, y, z);
        if (first) {
            g_flowMin[0] = g_flowMax[0] = x;
            g_flowMin[1] = g_flowMax[1] = y;
            g_flowMin[2] = g_flowMax[2] = z;
            first = false;
        }
        else {
            if (x < g_flowMin[0]) g_flowMin[0] = x; if (x > g_flowMax[0]) g_flowMax[0] = x;
            if (y < g_flowMin[1]) g_flowMin[1] = y; if (y > g_flowMax[1]) g_flowMax[1] = y;
            if (z < g_flowMin[2]) g_flowMin[2] = z; if (z > g_flowMax[2]) g_flowMax[2] = z;
        }
    }
}
// ------------------------- 流体 tick（BFS 自水源重算，双流体） -------------------------
// 水(官方)：源0/流1~7(平地扩散7)/落8。岩浆：源0/流1~3(扩散3)/落8。
// 水源种子 = 玩家周边区块(曼哈顿≤6)内当前维度的 B_WATER/B_LAVA(海洋/岩浆海/放置源)。
// 只注入"原始方块为空气"的格子；区外旧流动流体冻结保留(区块卸载语义)，
// 区内不可达的回流消失(= 被方块堵住/源被清除)。
// 原版流体互动：岩浆源遇水 → 黑曜石；流动岩浆遇水 → 圆石。
static void tickWater(int px, int py) {
    struct QNode { int x, y, z, lv, fl; };
    vector<QNode> q;
    q.reserve(4096);
    int pcx = px >> 4, pcy = py >> 4;
    vector<int> fireX, fireY, fireZ;
    g_spawners.clear();
    for (auto& kv : g_chunks) {                       // 1) 区域扫描:流体源/火/刷怪笼
        int dim, cx, cy;
        decodeChunkKey(kv.first, dim, cx, cy);
        if (dim != g_dim || abs(cx - pcx) + abs(cy - pcy) > 6) continue;
        Chunk* c = kv.second;
        for (int z = 0; z < WH; z++)
            for (int ly = 0; ly < CH; ly++)
                for (int lx = 0; lx < CH; lx++) {
                    unsigned char b = c->b[z][ly][lx];
                    if (b == B_WATER)
                        q.push_back({ cx * CH + lx, cy * CH + ly, z, 0, 0 });
                    else if (b == B_LAVA)
                        q.push_back({ cx * CH + lx, cy * CH + ly, z, 0, 16 });
                    else if (b == B_FIRE) {
                        fireX.push_back(cx * CH + lx); fireY.push_back(cy * CH + ly); fireZ.push_back(z);
                    }
                    else if (b == B_SPAWNER && z > 2)
                        g_spawners.push_back({ cx * CH + lx, cy * CH + ly, z });
                }
    }
    unordered_map<long long, int> reach;              // 本轮可达的流动流体(值=level|fluidBit)
    // 注入判定看"原始方块"(不含覆盖层)：否则上一轮流动水会挡住本轮重算(奇偶振荡)。
    auto wettable = [&](int x, int y, int z) -> bool {
        if (z < 0 || z >= WH) return false;
        if (x <= -0x2000000 || x >= 0x2000000 || y <= -0x2000000 || y >= 0x2000000) return false;
        long long k = makeChunkKey(g_dim, x >> 4, y >> 4);
        auto it = g_chunks.find(k);
        if (it == g_chunks.end()) return false;       // 不自动生成区块
        return it->second->b[z][y & 15][x & 15] == B_AIR;
        };
    static const int DX[4] = { 1, -1, 0, 0 }, DY[4] = { 0, 0, 1, -1 };
    for (size_t head = 0; head < q.size(); head++) {  // 2) BFS 扩散
        QNode n = q[head];
        int maxLv = n.fl ? 3 : 7;                     // 水扩 7 格,岩浆扩 3 格
        int val = n.lv | n.fl;
        if (wettable(n.x, n.y, n.z - 1)) {            // 正下方为空气:向下流(下落 8)
            long long k = flowKey(n.x, n.y, n.z - 1);
            if (!reach.count(k)) { reach[k] = 8 | n.fl; q.push_back({ n.x, n.y, n.z - 1, 8, n.fl }); }
            if (n.lv != 0) continue;                  // 流动/下落体优先向下不横扩;源仍横扩
        }
        if (n.lv >= maxLv && n.lv != 8) continue;     // 到最浅边缘不横扩;下落体着地除外
        int sl = (n.lv == 0 || n.lv == 8) ? 1 : n.lv + 1;   // 源/落水着地→1;流动→+1
        for (int d = 0; d < 4; d++) {
            int nx = n.x + DX[d], ny = n.y + DY[d];
            if (!wettable(nx, ny, n.z)) continue;
            long long k = flowKey(nx, ny, n.z);
            auto it = reach.find(k);
            if (it != reach.end()) {
                if (it->second == (8 | n.fl)) continue;      // 已是下落满高,侧流不覆盖
                if ((it->second & 15) <= sl && (it->second & 16) == n.fl) continue;  // 同流体更浅保留
            }
            reach[k] = sl | n.fl;
            q.push_back({ nx, ny, n.z, sl, n.fl });
        }
    }
    unordered_map<long long, int> next;               // 3) 与旧覆盖层求差
    next.reserve(reach.size() + g_flowLevel.size());
    for (auto& kv : reach) next[kv.first] = kv.second;
    for (auto& kv : g_flowLevel) {
        if (next.count(kv.first)) continue;           // 本轮可达,已取新值
        int x, y, z;
        decodeFlowKey(kv.first, x, y, z);
        if (abs((x >> 4) - pcx) + abs((y >> 4) - pcy) > 6)
            next[kv.first] = kv.second;               // 区外:冻结保留;区内:回流消失
    }
    g_flowLevel.swap(next);
    flowUpdateBox();
    // 3.5) 1.13+ 无限水源:空气格水平两侧有 ≥2 个水源且下方为实/水 → 成为水源
    for (auto& kv : g_chunks) {
        int dim, cx, cy;
        decodeChunkKey(kv.first, dim, cx, cy);
        if (dim != g_dim || abs(cx - pcx) + abs(cy - pcy) > 6) continue;
        Chunk* c = kv.second;
        for (int z = 1; z < WH; z++)
            for (int ly = 0; ly < CH; ly++)
                for (int lx = 0; lx < CH; lx++) {
                    if (c->b[z][ly][lx] != B_AIR) continue;
                    int wx = cx * CH + lx, wy = cy * CH + ly;
                    unsigned char below = c->b[z - 1][ly][lx];
                    if (!isSolid(below) && below != B_WATER) continue;   // 下方须支撑
                    auto rawAt = [](int x, int y, int zz) -> unsigned char {   // 只认源(区块数据),流动水不算
                        return getChunk(x >> 4, y >> 4)->b[zz][y & 15][x & 15];
                        };
                    int nSrc = (rawAt(wx + 1, wy, z) == B_WATER)
                        + (rawAt(wx - 1, wy, z) == B_WATER)
                        + (rawAt(wx, wy + 1, z) == B_WATER)
                        + (rawAt(wx, wy - 1, z) == B_WATER);
                    if (nSrc >= 2) setBlock(wx, wy, z, B_WATER);         // 新水源
                }
    }
    // 4) 原版流体互动：岩浆源+水 → 黑曜石；流动岩浆+水 → 圆石(生存获黑曜石的途径)
    auto waterNeighbor = [&](int x, int y, int z) -> bool {
        static const int NX[6] = { 1,-1,0,0,0,0 }, NY[6] = { 0,0,1,-1,0,0 }, NZ[6] = { 0,0,0,0,1,-1 };
        for (int d = 0; d < 6; d++)
            if (getBlock(x + NX[d], y + NY[d], z + NZ[d]) == B_WATER) return true;
        return false;
        };
    for (auto& kv : g_chunks) {
        int dim, cx, cy;
        decodeChunkKey(kv.first, dim, cx, cy);
        if (dim != g_dim || abs(cx - pcx) + abs(cy - pcy) > 6) continue;
        Chunk* c = kv.second;
        for (int z = 0; z < WH; z++)
            for (int ly = 0; ly < CH; ly++)
                for (int lx = 0; lx < CH; lx++)
                    if (c->b[z][ly][lx] == B_LAVA
                        && waterNeighbor(cx * CH + lx, cy * CH + ly, z)) {
                        setBlock(cx * CH + lx, cy * CH + ly, z, B_OBSIDIAN);
                        addMsg(L"岩浆遇到水,凝成了黑曜石", A_DARK);
                    }
    }
    for (auto it = g_flowLevel.begin(); it != g_flowLevel.end(); ) {
        if (it->second & 16) {                        // 流动岩浆
            int x, y, z;
            decodeFlowKey(it->first, x, y, z);
            if (waterNeighbor(x, y, z)) {
                setBlock(x, y, z, B_COBBLE);
                it = g_flowLevel.erase(it);           // setBlock 已清,防迭代失效
                continue;
            }
        }
        ++it;
    }
    // 5) 火焰:遇水熄灭;非下界岩上 8s 烧尽;点燃相邻 TNT
    static const int NX[6] = { 1,-1,0,0,0,0 }, NY[6] = { 0,0,1,-1,0,0 }, NZ[6] = { 0,0,0,0,1,-1 };
    for (size_t i = 0; i < fireX.size(); i++) {
        int x = fireX[i], y = fireY[i], z = fireZ[i];
        for (int d = 0; d < 6; d++)
            if (getBlock(x + NX[d], y + NY[d], z + NZ[d]) == B_TNT) igniteTNT(x + NX[d], y + NY[d], z + NZ[d]);
        bool wet = false;
        for (int d = 0; d < 6 && !wet; d++) {
            unsigned char nb = getBlock(x + NX[d], y + NY[d], z + NZ[d]);
            if (nb == B_WATER) wet = true;
        }
        if (wet) { setBlock(x, y, z, B_AIR); addMsg(L"火被水浇灭了", A_CYAN); continue; }
        unsigned char below = getBlock(x, y, z - 1);
        if (below != B_NETHERRACK && below != B_MAGMA) {       // 原版:地狱岩上永燃
            auto it = g_fireBorn.find(flowKey(x, y, z));
            DWORD born = (it == g_fireBorn.end()) ? g_time : it->second;
            if (g_time - born > 8000) {
                setBlock(x, y, z, B_AIR);
                g_fireBorn.erase(flowKey(x, y, z));
            }
        }
    }
    // 6) 刷怪笼:收集结果交给 tickMobs 前的 spawner 逻辑(见 spawnSpawners)
    pendingSpawners = pendingSpawners || !g_spawners.empty();
}


// ------------------------- 存档 --------------------------------------
struct Rules {
    int dayCycle = 1, fallDamage = 1, drownDamage = 1, fastHunger = 0;
    int renderDist = 32, fog = 1, daySpeed = 1;
};
static Rules g_rules;
// gamerule 自定义规则表(原版 /gamerule 可存储任意规则)
static map<wstring, wstring> g_gamerules;

static wstring g_worldName = L"新的世界";
static bool g_creative = true;
static int g_clock = 8 * 60;
static float g_px = 8, g_py = 8, g_pz = 20;
static float g_yaw = 0.8f, g_pitch = 0;
static int g_hotbar[9] = { B_GRASS, B_STONE, B_OAK_LOG, B_OAK_PLANK, B_GLASS,
                           B_COBBLE, B_SBRICK, B_BENCH, B_GLOWSTONE };
static int g_sel = 0;
static int g_inv[B_COUNT] = { 0 };
static int g_hp = 20, g_hunger = 20;
static int g_xp = 0;
static int g_difficulty = 1;                 // 0和平 1简单 2普通 3困难
static int g_dayCount = 1;                   // 游戏天数(F3 Local Difficulty 用)
static int g_weather = 0;                    // 0晴 1雨 2雷暴
static float g_spawnX = 8.5f, g_spawnY = 8.5f, g_spawnZ = 20;
static wstring g_titleText; static DWORD g_titleUntil = 0;
static wstring g_saveFile;

// 存档目录：跟随 exe 所在目录（双击/不同工作目录启动时存档不散落）。
// 全程宽字符路径，不用 printf 拼接 —— 宽函数里 %s 在 MSVC 语义下指宽字符串、
// 在 glibc 语义下指多字节串，传 char* 会因语义分歧产生乱码路径导致存档失败。
static wstring g_saveDirW;
static const wchar_t* saveDir() {
    if (g_saveDirW.empty()) {
        wchar_t exe[512] = {};
        DWORD n = GetModuleFileNameW(NULL, exe, 512);
        if (n > 0 && n < 512) {
            wstring d(exe, n);
            size_t p = d.find_last_of(L"\\/");
            g_saveDirW = (p == wstring::npos ? wstring(L".") : d.substr(0, p)) + L"/saves";
        }
        else g_saveDirW = L"saves";              // 取不到 exe 路径时退回当前目录
    }
    return g_saveDirW.c_str();
}
static wstring worldPath(int i) {
    return wstring(saveDir()) + L"/world" + to_wstring(i) + L".mcw";
}
static void ensureSaveDir() { CreateDirectoryW(saveDir(), NULL); }

// 宽字符 <-> UTF-8（存档 I/O）
static string toUtf8(const wstring& ws) {
    string out;
    for (wchar_t c : ws) {
        unsigned v = (unsigned)c;
        if (v < 0x80) out += (char)v;
        else if (v < 0x800) { out += (char)(0xC0 | (v >> 6)); out += (char)(0x80 | (v & 63)); }
        else if (v < 0x10000) { out += (char)(0xE0 | (v >> 12)); out += (char)(0x80 | ((v >> 6) & 63)); out += (char)(0x80 | (v & 63)); }
        else { out += (char)(0xF0 | (v >> 18)); out += (char)(0x80 | ((v >> 12) & 63)); out += (char)(0x80 | ((v >> 6) & 63)); out += (char)(0x80 | (v & 63)); }
    }
    return out;
}
static wstring fromUtf8(const string& s) {
    wstring out;
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = s[i];
        if (c < 0x80) { out += (wchar_t)c; i++; }
        else if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) { out += (wchar_t)(((c & 0x1F) << 6) | (s[i + 1] & 0x3F)); i += 2; }
        else if ((c & 0xF0) == 0xE0 && i + 2 < s.size()) { out += (wchar_t)(((c & 0x0F) << 12) | ((s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F)); i += 3; }
        else if ((c & 0xF8) == 0xF0 && i + 3 < s.size()) { out += (wchar_t)(((c & 0x07) << 18) | ((s[i + 1] & 0x3F) << 12) | ((s[i + 2] & 0x3F) << 6) | (s[i + 3] & 0x3F)); i += 4; }
        else i++;
    }
    return out;
}
static bool readSaveLine(FILE* f, wstring& out) {
    char buf[512];
    if (!fgets(buf, 512, f)) return false;
    string s(buf);
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
    out = fromUtf8(s);
    return true;
}
static bool saveWorld() {
    if (g_saveFile.empty()) return false;
    ensureSaveDir();
    FILE* f = _wfopen(g_saveFile.c_str(), L"w");
    if (!f) return false;
    fprintf(f, "MCSAVE2\n");                              // v2:维度/实体/带维度的编辑
    fprintf(f, "name %s\n", toUtf8(g_worldName).c_str());
    fprintf(f, "seed %u\n", g_seed);
    fprintf(f, "creative %d\n", g_creative ? 1 : 0);
    fprintf(f, "clock %d\n", g_clock);
    fprintf(f, "dim %d\n", g_dim);
    for (int d = 1; d < 3; d++)
        if (g_dimPos[d].set)
            fprintf(f, "dimpos %d %.2f %.2f %.2f %.3f %.3f\n", d,
                g_dimPos[d].x, g_dimPos[d].y, g_dimPos[d].z, g_dimPos[d].yaw, g_dimPos[d].pitch);
    fprintf(f, "pos %.2f %.2f %.2f\n", g_px, g_py, g_pz);
    fprintf(f, "yaw %.3f pitch %.3f\n", g_yaw, g_pitch);
    fprintf(f, "hp %d hunger %d\n", g_hp, g_hunger);
    fprintf(f, "spawn %.2f %.2f %.2f\n", g_spawnX, g_spawnY, g_spawnZ);
    fprintf(f, "xp %d difficulty %d weather %d\n", g_xp, g_difficulty, g_weather);
    fprintf(f, "hotbar");
    for (int i = 0; i < 9; i++) fprintf(f, " %d", g_hotbar[i]);
    fprintf(f, "\ninv");
    for (int i = 0; i < B_COUNT; i++) fprintf(f, " %d", g_inv[i]);
    fprintf(f, "\nrules %d %d %d %d %d %d %d\n",
        g_rules.dayCycle, g_rules.fallDamage, g_rules.drownDamage, g_rules.fastHunger,
        g_rules.renderDist, g_rules.fog, g_rules.daySpeed);
    fprintf(f, "grules");
    for (auto& kv : g_gamerules) fprintf(f, " %s=%s", toUtf8(kv.first).c_str(), toUtf8(kv.second).c_str());
    fprintf(f, "\nmobs %d\n", (int)g_mobs.size());         // 实体
    for (auto& m : g_mobs)
        fprintf(f, "m %d %.2f %.2f %.2f %.1f %d\n", m.kind, m.x, m.y, m.z, m.hp, m.aggro ? 1 : 0);
    long long nEdits = 0;
    for (auto& kv : g_edits) nEdits += (long long)kv.second.size();
    fprintf(f, "\nedits %lld\n", nEdits);                   // 带维度(区块键低 2 位)
    for (auto& kv : g_edits)
        for (auto& e : kv.second)
            fprintf(f, "%d %lld %lld %d %d %d %d\n", (int)(kv.first & 3),
                (long long)(((unsigned long long)kv.first >> 34) & 0x3FFFFFFF) - 0x20000000,
                (long long)((unsigned long long)kv.first >> 2) & 0xFFFFFFFFu,
                e.x, e.y, e.z, (int)e.b);
    fclose(f);
    return true;
}
static void applySaveLine(const wstring& s) {
    if (s.rfind(L"name ", 0) == 0) g_worldName = s.substr(5);
    else if (s.rfind(L"seed ", 0) == 0) swscanf(s.c_str(), L"seed %u", &g_seed);
    else if (s.rfind(L"creative ", 0) == 0) { int v; swscanf(s.c_str(), L"creative %d", &v); g_creative = v != 0; }
    else if (s.rfind(L"clock ", 0) == 0) swscanf(s.c_str(), L"clock %d", &g_clock);
    else if (s.rfind(L"dim ", 0) == 0) swscanf(s.c_str(), L"dim %d", &g_dim);
    else if (s.rfind(L"dimpos ", 0) == 0) {
        int d; float x, y, z, ya, pi;
        if (swscanf(s.c_str(), L"dimpos %d %f %f %f %f %f", &d, &x, &y, &z, &ya, &pi) == 6
            && d >= 0 && d < 3)
            g_dimPos[d] = { x, y, z, ya, pi, true };
    }
    else if (s.rfind(L"pos ", 0) == 0) swscanf(s.c_str(), L"pos %f %f %f", &g_px, &g_py, &g_pz);
    else if (s.rfind(L"yaw ", 0) == 0) swscanf(s.c_str(), L"yaw %f pitch %f", &g_yaw, &g_pitch);
    else if (s.rfind(L"hp ", 0) == 0) swscanf(s.c_str(), L"hp %d hunger %d", &g_hp, &g_hunger);
    else if (s.rfind(L"spawn ", 0) == 0) swscanf(s.c_str(), L"spawn %f %f %f", &g_spawnX, &g_spawnY, &g_spawnZ);
    else if (s.rfind(L"xp ", 0) == 0) swscanf(s.c_str(), L"xp %d difficulty %d weather %d", &g_xp, &g_difficulty, &g_weather);
    else if (s.rfind(L"hotbar", 0) == 0) {
        const wchar_t* p = s.c_str() + 6;
        for (int i = 0; i < 9; i++) { int v = 0; while (*p == L' ') p++; swscanf(p, L"%d", &v); g_hotbar[i] = v; while (*p && *p != L' ') p++; }
    }
    else if (s.rfind(L"inv", 0) == 0) {
        const wchar_t* p = s.c_str() + 3;
        for (int i = 0; i < B_COUNT; i++) { int v = 0; while (*p == L' ') p++; swscanf(p, L"%d", &v); g_inv[i] = v; while (*p && *p != L' ') p++; }
    }
    else if (s.rfind(L"rules ", 0) == 0)
        swscanf(s.c_str(), L"rules %d %d %d %d %d %d %d", &g_rules.dayCycle, &g_rules.fallDamage,
            &g_rules.drownDamage, &g_rules.fastHunger, &g_rules.renderDist, &g_rules.fog, &g_rules.daySpeed);
    else if (s.rfind(L"grules", 0) == 0) {
        wstring rest = s.substr(6);
        size_t p = 0;
        while (p < rest.size()) {
            while (p < rest.size() && rest[p] == L' ') p++;
            size_t e = rest.find(L' ', p);
            wstring kv = rest.substr(p, (e == wstring::npos ? rest.size() : e) - p);
            size_t eq = kv.find(L'=');
            if (eq != wstring::npos) g_gamerules[kv.substr(0, eq)] = kv.substr(eq + 1);
            if (e == wstring::npos) break;
            p = e + 1;
        }
    }
}
static bool loadWorldMeta(const wstring& path) {
    FILE* f = _wfopen(path.c_str(), L"r");
    if (!f) return false;
    wstring line;
    if (!readSaveLine(f, line) || (line != L"MCSAVE1" && line != L"MCSAVE2")) { fclose(f); return false; }
    bool v2 = (line == L"MCSAVE2");
    g_edits.clear();
    g_dim = 0;
    memset(g_dimPos, 0, sizeof(g_dimPos));
    g_mobs.clear(); g_arrows.clear();
    g_flowLevel.clear(); g_flowValid = false; g_waterDirty = true;
    while (readSaveLine(f, line)) {
                if (line.rfind(L"mobs ", 0) == 0) {                  // 实体
            int n = 0; swscanf(line.c_str(), L"mobs %d", &n);
            for (int i = 0; i < n && readSaveLine(f, line); i++) {
                int kind, ag; float x, y, z, hp;
                if (swscanf(line.c_str(), L"m %d %f %f %f %f %d", &kind, &x, &y, &z, &hp, &ag) == 6
                    && kind >= 0 && kind < 31) {
                    Mob m;
                    m.kind  = kind;
                    m.x     = x;
                    m.y     = y;
                    m.z     = z;
                    m.hp    = hp;
                    m.aggro = (ag != 0);
                    // 其余计时器成员按 Mob 定义补，例如：
                    // m.hurtTime = g_time;
                    // ...
                    g_mobs.push_back(m);
                }       // ← 闭合 if (swscanf)
            }           // ← 闭合 for（这一行你缺了）
            continue;
        }               // ← 闭合 if (mobs)（这一行你也缺了）
        if (line.rfind(L"edits ", 0) == 0) {
            long long n = 0; swscanf(line.c_str(), L"edits %lld", &n);
            for (long long i = 0; i < n && readSaveLine(f, line); i++) {
                int dim, x, y, z, b; long long cx, cy;
                if (v2 && swscanf(line.c_str(), L"%d %lld %lld %d %d %d %d",
                    &dim, &cx, &cy, &x, &y, &z, &b) == 7)
                    g_edits[makeChunkKey(dim, (int)cx, (int)cy)].push_back({ x, y, z, (unsigned char)b });
                else {
                    if (!v2) swscanf(line.c_str(), L"%lld %lld %d %d %d %d", &cx, &cy, &x, &y, &z, &b);
                    g_edits[makeChunkKey(0, (int)cx, (int)cy)].push_back({ x, y, z, (unsigned char)b });
                }
            }           // ← 闭合 for edits
            break;
        }               // ← 闭合 if (edits)
        applySaveLine(line);
    }                   // ← 闭合 while
    fclose(f);
    g_saveFile = path;
    return true;
}                       // ← 闭合 loadWorldMeta
struct WorldEntry { wstring path, name; unsigned seed; int creative, clock; };
static vector<WorldEntry> listWorlds() {
    ensureSaveDir();
    vector<WorldEntry> out;
    for (int i = 1; i <= 99; i++) {
        wstring fn = worldPath(i);
        FILE* f = _wfopen(fn.c_str(), L"r");
        if (!f) continue;
        WorldEntry e = { fn, L"?", 0, 1, 0 };
        wstring line;
        if (readSaveLine(f, line) && (line == L"MCSAVE1" || line == L"MCSAVE2")) {
            while (readSaveLine(f, line)) {
                if (line.rfind(L"edits", 0) == 0) break;
                if (line.rfind(L"name ", 0) == 0) e.name = line.substr(5);
                else if (line.rfind(L"seed ", 0) == 0) swscanf(line.c_str(), L"seed %u", &e.seed);
                else if (line.rfind(L"creative ", 0) == 0) swscanf(line.c_str(), L"creative %d", &e.creative);
                else if (line.rfind(L"clock ", 0) == 0) swscanf(line.c_str(), L"clock %d", &e.clock);
            }
        }
        fclose(f);
        out.push_back(e);
    }
    return out;
}
static wstring freeSavePath() {
    ensureSaveDir();
    for (int i = 1; i <= 99; i++) {
        wstring fn = worldPath(i);
        FILE* f = _wfopen(fn.c_str(), L"r");
        if (!f) return fn;
        fclose(f);
    }
    return worldPath(99);
}
// —— 药水效果/挖掘进度/粒子状态(渲染层要用,提前声明) ——
struct Effect { DWORD until; int amp; };
static map<wstring, Effect> g_effects;
static int g_breakT[3] = { -1,-1,-1 };
static float g_breakProg = 0;
struct WorldP { float x, y, z; DWORD born; wchar_t ch; WORD col; };
static vector<WorldP> g_particles;
// =====================================================================
//  Part 3：渲染 —— 逐像素 DDA + 图案贴图（按 Pattern 绘制方块）
// =====================================================================
static float g_vz = 0;
static bool g_fly = false, g_inWater = false;
static int g_target[3] = { -1, -1, -1 };
static int g_targetFace = -1;
// 准星"看着"的方块(不受触及距离限制,可达 40 格):F3 调试行 / 高亮 / 报错语义用。
// g_target 仅在触及距离(8 格)内有效——放置/破坏仍只对近处生效。
static int g_look[3] = { -1, -1, -1 };
static int g_lookFace = -1;
static float g_air = 20;
static int g_f3 = 0;

static int dayPhase() {
    int h = g_clock / 60 % 24;
    if (h >= 6 && h < 17) return 0;
    if (h >= 17 && h < 19) return 1;
    return 2;
}
static float dayLight() {
    int p = dayPhase();
    float L = p == 0 ? 1.0f : (p == 1 ? 0.65f : 0.3f);
    if (g_effects.count(L"night_vision")) L = max(L, 0.75f);    // 夜视
    if (g_effects.count(L"blindness")) L = min(L, 0.35f);       // 失明
    return L;
}
static float weatherLight() { return g_weather == 2 ? 0.6f : (g_weather == 1 ? 0.8f : 1.0f); }
static float fogFactor() {
    float f = 0.035f + g_rules.fog * 0.02f;
    if (g_effects.count(L"blindness")) f += 0.25f;               // 失明:浓雾
    return f;
}

// ------------------------- DDA ---------------------------------------
struct Hit { int x, y, z, face; float t; };
static float intbound(float s, float ds) {
    if (ds == 0) return 1e30f;
    float f = floorf(s);
    return ds > 0 ? (f + 1 - s) / ds : (f - s) / ds;
}
// hitWater=true 时（仅渲染用）：射线从空气进入水体的第一个水方块视作命中，
// 以便绘制水面；在水下出发的射线仍穿过水，照常渲染水下地形。
// hitNonsolid=true（仅高清渲染用）：进入传送门/末地门/火/岩浆同样视作命中。
static bool raycast(float ox, float oy, float oz,
    float dx, float dy, float dz, float maxT, Hit& h, bool hitWater = false,
    bool hitNonsolid = false) {
    int ix = (int)floorf(ox), iy = (int)floorf(oy), iz = (int)floorf(oz);
    int stx = dx > 0 ? 1 : -1, sty = dy > 0 ? 1 : -1, stz = dz > 0 ? 1 : -1;
    float tdx = fabsf(dx) > 1e-9f ? fabsf(1 / dx) : 1e30f;
    float tdy = fabsf(dy) > 1e-9f ? fabsf(1 / dy) : 1e30f;
    float tdz = fabsf(dz) > 1e-9f ? fabsf(1 / dz) : 1e30f;
    float tmx = intbound(ox, dx), tmy = intbound(oy, dy), tmz = intbound(oz, dz);
    float t = 0;
    bool prevWater = (getBlock(ix, iy, iz) == B_WATER);
    bool prevLava = (getBlock(ix, iy, iz) == B_LAVA);
    bool prevNS = false;
    {
        unsigned char eb = getBlock(ix, iy, iz);
        prevNS = (eb == B_PORTAL || eb == B_ENDPORTAL || eb == B_FIRE || eb == B_LAVA);
    }
    for (int step = 0; step < 256; step++) {
        unsigned char b = getBlock(ix, iy, iz);
        if (isSolid(b)) { h = { ix, iy, iz, h.face, t }; return true; }
        if (hitWater && b == B_WATER && !prevWater) { h = { ix, iy, iz, h.face, t }; return true; }
        if (hitNonsolid && !prevNS) {
            if (b == B_PORTAL || b == B_ENDPORTAL || b == B_FIRE
                || (b == B_LAVA && !prevLava)) {
                h = { ix, iy, iz, h.face, t }; return true;
            }
        }
        prevWater = (b == B_WATER);
        prevLava = (b == B_LAVA);
        prevNS = (b == B_PORTAL || b == B_ENDPORTAL || b == B_FIRE || b == B_LAVA);
        if (t > maxT) return false;
        if (tmx < tmy&& tmx < tmz) { ix += stx; t = tmx; tmx += tdx; h.face = stx > 0 ? 3 : 0; }
        else if (tmy < tmz) { iy += sty; t = tmy; tmy += tdy; h.face = sty > 0 ? 4 : 1; }
        else { iz += stz; t = tmz; tmz += tdz; h.face = stz > 0 ? 5 : 2; }
    }
    return false;
}

// ------------------------- 外观 --------------------------------------
static const wchar_t* RAMP = L" .:-=+*#%@";
static wchar_t rampChar(float b) {
    if (b < 0) b = 0;
    if (b > 0.99f) b = 0.99f;
    return RAMP[(int)(b * 10)];
}
static float faceLight(int face) {
    // 原版着色:顶 1.0 / 底 0.5 / 前后 0.8 / 左右 0.6(柔和,不刺眼)
    switch (face) {
    case 2: return 1.0f;   case 5: return 0.5f;
    case 0: return 0.60f;  case 3: return 0.60f;
    case 1: return 0.80f;  case 4: return 0.80f;
    }
    return 0.6f;
}
static WORD blockColor(unsigned char b, int face, float v) {
    if (b == B_GRASS) {                         // 草方块特殊：顶绿/侧上缘草边
        if (face == 2) return A_GREEN;
        if (face != 5 && v > 0.66f) return A_GREEN;
        return A_DYEL;
    }
    if (b == B_PODZOL || b == B_MYCELIUM) {     // 灰化土/菌丝顶面异色
        if (face == 2) return (b == B_MYCELIUM ? A_DMAG : A_DYEL);
        return A_DYEL;
    }
    if (b == B_FARM && face != 2) return A_DYEL;
    if (b == B_ICE && face == 2) return A_WHITE;
    return def(b).color;
}
// 图案贴图：12x6 纹素网格 + 哈希扰动 → 每种 Pattern 一套字符画法
static wchar_t texChar(unsigned char b, int face, int tu, int tv, unsigned h) {
    if (b == B_GRASS && face == 2) return h % 3 ? L',' : L'.';        // 草顶
    if ((b == B_GRASS || b == B_PODZOL || b == B_MYCELIUM) && face != 2 && face != 5 && tv >= 4)
        return h % 2 ? L',' : L'\'';                                    // 侧上缘
    if (b == B_WATER) return ((tu + tv + g_time / 350) % 6 == 0) ? L'\x2248' : L'~';  // 水波
    if (b == B_LAVA)  return ((tu + tv + g_time / 420) % 5 == 0) ? L'%' : L'#';      // 岩浆翻涌
    if (b == B_PORTAL) {                                                               // 传送门涡纹
        static const wchar_t PC[4] = { L'#', L'%', L'@', L'%' };
        return PC[(unsigned)((tu + tv * 2 + g_time / 260)) % 4];
    }
    if (b == B_ENDPORTAL) return (h % 9 == 0) ? L'*' : L' ';                          // 末地门星空
    if (b == B_FIRE) {                                                                 // 火焰跳动
        static const wchar_t FC[4] = { L'^', L'w', L'&', L'~' };
        return FC[(unsigned)((tu + tv * 2 + g_time / 130)) % 4];
    }
    if (b == B_GLOWSTONE || b == B_SEALANTERN || b == B_REDLAMP) {     // 灯类自发光
        if (tu % 3 == 1 && tv % 2 == 1) return L'*';
        return h % 3 ? L'#' : L'%';
    }
    switch (def(b).pat) {
    case PT_SPECK:   return h % 7 == 0 ? L'%' : (h % 5 == 0 ? L'+' : L'#');
    case PT_SOLID:   return h % 9 == 0 ? L'+' : L'#';
    case PT_COBBLE:
        if (tu % 4 == 0 || tv % 2 == 0) return h % 2 ? L'(' : L')';
        return h % 3 == 0 ? L'o' : L'#';
    case PT_BRICK:
        if (tv % 2 == 1) return L'-';
        if ((tu + (tv / 2) * 6) % 12 == 0) return L'|';
        return h % 3 ? L'#' : L'=';
    case PT_PLANK:
        if ((tu + (tv / 2) * 5) % 12 == 0) return L'|';
        return tv % 2 == 0 ? L'=' : L'-';
    case PT_LOG:
        if (face == 2 || face == 5) {                                    // 年轮顶
            int dx = tu - 5, dy = tv * 2 - 5, d = dx * dx + dy * dy;
            return d < 3 ? L'@' : (d < 14 ? L'o' : L'.');
        }
        return (tu % 4 == 0) ? L'|' : (h % 4 == 0 ? L':' : L'.');
    case PT_ORE:    return h % 5 == 0 ? L'x' : L'#';                     // 矿斑
    case PT_WOOL:   return h % 4 == 0 ? L'~' : (h % 3 ? L'#' : L'%');
    case PT_GLASS:
        if (tu == 0 || tu == 11 || tv == 0 || tv == 5) return L'+';
        return h % 4 == 0 ? L'.' : L' ';
    case PT_SAND:   return h % 5 == 0 ? L':' : L'.';
    case PT_GRAVEL: return h % 3 == 0 ? L'o' : (h % 2 ? L'.' : L',');
    case PT_LAMP:   return h % 3 == 0 ? L'*' : (h % 2 ? L'#' : L'%');
    case PT_ICE:    return (tu + tv) % 7 == 0 ? L'+' : L'.';
    case PT_QUARTZ: return h % 6 == 0 ? L'+' : L'#';
    case PT_GLZ: {                                                       // 带釉陶瓦：对角涡纹
        int qu = tu / 6, qv = tv / 3;
        wchar_t base = (qu ^ qv) ? L'/' : L'\\';
        if ((tu + 2 * tv) % 8 == 0) return L'(';
        if ((tu + 2 * tv) % 8 == 4) return L')';
        return base;
    }
    case PT_HAY:    return tv % 2 ? L'=' : (tu % 4 == 0 ? L'|' : L'-');
    case PT_BONE:   return tu % 3 == 0 ? L'|' : (tv % 2 ? L'=' : L'-');
    case PT_MELON:  return (tv % 2 == 0) ? (tu % 4 == 0 ? L'\\' : L'#') : L'.';
    case PT_TNT:    return tv == 1 ? L'=' : (tv >= 4 ? L'.' : (h % 2 ? L'%' : L'#'));
    case PT_SOUL:   return h % 6 == 0 ? L'o' : (h % 2 ? L'.' : L',');
    case PT_MYCEL:  return h % 3 == 0 ? L'+' : L'.';
    case PT_PATH:   return h % 4 == 0 ? L'-' : L'.';
    case PT_FARMLAND: return tv < 2 ? L'=' : (tu % 3 == 0 ? L'|' : L'.');
    case PT_SHELF:  return h % 5 == 0 ? L'%' : (h % 3 ? L'#' : L'.');   // 树叶/书架纹理
    case PT_SLIME:  return (tu % 6 == 3 && tv % 3 == 1) ? L'o' : L'#';
    case PT_WEB:    return (tu % 3 == 0 || tv % 2 == 1) ? L'+' : L' ';  // 蛛网/铁栏
    case PT_SHROOM: return h % 4 == 0 ? L'o' : L'#';
    case PT_PUMPKIN: return tu % 6 == 0 ? L'|' : (h % 2 ? L'#' : L'=');
    }
    return L'#';
}
static wchar_t blockChar(unsigned char b, int face, float u, float v, float bright) {
    unsigned h = hashW((int)(u * 12), (int)(v * 6), b * 131);
    if (b == B_GLOWSTONE || b == B_SEALANTERN || b == B_REDLAMP) bright = max(bright, 0.85f);
    if (b == B_WATER) bright = max(bright, 0.35f);
    if (b == B_LAVA)  bright = max(bright, 0.55f);              // 岩浆自发光
    if (b == B_PORTAL || b == B_ENDPORTAL) bright = max(bright, 0.7f);
    if (b == B_FIRE) bright = max(bright, 0.85f);
    if (bright > 0.25f) return texChar(b, face, (int)(u * 12), (int)(v * 6), h);
    return rampChar(bright + ((int)(h & 15) - 8) / 60.0f);
}
static void skyCell(int sx, int sy, wchar_t& ch, WORD& attr) {
    if (g_dim == 1) {                                   // 下界:暗红雾
        unsigned h = hashW(sx * 5, sy * 9, 31);
        ch = (h % 11 == 0) ? L'~' : (h % 5 == 0 ? L'.' : L' ');
        attr = A_DRED;
        return;
    }
    if (g_dim == 2) {                                   // 末地:黑紫星空
        unsigned h = hashW(sx * 7, sy * 13, 41);
        ch = (h % 17 == 0) ? L'*' : (h % 9 == 0 ? L'.' : L' ');
        attr = A_DMAG;
        return;
    }
    int p = dayPhase();
    if (p == 2) {
        unsigned h = hashW(sx * 3, sy * 7, 9999);
        ch = (h % 13 == 0) ? L'+' : (h % 7 == 0 ? L'.' : L' ');
        attr = A_DARK;
        return;
    }
    float d = 1.0f - fabsf((float)(sy - HORIZON) / (HORIZON + 1.0f));
    ch = rampChar(d * 0.45f);
    attr = (p == 0) ? (g_weather ? A_DARK : A_DCYAN) : A_DMAG;         // 雨天天空更灰
}

// ------------------------- 视口渲染 ----------------------------------
static const float PROJ_X = 104.0f, PROJ_Y = 52.0f;

// =====================================================================
//  高清渲染（26.3 素材）：半块字符=2 像素/格，24 位真彩，16x16 纹理贴图
static float g_titleYaw = 0.8f;              // 标题全景旋转角(高清全景复用)
//  纹理来自玩家自有 Minecraft 26.3 安装(horizon 导出的本地资源)，
//  base64 内嵌(每纹理 ≤16 色调色板 + 16x16 索引)，仅限个人使用。
// =====================================================================
struct HDTex { unsigned char n; unsigned char pal[16][3]; unsigned char idx[16][16]; };
static HDTex g_hdTex[1200];
static int g_nHdTex = 0;
static int g_faceTex[256][3];               // 方块 id → {顶,侧,底} 纹理下标(-1 无)

// @TEXDATA_MARKER@ (gen_textures.py 在此注入 TEX_B64[] 与 FACE_TEX[] 数据)
// 贴图来源：玩家自有 Minecraft 26.3 安装(horizon 本机导出)——仅限个人使用，勿再分发
static const char* const TEX_B64[] = {
    "BI+Pj39/f3R0dGhoaAAAAAABAgIBAgMCAgEBAQEBAQIBAgEBAQEBAQMDAgECAQIDAwICAgMCAgIBAQEBAQEBAAABAAEBAAABAQECAgICAQECAgIBAgEAAAAAAgEBAQABAQEBAQEBAgIDAgMCAAIBAQAAAAIAAAICAgEBAQECAgMDAgMCAgEBAgICAQEBAAAAAQABAQAAAAEBAQEBAgEBAAEBAQAAAAEBAAAAAAEDAQIBAgIDAwIBAgEBAgICAQEBAQEAAAEBAQEBAAABAAECAgIBAAECAgEBAwMCAwIAAAECAgEBAgICAQECAgIAAQICAQEBAQEBAQEBAAAAAAEBAQEBAQICAQAAAQECAQE=",    // 0: 石头 (stone)
    "CrSbkZ9rWJJiUX9WRk01LLSId6l3ZF9ANMmXgePArwABAgEDAQECAQEEAQUBAQYBAgcGAQgDAQEDAwEBAwMCAQcBAQECAgYDAQkDAQcBBQEHAQIBAQUHAQYGAgMCAQEDAgEDAgMHBwIABgECAgEDAQEDBgYCAQMHAQICAQADAQMBAQYGAwEBAQMGBgYCAwMBAwEBAAECBAMHBgYDAQICAQUCAQEDBgYGAwMCAQEDAQYGAgYDAQMGBgMBBQEDAQYGBgACBwEDAQIIAQEDBwMGBgYBBwYBAQMEAwEBAwYEAgQCAwIDAQEBAwECAwEBAgkBAgYGAwECBwMCBgYCAQEBAQgGBgIDBwYBAgYGAQADAQYGAQEAAgICAwEDAQEBAwY=",    // 1: 花岗岩 (granite)
    "CcmXgbSbkbSId6l3ZJ9rWJJiUX9WRl9ANE01LAAAAAABAAIAAgIAAgIDAgMABAUFBAQFBAMEBAQFBQQFAQQBBAQDAwQEBAYEBAIEBwAEBAQGBAUFBQQDAwUFBAYABAQEBAQEAwUFBAQEBAUGAgYFBAUFBAQEBAUBBQQEBgAFBAMDBAUCBAQEBAQEBQcABAQEBAQEBgUEBAMDBAQGAgUEBgYFBAQDAwQEBQUCBQIEBAQEBQUEBAUFBAQEBAYBBQQEBAQEBAQEAgQFBQQGAAQEAQUFBAQGBAQEBAYFBwAEAwMEBAQEBAMDBAUFBAcCBQUEBAUGAgQEBQQEAwMGAgQEBAUEBAQFBQQEBAEEBwYHBwcICAcHBwgHBwcHCAg=",    // 2: 磨制花岗岩 (polished_granite)
    "BouLi6Sior6/wenp6c7Oz3t7ewABAQECAwEBAgIDAQQCAwMBBQACAQEAAgMCBAMDBAIAAwACAwMABQACAQMDBAIBAgMBAwMCAAEDAwIBAAIBAQMCAwABBAIAAwIDAgEBAwMBBAMCAwMDBAACAgECAgMBAgMCAgEEAwMBAAQDAwQABQEBBAIAAQIBAgQDAwMDAQABAgEBBQIBAwMEBAIBBAQBAwUAAwMBAAIDAwABAgQDBAABBAQCAAUAAgQCAgMDAAIFAwMDAAUABAQBAQADAAECAwEDBAEDBAIDAwQBAQIBAQIBAAECBAIAAQMEAwQCAwIBBAEAAAMDAQAEAwMCAQABBAMBAgMDAwQAAQQEAQABAwM=",    // 3: 闪长岩 (diorite)
    "CObi5tnY2bq7wMjJyKmsqXt9g2JlYouNiwAAAAEBAAAAAAABAQEAAAIAAQIDAwEBAwABAgQDAQIFAQEAAQICAQEDAAACBAIDBgEDAQMEBAQDAQMCAwICAgUBAAMEBAIDAAECBAMCAwAFAAEDAgIDAQAABAQCAwEBBgADAQEAAQABAwMEAgECAwYAAgIAAQMAAwEDAQIDBAIGAQQDAwEBAwMCAQADBAIDBQEDAQEDAgIDAQMDAgIAAQUBAQIEBAIBAwMCAQMBAQEGAAMBAAQDAwMAAAMBAgIDBQADAwABAwIEAAMCAQEEAgYAAgMBAwIDAAECBAMAAgIGAAcCAgMDAQEDAgMBAwIDBQcFBgUFBQYGBgUFBgYFBQY=",    // 4: 磨制闪长岩 (polished_diorite)
    "Bn9/f3R0dJycnIqKjmhoaKiqmgABAQIDAwABBAICAAMAAAEAAgUDAAMCAgUDAwQBAAACAQEDAwICAQQBAAACAgMAAAICAQQBAwMCAgUCAwMAAwEAAwUCAgAAAAMDAwMAAQECAwMDAAMAAgMAAQQEAQMCAwADAAIFAgABBAIFAgMDAwMCAAMDAQQBBQIDAwADAwMCAwMBAQIBAgMDAgMAAAIFAwMBAgMDAgAAAAEBBQIDAwMDAwADAAEBBAEFAgIDAwAABAEDAwEABQICAAADAwADAwMCAgMCAgMAAwMAAQADAwEFAgMDAwMDAwIFAwMBAQAAAwMDBAEAAgIDAAMAAAMFAgEDAAEDAAADAAMAAwICAwA=",    // 5: 安山岩 (andesite)
    "CaSlnLSyrIuNnIaIh3x/gHN3c2ptc1pdWoqQkAABAAEBAQEBAQEAAQEAAQIBAwQEBAMDAwUDAwQGBAMHAQMDAwMDAwQEAAgIAwMEBwADBggACAQEAwQDAwgDAwcBAwMDAwUDAggDBAQEBAMHAQQEAwMEBAQDBQMDBAQEBgEDAwMIBAMICAgCAgMEBQcBBAQDBAQEBAUGBQQDAwMGAQMCCAUDAwMDCAgAAAgIBwEDBAMDBAQDAwQEAwMCAwcBAwMICAAIBAQECAgDAwMHAQYDAwMDAwMICAMDCAgFBwEDCAgIAgMEBAQGBAMACAcBAwMDBAQEBAMDCAIEBAMHAQQEBAQICAMDAwMEBAMDBwgGBwcHBwcHBwcGBgcHBwc=",    // 6: 磨制安山岩 (polished_andesite)
    "EElvP0FkOEJkOUVpPEdsPUNmOUZsPT5fNj1eNVF7RkpxQDxcNEBhNz9hNkdtPkRnOg4JBAEBAwgPCgAFAQIJCw8ODwoACggKDQgJCQQJDwEPCQ8LDAICAwMOCgkJAQsICQsMBQAGCgsGCA0PAAMPCQsJDQkNCQkCCQkLCAkJCAIPCgALCQcADgoBDgINCwIDDggKCQMGDQUIDAEJCQYJAAMDAQoPAwsJDAAJAQcDCggJCQoJCQkHCQoJCQ0GDAQKCAANCQ8PAAkIAQYGCQMJAwcKCgAJDQkDBAkLCQ0DAgADDAkBCQAMBgIABg8LCQgLBQkABwUKBgwLBQYFCwoJCwAHCQsGCwoHCQkECQoKAgkJCQkJCwkJDgQIDg4BCQoPCwwAAgIJAA4EAwkLCQwDAgo=",    // 7: 草方块 (grass_block_top)
    "EAAAAFJ9RkhvPkZqPE11QlaDSkRnOj5fNj9gNkdsPUNnOkBhN1SASDlYMUZrPD1eNQEDAgYBAwECAgQBBAUHBAIBBgEDBQABCAUCAQkBBgEKAgAFCwEAAwABBAIMAA0CAAAAAAAOAAAADwAGAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=",    // 8: 草方块 侧面
    "B7mFXJZsSnlVOlk9KYeHh2xsbHRYRAABAQICAAEBAgIDAgIAAgACAQMCAgEEAwIAAQIAAQMDAAICAwACAgIAAgICAwMAAgEFAAIBAwIAAQECAQIAAQIBAgEAAwECAgEDAgUCAQMCAgMBAQIBAwMDAgIDAgICAAACAgIEAgIAAAIAAAIBAgECAgAAAQECAgEDAQECAgEBAQICAQIBAgMCAQECAgIDAgIBAwICAwMCAgICAgAAAgECAQIAAAIAAQMAAAMBAQQCAQICAQEAAgEFAQECAwECAwIDAQIBAQACAgICAgICAAACAQICBgIBAQIDAAMCAAEBAQIDAAIDAgMAAAIBAgIBAQECAAEBAgQCAQECAgEBAgM=",    // 9: 草方块 侧(dirt)
    "EHlVOpZsSrmFXFk9KUIuH3JSOHhUOVxBLGRIMlI7KGVHMG9ONWdnZ0QuH0ozIjAhFgIBAQAAAgkBBwAPAAQCCgIAAQkLAAAMAwACCQABAQMDAgkADQEHBAAIBAcACQMCAAEMAgkBAwcBAAUAAQAIAQABCQABCQEHAAEOCwwAAQQABg0BAQABBAMDBQYABwALCAIAAAAMBgYCAgYBAgsBAAUKAAIIBQELBAEDAAYAAAEBAAYJBQAFAA0KAAEKAAADBAABDQAEAwMAAAAAAgICBAUEAQYCAgMCAQ4BAgEFCQwAAAAAAQEBCgcMAQANAwcAAwAOAQAFAAIFCQAKBgAKAgEABQ4KBwABAQcPAg4AAgUFAQAOAgcPAAMIAQABBAQBAQEACwEGBwwACQEAAAUFBAM=",    // 10: 砂土 (coarse_dirt)
    "BmpEGFI8GFJMEEowGItZIKxlIAABAQIBAQEDAwAAAQMAAwEBAQEEAQIDAwEAAQMAAwEAAQABAAACAQMAAQECAgEFAQEBAAACAAEAAAQDAwABBAMDAAQBAQMBAAUAAQABAwMAAwQBAwMBAAEEAAAAAwMBAAADAQAAAAICAAADAQABAQEBAQAAAQIBAQABAwMBAQEBAQADAQABAQADAwEBAwAAAAADAAMAAwABAQADBAICAQAEBAAAAgMBAAABAAEBAgEBAQAEAQMDAwEAAAECAwECAAEBAwMDAwAFBAABAgEBAwEBAwMDAQEEAgEDBAEEAAEBAQUEAwMCAAEDAQAABQEDAwQBAwMBAQIBAQABAwMBAQA=",    // 11: 灰化土 (podzol_top)
    "EHlVOpZsSrmFXFk9KXVIH040HE0+HGlKH0QuHIeHh0QxHEYvG0I3HFQ2HEg5G2FJHgUKBwsHBwsLCwQEAQ8PDAYBBgQPDQUNCwUFBAYGBgYODQcHDwoFDQgEBAYPDAYPCw0GAg8KDwAPAQcGDwYOAQQBAAEODwENCAgDAQkABA0AAAMBAQABAwMDAAADAAAAAgIAAAAJAAACAgACAgABAAEAAAICAQEAAAEDAQEAAAEBAQAAAQABAAMAAQEAAAADAAABAwAAAwMAAAAAAAICAAEAAQACAgACAQMCAgMBAQkAAQAAAQECAAEJAQEAAwEAAwADAQABAQIAAAAAAAAAAgIAAQAAAAABAQADAgMAAgEBAQADAgADAAMCAgABAAABAQEAAgEBAAkAAQEAAAEBAAM=",    // 12: 灰化土 顶(podzol_side)
    "Bm5tbWFhYaamplJSUrW1tYiHiAABAgIDAQECBAIFAQUEAgUBAgQFBQMEBAIFBQMBBQAFAQIFAgABAgUFAgABAwEFAAEBBQABAQUABQABBQIFAQMDAAEFBAIBBQEBBAICAgUBBAACBAUFAAEDBQUEAgUABQIFAQUCBQUAAQEAAgUAAQQFBQAABQUAAQUEAgEABQEFAAEEAgAAAQUEBQUFAQEDAAEEAgUABQAABQUBAAEFAgEFAAUABQEBAwEAAAEDAgIEBQAAAQEABQQCAQEDBQQEBQAFBAIAAQQCBQIAAQUFAAUBBAIFBQECBQAFBQABAQUAAgIFAAUAAQAFBQABAgUBAQEFAQEABQABAAEBBQQCBQA=",    // 13: 圆石 (cobblestone)
    "C2J5QVJdOaamplptQXqPVXOFUmFhYYiHiLW1tW5tbVJSUgABAgIDAQEDBAUABgcIAgUBAggHBwEDBAUABwEGBwkHBgIHAgkBBQAAAwkBAQEHCQYGBwkDAQcDBwkBAAUAAQEKCQYBAQcGAwYGBwUFBQADCAEEBQcCCQYKBwIABwADBwIHAQACBwcJAwEBBwcJAQIHBwEBAQcJAQUFAAEJBwYHCQEBBAUAAQAHAAUAAwYKCQEDBQMAAAkJBwcDAAEDAAEHCQAAAwEBAQEJCQMBAAUCBwEBAwEDAAQFAQYBBwICBwEDBAUJAQQFAAUJBgcHCQcABAAHBwEFAAkHBwkBAQcJBwUHCQcJAQkHBwkGAQcAAQEHBgYJAwEBAQYGBwgCBwA=",    // 14: 苔石 (mossy_cobblestone)
    "Bufku9rPo+PbsNXEltG6iu3rywABAQIBAwIBAgEDAgECAwIDAQEDAQMDAgQDAAEFBAEAAgEEAwMAAQEBAQEDAQMDAQECAgMBAwIDAgIDAgEDAQEDAQUBAwIBAgECAQEDAQECAQMBAQICAgEDAQIDAQEDAQMAAQMDBQMBAwMEAQEDAQMBAwEBAwEBAwEDAwMBAAEDAwECAQECAwQDAgMBAgEDAQABAwEBAQMDAQQBAwEBAgMBBAECAQMBAgEBAgEEAwECAwMBAQIBAwECAgMDAwEDAQMBAwIDAgEDAAUCAQMDAQICAQIBAgQBAgECAQIBAQMBAQIBAgUCAgECAQIBBAIBAQIBAgECAgECAQMBAQIBAgE=",    // 15: 沙子 (sand)
    "BtJ1K79nIctuJLJgH6xXEtl7MAABAQIBAwIBAgEDAgECAwIDAQEDAQMDAgQDAAEFBAEAAgEEAwMAAQEBAQEDAQMDAQECAgMBAwIDAgIDAgEDAQEDAQUBAwIBAgECAQEDAQECAQMBAQICAgEDAQIDAQEDAQMAAQMDBQMBAwMEAQEDAQMBAwEBAwEBAwEDAwMBAAEDAwECAQECAwQDAgMBAgEDAQABAwEBAQMDAQQBAwEBAgMBBAECAQMBAgEBAgEEAwECAwMBAQIBAwECAgMDAwEDAQMBAwIDAgEDAAUCAQMDAQICAQIBAgQBAgECAQIBAQMBAQIBAgUCAgECAQIBBAIBAQIBAgECAgECAQMBAQIBAgE=",    // 16: 红沙 (red_sand)
    "CGRbW4mBfpaOjnJraZeXl4F/f7GiorCurgABAgMDBAUEAwUDBQUEBQMEBQUDBQUBAwUDAAUBAQEEBQUDAAEDAQEEBQUBBAMBBAUFAQUBBQMEBQUEAwUBBQUDAQUGAgMDBQUFAwAFBAEFAAUDAgADAQEEBQcEBAUFAwEDAAIFBQcEAwQEAQADBQUEBAEFBAEEBQUBAwMFBQQBBAEEBQMFBQEBAwAFBAcDBQUBAwMHBAUDBAUBBQUDAQUDBQEEBAEDAAUEBQMBBQQABQUEAQEEBwUDAwEFBQQFAwUDAQUFBQUEAQYCAwQEBQQBAQMABQQFAQUCBQUFAwQFAQQBBQEBAwMFAgEBAwABBAMFBgIDBQUFAQUBBQMFAwU=",    // 17: 沙砾 (gravel)
    "BpSZpJqjs6yuva+51qGnsZyhrAABAgMCBAQCBAEEBAQCBAAEAgQABAQBBQEEBQIEBAUEBAQFBAEFAQECBAQFAwUEAgUFAQIBAgMCBAQCAAUBBAQEAQQEAgEEBAUFAAQEBAEFBAQEAgAFAQECBAQEAQABAQEABQECBAIEBQQDAQAEBAQCBAEEBAEEBAQABQUEBAIBBAEDBAUFBAEBBQQCAgMFBAQFBQUCBAABAgQBBAQFAQQFAgECAgEBAAQCBAUBBAIFBQIEAQEDAgQFBQEEBAIEBAAFAQUCBAQCAQQEBQICAwIEAQUEAgICAQIEAgIEAQIBBAUEAgEBBQUEAwQFBQABBAMCBAECBAQEBAQBBAQEBQQ=",    // 18: 黏土块 (clay)
    "BWNjYzMzM1dXV5eXlyIiIgABAQEBAgMAAgMCAQECAQIBAAADAAMAAwEDAwAEAQIBAQQBAQQBAQEDAQICAgMCAAIDAAACBAIDAgIBAQEBAQIEAQMBAQEBAgEBAAMDAAABAQICAgECAgEBBAICAQEEAQMDAAIAAwMAAgADAwADAQQCAgIBAgICAQEEAQECAQACAAMDAgEBAgIAAwMAAwMDAwIBAQQBAgECAQACAQEBAwAAAAMBAAMDAQQBAwMDAAEBBAICAgEBAgADAwIAAAMDBAIBAQEAAgEBAAMBAQEBAQIAAwADAgQCAQEBBAECAAMDAAACAQECAQECAAMDAgEBAgEEAQEEAwMAAQIABAEBAgA=",    // 19: 基岩 (bedrock)
    "CS9ZrSpQmyhMkzNhuzNfuTRivjRhvD925D1z3gABAQECAgIBAQEBAQADBAUCAgICAQEBAQEBAgICAgICAQECAgICAgIBAQAAAAECAgECAgIBAAABAQEAAAEBAQECAgEBAQICAgIBAgICAQEBAgIBAgEBAAEBAQABAQICAgABAQEBAQEBAQEBAQYDBwAGBAYBAQEAAQEBAQEBAQAABwcGAAMHBgABAAEAAAEBBgICAgICAgICAgICAgIBAgIBAgICAgECAgIBAQABAQEBAgICAgICAgICAgICAgICAQICAgICAgICAgICAQICAgIBAgICAgEBAQEBAAABAgECAgICAgICAgEBAAcHBAABAgEAAQEGCAgAAQEAAQEBAQE=",    // 20: 水 (water_still)
    "Co+Pj39/f3R0dGhoaFxcXCUlJTk8NjY2Ni4uLklLPwAAAAABAgIBAgMCAgEBAQEBAQIBAgEEBAQBAQMDBAECAQIDAwIEBQYHBAIBCAcBAQEEAgIBCAYHCQgFAQECAgICBQcCAgIECAUFBAICAgEBAQAAAQIBAAAAAgIEBAMCAAIAAQIEAgICAQIGCAYEAQECBAIEBQYIBAEBBAYJAQAAAAIBBQYJBwgBAgECAgIBAgEAAgQIBwQCAgAAAQEEBAEDAQACBAQBAgECAgIEBQYDAQEEBAIEAQECAQQEAgICAgEEBQkHBQUAAAQJBgUCAwMAAgQGBQQCAgIEBwUEAgIBAQICAgEBBwgBAQQBAQEAAAEBAgICAQACAQAAAQECAQE=",    // 21: 煤矿石 (coal_ore)
    "CY+Pj39/f3R0dGhoaHdnT4h0Va+Od9ivk+LAqgABAQEBAgIBAgMCAgICAAABAQIDAwEBAAABBAUFBAECAQIFBgUCAQMCAgEFBgEBAQEFBgcAAQIDAwMCAQECAgICAAAAAgMDBQUGBgUDAwIBAQABAQUGBwcIBwYBAgUGAAIBAQAAAAYHBwABAgEAAAECAgEDAwIAAAABAgMDAQEBAAADBQYDAwIBBAUGBAIBAgEABAYGBwcAAQAGBwAAAAEDAQAABwgAAwIBAAABAgICAQEBAQAAAQABAQEEBQABAAECAwIFBgACBAUGBwcGBQIABQYCAQABAgAGBwgGAAABAQAFBAIBAQEBAAAAAAEBAQEBAAABAQICAQEAAAECAQE=",    // 22: 铁矿石 (iron_ore)
    "Co+Pj3R0dH9/f2hoaJxwIFxcXOudDvzuS6Kiov//tQAAAAABAQECAQMBAQICAgICAgECBAICAwICAgMDBQIBAgEDAwADBQQDAQEFBQQEAgIAAAIDBQQGBAECBQQGBAEBAgIDBQQGBwQDAAAGBggCAgACAwYHBwkGAQEDCAgBAAECAgAIBgcGBAgBAQICAgIBAQMDAQgGCAgCAQEBBgQCAAMEBgAIBAgAAAICAwICAQIBBgcIAggAAAIFBQUDAAIDAAgIAAEDAwEFBAQGAwMBAgIDAwMAAAIDBAYGCQcEAwIBBAQGAQIEAQgGBwcICAEABAYHCQcACAECBAYIAQEAAgEIBgcAAgICAggIAAAGAAICAgAIAgEBAgAAAgIBAgI=",    // 23: 金矿石 (gold_ore)
    "Co+Pj39/f3R0dGdnZx7Q1nfn0SOWmI2tsdX/9qKiogABAQABAgIBAgMCAgEAAAABAQIBAwAAAAABAQIDAwIBAQIDAwQAAQMDAgIDBQYBAQAAAAEHAAMFBgcAAQcAAgICAQEBAgMDAAcBAgEAAgEBAQABAgMIBQMBAggFAgMCAAICAAgFBAQGBwEEBgEBAQEAAwMABwkHBwMDAAcBAAkJAwUEBwABAgMIBQIBAQEAAgEHBwEDAQIFBAYGBwAJCQEDAQIBBAIDAAcHAAMDAgICAQEBAQEAAAAAAgMFBgAAAQECAAMDAQACBQgFBAQGAAIAAAcFBgMCAQkGBAcHAAEBAQICBwAAAAEBAAcBAgICAQEBAQEBAQIAAQEBAQEBAAA=",    // 24: 钻石矿石 (diamond_ore)
    "DI+Pj39/f3R0dGhoaFJrUNn/6xfdYgB7GDdbPkHzhByYKRfFRAAAAAABAgIBAgMCAgEBAQEBAQQEAQAAAAABBAQDAgECAQQFBgICAQECBAUGAQEBAQEBBgcBAQQBAAAGBwACAgICAQEBAAQIAQEAAAAAAgEBAQABAAAJCQoEAgIDAgMCAAIBAwgJBQcKCAECAQEEBAECBAQICQcKCwgEAgIEBQYBBAUGAQsKAAACAgEBAQYHAgEGBwAAAAEBAAEEBAMAAAEDAAIBAQABAwEJCQgDAgICAQEBAQEBAAEHCQUHCgEBAAECAgIEBAECBwsHCgsCAwIAAAEEBQYBAgIICgAAAgIAAQICAQYHAAEDAAABAQAAAAEBAQEAAAICAQAAAAECAQE=",    // 25: 绿宝石矿石 (emerald_ore)
    "DpOMjH9/f3R0dGhoaGlcXJYGBsoHB/8AAP1eXsYEBJcDA/+Jib+Tk/ccHAAAAAABAgIBAgMCAgEBAQEBAQIBAgEBAQEBAQMDAgECAQIDAwIDBAQCAgIBAQEBAQEBAQIDBQUFAwMCAgECAgICAQIGBQYHCAkKAQIEAgEBAQACAAkHCwcMAAEBBg0CAAIBAQEADAwMAAIBAgEAAQECBAQDAgMCAgEBAgQEBAEBAg0IBQABAQAABQYFBggNAgEFDQEBAQAAAAEMCAsNDAEDAQIBAgIDAwIBAgwMDAICAQEBAwMEBAQBAQEBAAABAAECAgUNBg0FBAEBBg0AAwIAAAEACAsMAAICAQAAAgIAAQICAQAMAAEBAQEBAAAAAAEBAQEBAQICAQAAAQECAQE=",    // 26: 红石矿石 (redstone_ore)
    "Do+Pj39/f3R0dGhoaFxcXBhVvSBZixZEjRA0vaKiohBErERv3GmV9BA0nAABAQABAgIBAgMCAgEAAAABAQMEBAMCAAABAQMEBAECAQIFBgUHAwQEAgIACAcBAQABAAkACgIHCwABAQkAAgICAQECAgQEAgABBAQAAgEBAQABAwQFCgEBAwYIAgMCAAIBBAgLDAsHAAELDAAAAQECCgsJCQkABAMDAQkCAAABAAsMCQABAwoEBQcHAQQEAgEJCQEDAQMKBQsLBwMKAwMDAQMDCgICAwgLDAACCwYBAQEHDQ0BAQAJCQABAAwLAQECCQkADQMDBwsLAwkICwAAAAECCwwFAQsMCAkCCQkBAQICAQULBwkBCQkBAgICAQEBAQEACQkBAQEBAQEBAAA=",    // 27: 青金石矿石 (lapis_ore)
    "CV9KK0w9JnRaNriUX6+PVcKdYn5iN5Z0QZ+ETQABAAIAAQAAAgEAAAEAAAABAwMDAwQDBAUEBAMDAwMBAAMGBgcHCAcICAgIBwcFAAADBgUFAwMDAwQDAwMHAwAABAcDBAQEBAQEBAQDCAQAAQMIAwQHBwgIBwcEAwcEAQAEBwQEBgQEBAQHBAQHAwAABAgDBAcECAgECAQDCAQAAAQIAwQHBAgHBAcEAwcEAAEECAMEBwQEBAQIBAQHBAEABAcDBAcHBgcICAQDCAQAAAQIAwQEBAQEBAQEAwcEAAEDCAMDBAMDAwMDBQMHBAEAAwgHCAcHBwcHBwcHBwMAAAMDAwQEAwQEBQQEAwMDAAABAAAAAQAAAgEAAAECAAA=",    // 28: 橡木原木 (oak_log_top)
    "BnRaNkw9JpFxQjgrGF9KK5h4SQABAgAAAwIAAAMAAgECAAQAAQUEAAMFBAADAAIBAAAEAAMEBAADBQQAAQABAQAABAIDAAQAAQAEAAQAAwEAAgQCAQAEAAMABAUEAAQAAQIAAgABAAIBAAEFBAIBAAECAAQAAQACBAQAAgACAAABAgAEAAMAAgAEAgAAAgQABAIAAAEDBQAABAIABAIEAgQCAAAAAQUAAAQAAAQCAQIAAwAAAAACAAQAAwAEAAECAAMAAAEAAgAEAAMFAAADBQABAAUBAAACBAIDBQQAAwAABAAFAAEAAgAAAQIEAAEAAAAAAgABAgAAAgMAAQABAQIAAAIAAQIBAAIBAAEAAAECAAQ=",    // 29: 橡木原木 顶(oak_log)
    "B7iUX6+PVcKdYpZ0QZ+ETX5iN2dQLAABAAICAgICAAICAgICAAMAAAEBAwQBAAAAAQEAAAQEAQAAAAEAAQQEBAQBAQAAAwMFBQMDBQYGBQUGBQYGBQYAAgQCAgICBAICAgABAQQAAQAAAQQBBAMEAQEAAAAAAQQEAQABAQEDAAAAAQEEBAQGBgUFAwUGBgYGBQUFAwUGAAICAAEBAgICAgICAgIABAABAAAAAAEEBAQBBAEEBAMCAAEBBAQEBAEBAQEEBAAEBgYFAwMFBgYGBQMFBQYGBgIEAAICAAAEAgICBAIAAgIBAQAABAQBBAQAAAEAAQEBAQQEAQABBAMAAAEEBAQEBAYFBQYGBQMDAwUGBQYGBgY=",    // 30: 橡木木板 (oak_planks)
    "BSQ9GAAAAEFzKzVeIypIHAAAAQIBAwMBBAQAAwEBAgQDAQEBAAAEAwEDBAMBAgMCAQEEBAEDAwQCAQMBAQICAgEDBAAAAQIDAgABAQEBAgEDBAMEAQEDAgEBAQADAwEBAwMEAQECBAAAAAEBAAQDAQQEAQACAwIDAQQEAQMDBAIEAAABAgICAQAABAMBAgQDAgMBAAACAwMBBAMEAwEDBAIBAQEAAAAEAwEDAwMBAgMBAwMBAAEDAwQCAQMBAQECAgQAAAEBAQIDAgEEAwEBAQQDAwEDAwEBAgEAAAQCAQIDAgECBAAAAQEAAQMCBAMCAgECAwIDAQEEBAEBAgMCAQMBAgICAQEAAAAEAQECAQM=",    // 31: 橡树树叶 (oak_leaves)
    "CFU6H0QzIVpEJIJhOnpaNIhlOWFLLnBSLgABAAIAAQAAAgEAAAEAAAABAwMDAwQDBAUEBAMDAwMBAAMCAgYGBwYHBwcHBgYFAAADAgUFAwMDAwQDAwMGAwAABAYDBAQEBAQEBAQDBwQAAQMHAwQGBgcHBgYEAwYEAQAEBgQEAgQEBAQGBAQGAwAABAcDBAYEBgYEBwQDBwQAAAQHAwQGBAYGBAYEAwYEAAEEBwMEBgQEBAQHBAQGBAEABAYDBAYGAgYHBwQDBwQAAAQHAwQEBAQEBAQEAwYEAAEDBwMDBAMDAwMDBQMGBAEAAwcGBwYGBgYGBgYGBgMAAAMDAwQEAwQEBQQEAwMDAAABAAAAAQAAAgEAAAECAAA=",    // 32: 云杉原木 (spruce_log_top)
    "BjsnEzEeC00zFy4WCC4cClU6HwABAgAAAwIAAAMAAgECAAQAAQUEAAMFBAADAAIBAAAEAAMEBAADBQQAAQABAQAABAIDAAQAAQAEAAQAAwEAAgQCAQAEAAMABAUEAAQAAQIAAgABAAIBAAEFBAIBAAECAAQAAQACBAQAAgACAAABAgAEAAMAAgAEAgAAAgQABAIAAAEDBQAABAIABAIEAgQCAAAAAQUAAAQAAAQCAQIAAwAAAAACAAQAAwAEAAECAAMAAAEAAgAEAAMFAAADBQABAAUBAAACBAIDBQQAAwAABAAFAAEAAgAAAQIEAAEAAAAAAgABAgAAAgMAAQABAQIAAAIAAQIBAAIBAAEAAAECAAQ=",    // 33: 云杉原木 顶(spruce_log)
    "B4JhOnpaNIhlOWFLLnBSLlpEJFU6HwABAAICAgICAAICAgICAAMAAAEBAwQBAAAAAQEAAAQEAQAAAAEAAQQEBAQBAQAAAwMFBQMDBQYGBQUGBQYGBQYAAgQCAgICBAICAgABAQQAAQAAAQQBBAMEAQEAAAAAAQQEAQABAQEDAAAAAQEEBAQGBgUFAwUGBgYGBQUFAwUGAAICAAEBAgICAgICAgIABAABAAAAAAEEBAQBBAEEBAMCAAEBBAQEBAEBAQEEBAAEBgYFAwMFBgYGBQMFBQYGBgIEAAICAAAEAgICBAIAAgIBAQAABAQBBAQAAAEAAQEBAQQEAQABBAMAAAEEBAQEBAYFBQYGBQMDAwUGBQYGBgY=",    // 34: 云杉木板 (spruce_planks)
    "ByAwIAAAABIbEiQ2JCM1IxQeFA8XDwABAAIAAQMEAQABBAEBAAMFBAEAAQQEAQYABgEEAwUDBAEGAAYBBAEAAwAAAgABAwEBAAMAAQEDBQMFAwABBAEBAwUDBQMAAgADAQYABgEEAQEBAwEEAQABBAEAAwABAQEGAQEEAQYABgEDBQMFAwEAAgABAQEAAwABAQEDAQEBAQABBAEDBQMFAwEGAQEBBAYABgEEAQEDAQEAAgABBAEAAwABAQEGAQEEAQABBAEBBQMFAwEAAgAEAQYABgEEAwEDAQEEAQABBAEAAwABAQYAAQEEAQYABgEDBQMFAwACAQQBAQEAAwABBgEDAQQBAAYBBAYDBQMFAAIAAQQBBgA=",    // 35: 云杉树叶 (spruce_leaves)
    "Cv///+vr55mWglFPR9fBhci3etfLjaWUZ66fdriodQABAgEBAgIDAwIBAwABAQAABAQEBAUEBQYFBQQEBAQBAgQHBwgICQgJCQkJCAgGAgEEBwYGBAQEBAUEBAQIBAMCBQgEBQUFBQUFBQUECQUCAwQJBAUICAkJCAgFBAgFAQMFCAUFBwUFBQUIBQUIBAECBQkEBQgFCQkFCQUECQUAAAUJBAUIBQkIBQgFBAgFAAAFCQQFCAUFBQUJBQUIBQEBBQgEBQgIBwgJCQUECQUCAgUJBAUFBQUFBQUFBAgFAgMECQQEBQQEBAQEBgQIBQMDBAkICQgICAgICAgICAQDAgQEBAUFBAUFBgUFBAQEAQEAAwICAQEAAAABAgIDAwA=",    // 36: 白桦原木 (birch_log_top)
    "CPDu697T1djYzv///76+rmBeVDY0Ku7x6gAAAQICAAAAAgEAAAICAAACAQAAAAADAwMAAgEBAQIAAwMDAQECAAMAAAAAAgADAwMDAgQFBgYFAgADAwMDAgMCAAACBAUFBgUCAwMAAgUEBQUCAgACAQECAAICAgUGBgUEAAACAQEAAwMDAAAHAgQCAQIDAwMDAwMCAgEHBwACAwACAgADAwcHAwMDAwcDAwMDAAEBBwcHAwMDAAACAgACAgADAwMDAAAAAgEBAwMAAgADAwMDAAMDAwMHAwMAAgEBAgAAAgIAAAMHBwIEBQYGBAAAAwMDAAIBAQIFBgYGBgYFAgICAwMDAAUFAgQFBQACAgUAAwMDAAECAgACAgA=",    // 37: 白桦原木 顶(birch_log)
    "B9fBhci3etfLja6fdriodaWUZ56LYQABAAICAgICAAICAgICAAMAAAEBAwQBAAAAAQEAAAQEAQAAAAEAAQQEBAQBAQAAAwMFBQMDBQYGBQUGBQYGBQYAAgQCAgICBAICAgABAQQAAQAAAQQBBAMEAQEAAAAAAQQEAQABAQEDAAAAAQEEBAQGBgUFAwUGBgYGBQUFAwUGAAICAAEBAgICAgICAgIABAABAAAAAAEEBAQBBAEEBAMCAAEBBAQEBAEBAQEEBAAEBgYFAwMFBgYGBQMFBQYGBgIEAAICAAAEAgICBAIAAgIBAQAABAQBBAQAAAEAAQEBAQQEAQABBAMAAAEEBAQEBAYFBQYGBQMDAwUGBQYGBgY=",    // 38: 白桦木板 (birch_planks)
    "BURYLQAAADhHJUxkMlt5PQABAQIAAQEBAgIAAQIBAgIBAgMAAgIBAgEAAwEBAQACAQEAAgIBAAIBAQECAgEBAgADAQEAAQMAAQECBAMCAQEAAgAEAwIBAQIBAAMBAQIBAQIBAAIBAQICAwABAQICAwEBAgEBBAMBAAABAgEBAAABAgIAAQMAAAEBAwACAQEBAQEAAAEBAgECAQQDAQEBAgACAQECAQEAAgIBAwABAAIDAQECAgABAwABAQACAgIAAQECAQAEAQEBAwMBAgECAQEAAgIBAQECAQACAgECAgMBAwABAgECAgMBAgEBAQMEAQIBBAMCAQAEAQEDAwEBAQMBAQMAAAEBAQIBAAICAQA=",    // 39: 白桦树叶 (birch_leaves)
    "CX1dJmNYIEA2Ej4wE7iHZKp5VL+Oa5dqRJ9xSgABAgEBAgMDAgIBAgABAQAABAQEBAUEBQYFBQQEBAQBAgQHBwcHCAcICAgIBwcGAgEEBwYGBAQEBAUEBAQHBAMCBQcEBQUFBQUFBQUECAUCAwQIBAUHBwgIBwcFBAcFAQMFBwUFBwUFBQUHBQUHBAECBQgEBQcFCAgFCAUECAUAAAUIBAUHBQgHBQcFBAcFAAAFCAQFBwUFBQUIBQUHBQEBBQcEBQcHBwcICAUECAUCAwUIBAUFBQUFBQUFBAcFAwMECAQEBQQEBAQEBgQHBQMCBAgHCAcHBwcHBwcHBwQCAgQEBAUFBAUFBgUFBAQEAQEAAgMCAQEAAAABAgIDAgA=",    // 40: 丛林原木 (jungle_log_top)
    "CVlGGmhOIH1dJlA/FkA2Ej4wE1RNGnZmJmNYIAABAgIAAwMDAwMBAQEAAAAAAAAEBAAABAAAAAQFBQQEBAQEBgcIBAUFBAQAAAQCAQEBAAABAQICAAMAAwMDAwAEAAEBAAAABAQEAAYIBwYAAAAAAwMDBggGBAQFBAUFBQEBAAEAAAMDAwMAAAACAgEEBQQFBQUAAQEABAMDAwMAAAABAgIABAQFAQICAAAAAAQEAwMIBwgGBAQDAwMEBQUHCAgAAAABAQEBAQAGCAgHAAQEBQUEBAMDAAQDBQQBAQQEAAACAQEBAAYGAAQEBAQBAwYIBgYAAwMEBAQAAAABAAAEBAQFBQABAQQBAQAAAAABAQAEAwMDAAAAAAMDAwM=",    // 41: 丛林原木 顶(jungle_log)
    "B7iHZKp5VL+Oa5dqRJ9xSnhUN2hGLwABAAICAgICAAICAgICAAMAAAEBAwQBAAAAAQEAAAQEAQAAAAEAAQQEBAQBAQAAAwMFBQMDBQYGBQUGBQYGBQYAAgQCAgICBAICAgABAQQAAQAAAQQBBAMEAQEAAAAAAQQEAQABAQEDAAAAAQEEBAQGBgUFAwUGBgYGBQUFAwUGAAICAAEBAgICAgICAgIABAABAAAAAAEEBAQBBAEEBAMCAAEBBAQEBAEBAQEEBAAEBgYFAwMFBgYGBQMFBQYGBgIEAAICAAAEAgICBAIAAgIBAQAABAQBBAQAAAEAAQEBAQQEAQABBAMAAAEEBAQEBAYFBQYGBQMDAwUGBQYGBgY=",    // 42: 丛林木板 (jungle_planks)
    "CwAAACdDGjBTHzVeI0BxKztVCE53FkNhCUJfCFOHJk97GgAAAQIAAgEDAAQDBAQBAQIDAwECAAIDAgMDBAQAAgIBBAIDAwAAAwMCAAAAAAACBAIEAwMAAAICAAAAAgMFAAQEAwMAAgIBAgAAAgUGBgIDAwAAAwMBAgAAAAAFBgYEAAAABAQCAwAAAgICAAMEAgQAAAQCBQcAAwMBAgACBAMEAAIECAkKBAQCAwAAAAQEBAIBBAUKBgQDBAMAAAIABAACAgIFBgYDAgQAAAIBAwMDBAIABAAAAwMBAwACAQECBAQEAAAAAwADAwIAAAACBAMDBAAAAwIAAAAAAAACAAQEAwQAAAMBAwAAAAQEAgMABAQAAgACAQIDAAMEAwQDAgA=",    // 43: 丛林树叶 (jungle_leaves)
    "C2liWVdSSVBMREtHPrpjN61dMsJtP49MKplQK6BWMEVBOgABAgEBAgIDAwIBAwABAQAABAQEBAUEBQYFBQQEBAQBAgQHBwgICQgJCQkJCAgGAgEEBwYGBAQEBAUEBAQIBAMKBQgEBQUFBQUFBQUECQUCAwQJBAUICAkJCAgFBAgFAQMFCAUFBwUFBQUIBQUIBAECBQkEBQgFCQkFCQUECQUAAAUJBAUIBQkIBQgFBAgFAAAFCQQFCAUFBQUJBQUIBQEBBQgEBQgIBwgJCQUECQUCAgUJBAUFBQUFBQUFBAgFAgMECQQEBQQEBAQEBgQIBQMDBAkICQgICAgICAgICAQDCgQEBAUFBAUFBgUFBAQEAQEAAwICAQEAAAABAgIDAwA=",    // 44: 金合欢原木 (acacia_log_top)
    "BmliWVhTSXtzaFBLQFtVTY2EdwABAgAAAwIAAAMAAgECAAQAAQUEAAMFBAADAAIBAAAEAAMEBAADBQQAAQABAQAABAIDAAQAAQAEAAQAAwEAAgQCAQAEAAMABAUEAAQAAQIAAgABAAIBAAEFBAIBAAECAAQAAQACBAQAAgACAAABAgAEAAMAAgAEAgAAAgQABAIAAAEDBQAABAIABAIEAgQCAAAAAQUAAAQAAAQCAQIAAwAAAAACAAQAAwAEAAECAAMAAAEAAgAEAAMFAAADBQABAAUBAAACBAIDBQQAAwAABAAFAAEAAgAAAQIEAAEAAAAAAgABAgAAAgMAAQABAQIAAAIAAQIBAAIBAAEAAAECAAQ=",    // 45: 金合欢原木 顶(acacia_log)
    "B7pjN61dMsJtP5lQK6BWMI9MKohHKAABAAICAgICAAICAgICAAMAAAEBAwQBAAAAAQEAAAQEAQAAAAEAAQQEBAQBAQAAAwMFBQMDBQYGBQUGBQYGBQYAAgQCAgICBAICAgABAQQAAQAAAQQBBAMEAQEAAAAAAQQEAQABAQEDAAAAAQEEBAQGBgUFAwUGBgYGBQUFAwUGAAICAAEBAgICAAICAgIABAABAAAAAAEEBAQBBAEEBAMCAAEBBAQEBAEBAQEEBAAEBgYFAwMFBgYGBQMFBQYGBgIAAAICAAAEAgICAQIAAgIBAQAABAQBBAQAAAAAAQEBAQQEAQABBAMAAAEEBAQEBAYFBQYGBQMDAwUGBQYGBgY=",    // 46: 金合欢木板 (acacia_planks)
    "BjBTHwAAAD9vKiZBGDdhJS9THwABAgIBAQEBAwEBAgEDBAQDAQAEAgEAAwEBBAIEAQQAAQMBAQEEBAABAQEFAAEDAQABAwQBBAABAgIBAQMDAQIEAQACAgEBAgQAAQMBAAQCAQEBAAQBAAQBAQMBAQUCBAEEBAEBAQQCBAMBAAIBAQEBBAABAgEBAgIAAQQCAQIABAABBAIEAQQAAQECAQECBAQDAQAFAQEBAQAAAgIBAQABAQMDAQECAgMAAgQAAQMBAQQAAQMBAAQCAwMBAQMBAQQCBQEBAwEBAQMBBAMBAAIBBAQCAAEDBAEBAgIAAQQCAQEAAgQBAAICAQQAAwECAQQBAQECAQEABAEBAQEAAwQ=",    // 47: 金合欢树叶 (acacia_leaves)
    "CzMnFT8xHUo4HikgETAlE08yGEkvF1M4GjAeDjokET4pEgABAgECAQMBAQIAAQECBAAEBQUFBQYFBgcGBgUFBQUBAgUICAkJCgkKCgoKCQkHAgEFCAcHBQUFBQYFBQUJBQMBBgkFBgYGBgYGBgYFCgYCAwUKBQYJCQoKCQkGBQkGAQIGCQYGCAYGBgYJBgYJBQQBBgoFBgkGCgoGCgYFCgYCAQYKBQYJBgoJBgkGBQkGAgQGCgUGCQYGBgYKBgYJBgEBBgkFBgkJCAkKCgYFCgYDAgYKBQYGBgYGBgYGBQkGAAMFCgUFBgUFBQUFBwUJBgACBQoJCgkJCQkJCQkJCQUBAQUFBQYGBQYGBwYGBQUFBAAEAgEBAwIBAQMBAgQCAQA=",    // 48: 深色橡木原木 (dark_oak_log_top)
    "Bj8xHTAlE0o4HikgETMnFVhEKAABAgAAAwIAAAMAAgECAAQAAQUEAAMFBAADAAIBAAAEAAMEBAADBQQAAQABAQAABAIDAAQAAQAEAAQAAwEAAgQCAQAEAAMABAUEAAQAAQIAAgABAAIBAAEFBAIBAAECAAQAAQACBAQAAgACAAABAgAEAAMAAgAEAgAAAgQABAIAAAEDBQAABAIABAIEAgQCAAAAAQUAAAQAAAQCAQIAAwAAAAACAAQAAwAEAAECAAMAAAEAAgAEAAMFAAADBQABAAUBAAACBAIDBQQAAwAABAAFAAEAAgAAAQIEAAEAAAAAAgABAgAAAgMAAQABAQIAAAIAAQIBAAIBAAEAAAECAAQ=",    // 49: 深色橡木原木 顶(dark_oak_log)
    "B08yGEkvF1M4GjokET4pEjAeDikaDAABAAICAgICAAICAgICAAMAAAEBAwQBAAAAAQEAAAQEAQAAAAEAAQQEBAQBAQAAAwMFBQMDBQYGBQUGBQYGBQYAAgQCAgICBAICAgABAQQAAQAAAQQBBAMEAQEAAAAAAQQEAQABAQEDAAAAAQEEBAQGBgUFAwUGBgYGBQUFAwUGAAICAAEBAgICAgICAgIABAABAAAAAAEEBAQBBAEEBAMCAAEBBAQEBAEBAQEEBAAEBgYFAwMFBgYGBQMFBQYGBgIEAAICAAAEAgICBAIAAgIBAQAABAQBBAQAAAEAAQEBAQQEAQABBAMAAAEEBAQEBAYFBQYGBQMDAwUGBQYGBgY=",    // 50: 深色橡木木板 (dark_oak_planks)
    "BSdDGgAAAEBxKzVeIyxLHQAAAQIBAwMBAwIEAgEBAgQDAQEBAAAEAwECAwIBAgMCAQEDAwEDAwQCAQIBAQICAgECBAAAAQIDAgABAQEBAgECAwIDAQEDAgEBAAEDAwEBAgICAQECBAAAAAEAAAQDAQMDAQACAwIDAQMDAQMDBAIEAAABAgICAQAABAIBAgQDAgMBAAACAwMBAwIDAgADBAIBAQEAAAAEAwECAgIAAgMBAwMBAAEDAwQCAQIAAAACAwQAAAEBAQIDAgEDAwABAQQDAwEDAwEBAgEAAAQCAQMDAgECBAAAAQEAAQMCBAMCAgECAwIDAQEDAwEBAgMCAQMBAgICAQEAAAQDAQECAQM=",    // 51: 深色橡树树叶 (dark_oak_leaves)
    "B4uJi5yZnFpZWn9/f3h2eGptamNjYwABAQEBAQEBAQEBAQAAAAIBAwADAAAAAAADAwMDAwACAQADAAMDAwMDAwAABAMDAgEDBAMAAAMEAwADBAMEBAIBBAUEBAMAAwMEBAMEBQMCAAQFAwMEBAQEAwAEBQMEAgUFBQUFBQUFBQUFBQUFBQIGBgICBgYCAgIGBgYGBgYGAQEBAQEBAAIAAQEBAQEBAQQAAAAAAwMCAQADAAAAAAMAAwMAAwMEAgEDBAAEAAMDAwAAAwMEBQIBBAMEAwMDAAMDAwMEAwQCAAQEAwADBAQEBAUEBQUEAgADAwQEAwMEBQUFBQUFBQIFBQUFBQUFBQYGBgYGBgICAgIGBgYGBgY=",    // 52: 石砖 (stone_bricks)
    "DIuJi5yZnGJ5QXOFUnqPVVJdOX9/f1ptQVpZWnh2eGptamNjYwABAgMDBAQDAgEEBAADBAUBBgAHBAMEAgAGBgYGAgIHAQAGBwMCAwIGBgMABwYCCAEGCQYHAAMJBgAGCQYJBwgBCQIJCQYCBgYCAwYJCgYIAAkHAgYJCQkCAwIHBwYJBQkKBwcKCQoHAgIHBwkJBgcLCwgFCwsICAgFBQUFCwsLBAQDAQEBAAgAAQEBAQMEBAIAAAAABgYIAQAGAAAAAAMABgYABgYJCAEGCQAJAAIGBgAABgYCCggBCQYJBgYHAAYGBgYJAgkIAAMEBgAGCQkJCQoJAgIJCAAEBgkJBgYJCgoHBwIJBggJBwcJCgkJCgsFBQUFCwgICAUFBQsLBQU=",    // 53: 苔石砖 (mossy_stone_bricks)
    "B2NjY39/f5yZnHh2eIuJi1pZWmptagABAgIDAgICAQICAgQEBAUGAQEBAAEEBAMEAQQBBAEFAgEAAAMBAQQBBgEBAAEBBQMABAIFAQEBAQEAAAADAwUCAQMBBAADAQMBAwABAwYFBAMDAwMDAQYEAQMEAAUDBQMGBgYGAwYGBgMGAwYFAAUAAAUFAAAFBQUAAAAAAAAAAgICAAQDAAUBBAUEAgICAgEBBAYBAQYFBAMAAwEEAQQEBAEEAAEDBQMAAwQEAQABAQEBAQUABQACAQQBAQABAQEBAQYCBAQFAgEBAQQAAwEDAwYEAQEDBQQDAQMEBQMDBgYDBgMDAQUDBgYDBgUFBgAAAAAAAAUFBQUAAAAAAAA=",    // 54: 裂纹石砖 (cracked_stone_bricks)
    "B5yZnIuJi2ptan9/f1pZWmNjY3h2eAAAAAAAAQEAAAABAAABAAIAAwMDAgMDAwMCAgMDAwMEAQMFBQQEBAQFBQUFAgYCBAECBAAAAAEBAAABAAUBBgQAAwQAAQMDBgMDAwIFAQMEAAMEAAMGAgIGBgMGBQEDBAECBAEDBgQEBAEDAgUABgQBAwQABgIEBAQAAwYEAAIEAQIEAQMGBAQEAQYCBAAGBAACBQEDBgEAAQEDAgQABgQAAwUAAwMBAwEDBgIEAQYEAAMFAAYCBgIGAgICBQEDBAADAgUFBQQEBAQEBQUBBgQBAQAAAQEAAAAAAQEBAwYEAQYGAwYCBgMDBgYCBgICBAIEBAQEBAQEBAQEBAQEBAQ=",    // 55: 錾制石砖 (chiseled_stone_bricks)
    "BdXEluPbsN/Up+fku9rPowABAgIBAwICAgIEAgEBAgQCAQICAgEBAQEEAQQCAQEEAQEEAQECAQMCAgIEAAICAQMCAQECAgIBAgECAQECBAIBAQEBAgQAAQEBAQEBBAICAgIBAQEABAEEAQMBBAQCAgIEAQIBAQIEAQIBAQICBAIEAAICAQIBAQIEAQQCAQIEAgQAAgIBAwEEBAICAQIEBAECAAIBAQEBAgQBAQEBAgQBAQQEAQMBBAECAQEBAgEBAQIBAgEBBAACAQIBAQIBAgEEAgEBBAAEAQECBAMBBAQBAQQBAQECAgEBAQICAQECAgIDAQQCAQECAQEBAgIBAQIAAgEEAQECAgIBAwEBAQI=",    // 56: 砂岩 (sandstone_top)
    "B+3ry+fku+PbsNrSo9XElsaucdG6igAAAAAAAQABAQEBAQEBAQICAwMEBAQEBAMDBAMDAwQEBQUFBQYGBQUFBgYFBQUFBQEFBgIBAQEBBgEBAQYFBgEDBgMEAwQBBgICAwMDBgMDAwEGBgICBgUCAwIDAgUBAwMDAwYGBQUFBgMDBAYFBQMDAwMBBQIBAQYEBgIBAQYFBgMFBgIDAwMCBgIDAgMBBQYFBQQDAwEDBQUDBAMDAwIDAgIEAQMDBgEBBgICAwMGAwMDBQYFBgEDBAEGBQIFBgYDBgEBAwUDBAMDAwMFBAICBgECAgYBAwMDBAIGAwEEAwYCAgQFBgECBgUFBQYDAwMDBgYGAgEGBgIBBgQEBgY=",    // 57: 砂岩 顶(sandstone)
    "BsaucdXEluPbsNG6itrSo+fkuwABAgIDBAMCBAQEBQMEAgIBAgQEAwAAAAQEBAMAAgIBAwQEAwICAgMAAwAABAABAwQAAwIEBAEEAwUFBQMDAAUEAwQBBAEFAwICBAQEAwQEBAUDAwICAwACBAIEAgAFBAQEBAMDAAAAAwQEAQMAAAQEBAQFAAIFBQMBAwIFBQMAAwQAAwIEBAQCAwIEAgQFAAMAAAEEBAUEAAAEAQQEBAIEAgIBBQQEAwUFAwICBAQDBAQEAAMAAwUEAQUDAAIAAwMEAwUFBAAEAQQEBAQAAQICAwUCAgMFBAQEAQIDBAUBBAMCAgEAAwUCAwAAAAMEBAQEAwMDAgUDAwIFAwEBAwA=",    // 58: 砂岩 侧(sandstone_bottom)
    "B+3ry+fku+PbsNrSo9XEltG6isaucQAAAAAAAQAAAQEBAAEBAQECAwMDAwQEAwMDAwMDAwMEBAUEBQUFBQUFBQUGBQYGBgAAAAAAAAEBAQEBAQEBAQYAAwIDAwYGAwMGBgMDBAMGAQMDAwMFBgMDBQYDAwQEBgIDAgIDAgIGBgICAwMDBAYBAwIDAwMGBgYGAwMDBAQGAgIDAwICBgICBgMCAwQEBgQFBQUFBQUFBQUFBgYGBgYBAQEBAQEBAQEBAQECAQIGAQMDBgMDBgYDAwMGBgYCBgIDBgQFBQQFBQQFAgIGBAYCBQIFAgMCBQIDBQMDBQMGAgMCAgMDAwMEBAMDBAMEBgUFBQUFBQUFBQYFBgYGBgY=",    // 59: 錾制砂岩 (chiseled_sandstone)
    "BaRTEbtmIrJgH8tuJKxbHAABAgIBAwICAgIEAgEBAgQCAQICAgEBAQEEAQQCAQEEAQEEAQECAQMCAgIEAAICAQMCAQECAgIBAgECAQECBAIBAQEBAgQAAQEBAQEBBAICAgIBAQEABAEEAQMBBAQCAgIEAQIBAQIEAQIBAQICBAIEAAICAQIBAQIEAQQCAQIEAgQAAgIBAwEEBAICAQIEBAECAAIBAQEBAgQBAQEBAgQBAQQEAQMBBAECAQEBAgEBAQIBAgEBBAACAQIBAQIBAgEEAgEBBAAEAQECBAMBBAQBAQQBAQECAgEBAQICAQECAgIDAQQCAQECAQEBAgIBAQIAAgEEAQECAgIBAwEBAQI=",    // 60: 红砂岩 (red_sandstone_top)
    "B9l7MNJ1K8tuJMBoIrJgH59OC6xXEgAAAAAAAQABAQEBAQEBAQICAwMEBAQEBAMDBAMDAwQEBQUFBQYGBQUFBgYFBQUFBQEFBgIBAQEBBgEBAQYFBgEDBgMEAwQBBgICAwMDBgMDAwEGBgICBgUCAwIDAgUBAwMDAwYGBQUFBgMDBAYFBQMDAwMBBQIBAQYEBgIBAQYFBgMFBgIDAwMCBgIDAgMBBQYFBQQDAwEDBQUDBAMDAwIDAgIEAQMDBgEBBgICAwMGAwMDBQYFBgEDBAEGBQIFBgYDBgEBAwUDBAMDAwMFBAICBgECAgYBAwMDBAIGAwEEAwYCAgQFBgECBgUFBQYDAwMDBgYGAgEGBgIBBgQEBgY=",    // 61: 红砂岩 顶(red_sandstone)
    "Bp9OC7JgH8tuJKxXEsBoItJ1KwABAgIDBAMCBAQEBQMEAgIBAgQEAwAAAAQEBAMAAgIBAwQEAwICAgMAAwAABAABAwQAAwIEBAEEAwUFBQMDAAUEAwQBBAEFAwICBAQEAwQEBAUDAwICAwACBAIEAgAFBAQEBAMDAAAAAwQEAQMAAAQEBAQFAAIFBQMBAwIFBQMAAwQAAwIEBAQCAwIEAgQFAAMAAAEEBAUEAAAEAQQEBAIEAgIBBQQEAwUFAwICBAQDBAQEAAMAAwUEAQUDAAIAAwMEAwUFBAAEAQQEBAQAAQICAwUCAgMFBAQEAQIDBAUBBAMCAgEAAwUCAwAAAAMEBAQEAwMDAgUDAwIFAwEBAwA=",    // 62: 红砂岩 侧(red_sandstone_bottom)
    "B9l7MNJ1K8tuJMBoIrJgH6xXEp9OCwAAAAAAAQABAQEBAQEBAQICAwMEBAQEBAMDBAMDAwQEBAQFBQUFBQUFBgYGBgYGBgAAAAAAAQQBAQEBAQEBAgYAAgIDAgUGBgYFAgQDBAMFAAUFBQMGAwMDBgMFBQUCBgEGAwYCBgYDBgYDBgMGAgYCBgYFBgYCAwMFBgYGBQQGAQQDAwMGBgYFBQMDAwMDBgQFBgYFBQUGBAQFBgUFBgYBAQEBAQEGBgUBAQECAQIGAQMEBAQCAwYEAwIEBAMCBgIDAwIEAwYGBQMDBAUDBAYCAwMDBQMDBQMDAwQDAwMGAgQEBQMEAwQEBAQEBAMEBgYFBgYGBgUFBQUGBgYFBgY=",    // 63: 錾制红砂岩 (chiseled_red_sandstone)
    "CbFiTZtWQ4tuZ8ZoUaKGfY9QP3xFNnM/MamUjQAAAQIDAwMAAAABBAMAAAABAQUEBgUBAQEBBQQGAQEBBgcHCAcHBQUGBwcEBwUGBgICBAgEAgICAgQECAQCAgIDAwAAAQABBAMAAAABAAECBgEBAQEFBgQGBQUFBQUGBAYFAQYGBgcIBwcGBQUGBwQEAgICAgQECAQEAgICAgQIAAABBAMDAwABAAEEAwMAAAEBBQQFAQEBAQEGBAUBAQEGBgcEBgYFBQYGBwgGBQUFAgQECAQCAgICAgQIBAICAgEAAAABAAECAwAAAAEAAQQGAQEBAQEFBAUBAQEBAQYEBwYGBgYGBwgHBgYGBgYHCAQCAgICAgQIBAQCAgIECAg=",    // 64: 砖块 (bricks)
    "Bz4eJEQkKiERFCkVGTAYHDgYHhkNEAABAAIAAQEBAAAAAgEAAAADBAUGBQQEBAQEBQYABAQEBQQDAgQEAwMEBAMCBAQEBAYGAgICBgYGBgYCAgIGBgYAAQEBAAUFAgAAAAUAAAUCAAUEBAQEBAYBBQQEBAQEBgUEBAQEAwMCBQQEAwUEAwICBgYGBgYCAgIGBgYGBgICBQIBAQUCAQUFAgEFBQIFBQQGBQQEBgEEBAYFBAQGBQQEAgUEBAIFBAMCBAQEAgUDAgICBgICAgYCAgIGAgICBgEFBQIFAQEBAQUFAgEBBQUEBAQGBQQEBAUFBAYEBAQEBAMDBgQEBAQEBAQGBAQEBAYGBgYGBgYGBgYGBgYGBgY=",    // 65: 下界砖 (nether_bricks)
    "BvLv7e7q5u7m3uri2uLe0N3ZywAAAAAAAAAAAAAAAAAAAAAAAQICAgIDAwMDAwEBAQEEAAICAwMDAwMDAgEBAQECBQEDAwMDAwICAQEBAgICAgUBAwICAgIDAwMCAgMDAwMEAAICAwMDAwMCAgMDAwMDBAACAgIBAQEBAwMDAwICAgUAAQEBAQEBAgICAgICAgIFAAEBAgIDAwMCAgEBAQEBBQACAgMDAgEBAQEBAQEBAgUAAQEBAQEBAQEBAgMDAwMEAAEBAQEBAgIDAwMDAwMBBQABAQECAgMCAgMCAgEBAQUAAgICAwMCAgEBAQEBAQIFAQMCAwICAQEBAQECAgICBAQEBQUFBAQEBAQEBAUFBQU=",    // 66: 石英块 (quartz_block_top)
    "BvLv7e7q5u7m3uri2uLe0N3ZywAAAAAAAAAAAAAAAAAAAAAAAQICAgIDAwMDAwEBAQEEAAICAwMDAwMDAgEBAQECBQEDAwMDAwICAQEBAgICAgUBAwICAgIDAwMCAgMDAwMEAAICAwMDAwMCAgMDAwMDBAACAgIBAQEBAwMDAwICAgUAAQEBAQEBAgICAgICAgIFAAEBAgIDAwMCAgEBAQEBBQACAgMDAgEBAQEBAQEBAgUAAQEBAQEBAQEBAgMDAwMEAAEBAQEBAgIDAwMDAwMBBQABAQECAgMCAgMCAgEBAQUAAgICAwMCAgEBAQEBAQIFAQMCAwICAQEBAQECAgICBAQEBQUFBAQEBAQEBAUFBQU=",    // 67: 石英块 顶(quartz_block_side)
    "A+7q5u7m3uri2gAAAAAAAAEBAQECAgIAAAABAAEBAQECAgICAgAAAAABAQEBAgICAgICAQAAAAABAQICAgICAgEBAAAAAAEBAQICAgEBAQECAgIBAQICAgICAQEBAgICAgIBAQICAgICAQEBAQEAAAAAAgICAgEBAQEAAAAAAAAAAQEBAQEBAQEAAAAAAQECAgIBAQAAAAAAAAIBAQICAQAAAAAAAAAAAQEAAAAAAAAAAAAAAQICAgICAAAAAAAAAQECAgICAgIAAAAAAAABAQIBAQIBAQAAAAABAQEBAgIBAQAAAAAAAAEBAgIBAgEBAAAAAAABAQEBAgEAAAAAAAAAAAAAAQICAgI=",    // 68: 石英块 侧(quartz_block_bottom)
    "Bd3Zy+7q5vLv7eLe0O7m3gABAQIBAwIEAQQDAQECBAAABAMDAAAABAQAAAADAwQAAAQAAgIEAAEEAAICBAMEAAAEAAIDBAACBAACAwQABAMABAADAwEAAQQABAAAAAEDAAQEAQEBAAIEAwQEAQEEAAAAAAAAAAACBAMDAwAAAAABBAECAQECAgQEBAEBAgICBAQEBAQEBAQEBAQEBAQEBAAAAAAAAAMBBAMAAAAAAAMAAgIBAgEDAgQDAgEEBAQDAAIAAwMEAAIEAwIDAwAEAAMBAAQDAQACBAABAwEABAADBAAEAQIAAQQABAECAAEAAAQDAwMAAAEEAAMDAAACAAAEBAQBAwIEBAQDAQECBAA=",    // 69: 錾制石英块 (chiseled_quartz_block_top)
    "Bt3Zy+7q5u7m3uri2uLe0PLv7QABAQEBAAECAgIAAwMBAQAAAQICAgQDAwMDAAEBAQEAAAICAwMEBAQAAAABAQECAAADAwMDAwIAAAEBAQICAgQAAwIABAQEAAQEBAAAAwMEAAICBAUFAQEBAgMDAAMDAAAEBAABAQQEAAADAwAAAAAFBQEBAQEEAQEAAgICAQEFAQEBAgIDAAECBAEBAQEBAQAEBAQDAgAABAQBAQQEAAQABQEAAQEBAQEBAgMEBQEEAAEBAAAEBAAEBAQAAAEBAAQBAQEBBQEAAAUFAQEBAQAEAgICAwQEAAAAAAEBAQIAAAMCAwIEBQUBAQACAgICAAABAQEBBAEBAQEEAgMDAwA=",    // 70: 錾制石英块 顶(chiseled_quartz_block)
    "BeLe0N3Zy+ri2u7q5vLv7QABAgACAgMCBAIEAAMBAgECAgIAAgICAAACAgAAAgIBAQICAgMEAwQEAwQDAgICAgMAAgMEBAMDBAQEBAMCAAAAAAMEAAICAgICAgAEAwACBAIEBAIDBAQEBAMCBAQCAgICBAMCBAICAgIEAgQEAgMEAgMDAgQCBAQABAIEBAACAgIEBAIEAgQDAgQCAwQABAMCBAQCBAICAAAEAgMDAgICAgQEAgMDAwQEAwIEBAIEAgADBAACAgICAgIABAMAAAAAAgMEBAQEBAQEBAMCAAMCAgICAwQEBAQEBAMCAgIBAQICAAACAgIAAgIAAAICAgACAQMABAIEAgMCAgECAQE=",    // 71: 石英柱 (quartz_pillar_top)
    "BOLe0O7q5vLv7eri2gABAAEAAgMCAwEDAgABAwEAAQACAAEDAgACAwIAAgMBAAEDAgMCAwIDAQACAwIAAQACAwIDAgABAwIAAgMCAwIDAgMCAAIDAQACAAEDAQMCAwIAAQACAwEAAgMBAAIDAgMCAAEDAgMCAwIAAQACAAIDAQACAwIAAgMCAAIDAgACAwEDAgACAAIDAgMCAAIDAQABAwIDAgMCAAEDAgMBAwEDAgMCAwEDAgABAAEDAQACAwIAAQMBAwIDAQACAAEAAgMCAAEDAQACAwIAAgMCAAIDAgABAAEDAgACAAIDAgMCAAIDAQACAwIAAgMBAwIDAQABAwEDAgMCAAEDAQMBAAE=",    // 72: 石英柱 顶(quartz_pillar_side)
    "B8eox7qVupBlkLKGsp1vnKx7rKRyowABAAABAAECAAEBAQAAAAIBAwMDAwMDBAEDAwMDAwMCAQUDAwMFAwQBAwUDAwMFAgAFAwUDBQUEAAUFAwUDBQIABQMFBQUGAgAFBQMFBQYCAQUFBgYGBgIBBQYFBQYGAgEGBgYGBgYEAQYGBgYGBgICBAQEAgQCAgIEAgQEBAICAAABAAEBAAIAAQEAAAEBAgEDAwMDAwUCAQMDAwMDAwIAAwUDAwMDAgEDAwMDBQMCAAUGBQMFBQQBBQMFAwYFAgEGBgUFBgUEAQUDBQUGBgIBBgYGBQYGBAAFBQYFBgYCAQYGBgYGBgIBBQUGBgYGAgICAgICAgICAgICAgICAgI=",    // 73: 紫珀块 (purpur_block)
    "B8eox7qVuqx7rLKGsp1vnKRyo5BlkAABAQEAAQECAAEBAwABAQEBBAQBAQICBQEFBQQABgQBAQQCAQMFBQUDAgIEAQQCAQEDAwMEBAQEBAQEBgEBAQEAAwIEAQEBAQMBAwQAAgIEAQICBAECAgICAgIGAAICBAECAgQDAgICAgIFBgECBQQCBQQGAQICAgUCBQYCBAQEAAICBAECAgICBQUGAAICBAEFBQYBAgUCAgUFBgACAgQBAgIGAwUCBQUFBQYBAgUEAQIEBgYGBgYGBgYGAgQEBAAAAAMAAAEDAAABAQABAQEBBAQBAwUFBgECAgUABgQBAQQCAQECBQQDBQUFAQQFAQEBAQEFBAQEBQQEBAEBAQE=",    // 74: 紫珀柱 (purpur_pillar_top)
    "B8eox6x7rLKGspBlkLqVuqRyo51vnAABAgMABAQFAAQEBQAFAQMAAgIDAAICBQQCAgYAAQIDAAICAwQCAQMEAgEGAAICAwQCAgMGBgYDBgYGAwQCAgMAAgEDAAQEBQAEBAYAAgEDAAIFAwQCAgUEAgIGAAIBAwABBQMEAgEDBAIBBgABAQMEAQEDBgYGAwYGBgMEAQIDAAECAwAEBAUAAAQGAAICAwACAgMEAgIFBAICBgACAgMAAgIDBAIBAwQCAQYAAQIDBAICAwYGBgMGBgYDBAUCAwACAgMABAQFAAQEBgAFAgMAAgEDBAICBQQCAgYAAQIDAAIBAwQCAQMEAgEGAAEBAwQBAQMGBgYDBgYGAwQBAQM=",    // 75: 紫珀柱 顶(purpur_pillar_side)
    "Bt7mpNXalO72tMW+i83Gi/b6vQABAQACAgEAAgMEAQECBAEBAQACBAECAgQEAQABAAIAAAICAQMEAQACAQICAAEAAgMEAQIBAwQBAAIEBAUCAgQEAQEFAgEAAQIEAwEBBQMDAQQAAgUCAQACBAEEAAIEAQEAAgEEAQIFAgIBAAICAQACAgMEBAQBAgUAAgEDBAIBBQEBAwQBAAEDAAQDAQEAAgICAAQBAAIDBAECAQQBAQABAwQCAAECAQEBAAABAQACAwEBAQICBQAAAgMEAAACAQEBAgACAQQCAgMEAQABAAACAAACBQQEAwEAAQABAgIFBAICBQEDAwEBAAACAgABAwEEAAIBAQABAAEDBAACAwQ=",    // 76: 末地石 (end_stone)
    "CMK7iOj0su72yez7r6midN3kpc7OltbWlQABAQICAgICAwMCAgMBAAQFAQMBAQEDAwUBAQEBAQUGAwEFAQEDAwEBAQEDAQUBBgEFBwUFBQEFBQMDAwMBBQYFBQEDAwEFBQEFAQMBBQUABQcFAQEFBQcHBQUFBQUFAAAHBwcHBwcHBQUHBwcHAAQEAAYAAAAEBAQEAAAGAAQEAgMDAgICAQAEAAEDAgICAgEBAQMBAQEFAAUBAQEBAQEBAQEBBQMDAQADAQEBAwMBAQUBAwMBBQUGAQUFAwMBBQUDAQUHBwUHBgUFAQcBBQUHBQUHBQEBBwAFBQcFBQcHBQUHBwcHBwAEAAcHBwcHBwQAAAYGAAAEBAQEAAAEBAQ=",    // 77: 末地石砖 (end_stone_bricks)
    "B1EVFVchIVAbG2UoKHIyMkEWFoVCQgABAAIDAgQEAwMFAwMEAwEBAwMBAgUCAwQCAAUDAwIABAMEAwEFAAIDAQIAAwIDBAYEAwQDAgEEAwQEAQADAgMEBgQDAgMEBgYDBAQCBAMBAAQDAQAEBgYEBAMCAwMEAwADBAIFBAMEBAMCAAMEBgQEAQAFAgMEAwAABAMCAwYGAwIDBAMCAgADAwQEAwADBAIDBAYEAwUCAwQDBAQAAAIBBAMEBAMFAgQGBAQCBQUCAwICBAMCAAUCBAMABQIBAgADBAMCBAMAAgIABAMEAwABBAMEBAYEAAICAQMEBgQAAgMEBAYDAgECBQMEAwQDAwICAwQEAgMEAQUCAwQEAwM=",    // 78: 下界岩 (netherrack)
    "BltFOEIxJzUpIkk3LGpSRHlhUgABAAICAAADAgMBAgIEAAQEAAABAAUFAAEBAgIDAAQCAgQDBAEEBQEAAwECAQMEAQEEAwAEAAMFBAMDAQMDAAICAAMEBAMBBQQDAQMDAQEAAAMDAAQBAgQAAwMEAAADAQMCAgMAAQQAAwMAAQUAAAMDAwICAwAAAwMABAUFAQACAAMAAwMDAQEDAAAEBAUAAgQAAgMAAAMCAQAFBAIEAwADAgMABAMAAAIDBAMBAAMAAgMABAECBAADAQACAAMCAwIABQQCBAQAAwEDAAMCAwIEAAEEBAUEAwEBAQMDAgMABQIABAUBAAEBAwAAAgMABQQDAgMEAAMBAgADAQMEAQU=",    // 79: 灵魂沙 (soul_sand)
    "CPvadMyGVIVQKW9FIv/////w2ohoOXNOJgABAgMDAQABAQMCBAUBAgYFAAEDBwcCAQMGAQUFAAEDAgEDBgICAwcHBgcDAAEDBgYDBgEAAQIDBwQABwMDBgYDBwEEBQUBAwAFBQEHBgUAAwIABQUAAAIBAAECBgUEAAcDAwEAAAEDAgMHBgIBAAMABgcDAgEDBwMGAAIGAgMBBQACBgMCBwYCBAUAAwcABAUBAQIFAAEGAQUFAQMGBgABAgMBAAECAgMBAAIDBwYDAwMGAgMGAAUGAwEDBwIGBwcGAAEDBwUEAAEDBgUAAgMGAAQFBQMGAAECBwAEBQEDBgEFAAECAwcDAwYCAQIDBwYHAAECBwUAAgcHAwMDBwY=",    // 80: 荧石 (glowstone)
    "CUEWFspOBmUoKFAbG/SFIuZkEHIyMvuqWfieRAABAgMAAwIEAgAAAgUBAgMGBgMAAAACBQIDAAYEAQMCBwcFBgICBQEDAgYIAwIFBAUGAwQBBQECBQQIAQIDAgEFAwIBBQECAwICBgUCAAMCAQAAAgQGAwAAAwMCBAYCAwIAAwYIAgYDAAAABggBBQQBAgYCCAQFBQIDAgQBAgEBBAEBBQEGAgEFAgUBAgMCBQIDBQICAAMCAQQBAgMAAgQDAgQCAwAAAwIFAgAAAggCAAYIBAIDAAACBQIDAAIEAgEDBgIFAgMAAgQDAgYDBQIEAQMCBQMCAgUIBQQIAQIBAgEFBQQICAQGBgIDBQYDAgMFAQICBgQGAwADAgEEAgA=",    // 81: 岩浆块 (magma)
    "BV6klkaJdJvLv3m3q0GBagABAgMAAQEEAwIBAAQCAwMABAABAQICAQIDAwEEAAMABAAEAwIDAAEAAwAEAgQBAAICBAEDAAAAAQABAgMABAQDAwAEAQEAAAQBAwMAAQECAwAAAQMABAQBAAABAgIDAQQAAQMABAEDAwEEAwIDAQQABAQBAQEDAgIDBAADAQACAAECAgMAAgMAAAEBAAQCAwACAwABAwMAAAECAgQEAAABAwAABAEAAAECAwABAwQBAQQABAIDAQABAwAAAQICAwMBBAIDAwEEAwEBBAIDAAAAAAQDAAAEAwICAwEDAAAAAAABAQMAAAQCAwADAQABBAQEAwIEAAABBAEAAAAEAgI=",    // 82: 海磷石 (prismarine)
    "CG65rpXPx4LFvEaJdFqvpEGBalKZg2GlmgABAQEBAQEAAgEBAQECAAMBBAAAAAAEBQEAAAQAAAQDAQQAAAQAAAYBAAAHBAQABQAEAAQHBwQGAgAABAAEBwUAAAQCAAQHBQIAAAAEBAcDAQAEAAAEBAUGAAQABAACAwIEBAAABwUCBQAEBAQHAAMABwQEAAYCAAQFBwQHBwcDAgcABAYBAAAABAUHBwQAAwEHAAYBAAQEAAAEBgIAAAMCBwQGAQQABAAEBwYBAAcFAgcHBgIABAcEBAYGAQcEBQAEBwYBBAcHBwcEBQEHBAMABAQGAgcHBwQEBAYCBAQFBAYHBQQEBwcGBgcFBwcGAwMDBQUDAwUFAwUDAwUFAwM=",    // 83: 海磷石砖 (prismarine_bricks)
    "Bj9tXDuCaDFQQTRWSCc+NjhiUQABAQIAAAECAAEBAgABAQIBAAMEAQADBAEAAwQBAAMEAAMCBAUDAwQAAwICAAMCBAIEBAICAgICAgQEAgIEBAIDAAECAQMAAgAAAQIBAQUCAQEFBAABBQQFAQMEBQABBAADAwQABQMEAAMCBAADBQICBAQCAgQCAgIEBAICBAQCAAEBAgABAQIFAAECAAEBAgEABQQBAAMEAQEFBAEAAwQAAwMEAAMCBAUAAAIABQMEAgQCAgIEBAICBAICAgQEAgUAAQIAAQECAAEBAgABAAIBAAMEAQAFBAEAAwQBAAMEAAMCBAADAwQAAwUEAAMCBAIEBAICBAQCAgQEAgIEBAI=",    // 84: 暗海磷石 (dark_prismarine)
    "EN/p3uTs5OXt5dXk39Tk3uDq5N7p3d/p3OTt5NXl31OIe1OJfFCFeFeKfdbm4Nbk3goMDA0MCwoMDQsMDQwMDQ0KDA0NDQQEBAQEBAQEDQwMDA0EBAQEDgMOBA8EBAQNDAwEBAQDBQUFBQUFDgQEBAwNBAQDBQYHBgYHBgUDBAQMDQQEBQAAAQgFAgcABQQEDAwEDgUHCAEBBQICAAUJBAwNBAQFBgIBAAUFAQYFAwQLDQQOBQABAQAFAQgABQkECwwEDwUGAQEFBQgCBwUOBAoNBAQFBgABAgEBBwAFBAQMDQQEDgAABgYABwYADg8EDAwEBAQOAAUFBQUFBQQEDQwMDQ0EBAQEBAkEBA8EBA0MDAoNBA0NBAQEBAQEBA0KCgoMDAwMDAwMDAwMCgsMCww=",    // 85: 海晶灯 (sea_lantern)
    "C9HPz8HBwfLy8uzs7Orq6ubm5rm5ubGwsNzc3ODg4NbW1gABAQAAAAAAAAAAAQEBAQABAgICAgIDAwMEBQUFBQUBAQUFBQUFBQUFBQUFBQUFBgcICAgICAgICQkJCgoKCgcBAgICAgICAwMDBQUFBQUGAQUFBQUFBQUFBQUFBQUFBgcICAgICAkJCQkKCgoKCgcBAgIDAwMDAwUFBQUFBQUGAQUFBQUFBQUFBQUFBQUFBgcICAgICAgICAkJCQoKCgcBAgICAgICAwMDAwUFBQUGAQUFBQUFBQUFBQUFBQUFBgcICAgICAgJCQkJCgoKCgcBAgICAgMDAwMFBQUFBQUGAQUFBQUFBQUFBQUFBQUFBgEBAQEBAQEGBgEGBgYGBgY=",    // 86: 铁块 (iron_block)
    "CfXMJ/m9I9OWMv/9kP7/vf/sT//YPv7gSMyOJwAAAAABAQAAAAEBAQEAAAIAAwQEBQUDAwMFBQYGAwMCAAQGBgcDBQUGAAEBAAcDAgAEBgcDBQUHBgAAAAcHBQIBBQcFBQUHBgAABgcHBgUCAQUFBQUHBgAABgUFBgABCAADBQUHBwcGBgUFBgABAQgAAwUHBwcGBgcHBgAAAQAIAQUHBwcGBgcHBgYAAAAGAgEFBwcGBgcHBgYGBgAHBgIBBgcGBgUFBgYGBgYFBwAIAQAGBgUFBgAABgAFBQYACAEABgUFBgABAQAHBwYABgIBAQcHBgABAQAGBgYAAAcCAQABAAABAQAGBgAABgcFCAICCAICCAgIAgIICAICCAg=",    // 87: 金块 (gold_block)
    "CUvt5j3g5RXCxtX/9v///57+62X143D78A66vQAAAAABAQAAAAEBAQEAAAIAAwQEBQUDAwMFBQYGAwMCAAQGBgcDBQUGAAEBAAcDAgAEBgcDBQUHBgAAAAcHBQIBBQcFBQUHBgAABgcHBgUCAQUFBQUHBgAABgUFBgABCAADBQUHBwcGBgUFBgABAQgAAwUHBwcGBgcHBgAAAQAIAQUHBwcGBgcHBgYAAAAGAgEFBwcGBgcHBgYGBgAHBgIBBgcGBgUFBgYGBgYFBwAIAQAGBgUFBgAABgAFBQYACAEABgUFBgABAQAHBwYABgIBAQcHBgABAQAGBgYAAAcCAQABAAABAQAGBgAABgcFCAICCAICCAgIAgIICAICCAg=",    // 88: 钻石块 (diamond_block)
    "BhfFRBquNYL2rUHzhBfdYhyYKQAAAAAAAAAAAAAAAAAAAAEAAgICAgIDAgMCAgQEAwMFAAIAAAAAAAABAAAAAAEDBQADAAMCAgIDBAQEBAMBAwUAAgACAAAAAAAAAAEDAQIFAAIAAgACAgIDAwIBBAEEBQADAAIAAgMDBAQDAQQBAAUAAwADAAIDAgQEAwEEAQAFAAIAAwADBAQAAQABAAEEBQADAAMAAwQEAQEEAQABBAUAAwEEAAIDBAAEBAEDAQAFAAQBBAEBAQEBAQEBAwEABQADAAICBAAAAAADAwQBBAUABAEBAQEBAQEBAQEBAQMFAAQABAQAAAQEBAAABAMCBQEFBQUFBQUFBQUFBQUFBQE=",    // 89: 绿宝石块 (emerald_block)
    "DSZZqyBQnDdnkjFhix1KlSBKihw4kB5ChRk1hBs1iB5AfCtWjRQycQABAAAAAAEAAgMBBAEEAQQBBQEDBQEFBgcFBgYHBQUIAAUDAQEHBQUHBQcJBgUHCgAHBQEFBQYFBQEHBgYHBwoABQcBBQcHBwYFAQsHBgUKAAsFBQUFBwcGBwsFBQYHCAAFCwUHBQcFBwkGBwUHBgoABwUHBgcHBwsHCQYGBwkKAgcGBwcGBwYFBwcGCQUFCgIHBgYHAQUGBwYGBgkGBQgABwYJBgUBBQYHBQcGCQUIAQcHBQkJBgcGBgEFBwYHCAAFBwYFCQkGBgkHBQUHBgwBBQUHBgYGBgkGBgcHBwUIBAYFBwcHBgYHBgYGBwUFDAEICAgICAgHCAwJCQwMDAw=",    // 90: 青金石块 (lapis_block)
    "BeYgCL0gCKQYCHMMAJQUAAAAAAAAAAAAAAAAAAAAAAAAAQEAAQECAgIBAQABAQEAAAEBAAICAwICAgICAQIBAAABAQIBBAQDAwQEAgMCAQAAAAECBAQDBAIDBAQCAAAAAAECBAMDAwMDAwMDAAIBAAABAwIEAwMDAwMDBAQEAQAAAgQEAwMDAwMDAwMEAgIAAAICAQQDAwMDAwMEBAQBAAABAgAEBAMCBAMEBAQCAQAAAQIEBAMDAwADAwQCAgAAAAEBAgQEAwQDAwQEBAMBAAABAgICBAQEBAQEAgICAgAAAAEEAgACBAQDAgIBAgEAAAEBAQAAAQECAgEBAQEBAAAAAAAAAAAAAAAAAAAAAAA=",    // 91: 红石块 (redstone_block)
    "BR8eHhUVFQ0NDQUFBSkoKAAAAQECAQEDAwEBAgMDAgEBAQECAQIDAwMBAgMCAQAAAQIDAwMCAQEDAwMDAQEBAQIDAwIBBAABAQEBAwEBAgMDAwIBAAABAQECAwMBAgMDAQMBAQEBAQIDAwMDAwIBAQMCAAEBAgIDAwICAQEBAQEDAQEBAgMCAQEABAABAQIDAwECAgMCAQAAAQEBAgMDAwMDAgECAQABAQICAwABAwMBAgECAQEBAgMDAwEBAgIBAAECAwECAgEBAgMDAgEBAAMDAwECAgAEAAECAQAAAQEDAwMCAQAEAQMDAQABAQIDAwMCAQABAgMDAgEBAQIDAwIBAQEBAgEBAgEBAQIDAwM=",    // 92: 煤炭块 (coal_block)
    "Bc3OSp2POcG8TresT+HjUQAAAAEBAgADAAIAAgMBAAQCBAACAgAAAgEDAAACAQAAAwACAQIEAgIBAQQEAgICAgEAAgAAAgIAAgIEBAMAAAMBAgIABAAAAgQAAAACAAABBAACAAIAAAQAAAECAAIEAgAAAQIAAAAAAwIAAgMDAAACBAICAwMCAAAAAAQBAwAEAwAAAwMBAgICAAQEAAAAAgIABAMBAgICAQAAAAAAAgIAAgICAwIABAAAAQMEAgECAgECAAACBAQABAMCAgACAAIBAwIEAAAAAAIAAgMEAAICAgAAAgECAQEAAAIAAAMBAAQEAAICAgMBAgQAAAIBAQAEBAMBAgQAAgIBAgICAgM=",    // 93: 海绵 (sponge)
    "BM3OSrC/TI6NNJaoRgAAAQICAQADAAEAAQMCAAABAAADAQAAAQIDAAABAgEAAwABAgMAAQECAgAAAwMBAQIBAwMBAQMAAwMBAAIBAAMDAQMBAAMCAwABAQEDAQECAAEBAQEDAwEBAQIDAQEAAQAAAwEDAwEBAgMDAwIBAQAAAAEDAwIDAQEBAwECAwEBAAEBAwICAgMDAQEAAwAAAQEAAAECAgMDAgEBAwEAAQABAAEDAgMBAAEDAgIAAQIBAQIDAQEDAAEDAAIDAwEBAAACAgMAAwEDAwMBAwIAAQAAAQEBAwMBAgIBAAMBAQIDAQABAQEBAQMCAQAAAQECAgAAAAMCAQAAAQEDAQEBAQM=",    // 94: 湿海绵 (wet_sponge)
    "BdDq6ajQ2YCAgHuut4vBzQAAAAAAAAAAAAAAAAAAAAEAAgICAgICAgICAgICAgIBAAICAgACAgICAgICAgICAwACAgACAgICAgICAgICAgMAAgECAgICAgICAgICAgIDAAICAgICAgICAgICAgICBAACAgICAgICAgICAgICAgMAAgICAgICAgICAgICAgIEAAICAgICAgICAgICAgICBAACAgICAgICAgICAgICAgQAAgICAgICAgICAgICAgIEAAICAgICAgICAgICAgICBAECAgICAgICAgICAgIAAgQAAgICAgICAgICAgIAAgIEAQICAgICAgICAgICAgICAQEBBAEEBAQEBAQEBAQEAQE=",    // 95: 玻璃 (glass)
    "Boau/ZK5/rzU/6HD/4yz/sjc/wAAAAEBAgMBAQEEBAMDAwEAAAEBAwMBAQEEBAEDAQQAAAQBAQEBAQEEBAEDAQQAAAEBBAEBAQQEBAEEAQQEAAQBBAQBAQQBBAAAAAQEBAEBBAQBAQEEBAAAAAQBAQEDAwAEAQEEBAEABAQBAQMDAQEAAAQEBAEBAQQBAQMCAwEEAAQEAQEBAQAEBAMCAwEBAAQBAQEBAQAAAAMFAwEBAAABAQEDAQAAAAEDAQEBAAAEAQMDAQQAAAEDAQEBAQQAAQMDAQEAAAAEAQEBAQQEAQEFAwEEAAAEAQEBAQQEAQEBAwEEAAAAAQEDAQEEBAEDBQEAAAABAQIDAQEEBAQDAgM=",    // 96: 冰 (ice)
    "Bnyl9IWt+JK5/qHD/7zU/8jc/wAAAQICAwMCAgEAAgMDAwAAAQICBAMBAQICAQMDAQAAAQICBAMAAQIDAQEBAAAAAAICAwEAAAMDAQABAQAAAQECAgIBAAACAQAAAgIBAgICAgECAgIBAQAAAgICAgMDAgEBAgIBAQECAgICAgMDAQEAAAEBAQMDAgECAgMDAgEAAAEBAgMCAgABAQMEAwEAAAECAgICAgEAAAIFAwEAAAADAgIDAgEAAAIEAgAAAQABAgMDAgEAAAIDAgEAAAEBAgMDAgEAAAEBAgEAAAECAgIDAwEBAAEBAQECAgEBAgICAwEBAQEBAQICAwIBAgIDBAEBAQECAgICAwMBAgIDBQM=",    // 97: 浮冰 (packed_ice)
    "A/f+/v////D9/QABAQEBAAABAAEBAQEAAAABAQEBAQEAAgIBAQEAAQABAQEBAQACAgICAQECAQEBAQEBAAICAgIBAQECAgABAQEBAQICAgAAAQECAgABAQEBAAACAgABAAEBAAIAAQEAAQABAQAAAgEBAAEAAQEBAgABAQABAgIAAQEAAQEBAgICAQEBAAIBAQACAAEBAAICAQEAAgIAAQACAgIAAQICAAEAAQICAQEBAgIAAQIBAAAAAQABAQEBAAICAAICAAEBAAEBAQEAAAICAAAAAAEBAQEBAQEAAAICAAAAAQABAQICAAEBAgICAAAAAQEBAQICAAAAAAEAAAAAAQEBAQICAAA=",    // 98: 雪块 (snow)
    "B3ttc2pdYlpZUmplanNhYoNpaotxcwAAAQIDAwQFAgECBQUBBAMEAQEDAAAEBAEEAwQEBAUFAgMBAAYDAwEEBQMBBAUEAQMCAgEDAQEBBAMAAwQBBAQAAwECBQQCAQMABgADAQMGAwEBBAIDBAECBQEEAAMAAAEEAQMEAAEFBQQDAAEDAgEDAQMDAAQFBAYFAwYDAgEEBAADAQQBBAEFAQMDAAMCAQEBAQQBAwMABAIBAwEEBQMEAQMGAAMAAwECAQIEAwEBAwIEAAMDAQECBAEEBQEDBAEEBQUEBAEEAwADAQQFAwIBAQQBAwAEAwAAAAMEBAQBAQMCAgQDAQQGAAMEAQMCAQMAAwEDAgEBAwAEBQQCAQQ=",    // 99: 菌丝体 (mycelium_top)
    "EHlVOpZsSmpdYmplajopHHNhYlk9KbmFXEg0I1lALHttc1pZUoNpaisdE4txc2xsbAoKAgsDAwUMCwILDAwCBQMFAgIDCgoFBQIFAwUFBQ0NCwMCCg4DAwIFDAMEBQwJAgMLCwIDAgICBQgEAwUCBQUKAwgJDAgEAgMNDgoDAg0EBAICCAsIDQILDAINBAQECQkNAgMFCgIJCQQDCQAIBAEJBAkDCggMBAgGAwgABAgBAQQAAQUBBAYEAggAAAANAAABBgACBgYABAAAAAcHBAEAAQAHCQAHAQYHBwYBAQIAAQAAAQEHAAEPAQEABgEABgAGAQABAQcAAAAAAAAABwcAAQAAAAABAQAGBwYABwEBAQAGBwAGAAYHBwABAAABAQEABwEBAA4AAQEAAAEBAAY=",    // 100: 菌丝体 顶(mycelium_side)
    "BpZsSnlVOlk9KbmFXFVVVW9vbwAAAQIBAQAAAAABAgEAAwMDAAACAAEAAwAAAAECAAADAAMAAgEAAAADAwABAgADAAMDAQIBAQADAwAAAQEBAwMDAAEEAgEBAAMDAAECAQADAAACAQIBAAAAAwECAQEDAwMAAAECAAEABQABAgABAAMDAAABAgAAAwABAAIBAAMBAwMAAgEAAAADAQECAQADAwADAAIBAQADAwABAgEAAwMDAAEBAgEDAAMAAQECAAADAAAEAQABAwMDAwABAgEAAwMAAQIBAAMDAwAAAQIEAAADAwACAQAAAwADAAIBAQAAAAMAAQIAAwADAwACAQADAAADAQECAQAAAwABAgEDAwA=",    // 101: 耕地 (farmland)
    "BJmAQ5B1QIVrOqqNSgAAAQEAAAEBAQECAQMAAgEAAQEBAwEBAAAAAgEBAwMCAQEDAwABAQECAAEDAQEBAgECAgEBAQMAAQIBAwEBAAEBAAEBAAACAwECAAEAAgEBAQAAAwMAAQMBAQECAAACAQEBAQEBAAEBAgMAAgEBAgMAAQEAAQICAQEDAQECAQMAAAECAAEAAQADAAABAQADAQEAAgMAAAEBAgIAAAEBAQEAAAADAAEBAQEBAQABAwMBAQABAAEAAAEDAAEBAQABAQEDAAEBAQAAAQMDAAEBAQABAwEBAQMCAgEBAAICAAABAQABAQMAAAEBAAIBAQABAAEBAQADAQEAAQEBAQABAQE=",    // 102: 土径 (dirt_path_top)
    "DAAAAKqNSpmAQ5B1QIVrOlk9KWxsbHlVOpZsSrmFXIeHh3RYRAAAAAAAAAAAAAAAAAAAAAABAgECAwIDAwIBAwIDBAMCAQQBAgEFAgMCAQICAwMBAgIGAgQBBQIFAgQCAwcDAQcIBwgJAwgHBwQFAwYHCAUHBwUICAcIBQUFBwcFBwcHCQkHBwcKBwcJCQcJCQcIBwgHBwkJCAgHBwgFCAgHBwgICAcHCAcIBwUHCAgHBwcFBwcIBQcHBQUHBwcHBwkJBwgHCAcJCQcJCAUJCQUICAoHCAcHCAgJBwgGCAgHBQgHBQcFCAcICAkHBwcHBwcHCQkHCAcHCwcICAcFCQUHCQgICAcFCQcFBwUJCQcIBwcICAgHCQgIBwoHCAgHBwgIBwU=",    // 103: 土径 顶(dirt_path_side)
    "B9svGupDGI6OjrEVJ1ZWVpEtERERHgABAQAAAQEAAAEBAAABAQABAgIDAQICAwECAgMBAgIDAQIEBQECBAYGBAIFBgYCBQMDBQQDBgUFAwMGBgMDBQUAAQEGBgEBAAABAQYAAQEAAQICAwECBgMEAgQDBgICAwECBAQEAgYGBgYCBQQGAgUDAwUFAwQGBgYEBAQDBgUFAAEBAAQGBgYGBgYABgEBAAECBAQGAgYGBgQEAwYCAgMBAgQFAQYCBgYEAgYEBAIFAwMFBQQGBQQEAwYFAwMFBQABAQQAAQYABgYBBAQBAQABAgQDAQIEAwEEAgMBBAIDAQICBQECAgUBAgIFAQICBQMDBQUDAwUFAwMFBQMDBQU=",    // 104: TNT (tnt_top)
    "CupDGNsvGrEVJ5EtEf///87Ozt3Z2Tc2VhsaPL6yswAAAQIAAAECAAABAgAAAQIBAQIDAQECAwEBAgMBAQIDAQECAwEBAgMBAQIDAQECAwEBAgMBAQIDAQECAwEBAgMBAQIDAQECAwEBAgMBAQIDBAUGBgUFBgYGBQUGBgYGBAQGBwcIBgcFBQgGBwcIBQQGCQUIBQUHBwUHBQYHBgYGBAUGBwYGBwYHBwUFCAUJBgQGBQgFBgcFBQgFBQgGBQQJCQkJCQkJCQkJCQkJCQkJAgIDAwICAwMCAgMDAgIDAwEBAgMBAQIDAQECAwEBAgMBAQIDAQECAwEBAgMBAQIDAQECAwEBAgMBAQIDAQECAwICAgMCAgIDAgICAwICAgM=",    // 105: TNT 顶(tnt_side)
    "BLEVJ9svGo6OjpEtEQABAQAAAQEAAAEBAAABAQABAgIDAQICAwECAgMBAgIDAQICAwECAgMBAgIDAQICAwMDAwMDAwMDAwMDAwMDAwMAAQEAAAEBAAABAQAAAQEAAQICAwECAgMBAgIDAQICAwECAgMBAgIDAQICAwECAgMDAwMDAwMDAwMDAwMDAwMDAAEBAAABAQAAAQEAAAEBAAECAgMBAgIDAQICAwECAgMBAgIDAQICAwECAgMBAgIDAwMDAwMDAwMDAwMDAwMDAwABAQAAAQEAAAEBAAABAQABAgIDAQICAwECAgMBAgIDAQICAwECAgMBAgIDAQICAwMDAwMDAwMDAwMDAwMDAwM=",    // 106: TNT 侧(tnt_bottom)
    "ELOMUZt3QpERETYqFZ+ETXcwB7yYYkExGl5yDSwiEypOerwWFjFjo3WOEcymbAxrUAAEBAEBAQEBAQQEBAQBBAAACQkJAwMJCQkDAwkMCgkAAAMHBwICBwcHDQ0HDAoDAAECBQULAgcHDQ4EAgwKDwEOCwUFCwIMCQ0NDQIMCg8OAAsFBQsFDA0IDQ0FDAwPAAACBQcCBQoIAw0NBQoMDwQBAAYGDg4OBgAABgYGAAABAAEBBAQBBAEBBAQEAQEBAAADAwkJAwgIAwkJAwMJCQAACwIDDAoNCAIHBwgIBwMAAQ4EDwwKDQgCCwkNCA8PAQ4LAg8MCgcHBQsCDQgOBA4ACwUPDAwHBwMCCw0IDw8ABAIFCAoMCAgIBQIICA8KAAAGBg4ODgYAAAYGBgYAAAA=",    // 107: 书架 顶(bookshelf)
    "ChkUDA4LBkEjDnM5IBoVDbyYYp5ZMq5pPFU4JEsrGAABAQACAwMDAwMDAgQBBAABBQUCBgcHBwcHBwYCBQUBAQUCBwcHBwcHBwcHBwIFAQACBwgJCAgICQkJCQgHAgACBgcIBgcIBwcJBwcIBwYCAwcHCAcHCQYHCAYHCAcHAwMHBwgICQgICQgICQgHBwMDBwcIBwcIBwcIBwcIBwcDAwcHCAcHCAcHCAcHCAcHAwMHBwkJCQgJCQgICQgHBwMDBwcJBgcJBwYJBwcIBwcDAgYHCAYHCQcHCQYHCAcGAgQCBwgICQgICAgICAgHAgQBBQIHBwcHBwcHBwcHAgUBBAUFAgYHBwcHBwcGAgUFBAAEAQQCAwMDAwMDAgABAQA=",    // 108: 工作台 (crafting_table_top)
    "EK+PVbiUXxkUDJ+ETcKdYn5iN2dQLDghFksrGJZ0QRsWDdjY2HM5ICYgEkEjDigeCwIAAQQEBwwICAwHBAQEAQICAQAACQMHCAgHAAABAQMCAgEBAQABAA0NAwMAAAEBAgIFBQkJBQYKCgUGBQYGBQICBAMEBAQECAgEBAEAAAMCAgEBDgMOAwcHAAABAQEBAgIDAA8ADwAHBwEBAAADAwICBgUFCwUGCgoGBQUFCQUCAgQECwALBAgIBAQEBAQBAgIAAQsBCwAHBwMAAwADAwICAQAAAwMDBwcAAAADAwECAgYFCQkFBgICBQkFBQYGAgIDAQQEAQEICAQEAwQBBAICAAEBAwMABwcBAQABAAACAgMDAAEAAwcHAQADAwMDAgoFBQYGBQkCCgUGBQYGBgo=",    // 109: 工作台 顶(crafting_table_side)
    "B1BOTjw7O11bW2hoaIWFhXd3d5GRkQAAAAABAAAAAQEBAAEBAAAAAgICAwQEBQIDAwUEAwIAAAIFBgYFBQIEBgQDBAQFAAADBgQGBgIFBgYGBAMFBQAABQQGBAUCAwUGBgYCBQMBAQMCAwMCBAUDAwUEAgIAAQACBAYDBAYGBgQCAgQEAwABBQYGBAMGBgYDBAYGBgUBAQYGBgYFBQQDBAYGBgUEAAAGBgYGBAMDBAMFBAQEAAAABQYGBgUEBgYGBAMCAgMBAQIFBAUDBgYGBgYEAwYFAAEEAgIDAgUEBgYGBQQEBAAABQYCAgUCAwUFBQMEBAUAAAIFAwUEBQACAwMCAwUDAAAAAAABAAAAAQEBAQAAAAA=",    // 110: 熔炉 (furnace_top)
    "DFBOTjw7O11bW2hoaHd3d4WFhZGRkcXFxbCwsKioqJ2dnX9/fwAAAAABAAAAAQEBAAEBAAAAAgMDBAMFBAMDAwQDAwIAAAIEBgYCAwIFBQQDBQUEAAADBQUFBgIDBAYFBQMFBQAAAgQFBQQCBAMFBgUCBAMBAQICAwMCBQYFAwQFAwAAAQADBgYEAwUFBgUDAwQEAgABBAUFBgMFBQQCBgUFBQQBAQMEBAMCAgQCBgUFBQQDAAAHCAcHBwcHBwcHBwcHCQAACgkJCAkICAgICAgKCAoBAQoKCQkJCQkJCQkJCQkGAAEGCgoKCgkKCQkJCQkKBgAACwYKBgoKCgoJCgYKBgsAAAMDBAQDBAQEBAQEAwMDAAAAAAABAAAAAQEBAQAAAAA=",    // 111: 熔炉 顶(furnace_side)
    "BW+TI6esHVKBHDFzHCxdGQABAgMBAAABAwEAAQMCAQAAAAECAgEAAQIBAAICAQABAQAAAQIBAAECAQIAAQABAgMBAAAAAgABAwADAQAAAgMCAwEAAAABAAIDAQACAgMCAQEAAgMAAQICAAACAgABAQAAAQECAwIDBAIDAgABAAACAgAAAQADAQAEAgAAAgICAwICAgAABAECBAABAQACAwEAAAEBAAMEBAIAAAABAQEAAQEAAwMAAAIDAQACAgAAAQACAwAAAQIAAgABAwICAQMCAgEAAgEDAAEDAAEBAQICAQEAAgEAAwIBAgICAAABAQABAgABAAIBAAECAgIAAAABAgIBAAACAQAAAQICAQA=",    // 112: 西瓜 (melon_top)
    "BW+TI6esHTR5HlKBHDJpHAABAgMBAAECAgEAAQMCAQAAAQICAQABAgMBAAECAQAAAAEDAgEAAQADAQABAgEAAAABAwMBAAABAwABAQMAAQABAAMDAAEAAQMDAQEDAwEAAQMDAwMBAAEDAwEAAwMBAAEDAwMDAQABAwMBAAMDAQABAAMDAAEAAQMAAQADAwEAAAEDAgEAAAEDAQABAgMBAAABAgIBAAABAgEAAQICAQAAAQIEAQABAwIBAAABBAEAAAEDBAEDAQIEAQADAQQBAwMBAgQBAwECBAEDAwEEAQMDAQQEAQMBBAQBAwMBBAEDAwEEBAEDAQQEAQMAAQQBAAABBAIBAAEEAgEAAAEEAQA=",    // 113: 西瓜 顶(melon_side)
    "CMRvFKthEuOKHeOmS6BWC+OqALeGAGA2BwAAAAEAAgAAAQAAAAEAAAEAAAICAQICAgECAgIBAgEAAAICAgIAAgMAAwMCAAACAAAAAAMCAQICAQIAAQMCAQEAAgIBAgQAAAQAAQACAAIAAAIDAgQFBgcEBAACAQIDAAICAwIABgUGBwAEAQACAwAAAgEEBAcGBQUEAAACAgABAQACAgAEBwYGBwQEBAECAAADAgEEAAAHBwQAAAICAgICAwECAgAEAAQABAIBAQIAAAIAAgIBAAABAAIEAgABAAABAwIBAgICAQICAAECAQABAAICAAMDAAICAgIBAgIBAAICAQMDAgEAAgMDAQACAQEAAAEAAAIBAAACAAAAAAE=",    // 114: 南瓜 (pumpkin_top)
    "BsRvFKBWC6thEuOKHeOmS349DgAAAAEAAAABAgAAAAIBAAEDAwMBAAMDAAEDAwABAwMBAwQEAQIEBAMBBAQEAQAEAQEDBAIBBAQEAQMEBAABBAABAwMAAQMDAwEDAwMDAQMAAQMDAAEDAwMBAwMDAwEDAwEDAwMBAwMDAQMDAwMBAwMBAwMDAQMDAwEDAwMAAQMDAQMDAwEDAwMBAwMDAAEDAwEDAwMBAwMDBQMDAwEAAwMBAwMAAQMDAAUDAwMBAwMDAQMDAAUDAwAFAwMDAQMDAwEAAwAFAwAABQMDAAUDAAABAAMFAAAAAAUAAAAFAAABBQEABQEAAQEFAAABBQEABQUBAQUBAQEBBQEBBQUBAQU=",    // 115: 南瓜 顶(pumpkin_side)
    "CsR2FKRjEqBaC+OQHeOmS//CZP/hVv7/odSqN349DgAAAAEAAAACAQAAAAECAAIDAwMAAAMDAAEDAwABAwMCAAQEAAUFAAQAAwUDAAMEAgIDBAAFBgUEAAUFBQMABAACAwMFBgYGAwAFBgYFAAMAAgMDBQYHBwMABQcHBgADAwIDAwUGBwcAAQUHBwYIAwMCAwMEBwcDAAEEBgcHBgQDAgMDAwQDAAQAAwQEAwQDAwIDAwUDBQADBQAABQMFAwMCAwUFBQUHBQUHBQUGBQMDAgMFBgYHBwcHBwcHBgYGAwIAAwUGAwYHAAcGBgAGCAACAAMEAwMIAwIDAwgJAwMCCQIACQAAAgICAAICCQIACQkCAgkCAAICCQICCQkCAgk=",    // 116: 南瓜灯 顶(jack_o_lantern)
    "Bb2lEJR9EKyNCItxEM2yCAABAgIBAwIBAQECAgIBAQIDAAIAAQICAgMCAQIBAQACAgICBAIAAgICBAACAAMCAwMCAQADBAEAAQIDAgQCAwEBAwEBAAECAwIDAQIBAAIBAwADAgECAwQAAgMCAQQDAgICAgAEAQABAgEEAAIBAgECAAEDAgIBAQIEAQICAwECAQQCAAAEAAECAQIBBAAAAgIBAgEBAwMAAgQAAgEAAgIBAgMCAwIBAgEEAQICAgIDAwADAgIEAQIDAAIAAgQBAgIEAAMCAQIDAgMBAQADAAEDAgMCAgIEAQECAQACAAEBAQECAQIBAAICAAQCAgIAAQACAQEDAgECAwIBAgEBAwA=",    // 117: 干草块 (hay_block_top)
    "CYpzIL+rMZSAHsu2MKuSJaVJLKRRK5JBI4c1HAABAgEAAwIBAgEEAQIBBAMCAQIBAgMCAQIEAgEEAQIEAAIEAQABAgQAAgAEAAQABAUGBwYGBgcHBwgHBgYGBwYCBAIEAAQCBAIEAgQABAACAgEEAQIBAAEABAIBAgQABAQBBAMCAQIDBAEEAwIEAgECAQQDBAMCAQQDBAEEAQQDBAMEAwQDBAMEAwQDBAMEAwQDAgMEAQQDAgEEAwIDBAECAwIBAgQCAQIEAgEAAQIBAAQABAAEAAQAAgAEAAQCBAcHBgYFBwUGBQcHBgYGBwYABAAAAgQABAAEAgIAAgAEAgQABAIBAAECAQIEAAQAAQAEAgEAAwIBAAMEAwIDAgM=",    // 118: 干草块 顶(hay_block_side)
    "BsnFp87KrdzZwOPgyujl0sO/oQABAgMDBAQEBAQEAwMCAAUBAgMDAwIBAQECAgMDAwIAAgMDAgEFAAAFBQEBAgMDAgMDAgEABQUAAAAFAQECAwMDAwEFBQUFBQUAAAAFAQMDBAIFAAUFBQAFBQAAAAECBAQCAAAABQUFBQUFBQAFAgQEAQAABQUABQUFBQUFAAEEBAEAAAAFBQUFBQUABQABBAQCBQAFBQUABQUFBQUFAQQEAgEAAAAFBQUFBQUFBQIEAwMBAQAAAAAFBQAFAAEDAwMDAgEBBQAFBQUFAAECAwMCAwMCAQEBBQAABQECAwMCAAIDAwMCAQEBAgIDAwMCAQUAAgMDBAQEBAQEAwMCAQA=",    // 119: 骨块 (bone_block_top)
    "BN7axebi0unm1OHdygAAAQIBAgICAgIBAgEDAwAAAAECAQICAgICAgIBAwAAAAMBAgICAgICAgICAQMAAAADAQICAgICAgICAgEDAAAAAwEBAgICAgICAgIBAwMAAAMBAQICAgICAgICAQMDAAADAQECAgICAgICAQEDAwADAwECAgICAgICAgEBAwMAAwMBAgECAgICAgIBAQMDAAADAQIBAgICAgIBAgEDAwAAAwECAQICAgICAQIBAQMAAAMBAQECAgICAgICAQEAAAADAQECAgICAgICAQEBAAAAAwEBAgICAgICAgEBAQAAAAABAgECAgICAgEBAQEDAAAAAQIBAgICAgIBAQEDAwA=",    // 120: 骨块 顶(bone_block_side)
    "BXPCYmK2SnvKYnvOalqqQwAAAQICAAEBAAAAAQICAwAAAwMDAwMAAAIAAAAAAAQDAgMCAAEAAAEBAQACAAEAAgEDAAEEAQIAAAAAAAABAAEAAwEEBAAAAAEABAQAAQAAAAIAAQEBAAACAwQBAAAAAAACAAEAAAAAAgIAAAABAAAAAgEAAQQAAAAAAAAAAQIAAAIBAAQEAAAAAAAAAAQCAAAAAQAAAAIAAAAEAQEAAgABAAABAAAAAAABAQEAAgABAQACAAAAAAAAAAEEBAIAAQIAAAMCAAAEAAEBBAECAwACBAQBAQABAQEAAAACAgMAAwQBAAICAgIDAwMDAwMDAAADAgAAAAEBAAAAAAABAAA=",    // 121: 黏液块 (slime_block)
    "BMTO0gAAAP///+Tp6QABAQEBAQEBAgEBAQEBAQABAgEBAQEAAwIDAAEBAQIBAQEDAAIAAQECAQECAQIBAQEBAQMBAQECAAEBAQMBAQEBAQEAAgECAAEDAQMBAgEBAQEAAQEDAQIBAQMBAQEDAQEBAwEAAQIDAQIBAwEBAAEAAwMCAwICAgMBAQECAQEAAQABAQIBAQMCAgMDAAMCAAEBAAEBAAMCAQABAQIBAQMBAQIBAQMBAgEBAgECAQMBAQEBAwECAQMBAAICAQEAAQEBAQADAQADAAEBAQMAAQEBAQIBAQIDAQEBAAMCAwEBAQIBAQEBAAMDAAEBAQECAQABAQEBAQIBAQEBAQEBAQA=",    // 122: 蜘蛛网 (cobweb)
    "BsMoJr4jIckrKc4tK/+/v/+YmAABAQEAAgIAAAEBAAICAgABAQAAAQACAgIAAAECAgAAAQAAAwMCAgICAgICAgAAAQAAAwQFAwACAgICAgICAAEAAAMFBAMAAAEBAgIAAAICAgIAAwMAAAEAAgABAQEAAgICAQAAAgICAgABAAMDAAAAAQICAgICAgABAAMEBQMBAAICAgICAAABAAADBQQDAAECAgAAAgICAgICAAMDAAACAgEAAAACAgICAgICAAICAAACAgIAAAMDAAAAAgICAgICAgAAAAMEBQMAAQEAAgICAAABAQADBQQDAAICAAEBAAABAQABAAMDAAICAgIAAAEBAAAAAAEBAAAAAAACAgA=",    // 123: 红色蘑菇方块 (red_mushroom_block)
    "BJRtUpdyUY1oUJx5WgABAgABAQABAAEAAQABAQEAAgAAAQAAAQEBAgEBAQMBAAEBAQECAAEBAAACAQABAQAAAQEBAAEBAQEAAAEBAQEAAQEBAwEBAQEBAQAAAQECAAIAAQEBAQEBAQADAAEBAAAAAQEBAQEBAAEBAQECAQEBAAEBAQMBAAIBAAEBAAIBAQABAQEBAQIAAQABAQEAAQEBAQEBAAECAQEAAAEAAQEAAQEBAAIBAAEAAQACAQEBAAEAAwEAAAAAAAIAAQABAQIBAQEAAAEBAAECAgEBAAECAAEAAAABAQEBAQIBAQABAQAAAgABAQEDAQACAQAAAQEBAAIBAQMAAQEBAQEBAAA=",    // 124: 棕色蘑菇方块 (brown_mushroom_block)
    "BXsAAGoEAFoAAJQYGKwgIAAAAAABAgEAAAAAAgAAAAEAAAEBAwQAAgABAQICAAABAQEAAAEAAAAAAgAAAgADAAIBAAAAAgECAgMAAgAABAACBAAAAAICAAEAAQEBAAABAgMAAAQDAgIAAAAAAgEAAgECAAAAAAIBAAAABAACAgAAAQIAAQIAAQEAAAMBAgAAAAICAgIAAAEAAAAAAgIAAAACAAAAAAEBAwAAAQIAAgACAQAAAgEBAgQBAAIBAAABAgAAAgECAQABAQEBAAECBAAAAwIBAAACAAACAQACAAAAAQACAQACAAABAgAAAAIAAAAAAgAAAgAAAAIAAwQCAAAAAgQAAQIDAAACAAADAgA=",    // 125: 下界疣块 (nether_wart_block)
    "BQYDCwAAARAMHDsnVCcePQABAQEBAAIAAQMEAAAEAwQAAQACAQIAAQMCAAAEAwIAAQEDAwQBAAQEAgIBAgQBAAEDBAICBAACAAIBAQACAAEBBAICAgEBAQEBAQAAAAEAAgICAQECAAAAAAMEAAABAQICAAIEAwMEAAEEAQABAQAAAQIDAgIBAgEBAQEBAwQBAQEDBAICAgQEAAEBBAICAgQCAQECAAQEAgABAgACAAACAAABAAAAAgAAAQECAAEEAQIAAAIBAAIAAwMEAgICAgADAwIBAgICBAMCAAIDAgAEBAIAAAABAgICAAAAAQQAAQQAAAIABAAAAgIBAAEBAAIAAQIBAAIEAgEAAAAAAAA=",    // 126: 黑曜石 (obsidian)
    "BgAAAKusq3J5bmhoaMXFxZycnAAAAQIAAAACAwAAAAIDAAAAAAQCAAAABAMAAAACAwAAAAAEAQUCBAQCAAAABQMAAAAAAQIDAwIBAgAAAAUDAAAAAAUCAAAAAQIAAAAFAgAAAAACAwAAAAEDAAAAAQIAAAAABAIAAAAFAwAAAAQCAAAFBAQCAAAAAgMAAAAEBQUCAwIBAgAAAAIDAAAAAQIDAwAAAQIAAAAFAwAAAAECAAAAAAUCAAAABQIAAAABAgAAAAAFAwAAAAQCAAAABAIAAAAAAgMAAAAEBQUFBAQDAAAAAAIDAAAAAQIDAwIBAwAAAAAFAwAAAAUCAAAABQMAAAAAAQMAAAAFAwAAAAIDAAA=",    // 127: 铁栏杆 (iron_bars)
    "BjsgFUY3FJRpMeaZSvbatPK9dAAAAAAAAAAAAAAAAAAAAAAAAQACAwMCAAACAwMCAAEAAAACAwQFAwEAAwUEAwIAAAABAwQEAwIAAAIDBAQDAQAAAgQEAwIAAgMAAgMEBAIAAAMFAwIAAwUFAwACAwUDAAACAwIAAwQEBAUDAAIDAgAAAAEAAgUEBAQFBQMAAQAAAAAAAAMDBQQFBQMFAAAAAAADAgEAAgMFBQMFAAEDAgAAAwUDAQACAwMFAAEDBQMAAAMEBAMBAAIDAAEDBAQDAAACAwQEAwEAAAEDBAQDAgAAAAIDBAUCAQADBQQDAgAAAAEAAQIDAwAAAgMCAQABAAAAAAAAAAAAAAAAAAAAAAA=",    // 128: 红石灯 (redstone_lamp_on)
    "BykoIDUvK1o0IFo8KXtQOZRdQRgVFAAAAQEAAAEBAQEBAAEAAAAAAgMEBAMDAwMDBAQDAwIAAAMEBQUFBAMDBAUFBQQDAQEDBQQEBAMAAAMEBAQFAwEBAwUEBAQDAAYDBAQEBQQBAAMFBAQEAwYGAwQEBAUEAQADBQQEBAMGBgMEBAQFBAEBBAUEBAQDBgYDBAQEBQMBAQQFBAQEAwYGAwQEBAUDAQEEBQQEBAMGBgMEBAQFAwEBAwUEBAQDBgYDBAQEBQQAAQMFBAQEAwYAAwQEBAUEAAEDBQQEBAMAAAMEBAQFBAEBAwQFBQUEAwMEBQUFBAMBAAIDBAQDAwMEBAQDAwMCAAAAAAEBAQEBAQEBAAEAAAA=",    // 129: 唱片机 (jukebox_top)
    "BikoIFo8KXtQOZRdQUEoGFo0IAAAAAAAAAAAAAAAAAAAAAAAAQIDAwICAwMDAwIDAgEAAAIDBAMEAwQDBAMEAgQCAAADBAMFBAUDBQQFAwUEAwAAAwMEAwUDBAMFAwQCBQMAAAIFBAUDBQQFAwUEBQIDAAADAwUDBAMFAgQDBQIEAgAAAgQDBQQFAwUEBQMFBAEAAAECBAMFAgQDBQIEAgUDAAACBQQFAwUEBQMFBAUCAgAAAwIFAgQDBQIEAwUCBAIAAAIEAgUEBQIFBAUCBQQBAAACAQQCBQIEAgUCBAIEAgAAAQQEBAIEBAQCBAQEAgEAAAEBAQEBAQEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAA=",    // 130: 唱片机 顶(jukebox_side)
    "BikoIFo8KXtQOZRdQUEoGFo0IAAAAAAAAAAAAAAAAAAAAAAAAQIDAwICAwMDAwIDAgEAAAIDBAMEAwQDBAMEAgQCAAADBAMFBAUDBQQFAwUEAwAAAwMEAwUDBAMFAwQCBQMAAAIFBAUDBQQFAwUEBQIDAAADAwUDBAMFAgQDBQIEAgAAAgQDBQQFAwUEBQMFBAEAAAECBAMFAgQDBQIEAgUDAAACBQQFAwUEBQMFBAUCAgAAAwIFAgQDBQIEAwUCBAIAAAIEAgUEBQIFBAUCBQQBAAACAQQCBQIEAgUCBAIEAgAAAQQEBAIEBAQCBAQEAgEAAAEBAQEBAQEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAA=",    // 131: 音符盒 (note_block)
    "DlBOTjw7O11bW2hoaHd3d4WFhZGRkcXFxbCwsKioqJ2dnRAQECEhIX9/fwAAAAABAAAAAQEBAAEBAAAAAgMDBAMFBAMDBAQDAwIAAAIEBgICAwIFBgMDBAQEAAADBQUHBwIEBAUHBwIEAwAABAUHCAgHBAQHCAgHBAIBAQQDBwgACAMDCAAIBwMCAQADBggGAwYHBwYDBggGAgABBAcJCgcIBgYIBwoJBwQBAQMHCgkIBgsLCQgJCgcDAAAJCAkIBgsLCwwHCAkICQAACgoJCAoMCwwMBwgJCgoBAQoJBgoIDQwMBwgKBgkGAAEGCgkKCgkHBwoKBgoKBgAADQYKBgYKCQYGBgYKBg0AAAMDBAQDBA0NDQQEAwMDAAAAAAABAAAAAQEBAQAAAAA=",    // 132: 发射器 顶(dispenser_front)
    "DlBOTjw7O11bW2hoaHd3d4WFhZGRkcXFxbCwsKioqJ2dnSEhIRAQEH9/fwAAAAABAAAAAQEBAAEBAAAAAgMDBAMFBAMDBAQDAwIAAAIEBgICAwIFBgMDBAQEAAADBQUHBwIEBAUHBwIEAwAABAUHCAgHBAQHCAgHBAIBAQQDBwgACAMDCAAIBwMCAQADBggGAwYHBwYDBggGAgABBAcJCgcIBgYIBwoJBwQBAQMHCgkIBgkJCQgJCgcDAAAJCAkICwwMDAsLBwkICQAACgoJCAoLDAsLBwgJCgoBAQoJBgoIDQsLBwgKBgkGAAEGCgkKCgkHBwoKBgoKBgAADQYKBgYKCQYGBgYKBg0AAAMDBAQDBA0NDQQEAwMDAAAAAAABAAAAAQEBAQAAAAA=",    // 133: 投掷器 顶(dropper_front)
    "B0lISE9PT1lYWGdhYTQ0OD8+QgAAAAABAQICAgMDAwMCAgEBAQABAAAAAAAAAAAAAAAAAAABAQAEBQUFBQUFBQUFBQQAAQEABQYGBgYGBgYGBgYFAAECAAUGBgYGBgYGBgYGBQACAgAFBgYGBgYGBgYGBgUAAgMABQYGBgYGBgYGBgYFAAMDAAUGBgYGBgYGBgYGBQADAwAFBgYGBgYGBgYGBgUAAwMABQYGBgYGBgYGBgYFAAMCAAUGBgYGBgYGBgYGBQACAgAFBgYGBgYGBgYGBgUAAgIABQYGBgYGBgYGBgYFAAIBAAQFBQUFBQUFBQUFBAABAQAAAAAAAAAAAAAAAAAAAQABAQICAgMDAwMCAgEBAQA=",    // 134: 漏斗 (hopper_top)
    "B2dhYVlYWE9PT0lISD8+Qi0tMjQ0OAABAQAAAAAAAAAAAQABAQABAQICAQEBAQEBAQEBAQEBAgIBAQECAQIBAgICAQEBAgMDAwMCAQICAgICAQECAgMCAgIDAwMDAwMDAwIDAgMDAwMEBAQEBAQEBAQEBAQEBAUFBQUFBgYGBgUFBgUGBgUGBgQEBgQEBAQEBgQEBAQGAwMDBAQDAwMDAwMDAgIDAwQDAQIDAwQEAgMDAgEDBAYGBAQEBAMDAwMDAwQEBAYGBgYGBgYGBgYGBgYGBgYGBgUFBQUFBQUFBQUFBQUFBQUEBAQEBgYEBAQEBgYGBAMEBAYGBAMDBAYGBgQGBgYGBAUFBQUFBQUFBQUFBQUFBQU=",    // 135: 漏斗 顶(hopper_outside)
    "EHp6ejs7O4+Pj2VlZVdXV6+vrzg4OGFhYTU1NSQkJDIyMp2dnXJycjAwMC8vLykpKQYICAoNDgEBCQEGCAEPCAoGDAQHAQQMDAQHAwcEAQQKDwQABAcCAgADBAAABwAEDQEEBAwLAwAFBAwEBAMCAw8GDAADAgAFCwMEAgIMAgwJDwQADAAABQIABAAAAAMGCQoHAAwMBQsCAAMBAAACBwkOBAQDAAUCAgAAAQACBAcBDgEMAAULAgIAAwQBBwQAAQ8EAgIFAgICAAMAAQMLBA0BBAAFCwIAAgMDAAQBAwMPBgwCBQICAAADAwMAAQMMCQ8EBQsCAAADAwMAAAQBBgkKBwsFBQUFAAAEBAEBAQQJBgwEBwEEBAwDBwMDBAQECgYICAoNDgQBCQEGCAEPCAo=",    // 136: 侦测器 (observer_top)
    "DCkpKTs7O3p6eo+Pj2VlZVdXVzIyMiMjIykmJjU0ND08PEZCQgAAAAAAAQEBAQEAAAAAAAABAgMCAwMCAgMDAwMDAwIBAAQFBQQFBQQEAgICAgQEAQAGBgEBAQEBAAAGBgEBBgAHBwgICAgHBwcHBwcICAgICQkKCQoJCgkKCQkLCQoJCQoJCwkKCQsJCwoJCwkLCQkKCQsKCwoLCgsKCgsKCwkLCwoLCwsKCwsKCwoLCwsJCwsKCwoLCgsLCgsLCwsLCgsLCwsJCwsLCgsLCwsKCwsKCgsKCwsLCwkLCwsKCQsLCgEBAAABAQEBAQEBAQABAQAAAgMDAwMCAgQEBAICAgQBAQQFBQICAgQEBQQFBQQEAQEBAQEAAAEAAQEBAQEAAQE=",    // 137: 侦测器 顶(observer_side)
    "BwAAAJZ0QVE9JH5iN7WNUGdQLDovHgAAAQIAAAAAAAAAAAECAAAAAwQDAQQBBAQEBAEEAwQAAAUDBQIFBQUFBQUCAwUFAAAAAgYAAAAAAAAAAAIGAAAAAAECAAAAAAAAAAABAgAAAAQEAwEEBAQBBAEBBAMEAAAFAwUCBQUFBQUFAgMFBQAAAAIGAAAAAAAAAAACBgAAAAABAgAAAAAAAAAAAQIAAAAEBAMBBAQEBAQEAQQDAwAABQMFAgUFBQUFBQIDBQUAAAACBgAAAAAAAAAAAgYAAAAAAQIAAAAAAAAAAAECAAAABAQDAQQBBAQEBAEEAwQAAAUDBQIFBQUFBQUCAwUFAAAAAgYAAAAAAAAAAAIGAAA=",    // 138: 梯子 (ladder)
    "Df7YPfn//iOJxzqz2vT08v7cVv7eX0V309DW10q53VC73vjz5fLw5AAAAAEBAAAAAAECAwIEAQAABQYBAQEBAQEBBwIEAQYBAAYBAQYABQQBAQIIAQYGAQEBAQEBBgUFAQgCBAYEAAEBAQYEAQEBAQQHCAEAAQYBBgEFBgEBAQgCAgQBAAEBBAABBgABAQICCQIBAQYBBAIAAQQFAQgCCgMHAQEBCAIDAAEBAQQCAwMCBwEBAgIDCQEBAQgCBwIHBwQBAgIHBwMCAgICCAEBAQEBAgcEAQcDAwIIAQEBAQEBAgcEAQEIAgcBAQYAAAYBAgIEAQEECAIBAQYEAQEBCAIHAQEEAgMKAQAAAAYBBAIDBwcICAoJCwABAQEBBAIDAwkKAgIJDAA=",    // 139: 带釉陶瓦 (white_glazed_terracotta)
    "EP7+/vr6+t7i4+Dk5Nvg4fP09e/x8uPm5/L09Pn6+tne3/Dy8uvu7ujr6/j5+eTn6AQDCgoNBQQCCwUKCgwMCgoNBgAADgUPBwoKAgcKCgMPDgEHDQABDAcFAQgIAAAFBg0DBQEHAw0BBA8BAQ0DAAkGDwQNBQUKCgIMAgoFBQoKCgoEAQQKBAMECgMHCgIKAwAADgUNDQ8MDgALDwAABQwDAwAABQsBCQoCBQELBgEJBQgKAgkLBAMCBwIKDQ8KCgIPAw4KCg8GBAYAAA0IAAAJAQUFAAEFCwEOBwwGDQoNCgQGBgMDBQgKBAIGCgoDBgMDCgoJAAoKDQUMCAAABgoICwAACQUMBwoNCAEPDQEAAAANDwEMBgUADgICDAgDCgoECQwKAwEADwMLCQoEDgE=",    // 140: 白色羊毛 (white_wool)
    "EPmTK/mEIOxtC+lpCPd7GfV4Fu5vDvZ7GPmCHudoB/V5F/N1E/FzEeprCuNjAvmAHQkCCQkMBAMNCgQOCQsLCQ4MBQAADwQGBgkODQYODgIGDwEGDAABCwYEAQcHAAAEBQwCBAEGAgwBAwYBAQwCAAgFBgMMBAQODg0LDQkEBAkODg4DAQMOCQIDDgIGDg0JAgAADwQMDAYLDwAKBgAABAsCAgAABAoBCAkNBAEKBQEIBAcODQgKAwINBg0ODAYJCQ0GAg8ODgYFAwUAAAwHAAAIAQQEAAEECgEPBgsFDAkMCQMFBQICBAcJAw0FDg4CBQICDg4IAAkODAQLBwAABQ4HCgAACAQLBg4MBwEGDAEAAAEMBgELBQQADw0NCwcCCQ4DCAsJAgEABgIKCAkDDwE=",    // 141: 橙色羊毛 (orange_wool)
    "ENZg0cpSwbI5qLU8q8NKucFHtrc+rcNJuMlQv7A3psFIt6syob5Es7tCsbM6qcdOvQIDCQkNBAIOCgQLCQwMCQsNBQAADwQGBgkLDgYLCwMGDwEGDQABDAYEAQcHAAAEBQ0DBAEGAw0BAgYBAQ0DAAgFBgINBAQLCwMMDgkEBAkLCwsCAQILAgMCCwMGCw4JAwAADwQNDQYMDwAKBgAABAwDAwAABAoBCAkOBAEKBQEIBAcLAwgKAgMDBg4LDQYJCQMGAw8LCwYFAgUAAA0HAAAIAQQEAAEECgEPBgwFDQkNCQIFBQMDBAcJAgMFCwsDBQMDCwsIAAkLDQQMBwAABQsHCgAACAQMBgsNBwEGDQEAAAENBgEMBQQADw4DDAcDCQsCCAwJAwEABgMKCAkCDwE=",    // 142: 品红色羊毛 (magenta_wool)
    "EE7F50nC5DGl0y6e0EK83z643TSp1UG730jB5Cyazj+53jqz2jiw2S+h0kfA4zWr1gkCCQkMBAMNCgQJCQsLCQkMBQAADgQPBgkJDQYJCQIPDgEGDAABCwYEAQcHAAAEBQwCBAEGAgwBAw8BAQwCAAgFDwMMBAQJCQ0LDQkEBAkJCQkDAQMJCQIDCQIGCQ0JBgAADgQMDA8LDgAKDwAABAsCAgAABAoBCAkNBAEKBQEIBAcJDQgKAwINBg0JDA8JCQ0PBg4JCQ8FAwUAAAwHAAAIAQQEAAEECgEOBgsFDAkMCQMFBQICBAcJAw0FCQkGBQICCQkIAAkJDAQLBwAABQkHCgAACAQLBgkMBwEPDAEAAAEMDwELBQQADg0NCwcCCQkDCAsJAgEADwIKCAkDDgE=",    // 143: 淡蓝色羊毛 (light_blue_wool)
    "EP7ZP/3UNfa9H/W6HPvOLfrKKvfAIfvNLP3TNPW4G/vLK/nHJvjEJPa7Hv3SM/fBIQMCCQkMBAMNCgQJCQsLCQkMBQAADgQPBgkJDQYJCQIPDgEGDAABCwYEAQcHAAAEBQwCBAEGAgwBAw8BAQwCAAgFDwMMBAQJCQ0LDQkEBAkJCQkDAQMJAwIDCQIGCQ0JBgAADgQMDA8LDgAKDwAABAsCAgAABAoBCAkNBAEKBQEIBAcJDQgKAwINBg0JDA8JCQ0PBg4JCQ8FAwUAAAwHAAAIAQQEAAEECgEOBgsFDAkMCQMFBQICBAcJAw0FCQkGBQICCQkIAAkJDAQLBwAABQkHCgAACAQLBgkMBwEPDAEAAAEMDwELBQQADg0NCwcCCQkDCAsJAgEADwIKCAkDDgE=",    // 144: 黄色羊毛 (yellow_wool)
    "EIbMJnzDG2exGGawGGiyGHa+GXO8GGq0GHW+GGmzGHvDG2SvGHS8GHC5GF+qGG63GAsECwsPBQMCDAUOCw0NCw4PBgAACgUHBwsOAgcOCwQPCgEHDwEBDQcFAQgIAQAFBg8EBQEHCQ8BAwcBAQ8EAAoGDwMPBQUODgINAgsFBQsOCw4DAQMOCwQDDgQHDgILCQAACgUPDw8NCgAMBwAABQ0EBAAABQwBCgsCBQEMBgEKBQgLAgoMAwkCBwIODwcLCwIHCQoODgcGAwYAAA8IAAAKAQUFAAEFDAEKBw0GDwsPCwMGBgQJBQgLAwIGDg4JBgkEDg4KAQsODwUNCAAABg4IDAEACgUNBw4PCAEPDwEAAQEPBwENBgUACgICDQgJCw4DCg0LCQEBDwQMCgsDCgE=",    // 145: 黄绿色羊毛 (lime_wool)
    "EPSyyfSnwOx+oeZ4nPSatfSUse+DpPSYtPSlvuR1mvSVsvSOrPOKqul7nvSivPCEpQkCCQkMDgMNCgQJCQsLCQkMBQAADgQPBgkJDQYJCQIPDgEGDAABCwYEAQcHAAAEBQwCBAEGAgwBAw8BAQwCAAgFDwMMDgQJCQ0LDQkODgkJCQkDAQMJCQIDCQIGCQ0JBgAADgQMDA8LDgAKDwAABAsCAgAABAoBCAkNBAEKBQEIBAcJDQgKAwINBg0JDA8JCQ0PBg4JCQ8FAwUAAAwHAAAIAQQEAAEECgEOBgsFDAkMCQMFBQICDgcJAw0FCQkGBQICCQkIAAkJDA4LBwAABQkHCgAACAQLBgkMBwEPDAEAAAEMDwELBQQADg0NCwcCCQkDCAsJAgEADwIKCAkDDgE=",    // 146: 粉红色羊毛 (pink_wool)
    "EEdPUkVMT0RLTkBGSTs/Qzo+QUJISzc6Pjk9QTxBREFIS0FHSj9ESD5DRjo/QjxBRQgECAgNBgUOCwYHCAwMCAcNAwAAAgYPCQgHDgkHBwQPAgEJDQABDAkGAQoKAAAGAw0EBgEJBA0BBQ8BAQ0EAAIDDwUNBgYHBwQMDgcGBggHBwcFAQUHCAQFBwQJBw4ICQAAAgYNDQ8MAgALDwAABgwEBAAABgsBAggOBgELAwECBgoHBAILBQQECQ4HDQ8IBwQPCQIHBw8DBQMAAA0KAAACAQYGAAEGCwECCQwDDQgNCAUDAwQEBgoIBQQDBwcJAwQEBwcCAAcHDQYMCgAAAwcKCwAAAgYMCQcNCgEPDQEAAAENDwEMAwYAAg4EDAoECAcFAgwIBAEADwQLAggFAgE=",    // 147: 灰色羊毛 (gray_wool)
    "EJmZk52dl4eHf4SFfJSUjpGSi4mJgZOUjYODepKSi4+Ph42NhYaGfX9/dZiYkYqKggMCCAgLDgMMCQQNCAoKCA0LBQEBDgQPBggNDAYNDQIPDgAGCwEACgYEAAcHAQEEBQsCBAAGAgsAAw8AAAsCAQAFDwMLDgQNDQwKDAgODggNDQ0DAAMNAwIDDQIGDQwIAgEBDgQLCw8KDgEJDwEBBAoCAgEBBAkAAAgMBAAJBQAABAcNDAAJAwIMBgwNCw8ICAwPAg4NDQ8FAwUBAQsHAQEAAAQEAQAECQAOBgoFCwgLCAMFBQICDgcIAwwFDQ0CBQICDQ0AAQgNCw4KBwEBBQ0HCQEBAAQKBg0LBwAPCwABAQALDwAKBQQBDgwMCgcCCA0DAAoIAgABDwIJAAgDDgA=",    // 148: 淡灰色羊毛 (light_gray_wool)
    "EBaWmBabnBV/jBWCjRWSlRWQlBV+ixWNkxWEjhWPlBWOkxV5iRWKkRWIkBWAjBaUlwYDBgYNBAIOCgULBgwMBgsNBwEBDwUICAYLDggLCwMIDwAIDQEADAgFAAkJAQEFBw0DBAAIAw0AAggAAA0DAQAHCAINBAQLCwMMDgsEBAYLCwsCAAILBgMCCwMICw4GCAEBDwQNDQgMDwEKCAEBBQwDAwEBBQoAAAYOBAAKBwAABQkLAwAKAgMDCA4LDQgGCwMICA8LCwgHAgcBAQ0JAQEAAAUFAQAFCgAPCAwHDQYNBgIHBwMDBAkGAgMHCwsIBwMDCwsAAQsLDQQMCQEBBwsJCgEBAAUMCAsNCQAIDQABAQANCAAMBwQBDw4DDAkDBgsCAAwGAwABCAMKAAYCDwA=",    // 149: 青色羊毛 (cyan_wool)
    "EJdDzYYwtXEkpW0jooAssH0qrXMmpn8sr4UvtGwioX4rrnopq3cnqW8ko4Qvs3QmpwMCCQkMBAMNCgQJCQsLCQkMBQAADgQPBgkJDQYJCQIPDgEGDAEBCwYEAQcHAQAEBQwCBAEGAgwBAw8BAQwCAAgFDwMMBAQJCQ0LDQkEBAkJCQkDAQMJAwIDCQIGCQ0JAgAADgQMDA8LDgAKDwAABAsCAgAABAoBCAkNBAEKBQEIBAcJDQgKAwINBg0JDA8JCQ0PAg4JCQ8FAwUAAAwHAAAIAQQEAAEECgEOBgsFDAkMCQMFBQICBAcJAw0FCQkCBQICCQkIAQkJDAQLBwAABQkHCgEACAQLBgkMBwEPDAEAAQEMDwELBQQADg0NCwcCCQkDCAsJAgEBDwIKCAkDDgE=",    // 150: 紫色羊毛 (purple_wool)
    "ED5NsjtApjEzljAylTE0lzk9ozg8oi8ylDc6nzI1mDg7oTpApjc6oDU4nTQ3mzo/pQcEBwcOBQMCDAYHBw0NBwcNCAAADwYJCQcHAgkHBwQODwEJDgEBDQkGAQoKAQAGCA0EBQEJBA4BAwkBAQ0EAAsIDgMNBQUHBwINAgcFBQcHBwcDAQMHBwQDBwQJBwIHCQAADwUODg4NDwAMCQAABg0EBAAABgwBCwcCBQEMCAELBgoHAgsMAwQCCQIHDgkHBwIJCQ8HBwkIAwgAAA4KAAALAQYGAAEGDAEPCQ0IDgcNBwMICAQEBQoHAwIIBwcJCAQEBwcLAQcHDgUNCgAACAcKDAEACwYNCQcOCgEODgEAAQENCQENCAUADwICDQoEBwcDCw0HBAEBDgQMCwcDDwE=",    // 151: 蓝色羊毛 (blue_wool)
    "EH5QL4NUMm1EJnNIKWtCJGhAI3hMLHZKKnhLK2c/InZKK3BGJ2lBJHxPLmE8IHtNLQUECQkLDwUMCgYOCQMDCQ4LBwEBDQYCAgkODAIOCQQLDQACCwEAAwIGAAgIAQEGBwsEDwACBAsABQIAAAsEAQAHCwULDw8ODgQDDAkPDwkOCQ4FAAUOBQQFDgQCDgwJAgEBDQ8LCwsDDQEKAgEBBgMEBAEBBgoAAAkMDwAKBwAABggJBAAKBQQEAgwOCwIJCQQCAg0ODgIHBQcBAQsIAQEAAAYGAQAGCgANAgMHCwkLCQUHBwQEDwgJBQQHDg4CBwQEDg4AAQkOCw8DCAEBBw4ICgEBAAYDAg4LCAALCwABAQALAgADBw8BDQwEAwgECQ4FAAMJBAABCwQKAAkFDQA=",    // 152: 棕色羊毛 (brown_wool)
    "EGWGGVBmHlFoHVx4Fk1hIU5jIFhzGFZwGVhyGFt4FldxGVVtGlNrG09kH0pdI1t3FwQBBAQMBgUNCgYOBAsLBA4MBwAADwYCAgQODQIODgECDwMCDAMDCwIGAwgIAwAGBwwBBgMCAQwDBQIDAwwBAAkHAgUMBgYODg0LDQQGBgQODg4FAwUOBAEFDgECDg0EAQAADwYMDAILDwAKAgAABgsBAQAABgoDCQQNBgMKBwMJBggODQkKBQENAg0ODAIEBA0CAQ8ODgIHBQcAAAwIAAAJAwYGAAMGCgMPAgsHDAQMBAUHBwEBBggEBQ0HDg4BBwEBDg4JAwQODAYLCAAABw4ICgMACQYLAg4MCAMCDAMAAwMMAgMLBwYADw0NCwgBBA4FCQsEAQMDAgEKCQQFDwM=",    // 153: 绿色羊毛 (green_wool)
    "ELg0LJkkIawsJJ8mIZYjIacpI5UiIaQoIpskIZ0lIaYpIqwrJKUoIpAhIKEnIpcjIQYBBgYDBQQPDAUNBg4OBg0DBwAACwUJCAYNDwgNDQEJCwIICQICDggFAgoKAgAFBwMBBQIIAQMCBAkCAgMBAAsHCQQDBQUNDQ8ODw0FBQYNDQ0EAgQNBgEEDQEIDQ8GAQAACwUDAwkOCwAMCQAABQ4BAQAABQwCCwYPBQIMBwILBQoNDwsMBAEPCA8NAwkGDQ8JAQsNDQkHBAcAAAkKAAALAgUFAAIFDAILCA4HAwYDBgQHBwEBBQoGBA8HDQ0BBwEBDQ0LAg0NAwUOCgAABw0KDAIACwUOCA0JCgIJCQIAAgIDCQIOBwUACw8PDgoBBg0ECw4GAQICCQEMCwYECwI=",    // 154: 红色羊毛 (red_wool)
    "EBwcICUlKQ8QFQ4PFA0OExkZHRcXGwgKDxASFhITFxgYHAwNEhcYHBUVGRsbHxMUGAsCCwsPBQQDDAUHCw0NCwcNBgEBDgUICAsHAwgHBwIJDgAICQEADQgFAAoKAQEFBg0CBQAIAg8ABAgAAA0CAQAGCQQNBQUHBwMNAwsFBQsHBwcEAAQHCwIEBwIIBwMLAgEBDgUPDwkNDgEMCAEBBQ0CAgEBBQwAAAsDBQAMBgAABQoHAwAMBAIDCAMHDwgLCwMIAg4HBwgGBAYBAQkKAQEAAAUFAQAFDAAOCA0GDwsNCwQGBgICBQoLBAMGBwcCBgICBwcAAQsHDwUNCgEBBgcKDAEBAAUNCAcJCgAJCQABAQANCAANBgUBDgMDDQoCCwcEAA0LAgABCQIMAAsEDgA=",    // 155: 黑色羊毛 (black_wool)
    "BZhfRZZdQ5RbQ5xdQZtgRQABAQEBAAAAAgMAAQEBAQAAAwQEBAQDAQEEBAQCAAABAAIBAQIBAQEAAQAAAwQDAAAAAAMDAgAEBAMBAQEBAQAEBAQBAQEBAQEBAwQEBAQDAQEAAAABAQEAAgAAAQEBAQAAAAQEAQAEBAQEBAMAAQIBAQABAQEBAQICAgEBAAAAAwQEAgQDAwMDBAQEAAQEBAABAAABAQEAAQAAAQEBBAAAAAQEBAQEAQIBBAQEAAAAAgMDAAEDAAAEBAMDAAQEAgABAQICAgEBAAABAQEBAQMABAQEBAMDAQEBAgEAAwQEAAADAQEBAQEAAwQEAwEBAAEBAQECBAQDAAAAAQEBAAA=",    // 156: 陶瓦 (terracotta)
    "ENKxodGxoc+voNKzotGxoNK0otS2o9O0o9Gxos+un9O0otKvoM+vn9O2o9W3pNK0owECAgILAw4HAgYNBAkJCQQBAAYOBw8BBAQFBg0CAAACCAIBBAwJDAQKAwUDCA0DBAUNAwsJCQIAAAEBAwAAAAQDBgYKBQkJCwsCDg4AAQMEBgMHCAsAAAAAAAMFBQMBBgoNDwgEAgAACwIBAw0HCgsHAAQCCgoCDQYAAQAAAwcHBwcPCQEMAQEBDwYGBgYOAAcAAQwMAgECAAQBAQUFDgYAAAgMAg4OCwMFBgYAAwACAgAAAQIAAwgGBgcFBQYHAAsBAQAECwIBDgYEAgsDAAMDBQUNBQ0ADAQLDAILAA4GAAUICwkBCwIBCAUKAAwLCggDAwUFBwYPAw8DCwsJAAM=",    // 157: 白色陶瓦 (white_terracotta)
    "EJ9SJKJTJqBTJaJTJKBSJKJUJ6BTJqJUJqNVJ6JSJKJTJaRWJ6NWJ6dXKaRXKKVXKQIAAAACBQ8LAA4OBAAAAAQCAw8NDQUABAIHDwwAAwMABgAABAAAAAQLBQwFBg4DAwgOBwkAAAABAQICAgEBAwQHDQ8LCAAAAAAADQ0KAgcEDQcMBgAKCgEBAQcICAcCDQsMBQYEAAENCQACBw4LCAAOAwQACwsACw4BAgEBBwwMDgsMAAAAAAACBQ4LDg8NAQwBAAAAAAAAAQIAAAwMDQ8DCgYAAA0NAAUIDQ8KAwMAAAMKAAAKBQYODQwICAsLAQAAAgMCCQAADQ0EAAADAQcFDAwOBg4DAAQJAAAJCg4NAQYGCQACCQACBggIAwAJCwYFBQYGDA0FBgUHCQAAAwU=",    // 158: 橙色陶瓦 (orange_terracotta)
    "EJVXbJVWa5NWa5VYbZZZbpVZbpdZbpRWbJVYbpZYbJNVaptcb5habpdabpFUaZpccAACAgIABA8MAgsMAQ4OCgEAAA8LCwQAAQAJDw0CAAACCAIAAQoOCgEMBQUFCA0JCQYMBAEODgIMAwAAAwMDAAEECwwMBg4KCgcCCwsJAAQBCwQNCAEJCQMDAwQGBgQACwwNBAgBAgAMAQIABgwMBgENAAECDAwCDAsDAAMDBA0NDQwNDgcKBwcABAsLCw8PAw0DBwoKAgcCAwAHBwUFCw8ACQgKAgsLCgUGCw8JAwACAgAJBwIJBQgLCw0GBgsMAwcHAAAAAQIHDwsBAgEDAwQFBAQMBQ8ACgEBDgIBCQsLAwUICg4AAQIACAYGAAIBDAgFBQUFDQsEBQQEAQoKAAU=",    // 159: 品红色陶瓦 (magenta_terracotta)
    "EHBsinJsim9riXJtinNui3BsiXJuinVujHNuinJriW9qiHZvjHJui3VvjG9qiXVuiwACAgIAAw0EAg0EBQoKCgUAAQcNBwwABQUGDQQCAQECAAIABQIOAgUIAwYDAAYDAwYEAwkOCgIPAQAAAAEBAQUDBwcIBgoKCgACCwsBAAMFBwMEAAIBAQEBAQMGBgMABwgEDAAFAgEHCQIAAwQECAIEAQUCCAgCCA8BAAEBAwQEBAQMCgACAAAADA8EDwcNAQQBAAICAgACAQUAAAYGCwcBAQACDgsLCgMGDQcBAwECDgEBAAIBAwAPDQQGBgQEAQAAAAEFCQIACw8FAgIDAQMDBgYEAAQBAgUJCgIJAQ0HAQAACQoACQIAAAYIAQIJCAADAwAABAcMAAwDCQoKAQM=",    // 160: 淡蓝色陶瓦 (light_blue_terracotta)
    "ELiDIrqGJLqFJLmEI7mDI7mDIrqEI7uGJLmFJLqDIbqFI7iCIb2HJLyHJbqGJbqHJAMAAAAEDgwMAAwMBQsLCwUDBgwMDA4DBQMBDA0LBgYACAADBQsLCwUMAQ8BCA8HCgcMAQkLCwAMAgMDAQICCQUBDAwMBwsLCwQADAwKAwEFDAENCAUKCgICAgEHBwEDDAwNDggFAAQMCQADBwwMBwUNBgUADAwADAwCAwICAQ0NDQwPCwQLBAQDDgwMDAwNAg0CBAsLAAQAAgMEBA8PDA0JCggLAAwMCwEHDAwKAQYAAAYKBAAKAQMMDA0HBwwMAgQEAwYDCQAEDQwFCwUBAgEBDw8MAQ0JCwUJCwAJCgwMAgEICwsDCQADCAcHBgAJDAgBAQEBDQwOAQ4BCQsLBgE=",    // 161: 黄色陶瓦 (yellow_terracotta)
    "EGd1NGh3Nmd0M2R0M2d3Nmd1NWZ0NGd1Nmh1NGl3N2t5N2RzMmh3N2x5N2d1M2t3NgADAwMADA0PAw0KAgsLCwIAAA0NDQwAAg4BCgkDAAADBwMAAgsLCwIPBAQEBwEBDgEKAQILCwMPBQAAAAUFDgIBDQoPAQsLCwYDDQ0IAAECDQEJBwIICAUFBQEBAQEADQ8JDAcCAwUPAgMAAQoPAQIJAAIDDw8DDw0FAAUFAQkJCQ8MCwYLBgYADA0KDQ0NBQkFBgsLAwYDBQ4GBgQEDQoOCAcLCw0NCwQBDQ0IAAADCwAIBgMIBAcNDQkBAQoPBQYGAAAOAgMGDQ0CAwIABQEEAQEKBAoOCwICCwMCCAoNBQQHAgsAAgMABwEBAAMCDwcEBAQECQ0MBAwBAgsLAAQ=",    // 162: 黄绿色陶瓦 (lime_terracotta)
    "EKBNTp9MTaJOT6BNTaNPT6JNTp9LTKdSUqBOT6JPUKNQUKJMTKNOTqRQUKRQUaRRUQABAQEACQcPAQcPAwYGBgMABQcHBw4AAwMEDw8GBQUBCAEAAwYGBgMNCQkJCA8EDAoPBAsGBgENAgAACAICCwMEBw8NCgYGBgEBBwcMAAQDBwQOCAEMDAICAgQKCgQABw0PCggDAQIOCwEABA8PDQEOBQMBDQ0BDQcCAAICBA4ODg8PBgAGAAAACgcPBwcHAg4CAAYGAQABAgMAAAkJBw8LDAgGAQcHBgkKBwcMAgUBAQUMAAEMCQAHBw4KCg8PAgEAAAUDCwEABwcDBgECAgQJBAQPCA8LBgMLBgELDA8HAggICwYACwEACAoNBQELDQgJCQgIDgcKCAoECwYGBQk=",    // 163: 粉红色陶瓦 (pink_terracotta)
    "EDorJDkqIzkpIzoqJDkqJDssJDoqIzkpIjopIzwtJTsrJDkrJDgoIjgpIjwsJDssJQQCAgICAAkFAQUFAQwMDQEEBg8JCg8BAQEABQACBgYCBA0BAQcNBwEKAAAABAUABgAFAAgNDAIDAwQECwMDBgEADgUKAAwNBwICCQkDBAABDgAABAIDAwMDAwAAAAAEDgoAAAQBAgMKCAIEAAUFAAIABgECCgoCBQUDBAMDAAAAAAUADAEHAQEEAAUFBQ8JAwADAQcHAgECAwEBAQAACQ8GAwQHAgkJBwAACQ8DAAYCAgYDAQIDAAQFCQAAAAUFAwIBBAYBCAIBCQ4BAgIAAwAAAAAFCw8GBwEIDQIIAwkOAwsEBwwECAIEBAAABgEICgQAAAsLAA4ACwAACAcNBgA=",    // 164: 灰色陶瓦 (gray_terracotta)
    "EIdrYoVpYIdqYYptY4dqYIdrYYhsYoZqYYdsYodpYItuZIpsYohsY4RoX4ptZIttZAIBAQECAAoDAQMDBA0NDQQCAg4KDwwFBAQFCgwBAgIBAAEFBAEBAQQLAAgAAAYFBAYDAAkBDQELAAICBQAABAQADw4LBg0NAQcBCgoFAgAEDwAMAAEFBQAAAAAGBgACDwsMCAAEAQAPCQECAAMDBgEMAgQBCwsBAwMAAgAAAAwMDAMIDQcBBwcCCAMDAw4KAAwABwEBAQcBAAQHBwgICg4EBQABAQoKAQAGCg4FBQIBAQIFBwEFAAADCgwGBgMDAAcHAgIECQEHCgsEAQEFAAAACAgDCAwEAQQJDQEJBQMPAAgACQ0CCQECAAYGAgEJCwAAAAgIDA8IAAgACQENAgA=",    // 165: 淡灰色陶瓦 (light_gray_terracotta)
    "EFZaWlVZWldcXFZcXFhcXFZbW1ZaW1VaWlVYWFZbXFZZWVdbW1lcXFteXVldXVleXQYBAQEGAg0OBw0PAAgICAAGAA0NDQ4HAAACDwQIAAABCQcHAAgICAAMAwMDCQ8LAAQPAgoICAEMBQYGAwUFAAoCDQ4MBAgICAEBDQ0LBgIADQIECQELCwUFBQIEBAIGDQwEAgkAAQYMCgEGBA8MBAEEAAABDAwBDA4FBgUFAgQEBA4CCAcIBwcGAg4PDg0NBQQFBwgIAQcBBQAHBwMDDQ8ACwkIAQ0NCAMEDQ0LBQABAQALBwELAwYODQQEBA8OBQEHBgAACgEHDQ0ACAEFBQIDAgIPAw8ACAAKCAEKCw8NBQMJCAgGCgEGCQQEAAoKDAkDAwMDBA0CAwICCggIAAM=",    // 166: 青色陶瓦 (cyan_terracotta)
    "EHNEVHZGVnZFVnZFVHdIV3RFVXZFVXZHV3dHV3tJWXpJWXZGV3ZEVHdGVnNEU3ZIVwIAAAACCAkKAAkKAw4ODgMCBgkJCQoFAwMECgQABgYACwAFAw4ODgMKBw8HCwQNAwQKCAwODgANAQICAQEBAwMICQoKBA4ODgUACQkNAggDCQgECwANDQEBAQgEBAgCCQoEBAsDAAIJDAACCAoKBAAEBgMACgoACgkBAgEBCAQEBAoEDgUOBQUCBAkKCQkJAQQBBQ4OAAUAAQMFBQ8PCQoDDQsOAAkJDgcECQkNAQYAAAYNBQANBwIJCQQEBAoKAQUFAgYDDAAFCQkDAAABAQgHBAQKDwoDDgMMDgAMDQoJAQ8LDA4CDAACCwQEBg4MCgsHBw8PBAkEBwQIDA4OBgc=",    // 167: 紫色陶瓦 (purple_terracotta)
    "EEo7W0k6Wko8XEs9XEo7Wko9XEw+XEk5WUk7W0w9XEo7XEo6Wkk6WU0/XU0+XEw+XQABAQEAAg0JAQYGBAcHBwQAAA8NCQIIBAQFBgMBAAABCggIBAwHDAQJAgUCCgYABAMGAgsHBwEAAAAAAAAABAQCDgYJAwcHBwEBDQ0AAAIEDgIDCgEAAAAAAAIDAwIADgkDBQoEAQAJCwEAAAYJAwEDAAQBCQkBBgYAAAAAAgMDAwkFBwgMCAgABQYGBg8NAAMACAwMAQgBAAQICAUFDQ8EAAoMAQ0NDAIDDQ8AAAABAQAACAEAAgoGDQMDAwYJAAEIAAAECwEIDQ4EAQEAAAICBQUGBQ8EDAQLDAELAA0OAAUKBwcACwEACgMDAAwLCQoCAgUFAw4FAgUCCwcHAAI=",    // 168: 蓝色陶瓦 (blue_terracotta)
    "EE00JEwyI00zJE0yI040JE0yJEwxIk81JVA2JU82JU80JE82JksxIlA2JkwxI0swIQUBAQEFAAsHAQkJAw8PDAMFAwsNBwABAwIACQQMAwMBAgwBAwYMBgMKAAAAAgkEAAQJAAMMDAEKAgUFAAICAwMACAcKBA8MBg4BDQ0CBQADCAAEAgECAgICAgAEBAAFCAoEAAIDAQUKAwEFBAkHBAEEAwMBCgoBBwcCBQICAAQEBAcADAEGAQEFAAcJBwsNAgQCAQYGAQEBAgIBAQAADQsDAgIGDg0NBgAECAsCAAMBDgMCAQECAAUHCAQEBAkHAg4BBQMCAwEBDQoDDAEAAgAAAAAJAAsDBgMDDAEDAgkIAgACBg8FAwEFAgQEAwEDCgIAAAAABAgAAAAAAwYMAwA=",    // 169: 棕色陶瓦 (brown_terracotta)
    "EEtSKUtSKkxTKkxUK01UK0tSKExSKUxSKktTK01ULE9WLE5VLExULE5WLU1VLEpSKAEAAAABDA0OAAoOAA8PDwABBw0KCwwBAAACCg4ABwcACAEBAAUPBQAEAwMDCA4EAgQOAwYPDwAEAgEBAgICBgUDCgsEBA8PBQEACgoCAQMACgMJCAACAgICAgMEBAMBCgQODAgAAAcJBgABBA4LBAAJBwAABAQABAsCAQICAwkJCQ4MDwEFAQEBDAsKCw0NAgkCAQUFAAEAAgABAQMDCg0GAggFAAoKBQMECg0CAgcAAAcCAQACAwELCgkEBAoOAgEBAQcABgABDQoAAAACAgMDAwMOAw0GBQAGDwAGAgoKAgMIBQ8BBgABCAQEBwUGBAgDAwMDCQoMAwwDBgUPBwM=",    // 170: 绿色陶瓦 (green_terracotta)
    "EI07Lo49L448Lo47LpA+L447LY4+MJE+MJA9LpJAMY06LZI/MJE/MJA+MJNAMZRAMgIAAAADDQ4JAA4JAwoKCgMCAg4PDw0BAwEECQwKAgIAAQABAwoKCgMLBgYGAQkECAcJBAUKCgAHAQICAQEBAgUEDwkLBwoKCgAADw8IAgQDDwQMAQAICAEBAQQHBwQCDwsMDQEDAAMPBQACBAkJBAAJAgMACwsACQ4BAgEBBAwMCQkMCgAKAAACDQ4JDg4PAQwBAAoKAAAAAQEAAAYGDwkCCAEKAA8PCgYHDw4IAQIAAAIIAAAIBgEODwwHBwkJAQAAAgIBBQAADw8DCgABAQQGBAQJAQkCCgMFCgAFCAkPAQEBBQoCBQACAQcEAgAFCwEGBgEBDA8NAQ0EBQoKAgY=",    // 171: 红色陶瓦 (red_terracotta)
    "ECUWECUXESUXECYYESQWECUWDyQVDyQWDyYXEScZEicYEiUYESYYEicYEScXEiYZEgAEBAQAAQkDBAkDAAYGBgAAAAoJDgwCAAICDwMHAAAEAQQCAAcGBwADAQsBAQMCAggDAQUGBgQIAgAAAgICBQUBCgwDCAYGBQAECQkCAAEACgEDAQUCAgICAgEICAEACgMDAQEABAAOBQQAAgMDCAUMAAAEAwMEAw0CAAICAQMDDAMLBgAHAAAAAQ0DDQoJAgMCAAcHBAAEAgIAAAsLCQwFAgEHBAkJBQEICQoCAgAEBAACAAQCAQANCQMICAMDAgAAAAACBQQACQ0ABwUCAgEBCwsDAQ8FBwAFBwQFAgMKAgEBBQYABQQAAQgIAAcFAwEBAQEBAwoBAQEBBQUGAAE=",    // 172: 黑色陶瓦 (black_terracotta)
    "EPmAHRacnPmlN/qtRfn//hzGxhu6uhajo/qpPReoqNlcAPBmAOFhAP/kvRV3iBesrAAAAQACAwICAQQEBQUFBgAAAAcAAAgIAgkKCwsLDAYGAQcHAgIDAgcHDAsMDAoMBgAAAgEBBwcJDAsAAAALDAUCAAIBDAwACwwAAAEADAUFAgIDBwoLAAwLAAAAAAwFAQgCAgcAAAQMDAwAAAwGAQEICAcJDAsNBAAMDAwABQEBAQEHDAoMDA0EAAICAAYFAQQLDAsAAAwMBAQIAA4OBgUEDAwAAAAADAgNAgAODg4FBQwMAAEAAAwCAAAFAQ4OBQULCgAAAAwAAAEBBQUBDgYFCwwLDAwBBgUPAQEFBQICBQULDA8BDg4GBQ8BAQICAQAFBQEBDg4ODgYFBQUCAQE=",    // 173: 橙色带釉陶瓦 (orange_glazed_terracotta)
    "CsdOvd1o2stYwslSwPS1y/Glv7Mzqakwn50tldRgzwABAgEDAQQFBQQCAgABAAEAAQABAgQFBgYFBAIAAQABAAECAQUEBgcHBgQFAAEAAQABAgUFBwgAAgcGBAQCAAEAAgQFBwcAAgACBgcEBQAJAgUFBwYAAAMDAwAGBwQFAgUFCAYAAAIDAwMAAAcIBAUFBwgIBwYGAwMGBwgHBwgEBQUEBAUFBgMABgUEBAQEBAABAgECBQcDAgcEAgABAAEAAQABAAQHAAMHBAkAAQABAAEAAQAEBwMACAQJAgEAAQABAAEABAcAAAYEAgABAgEAAQABAAQHBwYGBQkAAQIBAAEAAQAFBAQEBAUCAAEAAQABAAEDAQMBAwEDCQABAAE=",    // 174: 品红色带釉陶瓦 (magenta_glazed_terracotta)
    "DiGEvjc5mzqz2k253Ve93ywuj/n//iOJxyB+tykshdv4+zCu2Mnz+Ob/+wABAQIDAwQDAQUEAgYHAwcHCAEBAgMDAgkFAgMGCAIDBwcABQEEAwIFCQMDCggHBwcHBwAJAwsFBQEDAgoGBgYABwcHCQsFAQwGBgwHCAACAgAHBwkFBQoGBgwHAgcHBwMCAAcFAQwGBgwHBwMCBwcDBAIIAQ0GBgwIBwcEAgIHAQIDAgwGBgoABwcCAwMDAgUFAgIGBgoHBwcCAwMDAwMFCQECBgwABwcCAwQDAwICBwUJAQwABwcCBAMCAwMCAgYGCgwBCwMCDAYGBgwEAgIHCAcKBQULAwIMBgYGDAQCAgIHBgUJAQIDAgwGBgYMBAcCBwYHBQkFAgICDAYGBgw=",    // 175: 淡蓝色带釉陶瓦 (light_blue_glazed_terracotta)
    "Dv7YPfKwFf/snf/wt+6qDa18UKR2TPO2JZltRvCsDf/zxP7eX//uqrGCVgABAgIDAwIBAgAAAgQFBgYBAgIBBAcCAgECAgIEBAgGAgIBAgICAQICAQEBAAEJCAIHAgIAAgIBAgoDAwEACQkDAQIAAAsKAQwEAQIDAQsAAgECAgsKCgcKAQEBAgIBCwICAQIKCgcKDAIHAQcCBwABAgIBBwcKDAECAgcEAwEBAgECAwICAgEFAQICBAoFBgACAQIBBwIDAQUBAgoKBggAAgEDBwEBAgMBBggGCAYGAgIBAgIHAQQCAwgIBQcHAQQJAAECAgcBBAMGDQEBDQYNCQEAAQICDAoKBgQEBQUBBggBAQABAQcFBggEDQ0EAQYGCAELAAABBgYGAQYEAQ0=",    // 176: 黄色带釉陶瓦 (yellow_glazed_terracotta)
    "DIDHH//snarpZV6pGFmgF/KwFf/zxO6qDYXPIYvZIn/MGfO2JQABAgMDAwMDAwMDBAQFBgABBQQAAgICAgICAgIEBwEBAgQEAwAICAgCCAIAAgcGBQMAAwMDCAkICAgCAAIHBgUDAgADAwMICAgJAAAEBQEHAwIACAMDBAcHAAAEBQEFBAMCAAgIBAUBAQcEBAUBBQADAggACQUGCgoBBQsBBQQAAwICAAgLAQoKCgEBBQQAAgMCAAAICAUGCgoFBQQAAAIDAgICCAgEBQEFBAQAAAACBAIIAAgEBAUBBQQECAkAAAQEAgIEBQUBBQQAAAICAAQFBwcLBQEGBQQACAkCAgQLAQYGBgEFBQQAAAgIAAQLAQABBQcLBAAAAgICAAQFBgA=",    // 177: 黄绿色带釉陶瓦 (lime_glazed_terracotta)
    "B7i3rbSzqfS1y/OLqtlxmNZlj/SXswABAAICAwIEBQUFAwIEBQIBAAICBAUCAwICAgICAgQFAQICBAUEAgICBgMCBgMCBAICBAUEAgIGAgMDAgIGAgICBAUEAgIGAwIDBgICAgIDAwUEAgICAwMCBgIGAwMCBQICAwIGAgMDAgIGAwMGAgUEAgICAwIDBgICAgICAgIFBQQCBgMCBgIGAwMDBgIDBQUEAgMDAgIGAwMDBgICAgICAgIDBgICAgICAgICBAUDAwMCAgIGAwMDBgICBAUEAgMDAwICAwMGAgICBAUEAgICAgMDAgICAgIDBAUEAgIABAICAwMCBAQCAgUEAgIAAAUEAgMDAgUFBAIDAgIBAAA=",    // 178: 粉红色带釉陶瓦 (pink_glazed_terracotta)
    "DkdPUjY5PZmZmZ2dnVtscTM2OVFaXmR2e5WVlWByd0pSVT1ARUVNUENKTgABAQIDAQQEBQYEBwAAAQEBAQgCBAkEBQUGCQcAAAEBAQMCBgABAQEBAAkJCgAAAAICBgAAAQsMAAAMBAkKAAACAQANCgUFDQAFBQAEBAQJAQEABgYBBQEBBQUFDQQHBAEEBAkJAwMACwEBBQANDQYEBAkEBAMCAggBAQYNAQEBBAEBAAQHAgECAAEKCgELCAEBAQEABAIIAgMFBQUBCAIBAAQBAQQEBwICBQEBCwMBAAQHAAEFAAQJBAYADQ0IBgQEBAQABQUABAkKDQAGAwAEAAAEBAQFBQQCAgMIAwMBAA0ABwQABQECAgsFDQABAQAABAQAAQEDAgsBDQABAQA=",    // 179: 灰色带釉陶瓦 (gray_glazed_terracotta)
    "EMzQ0pmZmWByd8HGyHWEhhacnNXY2VdpbxagoJGRkReoqEdPUlttc19xdhSSklBXWgEABwAHAAIFBQgCAQ8BAAUAAAIAAgMAAAoCAQELAQAAAgIEBgQEAQMGAAEBDwEBAQAABgYAAAMBAQMAAQ8PCwsCAgQJCQMABgMBAAABAQEBAAAABgEBCQMGAAIAAAEBAgAAAAAEAAMEAAAABAAAAggMBwIEBAAAAAIAAAMEAAoFDAoIBQgEAwYDCQAAAQMACgIIBQUFBQIABgAJAAMBAAIHAgINDgUFAgADAQMAAQMAAAAAAQ0OBQ4EBAkBAAEBBAEBAQABDQUFBAMAAQYGAAAAAAEBAAwFBQIABgQGBAIHAQAAAQAHCAgCAAYCAAIAAAEBAAEABwICAgAABwAHAAE=",    // 180: 淡灰色带釉陶瓦 (light_gray_glazed_terracotta)
    "EBV3iDY5PRacnEdPUhNqecvP0To+QxV+kRajo9DW1xu6uhirqxV6jDI1OBeoqD1BRQAAAgMDCQUJCgMDBAQOCwQGAQILBQUJCgMDBAAHDggLAQECAgsFCgMDBAAABwgCAggIAAICCwMDBAAMAAAMAAACAgEBBgIDBAYBBgAAAAAEAgIBAQ0CAgIBDQEADAAEAw4OAQEGBAgCDwEBBwAEAwMFCQAHDAYBDwIIAAAEAwMKBQUHBwcNAQEIAgIEAwMKCQUDAAYBDQEBBg8CAgMKBQkDAwcNAQEBAQEGCAILBQkFAwQAAQEGDwYBAQACAgsFAwQAAAEBBAwAAQEEAAICCwMAAAAGBgAHAAEBDAQAAgICAAAAAAQDAwUFCAICCAENBwcAAAQDAwUFBQ4CAgIGAQA=",    // 181: 青色带釉陶瓦 (cyan_glazed_terracotta)
    "CokyuI40vqJU4CwsMmQfnJY2yTI1OGIfmFodjV8ekwABAgMDAwICAwAABAMDAwABAAECAwIAAgMABAAEAwAAAgEAAQIFAgMEAAMDAAAABAMCAQAFBQIDAAYDBgAFBAcDAwIBAAIDBAAGBgAFCAcHAwIBAQIAAgYEAAUFCAcHBwIAAgIDAgACBgMDCQcEAQACAgMDBAMCAQICAwcEAQQBAwMEAAAEAwIAAgMHCAUJAAAAAAYGAAMCAgIDCAgBBAAABAMDBgAGAwMDAwAIAAQABAADBgAACQcJBAUEAAQEAAMEAAAACQQHCAgEAAQEAAQDAwAFBAcIAAEBAAQHCQUHAwAFBAcEAAgEBAQHAQEFBAAFBAkHBAAAAQUBAQQHBwQ=",    // 182: 紫色带釉陶瓦 (purple_glazed_terracotta)
    "Biwuj0V30yMeQyAbOCOJxzxEqgABAgIAAwICAgICAwACAAABAAICAAMCAgICAgMAAgIABAAAAgMAAwMDAwMDAAACAgMEAAMFAQQEBAQBBQMAAAADAQABBAUAAAAABQQBAAICAwUBBQABBQEFAQAABQQAAgMBBQABBQEFAQUFAQAFBAABBQAFAQUEBQEFAQUFAAUBBQEFAAEFBAUBBQQFAAUBAAIAAQQABQEFBAUBAAEBAgICAgMFBAABBQQFAAEFAAICAwMCAgUBAAUBAAEDAgIAAAAAAAMCBQQAAAEAAAMDAgICAgAAAwMBBQEFBQAAAAMDAAICAAMCBQEFAQQEAQUAAQAAAgADAgMBAwIDAwUBAQA=",    // 183: 蓝色带釉陶瓦 (blue_glazed_terracotta)
    "D4NUMs2RfKR2TIZWMxV3iBZ9j5RqRat7UK+AVBeEl4xaNUdPUmA7H2pBItGahwABAAAAAAIDAQAEBQEFBAQBAAAGBwgCAwECBAQBAQUEAAAAAAcHAgACAQAECQEBBQAGAAACAAIACgEACwQJAQEABwICAAwHBgABAg0LBAUFAAcHAAwMBwIAAgEADQsEBAICBwcCBwgCAAoBCgoKAAwAAwMABgICBwYAAQINDQAMAQECCgAAAAYGAAIBDQ0MAAACAQEBAgoAAAAKAQIMDAwEBAAAAgEBAQIKCgIBCwkFBQQECwwACgIBAQICDgkFBQEBCQQLDAoMDQIBDg4ECwwFAQEJBAsKDAwNCwkFDAwEBAUBAQQEAAAMDAQFCwwEBQQEBAEFBAwNAAwEBAwEBQs=",    // 184: 棕色带釉陶瓦 (brown_glazed_terracotta)
    "EElbJHKbJF58Fo2nWdDW109iJnWgJWGBFsvP0VRoKEVWIWyVImaIF3qoJmZ/M8zQ0g4OBAQAAAQEAAMDAQYIBAMOAwQIBQkEBAAKAgENDAMEBAQIAwUDBAgCAAcGDQIMCAQIAwICDwQBDAcCBgsHAgMAAAkCDwQDBQICAQEHBwIDCgkDDwQDBQAFDQECAAAKCQQEBAQDAAICCgECAAULBgEEBAgBBQACAAoHAAUBBgEBAAoCDAcFAAAAAgoNAQsJAAMABQcCAQECAgAAAQEJBQMDAgICAQ0CBQoACQEGAAIDAQENBgYCBQALBgEGCwoHAwEBBgsCBQAGAQEBCwUAAgMIDAIHBwALAQEJAAAAAAUIBAMMAgwAAQEJBQIHAgUDBAMECAMDAAEBAAMDAwMIBAM=",    // 185: 绿色带釉陶瓦 (green_glazed_terracotta)
    "Co4gIIsfH5kiIrAuJs5LRKgrJNFWULgvJ8tCOs2RfAABAAABAAAAAgMDBAQFAwMAAAEAAQABAAAAAwYEBwUDAwAABQMDAwUCAAIGBgQHAwMAAAMHAwcDAwAABgYGBAQDAAAGBAQEBAgAAQQGBAQGAAACBgQEBAQEAAAAAQIEBAACCAQDAwMHBAIAAQEAAAQDCAQDBQUDAwcGCAMFAgACAwQEAwUICAMDBAYHAwUCAAcIBAQDBAQFAwQEAwMDCAIDAwgEBAYEBQMEBAcDAwQEAwUDCAQEAwUHBAQDAwcEBgkDBQMDAwUDCAYEAwUDBgkJCQMDBwMDCAYIBAMEBgkJBAkJBgQEBAQECAMEBAkJAwMECQkGBAQECAcDBAkJAwM=",    // 186: 红色带釉陶瓦 (red_glazed_terracotta)
    "EI4gIB0dIZkiIgAAAEUQEBERERgYGzY5PSwsMisrMYsfHycnLiQkKwYGBjo+Q1cNDQgIAgAICQAAAwgMAwMDAwsIAAICCggACgMIAwQCCgQNAgICCggJCQwFCAMCBgMKBQACAAsJDAAABAsDAAQGAAUMAgsJCAgGAAAEAwQAAAQGCAkJCAgJCwYAAAANDQUGAgACCQIGCwULAwYFAQAKAgEKAAsAAgUJAAACAgEKDwEBAwMFBAAABQIIDwIBAAEBAQkJCAwEAgYADwAKAQEBAQEMBQMDAwAGAAIKAQEHBw4OBQQAAgQNAQQEAQEHBwEBAQUAAwYCDQACCgEHBwEHBw4DAAYDAg0CDwEBDgEHBwcHBgQAAA8FAAEBAQ4BBw4HBwwDAwUNAAQBAQEHAQ4HDgc=",    // 187: 黑色带釉陶瓦 (black_glazed_terracotta)
    "Bs/V1s7U1dDW19HW187T1M7U1AABAgACAQICAAACAgAAAgABAAACAgEAAAEAAgAAAgIAAQACAAABAAEBAgEBAQIBAQECAAIBAQMCAQEBAAADAAACAAICAgIAAQABAQACAgAAAAMCAAEAAAIBBAEBAQQCAAEAAAABAgICAAACAAECAAAAAAEBAQUCAAICAgAAAAABAAICAAIAAgECAAICAgIAAQAAAgEAAgICAAAAAQEAAQADAgIBAQAAAAEBAQIAAgECAgIAAgEAAAAAAAAAAAACAAEAAgECAgABAQIDAgAAAQEBAgECAgIAAgEBAAIDAAIAAgIBAAACAgACAAECAAIBAQEBAgECAgECAAECAgACAAI=",    // 188: 白色混凝土 (white_concrete)
    "CuFjAt9gAOFiAeFhAOBhAOFiAuBgAN5gAOFjA+FhAQABAgMDAgEDAwQFAQMDBgMGAwMHBQgFBQYDAgEBAQEEBQYEAQIDAwEEBwEDAwQCBQgFBAEBBQUDAwMBBAgHAQABAQYIAQMEAAEIAwEDAgMFAwkFAgACBgcCAgMCBQMBCAMDAwIIAQUEBAcFBAIDAwYIAwEIAgMDAwgDAgICAgYEAwYBAwIFBAECAwMJBwQDBQMBAgQEAQIDBwUCBwkEBAQBCQEHBAEDAgYGBQYDAwECAwEIAQQAAwEBAgEBBQUFBwMDBQgFAwABCAEDAQYBAQQDAQIGBgUEAwgBBgMDAwQDAwEIBQgDAwUFBQIBAQYCAwIEAwMIBwMEAwMDBQgDBQU=",    // 189: 橙色混凝土 (orange_concrete)
    "Bqkwn6oxoKoyoKgvnqcvnacvngAAAQECAwECAQAAAAMBAQABAQECAgIAAgEAAwEBAAABAgEAAAEBAgABAQMAAQECAQECAwECAAIDBAEDAAMAAAEAAAADAQMAAgIAAwMCBAIAAQEDAgQAAgQBAAAAAgMAAAICBAACAAIDBAEEBAAAAAQCAgIDBQIAAQAAAQAAAAEBAgEBAwEAAgMAAAMBAgMAAgICAgIAAgMAAQAAAwACBAEBBAABAQQDAAAAAQABAQEBAgECAQADAAECAAQDAwMEAQIEAgMBAgACAAMAAQEAAQABBAIBAAAAAgAAAAIBAQAAAAEAAQMAAQEAAwACAAICAQAAAQEAAAAAAgMAAQQBAAE=",    // 190: 品红色混凝土 (magenta_concrete)
    "CCWKyCOJxyaKyCOHxSOIxSOIxiSKyCOJxgABAgMBAQQBBQEFBgUAAAAGAgYBAAEBBgABBQAGBAUFBgEEAAEGBQUBBAIGAAEGBgQEBAEBAwAGAAUFAAAGBAIBAQYDBgQBBAEBAQEBBgIBAQQBBAAEBQEBBAABAAUCBAUAAAAABgEBAQQFAAYFBgEAAQYBBgEFAQYDBgQFAAYBBQAGBQQFAAEGBAUGAQEFBQEBBgUABgMFBwEGBQYFBgEFBQQBAgEABgYDAwEEAAYGAQEGBgYABgUDBgYBBgYBBAEDAQUABgQEAQEBBQUDAAECAQcGBgQGBQEAAQEBAAEBBQYAAQYBAQUEBAUBBgYEAAEFAQQGAQEBAQAAAAYEBQE=",    // 191: 淡蓝色混凝土 (light_blue_concrete)
    "CvKwFfCvFfCuFfGvFfKxF/GwFfKxGO+uFfKwFvKxFgABAgMCAgMCBAAEAAAFAAMABgUHBAEHAAEFAgYCAAgIBAAEAgMHCAcDAwgBAwcDBAEJAQMHAAUABwMHAgUAAQADAAAABAQGAwgAAwEAAAEBCQgAAwYBAQcEBwQHAwICBgYDAAIDBgkIAQEBAQQIAAMJCAMEAwMAAwMDAwMDAwgDCAcIBgEJAgcAAgECAwEIBwMDBgAHBwMAAgMAAQABAwEIAQMDBwQAAAcECAgHBAIBBwgAAgIECAYHAgMDBwcECAgDBAEEBwAABQAEAAACBggBAwEIAgEDAwIDAgQCAQMDAgAHAAMCAAMDAAcECAQIBAEABAkHAwMHAQgDAAABCAM=",    // 192: 黄色混凝土 (yellow_concrete)
    "CF2oGF+qGWCqGl6pGF6oGF2nGF+qGmCqGwABAgEDBAMBAQMABQUDAwMDAwMAAwMDBgUGAQADAwUAAAMFAQUCAwEBBQUDAAUBBAEHAwADAwEHAAEBBQMDAQYDAwcBAwYDBAMBAwABAQAABQAAAwUAAwAFAQAEAwUCAAMFAwQFBgYBBAUBAQABAQUDBQIAAwYDAAUBBQUBAQEFBQUDBAUBAQIAAAcBAQUHAwEAAwIBAQIDAAIDAQECBAIABAMBAQMDAQABAwEBAwMFAQABAQMFAAMBBQUABQMEAwABAwMBAQMCAAcDAAMDAwAABgMBAAcFAwUFAwEFAAMCBwAABAABAAAAAQUDAQEBBwUFAAMDAAUAAQADBQMBAQE=",    // 193: 黄绿色混凝土 (lime_concrete)
    "CNRkjdRkjtZmkNVkjtZlj9ZnkNNkjdZmjwABAgICAwIAAgQDBAICAwMDBAMCBAACBAMFBAQEAgUDBAIEAwMFAgAEBAEEBAEDAgQCBAECAwIDAwQBBQIFBAQDAwMEBAIDAQIEAgMEAwUEAwQEBAQEAwMEAwQEAQIEAAMCBAUCAgMBAgMDBAQEBAQFBAUCBAMEBAIDBgMDAwYCBAICBAAFBAMEAgIDBAQCBAQEAwIFBAIEAwMFBAMEBAYFAQACBAECAwQCBAAABAQDAwQEBQMCBAICAgACAwQBAgMEBAMEAwICAAICBAQEAgQCBAQDBAMCAwQCAwICAwADBAMEAwEDBAQAAgEEAwIDBAAFAwQFAQIEAgUHBQIDAwA=",    // 194: 粉红色混凝土 (pink_concrete)
    "Azc6PjY5PTg7PwAAAQAAAAABAQEAAAAAAQAAAQABAAABAQABAQAAAAEBAQEAAQEAAQEBAAEBAQEAAAAAAAABAQEAAAEAAQABAQAAAQABAAEBAAEBAQECAQECAAEAAQABAAEBAAAAAQEBAQEAAAAAAAEBAQEBAQEBAAEAAAAAAAAAAQEAAAEAAAABAAAAAQEAAQEAAAEAAQABAAEAAAEAAAABAAAAAAABAQEBAAAAAAAAAQEAAQABAAAAAAEAAAEAAAAAAAEBAQAAAAAAAAEBAAEAAQAAAAAAAAEAAgAAAAEBAAAAAAABAAECAAABAAABAAAAAQAAAQEAAAABAAIBAAAAAAEAAgAAAAA=",    // 195: 灰色混凝土 (gray_concrete)
    "A35+dH19c3x8cgABAQIAAAEBAgACAQACAAIAAgEBAAEBAQICAQICAAAAAgAAAQEBAAEBAQACAQACAAABAAEBAQAAAQEAAQACAAEBAgACAQECAgEBAQICAQEBAAIAAQICAgEBAQEAAQEBAAEAAgICAgEBAQEBAQACAAEAAQEBAAEBAgABAQIBAgEBAQEAAQEBAgEAAAIBAQEAAgICAQAAAQECAQEBAAAAAQAAAAIBAQABAQABAAABAgABAgACAQABAQACAAABAgECAgICAgEBAAACAQABAgACAQABAgACAAIBAgEBAQECAAIBAgEBAQIBAAEAAQEAAAECAQIBAQEBAgABAQEBAgABAQA=",    // 196: 淡灰色混凝土 (light_gray_concrete)
    "BRV3iBZ4iRV2hxV3hxd4iQAAAAECAAMAAQEAAAABAgEAAgMAAQABAQEAAAAAAQECAAEBAAEBAAAAAgAAAAABAgEAAgEBAQAEAAIBAQQAAQEEAAAAAAAEAAABAQAAAAACAAACBAAAAgEDAQABAAQBAAEBAQIBAAACAQACBAECAQEEAwABAAMAAAIDAAIBAAEBAAIBAAAAAAIBAgEAAgACAAIEAgAAAAMAAAECBAIBAQABAQEAAAEAAgQAAAAEAgQBAAEAAAMBAQEAAAIBAAAEAQACAgACAAIBAAACAgABAQABAAEBAgEEAQEAAQEAAAAEAQAAAgEBAAAAAgIBAQEAAAECAAABAAAAAQIBAQIBAAA=",    // 197: 青色混凝土 (cyan_concrete)
    "BWUgnWQfnGMfm2UhnWQfmwABAQEAAQECAwADAQADAwAAAAADBAEDAQIBAQIBAwABAAQAAgEBAQEBAAEAAAEAAAABAgEAAwEBAwMCAAAAAAIAAwAAAQEAAQICBAEAAAAAAQAAAAMAAAIBAAACAQEBAQMDAAEBAQAAAwEBAQABAAEDAQMAAgAAAQABAAADAwEDAwECAQQBAQIAAQAEBAICAwABAQAAAAAAAQECAAEAAAEABAEDAQAAAAEAAQEAAQEBAgEBAAEBAQMCAAMBAAEBAQQBAQABAAACAQAAAAADAAECAQEBAAAAAwEAAAEBAAABAAECAQAAAAMBAAABAQMCAAEAAQAAAAEAAQMAAQAAAAE=",    // 198: 紫色混凝土 (purple_concrete)
    "BC0vkCwujy4wkCwujgABAQEBAQAAAQABAQECAQABAAABAQABAQEAAQAAAgEAAwACAAAAAAABAAECAwEBAQEBAQABAQEAAAEAAQEAAwECAgEAAAEBAAABAQAAAgAAAAABAQAAAQEAAQEAAQEBAAMCAQEAAQIAAwAAAQADAQEBAQEBAAAAAAEBAQAAAQABAAEAAQADAAADAgEAAAAAAAEBAQEBAQMAAQAAAgAAAAAAAQAAAQEAAQEAAQEDAAEAAAEAAAABAAECAAEAAAABAQAAAQABAQEAAwEDAQEAAAAAAAEAAQEAAQAAAAABAQEAAgEBAwEDAAEAAQEBAQEAAAEBAQACAQEAAAEBAAEDAQI=",    // 199: 蓝色混凝土 (blue_concrete)
    "BV87H2E8IGA7H2E8IWE9IQABAgIBAgIBAAEBAwEDAwIBAQECAQEBAgIBAgICAQECAQIAAgICAAEBAQEBAQEBAgEBAgIBAAABAQECAgECAAICAQICAgIBAgICAgIBAQECAQIBAQECAQECAQEBAQIBAAIDAgECAwIDAQECAgMCAQEBAQEBAQIBAQAEAQEBAQMCAQEBAQIBAAICAQIBAgEAAQQCAQMCAQECAgABBAIBAgICAQEBAQIBAgIAAgIBAQIBAgECAQIAAgACAwIAAgICAgIEAgMCAQEBAwICAQIBAQIBAQEEAgECAQECAgECAgECAgEBAgIAAgABAQECAgICAQIDAgIBAQABAQEBAQICBAE=",    // 200: 棕色混凝土 (brown_concrete)
    "BUlbJEpcJUlaJEpcJkhaJAAAAAEAAAABAgABAQEDAAABAgEAAwABAAABAAEBAAEBBAEBAAEBAAADAQEAAQQAAwABAQEAAAEAAAMCAQMAAAQDAgACAgEBAgAAAQEAAAABAAABAAEAAQQBAQABAAEBAQEAAQAAAAAAAAECAQEAAAEABAECAAABAAACAAEAAQIBAQABAAEBAQAAAQAAAQEAAQAAAAABAAEAAQEBAQAAAAAAAQQBAQABAAMAAAAAAAIABAEAAQAABAIBAQABAAEEAQEBAAEAAAIBAQEBAQAAAQEBAAEAAQAAAQEAAAQBAQEBAAQAAAEBAAQCAQEAAAACAAIBAQMBAAEAAAEBAAMBAAA=",    // 201: 绿色混凝土 (green_concrete)
    "Bo8hIY4gII0gII8iIowgII8jIwABAgEAAQIDAgABAwEAAAMBAAEAAgECAwABAwEDAgECBAMBAAEDAgEAAAEAAgMBAQECAAEDAQEBAQEDAAECAQEBAwEBAwEAAAECAQAFAwAAAQADAAEAAAADAQIAAAEFAwABAAEBAgMBAwMBAQABBAAEAwADAAIEAAECAwEAAwABAQIAAAEFAwUDAAEBAgEBAAUDAwEBAAEAAQEBBQADAgMBAAEAAAUCAQIDAwMAAAABAwIFAQMDAAAAAAEDAAEBAwAFAwABAAACAQMBAAIAAgMAAAEDAQMDAAEBAQECAAAFAAEDAQMAAAABBQUBAgEBAQAAAwMCAAAAAAEAAQEEAAE=",    // 202: 红色混凝土 (red_concrete)
    "BAgKDwoMEQcJDgkLEAABAQIAAAMCAwMCAAMDAQMBAgEAAQICAwMAAAMDAAMAAAACAQMDAgECAAICAwMCAAMAAwMCAAMDAwMBAwADAwACAAADAwEDAAECAQIAAgACAQEAAAICAAADAAMDAQEAAwIDAQICAAEAAQACAgEDAgICAQMCAwMCAAMCAgMCAgMAAAMDAQEAAwMDAgMBAAMDAQIDAgIAAgMDAAABAAMAAgMDAwMAAwMAAQMCAAACAwADAgADAwEBAwIDAAACAwADAwIAAwAAAwMAAwMBAwABAQADAgAAAgMAAwIDAAICAgADAwIAAAMCAwMCAwEBAgMBAAMDAAIAAwEDAwIAAgMAAAI=",    // 203: 黑色混凝土 (black_concrete)
    "EODi4uLk5OTm5t/i4tzf3+bn59/g4dja2+Hi49/h4dja2ujq6t/h4ujp6efo6OHj4wAOAgQBBgANAwQHBwsLBwIOCAsLCg0KCgEECwQLBgQLCwsLCQYNAQEFAgILBA8FCwoFCgUABAkLCgcLAAsLDwoLBAsNCwELCwkIAAsLBQsECgAECwQCAgQADw4KCgoEDwoFBA0ACwcCAQgBCwAACw4GAwIHCwILDggEBAoGCQsLAAsLBQsEDQQHCwoGCAsBBgoMCwULBAAHAQQLCw0LDw4BAQoCCg4EAQICCwQCCwEGCgUCBQQDCwQGCw0LBwAACgsMCgsIDAMKBwEABwILCgQEDwoKBwIEDgULAwEDBwsLAwAEAAQHCw8ECwoEAgoKAQkPDwoLCwoCDAIKBgwEBQo=",    // 204: 白色混凝土粉末 (white_concrete_powder)
    "EN55E+SJKN99GeSEI9x5FeJ/HN96Fdx6GOSEH+R/GeN+FeSEIuF9GOSCHuSAHOuNKQEJCgEKAAELCAwAAw0PBwEOBg8IBwMDAg8PCAAPAg8PCQ8PAwICDw8AAAsJDw8ECAIEAA8AAQ8MBAIACQgNBQMPDw0LDwkKDwQLAQkDBAgDAQwEDw8KDA8FCAYEBQcPBAEOAwEEAwYEAQMLCg8KCAAGDwgACwAPCQ0EBA0ADQ8KDAsPCw4ECw0ACgEAAAELBQcDDwsCBQIHDAgPCgEACwsFBgQJBw8FCA8JCgQPDwEFBAsPBw8DBQMBAQ8PAQIFAw0GAgkPDw8FAQEDBAAPBw8ADQIEDQsPDw8IDwYJAg8FCAELAg0GBgYBDwcFDQ8FCQEJDwEICAsJAwgHBgEPBgQ=",    // 205: 橙色混凝土粉末 (orange_concrete_powder)
    "EMVbvLtJsrtMssZZvsRTu8RXvLxQtMBNt8RVu7dGrrhKr7ZJrsRXu7hJsK9Fp7dKrw4EAQMDCAsEBwMMAwMDBgMDDQEEDg8JCQQDAw0FBgIBBQMDCAYAAgMDAQMHBgYCAwsACQcLAQYGBgkLCAQEAwwHCAcGAwQDAwIGCQMNDgcOAAMJAwAHBwQABwkOBgINCw4DDwgOAwMKBgAHAwAHBgYMAwQADQADBAYGDA8CAwMFAgMDAwMJBA0GAw4BAAcDAwYIAwYJBQgAAgIDBwMBBgQHAw4HBgcCCQMDAwABAwADBgMDDwcAAgADAgIDBgwLCwMNCwMEAAEODwUGCwgEAAABAQwOCA8GBAEDBAYHAAcLBAkKDgMGAwMOCQYMBwYKCAADDwADBwADDAMKAwMFBg4=",    // 206: 品红色混凝土粉末 (magenta_concrete_powder)
    "EEq21EWu0UOszz+p1Em01VbA2Eiz0j2jzky310Kr0lO/11vH3ki000mz1E672D+kxwAKDgcLBw4BCwgFCwkLAAgBAAQLDwIGCg4ODgkEAAsDAQEIAQ4MDQ4IBwsECQoCBAcCAA0CBw4NDwcHDgMDDg8HBwQHCg4KAwABAAgOAgQGDwQLCwIEBwgBCgsGAQsLDwAKBgsKBQcLAAcOBAsFAQALCwoFCQUECwQLCAYEAw4DBwsICgoGCwsHCwAHBwkJCg8EDgELCgUHAQQHAwQICwMJDA8ODwkABwoDCAILCwYHCwsDDwECBQsJBggOBggGBgsHCg4EBwsPDwsKBQ0KAAcOAwsPBQcFAwsOBA4DCwoACQcMDwgHDQEFBQIHDgYACwEHDgILCAIIDgMHBAMBDg8=",    // 207: 淡蓝色混凝土粉末 (light_blue_concrete_powder)
    "EO3JM+fDMuO/MOnBLObGN+nDL+zFL+fENOrPP+vKNui/LOrNO+TBMOzNOuS7Ke7OOQIGCAgAAQEHCQoLCQsPDgsDAQEDDgwBBA8GDwgICAUGDQ8ADgQLAQoIDQYPCAIIDwsHCgoEBQQDDgEKCAAACgQNCAAIDw8GAA4OBAgBAgAMBAkODwwGCAgMBgUCBAIKBA4FAgsOAwsODggIDwoPBwUKBwABCw4IDwgCBwEKAw8GAwMIDQkCBggBDw4LDAcKCAIKAAsEAwIODgcFAAcFCggFCAgIDggIBQ8ACAQKDwgBBAgIDAoIAwoFCAgPBAECAgAODgAFAQkOAggIAg0IAgcLBggCDAgHDw0ACAgIBwYMCQcIAgUIBwMOAwQMAAICBQcDDgIICAQACAACBQgIDg4=",    // 208: 黄色混凝土粉末 (yellow_concrete_powder)
    "EHq6KHy8KH6/KXm5KIC/KXe3KHGyKHm6KHq7KHe7KXq5KHi5KHO0KHO2KHa3KILELAYJDwEJDwAGAgsBAQEPAQIBAw8CBQMKDw8PDw8PAw8ICQ8PBgEFCwEEDwEPCwUGDwYMBA4PAQQLCgwPAgIPDQEPDwkEAg8PAgYGBAIPBAIPDA0MDw4CBA8EAg4GDwoBDAYIBg0GDwcFDgAPDw8CCQQICAgHDw8HDw8OAAMNAg8JAg8CDwIEDw8PDwUPAg8CDQoECQEOAQoPAwEHCQALDAIBAgYJBA8EBA8PCQQNDwAEDAIPBggADwoCBAAPDwMEBg8OBQINDAgGCgIMAQ8PBAUNDwUMAwMFDw0PAgkIBAgCCAEPDwcPBwIEDQEEAgYGDwYCBQYPCAQPCA8FAggPDAY=",    // 209: 黄绿色混凝土粉末 (lime_concrete_powder)
    "EOaVs92FqOWUsueet+6rw9yFp+KRruCMqt+NquOVsOGNq+ukveWUseaSsuKSsOiiugYADQYNAQkKCwwMBAEADw4CAw4EAwcDAAMNCwMKBQIEBAQDBQ4PDgsEAAQLBAUABAkDBQ4JBAEACAoKAw0EAggLBgMGAwsABA8FDwAFCQEFDwwPBAYEBAMFBAsFAwQDCAUBCAsFAQUHBQcEBAoEAwUBBwMDAwUEBAQPBwUCDQQNCwcEAAQGBAQHBAgDCgcKBwkDBwAHBw8IAAEBCw8GDwsCAwULCAoLBgoNBgkEBAMMAAsECAQPBA4HAwALCwsICQoMCgQKAwMIAwsLCAQEBgQBBAUFBQkABAcABAABBQAFBAQGAwEPAQMOCgMDBAsEAAEPDggAAQYECwsGBAABAwU=",    // 210: 粉红色混凝土粉末 (pink_concrete_powder)
    "EExQU0pNUVBTV01RVU5SVkhKTkxOUklNUUpNUklMUElMUU1QU0ZJTU5TVlFWWkxQVQ4CAAILCQwBDgMOCQMODAMKBgQODAwFDgQNDgAABgUPAQsOBQ4NBAAKBAQABw0KAgQMCwgAAw0NDAgHAwgOBQwLAQIBDggODQINDQ4JDQQODA4JDgQOAg4OAwABDQ4HDAwODAIMDgYACQEPDgoNAwMCCAIOAgILDg4HDgUDDgIOAwACDg4FDwEIDgwKDQgDAAANCA4OCgcOBAcHDgQLAQ4OAAwCDAIFCAYOAQMLDg4ODA4HCQQOAAUICAMCCQwMAAAAAAMODgYBBgABBQQADAkEDw4MDgIGDg4EDgQGAwgFBgADDAYDAAQFBgwOBAoJDgYLDwkOCAELDg4IAAkLDg4=",    // 211: 灰色混凝土粉末 (gray_concrete_powder)
    "EJ2dl5OTi5mZkpKSi5ublJyclZeXjpqak4yMhZKSipWVjpqalJGRiZqakpmZkZSUjAgOAAAABAkMBAUKBAYACAYBAAcFDAQMDwAAAAAGDAAAAAQADgEAAgQAAAAABAMMAA4JBgEMAAkDCAoAAQ8AAAsADAAADQ4HAAAIAwYBCA4IDAAAAAYADQIHAAAMAwsACAgAAwIPBwoKCAEAAAANAAoFAAYMAAEPAAQJAQIAAAAGCwAABQADAAAAAAgOAQAAAAgAAAAADAwCBQQCAAAFAAYCAAgGCAAAAg0ADwgAAAQPDAYACAAKCg8AAAAFAAoMCAAFAwAHCgACDgAADA4ACwAAAAwMCAwABAAAAAAADg0KAAAAAwkOAAILAAgAAAAIAAAGAQoADAgADgAMDgIABwA=",    // 212: 淡灰色混凝土粉末 (light_gray_concrete_powder)
    "ECWMmiWNmiWQmyWTnCOIlSWZnyWLmSOQmSOSmSWOnCWdoSWaniOJlSOXnCWRmyWTngQFAwYFCwcGAAAOCgMKDAYAAQoKBAgMBA8KCgMKAQMKAgoKDQYGDgEBAQkPCgwECggMAAAGBQwABAgDBQ8JAQQODQkICgkFCgwECw8KDAUEBAoBCgwPAAMHCgMECAQKCAQGCgAECQEICAgFCg4FDg0GDQUCDg0PCgMHCwoFAQoKAgUFCgMMBQoHCggLBwAFAQQOCgYDAgsNDQoACQAPCwoFDwQFDA8GAQoKDwYCCgEKCw8ODAoKAgYBAgoKCgwKBA8BBAUDBwAEBA4KCgoKBAYACQgNBw0GCgoKCQUOCgoACgYGBgAKCw8MAAwBAwQNAggBDQwKCgQFBQoKAgMKBgg=",    // 213: 青色混凝土粉末 (cyan_concrete_powder)
    "EHwzrIA2r380r4k6s4A2sIo6t340roQ3soA2sYM3tIM3sXoyqYg6to4+toI2roA2rA8HBQYKBw8BCAcNAgMFCwIKBwUJCwsLAwwJBQcHAAoJCQgJAAMCDQcEBQ0NCgsLBQ0NAAALBwMCCw0CAAkMAAsMCwgNAg0NCQsPCwkKCwUNDw0LBQsMDA0LDQELAAMBCwsNCwELBQcLCwsCBQcGCwILAw0HAwsNBQQDDQMNBQUJCA0ICQEOBQYABQsDCwwKAgMHDA0ABw4ABAYEBQENAwwHBAsCCwUNBggJCAsADQMGDw0FCw0DDQ4ADQ0MDg0NDwUDBwkDDgkOCwAKDgAFAA0ABgMLDQ0LDQUMDAoKBwwNCAsCCwUDBw0LDQ8NDQsOCAMNAAsNBg4NDQkHBwUKCws=",    // 214: 紫色混凝土粉末 (purple_concrete_powder)
    "EEVIpUJFoUJFokZJp01Rr0pOq0FDokFDoUJFpElNqUpOqkhKqEpNqj9BmkNGo0FCng0EBAQEBQ4ABgcFCAQEDQEGCQQIDw8NAAUMBAcICQQGAwQLDw8NBAAACQQDAQsPAwADCQ4NCAkDDQAKAwQLDgAICwgACAgDAwoNDwMODQQJAQYOBAkMAgYPBAUNDQsEDQAEDgQNBgIJCwcEBAwFAAALCQQBAg8ABAMNBwEDBAQECwYEBQQCCwANBQ8CDgsCAA0ECAUEBA8JBQIMAwUMDwUJCQ0DCgMDBwQFCwcCBAMCDQgEAAIBDgsAAAEECwoADQQMDAgHDwMBAwQAAAQIAQ4FAAkNDwANBQAFBQALDwQABAQEAQYKAAkBBQAPBQ0FBAkDDwkEAw0EDgsLBw4HDg8=",    // 215: 蓝色混凝土粉末 (blue_concrete_powder)
    "EHxSNHdRMnlRM3hRM3ZQMnROMIJXOX1TNn9WN3pSM4ldPXFNL3dQMn5VNnRQMnhRMgsCBgIHDA0ICgADAgoACwsKCwQGBQEHCwAJCgoACgwKBQYGBQsFAQUKBAoKCgoFCgoDBggOAgUPCwcCAwYNDwsCBQYMCgoJBgYOBwYHCwgLAwoLCgYKAAIFCAYICgoICwkAAwoFBAIDAAEJCAEJCgUKAAgHCAAKCgIFCgEKBgoJCA0GAAANAgcMBgsBBgoKCgsAAgsBCgsBAA0EAQQKAQYCAgsIDQYFBQIABgEGDQgIBgoHDgsKAQsBCgYKAgULDgYLAgYPCgYBAwAFAggHBgIKAAABAQ4CCAoGCAYEAg0GCgAACgAFDwYKDQsGAQcLCggKBwYKCgYKBQIHBAYGBAQ=",    // 216: 棕色混凝土粉末 (brown_concrete_powder)
    "EF1xMF1vMl5yL15zLV5yMFtuMFtuL2iAJl5xM11vMF9zMmJ5LF9zM1ptL1tvL190LA8LCAAMBw0LCAEJBwcLCwIHCwELDwcLBwcHBwsBBwQHCgoMAgMFBw8LBwsKAw8HBw4FCwcNCwYFDQ8LBwwKCwcIBgoLBwsMCwYODQcLDwsPBgQLBwsKBQsODAAPAwcDDQ0LDQENCwkDAg4HBwQHAgUBDwoACA0KBwANCw8ACAsLBwcLCAEHCwcHCw0LAwcFDQ8PCg8NBA4PBwQHCgkFBwwHBw0HDQwABQcMBw8CBwMACwsLDQcOAg0LCwAHCwsNDQsEAwsEBw8NBwELBwsBBwcPBw8NAwYDDAcMCwcKAgcCAQMHDgsCBwoLBAcHDAsHBAMHBw0MAQ8LBwcNBAcLDws=",    // 217: 绿色混凝土粉末 (green_concrete_powder)
    "EKQzMqY0MqU0M6EyMKIzMKw3M6Q0MKk2M7U7Nqo2M6EzMK45NJ8yMKEyMqU0Mq86NAYIBwABDAQBBQgADQUIBgwADggPDAQGDAgACA8ICwUAAggJCQwIDAAPAQUHCAwHBQwDAAkGBQkNDAcPBwgAAAwHDwgEBQkHDwoLCgkADwgMBgcHCA8JDgEDAQAMDAoFDAwCDwEGAQ0MBgMIBQ4JCAQOBQUAAQcPCAADBgYIAgUBBw8FAQsGCAgJDwYHAQAIAAwABwcBBQYDAQEBDwQIDQkIAQwLBg8PBQUHCAQICAcEDAsICgkGAwYBBQAPBgYKDAUABwkBBgkMDA8NDAEBDAQHCwwMDAMMCAIICA8CCAUBDQsMDAgBAQIBCAQBDwQMBwECBAwICAwBAAUHDA0JBQU=",    // 218: 红色混凝土粉末 (red_concrete_powder)
    "EBweIhkbHxIVGxscIRASGRYYHh4fIxMWGxUWHBgZHhIVGSMjKBITGx8hJSIiJhITGQoLCwsGAwcIBgMCDwsGCgcMCAEOBAkJBg4LAgEMCQgLCwsCDQsIBAYEAgsJBQIDCwQOBwwECwkEDwkCDAkFBAYICQUJAgALCwgEAw0DCgIFAwQICwsHBwAJBAAODwsBAQgFBwgOBQEPAQYCBAEOBQQECwEFAA4FCAYEBA4GCQgCDAsLCwUABgIACAoODQEECwgAAAwCBAQFBQQECA4LAQsMAQ8IDw8HCwcPBggCAggAAQYKAQgHCAIOCwsNDQMDBAgFDQILCgsOCAUGAgABCAQDBgsOCw4JCwsJAw4HAgMMBA8ECQcGAAAOCw8JBw8BDgAEBQQDDQoHBAADBgwPCQo=",    // 219: 黑色混凝土粉末 (black_concrete_powder)
    "Af///wAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=",    // 220: 白色染色玻璃 (white_stained_glass)
    "Adh/MwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=",    // 221: 橙色染色玻璃 (orange_stained_glass)
    "AbJM2AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=",    // 222: 品红色染色玻璃 (magenta_stained_glass)
    "AWaZ2AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=",    // 223: 淡蓝色染色玻璃 (light_blue_stained_glass)
    "AeXlMwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=",    // 224: 黄色染色玻璃 (yellow_stained_glass)
    "AX/MGQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=",    // 225: 黄绿色染色玻璃 (lime_stained_glass)
    "AfJ/pQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=",    // 226: 粉红色染色玻璃 (pink_stained_glass)
    "AUxMTAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=",    // 227: 灰色染色玻璃 (gray_stained_glass)
    "AZmZmQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=",    // 228: 淡灰色染色玻璃 (light_gray_stained_glass)
    "AUx/mQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=",    // 229: 青色染色玻璃 (cyan_stained_glass)
    "AX8/sgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=",    // 230: 紫色染色玻璃 (purple_stained_glass)
    "ATNMsgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=",    // 231: 蓝色染色玻璃 (blue_stained_glass)
    "AWZMMwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=",    // 232: 棕色染色玻璃 (brown_stained_glass)
    "AWZ/MwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=",    // 233: 绿色染色玻璃 (green_stained_glass)
    "AZkzMwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=",    // 234: 红色染色玻璃 (red_stained_glass)
    "ARkZGQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=",    // 235: 黑色染色玻璃 (black_stained_glass)
    "CampqaioqKenp66urqurq6qqqqampq2traysrAABAgMEBQYBAwcGBgYABAcAAgICAAUFBwEICAUCAAcDAQMIBQABAgcFBQQBAwgECAQDAwEGAwYGBQQHAwMIBQgIBAEBAwECAQECAwgGAAcEBQUBAQcIBgIFAQYFBggCBQECCAcAAAcBAQcBAwcFBgMHCAgAAwYIAQUCAwIEBQcFAQgCBwcFBAMGAAUACAQABAgDAQcHAQIGAgUGAAcFCAMBAQcBAQgABAUGAAADAwAHBwEBAAgCBgcCBAEFAAICCAUHBAUDBgUGAgYABwMGAAACBwEDBgEGAAICAAgHAwMFAwYDAggEAQADBAQHCAUBBwEFCAIHAAIICAgHAAgEBgc=",    // 236: 箱子(纯色)
    "CaysrKmpqaioqK2traenp66urqqqqqurq6ampgABAgMCAQEEAgUGAgMHBAcBCAMFAAEEBQIGAgQFAwgHAAMFCAMGAQQDBwUDAgIAAgUCAwUIBAUGAAAHCAICAAgCAQcGCAEDBAADAQYIAAQBBwYFAgIEBAMAAQQHAwUABgcICAQHBwEEAwcCBQEAAAEAAwIFBQYBAQEABQgFBgQBAQIEAgMABgcAAgICAwIGCAgDAQECAggDAQIFCAgDBwEHAQMECAQEBwAIAwgBBAYGBwUAAwYCBggIAgYIAQMBBwECAQEIAgUBBAQACAABAgUIAwQBAgcBAwIGAwUDAQEDBgYHAwgFBQYIBgACAgECAwgGBQYFBAEAAAgCBQYICAA=",    // 237: 陷阱箱(纯色)
    "Caenp6urq6ioqK2traampqysrK6urqqqqqmpqQABAgMEAAMEBQYGAQcDBQgIAwgDBAgDAAAAAwMBAgIEAgYAAQIFBQICAQICAwYFAwIBBwcAAgUEAwQHBAUEBggDBgYHBgcIAwQIAwIABAEABQgFBAUHAAgABQIHAQQCCAQGCAcGBgYGBwIIBAMGCAUIAwMHAAQCAQIAAwYCCAgCAQYABQMDCAACAAMEAwYHCAAFAQMFAAMFAQQDBQgECAYGBwMAAwEGBQQGBAMDCAEEAgEACAIIBgAABgMBCAgHBwgFBAgGBQIFBAIGAAgBAgEDBQAFBwYBCAgGCAAGAQUCBgMCBwAEBwEAAQQDBQIEBgUHAgQGBAUGAQcFBwgHBAE=",    // 238: 末影箱(纯色)
    "ByokNRgsOSpEVUBieB4YJwAAAG4EUwABAQECAwMDAgICAgEBAQAEBQAFBQEABQUAAQUFAAUEBAUABQUFAAUFAAUFBQAFBAQDAwEEAgMCAgMCBAMDAQQEAQQBBQUBBQUBBQUBBAEEBAABAAUFAgUFAQUFAAEABAQFAQUFAQMDAgIBBQUBBQQEAQIBBAIDAwICAgQBAgEEBAUEBQUBBgEBBgEFBQQFBAQFAAEFAAADAgAABQEABQQEBQAFBQUBAAABBQUFAAUEBAECAQQBAQICAQEEAQIBBAQFBAUFBQQFBQQFBQUEBQQEAQAFBQEBBQUBAQUFAAEEBAUABQUFAAUFAAUFBQAFBAABAQECAwMDAgICAgEBAQA=",    // 239: 刷怪笼 (spawner)
    "B9vb28rExH5iN2dQLMKdYq+PVZ+ETQABAgICAwMAAAMCAgICAQABAQQEBAUDAQEEBAQEBAEBAwUFBQUFAgYFBQYGBQUGAgMDAwMDAwMDAwMDAwMDAwMCBQQEBQQEBQMGBQQEBAUCAgYGBQUFBQYCBQUFBgYGAwICAgMDAwIDAwICAgICAwMAAQUEAwUEBAQFAwQEBQEAAQEFBgMFBQYGBgMGBgYBAQMDAgIDAwMCAwICAwMCAgICBQQFBAQFAwUEBQUEBAQCAgUGBgYFBQMGBQYGBgUFAgMDAwMDAwIDAwMDAwMDAwICBAUFBAQEBQMFBAQEBQQDAAEGBgYFBQAABgUFBgYBAAEBAgMDAwMBAQMDAwIDAQE=",    // 240: 活塞 (piston_top)
    "EFNRUWhoaERERHd3d4WFhTU1Na+PVXBwcC8vL5GRkcKdYqWlpYaGhp+ETWdQLH5iNwsLCgoKCgoLCwoKCgoKCwsLDAYNBgYGCwwGBgYGCgwLDAcNDQ0NBgwHBgYGDQ0HDAcHDg8PDw8HBw8ODg4OBwcCAgIFBQgIBQICAgICAgIFCAAAAQQDAAEAAQkJAwEABQgAAwQJAwEACQkJBAEAAQgCAAMEAwMBAAMJBAEAAAEIAgABAwMBAAEDAwEAAwEABQIEAAEAAAQEAAAAAwQDAAICBAQAAQMEBAMAAQQEBAACAgMEAQAAAQMEAwADAwEABQIBAQAECQABAAAAAQEAAwgCAAAEBAQDAAEDBAAAAQQFBQABAwQDAQAAAQMAAQMEAgUFCAUFAgICAgICAgUFAgI=",    // 241: 活塞 顶(piston_side)
    "CERERDU1NS8vL1NRUYWFhXd3d2hoaJGRkQAAAAEBAgIBAAAAAAAAAAEAAwQEBQUGAwUGAwMGBQQAAQUEBAUDAwYFBAYDAwYEAAEGBQYDBgQEBAUDBQYDBgABAwMDBQMHBAUDBQQEBQMBAgMDBgQFAwYDBgcHBQYDAQIDBQQHBQYDBwcHBAYDBgIAAwUEBQUGAwUHBAYDAwYCAAMGBQUGAwYFBQYDBQYDAQAEAwYDAwQEAwMDBQQFAwAABAQDBgUEBAUDBgQEBAMAAAUEBgMDBgUEBQMFBQYDAQAGBgMEBwMGAwMDBgYDBQIAAwMEBAQFAwYFBAMDBgQBAQMGBQQFBgMDBgUDBgUEAAEBAgEBAAAAAAAAAAEBAAA=",    // 242: 活塞 侧(piston_bottom)
    "Ddvb28rExH5iN2dQLMKdYoTHdK+PVWu5WV6cT6vrnD90Mp+ETTNhKAABAgICAwMAAAMCAgICAQABAQQFBQYDAQEEBQcIBAEBAwgFCQcICgsIBQkFBwgLAgMMCAgICgoMDAoMBwgMCgMCCAcFBQkHCAoHBQkJBQgKAgsIBwUHCAsKCAcFBwgLAwICAgwIDAoKCgoIBwgKAwMAAQUEDAUJBQcHBQcHCAEAAQEHCAoIBQgHBwwFCAsBAQMDCgoMDAwKDAgKDAwCAgICBgQHCQUFDAcFBQkFCAQCAgYHBQUFBwwLCAcFCAYGAgMDCgoFDAoMCgwMCgwMAwICBAYIBwkIBgoICQcIBgQDAAELCwgIBgAACwgICwsBAAEBAgMDAwMBAQMDAwIDAQE=",    // 243: 黏性活塞 (piston_top_sticky)
    "EMd+T7OwuaZgMM+mi86PZm9JK9e0ncmPa7ttOnd0gEA0IMXCzVQ8JM3K1dLP2tXS3QAAAAQCBAAAAAAABAIEAAAAAAQCBgIEAAQABAIGAgQAAAQCBgMGAgQFBAIGAwYCBAQCBgMDAwYKDQoGAwMDBgICBgMDAwcFDgELBQcDAwMGCAIHAwcFDwEBAQsFBwMHAgAIAgcFDwEBBQEBAQUHAggAAAgKDgEBAQEBAQEJCggAAAAADA0BAAEHAQABCQwAAAAABAoNAQEBAQEBAQkKBAAABAIFCwECAQIBBQEJBQIEBAIGBQsBAQEBAQEBCQUGAgIGAwULAQEJCQkJCQkFAwYIAgMHBQUMCgwKBQUFBwMCAAgCAwcHAggICAIHBwMCAAAACAIHAggAAAAIAgcCAAA=",    // 244: 命令方块 (command_block_side)
    "Cv///yu5sCvLwMzs8EnVzG/j3Jzy7cT//tb//u7//wAAAAAAAAAAAAAAAAAAAAAAAQEBAQECAgICAgIBAQEDAAEBAgICAgQEAgICAgEBAwABAgIEBAQFBAQEBAICAQMAAgIEBAQFBQUFBAQEAgIDAAICBAQFBgcHBgUEBAICAwABAgQFBgcICAcGBQQCAgMAAQQEBQcICQkIBwUFBAIDAAIEBQUHCAkJCAcFBAQBAwACAgQFBgcICAcGBQQCAgMAAgIEBAUGBwcGBQQEAgIDAAICBAQEBQUFBQQEBAIBAwABAgIEBAQEBQQEBAICAQMAAQICAgICBAQCAgICAgEDAAEBAQEBAgICAgEBAQEBAwMDAwMDAwMDAwMDAwMDAwM=",    // 245: 信标 (beacon)
    "Cv///8P78SzNsWsAL6L250rt0X8HKKIpKXQdMlgWLAABAQIDAwMDAwMDAwIBAQABBAQFBgcHBwcHBwYFBAQBAQQEBQYHBwcHBwcGBQQEAQIFBQYHBwcICAcHBwYFBQIDBgYHBwgJCQkJCAcHBgYDAwcHBwgJCQkJCQkIBwcHAwMHBwcJCQkJCQkJCQcHBwMDBwcICQkJCQkJCQkIBwcDAwcHCAkJCQkJCQkJCAcHAwMHBwcJCQkJCQkJCQcHBwMDBwcHCAkJCQkJCQgHBwcDAwYGBwcICQkJCQgHBwYGAwIFBQYHBwcICAcHBwYFBQIBBAQFBgcHBwcHBwYFBAQBAQQEBQYHBwcHBwcGBQQEAQABAQIDAwMDAwMDAwIBAQA=",    // 246: 附魔台 (enchanting_table_top)
    "DgAAAP///8P78SzNsWsAL6L250rt0X8HKKIpKQAAARAMHCcePQYDCzsnVAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAgIDBAQEBAQEBAQDAgIBAgUFBgQHCAgICAcEBgUFAgIFBQYJBAgICAgECQYFBQIDBgYKCQkECAgECQkKBgYDCQkKCwoKCQQEDAoKCwoKCgsKCQkKDAsLCgwJCgwKDAwKDAwJDAwMCgwMCQkKDAkLCQoMDAoJDAoMDQ0LCgoKCgwNDQoJCgoKCw0KDAoNCgwLCwoMDAwJCgoKDAwMCQsMCQsMDAoMCwwMCgoJDAkJDAoMCQoJDAoLCgkMDAwMDAw=",    // 247: 附魔台 顶(enchanting_table_side)
    "BNPMxMfBtM3GvcK8rAAAAAABAgAAAAAAAAAAAAACAAIBAgAAAAAAAAACAAACAAIBAQICAAAAAAAAAAACAAICAgEBAQECAAICAAACAgECAgEDAwEBAQICAQICAgEBAQMDAwMDAwMBAQMBAQMDAwMDAAACAwMBAQMDAwECAgECAAAAAAICAQEDAQICAAACAAAAAAAAAAACAgAAAAAAAAICAQECAgAAAAICAAAAAAIBAgICAgICAAICAgIDAgAAAwMBAgIBAQICAQMDAwECAgMDAwEDAwEBAwMDAwMDAwEDAQEBAwMDAwEBAQEBAQMDAgIBAQECAQMDAQEBAQEBAQEAAAAAAAIBAwEBAgAAAAI=",    // 248: 蘑菇柄 (mushroom_stem)
    "CkJzZ5nGkyRDO7WveS9YTsDCh+TmrO3yuQMSDgYZFAAAAAAAAAAAAAAAAAAAAAAAAQICAgEDAgQFAQICAgEAAAIABQMABAUGAAADBQAEAAACAwcGAwAABAQDBgcDBAAAAgMGAAQEAgQCAgQGAwQAAAIFBwIICAgICAgABwUEAAABBQcECAkJCQkJBAcFAQAABAUHBAgJCQkJCQAHBQQAAAIFBwIICQkJCQkABwUEAAABBQcECAkJCQkJAAcFAQAABAUHAggJCQkJCQAHBQQAAAIDBgQABAAAAAAEBgMEAAACAwcGAwAEBAQDBgcDBAAAAgAFAwAEBgUAAAMFAAQAAAEEBAQBBQQEAwEEBAQBAAAAAAAAAAAAAAAAAAAAAAA=",    // 249: 末地传送门框架 (end_portal_frame_top)
    "DgAAAEJzZy9YTpnGkxg1PhMuN6uGX7iodsW+i83Gi9XalO72tN7mpPb6vQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAQEBAQEBAQEBAQEBAQECAwQFBQUFBQUFBQUFBAMCAgQFBgcHBwcHBwcHBgUEAgIFBwgICAkJCQkICAgHBAIEBQQJCgsMDQwKCQkKAQUEBwUFBAICAgICAgEBAQIFBwgHBQUFBQUFBQUFBQUFBwgKCgoICAcHBwcHBwgICgoKDAsLCwwMCgoKCgwNDAoKCgsKCQkKCwwKCgwNCwsMDA0NCAkJCQwNDAwNCQgKCwsMCwoICQoKDAsNDAoJCAkKCgsLCgoMCgwKDAsMCgkMCgw=",    // 250: 末地传送门框架 顶(end_portal_frame_side)
    "EJdpl5dnl5dql4deh4dfh3dUd5dml39af3dVd3BPcI9lj39Zf39Xf3dSd4dch5drlwcKCgsHCgoHDAoKBwsKCggKDQUDBAgNAwQFDQMDCAULCggDAQEDBAEBAw4CAA4IDAcEAQIGBgAAAgEGAgICAwkMAwAAAAAAAgAADwEBAQQJCggEAQECAAABAQAAAAMIBwoFAwIPAgYAAAYAAQEEBQsHAwYBAQYBAQYBAQABAAMJBwQGAAICAgYBAgABAQEDCQoFBAAAAQABAQAAAQIOBQsKDQ4AAAACAgAAAAEBBAUMBwMAAAEGAQICAgAAAQADCQsEDwECDwIAAQEAAAAABAkKBQ4CBgMDAgYDBAYABA0LCg0NAw4FDQMECAgDBAgFBwgHDAkJCwsJCQwHCQkLCwk=",    // 251: 白色潜影盒 (shulker_box)
    "EPV0EOtoBPRzD+NiANNaAPNxDcZUAPFuCtRaAN9gAM5YAPJvCupnA/V1EuJiAPJwDAMLCwMDBwcDCQcHAwMHBwgHCgQBAQgKAQEECgEBCAQDCwgBAgIBAQICAQwAAAwICQMBAgAFBQAAAAIFAAAAAQYJAQAAAAAAAAAADQICAgEGBwgBAgIAAAACAgAAAAEIAwsEAQANAA8AAAUAAgIBBA4DAQUCAgUCAgUCAgACAAEGAwEPAAAAAAUCAAACAgIBBgcEAQAAAgACAgAAAgAMBAMHCgwAAAAAAAAAAAICAQQJAwEAAAIPAgAAAAAAAgABBgMBDQIADQAAAgIAAAAAAQYLBAwABQEBAAUBAQUAAQoDBwoKAQwECgEBCAgBAQgEAwgDCQYGDgMGBgkDBgYODgY=",    // 252: 橙色潜影盒 (orange_shulker_box)
    "ELo/r6sxobk+rqEsl5gqj7c8rZQpi7M4qZkqkJ4rlJcpjrQ5qaoxoLxBsaAslrU6qwMLCwMDBwcDCQcHAwMHBwgHCgQBAQgKAQEECgEBCAQDCwgBAgIBAQICAQwAAAwICQMBAgAFBQAAAAIFAAAAAQYJAQAAAAAAAAAADQICAgEGBwgBAgIAAAACAgAAAAEIAwsEAQANAA8AAAUAAgIBBA4DAQUCAgUCAgUCAgACAAEGAwEPAAAAAAUCAAACAgIBBgcEAQAAAgACAgAAAgAMBAMHCgwAAAAAAAAAAAICAQQJAwEAAAIPAgAAAAAAAgABBgMBDQIADQAAAgIAAAAAAQYLBAwABQEBAAUBAQUAAQoDBwoKAQwECgEBCAgBAQgEAwgDCQYGDgMGBgkDBgYODgY=",    // 253: 品红色潜影盒 (magenta_shulker_box)
    "EDu02yyd0zqz2iSLySeSzjiw2SGEwjSr1yOJxyWPzDWs1yyc0zy23CaRzTau2CiV0AQKCgQEBwcPCQcHDwQHBwMHCAMBAQMIAQEDCAEBAwMECgMBAgIBAQICAQsAAAsDCQQBAgAFBQAAAAIFAAAAAQYJAQAAAAAAAAAADAICAgEGBwMBAgIAAAACAgAAAAEDBAoDAQAMAA4AAAUAAgIBAw0EAQUCAgUCAgUCAgACAAEGBAEOAAAAAAUCAAACAgIBBgcDAQAAAgACAgAAAgALAwQHCAsAAAAAAAAAAAICAQMJBAEAAAIOAgAAAAAAAgABBgQBDAIADAAAAgIAAAAAAQYKAwsABQEBAAUBAQUAAQgEBwgIAQsDCAEBAwMBAQMDBAMECQYGDQQGBgkEBgYNDQY=",    // 254: 淡蓝色潜影盒 (light_blue_shulker_box)
    "EPzHJPi5GvzGI/WzF/GvFPzEIumnEfvAH/GvFfSyFu6sE/vBIPi4GvzIJvSzF/vCIQMLCwMDBwcDCQcHAwMHBwgHCgQBAQgKAQEECgEBCAQDCwgBAgIBAQICAQwAAAwICQMBAgAFBQAAAAIFAAAAAQYJAQAAAAAAAAAADQICAgEGBwgBAgIAAAACAgAAAAEIAwsEAQANAA8AAAUAAgIBBA4DAQUCAgUCAgUCAgACAAEGAwEPAAAAAAUCAAACAgIBBgcEAQAAAgACAgAAAgAMBAMHCgwAAAAAAAAAAAICAQQJAwEAAAIPAgAAAAAAAgABBgMBDQIADQAAAgIAAAAAAQYLBAwABQEBAAUBAQUAAQoDBwoKAQwECgEBCAgBAQgEAwgDCQYGDgMGBgkDBgYODgY=",    // 255: 黄色潜影盒 (yellow_shulker_box)
    "EHG8GGGtGW+7GFadFk2NE225GEiEEmq2GE2OE1OXFUuKE2q3GGCrGHK9GFWbFmy4GAMLCwMDBwcDCQcHAwMHBwgHCgQBAQgKAQEECgEBCAQDCwgBAgIBAQICAQwAAAwICQMBAgAFBQAAAAIFAAAAAQYJAQAAAAAAAAAADQICAgEGBwgBAgIAAAACAgAAAAEIAwsEAQANAA8AAAUAAgIBBA4DAQUCAgUCAgUCAgACAAEGAwEPAAAAAAUCAAACAgIBBgcEAQAAAgACAgAAAgAMBAMHCgwAAAAAAAAAAAICAQQJAwEAAAIPAgAAAAAAAgABBgMBDQIADQAAAgIAAAAAAQYLBAwABQEBAAUBAQUAAQoDBwoKAQwECgEBCAgBAQgEAwgDCQYGDgMGBgkDBgYODgY=",    // 256: 黄绿色潜影盒 (lime_shulker_box)
    "EPOLquRymvKJqNpoktBhivGFpsdbhO1/otFhi9dmkM1eiO6AouNxmfSNq9loke+CpAMLCwMDBwcDCQcHAwMHBwgHCgQBAQgKAQEECgEBCAQDCwgBAgIBAQICAQwAAAwICQMBAgAFBQAAAAIFAAAAAQYJAQAAAAAAAAAADQICAgEGBwgBAgIAAAACAgAAAAEIAwsEAQANAA8AAAUAAgIBBA4DAQUCAgUCAgUCAgACAAEGAwEPAAAAAAUCAAACAgIBBgcEAQAAAgACAgAAAgAMBAMHCgwAAAAAAAAAAAICAQQJAwEAAAIPAgAAAAAAAgABBgMBDQIADQAAAgIAAAAAAQYLBAwABQEBAAUBAQUAAQoDBwoKAQwECgEBCAgBAQgEAwgDCQYGDgMGBgkDBgYODgY=",    // 257: 粉红色潜影盒 (pink_shulker_box)
    "ED5CRjY5PT1CRTAzNiwuMTxARCkrLzo+QiwuMistMC8xNDs/Qj5DRzAyNjs/QzI1OQMLCwMDBwcPCgcHDwMHBwgHCQQBAQgJAQEECQEBCAQDCwgBAgIBAQICAQEAAAEICgMBAgAFBQAAAAIFAAAAAQYKAQAAAAAAAAAADAICAgEGBwgBAgIAAAACAgAAAAEIAwsEAQAMAA4AAAUAAgIBBA0DAQUCAgUCAgUCAgACAAEGAwEOAAAAAAUCAAACAgIBBgcEAQAAAgACAgAAAgABBAMHCQEAAAAAAAAAAAICAQQKAwEAAAIOAgAAAAAAAgABBgMBDAIADAAAAgIAAAAAAQYLBAEABQEBAAUBAQUAAQkDBwkJAQEECQEBCAgBAQgEAwgDCgYGDQMGBgoDBgYNDQY=",    // 258: 灰色潜影盒 (gray_shulker_box)
    "EIyMg3p6cIuLgmBgWGtrYomJgFpaUoWFe11dVWZmXoWFfHh4bo2NhWlpYIeHfW9vZgQKCgQEBwcPCQcHDwQHBwMHCAMBAQMIAQEDCAEBAwMECgMBAgIBAQICAQsAAAsDCQQBAgAFBQAAAAIFAAAAAQYJAQAAAAAAAAAADAICAgEGBwMBAgIAAAACAgAAAAEDBAoDAQAMAA4AAAUAAgIBAw0EAQUCAgUCAgUCAgACAAEGBAEOAAAAAAUCAAACAgIBBgcDAQAAAgACAgAAAgALAwQHCAsAAAAAAAAAAAICAQMJBAEAAAIOAgAAAAAAAgABBgQBDAIADAAAAgIAAAAAAQYKAwsABQEBAAUBAQUAAQgEBwgIAQsDCAEBAwMBAQMDBAMECQYGDQQGBgkEBgYNDQY=",    // 259: 淡灰色潜影盒 (light_gray_shulker_box)
    "EBaHkhV3iBaGkRBhcRJqexaEkA5caxaAjhFmdw9fbhaAjxV1hhaIkhJpehaCjxNufwQKCgQEBwcPCAcHDwQHBwMHCQMBAQMJAQEDCQEBAwMECgMBAgIBAQICAQsAAAsDCAQBAgAFBQAAAAIFAAAAAQYIAQAAAAAAAAAADAICAgEGBwMBAgIAAAACAgAAAAEDBAoDAQAMAA4AAAUAAgIBAw0EAQUCAgUCAgUCAgACAAEGBAEOAAAAAAUCAAACAgIBBgcDAQAAAgACAgAAAgALAwQHCQsAAAAAAAAAAAICAQMIBAEAAAIOAgAAAAAAAgABBgQBDAIADAAAAgIAAAAAAQYKAwsABQEBAAUBAQUAAQkEBwkJAQsDCQEBAwMBAQMDBAMECAYGDQQGBggEBgYNDQY=",    // 260: 青色潜影盒 (cyan_shulker_box)
    "EHQmqWIemnIlqFkbjlQYhnAkplEXgmsio1QZhlMYhFcai2wio2EemHYnqlkajW4jpAMLCwMDBwcDCgcHAwMHBwgHCQQBAQgJAQEECQEBCAQDCwgBAgIBAQICAQwAAAwICgMBAgAFBQAAAAIFAAAAAQYKAQAAAAAAAAAADQICAgEGBwgBAgIAAAACAgAAAAEIAwsEAQANAA8AAAUAAgIBBA4DAQUCAgUCAgUCAgACAAEGAwEPAAAAAAUCAAACAgIBBgcEAQAAAgACAgAAAgAMBAMHCQwAAAAAAAAAAAICAQQKAwEAAAIPAgAAAAAAAgABBgMBDQIADQAAAgIAAAAAAQYLBAwABQEBAAUBAQUAAQkDBwkJAQwECQEBCAgBAQgEAwgDCgYGDgMGBgoDBgYODgY=",    // 261: 紫色潜影盒 (purple_shulker_box)
    "EDM1mykriTI1miAhciQlezEzmB4fbS8xlCIkeB8hcC8xlSkqhzQ2nCMlejAyliUnfwQKCgQEBwcPCAcHDwQHBwMHCQMBAQMJAQEDCQEBAwMECgMBAgIBAQICAQsAAAsDCAQBAgAFBQAAAAIFAAAAAQYIAQAAAAAAAAAADAICAgEGBwMBAgIAAAACAgAAAAEDBAoDAQAMAA4AAAUAAgIBAw0EAQUCAgUCAgUCAgACAAEGBAEOAAAAAAUCAAACAgIBBgcDAQAAAgACAgAAAgALAwQHCQsAAAAAAAAAAAICAQMIBAEAAAIOAgAAAAAAAgABBgQBDAIADAAAAgIAAAAAAQYKAwsABQEBAAUBAQUAAQkEBwkJAQsDCQEBAwMBAQMDBAMECAYGDQQGBggEBgYNDQY=",    // 262: 蓝色潜影盒 (blue_shulker_box)
    "EHNIKGdAInJHKGI9IF05HnBGJ1g1G21EJV46HmE8H1s4HW5EJmY/InRIKWI8IG9FJgMLCwMDBwcDCQcHAwMHBwgHCgQBAQgKAQEECgEBCAQDCwgBAgIBAQICAQwAAAwICQMBAgAFBQAAAAIFAAAAAQYJAQAAAAAAAAAADQICAgEGBwgBAgIAAAACAgAAAAEIAwsEAQANAA8AAAUAAgIBBA4DAQUCAgUCAgUCAgACAAEGAwEPAAAAAAUCAAACAgIBBgcEAQAAAgACAgAAAgAMBAMHCgwAAAAAAAAAAAICAQQJAwEAAAIPAgAAAAAAAgABBgMBDQIADQAAAgIAAAAAAQYLBAwABQEBAAUBAQUAAQoDBwoKAQwECgEBCAgBAQgEAwgDCQYGDgMGBgkDBgYODgY=",    // 263: 棕色潜影盒 (brown_shulker_box)
    "ENFPDNBKCtJRDdVXD9lkFdRVDtdeEtNTDdZcEdxxHdVZEN98I9lmFuOOL9ppGMo7BgkDBQkNDQsFDwECAwwJDAsLDAYGCw4LBwULDQMGCw0NCwsEAwAPAQgACQsCAw0NDQsOBQABDwYJCQEPAAQNDQ0JAgMAAAULDQsMBAAMDQsNDgcIBwUJDQ0GBg0LAg4MCwQKDgQJDQ0JDw4NCwEOCw4GCgoFCw0NCwEBDgIPAgIFCQ0OBwALDQkBDw8HAg8BCA0NDQwBBwYBDw8BDQ0AAAsNDQ0JAAEPDw8PBg0NAAEJAggGBg0NAA8BAAEOCA8BAAYDAAoNDQMPAAYLBw8PBwwNDQoODAQPAQgECwcAAQgNDQ0LDQYBDw8BAggEDQQFDQsLCQ0NDgUBDwEDCw0LCgQ=",    // 264: 岩浆 (lava_still)
    "EEIAslQFwU0DvDgApIos2zkApkcBtzoAp0AAsE8DvksCu1EEv2kQzW4Tzz4Ark4DvQoMDQwMBgYMCw4MBAsDDgEEBAwEDQcHCwADCQoABgIBDQwEDAgFAQ0NAQwNAAMJDQIMDQ4FAQQMDQYBBAwOAwEHDwMDDAQMBQAABQEEDA4FCAYODAQMBwMFCgcDCwQNBQ0MCQQNBwcKCgsBCAUBBAEBBgABDwgGDg0MDQwHBwoBDQkGAQIKBgMNBAQBDgcMDAEACQQNCA4KAQ0NDQEGAQsGCAMCBAQCCg0MBAQABQYAAQ0ADgEEBAEMBAQGAwIEAQEEBAYOCgQNDQQKAwkEBAsKCgQEAAMPCQEAAwINBAYIBgYBBA0IDgkCBwYEDQADAAMBDAwNAQkNDA8NDQgHAAg=",    // 265: 下界传送门 (nether_portal)
    "Campqaqqqq6urqenp6urq6ampqysrKioqK2trQABAgMBBAQEBAIFBgIHAgYHAgIFBQMFBAgCAgAHCAICBgMEBAYCAAgCCAAAAQAEBQMEBwADBQYEBgADAwMABAMGAAEIBQYFBQMDAAIGAgMFAAUCAAYEAwMABAQFAQQBCAcABQgACAQHBwcFAQAEBgMCAQQHAQUFAgYBBwgCCAcEAAEGAwQBBQcCBgEFCAgDAAEBBQYCBwUHAwcGBgAIAgMHAAMDBQcBAgEAAQQBAwMEAQgIBgUCBwcCAggABgEABQYHBAQHBgUDBQQDBwUEBAIDAwIAAQAEAAIDAwQAAAcHBwEIBAgGBwAHBQcABwcBBwMGCAgHAwMCBQAHAAgCBAg=",    // 266: 末地传送门(纯色)
    "EAAAAP///8hrA7RFALREALhLAL5WAcNhAr9YAcFdAcZnArJBALVGALNDAM11BchqAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwMAAAAACwQDAAAAAAAAAAUFDA0MAw0AAAAAAAAAAAAFBgcKBgQAAAAAAAAABQUIDg4ODg8MAAAAAAAAAAoCAg4ODg4CBQAAAAAAAAgKCgkJAg4ODg4CCAAAAAAHDgICDg4ODg4BDg4OCQAABQIODg4ODgEOAQ4BDg4AAA4ODg4ODgEBAQ4ODg4JAAAHCgoGCQ4BAQEODwkHBwAADgYLCQkOAQEBAQ4FBAAAAAIBAQ4GDgEBAQ4OAQEOBgABAQEOBQ4BDwgKDgEOBwA=",    // 267: 火 (fire_0)
    "Caampq6urqenp6ysrKioqKmpqaqqqqurq62trQABAgEDBAUEBgEBBAQHAAQEBwEDAwAFAQMGAAMICAUCAwIABwMFAQIHAQAFBQcDBAgEAwcEAgUDBAgIAgEHAAEBAQEAAAECBwEGBQcDAwIHBwECBAcGBAUAAAEAAQAGAwACAwQABQMBBwMCBgUAAgEGAwMEAQAHBAYGAgYHBwgFBwcHAAcIAAUCBggHAQICBAEFBAcIAgcAAwAGAAEFBwAAAwIBAwABAAAEAAEGAwQDAQIDAwcABAMBAgQFBwgHAAgCAAYFBwMDAwAHBwcABgIIAAgAAQIABgIIAAAGAAECAgICCAQABgUGAgMGBAIEBQcGBQMCAQMCCAAFBgYBBwc=",    // 268: 床(纯色)
    "DFEVFVchIVAbG2UoKHIyMkEWFqxxatTKurakjoVCQurl3m9YQwABAAIDAgQEAwMFAwMEAwEBAwMBAgUCAwQEAAUDAwIABAMEAwEFBAYHCAIAAwIDBAkEAwQECgcHBgQEAQADAgMECQQECgcGBAkDBAQCBAMBAAQEBggLBAkGBwYLAwMEAwADBAQLBAsKBwgLAAMEBgQEAQAFAgYIBgsEBAMCCggJAwIDBAgKBgADAwQEBwoGBAIDBAkKBwQCAwQDBAoICwIBBAMHCAsFAgQGBAQLBAUCAwIEBgsCAAUGCgQABAIBAgADBAMCBAMIBwgABAMIAwABBAMEBAkEBggCAQYICQQAAgMEBAkDAgEGBQMEAwQDAwICAwQEAgMEAQUCAwQEAwM=",    // 269: 下界石英矿石 (nether_quartz_ore)
    "DPbizQAAAPbqzfby5nNlZYqDff/25rKuqf/////29v/y1f/uzQAAAAABAQEBAQEBAQEBAQECAgAAAQEBAQEBAQEBAQEBAwIEBQUEAQEBAQEBAQEBAQYGBQcHBQEBAQEBAQEBAQEGCAUHBwUBAQEBAQEBAQEBCAgFBwcFAQEBAQEBAQEBAQgIBQcHBQEBAQEBAQEBAQEICAQEBAQBAQEBAQEBAQEBCQgBAQEBAQEBAQEBAQEBAQYGAQEBAQEBAQEBAQEBAQEGBgEBAQEBAQEBAQEBAQEBBgoBAQEBAQEBAQEBAQEBAQsCAQEBAQEBAQEBAQEBAQELAgEBAQEBAQEBAQEBAQEBAAABAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQE=",    // 270: 末地烛 (end_rod)
    "AwgIDBAQEC0BMwAAAAAAAAAAAAABAAAAAAABAAABAQEAAAAAAAAAAQAAAQAAAAAAAAEAAAACAAAAAAAAAAICAAABAQAAAAABAAAAAAACAgAAAAEAAAAAAQEAAAEAAAABAAACAgAAAAEAAAABAQAAAQABAgAAAAABAAAAAAEAAAEAAQEAAAAAAAIAAAAAAAABAAAAAQAAAgIAAAAAAAAAAAAAAQEAAAIAAAAAAQEAAAACAAEAAAAAAAAAAAECAAEAAgABAAEAAAABAQEBAgABAAAAAAEBAAAAAAEBAQIAAQAAAQAAAAAAAAEAAAEAAAAAAQEAAAIBAAAAAAEBAAEBAQEAAAABAQAAAAA=",    // 271: 龙蛋 (dragon_egg)
};
// 方块 id → {顶,侧,底} 纹理下标；-1 = 无(渲染退回单色)
static const short FACE_TEX[][3] = {
    { -1, -1, -1 },        // 0 B_AIR
    { 0, 0, 0 },        // 1 B_STONE
    { 1, 1, 1 },        // 2 B_GRANITE
    { 2, 2, 2 },        // 3 B_PGRANITE
    { 3, 3, 3 },        // 4 B_DIORITE
    { 4, 4, 4 },        // 5 B_PDIORITE
    { 5, 5, 5 },        // 6 B_ANDESITE
    { 6, 6, 6 },        // 7 B_PANDESITE
    { 7, 8, 9 },        // 8 B_GRASS
    { 9, 9, 9 },        // 9 B_DIRT
    { 10, 10, 10 },        // 10 B_COARSE
    { 11, 12, 9 },        // 11 B_PODZOL
    { 13, 13, 13 },        // 12 B_COBBLE
    { 14, 14, 14 },        // 13 B_MOSSCOB
    { 15, 15, 15 },        // 14 B_SAND
    { 16, 16, 16 },        // 15 B_REDSAND
    { 17, 17, 17 },        // 16 B_GRAVEL
    { 18, 18, 18 },        // 17 B_CLAY
    { 19, 19, 19 },        // 18 B_BEDROCK
    { 20, 20, 20 },        // 19 B_WATER
    { 21, 21, 21 },        // 20 B_COAL_ORE
    { 22, 22, 22 },        // 21 B_IRON_ORE
    { 23, 23, 23 },        // 22 B_GOLD_ORE
    { 24, 24, 24 },        // 23 B_DIAMOND_ORE
    { 25, 25, 25 },        // 24 B_EMERALD_ORE
    { 26, 26, 26 },        // 25 B_REDSTONE_ORE
    { 27, 27, 27 },        // 26 B_LAPIS_ORE
    { 28, 29, 28 },        // 27 B_OAK_LOG
    { 30, 30, 30 },        // 28 B_OAK_PLANK
    { 31, 31, 31 },        // 29 B_OAK_LEAF
    { 32, 33, 33 },        // 30 B_SPRUCE_LOG
    { 34, 34, 34 },        // 31 B_SPRUCE_PLANK
    { 35, 35, 35 },        // 32 B_SPRUCE_LEAF
    { 36, 37, 37 },        // 33 B_BIRCH_LOG
    { 38, 38, 38 },        // 34 B_BIRCH_PLANK
    { 39, 39, 39 },        // 35 B_BIRCH_LEAF
    { 40, 41, 41 },        // 36 B_JUNGLE_LOG
    { 42, 42, 42 },        // 37 B_JUNGLE_PLANK
    { 43, 43, 43 },        // 38 B_JUNGLE_LEAF
    { 44, 45, 45 },        // 39 B_ACACIA_LOG
    { 46, 46, 46 },        // 40 B_ACACIA_PLANK
    { 47, 47, 47 },        // 41 B_ACACIA_LEAF
    { 48, 49, 49 },        // 42 B_DARK_LOG
    { 50, 50, 50 },        // 43 B_DARK_PLANK
    { 51, 51, 51 },        // 44 B_DARK_LEAF
    { 52, 52, 52 },        // 45 B_SBRICK
    { 53, 53, 53 },        // 46 B_MOSSBRICK
    { 54, 54, 54 },        // 47 B_CRACKBRICK
    { 55, 55, 55 },        // 48 B_CHISELBRICK
    { 56, 57, 58 },        // 49 B_SANDSTONE
    { 59, 59, 59 },        // 50 B_CSANDSTONE
    { 56, 56, 56 },        // 51 B_SSANDSTONE
    { 60, 61, 62 },        // 52 B_RSANDSTONE
    { 63, 63, 63 },        // 53 B_CRSAND
    { 60, 60, 60 },        // 54 B_SRSAND
    { 64, 64, 64 },        // 55 B_BRICKS
    { 65, 65, 65 },        // 56 B_NETHERBRICK
    { 66, 67, 68 },        // 57 B_QUARTZ
    { 69, 70, 70 },        // 58 B_CQUARTZ
    { 71, 72, 71 },        // 59 B_QPILLAR
    { 73, 73, 73 },        // 60 B_PURPUR
    { 74, 75, 74 },        // 61 B_PURPURP
    { 76, 76, 76 },        // 62 B_ENDSTONE
    { 77, 77, 77 },        // 63 B_ENDBRICK
    { 78, 78, 78 },        // 64 B_NETHERRACK
    { 79, 79, 79 },        // 65 B_SOULSAND
    { 80, 80, 80 },        // 66 B_GLOWSTONE
    { 81, 81, 81 },        // 67 B_MAGMA
    { 82, 82, 82 },        // 68 B_PRISMARINE
    { 83, 83, 83 },        // 69 B_PRIBRICK
    { 84, 84, 84 },        // 70 B_DPRISMARINE
    { 85, 85, 85 },        // 71 B_SEALANTERN
    { 86, 86, 86 },        // 72 B_IRONBLOCK
    { 87, 87, 87 },        // 73 B_GOLDBLOCK
    { 88, 88, 88 },        // 74 B_DIAMONDBLOCK
    { 89, 89, 89 },        // 75 B_EMERALDBLOCK
    { 90, 90, 90 },        // 76 B_LAPISBLOCK
    { 91, 91, 91 },        // 77 B_REDBLOCK
    { 92, 92, 92 },        // 78 B_COALBLOCK
    { 93, 93, 93 },        // 79 B_SPONGE
    { 94, 94, 94 },        // 80 B_WETSPONGE
    { 95, 95, 95 },        // 81 B_GLASS
    { 96, 96, 96 },        // 82 B_ICE
    { 97, 97, 97 },        // 83 B_PACKEDICE
    { 98, 98, 98 },        // 84 B_SNOW
    { 99, 100, 9 },        // 85 B_MYCELIUM
    { 101, 9, 9 },        // 86 B_FARM
    { 102, 103, 9 },        // 87 B_PATH
    { 104, 105, 106 },        // 88 B_TNT
    { 30, 107, 30 },        // 89 B_BOOKSHELF
    { 108, 109, 30 },        // 90 B_BENCH
    { 110, 111, 110 },        // 91 B_FURNACE
    { 112, 113, 112 },        // 92 B_MELON
    { 114, 115, 114 },        // 93 B_PUMPKIN
    { 114, 116, 114 },        // 94 B_JACKO
    { 117, 118, 117 },        // 95 B_HAY
    { 119, 120, 119 },        // 96 B_BONEBLOCK
    { 121, 121, 121 },        // 97 B_SLIME
    { 122, 122, 122 },        // 98 B_WEB
    { 123, 123, 123 },        // 99 B_REDMUSH
    { 124, 124, 124 },        // 100 B_BROWNMUSH
    { 125, 125, 125 },        // 101 B_WARTBLOCK
    { 126, 126, 126 },        // 102 B_OBSIDIAN
    { 127, 127, 127 },        // 103 B_IRONBARS
    { 128, 128, 128 },        // 104 B_REDLAMP
    { 129, 130, 129 },        // 105 B_JUKEBOX
    { 131, 131, 131 },        // 106 B_NOTEBLOCK
    { 110, 132, 110 },        // 107 B_DISPENSER
    { 110, 133, 110 },        // 108 B_DROPPER
    { 134, 135, 134 },        // 109 B_HOPPER
    { 136, 137, 136 },        // 110 B_OBSERVER
    { 138, 138, 138 },        // 111 B_LADDER
    { 139, 139, 139 },        // 112 B_GLAZEDBASE
    { 140, 140, 140 },        // 113 B_WOOL_W
    { 141, 141, 141 },        // 114 B_WOOL_O
    { 142, 142, 142 },        // 115 B_WOOL_M
    { 143, 143, 143 },        // 116 B_WOOL_LB
    { 144, 144, 144 },        // 117 B_WOOL_Y
    { 145, 145, 145 },        // 118 B_WOOL_L
    { 146, 146, 146 },        // 119 B_WOOL_P
    { 147, 147, 147 },        // 120 B_WOOL_G
    { 148, 148, 148 },        // 121 B_WOOL_LG
    { 149, 149, 149 },        // 122 B_WOOL_C
    { 150, 150, 150 },        // 123 B_WOOL_PP
    { 151, 151, 151 },        // 124 B_WOOL_B
    { 152, 152, 152 },        // 125 B_WOOL_BR
    { 153, 153, 153 },        // 126 B_WOOL_GR
    { 154, 154, 154 },        // 127 B_WOOL_R
    { 155, 155, 155 },        // 128 B_WOOL_BK
    { 156, 156, 156 },        // 129 B_TERRA
    { 157, 157, 157 },        // 130 B_TERRA_W
    { 158, 158, 158 },        // 131 B_TERRA_O
    { 159, 159, 159 },        // 132 B_TERRA_M
    { 160, 160, 160 },        // 133 B_TERRA_LB
    { 161, 161, 161 },        // 134 B_TERRA_Y
    { 162, 162, 162 },        // 135 B_TERRA_L
    { 163, 163, 163 },        // 136 B_TERRA_P
    { 164, 164, 164 },        // 137 B_TERRA_G
    { 165, 165, 165 },        // 138 B_TERRA_LG
    { 166, 166, 166 },        // 139 B_TERRA_C
    { 167, 167, 167 },        // 140 B_TERRA_PP
    { 168, 168, 168 },        // 141 B_TERRA_B
    { 169, 169, 169 },        // 142 B_TERRA_BR
    { 170, 170, 170 },        // 143 B_TERRA_GR
    { 171, 171, 171 },        // 144 B_TERRA_R
    { 172, 172, 172 },        // 145 B_TERRA_BK
    { 139, 139, 139 },        // 146 B_GLZ_W
    { 173, 173, 173 },        // 147 B_GLZ_O
    { 174, 174, 174 },        // 148 B_GLZ_M
    { 175, 175, 175 },        // 149 B_GLZ_LB
    { 176, 176, 176 },        // 150 B_GLZ_Y
    { 177, 177, 177 },        // 151 B_GLZ_L
    { 178, 178, 178 },        // 152 B_GLZ_P
    { 179, 179, 179 },        // 153 B_GLZ_G
    { 180, 180, 180 },        // 154 B_GLZ_LG
    { 181, 181, 181 },        // 155 B_GLZ_C
    { 182, 182, 182 },        // 156 B_GLZ_PP
    { 183, 183, 183 },        // 157 B_GLZ_B
    { 184, 184, 184 },        // 158 B_GLZ_BR
    { 185, 185, 185 },        // 159 B_GLZ_GR
    { 186, 186, 186 },        // 160 B_GLZ_R
    { 187, 187, 187 },        // 161 B_GLZ_BK
    { 188, 188, 188 },        // 162 B_CON_W
    { 189, 189, 189 },        // 163 B_CON_O
    { 190, 190, 190 },        // 164 B_CON_M
    { 191, 191, 191 },        // 165 B_CON_LB
    { 192, 192, 192 },        // 166 B_CON_Y
    { 193, 193, 193 },        // 167 B_CON_L
    { 194, 194, 194 },        // 168 B_CON_P
    { 195, 195, 195 },        // 169 B_CON_G
    { 196, 196, 196 },        // 170 B_CON_LG
    { 197, 197, 197 },        // 171 B_CON_C
    { 198, 198, 198 },        // 172 B_CON_PP
    { 199, 199, 199 },        // 173 B_CON_B
    { 200, 200, 200 },        // 174 B_CON_BR
    { 201, 201, 201 },        // 175 B_CON_GR
    { 202, 202, 202 },        // 176 B_CON_R
    { 203, 203, 203 },        // 177 B_CON_BK
    { 204, 204, 204 },        // 178 B_POW_W
    { 205, 205, 205 },        // 179 B_POW_O
    { 206, 206, 206 },        // 180 B_POW_M
    { 207, 207, 207 },        // 181 B_POW_LB
    { 208, 208, 208 },        // 182 B_POW_Y
    { 209, 209, 209 },        // 183 B_POW_L
    { 210, 210, 210 },        // 184 B_POW_P
    { 211, 211, 211 },        // 185 B_POW_G
    { 212, 212, 212 },        // 186 B_POW_LG
    { 213, 213, 213 },        // 187 B_POW_C
    { 214, 214, 214 },        // 188 B_POW_PP
    { 215, 215, 215 },        // 189 B_POW_B
    { 216, 216, 216 },        // 190 B_POW_BR
    { 217, 217, 217 },        // 191 B_POW_GR
    { 218, 218, 218 },        // 192 B_POW_R
    { 219, 219, 219 },        // 193 B_POW_BK
    { 220, 220, 220 },        // 194 B_GLASS_W
    { 221, 221, 221 },        // 195 B_GLASS_O
    { 222, 222, 222 },        // 196 B_GLASS_M
    { 223, 223, 223 },        // 197 B_GLASS_LB
    { 224, 224, 224 },        // 198 B_GLASS_Y
    { 225, 225, 225 },        // 199 B_GLASS_L
    { 226, 226, 226 },        // 200 B_GLASS_P
    { 227, 227, 227 },        // 201 B_GLASS_G
    { 228, 228, 228 },        // 202 B_GLASS_LG
    { 229, 229, 229 },        // 203 B_GLASS_C
    { 230, 230, 230 },        // 204 B_GLASS_PP
    { 231, 231, 231 },        // 205 B_GLASS_B
    { 232, 232, 232 },        // 206 B_GLASS_BR
    { 233, 233, 233 },        // 207 B_GLASS_GR
    { 234, 234, 234 },        // 208 B_GLASS_R
    { 235, 235, 235 },        // 209 B_GLASS_BK
    { 236, 236, 236 },        // 210 B_CHEST
    { 237, 237, 237 },        // 211 B_TRAPCHEST
    { 238, 238, 238 },        // 212 B_ENDERCHEST
    { 239, 239, 239 },        // 213 B_SPAWNER
    { 240, 241, 242 },        // 214 B_PISTON
    { 243, 241, 242 },        // 215 B_STPISTON
    { 244, 244, 244 },        // 216 B_CMDBLOCK
    { 245, 245, 245 },        // 217 B_BEACON
    { 246, 247, 246 },        // 218 B_ENCHANT
    { 248, 248, 248 },        // 219 B_MUSHSTEM
    { 249, 250, 76 },        // 220 B_ENDFRAME
    { 251, 251, 251 },        // 221 B_SHULKER_W
    { 252, 252, 252 },        // 222 B_SHULKER_O
    { 253, 253, 253 },        // 223 B_SHULKER_M
    { 254, 254, 254 },        // 224 B_SHULKER_LB
    { 255, 255, 255 },        // 225 B_SHULKER_Y
    { 256, 256, 256 },        // 226 B_SHULKER_L
    { 257, 257, 257 },        // 227 B_SHULKER_P
    { 258, 258, 258 },        // 228 B_SHULKER_G
    { 259, 259, 259 },        // 229 B_SHULKER_LG
    { 260, 260, 260 },        // 230 B_SHULKER_C
    { 261, 261, 261 },        // 231 B_SHULKER_PP
    { 262, 262, 262 },        // 232 B_SHULKER_B
    { 263, 263, 263 },        // 233 B_SHULKER_BR
    { 264, 264, 264 },        // 234 B_LAVA
    { 265, 265, 265 },        // 235 B_PORTAL
    { 266, 266, 266 },        // 236 B_ENDPORTAL
    { 267, 267, 267 },        // 237 B_FIRE
    { 268, 268, 268 },        // 238 B_BED
    { 269, 269, 269 },        // 239 B_QRTZORE
    { 270, 270, 270 },        // 240 B_ENDROD
    { 271, 271, 271 },        // 241 B_DRGEGG
};

// @MOBTEXDATA@ (gen_textures.py 注入 TEXE_B64[] 与 MOB_TEXE[])
// 实体贴图:玩家自有 Minecraft 26.3 安装导出——仅限个人使用,勿再分发
static const char* const TEXE_B64[30][6] = {   // 分块存:MSVC 单字面量 ≤16380
    { "QABAACYAAAA+aS07Yi9JcTVOezY4UiZph1ZnkFZtlVt5nGVxlVtvlVxae0gaGhpIdTJKaS1WScwoKCgAzMw2WiUwKHIAr686MYlGOqUmIVsAf38AW1sAnp4AqKgAmZkAaGhXdUc/Pz9ra2tMTEyPj496d3dhYWEAAAAAAAAAAAECAQICAQIBAgEBAQEBAQIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQMCAgMCAQECAgICAgIBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQQDAgEDAgMCAgUFBQUCAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEEBAIBAwMBAgIFBQUFAgIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAwQDAQQDAQECBQUFBQIBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgEDAwEEAQIBAgUFBQUCAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMCAwEDAgECAwECAgICAQMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAgECAQIBBAMDAQEBAQMDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAwQDAgIBAQECAgICAgMBAgIDBAMCAgECAwICAQMEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQICAQEDBAECAwYGAwIBAwMBAQICAQEEAgECAQIBAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgIDAQICAQMEBwgJCgsHAwMBAgIBAwICAwIBBAQDAgMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAECAQIDBAMEBgwKCgoGDAYEAwEDAgECAQIBAwMBAgEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAwQDAQMDBAwNDQoGDQ0MBAMEAQMEAwICBAEBAgEEAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgIBAQMDAwEEBgYCAgYGBAEDAwMBAQICAQMDAQMBAQMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAQUEAQECAQ4CDw8CDgECAQEEBQEBAQIBAwQEAwECAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAgMDAQEDAQICBQUCBQEBAQMBAQMDAgICAgEDAwECAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBARERERAAAAAAAAAAASExMTExMTEhQUFBQUFBQUAAAAAAAAAAAVEhIVAwQEAwAAAAAAAAAAAAAAAAAAAAAQEBAQEREREQAAAAAAAAAAEgUFBQUFBRIUFBQUFBQUFAAAAAAAAAAAEhISEgQDAgMAAAAAAAAAAAAAAAAAAAAAEBAQEBEREREAAAAAAAAAABIFBQUFBQUSFBQUFBQUFBQAAAAAAAAAABISEhIDAgIBAAAAAAAAAAAAAAAAAAAAABAQEBARERERAAAAAAAAAAASExMTExMTEhQUFBQUFBQUAAAAAAAAAAAVEhIVAQEDAwAAAAAAAAAAAAAAABQUFBQWFxcXFBgYGBcXFxcZGRkaGxwCAwECHBsZGRkZGxscFRUcHBsZHR0ZFRISFRkdHRkVEhIVAAAAAAAAAAAUFBQUFhcXFxQYGBQXFxcXGR4eGRwVGwICGxUVGR4eHhwcFRUVFRwbGRkZGRUVFRUZGRkZFRUVFQAAAAAAAAAAFBQUFBcXFxcUGBgUFxcXFx4eHhkcFRUbGxwVFR4eHh4cFRwVFRwVHBkZGRkVFRUVGRkZGRUVFRUAAAAAAAAAABQUFhQXFxcXFBYYFBcWFhcaHh4aFRwVFRsVFRwaHh4aFRwbFRUbFRUaHh4aHRwcHRoeHhodHBwdAAAAAAAAAAAUFhYUFxcXFxQWFhQWFBQWHhoaGhUcFRwbFRUcGhoaGhUbGxUVGxsVAQEBAQYGBgYBAQEBDAwMDAAAAAAAAAAAFhcWFBcWFhcUFhcWFhcWFhoaGh4cHBUcGxUcGx4aGh4VGxsVFRsbFQMDBAIKBgoHAQIDAwcHBwYAAAAAAAAAABYWFxYXFxcXFhcXFhcXFxceGhoeHBUVGxwVHBweGh4eFRwbFRwbHBwBAwMCBwwKDAMCBAEHHwYHAAAAAAAAAAAWFhcWFxcXFxYXFhYXFxcXGR4eGRwVFRsVFRwbGR4eHhUVGxwcGxUcAgQBAQcHCgwEAQQCBgYHBwAAAAAAAAAAFBQWFhcXFxcWFhQUFhYWFhkeHhkbFRUbFRUVGxkeHhkcFRwcFRwVHAIEAgMHCgoGBAMDAgYHBwYAAAAAAAAAACAgFBQWFhYWFBQgICEhISEZHhkZGxwcGxwcFRwZHh4ZHBwcFRUcHBwBAwIECgoHCgEDAQEHBgcHAAAAAAAAAAAiICAgISMkISAgICIhISEhFBgUGBYWFhYWFhwVGRgYFBYWHBUcGxYWBAMCBAcKDAcCAQIEBx8HBgAAAAAAAAAAIiIiIiEkISEiIiIiJSUlJRQYFBQXFxcXFxcWGxQYFBQXFxcWGxYXFwMEAQQMCgYMAgQBAwYfBh8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", 0, 0, 0, 0, 0 },    // 0: zombie/zombie.png
    { "QAAgAAwAAACXl5eOjY68vLytq62lpaXT09PLycnj4+NJSUmCgoJ5dnYAAAAAAAAAAAEBAgEBAQEBAQICAgICAgIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAwQDAwMDAQEAAAAAAAACAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwMDBAMDAwMBAAAAAAAAAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDAwUGBQQDAQAAAAAAAAIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADBAUDBQMDBAEAAAAAAAACAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAYGBAEGAwMBAAAAAAAAAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDAwUGAwMDAQAAAAAAAAEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADAwUDBgMDAwEBAgICAgEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEAwMDBAMDAwMEAwMDAwMDAwQDAwMEBAQEAwMDAwQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAMDBAMDAwMHBgQGBgcDAwMDBAMDBAQEBAQDAwQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABQUEAwMDAwcGBggDBgYGBgcDAwMDBAUFBQQEBAQEBAUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAUFBQMDAwYGBgYGBgYGBgYGBgMDAwUFBQUFBQUFBQUFAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEEAgQGBgcJCQcDCQkHBgYEAgQBAQEBBQUFBQUFAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgEBAwYKBAQEBAMKCgQEBAQECgYDAQECAgIBAQEBAgIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAILAgEDCgICAgkJCQkJCQICAgoDAQILAgICAgICAgICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAALAgICBAMDAwMDBgYGBgMDAwMDBAICAgsLCwsLCwsLCwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAQIBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEEBAEBAQQDAAAAAAAAAQIBAgAAAAAAAAAAAAAAAAAAAAAAAAAAAQIBAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAADAAABAQAAAwAAAAAAAAIBAgEAAAAAAAAAAAAAAAAAAAAAAAAFAQUBBQEFAQAAAAAAAAAAAAAAAAAAAAAAAAAABAAAAwQAAAQAAAAABQEFAQUBBQEAAAAAAAAAAAAAAAAAAAAABAEDAQQBAwEAAAAAAAAAAAAAAAAAAAAAAAAAAAEBBAQBAwQBAAAAAAQBAwEEAQMBAAAAAAAAAAAAAAAAAAAAAAMFAwUDBQMFAAAAAAAAAAACAgEBBAMAAAAAAwQBAQICAQUCBQQCBQEDBQMFAwUDBQAAAAAAAAAAAAAAAAAAAAADBQQFAwUEBQAAAAAAAAAAAAAAAAACAwAAAwIAAAAAAAAAAAQFAAAAAwUEBQMFBAUAAAAAAAAAAAAAAAAAAAAAAgUGBwIFAQEAAAAAAAAAAAICAQQDAwQGAwQDAwQBAgIBBQEDBAEFAQMDBAUEBQQFAAAAAAAAAAAAAAAAAAAAAAMEBwMDBAICAAAAAAAAAAAAAAAAAAQDBAQDBAAAAAAAAAAABwMAAAAEAwUCBQIFAgAAAAAAAAAAAAAAAAAAAAABBQEFAQUBBQAAAAAAAAAAAgIBAQQAAQYDAQAEAQECAgEFAgMHAgUBAQUBBQEFAQUAAAAAAAAAAAAAAAAAAAAAAQQBBAEEAQQAAAAAAAAAAAAAAAAABAADAwAEAAAAAAAAAAAEAwAAAAUDBQMFAwUDAAAAAAAAAAAAAAAAAAAAAAUEBQQFBAUEAAAAAAAAAAAAAAAAAAIDAAADAgAAAAAAAAAABAQAAAAEAwQDBAMEAwAAAAAAAAAAAAAAAAAAAAAFBQUFBQUFBQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEFAAAABAMEAwQDBAMAAAAAAAAAAAAAAAAAAAAAAQIBAgECAQIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAQAAAAECAQIBAgECAAAAAAAAAAAAAAAAAAAAAAQBBAEEAQQBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQIAAAADBAMEAwQDBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABwcHBgYEAgAAAgQGBgcHBwcGAwUEAwYHAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQFAQEEBwQCAgQHBAEBBQQFBAQDAwQEBQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA==", 0, 0, 0, 0, 0 },    // 1: skeleton/skeleton.png
    { "QAAgAA4AAAAmIBsyKyY9NC0mHxpHPjVPRTxgVEg8AgIiAACoDg6SiX8aFA+MgncAAAAAAAABAQIBAQECAQIBAgIAAAIDBAIDBAIDAwIEAgMBAgMDAgQDAwQDAwMCBAIDAQIDAAAAAAAAAAAAAAAAAAAAAAAAAgIDAgIBAgECAQECAAACAgEDAwQDAwIDAQMCAQMDAwMBAwIEAwIDAwEDAwEDAgAAAAAAAAAAAAAAAAAAAAAAAAIDAgMCAgIBAQEBAgQBAwMBAwIBAgMDAwEDAgQCAwEEAwIBAwMBAgMDAgEDAwQCAwAAAAAAAAAAAAAAAAAAAAACAwIDAwICAgEBAQIBBAICBAIDAQMDAwIEAwMEAwMEAQMDBAMCAQMDAgMEAgMEAwMAAAAAAAAAAAAAAAAAAAAAAQMDAgMCAgIBAQICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAgMDAgEBAwIDBQUFAwIAAAAAAAAAAAAAAAAAAAECAwICAQICAQICAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAgMFAwMCAQIDBQUFAwUCAAAAAAAAAAABAQMDAgMCAQIBAgIBAgMBAQECAQIBAgIAAAAAAAAAAAAAAAAAAAAAAgMFBgIDBQICBQMFAwMFAgAAAAAAAAAAAQIDAwMCAgECAQECAgMDAgIBAgECAQECAAAAAAAAAAAAAAAAAAAAAAYCAwMDBQYFAQUCBQMCAwIAAAAAAAAAAAECAwMDAgIBAQEBAgMDAwMCAQIBAQEBAgAAAAAAAAAAAAAAAAAAAAAFAwMCBgYFBQEDAgMDAwIBAAAAAAAAAAABAgIDAwMCAgEBAQIDAwIDAgECAgEBAQIAAAAAAAAAAAAAAAAAAAAABQMCBgYFBQYBAgMDAgIBAQAAAAAAAAAAAQECAwIDAgIBAQICAgMDAgEBAgIBAQICAAAAAAAAAAAAAAAAAAAAAAYHBgUFBgcGAQEBAgEBAQEAAAAAAAAAAAEBAgICAwICAQICAgMBAgEBAQICAQICAgAAAAAAAAAAAAAAAAAAAAABBgcGBgcGAQEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAACAgUDBQUDBQMDAgMCAgICAgIDAwEDBQUGBgUDAggHBgYHCQIDBQYGBQUDAQMDAwICAgICAAAAAAAAAAAAAAAABQIFBgUFAwUDBQMCAQMCAgECAgMCBQIDBgMCBgcGCQcHCAYHBgIDAgMGBQIDAgEBAQEDAwAAAAAAAAAAAAAAAAMFAwMCBQUDAwMCAgMDAQIBAgECAwUDAwMCAQoIBwYHBwYHCggBAgMDAwIDAgEBAgECAwMAAAAAAAAAAAAAAAAFAwMCBQYFAwUDAwIDAwEBAQIBAgMCAwIBBgYICQYKCAoIBggJBgYBAgMDAwIBAQMDAwICAAAAAAAAAAAAAAAABQYGBgYGBQMFBQIBAgEBAQIDAQMDAwMCBgcHBgMHCAkICQcDBgcHBgIDAgMCAgMBAwMBAgAAAAAAAAAAAAAAAAUGBgYGBgMDAgUCAQEBAQMDAwIDAgEDAgcLDAYGBgcHBgcGBgYMCwcCAgECAgMBAQECAQIAAAAAAAAAAAAAAAAFBQYHBgYFAgYDAgEBAQECAwMDAwEBAgIGDAwDBQsMBgUMCwUDDAwGAgIBAQMDAQEBAQIDAAAAAAAAAAAAAAAABQYFBwYFBgYGAwMCAQECAQECAQMBAQEBAwwBAQENDAUGDA0BAQEMAwEBAQEDAgICAgMDAwAAAAAAAAAAAAAAAAMGBQYGBgcGBQMDAgECAQEBAQICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADBQIFBQYHBgMCAwMCAgEBAQEBAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgMDBgMFBgUDAwMDAwEBAQICAwIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDAwMDAgMDAgMCAwMCAQECAwMDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGBgUFBgYGBQYGAgMDAwMDBQMDAgMGAwUGBgUGBgYFAwYGAgIDAwMCBgYDBQUCAAAAAAAAAAAAAAAAAAAAAAAABQUGBgIDAgcHBgYDAwUCAwMFAwMDBgYGBgcHBgYGAgMDBQICAwMGBgYFBQUDAgAAAAAAAAAAAAAAAAAAAAAAAAYGBwMDAwMGBgYGBQIFAwUDAwICAwMCAwMDAgYGBgYHBgYCAgMFBQYFBQYCAwIAAAAAAAAAAAAAAAAAAAAAAAADBQIDAwMDAgUFAwMFBQMDAgMCAwIDAwIDAwMCBgYGBgUDAQICAwUGBQMCAwICAAAAAAAAAAAAAAAAAAAAAAAAAwMDAwIGBgUDAwMBAgMCAwIDAgMCAgEDAwIFBgYGBQMDAwECAwMCBQIDAwMCAgAAAAAAAAAAAAAAAAAAAAAAAAEBBQYGBQMDAwEBAQECAwMDAwMCAgEBAQEDAwIDAwMCAQEBAgMCAgIDAwMCAgEAAAAAAAAAAAAAAAAAAAAAAAABAwMDBQUFAwUFAwEBAQIDAgEBAwIBAQMFBQMFBQIDAwMBAQEBAgIBAwICAQIBAAAAAAAAAAAAAAAAAAAAAAAAAQEBAwMDAwMDAwEBAQEDAwEBAQEDAQEBAwMDAwMDAwEBAQEBAQECAQICAQEBAQAAAAAAAAAAAAAAAAAAAAAAAA==", 0, 0, 0, 0, 0 },    // 2: spider/spider.png
    { "QAAgAEAAAAAApQDS0tKC0HeCznMcTBV/0HfX19eA0Heb15W837S537Dc3Ny41bF+znOGznWm3J1Dszay16qX0o04WDG3166W14yD0nyJ0oKD0HeRzoOAznODznOw0qrC4rs3jDGw0KpwuGOzzq7a2tpnuVnQ183k5OS80rm/37nL38dZkFnD175GujpfxVlw3F1HkUOs3KGT14weThjd4t2q3KMXOhR73GgdTBbD0sCZ15CX15Bn11Vt21vG18Ke0pM/rzMAAAAAAAAAAD8DHQkdLwotLQ07Oyo0HicAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAfHwY7Ni8pKiwLOyEoLyAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAALCwvLiEMNi4rHiQQKjYtEgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADstKi0kHjYkDSICIwIuLBMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAsESsLJAIOJAIhIQclLSoVAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAHy05KiYqIyQnDiQCLyQqKAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADA+ASwpKioqKiwpKiodLSEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAsLQEBMyorLy07LSw7KjYhAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACwsPi0kKi0tPgEsPgIZDi87IRMBPy8tJAwtIQwVPDsvAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAtLxgvLBgsAx8tESEvLiQCIS8nAQESITMqHiQBHw4kGgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAALwcwEwkvLwQsMhQxKjIUDCoHPj8BKioCNg4nAQEtGCEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA4zOzs0FRY5LDIAOxEANQ4uDDs7IxUeAjYhDQEBPi8sAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAkCy0BPzssFxgkMQU3OC87LAI2IQc2DhM5JCUtIQovOwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAALTovAQEtERA+KhQAADI7JyQlLw4mLiEKEC8NLSo8LD0AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAB8+Dh8qPxkaHiEAAAAAJC8vAj4qKiEmPSsqLyEmDiwqAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAtAik+CSwgLzs2NRogNx87LCAWCT0hJSo8OyowKCEqDgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACo+Fgg3FBQUAAAAAAAAAAAvJSIHIRIQJz4vDTwkPi4tAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAzLw4aNTIvBQAAAAAAAAAABB8xCiovGjssLxMfPxEELAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKg4sFQUfMjIAAAAAAAAAAB8sLQI7Oy87LBA7PwE/LSkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACk7JDAyNzUyAAAAAAAAAAAELCwpPCEvLC0SLQEsGBsQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACs7LTEBPyo4JCwPGhEIEREGLCwPAy0vPR8kBgMsPiwkDTssCAkfMhYAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAILD8aAQEqJSohEh8GLw4/Lx8ULzItKgcULzQfOS84JBI7PyoUFC8GAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAALy0SHx8NOyEpNC8/LR8fHx8sDx8UKi0sAR8UMBMvKiovLSoUKgs7LAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACE2JTs2Ki4hAi07HwMfDx8sLAQsOxQfPywBHxQTLygqLB8qLDsBPy0AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAXIQctBQAFACkkLRMWLCwfLBEGISEqHxQBAT8qLx8fMh8UGSwsAQEfAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAISoHBQAFAAUFGCwDHywRHBEfCC8kPiwXAQERAy8sLAMRHxwvESofEwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAfCA4+Fx8fHCwfKhcvJB0EHzEIDSoUKjQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAHyovLyo9MDosJCofLBovLDspLB8qEh0XAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACQBPywqHzs5GCQgHxQqMh8fKh8fHS0sDgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA/AR8/BB8UMRkfBiQvLiwxESAvETQtPxsAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEtHx8RKionKi8sGC0RLyoxBC8vPz4aAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACw5FxcbLBAUNjsvEycsHy0tJxkYMCwZLwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA==", 0, 0, 0, 0, 0 },    // 3: creeper/creeper.png
    { "QAAgAAwAAABzwmJ7zmp7ymJaqkMWKBBitkoKCgpocwpRoD5+v251uWQAAAAAAAAAAAECAgEDAQEEAQICAQMBAQQAAAAAAAAAAAAABQUFBQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGAQQDAQEBAQYBBAMBAQEBAAAAAAAAAAAAAAUFBQUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEGAQMEAQEBAQYBAwQBAQAAAAAAAAAABQUFBQUFBQUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEGBgEBAQEDAQYGAQEBAQMAAAAAAAAAAAUFBQcFBQUFAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABBgEDAQQGAwEGAQMBBAYDAAAAAAAAAAAAAAUFBQUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABgMBAQEGBAEGAwEBAQYEAQAAAAAAAAAAAAAFBQUFAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMEBgYGAQMCAwQGBgYBAwIAAAAAAAAAAAUFBQUFBQUFAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAwEGAQEBAQEDAQYBAQEBAAAAAAAAAAAFBQcFBQUFBQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAECAgEDAQEEAQICAQMBAQQBAgIBAwEBBAECAgEDAQEEAAcHAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGAQQDAQEBAQYBBAMBAQEBBgEEAwEBAQEGAQQDAQEBAQcHBwcAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEGAQMEAQEBAQYBAwQBAQEBBgEDBAEBAQEGAQMEAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEGBgEBAQEDAQYGAQEBAQMBBgYBAQEBAwEGBgEBAQEDCAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABBgEDAQQGAwEGAQMBBAYDAQYBAwEEBgMBBgEDAQQGAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABgMBAQEGBAEGAwEBAQYEAQYDAQEBBgQBBgMBAQEGBAEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMEBgYGAQMCAwQGBgYBAwIDBAYGBgEDAgMEBgYGAQMCAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAwEGAQEBAQEDAQYBAQEBAQMBBgEBAQEBAwEGAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACQkJCQkJCQkJCQkJAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAkKCgsLCQkLCgoLCQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAJCgoLCgkJCwoKCgkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACQsLCwoJCQsLCgoJAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAkKCwsLCQkKCgoLCQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAJCQkJCQkJCQkJCQkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACQkJCQkJCQkJCQkJCQkJCQkJCQkJCQkJAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAkLCwoLCQkLCwoKCQkKCgsKCQkLCwoKCQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAJCgsKCwkJCwoKCwkJCwoKCwkJCgoLCgkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACQoLCwsJCQsKCgoJCQsKCgoJCQoKCwsJAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAkKCwsKCQkKCwoKCQkKCwoKCQkKCgoLCQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAJCQkJCQkJCQkJCQkJCQkJCQkJCQkJCQkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA==", 0, 0, 0, 0, 0 },    // 4: slime/slime.png
    { "QACAADMAAACWdFern42mmoi2qJV1Ry+QXkOPbFOUc1aWdliAcl5aTTajlIMsKRj///96XnCgkoCrnYmYiXdoWUwxKRxIPCcoKCg2F1gwFE01Lh1ANSQuJxpQQy0oEEIdCy8/Pz9ra2tMTEyPj496d3dhYWEVByUTLgEdPAknJiYKDAseHh4REREYKRokQCgvaDU6OjpHT0gMixoltDUAAQEAAAAAAAICAwMDAgQCAgICAgICAgMAAAUFBgYAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQcICQAAAAACAwMDAgQEAgIKCgoKCgoDAAAFBQYGAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgMCAgICAgICCgsLCwsKAwUFBgYFBQYGAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIDAgICAgICAgoLCwsLCgMFBQYGBQUGBgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEAgIEBAICAgIKCwsLCwoDBQUGBgUFBgYAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAICBAICAgICCgsLCwsKAwUFBgYFBQYGAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAgICAgIEAgoKCgoKCgMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAgMCAgICAgICAwMDAwMDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAgIEBAMCAgMCAgICAgICAwICAgICAgICAgICBAICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAwICAgMCAgICAgwDAwICAgIDAwICAwICAgICAgMCAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgMCAgIDAwICAgIMAwwCAgICAgICAgMCAgICAwICAwIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMCAgICAwICAgMMDAwMAgIDAgICAgICAwICAgIDAwMDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADAgMCAgICAgIMDAwMDAIDAgICAgIDAgMDAwMDAwMDAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADAMCAgICAgIMDQ0NDQ0NAwICAgICAgMDAwwMDAwDAwMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwDAwICAwICAg4PDAwPDgICAgMCAgMDAwwDDAwMDAMMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDAwDAwMCAgoQERERERAKAgIDAwMMDAwMDAwMDAwMDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEgwMDAMDAwMKEBATExAQCgMDAwMMDAwSEgwSEgwMEhIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABISEgwMDAMDChAQEBAQEAoDAwwMDBISEhISEhISEhISAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAALDAwMDAwMCxQUFBQUFBQUFBQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACxISEhISEgsUFBQUFBQUFBQUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABUVFRUWFhYWAAAAAAAAAAAAAAsSEhISEhILFBQUFBQUFBQUFAAAAAAAAAAAFxcXFxgYGBgAAAAAAAAAAAAAAAAVFRUVFhYWFgAAAAAAAAAAAAALEhISEhISCxQUFBQUFBQUFBQAAAAAAAAAABcXFxcYGBgYAAAAAAAAAAAAAAAAFRUVFRYWFhYAAAAAAAAAAAAACwwMDAwMDAsUFBQUFBQUFBQUAAAAAAAAAAAXFxcXGBgYGAAAAAAAAAAAAAAAABUVFRUWFhYWAAAAAAAAAAAAAAsMDAwMDAwLFBQUFBQUFBQUFAAAAAAAAAAAFxcXFxgYGBgAAAAAAAAAABkZGRkaFRUVGRsbGxUVFRUaGhoaGxsVHAMEAgMcFRoaGhoaGhUVHAsLHBwVHR0dHRcXFxcYGBgYFxcXGAAAAAAZGRkZGhUVFRkbGxkVFRUVGhkZGRoaHAsVAwMVCwsaGRkZGRkcHAsLCwscFR0dHR0XFxcXGBgYHhcXFxcAAAAAGRkZGRUVFRUZGxsZFRUVFRkZGRkaGhwLCxUaHAsLGRkZGRkZHAscCwscCxweHR0dFxgXGBgeGB4XGBcXAAAAABkZGhkVFRUVGRobGRUaGhUbGRkZGxsLHAsLGgsLHBsZGRkbGwscFQsLFQsLHh4dHhgYFxgeHh4eGBgXGAAAAAAZGhoZFRUVFRkaGhkaGRkaGRsbGxsbCxwLFRoLCxwbGxsbGxsLFRULCxUVCx4eHh4YGBgYHh4eHhgYGBgAAAAAGhUaGRUaGhUZGhUaGhUaGhsbGxsZGRwcCxUaCxwVGRsbGxkZCxUVCwsVFQseHh4eGBgYGB4eHh4YGBgYAAAAABoaFRoVFRUVGhUVGhUVFRUZGxsbGRkcCwsaFQscHBkbGxkZGQscFQscFRwcHh4eHhgYGBgeHh4eGBgYGAAAAAAaGhUaFRUVFRoVGhoVFRUVGhkZGRoaHAsLGQsLHBUaGRkZGRkLCxUcHBULHB4eHh4YGBgYHh4eHhgYGBgAAAAAGRkaGhUVFRUaGhkZGhoaGhoZGRkaGhULCxkLCxwVGhkZGRoaHAscHAscCxwAAAAAAAAAAAAAAAAAAAAAAAAAAB8fGRkaGhoaGRkfHyAgICAaGRkaGhoVHAsaHAsLHBoZGRkaGhwcHAsLHBwcAAAAAAAAAAAAAAAAAAAAAAAAAAAhHx8fICIjIB8fHyEgICAgGRsbGRsbGhoaGhoaHAsaGxsbGRkaGhwLHBUaGgAAAAAAAAAAAAAAAAAAAAAAAAAAISEhISAjICAhISEhJCQkJBkbGxkZGRUVFRUVFRoVGRsbGRkZFRUVGhUaFRUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABcAAAAAAAAXAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGB0dHh0dGBgYHR0dHh0dGAAAAAAAAAAAAAAYAAAAAAAAFwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABgYHR4dGBgYGBgdHR4dGBgAAAAAAAAAAAAAGAAAAAAAABcAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAYHR0eHR0YGB0dHR0eHR0YAAAAAAAAAAAAABgAAAAAAAAYAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAHR0dHh0dGBgYHR0dHh0YGAAAAAAAAAAAAAAXAAAAAAAAGAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAHh4eHhgdHR4dHR0YHh4eHhgdHR0eHR0YAAAAAAAAFwAAAAAAABcAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAB4eHh4YGB0eHh0dGB4eHh4YGB0dHh0YGB4eJR4eHhcAAAAAAAAYHh4lJSUeHRgYFxcXGB0AAAAAAAAAAAAAAAAeHh4eGB0dHR4dGBgeHh4eGBgdHh0dHRgdHiUlHh4XGAAAAAAYGB4lJSUeHhgYFxcXFxcYAAAAAAAAAAAAAAAAHh4eHhgYGB0eHRgYHh4eHhgdHR4dGBgYHR4lJR4dFxcYAAAYFxgeJSUeHR4XFxcXFxcXGAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAB0eJSUdHRcXGCYnGBcYHh4lHh0dFxcXFxcXFxcAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAdHiUlHh0YFxgmJxcXFx0eJR4dHRcXFxcXFxcXAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAHh4lJR4eGBcXJicXFxcdHiUlHR0XFxcXFxcXFwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAB4lJSUeHRcXFyYnFxcXHR4lJR4dFxcXFxcXFxcAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAdJSUlJR0XFxcmJxcXFx0lJSUlHhcXFxcXFxcXAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAHSUlJSUdFxcXJicXFxgdJSUlJR4XFxcXFxcXFwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAB4lJSUlHRcXFyYnFxcYHiUlJSUeFxcXFxcXFxcAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAeHh4lJR4XFxcmJxcXFx4lJSUeHRcXFxcXFxcXAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAHR4lJSUeFxgXJicXFxcdHiUlHR0XFxcYFxcXFwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAB0eJSUlHhgYFyYnFxcYHR4lJR0dFxcXGBcYFxgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAdHiUlHh4YGBcmJxgXGB0eJSUdHRgXFxgXGBcYAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAHR4lJR4dGB0YJicYGBgdHSUlHh0dFxgYGBgXHQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAB0eJSUlHR0dGCYnGB0YHR4eJR4dHRgdGBgYGB0AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAdJSUlJR0dHR0mJx0dGB0eJSUeHR0YHRgdHRgdAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAHR4lJSUdHR0dJicdHR0eHiUlHh4dHR0YHR0dHQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAB0eJSUeHh0dHQAAHR0dHh4eJR4eHR0dGB0dHR0AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAdHiUeHh4dAAAAAAAAHR4eHiUeHh0AAB0dAAAdAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACgoKCgoKCgoKCgpKSkpKSkpKSkpAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAoKCoqKioqKigoKSkpKSkpKSkpKQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKCorKysrKysqKCkpKSkpKSkpKSkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACgqKysrKysrKigpKSkpKSkpKSkpAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAoKisrKysrKyooKSkpKSkpKSkpKQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKCorKysrKysqKCkpKSkpKSkpKSkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACgqKysrKysrKigpKSkpKSkpKSkpAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAoKisrKysrKyooKSkpKSkpKSkpKQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKCgqKioqKiooKCkpKSkpKSkpKSkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACgoKCgoKCgoKCgpKSkpKSkpKSkpAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAqKioqKioqKioqKioqKioqKioqKioqKioqKioqKioqKioqKioqKioqAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACgoKCgoKCgpKSkpKSkpAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAoKisrKyooKSkpKSkpKQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKCsrKysrKCkpKSkpKSkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACgrKysrKygpKSkpKSkpAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAoKysrKysoKSkpKSkpKQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKCorKysqKCkpKSkpKSkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACgoKCgoKCgpKSkpKSkpAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACoqKioqKioqKiosKioqKioqKioqKioqKioqKioAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAqKioqKioqKiotLi0qKioqKioqKioqKioqKioqAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAALy8vLy8vLy8wMTIxMC8vLy8vLy8vLy8vLy8vLwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACoqKioqKioqKC0uLSgqKioqKioqKiorKysrKyoAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKCgoKCkpKSkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACgqKigpKSkpAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAoKiooKSkpKQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKCgoKCkpKSkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKCgoKCgoKCgoKCgoKCgoKAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACoqKioqKioqKioqKioqKioAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAqKioqKioqKioqKioqKioqAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKioqKioqKioqKioqKioqKgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAoKQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAoKCgoAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKioqKgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA==", 0, 0, 0, 0, 0 },    // 5: witch/witch.png
    { "QABAABwAAAA/MCRENiahoaGzs7M1Kh9UVFQzMzP3r69WVlZwcHDOkZFZUEZERESWamqBgYGUaGjTlpa3hobJycnUl5f///8XFBRmZmZJSUnc3NxgYGDExMQAAAAAAAABAgICAwQCAQEBBQUBAQEBAAYHAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgICAgICAgIAAAAAAAAAAAAAgICAgQEAgIBBQUFBQUFAQkKCQkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAsICAgLCwAAAAAAAAAAAAAAAAICAgwEAwwCAQUFBQUFBQUNDQ0NAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIDggIDgsAAAAAAAAAAAAAAAACAgwDBAMPAgUFBQUFBQUFBwcHBwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAgICAsIAAAAAAAAAAAAAAAAAgIDBAMDAwMFBQUFBQUFAQAAAAAAAA8PAwQEAwQEAQEFBQQDBAQEAwQEBAMMAQgICAsLCAAAAAAAAAAAAAAAAAECAwQEAwMDAQEBAQUFAQEAAAAAAAAPAwQEBAEBAgICAQUEBAQEAwQDBAQEDwELDgsLDggAAAAAAAABAgICAgEBAg8EBAQDDAECAgICAgEBAw8MAQIBAwQEAwEBAgICAQEMAwQEBAQEAwMEBA8CCwsICAgLAAAAAAAAAhAQEAEBAQIMBAQEAgEBARAQEAIBAgQEDwwCAQQDBAECAQICAgIMDwMDBAQEBAMDBAMPAgAAAAAAAAAAAAAAAAIFERIBARMTAgMEARMTAQESFAUCAQIMBA8PAgEEAwEBAgICAQIMBAMDAwMDDwwPAwMDDAIAAAAAAAAAAAAAAAACBQUUAQEAFQIDDAIVAAEBFAUFAgECAgICAgIBDwwBAgICAgEMAwQEDA8PDAICDAMPDwIBAAAAAAAAAAAAAAAAAgIFBQECAgICAgICAgICAgUFAgEBAQICAgICAQwBAgICAgIBBAQEAwwCAgEBAgIPDwwBBQAAAAAAAAAAAAAAAAECAgECAgECAgICAgECAQICAgIFAQECAgICAQEBAgICAgICAQMEAwMFAQEBBQUFAgIBAQUAAAAAAAAAAAAAAAAFAQICAgIBAQwMDAwBAQECAgEFBQUBAQECAQEFBQECAgICAQEMDwMMBQUBBQUFBQUFAQUFAAAAAAAAAAAAAAAABQUBAQICAQwMDAwMDAEBAgEBBQUFBQEBAQEFBQUFAQECAgIBAQICAgUFBQsICAgICwUFBQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAwQEAw8PDAIFBQUFAQEBBQUCAgICAgIMDwMDDwEBBQUCDw8DBAQDDwIFAAAAAAAAAAAAAAAAAAAAAAAAAAABAQwEBAQDDw8PBQUBAQEBAQEBBQUCAgICAgwPAwwCAQUBAg8DAwQEBA8CBQAAAAAAAAICAgEWFxcWAAAAAAAAAQECAgEMBAMPDAUFBQEBAQEBAQUBBQEBAgICAgwMAgEFAQIPAwQEBAQEAQUAAAAAAAACAgICFhcXFgAAAAAAAAEBAgICAgEBBQUFAQUBAQEBAQEBDAMPAQECAgICAgECAQIBDA8EBAQEDwEFAAAAAAAAAQICARYXFxYAAAAAAAABAgICAgEBAQEFBQEBAQEBAQEBDA8DAw8BAgICAgICAgECAgIPAwQEBAwBAQAAAAAAAAEBAQEWFhYWAAAAAAAAAQICAgECAgEBBQEBAQEBAQEBAQ8PDwMEDwICAgICAgIPDwICAwQEAwMPAgEAAAECAQEBAgEBAQEBAQECAgEAAAIBAgICAgIBAQEDDw8MAQEBAQ8PDw8DBAQMAgICAgwMAwQDDAQEBAQDAwwCAAABAgECAgIBDwQBAgICAQIBAAACAgICAgECAgEMAw8PDw8BAQEMDw8PAwMDBAIMAwQEAwQEAw8DBAQEBAMMAgAAAgICAQICDAQEDAECAgICAgAAAgICAgIBAQwDBAMDDw8MAQUBDA8PDwMDBAQMDwQEBAQEAw8CAgMEBAMPDAIAAAIBAgICAgwEBAwCAgICAgIAAAICAgICAgMEBAQPDw8MAQUFAQEPDw8PAwMEDAIPDwMDAwQPAgIPBAQPDwICAAACAgwBAgIMBAMCAgECAgECAAACAgICAgwEBAMPDAEBAQUFBQUBDA8PDwwPAwICAgwMBAQEDAICAg8DDwwCAgAAAQIDBAICAQMPAQIBAQICAQAAAQICAgIMBAQDAQEBAQUFBQUFBQEBDAwBDAwCAgICAg8EDwICAgICAgwMAgIAAAEBAQMBAgEMAQEBAQEMBAQAAAEBAgICAQ8DDAUBAQELCAgICwsFAQEFAQECAgICAgICAQICAQICAgICAgIBAAABBQEMAQEFAQEBAQUFBAMPAAABAgICAgIBAQEFAQUFCA4ICA4LBQEBBQEBAgECAgICAQECAQICAgIMDAIBAQAABQUFAQEBBQUBBQEFAQMDDAAAAgIBAgICAQEBBQUFBQgICAgLCAUFAQUFAQEBAQICAQUBAQICAgIPAw8MAgIAAAUBBQUBBQUFAQUFBQUCAQUAAA8MAgICAQIBBQUFBQUICAgLCwgFBQUFBQEBAQICAgEFBQECAQEMAwMDAwMPAAABAQEFBQUBAQUFBQEBAgIBAAADDw8MAgIBBQUFBQUFCw4LCw4IBQUFBQUFAQEBAQEFBQUBDA8DAwQEBAMDAwAAFhYWFhYWFhYWFhYWFhcXFgAAAwMPDwwCBQUFBQUFBQsLCAgICwUFBQUFBQUFBQUFBQUFDA8DAwQEBAMDAwMAAAAAAgICAgICBQUFBQUFAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEMDAwMAQUYGBgYBQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEMGRkZGQwBBQUFBQUFBQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBGQAaGgAZAQUFBQUFBQUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABDBsaGBgaGQwFBQUFBQUFAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", 0, 0, 0, 0, 0 },    // 6: cow/cow_temperate.png
    { "QAAgAAYAAAD4+PjU1NT////f39/v7+8AAAAAAAABAQEBAQECAgICAgIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwEDAwMBAgICAgICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMBAQMDAwICAgICAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADAwEDAQECAgICAgIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQMDAwEDAgICAgICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAwMDAwICAgICAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBQUDAQMDAQMDAQMDAQMBBQQEBAIEBAUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABQUBAQUBAwMBAwEDAQUFAQUFBAICAgUFAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQFAQUFAQMBAwEDAQEFAQUFBAUEBAICBAAAAAAAAAAAAAABAwMDAQMDAwMDAwMDAwMDAAAAAAAAAAAAAAAAAAACBQUBAQMDAwMBAwMDAwEBBQIEBAICBAIAAAAAAAAAAAAAAwEBAwMBAQMBAwMDAQMDAwAAAAAAAAAAAAAAAAAAAgUFBQEBAwEBAwEDAwEFBQUCBAICBAQCAAAAAAAAAAAAAAEDAQEDAQMDAQUBAwEBAwEAAAAAAAAAAAAAAAAAAAICAgIFBQMDAQMDAQUFAgICAgQEAgQCAgAAAAAAAAAAAAAFAQEFAQEDAQUFBQQFAQUBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABQUBBAUFAQQFBAUEBAUEBQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQFBAQEBAUEBAQEBAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBBQUFBAQCAgIEBAUFBQEBAQEDAQEDAwEDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwMBAwEBBQQEAgIEBAQFAQEDAQMDAwEDAwMDAwAAAAAAAAAAAAAAAAUFAQUCAgICAAAAAAAAAAAAAAAAAAAAAAEBAwMDBQEEBAQCBAQEAQUDAwMBAQMDAwMDAQMAAAAAAAAAAAAAAAAFAQUBAgICAgAAAAAAAAAAAAAAAAAAAAADAQMBAQMBBAUEAgIFBQEDAQEDAQMDAwMDAwMBAAAAAAAAAAAAAAAABQEBBQICAgIAAAAAAAAAAAAAAAAAAAAAAwMDAwUFBAUFAgICBQQEBQUDAwMDAQEDAwMDAwAAAAAAAAAAAAAAAAUFBQUCAgICAAAAAAAAAAAAAAAAAAAAAAMBAQMBBQUEBAICAgQEBQUBAwEBAwEDAQMDAwMAAAAAAAAAAAUFBQUFBQUFBQUFBQQFBQUAAAAAAAAAAAAAAAADAwEBBQUEBAIEAgQEBAQFBQEBAwMDAwMDAwEBAAAAAAAAAAAEBAQFBAUEBAUBBQQEBAQEAAAAAAAAAAAAAAAAAQMFBQQEBAQCAgIEAgUFBAUFBQMBAQMDAwMBAwAAAAAAAAAAAQUBAQUFAQUFAQUBBQEBBQAAAAAAAAAAAAAAAAMBAQUEBQQEBAQCAgIFBAQEBQEBAwMDAQMDAwMAAAAAAAAAAAUBAQUFAQEBBQEBBQUBAQEAAAAAAAAAAAAAAAABAQMBBQQFBAIEAgICBAUFBQEDAQEDAwMBAwMBAAAAAAAAAAAFBQEFAQUBBQEBBQUBAQUBAAAAAAAAAAAAAAAAAwMBAwEFBAQEAgICBQQEBQEDAQMDAwMDAwMDAwAAAAAAAAAABAQBBAUFBQQEBAUEBAUFBAAAAAAAAAAAAAAAAAMDAwEBAQUEBQICAgQFBQEBAQMDAwMDAwMDAQMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBBQUFBAICAgQEBQEFBQEBAQEBAwMBAwEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQUFAQEFBQQEAgIEAgQFBQEBBQEBAQMBAQMBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBBQUFBQQCBAICAgIEBAUFBQUBAwEBAQMBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEFBAQCAgICAgICBAICAgQBAQMDAwEDAwMDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA==", 0, 0, 0, 0, 0 },    // 7: sheep/sheep_wool.png
    { "QABAAA0AAADmkYvxnpjupaTGYVrmhYPmeXPkaGq+UE0CAAH///+JR0b7vr4AAAAAAAAAAAECAgMCAwIBBAQEBAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAwIDAgMCAgQEBAQEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgMCAwMDAgIEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIDAgMDAwMCBAQEBAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAwMDAwMDAgQEBAQEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgMCAwMDAwIEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIDAwMDAgMCBAQEBAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAwMDAwMCAgQEBAQEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAUBAQICAwMCAwMCAwMCAwICAwMCAgIBBQEBAQEBAQEBAAAAAAYGBgYGBgYGBgYGBQEBAQEBAQUGAAAAAAAAAAAFAQEBAQICAwICAgMDAgMDAwICAgEBAQUBAQEBAQEBAQAAAAAGBgYGBgYGBgYGBgUFAQEBAQUFBgAAAAAAAAAABgEBAQYHAQIBAQICAwIBAQIBBwYBAQEGBQEBAQEBAQUAAAAABgYGBgYGBgYGBgYFBQUICAUFBQYAAAAAAAAAAAYFAQEGBAcBCQoBBQUBCgkBBwQGAQEFBgUBAQEBAQEFAAAAAAcFBgYGBgYGBQcGBQUIBQULBQUGAAAAAAAAAAAGBgEBBgQGAQECAQEBAgIBAQYEBgEBBgYFBQEBAQEFBQAAAAAHBQUGBgYGBQUHBwYFBAULBQUGBwAAAAAAAAAABAcGAQYGAQEFAQEBAQEBBQEBBgYBBgcEBgUFBQUFBQYAAAAABwYFBQUFBQUGBwcGBgcFBQUGBgcAAAAAAAAAAAQEBwYFAQEBBQUBAQEBBQUFAQEFBgcEBAQHBgYGBgcEAAAAAAQHBgEBAQEGBwQEBwYGBwcEBgcEAAAAAAAAAAAEBAQEBwcFBgYFBQUFBQUGBgUHBwQEBAQEBAQHBwQEBAAAAAAEBAcGAQEGBwQEBAQHBgYGBgcEBAAAAAAAAAAAAAAAAAICAQELBgsGAAAAAAAMAgICBgcHBgAAAAICAgEGBwQEBAQHBgYGBgcEBAQEBwYBAgICAgICAgIDAwMCAgAAAAACAQEBCwYLBgAAAAABAgICAgEAAAAAAAACAgICAQEGBwQGBwcGBgcHBgQHBgEBAgICAgICAwIDAwMDAwIAAAAAAgEBAgsGCwYAAAAAAQsGBQsBAAAAAAAAAwIBAgIBBgUGBwcHBwcHBwcGBQYBAgICAgICAwMDAwMCAwECAAAAAAICAgILBgsGAAAAAAUCAgICBQAAAAAAAAMCAQICAQYFBgcHBAcHBAcHBgUGAQIBAgICAgMDAgMDAgMBAwUGBQECAgEFAQEFAQUBAQUAAAAAAAAAAAAAAAADAwECBQEGBQYHBwcEBAcHBwYFBgECAQICAgMDAwEDAwEDAQMGBgUCAgICAQEGBQEBAQEBAAAAAAAAAAAAAAAAAgMBAgUBBgUGBwcIBAQIBwcGBQYBAgECAgIDAwMBAwMBAwEDBQECAQUBAgICBQEBAQYGBQAAAAAAAAAAAAAAAAIDAQIFAQYFBgcHBwQEBwcHBgUGAQIBAgICAwMCAQMDAQMBAwEFAQIFBQEBAQICAQUGBQEAAAAAAAAAAAAAAAADAwECBQEGBQYHBwQEBAQHBwYFBgECAQICAgIDAgEDAwEDAgMBAQICAgICAgICAQEBAQEBAAAAAAAAAAAAAAAAAwMBAgUBBgUGBwcIBAQIBwcGBQYBAQUCAgICAwIBAwMBAwMCAQUFAQsCCwIBBQUBAQsBCwAAAAAAAAAAAAAAAAMCAQIBBQYFBgcHBwQEBwcHBgUGBQEFAgICAgMDAQMDAQMDAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADAgEBAQUHBgYHBwQEBAQHBwYGBgUBBQICAgIDAwEDAwIDAwIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgIFAQUFBQYHBwQIBAQIBAcHBgcFBQYBAgICAgMBAwIDAwICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIBBgUFBQYGBwcHBAQEBAcHBwYGBQUFAQECAgICAQMCAwMCAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQUFBQYGBwcHBwQHBwQHBwcHBgYFBQUBAQECAgIDAgICAgEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQUFBgYGBwQHBwcHBgYHBwcHBAcGBgYFBQEFBQECAgICAQUFAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAUGBgYHBwQEBAcGBgYGBgYHBAQEBwcGBgYFBgUFAQEBAQUFBgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", 0, 0, 0, 0, 0 },    // 8: pig/pig_temperate.png
    { "QAAgAA4AAAD////i4uLT09PBk0PQqT+WcjT85XDGxsZjVkH/AADgu2nTrlrhzGIAAAABAgEBAwMDAwAAAAAABAUEBAYGBgYAAAAAAAAAAAAHAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQECAQMICAMAAAAAAAkEBAkGBgYGAAAAAAAAAAAHBwcAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAECAQEICgoIAAAABAQEBAQEBAQGBgYGAAAAAAAACwcLAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBAQEBAQEBAQEBAQYGBgYGBgYGBgYGBgAAAAAAAAAAAAAMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAAICAAECAQIBAgIAAAoKCgoAAAAAAAAAAAAAAAAAAAAACwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIBAgICAgICAgICAgMCAAAKCgoKAAAAAAAAAAAAAAAAAAAAAAsAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADAgICAgICAgIDAgMDAwoKCgoKCgoKAAAAAAAAAAAAAAAAAAANAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwMCAwoKAwIDAwMDCAMKCgoKCgoKCgAAAAAAAAAAAAAAAAAADQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDAwgKCggDAwgICAgIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAgICAgICAQEBAQIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwICAgIDAgEBAQECAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMCAwICAwMCAQECAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADAgMCAwgIAwICAwgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAMDAgMIAwgICAgDAAAAAAAAAAAAAAAAAwMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgIAwMICAgDAwMDCAAAAAAAAAAAAAAAAAICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQECAwMCAgICAgIDAwIBAQEDAgMDAwIAAAAAAAACAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAgMDAwICAgIDAwMCAQEBAgIDAgMBAAAAAAAAAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAQIDCAMDAgIDAwgDAgEBAQIBAgECAQAAAAAAAAEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEDAwgDAwMDAwMIAwMBAQEBAQIBAQEAAAAAAAABAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQICAwMICAMDAwMICAMDAgIBAQEBAQEBAwECAQEDAQMBAQIBAwMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAgMDCAgICAgICAgDAwICAgIBAQECAQIBAgIBAQEBAQICAQIDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADAgMDAwgICAgICAgIAwMDAgMIAQIBAgMDAgEBAgECAQIBAQIDCAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAgICAgICAgICAgICAgICAgIAwIDCAMICAIDAwMCAwIDAwMCCAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA==", 0, 0, 0, 0, 0 },    // 9: chicken/chicken_temperate.png
    { "IAAgAAwAAAAbFxVfUEYxKCImIR9DNy8nIh////+CX39aP1hmSWQeGxkAAAEBAQEBAQAAAAAAAAAAAAAAAgAAAAACAAAAAAAAAAAAAwQEAQEBAAAAAAAAAAAAAAIDBQAABQMCAAAAAAAABgMFAwMDBgMEAwAABQMDBQAFBAUEBQUEBQQFAAAAAAAGBgMDAwYGBQMDAAAEAQEEBQQEBQQEBAQFBAQFAAAAAAEBBAMEAQEDAwMAAAEEBAEFBAEFBAQEBAUBBAUAAAAAAQEEBAQBAQQDBAAAAQQEAQUBAQEFAQEFAQEBBQAAAAABAQEEAQEBAQQBAAAAAQEAAwAAAQMBAQMBAAADAAAAAAAABgMGAwQEBAQAAAAAAAAAAAAAAwAAAwAAAAAAAAAAAAADBQMEBAYEBAAAAAAAAAAAAgAAAAAAAAIAAAAAAAADAwUFAwUDAwMDAwMDBQUDAAUDAgAAAAACAwUAAAAAAAYHAAgJAAcGBgMDBgEEBAEFBAUEBQAABQQFBAUAAAAABAYDBgYDBgQGBAYGBAEBBAQEBQQEBQUEBAUEBAAAAAAAAAAAAAAAAAAAAAABAQEBBAQFAQQFBQQBBQQEAAAAAAAAAAAAAAAAAAAAAAEAAAEBBQEBAQUFAQEBBQEAAAAAAAAAAAAAAAAAAAAAAAAAAAEDAQAAAwMAAAEDAQAAAAAAAAMDAwMAAAMDAAADAwAAAAMAAAAAAAAAAAMAAAAAAAAGCgMDAwMAAwoGAwMDAAABAQEBAQEAAAAAAAAAAAAAAAoJBgYGAwAGCQoDBgYAAAQABAQABAAAAAAAAAAAAAAACQkLCwYGAAsJCQYGCwAAAAAAAAAAAAAAAAAAAAAAAAALCwAACwsAAAsLCwsAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", 0, 0, 0, 0, 0 },    // 10: bat/bat.png
    { "QAAgAAwAAAASJzciO004UmVAYHhUbYBwGRn///9wiJmWFxdcAAATExQAAAAAAAAAAAAAAAABAQEBAgICAQEBAQEBAQEBAQEBAQEBAQEAAAAAAAAAAAAAAAAAAAEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQICAgIDAwMCAgIBAQMEBAMEBAQEBAMBAAAAAAAAAAAAAAAAAAABAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAECAgMDBQUFAwICAQEEAwYHBgcGBwMDAQAAAAAAAAAAAAAAAAEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAABAgMDBQUICAUDAgEBBAcJCQYGBgYJAwEAAAAAAAAAAAAAAAABAQEBAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAQIDBQUFBQUIBQIBAQMGCQYKCgoJCQQBAAAAAAAAAAAAAAAAAQEBAQEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAEDAwUFBQUFBQUDAQEDBwYGCgoKBgcEAQAAAAAAAAAAAAAAAAEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAABAwUFBQUFBQUFAwEBAwkGCgoKCgYJAwEAAAAAAAAAAAAAAAABAQEBAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAQMFBQUFBQUFBQMBAQMHBgoKCgoGBwQBAAAAAAAAAAAAAAAAAQEBAQEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAECAwUFBQUFBQMDAQEEBgkGCgYGCQkEAQAAAAAAAAAAAAAAAAEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAABAgIDAwUFBQMDAgEBBAMGBwkHCQcDBAEAAAAAAAAAAAAAAAABAQEBAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAQICAgIDAwMDAgEBAQMEBAQDBAQDAwMBAAAAAAAAAAAAAAAAAQEBAQEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQAAAAAAAAAAAAAAAAEBAQEBAQEBAAAAAAAAAAABAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQAAAAAAAAAAAQICAgICAwMCAgIBAQICAgMDAwMCAgIBAQICAgMDAwMCAgIBAQICAgMDAwMCAgIBAQEBAQEBAQEAAAAAAAAAAAECAgMDAwMDAwICAQECBQgFBQUFAwICAQECAgMFBQUFAwICAQECAgMFBQUDAwICAQEBAQEBAQEBAAAAAAAAAAABAgMDBQUFBQMCAgEBAggIBQUFBQUFAgEBAgMFBQUFBQUDAgEBAgMFBQUFBQUDAgEBAQEBAQEBAQAAAAAAAAAAAQIDBQgFBQUFAwIBAQIDBQUFBQUFBQMBAQIFBQgFBQUFAwIBAQIFBQgFBQUFAwIBAQEBAQEBAQEAAAAAAAAAAAECBQUFBQUFBQMDAQECBQUFBQUFBQUDAQEDBQUFBQUFBQUCAQEDBQUFBQUFBQUCAQEBAQEBAQEBAAAAAAAAAAABAwUFBQUFBQUFAwEBAwsHBQUFBQcLAwEBAwUFBQUFBQUFAwEBAwUFBQUFBQUFAwEBAQEBAQEBAQAAAAAAAAAAAQMFBQUFBQUFBQMBAQMHBwUFBQUHBwMBAQMFBQUFBQUFBQMBAQMFBQUFBQUFBQMBAQEBAQEBAQEAAAAAAAAAAAEDBQUFBQUFBQUDAQEDBQUFBQUFBQUDAQEDBQUFBQUFBQUDAQEDBQUFBQUFBQUDAQAAAAAAAAAAAAAAAAAAAAABAwUFBQUFBQUFAwEBAwUFBQUFBQgFAwEBAwUFBQUFBQUFAwEBAwUFBQUFBQUFAwEAAAAAAAAAAAAAAAAAAAAAAQIFBQUFBQUFBQMBAQMFBQUFBQUIBQMBAQMFBQUFBQUFBQMBAQMDBQUFBQUFBQMBAAAAAAAAAAAAAAAAAAAAAAECAwUFBQUFBQMDAQECAwUFBQUIBQMCAQECBQUFBQUFBQMDAQECAwUFBQUFBQMDAQAAAAAAAAAAAAAAAAAAAAABAgIFBQUFBQUDAgEBAgMDBQUFBQMDAgEBAgMFBQUFBQUDAgEBAgMDBQUFBQMDAgEAAAAAAAAAAAAAAAAAAAAAAQICAwUFBQUDAgIBAQICAwMDAwMDAgIBAQICAwUFBQUDAgIBAQICAwMDAwMDAgIBAAAAAAAAAAAAAAAAAAAAAAECAgIDAwMDAgICAQECAgICAgICAgICAQECAgIDAwMCAgICAQECAgICAgICAgICAQAAAAAAAAAAAAAAAAAAAAABAgICAgICAgICAgEBAgICAgICAgICAgEBAgICAgICAgICAgEBAQEBAQEBAgEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA==", 0, 0, 0, 0, 0 },    // 11: squid/squid.png
    { "QABAAAwAAACgdE2WaUWrg2G0kXO/ooZVNiV1SSyHXDtiPyg5Jxf3uMYAAAAAAAAAAAAAAQICAQICAgEDAwQDAwQDAwADAwEBAAADAwEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAECAgECAQIBAwMEAwQEBAMBAQEBAQEBAQEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAgEBAQECAQQDBAQEBAQDAQQBAQECAQEEAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgIDAgECAgEEAwQEBAQEBAEFAQEBAgEBBQECAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIDAQIDAgEBBAQEBAQEBAQCBQIBAgIBAgUCAgIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQICAwEBAQQEBAQEBAQEAgMCAgICAgIDAgICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQMCAgEDAQIEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEDAgICAwECBAQEBAQDBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAwEBAgECAgMEAwQEAwQDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgEBAgIBAgIDAwMEBAMDAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwMDAQMDAwEDAwECAgIBAQICAQEBAwMBAwMDAQMDAQEDAwMDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAQMDAQICAQECAgEBAQICAgIBAwMDAwECAgICAgIBAQEDAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBAgICAgICAgIDBQQDAgICAgICAgEBAQECAgIBAwMBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgICAgIBAwMCAgIBBQUFBQICAQEBAQICAgICAgICAwQEAwICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAQEDAwECAgICAwUEBQQDAgICAQICAgEBAgICAQQEBAQBAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAwQEBAQDAwEBAQMEBAQEAwEBAQMEBAQEAwMBAgMEBAQEAwIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADAwICAwEDAwMBAAAAAAAAAAAABQUFBQMDAwMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwMCAQMBAwMDAQAAAAAAAAAAAAUFBQUDAwMDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDAQMDAQMEAwEAAAAAAAAAAAAFBQUFBAQEBAAAAAAAAAEBBgYAAAAAAQEGBgAAAAAAAAAAAAAAAAAAAAAAAAADAQIDAwEEBAQBAAAAAAAAAAAABQUFBQQEBAQAAAAAAAABAQYGAAAAAAEBBgYAAAAAAAAAAAAAAAAAAAAAAAAAAwICAQMBBAQEAQAAAAAABAUFBAQFBQQEBQQFBAUFBAICAgICAgICAgICAgICAgIAAAAAAAAAAAAAAAABAwMDAQECAgIBAQEDAwMBAgICAQQEBQMEBAQEBAMEBAQEBAMHCAICCAcHBwcIAgIIBwcHAAAAAAAAAAAAAAAAAQEDAgIBBgIGAgIBAwEBAQICAgIDBAQDAwQEAwQDAwQDBAMDCQcHBwkGBgkJBwcHCQYGCQAAAAAAAAAAAAAAAAICAQICAgoBCgICAgECAQICAgICAwMDAwMDAwMDAwMDAwMDAwYGBgYGBgYGBgYGBgYGBgYAAAAAAAAAAAAAAAACAQIBAgEDCwMBAQIBAgECAgICAgAAAAAAAAEBAQEAAAAAAAAAAAAAAAABAQEBAAAAAAAAAAAAAAAAAAAAAAAAAQEBAQEBBAUEAQEBAQEBAQICAgIAAAAAAAACAQIBAAAAAAAAAAAAAAAAAgEBAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgICAgAAAAAAAAAAAAAAAAICAgIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgCCAgAAAAAAAAAAAAAAAAIAgIIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAHBwgHAAAAAAAAAAAAAAAACAgHBwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACQYGCQAAAAAAAAAAAAAAAAkGBgkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAECAggHBgYGBgcICAIBAQEBAgIIBwYGBgYHCAgCAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", 0, 0, 0, 0, 0 },    // 12: rabbit/rabbit_brown.png
    { "gACAAC8AAADQ0NDW1talpadzbWKBYkyVeWVUOidVOijSvKrQsJa+vr7l4+NXQDBtXVPFxcVUPS6toZqdj4hzXE50ozLFzs29tqxVPi9tXlWNfHNliTJsXVSckImDcWhUOyrbzcJcfiy9vrT/1QDCpI3PsZgeAA6NACri29a0pZy5mYOsqqSckYO0sqycnJzc3NwAAAAAAAAAAAECAwICAwIBBAUGBgYFBgUAAAcIBwcAAAAAAAAAAAAAAAAJCQkJCQkKCgoKCgoAAAAAAAAAAAAAAAkJCQkJCQoKCgoKCgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgILDAwLAgIFDQ0NDQ0NBAAADg4HBwAAAAAAAAAAAAAAAAkJCQkJCQoKCgoKCgAAAAAAAAAAAAAACQkJCQkJCgoKCgoKAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACDA8MDA8MAgYNDQ0NDQ0FEA4REg4HExMAAAAAAAAAAAAAFBQJFRUVFhYWFgoKAAAAAAAAAAAAAAAJCQkJCQkKCgoKCgoAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIMDwwMDwwCBA0NDQ0NDQYXGBIZDgcTEwAAAAAAAAAAAAAJGgkJCQkKCgoKCgoAAAAAAAAAAAAAAAkJCQkJCQoKCgoKCgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgwLDAwLDAIGDQ0NDQ0NBRcbHB0OHhMTAAAAAAAAAAAAAAkJGgkJCRMTExMTEwAAAAAAAAAAAAAACQkJCQkJExMTExMTAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAgsMDAsCAgYNDQ0NDQ0GFw4dHQ4HExMAAAAAAAoKGgoKHx8fIB8fCgoKChYWHwkJHwkACgoKCgofHx8fHx8KCgoKCgkfCQkfCQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAwICAwICBg0NDQ0NDQYAAAAAAAAAAAAAAAAACiAgFiEfGhofIRUWFhYKCgkWFSEWCQAWFhYWIRUhFRUhFRYWFhYWIRYVHx8JAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQICAgICAgEFBgYEBQYGBQAAAAAAAAAAAAAAAAAKGgoKCgkfIB8fHwoKCgoKCR8fHx8JAAoKCgoKCR8fHx8fCgoKCgoJHx8VHwkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgICAgIBAQ8BAQICAgIBAQ8BAQICAgICAgIPAgIPAiEAAAAAAAoUCiEhIR8iIB8JCgoKFhYhFSEfHwkACgoKCiEhFRUhIRUWFhYWFgkfHx8fCQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAgICAQ8PDw8BAQEBAQEPDw8PAQICAgICAg8CAg8CAgAAAAAAChQKCgoJGh8aIRUWFgoKCgkJHx8fCQAKCgoKCgkfHwkfCQoKCgoKCQkfHx8JAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAQEPCyMjIyMkJCQkIyMjIwsPAQECAgICCwICCwICAAAAAAAKIhQKCgkaHxQJCQoKChYWFhUWFhUJAAohISEhIRUVISEJCgoKCgoWFRYWHwkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBDwsjJCQkCR8fHx8JJCQkIwsPAQEBAQELAgILAQEAAAAAABoKGgoKCR8JFB8JCgoKCgoJHx8fHwkACgoKCgoJHwkJHwkKCgoKCgkfHx8fCQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAPDw8PIwEfDQ0NDQ0NDQ0NDQEBIw8PDw8PAQMBAQMBDwAAAAAAIBoKISEhHwkUIBoaCgoKCgkfCR8fCQAKCiEhISEhFSEfCQoWFhYWFRUhISEJAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA8PDwskHx8JHyUlHyQlJSQfHwkkCw8PDw8PAQEBAQ8PAAAAAAAKFAoKCgkfCSIaCQoaChYWFhUhFh8JAAoWFhYWISEVISEVCgoKCgoJCQkJHwkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACwsLJAkfHx8JJiUkJCUmCRUVAgEkCwsLCwsLDw8LCwsAAAAAAAoUFhYWISEaFAkJChQKCgoJCQkfCQkACgoKCgoJCQkJCQkKCgoKCgkJCR8JCQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAjJCQBAhUVHx8FBSQkBQUfHx8fHwkkJCMkIyMjIyMkIwAAAAAACiAKCgoJCRQgCQkKChQKCgkaFBQaIAAKCgoKCgkJCgkJCQoKCgoKCQkKHwkJAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAkJCR8fHx8fHwkfHwkkJB8fHx8fHx8JCQkJCQkJCQkJAAAAAAAUGgoKCgkJGhoUCQoKFBQaGgoKICAJAAoKCgoKCSEhISEWFhYWFhYWFhUhCgkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAFRUCFRUfHx8fHx8fCR8fHxUVFRUVFR8fHx8fHx8fHx8AAAAAABYWFhYWFhQaCRoUFBoKCgoKChYWFhYACgoKCgoJCgoJCgkKCgoKCgoKCgoKCQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACgoKCgoKFAoKCgoWFhYWFhYWCgoKCgAKFhYWFhYWFhYWFhYWFhYWCgoKCgoKAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGBgYGBgYgBgYGBgYGBgYGBgYGBgYGAAYGBgYGBgYGBgYGBgYGBgYGBgYGBgYAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABMTExMTExMTExMTExMTExMTExMTExMAExMTExMTExMTExMTExMTExMTExMTEwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAATBgYTIyMjIwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAYNDQYJCQkJAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABg0NBiMjIyMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGDRMGCQkJCQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAYNEwYjIyMjAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEwYGEwkJCQkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGEwYGEwYGExMGBhMTEwYGBhMTBgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACQjIyQjJCQkIyQKCgoKCgokIyQkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAFRUVFRUVFRUVFRYWFhYWFhUVFScAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAnJycnJycnJx8fCgoKCgoKHx8nJwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABUVFRUVFRUVKCgWCgoKCgoKKBUVAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKR8nJx8pKSkJCQoWFhYWFhYJKSkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAJKSkpKQoJHycnCQoKCgoJJycfCQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABUhISEhFRUVFRUWFhYWFhYVJycnAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAJycnJycnJycnJwkKCgoKCScnJycAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAnJycnJycnJycnCQoKCgoJFRUVJwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABUVFRUVFRUVFRUhFhYWFhYnHycnAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAJycnJycnJycfHwoKCgoKCh8fJycAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAVFRUVFRUVFSoqISEWFhYWKCgVHwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEykpGikpKSkpFCkpKSkpKSkTExMTBgYGBgYGBgYGBgYGExMTAAAAAAAAAAAAAAAAACkfJycfKSkpCQkKCgoKCgoJCSkpAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAoFBQKKSMJFBoiGiAgKRUVKCgEBAYGBikpKSkpKSkpKwQEBBMAAAAAAAAAAAAAAAAACSkpKSkJCR8nHwoKCgoKCh8nHwkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACkUGikjFBofHx8fHwkjKQkKKRMGBikpKSkpKSkpKSkpKQYGEwAAAAAAAAAAAAAAAAAfCQoKCR8nFRUVISEhFhYWFRUVFQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKQkUFBofHx8fHx8fHyMpCQkpBgYpKSkpKSkpKSkpKSkpKQYGAAAAAAAAAAAAAAAAAB8nJycnHycnJx8JCgoKCgkfJycnAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAUGgkpIx8fHx8fHx8fIygVFRYrKykpKSkpKSkpKSkpKSkpBgYAAAAAAAAAAAAAAAAAFRUVFRUVFRUVFRYhCiEhFhUVFScAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACkUGikjHx8fHx8fHx8jKQkJKQYGKSkpKSkpKSkpKSkpKSkGBgAAAAAAAAAAAAAAAAAfJycnJx8fJycfCgoKCgoJHycfJwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKQkUKSMfHx8fHx8fHyMoFRUWBgYpKSkpKSkpKSkpKSkpKQYGAAAAAAAAAAAAAAAAABUVFRUVFRUVFRUWFhYhIRYVFRUVAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAApCRQpIx8fHx8fHx8fIykJCSkGBikpKSkpKSkpKSkpKSkpBgYAAAAAAAAAAAAAAAAAHycnJx8fHx8KCgoKCgoKCigoFR8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACgVCRojCR8fHx8fHwkWKBUVKAQGBikpGikpKSkpKSkpKQYGEwAAAAAAAAAAAAAAAAApHx8fHykpKQkJCgoKCgoKCQkpKQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKSkJIikjCR8fHx8JIykKCSkpExMGBgYaKSkpKSkpKQYGBhMTAAAAAAAAAAAAAAAAAAkpKSkpCRYWFRUWFhYWFhYVFRYWAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEKCoaKSkpKSkpKSoqKCgoKAQTExMGBhoGBgYGBgYGBgYTExMAAAAAAAAAAAAAAAAAHwkKCgkfHx8fHwoKCgoKCR8nJx8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAATKSkpGikpKSkpExMjIxQUIyMjIyMjIyMjIyMjExMpKSkpKSkpKSkTBiMjIyMjIyMgIyMjIyMaIyMTAAAVFRUVFRUVFRUVFhYWFhYJHx8nHwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACgWIQkJIhYWFhYpIxQaFBoJCQkJJAkJCQkJCQkjKSQkCRYJCQkJJCkjIyQJHx8fHxQJCQkfHxQkIyMAAB8fJx8fHxUVFRUWFhYWFhYVFRUfAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKSQJCRogGgkWGikaHycaIB8VFSEhFRUVFRUfCSMpJAkJCRYWFhYWKCgVFRUVFR8fFB8JFRUUCRUVKAAAHx8fHx8fHx8fHwkKCgoKCR8fHx8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAApJCQaJBoJFBQUGiAfFCcnFAkJJCQJJycfHwkJIykkJCQkCQkkJBYoKBUJCQkJCSIfHx8JCRQJCQkjAAAVFRUVFRUVFRUVFhYWLCwsFRUVFQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACkkGhQJCQkUCRYoIx8UJxUaIgkoKBUVFRUVFRUoKBYWISEJCSEWJCkoKCMjIyMjFCMWKiggGiMjIyMAAB8fHx8fHx8fHx8JCgoKCgofHx8fAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKRoUCQkJCRoUJCkjHxQfHwkJCSkpCQkfHwkJCSMpJCQkCQkkJCQkKSMkJCQJHxQfGh8fHxoiJCQkIwAACgoKFhYWFhYWFgQpKSkpBBYWFhYAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAApJCAkCQkJCRokKSMfGgkJFBopIRYoISEhISEhKCgWISEhFgkJJBYoKBUVFQkJHx8fGh8fFBQJCQkjAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACkaJAkhCQkkJBopKSkgKSkaKSAkJCMpKSkpKSkpKSQkJCQkJCQkJCkjIyMjIxokCRUVCRQaGiAjIyMAAAAAAAAAABMGGhMjIyMjAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKSQUJCQhISEWIikjIyMiFAkWFCEhIRYWFhYWFigpISEhFhYWJCQkKCgWFhYkGiMjIyMjGiQJGiQkIwAAAAAAAAAAGg0NGgkJCQkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGJBQkJCQkJBQUBgYjJBQaJAkUCQkJCSQkJCQjBgYkJCQkJCQWJCQGBiMkCQkfHwkJCRoJCQkgJCMGAAAAAAAAAAAaDQ0aIyMjIwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAYGGhYWFhYkGgYGBgYUIyQUJBokJCQkFiQkKAYGBgYWJCQkJCQkBgYGBigVFRUVFRUVCRUJCSAjBgYAAAAAAAAAABoNEyIJCQkJAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEwYGBgYGBgYGBhMTBhopKRopKSkpKSkpKSkGBhMTBgYGBgYGBgYGExMGBiMjIyMjIyMjIyMjIAYGEwAAAAAAAAAAGg0TGiMjIyMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAaBhoaCQkJCQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABMGBgYTEwYTExoGEyIGGgYGExMGAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACgoKFBQUFBokIBojIyQaJCQkIyQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAUFBoaGhogICciIhonJxonJycaGgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABYWFhYWFhUaFBQUFBQUFBQaGiAfAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACgoKCgoKCgoVFRUnFCAnFRUVKCgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKCgoKCgoJCSkpKR8aJx8pKSkJCQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAC0tLS0tLS0tLQUGBQYEBgUGBQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAkKCgoWFhUVFhYWGiAUKBYWFhUVAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAALS4uLi4uLi4tBgQTExMTBQQGAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACQoKCgoJJycnJx8JGhoJHycnJycAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAtLi4uLi4uLi0GBRMTExMTEwQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAWFgoWFhYVFRUVJycnIhUVFRUVFQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAC0uLi4uLi4uLQQFExMTExMFBgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAkKCgoKCScnJycnJxQaJycnJycnAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAALS4uLi4uLi4tBgQFExMTEwQGAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACRYWFhYWFRUVJycUICcnFRUVFRUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAtLS0tLS0tLS0FBgYEBgUEBgUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKCgoKCgofHycnJxoaJycnJycfHwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAYGBgYGBgYGGgYGBgYEBgYGBgYGBgYGBgYGBgYGBgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAoKCgoWFigoFRUVJxQgFRUVFSgKAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKCgoKCMjIyMUIyMsLCwsKioqKiooKCgoKCgoKCgjAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACgoKCgoKCQkpKSkfFBofKSkpCQkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAJCQkJCQkJFBogCQkJCQkJCQkJCQkJCQkJCQkJCQkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKChYWFhYVFRYWCRQiIBQaCR8nHwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAB8fHx8fHx8aIB8aHx8fHx8fHxUVFRUVFRUVFRUfHwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAkKFhYWFhUVFRUfGgoaCR8VFRUVAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAHx8fHx8fFB8fGhQfFRUVFRUVHx8fHx8fHx8fHx8fAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACQoKCgoJHycnJx8nJxQnHycnJx8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAWFhYWFhYVFRUVHycUIicVFRUVHwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAoKCgoKCR8nJx8fJyAUJx8nHycfAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACgoWFhYWFRUVFRUVJxQnFRUVFR8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKCgoKCgoKCh8fHycnGh8fHx8KCgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABYWFhYWFgkJKCgoHxogHykoKAkJAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACgoKCgoKHycfCQkpIBQUCQkfJx8AAAAAAAAAAAAAAAAAAAAA", "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKChYWFhYVFRUVFQkKFAkfFRUVFQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAkKCgoKCR8fHx8fHyIaHx8fJx8fAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACQoWFhYWFRUVFRUfFCIfFRUVFR8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAJCgoKCgkfHx8fHx8UGh8fHx8fHwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABYWFhYWFhUVFRUVHyAUHx8fHxUVAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACQoKCgoKHx8fHx8fHxofHx8fHx8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAApKSkpKSkJCQoKCgoKCQkKCQoJCQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", 0, 0, 0, 0 },    // 13: iron_golem/iron_golem.png
    { "QABAACYAAADg4ODKysrmkYvxnpjkaGrmeXO1hGdpjkVhezKOjY6+UE15dnaXl5dUYiS8vLytq61CPDyANTSlpaVSTk6NOTfT09PupaTLycn/gIDGYVr/8vZbMB4hHhxzPymESzPRqqrGh4vz5Onz6+k8OS5lXEMAAAABAgAAAAMDBAQDBQMDBgUFBQUGBwgJCgoKAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBAAADCwsFBAQEBgUFCQgFBgYHCAkMCgAAAAAIBgMDDQ0IDQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgICAgAACAgJBwQEAwMFBg4JCAUGBgcJDAoAAAAPEAgDAwMLCwsLAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA8PCA4HBAQEAwYKDgkHBgYLCQwKAAAAEBEIBhIDCwsLCwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQIAAAAPDxATCQMEBAMDCgwOCQcLDg4MCgAAAA0UDQkVBgsLCwsAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAQAADxAWFggDFwQDAwoMAA4ODg4ADAoAAAANAg0IAgULCwsLAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAgIAAA8PDw8IBhcEBAMKDAwMDAwMDAwKAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAsAAAAAAAAAAAAAAAAAAAAPDw8TCQcXFwQGCgoKCgoKCgoKCgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQLAAAAAAAAAAQEDg8QDw8PDw8PEAkOBBcXBgQXFwQEBAQGBRcXBAUEFwQFBQAAAAAAAAAAAAAAAAAAAAAAAAAECwAAAAAAAAAXFwkIDw8PDxgWFhYIDgUXFwQXFwQEAwMGBgMEFwQEFxcEBQsAAAAAAAAAAAAAAAAAAAAAAAAABAsZGRkAAAAAFwQDBggPGBYWEBAPFgkGAwQEBBcGBgYGAwYLAwMEBAQEBAQDAAAAAAAAAAAAAAAAAAAAAwUFGgUDBQUaBQAAAAQDAwkPFhYWFhQRGA4HAxsEBBcGBQsLBQYFBgYEBAMEFxcEAwAAAAAAAAAAAAAAAAAAAAMGBgUFAwYGBQUAAAADAwcODxYWFhgUFA8IBwYDCQMHDgkJDgcFBQUGAwMEFwQDAwMAAAAAAAAAAAAAAAAAAAAEBgYDAwQGBgMDAAAABgMIExAPDxgYGAoRCAkHBgcOCQkQEAgJDgcHBQUGBgYDAwMGAAAAAAAAAAAAAAAAAAAABAMGAwMEAwYDAwAAAAYGDgkTEA8PGBgKFA0JDgcOCRAPDxMTDQgJCQ4JBwsFBgYLBgAAAAAAAAAAAAAAAAAAAAQEAwMDBAQDAwMAAAALBgcODQ0QEBAQEBANDQgOCRAQEA0NDQoKCgwMDgkHCwsLCwsAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABwcHBwdHR0dAAAAAAAAAAADAwMDAwMDAwUGAwMLCwMDAAAAAAAAAAADAwgLHR0dHQAAAAAAAAAAAAAAAAAAAAAcHBwcHR0dHQAAAAAAAAAAAwMDAwYDAwMaBgUDCwMLAwAAAAAAAAAAAwMDAx0dHR0AAAAAAAAAAAAAAAAAAAAAHBwcHB0dHR0AAAAAAAAAAAMDBgYFAwYDCwULCAkDCwsAAAAAAAAAAAMDAwMdHR0dAAAAAAAAAAAAAAAAAAAAABwcHBwdHR0dAAAAAAAAAAAHCAkHCwMFAwsLBQYHCQsDAAAAAAAAAAADAwMDHR0dHQAAAAAAAAAAAAAAABwcHBweHh8eHBwcHB4fHh4DBw4ODg4OCQcGBQQDGgYGBQsIICEOCQgFBgYGAwYDBgMGAwMGBgMGAAAAAAAAAAAFBgYFHh8fHwUGBgUfHx8eBwkhIBsbIiEOBRoEBAMGBgsJGxsiAw4OBgMGAwMGAwMDBgMDBgMDBQAAAAAAAAAABgMDAxweHx8GAwMDHx8eHAgODgcHCQkODhoLAwQGBwMJDgchIAcOCQMDAwMDAxoDBgUFAwMDBgUAAAAAAAAAAAMDAwYcHB4cBgMDBhweHBwJDgUhIBsbDgkLCwUEBwsDBw4hIiIgDggDAwYFAwYLAwUFGgUDAwYaAAAAAAAAAAAGAwYFCCAhCAYDBgYFCwUDBw4OCAcHCQkICwkLBAcaBAMODiEDGgkLAxoFBQYHBgMFGgsaBgMFCwAAAAAAAAAABQYFBw4gCw4LBgYFBQ4GAwsOISIbIiEOCAsIBwQIBQQDCQcDGgsHCAMLBwsGCQMaBQsLCwYGBwsAAAAAAAAAAAULDg4jIQ4LDgcFBQsIAwMDCA4ODg4OCQcaCQYDCAUDAwkaCwsFGg4IBgYJCA4DCwULCxoGBQsaAAAAAAAAAAALDgMjIA4OAwYIBRoLDgMDBwsOISIhDgcLGgcDAwsJAwcJBgMHAwsOCQMGAwsDGgsaCwsFBhoLAwAAAAAAAAAADiEgCw4HCwMGCAUaBgcDBgsLBw4ODgsLCAkLAwMaCAYLCAMGCQMLDgcDAwkaAwsOCQcLGgkHCxoAAAAAAAAAAAgLDg4IBQgLAwgaCxoGBgULCwcLCwgHCwgHGgYDCQcDCQsGCBoGCwkGBgMHAwMICQsDCwsFCwsLAAAAAAAAAAAHDgsOBgYFCAMOCwsHBgYGCAkJGgsDGgsLBQUGBgMGAwgLBgkLCwcJAwMDBgcJCQgaCxoFBRoaGgAAAAAAAAAAHR0dJCQdJSQdHR0kJB0dHRwcHBwcHBwcHBwcHBwcHBwcHBwcHBwcHB0dHSQkHSUkHR0dJCQdHR0AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAcHBwcHh4fHgAAAAAeHx4eAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAB4fHx8AAAAAHx8fHgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAcHh8fAAAAAB8fHhwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAHBweHAAAAAAcHhwcAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABwcHBwdHR0dAAAAAAAAAAADAwgLHR0dHQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAcHBwcHR0dHQAAAAAAAAAAAwMDAx0dHR0AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAHBwcHB0dHR0AAAAAAAAAAAMDAwMdHR0dAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABwcHBwdHR0dAAAAAAAAAAADAwMDHR0dHQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAB4fHh4cHBwcHh4fHhwcHBweHx4eHBwcHB4eHx4FBgYGAwYDBgMGAwMGBgMGAAAAAAAAAAAAAAAAAAAAAAAAAAAfHx8eAAAAAB4fHx8FBgYFHx8fHgUGBgUeHx8fBgMGAwMGAwMDBgMDBgMDBQAAAAAAAAAAAAAAAAAAAAAAAAAAHx8eHAAAAAAcHh8fBgMDAx8fHhwGAwMDHB4fHwMDAwMDAxoDBgUFAwMDBgUAAAAAAAAAAAAAAAAAAAAAAAAAABweHBwAAAAAHBweHAMDAwYcHhwcBgMDBhwcHhwDAwYFAwYLAwUFGgUDAwYaAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGAwYFCCAhCAYDBgYFCwUDAxoFBQYHBgMFGgsaBgMFCwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABQYFBw4gCw4LBgYFBQ4GAwMLBwsGCQMaBQsLCwYGBwsAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAULDg4jIQ4LDgcFBQsIAwMIBgYJCA4DCwULCxoGBQsaAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAALDgMjIA4OAwYIBRoLDgMDCQMGAwsDGgsaCwsFBhoLAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADiEgCw4HCwMGCAUaBgcDBgcDAwkaAwsOCQcLGgkHCxoAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgLDg4IBggLAwgaCxoGAwUGBgMHAwMICQsDCwsFCwsLAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAHDgsOBQYFCAMOCwsHBQYGAwMDBgcJCQgaCxoFBRoaGgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAHR0dJCQdJSQdHR0kJB0dHR0dHSQkHSUkHR0dJCQdHR0AAAAAAAAAAAAAAAAAAAAA", 0, 0, 0, 0, 0 },    // 14: piglin/zombified_piglin.png
    { "gABAAAr////5+fnw8PDl5OTd2trk4uLYzMzq6elzc3OdmZkAAAAAAQEBAQICAgIAAAAAAAAAAAAAAAAAAAAAAAAAAAICAgICAgMDAgICAgMDAgICAgMDAgICAgMDAgEBAQEBAQEBAQEBAQECAgICAgECAQEBAgICAgICAgICAQEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBAgICAgAAAAAAAAAAAAAAAAAAAAAAAAAAAgICAgICAwMCAgICAwMCAgICAwMCAgICAwMCAgICAQEBAQICAgICAgICAgICAgICAgICAgICAgICAgICAgIBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAQECAgICAAAAAAAAAAAAAAAAAAAAAAAAAAACAgICAgIDAwICAgIDAwICAgIDAwICAgIDAwICAgIBAQEBAgICAgICAgICAgICAgICAgICAgICAgICAgICAgIBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAQICAgIAAAAAAAAAAAAAAAAAAAAAAAAAAAICAgICAgMDAgICAgMDAgICAgQDAgICAgMDAgICAgIBAQICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAQEBAQEBAQEBAQEBAQEAAAAAAAAAAAAAAAAAAAAAAgICAgICBAMCAgICAwMCAgICBAMCAgICAwMCAgICAgEBAgICAgICBQUFBQUFBQUFBQUFBQUFBQUFAgICAgICAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAQEBAQEBAQEBAQEBAQAAAAAAAAAAAAAAAAAAAAACAgICAgIEAwICAgIDBAICAgIEAwICAgIDAwICAgICAQECAgICBQQEBgYGBgYGBgYGBgYGBgYGBgQEBQICAgIBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBAQEBAQEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAICAgICAgQDAgICAgMEAgICAgQDAgICAgMDAgICAgICAQICAgIEBgYGBgYGBgYGBgYGBgYGBgYGBgYEAgICAgIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAQEBAQEBAQEBAQEBAQEAAAAAAAAAAAAAAAAAAAAAAgICAgICBAMCAgICBAQCAgICBAMCAgICAwMCAgICAgIBAgICBQQGBgYGBgYGBgYGBgYGBgYGBgYGBgQFAgICAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAQEBAQEBAQEBAgIBAQAAAAAAAAAAAAAAAAAAAAACAgICAgIEAwICAgIEBAICAgIEBAICAgIDBAICAgICAgICAgIFBgYGBgYGBgYGBgYGBgYGBgYGBgYGBgUCAgICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAQEBAQEBAQEBAQICAgEBAAAAAAAAAAAAAAAAAAAAAAICAgICAgQEAgICAgQEAgICAgQEAgICAgMEAgICAgICAgICAgUGBgYGBgYGBgYGBgYGBgYGBgYGBgYGBQICAgIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAQEBAQECAQEBAgICAQEAAAAAAAAAAAAAAAAAAAAAAgICAgICBAQCAgICBAQCAgICBAQCAgICAwQCAgICAgECAgICBQYGBgYGBgYGBgYGBgYGBgYGBgYGBgYFAgICAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgEBAQEBAgIBAQICAgEBAQAAAAAAAAAAAAAAAAAAAAACAgICAgIEBAMCAgIEBgICAgIEBAICAgIDBAICAgICAgICAgIFBgYGBgYGBgYGBgYGBgYGBgYGBgYGBgUCAgICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAgIBAgICAgICAgIBAQECAAAAAAAAAAAAAAAAAAAAAAECAgICAgMEBAICAgQGAgICAgYEAgICAgMEAgICAgIBAQICAgUGBgYGBgYGBgYGBgYGBgYGBgYGBgYGBQICAgEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAQECAgICAgICAQEBAQIAAAAAAAAAAAAAAAAAAAAAAQICAgICAgQEAgICBgYCAgICBgQCAgICBAQCAgICAgEBAgICBQYGBgYGBgYGBgYGBgYGBgYGBgYGBgYFAgICAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgEBAQEBAgICAQICAgICAgAAAAAAAAAAAAAAAAAAAAABAgICAgICBAQDAgIGBgICAgIGBgICAgMEBAICAgICAgECAgIFBgYGBgYGBgYGBgYGBgYGBgYGBgYGBgUCAgICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQECAQECAgEBAgICAgICAAAAAAAAAAAAAAAAAAAAAAECAgICAgIDBAQCBAYGAgICAgYGAgICBAQDAgICAgIBAQICAgUGBgYGBgYGBgYGBgYGBgYGBgYGBgYGBQICAgIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAgIBAQEBAQECAgEBAgIAAAAAAAAAAAAAAAAAAAAAAgICAgICAgIEBgQEBgYCAgICBgYEAgMEBAICAgICAgECAgICBQYGBgYGBgYGBgYGBgYGBgYGBgYGBgYFAgICAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgICAgIBAQEBAQICAQEBAgAAAAAAAAAAAAAAAAAAAAABAgICAgICAgQGBgQGBAICAgIGBgQEBgQDAgICAgICAQECAgIFBgYGBgYGBgYGBgYGBgYGBgYGBgYGBgUCAgIBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBAgIBAQEBAgIBAQECAAAAAAAAAAAAAAAAAAAAAAICAgICAgICAgYGBgYDAgICAgYGBAYGBAICAgICAgIBAgICAgUGBgYGBgYGBgYGBgYGBgYGBgYGBgYGBQICAgEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAQEBAgIBAQECAgIBAgIAAAAAAAAAAAAAAAAAAAAAAgICAgICAgICBAYGBAMCAgICBAYGBgYDAgICAgICAgECAgICBQYGBgYGBgYGBgYGBgYGBgYGBgYGBgYFAgICAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgICAQEBAgIBAgICAgICAgAAAAAAAAAAAAAAAAAAAAACAgICAgICAgICBgYDAwICAgIEBAYGAwMCAgICAgICAQICAgIFBgYGBgYGBgYGBgYGBgYGBgYGBgYGBgUCAgIBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAgICAQEBAgICAgICAQECAAAAAAAAAAAAAAAAAAAAAAICAgICAgICAgIGBAMCAgICAgMEBgQDAgICAgICAgICAgICAgUGBgYGBgYGBgYGBgYGBgYGBgYGBgYGBQICAgIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAgICAQEBAgICAgEBAQIAAAAAAAAAAAAAAAAAAAAAAQICAgICAgICAgQEAwICAgICAwQEBAICAgICAgICAgIBAgICBQYGBgYGBgYGBgYGBgYGBgYGBgYGBgYFAgICAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgIBAQICAQECAgICAQEBAgAAAAAAAAAAAAAAAAAAAAABAgICAgICAgICBAQCAgICAgIDAwQEAgICAgICAgICAgECAgIFBgYGBgYGBgYGBgYGBgYGBgYGBgYGBgUCAgICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAQEBAgICAgICAgIBAQICAAAAAAAAAAAAAAAAAAAAAAECAgICAgICAgIEBAICAgICAgIDBAQCAgICAgICAgIBAQICAgUEBgYGBgYGBgYGBgYGBgYGBgYGBgYEBQICAgIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIBAQICAgICAgICAgICAgIAAAAAAAAAAAAAAAAAAAAAAQICAgICAgICAgQEAgICAgICAgIEBAICAgICAgICAgEBAgICAgQGBgYGBgYGBgYGBgYGBgYGBgYGBgQCAgICAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgICAgICAgICAgICAgICAgAAAAAAAAAAAAAAAAAAAAABAgICAgICAgICBAQCAgICAgICAgQEAgICAgICAgICAQECAgICBQQEBgYGBgYGBgYGBgYGBgYGBgQEBQICAgIBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAgICAgICAgICAgICAgICAAAAAAAAAAAAAAAAAAAAAAECAgICAgICAgIDBAICAgICAgICBAMCAgICAgICAgIBAQICAgICAgUFBQUFBQUFBQUFBQUFBQUFBQICAgICAgEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAgICAgICAgICAgICAgIAAAAAAAAAAAAAAAAAAAAAAQICAgICAgICAgICAgICAgICAgICAgICAgICAgICAQEBAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgICAgICAgICAgICAgICAgAAAAAAAAAAAAAAAAAAAAABAQICAgICAgICAgICAgICAgICAgICAgICAgICAgIBAQEBAgICAgICAgICAgICAgICAgICAgICAgICAgICAgIBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAgICAgICAgICAgICAgICAAAAAAAAAAAAAAAAAAAAAAEBAQICAgICAgICAgICAgICAgICAgICAgICAgICAQEBAQEBAQICAgICAgICAgICAgICAgICAgICAgICAgIBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAgICAgICAgICAgICAgIAAAAAAAAAAAAAAAAAAAAAAQEBAQEBAQEBAgICAQEBAQICAQECAgIBAgEBAQEBAQEBAQEBAQIBAgICAgIBAQIBAgIBAQICAgEBAQEBAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAQEBAQEBAQIBAgICAQEBAQEBAgICAgIBAQEBAQEBAQEBAQEBAQEBAgICAgECAQEBAQECAgICAgIBAQEBAQEBAQEBAQEBAgICAQEBAQECAgICAgIBAQEBAQEBAQEBAQEBAQEBAwMBAQICBQUCAgEBBQUCAgICBQUBAQEBAQEBAQICAgICAgICAgICAgICAgICAgICAgICAgICAgEBAQEBAQICAgICAgICAgICAgICAgICAgICAgICAgICAQEBAQECAgICAgICAgICAgICAgICAgICAgICAgICAgICAQEBAQICAgIDAwECAgIEBQUCAgEEBQICAgIEBQICAgIBAQECAgUEBAICAgICAgICAgICAgICAgICAgICAgICAgIBAQECAgICAgICAgIEAgICAgICAgIEAgICAgICAgICAQEBAgICAgICAgICAgICAgQEBQcCAgICAgICAgQFBQICAQECAgUFBAQEAgICAgYEBQICBQQGAgICAgQEAgICAgIBAQIFBAQCAgICAgICAgICAgICAgICAgICAgICAgICAgEBAgICAgICAgICBAQCAgICAgICAgQEAgICAgICAgIBAQECAgICAgICAgICAgICBwQEBQICAgICAgICAgQFBQIBAQIFBQQEBAYFAgICBgYFAgIFBgYCAgICBgQCAgICAgEBAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAQECAgICAgICBAYGAgICAgICAgICAgYGBAICAgICAgIBAQICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgEBAgICAgUEBgUCAgIGBgUCAgUGBgICAgUGBgQFBQICAQECAgICAgICAgICAgICAgICAgICAgICAgICAgICAgIBAQICAgICBAQGBgICAgICAgICAgICAgYGBAQCAgICAgEBAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAQECAgICBQYGBQICAgYGBQICBQYGAgICBQYGBAQEBQIBAQICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgEBAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAQECAgICAgICAgICAgICAgICAgQFBQcCAgICAgICAgIBAQICAgICBgYFAgICBgYFAgIFBgYCAgIFBgYFAgICAgEBAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAQECAgICAgICAgICAgICAgICAgICAgICAgICAgICAgIBAQICAgICAgICAgICAgICAgICBwQFBQICAgICAgICAgECAgICAgIGBgUCAgIGBgUCAgUGBgICAgUGBgICAgICAQICAgICAgIFBQQCAgICAgICAgICAgICAgICAgICAgIBAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgIBAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgQFBQICAgYGBQICAgYGBQICBQYGAgICBQYGAgICAgICAgICAgICBQUEAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgQFBQICBgYFAgICBgYFAgIFBgYCAgIFBgYCAgICAgICAgICAgICAgICAgICAgICAgICAgUCAgICAgICAgICAgICAgICBAgICAgICAkEBQUFBQQJCAgICAgIBAICAgICAgICAgICAgICAgIFAgICAgICAgICAgICBAQFBwICAgIBAgICAgIGBgICAgIGBgUCAgUGBgICAgUEBgICAgUEBAICAgICAgICAgICAgICAgICAgIBBAICAgICAgICAgICAgICAgQECQgICAgICQkEBAQECQkICAgICAkEBAICAgICAgICAgICAgICAgQBAgICAgICAgICAgIHBAQFAgICAgECAgICAgYGAgICAgYGBQICAgYGAgICAgQGAgIFBAQEAQICAgICAgICAgICAgICAgICAgEEBQICAgICAgICAQEBAgICAgUFBQYGBAQEBAQEBAQEBAQEBgYFBQUCAgICAQECAgICAgICAgIFBAECAgICAgICAgICAgICAgICAgIBAQICAgICBgQCAgICBgYFAgICBgYCAgICBAQCAgICAgEBAgICAgICAgICAgICAgICAgICAQIEAgICAgICAgICAQECAgICAgICBgYEAgIBAgICAgECAgQGBgICAgICAgIBAQICAgICAgICAgQCAQICAgICAgICAgICAgICAgICAgEBAgICAgIEBAICAgIGBgUCAgIEBgICAgIGBAICAgICAQECAgICBQQEAgICBQUEAgICAgIBAQYGAgICAgICAgICAQICAgICAgIGBgICAQECAgICAQECAgQGAgICAgICAgECAgICAgICAgIGBgEBAgICAgIEBQUHAgICAgICAgICAgECAgICAgQGAgICAgYGAgICAgQGAgICAgYGAgICAgICAQICAgUEBAICAgUFBAICAgICAgIBAQYGAgICAgICAgIBAgICAgICAgYGAgIBAQICAgIBAQICAgQCAgICAgICAQICAgICAgICBgYBAQICAgICAgcEBQUCAgICAgICAgICAQICAgICBgYCAgICBgYCAgICBAQCAgICBAQCAgICAgEBAgICAgICAgICAgICAgICBQICAgIBAQYEBQICAgICAQECAgICAgICBgICAgECAgICAgIBAgICAgICAgICAgIBAQICAgICBQQGAQECAgICBQICAgICAgICAgICAgICAgEBAgICAgIEBAICAgIGBgICAgICAgICAgIEBAICAgICAQECAgICAgICAgICAgICAgIFBQICAgIBAQIEBAUCAgEBAQICAgICAgIEAgICAgICAgICAgICAgcCAgICAgICAgEBAgICBQQEAgEBAgICAgUEAgICAgICAgICAgICAgICAQECAgICAgQEAgICAgYEAgICAgIHAgICAgQEAgICAgEBAgICAgICAgICAgICAgICAgIEBgYHAgIBAQEBAgICAgUEBAQEBQUCAgICAgICAgICAgICAgICBQQCAgUFBAQEBAUCAgICAQEBAQICBwYGBAICAgICAgICAgICAgICAgIBAQICAgICBAQCAgICBgQCAgICBQQCAgICBQQCAgICBQQBAgICAgICAgICAgICAgICAQECBgYGAgICAgICAgIFBAQEBAUFAgICAgcCAgICAgICAgICAgIEBQICAgUFBAQEBAUCAgICAgICAgYGBgIBAQICAgICAgICAgICAgICAgECAgICAgIEBQICAgIEBAICAgIEBQICAgIFBQICAgIEBQICAgUFBAICAgICAgICAgICAQEBAgYGBAICAgICAgIBAQEBAQECAgIFBAICAgICAgICAgICAgIHAgICAQEBAQEBAgICAgICAgQGBgIBAQECAgICAgICAgIEBQUHAgICAQQFBQICAgUFAgICAgQEAgICAgcCAgICAgIFAgICAgIBAgIFBQQCAgICAgICAgICAgICAgEBAQIEBAUFAgICAQEBAQECAgICAgQFAgICAgICAgICAgICAgICAgICAgEBAQEBAgICBQUEBAIBAQECAgICAgICAgICAgcEBQUCAgIBAgQFBQICBQICAgICBAQCAgICAgICAgICAgICAgICAgECAgICAgICAgICAgIFBAQFBwICAgIBAQEBAQICAgUEBAQEBQUCAgICBwICAgICAgICAgICAgICAgICAgIFBQQEBAQFAgICAQEBAQECAgICBwUEBAUCAgICAgICAgICAgIBAgICAgICAgICAgIEBQICAgIFBAICAgICAgICAgICAgECAgICAgICAgIFBQUFBAQGBgUHAgICAgICAgIFBAQEBAUFAgICAgICAgICAgICAgICAgICAgICAgICAgIFBQQEBAQFAgICAgICAgIHBQYGBAQFBQUCAgICAgICAgICAgECAgICAgIHAgICAgQEAgICAgQEAgICAgcCAgICAgIBAQICAgICAgIFBAQFAgICAgIGBgQFBwICAgICAgIBAQEBAQECAgICAgICAgQJCQgICAgJCQQCAgICAgICAgEBAQEBAQICAgICAgIHBQQGBgICAgICAgICAgICAgICAgIBAQICAgICBAUCAgICBAUCAgICBAQCAgICBQQCAgICAgEBAgICAgICAgQEBQICAQEBAQECBgQEBQUFAgICAQEBAQECAgICAgICAgICBAkICAgICAgJBAICAgICAgICAgIBAQEBAQICAgUFBQQEBgIBAQEBAQICAgICAgICAgICAgEBAgICAgIFBAICAgIFBQICAgIEBQICAgIEBQICAgIBAQECAgICAgICAgICAgICAgICAQEBAQEBAgICAgUEBAQEBQUCAgICAgICAgICAgICAgICAgICAgICAgICAgICBQUEBAQEBQICAgIBAQEBAQECAgICAgICBAQFBwICAgICAQECAgICAgcCAgICAgUCAgICAgUFAgICAgIHAgICBQUEAQICAgICAgICAgICAgICAgICAgICAgICAgIFBAQEBAUFAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICBQUEBAQEBQICAgICAgICAgICAgICAgIHBAQFAgICAgIBAQICAgICAgICAgICBQICAgICAgUCAgICAgICAgUFBAIBAgUFBAICAgICAgICAgICAgICAgICAgICAgIBAQEBAQICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAQEBAQECAgICAgICAgICAgICAgICAgICAgICAgICAgEBAgICAgUFBAICAgICAgICAgICAgICAgICAgICAgICAQECAgUFBAICAgICAgICAgICAgICAgICAgICAQEBAQECAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgICAQEBAQECAgICAgICAgICAgICAgICAgICAgICAgIBAQEBAgIFBQQCAgICAgICAgICAgICAgICAgICAgICAgIBAQEBAQICAgICAgICAgICAgICAgICAgICAgICAgICAQEBAQECAgICAgICAgICAgICAgICAgICAgICAgICAgICAQEBAQECAgICAgICAgICAgICAgICAgICAgICAgICAQEBAQEBAgICAgICAgICAgICAgICAgICAgICAgICAgIBAQEBAQEBAQEBAQEBAgEBAQECAgEBAQICAQEBAQEBAQEBAQEBAQEBAQEBAQEBAgIBAQEBAQEBAgIBAQEBAQEBAQEBAQEBAQEBAQEBAgECAQEBAgIBAQEBAgEBAQEBAQEBAQEBAQEBAQEBAQECAgIBAQEBAQIBAQECAgEBAQEBAQEBAQ==", 0, 0, 0, 0, 0 },    // 15: ghast/ghast.png
    { "QAAgAA0AAAD/1Sj/+EeLNAFsMQBfAgH//4TReAD8lgCrdQH///8xDgv8shcAAAAAAAAAAAEBAgICAgEBAwMDBAMEBQUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAgYGAgECAQQEBQQFBAQDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQECBgYCAQEEBQQFBAQFAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIGAQYGBgYCAwQEBQUFBQQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAgECBgYCAQMEBQUFBQQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQICAgYCAQIEBQQFBQUFAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIGBgICBgIBAwQFBAQFBAMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQICAgIBAgMDBAQFAwQFAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICBgYCBgYCBgICAgICAgYCBgYCBgYCAgIGBgYGAgYGAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABBgYBBgIBAQIGBgYGAgYBAQECBgEGBgEBAgYGBwIBAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABwIGAQIBCAEBAgYGAgICAQEIAQIBBgIHCAcBCAgHAQgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAkHAgcCCAgHCAoLAgELCggHCAgCBwIHCQcICAMHAwcIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADCQcHCAkICQcJBwcJCAcJCQgJCAcHCQMDBwMEAwMDBwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwMDCQMDBwMJAwQDAwkEAwMHAwMJAwMDAwQFBAMEBQMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAUDBAMDBAUEAwQEAwQDBAQEBQQDAwQDBAUEBQQFBAUEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAFBAUFBAUFBAUEBQQFBAUFBAUFBAUFBAQFBQUEBQUFBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGBgMEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABgIEBQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGAgECBgECAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAQIBAQwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwBAQgBDAgMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIAQgICAgICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAcIBwgIBwgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAcJBwMJBwkHAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAJAwkDAwkDCQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwQDBAMDBAMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA==", 0, 0, 0, 0, 0 },    // 16: blaze/blaze.png
    { "QABAAEAAAAAQAAAzAAApAAAcAAAxDwAgAAAxAADSUQ3LPQfRTwzUVQ7VVw/bbRreeiLQSgrccR3aaRjVWRDtt0v663Looj3ffCPggCbNQgjXXRLkjzDTUw3ZZBUgDADmmTfKOwbORgnTUg7TVRDeeSLiiCvRUAzLPwfWWxHRTQzffiXPSgrddR/cbxzMQQjTVQ7ggSfffSTZZRbYYxXZZhbjji/WXBHTVA7ihyvXXxPhhyzaZxfbbRvmmDbqqkPdcx7bbBoAAAAAAAAAAAEEAQEDAQICAwMEAwMDAwQAAAAAAAAAAAAAAAAAAAAAAgUCAwEDAgUFAwMDAQIDBAAAAAAAAAAAAAAAAAAAAAAEAwMEAQQBAwIBAQQDBAEBAAAAAAAAAAAAAAAAAAAAAAQCAgQBAgUFAgIDAQIDAgMAAAAAAAAAAAAAAAAAAAAAAgMCAwQEAQEDBAEBAQEDAgAAAAAAAAAAAAAAAAAAAAAEAwIBBAICAgIDAQEBAgUCAAAAAAAAAAAAAAAAAAAAAAUCAgIDAQQCAwMDBAEBAQMAAAAAAAAAAAAAAAAAAAAAAgQBBAEDAgMBAQIDAQMFBQAAAAAAAAAAAAAAAAAAAAACBQIDAQMCBQUDAwMBAgMEAAAAAAAAAAAAAAAAAAAAAAMBAwIDAQEBAQMCAgMBAwIAAAAAAAAAAAAAAAAAAAAABAICBAECBQUCAgMBAgMCAwAAAAAAAAAAAAAAAAAAAAABAwIFAgMEAQMCAwICAQEBAAAAAAAAAAAAAAAAAAAAAAQDAgEEAgICAgMBAQECBQIAAAAAAAAAAAAAAAAAAAAABAIDAgIBBAECBQICAQQEAQAAAAAAAAAAAAAAAAAAAAACBAEEAQMCAwEBAgMBAwUFAAAAAAAAAAAAAAAAAAAAAAMDAwIBAwEEAQIDAQQBBAEAAAAAAAAAAAEDAgIDAQMCAwEDAgMBAQEBAwICAwEDAgMBAwIDAQEBAQEBAwICAwEDAwMDAwIDAQEBAQMCAgMBAwMDAwMCAwEAAAAAAAAAAAQDAwQBBAEDAgEBBAMEAQEAAAAAAAAAAAAAAAAAAAAABAICBAECBQUCAgMBAgMCAwAAAAAAAAAAAAAAAAAAAAACAwIDBAQBAQMEAQEBAQMCAAAAAAAAAAAAAAAAAAAAAAQDAgEEAgICAgMBAQECBQIAAAAAAAAAAAAAAAAAAAAABQICAgMBBAIDAwMEAQEBAwAAAAAAAAAAAAAAAAAAAAACBAEEAQMCAwEBAgMBAwUFAAAAAAAAAAAAAAAAAAAAAAIFAgMBAwIFBQMDAwECAwQAAAAAAAAAAAAAAAAAAAAAAwEDAgMBAQEBAwICAwEDAgAAAAAAAAAAAAAAAAAAAAAEAgIEAQIFBQICAwECAwIDAAAAAAAAAAAAAAAAAAAAAAEDAgUCAwQBAwIDAgIBAQEAAAAAAAAAAAAAAAAAAAAABAMCAQQCAgICAwEBAQIFAgAAAAAAAAAAAAAAAAAAAAAEAgMCAgEEAQIFAgIBBAQBAAAAAAAAAAAAAAAAAAAAAAIEAQQBAwIDAQECAwEDBQUAAAAAAAAAAAAAAAAAAAAAAwMDAgEDAQQBAgMBBAEEAQAAAAAAAAAAAAAAAAAAAAADAQMCAwEBAQEDAgIDAQMCAAAAAAAAAAAAAAAAAAAAAAMDAwMDAgMBAQEBAwICAwEAAAAAAAAAAAMCAwICAQEBAQMCBQIDBAEDAgMCAgEBAQEDAgUCAwQBAQEEAgIFAgEEAgMCAgUCAQEBBAICBQIBBAIDAgIFAgEAAAAAAAAAAAEEAQEDAQICAwMEAwMDAwQAAAAAAAAAAAAAAAAAAAAABAMCAQQCAgICAwEBAQIFAgAAAAAAAAAAAAAAAAAAAAAEAwMEAQQBAwIBAQQDBAEBAAAAAAAAAAAAAAAAAAAAAAIEAQQBAwIDAQECAwEDBQUAAAAAAAAAAAAAAAAAAAAAAgMCAwQEAQEDBAEBAQEDAgAAAAAAAAAAAAAAAAAAAAADAQMCAwEBAQEDAgIDAQMCAAAAAAAAAAAAAAAAAAAAAAUCAgIDAQQCAwMDBAEBAQMAAAAAAAAAAAAAAAAAAAAAAQMCBQIDBAEDAgMCAgEBAQAAAAAAAAAAAAAAAAAAAAACBQIDAQMCBQUDAwMBAgMEAAAAAAAAAAAAAAAAAAAAAAQCAwICAQQBAgUCAgEEBAEAAAAAAAAAAAAAAAAAAAAABAICBAECBQUCAgMBAgMCAwAAAAAAAAAAAAAAAAAAAAADAwMCAQMBBAECAwEEAQQBAAAAAAAAAAAAAAAAAAAAAAQDAgEEAgICAgMBAQECBQIAAAAAAAAAAAAAAAAAAAAAAwMDAwMCAwEBAQEDAgIDAQAAAAAAAAAAAAAAAAAAAAACBAEEAQMCAwEBAgMBAwUFAAAAAAAAAAAAAAAAAAAAAAQCAwICBQIBAQEEAgIFAgEAAAAAAAAAAAcDAQYGBgYGAQkJAQEJCQEHAwEGBgYGBgcDAQYGBgYGAQQDAgMCAgMBAwICBQMBBAEEAwIDAgIDAQMCAgUDAQQAAAAAAAAAAAMBAwIDAQEBAQMCAgMBAwIAAAAAAAAAAAAAAAAAAAAAAgQBBAEDAgMBAQIDAQMFBQAAAAAAAAAAAAAAAAAAAAABAwIFAgMEAQMCAwICAQEBAAAAAAAAAAAAAAAAAAAAAAMBAwIDAQEBAQMCAgMBAwIAAAAAAAAAAAAAAAAAAAAABAIDAgIBBAECBQICAQQEAQAAAAAAAAAAAAAAAAAAAAABAwIFAgMEAQMCAwICAQEBAAAAAAAAAAAAAAAAAAAAAAMDAwIBAwEEAQIDAQQBBAEAAAAAAAAAAAAAAAAAAAAABAIDAgIBBAECBQICAQQEAQAAAAAAAAAAAAAAAAAAAAADAwMDAwIDAQEBAQMCAgMBAAAAAAAAAAAAAAAAAAAAAAMDAwIBAwEEAQIDAQQBBAEAAAAAAAAAAAAAAAAAAAAABAIDAgIFAgEBAQQCAgUCAQAAAAAAAAAAAAAAAAAAAAADAwMDAwIDAQEBAQMCAgMBAAAAAAAAAAAAAAAAAAAAAAEDAgIFAwEEAQQDAgMCAgMAAAAAAAAAAAAAAAAAAAAABAIDAgIFAgEBAQQCAgUCAQAAAAAAAAAAAAAAAAAAAAABAQMCAgEDAgQEAQMCAgMDAAAAAAAAAAAAAAAAAAAAAAEDAgIFAwEEAQQDAgMCAgMAAAAAAAAAAAcFAQUFBwEBARMUHQEUEwYHBQEFBQcBAQcFAQUFBwEBBAQBAwICAwMBAQMCAgEDAgQEAQMCAgMDAQEDAgIBAwIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABUeFgsfIAgMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAXDQ4hIiMkDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAJSYPJygQKQgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACoYGSssDy0KAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAIDAoKLi8aMDEyCjMVFzQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAARGzUbNhAaNzgZOQ4IEToOAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAHBIRHDs8PT4YPxU3Dw0WPwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADgSEgsWExMvGCgNCB8ICAsAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", 0, 0, 0, 0, 0 },    // 17: slime/magmacube.png
    { "QAAgAAwAAAAbGxsVFRUpKSk0NDQfHx88QUFLTU1RU1MODg4cHBwiIiIAAAAAAAAAAAEBAgEDAwEBAQICAgICAgIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAwMEBAMDAQEAAAAAAAACAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwQEAwQEBAMBAAAAAAAAAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAUEBQMEAQAAAAAAAAIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEAwUEBQQEAwEAAAAAAAACAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEAwEEAwQBAAAAAAAAAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMEBAUEAwQDAQAAAAAAAAEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEAwUEBAQDAwEBAgICAgEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAUFBQUFBQMDBAQFBAQDBQQDBAMDAwUFBQMDBAQEBAMDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAFBQMDBAYHCAgGBAUEBAQGBwgIBwYGAwMDAwMEBAMDAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABQUFAQEBBQUDBAMEAwMEAwUFBQEBBQUFBQMDAwMDAwUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEEBAYHCAcGBAMEBAQGBgcICAcGBAQDBQUFBQUFBQUFAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQIBAgMDBAQAAAQEAAAEBAMDAgICAgEBBQUFBQUFAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgEBBAcFCAgHBwQDBAQDBggHBQcEAQECAgIBAQEBAgIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIJAgEEAgUDAwUAAAAABQMDBQIEAQIJAgICAgICAgICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAJAgYGBggICAYEAwMEBggICAgIAwICAgkJCQkJCQkJCQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAQIBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEDAwEBAQMEAAAAAAAAAQIBAgAAAAAAAAAAAAAAAAAAAAAAAAAAAQIBAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEAAABAQAABAAAAAAAAAIBAgEAAAAAAAAAAAAAAAAAAAAAAAAFAQUBBQEFAQAAAAAAAAAAAAAAAAAAAAAAAAAAAwAABAMAAAMAAAAABQEFAQUBBQEAAAAAAAAAAAAAAAAAAAAAAwEEAQMBBAEAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAwMBBAMBAAAAAAMBBAEDAQQBAAAAAAAAAAAAAAAAAAAAAAQFBAUEBQQFAAAAAAAAAAACAgEBAwQAAAAABAUBAQICAQUCBQMCBQEEBQQFBAUEBQAAAAAAAAAAAAAAAAAAAAAEBQMFBAUDBQAAAAAAAAAAAAAAAAMCBAAABAIDAAAAAAAAAAMFAAAABAUDBQQFAwUAAAAAAAAAAAAAAAAAAAAAAgUHBgIFAQEAAAAAAAAAAAICAQMDAwUHBAUDAwMBAgIBBQEEAwEFAQQEAwUDBQMFAAAAAAAAAAAAAAAAAAAAAAQDBgQEAwICAAAAAAAAAAAAAAAAAwUEAwMEBQMAAAAAAAAABgQAAAADBAUCBQIFAgAAAAAAAAAAAAAAAAAAAAABBQEFAQUBBQAAAAAAAAAAAgIBAQUDAQcEAQMFAQECAgEFAgQGAgUBAQUBBQEFAQUAAAAAAAAAAAAAAAAAAAAAAQMBAwEDAQMAAAAAAAAAAAAAAAAABQAEBAAFAAAAAAAAAAADBAAAAAUEBQQFBAUEAAAAAAAAAAAAAAAAAAAAAAUDBQMFAwUDAAAAAAAAAAAAAAAAAAIEAAAEAgAAAAAAAAAAAwMAAAADBAMEAwQDBAAAAAAAAAAAAAAAAAAAAAAFBQUFBQUFBQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEFAAAAAwQDBAMEAwQAAAAAAAAAAAAAAAAAAAAAAQIBAgECAQIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAQAAAAECAQIBAgECAAAAAAAAAAAAAAAAAAAAAAMBAwEDAQMBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQIAAAAEAwQDBAMEAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABgYGBwcDAgoLAgMHBwYGBgYHBAUDBAcGAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMFAQEDBgMCAgMGAwEBBQMFAwMEBAMDBQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA==", 0, 0, 0, 0, 0 },    // 18: skeleton/wither_skeleton.png
    { "QAAgAAMAAAAWFhb///8AAAAAAAAAAAEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAAEAAAEAAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQABAAEBAAEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEAAQEAAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEAAQABAAAAAAAAAAAAAAABAQEAAQEAAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAAEAAQABAAAAAAAAAAAAAQABAQABAAEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAAEAAQAAAAAAAAAAAAEAAQAAAQABAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEAAQABAQEBAAAAAAAAAAABAQEBAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEAAQABAAEBAQEBAQEBAAEAAAAAAQABAQEBAQEBAQEBAAEBAAEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAQEAAQEBAQABAAAAAQABAQAAAQEAAQAAAAEAAQEBAAEAAAEAAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAQABAAEBAQABAQEBAQEBAAEBAQEAAQEBAQEBAQABAQABAQEBAAEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEAAQEBAQEAAQAAAAEBAAABAQEBAAABAQAAAAEAAQABAQAAAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAQEAAQEBAAEBAQEBAQICAgEBAgICAQEBAQEBAAEAAQABAQABAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAQEBAQEBAQEAAAAAAQEBAAABAQAAAQEBAAAAAAEBAAEBAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBAQEBAQAAAQEBAQEBAAAAAAAAAAABAQEBAQEAAAABAAEBAAEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAQEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAEBAQEBAQEAAAEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAQEBAQEBAQEBAQEBAQAAAAABAQEBAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEAAAEBAQAAAQEAAQEBAAEAAAAAAAEBAQEBAQEAAAAAAAAAAAAAAAAAAAAAAAABAQEBAAAAAAAAAAAAAAAAAAABAQEAAQEBAQEBAAEBAQABAAAAAAEBAAEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAQAAAQAAAAAAAAAAAAAAAAAAAQEBAQEBAAAAAQEAAQEAAQAAAAABAQEBAQABAAAAAAAAAAAAAAAAAAAAAAAAAAEAAAEAAAAAAAAAAAAAAQEBAQEBAAAAAAABAQEBAQEAAAAAAAEBAQEAAAEBAQEAAAAAAAAAAAAAAAAAAAAAAAABAQEBAAAAAAAAAAAAAAEBAQEBAAEBAAEBAQEBAQEBAQEAAQEAAQEBAQABAQABAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQAAAQABAQABAAEAAAEBAQABAAEBAAEBAAEBAAEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEAAQAAAQEAAQABAQABAQEAAQABAQAAAQABAQEBAAAAAQAAAAAAAAAAAAAAAAAAAAAAAAAAAQAAAQAAAAABAAEAAAEBAQEBAAEAAQEAAAEBAAEAAQEBAQEBAQEAAQABAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQAAAAAAAAEBAQEBAQABAAEBAAEBAQEBAQABAQABAAEBAAEBAAEAAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEAAAAAAAABAAAAAQEBAAEBAQABAQAAAAEAAQEBAAEBAQAAAQABAAABAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAAAAAAAAAQEBAAEBAQEBAQABAQEAAQEBAQABAQEBAQEAAQEAAQAAAQAAAAAAAAEAAAAAAAAAAAEAAAAAAAABAQAAAAAAAAEBAQABAQABAQABAAEBAAEBAQABAAEBAAEBAAABAAAAAAEAAAAAAAABAQAAAQEAAAEBAAAAAAAAAQABAAAAAAEAAQAAAQEAAQEAAQABAQAAAQEAAQABAQABAAAAAAAAAAAAAQAAAQEBAAABAQAAAQEAAAEBAQAAAQAAAAEBAQEAAAEBAAEBAQABAQEBAAEAAQEAAQEBAQABAQAAAAAAAAAAAAABAQAAAAAAAAAAAAAAAAAAAAABAQAAAAAAAAAAAAABAQEBAQEBAAEBAQABAQEBAAEBAQABAQEAAAAAAAAAAA==", 0, 0, 0, 0, 0 },    // 19: enderman/enderman.png
    { "QABAAEAAAACXaZeHXoeXZ5eHX4duTG53VHeXapeOYI7m8K2OY47h6KiHXIeXZpd3VXeecZ5/WX9uS25/Wn+PZY9wT3DHw413UnePZo+ecJ6HYId/WH+HW4eXa5e6tnnT1Zqecp6OYY5/V3+ebp5/W39uT26sqGuPZI93UHePZ49wUHCec56JX4l/Vn+zr3GXZZdwTnCBWYGPY4+BWoGOZI6MYIxwTHBuSm6jdKP///93V3d/XH+JYImMYYyMXoyebZ6jcqMAAAAAAAAAAAAAAAAAAAAAEigoEBITEyMhExMjECYTOQgICAgAAAAAAAAAAAgICAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABMWBgIEDhYCBAYWAgIOBhAIAAAAAAAAAAAAAAAAAAAIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAoDgIDAwIEAwMCGwcBDA4hCAAAAAAAAAAAAAAAAAAACAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEgQDBw0NAQEHAw0HBwcCKQgAAAAAAAAAAAAAAAAAAAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACECAQEBAQEHAQEcAwMDGRQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAmDgQDAwcBAQMDAQEBAg4SAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAFwYCBxwHLgEBDQEDAwQGGgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABICDQMDDQMDDQMDAQMBAi8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAASBC4BBwcHDQMHAQMDAwIUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEwYZAQEDAQMDAQEDBwwGEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADEWDAEBAQcHAQEBAwMEBiEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAASAgEBAy4DBwcHAQEDAQIUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEAQcAwccBwEDAwEBAQEEFAgAAAAAAAAAAAAAAAAAAAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABcGGwcNAgIHDQIEDQEZFhAIAAAAAAAAAAAAAAAAAAAIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAATJxYCDAYnAgQODgIZDgYSCAAAAAAAAAAAAAAAAAAACAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADhIhFBQaEBQUIRIvKRoaFAgICAgAAAAAAAAAAAgICAgAAAAAAAAAAAAAAAAAAAAAEhcPExIxDxcSFxgXEhMPGSMTDyYSFxgXEBMiKBIXDxkQEw8XEBMfJhIoGCYSExgZIxMYFxIoIhcSFw8TIxcfGRcGAg4EBgQOAgYEBgInAhQmBgwGDCcCBhsGAgYCBgIpFwYZFgQGDA4MBgIGAhYMKRMGBA4CBgQGAgYCBgQOBBQiBBYMAwwWAgECBgwHBAYQGAIGAgMCBgwBBAYCAwIGEB8EBgQNAg4CBwIWAgEZBhAPDAYEAQIOAgcCBgQBAgYQEw4CDQMDDQENAQ0BAQMEFBcGAgMDBw0BAQEBDQEBBBQmDgwBAwEDAwcBAQEBAQwUFwYbAQEBARwcAQMDAwcEFBAMBwMBDQEBBwMBAwMCBiEjDAMBBwcDAwEHDQEuAgYaEgIBHAMHBwEBBwENBwQWGhIZAw0BAwEBDQEDDQcEBiETBgQBDQEBAQEDHA0HBgIKExYEAQ0BAwEHBwEDHAYCCDEGAgMDAwMNBwEDAQ0OBCAoDgQNBxwDDQEBAQMBDgQgGAQGAQEBBxwDHAMDBwIOGhgMFgcDAQMBBw0HAwEMFhoiGw4BBwEBAQEDARwDBA4QDwQGAQENAwEBAwcHAQQGGhMGBAoICgoKCAoKCgEHBBQTFgQKIAoKCggKIAoHAQQUFwYCCgogMwgKMwoKAwECKSYOBAoKIAogCgogCgMNAhQjDAEIAAAAAAAAAAAPAgYaEhkBCAAAAAAAAAAAIgIGGjoCAwoAAAAAAAAAACoEFhISDAEKAAAAAAAAAAAfBAYaKwYMCgAAAAAAAAAADwYbICsGBAoAAAAAAAAAAA8OBAorDgQKAAAAAAAAAAAiDgwKKwYMIAAAAAAAAAAAHwYCCCIMDgoAAAAAAAAAAB8bBhoPBA4gAAAAAAAAAAAfBAYQDwIWCgAAAAAAAAAAGAQOEBgbBiAAAAAAAAAAACIbBhA7BjAKAAAAAAAAAAAYPDIUKwYwIAAAAAAAAAAADz0yKSsGMgoAAAAAAAAAAB80MDUrFjAKAAAAAAAAAAAYNDApAAAAAAAAAAAAAAAAAAAAAAAAAAAICAgICAgICAAAAAARBRERBQURBQURBQURBQUFAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABQQCAgICBBsCAhkCAgwCNgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAUEBRsRBQUFBQUFNhEFAhEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAFBAUCBQwbDAwMDAwCBQwFAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIAAAAAAAAAAAAAAAAAAAIBRsFDAUEBQUFBQUFAgUCJAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAAAAAAAAAAAAAAAAAAACAUCBQQRAgUEAgwMBQQkAgUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgAAAAAAAAAAAAAAAAAAAgFDAUEBQQFBAUFAhEbBQwFAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIAAAAAAAAAAAAAAAAAAAIBQIFAiQEEQwCBQQRDBEEBQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAAAAAAAAAAAAAAAAAAACAUCBQIRAhECAgUCJAIFBAUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgAAAAAAAAAAAAAAAAAAAgFBAUMJAIREQURDBECBQIRAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIAAAAAAAAAAAAAAAAAAAIEQQFAgUEAgwCAgQRAgUEBQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAAAAAAAAAAAAAAAAAAACCQCBQQRBQUFJAUFJAQRAgUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAFGQUCGwIEBAIbDAIEBQIFAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABQQFEQUFEQUFESQFEQUCBQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAUEBAIMBAIMBAICAgIMBAUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAgICAgICAAAAAAFBQUFBREFJAURBREFJAUkAAAAAAAAAAAAAAAAAAAAAAAAAAAfKg8YGBgPGAAAAAAAAAAAHw8qDyoiIioAAAAAAAAAAA8fDxgiDyIPAAAAAAAAAAAfIhgYDw8YGAAAAAAAAAAADwEDAQcDAwoAAAAAAAAAAA8DBwcBAwMKAAAAAAAAAAAqBwcDAQEBCgAAAAAAAAAADxwDDQEDAwoAAAAAAAAAACoHAQEBBw0IAAAAAAAAAAAYDQMNDQcDCgAAAAAAAAAADwMBAwMDAQoAAAAAAAAAACoBHAcDBwMKAAAAAAAAAAAPHAcBAwEBCgAAAAAAAAAAHwMBDQMNHAoAAAAAAAAAAA8uDQcBAQEIAAAAAAAAAAA+DQEHAwMHCgAAAAAjFw8fDw0BARwBAQE/EyMMIRMfDw8DAQMHAwENNxcSGSMTGCIfAQcHAwMHBzcmEBkSEw8YGAENDQcBDQE3FxIZEw4EHAIGBAEMBgINBAYCICgOAgEMBgwBAgYCAQIGBAoXBgwBAicMAwQnAgMCDgIgKAYCDRsGGwEEBgQBAgYEChICFgIGDAYMFgIGGQ4EDhAjAgYCFgIWGRYEBgwGBAYQEAwOAgYZDgQWAgYbFgQGGiMCBgQnAg4CJwQOAicZJxAXChoUEAoQFCwKEhQQCiw1JiAaLyEKGhQhCiEUGgosKRMKIS8QChApEAosFBoIEBQXCiEULAoQLxoKLBQQCiwUAAAAAAAACwsJCQsLFRUlJRUVAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAsJCQkJCxUVJSUVFQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAJCQkJCQkVFSUlFRUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACQkJCQkJFRUlJRUVAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAkJCQkJCRUVJSUVFQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAJCQkJCQkVFSUlFRUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACwsJCQkJCQkJCQkJCQkJCQsLCwsLCwsLAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAsJCQkJCQkJCQkJCQkJCQkJCwsLCwsLCwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAdHR0dHR0dHR0dHR0dHR0dHR0tLS0tLS0AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACwsLCwsLOAAJCQA4CwsLCwsLHh4eHh4eAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAsLCwsLCxUVCQkVFQsLCwsLCx4eHh4eHgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAALCwsLCwsJCQkJCQkLCwsLCwseHh4eHh4AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", 0, 0, 0, 0, 0 },    // 20: shulker/shulker.png
    { "AAEAAScAAABHR0dLS0sXFxcWFhYcHBwaGhpNTU0YGBgbGxtdXV17e3sJCQkICAhwcHB2dnZXV1diYmIPDw8QEBAREREgICAiIiIjIyMODg7MAPrgefqWALwDAwMMDAwNDQ1paWl0dHSKiop9fX2FhYULCwsKCgohISEAAAAAAAABAQIBAAAAAAAAAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQAAAAAAAABAQIBAAAAAAAAAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAAAAAAMEBAQAAAAAAAAAAAAAAAAAAAAAAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQICAgAAAAAAAAMDBAUFBQQFBQUGBQMDBAMDAwQDAwMEAwMDBAUFBQQDAAAAAAAAAQICAgAAAAAAAAMDBAUFBQQDAwMEAwUFBgMDAwQFBQUEAwMDBAMDAwYFBQUEAwMFBgUFBQQDAwMEAwAAAAADAwQDAAAAAAAAAAAAAAAAAAAAAAMDBAUFAwQDAwMGAwMFBgMDAwQDAwMEAwUFBgUDAwQFBQMEAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDBAMDAwQFBQUEAwMDBAUFBQQDAwUEAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEHBwcAAAAAAAAICAYFBQUGBQUFBgUFBQQICAgGBQUFBgUFBQYFBQUECAAAAAAAAAEHBwcAAAAAAAAICAYFBQUGBQUFBgUFBQYFBQUGBQUFBAgICAYFBQUGBQUFBgUFBQYFBQUGBQUFBAgAAAAACAgECAAAAAAAAAAAAAAAAAAAAAAICAYFBQUGBQUFBgUFBQYFCAgECAUFBgUFBQYFBQUGBQUFBAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAYFBQUGBQUFBggIBQYFBQUGBQUFBAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAQEBAAAAAAAABAQJBgYGCQYGBgkGBgYDBAQECQYGBgkGBgYJBgYGAwQAAAAAAAACAQEBAAAAAAAABAYJBgYGCQYGBgkGBgYJBgYGCQYGBgMEBAQJBgYGCQYGBgkGBgYJBgYGCQYGBgMEAAAAAAQEAwQAAAAAAAAAAAAAAAAAAAAABAQJBgYGCQYGBgkGBgYJBgYEAwYGBgkGBgYJBgYGCQYGBgMEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAYJBgYGCQYGBgMEBAYJBgYGCQYGBgMEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACgoBAgAAAAAAAAQFBQUGBQUFBgUFBQYFAwMEBQUFBgUFBQYFBQUGBQMDAAAAAAAACgoBAgAAAAAAAAQFBQUGBQUFBgUFBQYFBQUGBQUFBgUDAwQDBQUGBQUFBgUFBQYFBQUGBQUFBgUDAwQDAwMEAwMDBAMDAwAAAAAAAAAAAAAAAAQFBQUGBQUFBgUFBQYFBQUGAwMFBgUFBQYFBQUGBQUFBgUFAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQFBQUGBQUFBgUDAwQDBQUGBQUFBgUFAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAsLAQcAAAAAAAAEBQUFBgUFBQYFBQUGBQgIBAUFBQYFBQUGBQUFBgUICAAAAAAAAAsLAQcAAAAAAAAEBQUFBgUFBQYFBQgEBQUFBgUFBQYFCAgEBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQgECAgIBAgIDA0ICAgAAAAAAAAAAAAAAAAEBQUFBgUFBQYFBQUGBQUFBAgIBQYFBQUGBQUFBgUFBQYFBQgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBQUFBgUFBQYFBQgECAUFBgUFBQYFBQgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAQEBAg4ODg8BAQECAQEBAwYGBgkGBgYJBgYGCQYEBAMGBgYJBgYGCQYGBgkGBAQCAQEBAg4ODg8BAQECAQEBAwYGBgkGBgYJBgQEAwQGBgkGBgYJBgQEAwYGBgkGBgYJBgYGCQYGBgkGBgYJBgYEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwYGBgkGBgYJBgYGCQYGBgMEBAYJBgYGCQYGBgkGBgYJBgQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwQGBgkGBgYJBgYEAwQGBgkGBgYJBgQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgoQCgoCEAoCChAKCgIBAgMFBgUFBQYFBQUGBQUFBgMDAwYFBQUGBQUFBgUFBQQDAgoQCgoCEAoCChAKCgIBAgMFBgUFBQYFBQUEAwMDBgUFBQYFBQUEAwMFBgUFBQYFBQUGBQUFBgUFBQYFBQUGAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDBgUFBQYFBQUGBQUFBgUDAwQDBQUGBQUFBgUFBQYFBQUEAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDBgUFBQYFBQUGAwMDBgUFBQYFBQUEAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAcHARERBxARBxEQBwcHAQcICAYFBQUGBQUFBgUFBQQICAgGBQUFBgUFBQYFBQUECAcHARERBxARBxEQBwcHAQcIBQYFBQUGBQUFBAgICAYFBQUGBQUFBAgIBQYFBQUGBQUFBgUFBQYFBQUGBQUFBggAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAYFBQUGBQUFBgUFBQYFCAgECAUFBgUFBQYFBQUGBQUFBAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIBQYFBQUGBQUFBggIBQYFBQUGBQUFBAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQIBEAEKEAEQAgEBAQIBBAQJBgYGCQYGBgkGBgYDBAQECQYGBgkGBgYJBgYGAwQBAQIBEAEKEAEQAgEBAQIBBAYJBgYGCQYGBgMEBAQJBgYGCQYGBgMEBAYJBgYGCQYGBgkGBgYJBgYGCQYGBgMEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQJBgYGCQYGBgkGBgYJBgQEAwQGBgkGBgYJBgYGCQYGBgkEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQJBgYGCQYGBgkEBAYJBgYGCQYGBgkEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQDBQUGBQUFBgUFBQYFAwMEBQUFBgUFBQYFBQUGBQMDAAAAAAAAAAAAAAAAAAAAAAQFBQUGBQUFBgUDAwQDBQUGBQUFBgUFAwQFBQUGBQUFBgUFBQYFBQUGBQUFBgUDAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQDBQUGBQUFBgUFBQYFBQUEAwMFBgUFBQYFBQUGBQUFBgUFAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQDAwMGAwMFBgUDAwQDAwMEBQUFBgUDAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBQUFBgUFBQYFBQUGBQgIBAUFBQYFBQUGBQUFBgUICAAAAAAAAAAAAAAAAAAAAAAECAUFBgUFBQYFCAgECAUFBgUFBQYFBQgECAUFBgUFBQYFBQUGBQUFBgUFBQYFCAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAECAUFBgUFBQYFBQUGBQUFBAgIBQYFBQUGBQUFBgUFBQYFBQgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAECAgIBAgICAQICAgECAgIBAgICAQICAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwYGBgkGBgYJBgYGCQYEBAMGBgYJBgYGCQYGBgkGBgQAAAAAAAAAAAAAAAAAAAAAAwQGBgkGBgYJBgQEAwQGBgkGBgYJBgYEAwQGBgkGBgYJBgYGCQYGBgkGBgYJBgQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwQGBgkGBgYJBgYGCQYGBgMEBAQJBgYGCQYGBgkGBgYJBgYEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMFBgUFBQYFBQUGBQUFBAMDBQYFBQUGBQUFBgUFBQYDAAAAAAAAAAAAAAAAAAAAAAMDBgUFBQYFBQUEAwMDBgUFBQYFBQUGAwMDBgUFBQYFBQUGBQUFBgUFBQYFBQUEAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDBgUFBQYFBQUGBQUFBgUFAwQDBQUGBQUFBgUFBQYFBQUEAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDBgUFAwQDAwUEAwMDBAUFAwQFBQUEAwMDBAMFBQYFBQMEAwMDBgUDAwYFBQMEAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAQICAUGBQUFBggICAQICAgGBQUFBgUICAQIBQUECAAAAAAAAAAAAAAAAAAAAAAICAYFBQUGBQUFBAgICAYFBQUGBQUFBggICAYFBQUGBQUFBgUFBQYFBQUGBQUFBAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAYFBQUGBQUFBgUFBQYFBQgEBQUFBgUFBQYFBQUGBQUFBAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIBQYFBQUGBQUFBggIBQYFBQUGBQUFBggICAYFBQUGBQUFBAgIBQYFBQUGBQUFBAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQAAAAAAAAAAAAAAAAAAAAABAQJBgYGCQYGBgMEBAQJBgYGCQYGBgkEBAQJBgYGCQYGBgkGBgYJBgYGCQYGBgMEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAYJBgYSEwYGBgkSEgYJBgYEAwYGBgkSEgYJBgYSEwYGBgMEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAYJBgYGCQYGBgkEBAYJBgYGCQYGBgkEBAQJBgYGCQYGBgMEBAYJBgYGCQYGBgMEAAAAAAAAAAAAAAAABAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDBQUGBQUFBgUDAwQDBQUGBQUFBgUFAwQDBQUGBQUFBgUFBQYFBQUGBQUFBgUDAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQFBQUGExMFBgUFExIFBQUGAwMDBgUFExIFBQUGExMFBgUDAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQDBQUGBQUFBgUFAwQFBQUGBQUFBgUDAwQFBQUGBQUFBgUDAwQFBQUGBQUFBgUDAwAAAAAAAAAAAAAAAAQICAUGCAgIBgUICAQICAgECAgIBggIBQYFBQUECAgIBAgICAYFBQUGBQUFBAgICAQICAUGBQUIBAgFBQQICAgECAUFBgUFBQYFCAgECAUFBgUFBQYFBQgECAUFBgUFBQYFBQUGBQUFBgUFBQYFBQgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBQUFBhQUBQYFBRQSBQUFBggICAYFBRQSBQUFBhQUBQYFCAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAECAUFBgUFBQYFBQgEBQUFBgUFBQYFCAgEBQUFBgUFBQYFBQgEBQUFBgUFBQYFCAgAAAAAAAAAAAAAAAADBAYGCQYGBgkGBgYJBgQEAwQGBgkGBgYJBgYGCQYEBAMEBgYJBgYGCQYGBgkGBAQDBAYGCQYGBgkGBgYJBgYEAwQGBgkGBgYJBgYEAwYGBgkGBgYJBgYEAwYGBgkGBgYJBgYGCQYGBgkGBgYJBgYEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwYGBgkSEgYJBgYSEwYGBgMEBAQJBgYSEwYGBgkSEgYJBgYEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwQGBgkGBgYJBgQEAwYGBgkGBgYJBgQEAwYGBgkGBgYJBgYEAwQGBgkGBgYJBgQEAAAAAAAAAAAAAAAAAwMGBQUFBgUFBQYFBQUEAwMFBgUFBQYFBQUGBQUFBAMDBQYFBQUGBQUFBgUFBQQDAwMGBQUFBgUFBQYFBQUGAwMDBgUFBQYFBQUGBQUFBgUFBQYFBQUGAwMFBgUFBQYFBQUGBQUFBgUFBQYFBQUGAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMFBgUFExIFBQUGExMFBgUDAwQDBQUGExMFBgUFExIFBQUGAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDBgUFBQYFBQUEAwMDBgUFBQYFBQUEAwMDBgUFBQYFBQUEAwMDBgUFBQYFBQUGAwAAAAAAAAAAAAAAAAgFBgUFBQYFBQUGBQUFBAgIBQYFBQUGBQUFBgUFBQQICAUGBQUFBgUFBQYFBQUECAgIBgUFBQYFBQUGBQUFBAgICAYFBQUGBQUFBgUFBQYFBQUGBQUFBAgIBQYFBQUGBQUFBgUFBQYFBQUGBQUFBggAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAYFBRQSBQUFBhQUBQYFCAgECAUFBhQUBQYFBRQSBQUFBAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAYFBQUGBQUFBggICAYFBQUGBQUFBggICAYFBQUGBQUFBAgICAYFBQUGBQUFBggAAAAAAAAAAAAAAAAEBgkGBgYJBgYGCQYGBgkEBAYJBgYGCQYGBgkGBgYDBAQGCQYGBgkGBgYJBgYGAwQEBgkGBgYJBgYGCQYGBgMEBAQJBgYGCQYGBgkGBgYJBgYGCQYGBgMEBAYJBgYGCQYGBgkGBgYJBgYGCQYGBgkEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQJBgYSEwYGBgkSEgYJBgQEAwQGBgkSEgYJBgYSEwYGBgMEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQJBgYGCQYGBgkEBAQJBgYGCQYGBgkEBAQJBgYGCQYGBgMEBAQJBgYGCQYGBgkEAAAAAAAAAAAAAAAABAUFBQYFBQUGBQUFBgUFAwQFBQUGBQUFBgUFBQYFAwMEBQUFBgUFBQYFBQUGBQMDBAUFBQYFBQUGBQUFBgUFAwQFBQUGBQUFBgUFBQYFBQUGBQUFBgUDAwQFBQUGBQUFBgUFBQYFBQUGBQUFBgUFAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQDBQUGExMFBgUFExIFBQUEAwMDBAUFExIFBQUGExMDBAMDAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQDBQUGBQUFBgUFAwQDBQUGBQUFBgUFAwQDBQUGBQUFBgUDAwQDBQUGBQUFBgUDAwAAAAAAAAAAAAAAAAQFBQUGBQUFBgUFBQYFBQgEBQUFBgUFBQYFBQUGBQUIBAUFBQYFBQUGBQUFBgUFCAQFBQUGBQUFBgUFBQYFBQgEBQUFBgUFBQYFBQUGBQUFBgUFBQYFCAgEBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAECAUFBhQUBQYFBRQSBQUFBAgICAQICBQSCAgIBBQUCAQICAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAECAUFBgUFBQYFBQgECAUFBgUFBQYFCAgECAUFBgUFBQYFCAgEBQUFBgUFBQYFCAgAAAAAAAAAAAAAAAADBAYGCQYGBgkGBgYJBgYEAwYGBgkGBgYJBgYGCQYGBAMEBgYJBgYGCQYGBgkGBgQDBgYGCQYGBgkGBgYJBgYEAwYGBgkGBgYJBgYGCQYGBgkGBgYJBgYEAwYGBgkGBgYJBgYGCQYGBgkGBgYJBgQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQGBgkSEgYJBgYSEwYGBgMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQGBgkGBgYJBgYEAwQGBgkGBgYJBgQEAwQGBgkGBgYJBgYEAwYGBgkGBgYJBgYEAAAAAAAAAAAAAAAAAwMGBQUFBgUFBQYFBQUEAwMFBgUFBQYFBQUGBQUFBgMDAwYFBQUGBQUFBgUFBQYDAwUGBQUFBgUFBQYFBQUGAwMFBgUFBQYFBQUGAwMFBgUFBQYFBQUGAwMFBgUFBQYFBQUGBQUFBgUFBQYFBQUEAwMDBgMDAwYFBQMEAwMDBAMFBQYFAwMEAwMDBgUFExIFBQUGExMFBgUFAwQDAwUGBQUFBgUDAwQDAwUGBQMDBAMDAwQDAwMGBQMDBAUFBQQDBQUEAwMFBgUFBQYFBQUGAwMDBgUFBQYFBQUEAwMDBgUFBQYFBQUGAwMFBgUFBQYFBQUGAwAAAAAAAAAAAAAAAAgIBgUFBQYFBQUGBQUFBAgICAYFBQUGBQUFBgUFBQYICAgGBQUFBgUFBQYFBQUGCAgFBgUFBQYFBQUGBQUFBAgIBQYFBQUGBQUFBAgICAYFBQUGBQUFBggIBQYFBQUGBQUFBgUFBQYFBQUGBQUFBAgIBQYFBQUGBQUFBgUFBQYFBQUGBQUFBAgIBQYFBRQSBQUFBhQUBQYFBQgEBQUFBgUFBQYFBQUGBQUFBgUFBQYFCAgECAUFBgUFBQYFBQUGBQUFBggIBQYFBQUGBQUFBggIBQYFBQUGBQUFBggIBQYFBQUGBQUFBggIBQYFBQUGBQUFBggAAAAAAAAAAAAAAAAEBAkGBgYJBgYGCQYGBgkEBAQJBgYGCQYGBgkGBgYJBAQECQYGBgkGBgYJBgYGCQQEBAkGBgYJBgYGCQYGBgMEBAYJBgYGCQYGBgMEBAQJBgYGCQYGBgkEBAQJBgYGCQYGBgkGBgYJBgYGCQYGBgMEBAYJBgYGCQYGBgkGBgYJBgYGCQYGBgkEBAYJBgYSEwYGBgkSEgYJBgYEAwQGBgkGBgYJBgYGCQYGBgkGBgYJBgYEAwYGBgkGBgYJBgYGCQYGBgkEBAYJBgYGCQYGBgkEBAYJBgYGCQYGBgkEBAYJBgYGCQYGBgkEBAYJBgYGCQYGBgkEAAAAAAAAAAAAAAAABAMFBQYFBQUGBQUFBgUFAwQDBQUGBQUFBgUFBQYFBQMEAwUFBgUFBQYFBQUGBQUDBAMFBQYFBQUGBQUFBgUDAwQFBQUGBQUFBgUDAwQDBQUGBQUFBgUFAwQDBQUGBQUFBgUFBQYFBQUGBQUFBgUDAwQDAwMEBQUFBgUFBQQDAwUGAwMDBAMDAxUWFhYVExMWFRYWExIWFhYVFgMDBAUDAwQDAwMEAwUFBgUDAwYFBQUEAwMDBAUFBQYFAwMEAwUFBgUDAwQFBQUGBQUFBgUDAwQFBQUGBQUFBgUDAwQFBQUGBQUFBgUFAwQDBQUGBQUFBgUDAwAAAAAAAAAAAAAAAAQIBQUGBQUFBgUFBQYFBQgECAUFBgUFBQYFBQUGBQUIBAUFBQYFBQUGBQUFBgUFCAQIBQUGBQUFBgUFBQYFBQgEBQUFBgUFBQYFCAgECAUFBgUFBQYFBQgECAUFBgUFBQYFBQUGBQUFBgUFBQYFCAgECAgIBAgICAQICAgECAgIBAgICAQICAgVFxcXFRQUFxUXFxQSFxcXFRcICAQICAgECAgIBAgICAQICAgECAgIBAgICAQICAgECAgIBAgICAQICAgEBQUFBgUFBQYFCAgEBQUFBgUFBQYFCAgECAUFBgUFBQYFBQgECAUFBgUFBQYFCAgAAAAAAAAAAAAAAAADBgYGCQYGBgkGBgYJBgYEAwYGBgkGBgYJBgYGCQYGBAMGBgYJBgYGCQYGBgkGBgQDBAYGCQYGBgkGBgYJBgYEAwYGBgkGBgYJBgQEAwQGBgkGBgYJBgQEAwQGBgkGBgYJBgYGCQYGBgkGBgYJBgYEAAAAAAAAAAAAAAAAAAAAAAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwYGBgkGBgYJBgYEAwYGBgkGBgYJBgQEAwQGBgkGBgYJBgYEAwQGBgkGBgYJBgQEAAAAAAAAAAAAAAAAAwUGBQUFBgUFBQYFBQUGAwMFBgUFBQYFBQUGBQUFBgMDBQYFBQUGBQUFBgUFBQYDAwMGBQUFBgUFBQYFBQUGAwMFBgUFBQYFBQUEAwMDBgUFBQYFBQUEAwMFBgUFBQYFBQUGBQUFBgUFBQYFBQUGAwAAAAAAAAAAAAAAAAAAAAADAwQDAwUGBQUFBgUDAwQDAwMEBQUFBAMDAwYFAwMEAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMFBgUFBQYFBQUGAwMFBgUFBQYFBQUGAwMDBgUFBQYFBQUGAwMDBgUFBQYFBQUEAwAAAAAAAAAAAAAAAAgFBgUFBQYFBQUGBQUFBggIBQYFBQUGBQUFBgUFBQQICAUGBQUFBgUFBQYFBQUGCAgIBgUFBQYFBQUGBQUFBggICAYFBQUGBQUFBAgICAYFBQUGBQUFBAgIBQYFBQUGBQUFBgUFBQYFBQUGBQUFBggAAAAAAAAAAAAAAAAAAAAACAgGBQUFBgUFBQYFBQUGCAgFBgUFBQYFBQUGBQUFBggAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIBQYFBQUGBQUFBggICAYFBQUGBQUFBggIBQYFBQUGBQUFBAgIBQYFBQUGBQUFBAgAAAAAAAAAAAAAAAAEBAkGBgYJBgYGCQYGBgkEBAYJBgYGCQYGBgkGBgYDBAQGCQYGBgkGBgYJBgYGCQQEBAkGBgYJBgYGCQYGBgkEBAQJBgYGCQYGBgMEBAQJBgYGCQYGBgMEBAYJBgYGCQYGBgkGBgYJBgYGCQYGBgkEAAAAAAAAAAAAAAAAAAAAAAQGCQQEBgkGBgYJBAQGCQQEBAkGBgYJBgYGCQYGBgkEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQJBgYGCQYGBgkEBAQJBgYGCQYGBgkEBAYJBgYGCQYGBgMEBAYJBgYGCQYGBgMEAAAAAAAAAAAAAAAABAMFBQYFBQUGBQUFBgUFAwQDBQUGBQUFBgUFBQYFAwMEBQUFBgUFBQYFBQUGBQUDBAUFBQYFBQUGBQUFBgUFAwQFBQUGBQUFBgUDAwQDBQUGBQUFBgUDAwQFBQUGBQUFBgUFBQYFBQUGBQUFBgUFAwAAAAAAAAAAAAAAAAAAAAAEBQMDBAMFBQYFAwMEAwUDBAMFBQYFBQUGBQUFBgUDAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQDBQUGBQUFBgUFAwQDBQUGBQUFBgUDAwQFBQUGBQUFBgUDAwQFBQUGBQUFBgUFAwAAAAAAAAAAAAAAAAQIBQUGBQUFBgUFBQYFBQgECAUFBgUFBQYFBQUGBQgIBAUFBQYFBQUGBQUFBgUICAQFBQUGBQUFBgUFBQYFCAgEBQUFBgUFBQYFCAgECAUFBgUFBQYFCAgEBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQgAAAAAAAAAAAAAAAAAAAAABAgICAQIBQUGBQgIBAgICAQFBQUGBQUFBgUFBQYFCAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAECAUFBgUFBQYFBQgECAUFBgUFBQYFCAgEBQUFBgUFBQYFCAgEBQUFBgUFBQYFBQgAAAAAAAAAAAAAAAADBAYGCQYGBgkGBgYJBgYEAwQGBgkGBgYJBgYGCQYEBAMGBgYJBgYGCQYGBgkGBAQDBgYGCQYGBgkGBgYJBgQEAwYGBgkGBgYJBgQEAwQGBgkGBgYJBgQEAwYGBgkGBgYJBgYGCQYGBgkGBgYJBgYEAAAAAAAAAAAAAAAAAAAAAAMEBAQDBAYGCQYEBAMEBAQDBgYGCQYGBgkGBgYJBgYEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwYGBgkGBgYJBgYEAwYGBgkGBgYJBgQEAwYGBgkGBgYJBgQEAwYGBgkGBgYJBgYEAAAAAAAAAAAAAAAAAwMGBQUFBgUFBQYFBQUEAwMDBgUFBQYFBQUGBQUFBgMDAwYFBQUGBQUFBgUFBQQDAwUGBQUFBgUFBQYFBQUEAwMFBgUFBQYFBQUEAwMDBgUFBQYFBQUEAwMFBgUFBQYFBQUGBQUFBgUFBQYFBQUEAwAAAAAAAAAAAAAAAAAAAAADAwQDAwMGBQUFBAMDAwQDAwMGBQUFBgUFBQYFBQUGAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMFBgUFBQYFBQUGAwMFBgUFBQYFBQUEAwMFBgUFBQYFBQUGAwMFBgUFBQYFBQUGAwAAAAAAAAAAAAAAAAgIBgUFBQYFBQUGBQUFBAgICAYFBQUGBQUFBgUFBQYICAgGBQUFBgUFBQYFBQUGCAgFBgUFBQYFBQUGBQUFBAgIBQYFBQUGBQUFBggIBQYFBQUGBQUFBAgICAYFBQUGBQUFBgUFBQYFBQUGBQUFBAgAAAAAAAAAAAAAAAAAAAAACAUECAgIBgUFBQQICAgGCAgIBgUFBQYFBQUGBQUFBggAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIBQYFBQUGBQUFBAgIBQYFBQUGBQUFBAgIBQYFBQUGBQUFBggICAYFBQUGBQUFBggAAAAAAAAAAAAAAAAEBgkGBgYJBgYGCQYGBgMEBAQJBgYGCQYGBgkGBgYJBAQECQYGBgkGBgYJBgYGCQQEBgkGBgYJBgYGCQYGBgMEBAQJBgYGCQYGBgkGBgYJBgYGCQYGBgMEBAQJBgYGCQYGBgkGBgYJBgYGCQYGBgMEAAAAAAAAAAAAAAAAAAAAAAQGAwQEBAkGBgYDBAQECQQEBgkGBgYJBgYGCQYGBgkEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQJBgYGCQYGBgMEBAYJBgYGCQYGBgMEBAQJBgYGCQYGBgkEBAQJBgYGCQYGBgkEAAAAAAAAAAAAAAAABAUFBQYFBQUGBQUFBgUDAwQFBQUGBQUFBgUFBQYFBQMEAwUFBgUFBQYFBQUGBQUDBAUFBQYFBQUGBQUFBgUFAwQDBQUGBQUFBgUFBQYFBQUGBQUFBgUDAwQDBQUGBQUFBgUFBQYFBQUGBQUFBgUDAwAAAAAAAAAAAAAAAAAAAAAEBQUDBAUFBQYFBQMEBQUDBAUFBQYFBQUGBQUFBgUDAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQDBQUGBQUFBgUDAwQFBQUGBQUFBgUFAwQDBQUGBQUFBgUFAwQFBQUGBQUFBgUDAwAAAAAAAAAAAAAAAAQFBQUGBQUFBgUFBQYFCAgEBQUFBgUFBQYFBQUGBQUIBAgFBQYFBQUGBQUFBgUFCAQFBQUGBQUFBgUFBQYFBQgECAUFBgUFBQYFBQUGBQUFBgUFBQYFCAgECAUFBgUFBQYFBQUGBQUFBgUFBQYFCAgAAAAAAAAAAAAAAAAAAAAABAUFBQYFBQUGBQUFBgUFCAQFBQUGBQUFBgUFBQYFCAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAECAUFBgUFBQYFCAgECAUFBgUFBQYFBQgECAUFBgUFBQYFBQgECAUFBgUFBQYFBQgAAAAAAAAAAAAAAAADBgYGCQYGBgkGBgYJBgQEAwYGBgkGBgYJBgYGCQYGBAMGBgYJBgYGCQYGBgkGBgQDBgYGCQYGBgkGBgYJBgYEAwYGBgkGBgYJBgYGCQYGBgkGBgYJBgQEAwQGBgkGBgYJBgYGCQYGBgkGBgYJBgQEAAAAAAAAAAAAAAAAAAAAAAMGBgYJBgYGCQYGBgkGBAQDBAYGCQYGBgkGBgYJBgQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwQGBgMEBgYDBAQEAwQEBAMGBgYJBAQEAwQEBgkGBgYJBAQEAwQEBAkGBgYDBAQEAAAAAAAAAAAAAAAAAwMGBQUFBgUFBQYFBQUEAwMFBgUFBQYFBQUGBQUFBgMDBQYFBQUGBQUFBgUFBQYDAwMGBQUFBgUFBQYFBQUGAwMFBgUFBQYFBQUGBQUFBgUFBQYFBQUGAwMDBgUFBQYFBQUGBQUFBgUFBQYFBQUGAwAAAAAAAAAA", "AAAAAAAAAAADAwYFBQUGBQUFBgUFBQQDAwMGBQUFBgUFBQYFBQUEAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwAAAAAAAAAAAAAAAAgIBgUFBQYFBQUGBQUFBAgIBQYFBQUGBQUFBgUFBQYICAgGBQUFBgUFBQYFBQUGCAgIBgUFBQYFBQUGBQUFBggICAYFBQUGBQUFBgUFBQYFBQUGBQUFBggICAYFBQUGBQUFBgUFBQYFBQUGBQUFBggAAAAAAAAAAAAAAAAAAAAACAgECAgFBAgFBQYICAgECAgIBggIBQYICAgECAUFBAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgIBAgICAQICAgECAgYDBkaGhoaGQwYCAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAkGBgYJBgYGCQYGBgMEBAYJBgYGCQYGBgkGBgYDBAQECQYGBgkGBgYJBgYGAwQEBAkGBgYJBgYGCQYGBgMEBAQJBgYGCQYGBgkEBAYJBgYGCQYGBgkEBAQJBgYGCQYGBgkGBgYJBgYGCQYGBgkEAAAAAAAAAAAAAAAAAAAAAAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAMGBAYJBgYGAwQEGAwZGhoaGhkMGAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAMDAwQFBQUGBQUDBAMDAwQDAwMGBQUFBgUFAwQDAwMEAwMFBgUFBQYDAwMEAwMDBAMDBQYFBQUGAwMDBgMDAwQDBQUGBQUFBgUDAwQDBQUGBQUFBgUFAwQDBQUGBQUFBgUFBQYFBQUGBQUFBgUFAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMAAAAAAAAAAAAAAAAAAAAABAMFBQYFBQUGBQUDBBgMGxkaGhkbDBgDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQICAgECAgIBAgICAQICAgECAgIBAgICAQICAgECAgIBAgICAQICAgECAgIBAgICAQICAgECAgIBAgICAQICAgECAUFBgUFBQYFCAgECAUFBgUFBQYFBQgEBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQgECAgFBAgICAQFBQgGBQgIBBcXFxUFCAgECAUFFRcXCAQICAgEBQgIBAgFBQQICAgECAgIBgUFCAQFBQUECAgIAAAAAAAAAAAAAAAAAAAAAAQIBQUGBQUFBgUICAQYDBwZGRkZHAwYCAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwQGBgkGBgYJBgQEAwQGBgkGBgYJBgQEAwYGBgkGBgYJBgYGCQYGBgkGBgYJBgYEAwQGBgkGBgYJBgYGCQYEBAMEBAQDFQYGCQYVFQMEBAQDBAYGCQYGBgkGBgYJBgQEAwQGBgkGBgYJBgYGCQYEBAAAAAAAAAAAAAAAAAAAAAADBAYGCQYGBgkGBAQDGAwcHBsbHBwMGAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMFBgUFBQYFBQUEAwMDBgUFBQYFBQUEAwMFBgUFBQYFBQUGBQUFBgUFBQYFBQUGAwMDBgUFBQYFBQUGBQUFBgMDBQYDAwMVBQUWBAMDBQYDAwMGBQUFBgUFBQYFBQUGAwMDBgUFBQYFBQUGBQUFBAMAAAAAAAAAAAAAAAAAAAAAAwMGBQUFBgUFBQQDAxgMHBwcHBwcDBgDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIBQYFBQUGBQUFBAgICAYFBQUGBQUFBAgIBQYFBQUGBQUFBgUFBQYFBQUGBQUFBggICAYFCAgECAgFBgUFBQYICAUaGRoIFQUFFwQaGRoGCAgFBgUFBQYICAgECAUFBggICAYFBQUGBQUFBgUFBQYIAAAAAAAAAAAAAAAAAAAAAAgFBgUFBQYFBQUGCAgYDBwcHBwcHAwYCAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAYJBgYGCQYGBgMEBAQJBgYGCQYGBgMEBAYJBgYGCQYGBgkGBgYJBgYGCQYGBgkEBAQJBgYGCQYGBAMEBgYJBAQGGhkZGgMGBgQaGRkaCQQEBgkGBAQDBgYGCQYGBgkEBAYJBgYGCQYGBgkGBgYJBAAAAAAAAAAAAAAAAAAAAAAEBgkGBgYJBgYGAwQEGAwMDAwMDAwMGAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQFBQUGBQUFBgUDAwQDBQUGBQUFBgUDAwQFBQUGBQUFBgUFBQYFBQUGBQUFBgUFAwQFBQUGBQUFBgUFBQYFAwMEBQUFBgUFBQYFBQUGBQUDBAUFBQYFBQUGBQUFBgUFAwQFBQUGBQUFBgUFBQYFBQMAAAAAAAAAAAAAAAAAAAAABAMFBQYFBQUGBQMDBBgMDAwMDAwMDBgDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBQUFBgUFBQYFCAgECAUFBgUFBQYFBQgECAUFBgUFBQYFBQUGBQUFBgUFBQYFCAgEBQUIBAgICAQICAgGBQgIBAgICAQICAgECAgIBAgICAQIBQUECAgIBAgICAQFCAgEBQUFBgUFBQYFBQUGBQgIAAAAAAAAAAAAAAAAAAAAAAQICAgGBQUFBAgICAQYDAwMDAwMDAwYCAAAAAAAAAAAAAAAAAAAAAABBwcHAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwQGBgkGBgYJBgQEAwQGBgkGBgYJBgYEAwQGBgkGBgYJBgYGCQYGBgkGBgYJBgQEAwYGBgkGBgYJBgYGCQYEBAMEBAQDBAQEAwQEBAMEBAQDBAYGCQYGBgkGBgYJBgQEAwYGBgkGBgYJBgYGCQYEBAAAAAAAAAAAAAAAAAAAAAADBAQECQYGBgMEBAQDGAwMDAwMDAwMGAQAAAAAAAAAAAAAAAAAAAAAAgEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDBgUFBQYFBQUEAwMDBgUFBQYFBQUGAwMDBgUFBQYFBQUGBQUFBgUFBQYFBQUEAwMFBgUFBQYFBQUGBQUFBAMDAwQDAwMEAwMDBAMDAwQDAwMGBQUFBgUFBQYFBQUEAwMFBgUFBQYFBQUGBQUFBgMAAAAAAAAAAAAAAAAAAAAAAwMEAwUFBgUDAwQDAxgMDAwMDAwMDBgDAAAAAAAAAAAAAAAAAAAAAAICAQIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAYFBQUGBQUFBAgICAYFBQUGBQUFBggIBQYFBQUGBQUFBgUFBQYFBQUGBQUFBAgIBQYFBQUGCAgIBgUFBQYICAgECAgIBAgICAQICAgECAgFBgUFBQQICAUGBQUFBAgICAYFBQUGBQUFBgUFBQQIAAAAAAAAAAAAAAAAAAAAAAgIBAgFBQYFCAgECAgYGBgYGBgYGBgYCAAAAAAAAAAAAAAAAAAAAAAHBwEHAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQJBgYGCQYGBgMEBAQJBgYGCQYGBgkEBAYJBgYGCQYGBgkGBgYJBgYGCQYGBgMEBAQJBgQEAwYGBgkGBgYJBAQEAx0ZGhoaGhoaGR0EAwQEBgkGBgYJBgYEAwQGBgkEBAQJBgYGCQYGBgkGBgYJBAAAAAAAAAAAAAAAAAAAAAAEBAMEBgYJBgQEAwQEGBgYGBgYGBgYGAQAAAAAAAAAAAAAAAAAAAAAAQECAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQDBQUGBQUFBgUFAwQFBQUGBQUFBgUFAwQFBQUGBQUFBgUFBQYFBQUGBQUFBgUDAwQDBQUGBQUFBgUFBQYFBQMEAwMeGRoaGhoaGhkdAwMDBAMFBQYFBQUGBQUFBgUFAwQDBQUGBQUFBgUFBQYFBQMAAAAAAAAAAAAAAAAAAAAABAMFBQQDBQUGBQMDBBgYGBgYGBgYGBgDAAAAAAAAAAAAAAAAAAAAAAECAgIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAECAUFBgUFBQYFBQUGBQUFBgUFBQYFBQgEBQUFBgUFBQYFBQUGBQUFBgUFBQYFCAgECAUFBgUFBQYFBQUGBQUIBAgIGBkaGhoaGhoZHQgICAQIBQUGBQUFBgUFBQYFBQgECAUFBgUFBQYFBQUGBQUIAAAAAAAAAAAAAAAAAAAAAAQICAgECAgIBAgICAQICAgECAgIBAgICAAAAAAAAAAAAAAAAAAAAAABBwcHAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwQGBgkGBgYJBgYGCQYGBgkGBgYJBgYEAwYGBgkGBgYJBgYGCQYGBgkGBgYJBgQEAwQEBAMGBgYDBAQEAwYEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwYGBgMEBgQJBgQEAwQGBAkGBAQDBAQGCQQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAgEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDBgUFBQYFBQUGBQUFBgUFBQYFBQUEAwMDBgUFBQYFBQUGBQUFBgUFBQYFBQUEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwYFBQUGBQUFBgUFAwQDAwMEAwUFBgUFAwQDAwMEAwUFBgMDAwQFBQMEAwMDBAMFBQYFBQUEAwICAQIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAQFBQUGCAgIBAgICAYFBQUGCAgIBAgICAQIBQUGBQUIBAgIBQYFBQUGCAgIBAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAUGBQUFBgUFBQYFBQUGCAgFBgUFBQYFBQUGCAgFBgUFBQYFBQUGBQUFBggIBQYFBQUGBQUFBggHBwEHAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQECQYEBAMEBAYJBgYECQQEBAkGBAQDBgYGAwQEBAMEBgYJBgYGCQYGBgMEBAQJBgYGCQYGBAMEEBACAQAAAAAAAAAAAAAAAAAAAAAAAAAABAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAw4PAgIAAAAAAAAAAAAAAAAAAAAAAAAAAAQICAgGBQUFBAgICAQICAgECAgIBAgICAYFBQUGBQUFBAgICAYFBQUGBQUFBAgICAQICAgECAgFBgUFBQQICAgECAgFBgUICAQICAgGBQUFBggICAQFCAgECAgIBgUICAQICAgGBQUFBgUFBQYFBQUGBQgIBAgICAQIBQUGBQUFBgUFBQYFBQUGCAgIBgUFBQYICAgECAgIBAgICAQICAUGBQUFBggICAQICAUGBQgIAAAAAAAAAAAAAAAAAAAAAAQYDBkaGhoaGQwYCAQICAgECAgIBAgICAAAAAABBwcHAQcHBwEHBwsOCwsHAQcHBwEHBwcBBwcHAAAAAAAAAAADBAYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgQEAwQGBgkGBgYJBgYGCQYGBgkGBgYJBgQEAwQGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYEBAMEBgYJBgYGCQYGBgkGBgYJBgYGCQYGBAAAAAAAAAAAAAAAAAAAAAADGAwZGhoaGhkMGAQDBgYEAwQEBgkEBAQAAAAAAhAQEAoQEBAKEBABChABEAoQEBAKEBAQCgEBAQAAAAAAAAAAAwUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUEAwMDBgUFBQYFBQUGBQUFBgUFBQYFBQUEAwMFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBAMDAwYFBQUGBQUFBgUFBQYFBQUGBQUFBgMAAAAAAAAAAAAAAAAAAAAAAxgMGxkaGhkbDBgDAwUGBQUFBgUFBQYDAAAAAAIKEAoKChAKCgoQAgoKAQoKChAKCgoQCgoCAQIAAAAAAAAAAAgFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBAgIBQYFBQUGBQUFBgUFBQYFBQUGBQUFBggIBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQQICAUGBQUFBgUFBQYFBQUGBQUFBgUFBQQIAAAAAAAAAAAAAAAAAAAAAAgYDBwZGRkZHAwYCAgIBgUFBQYFBQUECAAAAAAHBwEREREQEREREAcREQEREREQEREREAcHBwEHAAAAAAAAAAAEBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgMEBAYJBgYGCQYGBgkGBgYJBgYGCQYGBgkEBAYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBAQGCQYGBgkGBgYJBgYGCQYGBgkGBgYDBAAAAAAAAAAAAAAAAAAAAAAEGAwcHBsbHBwMGAQEBAkGBgYJBgYGAwQAAAAAAQECAQEBAhAQEAoBEBACEBAQCgEBAQIBAQECAQAAAAAAAAAABAUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUDAwQFBQUGBQUFBgUFBQYFBQUGBQUFBgUFAwQDBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQMEBQUFBgUFBQYFBQUGBQUFBgUFBQYFAwMAAAAAAAAAAAAAAAAAAAAABBgMHBwcHBwcDBgDBAMFBQYFBQUGBQMDAAAAAAECAgIBAgICAQoKAhAKAgoQAgICAQICAgECAgIAAAAAAAAAAAQFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQgEBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQgECAUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUIBAgFBQYFBQUGBQUFBgUFBQYFBQUGBQgIAAAAAAAAAAAAAAAAAAAAAAQYDBwcHBwcHAwYCAQFBQUGBQUFBgUFCAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYEAwQGBgkGBgYJBgYGCQYGBgkGBgYJBgYEAwQGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBAMEBgYJBgYGCQYGBgkGBgYJBgYGCQYEBAAAAAAAAAAAAAAAAAAAAAADGAwMDAwMDAwMGAQDBgYGCQYGBgkGBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGAwMDBgUFBQYFBQUGBQUFBgUFBQYFBQUGAwMDBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgMDAwYFBQUGBQUFBgUFBQYFBQUGBQUFBAMAAAAAAAAAAAAAAAAAAAAAAxgMDAwMDAwMDBgDAwMGBQUFBgUFBQQDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgIBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBggICAYFBQUGBQUFBgUFBQYFBQUGBQUFBggICAYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYICAUGBQUFBgUFBQYFBQUGBQUFBgUFBQYIAAAAAAAAAAAAAAAAAAAAAAgYDAwMDAwMDAwYCAgIBgUFBQYFBQUECAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkEBAQJBgYGCQYGBgkGBgYJBgYGCQYGBgMEBAQJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYDBAQGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBAAAAAAAAAAAAAAAAAAAAAAEGAwMDAwMDAwMGAQEBAkGBgYJBgYEAwQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAMFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFAwQDBQUGBQUFBgUFBQYFBQUGBQUFBgUDAwQDBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFAwMEBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQMAAAAAAAAAAAAAAAAAAAAABBgMDAwMDAwMDBgDBAMFBQYFBQUGAwMDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQIBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQgECAUFBgUFBQYFBQUGBQUFBgUFBQYFCAgEBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQgIBAUFBQYFBQUGBQUFBgUFBQYFBQUGBQUIAAAAAAAAAAAAAAAAAAAAAAQYGBgYGBgYGBgYCAQFBQUGBQUFBggICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgQEAwYGBgkGBgYJBgYGCQYGBgkGBgYJBgQEAwYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBAMGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBAAAAAAAAAAAAAAAAAAAAAADGBgYGBgYGBgYGAQDBgYGCQYGBgkEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUEAwMFBgUFBQYFBQUGBQUFBgUFBQYFBQUEAwMFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgMDBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgMAAAAAAAAAAAAAAAAAAAAAAxgYGBgYGBgYGBgDAwMGBQMDBgUFBQQDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBAgIBQYFBQUGBQUFBgUFBQYFBQUGBQUFBggIBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYICAgGBQUFBgUFBQYFBQUGBQUFBgUFBQYIAAAAAAAAAAAAAAAAAAAAAAgIBAgICAQICAgECAgIBAgICAQICAgECAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgMEBAYJBgYGCQYGBgkGBgYJBgYGCQYGBgkEBAYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBAQECQYGBgkGBgYJBgYGCQYGBgkGBgYDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFAwQDBQUGBQUFBgUFBQYFBQUGBQUFBgUFAwQFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQMEAwUFBgUFBQYFBQUGBQUFBgUFBQYFAwMEAwUFBgUFBQYFBQUGAwMDBAMDAwYFBQUGAwMDBAMDAwYFBQMEAwMFBgMDAwQDAwMGBQUFBgUDAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQgECAUFBgUFBQYFBQUGBQUFBgUFBQYFBQgECAUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUIBAgFBQYFBQUGBQUFBgUFBQYFBQUGBQgIBAgFBQQICAgEBQUFBggFCAQIBQUECAgFBgUICAQICAgGBQUFBgUFBQYFCAgECAUFBgUFBQYICAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADBAYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYEAwQGBgkGBgYJBgYGCQYGBgkGBgYJBgYEAwQGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBAMGBgYJBgYGCQYGBgkGBgYJBgYGCQYGBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwMGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUEAwMDBgUFBQYFBQUGBQUFBgUFBQYFBQUEAwMDBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgUFBQYFBQUGBQUFBAMDBQYFBQUGBQUFBgUFBQYFBQUGBQUFBgMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgIBAgIBQYFBQUGBQUIBAgICAQICAgECAgIBAgFBQYFBQUGBQUFBgUFBQYFCAgECAgIBAgFBQYFBQUECAgIBAgICAQFBQgECAgIBAgFBQYFBQgECAUIBAgICAQFBQUGBQUIBAgICAYFBQUGBQUFBggICAQICAgECAgIBgUFBQYFBQUGBQUFBAgICAQICAUGBQUIBAgICAQICAgGCAgIBAgICAQFBQUGBQgIBAgFBQQIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQE", "AwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAB8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAB8gICAfISEgHyAhISIhISAfICEhIiEhIB8gICAfICAgHyEhISIgICAfISEhIiAgIB8gICEiISAgHyAgIB8gICAiISEhIiEgIB8gICAfICAgHyAgIB8gICEiISEhIiEhIB8gISAfICAhIiEhIB8gICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAOAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAOHyIiIyIiIiMiIiIjIiIiIyIiIiMiIiIjIiIiIyIiIiMiIiIjIiIiIyIiIiMiIiIjIiIiIyIfHw4fIiIjIiIiIyIiIiMiIiIjIiIiIyIiIiMiIiIjIiIiIyIiIiMiIiIjIiIiIyIiIiMiIiIjIh8fAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADhIYAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADiMiIyMjIiMjIyIjIyMiIyMjIiMjIyIjIyMiIyMjIiMjIyIjIyMiIyMjIiMjIyIjIyMiIyMjHw4OIyIjIyMiIyMjIiMjIyIjIyMiIyMjIiMjIyIjIyMiIyMjIiMjIyIjIyMiIyMjIiMjIyIjIyMiDgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACASGAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAhIiEhISIhISEiISEhIiEhISIhISEiISEhIiEhISIhISEiISEhIiEhISIhISEiISEhIiEhISIgICEiISEhIiEhISIhISEiISEhIiEhISIhISEiISEhIiEhISIhISEiISEhIiEhISIhISEiISEhIiAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAfGBIYAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAfHyMiIiIjIiIiIyIiIiMiIiIjIiIiIyIiIiMiIiIjIiIiIyIiIiMiIiIjIiIiIyIiIiMiIiIjHx8iIyIiIiMiIiIjIiIiIyIiIiMiIiIjIiIiIyIiIiMiIiIjIiIiIyIiIiMiIiIjIiIiIyIiIiMfAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAHyQSEgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAHw4ODh8OIyMiIyMOIiMjIyIjIw4iIyMjIg4ODiIjIyMiDg4OHw4ODh8ODiMiIyMjHw4ODh8jDg4fDg4jIiMjIyIjIyMfDiMjIiMjDh8OIyMiIyMOHw4ODh8ODg4fDg4OIiMjIyIjIyMiIyMjHw4ODgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAB8kEhIYAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAB8gICAfICAgHyAgIB8gICAfICAgHyAgIB8gICAfICAgHyAgIB8gICAfICAgHyAgIB8gICAfICAgHyAgIB8gICAfICAgHyAgIB8gICAfICAgHyAgIB8gICAfICAgHyAgIB8gICAfICAgHyAgIB8gICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAOJRgYEhgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADh8fHw4fHx8OHx8fDh8fHw4fHx8OHx8fDh8fHw4fHx8OHx8fDh8fHw4fHx8OHx8fDh8fHw4fHx8OHx8fDh8fHw4fHx8OHx8fDh8fHw4fHx8OHx8fDh8fHw4fHx8OHx8fDh8fHw4fHx8OHx8fDh8fHw4fHx8OHx8fDh8fHw4fHx8AAAAAAAAAAAAAAAAAAAAAIw4YEhISGAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA4OHyMjDh8ODg4fDg4OHw4ODiIjIw4fDg4OIiMjDh8OIyMiIw4OHyMjIyIjIyMiIyMjHw4ODh8jIyMiIyMOHw4ODh8jIyMfDg4OHyMjIyIODg4iIyMjIg4ODiIjIyMiIw4OHw4ODh8ODg4fDiMjIiMODiIODiMiIyMOHw4OIx8OAAAAAAAAAAAAAAAAAAAAACEgGBISEhgSAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgICIhISEfICAgIiEhISIhISEiISEhIiEhISIhISEiISEhIiEhISIhISEiISEhIiEhISIhISEiISEhIiEhIR8gICAiISEhIiAgICIhISEiISEhIiEhISIhISEiISEhIiEhISIhISEiISEhIiEhISIhISEiISEhIiEhISIhISEfIAAAAAAAAAAAAAAAAAAAAAAiHyQYGBgSGBgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAHyIjIiIiIx8fHyMiIiIjIiIiIyIiIiMiIiIjIiIiIyIiIiMiIiIjIiIiIyIiIiMiIiIjIiIiIyIiIiMiIiIOHx8iIyIiIiMfHx8jIiIiIyIiIiMiIiIjIiIiIyIiIiMiIiIjIiIiIyIiIiMiIiIjIiIiIyIiIiMiIiIjIiIiIx8AAAAAAAAAAAAAAAAAAAAAIg4kEhgSEhIYEhIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAB8jIyMiIyMOHyMjIyIjIyMiIyMjIiMjIyIjIyMiIyMjIiMjIyIjIyMiIyMjIiMjIyIjIyMiIyMjIiMjIyIjIw4fIyMjIiMODh8jIyMiIyMjIiMjIyIjIyMiIyMjIiMjIyIjIyMiIyMjIiMjIyIjIyMiIyMjIiMjIyIjIyMiIyMOAAAAAAAAAAAAAAAAAAAAACIgJBIYEhISGBISEhgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAfISEhIiEhIB8hISEiISEhIiEhISIhISEiISEhIiEhISIhISEiISEhIiEhISIhISEiISEhIiEhISIhISEiISEgHyAhISIhICAfISEhIiEhISIhISEiISEhIiEhISIhISEiISEhIiEhISIhISEiISEhIiEhISIhISEiISEhIiEhIAAAAAAAAAAAAAAAAAAAAAAjHyUYEhgYGBIYGBgSGBgYAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADh8fIiMiHx8OHx8iIyIfHw4fHx8OHx8fDh8fHw4fHx8OHx8fDiIiIiMiIiIjIiIiIx8fHw4fHx8OIiIfDh8fHw4fIh8OIh8fDh8fIiMiIiIjIiIfDh8iIiMiIh8OHx8iIyIiIiMiIh8OHx8iIyIiIiMfHx8OHx8iIyIiIiMiHx8AAAAAAAAAAAAAAAAAAAAAIw4lEhISGBISEhgSEhIYEhISGAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8OAAAAAAAAAAAAAAAAAAAAACEgJRISEhgSEhIYEhISGBISEhgSEhIYEiQgHwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgIBAgICAQICAgECAgIBAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAQICAgECAgIBAgICAQIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAECAgIBAgICAQICAgECAgIBAgICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAiHyQYGBgSGBgYEhgYGBIYGBgSGBgYEiUfHwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAkEBAQDBAQECQYGBAMEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQJBgYEAwQEBAkGBgYDBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwYGBgMEBgYDBAQEAwYGBAkEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIg4kEhgSEhIYEhISGBISEhgSEhIYEhIkHw4AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAUFBQYFAwMEAwUFBgUFAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQFBQUGBQMDBAMFBQYFBQMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMFBgMDAwQFBQMEAwUFBgUFBQQDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACIgJBIYEhISGBISEhgSEhIYEhISGBIkICIkEgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQIBQUGBQUIBAUFBQYFCAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAECAUFBgUFCAQFBQUGBQUIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAYICAgEBQUIBAgFBQYFBQUECAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAjHyUYEhgYGBIYGBgSGBgYEhgYGBIYHyIOJRgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADBgYGCQYGBAMGBgYJBgQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwQGBgkGBgQDBgYGCQYGBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQJBAQEAwYGBAMGBgYJBgYGAwQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIw4lEhISGBISEhgSEhIYEhISGBISJB8jDiQYAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwUGBQUFBAMDBQYFBQUGAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDBgUFBQYDAwUGBQUFBAMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQFBQMEAwMFBAMDBQYFBQUGBQMDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACEgJRISEhgSEhIYEiQSGBISEhgSEiAfICQSGBIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgIBgUFBQQICAgGBQUFBAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIBQYFBQUECAgFBgUFBQQIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBQUIBAgIBQQICAUGBQUFBgUICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAiHyQYGBgSGBgYEiUYGBIYGBgSGCUfIx8lGBIYAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAMEBAQDBAQEAwQEBAMEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAYTBgYSAwQEBhMGBhIDBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwYGBAMEBAYDBAQECQYGBgkGBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIg4kEhgSEhIYEhIkGBISEhgSEiQfDiMOGBISEhgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQDAwMEAwMDBAMDAwQDAwMEAwMDBAMDAwQDAwMEAwMDAAAAAAAAAAAAAAAAAAAAAAQDEwUGEwMDBAUTBQYTBQMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDBAUDAwYFAwMEAwMFBgUDAwQDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACIgJBIYEhISGBISJBgSEhIYEhIkHyEgJBgSEhIYAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAECAUFBggICAQIBQUGBQgIBAgICAYFCAgECAUIBAUICAAAAAAAAAAAAAAAAAAAAAAECBQFBhQFCAQFFAUGFAUIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAQICAgECAgIBAgICAQICAgECAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAjHyUYEhgYGBIYJRgSGBgYEhglHyMfHyUSGBgYEgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwYGBgkGBgQDBgYGCQYGBAMGBgYJBgYEAwYGBgkGBAQAAAAAAAAAAAAAAAAAAAAAAwYSBgkSBgQDBhIGCRIGBAAAAAAAAAAAAAAAAAAAAAADBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIw4lEhISGBISEiUSEhIYEhISJQ4jDiUSEhIYEhISAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMFBgUFBQYDAwUGBQUFBgMDBQYFBQUGAwMFBgUFBQQDAAAAAAAAAAAAAAAAAAAAAAMFEgUFEwYDAwUSBQUTBgMAAAAAAAAAAAAAAAAAAAAAAwMEAwMFBgMDAwQDAwMGBQUDBAMDAwQFBQUGBQMDBAMDBQYFAwMEAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACEgJRISEhgSEhIlEhISGBISJB8hISAlEhISGBISEgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIBQYFBQUGCAgFBgUFBQQICAgGBQUFBggIBQYFBQUECAAAAAAAAAAAAAAAAAAAAAAFBRIFBRQGBQUFEgUFFAYFAAAAAAAAAAAAAAAAAAAAAAgIBgUFBQYFCAgEBQUFBgUFBQQICAUGBQUFBgUICAQIBQUGBQUFBAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAiHyQYGBgSGBglEhgYGBIYGCUOIh8lEhgYGBIYGBgSAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAYJBgYGCQQEBgkGBgYDBAQECQYGBgkEBAYJBgYGAwQAAAAAAAAAAAAAAAAAAAAABgYTBgYSCQYGBhMGBhIJBgAAAAAAAAAAAAAAAAAAAAAEBgkGBgYJBgYEAwQGBgkGBgYDBAQGCQYGBgkGBAQDBAYGCQYGBgkEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIg4OEhgSEhIYJBISGBISEhgODiMfJBISGBISEhgSEgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQDBQUGBQMDBAMFBQYFAwMEAwUFBgUFAwQFBQUGBQUDAAAAAAAAAAAAAAAAAAAAAAYFEwUGEwUFBgUTBQYTBQUAAAAAAAAAAAAAAAAAAAAABAUFBQYFBQUGAwMDBgUFBQYFAwMEBQUFBgUFBQYDAwUGBQUFBgUFAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACIgICQYEhISGCQSEhgSEhIlICEgJSQSEhgSEhIYEhISAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAECAUFBgUICAQIBQUGBQUIBAgFBQYFBQgECAUFBgUFCAAAAAAAAAAAAAAAAAAAAAAGBRQFBhQFBQYFFAUGFAUFAAAAAAAAAAAAAAAAAAAAAAQFBQUGBQUFBAgIBQYFBQUGBQUIBAUFBQYFBQUGCAgFBgUFBQYFBQgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAjHx8lEhgYGCQYGBgSGBglDiIiHyQYGBgSGBgYEhgYGBIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwQGBgkGBAQDBAYGCQYGBAMEBgYJBgYEAwQGBgkGBgQDBAQEAwQEBAMEBAQDBAQECQYSBgkSBgYDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAYGCQYGBgMEBAYJBgYGCQYGBAMEBgYJBgYGCQQEBAkGBgYJBgQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIw4fJBISGBIkEhgSEhIYJA4jHyQkEhgSEhIYEhISGBISEgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDBgUFBQQDAwMGBQUFBgMDBQYFBQUGAwMDBgUFBQYDAwMEAwMFBgUFBQYFBQUEAwUFEgUFEwYFAwMEBQUFBgUFBQYFBQUEAwMDBAUFBQQDAwMGBQUFBgUFAwQDBQUGBQUFBgMDAwYFBQUGBQMDBAMFBQYFBQUEAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACEgHyQSEhgSJBIYEhISJSAhIB8kEhIYEhISGBISEhgSEhIYAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAYFBQUECAgIBgUFBQYICAUGBQUFBggICAYFBQUECAgIBAUFBQYFBQUGBQUFBggXFxIXFxQVFwgIBgUFBQYFBQUGBQUFBAgICAYFBQUECAgIBAgIBQYFCAgECAgIBAUFCAQICAgEBQUFBAgICAQIBQUGBQUIBAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAiIg4lGBgSJRgYEhgYGCQfIh8kJRgYEhgYGBIYGBgSGBgYEhgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQJBgYGCQQEBAkGBgYJBAQGCQYGBgkEBAQJBgYGAwQEBAMEBAQDBAQEAwQEBAMEFRUTFRUSJhUEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIiMOJBgSEiQYEhISGCQOIyIOJBIYEhISGBISEhgSEhIYEhISGAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQDBQUGBQUDBAMFBQYFAwMEBQUFBgUFAwQDBQUGBQMDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACIhICQYEiQSGBISEiUgICEfJCQSGBISEhgSEhIYEhISGBISEhgSAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBQUFBgUFCAQFBQUGBQgIBAgFBQYFBQgECAUFBgUICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAjIh8lEhglGBIYGCUOHyIiDiUYGBIYGBgSGBgYEhgYGBIYGBgSGBgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwYGBgkGBAQDBgYGCQYEBAMEBgYJBgYEAwQGBgkGBgQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIyMfJBISGBISEhgkDiMiDiQSGBISEhgSEhIYEhISGBISEhgSEhIYEgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMFBgUFBQQDAwUGBQUFBgMDAwYFBQUGAwMDBgUFBQYDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACEhHyQSEhgSEhIlICAhHyQkEhgSEhIYEhISGBISEhgSEhIYEhISGBISAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIBQYFBQUGCAgFBgUFBQYICAgGBQUFBggICAYFBQUGCAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAiIg4lGBgSGBglDh8iIg4lGBgSGBgYEhgYGBIYGBgSGBgYEhgYGBIYGBgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQJBgYGCQQEBgkGBgYJBAQECQYGBgkEBAYJBgYGAwQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIiMOJBgSEhIYJA4OIg4kJBgSEhIYEhISGBISEhgSEhIYEhISGBISEhgSEhIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQDBQUGBQUDBAUFBQYFBQMEAwUFBgUFAwQFBQUGBQMDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACIhICQYEhISJSAgISIgJBIYEhISGBISEhgSEhIYEhISGBISEhgSEhIYEhISGBIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", "AAAAAAAAAAAAAAAAAAAAAAAAAAAECAUFBgUFCAQIBQUGBQUIBAgFBQYFBQgEBQUFBgUFCAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAjIh8lEhgYJQ4fIiIOJRgYEhgYGBIYGBgSGBgYEiUYGBIYGBgSGBgYEhgYGBIYGBgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwQGBgkGBgQDBAYGCQYGBAMGBgYJBgYEAwYGBgkGBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIyMfJBISJQ4OIyIODhIYEhISGBISEhgSEhIYEiQSGBISEhgSEhIYEhISGBISEhgSEhIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDBgUFBQQDAwMGBQUFBAMDBQYFBQUEAwMDBgUFBQQDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACEhHyQSEiUgICEfICQSGBISEhgSEhIYEhISJSQSEhgSEhIYEhISGBISEhgSEhIYEhISGBISAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAYICAgECAgIBAgFBQQICAgEBQUIBAgICAQFBQgECAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAiIg4lGCUOHyIiDiUYGBIYGBgSGBgYEhgYJRIYGBgSGBgYEhgYGBIYGBgSGBgYEhgYGBIYGBgSAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEBAQDBAQEAwQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIiMOEiUODiMiDg4kGBISEhgSEhIYEhIkJRISEhgSEhIYEhISGBISEhgSEhIYEhISGBISEhgSEhIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAfDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACIhICQfICEhIiAkEhgSEhIYEhISGBIkEhgSEhIYEhISGBISEhgSEhIYEhISGBISEhgSEhIYEhISAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAHyAgIB8hISAfICEhIiEhIB8hISEiISEhIiEgIB8gICAfISEhIiEhISIhISEiICAgIiEgISIhICAfICAgHyAgICIhISEiISAgIiEhISIhISAfICAgHyEhISIhISEiISEhIiAhISIhICEiISEgHyAgIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAjIh8fDiIiIiMfGBgSGBgYEhgYJSQlGBgSGBgYEhgYGBIYGBgSGBgYEhgYGBIYGBgSGBgYEhgYGAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA4fIiIjIiIiIyIiIiMiIiIjIiIfDh8iIiMiIiIjIiIiIyIiIg4fHx8OHyIiIyIiIiMiIh8OIh8fDh8fIiMiIiIjIiIiDh8iIiMiIh8OHyIiIyIiIiMiIh8OHx8fDh8fIiMiIiIjIiIiIyIiIg4fHx8AAAAAAwQEBAMEBAQDBAQEAAAAAAAAAAAAAAAAIyMfDiMjIiMOJBgSEhIYJCQkJRISEhgSEhIYEhISGBISEhgSEhIYEhISGBISEhgSEhIYEhISGBIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8ODg4fDg4OHw4ODh8OAAAAAAMDBgUDAwQDAwUEAwAAAAAAAAAAAAAAACEhHyAhISIgICQYEhISGBISEhgSEhIYEhISGBISEhgSEhIYEhISGBISEhgSEhIYEhISGBISEhgSAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgIB8gICAfICAgHyAgIB8gICAfICAgHyAgIB8gICAfICAgHyAgIB8gICAfICAgHyAgIB8gICAfICAgHyAgIB8gICAfICAgHyAgIB8gICAfICAgHyAgIB8gICAfICAgHyAgIB8gICAfICAgHyAgIB8gICAfICAgHyAIBQYFBQgEBQUFBggAAAAAAAAAAAAAAAAiIg4iIiIOHyUYEhgYGBIYGBgSGBgYEhgYGBIYGBgSGBgYEhgYGBIYGBgSGBgYEhgYGBIYGBgSGAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAHyIOHx8fDh8fHw4fIiIjIiIiDh8iIiMiIiIjHx8fDh8fIiMiIiIjIiIiIyIiHyMiIiIOIiIiIx8fHw4fIh8OHx8fDh8fIiMfHx8jIiIiIx8fIiMiIiIjIiIiDh8fHw4fHyIjIiIiIyIiIiMiIh8OHyIiDiIiIg4fBAYJBgYEAwYGBgMEAAAAAAAAAAAAAAAAIg4jIyIODiQYEhISGBISEhgSEhIYEhISGBISEhgSEhIYEhISGBISEhgSEhIYEhISGBISEhgSEhIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAB8jDg4fDg4jIiMjIyIjIyMfDiMjIiMjDh8OIyMiIyMjIiMjDh8ODg4fDg4jIiMjIyIjIyMiIyMjHw4ODh8ODg4fDiMjIiMjIyIjIyMiIyMjIiMjDh8OIyMiIyMjIiMjIyIjIyMfDg4OHw4jIyIjIyMiIyMOHyMODgQDAwUEAwMDBgUDAwAAAAAAAAAAAAAAACIhISEiICQSGBISEhgSEhIYEhISGBISEhgSEhIYEhISGBISEhgSEhIYEhISGBISEhgSEhIYEhISAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAfICAgHyAgIB8gICAfICAgHyAgIB8gICAfICAgHyAgIB8gICAfICAgHyAgIB8gICAfICAgHyAgIB8gICAfICAgHyAgIB8gICAfICAgHyAgIB8gICAfICAgHyAgIB8gICAfICAgHyAgIB8gICAfICAgHyAgIB8gICAECAgIBAgICAQICAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAHwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQDBAQEAwQEBAMEBAQDBAQEAwQEBAMEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGA4AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQDBQUEAwMDBgUDAwQDBQUEAwMDBgUDAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEiUgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBQUFBggIBQYFBQgEBQUFBggIBQYFBQgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGBgkHwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwYGBgkEBAYJBgQEAwYGBgkEBAYJBgYEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABgSJA4AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMFBgUFAwQDBQUEAwMFBgUFAwQDBQUGAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEhIYEiQgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIBQYFCAgECAUFBAgIBQYFCAgECAUFBggAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGBgYEhglHwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAYJBgQEAwQGBgMEBAYJBgQEAwQGBgkEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAASEhIYEhISJQ4AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQDBQUEAwMDBgUDAwQDBQUEAwMDBgUFAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEhIYEhISGBISEh8hAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAECAUFBggICAYFBQgECAUFBAgIBQYFBQgAAAAAAAAAAAAAAAAAAAAADh8YGBIYGAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAASGBgYEhgYGBIYGBgOIgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwYGBgkEBAYJBgYEAwQGBgkEBAYJBgYEAAAAAAAAAAAAAAAAAAAAAAAOHyQSEhgSEhIYEhISGBISAAAAAAAAAAAAGBISEhgSEhIYEhISGBISEhgSDiMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMFBgUFAwQFBQUGAwMDBgUFAwQFBQUGAwAAAAAAAAAAAAAAAAAAAAAAIB8kJBIYEhISGBISEhgSEhIYEhISGBISEhgSEhIYEhISGBISEhgSEhIYJCAhAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIBQYFBQgEBQUFBggICAYFBQgEBQUFBAgAAAAAAAAAAAAAAAAAAAAAACUOHyUYEhgYGBIYGBgSGBgYEhgYGBIYGBgSGBgYEhgYGBIYGBgSGBgYEiUfIgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAYJBgYEAwYGBgMEBAQJBgYEAwQGBgMEAAAAAAAAAAAAAAAAAAAAAAAkDg4lJBISGBISEhgSEhIYEhISGBISEhgSEhIYEhISGBISEhgSEhIYEhIkHyMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQDBQUGAwMDBgUDAwQDBQUGAwMDBgUDAwAAAAAAAAAAAAAAAAAAAAAAEiQgHyQSEhgSEhIYEhISGBISEhgSEhIYEhISGBISEhgSEhIYEhISGBISJB8hAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAECAUFBAgICAYFCAgECAUFBAgICAYFCAgAAAAAAAAAAAAAAAAAAAAAAAAlJSMfJRgSGBgYEhgYGBIYGBgSGBgYEhgYGBIYGBgSGBgYEhgYGBIYGCUOIgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwQGBgMEBAQJBgYEAwQGBgMEBAQJBgQEAAAAAAAAAAAAAAAAAAAAAAAAGCQODiUkEhIYEhISGBISEhgSEhIYEhISGBISEhgSEhIYEhISGBISEhgkDiMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDBgUDAwQFBQUGAwMDBgUDAwQDBQUEAwAAAAAAAAAAAAAAAAAAAAAAABgkJCAfJBISGBISEhgSEhIYEhISGBISEhgSEhIYEhISGBISEhgSEhIYJCAhAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIBQYFCAgEBQUFBAgICAYFCAgECAUFBAgAAAAAAAAAAAAAAAAAAAAAAAASGCUfIx8lGBIYGBgSGBgYEhgYGBIYGBgSGBglEhgYGBIYGBgSGBgYEiUfIgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAYJBgQEAwYGBgMEBAYJBgYEAwQGBgkEAAAAAAAAAAAAAAAAAAAAAAAAEhIYJA4OJRISEhgSEhIYEhISGBISEhgSEhIYJBISGBISEhgSEhIYEhIkHyMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQFBQUGAwMFBgUFAwQFBQUGAwMFBgUFAwAAAAAAAAAAAAAAAAAAAAAAABISGCQgIR8kEhIYEhISGBISEhgSEhIYEhISGCQSEhgSEhIYEhISGBISJB8hAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBQUFBggIBQYFBQgEBQUFBggIBQYFBQgAAAAAAAAAAAAAAAAAAAAAAAAYGBIYJR8jHyUYEhgYGBIYGBgSGBgYEhgYGBIlGBgSGBgYEhgYGBIYGCUOIgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwYGBgkEBAYJBgYEAwYGBgkEBAYJBgYEAAAAAAAAAAAAAAAAAAAAAAAAGBISEiUOIyMfJBISGBISEhgSEhIYEhISGBISEiUSEhIYEhISGBISEhgkDiMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDBgUDAwQDBQUEAwMDBgUDAwQDBQUEAwAAAAAAAAAAAAAAAAAAAAAAABgSEhIYJCAhIiAkEhgSEhIYEhISGBISEhgSEhIlEhISGBISEhgSEhIYJCAhAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAQICAgECAgIBAgICAQICAgECAgIBAgAAAAAAAAAAAAAAAAAAAAAAAASGBgYEhglHw4iHyUSGBgYEhgYGBIYGBgSGBgYJBgYGBIYGBgSGBgYEiUfIgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEhIYEhISJSQOIyIOJBIYEhISGBISEhgSEhIYEiQSGBISEhgSEhIYEhIkHyMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABISGBISEhgSICAiISAkGBISEhgSEhIYEhISGBIkEhgSEhIYEhISGBISJB8hAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAYGBIYGBgSGCUfIyIiHyQYGBgSGBgYEhgYGBIYGCUSGBgYEhgYGBIYGCUOIgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAASGBISEhgSEhIYJA4jIiMOJBgSEhIYEhISGBISEhgkEhIYEhISGBISEhgkDiMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEhgSEhIYEhISGBIkIB8hICAlEhISGBISEhgSEhIYEiQSGBISEhgSEhIYJCAhAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABgSGBgYEhgYGBIYGCUOIiIfDiUYGBIYGBgSGBgYEhglGBIYGBgSGBgYEiUfIgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAASEhIYEhISGBISEhgSJA4iIw4OJRISEhgSEhIYEhISGCQSEhgSEhIYEhIkHyMAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEhISGBISEhgSEhIYEhIkHyEhIB8kEhIYEhISGBISEhgkEhIYEhISGBISJB8hAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEhgYGBIYGBgSGBgYEhgYJQ4iIiIOHyUYEhgYGBIYGBgSGCUYEhgYGBIYGCUOIgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABISGBISEhgSEhIYEhISGBIkDh8jIw4fJCQSGBISEhgSEhIYJBISGBISEhgkDiMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAASEhgSEhIYEhISGBISEhgSEiQfICEhHyAkJBgSEhIYEhISGCQSEhgSEhIYJCAhAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGBgSGBgYEhgYGBIYGBgSGBglJB8fIiMiHx8kGBgYEhgYGBIYJRgSGBgYEiUfIgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEhgSEhIYEhISGBISEhgSEhIYEiQkHw4jIyIODiQYEhISGBISEhgkEhIYEhIOHyMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABIYEhISGBISEhgSEhIYEhISGBISJCUgICEiISEgJSQSEhgSEhIYEiQSGBISICIhAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAYEhgYGBIYGBgSGBgYEhgYGBIYGBgkJR8fIyIiIg4lJRgSGBgYEhgYGBIYGB8jIgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAYEhISGBISEhgSEhIYEhISGBISEhgSEhIlDg4jIiMjDiUkEhIYEhISGBISEiUOIyMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGBISEhgSEhIYEhISGBISEhgSEhIYEhISJSQgICIhISEfICQSGBISEhgSEhIlICEhAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABIYGBgSGBgYEhgYGBIYGBgSGBgYEhgYGBIYJSUOHyIiIyIfJRIYGBgSGBgYJB8iIgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABISEhgSEhIYEhISGBISEhgSEhIYEhISGBISEhgkJA4fIyMjHw4kEhgSEhIYEiQOIiMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAASEhIYEhISGBISEhgSEhIYEhISGBISEhgSEhIYEiQkHyEhISIhICQYEhISGBIkICIhAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAASGBgYEhgYGCQlGBgSGBgYEhgYGBIYGBgSGBgYEhgYJSQfHyIjIiIfJBgYGBIYJR8jIgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAASEhIYEhISGBISEiUkJCQYEhISGBISEhgSEhIYEhISGBIkJB8OIyMiIw4kJRISEiUOIyMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEhISGBISEhgSEhIYEhISJSQkJBgSEhIYEhISGBISEhgSEhIlICAhIiEhIB8kEhIlICEhAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEhgYGBIYGBgSGBgYEhgYGBIYGBgkJSUYEhgYGBIYGBgSGBgYEiUfHyMiIiIjHyUlJB8iIgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEhISGBISEhgSEhIYEhISGBISEhgSEhIYJCQkGBISEhgSEhIYEhISJQ4jIyIjIyMfJCQOIiMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGBISEhgSEhIYEhISGBISEhgSEhIYEhISGBISEiUkEhIYEhISGBISEhgkICAiISEhIiAgICIhAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABIYGBgSGBgYEhgYGBIYGBgSGBgYEhgYGBIYGBgSGCUlJCUYGBIYGBgSGCUlDh8iIiMiHx8jIgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABISEhgSEhIYEhISGBISEhgSEhIYEhISGBISEhgSEhIYEhISJSQkEhgSEhIYJCQOHw4jIyIjDiMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAASEhIYEhISGBISEhgSEhIYEhISGBISEhgSEhIYEhISGBISEhgSEhIYEhISGBISJCUgICEiISEhAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAASGBgYEhgYGBIYGBgSGBgYEhgYGBIYGBgSGBgYEhgYGBIYGBgSGBgYEhgYGBIYGBgkJR8fIyIiIgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEhIYEhISGBISEhgSEhIYEhISGBISEhgSEhIYEhISGBISEhgSEhIYEhISGBISEhgSEiQlDg4jIiMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA" },    // 21: enderdragon/dragon.png
    { "QABAAB4AAAD/7ajMzIPVlXrooHTyuoaXQyKtVTKHh1fJgmV6JiG6ZkWhPjjCwnT/gID///9TKxohHhyNNQ2ESzOiWTprOSQ6Ggz12ip2Kw3/5bXeihxgIwo8OS5lXEMAAAABAgAAAAMEBQQFBAUFBAMGBgYGBgYGBgYGAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBAAAEBQUEBQQFBQQEBgYHBwcHBwcGBgAAAAAFBQUFCAcHCAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgICAgAABAUFBAUFBQUEBAYHBwcHBwcHBwYAAAAEBQUFBQQHBwcHAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQFBQQFBQUFBQQGBwcHBwcHBwcGAAAACQoEBAoJBwcHBwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQIAAAAEBQUFBQUFBQUEBgcHBwcHBwcHBgAAAAsMBAQMCwcHBwcAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAQAABAUFBAUFBQUFBAYHBwcHBwcHBwYAAAAHDQkJDQcHBwcHAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAgIAAAQFBQUFBQQEBQQGBwcLCwsLBwcGAAAAAAAAAAAAAAAAAAAABQcAAAAAAAAAAAAABQcAAAAAAAAAAAAAAAAAAAAEBQUFBQUFBQQEBgcLCwsLCwsHBgAAAAAAAAAAAAAAAAAAAAUHAAAAAAAAAAAAAAUHAAAAAAAAAAkDAwQEBQUEBAUEBQUEBAUFBAQFBQQEBAMJAwMEBQUEBQQDAwAAAAAAAAAFBwAAAAAAAAAAAAAFBwAAAAAAAAAJAwMDAwQDBAUEBAQEBAQEBAUEBAQEAwMDCQMEBAUEBAUEAwMAAAAAAAAABQcODg4AAAAAAAAABQcODg4AAAAACwMDAwsHAwMFBQUEBAQEBQUFAwMHCwMDAwsJAwQEBQQEAwMJAAAABAkJCwkECQkLCQAABAkJCwkECQkLCQAAAAsJAwMLBgcDAwkPCQQECQ8JAwMHBgsDAwkLCQMDBAMEAwQDCQAAAAQDAwkJBAMDCQkAAAQDAwkJBAMDCQkAAAALCwMDCwYLAwQECwYGBgYLBAQDCwYLAwMLCwkJAwQEAwMDCQkAAAAFAwMEBAUDAwQEAAAFAwMEBAUDAwQEAAAABgcLAwsLAwMDCwkGBgYGCQsDAwMLCwMLBwYLCQkDAwkJCQkLAAAABQQDBAQFBAMEBAAABQQDBAQFBAMEBAAAAAYGBwsJAwMDCQsGBgYGBgYLCQkDAwkLBwYGBgcLCwkJCwsHBgAAAAUFBAQEBQUEBAQAAAUFBAQEBQUEBAQAAAAGBgYGBwcJCwsHBgYGBgYGBwsLCQcHBgYGBgYGBgcHBwcGBgYAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBARERERAAAAAAAAAAADAwMDAwMDAwcLAwMSEgMDAAAAAAAAAAATExMUEREREQAAAAAAAAAAAAAAAAAAAAAQEBAQEREREQAAAAAAAAAAAwMDAwsDAwMGCwcDEgMSAwAAAAAAAAAAFBMUExEREREAAAAAAAAAAAAAAAAAAAAAEBAQEBEREREAAAAAAAAAAAMDCwsHAwsDEgcSAwMDEhIAAAAAAAAAABMUExQRERERAAAAAAAAAAAAAAAAAAAAABAQEBARERERAAAAAAAAAAALCwsLCwMHAxISBwsDAwMDAAAAAAAAAAAUFBQUEREREQAAAAAAAAAAAAAAABMTExUVExUQExMTExMTExUVFRUVFQsLCQkLFRUVFRUVFQcLCwsHEhUVFBQUFBQTFBMUFBQUFBMVAAAAAAAAAAATFRUVFBQTFRUVFRUVFBQTFRUVFRUTBAQFFRMVFRUUFBQVBwsHEhUVFRMTFBQTExUTFBQUExUVFQAAAAAAAAAAEBAQEBQTExUQEBAQFRQVExUVFRUTFBAEBBQUFBUVFBQUFBQVEhUTExUVExMTExUVFRMTExUVFRUAAAAAAAAAABAQEBAVExUQEBAQEBAVExAVFRUUFBQUFAkUFBMVFRQUExQTFBMUFBULCwkJCQkJCwsLCwsLCwsLAAAAAAAAAAAQCwsQEBAQCxALCxAQEBAQFRUVFRQUFBMUExMUFRUVFBMTFBMUExUVCwkJBAQECQkDCwkDCQMDCQAAAAAAAAAACwkJCwsJCQkLCQkLCQkLCxUVFRUVExMVExMVExUVFRUVExMTExUTFQsJCQQEBAQDAwsJAwMDAwMAAAAAAAAAAAkDBAMJAwQEBAkDAwMJCwkVFRUVEBAVExAVExUVFRUVExUTFRMTFRUJAwQDCQMEBAQJAwMDCQkJAAAAAAAAAAALCwkEBAQEAwMLCQMDAwMDEBAQEBAWEBAWFxYQEBAQEBAQFRAVFRAQCwsJBAQEBAMDCwkDAwMDAwAAAAAAAAAACQMEAwkDBAQECQMDAwsLCRgYGBgYGBcZFxoYGBgYGBgYGxcYGxcbGAkDBAMJAwQEBAkDAwMJCQkAAAAAAAAAAAMJAwQJCQMDAwQEAwkLCQMQEBAQEBAaFhAWFhAQEBAQEBAaFhAaFhADCQMECQkDCQMEBAMJCQkDAAAAAAAAAAADAwQEBAQEBAQEAwMDAwMDFRUVFRATFRMVEBATFRUVFRUTFRMVExMVAwMEBAQEBAMDCQkJAwMDAwAAAAAAAAAAERERHBwRHRwREREcHBERERAQEBAVEBMVEBATExAQEBAQFRAVEBAVEBERERwcER0cERERHBwREREAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBARERERAAAAAAAAAAATExMUEREREQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAQEREREQAAAAAAAAAAFBMUExEREREAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAQEBEREREAAAAAAAAAABMUExQRERERAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBARERERAAAAAAAAAAAUFBQUEREREQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABMTExUVExUQExMTExMTExUVFBQUFBQTFBMUFBQUFBMVAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAATFRUVFBQTFRUVFRUVFBQTFRMTFBQTExUTFBQUExUVFQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAQEBQTExUQEBAQFRQVExUVExMTExUVFRMTExUVFRUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBAVExUQEBAQEBAVExALCwkJCQkJCwsLCwsLCwsLAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQCwsQEBAQCxALCxAQEBAQCwkJBAQECQkDCwkDCQMDCQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACwkJCwsJCQkLCQkLCQkLCwsJCQQEBAQDAwsJAwMDAwMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAkDBAMJAwQEBAkDAwMJCwkJAwQDCQMEBAQJAwMDCQkJAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAALCwkEBAQEAwMLCQMDAwMDCwsJBAQEBAMDCwkDAwMDAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACQMEAwkDBAQECQMDAwsLCQkDBAMJAwQEBAkDAwMJCQkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMJAwQJCQMDAwQEAwkLCQMDCQMECQkDCQMEBAMJCQkDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADAwQEBAQEBAQEAwMDAwMDAwMEBAQEBAMDCQkJAwMDAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAERERHBwRHRwREREcHBERERERERwcER0cERERHBwREREAAAAAAAAAAAAAAAAAAAAA", 0, 0, 0, 0, 0 },    // 22: piglin/piglin.png
    { "gABAABMAAADJgmXVlXqlY1C7cluVW0rooHRgZGX///9FS07//67YtmMhLDXl2pV+goHcxHMhHhw8OS5lXEMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQICAgICAwMDAwMDAAAAAAAAAAAAAAQEAgICBAQCAgQEBAICAgQDBAMDAwMDBQUDAwMDAwQDAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEAQICBAECAgEEBAQEBAMFBQUFBQUFAwQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABBgYGAgYDBQUFBQUAAAAAAAAAAAAABAQCAgICAgYCAgICAgYGAgMEBAQDBQUFBQUFAwMEBAMAAAAAAAAAAAAAAAAAAAAAAAAAAAACBAEBAgIBAgICAQEEAgQEBQMFBQUFBQMDBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQGBgIBAgMFBQUFBQAAAAAAAAAAAAAEAgYGAgYGBgYCAgYCBgYEAwQDAwMDBQUFAwMEAwMEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAYGAgICBgIBAgICAgYGBAQFBQUFBQUFBQQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQBBAQBAwMDAwMDAAAAAAAAAAAAAAYCBgYGBgYGBgYGBgICAgYDBAQEBAMDAwUFAwMEBAMDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgYBAgIGAgIGAgIBBgIEBAQDBQUDBQMDBAQDAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAQEBAQEAwMDAwMDAwMEBAQEAAAAAAAABgICBgYGBgYGBgYGBgICBgMDBAMDBQUFBQUFAwMDBAMAAAAAAAAAAAAAAAAAAAAAAAAAAAABAgECAgIGAgICAgECAQEEBAUDBQUFBQMEAwMEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAgICAQMDAwMDAwAAAAAAAAAAAAAGBgYGBgYGBgYGAgYGBgYGAwQEAwUFBQUFBQMDAwQEAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAQBBAECAgYGAgIBBAEEBAQEBAMDBQUFAwMEBAEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABgIGBgYBBQUFBQUDAAAAAAAAAAAAAAYGBgYGBgYGBwYGBgYGBgYDBAMFBQMFBQUFBQUFAwMDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwMEAQIGBgYGAgEEAwMBBAMEBQUFBQUFAwQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAQIGBgQFBQUFBQMAAAAAAAAAAAAABgYGBgIGBgIGBgYGBgYGBgQDAwMDAwUFBQUDAwMDBAMAAAAAAAAAAAAAAAAAAAAAAAAAAAAICAMBAQIGBgIBAQMICAEEAwQFAwUDBQMDAwQBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEEBAEEBAMDAwMDAwAAAAAAAAAAAAAGBgYGBgYGBwIGBgYCBgYGAwQEBAMDBQUFBQUDBAMEAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAgIAgYCBgYGBgIGAggIAQQDBAUFBQMDBQMEBAEAAAAAAAAAAAAAAAAAAAAAAAAAAAADAwMDAwMEBAQEBAQEBAQEBAQDAwAAAAAAAAYGBgYCBgYCAQYGBgIGBgYDBAQEAwMDBQUFBQUDBAMDAAAAAAAAAAAAAAAAAAAAAAAAAAAABgYGAgIGBgYGAgIGBgYEBAMDBQMFBQMDBAQEAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABgYGBgIGBgIJAgYCAgYGBgMEAwMDBQUFBQMDBQUFBAMAAAAAAAAAAAAAAAAAAAAAAAAAAAAGBgIBAQICAgIBAQIGBgEEBAMDAwUFAwQDBAQBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGBgYCAgYGCQICBgICBgYGAwQDBQUFBQUFBQUFBQMEAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAMCAQECBgYGBgIBAQQDAQQDAwUDAwUDBAQDBAEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAoKCwsAAAAAAAoKCwsAAAAAAAAAAAAAAAIGBgICBgYHCQYGBgIGBgYEBAQDAwUFBQUFBQUDAwQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwMBAgECAgIBAQIBAwMBBAMDAwMDAwMEBAMEAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACgoLCwAAAAAACgoLCwAAAAAAAAAAAAAABgYGAQIGBgkHBgYCAgYGBgMEBAMDAwUFBQMDAwQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAADAwEBAgYGBgYCAQEDAwEBBAMDAwUDAwQDBAQBAAAAAAAAAAAAAAAAAAAAAAAAAAAACgoKCgoKCgoACgoKCgoKCgoAAAAAAAAAAAAGBgICAgYHDAkGBgECAgYGAwQDBQUFBQUFAwMEAwMEAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAMEAgIGBgYGBgYCAgIDAQQBBAMDAwMDAwMDAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAKCgoKCgoKCgAKCgoKCgoKCgAAAAAAAAAAAAICAgECAgYJDAYCAgIBAgIDBAMDAwUFAwMFBQUDBAQDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwQEBAQBAQEBBAQEBAMBAQEDAwQDAwQEAwQBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAoNCg0KCg0KAAoNCg0KCg0KAAAAAAAAAAAABgYCAQEGBgwJBwYCAQIGBgMEAwMFBQUFBQUFBQUFAwQAAAAAAAAAAAAAAAAAAAAAAAAAAAAEAgECBgYGBgYGAgEEBAEEAQQEBAMEBAEDAwEBAAAAAAAAAAAAAAAAAAAAAAAAAAAACg0KDQoKDQ0ACg0KDQoKDQ0AAAAAAAAAAAAGAgIBAQ4GDAwCAgEBAgIGAwQDAwMFBQUFBQMFBQMEAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAMBAQEBAQEBAQEBAQEDAQEBBAQBAQEEBAQBBAEAAAAAAAAAAAAAAAAAAAAAAAAAAAAKDQ0NDQoPDQAKDQ0NDQoPDQAAAAAAAAAAAAYGAQEHBwkMDAIGDgECBgYDAwMDBQUFBQUFBQUDAwQDAAAAAAAAAAAAAAAAAAAAAAAAAAAABAICBgYGBgYGBgYCAgQBAQEBAQEBAQEBAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAA8NDQ0PDQ8PAA8NDQ0PDQ8PAAAAAAAAAAAABgYBAQIHCQwMCQcHAQEGAgMDBQUDBQUFBQUDAwMEBAMAAAEEAwMDBAQBAgIGBAYGBAQBAQYGBgYGBgIGBgIBAQECBgYBAQQEBgYEBgICAQQEAwMDBAEBAgICAgICAgICAgIBAQAADw0PDQ8NDw8ADw0PDQ8NDw8AAAAAAAAAAAAGBgEBBgYHDAwJBwYBAQYGAwUFBQUFAwUFBQMDBAQEBAAAAQQDAwMEAQECAgIEAgIEBAEEAgIBAQECBgYGAQUFBQEGAgQBBAQCAgQCAgIBAQQDAwMEAQEBAQICAgICAgIBAQEBAAAPDw8PCw8PCwAPDw8PCw8PCwAAAAAAAAAAAAYGAQEOBgkMDAcGDgEBBgYDAwMDAwMDAwUFBQUEBAQEAAAEBAMDAwQBBAECAgQGAgQBAgQBAgEFBQECBgYBBQUDAgIBBAIBBAIGBAICAQQBBAMDAwQEBAQEAQQBAQEBBAEEBAQAAAsPDw8LDwsLAAsPDw8LDwsLAAAAAAAAAAAABgIBAg4HCQwMCQcOAgECBgMEAwUFBQUFBQUFBQUDBAMAAAQDAwMDBAQEBAECBAEBAwICAwECAgMFAQICAgEDAwMCAgEDAgIDAQEEAgEEBAQEAwMDAwQDBAQEAQEBBAQEBAEEAwAACw8LCwsPCwsACw8LCwsPCwsAAAAAAAAAAAAGAgECBwkJDAwJCQ4CAQIGAwMDAwUFBQUFAwMDBQUDAwAAAwMDBAQEBAQEAwQDBAEDAgEDAwQCBgYCBAEBBAYGBgIEAwMBAgMBBAMEAwQEBAQEBAMDAwQDBAMDAwQDAwQEBAMDAAALCwsLCwsLCwALCwsLCwsLCwAAAAAAAAAAAAEBAgIGDgkMDAkOBgICAQEDBAMFBQUFBQUFBQUFAwQDAAADAwMDAwMDAwMDAwMDAwMEAwMDAwQEAwMDBAQEAwMEBAMDAwMEAwMDAwMDAwMDAwMDAwMDAwMDAwMDAwMDAwMDAwMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQECAgICBwwMBwICAgYBAQQEBAMDAwMDBQUFBQUDBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQIBBgYGBgYGBgYGBgYGBgYGBgYGAgIGAQEBAgYCAgEEBAQBAQIGBgECAQEGAgIGBgYGBgYGBgYGBgYGBgYGBgYBAgECBgYGAgIBAQICAQIGBgYCAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQIBAgIGBgYGBgYGAgYGBgYCBgYCBgYBAQEBBgYCAQQEBAQEAQICAgEBAQYGAgYGAgYGBgYCBgYGBgYGBgICAQIBAQIGBgYCAQQEBAEBAgYGBgIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEEAQICBgYCBgYGBgYGBgYGBgYCAgYGAQECAQICAgEBBAQEBAQBAgIGAgIBAQYGAgIGBgYGBgYGBgYGBgIGBgICAQQBAgYGBgEEAwMDBAEBAgYGAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQIBAgEGBgYGBgYGBgYGAgYGAgIGBgEBAQEBAgQEBAMDAwMDAwMEBAICAQEBAQYGAgIGBgIGBgYGBgYGBgYGAQIBAgEBBgYCAQMEAQEDBAEBBgYBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAgIBAQIGBgYGBgYGBgYGBgICBgYBAgIBAQYCBAQEAwMDAwMDAwQEAgEBAQICAQYGAgIGBgYGBgYGBgYGBgIBAQICAQEBAgEEAwQBBAMEAQICAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQBAgYBAQIGBgYCBgYGBgYCAgYGAQECAQECAgEEAwMDAwMDAwMDBAQBAQIBAQIBAQYGAgIGBgYGBgIGBgYCAQEGAgEEAQECAgQDAQMDBAQBAgIBBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwQBBgYBAQEGBgYCAgICAgIBAgEBAQEBBgIBAQMDBQUFBQUFBQUDAwQBAgYBAQEBAQIBAgICAgICBgYGAQEBBgYBBAMBBAICBAMBBAQEAQQBAQQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEAQQBBgIBAQIBAgIBAgIGBgYBAQQEBAYCBAEEAwMFBQUFBQUFBQMDBAQEAgYEBAQBAQYGBgICAQICAQIBAQIGAQQBBAMEBAEEBAMDAwQBAQEEBAMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQBBAQCBgIBAQEBAgIGBgYCAQEEBAMBAgQEBAQDAwMDBQUFBQMDAwMEBAQEAgEDBAQBAQIGBgYCAgEBAQECBgIEBAEEAwQEAQEEBAQEBAEBBAQEAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwEBBAQBAgICAQEBAQEBAQEEBAMDBAEEBAEDBAQEAwMDAwMDAwMDBAQDAQQEAQQDAwQEAQEBAQEBAQECAgIBBAQBAQMDAwQEBAQEBAQEBAQEBAMDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAFBAEBBAQEAQICAgIEBAQEBAQDAwMDBAQBBAMEBAMEAwMDAwMDAwQEBAQEAQQEAwMDAwQEBAQEBAICAgIBBAQEAQEEBQMDAwMEBAQEBAQEBAMDAwMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDAwEBAQMEBAMDAwMDAwMDAwMDBAEBAQMFAwQEBAQEBAMDBAQEBAQDAwUDAQEBBAMDAwMDAwMDAwMDBAQDAQEBAwMDAwUDAwMDAwMDAwMDAwUDBQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABQUDAwQEAQEBBAMEAwMEBAEEAQEBAQEDBQUFBAQDAwQEBAMDBAMEAwMFBQUDAQEBAQEEAQQEAwMEAwQBAQEEBAMDBQUFAwMFAwMFAwMFBQUDAwUFAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAFBQUFBQUFBQUFBQUFBQUFBQUFBQMFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQMFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAUFBQUFBRAQEBAQEAAAAAAAAAAAAAAAAAAFBQUFBQUQEBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABQUFBQUFEBAQEBAQAAAAAAAAAAAAAAAAAAUFBQUFBRAQEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAFBQUFBQUQEBAQEBAAAAAAAAAAAAAAAAAABQUFBQUFEBAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAUDAwMDEBAQEBAAAAAAAAAAAAAAAAUDAwMDEBAQEBAAAAAAAAAAAAAAAAUFBQUDAxAQEBAQEAAAAAAAAAAAAAAAAAAFBQUDAwMQEBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABQMDAwMQEBAQEAAAAAAAAAAAAAAABQMDAwMQEBAQEAAAAAAAAAAAAAAABQUFBQMDEBAQEBAQAAAAAAAAAAAAAAAAAAUFAwMDAxAQEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAFAwMDAxAQEBAQAAAAAAAAAAAAAAAFAwMDAxAQEBAQAAAAAAAAAAAAAAAFBQUFAwMQEBAQEBAAAAAAAAAAAAAAAAAABQUDAwMDEBAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAUDAwMDEBAQEBAAAAAAAAAAAAAAAAUDAwMDEBAQEBAAAAAAAAMDAwMDAwMDAwMDAwMDAwMDAwMDAwMDAwADAwMDAwMDAwMDAwMDAwMDAwMDAwMDAwMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABQMDAwMQEBAQEAAAAAAAAAAAAAAABQMFAwMQEBAQEAAAAAAAAwMDAwMDAwMDAwMDAwMDAwMDAwMDAwMDAAMDAwMDAwMDAwMDAwMDAwMDAwMDAwMDAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABQUFBQUFAwMDAwMFBQUFBQUFBQMABQMDBQMFBQUFBQMFBQUDAwUFBQUEAwMDAwMDAwMDAwMEAwMDBAQEAwMEBAQABAQEBAMDAwMEAwQDAwMDAwMEBAMDAwMEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAFAwMDAwMDAwMDAwMDAwUFBQMDAwAFAwMDAwMDAwMDAwMDAwMDAwMDBQQDAQQDBAQEAwMEAwQDAwMBBAMDAQQDAwAEBAEBBAMEBAEEBAQDBAMDBAQEAwMDAwMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAQEAwMEAwMEAwMEBAUDBAQEAAQEBAQEAwQEBAEBAQMEBAUDBAEEAwQDAQEBBAEDBAEEBAEDAQEBAwEEBAMDAAMEAQEEBAEBAQIEAQEEBAEEBAEBBAMDAwAAAAAAAAAAAAAMDg4AAAAADg4ODgAAAAAODgwAAAAAAAAAAAAABAEBAQQEBAQBAQEEAQEEBAEBAQQABAICAQECAgECBgICAQICBgEBAQEBBAICAwIBBAQBAgEBAgQCBAQBAgQCBAEAAQQBBAIBAQEGBgIDAwIEAgEEBAYBAQQBAAAAAAAADA4OAAwJBwAODgAMDg4MAA4OAAcJDAAODgwAAAAAAAABAgYGAgEBAQICAQEBAQEBAQIGAgABAgICBgICAgYGAgYGBgYGBgIGAQIBAgYCAQIEAQICBgECAgYCBAECAQICAgACAQECBgECAgYGAwQBBgYCAQQBAgIBAgIAAAAAAAAMDA4ADg4HAAwOAAwHBwwADgwABw4OAA4MDAAAAAAAAAIBBgIGAgYGBgIGBgICBgEBAgYGAAIBBgICAgYCBgIGBgIGBgYGAgIGBgYEAgYCBgIGAgYGAgYGAgQCBgYCBgIGAAICBgYGBgIGBAMEBgIGBgYEAgIGBgEGBgAAAAcHDAcMBwAMDgkMDAcADAkJDAAHDAwJDgwABwwHDAcHAAAAAgIGBgYCBgIGAgYGBgYGAgICBgYAAgIGBgYCBgYGBgYGBgIGAgICBgIGAgYCBgYGBgYGBgYGBgYGAgYGAgYCBgYAAgYGBgYCBgYGAgIBAgYGBgIGBgYGBgIGAAAADAcACQwHAAwOBwwMBwkHBwcHCQcMDAcODAAHDAkABwwAAAACBgYGAgYCBgYGAgIGBgIBAgYCAQACBgYGAgICBgYGAgYCAgIBAgYGBgICAgYGAgYCBgYGAgIGAgYGAgICAgYCAgACAgICAQYCAgECBgECAQIGBgYGBgICAgIHBwAMBwAODgkADAcJDAwJDAcJCQcMCQwMCQcMAAkODgAHDAAHBwIBAQEBAgECAgIBAQECAgEBAQEBAAIBAgICAgECAgIBAgEBAgEBAQECAQIBAQICAgIGAgIBAgECAQEBAQEBAQEBAAECAQEBAgIBAQEBAQEBAQEBAgIBAQEBAQwHAAwHAAwOBwAMBwkODgcMBwkJBwwHDg4JBwwABw4MAAcMAAcMAwQDAwQBAwEEAwMEBAEBBAMDAwMAAwQDAwQBAwEEAwMEBAQDBAMDAwMDAwMEBAEBBAQEAwMDAwMEBAEBBAMDAwQAAwMDBAQBAQQEBAMDAwMDBAQBAQQDAwMEDAcADAkADAcJAAwJCQwOCQwJDAwJDAkODAkJDAAJBwwACQwABwwQEBAREREREhARERAQEBAQEBAQEAAQEBAREREREhARERAQEBAQEBAQEBERERERERESEhESEREREREREREREREREQAREREREREREhIREhEREREREREREREREREMCQAMCQAMCQwADAkMDAcMDAkMDAkMDAcMDAkMAAwJDAAJDAAJDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAQEBARERESEBERERAQEBAQEBAQEBAQABAQEBAQEREREhAREREQEBAQEBAQEBAQEAwJAAwJAAwJDAAMDAwMCQwMDAwMDAwMCQwMDAwADAkMAAkMAAkMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA==", 0, 0, 0, 0, 0 },    // 23: hoglin/hoglin.png
    { "QACAABYAAACuPj6ILS95KCtsJCZHPj9PGhulNjmPMDJvaG/24L+9RERdVl2cNDbNqIb//fw1LS0kHyCzU1BNSU0XERH34sUAAAAAAAAAAAAAAAAAAAAAAQEBAgIBAQEBAQICAQEBAQMDBAQEBAMDBQQEBAQEAwYAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBBwICAQEBAQEIBwEBCQEEBAQEBAQEBAQEBAQEBAMDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABCgIBBwEBAQEBBwcBAQEBAwQEBAYGBgYGBgYGBAQEAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQIHCwcBAQEBAQcBAQEBAQMEBAYGBgYGBgYGBgYEBAMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwBAQsHAQEBAQEBAQcBAQEDBAQGBgYGBgYGBgYGBAQDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAJCQEBAQsHAQEBAQEHAQEBBAQEBgYGBgYGBgYGBgQEAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACQkBAQENBwEBAQEHBwEBAQUEBAQGBgYGBgYGBgQEBAMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAkJAQEHDQEBAQEBAQEBAQcFBQQGBgYGBgYGBgYGBAQDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBAQcBAQEBAQEBAQEHBQUEBgYGBgYGBgYGBAQEAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEHBwEBAQEBAQEBAQEBAQUFBAYGBgYGBgYGBgYEBAMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBBwEBAQEBAQEBAQEHAQEFBAQGBgYGBgYGBgYGBAQDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACDQEBAQsLAQEBAQEHDQsBBAQEBAYGBAYGBgYGBAQEAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADgIBAQEHCwEBAQEBBwIBAQQEBAQEBAQEBAQEBAQEBAMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA4CAQEBBw0HAQEBAQcBCQkEBAQEBAQEBAQEBAUEBAQDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBAQEHAQEBAQEJCQkJAwQDAwQEAwQEAwQEAwMDAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBCwsLCwsBCwELCQkJDAMCAgICAgICAgICAgICAgMAAAAAAAAAAAAAAAAAAAAABwcHBwwMDAwHBwcHDg4CBwcHAQEBBwEBAQEBAQwMDAQHBwcHBwcHAwcHBwcHBwcEDg0HBwIEBwcHBwcCBAcHDQ0NDQ0EBAwMDQ0NCwICDQ0NBw0NBwcHDQ0NBw0NBAQHDQ0NDQ0NAgQDCAIIDQgNDQsCAgIIBAgICAIIAgQCAgICAgICAgIEBAIEBAILCwINAg0CDQ0NBwcNDQ0NDQ0NDQ0CDQ0CBAQCAgIIAggCCAICAggCAgMIAgICAgMEAwICAgICAgICAgICAwYGBgQDAwgNDQ0NDQ0NDQ0NCA0IDQIDBAQEBAQDAgICAgICAgIDAwICAgIEAggCAgICBAICAgMCAgICAgIEAgICAgICAgICAgINDQcNDQ0NDQ0IDQICAgICAgICAgINCAIIAgIEBgQEAwMCAwgCAgICAgMDAgQEAwICAgICDQICAgICAgIEAwICAg0NDQ0NDQ0NAgICAwQEAwQDAwQEBgMIAggCAgICAgICAgMCAgICAgIDAgMCAgMDAgIDBAQEBAMDAwMECAgNDQ0NBwcHBwcHDQ0NDQ0IAgICAggIAgMEBAQEAwICAgICAgICAgICAgMCAwMCAgICAgIEBAQDBAMDAgMCAg0NDQcHBwcHBwcHBwcHBw0NDQICAgICAgICCA0NDQ0IAgICAgIDAwMDAwMCAwMCAgICAgICAg0NDQgCAgICAgIBCwsBBwcHBwEHAQcHBwELCwEIAgIIAgICAgICCAgICAICBQICCAIDAwMCAwIDAwICAgQDAgICAgICAgICAgICBAIPAAcHAQELCwEHAQcADwIEAgICAgICAgICAgICAgMCAgICAgICAggCAgICAwMCAgICAwICAgICAgICAgICAgINBw0BCwELCwsLAQsBDQcNAgQCAgIEBgYGBAMEAgICAgIDAwMNAgICAgYCAgIDAwICAgIDAwMDAgIEBgQCAgINDQEBBgYGBgYGBgYGBgEBDQ0CAgIEBAQEBAQEAwMDAgMDAgICDQICAgIOAgICAgIDAwMDAwICAgwMDAQEAwICDQEGBgQCAgQCAgQCAgQGBgENAgIDAgMICAgICAICAgICAgICAgICAgICAgICAgICAgICAgICAgIFBQUMAgIDAg0GBA0NBw0HBwcHBw0NDQIGDQICAgICAgICAgICAgICAgICAgICAgICAgICAgICAgIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGBgYGBQUFBQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBBARERAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAQQEREQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAoKAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAQEEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACgoKAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADAwMCAwICAgMDAwMEBAQEAAAAAAAAAAAAAAAAAAAAAAESDg4KCgoAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwMDAwICAgIDAwMDBAMEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDAwMCDA0NAwMGBgQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADAwUDDQwMDQMDDgYEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwMDAg0MCQICAwIDBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAADgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDAwMDDAkNAwMDAwMEBAMAAAAAAAAAAAAAAAAAAAAAAAAODgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADAwMMCQMDDQwFAwMEBAQEAAAAAAAAAAAAAAAAAAAAAAEODgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEAMFDAkDDQkMBQMFBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDBQwMDQ0MDAUDAwQDBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACgAAAAAAAAAAAAAAAAAAAAAAAAAAAAADAwMQBRAQDBMQEAMEBAUFAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAoKCgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwMQDAwFBRAQDBMDBAQFBQAAAAAAAAAAAAAAAAAAAAABEg4SDgoKAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAUTEAUFBQkMEAwTEAUFEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAFBREREAwMDAUTExAFBRAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABRAQEAUJCQwFBQUQBREFBQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAMDBATCQkMBQUFERAQBQUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAOAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAARDAwFEwkJDAUQEREREAUFAAAAAAAAAAAAAAAAAAAAAAAAAAAADg4OAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAFAwMBQwJDAwFEREUEREQEAAAAAAAAAAAAAAAAAAAAAABDhIODg4AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAYGBgYFBQUFAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAQEEBEREAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAoKAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBBARERAAAAAAAAAAAAAAAAAAAAAAAAAAAAESDg4OFQoKAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAQQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDAwMCAgIDAgMDAwQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADAwMDAgICAgMDAwMEBAMEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABgYDAw0NDAIDAwMDBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAYOAwMNDAwNAwUDAwQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADAgMCAgkMDQIDAwMEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwMDAw0JDAMDAwMDAwQEAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDBQwNAwMJDAMDAwQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAFAwUMCQ0DCQwFAxAEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwMFDAwNDQwMBQMDBAQDBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMQEBMMEBAFEAMDAwUFBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA4AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADEwwQEAUFDAwQAwMFBQQEAAAAAAAAAAAAAAAAAAAAAAAAAAAADgoAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBMMEAwJBQUFEBMFEBAFBQAAAAAAAAAAAAAAAAAAAAABDhIKCgoAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABATEwUMDAwQEREFBRAQBQUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQBQUFDAkJBRAQEAUFBREFAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEQUFBQwJCRMQDAwQBQUQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAKAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABEREAUMCQkTBQwMEQUFEBEAAAAAAAAAAAAAAAAAAAAAAAAAAAoKAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAUEREFDAwJDAUMDBQQEBERAAAAAAAAAAAAAAAAAAAAAAEOFQoOAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA==", 0, 0, 0, 0, 0 },    // 24: strider/strider.png
    { "QABAABwAAACei2CwmGTJrXBLQjFSSDXTuH1GPSxZUDvmzJRdVUNqXUqCdFV5cGFsZFQZGRlENyAzKhknJyc7Lxu/pW4pIhc+Mh1YTjxiV0IjHRM6Lxw6MB4AAAAAAAAAAAECAQMBAgEBBAUFBQUFBQQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADAgYGAwIBAgUEBAQEBAQFAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABgMBAgYGAQIEBAcHBwcEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAYCBQEDBgIDBAQHBwcHBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADCAgBAgkDAwUEBwcHBwQFAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQUIBgIJBgIFBAcHBwcEBQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIDAQYGCQYBCAUEBAQEBQgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADCAIDBgYCAQgIBQUFBQgIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIDBgYJCQYDAggKAgIGBgMDBgkJBgYDAwMCAQMJAgIDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGBgIJBgIBAgEKCwoKDAICAwECBgkCBgkJBgEGCQkDBgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABgkDBgIBBAUICwsNDg4LBQQCAQIGBQEGCQYDBgYJBgkAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAkJAgMBBAgICwoODg4LCgsICAQBAwYDAwYGCQkGAwYJAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAwQDBAUFCAoPDw4LDw8KCAUFBQIDAwIDAgYJAwIDAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQIFCAgICAUICwsHBwsLCAUICAgFAQIBAgIDAgICAgIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEFBAcFCAUEBQgEBQUHCAUEBQgFBwQFAQEBAgIBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAgIBQUIBQQEBwcEBwUFBQgFBQgIBAQEBAEBAQEEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAREBESEhISAAAAAAAAAAAJBwcHBwcHCRMTExMTExMTAAAAAAAAAAAUBhQUBQsKCAAAAAAAAAAAAAAAAAAAAAAREBEQEhISEgAAAAAAAAAACQcHBwcHBwkTExMTExMTEwAAAAAAAAAABgYGBgoIBAoAAAAAAAAAAAAAAAAAAAAAERAQEBISEhIAAAAAAAAAAAkHBwcHBwcJExMTExMTExMAAAAAAAAAAAYBFAYIBAQFAAAAAAAAAAAAAAAAAAAAABARERESEhISAAAAAAAAAAAJBwcHBwcHCRMTExMTExMTAAAAAAAAAAAUCwsUBQUICAAAAAAAAAAAAAAAABURExETEBATERMTERMTExMMDAwCARQECAUEBgMCDAwMAQIGAgYUFAIBFBQBFAsOFBQUBgYUBgYUAAAAAAAAAAARExMTFhAQFhETExMRExMTDAwBAhQDFAQEAwkGAgwBDAECFAYGAgYUFBQCFBQBCxQCAgYUAhQGAgAAAAAAAAAAExMTExYWEBARExMTERMREQwBARQGCQMBAQYJBhQBAQwBFBQGFAECFAIBFxQCFAICAQIUAgECFAIAAAAAAAAAABETExEQExAQERMRExURERUMAQEUBgkJAgEJCQMUAQEMARQGFAIOCwIBFxgXARQUAQECAQEKAQIBAAAAAAAAAAAVExMREBMQFhUTEREVFRUVDAEBAgMJCRQBCQYUFAEBDAEUBgIBDg4BBQUFBQsLCwsFBQUFCwoKCgAAAAAAAAAAGRETFRYRExYVEREVExEVEQwBAQIUCQYDAgYUAwIBAQwBAhQCAgILFAgICAQOCw4LBQQICAsOCwsAAAAAAAAAABkVERkTEREWFREVFRMTExEMAQECAgYGAQMGBhQCAQEMAQIBAhQBBhQFCAgECwoOCggECAULCg4LAAAAAAAAAAATFREZExEXExUZFRkVExEVDAwBFAIGAwsDBgMCFAEBDAEOARQGAhQCBAgFBQsLDgoIBQgECwsODgAAAAAAAAAAERkVGRMXCxEVGRkZGRUZGQwMARQBBg4LAxQGARQBDAwBDgsGBgICAQQIBAgLDg4LCAgIBAsODg4AAAAAAAAAABcXFRkRDg4RGRkXFwsLCwsMDAwCAQMLDhQBBgYUDAwMAQ4LBhQUAgIFCAQIDg4LDgUIBQUOCw4OAAAAAAAAAAAYFxcXCwsOCxcXGBgODg4LERERERoaEBoaEAMGARERERobGwIUARsaCAgECAsOCgsEBQQIDgoOCwAAAAAAAAAAGBgYGBgOGA4YGBgYDg4ODhETExEQGhARGhAbAxMTExMQEBAbAhAQEAgIBQgKDgsKBAgFCAsKCwoAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", 0, 0, 0, 0, 0 },    // 25: zombie/husk.png
    { "QAAgAAkAAACDlZSsur2crqzF1tWUpaTm8vZqgYOstrQAAAAAAAAAAAEBAQEBAQEBAQEBAQEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAgMCAgQCAQEAAAAAAAABAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgIEAwIEAgIBAAAAAAAAAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICBAUEBQMCAQAAAAAAAAEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAwUCBQQCAwEAAAAAAAABAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwQEAwEEAgIBAAAAAAAAAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICBAUEBAICAQAAAAAAAAEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAgUCBAQCAgEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDAgICAwICAgIDAgIEAgICAgMCAgIDAwMDAgICAgMDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADAwICAwICAgIEBAMEBAQCAgICAwICAwMDAwMCAgMDAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABQUDAgICAgQEBAYCBAQEBAQCAgICAwUFBQMDAwMDAwUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAUFBQICAgQDAgICAgICAgIDBAICAgUFBQUFBQUFBQUFAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEDAQMEAgIGBgIDBgYCAgQDAQMBAQEBBQUFBQUFAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAgQHAwMDAwIBAQMDAwMDBwQCAQEBAQEBAQEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEHAQECBwEBAQcHBwcHBwEBAQcCAQEHAQEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAHAQEBAwICAgICBAQEBAICAgICAwEBAQcHBwcHBwcHBwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEDAwEBAQMCAAAAAAAAAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAAABAQAAAgAAAAAAAAEBAQEAAAAAAAAAAAAAAAAAAAAAAAAFAQUBBQEFAQAAAAAAAAAAAAAAAAAAAAAAAAAAAwAAAgMAAAMAAAAABQEFAQUBBQEAAAAAAAAAAAAAAAAAAAAAAwECAQMBAgEAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAwMBAgMBAAAAAAMBAgEDAQIBAAAAAAAAAAAAAAAAAAAAAAIFAgUCBQIFAAAAAAAAAAABAQEBAwIAAAAAAgMBAQEBAQUBBQMBBQECBQIFAgUCBQAAAAAAAAAAAAAAAAAAAAACBQMFAgUDBQAAAAAAAAAAAAAAAAEBAgAAAgEBAAAAAAAAAAMFAAAAAgUDBQIFAwUAAAAAAAAAAAAAAAAAAAAAAQUEBAEFAQEAAAAAAAAAAAEBAQMCAgMEAgMCAgMBAQEBBQECAwEFAQICAwUDBQMFAAAAAAAAAAAAAAAAAAAAAAIDBAICAwEBAAAAAAAAAAAAAAAAAQMCAwMCAwEAAAAAAAAABAIAAAADAgUBBQEFAQAAAAAAAAAAAAAAAAAAAAABBQEFAQUBBQAAAAAAAAAAAQEBAQMBAQQCAQEDAQEBAQEFAQIEAQUBAQUBBQEFAQUAAAAAAAAAAAAAAAAAAAAAAQMBAwEDAQMAAAAAAAAAAAAAAAAAAwACAgADAAAAAAAAAAADAgAAAAUCBQIFAgUCAAAAAAAAAAAAAAAAAAAAAAUDBQMFAwUDAAAAAAAAAAAAAAAAAAECAAACAQAAAAAAAAAAAwMAAAADAgMCAwIDAgAAAAAAAAAAAAAAAAAAAAAFBQUFBQUFBQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEFAAAAAwIDAgMCAwIAAAAAAAAAAAAAAAAAAAAAAQEBAQEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQAAAAEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAMBAwEDAQMBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEAAAACAwIDAgMCAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBAQDAQgDAQMEBAQEBAQEAgUDAgQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMFAQEDBAMBAQMEAwEBBQMFAwMCAgMDBQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA==", 0, 0, 0, 0, 0 },    // 26: skeleton/stray.png
    { "QABAAA0AAAAnUUtMXBJl4N0xcIgxrbeP8ddQbmpWhH47Xl1NkoBMpoIrVlAAAAAAAAAAAAEBAQEBAQEBAQEBAQEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBAQEBAQEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgEBAQEBAQEBAQEBAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMEAQEBAQEBAQEBAQEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBAQEBAQEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAQEBAQEBAQEBAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAQEBAQEBAQEBAQEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBAQEBAQEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBBAUBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAQEBAQEBBAQEAQEEBAQBAQEBAQEBAQEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBAQEBAQQGBgQEBgYEAQEBAQEBAQEBAQEBBAQEAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAQEBAQEEBQUDAwUFBAEBAQEBAQEBAQEBBAUFBAEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAQEBAQEBAQQGBgYGBAEBAQEBAQEBAQEBAQUDBQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBAQEBAQEEBQUFBQQBAQEBAQEBAQEBAQEEBQQBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAQEBAQEBAAAAAAAAAAAHCAgHCQcICAkJAQEJCQkBAAAAAAAAAAABAQEBAQEBAQAAAAAAAAAAAAAAAAAAAAABAQEBAQEBAQAAAAAAAAAACAoKCAcKCAcBCQkJCQEJCQAAAAAAAAAAAQEBAQEBAQEAAAAAAAAAAAAAAAAAAAAAAQEBAQEBAQEAAAAAAAAAAAkHCAgIBwkICQkJAQEJCQkAAAAAAAAAAAEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAEBAQEBAQEBAAAAAAAAAAAHCAoKCAgHCAkBCQkBCQkBAAAAAAAAAAABAQEBAQEBAQAAAAAAAAAAAAAAAAEBAQEBAQEBAQEBAQEBAQEHBwcHBwkICgoKCQkHBwcHCQcHCQkJBwcBAQEBAQEBAQEBAQEBAQEBAAAAAAAAAAABAQEBAQEBAQEBAQEBAQEBBwkJBwgKCwMFCQgICQcJCQkJBwcFCQkHAQEBAQEBAQEBAQEBAQEBAQAAAAAAAAAAAQEBAQEBAQEBAQEBAQEBAQEJBwcFCAgKCggJCQkIBwkHCQcHCQcBCQEBAQEBAQEBAQEBAQEBAQEAAAAAAAAAAAEBAQEBAQEBAQEBAQEBAQEHBwkJCAoKCggDAwkHCQkHBwEJCQcHCQkBAQEBAQEBAQEBAQEBAQEBAAAAAAAAAAABAQEBAQEBAQEBAQEBAQEBBwcHCQwIBwcHAwYHBwcJBwkJBwEJCQcHAQEBAQEBAQEBAQEBAQEBAQAAAAAAAAAAAQEBAQEBAQEBAQEBAQEBAQkHBwcHBwcICgcFCAcHCQgHCQcHBwcHCQEBAQEBBQEBAQEBAQEBAQEAAAAAAAAAAAEBAQEBAQEBAQEBAQEBAQEHAwUHBwoJCQgHBwcHBwgICQUBCQcHCQUBAQEBAQEBAQEBAQEBAQEBAAAAAAAAAAABBQEBAQEBAQEBAQEBAQEBBwUJBwgDBQwHBwoIBwkJBwkBAQcHCQcJAQEBAQEBAQEBAQEBAQEBAQAAAAAAAAAAAQEBAQEBAQEBAQEBAQEDAQkHBwcJCAkMCQUICQcJBwcHBwcJBwkHBwEBAQEBAQEBAQEBAQEBAQEAAAAAAAAAAAEBAQEBAQEBAQEBAQEBBQEHCQcJAQcHBQkDBwEJCQcICQcFBQkHCQkBAQEBAQEBAQEBAQEBAQEBAAAAAAAAAAABAQEBAQEBAQEBAQEBAQEBCQcJCQkIBQUICQcJBwcJCQkHBQMJBwUHAQEBAQEBAQEBAQEBAQEBAQAAAAAAAAAAAQEBAQEBAQEBAQEBAQEBAQkJBwEBCQkJCQkJCQcJCQcJAQkJBwcJCQEBAQEBAQEBAQEBAQEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAQEBAQEBAAAAAAAAAAABAQEBAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBAQEBAQAAAAAAAAAAAQEBAQEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAQEBAQEAAAAAAAAAAAEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAQEBAQEBAAAAAAAAAAABAQEBAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEEAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBBQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBAQEBAQEBBAEBAQEBAQEBAQEBAQEBAQEBAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAQEBBAEBAQUBAQEBAQEBBAEBAQEBAQEBAQEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAQEBAQUBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQQBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEAAAAAAAAAAAAAAAAAAAAA", 0, 0, 0, 0, 0 },    // 27: zombie/drowned.png
    { "QAAgAA4AAAAmIBsyKyY9NC0mHxpHPjVPRTxgVEg8AgIiAACoDg6SiX8aFA+MgncAAAAAAAABAQIBAQECAQIBAgIAAAIDBAIDBAIDAwIEAgMBAgMDAgQDAwQDAwMCBAIDAQIDAAAAAAAAAAAAAAAAAAAAAAAAAgIDAgIBAgECAQECAAACAgEDAwQDAwIDAQMCAQMDAwMBAwIEAwIDAwEDAwEDAgAAAAAAAAAAAAAAAAAAAAAAAAIDAgMCAgIBAQEBAgQBAwMBAwIBAgMDAwEDAgQCAwEEAwIBAwMBAgMDAgEDAwQCAwAAAAAAAAAAAAAAAAAAAAACAwIDAwICAgEBAQIBBAICBAIDAQMDAwIEAwMEAwMEAQMDBAMCAQMDAgMEAgMEAwMAAAAAAAAAAAAAAAAAAAAAAQMDAgMCAgIBAQICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEBAgMDAgEBAwIDBQUFAwIAAAAAAAAAAAAAAAAAAAECAwICAQICAQICAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAgMFAwMCAQIDBQUFAwUCAAAAAAAAAAABAQMDAgMCAQIBAgIBAgMBAQECAQIBAgIAAAAAAAAAAAAAAAAAAAAAAgMFBgIDBQICBQMFAwMFAgAAAAAAAAAAAQIDAwMCAgECAQECAgMDAgIBAgECAQECAAAAAAAAAAAAAAAAAAAAAAYCAwMDBQYFAQUCBQMCAwIAAAAAAAAAAAECAwMDAgIBAQEBAgMDAwMCAQIBAQEBAgAAAAAAAAAAAAAAAAAAAAAFAwMCBgYFBQEDAgMDAwIBAAAAAAAAAAABAgIDAwMCAgEBAQIDAwIDAgECAgEBAQIAAAAAAAAAAAAAAAAAAAAABQMCBgYFBQYBAgMDAgIBAQAAAAAAAAAAAQECAwIDAgIBAQICAgMDAgEBAgIBAQICAAAAAAAAAAAAAAAAAAAAAAYHBgUFBgcGAQEBAgEBAQEAAAAAAAAAAAEBAgICAwICAQICAgMBAgEBAQICAQICAgAAAAAAAAAAAAAAAAAAAAABBgcGBgcGAQEBAQEBAQEBAAAAAAAAAAAAAAAAAAAAAAAAAAACAgUDBQUDBQMDAgMCAgICAgIDAwEDBQUGBgUDAggHBgYHCQIDBQYGBQUDAQMDAwICAgICAAAAAAAAAAAAAAAABQIFBgUFAwUDBQMCAQMCAgECAgMCBQIDBgMCBgcGCQcHCAYHBgIDAgMGBQIDAgEBAQEDAwAAAAAAAAAAAAAAAAMFAwMCBQUDAwMCAgMDAQIBAgECAwUDAwMCAQoIBwYHBwYHCggBAgMDAwIDAgEBAgECAwMAAAAAAAAAAAAAAAAFAwMCBQYFAwUDAwIDAwEBAQIBAgMCAwIBBgYICQYKCAoIBggJBgYBAgMDAwIBAQMDAwICAAAAAAAAAAAAAAAABQYGBgYGBQMFBQIBAgEBAQIDAQMDAwMCBgcHBgMHCAkICQcDBgcHBgIDAgMCAgMBAwMBAgAAAAAAAAAAAAAAAAUGBgYGBgMDAgUCAQEBAQMDAwIDAgEDAgcLDAYGBgcHBgcGBgYMCwcCAgECAgMBAQECAQIAAAAAAAAAAAAAAAAFBQYHBgYFAgYDAgEBAQECAwMDAwEBAgIGDAwDBQsMBgUMCwUDDAwGAgIBAQMDAQEBAQIDAAAAAAAAAAAAAAAABQYFBwYFBgYGAwMCAQECAQECAQMBAQEBAwwBAQENDAUGDA0BAQEMAwEBAQEDAgICAgMDAwAAAAAAAAAAAAAAAAMGBQYGBgcGBQMDAgECAQEBAQICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADBQIFBQYHBgMCAwMCAgEBAQEBAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgMDBgMFBgUDAwMDAwEBAQICAwIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMDAwMDAgMDAgMCAwMCAQECAwMDAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGBgUFBgYGBQYGAgMDAwMDBQMDAgMGAwUGBgUGBgYFAwYGAgIDAwMCBgYDBQUCAAAAAAAAAAAAAAAAAAAAAAAABQUGBgIDAgcHBgYDAwUCAwMFAwMDBgYGBgcHBgYGAgMDBQICAwMGBgYFBQUDAgAAAAAAAAAAAAAAAAAAAAAAAAYGBwMDAwMGBgYGBQIFAwUDAwICAwMCAwMDAgYGBgYHBgYCAgMFBQYFBQYCAwIAAAAAAAAAAAAAAAAAAAAAAAADBQIDAwMDAgUFAwMFBQMDAgMCAwIDAwIDAwMCBgYGBgUDAQICAwUGBQMCAwICAAAAAAAAAAAAAAAAAAAAAAAAAwMDAwIGBgUDAwMBAgMCAwIDAgMCAgEDAwIFBgYGBQMDAwECAwMCBQIDAwMCAgAAAAAAAAAAAAAAAAAAAAAAAAEBBQYGBQMDAwEBAQECAwMDAwMCAgEBAQEDAwIDAwMCAQEBAgMCAgIDAwMCAgEAAAAAAAAAAAAAAAAAAAAAAAABAwMDBQUFAwUFAwEBAQIDAgEBAwIBAQMFBQMFBQIDAwMBAQEBAgIBAwICAQIBAAAAAAAAAAAAAAAAAAAAAAAAAQEBAwMDAwMDAwEBAQEDAwEBAQEDAQEBAwMDAwMDAwEBAQEBAQECAQICAQEBAQAAAAAAAAAAAAAAAAAAAAAAAA==", 0, 0, 0, 0, 0 },    // 28: spider/spider.png
    { "QABAADAAAABedUVffzc/WChOazAyNyRQVzdPUTNgXjhVczVmij8jIyNDTCRURyp3oEdskkM2MiBJQSSIqltyhFFOaC1BWSh2kk9UZkAzJBH///+ZKys4TSMxPSUvQh4xRB8sPRw4OyFwbWdjW1sqOSEgKxiCe3RUTU1KPj47MTFMODNCNzdHZTc9LSlcQjpXdUc2TCoAAAAAAAAAAAECAgECAgEBAwMDAwMDAwQAAAUFBgcAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAgICAgIBAQMDAwMDAwMEAAAFBQcIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACQIKCgoKAgIDAwsLCwsDBAUFDAcFBQ0NAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIKCg4PCgoKBAMLCwsLAwQFBQcMEAUNDQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAJCQ4KCg4PCgQDCwsLCwMEEAUMDBAQDQ0AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADw4PCg4ODg8BAwsLCwsDBBAQEREQEA0NAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA8PCg8PDhIOCgMDAwMDAwQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAOEg4PDwoOEgoCAQQEBAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAICDgkOCgoKAg4KDw4PEg4KCgoKCgoCAgICAgIBAgICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAJAgoSCQICAgkKCg4OCg4KAgICAgICAgECAgEBAgIJAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgkCCgoJAgQJCgIPEwEOCQQCAgkCAgICAgIBAQIJBAIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAkJFAICCQIEBAoKAgETEgQEAQIBAQkCAgIJAgICAQICAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAJCQMKCQMBBBUTFgoOEhYVBAEUAQEUCQICCQIJFwICAgAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACQkUAxQDAQkVGBgYGBgYFQkCFAIDCRcJAgkJFwkJAgIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABQJFBQDFBQUAhkaBAQaGQIUFAMUAwkJFBcUFAMDAxQJAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADGxsDAwMDGxwEFRUVFQQcGwMDGwMDHQMDAxseHBsbAwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGxwcHRsDAxscFR8fHx8VHBsbGx0bHQMbAxscHB4cHh4AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABscHBsdGwMDHBUVFRUVFRwgGx0gHQMgGxscIBweHiAeAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAhAxQJCRQDISIiIiIiIiIiIiIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIRQCAgICCSEiIiIiIiIiIiIiAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACEhISEcICAcAAAAAAAAAAAAACEJAgIJAwIhIiIiIiIiIiIiIgAAAAAAAAAAAQIBAiMkIyQAAAAAAAAAAAAAAAAhISEhHBwgIAAAAAAAAAAAAAAhAgICAgIJISIiIiIiIiIiIiIAAAAAAAAAAAIPDwEjJCMkAAAAAAAAAAAAAAAAISEhISAcHCAAAAAAAAAAAAAAIQIJAgICFCEiIiIiIiIiIiIiAAAAAAAAAAAKDw8CJCMkIwAAAAAAAAAAAAAAACEhISEcICAcAAAAAAAAAAAAACEDFAkCCRQhIiIiIiIiIiIiIgAAAAAAAAAAAgoCFCQjJCMAAAAAAAAAACIiIiIiISIhIiIiIiIiIiIiISElISImFAkCAhQUFCEiIiIiIiEiAxQUAyEhAQEBAQICAgEXFwEXAgICAgAAAAAnIiYiJiEnJiciIiYiIiEmJiYlISImFBQUCQkUFBQlIiYiJiYmIiEhJSEiJgEBAQIBAgEBFwEXAwICAgIAAAAAJyYmJycmKCgnJyYnISYhJiYmISUmGxsbFBQUFAMbISYiJiYmJiYiIiIiJiYBAgEKAQIXAQIDARcCFAECAAAAACcmJygnJigDKCYnJyYnJiciISYhJhsbGxsbGxsbICIhISIiJiIhISIiIiIhFAICAQECAQICFAMCFAMUAQAAAAAnJwMbAwMbBBsDGwMnKCcoJiIhJiEmGxsbGxsbICIlISEhJiIhIiUiISIhIQMBCgEXAgICFAIUFBQUAxQAAAAAAwMDAwkEAgEJCQQDKAMoAyIiIiYiJiggICAgICIlISEhIiYmIiYhJiUiISYDAwIKAgoKAhcBFBQBARQUAAAAAAkECRcJAgIJAQEJAhsBCQQmJiYpJyImICAgICIhISUmIiYoKiYmJiYhIiYoAxQJAgoKCgIXAQkUFAEBFAAAAAACBAkECQICCQkCCQkCAgkJJycnJygnJgMbJiIhJiUiKiYoKicnIicbJiYmJhQJCQIKCgoKFwkJCRQUFAMAAAAAAgkUAgkCAQkECQEECQkECScnKigoKionJiYmJiomKCgoKicnKicnGycnJycXFwkJDw8PCgICCQkBFBQUAAAAABQUKxQUAQEUFBQJFysUKxQpKSkpKSkpKSwtKSwpKSkpKSkpKSkpKSkpKSkpFwMXAg8PDw8CAgkJFBQBAgAAAAADAwMDFAkBFAMDAwMDKwMDLCwsLCwsLCwsKSwsLCwsLCwsLCwsLCwsLCwsLAMDFwkCDy4PAgkXCQEBAQEAAAAAGxsbGwkJHgkUHh4bGx4bAyIiJiYmJiYmIiImJioiKiIiIiIiIiEhISEhISIDGwMDKy8rLxcJFxcrAwMrAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", 0, 0, 0, 0, 0 },    // 29: zombie_villager/zombie_villager.png
};
// MB_* 生物 → 实体贴图下标;-1 = 无(用几何渲染)
static const short MOB_TEXE[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, -1, 22, 23, 24, 25, 26, 27, 28, 29
};

static int b64v(int c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}
static void decodeTexAll() {
    for (int i = 0; i < (int)(sizeof TEX_B64 / sizeof TEX_B64[0]); i++) {
        unsigned char raw[1 + 16 * 3 + 256];
        int n = 0;
        unsigned acc = 0; int bits = 0;
        for (const char* s = TEX_B64[i]; *s; s++) {
            int v = b64v(*s);
            if (v < 0) continue;
            acc = (acc << 6) | (unsigned)v;
            bits += 6;
            if (bits >= 8) { bits -= 8; if (n < (int)sizeof raw) raw[n++] = (unsigned char)((acc >> bits) & 255); }
        }
        HDTex& t = g_hdTex[i];
        t.n = raw[0] <= 16 ? raw[0] : 16;
        if (1 + t.n * 3 + 256 <= n) {
            memcpy(t.pal, raw + 1, t.n * 3);
            memcpy(t.idx, raw + 1 + t.n * 3, 256);
        }
        else t.n = 0;
    }
    g_nHdTex = (int)(sizeof TEX_B64 / sizeof TEX_B64[0]);
    memset(g_faceTex, -1, sizeof g_faceTex);
    for (int b = 0; b < 256 && b < (int)(sizeof FACE_TEX / sizeof FACE_TEX[0]); b++)
        for (int f = 0; f < 3; f++) g_faceTex[b][f] = FACE_TEX[b][f];
}
static int texIndex(unsigned char b, int face) {
    int slot = face == 2 ? 0 : (face == 5 ? 2 : 1);
    int ti = g_faceTex[b][slot];
    if (ti < 0)
        for (int f = 0; f < 3; f++)
            if (g_faceTex[b][f] >= 0) { ti = g_faceTex[b][f]; break; }
    return ti;
}
// —— 颜色工具 ——
static unsigned rgbPack(int r, int g, int b) {
    if (r < 0) r = 0; if (g < 0) g = 0; if (b < 0) b = 0;
    if (r > 255) r = 255; if (g > 255) g = 255; if (b > 255) b = 255;
    return ((unsigned)r << 16) | ((unsigned)g << 8) | (unsigned)b;
}
static unsigned rgbMix(unsigned a, unsigned b, float f) {
    if (f < 0) f = 0; if (f > 1) f = 1;
    int ar = (a >> 16) & 255, ag = (a >> 8) & 255, ab = a & 255;
    int br = (b >> 16) & 255, bg = (b >> 8) & 255, bb = b & 255;
    return rgbPack((int)(ar + (br - ar) * f), (int)(ag + (bg - ag) * f), (int)(ab + (bb - ab) * f));
}
static unsigned rgbScale(unsigned c, float k) {
    if (k < 0) k = 0;
    return rgbPack((int)(((c >> 16) & 255) * k), (int)(((c >> 8) & 255) * k), (int)((c & 255) * k));
}
// 自发光方块（不受昼夜/雾影响）
static bool emissiveBlock(unsigned char b) {
    return b == B_GLOWSTONE || b == B_SEALANTERN || b == B_REDLAMP || b == B_LAVA
        || b == B_FIRE || b == B_PORTAL || b == B_ENDPORTAL || b == B_ENDROD
        || b == B_MAGMA;
}
static unsigned hashPix(int x, int y, int z) {
    unsigned h = (unsigned)(x * 374761393 + y * 668265263 + z * 1274126177);
    h = (h ^ (h >> 13)) * 1103515245u;
    return h ^ (h >> 16);
}
// —— 天空：渐变 + 星空 + 日月盘（真彩）——
static void skyRGBs(unsigned& zenith, unsigned& horizon) {
    int p = dayPhase();
    if (p == 0) { zenith = rgbPack(94, 131, 201); horizon = rgbPack(192, 216, 255); }   // 原版 #78A7FF/#C0D8FF 系
    else if (p == 1) { zenith = rgbPack(66, 74, 130); horizon = rgbPack(255, 150, 92); }
    else { zenith = rgbPack(4, 6, 18); horizon = rgbPack(16, 24, 46); }
    if (g_weather) {                                  // 雨雪：灰化
        zenith = rgbMix(zenith, rgbPack(96, 104, 116), 0.55f);
        horizon = rgbMix(horizon, rgbPack(120, 126, 134), 0.55f);
    }
}
static unsigned skyHD(int prow, float dx, float dy, float dz) {
    unsigned zen, hor;
    skyRGBs(zen, hor);
    float fy = (prow - (HORIZON * 2 + 0.5f)) / (PROJ_Y * 2.0f);   // -0.27(顶) ~ +0.28(底)
    float f = 0.55f + fy * 1.6f;
    if (f < 0) f = 0; if (f > 1) f = 1;
    unsigned c = rgbMix(zen, hor, f);
    // 夜间星空（按方向哈希——固定于世界）
    if (dayPhase() == 2 && !g_weather) {
        int hx = (int)(dx * 231), hy = (int)(dy * 231), hz = (int)(dz * 231);
        if (hashPix(hx, hy, hz) % 61 < 2)
            c = rgbMix(c, rgbPack(200, 205, 225), 0.85f);
    }
    // 日/月盘：东升西落（x 轴弧线）
    if (!g_weather) {
        float a = ((float)g_clock - 360.0f) / 1440.0f * 6.2831853f;
        float sx = cosf(a), sz = sinf(a);
        float dSun = dx * sx + dz * sz;
        if (dSun > 0.9993f) c = rgbPack(255, 240, 170);           // 日盘
        else if (dSun > 0.9985f) c = rgbMix(c, rgbPack(255, 230, 150), 0.6f);
        else {
            float dMoon = -(dx * sx + dz * sz);
            if (dMoon > 0.99955f) c = rgbPack(212, 216, 232);     // 月盘
            else if (dMoon > 0.9990f) c = rgbMix(c, rgbPack(200, 204, 224), 0.5f);
        }
    }
    return c;
}
// —— 纹理采样：面内 (u,v) → 真彩（含朝向/光照/雾/高亮/裂纹）——
static unsigned sampleFace(unsigned char b, int face, float u, float v, float t,
    float L, unsigned fogCol) {
    int ti = texIndex(b, face);
    unsigned c;
    bool anim = (b == B_WATER || b == B_LAVA || b == B_FIRE || b == B_PORTAL);
    if (ti >= 0 && g_hdTex[ti].n > 0) {
        const HDTex& tx = g_hdTex[ti];
        int tu = (int)(u * 16.0f); if (tu < 0) tu = 0; if (tu > 15) tu = 15;
        int tv = 15 - (int)(v * 16.0f); if (tv < 0) tv = 0; if (tv > 15) tv = 15;
        if (anim) { int o = (int)(g_time / 250) % 16; tu = (tu + o) & 15; }   // 流体/火动画(4Hz,防闪烁)
        const unsigned char* p = tx.pal[tx.idx[tv][tu]];
        c = rgbPack(p[0], p[1], p[2]);
    }
    else c = ATTR_RGB[def(b).color & 15];                       // 兜底：单色
    // 光照：面亮度 × 昼夜；自发光方块全亮
    float light = emissiveBlock(b) ? 1.0f : faceLight(face) * L;
    c = rgbScale(c, light);
    // 雾：向该行天空色收敛（自发光方块雾衰减打 2.5 折）
    float ff = fogFactor();
    if (emissiveBlock(b)) ff *= 0.25f;
    float fog = expf(-t * ff);
    if (fog < 1.0f) c = rgbMix(c, fogCol, 1.0f - fog);
    return c;
}
// ------------------------- 高清视口渲染 ------------------------------
static void drawMobs3D();                                  // 实体渲染(定义在实体段)
static void drawMobsHD(const float F[3], const float R[3], const float U[3],
    float ex, float ey, float ez);      // 生物模型(实体段)
static void renderViewHD() {
    g_pixValid = true;
    float L = dayLight() * weatherLight();
    bool underwater = getBlock((int)floorf(g_px), (int)floorf(g_py),
        (int)floorf(g_pz + 1.62f)) == B_WATER;
    bool eyeLava = getBlock((int)floorf(g_px), (int)floorf(g_py),
        (int)floorf(g_pz + 1.62f)) == B_LAVA;
    float cy = cosf(g_yaw), sy = sinf(g_yaw);
    float cp = cosf(g_pitch), sp = sinf(g_pitch);
    float F[3] = { cy * cp, sy * cp, sp };
    float R[3] = { -sy, cy, 0 };
    float U[3] = { -cy * sp, -sy * sp, cp };
    float ox = g_px, oy = g_py, oz = g_pz + 1.62f;
    float maxT = (float)g_rules.renderDist;
    unsigned skyRow[HDPH];
    for (int p = 0; p < HDPH; p++) {                     // 每像素行的雾/天空基色
        float dx = F[0], dy = F[1], dz = F[2];
        g_skyRow[p] = skyRow[p] = skyHD(p, dx, dy, dz);
    }
    for (int r = 0; r < VIEW_H; r++) {
        for (int ph = 0; ph < 2; ph++) {
            int prow = 2 * r + ph;
            float ny = (prow - (HORIZON * 2 + 0.5f)) / (PROJ_Y * 2.0f);
            unsigned fogCol = skyRow[prow];
            for (int x = 0; x < SW; x++) {
                float nx = (x - SW / 2.0f) / PROJ_X;
                float dx = F[0] + R[0] * nx - U[0] * ny;
                float dy = F[1] + R[1] * nx - U[1] * ny;
                float dz = F[2] + R[2] * nx - U[2] * ny;
                float len = sqrtf(dx * dx + dy * dy + dz * dz);
                dx /= len; dy /= len; dz /= len;
                Hit h; h.face = -1;
                if (raycast(ox, oy, oz, dx, dy, dz, maxT, h, true, true)) {
                    float hx = ox + dx * h.t, hy = oy + dy * h.t, hz = oz + dz * h.t;
                    float u, v;
                    if (h.face / 3 == 0) { u = hy - floorf(hy); v = hz - floorf(hz); }
                    else if (h.face / 3 == 1) { u = hx - floorf(hx); v = hz - floorf(hz); }
                    else { u = hx - floorf(hx); v = hy - floorf(hy); }
                    unsigned char b = getBlock(h.x, h.y, h.z);
                    unsigned c = sampleFace(b, h.face, u, v, h.t, L, fogCol);
                    // 准星目标：够得着提亮/够不着压暗；挖掘裂纹叠加
                    if (h.x == g_look[0] && h.y == g_look[1] && h.z == g_look[2]) {
                        if (g_target[0] == h.x && g_target[1] == h.y && g_target[2] == h.z)
                            c = rgbMix(c, 0xFFFFFF, 0.45f);
                        else c = rgbScale(c, 0.72f);
                        if (g_breakT[0] == h.x && g_breakT[1] == h.y
                            && g_breakT[2] == h.z && g_breakProg > 0.02f) {
                            int stage = (int)(g_breakProg * 7.99f);
                            if ((x + prow + stage) % 3 == 0) c = rgbScale(c, 0.35f);
                            if ((x * 7 + prow * 13 + stage) % 5 == 0) c = rgbScale(c, 0.5f);
                        }
                    }
                    // 流动水渐浅(与 ASCII 语义一致)
                    if (b == B_WATER) {
                        int lv = flowLevelAt(h.x, h.y, h.z);
                        if (lv >= 1 && lv <= 7) c = rgbMix(c, fogCol, 0.09f * lv);
                    }
                    if (underwater) c = rgbMix(rgbScale(c, 0.62f), rgbPack(18, 60, 130), 0.22f);
                    if (eyeLava) c = rgbPack(190, 70, 20);
                    g_zbuf[prow][x] = h.t;               // 深度(生物遮挡判定)
                    g_pix[prow][x] = c;
                }
                else {
                    g_zbuf[prow][x] = maxT + 2.0f;       // 天空=最远
                    unsigned c = skyRow[prow];
                    if (dayPhase() == 2 && g_weather == 2) {       // 雷暴夜偶发白闪
                        if ((g_time / 90) % 17 == 0) c = rgbMix(c, 0xFFFFFF, 0.5f);
                    }
                    if (underwater) c = rgbMix(rgbPack(14, 52, 118), 0xFFFFFF, 0.03f * (hashPix(x, prow, 1) % 7));
                    if (eyeLava) c = rgbPack(178, 62, 16);
                    g_pix[prow][x] = c;
                }
            }
        }
    }
    // —— 世界粒子（投影为 2x2 像素火花）——
    if (!g_particles.empty()) {
        for (auto& p : g_particles) {
            float d[3] = { p.x - ox, p.y - oy, p.z - oz };
            float cc = d[0] * F[0] + d[1] * F[1] + d[2] * F[2];
            if (cc <= 0.1f) continue;
            float a = d[0] * R[0] + d[1] * R[1];
            float bb = d[0] * U[0] + d[1] * U[1] + d[2] * U[2];
            int sx = (int)(SW / 2.0f + (a / cc) * PROJ_X);
            int syy = (int)(HORIZON - (bb / cc) * PROJ_Y);      // 字符行
            unsigned col = ATTR_RGB[p.col & 15];
            for (int dy = 0; dy < 2; dy++)
                for (int dx = 0; dx < 2; dx++) {
                    int px = sx + dx, py = 2 * syy + dy;
                    if (px >= 0 && px < SW && py >= 0 && py < HDPH)
                        g_pix[py][px] = rgbMix(g_pix[py][px], col, 0.8f);
                }
        }
    }
    // —— 雨/雪：斜向雨丝像素 ——
    if (g_weather) {
        for (int i = 0; i < 130; i++) {
            int x = (int)(hashPix(i, g_time / 60, 3) % SW);
            int py = (int)(hashPix(i, g_time / 60, 5) % HDPH);
            unsigned rc = g_weather == 2 ? rgbPack(225, 230, 240) : rgbPack(140, 165, 200);
            g_pix[py][x] = rgbMix(g_pix[py][x], rc, 0.55f);
            if (py + 1 < HDPH) g_pix[py + 1][x] = rgbMix(g_pix[py + 1][x], rc, 0.35f);
        }
    }
    drawMobsHD(F, R, U, ox, oy, oz);                       // 生物模型(原版盒体+贴图+动画)
    drawMobs3D();                                           // 怪物(ASCII 字符/高清箭矢)
}

static void renderViewASCII();
static void renderView() {
    if (g_gfx == GFX_HD) renderViewHD();
    else renderViewASCII();
}
static void renderViewASCII() {
    float L = dayLight() * weatherLight();
    bool underwater = getBlock((int)floorf(g_px), (int)floorf(g_py),
        (int)floorf(g_pz + 1.62f)) == B_WATER;
    bool eyeLava = getBlock((int)floorf(g_px), (int)floorf(g_py),
        (int)floorf(g_pz + 1.62f)) == B_LAVA;
    float cy = cosf(g_yaw), sy = sinf(g_yaw);
    float cp = cosf(g_pitch), sp = sinf(g_pitch);
    float F[3] = { cy * cp, sy * cp, sp };
    float R[3] = { -sy, cy, 0 };
    float U[3] = { -cy * sp, -sy * sp, cp };
    float ox = g_px, oy = g_py, oz = g_pz + 1.62f;
    float maxT = (float)g_rules.renderDist;

    for (int vpy = 0; vpy < VIEW_H; vpy++) {
        float ny = (vpy - HORIZON) / PROJ_Y;
        for (int vpx = 0; vpx < SW; vpx++) {
            float nx = (vpx - SW / 2.0f) / PROJ_X;
            float dx = F[0] + R[0] * nx - U[0] * ny;
            float dy = F[1] + R[1] * nx - U[1] * ny;
            float dz = F[2] + R[2] * nx - U[2] * ny;
            float len = sqrtf(dx * dx + dy * dy + dz * dz);
            dx /= len; dy /= len; dz /= len;
            Hit h; h.face = -1;
            if (raycast(ox, oy, oz, dx, dy, dz, maxT, h, true)) {   // 渲染命中水面
                float hx = ox + dx * h.t, hy = oy + dy * h.t, hz = oz + dz * h.t;
                float u, v;
                if (h.face / 3 == 0) { u = hy - floorf(hy); v = hz - floorf(hz); }
                else if (h.face / 3 == 1) { u = hx - floorf(hx); v = hz - floorf(hz); }
                else { u = hx - floorf(hx); v = hy - floorf(hy); }
                unsigned char b = getBlock(h.x, h.y, h.z);
                float fog = expf(-h.t * (underwater ? 0.30f : (eyeLava ? 0.9f : fogFactor())));
                float bright = faceLight(h.face) * L * fog;
                if (underwater) bright *= 0.5f;
                wchar_t ch = blockChar(b, h.face, u, v, bright);
                WORD attr = blockColor(b, h.face, v);
                if (b == B_WATER) {                   // 流动水按 level 渐浅(7 最浅)
                    int lv = flowLevelAt(h.x, h.y, h.z);
                    if (lv >= 1 && lv <= 7) {         // 水源/下落水仍用动态 '~' 波纹
                        ch = rampChar((8 - lv) / 12.0f);
                        attr = A_DCYAN;
                    }
                }
                if (b == B_LAVA && flowInBox(h.x, h.y, h.z)) {   // 流动岩浆按 level 渐暗
                    auto it = g_flowLevel.find(flowKey(h.x, h.y, h.z));
                    if (it != g_flowLevel.end() && (it->second & 16)) {
                        int lv = it->second & 15;
                        if (lv >= 1 && lv <= 3) {
                            ch = rampChar(0.3f + (4 - lv) / 8.0f);
                            attr = A_DRED;
                        }
                    }
                }
                if (underwater && attr != A_CYAN) attr = A_DCYAN;
                if (eyeLava) { ch = rampChar(0.55f); attr = A_RED; }   // 岩浆中视野
                if (h.x == g_look[0] && h.y == g_look[1] && h.z == g_look[2]) {
                    if (g_target[0] == h.x && g_target[1] == h.y && g_target[2] == h.z) {
                        attr = A_WHITE;                       // 够得着:白色闪烁
                        if (g_time / 300 % 2) ch = L'#';
                    }
                    else attr = A_DARK;                     // 看得见够不着:暗色描边
                }
                put(vpx, vpy, ch, attr);
            }
            else {
                wchar_t ch; WORD attr;
                skyCell(vpx, vpy, ch, attr);
                if (underwater) { ch = L'~'; attr = A_DCYAN; }
                put(vpx, vpy, ch, attr);
            }
        }
    }
    // —— 挖掘中:目标块裂纹(按进度换字符) ——
    if (g_breakT[0] >= 0 && g_breakProg > 0.02f) {
        static const wchar_t CRACKS[8] = { L'.', L':', L'x', L'X', L'+', L'#', L'%', L'@' };
        int stage = (int)(g_breakProg * 7.99f);
        // 该方块的可见像素已带白色高亮(准星目标),叠加裂纹字符
        for (int y = 0; y < VIEW_H; y++)
            for (int x = 0; x < SW; x++)
                if (g_canvas[y][x].attr == A_WHITE && (x + y) % 2 == 0)
                    put(x, y, CRACKS[stage], A_DARK);
    }
    // —— 世界粒子(投影到屏幕) ——
    if (!g_particles.empty()) {
        float cy2 = cosf(g_yaw), sy2 = sinf(g_yaw);
        float cp2 = cosf(g_pitch), sp2 = sinf(g_pitch);
        float Fv[3] = { cy2 * cp2, sy2 * cp2, sp2 };
        float Rv[3] = { -sy2, cy2, 0 };
        float Uv[3] = { -cy2 * sp2, -sy2 * sp2, cp2 };
        float ex = g_px, ey = g_py, ez = g_pz + 1.62f;
        for (auto& p : g_particles) {
            float d[3] = { p.x - ex, p.y - ey, p.z - ez };
            float c = d[0] * Fv[0] + d[1] * Fv[1] + d[2] * Fv[2];       // 相机系坐标
            if (c <= 0.1f) continue;
            float a = d[0] * Rv[0] + d[1] * Rv[1];
            float b = d[0] * Uv[0] + d[1] * Uv[1] + d[2] * Uv[2];
            int sx = (int)(SW / 2.0f + (a / c) * PROJ_X);
            int syy = (int)(HORIZON - (b / c) * PROJ_Y);
            put(sx, syy, p.ch, p.col);
            put(sx + 1, syy + 1, p.ch, A_DARK);
        }
    }
    drawMobs3D();                                       // 怪物/箭矢
    // 雨/雷暴：斜向雨丝覆盖视野（雷暴偶发白闪）
    if (g_weather) {
        for (int i = 0; i < 300; i++) {
            unsigned r1 = hashW(i, g_time / 60, 1), r2 = hashW(i * 3, g_time / 60, 2);
            int x = (r1 % SW + (g_time / 30) % 13) % SW;
            int y = r2 % VIEW_H;
            put(x, y, L'/', A_DCYAN);
        }
        if (g_weather == 2 && g_time % 700 < 90) {          // 闪电白闪
            for (int y = 0; y < VIEW_H; y++)
                for (int x = 0; x < SW; x++)
                    if (g_canvas[y][x].ch != L' ') g_canvas[y][x].attr = A_WHITE;
        }
    }
}
// =====================================================================
//  Part 4：物理/伤害 + 指令系统（1.12.2 原版语法）+ HUD
// =====================================================================
enum GState { ST_BOOT, ST_TITLE, ST_WORLDSEL, ST_CREATE, ST_OPTIONS, ST_LOADING, ST_GAME, ST_PAUSE, ST_DEATH };
static GState g_state = ST_BOOT;
enum Panel { P_NONE = 0, P_INV, P_CRAFT, P_HELP };
static Panel g_panel = P_NONE;
static int g_invCur = 1, g_craftCur = 0, g_invScroll = 0;
static wstring g_invSearch;                 // 背包搜索(创造物品栏式)
static bool g_cmdOpen = false;
static wstring g_cmd;
static float g_peakZ = 0;
static DWORD g_lastRegen = 0, g_lastHungerDecay = 0, g_lastDrown = 0, g_lastAutoSave = 0;
static DWORD g_lastWaterTick = 0;                // 流体 tick(水扩散/回流)
// —— 原版式挖掘状态(声明在渲染层) ——
static bool g_farTarget = false;               // 准星指着但超出触及距离
static DWORD g_lastEffectTick = 0;
static map<wstring, int> g_triggers;           // /trigger

// —— F1 隐藏 HUD ——
static int g_hideHUD = 0;
static int g_autosave = 1;                     // /save-on /save-off

// 方块硬度(秒,徒手):决定挖掘进度速度
static float blockHardness(unsigned char b) {
    if (b == B_BEDROCK) return 1e9;
    if (b == B_OBSIDIAN) return 8.0f;
    switch (def(b).pat) {
    case PT_SAND:  return 0.55f;                 // 沙系
    case PT_GRAVEL:return 0.6f;
    case PT_GLASS: return 0.4f;
    case PT_SHELF: return (b == B_OAK_LEAF || b == B_SPRUCE_LEAF || b == B_BIRCH_LEAF
        || b == B_JUNGLE_LEAF || b == B_ACACIA_LEAF || b == B_DARK_LEAF) ? 0.3f : 1.5f;
    case PT_PLANK: case PT_LOG: return 2.2f;     // 木头徒手慢
    case PT_ORE:   return 4.5f;                  // 矿石
    case PT_SPECK: return 3.5f;                  // 石头系徒手
    case PT_BRICK: case PT_COBBLE: return 3.8f;
    case PT_QUARTZ:return 4.0f;
    default:       return 1.5f;
    }
}
// 挖掘完成 → 调用破坏逻辑(不重复检查目标)
static void finishBreak() {
    unsigned char b = getBlock(g_breakT[0], g_breakT[1], g_breakT[2]);
    setBlock(g_breakT[0], g_breakT[1], g_breakT[2], B_AIR);
    g_breakT[0] = -1; g_breakProg = 0;
    if (b == B_BEDROCK) { addMsg(L"基岩无法破坏", A_RED); return; }
    if (b == B_WATER)   return;
    if (b == B_GLASS) { addMsg(L"玻璃碎裂了(没有掉落)", A_CYAN); return; }
    bool isLeaf = (b == B_OAK_LEAF || b == B_SPRUCE_LEAF || b == B_BIRCH_LEAF
        || b == B_JUNGLE_LEAF || b == B_ACACIA_LEAF || b == B_DARK_LEAF);
    if (isLeaf && !g_creative && rand() % 100 < 15) {
        g_hunger = min(20, g_hunger + 3);
        addMsg(L"树叶里掉了个苹果,吃了(+3饥饿)", A_GREEN);
    }
    if (!g_creative && g_gamerules[L"doTileDrops"] != L"false") {
        int d = b;
        if (b == B_STONE) d = B_COBBLE;
        if (b == B_GRASS) d = B_DIRT;
        g_inv[d]++;
    }
    addMsg(wstring(L"破坏了") + def(b).cn, A_YEL);
}

static bool g_running = true;
static int g_fpsFrames = 0; static DWORD g_fpsT0 = 0; static int g_fps = 0;

// ------------------------- 物理 --------------------------------------
static const float PHALF = 0.3f, PHEIGHT = 1.8f;
static bool boxSolid(float x, float y, float z) {
    return isSolid(getBlock((int)floorf(x), (int)floorf(y), (int)floorf(z)));
}
static bool collides(float nx, float ny, float z) {
    return boxSolid(nx - PHALF, ny - PHALF, z + 0.1f) || boxSolid(nx + PHALF, ny - PHALF, z + 0.1f)
        || boxSolid(nx - PHALF, ny + PHALF, z + 0.1f) || boxSolid(nx + PHALF, ny + PHALF, z + 0.1f)
        || boxSolid(nx - PHALF, ny - PHALF, z + PHEIGHT - 0.1f) || boxSolid(nx + PHALF, ny - PHALF, z + PHEIGHT - 0.1f)
        || boxSolid(nx - PHALF, ny + PHALF, z + PHEIGHT - 0.1f) || boxSolid(nx + PHALF, ny + PHALF, z + PHEIGHT - 0.1f);
}
static bool boxGrounded(float x, float y, float z) {   // 脚下一格是否有实体支承
    float bz = z - 0.001f;
    return boxSolid(x - PHALF, y - PHALF, bz) || boxSolid(x + PHALF, y - PHALF, bz)
        || boxSolid(x - PHALF, y + PHALF, bz) || boxSolid(x + PHALF, y + PHALF, bz);
}
static bool onGround() { return g_vz <= 0 && boxGrounded(g_px, g_py, g_pz); }
static bool uiLocked() { return g_panel != P_NONE || g_cmdOpen; }
static float dmgScale() { return g_difficulty == 0 ? 0 : (g_difficulty == 1 ? 0.5f : (g_difficulty == 2 ? 0.75f : 1.0f)); }

static wstring deathMsgFor(const wstring& why);   // 定义在生物表后
static void hurt(int dmg, const wchar_t* why) {
    if (g_creative || dmg <= 0 || g_difficulty == 0) return;
    g_hp -= (int)(dmg * dmgScale());
    addMsg(wstring(why) + L" -" + to_wstring((int)(dmg * dmgScale())) + L"生命", A_RED);
    if (g_hp <= 0) {
        g_hp = 0;
        if (g_gamerules[L"showDeathMessages"] != L"false")
            addMsg(deathMsgFor(why), A_RED);            // 原版死亡消息
        g_state = ST_DEATH;
    }
}
static float moveSpeedMul() {                     // 效果:速度/缓慢
    float m = 1.0f;
    if (g_effects.count(L"speed")) m *= 1.0f + 0.4f * g_effects[L"speed"].amp;
    if (g_effects.count(L"slowness")) m *= max(0.2f, 1.0f - 0.3f * g_effects[L"slowness"].amp);
    return m;
}
// =====================================================================
//  实体：怪物(原版 5 种) + 骷髅箭矢 + 苦力怕爆炸
// =====================================================================
enum {
    MB_ZOMBIE, MB_SKELETON, MB_SPIDER, MB_CREEPER, MB_SLIME, MB_WITCH,
    MB_COW, MB_SHEEP, MB_PIG, MB_CHICKEN,
    MB_BAT, MB_SQUID, MB_RABBIT, MB_GOLEM,
    MB_PIGMAN, MB_GHAST, MB_BLAZE, MB_MAGMA, MB_WITHER,
    MB_ENDERMAN, MB_SHULKER, MB_DRAGON, MB_LIGHTNING,
    MB_PIGLIN, MB_HOGLIN, MB_STRIDER,
    // —— 主世界补充(26.3) ——
    MB_HUSK, MB_STRAY, MB_DROWNED, MB_CAVESPIDER, MB_ZOMBIEVILLAGER
};
struct MobDef {
    const wchar_t* name; const wchar_t* en; wchar_t ch; WORD col;
    float hp, spd; bool hostile; bool fly; int ranged; float range, dmg;
    // ranged: 0近战 1箭 2火球; hostile=false 为中立(受击敌对)或被动
};
static const MobDef MOBDEFS[] = {
    // —— 主世界敌对 ——
    { L"僵尸",     L"zombie",          L'Z', A_GREEN,  20, 2.2f, true,  false, 0, 0,  3 },
    { L"骷髅",     L"skeleton",        L'S', A_WHITE,  20, 2.0f, true,  false, 1, 16, 3 },
    { L"蜘蛛",     L"spider",          L'x', A_DGREEN, 16, 3.3f, true,  false, 0, 0,  2 },
    { L"苦力怕",   L"creeper",         L'C', A_GREEN,  20, 2.6f, true,  false, 0, 0,  0 },
    { L"史莱姆",   L"slime",           L'O', A_GREEN,  16, 1.5f, true,  false, 0, 0,  2 },
    { L"女巫",     L"witch",           L'W', A_DMAG,  26, 2.0f, true,  false, 1, 12, 4 },
    // —— 主世界被动 ——
    { L"牛",       L"cow",             L'c', A_DYEL,  10, 1.2f, false, false, 0, 0,  0 },
    { L"羊",       L"sheep",           L's', A_WHITE,   8, 1.3f, false, false, 0, 0,  0 },
    { L"猪",       L"pig",             L'p', A_MAG,   10, 1.3f, false, false, 0, 0,  0 },
    { L"鸡",       L"chicken",         L'b', A_WHITE,   4, 1.5f, false, false, 0, 0,  0 },
    { L"蝙蝠",     L"bat",             L'v', A_DARK,    6, 2.4f, false, true,  0, 0,  0 },
    { L"鱿鱼",     L"squid",           L'u', A_DBLUE,  10, 1.0f, false, false, 0, 0,  0 },
    { L"兔子",     L"rabbit",          L'r', A_DYEL,    8, 2.6f, false, false, 0, 0,  0 },
    { L"铁傀儡",   L"iron_golem",      L'I', A_WHITE, 100, 1.4f, false, false, 0, 0, 21 },
    // —— 下界 ——
    { L"僵尸猪灵", L"zombie_piglin",   L'P', A_MAG,   20, 2.3f, false, false, 0, 0,  4 },
    { L"恶魂",     L"ghast",           L'G', A_WHITE, 10, 1.1f, true,  true,  2, 28, 7 },
    { L"烈焰人",   L"blaze",           L'B', A_YEL,   20, 2.0f, true,  true,  2, 16, 5 },
    { L"岩浆怪",   L"magma_cube",      L'M', A_RED,   16, 1.6f, true,  false, 0, 0,  4 },
    { L"凋灵骷髅", L"wither_skeleton", L'K', A_DARK,  20, 2.4f, true,  false, 0, 0,  5 },
    // —— 末地 ——
    { L"末影人",   L"enderman",        L'E', A_DMAG,  40, 3.4f, false, false, 0, 0,  7 },
    { L"潜影贝",   L"shulker",         L'Q', A_MAG,   30, 0.0f, true,  false, 2, 16, 4 },
    { L"末影龙",   L"ender_dragon",    L'龙', A_MAG, 200, 6.0f, true,  true,  0, 0, 10 },
    // —— 特殊实体 ——
    { L"闪电",     L"lightning_bolt",  L'!', A_WHITE,  8, 0.0f, false, false, 0, 0, 5 },
    // —— 下界(1.16 更新) ——
    { L"猪灵",     L"piglin",          L'g', A_YEL,   16, 2.3f, false, false, 0, 0,  4 },   // 中立,群体敌对
    { L"疣猪兽",   L"hoglin",          L'H', A_DRED,  40, 2.0f, true,  false, 0, 0,  6 },   // 敌对
    { L"炽足兽",   L"strider",         L'T', A_MAG,   20, 1.0f, false, false, 0, 0,  0 },   // 熔岩上行走
    // —— 主世界补充(对齐原版) ——
    { L"尸壳",     L"husk",            L'尸', A_DYEL,  20, 2.1f, true,  false, 0, 0,  3 },   // 沙丘专属,白天不烧
    { L"流髑",     L"stray",           L'流', A_WHITE,  20, 2.0f, true,  false, 1, 16, 3 },   // 针叶林骷髅
    { L"溺尸",     L"drowned",         L'溺', A_DGREEN, 20, 1.8f, true,  false, 0, 0,  3 },   // 水域夜间,白天不烧
    { L"洞穴蜘蛛", L"cave_spider",     L'穴', A_DBLUE,  12, 3.0f, true,  false, 0, 0,  2 },   // 中毒攻击
    { L"僵尸村民", L"zombie_villager", L'村', A_DYEL,  20, 2.2f, true,  false, 0, 0,  3 },   // 夜间随僵尸 10%
};
static const int N_MOBDEFS = 31;
// 死亡消息(1.12.2 zh_CN 官方文案,与原版死因一一对应)
static wstring deathMsgFor(const wstring& why) {
    if (why == L"摔落")           return L"你跌落得太狠了";
    if (why == L"溺水")           return L"你淹死了";
    if (why == L"岩浆")           return L"你试图在岩浆中游泳";
    if (why == L"火焰")           return L"你被烧死了";
    if (why == L"饥饿")           return L"你饿死了";
    if (why == L"骷髅的箭")       return L"你被骷髅射死了";
    if (why == L"火球")           return L"你被火球烧死了";
    if (why == L"苦力怕爆炸" || why.find(L"爆炸") != wstring::npos)
        return L"你被炸死了";
    if (why.find(L"掉出了世界") != wstring::npos) return L"你掉出了这个世界";
    for (int k = 0; k < N_MOBDEFS; k++)
        if (why == MOBDEFS[k].name) return wstring(L"你被") + why + L"杀死了";
    return L"你死了";
}


static bool mobBlocked(float x, float y, float z) {  // 0.6x1.7 碰撞箱(与玩家同法)
    return boxSolid(x - 0.3f, y - 0.3f, z + 0.1f) || boxSolid(x + 0.3f, y - 0.3f, z + 0.1f)
        || boxSolid(x - 0.3f, y + 0.3f, z + 0.1f) || boxSolid(x + 0.3f, y + 0.3f, z + 0.1f)
        || boxSolid(x - 0.3f, y - 0.3f, z + 1.6f) || boxSolid(x + 0.3f, y - 0.3f, z + 1.6f)
        || boxSolid(x - 0.3f, y + 0.3f, z + 1.6f) || boxSolid(x + 0.3f, y + 0.3f, z + 1.6f);
}
static void spawnMob(int kind, float x, float y, float z) {
    Mob m{};
    m.kind = kind; m.x = x; m.y = y; m.z = z;
    m.hp = MOBDEFS[kind].hp; m.born = m.lastAI = m.lastAtk = m.lastHurt = g_time;
    m.fuseStart = 0; m.aggro = false; m.burning = false;
    m.wander = rand() % 4; m.wanderUntil = g_time;
    m.yaw = 0; m.walkPhase = 0; m.prevX = x; m.prevY = y;
    g_mobs.push_back(m);
}
static void explodeAt(float x, float y, float z, float R) {   // 苦力怕爆炸(原版破坏地形)
    int n = 0;
    for (int bx = (int)(x - R); bx <= (int)(x + R); bx++)
        for (int by = (int)(y - R); by <= (int)(y + R); by++)
            for (int bz = (int)(z - R); bz <= (int)(z + R); bz++) {
                float dx = bx - x, dy = by - y, dz = bz - z;
                if (dx * dx + dy * dy + dz * dz > R * R) continue;
                unsigned char b = getBlock(bx, by, bz);
                if (b == B_TNT) { igniteTNT(bx, by, bz); continue; }   // 连锁引爆
                if (b == B_AIR || b == B_BEDROCK || b == B_OBSIDIAN) continue;
                setBlock(bx, by, bz, B_AIR);
                n++;
            }
    for (int i = 0; i < 40; i++)
        g_particles.push_back({ x + (rand() % 60 - 30) / 12.0f, y + (rand() % 60 - 30) / 12.0f,
                                z + (rand() % 60 - 30) / 12.0f, g_time, L'*', A_YEL });
    float d = sqrtf((g_px - x) * (g_px - x) + (g_py - y) * (g_py - y) + (g_pz - z) * (g_pz - z));
    if (d < R * 2) hurt((int)(14 * (1 - d / (R * 2))), L"苦力怕爆炸");
    addMsg(L"轰! 爆炸摧毁了 " + to_wstring(n) + L" 个方块", A_RED);
}
// --------------------- TNT / 活塞(功能方块) ---------------------
static void igniteTNT(int x, int y, int z) {             // 3 秒引信(连锁爆随机缩短)
    for (auto& t : g_tnt)
        if (t.x == x && t.y == y && t.z == z) return;    // 已点燃
    g_tnt.push_back({ x, y, z, g_time + 3000 - rand() % 1500 });
    addMsg(L"嘶嘶—— TNT 引信已被点燃!", A_RED);
    for (int i = 0; i < 8; i++)
        g_particles.push_back({ x + 0.5f + (rand() % 10 - 5) / 10.0f, y + 0.5f + (rand() % 10 - 5) / 10.0f,
                                z + 1.0f + (rand() % 10 - 5) / 10.0f, g_time, L'.', A_YEL });
}
static void tickTNT() {                                  // 引信到期:移除方块并爆炸
    for (size_t i = 0; i < g_tnt.size(); ) {
        if (g_time < g_tnt[i].fuseAt) { i++; continue; }
        int x = g_tnt[i].x, y = g_tnt[i].y, z = g_tnt[i].z;
        g_tnt.erase(g_tnt.begin() + i);
        if (getBlock(x, y, z) == B_TNT) {
            setBlock(x, y, z, B_AIR);
            explodeAt(x + 0.5f, y + 0.5f, z + 0.5f, 3.2f);
        }
    }
}
// 活塞:沿玩家视线主轴推动一列方块(原版上限 12);黏性活塞拉回一个
static void activatePiston(int x, int y, int z, bool sticky) {
    int dx = 0, dy = 0, dz = 0;
    if (g_pitch > 0.6f) dz = 1;
    else if (g_pitch < -0.6f) dz = -1;
    else {
        float cx = cosf(g_yaw), cy = sinf(g_yaw);
        if (fabsf(cx) >= fabsf(cy)) dx = cx > 0 ? 1 : -1;
        else dy = cy > 0 ? 1 : -1;
    }
    auto immovable = [](unsigned char b) {
        return b == B_BEDROCK || b == B_OBSIDIAN || b == B_PORTAL || b == B_ENDPORTAL;
        };
    if (!sticky) {                                       // 推
        int px = x + dx, py = y + dy, pz = z + dz, n = 0;
        while (n < 12 && isSolid(getBlock(px, py, pz))) { px += dx; py += dy; pz += dz; n++; }
        if (n >= 12) { addMsg(L"活塞推不动(超过 12 个方块,原版上限)", A_DARK); return; }
        unsigned char end = getBlock(px, py, pz);
        if (isSolid(end) || immovable(end)) { addMsg(L"活塞前方被堵住", A_DARK); return; }
        for (int i = n - 1; i >= 0; i--) {               // 从远到近整体推移一格
            int fx = x + dx * (i + 1), fy = y + dy * (i + 1), fz = z + dz * (i + 1);
            unsigned char b = getBlock(fx, fy, fz);
            setBlock(fx + dx, fy + dy, fz + dz, b);
            setBlock(fx, fy, fz, B_AIR);
        }
        addMsg(L"活塞推动了 " + to_wstring(n) + L" 个方块", A_GRAY);
    }
    else {                                             // 黏性:拉回一个
        int px = x + dx, py = y + dy, pz = z + dz;
        if (isSolid(getBlock(px, py, pz))) { addMsg(L"黏性活塞前方没有空间", A_DARK); return; }
        for (int i = 2; i <= 13; i++) {
            int fx = x + dx * i, fy = y + dy * i, fz = z + dz * i;
            unsigned char b = getBlock(fx, fy, fz);
            if (b == B_AIR || b == B_WATER || b == B_LAVA || b == B_FIRE) continue;
            if (immovable(b)) { addMsg(L"黏性活塞拉不动 " + wstring(BNAME_CN(b)), A_DARK); return; }
            setBlock(px, py, pz, b);
            setBlock(fx, fy, fz, B_AIR);
            addMsg(wstring(L"黏性活塞拉回了 ") + BNAME_CN(b), A_GRAY);
            return;
        }
        addMsg(L"黏性活塞:13 格内没有可拉取的方块", A_DARK);
    }
}
static void spawnSpawners() {                           // 刷怪笼(收集自 tickWater 区域扫描)
    if (!pendingSpawners || g_time - g_lastSpawnerT <= 8000 || g_mobs.size() >= 12) return;
    g_lastSpawnerT = g_time;
    pendingSpawners = false;
    for (auto& s : g_spawners) {
        float d2 = (s.x + 0.5f - g_px) * (s.x + 0.5f - g_px) + (s.y + 0.5f - g_py) * (s.y + 0.5f - g_py);
        if (d2 > 16.0f * 16.0f) continue;
        int mx = s.x + (rand() % 5 - 2), my = s.y + (rand() % 5 - 2);
        for (int zz = s.z + 2; zz > s.z - 3; zz--)
            if (isSolid(getBlock(mx, my, zz)) && getBlock(mx, my, zz + 1) == B_AIR
                && getBlock(mx, my, zz + 2) == B_AIR) {
                spawnMob(MB_ZOMBIE, mx + 0.5f, my + 0.5f, zz + 1);
                for (int p = 0; p < 6; p++)
                    g_particles.push_back({ mx + 0.5f, my + 0.5f, zz + 1.0f, g_time, L'*', A_DRED });
                break;
            }
    }
}
// --------------------- 闪电(原版:雷击伤害/点燃/猪->猪人转化) ---------------------
static void spawnLightning(float x, float y, float z) {
    spawnMob(MB_LIGHTNING, x, y, z);
    g_mobs.back().z = z;
    for (int p = 0; p < 14; p++)                       // 电光粒子
        g_particles.push_back({ x + (rand() % 14 - 7) / 10.0f, y + (rand() % 14 - 7) / 10.0f,
                                z + 1 + (rand() % 30) / 10.0f, g_time, L'*', A_WHITE });
    float dx = g_px - x, dy = g_py - y, dz = g_pz + 1 - z;
    if (dx * dx + dy * dy + dz * dz < 6.25f && !g_creative) hurt(5, L"雷击");
    for (auto& m : g_mobs) {                            // 雷击范围内实体受5伤
        if (m.kind == MB_LIGHTNING) continue;
        float mx = m.x - x, my = m.y - y;
        if (mx * mx + my * my < 6.25f) {
            m.hp -= 5;
            if (m.kind == MB_PIG) {                     // 原版:猪被雷击变僵尸猪人
                m.kind = MB_PIGMAN;
                m.hp = 20;
                m.aggro = false;
                addMsg(L"闪电把猪变成了僵尸猪人!", A_MAG);
            }
        }
    }
    int bx = (int)x, by = (int)y, bz = (int)z;         // 落点点燃(原版)
    if (getBlock(bx, by, bz) == B_AIR && isSolid(getBlock(bx, by, bz - 1))
        && rand() % 3 == 0) setBlock(bx, by, bz, B_FIRE);
    addMsg(L"轰隆!一道闪电劈了下来", A_YEL);
}
static void tickMobs(float dt) {
    spawnSpawners();
    // —— 雷暴天气:随机落雷(原版雷暴) ——
    if (g_weather == 2 && g_dim == 0 && g_time - g_lastLightning > 2500 + rand() % 2000) {
        g_lastLightning = g_time;
        float a = (rand() % 628) / 100.0f, d = 10 + rand() % 20;
        int lx = (int)(g_px + cosf(a) * d), ly = (int)(g_py + sinf(a) * d);
        for (int z = WH - 3; z > 0; z--)
            if (isSolid(getBlock(lx, ly, z))) { spawnLightning(lx + 0.5f, ly + 0.5f, z + 1.0f); break; }
    }
    // —— 自然生成(按生物群系/维度/昼夜,原版生存规则),上限 14 ——
    if (g_time - g_lastMobSpawn > 1800 && g_mobs.size() < 14) {
        g_lastMobSpawn = g_time;
        // 朝玩家视野锥方向生成(本作视口窄,360°随机大多在背后看不见)
        float a = g_yaw + (rand() % 100 - 50) / 100.0f * 0.7f;         // ±40°
        float sd = 8 + rand() % 9;                                     // 8~16 格
        int mx = (int)(g_px + cosf(a) * sd), my = (int)(g_py + sinf(a) * sd);
        int want = -1;
        if (g_dim == 0) {
            if (rand() % 6 == 0) {                        // 鱿鱼:海洋专属
                for (int t2 = 0; t2 < 4; t2++) {
                    int sx2 = (int)g_px + rand() % 21 - 10, sy2 = (int)g_py + rand() % 21 - 10;
                    if (getBlock(sx2, sy2, 8) == B_WATER) {
                        spawnMob(MB_SQUID, sx2 + 0.5f, sy2 + 0.5f, 8.0f);
                        break;
                    }
                }
            }
            if (dayPhase() == 2 && rand() % 5 == 0) {      // 溺尸:夜间水域(原版)
                for (int t2 = 0; t2 < 4; t2++) {
                    int sx2 = (int)g_px + rand() % 21 - 10, sy2 = (int)g_py + rand() % 21 - 10;
                    if (getBlock(sx2, sy2, 8) == B_WATER) {
                        for (int z = 12; z < WH - 2; z++)
                            if (isSolid(getBlock(sx2, sy2, z)) && getBlock(sx2, sy2, z + 1) == B_WATER) {
                                spawnMob(MB_DROWNED, sx2 + 0.5f, sy2 + 0.5f, z + 1.0f);
                                break;
                            }
                        break;
                    }
                }
            }
            int biome = min(7, biomeNoise(mx, my));
            if (biome == 7) {                             // 蘑菇岛:原版不刷敌对,只有哞菇系
                if (rand() % 3 == 0) want = (rand() % 2) ? MB_COW : MB_SHEEP;
            }
            else if (dayPhase() == 2) {                 // 夜晚:按群系出敌对(原版)
                static const int N_PLAIN[5] = { MB_ZOMBIE, MB_SKELETON, MB_SPIDER,
                                                MB_CREEPER, MB_ZOMBIE };
                static const int N_SWAMP[5] = { MB_SLIME, MB_WITCH, MB_SLIME,
                                                MB_ZOMBIE, MB_SPIDER };
                static const int N_DESERT[5] = { MB_HUSK, MB_HUSK, MB_SKELETON,
                                                 MB_CREEPER, MB_HUSK };
                static const int N_TAIGA[5] = { MB_STRAY, MB_STRAY, MB_SKELETON,
                                               MB_ZOMBIE, MB_SPIDER };
                static const int N_JUNGLE[5] = { MB_SPIDER, MB_SPIDER, MB_ZOMBIE,
                                                 MB_SKELETON, MB_CREEPER };
                const int* tbl = N_PLAIN;
                if (biome == 5) tbl = N_SWAMP;            // 沼泽:史莱姆+女巫(原版标志)
                else if (biome == 2) tbl = N_DESERT;      // 沙丘:尸壳为主(原版)
                else if (biome == 3) tbl = N_TAIGA;       // 针叶林:流髑(原版雪原系)
                else if (biome == 4) tbl = N_JUNGLE;      // 丛林:蜘蛛为主
                want = tbl[rand() % 5];
                if (rand() % 8 == 0) want = MB_BAT;       // 蝙蝠补位
                if (rand() % 12 == 0) want = MB_CAVESPIDER;            // 洞穴蜘蛛夜罕见
                if (want == MB_ZOMBIE && rand() % 10 == 0) want = MB_ZOMBIEVILLAGER;  // 10% 村民
                if (biome == 5 && rand() % 4 == 0) want = MB_SLIME;    // 沼泽史莱姆加倍
            }
            else if (rand() % 3 == 0) {                 // 白天:动物按群系
                static const int A_STD[5] = { MB_COW, MB_SHEEP, MB_PIG, MB_CHICKEN, MB_RABBIT };
                static const int A_DES[1] = { MB_RABBIT };
                static const int A_SWAMP[2] = { MB_SLIME, MB_WITCH };  // 沼泽白天:史莱姆/女巫小屋
                if (biome == 2) want = A_DES[0];          // 沙丘:兔子(原版)
                else if (biome == 5 && rand() % 2 == 0) want = A_SWAMP[rand() % 2];
                else want = A_STD[rand() % 5];
            }
        }
        else if (g_dim == 1) {                        // 26.3(1.16 更新后)下界生物
            static const int NETHER[7] = { MB_PIGLIN, MB_HOGLIN, MB_STRIDER,
                                          MB_GHAST, MB_BLAZE, MB_MAGMA, MB_WITHER };
            want = NETHER[rand() % 7];
        }
        else if (g_dim == 2 && rand() % 2 == 0) {
            static const int ENDX[2] = { MB_ENDERMAN, MB_SHULKER };
            want = ENDX[rand() % 2];
        }
        if (want >= 0) {
            int zTop = (g_dim == 1 ? 30 : WH - 3);        // 下界:从洞穴顶往下(避开顶岩层!)
            if (MOBDEFS[want].fly) {                       // 飞行:悬空
                int zz = zTop - 6 - rand() % 8;
                if (getBlock(mx, my, zz) == B_AIR && getBlock(mx, my, zz + 1) == B_AIR)
                    spawnMob(want, mx + 0.5f, my + 0.5f, (float)zz);
            }
            else
                for (int z = zTop; z > 0; z--)
                    if (isSolid(getBlock(mx, my, z)) && getBlock(mx, my, z + 1) == B_AIR
                        && getBlock(mx, my, z + 2) == B_AIR
                        && getBlock(mx, my, z + 1) != B_LAVA && getBlock(mx, my, z + 1) != B_FIRE) {
                        spawnMob(want, mx + 0.5f, my + 0.5f, z + 1);
                        break;
                    }
        }
    }
    bool doAI = g_time - g_lastMobAI > 180;
    if (doAI) g_lastMobAI = g_time;
    for (size_t i = 0; i < g_mobs.size(); ) {
        Mob& m = g_mobs[i];
        const MobDef& D = MOBDEFS[m.kind];
        if (m.kind == MB_LIGHTNING) {                   // 闪电:短暂存在后消散
            if (g_time - m.born > 700) { g_mobs.erase(g_mobs.begin() + i); continue; }
            i++;
            continue;                                   // 无重力/无AI/不掉血
        }
        float dx = g_px - m.x, dy = g_py - m.y, dz = g_pz - m.z;
        float d = sqrtf(dx * dx + dy * dy + dz * dz);
        if ((m.kind != MB_DRAGON) && (d > 72 || m.z < -20 || g_time - m.born > 300000)) {  // 超时消失
            g_mobs.erase(g_mobs.begin() + i);
            continue;
        }
        // —— 炽足兽:站熔岩顶面(1.16 原版熔岩行者) ——
        if (m.kind == MB_STRIDER
            && getBlock((int)m.x, (int)m.y, (int)(m.z - 0.05f)) == B_LAVA)
            m.z = floorf(m.z - 0.05f) + 1.0f;
        // —— 重力(飞行怪悬空) + 浮水/沉岩浆/踩火 + 落地碰撞 ——
        bool inW = getBlock((int)m.x, (int)m.y, (int)(m.z + 0.5f)) == B_WATER;
        bool inL = getBlock((int)m.x, (int)m.y, (int)(m.z + 0.5f)) == B_LAVA;
        if (D.fly) m.z += sinf(g_time / 700.0f + m.born) * 0.4f * dt;   // 悬浮
        else if (inW || inL) {
            if (m.kind != MB_STRIDER) {                 // 炽足兽免疫熔浆伤害
                m.z += (inW ? 1.8f : 0.6f) * dt;
                if (inL && g_time - m.lastHurt > 500) { m.lastHurt = g_time; m.hp -= 4; }
            }
        }
        else {
            m.z -= min(18.0f * dt, 0.45f);                // 位移封顶:防穿薄地板(隧穿)
            if (mobBlocked(m.x, m.y, m.z)) {              // 落地:贴到脚下方块顶面
                m.z = floorf(m.z - 0.05f) + 1.0f;
                int guard = 0;                            // 被埋进地形则向上顶出
                while (mobBlocked(m.x, m.y, m.z) && guard++ < WH)
                    m.z = floorf(m.z) + 1.0f;
            }
        }
        if (getBlock((int)m.x, (int)m.y, (int)(m.z + 0.1f)) == B_FIRE
            && g_time - m.lastHurt > 500) {
            m.lastHurt = g_time; m.hp -= 2;
        }
        {   // —— 高清模型动画数据源:移动距离→步态相位;移动方向→朝向 ——
            float mx = m.x - m.prevX, my = m.y - m.prevY;
            float md = sqrtf(mx * mx + my * my);
            if (md > 1e-4f) {
                m.yaw = atan2f(my, mx);                  // 朝移动方向
                if (m.aggro) {                           // 敌对时面朝玩家(原版观感)
                    float adx = g_px - m.x, ady = g_py - m.y;
                    if (adx * adx + ady * ady > 1e-4f) m.yaw = atan2f(ady, adx);
                }
                m.walkPhase += md * 3.4f;                // 一步≈π 相位(原版步频感)
                m.lastMove = g_time;
            }
            m.prevX = m.x; m.prevY = m.y;
        }
        if (m.kind == MB_ENDERMAN) {                    // 原版:末影人怕水/雨
            bool raining = g_weather != 0 && g_dim == 0;
            if (raining) {                               // 露天才淋雨
                for (int sz = (int)m.z + 2; sz < WH; sz++) {
                    unsigned char sb = getBlock((int)m.x, (int)m.y, sz);
                    if (isSolid(sb) || sb == B_WATER) { raining = false; break; }
                }
            }
            bool feetW = getBlock((int)m.x, (int)m.y, (int)(m.z + 0.1f)) == B_WATER;
            if (feetW || inW || raining) {               // 脚部沾水即算(不受浮沉振荡影响)
                m.freezeUntil = g_time + 800;            // 原版:遇水不散步,原地受击等瞬移
                if (g_time - m.lastHurt > 500) { m.lastHurt = g_time; m.hp -= 1; }
                if (g_time - m.lastAI > 400) {           // 瞬移逃离+消仇恨
                    m.lastAI = g_time;
                    m.aggro = false;
                    m.x = g_px + (rand() % 24 - 12);
                    m.y = g_py + (rand() % 24 - 12);
                    for (int z = 30; z > 0; z--)
                        if (isSolid(getBlock((int)m.x, (int)m.y, z))) { m.z = z + 1; break; }
                    for (int p = 0; p < 6; p++)
                        g_particles.push_back({ m.x, m.y, m.z + 1, g_time, L'*', A_DMAG });
                }
            }
        }
        // —— 铁傀儡:守护,主动攻击 8 格内敌对怪 ——
        if (m.kind == MB_GOLEM) {
            int tgt = -1;
            float bd = 9.0f;
            for (size_t k = 0; k < g_mobs.size(); k++) {
                if (!MOBDEFS[g_mobs[k].kind].hostile || &g_mobs[k] == &m) continue;
                float gx = g_mobs[k].x - m.x, gy = g_mobs[k].y - m.y;
                float gd = sqrtf(gx * gx + gy * gy);
                if (gd < bd) { bd = gd; tgt = (int)k; }
            }
            if (tgt >= 0 && doAI) {
                Mob& T = g_mobs[tgt];
                float gd = sqrtf((T.x - m.x) * (T.x - m.x) + (T.y - m.y) * (T.y - m.y)) + 0.01f;
                float nx = m.x + (T.x - m.x) / gd * 0.3f, ny = m.y + (T.y - m.y) / gd * 0.3f;
                if (!mobBlocked(nx, ny, m.z)) { m.x = nx; m.y = ny; }
                if (gd < 1.8f && g_time - m.lastAtk > 1200) {         // 每秒重击 7
                    m.lastAtk = g_time;
                    T.hp -= 7;
                    T.aggro = true;
                    if (T.hp <= 0) addMsg(L"铁傀儡击杀了" + wstring(MOBDEFS[T.kind].name), A_YEL);
                }
            }
        }
        // —— 末影龙:绕主岛盘旋,近身俯冲攻击;死亡掉龙蛋 ----
        if (m.kind == MB_DRAGON) {
            float ang = (g_time % 40000) / 40000.0f * 6.2832f;        // 一圈 40s
            m.x = cosf(ang) * 22.0f + 0.5f;
            m.y = sinf(ang) * 22.0f + 0.5f;
            m.z = 27.0f + sinf(ang * 3.0f) * 4.0f;
            if (d < 4.0f && g_time - m.lastAtk > 1500) {              // 俯冲波
                m.lastAtk = g_time;
                if (!g_creative) hurt((int)D.dmg, D.name);
            }
            if (m.hp <= 0) {
                setBlock(0, 0, 22, B_DRGEGG);                         // 原版:掉龙蛋于床顶
                g_xp += 500;
                addMsg(L"末影龙被打败了! (+500 经验,床顶出现了龙蛋)", A_MAG);
            }
        }
        // —— AI 节拍(蜘蛛白天中立,原版;受击后仍敌对) ——
        bool hostileNow = D.hostile || m.aggro;
        if (m.kind == MB_SPIDER && !m.aggro && g_dim == 0 && dayPhase() != 2)
            hostileNow = false;
        // 原版:被动动物受击后惊慌逃窜(不会反咬);6 秒后冷静
        bool panic = m.aggro && !D.hostile && D.dmg <= 0;
        if (panic && g_time - m.lastHurt > 6000) { m.aggro = false; panic = false; }
        bool chase = hostileNow && !panic && !g_creative && d < 30 && D.spd > 0
            && m.kind != MB_DRAGON;
        if (doAI) {
            if (g_time < m.freezeUntil) {                 // 冻结期:不移动(泡水/受控等)
            }
            else if (panic && D.spd > 0) {              // 逃窜:背离玩家,1.4 倍速
                float fd = d + 0.01f, spd = D.spd * 0.26f;
                float nx = m.x - dx / fd * spd, ny = m.y - dy / fd * spd;
                if (!mobBlocked(nx, ny, m.z)) { m.x = nx; m.y = ny; }
                else if (!mobBlocked(nx, ny, m.z + 1.02f)
                    && getBlock((int)nx, (int)ny, (int)m.z + 2) == B_AIR) {
                    m.x = nx; m.y = ny; m.z += 1.02f;      // 逃窜也能上台阶
                }
                else { m.wander = (m.wander + 1) % 4; }  // 撞墙换向
            }
            else if (chase) {
                if (D.ranged && d < D.range) {           // 远程:保持距离+射击
                    if (d < D.range * 0.5f && D.spd > 0) {
                        m.x -= dx / d * D.spd * 0.18f; m.y -= dy / d * D.spd * 0.18f;
                    }
                    if (g_time - m.lastAtk > (D.ranged == 1 ? 2200 : 3000) && d > 2) {
                        m.lastAtk = g_time;
                        float ex = m.x, ey = m.y, ez = m.z + 1.4f;
                        float tx = g_px - ex, ty = g_py - ey, tz = g_pz + 1.2f - ez;
                        float tl = sqrtf(tx * tx + ty * ty + tz * tz);
                        Hit h; h.face = -1;
                        if (!raycast(ex, ey, ez, tx / tl, ty / tl, tz / tl, tl, h)) {
                            int dm = (int)D.dmg + (D.ranged == 2 ? 1 : 0);
                            float sp = D.ranged == 1 ? 16.0f : 11.0f;
                            g_arrows.push_back({ ex, ey, ez, tx / tl * sp, ty / tl * sp,
                                                 tz / tl * sp + 1.5f, g_time, dm, D.ranged == 2 });
                        }
                    }
                }
                else if (D.spd > 0) {                  // 近战:追击
                    float spd = D.spd * (inW || inL ? 0.5f : 1.0f) * 0.18f;
                    float nx = m.x + dx / d * spd, ny = m.y + dy / d * spd;
                    if (!mobBlocked(nx, ny, m.z)) { m.x = nx; m.y = ny; }
                    else if (!mobBlocked(nx, ny, m.z + 1.02f)
                        && getBlock((int)nx, (int)ny, (int)m.z + 2) == B_AIR) {
                        m.x = nx; m.y = ny; m.z += 1.02f;        // 上台阶
                    }
                    else if (m.kind == MB_ENDERMAN && m.aggro && rand() % 3 == 0) {
                        m.x = g_px + (rand() % 12 - 6); m.y = g_py + (rand() % 12 - 6);
                        for (int z = 30; z > 0; z--)
                            if (isSolid(getBlock((int)m.x, (int)m.y, z))) { m.z = z + 1; break; }
                    }
                }
            }
            else if (D.spd > 0) {                      // 游荡
                if (g_time > m.wanderUntil) { m.wander = rand() % 4; m.wanderUntil = g_time + 1800; }
                static const float WX[4] = { 1,-1,0,0 }, WY[4] = { 0,0,1,-1 };
                float spd = D.spd * 0.1f;
                float nx = m.x + WX[m.wander] * spd, ny = m.y + WY[m.wander] * spd;
                if (!mobBlocked(nx, ny, m.z)) { m.x = nx; m.y = ny; }
                else m.wander = (m.wander + 1) % 4;
            }
        }
        // —— 近战 ——
        if (chase && d < 1.7f && !D.ranged && m.kind != MB_CREEPER
            && g_time - m.lastAtk > 1000) {
            m.lastAtk = g_time;
            hurt((int)D.dmg, D.name);
            if (m.kind == MB_CAVESPIDER && !g_creative)   // 原版:洞穴蜘蛛带中毒
                g_effects[L"poison"] = { g_time + 7000, 0 };
        }
        // —— 苦力怕引信 ——
        if (m.kind == MB_CREEPER && chase && d < 2.4f) {
            if (!m.fuseStart) { m.fuseStart = g_time; addMsg(L"嘶嘶嘶...", A_YEL); }
            else if (g_time - m.fuseStart > 1500) { explodeAt(m.x, m.y, m.z, 2.8f); g_mobs.erase(g_mobs.begin() + i); continue; }
        }
        else if (m.fuseStart && d > 5) m.fuseStart = 0;
        // —— 白天燃烧(原版:仅露天亡灵系;遮蔽/浸水免疫) ——
        m.burning = false;
        if (g_dim == 0 && dayPhase() != 2
            && (m.kind == MB_ZOMBIE || m.kind == MB_SKELETON || m.kind == MB_WITHER
                || m.kind == MB_STRAY || m.kind == MB_ZOMBIEVILLAGER)) {
            // 尸壳/溺尸日光免疫(原版)
            bool skyExposed = true;
            for (int sz = (int)m.z + 2; sz < WH; sz++) {
                unsigned char sb = getBlock((int)m.x, (int)m.y, sz);
                if (isSolid(sb) || sb == B_WATER) { skyExposed = false; break; }
            }
            if (skyExposed) {
                m.burning = true;
                if (g_time - m.lastHurt > 1000) { m.lastHurt = g_time; m.hp -= 1; }   // 原版:燃烧 1 伤/秒
            }
        }
        // —— 死亡 ——
        if (m.hp <= 0) {
            for (int p = 0; p < 12; p++)
                g_particles.push_back({ m.x + (rand() % 20 - 10) / 10.0f, m.y + (rand() % 20 - 10) / 10.0f,
                                        m.z + 1 + (rand() % 20 - 10) / 10.0f, g_time, L'x', A_DRED });
            g_xp += 5;
            addMsg(wstring(L"击杀了") + D.name + L" (+5 经验)", A_YEL);
            if (m.kind == MB_SHEEP) {                      // 原版:羊死亡掉羊毛
                g_inv[B_WOOL_W]++;
                addMsg(L"获得 白色羊毛 x1", A_YEL);
            }
            if (m.kind == MB_SKELETON || m.kind == MB_STRAY || m.kind == MB_WITHER) {
                g_inv[B_BONEBLOCK]++;                      // 原版:骷髅系掉骨头
                addMsg(L"获得 骨块 x1(可放置/合成)", A_YEL);
            }
            if (m.kind == MB_CREEPER) {
                g_inv[B_TNT]++;                            // 原版:苦力怕掉火药(TNT 等价)
                addMsg(L"获得 TNT x1(右键点燃!)", A_YEL);
            }
            if (m.kind == MB_PIGMAN || m.kind == MB_PIGLIN)     // 猪灵系群体敌对
                for (auto& o : g_mobs)
                    if ((o.kind == MB_PIGMAN || o.kind == MB_PIGLIN)
                        && fabsf(o.x - m.x) + fabsf(o.y - m.y) < 20) o.aggro = true;
            g_mobs.erase(g_mobs.begin() + i);
            continue;
        }
        i++;
    }
    // —— 弹丸(箭/火球) ——
    for (size_t i = 0; i < g_arrows.size(); ) {
        ArrowS& a = g_arrows[i];
        a.vz -= (a.fire ? 1.5f : 9.0f) * dt;            // 火球近直线
        a.x += a.vx * dt; a.y += a.vy * dt; a.z += a.vz * dt;
        bool hitP = fabsf(a.x - g_px) < 0.6f && fabsf(a.y - g_py) < 0.6f
            && a.z > g_pz && a.z < g_pz + 1.8f;
        if (hitP && !g_creative) {
            hurt(a.dmg, a.fire ? L"火球" : L"骷髅的箭");
            g_arrows.erase(g_arrows.begin() + i);
            continue;
        }
        if (isSolid(getBlock((int)a.x, (int)a.y, (int)a.z)) || g_time - a.born > 3000) {
            if (a.fire)
                for (int p = 0; p < 5; p++)
                    g_particles.push_back({ a.x, a.y, a.z, g_time, L'*', A_YEL });
            g_arrows.erase(g_arrows.begin() + i);
            continue;
        }
        i++;
    }
}
// 攻击:准星 4.2 格内、视线夹角小、取最近
static int mobAtCrosshair() {
    float cy = cosf(g_yaw), sy = sinf(g_yaw), cp = cosf(g_pitch), sp = sinf(g_pitch);
    float F[3] = { cy * cp, sy * cp, sp };
    float ex = g_px, ey = g_py, ez = g_pz + 1.62f;
    int best = -1;
    float bestD = 3.0f;                                 // 原版:生存攻击距离 3 格
    for (size_t i = 0; i < g_mobs.size(); i++) {
        Mob& m = g_mobs[i];
        float tx = m.x - ex, ty = m.y - ey, tz = m.z + 0.9f - ez;
        float d = sqrtf(tx * tx + ty * ty + tz * tz);
        if (d > bestD || d < 0.1f) continue;
        if ((tx * F[0] + ty * F[1] + tz * F[2]) / d < 0.94f) continue;          // ~20° 锥角(近战手感)
        best = (int)i;
        bestD = d;
    }
    return best;
}
static void attackMob(int idx) {
    Mob& m = g_mobs[idx];
    const MobDef& D = MOBDEFS[m.kind];
    m.hp -= g_creative ? 1000 : 1;                     // 原版:空手 1 伤害(创造一击必杀)
    m.lastHurt = g_time;
    m.aggro = true;
    float dx = m.x - g_px, dy = m.y - g_py, dd = sqrtf(dx * dx + dy * dy) + 0.01f;
    if (!mobBlocked(m.x + dx / dd * 0.6f, m.y + dy / dd * 0.6f, m.z)) {        // 原版空手击退 ≈0.6 格
        m.x += dx / dd * 0.6f; m.y += dy / dd * 0.6f;
    }
    addMsg(wstring(L"攻击了") + D.name, A_YEL);
}

// =====================================================================
//  生物模型渲染（原版盒体模型 + 26.3 实体贴图 + 步态/转头动画）
//  模型空间: x=右 y=前 z=上；单位=模型像素(1/16 方块)；原点=脚底中心。
//  每个部件=一个贴图盒(标准展开 UV)；肢体绕轴心摆动,头部朝向玩家。
// =====================================================================
struct HDTexE { int w, h; unsigned char n; unsigned char pal[64][3]; };
static HDTexE g_texe[32];
static unsigned char g_texeIdx[32][65536];
static int g_mobTexe[32];
static void decodeTexEAll() {
    int n = (int)(sizeof TEXE_B64 / sizeof TEXE_B64[0]);
    for (int i = 0; i < n && i < 32; i++) {
        unsigned char raw[4 + 64 * 3 + 65536];
        int rn = 0;
        unsigned acc = 0; int bits = 0;
        for (const char* const* seg = TEXE_B64[i]; *seg; seg++)      // 分块拼接(MSVC 长度限制)
            for (const char* s = *seg; *s; s++) {
                int v = b64v(*s);
                if (v < 0) continue;
                acc = (acc << 6) | (unsigned)v;
                bits += 6;
                if (bits >= 8) { bits -= 8; if (rn < (int)sizeof raw) raw[rn++] = (unsigned char)((acc >> bits) & 255); }
            }
        if (rn < 4) continue;
        int w = raw[0] | (raw[1] << 8), h = raw[2] | (raw[3] << 8);
        if (w <= 0 || h <= 0 || w * h > 65536) continue;
        g_texe[i].w = w; g_texe[i].h = h;
        g_texe[i].n = raw[4] <= 64 ? raw[4] : 64;
        memcpy(g_texe[i].pal, raw + 5, g_texe[i].n * 3);
        int idxN = w * h;
        if (5 + g_texe[i].n * 3 + idxN <= rn)
            memcpy(g_texeIdx[i], raw + 5 + g_texe[i].n * 3, idxN);
    }
    g_nMobTexe = n;
    for (int k = 0; k < 32; k++) g_mobTexe[k] = -1;
    for (int k = 0; k < 32; k++)
        if (k < (int)(sizeof MOB_TEXE / sizeof MOB_TEXE[0])) g_mobTexe[k] = MOB_TEXE[k];
}
// —— 部件动画类型 ——
enum {
    AN_NONE, AN_LEG_L, AN_LEG_R, AN_ARM_L, AN_ARM_R, AN_HEAD,
    AN_WING_L, AN_WING_R, AN_ROD, AN_TENT, AN_TAIL,
    AN_SLEG_L, AN_SLEG_R
};   // 蜘蛛腿(绕竖直轴刨动)
struct MPart {
    float w, h, d;               // 盒尺寸(px): w=x宽 h=z高 d=y长
    float cx, cy, cz;            // 盒中心(px)
    float ax, ay, az;            // 摆动轴心(px)
    int anim;                    // 动画组
    short u0, v0;                // UV 原点(实体贴图像素,标准展开)
    short tw, th;                // >0: 六面同贴图(用 u0,v0,tw,th)
};
#define MP(w,h,d, cx,cy,cz, ax,ay,az, an, u,v) \
    { w,h,d, cx,cy,cz, ax,ay,az, an, u,v, 0,0 }
#define MPS(w,h,d, cx,cy,cz, ax,ay,az, an, u,v, tw,th) \
    { w,h,d, cx,cy,cz, ax,ay,az, an, u,v, tw,th }
struct MModel { const MPart* p; int n; float scale; };

// —— 标准人形(僵尸/猪人/猪灵): 8 头 12 身 12 肢 ——
static const MPart P_HUMAN[] = {
    MP(8,8,8,    0,0,28,   0,0,24,  AN_HEAD,   0,0),
    MP(8,12,4,   0,0,18,   0,0,0,   AN_NONE,   16,16),
    MP(4,12,4,  -6,0,18,  -6,0,22,  AN_ARM_L,  40,16),
    MP(4,12,4,   6,0,18,   6,0,22,  AN_ARM_R,  40,16),
    MP(4,12,4,  -2,0,6,   -2,0,12,  AN_LEG_L,  0,16),
    MP(4,12,4,   2,0,6,    2,0,12,  AN_LEG_R,  0,16),
};
// —— 骷髅(细肢 2px) ——
static const MPart P_SKELETON[] = {
    MP(8,8,8,    0,0,28,   0,0,24,  AN_HEAD,   0,0),
    MP(8,12,4,   0,0,18,   0,0,0,   AN_NONE,   16,16),
    MP(2,12,2,  -5,0,18,  -5,0,22,  AN_ARM_L,  40,16),
    MP(2,12,2,   5,0,18,   5,0,22,  AN_ARM_R,  40,16),
    MP(2,12,2,  -1,0,6,   -1,0,12,  AN_LEG_L,  0,16),
    MP(2,12,2,   1,0,6,    1,0,12,  AN_LEG_R,  0,16),
};
// —— 苦力怕(头直接坐在身体上,原版无脖子) ——
static const MPart P_CREEPER[] = {
    MP(8,8,8,    0,0,22,   0,0,18,  AN_HEAD,   0,0),
    MP(8,12,4,   0,0,12,   0,0,0,   AN_NONE,   16,16),
    MP(4,6,4,   -2,4,3,   -2,4,6,   AN_LEG_L,  0,16),    // 前左
    MP(4,6,4,    2,4,3,    2,4,6,   AN_LEG_R,  0,16),    // 前右(反相)
    MP(4,6,4,   -2,-4,3,  -2,-4,6,  AN_LEG_R,  0,16),    // 后左(反相)
    MP(4,6,4,    2,-4,3,   2,-4,6,  AN_LEG_L,  0,16),    // 后右(同相)
};
// —— 末影人(高瘦长肢,腿 24px 落地不埋) ——
static const MPart P_ENDERMAN[] = {
    MP(8,8,8,    0,0,40,   0,0,36,  AN_HEAD,   0,0),
    MP(8,12,4,   0,0,30,   0,0,0,   AN_NONE,   56,20),
    MP(2,28,2,  -5,0,22,  -5,0,33,  AN_ARM_L,  40,0),
    MP(2,28,2,   5,0,22,   5,0,33,  AN_ARM_R,  40,0),
    MP(2,24,2,  -1,0,12,  -1,0,24,  AN_LEG_L,  0,12),
    MP(2,24,2,   1,0,12,   1,0,24,  AN_LEG_R,  0,12),
};
// —— 史莱姆/岩浆怪(单立方+内芯) ——
static const MPart P_SLIME[] = {
    MP(8,8,8,    0,0,4,    0,0,0,   AN_NONE,   0,0),
    MP(4,4,4,    0,0,4,    0,0,0,   AN_NONE,   16,16),
};
// —— 猪 ——
static const MPart P_PIG[] = {
    MP(8,8,8,    0,10,10,  0,6,10,  AN_HEAD,   0,0),
    MP(10,8,16,  0,-1,8,   0,0,0,   AN_NONE,   28,8),
    MP(4,6,4,   -3,5,3,   -3,5,6,   AN_LEG_L,  0,16),
    MP(4,6,4,    3,5,3,    3,5,6,   AN_LEG_R,  0,16),
    MP(4,6,4,   -3,-7,3,  -3,-7,6,  AN_LEG_R,  0,16),
    MP(4,6,4,    3,-7,3,   3,-7,6,  AN_LEG_L,  0,16),
};
// —— 牛/羊(四足大身,腿 [0,12] 落地,髋轴在腿顶) ——
static const MPart P_COW[] = {
    MP(8,8,8,    0,12,14,  0,8,14,  AN_HEAD,   0,0),
    MP(12,10,18, 0,-2,11,  0,0,0,   AN_NONE,   18,4),
    MP(4,12,4,  -4,5,6,   -4,5,11,  AN_LEG_L,  0,16),
    MP(4,12,4,   4,5,6,    4,5,11,  AN_LEG_R,  0,16),
    MP(4,12,4,  -4,-7,6,  -4,-7,11, AN_LEG_R,  0,16),
    MP(4,12,4,   4,-7,6,   4,-7,11, AN_LEG_L,  0,16),
};
// —— 鸡 ——
static const MPart P_CHICKEN[] = {
    MP(4,6,4,    0,3,11,   0,1,10,  AN_HEAD,   0,0),
    MP(2,2,2,    0,5.5f,10, 0,5,10, AN_NONE,   0,14),
    MP(6,8,6,    0,0,6,    0,0,0,   AN_NONE,   0,20),
    MP(1,4,2,   -4,0,4,   -3,0,6,   AN_WING_L, 24,0),
    MP(1,4,2,    4,0,4,    3,0,6,   AN_WING_R, 24,0),
    MP(1,5,2,   -1,0,2.5f, -1,0,5,  AN_LEG_L,  26,0),
    MP(1,5,2,    1,0,2.5f,  1,0,5,  AN_LEG_R,  26,0),
};
// —— 蜘蛛(腿绕竖直轴刨动,原版观感;头贴身体前端) ——
static const MPart P_SPIDER[] = {
    MP(8,8,8,    0,3.5f,5,  0,2,5,  AN_HEAD,   0,0),
    MP(10,8,10,  0,-6,5,   0,0,0,   AN_NONE,   32,4),
    MP(14,2,2,  -11,2,3,  -4,2,3,   AN_SLEG_L, 18,0),
    MP(14,2,2,  -11,4,1,  -4,4,1,   AN_SLEG_L, 18,0),
    MP(14,2,2,  -11,6,3,  -4,6,3,   AN_SLEG_L, 18,0),
    MP(14,2,2,  -11,8,1,  -4,8,1,   AN_SLEG_L, 18,0),
    MP(14,2,2,   11,2,3,   4,2,3,   AN_SLEG_R, 18,0),
    MP(14,2,2,   11,4,1,   4,4,1,   AN_SLEG_R, 18,0),
    MP(14,2,2,   11,6,3,   4,6,3,   AN_SLEG_R, 18,0),
    MP(14,2,2,   11,8,1,   4,8,1,   AN_SLEG_R, 18,0),
};
// —— 恶魂(巨立方+九触手) ——
static const MPart P_GHAST[] = {
    MPS(64,64,64, 0,0,80, 0,0,0,    AN_NONE,   0,0, 16,16),
    MPS(8,24,8,  -22,0,44, -22,0,56, AN_TENT,   0,32, 8,8),
    MPS(8,24,8,  -22,0,28, -22,0,40, AN_TENT,   0,32, 8,8),
    MPS(8,24,8,  -22,0,12, -22,0,24, AN_TENT,   0,32, 8,8),
    MPS(8,24,8,   22,0,44,  22,0,56, AN_TENT,   0,32, 8,8),
    MPS(8,24,8,   22,0,28,  22,0,40, AN_TENT,   0,32, 8,8),
    MPS(8,24,8,   22,0,12,  22,0,24, AN_TENT,   0,32, 8,8),
    MPS(8,24,8,    0,0,44,   0,0,56, AN_TENT,   0,32, 8,8),
    MPS(8,24,8,  -11,0,28, -11,0,40, AN_TENT,   0,32, 8,8),
    MPS(8,24,8,   11,0,28,  11,0,40, AN_TENT,   0,32, 8,8),
};
// —— 烈焰人(头+12 旋棒,棒绕身体竖直轴环绕,原版观感) ——
static const MPart P_BLAZE[] = {
    MP(8,8,8,    0,0,24,   0,0,24,  AN_HEAD,   0,0),
    MPS(2,8,2,   -8,0,16,  0,0,16,  AN_ROD,    16,0, 4,4),
    MPS(2,8,2,    8,0,16,   0,0,16,  AN_ROD,    16,0, 4,4),
    MPS(2,8,2,    0,8,16,   0,0,16,  AN_ROD,    16,0, 4,4),
    MPS(2,8,2,    0,-8,16,  0,0,16,  AN_ROD,    16,0, 4,4),
    MPS(2,8,2,   -6,6,10,   0,0,16,  AN_ROD,    16,0, 4,4),
    MPS(2,8,2,    6,6,10,   0,0,16,  AN_ROD,    16,0, 4,4),
    MPS(2,8,2,   -6,-6,10,  0,0,16,  AN_ROD,    16,0, 4,4),
    MPS(2,8,2,    6,-6,10,  0,0,16,  AN_ROD,    16,0, 4,4),
};
// —— 蝙蝠(身+双翼) ——
static const MPart P_BAT[] = {
    MP(4,4,4,    0,2,7,    0,0,6,   AN_HEAD,   0,0),
    MP(6,6,8,    0,0,4,    0,0,0,   AN_NONE,   0,12),
    MPS(10,8,1, -8,0,5,   -3,0,7,   AN_WING_L, 24,3, 10,8),
    MPS(10,8,1,  8,0,5,    3,0,7,   AN_WING_R, 24,3, 10,8),
};
// —— 鱿鱼 ——
static const MPart P_SQUID[] = {
    MP(8,12,8,   0,0,16,   0,0,0,   AN_NONE,   32,0),
    MP(8,8,8,    0,-2,6,   0,0,6,   AN_HEAD,   0,16),
    MPS(1,10,1, -3,0,2,   -3,0,7,   AN_TENT,   32,20, 2,10),
    MPS(1,10,1,  3,0,2,    3,0,7,   AN_TENT,   32,20, 2,10),
    MPS(1,10,1, -3,-4,2,  -3,-1,7,  AN_TENT,   32,20, 2,10),
    MPS(1,10,1,  3,-4,2,   3,-1,7,  AN_TENT,   32,20, 2,10),
    MPS(1,10,1,  0,2,2,    0,5,7,   AN_TENT,   32,20, 2,10),
    MPS(1,10,1,  0,-6,2,   0,-3,7,  AN_TENT,   32,20, 2,10),
};
// —— 兔子 ——
static const MPart P_RABBIT[] = {
    MP(4,4,4,    0,4,5,    0,2,5,   AN_HEAD,   0,0),
    MP(1,4,1,   -1,4,9,   -1,4,7,   AN_NONE,   0,8),
    MP(1,4,1,    1,4,9,    1,4,7,   AN_NONE,   2,8),
    MP(4,5,6,    0,0,3,    0,0,0,   AN_NONE,   16,16),
    MP(1,4,2,   -1,0,2,   -1,0,4,   AN_LEG_L,  0,20),
    MP(1,4,2,    1,0,2,    1,0,4,   AN_LEG_R,  0,20),
};
// —— 铁傀儡(大人形) ——
static const MPart P_GOLEM[] = {
    MP(10,10,10, 0,0,42,   0,0,37,  AN_HEAD,   0,0),
    MP(14,20,6,  0,0,27,   0,0,0,   AN_NONE,   0,40),
    MP(4,30,4,  -9,0,24,  -9,0,38,  AN_ARM_L,  40,40),
    MP(4,30,4,   9,0,24,   9,0,38,  AN_ARM_R,  40,40),
    MP(4,17,4,  -4,0,8.5f, -4,0,17, AN_LEG_L,  0,60),
    MP(4,17,4,   4,0,8.5f,  4,0,17, AN_LEG_R,  0,60),
};
// —— 女巫(人形+尖帽+袍身,袍中心对齐腿) ——
static const MPart P_WITCH[] = {
    MP(8,8,8,    0,0,28,   0,0,24,  AN_HEAD,   0,0),
    MP(8,18,6,   0,0,15,   0,0,0,   AN_NONE,   16,16),
    MP(4,12,4,  -6,0,16,  -6,0,22,  AN_ARM_L,  40,16),
    MP(4,12,4,   6,0,16,   6,0,22,  AN_ARM_R,  40,16),
    MP(4,12,4,  -2,0,6,   -2,0,12,  AN_LEG_L,  0,16),
    MP(4,12,4,   2,0,6,    2,0,12,  AN_LEG_R,  0,16),
    MPS(10,2,10, 0,0,33,   0,0,32,  AN_NONE,   0,88, 10,2),
    MPS(6,11,6,  0,0,39.5f, 0,0,33, AN_NONE,   0,90, 6,11),
};
// —— 潜影贝(壳+探头) ——
static const MPart P_SHULKER[] = {
    MP(8,8,8,    0,0,4,    0,0,0,   AN_NONE,   0,16),
    MP(8,4,8,    0,0,11,   0,0,8,   AN_HEAD,   0,0),
};
// —— 炽足兽(身+两长腿) ——
static const MPart P_STRIDER[] = {
    MP(8,8,8,    0,0,14,   0,0,10,  AN_HEAD,   0,28),
    MP(8,10,12,  0,0,7,    0,0,0,   AN_NONE,   24,28),
    MP(2,18,2,  -2,4,9,   -2,4,18,  AN_LEG_L,  56,40),
    MP(2,18,2,   2,4,9,    2,4,18,  AN_LEG_R,  56,40),
};
// —— 疣猪兽(大四足,头伸出身体前端,腿落地) ——
static const MPart P_HOGLIN[] = {
    MP(8,8,8,    0,26,16,  0,24,13, AN_HEAD,   0,0),
    MP(14,14,20, 0,-3,14,  0,0,0,   AN_NONE,   48,18),
    MP(4,10,4,  -5,22,5,  -5,22,9,  AN_LEG_L,  0,28),
    MP(4,10,4,   5,22,5,   5,22,9,  AN_LEG_R,  0,28),
    MP(4,10,4,  -5,-9,5,  -5,-9,9,  AN_LEG_R,  0,28),
    MP(4,10,4,   5,-9,5,   5,-9,9,  AN_LEG_L,  0,28),
};
// —— 末影龙(简化:体+颈+头+尾+双翼) ——
static const MPart P_DRAGON[] = {
    MP(10,10,16, 0,0,24,   0,0,0,   AN_NONE,   112,60),
    MP(6,6,10,   0,12,30,  0,8,24,  AN_NONE,   112,88),
    MP(8,8,8,    0,18,34,  0,14,28, AN_HEAD,   0,112),
    MP(4,4,8,    0,-12,26, 0,-6,24, AN_TAIL,   136,60),
    MP(4,4,8,    0,-18,24, 0,-12,24, AN_TAIL,  136,60),
    MP(4,4,8,    0,-24,22, 0,-18,24, AN_TAIL,  136,60),
    MPS(24,20,1, -14,0,26, -2,0,28, AN_WING_L, 0,0, 16,16),
    MPS(24,20,1,  14,0,26,  2,0,28, AN_WING_R, 0,0, 16,16),
};
// 生物 → 模型表(与 MB_* 枚举同序)
static const MModel MOB_MODELS[] = {
    { P_HUMAN,   6, 1.00f },  // MB_ZOMBIE
    { P_SKELETON,6, 1.00f },  // MB_SKELETON
    { P_SPIDER,  10,1.00f },  // MB_SPIDER
    { P_CREEPER, 6, 1.00f },  // MB_CREEPER
    { P_SLIME,   2, 1.30f },  // MB_SLIME
    { P_WITCH,   8, 1.00f },  // MB_WITCH
    { P_COW,     6, 1.00f },  // MB_COW
    { P_COW,     6, 0.90f },  // MB_SHEEP(羊毛)
    { P_PIG,     6, 1.00f },  // MB_PIG
    { P_CHICKEN, 7, 1.00f },  // MB_CHICKEN
    { P_BAT,     4, 1.00f },  // MB_BAT
    { P_SQUID,   8, 1.00f },  // MB_SQUID
    { P_RABBIT,  6, 1.00f },  // MB_RABBIT
    { P_GOLEM,   6, 1.00f },  // MB_GOLEM
    { P_HUMAN,   6, 1.00f },  // MB_PIGMAN
    { P_GHAST,   10,1.00f },  // MB_GHAST
    { P_BLAZE,   9, 1.00f },  // MB_BLAZE
    { P_SLIME,   2, 1.30f },  // MB_MAGMA
    { P_SKELETON,6, 1.20f },  // MB_WITHER
    { P_ENDERMAN,6, 1.00f },  // MB_ENDERMAN
    { P_SHULKER, 2, 1.00f },  // MB_SHULKER
    { P_DRAGON,  8, 1.00f },  // MB_DRAGON
    { nullptr,   0, 1.00f },  // MB_LIGHTNING
    { P_HUMAN,   6, 1.00f },  // MB_PIGLIN
    { P_HOGLIN,  6, 1.00f },  // MB_HOGLIN
    { P_STRIDER, 4, 1.00f },  // MB_STRIDER
    { P_HUMAN,    6, 1.05f },  // MB_HUSK(瘦高)
    { P_SKELETON, 6, 1.00f },  // MB_STRAY
    { P_HUMAN,    6, 0.95f },  // MB_DROWNED(微佝偻)
    { P_SPIDER,   10,0.70f },  // MB_CAVESPIDER(小一号)
    { P_HUMAN,    6, 1.00f },  // MB_ZOMBIEVILLAGER
};

// —— 盒体面光栅化 ——
struct MVertex { float sx, srow, c, u, v; };
static void mobTri(const MVertex& A, const MVertex& B, const MVertex& C,
    int tex, short ru, short rv, short rw, short rh, float light,
    unsigned tint, float tAlpha) {
    const HDTexE& T = g_texe[tex];
    if (A.c < 0.12f || B.c < 0.12f || C.c < 0.12f) return;   // 跨近眼面的三角形丢弃(防投影爆炸)
    // 远距 LOD:屏幕像素少于贴图元 2 倍时,该面用贴图矩形均色平涂(原版远景观感,无噪点)
    bool flat = false;
    unsigned flatRGB = 0;
    {
        float w = max(max(A.sx, B.sx), C.sx) - min(min(A.sx, B.sx), C.sx);
        float h = max(max(A.srow, B.srow), C.srow) - min(min(A.srow, B.srow), C.srow);
        if (w < rw * 1.0f || h < rh * 1.0f) {
            flat = true;
            long sr = 0, sg = 0, sb = 0;
            int cnt = 0;
            for (int tv = rv; tv < rv + rh && tv < T.h; tv++)
                for (int tu = ru; tu < ru + rw && tu < T.w; tu++) {
                    unsigned char pi = g_texeIdx[tex][tv * T.w + tu];
                    if (pi < T.n) {
                        const unsigned char* pc = T.pal[pi];
                        sr += pc[0]; sg += pc[1]; sb += pc[2]; cnt++;
                    }
                }
            if (cnt > 0) flatRGB = rgbPack((int)(sr / cnt), (int)(sg / cnt), (int)(sb / cnt));
        }
    }
    int minx = (int)floorf(min(min(A.sx, B.sx), C.sx));
    int maxx = (int)ceilf(max(max(A.sx, B.sx), C.sx));
    int minr = (int)floorf(min(min(A.srow, B.srow), C.srow));
    int maxr = (int)ceilf(max(max(A.srow, B.srow), C.srow));
    if (maxx < 0 || minx >= SW || maxr < 0 || minr >= HDPH) return;
    if (minx < 0) minx = 0;
    if (maxx > SW - 1) maxx = SW - 1;
    if (minr < 0) minr = 0;
    if (maxr > HDPH - 1) maxr = HDPH - 1;
    float d = (B.sx - A.sx) * (C.srow - A.srow) - (B.srow - A.srow) * (C.sx - A.sx);
    if (fabsf(d) < 1e-9f) return;
    for (int r = minr; r <= maxr; r++)
        for (int x = minx; x <= maxx; x++) {
            float w0 = ((B.sx - x) * (C.srow - r) - (B.srow - r) * (C.sx - x)) / d;
            float w1 = ((C.sx - x) * (A.srow - r) - (C.srow - r) * (A.sx - x)) / d;
            float w2 = 1.0f - w0 - w1;
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            float c = A.c * w0 + B.c * w1 + C.c * w2;
            if (c < 0.12f) continue;
            if (c > g_zbuf[r][x] - 0.02f) continue;     // 世界遮挡(逐像素)
            unsigned rgb;
            if (flat) rgb = flatRGB;                     // 远距:均色平涂
            else {
                float u = A.u * w0 + B.u * w1 + C.u * w2;
                float v = A.v * w0 + B.v * w1 + C.v * w2;
                int tx = ru + (int)(u * (rw - 1));
                int ty = rv + (int)(v * (rh - 1));
                if (tx < 0) tx = 0; if (ty < 0) ty = 0;
                if (tx >= T.w) tx = T.w - 1;
                if (ty >= T.h) ty = T.h - 1;
                unsigned char pi = g_texeIdx[tex][ty * T.w + tx];
                if (pi >= T.n) pi = 0;
                const unsigned char* col = T.pal[pi];
                rgb = rgbPack(col[0], col[1], col[2]);
            }
            if (tAlpha > 0.01f) rgb = rgbMix(rgb, tint, tAlpha);
            g_pix[r][x] = rgbScale(rgb, light);
            g_zbuf[r][x] = c;                            // 后画的前面挡后面
        }
}
// —— 单个贴图盒:变换 8 角 + 6 面(背面剔除 + 主轴光) ——
// ox/oy/oz=眼点(投影/剔除);ex/ey/ez=生物原点(世界平移)
static void drawMobBox(const MPart& P, int tex, float yaw, float swing,
    float headYaw, float headPitch, float scl,
    const float F[3], const float R[3], const float U[3],
    float ox, float oy, float oz,
    float ex, float ey, float ez, float L, unsigned tint, float tAlpha) {
    // 1) 部件局部旋转(绕轴心)。手臂/蜘蛛腿摆角由调用方算好传入(swing),
    //    此处只管腿/翼的内置反相
    float rotA = 0;
    switch (P.anim) {
    case AN_LEG_L: rotA = swing; break;
    case AN_LEG_R: rotA = -swing; break;
    case AN_ARM_L: rotA = swing; break;             // 手臂:调用方给已定向摆角
    case AN_ARM_R: rotA = swing; break;
    case AN_WING_L: rotA = swing; break;
    case AN_WING_R: rotA = -swing; break;
    case AN_ROD: rotA = swing; break;
    case AN_TENT: rotA = swing; break;
    case AN_TAIL: rotA = swing; break;
    }
    float hw = P.w / 2 * scl, hh = P.h / 2 * scl, hd = P.d / 2 * scl;
    float cx = P.cx * scl, cy = P.cy * scl, cz = P.cz * scl;
    float ax = P.ax * scl, ay = P.ay * scl, az = P.az * scl;
    // 局部角(相对轴心,含部件中心) → 旋转 → 模型坐标
    float cr[8][3];
    static const int CX[8] = { -1,-1, 1, 1,-1,-1, 1, 1 };
    static const int CY[8] = { -1, 1, 1,-1,-1, 1, 1,-1 };
    static const int CZ[8] = { -1,-1,-1,-1, 1, 1, 1, 1 };
    float ca = cosf(rotA), sa = sinf(rotA);
    float cph = cosf(headPitch), sph = sinf(headPitch);
    for (int i = 0; i < 8; i++) {
        float lx = CX[i] * hw + cx, ly = CY[i] * hd + cy, lz = CZ[i] * hh + cz;
        float rx = lx - ax, ry = ly - ay, rz = lz - az;
        if (P.anim == AN_HEAD) {                        // 头部:俯仰(X)→朝向(Z)
            float ry2 = ry * cph - rz * sph, rz2 = ry * sph + rz * cph; // 绕 X 俯仰(headPitch)
            float cp2 = cosf(headYaw), sp2 = sinf(headYaw);
            float rx2 = rx * cp2 - ry2 * sp2, ry3 = rx * sp2 + ry2 * cp2; // 绕 Z 朝向
            cr[i][0] = rx2 + ax; cr[i][1] = ry3 + ay; cr[i][2] = rz2 + az;
        }
        else if (P.anim == AN_WING_L || P.anim == AN_WING_R) {
            // 翼:绕 Y(前后轴)拍动(模型系)
            float rx2 = rx * ca - rz * sa, rz2 = rx * sa + rz * ca;
            cr[i][0] = rx2 + ax; cr[i][1] = ry + ay; cr[i][2] = rz2 + az;
        }
        else if (P.anim == AN_SLEG_L || P.anim == AN_SLEG_R || P.anim == AN_ROD) {
            // 蜘蛛腿/烈焰棒:绕竖直轴 Z 水平摆动(腿前后刨/棒环绕身体)
            float rx2 = rx * ca - ry * sa, ry2 = rx * sa + ry * ca;
            cr[i][0] = rx2 + ax; cr[i][1] = ry2 + ay; cr[i][2] = rz + az;
        }
        else {                                        // 肢体:绕 X 前后摆
            float ry2 = ry * ca - rz * sa, rz2 = ry * sa + rz * ca;
            cr[i][0] = rx + ax; cr[i][1] = ry2 + ay; cr[i][2] = rz2 + az;
        }
    }
    // 2) 模型→世界(yaw 旋转 + 生物原点平移): 模型 y=前
    float cyw = cosf(yaw), syw = sinf(yaw);
    float wp[8][3];
    for (int i = 0; i < 8; i++) {
        wp[i][0] = ex + (cr[i][1] * cyw + cr[i][0] * syw) / 16.0f;
        wp[i][1] = ey + (cr[i][1] * syw - cr[i][0] * cyw) / 16.0f;
        wp[i][2] = ez + cr[i][2] / 16.0f;
    }
    // 3) 投影(相对眼点!近眼角钳到 0.05,跨界三角形由 mobTri 逐个丢弃)
    MVertex v[8];
    bool allBehind = true;
    for (int i = 0; i < 8; i++) {
        float dx = wp[i][0] - ox, dy = wp[i][1] - oy, dz = wp[i][2] - oz;
        float c = dx * F[0] + dy * F[1] + dz * F[2];
        if (c >= 0.08f) allBehind = false;
        if (c < 0.05f) c = 0.05f;
        float a = dx * R[0] + dy * R[1];
        float b = dx * U[0] + dy * U[1] + dz * U[2];
        v[i].sx = SW / 2.0f + (a / c) * PROJ_X;
        v[i].srow = (HORIZON * 2 + 0.5f) - (b / c) * (PROJ_Y * 2);
        v[i].c = c;
    }
    if (allBehind) return;                               // 整盒在背后才丢弃(贴脸不再消失)
    // 4) 六面:背面剔除 + 主轴光 + 纹理矩形(标准展开)
    //    面: {4 角索引(外向逆时针), 法向}
    static const struct { int i[4]; float n[3]; } FACES[6] = {
        { { 4,5,7,6 }, { 0, 0, 1 } },   // 顶 +z
        { { 0,1,2,3 }, { 0, 0,-1 } },   // 底 -z
        { { 5,4,0,1 }, { -1,0, 0 } },   // -x
        { { 6,7,2,3 }, { 1, 0, 0 } },   // +x
        { { 7,5,1,2 }, { 0, 1, 0 } },   // +y 前
        { { 0,4,6,3 }, { 0,-1, 0 } },   // -y 后
    };
    for (int f = 0; f < 6; f++) {
        // 法向变换到世界(仅 yaw)
        float n[3] = { FACES[f].n[0], FACES[f].n[1], FACES[f].n[2] };
        float nx = n[1] * cyw + n[0] * syw, ny = n[1] * syw - n[0] * cyw, nz = n[2];
        // 视线(眼→面中心)背面剔除
        float fcx = 0, fcy = 0, fcz = 0;
        for (int k = 0; k < 4; k++) {
            fcx += wp[FACES[f].i[k]][0]; fcy += wp[FACES[f].i[k]][1]; fcz += wp[FACES[f].i[k]][2];
        }
        fcx /= 4; fcy /= 4; fcz /= 4;
        if ((fcx - ox) * nx + (fcy - oy) * ny + (fcz - oz) * nz >= 0) continue;
        // 光照:主轴(原版 1.0/0.8/0.6/0.5,与地形一致)
        float light = L * 0.75f;
        float anx = fabsf(nx), any = fabsf(ny), anzz = fabsf(nz);
        if (anzz >= anx && anzz >= any) light = L * (nz > 0 ? 1.0f : 0.5f);
        else if (anx >= any) light = L * 0.6f;
        else light = L * 0.8f;
        // 纹理矩形(标准展开):(w,h,d) → 面
        int w = (int)(P.w * 1), h = (int)(P.h * 1), d = (int)(P.d * 1);
        short ru, rv, rw, rh;
        if (P.tw > 0) { ru = P.u0; rv = P.v0; rw = P.tw; rh = P.th; }
        else switch (f) {
        case 0: ru = (short)(P.u0 + d); rv = P.v0;            rw = (short)w; rh = (short)d; break;  // 顶
        case 1: ru = (short)(P.u0 + d + w); rv = P.v0;        rw = (short)w; rh = (short)d; break;  // 底
        case 2: ru = P.u0; rv = (short)(P.v0 + d);            rw = (short)d; rh = (short)h; break;  // -x
        case 3: ru = (short)(P.u0 + d + w); rv = (short)(P.v0 + d); rw = (short)d; rh = (short)h; break; // +x
        case 4: ru = (short)(P.u0 + d); rv = (short)(P.v0 + d); rw = (short)w; rh = (short)h; break;    // 前
        default: ru = (short)(P.u0 + 2 * d + w); rv = (short)(P.v0 + d); rw = (short)w; rh = (short)h; break; // 后
        }
        // 面内 UV:角顺序 → (0,0)(1,0)(1,1)(0,1) 映射(对面旋转差异忽略)
        const int* idx = FACES[f].i;
        static const float UVQ[4][2] = { {0,0},{1,0},{1,1},{0,1} };
        MVertex q[4];
        for (int k = 0; k < 4; k++) {
            q[k] = v[idx[k]];
            q[k].u = UVQ[k][0];
            q[k].v = UVQ[k][1];
        }
        mobTri(q[0], q[1], q[2], tex, ru, rv, rw, rh, light, tint, tAlpha);
        mobTri(q[0], q[2], q[3], tex, ru, rv, rw, rh, light, tint, tAlpha);
    }
}
// —— 高清生物绘制入口 ——
static void drawMobsHD(const float F[3], const float R[3], const float U[3],
    float ex, float ey, float ez) {
    float L = dayLight() * weatherLight();
    if (L < 0.35f) L = 0.35f;        // 生物保底月光可见(夜里不至于全黑看不清)
    for (auto& m : g_mobs) {
        if (m.kind == MB_LIGHTNING) {                    // 闪电:白色高柱
            float dx[3] = { m.x - ex, m.y - ey, m.z + 8 - ez };
            float c = dx[0] * F[0] + dx[1] * F[1] + dx[2] * F[2];
            if (c <= 0.3f) continue;
            float a = dx[0] * R[0] + dx[1] * R[1];
            float b = dx[0] * U[0] + dx[1] * U[1] + dx[2] * U[2];
            int sx = (int)(SW / 2.0f + (a / c) * PROJ_X);
            for (int r = 0; r < HDPH; r++)
                for (int x = sx - 1; x <= sx + 1; x++)
                    if (x >= 0 && x < SW && g_zbuf[r][x] > c)
                        g_pix[r][x] = rgbPack(250, 250, 255);
            continue;
        }
        if (m.kind >= N_MOBDEFS || !MOB_MODELS[m.kind].p) continue;
        const MModel& mm = MOB_MODELS[m.kind];
        int ti = g_mobTexe[m.kind];
        if (ti < 0 || ti >= g_nMobTexe) continue;
        // 状态效果染色
        unsigned tint = 0; float tAlpha = 0;
        if (g_time - m.lastHurt < 200) { tint = 0xFFFFFF; tAlpha = 0.6f; }      // 受击闪白
        if (m.burning) { tint = rgbPack(255, 110, 30); tAlpha = 0.5f; }         // 燃烧
        // 苦力怕引信:膨胀+闪白
        float scl = mm.scale;
        if (m.kind == MB_CREEPER && m.fuseStart) {
            float prog = min(1.0f, (float)(g_time - m.fuseStart) / 1500.0f);
            scl *= 1.0f + prog * 0.35f;
            if (g_time / 120 % 2) { tint = 0xFFFFFF; tAlpha = 0.75f; }
        }
        if (m.kind == MB_SLIME || m.kind == MB_MAGMA)  // 跳跃压缩
            scl *= 1.0f + sinf(m.walkPhase * 2.0f) * 0.08f;
        // 远距完整模型:投影高度不足 16 像素行时放大(封顶 2.6 倍),
        // 否则远处生物缩成一条竖线看不清形状(终端分辨率低的补偿)
        {
            float dist = sqrtf((m.x - ex) * (m.x - ex) + (m.y - ey) * (m.y - ey)
                + (m.z + 1.0f - ez) * (m.z + 1.0f - ez)) + 0.01f;
            float hpx = 0;
            for (int p = 0; p < mm.n; p++)
                hpx = max(hpx, mm.p[p].cz + mm.p[p].h / 2.0f);
            float rows = hpx * scl / 16.0f / dist * (PROJ_Y * 2.0f);
            if (rows < 16.0f) scl *= min(2.6f, 16.0f / max(1.0f, rows));
        }
        // 步态:对角步(四足前后腿交叉同相);停步时姿态冻结(原版观感)
        float swing = sinf(m.walkPhase) * 0.7f;
        // 行走起伏(原版 |cos 步态| 身体轻微上下),停步后衰减归零
        float bob = 0;
        if (g_time - m.lastMove < 400 && mm.n >= 4 && !MOBDEFS[m.kind].fly)
            bob = fabsf(cosf(m.walkPhase)) * 1.2f * scl;
        // 史莱姆/岩浆怪:跳跃弧线(原版蹦跳,walkPhase 随移动推进)
        float hop = 0;
        if (m.kind == MB_SLIME || m.kind == MB_MAGMA)
            hop = fabsf(sinf(m.walkPhase)) * 7.0f;
        // 头部朝向玩家(偏航±60° 俯仰±30°,原版注视感)
        float headYaw = 0, headPitch = 0;
        {
            float ang = atan2f(g_py - m.y, g_px - m.x) - m.yaw;
            while (ang > 3.14159f) ang -= 6.28318f;
            while (ang < -3.14159f) ang += 6.28318f;
            if (ang > 1.05f) ang = 1.05f;
            if (ang < -1.05f) ang = -1.05f;
            headYaw = ang;
            float hd = sqrtf((g_px - m.x) * (g_px - m.x) + (g_py - m.y) * (g_py - m.y));
            float eyeDz = g_pz + 1.62f - (m.z + 1.4f);
            headPitch = atan2f(eyeDz, hd + 0.01f);
            if (headPitch > 0.5f) headPitch = 0.5f;
            if (headPitch < -0.5f) headPitch = -0.5f;
        }
        // 手臂姿态(原版):僵尸系双臂水平前伸且行走不摆;骷髅敌对举弓;女巫敌对抬手
        float armBase = 0, armSwing = 0.5f;
        if (m.kind == MB_ZOMBIE || m.kind == MB_PIGMAN || m.kind == MB_PIGLIN) {
            armBase = 1.5708f; armSwing = 0.0f;                // 原版 90° 前伸
        }
        if (m.kind == MB_SKELETON || m.kind == MB_WITHER) {
            armBase = m.aggro ? 1.2f : 0.3f;                   // 拉弓姿/持弓垂手
        }
        if (m.kind == MB_WITCH) armBase = m.aggro ? 1.0f : 0.0f;
        // 恶魂触手/烈焰棒:时间驱动(棒逐根错相环绕)
        float tsw = sinf(g_time / 260.0f + m.born) * 0.35f;
        float rsw = (float)(g_time % 628) / 100.0f;
        for (int p = 0; p < mm.n; p++) {
            const MPart& P = mm.p[p];
            float sw = swing;
            if (P.anim == AN_ARM_L) sw = armBase - swing * armSwing;   // 同侧臂与腿反相
            if (P.anim == AN_ARM_R) sw = armBase + swing * armSwing;
            if (P.anim == AN_TENT) sw = tsw + p * 0.6f;                // 触手波浪
            if (P.anim == AN_ROD) sw = rsw + p * 1.1f;                 // 烈焰棒环绕
            if (P.anim == AN_SLEG_L || P.anim == AN_SLEG_R)
                sw = sinf(m.walkPhase * 2.0f + p * 0.8f) * 0.5f;       // 蜘蛛八足快刨
            if (P.anim == AN_WING_L || P.anim == AN_WING_R)
                sw = sinf(g_time / (m.kind == MB_BAT ? 70.0f : 180.0f) + m.born) * 0.9f;
            drawMobBox(P, ti, m.yaw, sw, headYaw, headPitch, scl,
                F, R, U, ex, ey, ez,
                m.x, m.y, m.z + (bob + hop) / 16.0f, L, tint, tAlpha);
        }
        // 近距血条(头顶)
        float dx[3] = { m.x - ex, m.y - ey, m.z + 1.8f - ez };
        float c = dx[0] * F[0] + dx[1] * F[1] + dx[2] * F[2];
        float dist = sqrtf(dx[0] * dx[0] + dx[1] * dx[1] + dx[2] * dx[2]);
        if (c > 0.3f && dist < 14 && m.hp < MOBDEFS[m.kind].hp) {
            float a = dx[0] * R[0] + dx[1] * R[1];
            float b = dx[0] * U[0] + dx[1] * U[1] + dx[2] * U[2];
            int sx = (int)(SW / 2.0f + (a / c) * PROJ_X);
            int pr = (int)((HORIZON * 2 + 0.5f) - (b / c) * (PROJ_Y * 2)) - 2;
            int wpx = (int)(m.hp / MOBDEFS[m.kind].hp * 12);
            for (int k = 0; k < 12; k++)
                for (int rr = pr; rr < pr + 2; rr++)
                    if (sx + k >= 0 && sx + k < SW && rr >= 0 && rr < HDPH)
                        g_pix[rr][sx + k] = k < wpx ? rgbPack(220, 30, 30) : rgbPack(40, 40, 40);
        }
    }
}
// 实体 3D 渲染(ASCII 字符/高清箭矢;高清生物由 drawMobsHD 模型渲染)
static void drawMobs3D() {
    float cy = cosf(g_yaw), sy = sinf(g_yaw), cp = cosf(g_pitch), sp = sinf(g_pitch);
    float F[3] = { cy * cp, sy * cp, sp };
    float R[3] = { -sy, cy, 0 };
    float U[3] = { -cy * sp, -sy * sp, cp };
    float ex = g_px, ey = g_py, ez = g_pz + 1.62f;
    for (auto& m : g_mobs) {
        const MobDef& D = MOBDEFS[m.kind];
        float dx[3] = { m.x - ex, m.y - ey, m.z + 0.9f - ez };
        float c = dx[0] * F[0] + dx[1] * F[1] + dx[2] * F[2];
        if (c <= 0.25f) continue;
        float a = dx[0] * R[0] + dx[1] * R[1];
        float b = dx[0] * U[0] + dx[1] * U[1] + dx[2] * U[2];
        int sx = (int)(SW / 2.0f + (a / c) * PROJ_X);
        int syy = (int)(HORIZON - (b / c) * PROJ_Y);
        float d = sqrtf(dx[0] * dx[0] + dx[1] * dx[1] + dx[2] * dx[2]);
        // 遮挡检测瞄怪头部(z+1.3,中心易被地形挡);近距容差放宽(半身可见即画)
        Hit h; h.face = -1;
        float hx = m.x - ex, hy = m.y - ey, hz = m.z + 1.3f - ez;
        float hl = sqrtf(hx * hx + hy * hy + hz * hz) + 0.01f;
        // 眼内近格(t<0.4,如头埋进树冠)不算遮挡——否则树下一律看不见实体
        if (raycast(ex, ey, ez, hx / hl, hy / hl, hz / hl, hl, h, false)
            && h.t > 0.4f && h.t < hl - (hl < 5.0f ? 0.25f : 0.7f)) continue;
        int hgt = (int)(1.7f / c * PROJ_Y / 2.0f);             // 视高约 1.7 格
        if (m.kind == MB_DRAGON) hgt *= 3;                     // 巨龙
        if (m.kind == MB_LIGHTNING) hgt = 7;                   // 闪电高柱
        if (hgt < 1) hgt = 1;
        if (hgt > 10) hgt = 10;
        WORD col = D.col;
        if (g_time - m.lastHurt < 200) col = A_WHITE;          // 受击闪白
        if (m.burning) col = A_RED;                            // 白天燃烧
        if (m.fuseStart && g_time / 120 % 2) col = A_WHITE;    // 引信闪烁
        if (g_gfx == GFX_HD) continue;                        // 高清:drawMobsHD 模型渲染
        {
            for (int k = 0; k < hgt; k++) put(sx, syy - k + hgt / 2, D.ch, col);
            if (d < 14) {                                      // 近距离血条
                int w = (int)(m.hp / MOBDEFS[m.kind].hp * 6);
                for (int k = 0; k < 6; k++)
                    put(sx - 3 + k, syy + hgt / 2 + 1, L'-', k < w ? A_RED : A_DARK);
            }
        }
    }
    for (auto& ar : g_arrows) {                                // 箭矢
        float dx[3] = { ar.x - ex, ar.y - ey, ar.z - ez };
        float c = dx[0] * F[0] + dx[1] * F[1] + dx[2] * F[2];
        if (c <= 0.25f) continue;
        float a = dx[0] * R[0] + dx[1] * R[1];
        float b = dx[0] * U[0] + dx[1] * U[1] + dx[2] * U[2];
        if (g_gfx == GFX_HD) {
            int px = (int)(SW / 2.0f + (a / c) * PROJ_X);
            int py = (int)((HORIZON - (b / c) * PROJ_Y) * 2.0f + 0.5f);
            unsigned ac = ar.fire ? rgbPack(255, 200, 60) : rgbPack(235, 235, 235);
            for (int k = 0; k < 2; k++)
                if (px >= 0 && px < SW && py + k >= 0 && py + k < HDPH)
                    g_pix[py + k][px] = ac;
        }
        else
            put((int)(SW / 2.0f + (a / c) * PROJ_X), (int)(HORIZON - (b / c) * PROJ_Y),
                ar.fire ? L'*' : L'+', ar.fire ? A_YEL : A_WHITE);
    }
}
// ------------------------- 维度切换(传送门) -------------------------
static int findSafeZ(int dim, int x, int y) {   // 自上而下找站立位(下界避开顶部岩层)
    for (int z = 30; z > 0; z--)
        if (isSolid(getBlock(x, y, z)) && getBlock(x, y, z + 1) == B_AIR
            && getBlock(x, y, z + 2) == B_AIR) return z + 1;
    return 25;
}
static bool g_portalLock = false;               // 传送后离门才允许再触发
static DWORD g_portalT0 = 0, g_lastLavaT = 0, g_lastFireHurt = 0;
static void switchDim(int d) {
    if (d == g_dim) return;
    int old = g_dim;
    g_dimPos[g_dim] = { g_px, g_py, g_pz, g_yaw, g_pitch, true };
    g_dim = d;
    g_cc = nullptr; g_ccCX = 0x7fffffff;        // 区块缓存失效
    g_flowLevel.clear(); g_flowValid = false; g_waterDirty = true;
    g_vz = 0;
    if (d == 1) {                               // 下界:主世界坐标 1:8(原版)
        if (g_dimPos[1].set) { g_px = g_dimPos[1].x; g_py = g_dimPos[1].y; g_pz = g_dimPos[1].z; }
        else {
            g_px = floorf(g_dimPos[old].x / 8.0f) + 0.5f;
            g_py = floorf(g_dimPos[old].y / 8.0f) + 0.5f;
            g_pz = findSafeZ(1, (int)g_px, (int)g_py);
        }
        addMsg(L"踏入下界! (岩浆海与灵魂沙之地,坐标1:8)", A_RED);
    }
    else if (d == 2) {                        // 末地:虚空黑曜石平台
        if (g_dimPos[2].set) { g_px = g_dimPos[2].x; g_py = g_dimPos[2].y; g_pz = g_dimPos[2].z; }
        else { g_px = 57.5f; g_py = 0.5f; g_pz = 25.0f; }
        addMsg(L"踏入末地! (虚空之上,小心坠落;中央有返回门)", A_DMAG);
        bool hasDragon = false;
        for (auto& m : g_mobs) if (m.kind == MB_DRAGON) hasDragon = true;
        if (!hasDragon) {
            spawnMob(MB_DRAGON, 22.5f, 0.5f, 27.0f);       // 末影龙盘踞主岛
            addMsg(L"末影龙盘旋在黑曜石柱之间...", A_RED);
        }
    }
    else {                                    // 回主世界
        if (old == 2 || !g_dimPos[0].set) { g_px = g_spawnX; g_py = g_spawnY; g_pz = g_spawnZ; }
        else { g_px = g_dimPos[0].x; g_py = g_dimPos[0].y; g_pz = g_dimPos[0].z; }
        addMsg(L"回到了主世界", A_GREEN);
    }
    g_peakZ = g_pz;
    g_portalLock = true;
    for (int i = 0; i < 30; i++)
        g_particles.push_back({ g_px + (rand() % 40 - 20) / 10.0f, g_py + (rand() % 40 - 20) / 10.0f,
                                g_pz + 1 + (rand() % 40 - 20) / 10.0f, g_time, L'*', A_MAG });
}
// 准星目标更新:渲染中心射线 = 瞄准射线(同一相机数学)。
// g_look = 看着的方块(≤40 格,不受触及距离限制);g_target = 8 格内可操作方块。
static void updateTarget() {
    Hit h; h.face = -1;
    g_farTarget = false;
    g_look[0] = g_look[1] = g_look[2] = -1; g_lookFace = -1;
    g_target[0] = g_target[1] = g_target[2] = -1; g_targetFace = -1;
    float cp = cosf(g_pitch);
    if (raycast(g_px, g_py, g_pz + 1.62f, cosf(g_yaw) * cp, sinf(g_yaw) * cp,
        sinf(g_pitch), 40.0f, h)) {
        g_look[0] = h.x; g_look[1] = h.y; g_look[2] = h.z; g_lookFace = h.face;
        if (h.t > 8.0f) g_farTarget = true;          // 看得见但够不着
        else {
            g_target[0] = h.x; g_target[1] = h.y; g_target[2] = h.z;
            g_targetFace = h.face;
        }
    }
}
static void execCommand(wstring line);                   // 前向声明(/schedule 用)
static void updatePlayer(float dt) {
    // —— /schedule 到期执行(倒序安全删除) ——
    for (int i = (int)g_sched.size() - 1; i >= 0; i--)
        if (g_time >= g_sched[i].second) {
            wstring fnam = g_sched[i].first;
            g_sched.erase(g_sched.begin() + i);
            execCommand(L"function " + fnam);
        }
    if (g_cmdOpen) return;
    tickMobs(dt);                                    // 怪物/箭矢
    tickTNT();                                       // TNT 引信
    // —— 鼠标视角(原版手感) + 键盘转向兜底 ——
    if (g_panel == P_NONE) {
        g_yaw += g_mouseDX * 0.0028f;
        g_pitch = max(-1.35f, min(1.35f, g_pitch - g_mouseDY * 0.0022f));
        g_mouseDX = g_mouseDY = 0;
        if (g_held[VK_LEFT])  g_yaw -= 2.2f * dt;
        if (g_held[VK_RIGHT]) g_yaw += 2.2f * dt;
        if (g_held[VK_UP])    g_pitch = min(1.35f, g_pitch + 1.5f * dt);
        if (g_held[VK_DOWN])  g_pitch = max(-1.35f, g_pitch - 1.5f * dt);
        if (g_wheel) { g_sel = (g_sel + g_wheel + 9) % 9; g_wheel = 0; }   // 滚轮切栏
    }
    // 眼睛进水判定含流动水位深：浅流(level≥4,水深<眼高)不算入眼——不触发水下
    // 视野与溺水，只有水源/深流才淹到眼睛(原版浅水不溺水)
    int exW = (int)floorf(g_px), eyW = (int)floorf(g_py), ezW = (int)floorf(g_pz + 1.62f);
    bool eyeWater = getBlock(exW, eyW, ezW) == B_WATER && flowLevelAt(exW, eyW, ezW) <= 3;
    g_inWater = getBlock((int)floorf(g_px), (int)floorf(g_py), (int)floorf(g_pz + 0.5f)) == B_WATER;
    bool inLava = getBlock((int)floorf(g_px), (int)floorf(g_py), (int)floorf(g_pz + 0.5f)) == B_LAVA;
    if (inLava && !g_creative && g_time - g_lastLavaT > 500) {
        g_lastLavaT = g_time;
        hurt(4, L"岩浆");
    }
    if (getBlock((int)floorf(g_px), (int)floorf(g_py), (int)floorf(g_pz + 0.5f)) == B_FIRE
        && !g_creative && g_time - g_lastFireHurt > 500) {
        g_lastFireHurt = g_time;
        hurt(1, L"火焰");
    }
    if (g_panel == P_NONE) {
        bool sprint = g_held[VK_CONTROL] && (g_held['W'] || g_held['A'] || g_held['S'] || g_held['D']);
        bool sneak = g_held[VK_SHIFT] && !g_fly;         // 原版:Shift 潜行
        float spd = (sprint ? 7.0f : 4.3f) * (sneak ? 0.45f : 1.0f)
            * (g_inWater ? 0.55f : 1.0f) * (inLava ? 0.35f : 1.0f) * moveSpeedMul();
        if (g_fly) spd = g_held[VK_SHIFT] ? 14.0f : 8.0f; // 飞行 Shift=下降(原版)
        float fx = cosf(g_yaw), fy = sinf(g_yaw), rx = -sinf(g_yaw), ry = cosf(g_yaw);
        float mx = 0, my = 0;
        if (g_held['W']) { mx += fx; my += fy; }
        if (g_held['S']) { mx -= fx; my -= fy; }
        if (g_held['A']) { mx -= rx; my -= ry; }
        if (g_held['D']) { mx += rx; my += ry; }
        float ml = sqrtf(mx * mx + my * my);
        if (ml > 0) { mx = mx / ml * spd * dt; my = my / ml * spd * dt; }
        if (!collides(g_px + mx, g_py, g_pz)) g_px += mx;
        if (!collides(g_px, g_py + my, g_pz)) g_py += my;
    }
    if (g_fly || (g_creative && g_held[VK_SPACE] && !uiLocked())) {
        float vz = 0;
        if (g_held[VK_SPACE]) vz = 7.0f;
        if (g_held['C']) vz = -7.0f;
        if (!uiLocked()) g_pz += vz * dt;
        g_pz = max(1.0f, min((float)(WH - 3), g_pz));
        g_vz = 0; g_peakZ = g_pz;
    }
    else if (g_inWater) {
        g_vz += (g_held[VK_SPACE] ? 16.0f : 4.0f) * dt - 10.0f * dt;
        g_vz = max(-3.0f, min(3.5f, g_vz));
        g_pz += g_vz * dt;
        if (collides(g_px, g_py, g_pz)) { g_pz = floorf(g_pz) + 1; g_vz = 0; }
        g_peakZ = g_pz;
    }
    else {
        g_vz -= 24.0f * dt;
        if (g_vz * dt < -0.45f) g_vz = -0.45f / dt;      // 位移封顶:防穿薄地板(隧穿)
        if (g_held[VK_SPACE] && onGround() && !uiLocked()) {
            g_vz = 8.2f + (g_effects.count(L"jump_boost") ? 2.0f * g_effects[L"jump_boost"].amp : 0);
        }
        g_pz += g_vz * dt;
        if (collides(g_px, g_py, g_pz)) {
            if (g_vz < 0) {
                g_pz = floorf(g_pz) + 1;
                int fall = (int)(g_peakZ - g_pz) - 3;
                if (fall > 0 && g_rules.fallDamage) hurt(fall, L"摔落");
            }
            else g_pz = floorf(g_pz + PHEIGHT) - PHEIGHT - 0.01f;
            g_vz = 0; g_peakZ = g_pz;
        }
        else if (g_vz <= 0 && boxGrounded(g_px, g_py, g_pz)) {
            // 贴地站立:脚刚触到地面即吸附,消除"每帧下坠0.1再弹回"的相机抖动
            if (g_vz < -3.0f) {
                int fall = (int)(g_peakZ - g_pz) - 3;
                if (fall > 0 && g_rules.fallDamage) hurt(fall, L"摔落");
            }
            g_pz = floorf(g_pz - 0.001f) + 1.0f;
            g_vz = 0;
            if (g_pz > g_peakZ) g_peakZ = g_pz;
        }
        if (g_pz < 1) { g_pz = 1; g_vz = 0; g_peakZ = g_pz; }
        if (g_pz > g_peakZ) g_peakZ = g_pz;
    }
    if (eyeWater && !g_creative) {
        g_air -= dt;
        if (g_air < 0 && g_rules.drownDamage) {
            g_air = 0;
            if (g_time - g_lastDrown > 1000) { g_lastDrown = g_time; hurt(2, L"溺水"); }
        }
    }
    else g_air = min(20.0f, g_air + dt * 4);
    if (!g_creative && g_difficulty > 0) {
        int interval = g_rules.fastHunger ? 10000 : 40000;
        bool sprinting = g_held[VK_SHIFT] && (g_held['W'] || g_held['A'] || g_held['S'] || g_held['D']);
        if (sprinting) interval /= 3;
        if (g_time - g_lastHungerDecay > (DWORD)interval) {
            g_lastHungerDecay = g_time;
            g_hunger = max(0, g_hunger - 1);
        }
        bool naturalRegen = g_gamerules[L"naturalRegeneration"] != L"false";
        if (naturalRegen && g_hunger >= 18 && g_hp < 20) {
            if (g_time - g_lastRegen > 3000) {
                g_lastRegen = g_time;
                g_hp = min(20, g_hp + 1);
                if (g_hunger > 0) g_hunger--;
            }
        }
        if (g_hunger == 0 && g_time - g_lastRegen > 4000) {
            g_lastRegen = g_time;
            if (g_hp > 1) hurt(1, L"饥饿");
        }
    }
    // —— 传送门站入(原版:门内停 2s;创造 0.3s) / 末地虚空 ——
    unsigned char feet = getBlock((int)floorf(g_px), (int)floorf(g_py), (int)(g_pz + 0.5f));
    if (feet == B_ENDPORTAL) {                         // 原版:末地门触碰即传送
        if (!g_portalLock) switchDim(g_dim == 2 ? 0 : 2);
    }
    else if (feet == B_PORTAL) {                     // 下界门:门内停 2s(创造0.3s)
        if (!g_portalT0) g_portalT0 = g_time;
        if (g_time - g_portalT0 > (g_creative ? 300 : 2000) && !g_portalLock) {
            switchDim(g_dim == 1 ? 0 : 1);
            g_portalT0 = 0;
        }
    }
    else { g_portalT0 = 0; g_portalLock = false; }
    if (g_dim == 2 && g_pz < -12) {
        g_hp = 0; g_state = ST_DEATH;
        addMsg(L"你掉出了这个世界", A_RED);
    }
    updateTarget();
    // —— 攻击优先于挖掘:准星指向怪物时左键/F 打怪 ——
    bool holdingBreak = (g_mouseL || g_held['F']) && g_panel == P_NONE && !g_cmdOpen;
    int mobTgt = mobAtCrosshair();
    if (mobTgt >= 0 && (g_mouseL || g_held['F'])) {
        if (g_time - g_lastAtkT > 450) { g_lastAtkT = g_time; attackMob(mobTgt); }
        holdingBreak = false;
    }
    if (holdingBreak && g_target[0] >= 0) {
        if (g_breakT[0] != g_target[0] || g_breakT[1] != g_target[1] || g_breakT[2] != g_target[2]) {
            g_breakT[0] = g_target[0]; g_breakT[1] = g_target[1]; g_breakT[2] = g_target[2];
            g_breakProg = 0;
        }
        if (g_creative) { finishBreak(); }
        else {
            float hardness = blockHardness(getBlock(g_target[0], g_target[1], g_target[2]));
            if (g_effects.count(L"haste")) hardness /= 1.0f + 0.5f * g_effects[L"haste"].amp;
            g_breakProg += dt / max(0.05f, hardness);
            if (g_breakProg >= 1.0f) finishBreak();
        }
    }
    else if (g_breakT[0] >= 0 && !holdingBreak) {
        g_breakT[0] = -1; g_breakProg = 0;          // 松开重置
    }
    // —— 效果 tick(再生/中毒/立即类) ——
    if (g_time - g_lastEffectTick > 1500) {
        g_lastEffectTick = g_time;
        if (g_effects.count(L"regeneration") && g_hp < 20 && !g_creative)
            g_hp = min(20, g_hp + g_effects[L"regeneration"].amp + 1);
        if (g_effects.count(L"poison") && !g_creative && g_hp > 1)
            g_hp = max(1, g_hp - (g_effects[L"poison"].amp + 1));
        for (auto it = g_effects.begin(); it != g_effects.end(); )
            if (g_time > it->second.until) it = g_effects.erase(it);
            else ++it;
    }
    // —— 粒子老化 ——
    g_particles.erase(remove_if(g_particles.begin(), g_particles.end(),
        [&](const WorldP& p) { return g_time - p.born > 1200; }), g_particles.end());
    if (g_autosave && !g_saveFile.empty() && g_time - g_lastAutoSave > 30000) {
        g_lastAutoSave = g_time;
        saveWorld();
    }
    // —— 流体 tick：方块变动后 0.2s 内重算，平时 1s 兜底 ——
    if ((g_waterDirty && g_time - g_lastWaterTick > 200) || g_time - g_lastWaterTick > 1000) {
        g_lastWaterTick = g_time;
        g_waterDirty = false;
        tickWater((int)g_px, (int)g_py);
    }
}

// ------------------------- 合成 --------------------------------------
struct Recipe { int outB, outN; vector<pair<int, int>> in; };
static const Recipe RECIPES[] = {
    { B_OAK_PLANK, 4, { { B_OAK_LOG, 1 } } },
    { B_BENCH,     1, { { B_OAK_PLANK, 4 } } },
    { B_GLASS,     4, { { B_SAND, 4 } } },
    { B_SBRICK,    4, { { B_STONE, 4 } } },
    { B_RSANDSTONE,4, { { B_REDSAND, 4 } } },
    { B_ENDBRICK,  4, { { B_ENDSTONE, 4 } } },
    { B_GLOWSTONE, 1, { { B_GLASS, 1 }, { B_COAL_ORE, 1 } } },
    { B_SEALANTERN,1, { { B_GLASS, 2 }, { B_COAL_ORE, 2 } } },
    { B_DIAMONDBLOCK, 1, { { B_EMERALD_ORE, 4 }, { B_COAL_ORE, 4 } } },
    { B_STONE,     1, { { B_COBBLE, 1 }, { B_SAND, 1 } } },
    { B_QUARTZ,    1, { { B_QRTZORE, 4 } } },                          // 下界石英
    { B_PURPUR,    4, { { B_ENDSTONE, 2 }, { B_MAGMA, 2 } } },         // 紫珀(近似)
};
static const int N_RECIPES = sizeof(RECIPES) / sizeof(Recipe);

// ------------------------- 挖 / 放 ------------------------------------
static int dropOf(unsigned char b) {
    if (b == B_STONE) return B_COBBLE;
    if (b == B_GRASS) return B_DIRT;
    return b;
}
static void breakBlock() {
    if (g_look[0] < 0) { addMsg(L"准星没有指向方块", A_DARK); return; }
    if (g_target[0] < 0) { addMsg(L"距离太远了", A_DARK); return; }   // 看得见但够不着
    unsigned char b = getBlock(g_target[0], g_target[1], g_target[2]);
    if (b == B_BEDROCK) { addMsg(L"基岩无法破坏", A_RED); return; }
    if (b == B_WATER) { addMsg(L"水无法被破坏", A_DARK); return; }
    if (b == B_LAVA) { addMsg(L"岩浆无法被破坏", A_DRED); return; }
    if (b == B_PORTAL || b == B_ENDPORTAL) { addMsg(L"传送门无法被破坏(拆框架)", A_DARK); return; }
    if (b == B_FIRE) { addMsg(L"火无法被破坏(会自然熄灭/水可浇灭)", A_DARK); return; }
    setBlock(g_target[0], g_target[1], g_target[2], B_AIR);
    if (b == B_GLASS && g_gamerules[L"doTileDrops"] == L"false") { addMsg(L"玻璃碎裂了", A_CYAN); return; }
    if (g_gamerules[L"doTileDrops"] == L"false") { addMsg(L"破坏了" + wstring(def(b).cn), A_YEL); return; }
    if (b == B_GLASS) { addMsg(L"玻璃碎裂了(没有掉落)", A_CYAN); return; }
    bool isLeaf = (b == B_OAK_LEAF || b == B_SPRUCE_LEAF || b == B_BIRCH_LEAF
        || b == B_JUNGLE_LEAF || b == B_ACACIA_LEAF || b == B_DARK_LEAF);
    if (isLeaf && !g_creative && rand() % 100 < 15) {
        g_hunger = min(20, g_hunger + 3);
        addMsg(L"树叶里掉了个苹果,吃了(+3饥饿)", A_GREEN);
    }
    if (!g_creative) {
        int item = dropOf(b);
        g_inv[item]++;
        bool inBar = false;
        for (int i = 0; i < 9; i++) if (g_hotbar[i] == item) inBar = true;
        if (!inBar)
            for (int i = 0; i < 9; i++)
                if (g_hotbar[i] == 0) { g_hotbar[i] = item; break; }
    }
    addMsg(wstring(L"破坏了") + def(b).cn, A_YEL);
}
static void placeBlock() {
    // 原版:右键功能方块=激活(潜行 Shift 才在其上放置)
    if (g_target[0] >= 0 && !g_held[VK_SHIFT]) {
        unsigned char tb = getBlock(g_target[0], g_target[1], g_target[2]);
        if (tb == B_TNT) { igniteTNT(g_target[0], g_target[1], g_target[2]); return; }
        if (tb == B_BENCH) {
            g_panel = P_CRAFT;
            addMsg(L"打开工作台(空格/回车合成,K 关闭)", A_YEL);
            return;
        }
        if (tb == B_BED) {                             // 原版:夜晚右键床睡觉
            if (g_dim != 0) {                           // 原版:下界/末地床爆炸(>TNT 25%)
                addMsg(L"床在下界/末地发生了爆炸!!", A_RED);
                setBlock(g_target[0], g_target[1], g_target[2], B_AIR);
                explodeAt(g_target[0] + 0.5f, g_target[1] + 0.5f, g_target[2] + 0.5f, 4.0f);
                for (int fx = g_target[0] - 5; fx <= g_target[0] + 5; fx++)     // 点火(外圈幸存地面)
                    for (int fy = g_target[1] - 5; fy <= g_target[1] + 5; fy++)
                        for (int fz = g_target[2] - 3; fz <= g_target[2] + 3; fz++)
                            if (getBlock(fx, fy, fz) == B_AIR
                                && isSolid(getBlock(fx, fy, fz - 1)) && rand() % 3 == 0)
                                setBlock(fx, fy, fz, B_FIRE);
                return;
            }
            if (dayPhase() == 2) {
                g_clock = 7 * 60;
                g_weather = 0;
                addMsg(L"你睡了一觉,天亮了", A_CYAN);
                for (auto& m : g_mobs)
                    if (MOBDEFS[m.kind].hostile) m.hp = 0;   // 原版:睡觉清除敌对怪
            }
            else addMsg(L"现在还不能睡觉(夜晚才可以)", A_DARK);
            return;
        }
        if (tb == B_PISTON || tb == B_STPISTON) {
            activatePiston(g_target[0], g_target[1], g_target[2], tb == B_STPISTON);
            return;
        }
    }
    int b = g_hotbar[g_sel];
    if (b == 0) { addMsg(L"手中没有方块(生存初始为空:挖掘/合成获得)", A_DARK); return; }
    if (!g_creative && g_inv[b] <= 0) { addMsg(wstring(def(b).cn) + L"不足", A_RED); return; }
    if (g_look[0] < 0) { addMsg(L"准星没有指向方块", A_DARK); return; }
    if (g_target[0] < 0) { addMsg(L"距离太远了", A_DARK); return; }   // 看得见但够不着
    int nx = g_target[0], ny = g_target[1], nz = g_target[2];
    switch (g_targetFace) {
    case 0: nx += 1; break;  case 3: nx -= 1; break;
    case 1: ny += 1; break;  case 4: ny -= 1; break;
    case 2: nz += 1; break;  case 5: nz -= 1; break;
    default: return;
    }
    unsigned char cur = getBlock(nx, ny, nz);
    if (cur != B_AIR && cur != B_WATER && cur != B_LAVA && cur != B_FIRE) { addMsg(L"位置被占用", A_DARK); return; }
    if (nx == (int)floorf(g_px) && ny == (int)floorf(g_py)
        && nz >= (int)floorf(g_pz) && nz <= (int)floorf(g_pz + PHEIGHT)) {
        addMsg(L"不能放在自己身上", A_DARK); return;
    }
    setBlock(nx, ny, nz, (unsigned char)b);
    if (!g_creative) g_inv[b]--;
    addMsg(wstring(L"放置了") + def(b).cn, A_GREEN);
}
static void onMouseClick(int button) {
    if (g_state != ST_GAME || g_panel != P_NONE || g_cmdOpen) return;
    if (button == 1) {                              // 左键:开始挖(创造即挖)
        if (g_target[0] >= 0) {
            if (g_creative) { g_breakT[0] = g_target[0];g_breakT[1] = g_target[1];g_breakT[2] = g_target[2]; finishBreak(); }
            else { g_breakT[0] = g_target[0]; g_breakT[1] = g_target[1]; g_breakT[2] = g_target[2]; g_breakProg = 0; }
        }
        else if (g_farTarget) addMsg(L"距离太远了", A_DARK);
        else addMsg(L"准星没有指向方块", A_DARK);
    }
    if (button == 2) placeBlock();                  // 右键:放置
}

// =====================================================================
//  指令系统 —— 1.12.2 原版语法
// =====================================================================
static wstring toLowerW(const wstring& s) {
    wstring r = s;
    for (auto& c : r) c = towlower(c);
    return r;
}
static bool isPlayerToken(const wstring& s) {           // @p @s @e 或任意玩家名
    return s == L"@p" || s == L"@s" || s == L"@e" || s == L"@a" || s == L"你" || s == L"player";
}
static vector<wstring> splitW(const wstring& s, int maxSplit = 32) {
    vector<wstring> out; wstring cur;
    for (wchar_t c : s) {
        if (c == L' ') { if (!cur.empty()) out.push_back(cur); cur.clear(); }
        else cur += c;
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}
// 实体选择器:@p/@s/@a/@r(玩家) @e[type=X,r=N](怪物,1.12.2 语法)
struct SelResult { vector<int> mobs; bool player; };
static SelResult resolveSelector(const wstring& raw) {
    SelResult r;
    wstring s = toLowerW(raw);
    if (s.empty() || s[0] != L'@') return r;
    wchar_t base = s.size() > 1 ? s[1] : L'p';
    wstring type;                                       // type 过滤(空=全部)
    float radius = -1;                                  // r= 距玩家半径
    size_t lb = s.find(L'[');
    if (lb != wstring::npos) {
        wstring args = s.substr(lb + 1);
        size_t rb = args.find(L']');
        if (rb != wstring::npos) args = args.substr(0, rb);
        for (auto& kv : splitW(args)) {
            size_t eq = kv.find(L'=');
            if (eq == wstring::npos) continue;
            wstring k = kv.substr(0, eq), v = kv.substr(eq + 1);
            if (k == L"type") {
                type = toLowerW(v);
                if (type.rfind(L"minecraft:", 0) == 0) type = type.substr(10);
                if (type == L"zombie_pigman") type = L"pigman";
                if (type == L"zombie_piglin") type = L"piglin";
            }
            else if (k == L"r")
                radius = (float)wcstol(v.c_str(), 0, 10);
        }
    }
    if (base == L'e') {
        for (size_t i = 0; i < g_mobs.size(); i++) {
            const MobDef& D = MOBDEFS[g_mobs[i].kind];
            wstring cn = D.name;
            wstring enName = toLowerW(D.en);
            if (!type.empty() && type != enName && type != cn && type != L"player") continue;
            if (type == L"player") continue;
            if (radius >= 0) {
                float dx = g_mobs[i].x - g_px, dy = g_mobs[i].y - g_py;
                if (dx * dx + dy * dy > radius * radius) continue;
            }
            r.mobs.push_back((int)i);
        }
    }
    else r.player = true;                             // @p/@s/@a/@r:单玩家=自己
    return r;
}
// 按名字查方块：minecraft: 前缀 / 英文名 / 中文名 / 数字ID / 前缀模糊
static int findBlockByName(const wstring& raw) {
    wstring n = toLowerW(raw);
    if (n.rfind(L"minecraft:", 0) == 0) n = n.substr(10);
    if (n == L"air" || raw == L"空气") return 0;      // 原版:air 可用于 fill/setblock 清除
    for (int i = 1; i < B_COUNT; i++)
        if (n == toLowerW(fromUtf8(string(def(i).en)))) return i;
    for (int i = 1; i < B_COUNT; i++)
        if (raw == def(i).cn) return i;
    int id = 0;
    if (swscanf(n.c_str(), L"%d", &id) == 1 && id >= 1 && id < B_COUNT) return id;
    for (int i = 1; i < B_COUNT; i++)
        if (toLowerW(fromUtf8(string(def(i).en))).find(n) == 0 && n.size() >= 3) return i;
    if (n == L"flint_and_steel" || raw == L"打火石") return B_FIRE;   // 打火石=取火
    return -1;
}
static float g_cmdOx, g_cmdOy, g_cmdOz;         // /execute at 实体原点(相对坐标基准)
static bool g_cmdHasOrigin = false;
static int g_cmdExecMob = -1;    // /execute as 语境的执行实体
static float cmdOx() { return g_cmdHasOrigin ? g_cmdOx : g_px; }
static float cmdOy() { return g_cmdHasOrigin ? g_cmdOy : g_py; }
static float cmdOz() { return g_cmdHasOrigin ? g_cmdOz : g_pz; }
static bool parseCoord(const wstring& tok, float base, float& out) {
    if (tok.empty()) return false;
    if (tok[0] == L'~') {
        float off = 0;
        if (tok.size() > 1 && swscanf(tok.c_str() + 1, L"%f", &off) != 1) return false;
        out = base + off;
        return true;
    }
    return swscanf(tok.c_str(), L"%f", &out) == 1;
}

static wstring joinFrom(const vector<wstring>& t, size_t i) {   // 拼接剩余文本
    wstring s;
    for (; i < t.size(); i++) { if (!s.empty()) s += L' '; s += t[i]; }
    return s;
}
static bool parseBool(const wstring& v, bool& out) {            // Java 布尔校验
    wstring n = toLowerW(v);
    if (n == L"true" || n == L"开") { out = true; return true; }
    if (n == L"false" || n == L"关") { out = false; return true; }
    return false;
}
static void setRuleVal(const wstring& rule, const wstring& val) {
    g_gamerules[rule] = val;
    if (rule == L"doDaylightCycle") g_rules.dayCycle = (val == L"true") ? 1 : 0;
    if (rule == L"doFallDamage" || rule == L"fallDamage") g_rules.fallDamage = (val == L"true") ? 1 : 0;
    if (rule == L"drownDamage") g_rules.drownDamage = (val == L"true") ? 1 : 0;
    if (rule == L"fastHunger") g_rules.fastHunger = (val == L"true") ? 1 : 0;
}
static int clockToTicks() { return ((g_clock / 60 - 6 + 24) % 24) * 1000 + (g_clock % 60) * 1000 / 60; }
static void ticksToClock(int ticks) { g_clock = ((ticks / 1000 + 6) % 24) * 60 + (ticks % 1000) * 60 / 1000; }

// 已知 gamerule 布尔规则（原版 1.12.2 全表）
static const wchar_t* GAMERULES[] = {
    L"commandBlockOutput", L"disableElytraMovementCheck", L"doDaylightCycle", L"doEntityDrops",
    L"doFireTick", L"doLimitedCrafting", L"doMobSpawning", L"doMobLoot", L"doTileDrops",
    L"doWeatherCycle", L"gameLoopFunction", L"keepInventory", L"logAdminCommands",
    L"maxEntityCramming", L"mobGriefing", L"naturalRegeneration", L"randomTickSpeed",
    L"reducedDebugInfo", L"sendCommandFeedback", L"showDeathMessages", L"spawnRadius",
    L"spectatorsGenerateChunks"
};
static const int N_GAMERULES = 22;

static const wchar_t* CMD_HELP_PAGES[] = {
    L"/clear [玩家] /defaultgamemode <模式> /difficulty <难度> /gamemode <模式>",
    L"/gamerule <规则> [值] /give <玩家> <方块> [数量] /help [页] /kill [玩家]",
    L"/list /locate <结构> /me <动作> /say <信息> /function <名>",
    L"/save-all /seed /setblock <xyz> <方块> [模式] /setworldspawn /save-on|off",
    L"/spawnpoint /teleport|tp <x y z> /tell|w <玩家> <信息> /testforblock <xyz> <方块>",
    L"/time <add|query|set> <值> /title <玩家> title <文本> /toggledownfall",
    L"/weather <clear|rain|thunder> /xp <数量> /fill <xyz..> <方块> [模式] /clone",
    L"/effect <玩家> <效果> [秒] [等级] /particle <名> <xyz> /summon <实体>",
    L"/scoreboard objectives|players /trigger <名> <add|set> <值> /advancement",
    L"/worldborder set|add|get /execute <玩家> <xyz> <指令> /recipe /reload",
    L"/op /deop /ban /pardon /kick /whitelist /playsound /debug /tellraw /publish",
};
static const int N_HELP_PAGES = 11;

static void cmdUsage(const wchar_t* u) { addMsg(wstring(L"用法: ") + u, A_RED); }
static void cmdErr(const wstring& e) { addMsg(e, A_RED); }
static void cmdOk(const wstring& m) { addMsg(m, A_GREEN); }

// 召唤落点:视野锥内(投影入屏)+无遮挡+非水面的第一个候选;兜底正前方
static void summonMobVisible(int kind) {
    float ex = g_px, ey = g_py, ez = g_pz + 1.62f;
    for (int cand = 0; cand < 12; cand++) {
        float dist = 6 + (cand % 4) * 1.5f;
        float ang = g_yaw + (cand / 4 - 1) * 0.4f;
        float x = g_px + cosf(ang) * dist, y = g_py + sinf(ang) * dist;
        int gz = 0;
        for (int z = WH - 3; z > 0; z--)
            if (isSolid(getBlock((int)x, (int)y, z))) { gz = z + 1; break; }
        if (!gz || getBlock((int)x, (int)y, gz) == B_WATER) continue;   // 避开水面弹跳
        float cyv = cosf(g_yaw), syv = sinf(g_yaw), cpv = cosf(g_pitch), spv = sinf(g_pitch);
        float Fv[3] = { cyv * cpv, syv * cpv, spv };
        float Rv[3] = { -syv, cyv, 0 };
        float Uv[3] = { -cyv * spv, -syv * spv, cpv };
        float dxv[3] = { x - ex, y - ey, gz + 0.9f - ez };
        float c = dxv[0] * Fv[0] + dxv[1] * Fv[1] + dxv[2] * Fv[2];
        if (c <= 0.5f) continue;
        float a = dxv[0] * Rv[0] + dxv[1] * Rv[1];
        float b = dxv[0] * Uv[0] + dxv[1] * Uv[1] + dxv[2] * Uv[2];
        int sx = (int)(SW / 2.0f + (a / c) * PROJ_X);
        int syy = (int)(HORIZON - (b / c) * PROJ_Y);
        if (sx < 6 || sx > SW - 7 || syy < 3 || syy > VIEW_H - 6) continue;   // 投影须入屏
        Hit h; h.face = -1;
        float hx = x - ex, hy = y - ey, hz = gz + 1.3f - ez;
        float hl = sqrtf(hx * hx + hy * hy + hz * hz) + 0.01f;
        if (raycast(ex, ey, ez, hx / hl, hy / hl, hz / hl, hl, h, false)) continue;
        spawnMob(kind, x, y, (float)gz);
        return;
    }
    for (float dist : { 4.5f, 7.0f, 10.0f }) {            // 兜底:过近(2格)会超出窄视口下沿
        float x = g_px + cosf(g_yaw) * dist, y = g_py + sinf(g_yaw) * dist;
        for (int z = WH - 3; z > 0; z--)
            if (isSolid(getBlock((int)x, (int)y, z))
                && getBlock((int)x, (int)y, z + 1) == B_AIR
                && getBlock((int)x, (int)y, z + 2) == B_AIR) {
                spawnMob(kind, x, y, z + 1.0f);
                return;
            }
    }
}
static void execCommand(wstring line) {
    while (!line.empty() && (line[0] == L'/' || line[0] == L' ')) line.erase(0, 1);
    if (line.empty()) return;
    vector<wstring> t = splitW(line);
    wstring cmd = toLowerW(t[0]);
    size_t a = 1;                                   // 参数起点（自动跳过玩家选择器）
    if (cmd == L"give" || cmd == L"teleport" || cmd == L"tp" || cmd == L"tell"
        || cmd == L"w" || cmd == L"title" || cmd == L"kill" || cmd == L"clear"
        || cmd == L"spawnpoint" || cmd == L"xp" || cmd == L"me"
        || cmd == L"effect" || cmd == L"advancement" || cmd == L"scoreboard"
        || cmd == L"function" || cmd == L"weather" || cmd == L"difficulty"
        || cmd == L"gamemode" || cmd == L"particle") {
        // /give 玩家 物品 / /tp 玩家 x y z 等 —— 选择器或玩家名可省略
        // (tp 的裸 @e 不跳过:@e 是实体集合,进选择器分支)
        if (t.size() > a && isPlayerToken(t[a])
            && !((cmd == L"tp" || cmd == L"teleport") && t[a] == L"@e")) a++;
    }

    if (cmd == L"help" || cmd == L"?") {
        int page = 1;
        if (t.size() > a) page = max(1, min(N_HELP_PAGES, (int)wcstol(t[a].c_str(), 0, 10)));
        addMsg(wstring(L"--- 显示帮助第 ") + to_wstring(page) + L"/" + to_wstring(N_HELP_PAGES) + L" 页 ---", A_WHITE);
        addMsg(CMD_HELP_PAGES[page - 1], A_CYAN);
        addMsg(L"/help <页码> 翻页", A_DARK);
    }
    else if (cmd == L"seed") {
        addMsg(L"种子: [" + to_wstring(g_seed) + L"]", A_YEL);
    }
    else if (cmd == L"give") {                                // /give <玩家> <物品> [数量]
        if (t.size() < a + 1) { cmdUsage(L"/give <玩家> <方块> [数量]"); return; }
        int b = findBlockByName(t[a]);
        if (b <= 0) { cmdErr(L"无法解析物品 '" + t[a] + L"'"); return; }
        int n = t.size() > a + 1 ? max(1, min(999, (int)wcstol(t[a + 1].c_str(), 0, 10))) : 1;
        g_inv[b] = min(g_inv[b] + n, 9999);
        cmdOk(wstring(L"将 ") + to_wstring(n) + L" 个 " + def(b).cn + L" 给予 你");
    }
    else if (cmd == L"teleport" || cmd == L"tp") {            // /tp [玩家] <x> <y> <z>
        // 选择器模式:/tp @e[type=zombie] @s 或 /tp @e 10 20 10
        bool selMode = t.size() > a && !t[a].empty() && t[a][0] == L'@'
            && (t[a].find(L'[') != wstring::npos || t[a] == L"@e"
                || (t.size() > a + 1 && !t[a + 1].empty() && t[a + 1][0] == L'@'));
        if (!selMode && g_cmdExecMob >= 0 && t.size() >= a + 3) {   // execute as 语境:作用于执行实体
            float dx, dy, dz;
            if (parseCoord(t[a], cmdOx(), dx) && parseCoord(t[a + 1], cmdOy(), dy)
                && parseCoord(t[a + 2], cmdOz(), dz)) {
                Mob& tm = g_mobs[g_cmdExecMob];
                tm.x = dx; tm.y = dy; tm.z = dz;
                cmdOk(wstring(L"已传送 ") + MOBDEFS[tm.kind].name);
                return;
            }
        }
        if (selMode) {
            SelResult sr = resolveSelector(t[a]);
            float dx = 0, dy = 0, dz = 0;
            if (t.size() > a + 1 && t[a + 1][0] == L'@') {      // 目的地=实体(取其位置)
                SelResult dst = resolveSelector(t[a + 1]);
                if (dst.player) { dx = g_px; dy = g_py; dz = g_pz; }
                else if (!dst.mobs.empty()) {
                    dx = g_mobs[dst.mobs[0]].x; dy = g_mobs[dst.mobs[0]].y; dz = g_mobs[dst.mobs[0]].z;
                }
                else { cmdErr(L"目的地选择器没有匹配到实体"); return; }
            }
            else if (t.size() >= a + 4
                && parseCoord(t[a + 1], cmdOx(), dx) && parseCoord(t[a + 2], cmdOy(), dy)
                && parseCoord(t[a + 3], cmdOz(), dz)) {
            }
            else { cmdUsage(L"/tp <目标> <目的地 | x y z>"); return; }
            int n = 0;
            for (int mi : sr.mobs) {                     // 逐个实体传送
                g_mobs[mi].x = dx; g_mobs[mi].y = dy; g_mobs[mi].z = dz;
                for (int p = 0; p < 4; p++)
                    g_particles.push_back({ dx, dy, dz + 1, g_time, L'*', A_MAG });
                n++;
            }
            if (sr.player) {
                g_px = dx; g_py = dy; g_pz = max(1.0f, min((float)(WH - 3), dz));
                g_vz = 0; g_peakZ = g_pz;
                n++;
            }
            if (n == 0) { cmdErr(L"选择器没有匹配到实体"); return; }
            cmdOk(L"已传送 " + to_wstring(n) + L" 个实体");
            return;
        }
        if (t.size() < a + 3) { cmdUsage(L"/teleport <x> <y> <z>"); return; }
        float x, y, z;
        if (!parseCoord(t[a], cmdOx(), x) || !parseCoord(t[a + 1], cmdOy(), y) || !parseCoord(t[a + 2], cmdOz(), z)) {
            cmdErr(L"无效坐标"); return;
        }
        g_px = x; g_py = y; g_pz = max(1.0f, min((float)(WH - 3), z)); g_vz = 0; g_peakZ = g_pz;
        cmdOk(wstring(L"将 你 传送到 ") + to_wstring((int)x) + L"," + to_wstring((int)y) + L"," + to_wstring((int)z));
    }
    else if (cmd == L"time") {                                // /time <add|query|set> <值>
        if (t.size() < a + 1) { cmdUsage(L"/time <add|query|set> <值>"); return; }
        wstring sub = toLowerW(t[a]);
        if (sub == L"set" && t.size() > a + 1) {
            wstring v = toLowerW(t[a + 1]);
            if (v == L"day") g_clock = 7 * 60;                  // 1000 ticks
            else if (v == L"noon") g_clock = 12 * 60;
            else if (v == L"night") g_clock = 19 * 60;          // 13000 ticks
            else if (v == L"midnight") g_clock = 0;             // 18000 ticks
            else g_clock = (((int)wcstol(v.c_str(), 0, 10) / 1000 + 6) % 24) * 60;
            cmdOk(L"已将时间设为 " + to_wstring(g_clock / 60) + L":" + to_wstring(g_clock % 60));
        }
        else if (sub == L"add" && t.size() > a + 1) {
            ticksToClock(clockToTicks() + (int)wcstol(t[a + 1].c_str(), 0, 10));
            cmdOk(L"已将时间增加 " + t[a + 1]);
        }
        else if (sub == L"query") {
            cmdOk(L"当日时间为 " + to_wstring(clockToTicks()));
        }
        else cmdUsage(L"/time <add|query|set> <值>");
    }
    else if (cmd == L"gamemode" || cmd == L"defaultgamemode") {
        if (t.size() <= a) { cmdUsage(L"/gamemode <模式>"); return; }
        wstring v = toLowerW(t[a]);
        bool cr = (v == L"1" || v == L"c" || v == L"creative");
        bool sv = (v == L"0" || v == L"s" || v == L"survival");
        if (!cr && !sv) { cmdErr(L"未知的游戏模式 '" + t[a] + L"'"); return; }
        if (cmd == L"gamemode") { g_creative = cr; }
        cmdOk(wstring((cmd == L"gamemode") ? L"将 你的游戏模式设为" : L"默认游戏模式已设为")
            + (cr ? L"创造模式" : L"生存模式"));
    }
    else if (cmd == L"difficulty") {
        if (t.size() <= a) { cmdUsage(L"/difficulty <peaceful|easy|normal|hard>"); return; }
        wstring v = toLowerW(t[a]);
        int d = -1;
        if (v == L"peaceful" || v == L"p" || v == L"0" || v == L"和平") d = 0;
        else if (v == L"easy" || v == L"e" || v == L"1" || v == L"简单") d = 1;
        else if (v == L"normal" || v == L"n" || v == L"2" || v == L"普通") d = 2;
        else if (v == L"hard" || v == L"h" || v == L"3" || v == L"困难") d = 3;
        if (d < 0) { cmdErr(L"未知的难度 '" + t[a] + L"'"); return; }
        g_difficulty = d;
        static const wchar_t* DN[] = { L"和平", L"简单", L"普通", L"困难" };
        cmdOk(wstring(L"将难度设为") + DN[d]);
    }
    else if (cmd == L"gamerule") {                            // /gamerule <规则> [值]
        if (t.size() <= a) { cmdUsage(L"/gamerule <规则> [值]"); return; }
        wstring rule = t[a];
        if (t.size() < a + 2) {                                 // 查询（无值）
            auto it = g_gamerules.find(rule);
            wstring val = (it != g_gamerules.end()) ? it->second : wstring(L"false");
            cmdOk(L"游戏规则 " + rule + L" 当前为: " + val);
            return;
        }
        static const wchar_t* INTRULES[] = { L"spawnRadius", L"randomTickSpeed",
                                             L"maxEntityCramming", L"maxCommandChainLength" };
        for (auto& ir : INTRULES)
            if (rule == ir) {                                // 原版:数值型规则
                int v = (int)wcstol(t[a + 1].c_str(), 0, 10);
                if (v < 0) v = 0;
                setRuleVal(rule, to_wstring(v));
                cmdOk(L"游戏规则 " + rule + L" 已更新为: " + to_wstring(v));
                return;
            }
        bool bv;
        if (!parseBool(t[a + 1], bv)) { cmdErr(L"'" + t[a + 1] + L"' 不是布尔值或数值"); return; }
        setRuleVal(rule, bv ? L"true" : L"false");
        cmdOk(L"游戏规则 " + rule + L" 已更新为: " + (bv ? L"true" : L"false"));
    }
    else if (cmd == L"setblock") {                            // /setblock <xyz> <方块> [destroy|keep|replace]
        if (t.size() < a + 4) { cmdUsage(L"/setblock <x> <y> <z> <方块> [模式]"); return; }
        long long x, y, z;
        if (swscanf(t[a].c_str(), L"%lld", &x) != 1 || swscanf(t[a + 1].c_str(), L"%lld", &y) != 1
            || swscanf(t[a + 2].c_str(), L"%lld", &z) != 1) {
            cmdErr(L"无效坐标"); return;
        }
        if (z < 1 || z >= WH) { cmdErr(L"高度超出世界边界"); return; }
        int b = findBlockByName(t[a + 3]);
        if (b < 0) { cmdErr(L"无法解析方块 '" + t[a + 3] + L"'"); return; }
        wstring mode = t.size() > a + 4 ? toLowerW(t[a + 4]) : L"replace";
        unsigned char cur = getBlock((int)x, (int)y, (int)z);
        if (mode == L"keep" && cur != B_AIR) { cmdErr(L"该位置已有方块"); return; }
        if (!insideBorder((int)x, (int)y)) { cmdErr(L"无法在世界边界外修改方块"); return; }
        setBlock((int)x, (int)y, (int)z, (unsigned char)b);
        cmdOk(wstring(L"已将方块 ") + BNAME_CN((unsigned char)b) + L" 放置在 " + t[a] + L"," + t[a + 1] + L"," + t[a + 2]);
    }
    else if (cmd == L"fill") {                                // /fill <xyz1> <xyz2> <方块> [模式]
        if (t.size() < a + 7) { cmdUsage(L"/fill <x1 y1 z1 x2 y2 z2> <方块> [模式]"); return; }
        long long x1, y1, z1, x2, y2, z2;
        if (swscanf(t[a].c_str(), L"%lld", &x1) != 1 || swscanf(t[a + 1].c_str(), L"%lld", &y1) != 1
            || swscanf(t[a + 2].c_str(), L"%lld", &z1) != 1 || swscanf(t[a + 3].c_str(), L"%lld", &x2) != 1
            || swscanf(t[a + 4].c_str(), L"%lld", &y2) != 1 || swscanf(t[a + 5].c_str(), L"%lld", &z2) != 1) {
            cmdErr(L"无效坐标"); return;
        }
        long long vol = (abs((int)(x2 - x1)) + 1) * (abs((int)(y2 - y1)) + 1) * (abs((int)(z2 - z1)) + 1);
        if (vol > 32768) { cmdErr(L"无法填充超过 32768 个方块"); return; }
        int b = findBlockByName(t[a + 6]);
        if (b < 0) { cmdErr(L"无法解析方块 '" + t[a + 6] + L"'"); return; }
        wstring mode = t.size() > a + 7 ? toLowerW(t[a + 7]) : L"replace";
        long long lo[3] = { min(x1, x2), min(y1, y2), min(z1, z2) };
        long long hi[3] = { max(x1, x2), max(y1, y2), max(z1, z2) };
        long long n = 0;
        for (long long z = lo[2]; z <= hi[2]; z++)
            for (long long y = lo[1]; y <= hi[1]; y++)
                for (long long x = lo[0]; x <= hi[0]; x++) {
                    if (z < 1 || z >= WH) continue;
                    bool edge = (x == lo[0] || x == hi[0] || y == lo[1] || y == hi[1] || z == lo[2] || z == hi[2]);
                    if (mode == L"hollow" && !edge) continue;   // 空心：只填外壳
                    if (mode == L"outline" && !edge) continue;   // 轮廓：只填边线
                    unsigned char cur = getBlock((int)x, (int)y, (int)z);
                    if (mode == L"keep" && cur != B_AIR) continue;
                    if (mode == L"replace" || mode == L"destroy" || mode == L"hollow" || mode == L"outline") {
                        if ((mode == L"hollow" || mode == L"outline") && cur != B_AIR && edge) {
                            setBlock((int)x, (int)y, (int)z, (unsigned char)b); n++;
                        }
                        else if (mode != L"hollow" && mode != L"outline") {
                            setBlock((int)x, (int)y, (int)z, (unsigned char)b); n++;
                        }
                    }
                }
        cmdOk(L"填充了 " + to_wstring((int)n) + L" 个方块(体积 " + to_wstring((int)vol) + L")");
    }
    else if (cmd == L"clone") {                               // /clone <xyz1> <xyz2> <xyz3>
        if (t.size() < a + 9) { cmdUsage(L"/clone <x1 y1 z1 x2 y2 z2 x y z>"); return; }
        long long v[9];
        for (int i = 0; i < 9; i++)
            if (swscanf(t[a + i].c_str(), L"%lld", &v[i]) != 1) { cmdErr(L"无效坐标"); return; }
        long long vol = (abs((int)(v[3] - v[0])) + 1) * (abs((int)(v[4] - v[1])) + 1) * (abs((int)(v[5] - v[2])) + 1);
        if (vol > 32768) { cmdErr(L"无法复制超过 32768 个方块"); return; }
        long long lo[3] = { min(v[0], v[3]), min(v[1], v[4]), min(v[2], v[5]) };
        long long hi[3] = { max(v[0], v[3]), max(v[1], v[4]), max(v[2], v[5]) };
        long long n = 0;
        for (long long z = lo[2]; z <= hi[2]; z++)
            for (long long y = lo[1]; y <= hi[1]; y++)
                for (long long x = lo[0]; x <= hi[0]; x++) {
                    long long nz = z - lo[2] + v[6], ny = y - lo[1] + v[7], nx = x - lo[0] + v[8];
                    if (nz < 1 || nz >= WH) continue;
                    setBlock((int)nx, (int)ny, (int)nz, getBlock((int)x, (int)y, (int)z));
                    n++;
                }
        cmdOk(L"已复制 " + to_wstring((int)n) + L" 个方块");
    }
    else if (cmd == L"weather") {                             // /weather <clear|rain|thunder> [时长]
        if (t.size() <= a) { cmdUsage(L"/weather <clear|rain|thunder>"); return; }
        wstring v = toLowerW(t[a]);
        if (v == L"clear" || v == L"晴朗") g_weather = 0;
        else if (v == L"rain" || v == L"降雨") g_weather = 1;
        else if (v == L"thunder" || v == L"雷暴") g_weather = 2;
        else { cmdErr(L"未知的天气 '" + t[a] + L"'"); return; }
        static const wchar_t* WN[] = { L"晴朗", L"降雨", L"雷暴" };
        cmdOk(wstring(L"天气已设为") + WN[g_weather]);
    }
    else if (cmd == L"toggledownfall") {
        g_weather = g_weather ? 0 : 1;
        cmdOk(g_weather ? L"开始降雨" : L"降雨停止");
    }
    else if (cmd == L"xp") {                                  // /xp <数量> [玩家]
        if (t.size() <= a) { cmdUsage(L"/xp <数量> [玩家]"); return; }
        int n = (int)wcstol(t[a].c_str(), 0, 10);
        g_xp = max(0, g_xp + n);
        cmdOk(L"给予 你 " + to_wstring(n) + L" 点经验(共 " + to_wstring(g_xp) + L")");
    }
    else if (cmd == L"kill") {                       // /kill [@e[type=X]](实体)或自己
        if (t.size() > a && !t[a].empty() && t[a][0] == L'@') {
            SelResult sr = resolveSelector(t[a]);
            int n = 0;
            for (size_t k = sr.mobs.size(); k > 0; k--) {   // 置死,统一走 tickMobs 死亡分支
                Mob& m = g_mobs[sr.mobs[k - 1]];
                m.hp = 0;                                   // (粒子/经验/龙蛋/掉落在通用流程)
                n++;
            }
            if (n == 0 && !sr.player) { cmdErr(L"选择器没有匹配到实体"); return; }
            if (sr.player) { g_hp = 0; g_state = ST_DEATH; n++; }
            cmdOk(L"消灭了 " + to_wstring(n) + L" 个实体");
            return;
        }
        g_hp = 0;
        g_state = ST_DEATH;
        addMsg(L"你死了", A_RED);
    }
    else if (cmd == L"clear") {                          // /clear [玩家] [物品]
        int n = 0;
        if (t.size() > a) {                                  // 只清指定物品(原版语法)
            int b = findBlockByName(t[a]);
            if (b < 0) { cmdErr(L"无法解析物品 '" + t[a] + L"'"); return; }
            n = g_inv[b];
            g_inv[b] = 0;
            cmdOk(L"已清除 " + to_wstring(n) + L" 个 " + BNAME_CN((unsigned char)b));
        }
        else {
            for (int i = 0; i < B_COUNT; i++) { n += g_inv[i]; g_inv[i] = 0; }
            cmdOk(L"已清除 你的背包,移除了 " + to_wstring(n) + L" 个物品");
        }
    }
    else if (cmd == L"list") {
        cmdOk(L"现在有 1/1 个玩家在线: 你");
    }
    else if (cmd == L"say") {
        if (t.size() <= a) { cmdUsage(L"/say <信息>"); return; }
        addMsg(L"[你] " + joinFrom(t, a), A_MAG);
    }
    else if (cmd == L"me") {
        if (t.size() <= a) { cmdUsage(L"/me <动作>"); return; }
        addMsg(L"* 你 " + joinFrom(t, a), A_MAG);
    }
    else if (cmd == L"tell" || cmd == L"w" || cmd == L"msg") {
        if (t.size() < 2) { cmdUsage(L"/tell <玩家> <信息>"); return; }
        addMsg(L"你悄悄地对 " + t[1] + L" 说: " + joinFrom(t, 2), A_GRAY);
    }
    else if (cmd == L"title") {                               // /title <玩家> title <文本>
        if (t.size() < a + 2) { cmdUsage(L"/title <玩家> title <文本>"); return; }
        wstring sub = toLowerW(t[a]);
        if (sub == L"clear") { g_titleUntil = 0; return; }
        if (sub != L"title" && sub != L"subtitle" && sub != L"actionbar") {
            cmdUsage(L"/title <玩家> title|subtitle|actionbar|clear <文本>"); return;
        }
        g_titleText = joinFrom(t, a + 1);
        g_titleUntil = g_time + 4000;
        addMsg(L"已设置标题", A_DARK);
    }
    else if (cmd == L"save-all" || cmd == L"save") {
        cmdOk(saveWorld() ? L"保存中... 已保存" : L"保存失败(无存档)");
    }
    else if (cmd == L"spawnpoint") {                          // /spawnpoint [玩家] [xyz]
        if (t.size() >= a + 3) {
            float x, y, z;
            if (parseCoord(t[a], cmdOx(), x) && parseCoord(t[a + 1], cmdOy(), y) && parseCoord(t[a + 2], cmdOz(), z)) {
                g_spawnX = x; g_spawnY = y; g_spawnZ = z;
            }
        }
        else { g_spawnX = g_px; g_spawnY = g_py; g_spawnZ = g_pz; }
        cmdOk(wstring(L"将 你 的重生点设为 ") + to_wstring((int)g_spawnX) + L"," +
            to_wstring((int)g_spawnY) + L"," + to_wstring((int)g_spawnZ) + L"(当前*)");
    }
    else if (cmd == L"setworldspawn") {
        if (t.size() >= a + 3) {
            float x, y, z;
            if (parseCoord(t[a], cmdOx(), x) && parseCoord(t[a + 1], cmdOy(), y) && parseCoord(t[a + 2], cmdOz(), z)) {
                g_spawnX = x; g_spawnY = y; g_spawnZ = z;
            }
        }
        else { g_spawnX = g_px; g_spawnY = g_py; g_spawnZ = g_pz; }
        cmdOk(L"已设置世界出生点");
    }
    else if (cmd == L"locate") {                              // /locate <结构>
        if (t.size() <= a) { cmdUsage(L"/locate <结构>"); return; }
        wstring st = toLowerW(t[a]);
        if (st == L"tree" || st == L"树") {
            for (int r = 1; r < 200; r++)                       // 找最近的树
                for (int a2 = 0; a2 < 12; a2++) {
                    float ang = a2 * 0.5236f;
                    int x = (int)(g_px + cosf(ang) * r), y = (int)(g_py + sinf(ang) * r);
                    if (treeAt(x, y)) {
                        cmdOk(wstring(L"所找到的 树 的坐标为 (") + to_wstring(x) + L", ~, " + to_wstring(y) + L")");
                        return;
                    }
                }
            cmdErr(L"未能找到该结构");
        }
        else cmdErr(L"未能找到该结构(可用:tree)");
    }
    else if (cmd == L"testforblock") {                        // /testforblock <xyz> <方块>
        if (t.size() < a + 4) { cmdUsage(L"/testforblock <x> <y> <z> <方块>"); return; }
        long long x, y, z;
        if (swscanf(t[a].c_str(), L"%lld", &x) != 1 || swscanf(t[a + 1].c_str(), L"%lld", &y) != 1
            || swscanf(t[a + 2].c_str(), L"%lld", &z) != 1) {
            cmdErr(L"无效坐标"); return;
        }
        int b = findBlockByName(t[a + 3]);
        unsigned char cur = getBlock((int)x, (int)y, (int)z);
        if (b > 0 && cur == b) cmdOk(L"方块匹配校验成功");
        else cmdErr(wstring(L"方块不匹配:位置为 ") + def(cur).cn + L",而期望为 " + (b > 0 ? def(b).cn : L"?"));
    }
    else if (cmd == L"testfor") {
        cmdOk(L"发现 你");
    }
    else if (cmd == L"effect") {                             // /effect <玩家> <效果> [秒] [等级]|clear
        if (t.size() < a + 1) { cmdUsage(L"/effect <玩家> <效果> [秒] [ amplifier]"); return; }
        if (toLowerW(t[a]) == L"clear") {
            g_effects.clear();
            cmdOk(L"已清除 你 的所有效果");
            return;
        }
        static const wchar_t* FX[] = {
            L"speed", L"slowness", L"haste", L"jump_boost", L"regeneration",
            L"poison", L"night_vision", L"blindness", L"instant_health", L"instant_damage",
            L"saturation", L"weakness"
        };
        wstring fx = toLowerW(t[a]);
        bool found = false;
        for (auto f : FX) if (fx == f) found = true;
        if (!found) { cmdErr(L"未知的效应: " + fx); return; }
        int sec = t.size() > a + 1 ? max(1, min(999, (int)wcstol(t[a + 1].c_str(), 0, 10))) : 30;
        int amp = t.size() > a + 2 ? max(0, min(4, (int)wcstol(t[a + 2].c_str(), 0, 10))) : 0;
        if (fx == L"instant_health") { g_hp = min(20, g_hp + 2 * (amp + 1)); cmdOk(L"已给予立即治疗"); return; }
        if (fx == L"instant_damage") { g_hp = max(0, g_hp - 2 * (amp + 1)); cmdOk(L"已给予立即伤害"); return; }
        if (fx == L"saturation") { g_hunger = min(20, g_hunger + amp + 1); cmdOk(L"已给予饱和"); return; }
        g_effects[fx] = { g_time + (DWORD)(sec * 1000), amp };
        cmdOk(L"已给予效果 " + fx + L" (等级 " + to_wstring(amp + 1) + L", " + to_wstring(sec) + L" 秒)");
    }
    else if (cmd == L"particle") {                           // /particle <名> <x y z> [数量]
        if (t.size() < 5) { cmdUsage(L"/particle <名> <x> <y> <z> [数量]"); return; }
        float x, y, z;
        if (!parseCoord(t[2], cmdOx(), x) || !parseCoord(t[3], cmdOy(), y) || !parseCoord(t[4], cmdOz(), z)) {
            cmdErr(L"无效坐标"); return;
        }
        int n = t.size() > 5 ? min(80, (int)wcstol(t[5].c_str(), 0, 10)) : 20;
        WORD cols[4] = { A_YEL, A_CYAN, A_MAG, A_WHITE };
        for (int i = 0; i < n; i++)
            g_particles.push_back({ x + (rand() % 100 - 50) / 50.0f, y + (rand() % 100 - 50) / 50.0f,
                                    z + (rand() % 100 - 50) / 50.0f, g_time,
                                    L"*+#."[rand() % 4], cols[rand() % 4] });
        cmdOk(L"已生成粒子 " + t[1]);
    }
    else if (cmd == L"summon") {                             // /summon <实体> [xyz]
        if (t.size() < a + 1) { cmdUsage(L"/summon <实体> [x y z]"); return; }
        float x = g_px + cosf(g_yaw) * 6, y = g_py + sinf(g_yaw) * 6, z = g_pz;
        if (t.size() >= a + 3) {
            float tx, ty, tz;
            if (parseCoord(t[a], cmdOx(), tx) && parseCoord(t[a + 1], cmdOy(), ty) && parseCoord(t[a + 2], cmdOz(), tz))
            {
                x = tx; y = ty; z = tz;
            }
        }
        wstring ent = toLowerW(t[a]);
        if (ent.rfind(L"minecraft:", 0) == 0) ent = ent.substr(10);
        int kind = -1;
        for (int k = 0; k < N_MOBDEFS; k++)
            if (ent == toLowerW(MOBDEFS[k].en)
                || ent == toLowerW(MOBDEFS[k].name)) {
                kind = k; break;
            }
        if (ent == L"pigman") kind = MB_PIGMAN;
        if (ent == L"magma") kind = MB_MAGMA;
        if (kind >= 0) {
            if (kind == MB_LIGHTNING) {                 // 原版:/summon lightning_bolt
                float lx = x, ly = y, lz = y;           // (x,y 为水平,z 竖直)
                int bz = (int)z;
                while (bz > 0 && !isSolid(getBlock((int)lx, (int)ly, bz))) bz--;
                spawnLightning(lx, ly, (float)(bz + 1));
            }
            else if (t.size() >= a + 3) {                   // 显式坐标:按坐标落地
                for (int zz = WH - 3; zz > 0; zz--)
                    if (isSolid(getBlock((int)x, (int)y, zz))) { spawnMob(kind, x, y, zz + 1.0f); break; }
            }
            else summonMobVisible(kind);                    // 无坐标:挑视野内可见落点
            cmdOk(wstring(L"已召唤 ") + MOBDEFS[kind].name);
        }
        else {
            for (int i = 0; i < 24; i++)
                g_particles.push_back({ x + (rand() % 100 - 50) / 60.0f, y + (rand() % 100 - 50) / 60.0f,
                                        z + 1 + (rand() % 100 - 50) / 60.0f, g_time,
                                        L'o', A_YEL });
            cmdOk(L"已召唤 " + t[a] + L"(未知实体,以粒子表示)");
        }
    }
    else if (cmd == L"function") {                           // /function <函数名>
        if (t.size() < a + 1) { cmdUsage(L"/function <名称>"); return; }
        CreateDirectoryA("functions", NULL);
        char fn[128];
        snprintf(fn, sizeof fn, "functions/%s.mcfunction", toUtf8(t[a]).c_str());
        FILE* f = fopen(fn, "r");
        if (!f) { cmdErr(L"函数 '" + t[a] + L"' 不存在(functions/xxx.mcfunction)"); return; }
        char line[512];
        int n = 0;
        while (fgets(line, 512, f)) {
            string sl(line);
            while (!sl.empty() && (sl.back() == '\n' || sl.back() == '\r')) sl.pop_back();
            if (sl.empty() || sl[0] == '#') continue;           // 注释(原版语法)
            execCommand(fromUtf8(sl));
            n++;
        }
        fclose(f);
        cmdOk(L"已执行函数 " + t[a] + L" 中的 " + to_wstring(n) + L" 条指令");
    }
    else if (cmd == L"schedule") {                     // /schedule <函数> <延迟秒> [replace]
        if (t.size() < a + 2) { cmdUsage(L"/schedule <函数> <延迟秒> [replace]"); return; }
        DWORD sec = 0;
        swscanf(t[a + 1].c_str(), L"%u", &sec);
        if (sec == 0) { cmdErr(L"延迟秒数无效"); return; }
        if (t.size() > a + 2 && t[a + 2] == L"replace")
            for (int i = (int)g_sched.size() - 1; i >= 0; i--)
                if (g_sched[i].first == t[a]) g_sched.erase(g_sched.begin() + i);
        g_sched.push_back({ t[a], g_time + sec * 1000u });
        cmdOk(L"已排程:函数 " + t[a] + L" 将在 " + to_wstring(sec) + L" 秒后执行");
    }
    else if (cmd == L"reload") {                       // 原版 /reload(函数即时读盘,无缓存)
        cmdOk(L"已重新加载数据包(functions/ 目录即时读取)");
    }
    else if (cmd == L"execute") {
        // 26.3 新版语法:/execute as <目标> [at @s] run <指令> —— 逐实体,相对坐标取实体位置
        if (t.size() > a && t[a] == L"as") {
            SelResult sr;
            wstring atSel = L"@s";
            size_t ri = t.size();
            for (size_t i = a + 1; i < t.size(); i++) {
                if (t[i] == L"run") { ri = i; break; }
                if ((t[i] == L"at" || t[i] == L"positioned") && i + 1 < t.size()) {
                    if (t[i] == L"at") atSel = t[i + 1];
                    i++;
                }
            }
            if (ri >= t.size()) { cmdUsage(L"/execute as <目标> [at @s] run <指令>"); return; }
            wstring rest = joinFrom(t, ri + 1);
            sr = resolveSelector(t[a + 1]);
            int n = 0;
            for (int mi : sr.mobs) {                          // 实体:以其位置为原点+执行者
                g_cmdOx = g_mobs[mi].x; g_cmdOy = g_mobs[mi].y; g_cmdOz = g_mobs[mi].z;
                g_cmdHasOrigin = (atSel.rfind(L"@", 0) == 0);
                g_cmdExecMob = mi;
                addMsg(L"[" + wstring(MOBDEFS[g_mobs[mi].kind].name) + L"] 执行: " + rest, A_DARK);
                execCommand(rest);
                g_cmdExecMob = -1;
                n++;
            }
            g_cmdHasOrigin = false;
            if (sr.player) {
                g_cmdOx = g_px; g_cmdOy = g_py; g_cmdOz = g_pz;
                g_cmdHasOrigin = (atSel.rfind(L"@", 0) == 0);
                execCommand(rest);
                g_cmdHasOrigin = false;
                n++;
            }
            if (n == 0) { cmdErr(L"选择器没有匹配到实体"); return; }
            cmdOk(L"已对 " + to_wstring(n) + L" 个实体执行指令");
        }
        else {
            // 旧语法兼容:/execute <玩家> <xyz> <指令...>
            if (t.size() < 6) { cmdUsage(L"/execute as <目标> [at @s] run <指令>"); return; }
            wstring rest = joinFrom(t, 5);
            execCommand(rest);
        }
    }
    else if (cmd == L"scoreboard") {                         // /scoreboard objectives|players ...
        if (t.size() < 2) { cmdUsage(L"/scoreboard objectives|players ..."); return; }
        static map<wstring, int> sbObjectives;
        static map<pair<wstring, wstring>, int> sbScores;
        wstring sub = toLowerW(t[1]);
        if (sub == L"objectives") {
            if (t.size() >= 5 && toLowerW(t[2]) == L"add") {
                sbObjectives[t[3]] = 0;
                cmdOk(L"已创建新的记分项 " + t[3]);
            }
            else if (t.size() >= 4 && toLowerW(t[2]) == L"remove") {
                sbObjectives.erase(t[3]);
                cmdOk(L"已移除记分项 " + t[3]);
            }
            else {
                wstring o = L"记分项: ";
                for (auto& kv : sbObjectives) o += kv.first + L" ";
                cmdOk(sbObjectives.empty() ? L"没有记分项" : o);
            }
        }
        else if (sub == L"players") {
            if (t.size() >= 6 && toLowerW(t[2]) == L"set") {
                sbScores[{ t[3], t[4] }] = (int)wcstol(t[5].c_str(), 0, 10);
                if (!sbObjectives.count(t[4])) sbObjectives[t[4]] = 0;
                cmdOk(L"已将 " + t[3] + L" 的 " + t[4] + L" 分数设为 " + t[5]);
            }
            else if (t.size() >= 6 && toLowerW(t[2]) == L"add") {
                sbScores[{ t[3], t[4] }] += (int)wcstol(t[5].c_str(), 0, 10);
                if (!sbObjectives.count(t[4])) sbObjectives[t[4]] = 0;
                cmdOk(L"已将 " + t[3] + L" 的 " + t[4] + L" 分数增加 " + t[5]);
            }
            else if (t.size() >= 4 && toLowerW(t[2]) == L"list") {
                wstring o = t[3] + L": ";
                for (auto& kv : sbScores)
                    if (kv.first.first == t[3]) o += kv.first.second + L"=" + to_wstring(kv.second) + L" ";
                cmdOk(o);
            }
            else cmdUsage(L"/scoreboard players set|add|list ...");
        }
        else cmdUsage(L"/scoreboard objectives|players ...");
    }
    else if (cmd == L"trigger") {                            // /trigger <目标> <add|set> <值>
        if (t.size() < 4) { cmdUsage(L"/trigger <目标> <add|set> <值>"); return; }
        int v = (int)wcstol(t[3].c_str(), 0, 10);
        if (toLowerW(t[2]) == L"set") g_triggers[t[1]] = v;
        else g_triggers[t[1]] += v;
        cmdOk(L"触发器 " + t[1] + L" = " + to_wstring(g_triggers[t[1]]));
    }
    else if (cmd == L"testforblocks") {                      // /testforblocks <xyz1> <xyz2> <xyz3>
        if (t.size() < a + 9) { cmdUsage(L"/testforblocks <x1 y1 z1 x2 y2 z2 x y z>"); return; }
        long long v[9];
        for (int i = 0; i < 9; i++)
            if (swscanf(t[a + i].c_str(), L"%lld", &v[i]) != 1) { cmdErr(L"无效坐标"); return; }
        long long lo[3] = { min(v[0],v[3]), min(v[1],v[4]), min(v[2],v[5]) };
        long long hi[3] = { max(v[0],v[3]), max(v[1],v[4]), max(v[2],v[5]) };
        int mismatch = -1;
        for (long long z = lo[2]; z <= hi[2] && mismatch < 0; z++)
            for (long long y = lo[1]; y <= hi[1] && mismatch < 0; y++)
                for (long long x = lo[0]; x <= hi[0]; x++) {
                    unsigned char a1 = getBlock((int)x, (int)y, (int)z);
                    unsigned char a2 = getBlock((int)(x - lo[0] + v[6]), (int)(y - lo[1] + v[7]), (int)(z - lo[2] + v[8]));
                    if (a1 != a2) { mismatch = (int)a1; break; }
                }
        if (mismatch < 0) cmdOk(L"方块匹配校验成功");
        else cmdErr(wstring(L"方块不匹配:发现 ") + def((unsigned char)mismatch).cn);
    }
    else if (cmd == L"worldborder") {                        // /worldborder set|add|get [值]
        if (t.size() < 2) { cmdUsage(L"/worldborder set|add|get <值>"); return; }
        wstring sub = toLowerW(t[1]);
        if (sub == L"get") { cmdOk(L"世界边界当前为 " + to_wstring((int)g_borderR) + L" 方块宽"); return; }
        if (sub == L"set" && t.size() >= 3) {
            g_borderR = (float)wcstol(t[2].c_str(), 0, 10) / 2;
            g_borderX = g_px; g_borderY = g_py;
            cmdOk(L"已将世界边界设为 " + t[2] + L" 方块宽(以当前位置为中心)");
        }
        else if (sub == L"add" && t.size() >= 3) {
            g_borderR += (float)wcstol(t[2].c_str(), 0, 10) / 2;
            cmdOk(L"世界边界已扩大,当前为 " + to_wstring((int)(g_borderR * 2)) + L" 方块宽");
        }
        else cmdUsage(L"/worldborder set|add|get <值>");
    }
    else if (cmd == L"advancement") {                        // /advancement grant|revoke ...
        if (t.size() < 4) { cmdUsage(L"/advancement grant|revoke <玩家> everything"); return; }
        wstring act = toLowerW(t[1]);
        static set<wstring> advs;  // (#include <set> 已显式引入)
        if (act == L"grant") { advs.insert(joinFrom(t, 3)); cmdOk(L"已向 你 授予进度"); }
        else if (act == L"revoke") { advs.erase(joinFrom(t, 3)); cmdOk(L"已撤销 你 的进度"); }
        else cmdUsage(L"/advancement grant|revoke <玩家> <进度>");
    }
    else if (cmd == L"recipe") {
        cmdOk(L"已给予 你 所有配方(" + to_wstring(N_RECIPES) + L" 条)");
    }
    else if (cmd == L"reload") {
        cmdOk(L"正在重新加载...");
    }
    else if (cmd == L"save-all") {
        cmdOk(saveWorld() ? L"保存中... 已保存" : L"保存失败(无存档)");
    }
    else if (cmd == L"save" && t.size() > 1) { cmdUsage(L"/save-all /save-on /save-off"); }
    else if (cmd == L"save-on") { g_autosave = 1; cmdOk(L"已启用自动保存"); }
    else if (cmd == L"save-off") { g_autosave = 0; cmdOk(L"已停用自动保存"); }
    else if (cmd == L"playsound" || cmd == L"stopsound") {
        cmdOk(wstring(cmd == L"playsound" ? L"已播放" : L"已停止") + L"声音(控制台无声卡)");
    }
    else if (cmd == L"tellraw") {
        addMsg(L"你: " + joinFrom(t, 2), A_MAG);              // 简化 JSON
    }
    else if (cmd == L"op") { cmdOk(L"已将 " + t[1] + L" 设为服务器管理员"); }
    else if (cmd == L"deop") { cmdOk(L"已撤销 " + t[1] + L" 的管理员权限"); }
    else if (cmd == L"ban") { cmdOk(L"已封禁 " + t[1]); }
    else if (cmd == L"pardon") { cmdOk(L"已解封 " + t[1]); }
    else if (cmd == L"kick") { cmdErr(L"不能踢出自己"); }
    else if (cmd == L"whitelist") { cmdOk(L"白名单:已在多人游戏中启用"); }
    else if (cmd == L"publish") { cmdErr(L"无法在单机 ASCII 版发布对局域网开放"); }
    else if (cmd == L"debug") { cmdOk(L"已开始/停止调试跟踪"); }
    else if (cmd == L"entitydata" || cmd == L"replaceitem" || cmd == L"enchant") {
        cmdErr(L"没有找到实体/物品:此版本无实体系统");
    }
    else {
        // 已知但此版本未实现的指令给明确提示,未知的用 Java 风格错误
        static const wchar_t* known[] = {
            L"effect", L"enchant", L"entitydata", L"execute", L"function", L"particle",
            L"playsound", L"stopsound", L"recipe", L"reload", L"replaceitem", L"scoreboard",
            L"summon", L"tellraw", L"trigger", L"worldborder", L"op", L"deop", L"kick",
            L"ban", L"whitelist", L"publish", L"debug"
        };
        for (auto k : known)
            if (cmd == k) { addMsg(wstring(L"/") + k + L" 在此 ASCII 版中不可用", A_DARK); return; }
        cmdErr(L"未知的命令。尝试使用 /help 查看帮助");
    }
}
// =====================================================================
//  Part 4b：HUD（Java 排版 + /title 字幕 + 背包滚动）与按键分发
// =====================================================================
// 菜单状态（Part 5 的流程使用）
static int g_menuSel = 0;
static int g_optBack = ST_TITLE;
static vector<WorldEntry> g_worldList;
static wstring g_newName = L"新的世界";
static wstring g_newSeed = L"";
static int g_newCreative = 1;
static int g_createField = 0;
static int g_loadPhase = 0;
static int g_splashIdx = 0;
static DWORD g_bootT0 = 0;
static int g_worldSelIdx = 0;
static void menuOnKey(WORD vk, wchar_t ch);          // Part 5 定义
static void resetPanorama();
static void respawn();

// 背包搜索过滤:中文名或英文 ID 包含关键词(不区分大小写)
static vector<int> invFiltered() {
    vector<int> out;
    if (g_invSearch.empty()) {
        for (int i = 1; i < B_COUNT; i++) out.push_back(i);
        return out;
    }
    wstring key = toLowerW(g_invSearch);
    for (int i = 1; i < B_COUNT; i++) {
        wstring cn = def(i).cn;
        if (cn.find(g_invSearch) != wstring::npos) { out.push_back(i); continue; }
        wstring en = toLowerW(fromUtf8(string(def(i).en)));
        if (en.find(key) != wstring::npos) out.push_back(i);
    }
    return out;
}
static void drawGameHUD() {
    put(SW / 2, HORIZON, L'+', A_WHITE);
    put(SW / 2 - 2, HORIZON, L'-', A_WHITE);
    put(SW / 2 + 2, HORIZON, L'-', A_WHITE);
    put(SW / 2, HORIZON - 1, L'|', A_WHITE);
    put(SW / 2, HORIZON + 1, L'|', A_WHITE);
    for (int x = 0; x < SW; x++) put(x, VIEW_H, L'-', A_DARK);
    if (!g_creative) {
        for (int i = 0; i < 10; i++) {
            wchar_t c = L'\x2661'; WORD a = A_DRED;
            if (g_hp >= (i + 1) * 2) { c = L'\x2665'; a = A_RED; }
            else if (g_hp == i * 2 + 1) { c = L'\x2665'; a = A_DRED; }
            put(SW / 2 - 2 - (10 - i) * 2, VIEW_H + 1, c, a);
        }
        for (int i = 0; i < 10; i++) {
            wchar_t c = L'\x2662'; WORD a = A_DYEL;
            if (g_hunger >= (i + 1) * 2) { c = L'\x2666'; a = A_YEL; }
            else if (g_hunger == i * 2 + 1) { c = L'\x2666'; a = A_DYEL; }
            put(SW / 2 + 2 + i * 2, VIEW_H + 1, c, a);
        }
        if (g_air < 20) {
            int bub = (int)(g_air / 2);
            for (int i = 0; i < bub; i++) put(SW / 2 + 2 + i * 2, VIEW_H, L'o', A_CYAN);
        }
    }
    // 热键栏
    int bx = (SW - 9 * 8 - 1) / 2;
    for (int i = 0; i < 9; i++) {
        int x = bx + i * 8;
        WORD a = (i == g_sel) ? A_WHITE : A_DARK;
        int blk = g_hotbar[i];
        drawBox(x, VIEW_H + 3, 8, 4, a);
        if (blk == 0) {                                    // 生存初始空物品栏
            drawText(x + 1, VIEW_H + 4, L" 空", A_DARK);
            drawText(x + 1, VIEW_H + 5, L" ·", A_DARK);
        }
        else {
            wstring icon = wstring(L" ") + wstring(1, def(blk).cn[0]);
            drawText(x + 1, VIEW_H + 4, icon, i == g_sel ? A_YEL : def(blk).color);
            wstring cs = g_creative ? L" ∞" : (L" " + to_wstring(g_inv[blk]));
            drawText(x + 1, VIEW_H + 5, cs, g_inv[blk] > 0 || g_creative ? A_GRAY : A_DRED);
        }
        if (i == g_sel) put(x + 3, VIEW_H + 2, L'v', A_WHITE);
    }
    for (size_t i = 0; i < g_log.size(); i++)
        drawText(2, VIEW_H + 7 + (int)i, L"· " + g_log[i].first, g_log[i].second);
    if (g_cmdOpen) {
        drawText(2, SH - 1, L"> " + g_cmd, A_WHITE);
        put(4 + textWidth(g_cmd), SH - 1, L'_', A_WHITE);
    }
    else {
        drawText(2, SH - 1, L"E背包 K合成 F挖 R放 G飞 T指令 1-9栏位 H帮助 ESC菜单", A_DARK);
    }
    // /title 字幕（居中大字，4 秒）
    if (g_time < g_titleUntil && !g_titleText.empty()) {
        centerText(6, g_titleText, A_YEL);
        centerText(7, wstring(textWidth(g_titleText) / 2, L'='), A_DYEL);
    }
    // F3 调试屏：1.12.2 官方左列逐行排版(顺序/字段与原版一致)
    if (g_f3) {
        bool reduced = g_gamerules[L"reducedDebugInfo"] == L"true";
        // Facing 原版格式:"Facing: south (Towards positive Z) (180.0 / 0.0)"
        const wchar_t* dirC[] = { L"东", L"南", L"西", L"北" };
        const wchar_t* dirT[] = { L"朝向正X", L"朝向正Y", L"朝向负X", L"朝向负Y" };
        float yawD = g_yaw * 180.0f / 3.14159f;
        int d = ((int)(yawD + 360.0f + 45.0f) / 90) % 4;
        // Biome(以地区噪声近似)
        const wchar_t* BIOMES[] = { L"平原", L"森林", L"沙丘", L"针叶林",
                                    L"丛林", L"沼泽", L"高原", L"蘑菇岛" };
        int biome = min(7, biomeNoise((int)g_px, (int)g_py));
        int skyL = dayPhase() == 2 ? 4 : 15;          // 夜间环境月光 4(原版)
        wostringstream L1, L2, L3, L4, L5, L6, L7, L8, L9;
        L1 << L"Minecraft 26.3 (" << (g_gfx == GFX_HD ? L"高清" : L"ASCII")
            << L" 复刻) (" << g_fps << L" fps)";
        drawText(2, 1, L1.str(), A_WHITE);
        L2 << L"内部服务器 (" << g_chunks.size() << L" 区块, " << g_mobs.size() << L" 实体)";
        drawText(2, 2, L2.str(), A_GRAY);
        L3 << L"E: " << g_mobs.size() << L"/" << g_mobs.size() + 1;
        drawText(2, 3, L3.str(), A_GRAY);
        if (!reduced) {
            L4 << L"XYZ: " << (int)(g_px * 10) / 10.0 << L" / " << (int)(g_py * 10) / 10.0
                << L" / " << (int)(g_pz * 10) / 10.0;
            drawText(2, 4, L4.str(), A_GRAY);
            L4.str(L""); L4 << L"Block: " << (int)floorf(g_px) << L" " << (int)floorf(g_py)
                << L" " << (int)floorf(g_pz);
            drawText(2, 5, L4.str(), A_GRAY);
            L5 << L"Chunk: " << ((int)floorf(g_px) & 15) << L" " << ((int)floorf(g_py) & 15)
                << L" " << (int)floorf(g_pz) << L" 在 " << ((int)g_px >> 4) << L" "
                << ((int)g_py >> 4) << L" " << (int)floorf(g_pz) / 16;
            drawText(2, 6, L5.str(), A_GRAY);
            L6 << L"Facing: " << dirC[d] << L" (" << dirT[d] << L") ("
                << (int)yawD << L" / " << (int)(g_pitch * 180 / 3.14159f) << L")";
            drawText(2, 7, L6.str(), A_GRAY);
            L7 << L"Biome: " << BIOMES[biome] << L"  光照: " << skyL
                << L" (" << skyL << L" 天空, 0 方块)";
            drawText(2, 8, L7.str(), A_GRAY);
            static const wchar_t* DIFF[] = { L"和平", L"简单", L"普通", L"困难" };
            L8 << L"Local Difficulty: " << DIFF[g_difficulty] << L" (第 " << g_dayCount << L" 天)";
            drawText(2, 9, L8.str(), A_GRAY);
            if (g_look[0] >= 0) {
                L9 << L"Looking at block: (" << g_look[0] << L" " << g_look[1]
                    << L" " << g_look[2] << L") "
                    << def(getBlock(g_look[0], g_look[1], g_look[2])).cn;
                if (g_target[0] < 0) L9 << L" (超出触及距离)";
            }
            else L9 << L"Looking at block: 无";
            drawText(2, 10, L9.str(), A_GRAY);
        }
        else drawText(2, 4, L"(已按规则 reducedDebugInfo 隐藏)", A_DARK);
    }
    // —— 背包（滚动窗口浏览 ~206 种方块）——
    if (g_panel == P_INV) {
        for (int j = 1; j < 25; j++) for (int i = 6; i < 74; i++) put(i, j, L' ', A_GRAY);
        drawBox(5, 0, 70, 26, A_YEL);
        vector<int> fl = invFiltered();
        wostringstream tt;
        tt << L"* 背包(" << N_BLOCKS << L" 种方块) 直接输入文字搜索 *";
        drawText(8, 2, tt.str(), A_WHITE);
        drawText(8, 3, L"搜索:[" + g_invSearch + L"_] " + to_wstring((int)fl.size()) + L" 项"
            + (g_creative ? L"  (创造:选中后1-9绑定,放置不消耗)" : L""),
            g_invSearch.empty() ? A_DARK : A_CYAN);
        int curIdx = 0;
        for (size_t i = 0; i < fl.size(); i++) if (fl[i] == g_invCur) { curIdx = (int)i; break; }
        if (!fl.empty() && g_invCur <= 0) { g_invCur = fl[0]; curIdx = 0; }
        if (curIdx < g_invScroll) g_invScroll = curIdx;
        if (curIdx >= g_invScroll + 18) g_invScroll = curIdx - 17;
        for (int row = 0; row < 18 && g_invScroll + row < (int)fl.size(); row++) {
            int id = fl[g_invScroll + row];
            wstring line = wstring(id == g_invCur ? L"> " : L"  ") + def(id).cn
                + L" x" + to_wstring(g_inv[id]);
            drawText(8, 5 + row, line, id == g_invCur ? A_YEL : A_GRAY);
        }
        drawText(46, 5, L"热键栏当前:", A_DARK);
        for (int i = 0; i < 9; i++)
            drawText(46, 7 + i, to_wstring(i + 1) + L". "
                + (g_hotbar[i] ? wstring(def(g_hotbar[i]).cn) : wstring(L"(空)")), A_GRAY);
        drawText(8, 24, L"[输入]搜索 [退格]删 [↑↓/W/S]选 [1-9]绑定 [E]关闭", A_DARK);
    }
    // —— 合成 ——
    if (g_panel == P_CRAFT) {
        for (int j = 1; j < 25; j++) for (int i = 10; i < 106; i++) put(i, j, L' ', A_GRAY);
        drawBox(9, 0, 98, 26, A_YEL);
        drawText(12, 2, L"* 合成(光标选配方,空格/回车合成) *", A_WHITE);
        for (int i = 0; i < N_RECIPES; i++) {
            const Recipe& r = RECIPES[i];
            wstring mats;
            for (size_t m = 0; m < r.in.size(); m++) {
                if (m) mats += L"+";
                mats += wstring(def(r.in[m].first).cn) + L"x" + to_wstring(r.in[m].second);
            }
            bool ok = true;
            for (auto& need : r.in) if (g_inv[need.first] < need.second) ok = false;
            wstring line = wstring(i == g_craftCur ? L"> " : L"  ") + def(r.outB).cn
                + L" x" + to_wstring(r.outN) + L"  <-  " + mats
                + (ok ? L"  [可合成]" : L"  [缺材料]");
            drawText(12, 4 + i, line, i == g_craftCur ? (ok ? A_GREEN : A_YEL) : (ok ? A_GRAY : A_DARK));
        }
        drawText(12, 24, L"[W/S]选配方 [空格]合成 [K]关闭", A_DARK);
    }
    // —— 帮助 ——
    if (g_panel == P_HELP) {
        for (int j = 1; j < 27; j++) for (int i = 21; i < 97; i++) put(i, j, L' ', A_GRAY);
        drawBox(20, 0, 78, 28, A_YEL);
        drawText(24, 2, L"* 我的世界 26.3 · ASCII 3D *", A_WHITE);
        const wchar_t* help[] = {
            L"鼠标:移动转视角 左键按住挖 右键放 滚轮切栏",
            L"WASD移动  Ctrl疾跑  Shift潜行/飞行下降  空格跳",
            L"E背包 Q丢弃 1~9热键栏 T或/指令 F3(V)调试 F1隐藏HUD",
            L"生存模式按硬度进度挖(石头徒手3.5s,木头2.2s)",
            L"ESC暂停菜单(保存退出)  生存有生命/饥饿/氧气",
            L"",
            L"指令(26.3 语法): /help 翻页查看",
            L"/give @p stone 64 /tp ~ ~10 ~ /time set night",
            L"/fill x1 y1 z1 x2 y2 z2 wool /weather thunder",
            L"/gamerule doDaylightCycle false 等 22 条规则",
            L"",
            L"水/岩浆(原版流体):不可破坏·水扩7格岩浆3格",
            L"放方块堵流路;水+岩浆=黑曜石/圆石;挖掘湖岸会引水",
            L"/give @p water|lava 取流体 右键放置=水桶",
            L"怪物:夜晚僵尸/骷髅/苦力怕;左键打(优先于挖)",
            L"维度:4x5黑曜石门框=下界;12框架环=末地门",
            L"生存:背包为空(原版),挖掘/合成/give 获得",
        };
        for (int i = 0; i < 13; i++) drawText(24, 5 + i, help[i], A_GRAY);
        drawText(24, 25, L"[H] 关闭", A_DARK);
    }
}

// ------------------------- 按键分发 ----------------------------------
static void onKey(WORD vk, wchar_t ch) {
    if (g_cmdOpen) {
        if (vk == VK_ESCAPE) { g_cmdOpen = false; g_cmd.clear(); return; }
        if (vk == VK_RETURN) {
            wstring line = g_cmd;
            g_cmdOpen = false; g_cmd.clear();
            if (!line.empty()) execCommand(line);
            return;
        }
        if (vk == VK_BACK) { if (!g_cmd.empty()) g_cmd.pop_back(); return; }
        if (ch >= 0x20 && ch != 0x7F) g_cmd += ch;
        return;
    }
    switch (g_state) {
    case ST_GAME: {
        if (g_panel == P_INV) {
            if (vk == 'E' || vk == 'e' || vk == VK_ESCAPE) {   // E/ESC 永远关闭(原版)
                g_panel = P_NONE; g_invSearch.clear(); return;
            }
            if (vk == VK_BACK) { if (!g_invSearch.empty()) g_invSearch.pop_back(); return; }
            // 可打印字符进搜索框(中英文均可过滤);数字仍作绑定(空搜索时)
            if (ch >= 0x20 && ch != 0x7F && !(vk >= '1' && vk <= '9' && g_invSearch.empty())) {
                if (g_invSearch.size() < 12) g_invSearch += ch;
                g_invCur = 0;
                return;
            }
            // 导航:方向键;搜索为空时 W/S 也可
            bool nav = (vk == VK_UP || vk == VK_DOWN || (g_invSearch.empty() && (vk == 'W' || vk == 'S')));
            if (nav) {
                vector<int> fl = invFiltered();
                if (fl.empty()) return;
                int idx = 0;
                for (size_t i = 0; i < fl.size(); i++) if (fl[i] == g_invCur) { idx = (int)i; break; }
                idx = (vk == VK_UP || vk == 'W')
                    ? (idx - 1 + (int)fl.size()) % (int)fl.size()
                    : (idx + 1) % (int)fl.size();
                g_invCur = fl[idx];
                return;
            }
            if (vk >= '1' && vk <= '9' && g_invCur > 0) {
                g_hotbar[vk - '1'] = g_invCur;
                addMsg(wstring(def(g_invCur).cn) + L" 绑定到栏位 " + to_wstring(vk - '0'), A_CYAN);
                return;
            }
            return;
        }
        if (g_panel == P_CRAFT) {
            if (vk == 'W' || vk == VK_UP) { g_craftCur = (g_craftCur + N_RECIPES - 1) % N_RECIPES; return; }
            if (vk == 'S' || vk == VK_DOWN) { g_craftCur = (g_craftCur + 1) % N_RECIPES; return; }
            if (vk == VK_RETURN || vk == ' ') {
                const Recipe& r = RECIPES[g_craftCur];
                for (auto& need : r.in)
                    if (g_inv[need.first] < need.second) { addMsg(L"材料不足", A_RED); return; }
                for (auto& need : r.in) g_inv[need.first] -= need.second;
                g_inv[r.outB] += r.outN;
                addMsg(wstring(L"合成了 ") + def(r.outB).cn + L"x" + to_wstring(r.outN), A_GREEN);
                return;
            }
            if (vk == 'K' || vk == 'k' || vk == VK_ESCAPE) { g_panel = P_NONE; return; }
            return;
        }
        if (g_panel == P_HELP) { g_panel = P_NONE; return; }
        switch (vk) {
        case VK_ESCAPE: g_state = ST_PAUSE; g_menuSel = 0; break;
        case 'T': case 't': case '/': g_cmdOpen = true; g_cmd = (vk == '/') ? L"/" : L""; break;
        case 'E': case 'e': g_panel = P_INV; g_invSearch.clear(); break;
        case 'K': case 'k': g_panel = P_CRAFT; break;
        case 'H': case 'h': g_panel = P_HELP; break;
        case 'F': break;                            // 按住挖掘(updatePlayer 处理)
        case 'Q': {                                  // 原版 Q:丢弃一个手持方块
            if (!g_creative && g_hotbar[g_sel] != 0 && g_inv[g_hotbar[g_sel]] > 0) {
                g_inv[g_hotbar[g_sel]]--;
                addMsg(wstring(L"丢弃了 1 个 ") + def(g_hotbar[g_sel]).cn, A_GRAY);
            }
            else if (g_creative) addMsg(L"创造模式:丢弃无意义", A_DARK);
            break;
        }
        case 'R': placeBlock(); break;               // 键盘放置(右键为主)
        case 'G': case 'g': g_fly = !g_fly; g_vz = 0; g_peakZ = g_pz;
            addMsg(g_fly ? L"飞行:开" : L"飞行:关", A_CYAN); break;
        case VK_F3: case 'V': case 'v': g_f3 = !g_f3; break;
        case VK_F1: g_hideHUD = !g_hideHUD; break;   // 原版 F1:隐藏 HUD
        case '1': case '2': case '3': case '4': case '5':
        case '6': case '7': case '8': case '9': g_sel = vk - '1'; break;
        }
        break;
    }
    default: menuOnKey(vk, ch); break;     // 其余状态在 Part 5 处理
    }
}
// =====================================================================
//  Part 5：Java 版菜单流程 + 主循环
// =====================================================================
static const wchar_t* SPLASHES[] = {
    L"100% 纯字符!", L"206 种方块!", L"也包含圆石!", L"用眼睛玩!",
    L"无限世界!", L"小心摔落!", L"树叶掉苹果!", L"DDA 光线投射!",
    L"/fill 建房子!", L"22 条 gamerule!",
    // 原版 1.12.2 splash 公开文本(节选)
    L"也想玩 Terraria!", L"完全原创!", L"绝对没有玩梗!", L"更多深度!",
    L"模拟真实世界!", L"用 ASCII 写的!", L"麻麻哒!", L"不要再挖了!",
    L"坚持就是胜利!", L"系统要求:终端!",
};
static const int N_SPLASH = sizeof(SPLASHES) / sizeof(SPLASHES[0]);
static const wchar_t* LOGO[] = {
L"███╗   ███╗██╗███╗   ██╗ ██████╗ ███████╗ █████╗ ██╗     ███████╗",
L"████╗ ████║██║████╗  ██║██╔═══██╗██╔════╝██╔══██╗██║     ██╔════╝",
L"██╔████╔██║██║██╔██╗ ██║██║   ██║███████╗███████║██║     █████╗  ",
L"██║╚██╔╝██║██║██║╚████╔╝██║   ██║╚════██║██╔══██║██║     ██╔══╝  ",
L"██║ ╚═╝ ██║██║██║ ╚██╔╝ ╚██████╔╝███████║██║  ██║███████╗███████╗",
L"╚═╝     ╚═╝╚═╝╚═╝  ╚═╝  ╚═════╝ ╚══════╝╚═╝  ╚═╝╚══════╝╚══════╝",
};

// ------------------------- 菜单组件 ----------------------------------
static void drawButton(int y, const wstring& label, int selected) {
    int w = 44, x = (SW - w) / 2;
    WORD a = selected ? A_WHITE : A_GRAY;
    for (int i = 0; i < w; i++) { put(x + i, y, L'=', a); put(x + i, y + 2, L'=', a); }
    for (int j = 0; j < 3; j++) { put(x, y + j, L'=', a); put(x + w - 1, y + j, L'=', a); }
    wstring s = (selected ? L"> " : L"  ") + label + (selected ? L" <" : L"  ");
    drawText(x + (w - textWidth(s)) / 2, y + 1, s, selected ? A_YEL : A_GRAY);
}
static void drawDirtBG() {
    for (int y = 0; y < SH; y++)
        for (int x = 0; x < SW; x++) {
            unsigned h = hashW(x, y, 4242);
            put(x, y, h % 4 == 0 ? L':' : (h % 3 ? L'.' : L','), A_DYEL);
        }
}
static void drawDim(WORD attr) {
    for (int y = 0; y < VIEW_H; y++)
        for (int x = 0; x < SW; x++)
            if (g_canvas[y][x].ch != L' ') g_canvas[y][x].attr = attr;
}
static void findSpawn() {
    for (int r = 0; r < 40; r++)
        for (int a = 0; a < max(1, r * 6); a++) {
            float ang = a * 6.28318f / max(1, r * 6);
            int x = (int)(8 + cosf(ang) * r * 1.5f);
            int y = (int)(8 + sinf(ang) * r * 1.5f);
            int h = terrainHeight(x, y);
            if (getBlock(x, y, h) != B_GRASS) continue;
            bool clear = true;
            for (int dz = 1; dz <= 2; dz++)
                if (isSolid(getBlock(x, y, h + dz))) clear = false;
            if (!clear) continue;
            g_px = x + 0.5f; g_py = y + 0.5f; g_pz = h + 1;
            g_spawnX = g_px; g_spawnY = g_py; g_spawnZ = g_pz;
            return;
        }
    g_px = 8.5f; g_py = 8.5f; g_pz = terrainHeight(8, 8) + 1;
    g_spawnX = g_px; g_spawnY = g_py; g_spawnZ = g_pz;
}
static void respawn() {
    if (g_dim != 0) {                              // 原版:死亡在主世界重生
        g_dim = 0;
        g_cc = nullptr; g_ccCX = 0x7fffffff;
        g_flowLevel.clear(); g_flowValid = false; g_waterDirty = true;
    }
    g_px = g_spawnX; g_py = g_spawnY; g_pz = g_spawnZ;
    g_hp = 20; g_hunger = 20; g_air = 20; g_vz = 0; g_peakZ = g_pz;
    if (g_gamerules[L"keepInventory"] != L"true") {          // keepInventory 规则
        memset(g_inv, 0, sizeof(g_inv));
        addMsg(L"已清空背包(keepInventory=false)", A_DARK);
    }
}

// ------------------------- 各画面 ------------------------------------
static void drawBoot() {
    DWORD el = g_time - g_bootT0;
    centerText(19, L"ASCII STUDIOS", el < 600 ? A_DARK : A_YEL);
    if (el > 400) {
        int n = (int)((el - 400) / 120);
        if (n > 20) n = 20;
        wstring bar;
        for (int i = 0; i < 20; i++) bar += (i < n ? L'#' : L'.');
        centerText(22, L"[" + bar + L"]", A_GRAY);
    }
}
static void drawTitle() {
    renderView();
    drawDim(A_DARK);
    int lw = 73, lx = (SW - lw) / 2;
    for (int i = 0; i < 6; i++) drawText(lx, 2 + i, LOGO[i], i == 2 ? A_WHITE : A_GRAY);
    if ((g_time / 400) % 2)
        drawText(lx + lw - textWidth(SPLASHES[g_splashIdx]) / 2 - 6, 8, SPLASHES[g_splashIdx], A_YEL);
    centerText(10, L"—— 26.3 ASCII EDITION ——", A_DARK);
    drawButton(20, L"单人游戏", g_menuSel == 0);
    drawButton(24, L"多人游戏 (暂不可用)", g_menuSel == 1);
    drawButton(28, L"选项与规则...", g_menuSel == 2);
    drawText(4, SH - 2, g_gfx == GFX_HD ? L"Minecraft 26.3 (高清复刻)"
        : L"Minecraft 26.3 (ASCII 复刻)", A_DARK);   // 原版:左下版本号
    drawText(SW - 24, SH - 2, L"非官方·致敬 Mojang", A_DARK);         // 右下版权位
}
static void drawWorldSel() {
    drawDirtBG();
    centerText(2, L"—— 选择世界 ——", A_WHITE);
    int shown = min((int)g_worldList.size(), 6);
    if (shown == 0) centerText(12, L"还没有存档,创建一个新的世界吧!", A_GRAY);
    for (int i = 0; i < shown; i++) {
        auto& w = g_worldList[i];
        wstring line = (i == g_worldSelIdx ? L"> " : L"  ") + w.name
            + L"   " + (w.creative ? L"[创造]" : L"[生存]")
            + L"  种子:" + to_wstring(w.seed);
        drawText(18, 5 + i, line, i == g_worldSelIdx ? A_YEL : A_GRAY);
    }
    if (g_worldList.size() > 6)
        drawText(18, 11, L"... 共" + to_wstring(g_worldList.size()) + L"个存档", A_DARK);
    drawButton(30, L"进入选中的世界", g_menuSel == 0);
    drawButton(33, L"创建新的世界", g_menuSel == 1);
    drawButton(36, L"删除选中的世界", g_menuSel == 2);
    drawButton(38, L"返回", g_menuSel == 3);
}
static void drawCreate() {
    drawDirtBG();
    centerText(2, L"—— 创建新的世界 ——", A_WHITE);
    drawText(22, 6, L"世界名称:", A_GRAY);
    drawText(34, 6, L"[" + g_newName + L"_]", g_createField == 0 ? A_YEL : A_GRAY);
    drawText(22, 9, L"世界种子:", A_GRAY);
    drawText(34, 9, L"[" + (g_newSeed.empty() ? wstring(L"(随机)") : g_newSeed) + L"]",
        g_createField == 1 ? A_YEL : A_GRAY);
    drawText(22, 12, L"游戏模式:", A_GRAY);
    drawText(34, 12, g_newCreative ? L"< 创造 >  放置不消耗"
        : L"< 生存 >  生命/饥饿/摔落", g_createField == 2 ? A_YEL : A_GRAY);
    drawButton(22, L"创建世界!", g_createField == 3);
    drawButton(26, L"规则设置...", g_createField == 4);
    drawButton(30, L"取消", g_createField == 5);
    drawText(22, 34, L"上下键切换项  Enter确认  直接打字编辑名称与种子", A_DARK);
}
static void drawOptions() {
    drawDirtBG();
    centerText(2, L"—— 规则与选项 ——", A_WHITE);
    static const wchar_t* onoff[] = { L"关", L"开" };
    const wchar_t* names[4] = { L"昼夜循环", L"坠落伤害", L"水下伤害", L"快速饥饿" };
    const int* vals[4] = { &g_rules.dayCycle, &g_rules.fallDamage, &g_rules.drownDamage, &g_rules.fastHunger };
    for (int i = 0; i < 4; i++)
        drawText(30, 6 + i, wstring(g_menuSel == i ? L"> " : L"  ") + names[i]
            + L":  < " + onoff[vals[i][0] ? 1 : 0] + L" >", g_menuSel == i ? A_YEL : A_GRAY);
    static const wchar_t* rds[] = { L"24(流畅)", L"32(均衡)", L"40(远)" };
    drawText(30, 11, wstring(g_menuSel == 4 ? L"> " : L"  ") + L"渲染距离: < "
        + rds[g_rules.renderDist == 24 ? 0 : (g_rules.renderDist == 32 ? 1 : 2)] + L" >",
        g_menuSel == 4 ? A_YEL : A_GRAY);
    static const wchar_t* fogs[] = { L"淡", L"中", L"浓" };
    drawText(30, 13, wstring(g_menuSel == 5 ? L"> " : L"  ") + L"雾浓度:   < " + fogs[g_rules.fog] + L" >",
        g_menuSel == 5 ? A_YEL : A_GRAY);
    static const wchar_t* spd[] = { L"慢", L"正常", L"快" };
    drawText(30, 15, wstring(g_menuSel == 6 ? L"> " : L"  ") + L"昼夜速度: < " + spd[g_rules.daySpeed] + L" >",
        g_menuSel == 6 ? A_YEL : A_GRAY);
    drawButton(20, L"完成", g_menuSel == 7);
    drawText(26, 34, L"W/S选项目  Enter或A/D调整  ESC返回  游戏内可用 /gamerule", A_DARK);
}
static void drawLoading() {
    drawDirtBG();
    centerText(14, wstring(L"正在加载世界: ") + g_worldName, A_WHITE);
    int n = g_loadPhase * 20 / 9;
    wstring bar;
    for (int i = 0; i < 20; i++) bar += (i < n ? L'#' : L'.');
    centerText(17, L"[" + bar + L"]", A_YEL);
    centerText(20, L"正在构建地形...", A_GRAY);
    centerText(21, L"正在套用存档修改...", A_GRAY);
}
static void drawPause() {
    drawDim(A_DARK);
    centerText(8, L"—— 游 戏 菜 单 ——", A_WHITE);
    drawButton(14, L"回到游戏", g_menuSel == 0);
    drawButton(18, L"选项与规则...", g_menuSel == 1);
    drawButton(22, L"保存并退出到标题界面", g_menuSel == 2);
}
static void drawDeath() {
    drawDim(A_DRED);
    centerText(10, L"你 死 了!", A_RED);
    centerText(11, L"得分: " + to_wstring(g_xp * 10), A_WHITE);   // 原版死亡屏计分行
    drawButton(20, L"重生", g_menuSel == 0);
    drawButton(24, L"保存并退出到标题界面", g_menuSel == 1);
}

// ------------------------- 菜单按键 ----------------------------------
static void menuOnKey(WORD vk, wchar_t ch) {
    switch (g_state) {
    case ST_BOOT:
        if (vk) g_state = ST_TITLE;
        break;
    case ST_TITLE:
        if (vk == 'W' || vk == VK_UP)   g_menuSel = (g_menuSel + 2) % 3;
        if (vk == 'S' || vk == VK_DOWN) g_menuSel = (g_menuSel + 1) % 3;
        if (vk == VK_RETURN || vk == VK_SPACE) {
            if (g_menuSel == 0) { g_worldList = listWorlds(); g_worldSelIdx = 0; g_menuSel = 0; g_state = ST_WORLDSEL; }
            if (g_menuSel == 2) { g_optBack = ST_TITLE; g_state = ST_OPTIONS; g_menuSel = 0; }
        }
        if (vk == VK_ESCAPE) g_running = false;
        break;
    case ST_WORLDSEL: {
        int shown = min((int)g_worldList.size(), 6);
        if (vk == 'W' || vk == VK_UP) {
            if (g_menuSel > 0) g_menuSel--;
            else if (shown > 0) g_worldSelIdx = (g_worldSelIdx + shown - 1) % shown;
        }
        if (vk == 'S' || vk == VK_DOWN) {
            if (g_menuSel < 3) g_menuSel++;
            else if (shown > 0) g_worldSelIdx = (g_worldSelIdx + 1) % shown;
        }
        if (vk == VK_ESCAPE) g_state = ST_TITLE;
        if (vk == VK_RETURN || vk == VK_SPACE) {
            if (g_menuSel == 0 && !g_worldList.empty()) {
                if (loadWorldMeta(g_worldList[g_worldSelIdx].path)) {
                    g_state = ST_LOADING; g_loadPhase = 0;
                }
                else addMsg(L"存档读取失败", A_RED);
            }
            else if (g_menuSel == 1) {
                g_state = ST_CREATE; g_createField = 0;
            }
            else if (g_menuSel == 2 && !g_worldList.empty()) {
                _wremove(g_worldList[g_worldSelIdx].path.c_str());
                g_worldList = listWorlds();
                g_worldSelIdx = 0;
            }
            else if (g_menuSel == 3) g_state = ST_TITLE;
        }
        break;
    }
    case ST_CREATE: {
        if (g_createField <= 1) {
            if (vk == VK_BACK) {
                if (g_createField == 0 && !g_newName.empty()) g_newName.pop_back();
                if (g_createField == 1 && !g_newSeed.empty()) g_newSeed.pop_back();
                return;
            }
            if (vk == VK_UP) { g_createField = (g_createField + 5) % 6; return; }
            if (vk == VK_DOWN) { g_createField = (g_createField + 1) % 6; return; }
            if (vk == VK_RETURN) { g_createField = 2; return; }
            if (ch >= 0x20 && ch != 0x7F) {
                if (g_createField == 0 && g_newName.size() < 16) g_newName += ch;
                if (g_createField == 1 && g_newSeed.size() < 12) g_newSeed += ch;
            }
            return;
        }
        if (vk == 'W' || vk == VK_UP)   g_createField = (g_createField + 5) % 6;
        if (vk == 'S' || vk == VK_DOWN) g_createField = (g_createField + 1) % 6;
        if (vk == VK_RETURN || vk == VK_SPACE) {
            if (g_createField == 2) g_newCreative = 1 - g_newCreative;
            if (g_createField == 3) {
                unsigned seed;
                if (g_newSeed.empty()) seed = (unsigned)time(0) % 1000000 + 1;
                else {
                    long long v = 0;
                    if (swscanf(g_newSeed.c_str(), L"%lld", &v) == 1) seed = (unsigned)v;
                    else { seed = 0; for (wchar_t c : g_newSeed) seed = seed * 131 + c; }
                }
                g_worldName = g_newName;
                g_creative = g_newCreative != 0;
                g_seed = seed;
                g_clock = 8 * 60;
                g_hp = 20; g_hunger = 20; g_air = 20; g_xp = 0;
                g_difficulty = 1; g_weather = 0;
                memset(g_inv, 0, sizeof(g_inv));
                static const int defHot[9] = { B_GRASS, B_STONE, B_OAK_LOG, B_OAK_PLANK, B_GLASS,
                                              B_COBBLE, B_SBRICK, B_BENCH, B_GLOWSTONE };
                if (g_creative) memcpy(g_hotbar, defHot, sizeof(g_hotbar));
                else memset(g_hotbar, 0, sizeof(g_hotbar));   // 生存:空物品栏(原版)
                g_edits.clear();
                g_dim = 0;
                memset(g_dimPos, 0, sizeof(g_dimPos));
                g_mobs.clear(); g_arrows.clear();
                g_flowLevel.clear(); g_flowValid = false; g_waterDirty = true;
                g_gamerules.clear();
                g_saveFile = freeSavePath();
                g_state = ST_LOADING; g_loadPhase = 0;
            }
            if (g_createField == 4) { g_optBack = ST_CREATE; g_state = ST_OPTIONS; g_menuSel = 0; }
            if (g_createField == 5) g_state = ST_WORLDSEL;
        }
        if (vk == VK_ESCAPE) g_state = ST_WORLDSEL;
        break;
    }
    case ST_OPTIONS: {
        if (vk == 'W' || vk == VK_UP)   g_menuSel = (g_menuSel + 7) % 8;
        if (vk == 'S' || vk == VK_DOWN) g_menuSel = (g_menuSel + 1) % 8;
        if (vk == 'A' || vk == 'D' || vk == VK_LEFT || vk == VK_RIGHT || vk == VK_RETURN || vk == VK_SPACE) {
            int d = (vk == 'A' || vk == VK_LEFT) ? -1 : 1;
            switch (g_menuSel) {
            case 0: g_rules.dayCycle = 1 - g_rules.dayCycle; break;
            case 1: g_rules.fallDamage = 1 - g_rules.fallDamage; break;
            case 2: g_rules.drownDamage = 1 - g_rules.drownDamage; break;
            case 3: g_rules.fastHunger = 1 - g_rules.fastHunger; break;
            case 4: {
                static const int rd[3] = { 24, 32, 40 };
                int i = g_rules.renderDist == 24 ? 0 : (g_rules.renderDist == 32 ? 1 : 2);
                g_rules.renderDist = rd[(i + d + 3) % 3];
            } break;
            case 5: g_rules.fog = (g_rules.fog + d + 3) % 3; break;
            case 6: g_rules.daySpeed = (g_rules.daySpeed + d + 3) % 3; break;
            case 7: g_state = (GState)g_optBack; break;
            }
        }
        if (vk == VK_ESCAPE) g_state = (GState)g_optBack;
        break;
    }
    case ST_LOADING: break;
    case ST_PAUSE:
        if (vk == 'W' || vk == VK_UP)   g_menuSel = (g_menuSel + 2) % 3;
        if (vk == 'S' || vk == VK_DOWN) g_menuSel = (g_menuSel + 1) % 3;
        if (vk == VK_RETURN || vk == VK_SPACE) {
            if (g_menuSel == 0) g_state = ST_GAME;
            if (g_menuSel == 1) { g_optBack = ST_PAUSE; g_state = ST_OPTIONS; g_menuSel = 0; }
            if (g_menuSel == 2) {
                if (!saveWorld()) addMsg(L"存档失败!（目录不可写?）", A_RED);
                resetPanorama();
            }
        }
        if (vk == VK_ESCAPE) g_state = ST_GAME;
        break;
    case ST_DEATH:
        if (vk == 'W' || vk == 'S' || vk == VK_UP || vk == VK_DOWN) g_menuSel = (g_menuSel + 1) % 2;
        if (vk == VK_RETURN || vk == VK_SPACE) {
            if (g_menuSel == 0) { respawn(); g_state = ST_GAME; }
            else {
                if (!saveWorld()) addMsg(L"存档失败!（目录不可写?）", A_RED);
                resetPanorama();
            }
        }
        break;
    default: break;
    }
}

// ------------------------- 全景相机 ----------------------------------
static void resetPanorama() {
    resetWorld(20250101, true);
    g_px = 8.5f; g_py = 8.5f; g_pz = 22;
    g_pitch = -0.12f; g_yaw = 0.8f; g_fly = false;
    g_saveFile.clear();
    getBlock(8, 8, 22);
    g_state = ST_TITLE;
    g_menuSel = 0;
}

// ------------------------- 主循环 ------------------------------------
// ------------------------- 启动：选择渲染模式 ------------------------
static void chooseGfxMode(int argc, char** argv) {
    // 优先级：命令行参数 > 环境变量 MC_GFX > 交互选择
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "ascii") || !strcmp(argv[i], "a")) { g_gfx = GFX_ASCII; return; }
        if (!strcmp(argv[i], "hd") || !strcmp(argv[i], "h")) { g_gfx = GFX_HD; return; }
    }
    const char* env = getenv("MC_GFX");
    if (env && (!strcmp(env, "ascii") || !strcmp(env, "a"))) { g_gfx = GFX_ASCII; return; }
    if (env && (!strcmp(env, "hd") || !strcmp(env, "h"))) { g_gfx = GFX_HD; return; }
    printf("\n  我的世界 · 26.3 双引擎单文件版\n\n");
    printf("  [1] ASCII 经典版   —— 16 色 ASCII 字符渲染（Vista 以上兼容）\n");
    printf("  [2] 高 清 版        —— 26.3 素材贴图 + 24 位真彩半块渲染\n");
    printf("                          （需现代终端：Win10+/macOS/Linux）\n");
    printf("\n  请选择 [1/2]（默认 1）: ");
    fflush(stdout);
    char line[64] = { 0 };
    if (fgets(line, sizeof line, stdin)) {
        if (line[0] == '2') g_gfx = GFX_HD;
        else g_gfx = GFX_ASCII;
    }
    else g_gfx = GFX_ASCII;
    printf("\n");
}
int main(int argc, char** argv) {
	#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);   // 控制台输出代码页设为 UTF-8
    SetConsoleCP(CP_UTF8);         // 控制台输入代码页也设为 UTF-8
	#endif
    srand((unsigned)time(0));
    chooseGfxMode(argc, argv);
    if (g_gfx == GFX_HD) {
        platInitVT();                                     // Win10+ 启用 VT 真彩
        decodeTexAll();                                   // base64 → 方块纹理
        decodeTexEAll();                                  // base64 → 实体贴图
    }
    initConsole();
    ensureSaveDir();
    g_bootT0 = GetTickCount();
    g_splashIdx = rand() % N_SPLASH;
    resetPanorama();
    g_state = ST_BOOT;

    DWORD last = GetTickCount();
    static DWORD lastClock = 0, lastClean = 0;
    while (g_running) {
        g_time = GetTickCount();
        float dt = (g_time - last) / 1000.0f;
        if (dt > 0.1f) dt = 0.1f;
        last = g_time;
        pollInput();
        clearBuffer();
        switch (g_state) {
        case ST_BOOT:
            drawBoot();
            if (g_time - g_bootT0 > 3200) g_state = ST_TITLE;
            break;
        case ST_TITLE:
            g_titleYaw += 0.10f * dt;
            g_yaw = g_titleYaw;
            drawTitle();
            break;
        case ST_WORLDSEL: drawWorldSel(); break;
        case ST_CREATE:  drawCreate(); break;
        case ST_OPTIONS: drawOptions(); break;
        case ST_LOADING: {
            drawLoading();
            if (g_loadPhase == 0) resetWorld(g_seed, false);
            if (g_loadPhase < 9) {
                int cx = ((int)g_px >> 4) + (g_loadPhase % 3) - 1;
                int cy = ((int)g_py >> 4) + (g_loadPhase / 3) - 1;
                getChunk(cx, cy);
                g_loadPhase++;
            }
            else {
                if (g_dim == 0)
                    g_pz = min(g_pz, (float)terrainHeight((int)g_px, (int)g_py) + 1);
                else
                    g_pz = min(g_pz, (float)findSafeZ(g_dim, (int)g_px, (int)g_py));
                while (isSolid(getBlock((int)g_px, (int)g_py, (int)(g_pz + 1.62f))) && g_pz < WH - 3)
                    g_pz += 1;                             // 眼睛别埋在树冠里
                g_vz = 0; g_peakZ = g_pz;
                g_lastRegen = g_lastHungerDecay = g_lastDrown = g_lastAutoSave = g_time;
                addMsg(wstring(L"欢迎来到 [") + g_worldName + L"]", A_YEL);
                addMsg(L"H=帮助 T=指令 ESC=菜单 /help 查看指令", A_GRAY);
                g_state = ST_GAME;
            }
            break;
        }
        case ST_GAME:
            if (g_time - lastClock > (DWORD)(400 - g_rules.daySpeed * 100)) {
                lastClock = g_time;
                if (g_rules.dayCycle) {
                    g_clock = (g_clock + 1) % 1440;
                    if (g_clock == 0) g_dayCount++;             // 原版:一夜=一天
                }
            }
            if (g_gamerules[L"doWeatherCycle"] != L"false" && g_time % 30000 < 30) {  // 天气循环
                if (rand() % 3 == 0) g_weather = rand() % 3;
            }
            if (g_time - lastClean > 3000) { lastClean = g_time; unloadFar((int)g_px, (int)g_py); }
            updatePlayer(dt);
            renderView();
            if (!g_hideHUD) drawGameHUD();          // F1 隐藏 HUD(原版)
            break;
        case ST_PAUSE:
            renderView();
            if (!g_hideHUD) drawGameHUD();
            drawPause();
            break;
        case ST_DEATH:
            renderView();
            if (!g_hideHUD) drawGameHUD();
            drawDeath();
            break;
        }
        present();
        g_fpsFrames++;
        if (g_time - g_fpsT0 > 1000) { g_fps = g_fpsFrames; g_fpsFrames = 0; g_fpsT0 = g_time; }
        Sleep(30);                                        // 30fps 上限:终端刷新跟不上 60fps 会闪
    }
    if (!g_saveFile.empty() && g_state == ST_GAME) saveWorld();
    clearBuffer();
    centerText(19, L"感谢游玩 ASCII 我的世界!", A_YEL);
    present();
    Sleep(500);
    platFlushText();
    platRestoreConsole();                                 // POSIX：恢复终端
    return 0;
}
