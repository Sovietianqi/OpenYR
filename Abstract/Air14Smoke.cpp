// ============================================================================
// [AIR14] 飞机四类任务状态机受控场景（OPENYR_AIR14_SMOKE=1）。
//
//   由主工程每帧驱动 OpenYRSmoke::RunAll()；本文件自带 env 开关与一次性
//   s_done 门控，默认路径零输出、零副作用。
//
//   场景对 Patrol / AreaGuard / ParaDropApproach / ParaDropOverfly /
//   SpyPlaneApproach / SpyPlaneOverfly 六个任务逐一：ForceMission 切任务 →
//   布置任务锚点（打开深化逻辑的门控）→ 经真实 32 路分派 AI_Mission 推进
//   两帧 → 打印 [AIR14] 探针，证明阶段/帧计数确实在变。
// ============================================================================

#include <Core/SmokeRegistry.h>
#include <Abstract/AircraftClass.h>
#include <Abstract/AircraftTypeClass.h>
#include <Abstract/BuildingClass.h>
#include <Abstract/BuildingLightClass.h>
#include <Abstract/FootClass.h>
#include <Abstract/InfantryClass.h>
#include <Abstract/InfantryTypeClass.h>
#include <Abstract/MissionClass.h>
#include <Audio/VocClass.h>
#include <Combat/BulletTypeClass.h>
#include <Core/Definitions.h>
#include <Core/SmokeRegistry.h>
#include <Game/Externs.h>
#include <Math/CoordStruct.h>
#include <Rules/RulesClass.h>

#include <cstdio>
#include <cstdlib>

namespace {

void Air14Probe(AircraftClass* pAir, const char* name, int32 frame)
{
    std::printf("[AIR14] task=%s frame=%d phase=%d tick=%d wp=%d remain=%d mission=%d\n",
                name, frame,
                pAir->AirTaskPhase, pAir->AirTaskTick,
                pAir->AirTaskWaypoint, pAir->AirTaskDropRemaining,
                static_cast<int32>(pAir->GetMission()));
    std::fflush(stdout);
}

// 从场景对象数组里摘掉 smoke 自建对象，避免污染后续游戏循环（仿 AB10）。
template <typename T>
void DropFrom(DynamicVectorClass<T*>* arr, T* p)
{
    if (arr == nullptr || p == nullptr)
        return;
    for (int32 i = arr->Count - 1; i >= 0; --i)
    {
        if ((*arr)[i] == p)
        {
            arr->Remove(i);
            return;
        }
    }
}

} // namespace

