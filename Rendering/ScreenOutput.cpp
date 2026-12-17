// ============================================================================
// ScreenOutput.cpp — 屏幕呈现后端实现
//
// 背景（asm 权威）：
//   gamemd.exe 里真正把画面送上显示器的是 GScreenClass::Do_Blit (0x4F47xx)，
//   它用 DirectDraw 接口（vtable [edx+7Ch]/[eax+80h] 取宽高、Blt/BltFast 送
//   主面）把后台面拷到 Primary，再等 Flip。本项目把这一步拆成
//   GScreenClass::Flip()（BackBuffer -> FullscreenSurface 的 CPU 拷贝，语义
//   等价）+ 本模块 Present()（宿主后端）。
//
//   Present() 的两个后端都是**宿主侧新增**的：
//     * BMP 导出：纯调试用，方便无显示器沙箱里检查画面是否真的画出来了；
//     * SDL2 窗口：编译期可选，用于桌面机上直接看窗口。
//   两者都不改变原版 DirectDraw 路径的任何语义。
// ============================================================================

#include "Rendering/ScreenOutput.h"
#include "Rendering/Surface.h"
#include "Rendering/RenderSmoke.h"
#include "Rendering/Render9Smoke.h"
#include "Game/GameInput.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#include "Game/Game.h"
#else
#include <sys/stat.h>
#endif

#if defined(OPENYR_HAVE_SDL2)
#include <SDL2/SDL.h>
#endif

// 定义在全局作用域（头文件里已 extern 声明），供 MainLoop 消费。
bool g_QuitRequested = false;

