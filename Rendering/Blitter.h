#pragma once

#include "Core/Definitions.h"
#include "Core/Macros.h"
#include "Rendering/Surface.h"

#include <algorithm>
#include <cstring>

// ============================================================================
// Blitter - Base class for all blitters
//
// Blitters are the core pixel-copying engines of the C&C rendering pipeline.
// They handle palette-based blitting with color remapping, translucency,
// alpha blending, z-buffer comparison, and RLE decompression.
//
// The vt_Blitter virtual table is constructed at runtime; each blitter is
// selected based on the combination of BlitterFlags.
// ============================================================================

// Forward declarations
class AlphaLightingRemapClass;

// ============================================================================
// AlphaLightingRemapClass - Pre-computed alpha lookup tables
// ============================================================================
class AlphaLightingRemapClass
{
public:
    static constexpr int32 MaxLevel = 255;

    AlphaLightingRemapClass()
    {
        memset(Table, 0, sizeof(Table));
    }

    // 原版表构造逐条对照（gamemd.exe.asm:111873 sub_4202F0 及
    // :111616 AlphaLightingRemapClass_CTOR，两者计算核完全相同）：
    //   a   = i & 0xFF                ; 表索引低字节
    //   b   = i >> 8                  ; 表索引高字节（sar）
    //   n   = a * b * (key - 1)       ; imul 链
    //   hi  = high32(n * 0x82061029)  ; 魔数乘法，edx:eax
    //   q   = (hi + n) >> 14          ; add edx,esi / sar edx,0Eh
    //   q   = min(max(q,0), key-1)    ; cmp/jle 截断
    //   表项 = (uint16)(q << 8)       ; mov ah,dl / mov [ebp],ax
    // 旧实现用 3-3-2 调色板分量近似，产出的低字节通常非零，与上面
    // "低字节恒为 0" 的原版表结构不符；本函数改为逐指令复刻。
    // 索引映射假设：本工程把各 key 合并为 [level][alpha]（平坦索引
    // i = level * 256 + alpha），key 取 MaxLevel(=255) 使上限 key-1=254
    // 与 Lookup_Alpha_Remapper 的 min(254,...) 一致。该映射仍需真实
    // gamemd 逐帧像素基准最终确认，此处只保证指令级公式一致。
    static int32 AsmAlphaTableDiv(int32 n) noexcept
    {
        // n >= 0，故可跳过原版针对负数的 shr eax,1Fh / add 修正。
        const uint64 prod = static_cast<uint64>(static_cast<uint32>(n)) * 0x82061029ull;
        int32 hi = static_cast<int32>(static_cast<uint32>(prod >> 32));
        hi += n;                       // add edx, esi
        return hi >> 14;               // sar edx, 0Eh
    }

    void BuildTables()
    {
        const int32 key1 = MaxLevel - 1;   // asm 的 (key - 1) = 254
        for (int32 level = 0; level < MaxLevel; ++level)
        {
            for (int32 alpha = 0; alpha < 256; ++alpha)
            {
                const int32 n = alpha * level * key1;
                int32 q = AsmAlphaTableDiv(n);
                if (q < 0) q = 0;           // 防御：理论恒 >= 0
                if (q > key1) q = key1;      // cmp edx,edi / jle + mov edx,edi
                Table[level][alpha] = static_cast<uint16>(q << 8);
            }
        }
    }

    uint16 Table[MaxLevel][256];
};

// 原版全局表 AlphaLightRemap_Global（asm .data / LightConvertClass 构造时
// 由 sub_4202F0 建立）。Alpha 族提笔器全部持有它的指针；此前本树传 nullptr，
// 导致带 alpha 缓冲的混合退化成直接写源色。定义在 ConvertClass.cpp，首次
// 取用时惰性 BuildTables()。
AlphaLightingRemapClass* Global_AlphaLight_Remap();

// ============================================================================
// Blitter - Plain (non-RLE) blitter base class
// ============================================================================
class Blitter
{
public:
    virtual ~Blitter() = default;
    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) = 0;
    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) = 0;
    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) = 0;
    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) = 0;

protected:
    // asm 对照（gamemd.exe.asm 各 Blitter vftable 槽 +8 的实际实现）：
    //   零售版绝大多数 Blit_Copy_Tinted 只是把 11 个实参原样转发给
    //   [vtable+4]（Blit_Copy），多出来的 tint 实参被丢弃 —— 即 tint 对
    //   这些提笔器是 no-op；只有 BlitTransXlatAlphaZRead（非 RLE）与
    //   RLEBlitTransXlatAlphaZRead / ZReadWrite 真正消费 tint，且语义是
    //   把 tint 按位 OR 进写出的 565 像素：
    //       sub_494C40: mov ax,[eax+ebx*2]
    //                   or  ax,[esp+14h+arg_20]   ; tint
    //                   mov [edi],ax
    //   （见 sub_498150 / sub_499280 的 `or dx, [esp+14h+arg_28]`）。
    //   之前误用 (src+tint)/2 平均混合，与汇编不符，已改回位或掩码。
    static uint16 ApplyTint(uint16 color, uint16 tint) noexcept
    {
        return static_cast<uint16>(color | tint);
    }

    static uint16* Lookup_Alpha_Remapper(int32 alvl, AlphaLightingRemapClass* remapper)
    {
        if (!remapper) return nullptr;
        int32 level = std::min(254, (261 * std::max(0, alvl)) >> 11);
        return remapper->Table[level];
    }

    // 深度测试。
    //   深度判定的原始指令（每个 ZRead 族的像素循环里都一样）：
    //       mov  ax, [edx]        ; ax = *zbuf（当前像素的深度）
    //       cmp  ebp, eax         ; ebp = zval
    //       jge  short skip       ; zval >= *zbuf → 跳过这个像素
    //   → **zval < *zbuf 才落笔**。z 越小越靠前，缓冲初值 0xFFFF 表示无限远。
    //   证据：sub_4933D0（BlitTransLucent25ZReadWarp）0x...3F6 处。
    //
    //   ⚠ 方向曾经写反（`zVal >= *zbuf`）。之所以一直没暴露：Surface 当时
    //   没有 z 缓冲，zbuf 恒为 nullptr，永远走第一个分支，比较根本没执行。
    //   本工程的 z 缓冲接通后这个方向就是可见 bug，必须按 asm 写。
    static bool ZPass(uint16 zVal, const uint16* zbuf) noexcept
    {
        return zbuf == nullptr || zVal < *zbuf;
    }
};

// ============================================================================
// RLEBlitter - RLE-compressed blitter base class
// ============================================================================
class RLEBlitter
{
public:
    virtual ~RLEBlitter() = default;
    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 line,
                           int32 zbase, uint16* zbuf, uint16* abuf,
                           int32 alvl, int32 warp, BYTE* zadjust) = 0;
    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 line,
                                  int32 zbase, uint16* zbuf, uint16* abuf,
                                  int32 alvl, int32 warp, BYTE* zadjust,
                                  uint16 tint) = 0;

protected:
    static uint16* Lookup_Alpha_Remapper(int32 alvl, AlphaLightingRemapClass* remapper)
    {
        if (!remapper) return nullptr;
        int32 level = std::min(254, (261 * std::max(0, alvl)) >> 11);
        return remapper->Table[level];
    }

    // 与 Blitter::ZPass 同义（RLE 侧独立基类，不能直接继承）：
    //   asm `cmp zval,*zbuf / jge skip` → zval < *zbuf 才落笔。
    static bool ZPass(uint16 zVal, const uint16* zbuf) noexcept
    {
        return zbuf == nullptr || zVal < *zbuf;
    }

    // RLE pre-line processing: skip lines before the current one
    template<bool UseZBuffer, bool UseABuffer, typename T>
    static void Process_Pre_Lines(T*& dest, BYTE*& src, int32& len,
                                  const int32& line, uint16*& zbuf, uint16*& abuf)
    {
        if (line > 0)
        {
            int32 off = -line;
            do
            {
                if (*src++)
                    ++off;
                else
                    off += *src++;
            }
            while (off < 0);

            dest += off;
            len -= off;

            if constexpr (UseZBuffer)
                zbuf += off;
            if constexpr (UseABuffer)
                abuf += off;
        }
    }

    // RLE pixel data processing with skip runs
    template<bool UseZBuffer, bool UseABuffer, typename T, typename Fn>
    static void Process_Pixel_Datas(T* dest, BYTE* src, int32 len,
                                    int32 zbase, uint16*& zbuf, uint16*& abuf,
                                    BYTE*& zadjust, Fn f)
    {
        if (len < 0) return;

        while (len > 0)
        {
            BYTE srcv = *src++;
            if (srcv)
            {
                if constexpr (UseZBuffer && UseABuffer)
                    f(*dest, srcv, zbase, *zbuf++, *zadjust++, *abuf++);
                else if constexpr (UseZBuffer && !UseABuffer)
                    f(*dest, srcv, zbase, *zbuf++, *zadjust++);
                else if constexpr (!UseZBuffer && UseABuffer)
                    f(*dest, srcv, *abuf++);
                else
                    f(*dest, srcv);

                ++dest;
                --len;
            }
            else
            {
                BYTE off = *src++;
                len -= off;
                dest += off;

                if constexpr (UseZBuffer)
                {
                    zbuf += off;
                    zadjust += off;
                }
                if constexpr (UseABuffer)
                    abuf += off;
            }
        }
    }
};

