// ============================================================================
// CHRONO15 受控 smoke 场景（wp15 超时空传送位移与伤害链验证）
//
// 单独成 TU：CMake GLOB 会把它编进 gamerecon，tools 下的最小 TU 集合不含
// 本文件，避免静态注册器引用未链接的 OpenYRSmoke::Register。
//
// 断言（全部收在 OPENYR_CHRONO15_SMOKE 门控内，默认路径零副作用、零输出）：
//   1) 位移 / D3：真实步兵从源区 A 传送到目标 B，坐标差 == 目标差，
//      Health 不变，路径队列清空，朝向保持。
//   2) 伤害链：源区内静止单位经真实 DamageArea::ApplyCellDamage 掉血。
//
// 调度链由主工程每帧的 TechnoClass::Update -> OpenYRSmoke::RunAll() 驱动，
// 本文件不改任何调度点；场景自带 env 开关 + s_done 一次性门控。
// ============================================================================
#include "SuperClass.h"
#include "SuperWeaponTypeClass.h"
#include "../Abstract/FootClass.h"
#include "../Abstract/InfantryClass.h"
#include "../Abstract/InfantryTypeClass.h"
#include "../Abstract/TechnoClass.h"
#include "../Combat/WarheadTypeClass.h"
#include "../Houses/HouseClass.h"
#include "../Map/CellClass.h"
#include "../Map/MapClass.h"
#include <Core/SmokeRegistry.h>

#include <cstdio>
#include <cstdlib>
#include <new>

namespace {

HouseClass* Chrono15_FirstHouse()
{
    if (HouseClass::Array == nullptr || HouseClass::ArrayCount <= 0)
        return nullptr;
    for (int32 i = 0; i < HouseClass::ArrayCount; ++i) {
        if (HouseClass::Array[i] != nullptr)
            return HouseClass::Array[i];
    }
    return nullptr;
}

// 造一个真实步兵实例并登记进 FootClass::Array（位移 Helper 的枚举入口）。
InfantryClass* Chrono15_MakeInfantry(const CellStruct& cell, int32 health)
{
    if (InfantryTypeClass::Array == nullptr || InfantryClass::Array == nullptr)
        return nullptr;

    InfantryTypeClass* pIT = InfantryTypeClass::FindOrAllocate("C15-INF");
    if (pIT == nullptr)
        return nullptr;
    pIT->Strength = health;

    InfantryClass* pInf = new (std::nothrow) InfantryClass(nullptr);
    if (pInf == nullptr)
        return nullptr;
    pInf->TechnoType = pIT;
    pInf->Type = pIT;
    pInf->Health = health;
    pInf->MaxHealth = health;
    pInf->Alive = 1;
    pInf->field_6C = 1;   // Damage_At_Cell 的扫描标志门
    pInf->field_74 = 1;   // 战术层注册标记门

    if (MapClass::Instance != nullptr) {
        CoordStruct pos = CellClass::Cell2Coord(cell);
        pos.Z = MapClass::Instance->GetCellFloorHeight(pos);
        pInf->SetCoords(pos);
        pInf->SetPosition(pos);
    }
    FootClass::Add_To_Array(pInf);
    return pInf;
}

void Chrono15_ReleaseInfantry(InfantryClass* pInf, const CellStruct& cell)
{
    if (pInf == nullptr)
        return;
    FootClass::Remove_From_Array(pInf);
    if (MapClass::Instance != nullptr) {
        if (CellClass* pCell = MapClass::Instance->GetCellAt(cell))
            pCell->Remove_Occupier(pInf);
    }
    delete pInf;
}

// 配置一个可发射的 ChronoWarp 超武实例。
SuperClass* Chrono15_MakeWarp(HouseClass* pHouse, const char* id,
                              int32 radius, int32 damage, int32 damageMax,
                              int32 warmup, int32 active, bool fire)
{
    if (pHouse == nullptr)
        return nullptr;
    // 类型对象是栈上的：随 smoke 返回即析构，不会污染全局类型表后续帧。
    SuperWeaponTypeClass* pType = new (std::nothrow) SuperWeaponTypeClass(id);
    if (pType == nullptr)
        return nullptr;
    pType->Type = SuperWeaponType::ChronoWarp;
    pType->RechargeTime = 0;
    pType->IsPowered = false;
    pType->IsOneTime = false;
    pType->ChronoWarpRadius = radius;
    pType->ChronoWarpDamage = damage;
    pType->ChronoWarpDamageMax = damageMax;
    pType->ChronoWarpDuration = warmup;
    pType->ChronoWarpActiveDuration = active;
    pType->ChronoWarpFire = fire;

    SuperClass* sw = new (std::nothrow) SuperClass(pType, pHouse);
    if (sw == nullptr) {
        delete pType;
        return nullptr;
    }
    sw->State = SWState::Ready;
    sw->RechargeTimer = 0;
    sw->IsPowered = false;   // 绕过电力门，等价于就绪检查通过
    sw->IsDonated_ = true;   // AI() 的 Enable 门：否则 Firing/Active 不推进
    sw->IsSuspended = false;
    return sw;
}

void Chrono15_ReleaseWarp(SuperClass* sw)
{
    if (sw == nullptr)
        return;
    SuperWeaponTypeClass* pType = sw->Type;
    delete sw;
    delete pType;
}

}  // namespace

