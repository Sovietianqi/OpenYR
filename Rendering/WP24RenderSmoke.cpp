// ============================================================================
// WP24RenderSmoke.cpp —— 渲染像素级对拍实证的门控断言
//
//  针对"渲染细节逐像素对拍"短板中的一处**可判定**不一致：
//  AlphaLightingRemapClass 的查表构造。原版（gamemd.exe.asm:111873
//  sub_4202F0 / :111616 AlphaLightingRemapClass_CTOR）按 16 位索引
//  i=(level<<8)|alpha 生成表项 (uint16)(clamp(alpha*level*(key-1)/magic)
//  << 8)，低字节恒为 0；本树旧 BuildTables 用 3-3-2 调色板分量近似，
//  低字节一般非零，与 asm 结构不符。本轮已按 asm 指令序列复刻。
//
//  本 smoke 仅在 OPENYR_WP24_RENDER_SMOKE=1 时执行一次，默认路径零副作用：
//  只构造栈上表对象、写 stderr 探针，不触碰任何呈现像素。
//  它用独立的 asm 指令复刻函数逐项比对整张表，并断言三条结构性质，
//  任何一条不成立即把探针 ok 置 0（可被脚本断言）。
// ============================================================================

#include "Rendering/Blitter.h"
#include "Core/SmokeRegistry.h"

#include <cstdio>
#include <cstdlib>
#include <cstdint>

namespace {

// 独立复刻 asm sub_4202F0 的表项计算，不调用被测类的实现。
static uint16_t RefAsmAlphaEntry(int32 level, int32 alpha) noexcept
{
    const int32 key1 = AlphaLightingRemapClass::MaxLevel - 1;  // key-1 = 254
    const uint32 a = static_cast<uint32>(alpha) & 0xFFu;
    const uint32 b = static_cast<uint32>(level);
    const uint32 n = a * b * static_cast<uint32>(key1);        // imul 链(mod 2^32)
    const uint64 prod = static_cast<uint64>(n) * 0x82061029ull;
    int32 hi = static_cast<int32>(static_cast<uint32>(prod >> 32));
    hi += static_cast<int32>(n);                               // add edx, esi
    int32 q = hi >> 14;                                        // sar edx, 0Eh
    if (q < 0) q = 0;
    if (q > key1) q = key1;                                    // cmp/jle + clamp
    return static_cast<uint16>(q << 8);                        // mov ah,dl
}

static void WP24_RENDER_Smoke()
{
    if (std::getenv("OPENYR_WP24_RENDER_SMOKE") == nullptr) return;
    static bool d = false;
    if (d) return;
    d = true;

    AlphaLightingRemapClass table;
    table.BuildTables();

    bool lowByteZero = true;
    bool colZeroZero = true;
    bool saturated = true;
    bool refMatch = true;

    for (int32 lv = 0; lv < AlphaLightingRemapClass::MaxLevel; ++lv)
    {
        if (table.Table[lv][0] != 0) colZeroZero = false;
        for (int32 a = 0; a < 256; ++a)
        {
            const uint16 v = table.Table[lv][a];
            if ((v & 0xFFu) != 0) lowByteZero = false;
            if (v != RefAsmAlphaEntry(lv, a)) refMatch = false;
        }
    }
    // alpha=255、level=254 时乘法结果远超阈值，必被 clamp 到 key-1。
    if (table.Table[AlphaLightingRemapClass::MaxLevel - 1][255] !=
        static_cast<uint16>((AlphaLightingRemapClass::MaxLevel - 1) << 8))
    {
        saturated = false;
    }

    const int32 ok = (lowByteZero && colZeroZero && saturated && refMatch) ? 1 : 0;
    std::fprintf(stderr,
                 "[WP24RENDER] alphatable lowbyte=%d col0=%d sat=%d ref=%d "
                 "sample=%04X/%04X/%04X ok=%d\n",
                 lowByteZero ? 1 : 0, colZeroZero ? 1 : 0,
                 saturated ? 1 : 0, refMatch ? 1 : 0,
                 table.Table[1][255], table.Table[64][128],
                 table.Table[AlphaLightingRemapClass::MaxLevel - 1][255], ok);
}

OPENYR_SMOKE_REGISTER(WP24_RENDER_Smoke)

} // namespace
