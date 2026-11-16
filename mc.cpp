// =====================================================================
//  我的世界 · ASCII 3D —— Java 版流程（单文件）
//    标题界面(全景旋转) → 选择世界 → 创建世界(名称/种子/模式/规则)
//    → 加载动画 → 游戏；ESC 暂停菜单；存档(区块差异保存)；
//    生命/饥饿/氧气/摔落伤害/死亡重生；F3 调试屏；/gamerule
//
//  编译（源码须为 UTF-8）：
//    g++ -O2 -std=c++17 -o mc.exe mc.cpp      (MinGW-w64)
//    cl /utf-8 /EHsc /O2 mc.cpp               (MSVC)
//  控制台字体建议 8~10pt（120x40）。
// =====================================================================
#pragma warning(disable: 4996)
#define _CRT_SECURE_NO_WARNINGS
#define NOMINMAX
#include <map>
#include <unordered_map>
#include <sstream>
#include <windows.h>
#include <iostream>
#include <vector>
#include <string>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <ctime>
#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <utility>
#include <conio.h>
#include <set>
#include <unordered_set>
#include <list>
#include <deque>
#include <array>
#include <queue>
#include <stack>
using namespace std;
// ------------------------- 屏幕 --------------------------------------
static const int SW = 120, SH = 40;
static const int VIEW_H = 29;             // 3D 视口（0~28）
static const int HORIZON = 14;

// ------------------------- 颜色 --------------------------------------
static const WORD A_DARK = 0x08, A_GRAY = 0x07, A_WHITE = 0x0F, A_RED = 0x0C, A_DRED = 0x04;
static const WORD A_YEL = 0x0E, A_DYEL = 0x06, A_CYAN = 0x0B, A_DCYAN = 0x03;
static const WORD A_GREEN = 0x0A, A_DGREEN = 0x02, A_MAG = 0x0D, A_DMAG = 0x05, A_DBLUE = 0x09;