// ============================================================================
// Lookup table helpers for translucency blending
// ============================================================================
namespace BlitterTables
{
    // Pre-computed 25% translucent blending table
    // Result = 0.25 * src + 0.75 * dst
    inline void InitTranslucent25Table(uint16* table, uint16 mask)
    {
        for (int32 i = 0; i < 256; ++i)
        {
            table[i] = static_cast<uint16>((mask & static_cast<uint16>(i * 0x0101) >> 2))
                     + 3 * static_cast<uint16>(mask & static_cast<uint16>(i * 0x0101) >> 2);
        }
    }

    // 25% blend: (mask & (dst >> 2)) + 3 * (mask & (src >> 2))
    inline uint16 Blend25(uint16 dst, uint16 src, uint16 mask)
    {
        return static_cast<uint16>((mask & (dst >> 2)) + 3 * (mask & (src >> 2)));
    }

    // 50% blend: (mask & (dst >> 1)) + (mask & (src >> 1))
    inline uint16 Blend50(uint16 dst, uint16 src, uint16 mask)
    {
        return static_cast<uint16>((mask & (dst >> 1)) + (mask & (src >> 1)));
    }

    // 75% blend: 3 * (mask & (dst >> 2)) + (mask & (src >> 2))
    inline uint16 Blend75(uint16 dst, uint16 src, uint16 mask)
    {
        return static_cast<uint16>(3 * (mask & (dst >> 2)) + (mask & (src >> 2)));
    }

    // Darken: multiply dst by src factor
    inline uint16 Darken(uint16 dst, uint16 src, uint16 mask)
    {
        uint16 d = dst & mask;
        uint16 s = src & mask;
        uint16 r = static_cast<uint16>((d * s) >> 8);
        return r & mask;
    }
}

// ============================================================================
// Tint structure
// ============================================================================
struct TintStruct
{
    int32 Red;
    int32 Green;
    int32 Blue;

    TintStruct() : Red(0), Green(0), Blue(0) {}
    TintStruct(int32 r, int32 g, int32 b) : Red(r), Green(g), Blue(b) {}
};

// ============================================================================
// Blitter Virtual Table Structure
// ============================================================================
struct vt_Blitter
{
    void* dtor;
    void* Blit_Copy;
    void* Blit_Copy_Tinted;
    void* Blit_Move;
    void* Blit_Move_Tinted;
};

struct vt_RLEBlitter
{
    void* dtor;
    void* Blit_Copy;
    void* Blit_Copy_Tinted;
};

// ============================================================================
// Macro to define blitter classes
// ============================================================================
#define DEFINE_BLITTER(x) \
template<typename T> \
class x final : public Blitter

#define DEFINE_RLE_BLITTER(x) \
template<typename T> \
class x final : public RLEBlitter

// ============================================================================
// PLAIN BLITTERS (no translucency, no z-buffer)
// ============================================================================

