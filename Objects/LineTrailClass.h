#pragma once

#include "../Core/Definitions.h"
#include "../Core/Macros.h"

// ============================================================================
// LineTrailClass - fading trail segments behind flying projectiles
//
// asm: LineTrailClass_SetDecrement (0x556B40) writes the per-frame fade step
// into [+8] of the trail state.  When the global dword_A8EB78 (the
// "slow-machine" detail flag) is clear the requested decrement is doubled so
// the trail burns twice as fast.
// ============================================================================
class LineTrailClass {
public:
    LineTrailClass() noexcept : Volume(0), Decrement(0), Color(0) {}

    // asm: LineTrailClass_SetDecrement
    //   eax = dword_A8EB78 ; test ; jnz keep
    //   shl eax, 1                 ; double the step on fast machines
    // keep:
    //   mov [ecx+8], eax
    static void SetDecrement(LineTrailClass* pTrail, int32 decrement);

    int32 Volume;       // asm +0x00: remaining trail life
    int32 Decrement;    // asm +0x08: fade step per frame
    int32 Color;        // trail color index
};

// Global detail flag consulted by SetDecrement (asm dword_A8EB78).
extern int32 g_LineTrailFastFlag;

// ============================================================================
// wp22: 尾迹登记表。asm 的 ObjectClass::Unlimbo 尾部按 artmd.ini 的
// UseLineTrail / LineTrailColorDecrement 为对象建一条尾迹；本树没有
// ObjectClass+0xA8 的嵌入字段，故用这张按对象索引的表承载同一状态，
// 由战术层每帧推进并按 Decrement 淡出。
// ============================================================================
class ObjectClass;
class Surface;
struct Point2D;

void AttachLineTrail(const ObjectClass* pOwner, int32 decrement,
                     const uint8* rgb, const CoordStruct& at);
void DetachLineTrail(const ObjectClass* pOwner);
void UpdateLineTrails();
void DrawLineTrails(Surface* pSrf, const Point2D& origin);
