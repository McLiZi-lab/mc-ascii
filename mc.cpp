// =====================================================================
//  我的世界 · ASCII 3D（单文件控制台版）
//  逐像素体素光线投射(DDA)渲染的第一人称世界：
//    地形生成(值噪声) / 树 / 水 / 挖方块 / 放方块 / 跳跃游泳飞行 / 昼夜
//
//  编译（源码须为 UTF-8）：
//    g++ -O2 -std=c++17 -o mc.exe mc.cpp      (MinGW-w64)
//    cl /utf-8 /EHsc /O2 mc.cpp               (MSVC)
//  建议控制台字体 8~10pt（120x40）。
// =====================================================================
#define NOMINMAX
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
#include <conio.h>
using namespace std;


// ------------------------- 屏幕 --------------------------------------
static const int SW = 120, SH = 40;
static const int VIEW_H = 32;                  // 3D 视口行数（0~31）
static const int HORIZON = 16;                 // 视平线（可随俯仰偏移）

// ------------------------- 颜色 --------------------------------------
static const WORD A_DARK=0x08, A_GRAY=0x07, A_WHITE=0x0F, A_RED=0x0C, A_DRED=0x04;
static const WORD A_YEL=0x0E, A_DYEL=0x06, A_CYAN=0x0B, A_DCYAN=0x03;
static const WORD A_GREEN=0x0A, A_DGREEN=0x02, A_MAG=0x0D, A_DMAG=0x05;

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
    if (isWideChar(c)) {           // 全角：占 2 格（第二格打续位标记）
        if (x + 1 >= SW) return;
        g_canvas[y][x].ch = c;       g_canvas[y][x].attr = attr; g_canvas[y][x].cont = false;
        g_canvas[y][x+1].ch = L' '; g_canvas[y][x+1].attr = attr; g_canvas[y][x+1].cont = true;
    } else {
        g_canvas[y][x].ch = c; g_canvas[y][x].attr = attr; g_canvas[y][x].cont = false;
    }
}
static int textWidth(const wstring& s) {
    int w = 0;
    for (wchar_t c : s) w += (c >= 0x2E80 && c <= 0x9FFF) ? 2 : 1;
    return w;
}
static void drawText(int x, int y, const wstring& s, WORD attr = A_GRAY) {
    int cx = x;
    for (wchar_t c : s) { put(cx, y, c, attr); cx += (c >= 0x2E80 && c <= 0x9F5F) ? 2 : 1; }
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
// 整帧输出：逐行同色段 WriteConsoleW（无闪烁）
static void present() {
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD wr = 0;
    for (int y = 0; y < SH; y++) {
        int x = 0, col = 0;
        while (x < SW) {
            if (g_canvas[y][x].cont) { x++; continue; }        // 跳过全角第二格
            WORD a = g_canvas[y][x].attr;
            wstring s;
            int colStart = col;
            while (x < SW && !g_canvas[y][x].cont && g_canvas[y][x].attr == a) {
                wchar_t c = g_canvas[y][x].ch;
                s += c; x++;
                col += isWideChar(c) ? 2 : 1;                   // 全角占 2 控制台列
                if (x < SW && g_canvas[y][x].cont) x++;
            }
            SetConsoleTextAttribute(h, a);
            COORD pos = { (SHORT)colStart, (SHORT)y };
            SetConsoleCursorPosition(h, pos);
            WriteConsoleW(h, s.data(), (DWORD)s.size(), &wr, NULL);
        }
    }
}

// ------------------------- 控制台 ------------------------------------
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
    system("cls");
}

// ------------------------- 实时键盘 ----------------------------------
static bool g_held[256];
static DWORD g_time = 0;
static void onKey(WORD vk);
static void pollInput() {
    HANDLE hIn = GetStdHandle(STD_INPUT_HANDLE);
    DWORD n = 0;
    GetNumberOfConsoleInputEvents(hIn, &n);
    INPUT_RECORD rec;
    while (n-- > 0) {
        DWORD got = 0;
        ReadConsoleInputW(hIn, &rec, 1, &got);
        if (rec.EventType != KEY_EVENT) continue;
        WORD vk = rec.Event.KeyEvent.wVirtualKeyCode;
        if (rec.Event.KeyEvent.bKeyDown) {
            if (!g_held[vk]) onKey(vk);
            g_held[vk] = true;
        } else g_held[vk] = false;
    }
}

