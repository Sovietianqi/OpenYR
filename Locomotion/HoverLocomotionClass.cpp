// =============================================================================
// HoverLocomotionClass.cpp - 悬浮移位面板
// =============================================================================

#include "HoverLocomotionClass.h"
#include "../Abstract/FootClass.h"
#include <Core/SmokeRegistry.h>

#include <cstdio>
#include <cstdlib>

// OPENYR_LOCO10_SMOKE=1：Loco10 受控接线场景的进程级门控；默认路径恒 false。
static bool s_loco10Smoke = (std::getenv("OPENYR_LOCO10_SMOKE") != nullptr);

CoordStruct HoverLocomotionClass::Default_Pos(0, 0, 0);

HoverLocomotionClass::HoverLocomotionClass()
    : LocomotionClass()
    , Position(0, 0, 0)
    , HoverHeight(0)
    , IsHovering(false)
{
}

HoverLocomotionClass::~HoverLocomotionClass()
{
}

// asm: HoverLocomotionClass_GetClassID (0x517070, retn 8)
//   判空失败返回 80004003h (E_POINTER)，否则拷出 CLSID_HoverLocomotionClass
//   = 4A582742-9839-11D1-B709-00A024DDAFD1。
HRESULT HoverLocomotionClass::GetClassID(CLSID* pClassID)
{
    if (pClassID == nullptr)
        return E_POINTER;

    *pClassID = CLSIDs::Get(LocoID);
    return S_OK;
}

int32 HoverLocomotionClass::Size()
{
    return static_cast<int32>(sizeof(HoverLocomotionClass));
}

bool HoverLocomotionClass::Is_Moving()
{
    return IsHovering;
}

CoordStruct HoverLocomotionClass::Destination()
{
    // 接回 ILocomotion_GetCoords：坐标查询统一经取坐标槽位入口。
    if (s_loco10Smoke) {
        CoordStruct out(0, 0, 0);
        ILocomotion_GetCoords(&out);
        return out;
    }
    return Position;
}

bool HoverLocomotionClass::Process()
{
    // 根据游戏行为，可知悬浮移位没有逐帧位移：悬浮态直接到位。
    IsHovering = false;
    return true;
}

void HoverLocomotionClass::Move_To(CoordStruct to)
{
    Position = to;
    IsHovering = true;
}

void HoverLocomotionClass::Stop_Moving()
{
    IsHovering = false;
}

void HoverLocomotionClass::Do_Turn(DirStruct coord)
{
    // 根据游戏行为，可知悬浮体转向由载体的朝向机承担。
    if (LinkedTo)
        LinkedTo->SetFacing(coord);
}

void HoverLocomotionClass::Mark_All_Occupation_Bits(MarkType mark)
{
    (void)mark;
}

void HoverLocomotionClass::Limbo()
{
    IsHovering = false;
    Position = Default_Pos;
}

int32 HoverLocomotionClass::Get_Status() const
{
    return IsHovering ? 1 : 0;
}

FireError HoverLocomotionClass::Can_Fire() const
{
    return FireError::OK;
}

bool HoverLocomotionClass::Is_Really_Moving_Now() const
{
    return IsHovering;
}

void HoverLocomotionClass::ILocomotion_GetCoords(CoordStruct* pOut) const
{
    if (!pOut)
        return;
    if (Position.X != Default_Pos.X || Position.Y != Default_Pos.Y || Position.Z != Default_Pos.Z)
        *pOut = Position;
    else if (LinkedTo)
        LinkedTo->GetCoords(pOut);
    else
        *pOut = CoordStruct(0, 0, 0);

    if (s_loco10Smoke) {
        std::fprintf(stderr, "[LOCO10] hover ILocomotion_GetCoords out=(%d,%d,%d)\n",
                     pOut->X, pOut->Y, pOut->Z);
    }
}

// ============================================================================
// Loco10_Smoke - 悬浮移动器受控接线场景。
//   走真实入口 Move_To → Destination → ILocomotion_GetCoords。
// ============================================================================
static void Loco10_Smoke()
{
    if (std::getenv("OPENYR_LOCO10_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    FootClass* pFoot = new FootClass();
    // CreateInstance 对 Hover 尚未落地（返回 nullptr），直接构造本类对象。
    HoverLocomotionClass* pLoco = new HoverLocomotionClass();
    if (!pFoot || !pLoco) {
        std::fprintf(stderr, "[LOCO10] hover smoke skip alloc foot=%p loco=%p\n",
                     static_cast<void*>(pFoot), static_cast<void*>(pLoco));
        delete pLoco;
        delete pFoot;
        return;
    }
    pLoco->Link_To_Object(pFoot);
    std::fprintf(stderr, "[LOCO10] hover setup loco=%p foot=%p\n",
                 static_cast<void*>(pLoco), static_cast<void*>(pFoot));

    pLoco->Move_To(CoordStruct(1600, 1600, 0));
    CoordStruct got = pLoco->Destination();
    std::fprintf(stderr, "[LOCO10] hover verify got=(%d,%d,%d) expect=(%d,%d,%d)\n",
                 got.X, got.Y, got.Z,
                 pLoco->Position.X, pLoco->Position.Y, pLoco->Position.Z);

    pFoot->Locomotion = nullptr;
    pFoot->Locomotor = nullptr;
    delete pLoco;
    delete pFoot;
}
OPENYR_SMOKE_REGISTER(Loco10_Smoke)