// ------------------------- 画布 --------------------------------------
struct Cell { wchar_t ch; WORD attr; bool cont; };
static Cell g_canvas[SH][SW];
static void clearBuffer() {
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
static void present() {
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD wr = 0;
    for (int y = 0; y < SH; y++) {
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
    }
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
    system("cls");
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
    X(B_SHULKER_BR,  "brown_shulker_box",L"棕色潜影盒",  PT_BRICK,A_DYEL) 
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
static long long chunkKey(int cx, int cy) { return ((long long)cx << 32) ^ (unsigned int)cy; }

struct EditRec { int x, y, z; unsigned char b; };
static unordered_map<long long, vector<EditRec>> g_edits;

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
static Chunk* genChunk(int cx, int cy) {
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
    if (z < 0) return B_BEDROCK;
    if (z >= WH) return B_AIR;
    return getChunk(x >> 4, y >> 4)->b[z][y & 15][x & 15];
}
static float g_borderX = 8, g_borderY = 8, g_borderR = 1e9f;   // /worldborder
static bool insideBorder(int x, int y) {
    if (g_borderR > 1e8f) return true;             // 未设置
    return fabsf((float)x - g_borderX) <= g_borderR && fabsf((float)y - g_borderY) <= g_borderR;
}
static void setBlock(int x, int y, int z, unsigned char b) {
    if (z < 0 || z >= WH) return;
    if (!insideBorder(x, y)) return;             // 界外静默拒绝(指令层负责报错)
    int cx = x >> 4, cy = y >> 4;
    getChunk(cx, cy)->b[z][y & 15][x & 15] = b;
    auto& v = g_edits[chunkKey(cx, cy)];
    for (auto& e : v)
        if (e.x == x && e.y == y && e.z == z) { e.b = b; return; }
    v.push_back({ x, y, z, b });
}
static bool isSolid(unsigned char b) { return b != B_AIR && b != B_WATER; }
static void resetWorld(unsigned seed, bool clearEdits = true) {
    for (auto& kv : g_chunks) delete kv.second;
    g_chunks.clear();
    if (clearEdits) g_edits.clear();
    g_cc = nullptr; g_ccCX = 0x7fffffff;
    g_seed = seed;
}
static void unloadFar(int px, int py) {
    int pcx = px >> 4, pcy = py >> 4;
    for (auto it = g_chunks.begin(); it != g_chunks.end(); ) {
        int cx = (int)(it->first >> 32), cy = (int)(it->first & 0xffffffff);
        if (abs(cx - pcx) + abs(cy - pcy) > 28) { delete it->second; it = g_chunks.erase(it); }
        else ++it;
    }
    g_cc = nullptr; g_ccCX = 0x7fffffff;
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
static int g_weather = 0;                    // 0晴 1雨 2雷暴
static float g_spawnX = 8.5f, g_spawnY = 8.5f, g_spawnZ = 20;
static wstring g_titleText; static DWORD g_titleUntil = 0;
static wstring g_saveFile;

static const char* SAVE_DIR = "saves";
static void ensureSaveDir() { CreateDirectoryA(SAVE_DIR, NULL); }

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
    fprintf(f, "MCSAVE1\n");
    fprintf(f, "name %s\n", toUtf8(g_worldName).c_str());
    fprintf(f, "seed %u\n", g_seed);
    fprintf(f, "creative %d\n", g_creative ? 1 : 0);
    fprintf(f, "clock %d\n", g_clock);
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
    long long nEdits = 0;
    for (auto& kv : g_edits) nEdits += (long long)kv.second.size();
    fprintf(f, "\nedits %lld\n", nEdits);
    for (auto& kv : g_edits)
        for (auto& e : kv.second)
            fprintf(f, "%lld %lld %d %d %d %d\n", (long long)(kv.first >> 32), (long long)(kv.first & 0xffffffff), e.x, e.y, e.z, (int)e.b);
    fclose(f);
    return true;
}
static void applySaveLine(const wstring& s) {
    if (s.rfind(L"name ", 0) == 0) g_worldName = s.substr(5);
    else if (s.rfind(L"seed ", 0) == 0) swscanf(s.c_str(), L"seed %u", &g_seed);
    else if (s.rfind(L"creative ", 0) == 0) { int v; swscanf(s.c_str(), L"creative %d", &v); g_creative = v != 0; }
    else if (s.rfind(L"clock ", 0) == 0) swscanf(s.c_str(), L"clock %d", &g_clock);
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
    if (!readSaveLine(f, line) || line != L"MCSAVE1") { fclose(f); return false; }
    g_edits.clear();
    while (readSaveLine(f, line)) {
        if (line.rfind(L"edits ", 0) == 0) {
            long long n = 0; swscanf(line.c_str(), L"edits %lld", &n);
            for (long long i = 0; i < n && readSaveLine(f, line); i++) {
                long long cx, cy; int x, y, z, b;
                if (swscanf(line.c_str(), L"%lld %lld %d %d %d %d", &cx, &cy, &x, &y, &z, &b) == 6)
                    g_edits[(cx << 32) ^ (unsigned int)cy].push_back({ x, y, z, (unsigned char)b });
            }
            break;
        }
        applySaveLine(line);
    }
    fclose(f);
    g_saveFile = path;
    return true;
}
struct WorldEntry { wstring path, name; unsigned seed; int creative, clock; };
static vector<WorldEntry> listWorlds() {
    ensureSaveDir();
    vector<WorldEntry> out;
    for (int i = 1; i <= 99; i++) {
        wchar_t fn[64]; swprintf(fn, 64, L"%s/world%d.mcw", SAVE_DIR, i);
        FILE* f = _wfopen(fn, L"r");
        if (!f) continue;
        WorldEntry e = { fn, L"?", 0, 1, 0 };
        wstring line;
        if (readSaveLine(f, line) && line == L"MCSAVE1") {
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
        wchar_t fn[64]; swprintf(fn, 64, L"%s/world%d.mcw", SAVE_DIR, i);
        FILE* f = _wfopen(fn, L"r");
        if (!f) return fn;
        fclose(f);
    }
    return L"saves/world99.mcw";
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
static bool raycast(float ox, float oy, float oz,
    float dx, float dy, float dz, float maxT, Hit& h) {
    int ix = (int)floorf(ox), iy = (int)floorf(oy), iz = (int)floorf(oz);
    int stx = dx > 0 ? 1 : -1, sty = dy > 0 ? 1 : -1, stz = dz > 0 ? 1 : -1;
    float tdx = fabsf(dx) > 1e-9f ? fabsf(1 / dx) : 1e30f;
    float tdy = fabsf(dy) > 1e-9f ? fabsf(1 / dy) : 1e30f;
    float tdz = fabsf(dz) > 1e-9f ? fabsf(1 / dz) : 1e30f;
    float tmx = intbound(ox, dx), tmy = intbound(oy, dy), tmz = intbound(oz, dz);
    float t = 0;
    for (int step = 0; step < 256; step++) {
        if (isSolid(getBlock(ix, iy, iz))) { h = { ix, iy, iz, h.face, t }; return true; }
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
    switch (face) {
    case 2: return 1.0f;   case 5: return 0.35f;
    case 0: return 0.80f;  case 3: return 0.62f;
    case 1: return 0.70f;  case 4: return 0.50f;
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
    if (bright > 0.25f) return texChar(b, face, (int)(u * 12), (int)(v * 6), h);
    return rampChar(bright + ((int)(h & 15) - 8) / 60.0f);
}
static void skyCell(int sx, int sy, wchar_t& ch, WORD& attr) {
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
static void renderView() {
    float L = dayLight() * weatherLight();
    bool underwater = getBlock((int)floorf(g_px), (int)floorf(g_py),
        (int)floorf(g_pz + 1.62f)) == B_WATER;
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
            if (raycast(ox, oy, oz, dx, dy, dz, maxT, h)) {
                float hx = ox + dx * h.t, hy = oy + dy * h.t, hz = oz + dz * h.t;
                float u, v;
                if (h.face / 3 == 0) { u = hy - floorf(hy); v = hz - floorf(hz); }
                else if (h.face / 3 == 1) { u = hx - floorf(hx); v = hz - floorf(hz); }
                else { u = hx - floorf(hx); v = hy - floorf(hy); }
                unsigned char b = getBlock(h.x, h.y, h.z);
                float fog = expf(-h.t * (underwater ? 0.30f : fogFactor()));
                float bright = faceLight(h.face) * L * fog;
                if (underwater) bright *= 0.5f;
                wchar_t ch = blockChar(b, h.face, u, v, bright);
                WORD attr = blockColor(b, h.face, v);
                if (underwater && attr != A_CYAN) attr = A_DCYAN;
                if (h.x == g_target[0] && h.y == g_target[1] && h.z == g_target[2]) {
                    attr = A_WHITE;
                    if (g_time / 300 % 2) ch = L'#';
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
static bool g_cmdOpen = false;
static wstring g_cmd;
static float g_peakZ = 0;
static DWORD g_lastRegen = 0, g_lastHungerDecay = 0, g_lastDrown = 0, g_lastAutoSave = 0;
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
static bool onGround() { return collides(g_px, g_py, g_pz - 0.05f); }
static bool uiLocked() { return g_panel != P_NONE || g_cmdOpen; }
static float dmgScale() { return g_difficulty == 0 ? 0 : (g_difficulty == 1 ? 0.5f : (g_difficulty == 2 ? 0.75f : 1.0f)); }

static void hurt(int dmg, const wchar_t* why) {
    if (g_creative || dmg <= 0 || g_difficulty == 0) return;
    g_hp -= (int)(dmg * dmgScale());
    addMsg(wstring(why) + L" -" + to_wstring((int)(dmg * dmgScale())) + L"生命", A_RED);
    if (g_hp <= 0) {
        g_hp = 0;
        if (g_gamerules[L"showDeathMessages"] != L"false")
            addMsg(L"你死了", A_RED);
        g_state = ST_DEATH;
    }
}
static float moveSpeedMul() {                     // 效果:速度/缓慢
    float m = 1.0f;
    if (g_effects.count(L"speed")) m *= 1.0f + 0.4f * g_effects[L"speed"].amp;
    if (g_effects.count(L"slowness")) m *= max(0.2f, 1.0f - 0.3f * g_effects[L"slowness"].amp);
    return m;
}
static void updatePlayer(float dt) {
    if (g_cmdOpen) return;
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
    bool eyeWater = getBlock((int)floorf(g_px), (int)floorf(g_py), (int)floorf(g_pz + 1.62f)) == B_WATER;
    g_inWater = getBlock((int)floorf(g_px), (int)floorf(g_py), (int)floorf(g_pz + 0.5f)) == B_WATER;
    if (g_panel == P_NONE) {
        bool sprint = g_held[VK_CONTROL] && (g_held['W'] || g_held['A'] || g_held['S'] || g_held['D']);
        bool sneak = g_held[VK_SHIFT] && !g_fly;         // 原版:Shift 潜行
        float spd = (sprint ? 7.0f : 4.3f) * (sneak ? 0.45f : 1.0f)
            * (g_inWater ? 0.55f : 1.0f) * moveSpeedMul();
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
    float cp = cosf(g_pitch);
    Hit h; h.face = -1;
    g_farTarget = false;
    if (raycast(g_px, g_py, g_pz + 1.62f, cosf(g_yaw) * cp, sinf(g_yaw) * cp, sinf(g_pitch), 40.0f, h)) {
        g_target[0] = h.x; g_target[1] = h.y; g_target[2] = h.z; g_targetFace = h.face;
        if (h.t > 8.0f) {                            // 看得见但够不着
            g_farTarget = true;
            g_target[0] = g_target[1] = g_target[2] = -1;
        }
    }
    else { g_target[0] = g_target[1] = g_target[2] = -1; g_targetFace = -1; }
    // —— 按住左键/F 持续挖掘 ——
    bool holdingBreak = (g_mouseL || g_held['F']) && g_panel == P_NONE && !g_cmdOpen;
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
};
static const int N_RECIPES = sizeof(RECIPES) / sizeof(Recipe);

// ------------------------- 挖 / 放 ------------------------------------
static int dropOf(unsigned char b) {
    if (b == B_STONE) return B_COBBLE;
    if (b == B_GRASS) return B_DIRT;
    return b;
}
static void breakBlock() {
    if (g_target[0] < 0) { addMsg(L"准星没有指向方块", A_DARK); return; }
    unsigned char b = getBlock(g_target[0], g_target[1], g_target[2]);
    if (b == B_BEDROCK) { addMsg(L"基岩无法破坏", A_RED); return; }
    if (b == B_WATER) { addMsg(L"水无法被破坏", A_DARK); return; }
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
    if (!g_creative) g_inv[dropOf(b)]++;
    addMsg(wstring(L"破坏了") + def(b).cn, A_YEL);
}
static void placeBlock() {
    int b = g_hotbar[g_sel];
    if (!g_creative && g_inv[b] <= 0) { addMsg(wstring(def(b).cn) + L"不足", A_RED); return; }
    if (g_target[0] < 0) { addMsg(L"准星没有指向方块", A_DARK); return; }
    int nx = g_target[0], ny = g_target[1], nz = g_target[2];
    switch (g_targetFace) {
    case 0: nx += 1; break;  case 3: nx -= 1; break;
    case 1: ny += 1; break;  case 4: ny -= 1; break;
    case 2: nz += 1; break;  case 5: nz -= 1; break;
    default: return;
    }
    unsigned char cur = getBlock(nx, ny, nz);
    if (cur != B_AIR && cur != B_WATER) { addMsg(L"位置被占用", A_DARK); return; }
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
// 按名字查方块：minecraft: 前缀 / 英文名 / 中文名 / 数字ID / 前缀模糊
static int findBlockByName(const wstring& raw) {
    wstring n = toLowerW(raw);
    if (n.rfind(L"minecraft:", 0) == 0) n = n.substr(10);
    for (int i = 1; i < B_COUNT; i++)
        if (n == toLowerW(fromUtf8(string(def(i).en)))) return i;
    for (int i = 1; i < B_COUNT; i++)
        if (raw == def(i).cn) return i;
    int id = 0;
    if (swscanf(n.c_str(), L"%d", &id) == 1 && id >= 1 && id < B_COUNT) return id;
    for (int i = 1; i < B_COUNT; i++)
        if (toLowerW(fromUtf8(string(def(i).en))).find(n) == 0 && n.size() >= 3) return i;
    return -1;
}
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
static vector<wstring> splitW(const wstring& s, int maxSplit = 32) {
    vector<wstring> out; wstring cur;
    for (wchar_t c : s) {
        if (c == L' ') { if (!cur.empty()) out.push_back(cur); cur.clear(); }
        else cur += c;
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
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
        if (t.size() > a && isPlayerToken(t[a])) a++;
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
        if (t.size() < a + 3) { cmdUsage(L"/teleport <x> <y> <z>"); return; }
        float x, y, z;
        if (!parseCoord(t[a], g_px, x) || !parseCoord(t[a + 1], g_py, y) || !parseCoord(t[a + 2], g_pz, z)) {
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
        bool bv;
        if (!parseBool(t[a + 1], bv)) { cmdErr(L"'" + t[a + 1] + L"' 不是布尔值"); return; }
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
        if (b <= 0) { cmdErr(L"无法解析方块 '" + t[a + 3] + L"'"); return; }
        wstring mode = t.size() > a + 4 ? toLowerW(t[a + 4]) : L"replace";
        unsigned char cur = getBlock((int)x, (int)y, (int)z);
        if (mode == L"keep" && cur != B_AIR) { cmdErr(L"该位置已有方块"); return; }
        if (!insideBorder((int)x, (int)y)) { cmdErr(L"无法在世界边界外修改方块"); return; }
        setBlock((int)x, (int)y, (int)z, (unsigned char)b);
        cmdOk(wstring(L"已将方块 ") + def(b).cn + L" 放置在 " + t[a] + L"," + t[a + 1] + L"," + t[a + 2]);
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
        if (b <= 0) { cmdErr(L"无法解析方块 '" + t[a + 6] + L"'"); return; }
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
    else if (cmd == L"kill") {
        g_hp = 0;
        g_state = ST_DEATH;
        addMsg(L"你死了", A_RED);
    }
    else if (cmd == L"clear") {
        int n = 0;
        for (int i = 0; i < B_COUNT; i++) { n += g_inv[i]; g_inv[i] = 0; }
        cmdOk(L"已清除 你的背包,移除了 " + to_wstring(n) + L" 个物品");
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
            if (parseCoord(t[a], g_px, x) && parseCoord(t[a + 1], g_py, y) && parseCoord(t[a + 2], g_pz, z)) {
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
            if (parseCoord(t[a], g_px, x) && parseCoord(t[a + 1], g_py, y) && parseCoord(t[a + 2], g_pz, z)) {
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
        if (!parseCoord(t[2], g_px, x) || !parseCoord(t[3], g_py, y) || !parseCoord(t[4], g_pz, z)) {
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
        float x = g_px, y = g_pz, z = g_py;
        if (t.size() >= a + 3) {
            float tx, ty, tz;
            if (parseCoord(t[a], g_px, tx) && parseCoord(t[a + 1], g_py, ty) && parseCoord(t[a + 2], g_pz, tz))
            {
                x = tx; y = ty; z = tz;
            }
        }
        for (int i = 0; i < 24; i++)
            g_particles.push_back({ x + (rand() % 100 - 50) / 60.0f, z + (rand() % 100 - 50) / 60.0f,
                                    y + 1 + (rand() % 100 - 50) / 60.0f, g_time,
                                    L'o', A_YEL });
        cmdOk(L"已召唤 " + t[a] + L"(此版本无实体渲染,以粒子表示)");
    }
    else if (cmd == L"function") {                           // /function <函数名>
        if (t.size() < a + 1) { cmdUsage(L"/function <名称>"); return; }
        CreateDirectoryA("functions", NULL);
        char fn[128];
        sprintf(fn, "functions/%s.mcfunction", toUtf8(t[a]).c_str());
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
    else if (cmd == L"execute") {                            // /execute <玩家> <xyz> <指令...>
        if (t.size() < 6) { cmdUsage(L"/execute <玩家> <x y z> <指令>"); return; }
        wstring rest = joinFrom(t, 5);
        execCommand(rest);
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
        static set<wstring> advs;  // (#include <set> 由 bits/stdc++.h)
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
static float g_titleYaw = 0.8f;
static DWORD g_bootT0 = 0;
static int g_worldSelIdx = 0;
static void menuOnKey(WORD vk, wchar_t ch);          // Part 5 定义
static void resetPanorama();
static void respawn();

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
        wstring icon = wstring(L" ") + wstring(1, def(blk).cn[0]);
        drawText(x + 1, VIEW_H + 4, icon, i == g_sel ? A_YEL : def(blk).color);
        wstring cs = g_creative ? L" ∞" : (L" " + to_wstring(g_inv[blk]));
        drawText(x + 1, VIEW_H + 5, cs, g_inv[blk] > 0 || g_creative ? A_GRAY : A_DRED);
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
    // F3 调试屏（reducedDebugInfo 规则可隐藏坐标）
    if (g_f3) {
        bool reduced = g_gamerules[L"reducedDebugInfo"] == L"true";
        const wchar_t* dir[] = { L"北", L"东", L"南", L"西" };
        int d = (int)((g_yaw * 180 / 3.14159f + 360 + 22.5f) / 90 + 4) % 4;
        wostringstream ss1;
        ss1 << L"ASCII Minecraft 1.12.2 (" << g_fps << L" fps) 方块:" << N_BLOCKS << L"种";
        drawText(2, 1, ss1.str(), A_WHITE);
        if (!reduced) {
            wostringstream ss2, ss3, ss4, ss5;
            ss2 << L"XYZ: " << g_px << L" / " << g_py << L" / " << g_pz;
            drawText(2, 2, ss2.str(), A_GRAY);
            ss3 << L"区块: " << ((int)g_px >> 4) << L" " << ((int)g_py >> 4)
                << L"  朝向:" << dir[d] << L" XP:" << g_xp;
            drawText(2, 3, ss3.str(), A_GRAY);
            ss4 << L"种子: " << g_seed << L"  时间: " << g_clock / 60 % 24 << L":"
                << g_clock % 60 << L"  区块数:" << g_chunks.size();
            drawText(2, 4, ss4.str(), A_GRAY);
            if (g_target[0] >= 0)
                ss5 << L"目标: " << def(getBlock(g_target[0], g_target[1], g_target[2])).cn
                << L" (" << g_target[0] << L"," << g_target[1] << L"," << g_target[2] << L")";
            else ss5 << L"目标: 无";
            drawText(2, 5, ss5.str(), A_GRAY);
        }
        else drawText(2, 2, L"(调试信息已按规则 reducedDebugInfo 隐藏)", A_DARK);
    }
    // —— 背包（滚动窗口浏览 ~206 种方块）——
    if (g_panel == P_INV) {
        for (int j = 1; j < 25; j++) for (int i = 6; i < 74; i++) put(i, j, L' ', A_GRAY);
        drawBox(5, 0, 70, 26, A_YEL);
        wostringstream tt;
        tt << L"* 背包(" << N_BLOCKS << L" 种方块) 光标选方块,按 1-9 绑定热键栏 *";
        drawText(8, 2, tt.str(), A_WHITE);
        if (g_invCur - 1 < g_invScroll) g_invScroll = g_invCur - 1;
        if (g_invCur - 1 >= g_invScroll + 18) g_invScroll = g_invCur - 18;
        for (int row = 0; row < 18; row++) {
            int id = g_invScroll + row + 1;
            if (id >= B_COUNT) break;
            wstring line = wstring(id == g_invCur ? L"> " : L"  ") + def(id).cn
                + L" x" + to_wstring(g_inv[id]);
            drawText(8, 4 + row, line, id == g_invCur ? A_YEL : A_GRAY);
        }
        drawText(46, 4, L"热键栏当前:", A_DARK);
        for (int i = 0; i < 9; i++)
            drawText(46, 6 + i, to_wstring(i + 1) + L". " + def(g_hotbar[i]).cn, A_GRAY);
        drawText(8, 24, L"[W/S]滚动 [1-9]绑定 [E]关闭", A_DARK);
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
        drawText(24, 2, L"* 我的世界 · ASCII 3D *", A_WHITE);
        const wchar_t* help[] = {
            L"鼠标:移动转视角 左键按住挖 右键放 滚轮切栏",
            L"WASD移动  Ctrl疾跑  Shift潜行/飞行下降  空格跳",
            L"E背包 Q丢弃 1~9热键栏 T或/指令 F3(V)调试 F1隐藏HUD",
            L"生存模式按硬度进度挖(石头徒手3.5s,木头2.2s)",
            L"ESC暂停菜单(保存退出)  生存有生命/饥饿/氧气",
            L"",
            L"指令(1.12.2原版语法): /help 翻页查看",
            L"/give @p stone 64 /tp ~ ~10 ~ /time set night",
            L"/fill x1 y1 z1 x2 y2 z2 wool /weather thunder",
            L"/gamerule doDaylightCycle false 等 22 条规则",
        };
        for (int i = 0; i < 10; i++) drawText(24, 5 + i, help[i], A_GRAY);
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
            if (vk == 'W' || vk == VK_UP) { g_invCur = g_invCur <= 1 ? B_COUNT - 1 : g_invCur - 1; return; }
            if (vk == 'S' || vk == VK_DOWN) { g_invCur = g_invCur % (B_COUNT - 1) + 1; return; }
            if (vk >= '1' && vk <= '9') {
                g_hotbar[vk - '1'] = g_invCur;
                addMsg(wstring(def(g_invCur).cn) + L" 绑定到栏位 " + to_wstring(vk - '0'), A_CYAN);
                return;
            }
            if (vk == 'E' || vk == 'e' || vk == VK_ESCAPE) { g_panel = P_NONE; return; }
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
        case 'E': case 'e': g_panel = P_INV; break;
        case 'K': case 'k': g_panel = P_CRAFT; break;
        case 'H': case 'h': g_panel = P_HELP; break;
        case 'F': break;                            // 按住挖掘(updatePlayer 处理)
        case 'Q': {                                  // 原版 Q:丢弃一个手持方块
            if (!g_creative && g_inv[g_hotbar[g_sel]] > 0) {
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
    centerText(10, L"—— 1.12.2 ASCII EDITION ——", A_DARK);
    drawButton(20, L"单人游戏", g_menuSel == 0);
    drawButton(24, L"多人游戏 (暂不可用)", g_menuSel == 1);
    drawButton(28, L"选项与规则...", g_menuSel == 2);
    drawText(4, SH - 2, L"ASCII Minecraft 1.12.2", A_DARK);
    drawText(SW - 26, SH - 2, L"向 Mojang 致敬", A_DARK);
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
                memcpy(g_hotbar, defHot, sizeof(g_hotbar));
                g_edits.clear();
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
            if (g_menuSel == 2) { saveWorld(); resetPanorama(); }
        }
        if (vk == VK_ESCAPE) g_state = ST_GAME;
        break;
    case ST_DEATH:
        if (vk == 'W' || vk == 'S' || vk == VK_UP || vk == VK_DOWN) g_menuSel = (g_menuSel + 1) % 2;
        if (vk == VK_RETURN || vk == VK_SPACE) {
            if (g_menuSel == 0) { respawn(); g_state = ST_GAME; }
            else { saveWorld(); resetPanorama(); }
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
int main() {
    srand((unsigned)time(0));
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
                g_pz = min(g_pz, (float)terrainHeight((int)g_px, (int)g_py) + 1);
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
                if (g_rules.dayCycle) g_clock = (g_clock + 1) % 1440;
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
        Sleep(15);
    }
    if (!g_saveFile.empty() && g_state == ST_GAME) saveWorld();
    clearBuffer();
    centerText(19, L"感谢游玩 ASCII 我的世界!", A_YEL);
    present();
    Sleep(500);
    return 0;
}