static void Air14_Smoke()
{
    if (std::getenv("OPENYR_AIR14_SMOKE") == nullptr)
        return;
    static bool s_done = false;
    if (s_done)
        return;
    s_done = true;

    AircraftTypeClass* pType = AircraftTypeClass::FindOrAllocate("AIR14_SMOKE");
    if (pType == nullptr)
        return;
    pType->Sight = 10;

    AircraftClass* pAir = pType->CreateAircraft(nullptr);
    if (pAir == nullptr)
        return;
    pAir->IsFlyingNow = true;
    pAir->Altitude = 1000;

    FootClass* pTarget = new FootClass();
    FootClass* pPassenger = new FootClass();
    const CoordStruct nearPoint(8200, 8200, 0);
    const CoordStruct farPoint(16384, 16384, 0);
    pTarget->SetCoords(nearPoint);

    // 每个任务共用一架飞机，先把新增状态全部清零（ForceMission 不碰这些字段）。
    auto reset = [pAir]() {
        pAir->AirTaskPhase = 0;
        pAir->AirTaskTick = 0;
        pAir->AirTaskWaypoint = 0;
        pAir->AirTaskDropRemaining = 0;
        pAir->AirTaskAnchor = CoordStruct(0, 0, 0);
        pAir->AirTaskTarget = nullptr;
    };

    // 真实 32 路分派：AI_Mission → ExecuteMission → 飞机覆写的 Mission_* → Mi_*。
    auto drive = [pAir](const char* name) {
        pAir->AI_Mission();
        Air14Probe(pAir, name, 1);
        pAir->AI_Mission();
        Air14Probe(pAir, name, 2);
    };

    // 1. 巡逻航点循环：锚点即巡逻圆心，阶段随航点推进。
    reset();
    pAir->SetCoords(CoordStruct(8192, 8192, 0));
    pAir->AirTaskAnchor = nearPoint;
    pAir->ForceMission(Mission::Patrol);
    drive("Patrol");

    // 2. 区域守卫半径判定：目标在半径内 → phase=1 交战。
    reset();
    pAir->SetCoords(CoordStruct(8192, 8192, 0));
    pAir->AirTaskAnchor = nearPoint;
    pAir->AirTaskTarget = pTarget;
    pAir->ForceMission(Mission::AreaGuard);
    drive("AreaGuard");

    // 3. 伞降进场：机体就在投放点上空 → 首帧切掠过段，次帧触发投放。
    reset();
    pAir->SetCoords(CoordStruct(8192, 8192, 0));
    pAir->AirTaskAnchor = nearPoint;
    pAir->AirTaskDropRemaining = 1;
    pAir->AirTaskTarget = pTarget;
    pAir->Passenger = pPassenger;
    pAir->ForceMission(Mission::ParaDropApproach);
    drive("ParaDropApproach");

    // 4. 伞降掠过：先远离投放点，让本段回进场段再推进一帧（计数未耗尽）。
    reset();
    pAir->SetCoords(CoordStruct(8192, 8192, 0));
    pAir->AirTaskAnchor = farPoint;
    pAir->AirTaskDropRemaining = 1;
    pAir->AirTaskTarget = pTarget;
    pAir->Passenger = pPassenger;
    pAir->ForceMission(Mission::ParaDropOverfly);
    drive("ParaDropOverfly");

    // 5. 间谍机进场：机体就在侦察区 → 首帧触发侦查并切掠过段。
    reset();
    pAir->SetCoords(CoordStruct(8192, 8192, 0));
    pAir->AirTaskAnchor = nearPoint;
    pAir->AirTaskTarget = pTarget;
    pAir->ForceMission(Mission::SpyPlaneApproach);
    drive("SpyPlaneApproach");

    // 6. 间谍机掠过：留在侦察区内连续两帧揭开迷雾，阶段保持掠过态。
    reset();
    pAir->SetCoords(CoordStruct(8192, 8192, 0));
    pAir->AirTaskAnchor = nearPoint;
    pAir->AirTaskTarget = pTarget;
    pAir->ForceMission(Mission::SpyPlaneOverfly);
    drive("SpyPlaneOverfly");

    // 清理场景对象，不进入后续游戏循环。
    pAir->Passenger = nullptr;
    pAir->AirTaskTarget = nullptr;
    DropFrom(AircraftClass::Array, pAir);
    DropFrom(TechnoClass::Array, static_cast<TechnoClass*>(pAir));
    DropFrom(TechnoClass::Array, static_cast<TechnoClass*>(pTarget));
    DropFrom(TechnoClass::Array, static_cast<TechnoClass*>(pPassenger));
    delete pAir;
    delete pTarget;
    delete pPassenger;
}

OPENYR_SMOKE_REGISTER(Air14_Smoke)

