#include "LineTrailClass.h"
#include "../Rendering/Surface.h"
#include "../Rendering/TacticalClass.h"
#include "../Abstract/ObjectClass.h"

#include <cstring>

// ============================================================================
// LineTrailClass globals
// ============================================================================
int32 g_LineTrailFastFlag = 0;    // asm: dword_A8EB78 (0 = fast machine)

// ============================================================================
// LineTrailClass_SetDecrement  (asm: LineTrailClass_SetDecrement, 0x556B40)
//
//   mov eax, dword_A8EB78
//   test eax, eax
//   mov eax, [esp+decrement]
//   jnz loc_556B5F
//   shl eax, 1                    ; fast path: twice the fade step
// loc_556B5F:
//   mov [ecx+8], eax              ; trail->Decrement = step
// ============================================================================
void LineTrailClass::SetDecrement(LineTrailClass* pTrail, int32 decrement)
{
    if (pTrail == nullptr)
        return;

    int32 step = decrement;
    if (g_LineTrailFastFlag == 0)          // asm: test eax,eax ; jnz keep
        step = decrement * 2;              // asm: shl eax, 1

    pTrail->Decrement = step;              // asm: mov [ecx+8], eax
}

// ============================================================================
// wp22: 尾迹登记表 —— Unlimbo 建表、Limbo 拆表、战术层推进与绘制。
// ============================================================================
namespace {

struct TrailEntry {
    const ObjectClass* Owner;
    LineTrailClass     Trail;
    uint8              RGB[3];
    CoordStruct        At;
};

TrailEntry g_Trails[256];
int32      g_TrailCount = 0;

TrailEntry* FindTrail(const ObjectClass* pOwner)
{
    for (int32 i = 0; i < g_TrailCount; ++i) {
        if (g_Trails[i].Owner == pOwner) return &g_Trails[i];
    }
    return nullptr;
}

} // namespace

void AttachLineTrail(const ObjectClass* pOwner, int32 decrement,
                     const uint8* rgb, const CoordStruct& at)
{
    if (pOwner == nullptr) return;
    TrailEntry* pEntry = FindTrail(pOwner);
    if (pEntry == nullptr) {
        if (g_TrailCount >= static_cast<int32>(sizeof(g_Trails) / sizeof(g_Trails[0]))) return;
        pEntry = &g_Trails[g_TrailCount++];
        pEntry->Owner = pOwner;
    }
    // asm: Unlimbo 尾部用 LineTrailColorDecrement 设淡出步长。
    LineTrailClass::SetDecrement(&pEntry->Trail, decrement);
    pEntry->Trail.Volume = 64;             // 一条尾迹的初始寿命（帧）
    pEntry->At = at;
    if (rgb != nullptr)
        std::memcpy(pEntry->RGB, rgb, sizeof(pEntry->RGB));
    else
        std::memset(pEntry->RGB, 0xFF, sizeof(pEntry->RGB));
}

void DetachLineTrail(const ObjectClass* pOwner)
{
    TrailEntry* pEntry = FindTrail(pOwner);
    if (pEntry == nullptr) return;
    const int32 idx = static_cast<int32>(pEntry - g_Trails);
    for (int32 i = idx + 1; i < g_TrailCount; ++i)
        g_Trails[i - 1] = g_Trails[i];
    --g_TrailCount;
}

void UpdateLineTrails()
{
    for (int32 i = 0; i < g_TrailCount; ++i) {
        LineTrailClass& trail = g_Trails[i].Trail;
        if (trail.Volume > 0) {
            trail.Volume -= trail.Decrement;   // 按 SetDecrement 算出的步长淡出
            if (trail.Volume < 0) trail.Volume = 0;
        }
    }
}

void DrawLineTrails(Surface* pSrf, const Point2D& origin)
{
    if (pSrf == nullptr || TacticalClass::Instance == nullptr) return;
    Rectangle clip(0, 0, pSrf->GetWidth(), pSrf->GetHeight());
    for (int32 i = 0; i < g_TrailCount; ++i) {
        const TrailEntry& e = g_Trails[i];
        if (e.Trail.Volume <= 0) continue;
        Point2D head = TacticalClass::Instance->CoordsToScreen(e.At);
        head.X -= origin.X; head.Y -= origin.Y;
        Point2D tail = head;
        tail.Y -= e.Trail.Volume;            // 尾长随剩余寿命收缩
        const DWORD rgb = static_cast<DWORD>(e.RGB[0])
                        | (static_cast<DWORD>(e.RGB[1]) << 8)
                        | (static_cast<DWORD>(e.RGB[2]) << 16);
        pSrf->DrawLineEx(&clip, &head, &tail, rgb);
    }
}