// =====================================================================
//  世界：80x80x32 体素
// =====================================================================
static const int WX = 80, WY = 80, WZ = 32;
enum Block { B_AIR = 0, B_GRASS, B_DIRT, B_STONE, B_SAND, B_WOOD, B_LEAF, B_WATER, B_PLANK, B_BEDROCK };
static unsigned char g_world[WZ][WY][WX];     // [z][y][x]

static unsigned char getBlock(int x, int y, int z) {
    if (z < 0)  return B_BEDROCK;             // 底部基岩
    if (z >= WZ) return B_AIR;                // 顶部天空
    if (x < 0 || x >= WX || y < 0 || y >= WY) return B_STONE;  // 世界边界石墙
    return g_world[z][y][x];
}
static void setBlock(int x, int y, int z, unsigned char b) {
    if (x < 0 || x >= WX || y < 0 || y >= WY || z < 0 || z >= WZ) return;
    g_world[z][y][x] = b;
}
static bool isSolid(unsigned char b) { return b != B_AIR && b != B_WATER; }

// ------------------------- 值噪声地形 --------------------------------
static unsigned int hash2(int x, int y) {
    unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
static float vnoise(float x, float y) {       // 平滑双线性值噪声
    int xi = (int)floorf(x), yi = (int)floorf(y);
    float xf = x - xi, yf = y - yi;
    xf = xf * xf * (3 - 2 * xf); yf = yf * yf * (3 - 2 * yf);   // smoothstep
    float a = (hash2(xi, yi) & 255) / 255.0f,   b = (hash2(xi + 1, yi) & 255) / 255.0f;
    float c = (hash2(xi, yi + 1) & 255) / 255.0f, d = (hash2(xi + 1, yi + 1) & 255) / 255.0f;
    return (a + (b - a) * xf) * (1 - yf) + (c + (d - c) * xf) * yf;
}
static int terrainHeight(int x, int y) {
    float h = 6 + vnoise(x * 0.045f, y * 0.045f) * 9
                + vnoise(x * 0.15f,  y * 0.15f)  * 3;
    return (int)h;
}
static void genWorld() {
    const int WATER_LEVEL = 8;
    memset(g_world, 0, sizeof(g_world));
    for (int y = 0; y < WY; y++)
        for (int x = 0; x < WX; x++) {
            int h = terrainHeight(x, y);
            for (int z = 0; z <= h; z++) {
                unsigned char b;
                if (z == 0) b = B_BEDROCK;
                else if (z > h - 4) b = B_DIRT;
                else b = B_STONE;
                if (z == h) {                                    // 表层
                    if (h <= WATER_LEVEL + 1) b = B_SAND;         // 水边沙滩
                    else b = B_GRASS;
                }
                g_world[z][y][x] = b;
            }
            for (int z = h + 1; z <= WATER_LEVEL; z++)            // 水
                g_world[z][y][x] = B_WATER;
        }
    // 树：草地上随机长树（树干4格 + 树叶团）
    for (int y = 3; y < WY - 3; y++)
        for (int x = 3; x < WX - 3; x++) {
            if (hash2(x * 7, y * 11) % 100 != 42) continue;
            int h = terrainHeight(x, y);
            if (g_world[h][y][x] != B_GRASS) continue;
            int th = 4 + hash2(x, y) % 2;
            for (int z = h + 1; z <= h + th; z++) g_world[z][y][x] = B_WOOD;
            for (int dy = -2; dy <= 2; dy++)
                for (int dx = -2; dx <= 2; dx++) {
                    int r = dx * dx + dy * dy;
                    if (r > 5) continue;                          // 圆形树冠
                    for (int dz = 0; dz <= 1; dz++) {
                        int zz = h + th - 1 + dz;
                        if (g_world[zz][y + dy][x + dx] == B_AIR)
                            g_world[zz][y + dy][x + dx] = B_LEAF;
                    }
                }
            g_world[h + th + 1][y][x] = B_LEAF;                   // 顶帽
        }
}
// =====================================================================
//  Part 2：3D 渲染 —— 逐像素体素 DDA 光线投射
//  对视口每个字符格发射一条视线，在体素网格中步进（Amanatides-Woo
//  DDA），命中方块后按「面朝向亮度 × 距离雾 × 昼夜光照 × 材质扰动」
//  从明暗梯度 " .:-=+*#%@" 取字符，颜色按方块类型区分。
// =====================================================================

// ------------------------- 玩家/相机状态（Part 3 使用） ----------------
static float g_px = 40.5f, g_py = 40.5f, g_pz = 20.0f;   // 脚底位置
static float g_yaw = 0.8f, g_pitch = 0.0f;               // 朝向（弧度）
static float g_vz = 0;                                    // 垂直速度
static bool g_fly = false, g_inWater = false;
static int g_clock = 8 * 60;                              // 游戏内分钟
static int g_target[3] = { -1, -1, -1 };                  // 准星指向的方块
static int g_targetFace = -1;                             // 命中面 0±x 1±y 2±z
static int g_inv[6] = { 16, 16, 16, 16, 16, 16 };         // 背包：6 种方块
static int g_sel = 0;                                     // 当前手持
static const unsigned char HOTBAR[6] = { B_GRASS, B_DIRT, B_STONE, B_SAND, B_WOOD, B_PLANK };
static const wchar_t* BLOCK_NAME[] = {
    L"", L"草方块", L"泥土", L"石头", L"沙子", L"原木", L"树叶", L"水", L"木板", L"基岩"
};

// ------------------------- 昼夜 --------------------------------------
static int dayPhase() {                    // 0白天 1黄昏 2夜晚
    int h = g_clock / 60 % 24;
    if (h >= 6 && h < 17) return 0;
    if (h >= 17 && h < 19) return 1;
    return 2;
}
static float dayLight() {
    int p = dayPhase();
    if (p == 0) return 1.0f;
    if (p == 1) return 0.65f;
    return 0.3f;
}

// ------------------------- DDA 光线投射 -------------------------------
struct Hit { int x, y, z, face; float t; };
static float intbound(float s, float ds) {
    if (ds == 0) return 1e30f;
    float f = floorf(s);
    return ds > 0 ? (f + 1 - s) / ds : (f - s) / ds;
}
// 返回是否命中实体方块（含命中格/命中面/距离）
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
        unsigned char b = getBlock(ix, iy, iz);
        if (isSolid(b)) {                     // 命中（起点在方块内也返回）
            h = { ix, iy, iz, h.face, t };
            return true;
        }
        if (t > maxT) return false;
        // 步进方向的反面 = 被击中的面：向下走进方块 → 命中其顶面(2)，
        // 这样"放在命中面外侧"才会落在玩家与方块之间（Minecraft 语义）
        if (tmx < tmy && tmx < tmz) {         // 沿 x 步进
            ix += stx; t = tmx; tmx += tdx; h.face = stx > 0 ? 3 : 0;
        } else if (tmy < tmz) {
            iy += sty; t = tmy; tmy += tdy; h.face = sty > 0 ? 4 : 1;
        } else {
            iz += stz; t = tmz; tmz += tdz; h.face = stz > 0 ? 5 : 2;
        }
    }
    return false;
}

