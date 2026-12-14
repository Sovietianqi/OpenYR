// ============================================================================
// SW10 受控 smoke 场景（第十轮剩余孤儿接线验证）
//
// 单独成 TU：CMake 的 GLOB 会把它编进 gamerecon，而 tools/run_sw_test.sh 的
// 最小 TU 集合不含本文件，避免静态注册器引用未链接的 OpenYRSmoke::Register。
//
// 构造最小真实场景，走真实生产消费路径：
//   1. SuperWeaponTypeClass 六个属性/查找函数（类型对象 + 类型注册表反查）；
//   2. SuperClass::CheckAvailability（经每帧更新入口 AI()）；
//   3. ActionClass 四个动作函数（动作记录 + 真实动作消费端）。
// 全部收进 OPENYR_SW10_SMOKE 门控，默认路径零副作用、零输出。
// ============================================================================
#include "SuperClass.h"
#include "SuperWeaponTypeClass.h"
#include "ActionClass.h"
#include "../Houses/HouseClass.h"
#include <Core/SmokeRegistry.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

static void Sw10_Smoke()
{
    if (std::getenv("OPENYR_SW10_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    // ---- 1. 最小真实类型对象 + 属性查询消费端 ----
    SuperWeaponTypeClass swType("SW10-TEST");
    // 本工程构造函数未拷贝 pID（原版构造同样只置槽位），显式写入以便探针可辨识。
    std::strncpy(swType.ID, "SW10-TEST", sizeof(swType.ID) - 1);
    swType.Type = SuperWeaponType::MultiMissile;
    swType.Action = 812;
    swType.IsDesignator = true;
    swType.PreSound = 11;
    swType.EVA_Ready = 22;
    std::strncpy(swType.Message_Ready, "SW10 ready", sizeof(swType.Message_Ready) - 1);
    swType.LightSize = 8;
    swType.LightIntensity = 1.0;
    std::fprintf(stderr,
                 "[SW10] type-props designatable=%d sound=%d eva=%d message=%d light=%d\n",
                 swType.IsDesignatable() ? 1 : 0,
                 swType.HasSound() ? 1 : 0,
                 swType.HasEVA() ? 1 : 0,
                 swType.HasMessage() ? 1 : 0,
                 swType.HasLight() ? 1 : 0);

    // FindFirstOfAction：优先用注册表里真实存在的 Action 值反查；注册表为空
    // 时退回本类型自己的 Action，仍走同一反查实现。
    int32 probeAction = swType.Action;
    if (SuperWeaponTypeClass::Array != nullptr && SuperWeaponTypeClass::Array->Count > 0) {
        SuperWeaponTypeClass* pReal = (*SuperWeaponTypeClass::Array)[0];
        if (pReal != nullptr)
            probeAction = pReal->Action;
    }
    SuperWeaponTypeClass* pByAction = SuperWeaponTypeClass::FindFirstOfAction(probeAction);
    std::fprintf(stderr, "[SW10] FindFirstOfAction action=%d found=%s\n",
                 probeAction,
                 (pByAction != nullptr && pByAction->ID[0]) ? pByAction->ID : "(none)");

    // ---- 2. 每帧充能可用性：构造最小超武实例，驱动真实更新入口 AI() ----
    HouseClass* pHouse = HouseClass::GetHouseByIndex(0);
    SuperClass sw(&swType, pHouse);
    sw.IsDonated_ = true;
    sw.State = SWState::Ready;
    sw.IsReady_ = true;
    sw.RechargeTimer = 0;
    (void)sw.AI(false);               // -> CheckAvailability（AI 内受控消费点）
    // 无属主实例必然不可用：验证 Ready -> Idle 降级分支也真的被走到。
    SuperClass swNoOwner(&swType, nullptr);
    swNoOwner.IsDonated_ = true;
    swNoOwner.State = SWState::Ready;
    swNoOwner.IsReady_ = true;
    swNoOwner.RechargeTimer = 0;
    (void)swNoOwner.AI(false);        // -> CheckAvailability 降级
    if (pHouse != nullptr) {
        sw.State = SWState::Idle;
        sw.OnReady();                 // -> 属性查询 + FindFirstOfAction 消费点
    }

    // ---- 3. 动作函数：最小动作记录 + 直接驱动真实实现 ----
    ActionClass act;
    act.ActionIndex = 20;             // GetActionFlags 查表命中位 0 -> 2
    act.Waypoint = 0;
    const int32 flags = ActionClass::GetActionFlags(act.ActionIndex);
    std::fprintf(stderr, "[SW10] GetActionFlags action=%d flags=%d\n",
                 act.ActionIndex, flags);

    int32 wpXYZ[3] = {-1, -1, -1};
    act.GetWaypointCoord(wpXYZ);
    std::fprintf(stderr, "[SW10] GetWaypointCoord wp=%d,%d,%d\n",
                 wpXYZ[0], wpXYZ[1], wpXYZ[2]);

    CellStruct cell(-1, -1);
    const bool destroyed = act.DestroyAttached(0, 0, nullptr, &cell);
    std::fprintf(stderr, "[SW10] DestroyAttached destroyed=%d\n", destroyed ? 1 : 0);

    const bool noop = act.NoOp(0, 0, nullptr, 0);
    std::fprintf(stderr, "[SW10] NoOp result=%d\n", noop ? 1 : 0);
}
OPENYR_SMOKE_REGISTER(Sw10_Smoke)