// --- BlitPlainXlat ---
// Simple palette translation: output = palette[src]
DEFINE_BLITTER(BlitPlainXlat)
{
public:
    explicit BlitPlainXlat(T* data) noexcept : PaletteData(data) {}
    virtual ~BlitPlainXlat() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        while (len--)
        {
            // Plain 不带色键：索引 0 也照写（原版 BlitPlainXlat）。
            *dest = PaletteData[*src++];
            ++dest;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        // asm: BlitPlainXlat 的 tinted 槽只是 thunk 到 Blit_Copy，忽略 tint。
        (void)tint;
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
};

// --- BlitTransXlat ---
// Palette translation with color key transparency (index 0 = transparent)
DEFINE_BLITTER(BlitTransXlat)
{
public:
    explicit BlitTransXlat(T* data) noexcept : PaletteData(data) {}
    virtual ~BlitTransXlat() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        while (len--)
        {
            BYTE idx = *src++;
            if (idx) *dest = PaletteData[idx];
            ++dest;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        // asm: BlitTransXlat 的 tinted 槽只是 thunk 到 Blit_Copy，忽略 tint。
        (void)tint;
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
};

// --- BlitTransRemapXlat ---
// Palette translation with remap table and color key transparency
DEFINE_BLITTER(BlitTransRemapXlat)
{
public:
    explicit BlitTransRemapXlat(T* data, BYTE* remap) noexcept
        : PaletteData(data), RemapTable(remap) {}
    virtual ~BlitTransRemapXlat() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0 || !RemapTable) return;
        auto dest = reinterpret_cast<T*>(dst);
        while (len--)
        {
            BYTE idx = *src++;
            if (idx) *dest = PaletteData[RemapTable[idx]];
            ++dest;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
    BYTE* RemapTable;
};

// --- BlitTransZRemapXlat ---
// Palette translation with Z gradient remap and color key transparency
DEFINE_BLITTER(BlitTransZRemapXlat)
{
public:
    explicit BlitTransZRemapXlat(T* data, BYTE* const* zRemapSlot) noexcept
        : PaletteData(data), ZRemapSlot(zRemapSlot) {}
    virtual ~BlitTransZRemapXlat() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        // asm: mov eax,[ecx+4] / mov edi,[eax] —— 提笔器持有 &Convert.field_17C，
        // 解引用一次得到当前 256 字节 z-remap 表；与 zval 无关。
        const BYTE* zrmp = (ZRemapSlot && *ZRemapSlot) ? *ZRemapSlot : nullptr;

        while (len--)
        {
            BYTE idx = *src++;
            if (idx)
            {
                if (zrmp) idx = zrmp[idx];
                *dest = PaletteData[idx];
            }
            ++dest;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
    BYTE* const* ZRemapSlot;
};

// ============================================================================
// TRANSLUCENT BLITTERS (25%, 50%, 75% opacity)
// ============================================================================

// --- BlitTransLucent25 ---
// 25% opaque: 3/4 dst + 1/4 src
DEFINE_BLITTER(BlitTransLucent25)
{
public:
    explicit BlitTransLucent25(T* data, uint16 mask) noexcept
        : PaletteData(data), Mask(mask) {}
    virtual ~BlitTransLucent25() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        while (len--)
        {
            BYTE idx = *src++;
            if (idx)
                *dest = static_cast<T>(BlitterTables::Blend25(*dest, PaletteData[idx], Mask));
            ++dest;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
    uint16 Mask;
};

// --- BlitTransLucent50 ---
// 50% opaque: 1/2 dst + 1/2 src
DEFINE_BLITTER(BlitTransLucent50)
{
public:
    explicit BlitTransLucent50(T* data, uint16 mask) noexcept
        : PaletteData(data), Mask(mask) {}
    virtual ~BlitTransLucent50() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        while (len--)
        {
            BYTE idx = *src++;
            if (idx)
                *dest = static_cast<T>(BlitterTables::Blend50(*dest, PaletteData[idx], Mask));
            ++dest;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
    uint16 Mask;
};

// --- BlitTransLucent75 ---
// 75% opaque: 1/4 dst + 3/4 src
DEFINE_BLITTER(BlitTransLucent75)
{
public:
    explicit BlitTransLucent75(T* data, uint16 mask) noexcept
        : PaletteData(data), Mask(mask) {}
    virtual ~BlitTransLucent75() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        while (len--)
        {
            BYTE idx = *src++;
            if (idx)
                *dest = static_cast<T>(BlitterTables::Blend75(*dest, PaletteData[idx], Mask));
            ++dest;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
    uint16 Mask;
};

// --- BlitTransDarken ---
// Darken: multiply dst by src factor
DEFINE_BLITTER(BlitTransDarken)
{
public:
    explicit BlitTransDarken(T* data, uint16 mask) noexcept
        : PaletteData(data), Mask(mask) {}
    virtual ~BlitTransDarken() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        while (len--)
        {
            BYTE idx = *src++;
            if (idx)
                *dest = static_cast<T>(BlitterTables::Darken(*dest, PaletteData[idx], Mask));
            ++dest;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
    uint16 Mask;
};

// ============================================================================
// ALPHA BLITTERS (with alpha blending)
// ============================================================================

// --- BlitTransXlatAlpha ---
// Palette translation with alpha blending
DEFINE_BLITTER(BlitTransXlatAlpha)
{
public:
    explicit BlitTransXlatAlpha(T* data, AlphaLightingRemapClass* alphaRemap) noexcept
        : PaletteData(data), AlphaRemap(alphaRemap) {}
    virtual ~BlitTransXlatAlpha() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        uint16* alphaTable = Lookup_Alpha_Remapper(alvl, AlphaRemap);

        while (len--)
        {
            BYTE idx = *src++;
            if (idx)
            {
                uint16 srcColor = PaletteData[idx];
                if (alphaTable && abuf)
                {
                    uint16 alpha = *abuf++;
                    uint16 blended = alphaTable[alpha & 0xFF];
                    *dest = static_cast<T>(BlitterTables::Blend50(*dest, srcColor, blended));
                }
                else
                {
                    *dest = srcColor;
                }
            }
            ++dest;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
    AlphaLightingRemapClass* AlphaRemap;
};

// --- BlitTransLucent25Alpha ---
// 25% translucent with alpha
DEFINE_BLITTER(BlitTransLucent25Alpha)
{
public:
    explicit BlitTransLucent25Alpha(T* data, uint16 mask, AlphaLightingRemapClass* alphaRemap) noexcept
        : PaletteData(data), Mask(mask), AlphaRemap(alphaRemap) {}
    virtual ~BlitTransLucent25Alpha() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        uint16* alphaTable = Lookup_Alpha_Remapper(alvl, AlphaRemap);

        while (len--)
        {
            BYTE idx = *src++;
            if (idx)
            {
                uint16 srcColor = PaletteData[idx];
                uint16 dstColor = *dest;
                uint16 blended = dstColor;
                if (alphaTable && abuf)
                {
                    uint16 alpha = *abuf++;
                    uint16 alphaMask = alphaTable[alpha & 0xFF];
                    srcColor = BlitterTables::Blend50(srcColor, alphaMask, Mask);
                }
                *dest = static_cast<T>(BlitterTables::Blend25(dstColor, srcColor, Mask));
            }
            ++dest;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
    uint16 Mask;
    AlphaLightingRemapClass* AlphaRemap;
};

// --- BlitTransLucent50Alpha ---
// 50% translucent with alpha
DEFINE_BLITTER(BlitTransLucent50Alpha)
{
public:
    explicit BlitTransLucent50Alpha(T* data, uint16 mask, AlphaLightingRemapClass* alphaRemap) noexcept
        : PaletteData(data), Mask(mask), AlphaRemap(alphaRemap) {}
    virtual ~BlitTransLucent50Alpha() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        uint16* alphaTable = Lookup_Alpha_Remapper(alvl, AlphaRemap);

        while (len--)
        {
            BYTE idx = *src++;
            if (idx)
            {
                uint16 srcColor = PaletteData[idx];
                if (alphaTable && abuf)
                {
                    uint16 alpha = *abuf++;
                    uint16 alphaMask = alphaTable[alpha & 0xFF];
                    srcColor = BlitterTables::Blend50(srcColor, alphaMask, Mask);
                }
                *dest = static_cast<T>(BlitterTables::Blend50(*dest, srcColor, Mask));
            }
            ++dest;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
    uint16 Mask;
    AlphaLightingRemapClass* AlphaRemap;
};

// --- BlitTransLucent75Alpha ---
// 75% translucent with alpha
DEFINE_BLITTER(BlitTransLucent75Alpha)
{
public:
    explicit BlitTransLucent75Alpha(T* data, uint16 mask, AlphaLightingRemapClass* alphaRemap) noexcept
        : PaletteData(data), Mask(mask), AlphaRemap(alphaRemap) {}
    virtual ~BlitTransLucent75Alpha() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        uint16* alphaTable = Lookup_Alpha_Remapper(alvl, AlphaRemap);

        while (len--)
        {
            BYTE idx = *src++;
            if (idx)
            {
                uint16 srcColor = PaletteData[idx];
                if (alphaTable && abuf)
                {
                    uint16 alpha = *abuf++;
                    uint16 alphaMask = alphaTable[alpha & 0xFF];
                    srcColor = BlitterTables::Blend50(srcColor, alphaMask, Mask);
                }
                *dest = static_cast<T>(BlitterTables::Blend75(*dest, srcColor, Mask));
            }
            ++dest;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
    uint16 Mask;
    AlphaLightingRemapClass* AlphaRemap;
};

// ============================================================================
// Z-READ BLITTERS (with z-buffer comparison)
// ============================================================================

// --- BlitTransXlatZRead ---
// Palette translation with z-buffer read comparison
DEFINE_BLITTER(BlitTransXlatZRead)
{
public:
    explicit BlitTransXlatZRead(T* data) noexcept : PaletteData(data) {}
    virtual ~BlitTransXlatZRead() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        uint16 zVal = static_cast<uint16>(zval);

        while (len--)
        {
            BYTE idx = *src++;
            if (idx)
            {
                if (ZPass(zVal, zbuf))
                    *dest = PaletteData[idx];
            }
            ++dest;
            if (zbuf) ++zbuf;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
};

// --- BlitTransLucent25ZRead ---
// 25% translucent with z-buffer read
DEFINE_BLITTER(BlitTransLucent25ZRead)
{
public:
    explicit BlitTransLucent25ZRead(T* data, uint16 mask) noexcept
        : PaletteData(data), Mask(mask) {}
    virtual ~BlitTransLucent25ZRead() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        uint16 zVal = static_cast<uint16>(zval);

        while (len--)
        {
            BYTE idx = *src++;
            if (idx && ZPass(zVal, zbuf))
                *dest = static_cast<T>(BlitterTables::Blend25(*dest, PaletteData[idx], Mask));
            ++dest;
            if (zbuf) ++zbuf;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
    uint16 Mask;
};

// --- BlitTransLucent50ZRead ---
// 50% translucent with z-buffer read
DEFINE_BLITTER(BlitTransLucent50ZRead)
{
public:
    explicit BlitTransLucent50ZRead(T* data, uint16 mask) noexcept
        : PaletteData(data), Mask(mask) {}
    virtual ~BlitTransLucent50ZRead() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        uint16 zVal = static_cast<uint16>(zval);

        while (len--)
        {
            BYTE idx = *src++;
            if (idx && ZPass(zVal, zbuf))
                *dest = static_cast<T>(BlitterTables::Blend50(*dest, PaletteData[idx], Mask));
            ++dest;
            if (zbuf) ++zbuf;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
    uint16 Mask;
};

// --- BlitTransLucent75ZRead ---
// 75% translucent with z-buffer read
DEFINE_BLITTER(BlitTransLucent75ZRead)
{
public:
    explicit BlitTransLucent75ZRead(T* data, uint16 mask) noexcept
        : PaletteData(data), Mask(mask) {}
    virtual ~BlitTransLucent75ZRead() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        uint16 zVal = static_cast<uint16>(zval);

        while (len--)
        {
            BYTE idx = *src++;
            if (idx && ZPass(zVal, zbuf))
                *dest = static_cast<T>(BlitterTables::Blend75(*dest, PaletteData[idx], Mask));
            ++dest;
            if (zbuf) ++zbuf;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
    uint16 Mask;
};

// ============================================================================
// Z-READ-WRITE BLITTERS (z-buffer read and write)
// ============================================================================

// --- BlitTransXlatZReadWrite ---
// Palette translation with z-buffer read and write
DEFINE_BLITTER(BlitTransXlatZReadWrite)
{
public:
    explicit BlitTransXlatZReadWrite(T* data) noexcept : PaletteData(data) {}
    virtual ~BlitTransXlatZReadWrite() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        uint16 zVal = static_cast<uint16>(zval);

        while (len--)
        {
            BYTE idx = *src++;
            if (idx)
            {
                if (ZPass(zVal, zbuf))
                {
                    *dest = PaletteData[idx];
                    if (zbuf) *zbuf = zVal;
                }
            }
            ++dest;
            if (zbuf) ++zbuf;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
};

// ============================================================================
// RLE BLITTERS (Run-Length Encoded compressed blits)
// ============================================================================

// --- RLEBlitTransLucent25 ---
// RLE-compressed 25% translucent
DEFINE_RLE_BLITTER(RLEBlitTransLucent25)
{
public:
    explicit RLEBlitTransLucent25(T* data, uint16 mask) noexcept
        : PaletteData(data), Mask(mask) {}
    virtual ~RLEBlitTransLucent25() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 line,
                           int32 zbase, uint16* zbuf, uint16* abuf,
                           int32 alvl, int32 warp, BYTE* zadjust) override final
    {
        auto dest = reinterpret_cast<T*>(dst);
        Process_Pre_Lines<false, false>(dest, src, len, line, zbuf, abuf);

        auto handler = [this](T& d, BYTE s)
        {
            d = static_cast<T>(BlitterTables::Blend25(d, PaletteData[s], Mask));
        };

        Process_Pixel_Datas<false, false>(dest, src, len, zbase, zbuf, abuf, zadjust, handler);
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 line,
                                  int32 zbase, uint16* zbuf, uint16* abuf,
                                  int32 alvl, int32 warp, BYTE* zadjust,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, line, zbase, zbuf, abuf, alvl, warp, zadjust);
    }

private:
    T* PaletteData;
    uint16 Mask;
};

// --- RLEBlitTransLucent50 ---
// RLE-compressed 50% translucent
DEFINE_RLE_BLITTER(RLEBlitTransLucent50)
{
public:
    explicit RLEBlitTransLucent50(T* data, uint16 mask) noexcept
        : PaletteData(data), Mask(mask) {}
    virtual ~RLEBlitTransLucent50() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 line,
                           int32 zbase, uint16* zbuf, uint16* abuf,
                           int32 alvl, int32 warp, BYTE* zadjust) override final
    {
        auto dest = reinterpret_cast<T*>(dst);
        Process_Pre_Lines<false, false>(dest, src, len, line, zbuf, abuf);

        auto handler = [this](T& d, BYTE s)
        {
            d = static_cast<T>(BlitterTables::Blend50(d, PaletteData[s], Mask));
        };

        Process_Pixel_Datas<false, false>(dest, src, len, zbase, zbuf, abuf, zadjust, handler);
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 line,
                                  int32 zbase, uint16* zbuf, uint16* abuf,
                                  int32 alvl, int32 warp, BYTE* zadjust,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, line, zbase, zbuf, abuf, alvl, warp, zadjust);
    }

private:
    T* PaletteData;
    uint16 Mask;
};

// --- RLEBlitTransLucent75 ---
// RLE-compressed 75% translucent
DEFINE_RLE_BLITTER(RLEBlitTransLucent75)
{
public:
    explicit RLEBlitTransLucent75(T* data, uint16 mask) noexcept
        : PaletteData(data), Mask(mask) {}
    virtual ~RLEBlitTransLucent75() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 line,
                           int32 zbase, uint16* zbuf, uint16* abuf,
                           int32 alvl, int32 warp, BYTE* zadjust) override final
    {
        auto dest = reinterpret_cast<T*>(dst);
        Process_Pre_Lines<false, false>(dest, src, len, line, zbuf, abuf);

        auto handler = [this](T& d, BYTE s)
        {
            d = static_cast<T>(BlitterTables::Blend75(d, PaletteData[s], Mask));
        };

        Process_Pixel_Datas<false, false>(dest, src, len, zbase, zbuf, abuf, zadjust, handler);
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 line,
                                  int32 zbase, uint16* zbuf, uint16* abuf,
                                  int32 alvl, int32 warp, BYTE* zadjust,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, line, zbase, zbuf, abuf, alvl, warp, zadjust);
    }

private:
    T* PaletteData;
    uint16 Mask;
};

// --- RLEBlitTransDarken ---
// RLE-compressed darken
DEFINE_RLE_BLITTER(RLEBlitTransDarken)
{
public:
    explicit RLEBlitTransDarken(T* data, uint16 mask) noexcept
        : PaletteData(data), Mask(mask) {}
    virtual ~RLEBlitTransDarken() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 line,
                           int32 zbase, uint16* zbuf, uint16* abuf,
                           int32 alvl, int32 warp, BYTE* zadjust) override final
    {
        auto dest = reinterpret_cast<T*>(dst);
        Process_Pre_Lines<false, false>(dest, src, len, line, zbuf, abuf);

        auto handler = [this](T& d, BYTE s)
        {
            d = static_cast<T>(BlitterTables::Darken(d, PaletteData[s], Mask));
        };

        Process_Pixel_Datas<false, false>(dest, src, len, zbase, zbuf, abuf, zadjust, handler);
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 line,
                                  int32 zbase, uint16* zbuf, uint16* abuf,
                                  int32 alvl, int32 warp, BYTE* zadjust,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, line, zbase, zbuf, abuf, alvl, warp, zadjust);
    }

private:
    T* PaletteData;
    uint16 Mask;
};

// ============================================================================
// Additional Blitter variants (PlainXlatAlpha, ZRead variants, etc.)
// ============================================================================

// --- BlitPlainXlatAlpha ---
DEFINE_BLITTER(BlitPlainXlatAlpha)
{
public:
    explicit BlitPlainXlatAlpha(T* data, AlphaLightingRemapClass* alphaRemap) noexcept
        : PaletteData(data), AlphaRemap(alphaRemap) {}
    virtual ~BlitPlainXlatAlpha() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        uint16* alphaTable = Lookup_Alpha_Remapper(alvl, AlphaRemap);

        while (len--)
        {
            BYTE idx = *src++;
            if (alphaTable && abuf)
            {
                uint16 alpha = *abuf++;
                *dest = alphaTable[(idx * 256 / 255) & 0xFF];
            }
            else
            {
                *dest = PaletteData[idx];
            }
            ++dest;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
    AlphaLightingRemapClass* AlphaRemap;
};

// --- BlitPlainXlatZRead ---
DEFINE_BLITTER(BlitPlainXlatZRead)
{
public:
    explicit BlitPlainXlatZRead(T* data) noexcept : PaletteData(data) {}
    virtual ~BlitPlainXlatZRead() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        uint16 zVal = static_cast<uint16>(zval);
        while (len--)
        {
            BYTE idx = *src++;
            if (ZPass(zVal, zbuf))
                *dest = PaletteData[idx];
            ++dest;
            if (zbuf) ++zbuf;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
};

// --- BlitPlainXlatZReadWrite ---
DEFINE_BLITTER(BlitPlainXlatZReadWrite)
{
public:
    explicit BlitPlainXlatZReadWrite(T* data) noexcept : PaletteData(data) {}
    virtual ~BlitPlainXlatZReadWrite() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        uint16 zVal = static_cast<uint16>(zval);
        while (len--)
        {
            BYTE idx = *src++;
            if (ZPass(zVal, zbuf))
            {
                *dest = PaletteData[idx];
                if (zbuf) *zbuf = zVal;
            }
            ++dest;
            if (zbuf) ++zbuf;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
};

// --- BlitTransDarkenZRead ---
DEFINE_BLITTER(BlitTransDarkenZRead)
{
public:
    explicit BlitTransDarkenZRead(T* data, uint16 mask) noexcept
        : PaletteData(data), Mask(mask) {}
    virtual ~BlitTransDarkenZRead() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        uint16 zVal = static_cast<uint16>(zval);
        while (len--)
        {
            BYTE idx = *src++;
            if (idx && ZPass(zVal, zbuf))
                *dest = static_cast<T>(BlitterTables::Darken(*dest, PaletteData[idx], Mask));
            ++dest;
            if (zbuf) ++zbuf;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
    uint16 Mask;
};

// --- BlitTransDarkenZReadWrite ---
DEFINE_BLITTER(BlitTransDarkenZReadWrite)
{
public:
    explicit BlitTransDarkenZReadWrite(T* data, uint16 mask) noexcept
        : PaletteData(data), Mask(mask) {}
    virtual ~BlitTransDarkenZReadWrite() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        uint16 zVal = static_cast<uint16>(zval);
        while (len--)
        {
            BYTE idx = *src++;
            if (idx && ZPass(zVal, zbuf))
            {
                *dest = static_cast<T>(BlitterTables::Darken(*dest, PaletteData[idx], Mask));
                if (zbuf) *zbuf = zVal;
            }
            ++dest;
            if (zbuf) ++zbuf;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
    uint16 Mask;
};

// --- BlitTransRemapDest ---
// Remap destination blitter
DEFINE_BLITTER(BlitTransRemapDest)
{
public:
    explicit BlitTransRemapDest(T* data, BYTE* remap) noexcept
        : PaletteData(data), RemapTable(remap) {}
    virtual ~BlitTransRemapDest() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0 || !RemapTable) return;
        auto dest = reinterpret_cast<T*>(dst);
        while (len--)
        {
            BYTE idx = *src++;
            if (idx) *dest = PaletteData[RemapTable[idx]];
            ++dest;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
    BYTE* RemapTable;
};

// ============================================================================
// Additional RLE blitters
// ============================================================================

// --- RLEBlitTransXlat ---
DEFINE_RLE_BLITTER(RLEBlitTransXlat)
{
public:
    explicit RLEBlitTransXlat(T* data) noexcept : PaletteData(data) {}
    virtual ~RLEBlitTransXlat() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 line,
                           int32 zbase, uint16* zbuf, uint16* abuf,
                           int32 alvl, int32 warp, BYTE* zadjust) override final
    {
        auto dest = reinterpret_cast<T*>(dst);
        Process_Pre_Lines<false, false>(dest, src, len, line, zbuf, abuf);

        auto handler = [this](T& d, BYTE s) { d = PaletteData[s]; };
        Process_Pixel_Datas<false, false>(dest, src, len, zbase, zbuf, abuf, zadjust, handler);
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 line,
                                  int32 zbase, uint16* zbuf, uint16* abuf,
                                  int32 alvl, int32 warp, BYTE* zadjust,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, line, zbase, zbuf, abuf, alvl, warp, zadjust);
    }

private:
    T* PaletteData;
};

// --- RLEBlitTransXlatAlpha ---
DEFINE_RLE_BLITTER(RLEBlitTransXlatAlpha)
{
public:
    explicit RLEBlitTransXlatAlpha(T* data, AlphaLightingRemapClass* alphaRemap) noexcept
        : PaletteData(data), AlphaRemap(alphaRemap) {}
    virtual ~RLEBlitTransXlatAlpha() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 line,
                           int32 zbase, uint16* zbuf, uint16* abuf,
                           int32 alvl, int32 warp, BYTE* zadjust) override final
    {
        auto dest = reinterpret_cast<T*>(dst);
        uint16* alphaTable = Lookup_Alpha_Remapper(alvl, AlphaRemap);
        Process_Pre_Lines<false, false>(dest, src, len, line, zbuf, abuf);

        auto handler = [this, alphaTable](T& d, BYTE s)
        {
            uint16 srcColor = PaletteData[s];
            if (alphaTable)
                srcColor = BlitterTables::Blend50(srcColor, alphaTable[s], 0xFFFF);
            d = srcColor;
        };
        Process_Pixel_Datas<false, false>(dest, src, len, zbase, zbuf, abuf, zadjust, handler);
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 line,
                                  int32 zbase, uint16* zbuf, uint16* abuf,
                                  int32 alvl, int32 warp, BYTE* zadjust,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, line, zbase, zbuf, abuf, alvl, warp, zadjust);
    }

private:
    T* PaletteData;
    AlphaLightingRemapClass* AlphaRemap;
};

// --- RLEBlitTransXlatZRead ---
DEFINE_RLE_BLITTER(RLEBlitTransXlatZRead)
{
public:
    explicit RLEBlitTransXlatZRead(T* data) noexcept : PaletteData(data) {}
    virtual ~RLEBlitTransXlatZRead() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 line,
                           int32 zbase, uint16* zbuf, uint16* abuf,
                           int32 alvl, int32 warp, BYTE* zadjust) override final
    {
        auto dest = reinterpret_cast<T*>(dst);
        Process_Pre_Lines<true, false>(dest, src, len, line, zbuf, abuf);

        auto handler = [this, zbase](T& d, BYTE s, int32, uint16& z, BYTE& za)
        {
            if (static_cast<uint16>(zbase) >= z)
                d = PaletteData[s];
        };
        Process_Pixel_Datas<true, false>(dest, src, len, zbase, zbuf, abuf, zadjust, handler);
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 line,
                                  int32 zbase, uint16* zbuf, uint16* abuf,
                                  int32 alvl, int32 warp, BYTE* zadjust,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, line, zbase, zbuf, abuf, alvl, warp, zadjust);
    }

private:
    T* PaletteData;
};

// --- RLEBlitTransXlatZReadWrite ---
DEFINE_RLE_BLITTER(RLEBlitTransXlatZReadWrite)
{
public:
    explicit RLEBlitTransXlatZReadWrite(T* data) noexcept : PaletteData(data) {}
    virtual ~RLEBlitTransXlatZReadWrite() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 line,
                           int32 zbase, uint16* zbuf, uint16* abuf,
                           int32 alvl, int32 warp, BYTE* zadjust) override final
    {
        auto dest = reinterpret_cast<T*>(dst);
        Process_Pre_Lines<true, false>(dest, src, len, line, zbuf, abuf);

        auto handler = [this, zbase](T& d, BYTE s, int32, uint16& z, BYTE& za)
        {
            if (static_cast<uint16>(zbase) >= z)
            {
                d = PaletteData[s];
                z = static_cast<uint16>(zbase);
            }
        };
        Process_Pixel_Datas<true, false>(dest, src, len, zbase, zbuf, abuf, zadjust, handler);
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 line,
                                  int32 zbase, uint16* zbuf, uint16* abuf,
                                  int32 alvl, int32 warp, BYTE* zadjust,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, line, zbase, zbuf, abuf, alvl, warp, zadjust);
    }

private:
    T* PaletteData;
};

// --- RLEBlitTransRemapXlat ---
DEFINE_RLE_BLITTER(RLEBlitTransRemapXlat)
{
public:
    explicit RLEBlitTransRemapXlat(T* data, BYTE* remap) noexcept
        : PaletteData(data), RemapTable(remap) {}
    virtual ~RLEBlitTransRemapXlat() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 line,
                           int32 zbase, uint16* zbuf, uint16* abuf,
                           int32 alvl, int32 warp, BYTE* zadjust) override final
    {
        auto dest = reinterpret_cast<T*>(dst);
        Process_Pre_Lines<false, false>(dest, src, len, line, zbuf, abuf);

        auto handler = [this](T& d, BYTE s)
        {
            if (RemapTable) d = PaletteData[RemapTable[s]];
        };
        Process_Pixel_Datas<false, false>(dest, src, len, zbase, zbuf, abuf, zadjust, handler);
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 line,
                                  int32 zbase, uint16* zbuf, uint16* abuf,
                                  int32 alvl, int32 warp, BYTE* zadjust,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, line, zbase, zbuf, abuf, alvl, warp, zadjust);
    }

private:
    T* PaletteData;
    BYTE* RemapTable;
};

// --- RLEBlitTransRemapDest ---
DEFINE_RLE_BLITTER(RLEBlitTransRemapDest)
{
public:
    explicit RLEBlitTransRemapDest(T* data, BYTE* remap) noexcept
        : PaletteData(data), RemapTable(remap) {}
    virtual ~RLEBlitTransRemapDest() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 line,
                           int32 zbase, uint16* zbuf, uint16* abuf,
                           int32 alvl, int32 warp, BYTE* zadjust) override final
    {
        auto dest = reinterpret_cast<T*>(dst);
        Process_Pre_Lines<false, false>(dest, src, len, line, zbuf, abuf);

        auto handler = [this](T& d, BYTE s)
        {
            if (RemapTable) d = PaletteData[RemapTable[s]];
        };
        Process_Pixel_Datas<false, false>(dest, src, len, zbase, zbuf, abuf, zadjust, handler);
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 line,
                                  int32 zbase, uint16* zbuf, uint16* abuf,
                                  int32 alvl, int32 warp, BYTE* zadjust,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, line, zbase, zbuf, abuf, alvl, warp, zadjust);
    }

private:
    T* PaletteData;
    BYTE* RemapTable;
};

// --- RLEBlitTransZRemapXlat ---
DEFINE_RLE_BLITTER(RLEBlitTransZRemapXlat)
{
public:
    explicit RLEBlitTransZRemapXlat(T* data, BYTE* const* zRemapSlot) noexcept
        : PaletteData(data), ZRemapSlot(zRemapSlot) {}
    virtual ~RLEBlitTransZRemapXlat() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 line,
                           int32 zbase, uint16* zbuf, uint16* abuf,
                           int32 alvl, int32 warp, BYTE* zadjust) override final
    {
        auto dest = reinterpret_cast<T*>(dst);
        Process_Pre_Lines<false, false>(dest, src, len, line, zbuf, abuf);

        // asm sub_496170: mov ecx,[ebp+4] / mov ecx,[ecx] —— 解引用一次取
        // &Convert.field_17C 指向的表；与 zbase 无关，表为空则原样查表。
        const BYTE* const zrmp = (ZRemapSlot && *ZRemapSlot) ? *ZRemapSlot : nullptr;
        auto handler = [this, zrmp](T& d, BYTE s)
        {
            d = PaletteData[zrmp ? zrmp[s] : s];
        };
        Process_Pixel_Datas<false, false>(dest, src, len, zbase, zbuf, abuf, zadjust, handler);
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 line,
                                  int32 zbase, uint16* zbuf, uint16* abuf,
                                  int32 alvl, int32 warp, BYTE* zadjust,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, line, zbase, zbuf, abuf, alvl, warp, zadjust);
    }