// ------------------------- 方块外观 ----------------------------------
static const wchar_t* RAMP = L" .:-=+*#%@";
static wchar_t rampChar(float b) {            // b∈[0,1] → 明暗梯度字符
    if (b < 0) b = 0;
    if (b > 0.99f) b = 0.99f;
    return RAMP[(int)(b * 10)];
}
static float faceLight(int face) {            // 六面亮度（立体感）
    switch (face) {
    case 2: return 1.0f;                      // 顶面最亮
    case 5: return 0.35f;                     // 底面最暗
    case 0: return 0.80f;                     // +x
    case 3: return 0.62f;                     // -x
    case 1: return 0.70f;                     // +y
    case 4: return 0.50f;                     // -y
    }
    return 0.6f;
}
static WORD blockColor(unsigned char b, int face, float v) {
    switch (b) {
    case B_GRASS:
        if (face == 2) return A_GREEN;                        // 草顶
        if (face != 5 && v > 0.78f) return A_GREEN;           // 侧面上缘草边
        return A_DYEL;                                        // 土
    case B_DIRT:   return A_DYEL;
    case B_STONE:  return A_GRAY;
    case B_SAND:   return A_YEL;
    case B_WOOD:   return face == 2 || face == 5 ? A_DYEL : A_DYEL;
    case B_LEAF:   return A_DGREEN;
    case B_WATER:  return A_CYAN;
    case B_PLANK:  return A_YEL;
    case B_BEDROCK:return A_DARK;
    }
    return A_GRAY;
}
// 材质字符：哈希扰动让平面上有颗粒感；特殊类型覆盖专属字符
static wchar_t blockChar(unsigned char b, int face, float u, float v, float bright) {
    unsigned h = hash2((int)(u * 24), (int)(v * 24) + b * 131);
    // 专属纹理只在光照充足时显示；远处/夜里回退到明暗梯度（雾吞没纹理）
    if (b == B_WOOD && face != 2 && face != 5 && bright > 0.30f) return L'|';
    if (b == B_PLANK && bright > 0.30f) return (int)(v * 4) % 2 ? L'=' : L'-';
    if (b == B_LEAF && bright > 0.45f)  return h % 3 ? L'%' : L'*';
    if (b == B_WATER) return (h % 2) ? L'~' : L'-';
    if (b == B_GRASS && face == 2 && bright > 0.35f) return h % 4 ? L',' : L'.'; // 草顶碎点
    float jitter = ((int)(h & 15) - 8) / 60.0f;               // ±13% 颗粒（转 int！防无符号回绕）
    return rampChar(bright + jitter);
}

