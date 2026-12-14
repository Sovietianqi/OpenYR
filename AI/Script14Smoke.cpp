// 第十四轮：脚本动作语义深化的受控验证场景。
//
// 按权威跳转表（ScriptClass.cpp 的 kActionNames / tools/run_script_table_test.sh
// 的 canonical 表）逐个驱动 51..64 号动作，打印执行前后的 Mission / 目标 /
// Team 状态与超武落点，证明"设置单位任务、记录目标、写入 Team 状态"确已发生。
//
// 默认路径零副作用、零输出：env 开关 + 一次性 s_done 门控。
#include <Core/SmokeRegistry.h>

#include "ScriptClass.h"
#include "ScriptTypeClass.h"
#include "TeamClass.h"
#include "../Abstract/TechnoClass.h"
#include "../Abstract/BuildingClass.h"
#include "../Abstract/FootClass.h"
#include "../Houses/HouseClass.h"
#include "../SW/SuperClass.h"
#include "../SW/SuperWeaponTypeClass.h"
#include "../Game/Externs.h"

#include <cstdio>
#include <cstdlib>

namespace {

HouseClass* Script14_FirstHouse()
{
    if (HouseClass::Array == nullptr || HouseClass::ArrayCount <= 0) return nullptr;
    for (int32 i = 0; i < HouseClass::ArrayCount; ++i) {
        if (HouseClass::Array[i] != nullptr) return HouseClass::Array[i];
    }
    return nullptr;
}

TechnoClass* Script14_FindAnyMember(HouseClass** ppOwner)
{
    if (TechnoClass::Array == nullptr) return nullptr;
    for (int32 i = 0; i < TechnoClass::Array->Count; ++i) {
        TechnoClass* p = TechnoClass::Array->GetItem(i);
        if (p != nullptr && !p->IsDead() && p->Health > 0) {
            if (ppOwner != nullptr) *ppOwner = p->Owner;
            return p;
        }
    }
    return nullptr;
}

} // namespace