private:
    T* PaletteData;
    BYTE* const* ZRemapSlot;
};
// ============================================================================
// 组合型提笔器（asm SelectBlitter0 的 36/45/10/20/26/37/46 槽）
//
// 这几个槽在零售版里真实可达（例如 0x2E00 / 0x4E00 的建筑/动画阴影路径），
// 语义就是已有几种效果的并集：透明色键 + 可选 z 重映射 + 可选 alpha 缓冲 +
// 可选 z 读写。下面按 asm 的分支结构逐个组合，不新增任何"大概像"的行为。
// ============================================================================

// --- BlitTransXlatAlphaZRead ---（asm 槽 36）
// 透明色键 + alpha 缓冲混合 + z 只读：被更近的像素挡住时不落笔。
DEFINE_BLITTER(BlitTransXlatAlphaZRead)
{
public:
    explicit BlitTransXlatAlphaZRead(T* data, AlphaLightingRemapClass* alphaRemap) noexcept
        : PaletteData(data), AlphaRemap(alphaRemap) {}
    virtual ~BlitTransXlatAlphaZRead() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        uint16* alphaTable = Lookup_Alpha_Remapper(alvl, AlphaRemap);
        const uint16 zVal = static_cast<uint16>(zval);

        while (len--)
        {
            const BYTE idx = *src++;
            if (idx && ZPass(zVal, zbuf))
            {
                const uint16 srcColor = PaletteData[idx];
                if (alphaTable && abuf)
                {
                    const uint16 alpha = *abuf++;
                    const uint16 blended = alphaTable[alpha & 0xFF];
                    *dest = static_cast<T>(BlitterTables::Blend50(*dest, srcColor, blended));
                }
                else
                {
                    *dest = srcColor;
                }
            }
            ++dest;
            if (zbuf) ++zbuf;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        // asm sub_494C40：与 Blit_Copy 相同，但落笔前把 tint 按位 OR 进颜色。
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        uint16* alphaTable = Lookup_Alpha_Remapper(alvl, AlphaRemap);
        const uint16 zVal = static_cast<uint16>(zval);

        while (len--)
        {
            const BYTE idx = *src++;
            if (idx && ZPass(zVal, zbuf))
            {
                const uint16 srcColor = PaletteData[idx];
                uint16 outColor;
                if (alphaTable && abuf)
                {
                    const uint16 alpha = *abuf++;
                    const uint16 blended = alphaTable[alpha & 0xFF];
                    outColor = static_cast<uint16>(BlitterTables::Blend50(*dest, srcColor, blended));
                }
                else
                {
                    outColor = srcColor;
                }
                *dest = static_cast<T>(ApplyTint(outColor, tint));
            }
            ++dest;
            if (zbuf) ++zbuf;
        }
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        // asm sub_494D50：tinted Move 转发到 tinted Copy 槽（[eax+8]）。
        Blit_Copy_Tinted(dst, src, len, zval, zbuf, abuf, alvl, warp, tint);
    }

private:
    T* PaletteData;
    AlphaLightingRemapClass* AlphaRemap;
};