// ------------------------- 天空 --------------------------------------
static void skyCell(int sx, int sy, wchar_t& ch, WORD& attr) {
    int p = dayPhase();
    if (p == 2) {                                          // 夜：星空
        unsigned h = hash2(sx * 3, sy * 7);
        ch = (h % 13 == 0) ? L'+' : (h % 7 == 0 ? L'.' : L' ');
        attr = A_DARK;
        return;
    }
    // 白天/黄昏：越接近地平线越亮的渐变
    float d = 1.0f - fabsf((float)(sy - HORIZON) / (HORIZON + 1.0f));
    ch = rampChar(d * 0.45f);
    attr = (p == 0) ? A_DCYAN : A_DMAG;                    // 蓝天 / 晚霞
}

// ------------------------- 逐像素渲染 --------------------------------
static const float PROJ_X = 104.0f;         // 水平投影比例（列/单位）
static const float PROJ_Y = 52.0f;          // 垂直投影比例（行/单位，字符高宽比 2:1）

static void renderView() {
    float L = dayLight();
    bool underwater = getBlock((int)floorf(g_px), (int)floorf(g_py),
                               (int)floorf(g_pz + 1.62f)) == B_WATER;
    // 相机基向量（yaw 水平 + pitch 俯仰）
    float cy = cosf(g_yaw), sy = sinf(g_yaw);
    float cp = cosf(g_pitch), sp = sinf(g_pitch);
    float F[3] = { cy * cp, sy * cp, sp };              // 前
    float R[3] = { -sy, cy, 0 };                        // 右
    float U[3] = { -cy * sp, -sy * sp, cp };            // 上 = F×R（俯仰正确）
    float ox = g_px, oy = g_py, oz = g_pz + 1.62f;      // 眼位

    for (int vpy = 0; vpy < VIEW_H; vpy++) {
        float ny = (vpy - HORIZON) / PROJ_Y;            // 屏幕行 → 向下分量
        for (int vpx = 0; vpx < SW; vpx++) {
            float nx = (vpx - SW / 2.0f) / PROJ_X;
            // 视线方向 = 前 + 右·nx - 上·ny（行号向下增大）
            float dx = F[0] + R[0] * nx - U[0] * ny;
            float dy = F[1] + R[1] * nx - U[1] * ny;
            float dz = F[2] + R[2] * nx - U[2] * ny;
            float len = sqrtf(dx * dx + dy * dy + dz * dz);
            dx /= len; dy /= len; dz /= len;

            Hit h; h.face = -1;
            if (raycast(ox, oy, oz, dx, dy, dz, 40.0f, h)) {
                // 命中点与世界坐标的分数部分 → 材质 uv
                float hx = ox + dx * h.t, hy = oy + dy * h.t, hz = oz + dz * h.t;
                float u, v;
                if (h.face / 3 == 0)      { u = hy - floorf(hy); v = hz - floorf(hz); }
                else if (h.face / 3 == 1) { u = hx - floorf(hx); v = hz - floorf(hz); }
                else                      { u = hx - floorf(hx); v = hy - floorf(hy); }
                unsigned char b = getBlock(h.x, h.y, h.z);
                // 亮度 = 面 × 昼夜 × 雾
                float fog = expf(-h.t * (underwater ? 0.30f : 0.055f));   // 雾稍淡,中景更清晰
                float bright = faceLight(h.face) * L * fog;
                if (underwater) bright *= 0.5f;
                wchar_t ch = blockChar(b, h.face, u, v, bright);
                WORD attr = blockColor(b, h.face, v);
                if (underwater && attr != A_CYAN) attr = A_DCYAN;
                // 准星目标高亮
                if (h.x == g_target[0] && h.y == g_target[1] && h.z == g_target[2]) {
                    attr = A_WHITE;
                    if (g_time / 300 % 2) ch = L'#';
                }
                put(vpx, vpy, ch, attr);
            } else {
                wchar_t ch; WORD attr;
                skyCell(vpx, vpy, ch, attr);
                if (underwater) { ch = L'~'; attr = A_DCYAN; }
                put(vpx, vpy, ch, attr);
            }
        }
    }
}
// =====================================================================
//  Part 3：玩家物理、挖/放方块、HUD 与主循环
// =====================================================================