static void Script14_Smoke()
{
    if (std::getenv("OPENYR_SCRIPT14_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    std::fprintf(stderr, "[SCRIPT14] smoke begin (authoritative table 51..64)\n");

    HouseClass* pHouse = nullptr;
    TechnoClass* pMember = Script14_FindAnyMember(&pHouse);
    if (pHouse == nullptr) pHouse = Script14_FirstHouse();
    std::fprintf(stderr,
        "[SCRIPT14] house=%p member=%p tech=%d bld=%d swtypes=%d\n",
        static_cast<void*>(pHouse), static_cast<void*>(pMember),
        (TechnoClass::Array != nullptr) ? (int)TechnoClass::Array->Count : -1,
        (BuildingClass::Array != nullptr) ? (int)BuildingClass::Array->Count : -1,
        (SuperWeaponTypeClass::Array != nullptr)
            ? (int)SuperWeaponTypeClass::Array->Count : -1);

    // 给房主挂上两座"已就绪"的超时空超武，让 56/57 的空体补全分支真的发射。
    // 默认场景不加载 SuperWeaponTypes（Array 为空），故直接构造两种类型；
    // 它们随栈对象析构从全局表摘除，不影响后续帧。
    SuperWeaponTypeClass sphereType("SCRIPT14SPHERE");
    sphereType.Type = SuperWeaponType::ChronoSphere;
    sphereType.RechargeTime = 0;
    sphereType.IsPowered = false;
    sphereType.IsOneTime = false;
    SuperWeaponTypeClass warpType("SCRIPT14WARP");
    warpType.Type = SuperWeaponType::ChronoWarp;
    warpType.RechargeTime = 0;
    warpType.IsPowered = false;
    warpType.IsOneTime = false;

    SuperClass* pSphereSW = nullptr;
    SuperClass* pWarpSW = nullptr;
    if (pHouse != nullptr) {
        pSphereSW = new SuperClass(&sphereType, pHouse);
        pSphereSW->State = SWState::Ready;
        pSphereSW->RechargeTimer = 0;
        pSphereSW->IsPowered = false;   // 绕过电力门，等价于 asm 的超武就绪检查通过
        pWarpSW = new SuperClass(&warpType, pHouse);
        pWarpSW->State = SWState::Ready;
        pWarpSW->RechargeTimer = 0;
        pWarpSW->IsPowered = false;
    }

    // 默认场景只有一座建筑且可能属于房主；临时把它当"敌对建筑"供 56/57
    // 的 PickEnemyStructure/fallback 选中，循环结束后原样还原。
    BuildingClass* pProbeEnemy = nullptr;
    HouseClass* pSavedEnemyOwner = nullptr;
    if (BuildingClass::Array != nullptr && BuildingClass::Array->Count > 0) {
        pProbeEnemy = (*BuildingClass::Array)[0];
        if (pProbeEnemy != nullptr) {
            pSavedEnemyOwner = pProbeEnemy->Owner;
            pProbeEnemy->Owner = nullptr;
        }
    }

    for (int32 action = 51; action <= 64; ++action) {
        ScriptTypeClass type("SCRIPT14");
        type.AddCommand(action, 0);

        TeamClass team(nullptr, pHouse, 0);
        if (pMember != nullptr) team.Members.Add(pMember);

        ScriptClass script(&type, &team);
        const int32 lineBefore = script.GetLine();
        script.Execute();

        AbstractClass* target = team.ITarget;
        const int32 sphereState = (pSphereSW != nullptr)
            ? static_cast<int32>(pSphereSW->State) : -1;
        const int32 warpState = (pWarpSW != nullptr)
            ? static_cast<int32>(pWarpSW->State) : -1;
        std::fprintf(stderr,
            "[SCRIPT14] action=%2d %-26s line=%d->%d mission=%d target=%p "
            "executed=%d success=%d sphere=%d warp=%d\n",
            action, ScriptClass::GetActionName(action), lineBefore, script.GetLine(),
            team.CurrentMission, static_cast<void*>(target),
            team.ActionExecuted ? 1 : 0, team.AchievedSuccess ? 1 : 0,
            sphereState, warpState);
    }

    if (pProbeEnemy != nullptr) pProbeEnemy->Owner = pSavedEnemyOwner;
    delete pSphereSW;
    delete pWarpSW;
    std::fprintf(stderr, "[SCRIPT14] smoke end\n");
}

OPENYR_SMOKE_REGISTER(Script14_Smoke)

// ---------------------------------------------------------------------------
// 甄别 smoke：AIScriptClass_NotLastAction (asm 0x5CA2A0)
//   eax=[ecx+24h] / ecx=[ecx+2Ch] / cmp ecx,[eax+0A0h] / sbb / neg
//   —— 无符号比较：CurrentLine < (uint)ActionsCount 时为 1。
//   本树等价实现 ScriptClass::Not_Last_Action (ScriptClass.cpp:1524)，
//   已由 TeamClass_Update 在推页后真实调用；本场景只锁定其边界语义。
// ---------------------------------------------------------------------------
static void NotLastAction_Smoke()
{
    if (std::getenv("OPENYR_NOTLASTACTION_SMOKE") == nullptr) return;
    static bool d = false;
    if (d) return;
    d = true;

    ScriptTypeClass type("NLASTPROBE");
    type.AddCommand(0, 0);
    type.AddCommand(1, 0);
    type.AddCommand(2, 0);              // ActionsCount == 3

    ScriptClass script(&type);
    script.CurrentLine = 0;
    const bool at0 = script.Not_Last_Action();    // 0 < 3   -> true
    script.CurrentLine = 2;
    const bool at2 = script.Not_Last_Action();    // 2 < 3   -> true
    script.CurrentLine = 3;
    const bool at3 = script.Not_Last_Action();    // 3 < 3   -> false
    script.CurrentLine = -1;
    const bool atNeg1 = script.Not_Last_Action(); // 0xFFFFFFFF < 3 -> false(无符号)

    ScriptClass orphan(nullptr);
    const bool noType = orphan.Not_Last_Action();  // 空模板 -> false(安全卫)

    const bool ok = at0 && at2 && !at3 && !atNeg1 && !noType;
    std::fprintf(stderr,
        "[NLAST] at0=%d at2=%d at3=%d atNeg1=%d noType=%d ok=%d cnt=%d\n",
        at0 ? 1 : 0, at2 ? 1 : 0, at3 ? 1 : 0, atNeg1 ? 1 : 0,
        noType ? 1 : 0, ok ? 1 : 0, type.GetCommandCount());
}
OPENYR_SMOKE_REGISTER(NotLastAction_Smoke)