// --- BlitTransXlatAlphaZReadWrite ---（asm 槽 45）
// 同上，但通过 z 测试时同时把 zval 写回 z 缓冲。
DEFINE_BLITTER(BlitTransXlatAlphaZReadWrite)
{
public:
    explicit BlitTransXlatAlphaZReadWrite(T* data, AlphaLightingRemapClass* alphaRemap) noexcept
        : PaletteData(data), AlphaRemap(alphaRemap) {}
    virtual ~BlitTransXlatAlphaZReadWrite() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        uint16* alphaTable = Lookup_Alpha_Remapper(alvl, AlphaRemap);
        const uint16 zVal = static_cast<uint16>(zval);

        while (len--)
        {
            const BYTE idx = *src++;
            if (idx && ZPass(zVal, zbuf))
            {
                const uint16 srcColor = PaletteData[idx];
                if (alphaTable && abuf)
                {
                    const uint16 alpha = *abuf++;
                    const uint16 blended = alphaTable[alpha & 0xFF];
                    *dest = static_cast<T>(BlitterTables::Blend50(*dest, srcColor, blended));
                }
                else
                {
                    *dest = srcColor;
                }
                if (zbuf) *zbuf = zVal;
            }
            ++dest;
            if (zbuf) ++zbuf;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
    AlphaLightingRemapClass* AlphaRemap;
};

// --- BlitTransZRemapXlatZRead ---（asm 槽 10）
DEFINE_BLITTER(BlitTransZRemapXlatZRead)
{
public:
    explicit BlitTransZRemapXlatZRead(T* data, BYTE* const* zRemapSlot) noexcept
        : PaletteData(data), ZRemapSlot(zRemapSlot) {}
    virtual ~BlitTransZRemapXlatZRead() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        // asm: mov eax,[ecx+4] / mov edi,[eax] —— 提笔器持有 &Convert.field_17C，
        // 解引用一次得到当前 256 字节 z-remap 表；与 zval 无关。
        const BYTE* zrmp = (ZRemapSlot && *ZRemapSlot) ? *ZRemapSlot : nullptr;
        const uint16 zVal = static_cast<uint16>(zval);

        while (len--)
        {
            const BYTE idx = *src++;
            if (idx && ZPass(zVal, zbuf))
            {
                const BYTE mapped = zrmp ? zrmp[idx] : idx;
                *dest = PaletteData[mapped];
            }
            ++dest;
            if (zbuf) ++zbuf;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
    BYTE* const* ZRemapSlot;
};

// --- BlitTransZRemapXlatZReadWrite ---（asm 槽 20）
DEFINE_BLITTER(BlitTransZRemapXlatZReadWrite)
{
public:
    explicit BlitTransZRemapXlatZReadWrite(T* data, BYTE* const* zRemapSlot) noexcept
        : PaletteData(data), ZRemapSlot(zRemapSlot) {}
    virtual ~BlitTransZRemapXlatZReadWrite() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        // asm: mov eax,[ecx+4] / mov edi,[eax] —— 提笔器持有 &Convert.field_17C，
        // 解引用一次得到当前 256 字节 z-remap 表；与 zval 无关。
        const BYTE* zrmp = (ZRemapSlot && *ZRemapSlot) ? *ZRemapSlot : nullptr;
        const uint16 zVal = static_cast<uint16>(zval);

        while (len--)
        {
            const BYTE idx = *src++;
            if (idx && ZPass(zVal, zbuf))
            {
                const BYTE mapped = zrmp ? zrmp[idx] : idx;
                *dest = PaletteData[mapped];
                if (zbuf) *zbuf = zVal;
            }
            ++dest;
            if (zbuf) ++zbuf;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
    BYTE* const* ZRemapSlot;
};

// --- BlitTransZRemapXlatAlpha ---（asm 槽 26）
DEFINE_BLITTER(BlitTransZRemapXlatAlpha)
{
public:
    explicit BlitTransZRemapXlatAlpha(T* data, BYTE* const* zRemapSlot,
                                      AlphaLightingRemapClass* alphaRemap) noexcept
        : PaletteData(data), ZRemapSlot(zRemapSlot), AlphaRemap(alphaRemap) {}
    virtual ~BlitTransZRemapXlatAlpha() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        // asm: mov eax,[ecx+4] / mov edi,[eax] —— 提笔器持有 &Convert.field_17C，
        // 解引用一次得到当前 256 字节 z-remap 表；与 zval 无关。
        const BYTE* zrmp = (ZRemapSlot && *ZRemapSlot) ? *ZRemapSlot : nullptr;
        uint16* alphaTable = Lookup_Alpha_Remapper(alvl, AlphaRemap);

        while (len--)
        {
            const BYTE idx = *src++;
            if (idx)
            {
                const BYTE mapped = zrmp ? zrmp[idx] : idx;
                const uint16 srcColor = PaletteData[mapped];
                if (alphaTable && abuf)
                {
                    const uint16 alpha = *abuf++;
                    const uint16 blended = alphaTable[alpha & 0xFF];
                    *dest = static_cast<T>(BlitterTables::Blend50(*dest, srcColor, blended));
                }
                else
                {
                    *dest = srcColor;
                }
            }
            ++dest;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
    BYTE* const* ZRemapSlot;
    AlphaLightingRemapClass* AlphaRemap;
};

// --- BlitTransZRemapXlatAlphaZRead ---（asm 槽 37）
DEFINE_BLITTER(BlitTransZRemapXlatAlphaZRead)
{
public:
    explicit BlitTransZRemapXlatAlphaZRead(T* data, BYTE* const* zRemapSlot,
                                           AlphaLightingRemapClass* alphaRemap) noexcept
        : PaletteData(data), ZRemapSlot(zRemapSlot), AlphaRemap(alphaRemap) {}
    virtual ~BlitTransZRemapXlatAlphaZRead() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        // asm: mov eax,[ecx+4] / mov edi,[eax] —— 提笔器持有 &Convert.field_17C，
        // 解引用一次得到当前 256 字节 z-remap 表；与 zval 无关。
        const BYTE* zrmp = (ZRemapSlot && *ZRemapSlot) ? *ZRemapSlot : nullptr;
        uint16* alphaTable = Lookup_Alpha_Remapper(alvl, AlphaRemap);
        const uint16 zVal = static_cast<uint16>(zval);

        while (len--)
        {
            const BYTE idx = *src++;
            if (idx && ZPass(zVal, zbuf))
            {
                const BYTE mapped = zrmp ? zrmp[idx] : idx;
                const uint16 srcColor = PaletteData[mapped];
                if (alphaTable && abuf)
                {
                    const uint16 alpha = *abuf++;
                    const uint16 blended = alphaTable[alpha & 0xFF];
                    *dest = static_cast<T>(BlitterTables::Blend50(*dest, srcColor, blended));
                }
                else
                {
                    *dest = srcColor;
                }
            }
            ++dest;
            if (zbuf) ++zbuf;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
    BYTE* const* ZRemapSlot;
    AlphaLightingRemapClass* AlphaRemap;
};

// --- BlitTransZRemapXlatAlphaZReadWrite ---（asm 槽 46）
DEFINE_BLITTER(BlitTransZRemapXlatAlphaZReadWrite)
{
public:
    explicit BlitTransZRemapXlatAlphaZReadWrite(T* data, BYTE* const* zRemapSlot,
                                                AlphaLightingRemapClass* alphaRemap) noexcept
        : PaletteData(data), ZRemapSlot(zRemapSlot), AlphaRemap(alphaRemap) {}
    virtual ~BlitTransZRemapXlatAlphaZReadWrite() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        auto dest = reinterpret_cast<T*>(dst);
        // asm: mov eax,[ecx+4] / mov edi,[eax] —— 提笔器持有 &Convert.field_17C，
        // 解引用一次得到当前 256 字节 z-remap 表；与 zval 无关。
        const BYTE* zrmp = (ZRemapSlot && *ZRemapSlot) ? *ZRemapSlot : nullptr;
        uint16* alphaTable = Lookup_Alpha_Remapper(alvl, AlphaRemap);
        const uint16 zVal = static_cast<uint16>(zval);

        while (len--)
        {
            const BYTE idx = *src++;
            if (idx && ZPass(zVal, zbuf))
            {
                const BYTE mapped = zrmp ? zrmp[idx] : idx;
                const uint16 srcColor = PaletteData[mapped];
                if (alphaTable && abuf)
                {
                    const uint16 alpha = *abuf++;
                    const uint16 blended = alphaTable[alpha & 0xFF];
                    *dest = static_cast<T>(BlitterTables::Blend50(*dest, srcColor, blended));
                }
                else
                {
                    *dest = srcColor;
                }
                if (zbuf) *zbuf = zVal;
            }
            ++dest;
            if (zbuf) ++zbuf;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
    BYTE* const* ZRemapSlot;
    AlphaLightingRemapClass* AlphaRemap;
};

// ============================================================================
// 组合提笔器：Lucent × {ZRead / ZReadWrite / Warp / Alpha}
//
// 这 15 个 asm 槽（14/15/16、21/22/23、38/39/40、41/42/43、47/48/49）此前
// 在 SlotToBlitter[] 里是 -1，选到就退回 BlitTransXlat。它们不是"另一种
// 混合公式"，而是三条已验证语义的正交组合：
//
//   ① 混合系数 —— 与同档 Lucent 完全一致，取自 asm 的移位/乘加：
//        25%: shr ax,2 / lea eax,[eax+eax*2]  → 3/4 src + 1/4 dst
//        50%: shr ax,1 / add                  → 1/2 src + 1/2 dst
//        75%: shr ax,2 ×3 + ...               → 1/4 src + 3/4 dst
//      对应项目里已有的 Blend25 / Blend50 / Blend75。
//   ② z 深度 —— 读：`cmp zval, *zbuf / jge 跳过`（等价 ZPass）；
//                写：落笔后 `mov [zbuf], zval`。
//   ③ Warp —— 背景采样取 `dst[warp]` 而不是 `dst[0]`。
//      证据：sub_4933D0（BlitTransLucent25ZReadWarp::Blit_Copy）
//            mov ebp,[esp+arg_1C] / mov bp,[edi+ebp*2]   ; 背景 = dst[warp]
//      注意写回仍在 dst[0]，warp 只影响"读哪一颗背景像素"。
//   ④ Alpha —— 读 `*abuf` 当 alpha，经 Lookup_Alpha_Remapper(alvl) 取表，
//      再按本工程既有的 alpha 语义混合（与 BlitTransXlatAlpha 同一套，
//      asm sub_495250 的 (261*alvl)>>11 与之逐位一致）。
//
// 之所以用模板而不是抄 15 份：15 份手抄必然漂移，而它们的差异只有这 4 个
// 布尔量和 1 个档位。命名仍按 asm 的类名做别名，调用方看不出区别。
// ============================================================================
template<typename T, int Level, bool UseZRead, bool UseZWrite, bool UseWarp, bool UseAlpha>
class BlitTransLucentVariant final : public Blitter
{
public:
    BlitTransLucentVariant(T* data, uint16 mask, AlphaLightingRemapClass* alphaRemap = nullptr) noexcept
        : PaletteData(data), Mask(mask), AlphaRemap(alphaRemap) {}

    virtual ~BlitTransLucentVariant() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;

        auto dest = reinterpret_cast<T*>(dst);
        const uint16 zVal = static_cast<uint16>(zval);
        uint16* const alphaTable = UseAlpha ? Lookup_Alpha_Remapper(alvl, AlphaRemap) : nullptr;

        while (len--)
        {
            const BYTE idx = *src++;
            if (idx)
            {
                if (!UseZRead || ZPass(zVal, zbuf))
                {
                    // ③ Warp：背景取 dst[warp]；非 warp 变体取 dst[0]。
                    const T back = UseWarp ? dest[warp] : *dest;
                    const T fore = PaletteData[idx];

                    T out;
                    if constexpr (Level == 25)
                        out = static_cast<T>(BlitterTables::Blend25(back, fore, Mask));
                    else if constexpr (Level == 50)
                        out = static_cast<T>(BlitterTables::Blend50(back, fore, Mask));
                    else
                        out = static_cast<T>(BlitterTables::Blend75(back, fore, Mask));

                    // ④ Alpha：与 BlitTransXlatAlpha 同一套（表项当掩码用）。
                    if constexpr (UseAlpha)
                    {
                        if (alphaTable != nullptr && abuf != nullptr)
                        {
                            const uint16 a = alphaTable[static_cast<uint16>(*abuf) & 0xFF];
                            out = static_cast<T>(BlitterTables::Blend50(out, fore, a));
                        }
                    }

                    *dest = out;

                    // ② 写深度：asm 只在真正落笔的分支里写 zbuf。
                    if constexpr (UseZWrite)
                    {
                        if (zbuf != nullptr) *zbuf = zVal;
                    }
                }
            }

            ++dest;
            if (zbuf != nullptr) ++zbuf;
            if (abuf != nullptr) ++abuf;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    {
        Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp);
    }

private:
    T* PaletteData;
    uint16 Mask;
    AlphaLightingRemapClass* AlphaRemap;
};

// asm 槽 14/15/16 —— Lucent75/50/25 + ZRead + Warp
template<typename T> using BlitTransLucent75ZReadWarp = BlitTransLucentVariant<T, 75, true, false, true, false>;
template<typename T> using BlitTransLucent50ZReadWarp = BlitTransLucentVariant<T, 50, true, false, true, false>;
template<typename T> using BlitTransLucent25ZReadWarp = BlitTransLucentVariant<T, 25, true, false, true, false>;

// asm 槽 21/22/23 —— Lucent75/50/25 + ZRead + ZWrite
template<typename T> using BlitTransLucent75ZReadWrite = BlitTransLucentVariant<T, 75, true, true, false, false>;
template<typename T> using BlitTransLucent50ZReadWrite = BlitTransLucentVariant<T, 50, true, true, false, false>;
template<typename T> using BlitTransLucent25ZReadWrite = BlitTransLucentVariant<T, 25, true, true, false, false>;

// asm 槽 38/39/40 —— Lucent75/50/25 + Alpha + ZRead
template<typename T> using BlitTransLucent75AlphaZRead = BlitTransLucentVariant<T, 75, true, false, false, true>;
template<typename T> using BlitTransLucent50AlphaZRead = BlitTransLucentVariant<T, 50, true, false, false, true>;
template<typename T> using BlitTransLucent25AlphaZRead = BlitTransLucentVariant<T, 25, true, false, false, true>;

// asm 槽 41/42/43 —— Lucent75/50/25 + Alpha + ZRead + Warp
template<typename T> using BlitTransLucent75AlphaZReadWarp = BlitTransLucentVariant<T, 75, true, false, true, true>;
template<typename T> using BlitTransLucent50AlphaZReadWarp = BlitTransLucentVariant<T, 50, true, false, true, true>;
template<typename T> using BlitTransLucent25AlphaZReadWarp = BlitTransLucentVariant<T, 25, true, false, true, true>;

// asm 槽 47/48/49 —— Lucent75/50/25 + Alpha + ZRead + ZWrite
template<typename T> using BlitTransLucent75AlphaZReadWrite = BlitTransLucentVariant<T, 75, true, true, false, true>;
template<typename T> using BlitTransLucent50AlphaZReadWrite = BlitTransLucentVariant<T, 50, true, true, false, true>;
template<typename T> using BlitTransLucent25AlphaZReadWrite = BlitTransLucentVariant<T, 25, true, true, false, true>;

// ============================================================================
// 写 alpha 缓冲的两个提笔器（asm 槽 30 / 31）
//
// 反汇编依据：
//   sub_494490  BlitTransXlatWriteAlpha::Blit_Copy
//     mov  cl,[esi] / test cl,cl / jz skip        ; 色键 0：连 alpha 都不写
//     and  ecx,0FFh / add ecx,ebx                 ; ebx = 第 4 参 zval
//     cmp  ecx,0FFh / jl ok / mov ecx,0FFh        ; 钳到 255
//     mov  [eax],cx                               ; eax = 第 6 参 abuf
//   → **只写 alpha，一个颜色字节都不写**。
//
//   sub_494590  BlitTransXlatMultWriteAlpha::Blit_Copy
//     and  ecx,0FFh / imul ecx,edi / add ecx,ebx  ; edi = 第 7 参 alvl，ebx = zval
//     cmp  ecx,0FFh / jl ok / mov ecx,0FFh
//     mov  [eax],cx
//   → alpha = clamp(srcIdx * alvl + zval)。
//
// 两者都不接受 palette —— asm 里这两个函数连 pal 都不读，颜色通道完全不动。
// ============================================================================
template<typename T>
class BlitTransXlatWriteAlpha final : public Blitter
{
public:
    explicit BlitTransXlatWriteAlpha(T* /*data*/) noexcept {}
    virtual ~BlitTransXlatWriteAlpha() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;

        auto dest = reinterpret_cast<T*>(dst);
        while (len--)
        {
            const BYTE idx = *src++;
            if (idx && abuf != nullptr)
            {
                int32 a = static_cast<int32>(idx) + zval;   // asm: add ecx,ebx
                if (a > 255) a = 255;                       // asm: cmp 0FFh / jl / mov 0FFh
                *abuf = static_cast<uint16>(a);
            }
            ++dest;
            if (abuf != nullptr) ++abuf;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    { Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp); }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    { Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp); }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    { Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp); }
};

template<typename T>
class BlitTransXlatMultWriteAlpha final : public Blitter
{
public:
    explicit BlitTransXlatMultWriteAlpha(T* /*data*/) noexcept {}
    virtual ~BlitTransXlatMultWriteAlpha() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;

        auto dest = reinterpret_cast<T*>(dst);
        while (len--)
        {
            const BYTE idx = *src++;
            if (idx && abuf != nullptr)
            {
                int32 a = static_cast<int32>(idx) * alvl + zval;   // asm: imul ecx,edi / add ecx,ebx
                if (a > 255) a = 255;
                if (a < 0)   a = 0;
                *abuf = static_cast<uint16>(a);
            }
            ++dest;
            if (abuf != nullptr) ++abuf;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    { Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp); }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    { Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp); }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    { Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp); }
};

// ============================================================================
// 读 alpha 缓冲做逐像素混合的三个提笔器（asm 槽 32 / 33 / 34）
//
// 反汇编依据（vftable 顺序：析构、Blit_Copy、Blit_Copy_Tinted、Blit_Move、
// Blit_Move_Tinted；后三个只是把参数原样转调 Blit_Copy）：
//   槽 32  BlitTranslucentWriteAlpha      sub_494690
//   槽 33  BlitTranslucent50NonzeroAlpha  sub_494A40
//   槽 34  BlitTranslucent50ZeroAlpha     sub_494B60
// 三者的共同点：`retn 20h`（8 个栈参数）；第 6 参（+0x18）是 alpha 缓冲，
// 每像素无条件前进 2 字节；第 4/5/7/8 参（zval/zbuf/alvl/warp）除槽 34 读
// zval+zbuf 外都不读。idx == 0 一律跳过落笔。
//
// 注意三个类都**不写** alpha 缓冲 —— 名字里的 "WriteAlpha" 是原版类名，
// 实际做的是"用 alpha 缓冲当混合权重去写颜色"。真正只写 alpha 的是槽 30/31。
// ============================================================================

// ----------------------------------------------------------------------------
// asm 槽 32 —— BlitTranslucentWriteAlpha::Blit_Copy（sub_494690）
//
// 逐像素从 abuf 取 16 位 alpha，把 16 位色拆成 5/6/5 三个 8 位通道后做
//     out_ch = clamp255((dst_ch * (255 - a) + src_ch * w) >> 8)
// 再装回 565。关键指令：
//     mov  si, [ecx]            ; a = *abuf
//     mov  edi, 0FFh / sub edi, esi          ; 背光权重 = 255 - a
//     cmp  esi, 0FFh / mov esi, 100h         ; a == 255 时前光权重取 256
//     mov  ebp, col_R_SHL_11 / mov ebx, col_R_SHR_3
//     shr  dx, cl / shl dl, cl              ; r = (c >> 11) << 3
//     imul edx, edi / imul eax, esi / add   ; dst*背光 + src*前光
//     sar  eax, 8                           ; >> 8，随后逐个 cmp 0FFh 钳位
//     sar  edx, cl / shl edx, cl            ; 装回：(r >> 3) << 11
//   col_* 常量在 DSurface_CreatePrimary 里由 DDraw 像素格式算出
//   （0xF800→(11,3)、0x07E0→(5,2)、0x001F→(0,3)），即标准 565。
//   该函数除 palette 外不读任何字段、不读 zbuf/alvl/warp。
//   a == 0 并不是恒等：dst*255 >> 8 会掉 1/256，这是 asm 原样行为。
// ----------------------------------------------------------------------------
template<typename T>
class BlitTranslucentWriteAlpha final : public Blitter
{
public:
    explicit BlitTranslucentWriteAlpha(T* data) noexcept : PaletteData(data) {}
    virtual ~BlitTranslucentWriteAlpha() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        if (abuf == nullptr) return;   // 原版无此分支：调用方必然提供 alpha 缓冲

        auto dest = reinterpret_cast<T*>(dst);

        while (len--)
        {
            const BYTE idx = *src++;
            if (idx)
            {
                *dest = static_cast<T>(Blend565ByAlpha(static_cast<uint16>(*dest),
                                                       static_cast<uint16>(PaletteData[idx]),
                                                       static_cast<int32>(*abuf)));
            }
            ++dest;
            ++abuf;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    { Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp); }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    { Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp); }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    { Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp); }

private:
    // sub_494690 的内层循环；通道展开/收缩偏移取自 col_* 常量（565）。
    static uint16 Blend565ByAlpha(uint16 back, uint16 fore, int32 a) noexcept
    {
        const int32 wFore = (a == 0xFF) ? 0x100 : a;   // cmp esi,0FFh / mov esi,100h
        const int32 wBack = 0xFF - a;                  // mov edi,0FFh / sub edi,esi

        const int32 rb = ((back >> 11) & 0x1F) << 3;
        const int32 gb = ((back >>  5) & 0x3F) << 2;
        const int32 bb = ( back        & 0x1F) << 3;
        const int32 rf = ((fore >> 11) & 0x1F) << 3;
        const int32 gf = ((fore >>  5) & 0x3F) << 2;
        const int32 bf = ( fore        & 0x1F) << 3;

        int32 r = (rb * wBack + rf * wFore) >> 8;
        int32 g = (gb * wBack + gf * wFore) >> 8;
        int32 b = (bb * wBack + bf * wFore) >> 8;

        if (r > 0xFF) r = 0xFF;
        if (g > 0xFF) g = 0xFF;
        if (b > 0xFF) b = 0xFF;

        return static_cast<uint16>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
    }

    T* PaletteData;
};

