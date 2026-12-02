#include "SpecialEffects.h"

#include "../Abstract/TechnoClass.h"
#include "../Abstract/UnitClass.h"
#include "../Abstract/InfantryClass.h"
#include "../Abstract/BuildingClass.h"
#include "../Abstract/AircraftClass.h"
#include "../Map/CellClass.h"
#include "../Map/MapClass.h"
#include "../SW/SuperClass.h"
#include "EMPulseClass.h"
#include "LightSourceClass.h"
#include "VeinholeMonsterClass.h"
#include "DiskLaserClass.h"

#include <cstdio>
#include <cstdlib>

// ============================================================================
// Is_Techno_Object
// ============================================================================
bool Is_Techno_Object(ObjectClass* pObject)
{
    if (pObject == nullptr)
        return false;

    switch (pObject->WhatAmI())
    {
    case AbstractType::Unit:
    case AbstractType::Aircraft:
    case AbstractType::Building:
    case AbstractType::Infantry:
        return true;
    default:
        return false;
    }
}

// ============================================================================
// 铁幕
// ============================================================================
bool Is_Iron_Curtained(TechnoClass* pTechno)
{
    // 直接读既有字段（TakeDamage_Impl 的伤害门用的就是这一个）。
    return pTechno != nullptr && pTechno->IronCurtainTimer > 0;
}

int32 Apply_Iron_Curtain(TechnoClass* pTechno, int32 frames)
{
    if (pTechno == nullptr || frames <= 0)
        return pTechno != nullptr ? pTechno->IronCurtainTimer : 0;

    // 取大：铁幕叠在同一目标上时不缩短已有计时（ApplyIronCurtain 内部同语义）。
    // 不在这里调 Mark()：TechnoClass 没有可调用的 Mark 槽（只有四种派生类各自
    // 声明），而且铁幕染色本来就由 TechnoClass::AI → UpdateTint_IronCurtain
    // 每帧按 IronCurtainTimer 重算，无需强制重画。
    pTechno->ApplyIronCurtain(frames);

    return pTechno->IronCurtainTimer;
}

int32 Apply_Iron_Curtain_At(const CoordStruct& centerCoord, int32 cellRadius,
                            int32 frames)
{
    if (frames <= 0)
        return 0;
    if (cellRadius < 0)
        cellRadius = 0;

    const CellStruct center = CellClass::Coord2Cell(centerCoord);
    const int32 radiusSq = cellRadius * cellRadius;

    int32 affected = 0;

    // 逐类遍历全局实例表（每类表在首次构造前可能为 null）。
    auto visit = [&](auto* pArray) {
        if (pArray == nullptr)
            return;
        for (int32 i = 0; i < pArray->Count; ++i) {
            auto* pTechno = (*pArray)[i];
            if (pTechno == nullptr || pTechno->IsDead())
                continue;

            const CellStruct cell = CellClass::Coord2Cell(pTechno->GetCoords());
            const int32 dx = cell.X - center.X;
            const int32 dy = cell.Y - center.Y;
            if (dx * dx + dy * dy > radiusSq)
                continue;

            Apply_Iron_Curtain(static_cast<TechnoClass*>(pTechno), frames);
            ++affected;
        }
    };

    visit(UnitClass::Array);
    visit(InfantryClass::Array);
    visit(BuildingClass::Array);
    visit(AircraftClass::Array);

    return affected;
}

// ============================================================================
// EMP
// ============================================================================
bool Is_Under_EMP(TechnoClass* pTechno)
{
    return pTechno != nullptr && pTechno->EMPDurationRemaining > 0;
}

void Apply_EMP(TechnoClass* pTechno, int32 frames)
{
    if (pTechno == nullptr || frames <= 0)
        return;

    // 与 Special/EMPulseClass.cpp:180-185 的写入语义一致：取大。
    if (frames > pTechno->EMPDurationRemaining)
        pTechno->EMPDurationRemaining = frames;
}