// ------------------------- 消息日志 ----------------------------------
static vector<pair<wstring, WORD>> g_log;
static void addMsg(const wstring& s, WORD c = A_GRAY) {
    g_log.push_back({ s, c });
    if (g_log.size() > 3) g_log.erase(g_log.begin());
}

// ------------------------- 碰撞物理 ----------------------------------
static const float PHALF = 0.3f;    // 玩家半径
static const float PHEIGHT = 1.8f; // 玩家身高
static bool boxSolid(float x, float y, float z) {   // AABB 角点采样
    return isSolid(getBlock((int)floorf(x), (int)floorf(y), (int)floorf(z)));
}
// 走过的 (nx,ny) 位置是否与地形碰撞（脚底 z）
static bool collides(float nx, float ny, float z) {
    return boxSolid(nx - PHALF, ny - PHALF, z + 0.1f)
        || boxSolid(nx + PHALF, ny - PHALF, z + 0.1f)
        || boxSolid(nx - PHALF, ny + PHALF, z + 0.1f)
        || boxSolid(nx + PHALF, ny + PHALF, z + 0.1f)
        || boxSolid(nx - PHALF, ny - PHALF, z + PHEIGHT - 0.1f)
        || boxSolid(nx + PHALF, ny - PHALF, z + PHEIGHT - 0.1f)
        || boxSolid(nx - PHALF, ny + PHALF, z + PHEIGHT - 0.1f)
        || boxSolid(nx + PHALF, ny + PHALF, z + PHEIGHT - 0.1f);
}
static bool onGround() {
    return collides(g_px, g_py, g_pz - 0.05f);
}