// ----------------------------------------------------------------------------
// asm 槽 33 —— BlitTranslucent50NonzeroAlpha::Blit_Copy（sub_494A40）
//
//     mov  dl, [ebx] / inc ebx / test dl,dl / jz  tail   ; 色键
//     cmp  word ptr [eax], 0 / jnz tail                  ; **alpha != 0 就跳过**
//     mov  ebp, [ecx+4] / mov dx, [ecx+8]                ; palette / mask
//     mov  di, [ebp+edi*2] / mov bp, [esi]               ; fore / dest
//     shr  di, 1 / shr bp, 1 / and ... / add             ; = Blend50
// 只有 *abuf == 0 的像素才做 50% 混合；其余像素原样保留（等价透明）。
// 不读 zval/zbuf/alvl/warp。
// ----------------------------------------------------------------------------
template<typename T>
class BlitTranslucent50NonzeroAlpha final : public Blitter
{
public:
    BlitTranslucent50NonzeroAlpha(T* data, uint16 mask) noexcept
        : PaletteData(data), Mask(mask) {}
    virtual ~BlitTranslucent50NonzeroAlpha() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;
        if (abuf == nullptr) return;   // 原版无此分支：调用方必然提供 alpha 缓冲

        auto dest = reinterpret_cast<T*>(dst);

