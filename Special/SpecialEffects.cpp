#include "SpecialEffects.h"

#include "../Abstract/TechnoClass.h"
#include "../Abstract/UnitClass.h"
#include "../Abstract/InfantryClass.h"
#include "../Abstract/BuildingClass.h"
#include "../Abstract/AircraftClass.h"
#include "../Map/CellClass.h"
#include "../Map/MapClass.h"
#include "../SW/SuperClass.h"
#include "../Houses/HouseClass.h"
#include "../Game/Game.h"
#include "EMPulseClass.h"
#include "LightSourceClass.h"
#include "VeinholeMonsterClass.h"
#include "DiskLaserClass.h"
#include "Alpha9Smoke.h"
#include "SP11Smoke.h"
#include "SlaveManagerClass.h"
#include "RadSiteClass.h"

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

bool SpecialSmokeEnabled()
{
    static const bool enabled = (std::getenv("OPENYR_SPECIAL_SMOKE") != nullptr);
    return enabled;
}

// ============================================================================
// RunSpecialSmokeScenario —— OPENYR_SPECIAL_SMOKE=1 的受控场景。
//
// 就地构造对象，走与真实运行完全相同的入口（逐帧泵 / 各管理器 Update），
// 断言来自 [SPECIAL] 探针；场景结束即 delete，不把测试对象留在全局表里。
// 默认路径（无该环境变量）一次都不进入，不产生对象与输出。
//
// 三条链：
//   1) 奴隶矿   SlaveManager::Update -> ShouldWakeUp -> AI
//   2) 蔓藤怪   Veinhole::Update -> FindInCell / UpdateTactiles -> FindWhat
//   3) 辐射区   RadSite::Update -> GetCurrentLevel -> 光源节拍
// ============================================================================
void RunSpecialSmokeScenario()
{
    static bool s_done = false;
    if (s_done || !SpecialSmokeEnabled())
        return;
    s_done = true;

    // ── 1) 奴隶矿：idle 态的 ShouldWakeUp 唤醒门 ─────────────────────────
    HouseClass* pHouse = (HouseClass::ArrayCount > 1) ? HouseClass::Array[1] : nullptr;
    TechnoClass* pOwner = new TechnoClass();
    if (pOwner != nullptr) {
        pOwner->Owner = pHouse;
        // num=0：不生成奴隶本体，避免把测试对象写进全局单位表而改变像素。
        SlaveManagerClass* pMgr = new SlaveManagerClass(pOwner, nullptr, 0, 10, 10);
        if (pMgr != nullptr) {
            const bool wake = pMgr->ShouldWakeUp();
            pMgr->TimerStart = Game::CurrentFrame - 100;   // 让 Update 立即过门
            pMgr->Update();                                // 真实逐帧入口
            pMgr->AI();                                    // asm: 6B0CC0 唤醒全队
            const int32 aiState = pMgr->GetState();
            std::fprintf(stderr,
                "[SPECIAL] smoke slave wake=%d aiState=%d expectAi=%d ok=%d\n",
                wake ? 1 : 0, static_cast<int>(aiState),
                static_cast<int>(SlaveManagerClass::Manager_Standby),
                (wake && aiState == SlaveManagerClass::Manager_Standby) ? 1 : 0);
            delete pMgr;
        }
        delete pOwner;
    }

    // ── 2) 蔓藤怪：FindInCell / FindWhat 占位查询 ────────────────────────
    VeinholeMonsterClass* pA = new VeinholeMonsterClass();
    VeinholeMonsterClass* pB = new VeinholeMonsterClass();
    if (pA != nullptr && pB != nullptr) {
        const CellStruct cellA(static_cast<int16>(5), static_cast<int16>(5));
        const CellStruct cellB(static_cast<int16>(9), static_cast<int16>(9));
        // 用完整的 Initialize（分配触须数组），并把 CellX/CellY 落到要查的格。
        // MaxGrowthRadius=0 使 GrowVeins 不铺矿，保证冒烟场景不改任何地图像素。
        pA->Initialize(CellClass::Cell2Coord(cellA), 0, 1000);
        pB->Initialize(CellClass::Cell2Coord(cellB), 0, 1000);
        pA->CellX = cellA.X; pA->CellY = cellA.Y;
        pB->CellX = cellB.X; pB->CellY = cellB.Y;
        const VeinholeMonsterClass* const inCell = VeinholeMonsterClass::FindInCell(cellB);
        const VeinholeMonsterClass* const what   = VeinholeMonsterClass::FindWhat(cellB);
        std::fprintf(stderr,
            "[SPECIAL] smoke vein inCell=%p what=%p expect=%p ok=%d\n",
            static_cast<const void*>(inCell), static_cast<const void*>(what),
            static_cast<const void*>(pB), (inCell == pB && what == pB) ? 1 : 0);
        // 真实逐帧入口：触发 Update 的 FindInCell 门与 UpdateTactiles 的 FindWhat 门。
        if (VeinholeMonsterManagerClass* pVeins = VeinholeMonsterManagerClass::GetInstance())
            pVeins->UpdateAllMonsters();
    }
    delete pA;
    delete pB;

    // ── 3) 辐射区：GetCurrentLevel 逐帧等级 ──────────────────────────────
    RadSiteClass* pRad = new RadSiteClass();
    if (pRad != nullptr) {
        pRad->RadLevel = 10;
        pRad->StartRadLevel = 100;
        pRad->CurrentRadLevel = 100;
        pRad->RadLevelDelay = 9999;                 // 不让 DecreaseLevel 改地图
        pRad->RadLevelStartTime = Game::CurrentFrame;
        pRad->RadLightDelay = 0;                    // 光源节拍立即触发
        pRad->RadLightStartTime = -1;
        pRad->CurrentTint.R = 100;
        pRad->CurrentTint.G = 100;
        pRad->CurrentTint.B = 100;
        const int32 lv0 = pRad->GetCurrentLevel();  // 10
        pRad->Update();                             // 真实逐帧入口，消费 GetCurrentLevel
        const int32 lv1 = pRad->GetCurrentLevel();  // 9
        std::fprintf(stderr,
            "[SPECIAL] smoke rad level0=%d level1=%d ok=%d\n",
            static_cast<int>(lv0), static_cast<int>(lv1),
            (lv0 > lv1 && lv1 > 0) ? 1 : 0);
        delete pRad;
    }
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

    // ── 4) asm: vec_SlaveManagers 逐个 [vt+Update] ──────────────────────────
    //   奴隶矿车的 ShouldWakeUp → AI → TickSlaves/TickHarvest 链此前没有
    //   任何逐帧入口（vec_SlaveManagers 只被构造与存档代码引用）。
    //   SlaveManagerClass_Update 本身见 asm:1406211，倒序遍历与其余子系统同构。
    if (SlaveManagerClass::Array != nullptr)
    {
        for (int32 i = SlaveManagerClass::Array->Count - 1; i >= 0; --i)
        {
            SlaveManagerClass* pMgr = (*SlaveManagerClass::Array)[i];
            if (pMgr != nullptr)
                pMgr->Update();
        }
    }

    if (SpecialSmokeEnabled())
        RunSpecialSmokeScenario();

    // ── OPENYR_ALPHA9_SMOKE=1：AlphaShape 半透明图形 / DiskLaser 磁盘激光 ──
    //   夹具挂在已有的 LogicClass 帧泵上，走与本树其它 Special/ 子系统相同
    //   的真实入口；RunOnce/Observe 内部自带开关门，默认路径只是一次空调用。
    Alpha9Smoke::RunOnce();
    Alpha9Smoke::Observe();

    // ── OPENYR_SP11_SMOKE=1：第十一轮 Special/ 孤儿函数接线 ──────────────
    //   同一条 LogicClass 帧泵；RunOnce/Observe 内部自带开关门，
    //   默认路径只是一次空调用，不改变任何状态或像素。
    SP11Smoke::RunOnce();
    SP11Smoke::Observe();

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