// ============================================================================
// [WP23/AIRCRAFT] 补齐方法的真实副作用验证（OPENYR_WP23_AIRCRAFT_SMOKE=1）。
//   1) 飞机经 SpawnParachuted → Paradrop 真实链投放步兵：乘员卸载、弹药
//      递减、欢呼音请求、field_6D3 与 ROFTimer 缓存被写入。
//   2) BuildingLightClass::GetMovementDelta 按 asm 的分档公式返回位移档位。
//   3) BulletTypeClass::SetSpawnDelay（本树已有，命名差异）写入缩放延迟。
// ============================================================================
static void WP23_AIRCRAFT_Smoke()
{
    if (std::getenv("OPENYR_WP23_AIRCRAFT_SMOKE") == nullptr)
        return;
    static bool d = false;
    if (d) return;
    d = true;

    // --- 1) Paradrop 真实调用链 ---
    AircraftTypeClass* pAT = AircraftTypeClass::FindOrAllocate("WP23_AIR");
    InfantryTypeClass* pIT = InfantryTypeClass::FindOrAllocate("WP23_INF");
    if (pAT != nullptr && pIT != nullptr)
    {
        AircraftClass* pAir = pAT->CreateAircraft(nullptr);
        InfantryClass* pInf = new InfantryClass(nullptr);
        if (pAir != nullptr && pInf != nullptr)
        {
            pInf->TechnoType = pIT;
            pInf->Type = pIT;
            pInf->IsInLimbo = true;
            // 地图按 512 宽索引且默认 64x64，取 cell(5,2) 保证 IsCellUsable 命中。
            pInf->SetCoords(CoordStruct(1408, 640, 0));
            pAir->SetCoords(CoordStruct(1408, 640, 0));
            pAir->SetFacing(DirStruct(0));
            pAir->Passenger = pInf;
            pAir->CurrentAmmo = 5;

            const int32 sfxBefore = VocClass::GetSoundEffectRequestCount();
            pAir->SpawnParachuted(CoordStruct(1408, 640, 0));  // → Paradrop()
            const int32 sfxAfter = VocClass::GetSoundEffectRequestCount();

            std::printf("[WP23_AIRCRAFT] paradrop detachable=%d ammo=%d sfx=%d remain=%d frame=%u\n",
                        pAir->Passenger == nullptr ? 1 : 0,
                        pAir->CurrentAmmo, sfxAfter - sfxBefore,
                        pAir->AirTaskDropRemaining,
                        static_cast<unsigned>(pAir->unknown_800));
            std::fflush(stdout);

            pAir->Passenger = nullptr;
            DropFrom(AircraftClass::Array, pAir);
            DropFrom(TechnoClass::Array, static_cast<TechnoClass*>(pAir));
            DropFrom(TechnoClass::Array, static_cast<TechnoClass*>(pInf));
            delete pAir;
            delete pInf;
        }
    }

    // --- 2) BuildingLightClass::GetMovementDelta ---
    BuildingClass* pB = new BuildingClass(nullptr);
    BuildingLightClass* pLight = new BuildingLightClass();
    if (pB != nullptr && pLight != nullptr && TheRules != nullptr)
    {
        const int32 oldMin = TheRules->SpotlightLocationRadius;
        const int32 oldMax = TheRules->SpotlightMovementRadius;
        TheRules->SpotlightLocationRadius = 256;
        TheRules->SpotlightMovementRadius = 1536;   // span=1280, /5=256

        pB->SetCoords(CoordStruct(8192, 8192, 0));
        pLight->OwnerBuilding = pB;
        pLight->Location = CoordStruct(8192 + 512, 8192, 0);  // dist=512 → 档位 1
        const int32 deltaNear = pLight->GetMovementDelta();
        pLight->Location = CoordStruct(8192 + 1280, 8192, 0); // dist=1280 → 档位 4
        const int32 deltaFar = pLight->GetMovementDelta();

        std::printf("[WP23_AIRCRAFT] light_delta near=%d far=%d\n",
                    deltaNear, deltaFar);
        std::fflush(stdout);

        TheRules->SpotlightLocationRadius = oldMin;
        TheRules->SpotlightMovementRadius = oldMax;
        delete pLight;
        delete pB;
    }

    // --- 3) BulletTypeClass::SetSpawnDelay（已存在，命名差异） ---
    BulletTypeClass* pBullet = BulletTypeClass::FindOrAllocate("WP23_BUL");
    if (pBullet != nullptr)
    {
        const int32 old = pBullet->ScaledSpawnDelay;
        pBullet->SetSpawnDelay(7);
        std::printf("[WP23_AIRCRAFT] bullet_setspawndelay=%d\n",
                    pBullet->ScaledSpawnDelay);
        std::fflush(stdout);
        pBullet->ScaledSpawnDelay = old;
    }
}
OPENYR_SMOKE_REGISTER(WP23_AIRCRAFT_Smoke)