// ============================================================================
// 逐帧泵
//
// asm 证据（LogicClass_Update 内，Game/LogicClass.cpp:269-281 的注释已列出顺序）：
//   loc_55B5EA:  xor dl,dl / mov ecx,6 / call vecLightSources_UpdateCells
//                call EMPulseClass_UpdateAll
//   （光源与 EMP 各一条，紧跟在 vec_RadSites 的 `call [edx+5Ch]` 循环之后）
//
// 这两步此前在 LogicClass 里只留了注释、没有调用点（"EMP 由超武推进"），
// 于是 EMPulseManagerClass::UpdateAllPulses / LightSourcePoolClass::UpdateAllLights
// 全树零引用。它们又只在 LogicClass 的帧循环里有意义，所以统一挂到本泵上：
// DiskLaserManagerClass::UpdateAllLasers 是 LogicClass_Update 第 8 段唯一
// 无条件到达的 Special/ 入口（见 Special/DiskLaserClass.cpp 的注释）。
//
// 顺序按 asm：光源栅格 → EMP → 蔓藤。每步都写了可观测的计数，
// 设 OPENYR_SPECIAL_TRACE=1 时每 100 帧打印一行，用来证明泵真的在跑
// （不是"接了但走不到"）。
// ============================================================================
namespace {

struct SpecialPumpTrace
{
    int32 ticks      = 0;
    int32 empTicks   = 0;
    int32 empPeak    = 0;
    int32 lightTicks = 0;
    int32 veinTicks  = 0;
};

SpecialPumpTrace g_pumpTrace;

bool PumpTraceEnabled()
{
    static const bool enabled = (std::getenv("OPENYR_SPECIAL_TRACE") != nullptr);
    return enabled;
}

} // namespace

void SpecialEffects_PerFrameTick()
{
    SuperClass::Sync_House_SuperWeapons();

    ++g_pumpTrace.ticks;

    // ── 1) asm: vecLightSources_UpdateCells(6, 0) ───────────────────────────
    //   逐盏推进闪烁/脉动并按当前强度刷新格灯光。
    if (LightSourcePoolClass* pLights = LightSourcePoolClass::GetInstance())
    {
        pLights->UpdateAllLights();
        ++g_pumpTrace.lightTicks;
    }

    // ── 2) asm: EMPulseClass_UpdateAll ──────────────────────────────────────
    //   到期判定 → 删除（删除时 ~EMPulseClass 撤销格子 cfEMP）。
    if (EMPulseManagerClass* pEMP = EMPulseManagerClass::GetInstance())
    {
        pEMP->UpdateAllPulses();
        ++g_pumpTrace.empTicks;

        const int32 active = pEMP->GetActiveCount();
        if (active > g_pumpTrace.empPeak)
            g_pumpTrace.empPeak = active;
    }

    // ── 3) asm: vec_VeinholeMonsters 逐个 [vt+5Ch].Update ────────────────────
    if (VeinholeMonsterManagerClass* pVeins = VeinholeMonsterManagerClass::GetInstance())
    {
        pVeins->UpdateAllMonsters();
        ++g_pumpTrace.veinTicks;
    }

    if (PumpTraceEnabled() && (g_pumpTrace.ticks % 100) == 0)
    {
        const int32 lightCount = LightSourcePoolClass::GetInstance() != nullptr
                               ? LightSourcePoolClass::GetInstance()->GetActiveCount() : 0;
        const int32 empCount   = EMPulseManagerClass::GetInstance() != nullptr
                               ? EMPulseManagerClass::GetInstance()->GetActiveCount() : 0;
        const int32 veinCount  = VeinholeMonsterManagerClass::GetInstance() != nullptr
                               ? VeinholeMonsterManagerClass::GetInstance()->GetActiveCount() : 0;
        // 磁盘激光的管理器由 LogicClass_Update 第 8 段直接驱动，这里只读它在
        // 飞数量，作为同一条帧泵里"激光 / 光源 / EMP / 蔓藤"四个子系统的一览。
        const int32 laserCount = DiskLaserManagerClass::GetInstance() != nullptr
                               ? DiskLaserManagerClass::GetInstance()->GetActiveCount() : 0;
        std::printf("[SPECIAL] tick=%d laser=%d light=%d/%d emp=%d/%d(peak %d) vein=%d/%d\n",
                    static_cast<int>(g_pumpTrace.ticks), static_cast<int>(laserCount),
                    static_cast<int>(g_pumpTrace.lightTicks), static_cast<int>(lightCount),
                    static_cast<int>(g_pumpTrace.empTicks), static_cast<int>(empCount),
                    static_cast<int>(g_pumpTrace.empPeak),
                    static_cast<int>(g_pumpTrace.veinTicks), static_cast<int>(veinCount));
        std::fflush(stdout);
    }
}
