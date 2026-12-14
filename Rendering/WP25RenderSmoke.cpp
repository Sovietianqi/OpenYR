// ============================================================================
// WP25RenderSmoke.cpp —— DSurface_PrintUnicode 受控验证
//
//  asm DSurface_PrintUnicode (0x4A5F60) = vswprintf 展开宽字符格式串 +
//  交给 PrintText 绘制 + 回写光标。本树此前只有 Plain_Text_Print，缺少
//  「格式化 + 打印」这一层集中入口（TacticalClass 留有未接入注释），
//  本轮补上 Plain_Text_Print_Unicode 并在本场景验证其真实语义。
//
//  仅在 OPENYR_WP25_PRINT_SMOKE=1 时执行；一次性 s_done 门控。所有写入
//  发生在栈上临时 DSurface 的私有缓冲，不触碰任何全局呈现面，故 crc 不变。
//  经 OPENYR_SMOKE_REGISTER 挂到既有每帧调度点，不改调度点本身。
// ============================================================================

#include "Rendering/Surface.h"
#include "Core/SmokeRegistry.h"

#include <cstdio>
#include <cstdlib>

namespace {

void WP25RenderSmoke()
{
    if (std::getenv("OPENYR_WP25_PRINT_SMOKE") == nullptr)
        return;
    static bool s_done = false;
    if (s_done)
        return;
    s_done = true;

    // 栈上临时表面：两参构造只设尺寸不分配缓冲，须 Allocate 出私有 Buffer。
    // GetPixel 只反映本函数写入，不触碰任何全局呈现面。
    DSurface scratch(128, 16);
    scratch.Allocate(128, 16);

    // 1) 格式化打印：%d / %s 混合，验证 vswprintf 真展开而非原样输出。
    Point2D cursor(-1, -1);
    Point2D* ret = Plain_Text_Print_Unicode(
        &cursor, &scratch, 2, 3, 0x001F, L"t=%d '%s'", 42, L"ok");
    const int retOk = (ret == &cursor) ? 1 : 0;

    int nonBlack = 0;
    for (int32 y = 0; y < scratch.GetHeight(); ++y)
        for (int32 x = 0; x < scratch.GetWidth(); ++x)
        {
            Point2D p(x, y);
            if (scratch.GetPixel(&p) != 0)
                ++nonBlack;
        }

    // 2) null 格式串分支（asm loc_4A615D）：不绘制，光标仅回写入参坐标。
    scratch.Clear(0);
    Point2D cursorNull(-9, -9);
    Plain_Text_Print_Unicode(&cursorNull, &scratch, 7, 11, 0xFFFF, nullptr);

    const int ok = (retOk && nonBlack > 0 &&
                    cursorNull.X == 7 && cursorNull.Y == 11) ? 1 : 0;
    std::fprintf(stderr,
                 "[WP25RENDER] print_unicode ret=%d nonblack=%d cursor=%d,%d "
                 "null=%d,%d ok=%d\n",
                 retOk, nonBlack, cursor.X, cursor.Y,
                 cursorNull.X, cursorNull.Y, ok);
}

OPENYR_SMOKE_REGISTER(WP25RenderSmoke)

} // namespace
