// ============================================================================
// RenderSmoke.cpp — 渲染层孤立函数的受控接线
//
// 全部被接函数在 gamemd.exe.asm 里都有真实 proc + XREF 调用点（行号见
// audits/wp4-render接线.md）。本文件不新增任何自造渲染 API：每一项都是
// 已经写好的函数体，这里只补上真实运行链路上的调用点。
//
// 夹具由 ScreenOutput::Present（每帧必经的呈现入口）驱动，受
// OPENYR_RENDER_SMOKE=1 门控，运行一次。所有临时对象都在栈上，写入只发生
// 在这些对象的私有缓冲；传入的 pPresentSurface 只读宽高，不写一个字节。
// 因此开关打开时 [PRESENT] crc 仍与基线逐位相同。
// ============================================================================

#include "Rendering/RenderSmoke.h"

#include "Rendering/ConvertClass.h"
#include "Rendering/MouseClass.h"
#include "Rendering/PaletteClass.h"
#include "Rendering/TacticalClass.h"
#include "Rendering/WWMouseClass.h"
#include "Math/Rectangle.h"

#include <cstdio>
#include <cstdlib>

namespace RenderSmoke
{
namespace
{
bool Enabled()
{
    static const bool enabled = (std::getenv("OPENYR_RENDER_SMOKE") != nullptr);
    return enabled;
}
} // namespace

void Maybe_Run(Surface* pPresentSurface)
{
    if (!Enabled()) return;

    static bool s_Ran = false;
    if (s_Ran) return;
    s_Ran = true;

    // ---- 调色板：整表 uniform sweep ---------------------------------------
    // asm Palette_FillWith proc@1141639，调用点@72083 / @72107。
    PaletteClass palette;
    palette.FillWith(RGBClass(20, 40, 60));
    const RGBClass last = palette.Get_Color(255);
    std::fprintf(stderr, "[RENDER] smoke palette_fill=%d,%d,%d\n",
                 static_cast<int>(last.Red),
                 static_cast<int>(last.Green),
                 static_cast<int>(last.Blue));

    // ---- 颜色量化：上限 1000 / 下限 0 / 按画质等级掩码 -----------------------
    // asm Colour_Modify proc@739376，调用点@301938 / @707783 / @739375。
    int32 r = 1000, g = 5, b = -3;
    ColorScheme::Modify_Colour(&r, &g, &b);
    std::fprintf(stderr, "[RENDER] smoke colour_modify=%d,%d,%d\n", r, g, b);

    // ---- 光照微调：重建 16bpp 明暗表 ---------------------------------------
    // asm LightConvertClass_FiddleColours proc@740063，调用点@740037。
    // skipBlitters=true 只为不建提笔器大表；PaletteData 仍由构造函数铺好，
    // FiddleColours 走的就是真实的 BuildLightTables。
    LightConvertClass light(nullptr, nullptr, nullptr,
                            100, 120, 140, true, nullptr, 1);
    const uint16 before = static_cast<uint16>(light.GetColor(200));
    light.FiddleColours(200, 100, 50, 0);
    const uint16 after = static_cast<uint16>(light.GetColor(200));
    std::fprintf(stderr, "[RENDER] smoke light_fiddle=%04X->%04X\n",
                 static_cast<unsigned>(before), static_cast<unsigned>(after));

    // ---- 光标帧表查询 ------------------------------------------------------
    // asm MouseClass_GetMPStartFrame proc@933679 call@1497736
    //    MouseClass_GetStartFrameOrMinimap proc@931874 call@1668402
    //    MouseClass_GetMPFrameCount proc@933698 call@1497741
    const int32 start = MouseClass::GetMPStartFrame(0);
    const int32 mini  = MouseClass::GetStartFrameOrMinimap(0, true);
    const int32 count = MouseClass::GetMPFrameCount(0);
    std::fprintf(stderr, "[RENDER] smoke mouse_frames=%d/%d/%d\n",
                 start, mini, count);

    // ---- 鼠标坐标读取 + 独占捕获 ------------------------------------------
    // asm WWMouseClass_GetPoint2D proc@1936523（也在 vt_WWMouseClass@2061960）
    //    WWMouseClass_CaptureMouse proc@1935355。
    WWMouseClass mouse;
    int32 mx = -1, my = -1;
    mouse.GetPoint2D(&mx, &my);
    const int cap1 = mouse.CaptureMouse() ? 1 : 0;
    const int cap2 = mouse.CaptureMouse() ? 1 : 0;
    mouse.ReleaseMouse();
    const int cap3 = mouse.CaptureMouse() ? 1 : 0;
    mouse.ReleaseMouse();
    std::fprintf(stderr, "[RENDER] smoke mouse_capture=%d/%d/%d pt=%d,%d\n",
                 cap1, cap2, cap3, mx, my);

    // ---- 按文件名取调色板转换（缺失文件的真实失败分支） ---------------------
    // asm ConvertClass_CTOR_FromFilename proc@1142226，调用点@121227。
    // 名字带专用前缀，不会与真实 .PAL 条目冲突；不落盘、不改呈现缓冲。
    ConvertClass* missing =
        ConvertClass::From_Filename("__WP4_RENDER_SMOKE_MISSING__");
    std::fprintf(stderr, "[RENDER] smoke convert_missing=%d\n",
                 (missing == nullptr) ? 1 : 0);

    // ---- 战术层格子闪光：走真实实例 + 真实视口裁剪 -------------------------
    // asm Tactical_Do_Cell_Twinkle_6D7840 proc@1491964，调用点@1487167。
    // 目标表面是战术层自己的 TempSurface；这里只借呈现面的宽高做裁剪矩形，
    // 不向呈现面写入。
    if (TacticalClass::Instance != nullptr && pPresentSurface != nullptr)
    {
        const Rectangle area(0, 0, 64, 64);
        const Rectangle clip(0, 0, pPresentSurface->Width, pPresentSurface->Height);
        TacticalClass::Instance->Do_Cell_Twinkle_6D7840(area, clip);
        std::fprintf(stderr, "[RENDER] smoke twinkle=1\n");
    }
    else
    {
        std::fprintf(stderr, "[RENDER] smoke twinkle=0 reason=no_instance\n");
    }
}
} // namespace RenderSmoke