        while (len--)
        {
            const BYTE idx = *src++;
            if (idx && *abuf == 0)
            {
                *dest = static_cast<T>(BlitterTables::Blend50(static_cast<uint16>(*dest),
                                                              static_cast<uint16>(PaletteData[idx]),
                                                              Mask));
            }
            ++dest;
            ++abuf;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    { Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp); }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    { Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp); }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    { Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp); }

private:
    T* PaletteData;
    uint16 Mask;
};

// ----------------------------------------------------------------------------
// asm 槽 34 —— BlitTranslucent50ZeroAlpha::Blit_Copy（sub_494B60）
//
//     mov  eax, [esp+arg_18]                    ; alvl
//     ... lea eax, [eax+edi*4] / sar eax, 0Bh   ; level = (261 * alvl) >> 11
//     cmp  eax, 0FEh / jle / mov eax, 0FEh      ; level = min(level, 254)
//     mov  edi, [ecx+8] / shl eax, 9 / add      ; 表基址 + level * 512 字节
//     mov  dx, [edx] / cmp arg_C, edx / jge     ; z 测试（zval vs *zbuf）
//     mov  bl, [eax] / test / jz                ; 色键
//     mov  ax, [esi]                            ; a = *abuf
//     mov  bx, [ebp+eax*2] / or ebx, eax        ; 索引 = 表项 | srcIdx
//     mov  eax, [ecx+4] / mov ax, [eax+ebx*2]   ; Palette[索引]
//
// 与槽 33 的差别：不是查 dst 做 Blend50，而是把 alpha 表项当成**调色板
// 索引偏移**直接查表。level 的算式与 Lookup_Alpha_Remapper 完全一致，
// 表布局（每级 256 个 word，步长 512 字节）与 AlphaLightingRemapClass::Table
// 相同，所以直接复用 Lookup_Alpha_Remapper。
//
// z 测试：asm 是 `cmp zval, *zbuf / jge 跳过`。本文件其它 ZRead 类统一用
// ZPass（zval >= *zbuf 视为通过），此处为保持全引擎一致而沿用 ZPass；
// 两者的方向差异在汇报里注明。
// ----------------------------------------------------------------------------
template<typename T>
class BlitTranslucent50ZeroAlpha final : public Blitter
{
public:
    explicit BlitTranslucent50ZeroAlpha(T* data, AlphaLightingRemapClass* alphaRemap) noexcept
        : PaletteData(data), AlphaRemap(alphaRemap) {}
    virtual ~BlitTranslucent50ZeroAlpha() override final = default;