static void updatePlayer(float dt) {
    // 转向 / 俯仰（按住持续转）
    if (g_held['Q'] || g_held[VK_LEFT])  g_yaw -= 2.2f * dt;
    if (g_held['E'] || g_held[VK_RIGHT]) g_yaw += 2.2f * dt;
    if (g_held['X'] || g_held[VK_UP])    g_pitch = min(1.35f, g_pitch + 1.5f * dt);
    if (g_held['Z'] || g_held[VK_DOWN])  g_pitch = max(-1.35f, g_pitch - 1.5f * dt);

    // 水检测（眼位/脚部）
    g_inWater = getBlock((int)floorf(g_px), (int)floorf(g_py), (int)floorf(g_pz + 0.5f)) == B_WATER;

    // 移动（WASD，Shift 疾跑）
    float spd = (g_held[VK_SHIFT] ? 8.0f : 4.3f) * (g_inWater ? 0.55f : 1.0f);
    if (g_fly) spd = (g_held[VK_SHIFT] ? 14.0f : 8.0f);
    float fx = cosf(g_yaw), fy = sinf(g_yaw);
    float rx = -sinf(g_yaw), ry = cosf(g_yaw);
    float mx = 0, my = 0;
    if (g_held['W']) { mx += fx; my += fy; }
    if (g_held['S']) { mx -= fx; my -= fy; }
    if (g_held['A']) { mx -= rx; my -= ry; }
    if (g_held['D']) { mx += rx; my += ry; }
    float ml = sqrtf(mx * mx + my * my);
    if (ml > 0) { mx = mx / ml * spd * dt; my = my / ml * spd * dt; }
    // 轴分离水平碰撞（可沿墙滑）
    if (!collides(g_px + mx, g_py, g_pz)) g_px += mx;
    if (!collides(g_px, g_py + my, g_pz)) g_py += my;

    // 垂直：飞行 / 游泳 / 跳跃重力
    if (g_fly) {
        float vz = 0;
        if (g_held[VK_SPACE]) vz = 7.0f;
        if (g_held['C']) vz = -7.0f;
        g_pz += vz * dt;
        if (g_pz < 1) g_pz = 1;
        if (g_pz > WZ - 3) g_pz = WZ - 3;
    } else if (g_inWater) {
        g_vz += (g_held[VK_SPACE] ? 16.0f : 4.0f) * dt;   // 浮力/上泳
        g_vz -= 10.0f * dt;                                // 水中重力小
        g_vz = max(-3.0f, min(3.5f, g_vz));
        g_pz += g_vz * dt;
        if (collides(g_px, g_py, g_pz)) { g_pz = floorf(g_pz) + 1; g_vz = 0; }
    } else {
        g_vz -= 24.0f * dt;                                // 重力
        if (g_held[VK_SPACE] && onGround()) g_vz = 8.2f;   // 跳
        g_pz += g_vz * dt;
        if (collides(g_px, g_py, g_pz)) {                  // 落地/顶头
            if (g_vz < 0) g_pz = floorf(g_pz) + 1;         // 站上方面
            else g_pz = floorf(g_pz + PHEIGHT) - PHEIGHT - 0.01f;
            g_vz = 0;
        }
    }

    // 准星目标：沿视线 6 格内
    float cp = cosf(g_pitch);
    float dx = cosf(g_yaw) * cp, dy = sinf(g_yaw) * cp, dz = sinf(g_pitch);
    Hit h; h.face = -1;
    if (raycast(g_px, g_py, g_pz + 1.62f, dx, dy, dz, 6.0f, h)) {
        g_target[0] = h.x; g_target[1] = h.y; g_target[2] = h.z;
        g_targetFace = h.face;
    } else {
        g_target[0] = g_target[1] = g_target[2] = -1;
        g_targetFace = -1;
    }
}

// ------------------------- 挖 / 放 ------------------------------------
static void breakBlock() {
    if (g_target[0] < 0) { addMsg(L"准星没有指向方块", A_DARK); return; }
    unsigned char b = getBlock(g_target[0], g_target[1], g_target[2]);
    if (b == B_BEDROCK) { addMsg(L"基岩无法破坏", A_RED); return; }
    setBlock(g_target[0], g_target[1], g_target[2], B_AIR);
    for (int i = 0; i < 6; i++)                            // 入包（映射到热键栏）
        if (HOTBAR[i] == (b == B_LEAF ? B_LEAF : b)) { g_inv[i] += (b == B_LEAF ? 0 : 1); break; }
    if (b == B_GRASS) g_inv[1]++;                          // 草方块多给一铲泥土
    addMsg(wstring(L"破坏了") + BLOCK_NAME[b], A_YEL);
}
static void placeBlock() {
    if (g_target[0] < 0) { addMsg(L"准星没有指向方块", A_DARK); return; }
    if (g_inv[g_sel] <= 0) { addMsg(L"方块不足", A_RED); return; }
    // 放在命中面外侧
    int nx = g_target[0], ny = g_target[1], nz = g_target[2];
    switch (g_targetFace) {
    case 0: nx += 1; break;  case 3: nx -= 1; break;
    case 1: ny += 1; break;  case 4: ny -= 1; break;
    case 2: nz += 1; break;  case 5: nz -= 1; break;
    default: addMsg(L"无法放置", A_DARK); return;
    }
    unsigned char cur = getBlock(nx, ny, nz);
    if (cur != B_AIR && cur != B_WATER) { addMsg(L"位置被占用", A_DARK); return; }
    // 不能放在玩家身体里
    float ex = g_px, ey = g_py, ez = g_pz;
    if (nx == (int)floorf(ex) && ny == (int)floorf(ey)
        && nz >= (int)floorf(ez) && nz <= (int)floorf(ez + PHEIGHT)) {
        addMsg(L"不能放在自己身上", A_DARK); return;
    }
    setBlock(nx, ny, nz, HOTBAR[g_sel]);
    g_inv[g_sel]--;
    addMsg(wstring(L"放置了") + BLOCK_NAME[HOTBAR[g_sel]], A_GREEN);
}

