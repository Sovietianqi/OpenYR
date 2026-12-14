// ============================================================================
// WP23 AI / 弹头链受控 smoke 场景
//
// 甄别结论（逐 proc 读 asm 后）：
//   - AITriggerTypeClass_HouseOwns  -> 本树 AITriggerTypeClass::OwnerHouseOwns
//   - AITriggerTypeClass_EnemyOwns  -> 本树 AITriggerTypeClass::EnemyHouseOwns
//   - BulletTypeClass_SetSpawnDelay -> 本树 BulletTypeClass::SetSpawnDelay
//   三者已有功能等价实现并接入真实链（ConditionMet / InitScalable），
//   故不重复补同名实现。本场景只验证这些既存实现在真实数据结构上可观测。
//
// asm 依据：
//   HouseOwns 108828..109021 / EnemyOwns 109321..109514：
//     objCondition->GetType (vtbl+0x40) 取下标 -> WhatAmI (vtbl+0x2C)
//     映射四张 Owned*Types 计数器 -> GetItemCount -> params.cond 比较器
//     (0:< 1:<= 2:== 3:>= 4:> 5:!=) 与 params.arg 比较。
//     HouseOwns 计 target(第2参数)，EnemyOwns 计 Owner(第1参数)。
//   SetSpawnDelay 254147..254156：写 ecx+SpawnDelay_（紧跟 SpawnDelay 的
//     缩放槽，本树 ScaledSpawnDelay）；唯一调用者 BulletClass_InitScalable
//     251529..251538：Scaled = SpawnDelay + max(0, bullets-5)/3。
//
// 默认路径零副作用、零输出；仅 OPENYR_WP23_AIWARHEAD_SMOKE=1 时一次性驱动。
// ============================================================================
#include <Core/SmokeRegistry.h>
#include "AITriggerTypeClass.h"
#include "../Houses/HouseClass.h"
#include "../Abstract/UnitTypeClass.h"
#include "../Combat/BulletTypeClass.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

static void WP23_AIWARHEAD_Smoke()
{
    if (std::getenv("OPENYR_WP23_AIWARHEAD_SMOKE") == nullptr) return;
    static bool d = false;
    if (d) return;
    d = true;

    // ---- 1) EnemyOwns / HouseOwns：Houses + TechnoType + 比较器 ----
    // 栈上构造，不进 vec_UnitTypes / vec_Houses，默认链与后续帧零污染。
    UnitTypeClass probeType;
    probeType.ArrayIndex = 1;           // 合法类型下标（< MaxTypeCounts）
    const int32 idx = probeType.GetArrayIndex();

    HouseClass owner(nullptr);
    HouseClass enemy(nullptr);
    owner.OwnedUnitTypeCounts[idx] = 5;
    enemy.OwnedUnitTypeCounts[idx] = 1;

    AITriggerTypeClass trig("WP23SMKAIT");
    trig.ConditionObject = &probeType;
    // params.arg (+0) = 3, params.cond (+4) = 3(>=)
    const int32 operand = 3;
    const int32 comparator = 3;
    std::memcpy(trig.Params + 0, &operand, sizeof(operand));
    std::memcpy(trig.Params + 4, &comparator, sizeof(comparator));

    int32 enemyMeasured = -1;
    int32 ownMeasured = -1;
    // asm EnemyOwns 计 Owner：传入 owner(计数 5) -> 5 >= 3 -> true
    const bool enemyOwns = trig.EnemyHouseOwns(&owner, &enemy, &enemyMeasured);
    // asm HouseOwns 计 target：传入 owner 作 target(计数 5) -> true
    const bool houseOwns = trig.OwnerHouseOwns(&enemy, &owner, &ownMeasured);
    std::fprintf(stderr,
        "[WP23AIW] EnemyOwns=%d measured=%d expect=5 true\n",
        enemyOwns ? 1 : 0, static_cast<int>(enemyMeasured));
    std::fprintf(stderr,
        "[WP23AIW] HouseOwns=%d measured=%d expect=5 true\n",
        houseOwns ? 1 : 0, static_cast<int>(ownMeasured));

    // 计数值换成 1（<3）时比较器应翻转为 false，验证不是恒真。
    owner.OwnedUnitTypeCounts[idx] = 1;
    int32 lowMeasured = -1;
    const bool low = trig.EnemyHouseOwns(&owner, &enemy, &lowMeasured);
    std::fprintf(stderr,
        "[WP23AIW] EnemyOwns(low)=%d measured=%d expect=1 false\n",
        low ? 1 : 0, static_cast<int>(lowMeasured));

    // ---- 2) SetSpawnDelay：BulletType 缩放延迟槽 ----
    BulletTypeClass probeBullet("WP23SMKBT");
    const int32 before = probeBullet.ScaledSpawnDelay;
    probeBullet.SetSpawnDelay(11);
    const int32 after = probeBullet.ScaledSpawnDelay;
    std::fprintf(stderr,
        "[WP23AIW] SetSpawnDelay before=%d after=%d expect=11 match=%d\n",
        static_cast<int>(before), static_cast<int>(after), (after == 11) ? 1 : 0);

    std::fprintf(stderr, "[WP23AIW] smoke done\n");
}
OPENYR_SMOKE_REGISTER(WP23_AIWARHEAD_Smoke)
