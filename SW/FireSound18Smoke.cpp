// ============================================================================
// WP18 超级武器开火/结束音效接回的受控 smoke 场景。
//
// 造真实 SuperWeaponTypeClass / HouseClass / SuperClass，直接调用各超武的
// 开火事件入口（LaunchNuke / LaunchForceShield / LaunchLightningStorm）与
// 结束入口 OnDone()，验证 FireSound / PostSound 的 PlayGlobal 请求确实到达
// 项目真实接口。取证方式：VocClass::GetPlayGlobalRequestCount() 前后取值，
// 并核对 GetLastPlayGlobalIndex()/GetLastPlayGlobalPriority()，不要求实际
// 出声；本文件不改任何调度点，也不新增探针到 SuperClass.cpp。
//
// 门控：OPENYR_FIRESOUND18_SMOKE + 一次性 s_done。默认路径零输出、零副作用。
// ============================================================================
#include "SuperClass.h"
#include "SuperWeaponTypeClass.h"
#include "../Houses/HouseClass.h"
#include "../Audio/VocClass.h"
#include "../Helpers/AsmUIHelpers.h"

#include <Core/SmokeRegistry.h>

#include <cstdio>
#include <cstdlib>

static void FireSound18_Smoke()
{
    if (std::getenv("OPENYR_FIRESOUND18_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    std::fprintf(stderr, "[FIRESND18-SMOKE] begin\n");

    // 真实类型实例：开火音 / 结束音字段由这些字段派生；SWAnim 等保持构造
    // 默认（nullptr），避免 smoke 创建动画、改动画面。
    SuperWeaponTypeClass type("FIRESND18");
    type.FireSound = 17;
    type.FireSoundPriority = 2;
    type.PostSound = 18;
    type.PostSoundPriority = 3;

    HouseClass house(nullptr);          // 事件入口只解引用 Owner 判空
    SuperClass sw(&type, &house);

    // 逐个真实事件入口取证：请求计数 +1，且最后一次请求的索引/优先级
    // 与类型字段一致。
    auto check = [&](const char* name, void (SuperClass::*fn)(),
                     int32 expectIndex, int32 expectPriority) -> bool {
        const int32 before = VocClass::GetPlayGlobalRequestCount();
        (sw.*fn)();                     // 真实开火/结束事件入口
        const int32 after = VocClass::GetPlayGlobalRequestCount();
        const int32 lastIndex = VocClass::GetLastPlayGlobalIndex();
        const int32 lastPrio  = VocClass::GetLastPlayGlobalPriority();
        const int32 delta = after - before;
        const bool ok = (delta == 1) &&
                        (lastIndex == expectIndex) &&
                        (lastPrio == expectPriority);
        std::fprintf(stderr,
                     "[FIRESND18-SMOKE] %s requests=%d->%d delta=%d "
                     "lastIndex=%d lastPriority=%d expect=%d/%d verify=%d\n",
                     name, before, after, delta, lastIndex, lastPrio,
                     expectIndex, expectPriority, ok ? 1 : 0);
        return ok;
    };

    bool all = true;
    all &= check("LaunchNuke",          &SuperClass::LaunchNuke,          17, 2);
    all &= check("LaunchForceShield",   &SuperClass::LaunchForceShield,   17, 2);
    all &= check("LaunchLightningStorm", &SuperClass::LaunchLightningStorm, 17, 2);
    all &= check("OnDone-post",         &SuperClass::OnDone,              18, 3);

    std::fprintf(stderr, "[FIRESND18-SMOKE] all-verify=%d done\n", all ? 1 : 0);
}
OPENYR_SMOKE_REGISTER(FireSound18_Smoke)