// ------------------------- HUD ---------------------------------------
static int g_fpsFrames = 0; static DWORD g_fpsT0 = 0; static int g_fps = 0;
static bool g_help = false, g_askQuit = false;

static void drawHUD() {
    // 准星
    put(SW / 2, HORIZON, L'+', A_WHITE);
    put(SW / 2 - 2, HORIZON, L'-', A_WHITE);
    put(SW / 2 + 2, HORIZON, L'-', A_WHITE);
    put(SW / 2, HORIZON - 1, L'|', A_WHITE);
    put(SW / 2, HORIZON + 1, L'|', A_WHITE);
    // 分隔线 + 调试信息
    for (int x = 0; x < SW; x++) put(x, VIEW_H, L'-', A_DARK);
    wchar_t b[96];
    swprintf(b, 96, L"XYZ %.1f,%.1f,%.1f  %s  FPS:%d", g_px, g_py, g_pz,
             g_fly ? L"[飞行]" : (g_inWater ? L"[水中]" : L"[步行]"), g_fps);
    drawText(2, VIEW_H + 1, b, A_DARK);
    int hh = g_clock / 60 % 24, mm = g_clock % 60;
    swprintf(b, 96, L"%02d:%02d %s", hh, mm, dayPhase() == 2 ? L"夜" : (dayPhase() == 1 ? L"黄昏" : L"白天"));
    drawText(SW - 22, VIEW_H + 1, b, A_YEL);
    // 热键栏（6 格）
    const wchar_t* icon[6] = { L"草", L"泥", L"石", L"沙", L"木", L"板" };
    int bx = (SW - 6 * 10) / 2;
    for (int i = 0; i < 6; i++) {
        WORD a = (i == g_sel) ? A_WHITE : A_DARK;
        drawBox(bx + i * 10, VIEW_H + 3, 9, 4, a);
        drawText(bx + i * 10 + 2, VIEW_H + 4, wstring(L"[") + icon[i] + L"]", i == g_sel ? A_YEL : A_GRAY);
        drawText(bx + i * 10 + 2, VIEW_H + 5, L"x" + to_wstring(g_inv[i]),
                 g_inv[i] > 0 ? A_GRAY : A_DRED);
        if (i == g_sel) drawText(bx + i * 10 + 2, VIEW_H + 6, L"  ^^^", A_WHITE);
    }
    // 消息日志（右下）
    for (size_t i = 0; i < g_log.size(); i++)
        drawText(SW - 28, VIEW_H + 4 + (int)i, L"· " + g_log[i].first, g_log[i].second);
    drawText(2, VIEW_H + 6, L"F挖 R放 G飞行 1-6选方块 H帮助 ESC退出", A_DARK);
    if (g_help) {
        for (int j = 7; j < 25; j++) for (int i = 31; i < 89; i++) put(i, j, L' ', A_GRAY);
        drawBox(30, 6, 60, 20, A_YEL);
        drawText(34, 8, L"* 我的世界 · ASCII 3D *", A_WHITE);
        const wchar_t* help[] = {
            L"WASD:移动    Shift:疾跑    Q/E或方向键:转向",
            L"Z/X或上下键:俯仰视角    空格:跳跃(水中上浮)",
            L"C:下蹲/飞行下降    G:飞行模式开关",
            L"F:破坏准星方块    R:放置手持方块",
            L"1-6:选择方块    天亮天黑有昼夜光照",
            L"",
            L"破坏方块会收入背包,放置消耗方块",
        };
        for (int i = 0; i < 7; i++) drawText(34, 11 + i, help[i], A_GRAY);
        drawText(34, 21, L"[H] 关闭帮助", A_DARK);
    }
    if (g_askQuit) {
        for (int j = 15; j < 21; j++) for (int i = 41; i < 79; i++) put(i, j, L' ', A_GRAY);
        drawBox(40, 14, 40, 8, A_RED);
        centerText(16, L"确定离开这个世界吗?", A_WHITE);
        centerText(19, L"[Y] 确认退出      [其他键] 取消", A_DARK);
    }
}