namespace ScreenOutput
{
namespace
{

// ----------------------------------------------------------------------------
// 全局状态
// ----------------------------------------------------------------------------
bool        s_Initialized = false;   // 环境变量 / 后端是否已解析初始化
bool        s_Shutdown    = false;   // 已 Shutdown，Present 直接返回
bool        s_DumpEnabled = false;   // BMP 导出是否启用
bool        s_DumpFailed  = false;   // 导出失败后永久关闭（避免每帧刷屏）
std::string s_DumpDir;
int32       s_DumpEvery   = 30;      // 每 N 帧导一张
int32       s_DumpLimit   = 60;      // 最多导 N 张
int32       s_DumpedFiles = 0;       // 已落盘张数
int32       s_Frames      = 0;       // 已 Present 帧数
bool        s_CrcTrace    = false;   // OPENYR_CRC_TRACE=1：逐帧打印像素指纹

// ----------------------------------------------------------------------------
// 小工具
// ----------------------------------------------------------------------------

// 源面的每像素字节数。
// 注意：Surface::GetBytesPerPixel() 在本工程里没有被 XSurface/DSurface 覆写，
// 恒返回基类默认值 1（见 Rendering/TileArt.h 的说明），因此不能直接用它，
// 只能由 Pitch / Width 反推：DSurface::Allocate 保证 Pitch = Width * bpp。
int32 SurfaceBytesPerPixel(const Surface* pSurface)
{
    if (pSurface == nullptr || pSurface->Width <= 0) return 2;
    if (pSurface->Pitch < pSurface->Width) return 2;

    int32 bpp = pSurface->Pitch / pSurface->Width;
    if (bpp != 2 && bpp != 4) bpp = 2;   // 主面无条件 16bpp(565)；异常时按 565 处理
    return bpp;
}

int32 ReadEnvInt(const char* pName, int32 fallback)
{
    const char* raw = std::getenv(pName);
    if (raw == nullptr || *raw == '\0') return fallback;

    char* end = nullptr;
    long value = std::strtol(raw, &end, 10);
    if (end == raw) return fallback;
    if (value < 0) return fallback;
    if (value > 1000000L) return 1000000;
    return static_cast<int32>(value);
}

// 单层建目录；已存在视为成功（其余错误：权限 / 同名普通文件等，交给 fopen 报错）。
bool CreateOneDir(const std::string& path)
{
    if (path.empty()) return true;

    errno = 0;
#ifdef _WIN32
    if (_mkdir(path.c_str()) == 0) return true;
#else
    if (mkdir(path.c_str(), 0755) == 0) return true;
#endif
    return errno == EEXIST;
}

// 逐级创建目录（OPENYR_DUMP 允许传多级路径）。
bool EnsureDirectory(const std::string& path)
{
    if (path.empty()) return false;

    std::string current;
    size_t i = 0;
#ifdef _WIN32
    if (path.size() >= 2 && path[1] == ':')
    {
        current = path.substr(0, 2);
        i = 2;
    }
#endif
    for (; i < path.size(); ++i)
    {
        const char c = path[i];
        if (c == '/' || c == '\\')
        {
            if (!current.empty() && current.back() != ':' &&
                current.back() != '/' && current.back() != '\\')
            {
                if (!CreateOneDir(current)) return false;
            }
            current.push_back(c);
        }
        else
        {
            current.push_back(c);
        }
    }

    if (!current.empty() && current.back() != '/' && current.back() != '\\')
    {
        if (!CreateOneDir(current)) return false;
    }
    return true;
}

std::string BuildFramePath(int32 frame)
{
    char name[64];
    std::snprintf(name, sizeof(name), "frame_%06u.bmp", static_cast<unsigned>(frame));

    std::string path = s_DumpDir;
    if (!path.empty() && path.back() != '/' && path.back() != '\\')
        path.push_back('/');
    path += name;
    return path;
}

// ----------------------------------------------------------------------------
// CRC32（帧 1 的像素校验，证明 Present 拿到的确实是非空缓冲）
// ----------------------------------------------------------------------------
inline uint32 Crc32Update(uint32 crc, BYTE value)
{
    crc ^= static_cast<uint32>(value);
    for (int32 bit = 0; bit < 8; ++bit)
        crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    return crc;
}

void TraceFrame(const Surface* pSource, int32 bpp, int32 pitch,
                int32 frameNo, bool everyFrame)
{
    const BYTE* base = static_cast<const BYTE*>(pSource->Buffer);
    if (base == nullptr) return;

    uint32 crc = 0xFFFFFFFFu;
    int32 nonBlack = 0;

    for (int32 y = 0; y < pSource->Height; ++y)
    {
        const BYTE* row = base + static_cast<size_t>(y) * static_cast<size_t>(pitch);
        const int32 rowBytes = pSource->Width * bpp;
        for (int32 i = 0; i < rowBytes; ++i)
            crc = Crc32Update(crc, row[i]);

        if (bpp == 2)
        {
            const uint16* pixels = reinterpret_cast<const uint16*>(row);
            for (int32 x = 0; x < pSource->Width; ++x)
                if (pixels[x] != 0) ++nonBlack;
        }
        else if (bpp == 4)
        {
            const uint32* pixels = reinterpret_cast<const uint32*>(row);
            for (int32 x = 0; x < pSource->Width; ++x)
                if ((pixels[x] & 0x00FFFFFFu) != 0) ++nonBlack;
        }
        else
        {
            for (int32 x = 0; x < pSource->Width; ++x)
                if (row[x] != 0) ++nonBlack;
        }
    }

    crc ^= 0xFFFFFFFFu;

    if (everyFrame)
    {
        // 逐帧差分用：同一 seed 的两次运行按行 diff，第一处不同即分歧帧。
        std::fprintf(stderr,
                     "[CRC] frame=%d crc=%08lX nonblack=%d size=%dx%d bpp=%d\n",
                     frameNo, static_cast<unsigned long>(crc), nonBlack,
                     pSource->Width, pSource->Height, bpp);
    }
    else
    {
        std::fprintf(stderr,
                     "[PRESENT] crc=%08lX nonblack=%d size=%dx%d bpp=%d\n",
                     static_cast<unsigned long>(crc), nonBlack,
                     pSource->Width, pSource->Height, bpp);
    }
}

// ----------------------------------------------------------------------------
// BMP 写出
// ----------------------------------------------------------------------------

inline void PutLE16(BYTE* p, uint32 value)
{
    p[0] = static_cast<BYTE>(value & 0xFF);
    p[1] = static_cast<BYTE>((value >> 8) & 0xFF);
}

inline void PutLE32(BYTE* p, uint32 value)
{
    p[0] = static_cast<BYTE>(value & 0xFF);
    p[1] = static_cast<BYTE>((value >> 8) & 0xFF);
    p[2] = static_cast<BYTE>((value >> 16) & 0xFF);
    p[3] = static_cast<BYTE>((value >> 24) & 0xFF);
}

// 写标准 24bpp BMP：
//   BITMAPFILEHEADER 14 字节（'BM'、文件大小、保留、像素数据偏移 54）
//   BITMAPINFOHEADER 40 字节（宽高、1 平面、24 位、BI_RGB、正向高 = 自底向上）
//   像素行：BMP 是 BGR 顺序且行倒序（最后一行先写），每行 4 字节对齐补 0。
bool WriteBMP(const std::string& path, const Surface* pSource, int32 bpp, int32 pitch)
{
    const int32 width = pSource->Width;
    const int32 height = pSource->Height;
    if (width <= 0 || height <= 0) return false;

    const int32 rowSize = (width * 3 + 3) & ~3;              // 4 字节对齐
    const uint32 dataSize = static_cast<uint32>(rowSize) * static_cast<uint32>(height);
    const uint32 fileSize = 14u + 40u + dataSize;

    BYTE header[54];
    std::memset(header, 0, sizeof(header));

    // BITMAPFILEHEADER
    header[0] = 'B';
    header[1] = 'M';
    PutLE32(&header[2], fileSize);       // bfSize
    // bfReserved1/bfReserved2 = 0
    PutLE32(&header[10], 14u + 40u);     // bfOffBits = 54

    // BITMAPINFOHEADER
    PutLE32(&header[14], 40);                                  // biSize
    PutLE32(&header[18], static_cast<uint32>(width));          // biWidth
    PutLE32(&header[22], static_cast<uint32>(height));         // biHeight（正 = 自底向上）
    PutLE16(&header[26], 1);                                   // biPlanes
    PutLE16(&header[28], 24);                                  // biBitCount
    PutLE32(&header[30], 0);                                   // biCompression = BI_RGB
    PutLE32(&header[34], dataSize);                            // biSizeImage
    PutLE32(&header[38], 2835);                                // biXPelsPerMeter (72dpi)
    PutLE32(&header[42], 2835);                                // biYPelsPerMeter
    PutLE32(&header[46], 0);                                   // biClrUsed
    PutLE32(&header[50], 0);                                   // biClrImportant

    FILE* fp = std::fopen(path.c_str(), "wb");
    if (fp == nullptr) return false;

    bool ok = (std::fwrite(header, 1, sizeof(header), fp) == sizeof(header));

    // 行缓冲：补位字节始终为 0（只覆盖前 width*3 字节）。
    std::vector<BYTE> line(static_cast<size_t>(rowSize), 0);

    for (int32 y = height - 1; ok && y >= 0; --y)
    {
        const BYTE* srcRow = static_cast<const BYTE*>(pSource->Buffer)
                           + static_cast<size_t>(y) * static_cast<size_t>(pitch);

        for (int32 x = 0; x < width; ++x)
        {
            BYTE r = 0;
            BYTE g = 0;
            BYTE b = 0;

            if (bpp == 2)
            {
                // XRGB565：rrrrrggg gggbbbbb -> 8/8/8（低位复制高位，满量程展开）
                const uint16 value = reinterpret_cast<const uint16*>(srcRow)[x];
                const uint32 r5 = (value >> 11) & 0x1F;
                const uint32 g6 = (value >> 5) & 0x3F;
                const uint32 b5 = value & 0x1F;
                r = static_cast<BYTE>((r5 << 3) | (r5 >> 2));
                g = static_cast<BYTE>((g6 << 2) | (g6 >> 4));
                b = static_cast<BYTE>((b5 << 3) | (b5 >> 2));
            }
            else if (bpp == 4)
            {
                // 32bpp：本工程按 XRGB8888 存放（DoBlit 的转换分支同此约定）
                const uint32 value = reinterpret_cast<const uint32*>(srcRow)[x];
                r = static_cast<BYTE>((value >> 16) & 0xFF);
                g = static_cast<BYTE>((value >> 8) & 0xFF);
                b = static_cast<BYTE>(value & 0xFF);
            }
            else
            {
                // 8bpp（调色板索引）无法还原颜色，退化为灰度，仅用于确认几何形状
                const BYTE value = srcRow[x];
                r = g = b = value;
            }

            line[x * 3 + 0] = b;   // BMP 像素顺序是 BGR
            line[x * 3 + 1] = g;
            line[x * 3 + 2] = r;
        }

        if (std::fwrite(line.data(), 1, static_cast<size_t>(rowSize), fp)
            != static_cast<size_t>(rowSize))
        {
            ok = false;
        }
    }

    if (std::fclose(fp) != 0) ok = false;
    return ok;
}

// ----------------------------------------------------------------------------
// Win32 GDI 呈现后端（仅 Windows 且未启用 SDL2 时编译）
//
// 原版通过 DirectDraw 把主面送到显示器；本工程保留 Game::hWnd 作为真实
// Win32 窗口，在无 SDL2 时用 GDI 把 16bpp(565) 帧缓冲转换为 32bpp DIB 并
// StretchDIBits 到客户区。每帧顺带泵一次窗口消息，保证 WM_PAINT/关闭/键盘
// 消息被处理、窗口不会假死。像素内容与内存帧缓冲逐点一致（只做 5/6/5→
// 8/8/8 满量程展开，与 BMP 导出同一公式），不改变任何引擎绘制语义。
// ----------------------------------------------------------------------------
#if defined(_WIN32) && !defined(OPENYR_HAVE_SDL2)

std::vector<uint32> s_GdiPixels;
int32 s_GdiWidth  = 0;
int32 s_GdiHeight = 0;
bool  s_GdiFailed = false;

void PumpWindowsMessages()
{
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
    {
        if (msg.message == WM_QUIT)
            g_QuitRequested = true;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

void PresentGDI(const Surface* pSource)
{
    if (s_GdiFailed) return;

    PumpWindowsMessages();

    HWND hwnd = static_cast<HWND>(Game::hWnd);
    if (hwnd == nullptr || !IsWindow(hwnd)) return;

    const int32 width  = pSource->Width;
    const int32 height = pSource->Height;
    if (width <= 0 || height <= 0) return;

    const int32 bpp = SurfaceBytesPerPixel(pSource);
    const int32 pitch = (pSource->Pitch > 0) ? pSource->Pitch : width * bpp;

    const size_t count = static_cast<size_t>(width) * static_cast<size_t>(height);
    if (s_GdiWidth != width || s_GdiHeight != height || s_GdiPixels.size() != count)
    {
        s_GdiPixels.resize(count);
        s_GdiWidth = width;
        s_GdiHeight = height;
    }

    const BYTE* base = static_cast<const BYTE*>(pSource->Buffer);
    uint32* out = s_GdiPixels.data();

    for (int32 y = 0; y < height; ++y)
    {
        const BYTE* row = base + static_cast<size_t>(y) * static_cast<size_t>(pitch);
        uint32* dst = out + static_cast<size_t>(y) * static_cast<size_t>(width);
        if (bpp == 2)
        {
            const uint16* px = reinterpret_cast<const uint16*>(row);
            for (int32 x = 0; x < width; ++x)
            {
                const uint32 v = px[x];
                const uint32 r5 = (v >> 11) & 0x1Fu;
                const uint32 g6 = (v >> 5) & 0x3Fu;
                const uint32 b5 = v & 0x1Fu;
                const uint32 r = (r5 << 3) | (r5 >> 2);
                const uint32 g = (g6 << 2) | (g6 >> 4);
                const uint32 b = (b5 << 3) | (b5 >> 2);
                dst[x] = (r << 16) | (g << 8) | b;   // DIB 内存序 B,G,R,X
            }
        }
        else if (bpp == 4)
        {
            const uint32* px = reinterpret_cast<const uint32*>(row);
            for (int32 x = 0; x < width; ++x)
                dst[x] = px[x] & 0x00FFFFFFu;
        }
        else
        {
            for (int32 x = 0; x < width; ++x)
            {
                const uint32 v = row[x];
                dst[x] = (v << 16) | (v << 8) | v;
            }
        }
    }

    RECT rc{};
    if (!GetClientRect(hwnd, &rc)) return;
    const int32 cw = rc.right - rc.left;
    const int32 ch = rc.bottom - rc.top;
    if (cw <= 0 || ch <= 0) return;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = width;
    bmi.bmiHeader.biHeight      = -height;   // top-down
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    HDC hdc = GetDC(hwnd);
    if (hdc == nullptr)
    {
        s_GdiFailed = true;
        std::fprintf(stderr, "[PRESENT] GetDC failed; GDI backend disabled\n");
        return;
    }

    SetStretchBltMode(hdc, COLORONCOLOR);
    const int32 drawn = StretchDIBits(
        hdc, 0, 0, cw, ch,
        0, 0, width, height,
        out, &bmi, DIB_RGB_COLORS, SRCCOPY);
    ReleaseDC(hwnd, hdc);

    if (drawn == 0)
    {
        s_GdiFailed = true;
        std::fprintf(stderr, "[PRESENT] StretchDIBits failed; GDI backend disabled\n");
    }
}

void ShutdownGDI()
{
    s_GdiPixels.clear();
    s_GdiWidth = 0;
    s_GdiHeight = 0;
    s_GdiFailed = false;
}

#else

void PresentGDI(const Surface*) {}
void ShutdownGDI() {}

#endif

// ----------------------------------------------------------------------------
// SDL2 窗口后端（OPENYR_HAVE_SDL2 未定义时全部编译掉）
// ----------------------------------------------------------------------------
#if defined(OPENYR_HAVE_SDL2)

SDL_Window*   s_SdlWindow   = nullptr;
SDL_Renderer* s_SdlRenderer = nullptr;
SDL_Texture*  s_SdlTexture  = nullptr;
int32         s_SdlTexW     = 0;
int32         s_SdlTexH     = 0;
bool          s_SdlFailed   = false;

void InitSDL()
{
    if (s_SdlWindow != nullptr || s_SdlFailed) return;

    if (SDL_Init(SDL_INIT_VIDEO) != 0)
    {
        std::fprintf(stderr, "[PRESENT] SDL_Init failed: %s\n", SDL_GetError());
        s_SdlFailed = true;
        return;
    }

    s_SdlWindow = SDL_CreateWindow("OpenYR",
                                   SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                   640, 400, 0);
    if (s_SdlWindow == nullptr)
    {
        std::fprintf(stderr, "[PRESENT] SDL_CreateWindow failed: %s\n", SDL_GetError());
        s_SdlFailed = true;
        return;
    }

    s_SdlRenderer = SDL_CreateRenderer(s_SdlWindow, -1,
                                       SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (s_SdlRenderer == nullptr)
        s_SdlRenderer = SDL_CreateRenderer(s_SdlWindow, -1, 0);

    if (s_SdlRenderer == nullptr)
    {
        std::fprintf(stderr, "[PRESENT] SDL_CreateRenderer failed: %s\n", SDL_GetError());
        s_SdlFailed = true;
    }
}

void PresentSDL(const Surface* pSource)
{
    InitSDL();
    if (s_SdlFailed || s_SdlWindow == nullptr || s_SdlRenderer == nullptr) return;

    SDL_Event ev;
    while (SDL_PollEvent(&ev))
    {
        switch (ev.type)
        {
        case SDL_QUIT:
            g_QuitRequested = true;
            break;

        // ---- 鼠标 ----------------------------------------------------
        // 原版的事件源是 WndProc → WWMouseClass 队列；这里直接把 SDL 的
        // 事件翻译成引擎语义。窗口与纹理都是 640x400（1:1 显示），因此
        // event.x/y 就是视口像素坐标，无需缩放。
        case SDL_MOUSEMOTION:
            GameInput::MouseMove(ev.motion.x, ev.motion.y);
            break;

        case SDL_MOUSEBUTTONDOWN:
            if (ev.button.button == SDL_BUTTON_LEFT)
                GameInput::LeftButtonDown(ev.button.x, ev.button.y);
            else if (ev.button.button == SDL_BUTTON_RIGHT)
                GameInput::RightButtonDown(ev.button.x, ev.button.y);
            break;

        case SDL_MOUSEBUTTONUP:
            if (ev.button.button == SDL_BUTTON_LEFT)
                GameInput::LeftButtonUp(ev.button.x, ev.button.y);
            else if (ev.button.button == SDL_BUTTON_RIGHT)
                GameInput::RightButtonUp(ev.button.x, ev.button.y);
            break;

        // ---- 键盘 ----------------------------------------------------
        // 只取 keycode（与键盘布局无关的语义键值）；按键重复对命令类
        // 热键无意义，直接丢弃 repeat。
        case SDL_KEYDOWN:
            if (ev.key.repeat == 0)
            {
                // 修饰键一并透传：Ctrl+数字 是编组设定，纯数字是召回。
                const uint16 mods = ev.key.keysym.mod;
                GameInput::KeyDownEx(static_cast<int32>(ev.key.keysym.sym),
                                     (mods & KMOD_CTRL) != 0,
                                     (mods & KMOD_SHIFT) != 0);
            }
            break;

        case SDL_KEYUP:
            GameInput::KeyUp(static_cast<int32>(ev.key.keysym.sym));
            break;

        default:
            break;
        }
    }
    if (g_QuitRequested) return;

    const int32 width = pSource->Width;
    const int32 height = pSource->Height;
    if (width <= 0 || height <= 0) return;

    // 纹理只接受 565；bpp 异常时本帧跳过（不影响 BMP 后端）。
    if (SurfaceBytesPerPixel(pSource) != 2) return;

    if (s_SdlTexture == nullptr || s_SdlTexW != width || s_SdlTexH != height)
    {
        if (s_SdlTexture != nullptr) SDL_DestroyTexture(s_SdlTexture);
        s_SdlTexture = SDL_CreateTexture(s_SdlRenderer, SDL_PIXELFORMAT_RGB565,
                                         SDL_TEXTUREACCESS_STREAMING, width, height);
        s_SdlTexW = width;
        s_SdlTexH = height;
        if (s_SdlTexture == nullptr)
        {
            std::fprintf(stderr, "[PRESENT] SDL_CreateTexture failed: %s\n", SDL_GetError());
            s_SdlFailed = true;
            return;
        }
    }

    SDL_UpdateTexture(s_SdlTexture, nullptr, pSource->Buffer, pSource->Pitch);
    SDL_RenderClear(s_SdlRenderer);
    SDL_RenderCopy(s_SdlRenderer, s_SdlTexture, nullptr, nullptr);
    SDL_RenderPresent(s_SdlRenderer);
}

void ShutdownSDL()
{
    if (s_SdlTexture != nullptr)
    {
        SDL_DestroyTexture(s_SdlTexture);
        s_SdlTexture = nullptr;
    }
    if (s_SdlRenderer != nullptr)
    {
        SDL_DestroyRenderer(s_SdlRenderer);
        s_SdlRenderer = nullptr;
    }
    if (s_SdlWindow != nullptr)
    {
        SDL_DestroyWindow(s_SdlWindow);
        s_SdlWindow = nullptr;
    }
    s_SdlTexW = 0;
    s_SdlTexH = 0;
    s_SdlFailed = false;
    if (SDL_WasInit(SDL_INIT_VIDEO) != 0)
        SDL_Quit();
}

#else  // !OPENYR_HAVE_SDL2

// 无 SDL2 开发包时保持同名空实现，宿主后端只剩 BMP 导出。
void InitSDL() {}
void PresentSDL(const Surface*) {}
void ShutdownSDL() {}

#endif // OPENYR_HAVE_SDL2

// ----------------------------------------------------------------------------
// 初始化：解析环境变量 + 建立导出目录 + 懒初始化 SDL
// ----------------------------------------------------------------------------
void InitBackends()
{
    if (s_Initialized) return;
    s_Initialized = true;
    s_Shutdown = false;

    s_CrcTrace = (ReadEnvInt("OPENYR_CRC_TRACE", 0) != 0);

    const char* dumpDir = std::getenv("OPENYR_DUMP");
    if (dumpDir != nullptr && *dumpDir != '\0')
    {
        s_DumpDir = dumpDir;

        s_DumpEvery = ReadEnvInt("OPENYR_DUMP_EVERY", 30);
        if (s_DumpEvery <= 0) s_DumpEvery = 30;

        s_DumpLimit = ReadEnvInt("OPENYR_DUMP_LIMIT", 60);
        if (s_DumpLimit < 0) s_DumpLimit = 60;

        if (!EnsureDirectory(s_DumpDir))
        {
            std::fprintf(stderr,
                         "[PRESENT] cannot create dump directory '%s' (errno=%d); BMP export disabled\n",
                         s_DumpDir.c_str(), errno);
            s_DumpFailed = true;
        }
        else if (s_DumpLimit == 0)
        {
            s_DumpFailed = true;   // limit=0：明确不要导出
        }
        else
        {
            s_DumpEnabled = true;
            std::fprintf(stderr,
                         "[PRESENT] BMP dump enabled: dir='%s' every=%d limit=%d\n",
                         s_DumpDir.c_str(), s_DumpEvery, s_DumpLimit);
        }
    }

    InitSDL();
}

} // anonymous namespace

// ============================================================================
// 公共接口
// ============================================================================

void Present(Surface* pSource)
{
    if (s_Shutdown) return;
    if (pSource == nullptr || pSource->Buffer == nullptr) return;
    if (pSource->Width <= 0 || pSource->Height <= 0) return;

    InitBackends();

    // 渲染链接线（OPENYR_RENDER_SMOKE=1）：只在真实呈现入口跑一次受控场景。
    // 默认路径仅一次 getenv 判空，不构造对象、不写像素、不输出探针。
    RenderSmoke::Maybe_Run(pSource);

    // 显示 / 调色板 / 字体 / 显示模式查询链（OPENYR_RENDER9_SMOKE=1）：
    // 与上面的 RENDER_SMOKE 互不复用开关，默认路径零副作用。
    Render9Smoke::Maybe_Run(pSource);

    ++s_Frames;

    const int32 bpp = SurfaceBytesPerPixel(pSource);
    const int32 pitch = (pSource->Pitch > 0) ? pSource->Pitch : pSource->Width * bpp;

    // 帧 1 打一次像素指纹，证明读到的不是空缓冲；
    // OPENYR_CRC_TRACE=1 时逐帧打印（定步长回归的差分依据）。
    if (s_Frames == 1 || s_CrcTrace)
        TraceFrame(pSource, bpp, pitch, s_Frames, s_CrcTrace);

    // 宿主窗口（宏未开时为空实现）。
#if defined(_WIN32) && !defined(OPENYR_HAVE_SDL2)
    PresentGDI(pSource);
#else
    PresentSDL(pSource);
#endif

    // BMP 调试导出。
    if (s_DumpEnabled && !s_DumpFailed && s_DumpLimit > 0 &&
        (s_Frames % s_DumpEvery) == 0 && s_DumpedFiles < s_DumpLimit)
    {
        const std::string path = BuildFramePath(s_Frames);
        if (WriteBMP(path, pSource, bpp, pitch))
        {
            ++s_DumpedFiles;
        }
        else
        {
            // 只报一次，随后彻底关闭导出，避免每帧刷屏。
            std::fprintf(stderr,
                         "[PRESENT] BMP dump failed at '%s' (errno=%d); export disabled\n",
                         path.c_str(), errno);
            s_DumpFailed = true;
            s_DumpEnabled = false;
        }
    }
}

void Shutdown()
{
    if (s_Shutdown) return;

    ShutdownSDL();
    ShutdownGDI();

    s_DumpEnabled = false;
    s_Shutdown = true;
    s_Initialized = false;   // 允许新的 GScreenClass 重新解析环境变量
}

int32 FramesPresented()
{
    return s_Frames;
}

int32 FramesDumped()
{
    return s_DumpedFiles;
}

} // namespace ScreenOutput