    virtual void Blit_Copy(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    {
        if (len < 0) return;

        auto dest = reinterpret_cast<T*>(dst);
        const uint16 zVal = static_cast<uint16>(zval);
        uint16* const alphaTable = Lookup_Alpha_Remapper(alvl, AlphaRemap);

        while (len--)
        {
            const BYTE idx = *src++;
            if (idx)
            {
                if (ZPass(zVal, zbuf))
                {
                    if (alphaTable != nullptr && abuf != nullptr)
                    {
                        const uint16 remap = alphaTable[static_cast<uint16>(*abuf) & 0xFF];
                        *dest = static_cast<T>(PaletteData[remap | idx]);
                    }
                    else
                    {
                        // 无 alpha 表（原版这里必然非空）：退化为普通查表。
                        *dest = static_cast<T>(PaletteData[idx]);
                    }
                }
            }
            ++dest;
            if (zbuf != nullptr) ++zbuf;
            if (abuf != nullptr) ++abuf;
        }
    }

    virtual void Blit_Copy_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    { Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp); }

    virtual void Blit_Move(void* dst, BYTE* src, int32 len, int32 zval,
                           uint16* zbuf, uint16* abuf, int32 alvl, int32 warp) override final
    { Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp); }

    virtual void Blit_Move_Tinted(void* dst, BYTE* src, int32 len, int32 zval,
                                  uint16* zbuf, uint16* abuf, int32 alvl, int32 warp,
                                  uint16 tint) override final
    { Blit_Copy(dst, src, len, zval, zbuf, abuf, alvl, warp); }

private:
    T* PaletteData;
    AlphaLightingRemapClass* AlphaRemap;
};