// ------------------------- 按键分发 ----------------------------------
static void onKey(WORD vk) {
    if (g_askQuit) {
        if (vk == 'Y' || vk == 'y') exit(0);
        g_askQuit = false;
        return;
    }
    if (g_help && vk != 'H' && vk != 'h') { g_help = false; return; }
    switch (vk) {
    case VK_ESCAPE: g_askQuit = true; break;
    case 'H': case 'h': g_help = !g_help; break;
    case 'F': case 'f': breakBlock(); break;
    case 'R': case 'r': placeBlock(); break;
    case 'G': case 'g':
        g_fly = !g_fly; g_vz = 0;
        addMsg(g_fly ? L"飞行模式:开" : L"飞行模式:关", A_CYAN);
        break;
    case '1': case '2': case '3': case '4': case '5': case '6':
        g_sel = vk - '1';
        addMsg(wstring(L"手持:") + BLOCK_NAME[HOTBAR[g_sel]], A_GRAY);
        break;
    }
}

// ------------------------- 主循环 ------------------------------------
int main() {
    srand((unsigned)time(0));
    initConsole();
    genWorld();
    // 出生点：从中心螺旋找一块无树的草地
    {
        int sx = WX / 2, sy = WY / 2, best = -1;
        for (int r = 0; r < 20 && best < 0; r++)
            for (int a = 0; a < max(1, r * 6) && best < 0; a++) {
                float ang = a * 6.28318f / max(1, r * 6);
                int x = (int)(WX / 2 + cosf(ang) * r * 1.5f);
                int y = (int)(WY / 2 + sinf(ang) * r * 1.5f);
                if (x < 4 || x >= WX - 4 || y < 4 || y >= WY - 4) continue;
                int h = terrainHeight(x, y);
                if (g_world[h][y][x] != B_GRASS) continue;
                bool clear = true;                    // 周围 11x11 无树（保证视野开阔）
                for (int dy = -5; dy <= 5 && clear; dy++)
                    for (int dx = -5; dx <= 5 && clear; dx++)
                        for (int dz = 1; dz <= 6; dz++) {
                            unsigned char b = g_world[h + dz][y + dy][x + dx];
                            if (b == B_WOOD || b == B_LEAF) { clear = false; break; }
                        }
                if (clear) { best = 0; sx = x; sy = y; }
            }
        g_px = sx + 0.5f; g_py = sy + 0.5f;
        g_pz = (float)(terrainHeight(sx, sy) + 1);
    }
    addMsg(L"欢迎来到 ASCII 我的世界! 按 H 查看帮助", A_YEL);
    addMsg(L"挖点方块,盖个小屋吧", A_GRAY);

    DWORD last = GetTickCount();
    while (true) {
        g_time = GetTickCount();
        float dt = (g_time - last) / 1000.0f;
        if (dt > 0.1f) dt = 0.1f;
        last = g_time;
        pollInput();
        // 昼夜：每 0.2s 游戏内 +1 分钟（一整天 4.8 分钟）
        static DWORD lastClock = 0;
        if (g_time - lastClock > 200) { lastClock = g_time; g_clock = (g_clock + 1) % 1440; }
        updatePlayer(dt);
        clearBuffer();
        renderView();
        drawHUD();
        present();
        g_fpsFrames++;
        if (g_time - g_fpsT0 > 1000) { g_fps = g_fpsFrames; g_fpsFrames = 0; g_fpsT0 = g_time; }
        Sleep(15);
    }
    return 0;
}