static void Chrono15_Smoke()
{
    if (std::getenv("OPENYR_CHRONO15_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    HouseClass* pHouse = Chrono15_FirstHouse();
    std::fprintf(stderr, "[CHRONO15] smoke begin house=%p map=%d\n",
                 static_cast<void*>(pHouse),
                 MapClass::Instance != nullptr ? 1 : 0);

    // ---- 1) 位移 / D3：源区 A -> 目标 B -----------------------------------
    if (pHouse != nullptr && MapClass::Instance != nullptr) {
        const CellStruct cellA(8, 8);
        const CellStruct cellB(14, 14);

        InfantryClass* pInf = Chrono15_MakeInfantry(cellA, 1000);
        SuperClass* sw = Chrono15_MakeWarp(pHouse, "C15-WARP-D3",
                                           1, /*damage*/ 0, /*max*/ 0,
                                           /*warmup*/ 1, /*active*/ 2,
                                           /*fire*/ false);
        if (pInf != nullptr && sw != nullptr) {
            pInf->SetFacing(DirStruct(64));
            pInf->Append_Path(CellClass::Cell2Coord(cellB));  // 制造一条待清路径

            const CoordStruct before = pInf->GetCoords();
            const int32 hp0 = pInf->Health;
            const uint8 face0 = pInf->GetFacing().Value;
            const int32 path0 = pInf->Get_Path_Length();

            // 源区中心 = A；发射目标 = B。必须由受控场景显式给出源区，
            // 默认(0,0,0) 会退化为 TargetCoord（零位移，基线零影响）。
            CoordStruct source = CellClass::Cell2Coord(cellA);
            source.Z = MapClass::Instance->GetCellFloorHeight(source);
            sw->ChronoWarpSource = source;

            sw->Launch(cellB);
            for (int32 f = 0; f < 8; ++f)
                sw->Update();

            const CoordStruct after = pInf->GetCoords();
            const CoordStruct expected = sw->GetTargetCoord();
            const CoordStruct wantDelta(
                expected.X - before.X, expected.Y - before.Y, expected.Z - before.Z);
            const CoordStruct gotDelta(
                after.X - before.X, after.Y - before.Y, after.Z - before.Z);

            const bool displaced = (gotDelta == wantDelta) &&
                                   (after == expected);
            const bool hpKept = (pInf->Health == hp0);
            const bool pathCleared = (pInf->Get_Path_Length() == 0);
            const bool faceKept = (pInf->GetFacing().Value == face0);
            const bool ok = displaced && hpKept && pathCleared && faceKept;

            std::fprintf(stderr,
                "[CHRONO15] D3 before=(%d,%d,%d) after=(%d,%d,%d) "
                "wantDelta=(%d,%d,%d) gotDelta=(%d,%d,%d) "
                "hp=%d->%d path=%d->%d face=%u->%u ok=%d\n",
                before.X, before.Y, before.Z,
                after.X, after.Y, after.Z,
                wantDelta.X, wantDelta.Y, wantDelta.Z,
                gotDelta.X, gotDelta.Y, gotDelta.Z,
                hp0, pInf->Health, path0, pInf->Get_Path_Length(),
                face0, pInf->GetFacing().Value, ok ? 1 : 0);
            Chrono15_ReleaseWarp(sw);
        } else {
            std::fprintf(stderr, "[CHRONO15] D3 skip: alloc failed\n");
            Chrono15_ReleaseWarp(sw);
        }
        Chrono15_ReleaseInfantry(pInf, cellA);
    } else {
        std::fprintf(stderr, "[CHRONO15] D3 skip: no house/map\n");
    }

    // ---- 2) 伤害链：源区内静止单位经真实 ApplyCellDamage 掉血 -------------
    if (pHouse != nullptr && MapClass::Instance != nullptr) {
        const CellStruct cellS(8, 8);

        InfantryClass* pVictim = Chrono15_MakeInfantry(cellS, 1000);
        SuperClass* sw = Chrono15_MakeWarp(pHouse, "C15-WARP-DMG",
                                           1, /*damage*/ 40, /*max*/ 40,
                                           /*warmup*/ 1, /*active*/ 1,
                                           /*fire*/ false);
        if (pVictim != nullptr && sw != nullptr) {
            WarheadTypeClass wh("C15-WH");
            wh.CellSpread = 1.0f;
            wh.PercentAtMax = 1.0f;
            wh.PsychicDamage = false;
            sw->ChronoWarpWarhead = &wh;

            // 源区 == 目标：零位移，受击单位留在原地挨时间冲击。
            CoordStruct source = CellClass::Cell2Coord(cellS);
            source.Z = MapClass::Instance->GetCellFloorHeight(source);
            sw->ChronoWarpSource = source;

            if (CellClass* pCell = MapClass::Instance->GetCellAt(cellS))
                pCell->Add_Occupier(pVictim);

            const int32 hp0 = pVictim->Health;
            sw->Launch(cellS);
            for (int32 f = 0; f < 6; ++f)
                sw->Update();
            const int32 hp1 = pVictim->Health;

            const bool hurt = (hp1 < hp0);
            std::fprintf(stderr,
                "[CHRONO15] DMG hp=%d->%d damageDone=%d hurt=%d\n",
                hp0, hp1, sw->ChronoWarpDamageDone, hurt ? 1 : 0);
            Chrono15_ReleaseWarp(sw);
        } else {
            std::fprintf(stderr, "[CHRONO15] DMG skip: alloc failed\n");
            Chrono15_ReleaseWarp(sw);
        }
        Chrono15_ReleaseInfantry(pVictim, cellS);
    } else {
        std::fprintf(stderr, "[CHRONO15] DMG skip: no house/map\n");
    }

    std::fprintf(stderr, "[CHRONO15] smoke end\n");
}
OPENYR_SMOKE_REGISTER(Chrono15_Smoke)
