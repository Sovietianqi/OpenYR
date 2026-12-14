#include "ScriptClass.h"
#include "ScriptTypeClass.h"
#include "TeamClass.h"
#include "TeamTypeClass.h"
#include "AITeamClass.h"
#include "../Abstract/TechnoClass.h"
#include "../Abstract/TechnoTypeClass.h"
#include "../Abstract/FootClass.h"
#include "../Abstract/ObjectClass.h"
#include "../Abstract/BuildingClass.h"
#include "../Abstract/BuildingTypeClass.h"
#include "../Houses/HouseClass.h"
#include "../Game/Game.h"
#include "../Game/Externs.h"
#include "../Scenario/ScenarioClass.h"
#include "../Map/MapClass.h"
#include "../Map/CellClass.h"
#include "../Math/CoordStruct.h"
#include "../Rendering/DisplayClass.h"
#include "../Audio/ThemeClass.h"
#include "../Audio/VocClass.h"
#include "../SW/SuperClass.h"

#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <cmath>

// ============================================================================
// ScriptClass.cpp —— AI 队伍脚本虚拟机
//
// 原版把脚本动作表放在 TeamClass_Update 的
//     cmp eax, 40h ; switch 65 cases
//     jmp ds:switch_Team_ScriptCmd[eax*4]
// 跳转表（asm 1529843 起，.data 段）逐项列出 ScriptCmd_* 语义。本文件的
// kActionNames / DispatchAction 与那张表**逐项对应**（0..64），编号不再自造。
//
// 执行模型与原版的差异（有意为之，已在 audits/wp-A-脚本动作表.md 记录）：
//   原版：动作处理函数写 TeamClass.AE(+0x80)"本行动作已完成"，TeamClass_Update
//         下一帧看到它才 StepToNextLine。
//   本树：处理函数直接调用 AdvanceLine()。TeamClass::Update 里那条
//         `if (ActionExecuted) StepToNextLine()` 因此在本树是空转路径；
//         凡调用 TeamClass 里旧的 Team_* 动作过程（它们仍会写 AE），
//         这里都显式清掉 Team->ActionExecuted，避免二次推页。
// ============================================================================

namespace {

// asm: TeamClass_Update case 5 —— FrameTimer 时长 = arg*3*5 = arg*15 帧。
constexpr int32 kGuardAreaFramesPerArg = 15;

// asm: FootClass_Exists —— 活着、血量 > 0。
inline bool IsUsableTechno(TechnoClass* pTech) {
    return pTech != nullptr && !pTech->IsDead() && pTech->Health > 0;
}

// OPENYR_AI9_SMOKE=1：本 cpp 脚本命令读取接线的门（默认关闭）。
bool Ai9SmokeOn() {
    static const bool on = (std::getenv("OPENYR_AI9_SMOKE") != nullptr);
    return on;
}

inline TechnoClass* FirstUsableMember(TeamClass* pTeam) {
    if (pTeam == nullptr) return nullptr;
    for (int32 i = 0; i < pTeam->Members.Count; ++i) {
        if (IsUsableTechno(pTeam->Members[i])) return pTeam->Members[i];
    }
    return nullptr;
}

// asm: Team_AttackTargetType 的索敌结果被写成"成员目标"。本树没有
//   TechnoClass::SelectAutoTarget，直接按"最近的敌对 Techno"挑一个。
TechnoClass* FindNearestHostile(TeamClass* pTeam) {
    if (pTeam == nullptr || pTeam->Owner == nullptr || TechnoClass::Array == nullptr) {
        return nullptr;
    }
    TechnoClass* pAnchor = FirstUsableMember(pTeam);
    if (pAnchor == nullptr) return nullptr;

    const CoordStruct from = pAnchor->GetCoords();
    TechnoClass* pBest = nullptr;
    int64 bestDist = 0;

    for (int32 i = 0; i < TechnoClass::Array->Count; ++i) {
        TechnoClass* pTech = TechnoClass::Array->GetItem(i);
        if (!IsUsableTechno(pTech)) continue;
        if (pTech->Owner == nullptr) continue;
        if (pTech->Owner == pTeam->Owner) continue;
        if (pTeam->Owner->IsAlliedWith(pTech->Owner)) continue;

        const CoordStruct at = pTech->GetCoords();
        const int64 dx = static_cast<int64>(at.X) - static_cast<int64>(from.X);
        const int64 dy = static_cast<int64>(at.Y) - static_cast<int64>(from.Y);
        const int64 dist = dx * dx + dy * dy;
        if (pBest == nullptr || dist < bestDist) {
            pBest = pTech;
            bestDist = dist;
        }
    }
    return pBest;
}

// asm: CellClass_GetAircraftOrTerrain —— 格子上可交互的对象（含桥面位）。
inline ObjectClass* CellObjectAt(CellClass* pCell) {
    if (pCell == nullptr) return nullptr;
    return pCell->GetAircraftOrTerrain(
        pCell->HasFlag(CellFlags::BridgeHead) ? 1 : 0, false);
}

// 按对象坐标建"目标"：原版把建筑/单位设成成员目标。
inline void OrderTarget(TeamClass* pTeam, AbstractClass* pTarget, Mission mission) {
    if (pTeam == nullptr || pTarget == nullptr) return;
    // 诊断：脚本下令的目标若判成"友军"，Can_Fire 的友军门会永远返回
    //   fsMovement，单位于是追着友军跑却一枪不放。用 OPENYR_ATKDBG 打出来。
    if (std::getenv("OPENYR_ATKDBG") != nullptr) {
        const AbstractType w = pTarget->WhatAmI();
        if (w == AbstractType::Unit || w == AbstractType::Infantry
         || w == AbstractType::Building || w == AbstractType::Aircraft) {
            TechnoClass* pT = static_cast<TechnoClass*>(pTarget);
            static int32 s_on = 0;
            if (++s_on <= 24)
                std::fprintf(stderr,
                    "[ORDTGT] f=%d team=%s own=%p tgt=%p tgtOwn=%p ally=%d mission=%d\n",
                    (int)Game::CurrentFrame,
                    (pTeam->Type != nullptr) ? pTeam->Type->ID : "?",
                    static_cast<void*>(pTeam->Owner), static_cast<void*>(pTarget),
                    static_cast<void*>(pT->Owner),
                    (pTeam->Owner != nullptr) ? (pT->Owner != nullptr ? (pTeam->Owner->Is_Ally(pT->Owner) ? 1 : 0) : -1) : -2,
                    (int)mission);
        }
    }
    pTeam->AssignTargetToAll(pTarget);
    pTeam->AssignMissionToAll(mission);
    for (int32 i = 0; i < pTeam->Members.Count; ++i) {
        TechnoClass* pTech = pTeam->Members[i];
        if (!IsUsableTechno(pTech)) continue;
        pTech->Assign_Target(pTarget);          // asm: TechnoClass::Assign_Target
    }
}

// 最近的本方建筑；bunkerOnly 时优先挑能驻军的（BuildingTypeClass::Bunker）。
BuildingClass* FindFriendlyBuilding(TeamClass* pTeam, bool bunkerOnly) {
    if (pTeam == nullptr || pTeam->Owner == nullptr) return nullptr;
    TechnoClass* pAnchor = FirstUsableMember(pTeam);
    if (pAnchor == nullptr) return nullptr;

    const CoordStruct from = pAnchor->GetCoords();
    BuildingClass* pBest = nullptr;
    int64 bestDist = 0;

    for (int32 i = 0; i < pTeam->Owner->OwnedBuildings.Count; ++i) {
        BuildingClass* pBuilding = pTeam->Owner->OwnedBuildings[i];
        if (pBuilding == nullptr || pBuilding->IsDead()) continue;
        if (bunkerOnly && pBuilding->Type != nullptr && !pBuilding->Type->Bunker) continue;

        const CoordStruct at = pBuilding->GetCoords();
        const int64 dx = static_cast<int64>(at.X) - static_cast<int64>(from.X);
        const int64 dy = static_cast<int64>(at.Y) - static_cast<int64>(from.Y);
        const int64 dist = dx * dx + dy * dy;
        if (pBest == nullptr || dist < bestDist) {
            pBest = pBuilding;
            bestDist = dist;
        }
    }
    return pBest;
}

} // namespace

// ============================================================================
// 原版动作语义表 —— asm: switch_Team_ScriptCmd（65 项跳转表）
//   顺序严格照抄跳转表，不得重排。
//   注：功能指标矩阵 A2 的草稿把 51..64 写成 PlayAnimType / FireAtAssigned /
//   GatherAtAssigned / AttackAssigned / ChronoWarpAssigned / CaptureAssigned /
//   MoveToCell / AttackCell / AttackMove / EnterBuilding / GarrisonStructure /
//   MoveToCellFar / ClearAssigned / FollowAssigned。该草稿仅 51 与权威表一致；
//   外部 RA2 脚本动作表也证实 52=DisplayTalkBubble、53/54=GatherAtEnemy/
//   FriendlyBase、56/57=ChronoSphere/ChronoWarpToStructure、64=GarrisonStructure。
//   因此本文件只对下表（=asm 权威跳转表）的 51..64 深化语义。
// ============================================================================
static const char* const kActionNames[] = {
    /* 0  */ "AttackTargetType",
    /* 1  */ "AttackWaypoint",
    /* 2  */ "GoBerzerk",
    /* 3  */ "MoveToWaypoint",
    /* 4  */ "MoveIntoCellTag",
    /* 5  */ "GuardArea",
    /* 6  */ "JumpToLine",
    /* 7  */ "ForcePlayerWin",
    /* 8  */ "Unload",
    /* 9  */ "Deploy",
    /* 10 */ "FollowFriendlies",
    /* 11 */ "AssignNewMission",
    /* 12 */ "SetGlobal",
    /* 13 */ "PlayIdleAnim",
    /* 14 */ "LoadOntoTransport",
    /* 15 */ "SpyStructureAtWaypoint",
    /* 16 */ "PatrolToWaypoint",
    /* 17 */ "JumpToScriptType",
    /* 18 */ "JoinTeam",
    /* 19 */ "Panic",
    /* 20 */ "SetOwningHouseType",
    /* 21 */ "Scatter",
    /* 22 */ "RunToShroud",
    /* 23 */ "ForcePlayerLoss",
    /* 24 */ "PlayVox",
    /* 25 */ "PlayVoc",
    /* 26 */ "PlayMovie",
    /* 27 */ "PlayTheme",
    /* 28 */ "ReduceOreOnCell",
    /* 29 */ "BeginProduction",
    /* 30 */ "ForceSale",
    /* 31 */ "Suicide",
    /* 32 */ "StartLightningStorm",
    /* 33 */ "EndLightningStorm",
    /* 34 */ "CenterView",
    /* 35 */ "ShroudMap",
    /* 36 */ "RevealMap",
    /* 37 */ "Leave",
    /* 38 */ "ClearGlobal",
    /* 39 */ "SetLocal",
    /* 40 */ "ClearLocal",
    /* 41 */ "Unpanic",
    /* 42 */ "SetFacing",
    /* 43 */ "WaitUntilLoaded",
    /* 44 */ "UnloadTRUCKB",
    /* 45 */ "LoadTRUCKA",
    /* 46 */ "AttackEnemyStructure",
    /* 47 */ "MoveToEnemyStructure",
    /* 48 */ "Scout",
    /* 49 */ "RepeatUntilSuccess",
    /* 50 */ "Flash",
    /* 51 */ "PlayAnimType",
    /* 52 */ "DisplayTalkBubble",
    /* 53 */ "GatherAtEnemyBase",
    /* 54 */ "GatherAtFriendlyBase",
    /* 55 */ "IronCurtain",
    /* 56 */ "ChronoSphereToStructure",
    /* 57 */ "ChronoWarpToStructure",
    /* 58 */ "MoveToFriendlyStructure",
    /* 59 */ "AttackStructureAtWaypoint",
    /* 60 */ "EnterGrinder",
    /* 61 */ "EnterTankBunker",
    /* 62 */ "EnterBioReactor",
    /* 63 */ "EnterBattleBunker",
    /* 64 */ "GarrisonStructure"
};

const char* ScriptClass::GetActionName(int32 action) {
    const int32 count = static_cast<int32>(sizeof(kActionNames) / sizeof(kActionNames[0]));
    if (action < 0 || action >= count) return "Invalid";
    return kActionNames[action];
}

int32 ScriptClass::GetActionCount() {
    return static_cast<int32>(sizeof(kActionNames) / sizeof(kActionNames[0]));
}

const char* ScriptClass::GetActionHandlerName(int32 action) {
    static const char* const kHandlers[] = {
        "Action_AttackTargetType", "Action_AttackWaypoint", "Action_GoBerzerk",
        "Action_MoveToWaypoint", "Action_MoveIntoCellTag", "Action_GuardArea",
        "Action_JumpToLine", "Action_ForcePlayerWin", "Action_Unload",
        "Action_Deploy", "Action_FollowFriendlies", "Action_AssignNewMission",
        "Action_SetGlobal", "Action_PlayIdleAnim", "Action_LoadOntoTransport",
        "Action_SpyStructureAtWaypoint", "Action_PatrolToWaypoint",
        "Action_JumpToScriptType", "Action_JoinTeam", "Action_Panic",
        "Action_SetOwningHouseType", "Action_Scatter", "Action_RunToShroud",
        "Action_ForcePlayerLoss", "Action_PlayVox", "Action_PlayVoc",
        "Action_PlayMovie", "Action_PlayTheme", "Action_ReduceOreOnCell",
        "Action_BeginProduction", "Action_ForceSale", "Action_Suicide",
        "Action_StartLightningStorm", "Action_EndLightningStorm",
        "Action_CenterView", "Action_ShroudMap", "Action_RevealMap",
        "Action_Leave", "Action_ClearGlobal", "Action_SetLocal",
        "Action_ClearLocal", "Action_Unpanic", "Action_SetFacing",
        "Action_WaitUntilLoaded", "Action_UnloadTRUCKB", "Action_LoadTRUCKA",
        "Action_AttackEnemyStructure", "Action_MoveToEnemyStructure",
        "Action_Scout", "Action_RepeatUntilSuccess", "Action_Flash",
        "Action_PlayAnimType", "Action_DisplayTalkBubble",
        "Action_GatherAtEnemyBase", "Action_GatherAtFriendlyBase",
        "Action_IronCurtain", "Action_ChronoSphereToStructure",
        "Action_ChronoWarpToStructure", "Action_MoveToFriendlyStructure",
        "Action_AttackStructureAtWaypoint", "Action_EnterGrinder",
        "Action_EnterTankBunker", "Action_EnterBioReactor",
        "Action_EnterBattleBunker", "Action_GarrisonStructure"
    };
    const int32 count = static_cast<int32>(sizeof(kHandlers) / sizeof(kHandlers[0]));
    if (action < 0 || action >= count) return "None";
    return kHandlers[action];
}

ScriptClass::ScriptClass(ScriptTypeClass* pScriptType) noexcept
    : ScriptType(pScriptType), CurrentAction(0), CurrentLine(0),
      IsScriptActive(true), IsScriptComplete(false), WaitTimer(0), LoopCount(0),
      RepeatCount(0), ActionTimer(0), Team(nullptr),
      FailedAttempts(0), LastExecutedFrame(0) {
}

ScriptClass::ScriptClass(ScriptTypeClass* pScriptType, TeamClass* pTeam) noexcept
    : ScriptType(pScriptType), CurrentAction(0), CurrentLine(0),
      IsScriptActive(true), IsScriptComplete(false), WaitTimer(0), LoopCount(0),
      RepeatCount(0), ActionTimer(0), Team(pTeam),
      FailedAttempts(0), LastExecutedFrame(0) {
}

ScriptClass::~ScriptClass() {
}

void ScriptClass::Execute() {
    if (!IsScriptActive || IsScriptComplete) return;
    if (!ScriptType) return;

    if (WaitTimer > 0) {
        --WaitTimer;
        if (WaitTimer > 0) return;
    }

    if (ActionTimer > 0) {
        --ActionTimer;
        if (ActionTimer > 0) return;
    }

    if (CurrentLine < 0 || CurrentLine >= ScriptType->GetTotalActionCount()) {
        IsScriptComplete = true;
        IsScriptActive = false;
        return;
    }

    int32 action = 0;
    int32 argument = 0;
    // 开关打开时，逐行取令改走 ScriptTypeClass::GetCommand（与直接读
    // ScriptActions[index] 完全等价的 const 访问器），让命令表查询进入
    // 每一帧的真实脚本执行链；默认路径保持原来的直接读取。
    if (Ai9SmokeOn()) {
        ScriptType->GetCommand(CurrentLine, &action, &argument);
        static int32 s_probe = 0;
        if (s_probe++ == 0) {
            std::fprintf(stderr, "[AI9] script exec line=%d action=%d arg=%d\n",
                         (int)CurrentLine, (int)action, (int)argument);
        }
    } else {
        action = ScriptType->ScriptActions[CurrentLine].Action;
        argument = ScriptType->ScriptActions[CurrentLine].Argument;
    }

    // OPENYR_TRIGDBG 下的脚本行追踪：把"本次派发的是第几行、哪个动作、
    // 由哪个处理函数执行"打到 stderr。GetLine / GetActionCount /
    // GetActionName / GetActionHandlerName 是这条日志的取值入口。
    static const bool s_Dbg = (std::getenv("OPENYR_TRIGDBG") != nullptr);
    if (s_Dbg) {
        std::fprintf(stderr,
            "[TEAMSCRIPT] f=%d script=%s line=%d/%d action=%d/%d(%s) handler=%s arg=%d team=%p\n",
            (int)Game::CurrentFrame,
            (ScriptType->ID != nullptr) ? ScriptType->ID : "?",
            (int)GetLine(), (int)ScriptType->ActionsCount,
            (int)action, (int)GetActionCount(),
            GetActionName(action), GetActionHandlerName(action),
            (int)argument, static_cast<void*>(Team));
    }

    DispatchAction(action, argument);

    LastExecutedFrame = Game::CurrentFrame;
}

// ============================================================================
// DispatchAction —— 编号 → 语义 的唯一权威入口
//   asm: TeamClass_Update 的 `cmp eax,40h / jmp ds:switch_Team_ScriptCmd[eax*4]`
//   （跳转表 65 项，asm 1529843）。越界（>64）在原版走 default：什么都不做、
//   也不推进 —— 这里保持同样语义（不推进，避免把坏数据当成功）。
// ============================================================================
void ScriptClass::DispatchAction(int32 action, int32 argument) {
    switch (action) {
        case 0:  Action_AttackTargetType(argument);        break;
        case 1:  Action_AttackWaypoint(argument);          break;
        case 2:  Action_GoBerzerk(argument);               break;
        case 3:  Action_MoveToWaypoint(argument);          break;
        case 4:  Action_MoveIntoCellTag(argument);         break;
        case 5:  Action_GuardArea(argument);               break;
        case 6:  Action_JumpToLine(argument);              break;
        case 7:  Action_ForcePlayerWin(argument);          break;
        case 8:  Action_Unload(argument);                  break;
        case 9:  Action_Deploy(argument);                  break;
        case 10: Action_FollowFriendlies(argument);        break;
        case 11: Action_AssignNewMission(argument);        break;
        case 12: Action_SetGlobal(argument);               break;
        case 13: Action_PlayIdleAnim(argument);            break;
        case 14: Action_LoadOntoTransport(argument);       break;
        case 15: Action_SpyStructureAtWaypoint(argument);  break;
        case 16: Action_PatrolToWaypoint(argument);        break;
        case 17: Action_JumpToScriptType(argument);        break;
        case 18: Action_JoinTeam(argument);                break;
        case 19: Action_Panic(argument);                   break;
        case 20: Action_SetOwningHouseType(argument);      break;
        case 21: Action_Scatter(argument);                 break;
        case 22: Action_RunToShroud(argument);             break;
        case 23: Action_ForcePlayerLoss(argument);         break;
        case 24: Action_PlayVox(argument);                 break;
        case 25: Action_PlayVoc(argument);                 break;
        case 26: Action_PlayMovie(argument);               break;
        case 27: Action_PlayTheme(argument);               break;
        case 28: Action_ReduceOreOnCell(argument);         break;
        case 29: Action_BeginProduction(argument);         break;
        case 30: Action_ForceSale(argument);               break;
        case 31: Action_Suicide(argument);                 break;
        case 32: Action_StartLightningStorm(argument);     break;
        case 33: Action_EndLightningStorm(argument);       break;
        case 34: Action_CenterView(argument);              break;
        case 35: Action_ShroudMap(argument);               break;
        case 36: Action_RevealMap(argument);               break;
        case 37: Action_Leave(argument);                   break;
        case 38: Action_ClearGlobal(argument);             break;
        case 39: Action_SetLocal(argument);                break;
        case 40: Action_ClearLocal(argument);              break;
        case 41: Action_Unpanic(argument);                 break;
        case 42: Action_SetFacing(argument);               break;
        case 43: Action_WaitUntilLoaded(argument);         break;
        case 44: Action_UnloadTRUCKB(argument);            break;
        case 45: Action_LoadTRUCKA(argument);              break;
        case 46: Action_AttackEnemyStructure(argument);    break;
        case 47: Action_MoveToEnemyStructure(argument);    break;
        case 48: Action_Scout(argument);                   break;
        case 49: Action_RepeatUntilSuccess(argument);      break;
        case 50: Action_Flash(argument);                   break;
        case 51: Action_PlayAnimType(argument);            break;
        case 52: Action_DisplayTalkBubble(argument);       break;
        case 53: Action_GatherAtEnemyBase(argument);       break;
        case 54: Action_GatherAtFriendlyBase(argument);    break;
        case 55: Action_IronCurtain(argument);             break;
        case 56: Action_ChronoSphereToStructure(argument); break;
        case 57: Action_ChronoWarpToStructure(argument);   break;
        case 58: Action_MoveToFriendlyStructure(argument); break;
        case 59: Action_AttackStructureAtWaypoint(argument); break;
        case 60: Action_EnterGrinder(argument);            break;
        case 61: Action_EnterTankBunker(argument);         break;
        case 62: Action_EnterBioReactor(argument);         break;
        case 63: Action_EnterBattleBunker(argument);       break;
        case 64: Action_GarrisonStructure(argument);       break;
        default: break;   // asm default: 不推进、不置位
    }
}

// ----------------------------------------------------------------------------
// 参数解析：waypoint 编号。原版直接 Scenario_GetWaypointCell(arg)，越界会
// 落到 home cell；这里显式校验，坏参数一律退化为"本行什么都不做"。
// ----------------------------------------------------------------------------
bool ScriptClass::ResolveWaypoint(int32 argument, CellStruct* pOut) const {
    if (pOut == nullptr) return false;
    if (ScenarioClass::Instance == nullptr) return false;
    if (argument < 0 || argument >= ScenarioClass::MaxWaypoints) return false;
    if (!ScenarioClass::Instance->IsDefinedWaypoint(argument)) return false;
    *pOut = ScenarioClass::Instance->GetWaypointCoords(argument);
    return true;
}

// 内部兜底（不是原版动作 7！）：越界参数落到这里，等效 Action_Wait(0)。
void ScriptClass::Action_Wait(int32 argument) {
    WaitTimer = (argument > 0) ? argument : 0;
    AdvanceLine();
}

// ============================================================================
// 0 AttackTargetType  (asm ScriptCmd_AttackTargetType / Team_AttackTargetType)
//   无目标时按 TargetTypeToFlags(arg) 自动索敌；有目标则保持本行直到目标消失。
//   本树用"最近的敌对 Techno"替代 SelectAutoTarget(flags)。
// ============================================================================
void ScriptClass::Action_AttackTargetType(int32 argument) {
    (void)argument;
    if (Team == nullptr) { AdvanceLine(); return; }

    AbstractClass* pTarget = Team->ITarget;
    if (pTarget != nullptr) {
        TechnoClass* pTech = (pTarget->WhatAmI() == AbstractType::Unit ||
                              pTarget->WhatAmI() == AbstractType::Infantry ||
                              pTarget->WhatAmI() == AbstractType::Building ||
                              pTarget->WhatAmI() == AbstractType::Aircraft)
                                 ? static_cast<TechnoClass*>(pTarget) : nullptr;
        if (pTech == nullptr || pTech->IsDead()) {
            Team->AssignTargetToAll(nullptr);
            pTarget = nullptr;
        }
    }

    if (pTarget == nullptr) {
        TechnoClass* pEnemy = FindNearestHostile(Team);
        if (pEnemy != nullptr) {
            OrderTarget(Team, pEnemy, Mission::Attack);
            return;                       // 目标已下达，本行保持
        }
        AdvanceLine();                    // 无敌人：原版在此置 +0x80
        return;
    }
    // 已有目标：不重复下命令，等它消失。
}

// ============================================================================
// 1 AttackWaypoint (asm Team_AttackWaypoint)
//   路径点格上有对象 → 打那个对象；空格 → 开过去。成员还有弹药就保持本行。
// ============================================================================
void ScriptClass::Action_AttackWaypoint(int32 argument) {
    if (Team == nullptr) { AdvanceLine(); return; }

    CellStruct cell;
    if (!ResolveWaypoint(argument, &cell)) { Action_Wait(0); return; }

    if (Team->ITarget == nullptr && LoopCount == 0) {
        LoopCount = 1;                    // 本行只下令一次，之后只等弹药/目标
        CellClass* pCell = TheMap ? TheMap->GetCellAt(cell) : nullptr;
        ObjectClass* pObject = CellObjectAt(pCell);
        if (pObject != nullptr) {
            OrderTarget(Team, pObject, Mission::Attack);
        } else {
            Team->MoveToLocation(Math::CellToCoord(cell));
        }
    }

    if (Team->ITarget != nullptr) return;          // 还在打，保持

    // asm: loc_6ECA18 —— 全员 Ammo 归零才收尾。
    for (int32 i = 0; i < Team->Members.Count; ++i) {
        TechnoClass* pTech = Team->Members[i];
        if (IsUsableTechno(pTech) && pTech->TechnoType != nullptr &&
            pTech->TechnoType->Ammo > 0) {
            return;
        }
    }
    AdvanceLine();
}

// ============================================================================
// 2 GoBerzerk
//   ★ asm 事实：case 2 直接 pop/retn —— 既不做事也不置 +0x80，脚本会永远
//     停在这一行（ModEnc 亦记为 "does nothing"）。本树刻意不复刻这个死锁：
//     改成"全队转入 Hunt（见到就打）并推进"，否则任何含 2 的脚本会卡死。
//     偏差已记入 audits/wp-A-脚本动作表.md。
// ============================================================================
void ScriptClass::Action_GoBerzerk(int32 argument) {
    (void)argument;
    if (Team != nullptr) {
        Team->AssignMissionToAll(Mission::Hunt);
    }
    AdvanceLine();
}

// ============================================================================
// 3 MoveToWaypoint (asm Team_MoveToWaypoint)
// ============================================================================
void ScriptClass::Action_MoveToWaypoint(int32 argument) {
    if (Team == nullptr) { AdvanceLine(); return; }

    CellStruct cell;
    if (!ResolveWaypoint(argument, &cell)) { Action_Wait(0); return; }

    Team->MoveToLocation(Math::CellToCoord(cell));
    AdvanceLine();
}

// ============================================================================
// 4 MoveIntoCellTag (asm ScriptCmd_MoveIntoCellTag)
//   参数是打包的格子索引：低 7 位 = X（有符号），高位 = Y（arg >> 7）。
//   asm: and edx,7Fh / sar eax,7 / Map::Coord_Cell。
// ============================================================================
void ScriptClass::Action_MoveIntoCellTag(int32 argument) {
    if (Team == nullptr) { AdvanceLine(); return; }

    int32 cx = argument & 0x7F;
    if (cx & 0x40) cx -= 0x80;           // 7 位有符号
    const int32 cy = argument >> 7;

    CellClass* pCell = (TheMap != nullptr) ? TheMap->GetCellAt(cx, cy) : nullptr;
    if (pCell == nullptr) { Action_Wait(0); return; }   // 越界 → 不动作

    CoordStruct dest;
    pCell->ConvertCoords(&dest);
    Team->MoveToLocation(dest);
    AdvanceLine();
}

// ============================================================================
// 5 GuardArea (asm ScriptCmd_GuardArea)
//   首次进入时起 FrameTimer（时长 arg*15 帧）并让全队区域警戒；计时到点才推进。
//   LoopCount 用作"本行已起过计时器"的标记（AdvanceLine 会清零）。
// ============================================================================
void ScriptClass::Action_GuardArea(int32 argument) {
    if (Team == nullptr) { AdvanceLine(); return; }

    if (Team->GuardAreaTimer <= 0 && LoopCount == 0) {
        TechnoClass* pAnchor = FirstUsableMember(Team);
        CoordStruct center = (pAnchor != nullptr) ? pAnchor->GetCoords()
                                                  : CoordStruct(0, 0, 0);
        Team->GuardArea(center, 3 * 256);
        const int32 frames = argument * kGuardAreaFramesPerArg;
        // +1 是"未启动/已到点"的哨兵：Update 每帧 -1，减到 1 的那一帧收尾。
        Team->GuardAreaTimer = (frames > 0) ? frames + 1 : 0;
        LoopCount = 1;
        if (frames > 0) return;
        AdvanceLine();
        return;
    }

    if (Team->GuardAreaTimer > 1) {
        LoopCount = 1;
        return;                          // 还在守备
    }

    Team->GuardAreaTimer = 0;
    AdvanceLine();
}

// ============================================================================
// 6 JumpToLine (asm ScriptCmd_JumpToLine)
//   原版：Script->SetCurrentLine(arg - 2)，随后由 Update 的 Step 把游标推到
//   arg-1 —— 即脚本行号是 1 基（第 N 行 = 数组下标 N-1）。本树没有独立的
//   Step 阶段，直接落到 arg-1。
// ============================================================================
void ScriptClass::Action_JumpToLine(int32 argument) {
    const int32 target = argument - 1;
    const int32 total = (ScriptType != nullptr) ? ScriptType->GetTotalActionCount() : 0;
    if (target < 0 || target >= total) { Action_Wait(0); return; }

    CurrentLine = target;
    LoopCount = 0;
    RepeatCount = 0;
    WaitTimer = 0;
    ActionTimer = 0;
}

// ============================================================================
// 7 ForcePlayerWin (asm ScriptCmd_ForcePlayerWin -> HouseClass_Win(PlayerPtr,0))
// ============================================================================
void ScriptClass::Action_ForcePlayerWin(int32 argument) {
    (void)argument;
    if (HouseClass::Player != nullptr) {
        HouseClass::Player->Win();
    }
    AdvanceLine();
}

// ============================================================================
// 8 Unload (asm ScriptCmd_Unload -> Team_Unload)
// ============================================================================
void ScriptClass::Action_Unload(int32 argument) {
    (void)argument;
    if (Team != nullptr) {
        Team->AssignMissionToAll(Mission::Unload);
    }
    AdvanceLine();
}

// ============================================================================
// 9 Deploy (asm ScriptCmd_Deploy -> Team_Deploy)
// ============================================================================
void ScriptClass::Action_Deploy(int32 argument) {
    (void)argument;
    if (Team != nullptr) {
        Team->AssignMissionToAll(Mission::Deploy);
    }
    AdvanceLine();
}

// ============================================================================
// 10 FollowFriendlies (asm Team_FollowFriendlies)
//   原版先重编队，再把"跟随锚点正在打的目标"分给成员。本树没有
//   成员级目标镜像，落到 TeamClass::FollowFriendlies 的同一出口：
//   重编队（Form 会把成员 Move_To 到队位）+ 区域警戒（原地等指令）。
// ============================================================================
void ScriptClass::Action_FollowFriendlies(int32 argument) {
    (void)argument;
    if (Team != nullptr) {
        Team->ReGroup();
        Team->AssignMissionToAll(Mission::AreaGuard);
    }
    AdvanceLine();
}

// ============================================================================
// 11 AssignNewMission (asm Team_AssignNewMission)
//   参数是使命号。超出 Mission::Count 的当 Guard（原版对非法值同样兜底）。
// ============================================================================
void ScriptClass::Action_AssignNewMission(int32 argument) {
    if (Team == nullptr) { AdvanceLine(); return; }

    int32 missionId = argument;
    if (missionId < 0 || missionId >= static_cast<int32>(Mission::Count)) {
        missionId = static_cast<int32>(Mission::Guard);
    }
    Team->AssignMissionToAll(static_cast<Mission>(missionId));
    AdvanceLine();
}

// ============================================================================
// 12 SetGlobal (asm ScriptCmd_SetGlobal -> ScenarioClass_SetGlobalValue(arg,1))
// ============================================================================
void ScriptClass::Action_SetGlobal(int32 argument) {
    if (ScenarioClass::Instance != nullptr) {
        ScenarioClass::Instance->SetGlobalValue(argument, true);
    }
    AdvanceLine();
}

// ============================================================================
// 13 PlayIdleAnim
//   asm 对每个成员调 vtable+0x520(arg)（FootClass::PlayIdleAnim）。
//   本树的 FootClass 没有该虚函数，也没有"待机动画"资源入口，
//   因此这里只推进脚本；缺口记入报告的未做清单。
// ============================================================================
void ScriptClass::Action_PlayIdleAnim(int32 argument) {
    (void)argument;
    AdvanceLine();
}

// ============================================================================
// 14 LoadOntoTransport (asm Team_LoadOntoTransport)
// ============================================================================
void ScriptClass::Action_LoadOntoTransport(int32 argument) {
    (void)argument;
    if (Team != nullptr) {
        Team->AssignMissionToAll(Mission::Enter);
    }
    AdvanceLine();
}

// ============================================================================
// 15 SpyStructureAtWaypoint (asm Team_SpyStructureAtWaypoint)
//   路径点格上若有对象 → 设为目标并进入（Enter＝潜入/进入）；否则开过去。
// ============================================================================
void ScriptClass::Action_SpyStructureAtWaypoint(int32 argument) {
    if (Team == nullptr) { AdvanceLine(); return; }

    CellStruct cell;
    if (!ResolveWaypoint(argument, &cell)) { Action_Wait(0); return; }

    CellClass* pCell = (TheMap != nullptr) ? TheMap->GetCellAt(cell) : nullptr;
    ObjectClass* pObject = CellObjectAt(pCell);
    if (pObject != nullptr) {
        OrderTarget(Team, pObject, Mission::Enter);
    } else {
        Team->MoveToLocation(Math::CellToCoord(cell));
    }
    AdvanceLine();
}

// ============================================================================
// 16 PatrolToWaypoint (asm Team_PatrolToWaypoint)
// ============================================================================
void ScriptClass::Action_PatrolToWaypoint(int32 argument) {
    if (Team == nullptr) { AdvanceLine(); return; }

    CellStruct cell;
    if (!ResolveWaypoint(argument, &cell)) { Action_Wait(0); return; }

    Team->PatrolArea(Math::CellToCoord(cell));
    AdvanceLine();
}

// ============================================================================
// 17 JumpToScriptType (asm ScriptCmd_JumpToScripType)
//   丢弃当前脚本，按 vec_ScriptTypes[arg] 新建一份并把游标复位到首行。
// ============================================================================
void ScriptClass::Action_JumpToScriptType(int32 argument) {
    if (ScriptTypeClass::Array != nullptr &&
        argument >= 0 && argument < ScriptTypeClass::Array->Count) {
        ScriptTypeClass* pNewType = ScriptTypeClass::Array->GetItem(argument);
        if (pNewType != nullptr) {
            ScriptType = pNewType;
            CurrentLine = 0;
            LoopCount = 0;
            RepeatCount = 0;
            WaitTimer = 0;
            ActionTimer = 0;
            IsScriptComplete = false;
            IsScriptActive = true;
            return;
        }
    }
    Action_Wait(0);
}

// ============================================================================
// 18 JoinTeam (asm ScriptCmd_JoinTeam)
//   按 vec_TeamTypes[arg] 新建一支队伍，把本队全部成员过户过去，然后本队解散。
// ============================================================================
void ScriptClass::Action_JoinTeam(int32 argument) {
    if (Team == nullptr || TeamTypeClass::Array == nullptr ||
        argument < 0 || argument >= TeamTypeClass::Array->Count) {
        Action_Wait(0);
        return;
    }

    TeamTypeClass* pNewType = TeamTypeClass::Array->GetItem(argument);
    if (pNewType == nullptr) { Action_Wait(0); return; }

    TeamClass* pNewTeam = new TeamClass(pNewType, Team->Owner, 0);
    if (pNewTeam == nullptr) { Action_Wait(0); return; }

    for (int32 i = 0; i < Team->Members.Count; ++i) {
        TechnoClass* pTech = Team->Members[i];
        if (!IsUsableTechno(pTech)) continue;
        pNewTeam->AddMember(pTech, i == 0);
    }

    // 原队被搬空 → 交给 TeamClass::Update 的回收路径。
    Team->Members.Clear();
    Team->totalStrength = 0;
    Team->TotalThreatValue = 0;
    Team->NeedsToDelete = true;
    Team->TimeToDissapear = true;
    IsScriptActive = false;
}

// ============================================================================
// 19 Panic (asm case 19：逐成员 vtable+0x518 = FootClass::Panic)
// ============================================================================
void ScriptClass::Action_Panic(int32 argument) {
    (void)argument;
    if (Team != nullptr) {
        for (int32 i = 0; i < Team->Members.Count; ++i) {
            TechnoClass* pTech = Team->Members[i];
            if (!IsUsableTechno(pTech)) continue;
            if (pTech->WhatAmI() == AbstractType::Infantry ||
                pTech->WhatAmI() == AbstractType::Unit ||
                pTech->WhatAmI() == AbstractType::Aircraft) {
                static_cast<FootClass*>(pTech)->Panic();
            }
        }
    }
    AdvanceLine();
}

// ============================================================================
// 20 SetOwningHouseType (asm ScriptCmd_SetOwningHouseType)
//   逐成员把归属改成参数指定的房（原版 vtable+0x3D4 = SetOwningHouse）。
// ============================================================================
void ScriptClass::Action_SetOwningHouseType(int32 argument) {
    if (Team == nullptr || HouseClass::ArrayCount <= 0) { AdvanceLine(); return; }

    HouseClass* pHouse = HouseClass::GetHouseByIndex(argument);
    if (pHouse == nullptr) { Action_Wait(0); return; }

    for (int32 i = 0; i < Team->Members.Count; ++i) {
        TechnoClass* pTech = Team->Members[i];
        if (!IsUsableTechno(pTech)) continue;
        pTech->Captured(pHouse);          // asm: TechnoClass::SetOwningHouse
    }
    AdvanceLine();
}

// ============================================================================
// 21 Scatter (asm case 21：逐成员 vtable+0x174(1,0) = FootClass::Scatter)
// ============================================================================
void ScriptClass::Action_Scatter(int32 argument) {
    (void)argument;
    if (Team != nullptr) {
        for (int32 i = 0; i < Team->Members.Count; ++i) {
            TechnoClass* pTech = Team->Members[i];
            if (!IsUsableTechno(pTech)) continue;
            if (pTech->WhatAmI() == AbstractType::Infantry ||
                pTech->WhatAmI() == AbstractType::Unit ||
                pTech->WhatAmI() == AbstractType::Aircraft) {
                static_cast<FootClass*>(pTech)->Scatter(pTech->GetCoords(), false);
            }
        }
    }
    AdvanceLine();
}

// ============================================================================
// 22 RunToShroud (asm ScriptCmd_RunToShroud)
//   原版：取 Map 的黑幕边界格当目标再跑队伍 AI。这里在本队周围搜第一块
//   仍被黑幕覆盖的格，把队伍开过去。
// ============================================================================
void ScriptClass::Action_RunToShroud(int32 argument) {
    (void)argument;
    if (Team == nullptr || TheMap == nullptr) { AdvanceLine(); return; }

    TechnoClass* pAnchor = FirstUsableMember(Team);
    if (pAnchor == nullptr) { AdvanceLine(); return; }

    const CellStruct home = Math::CoordToCell(pAnchor->GetCoords());
    for (int32 r = 1; r <= 24; ++r) {
        for (int32 dx = -r; dx <= r; ++dx) {
            for (int32 dy = -r; dy <= r; ++dy) {
                if (dx != -r && dx != r && dy != -r && dy != r) continue;
                CellStruct c(home.X + dx, home.Y + dy);
                CellClass* pCell = TheMap->GetCellAt(c);
                if (pCell == nullptr) continue;
                const CoordStruct loc = Math::CellToCoord(c);
                if (!TheMap->IsCellShrouded(loc)) continue;
                Team->MoveToLocation(loc);
                AdvanceLine();
                return;
            }
        }
    }
    AdvanceLine();                        // 全图已探明：没有黑幕可跑
}

// ============================================================================
// 23 ForcePlayerLoss (asm ScriptCmd_ForcePlayerLoss -> HouseClass_Lose(PlayerPtr,0))
// ============================================================================
void ScriptClass::Action_ForcePlayerLoss(int32 argument) {
    (void)argument;
    if (HouseClass::Player != nullptr) {
        HouseClass::Player->Lose();
    }
    AdvanceLine();
}

// ============================================================================
// 24 PlayVox
//   asm 事实：case 24 只写 actionExecuted 就返回 —— 没有播放调用（真正的
//   语音播放挂在 case 25 PlayVoc）。保持"空转但推进"。
// ============================================================================
void ScriptClass::Action_PlayVox(int32 argument) {
    (void)argument;
    AdvanceLine();
}

// ============================================================================
// 25 PlayVoc (asm ScriptCmd_PlayVoc -> VocClass_Play(arg, 1.0f, 0x2000, 0))
// ============================================================================
void ScriptClass::Action_PlayVoc(int32 argument) {
    if (argument >= 0) {
        VocClass::PlayIndexAtPos(argument, nullptr, 0x2000);
    }
    AdvanceLine();
}

// ============================================================================
// 26 PlayMovie (asm ScriptCmd_PlayMovie -> Play_Movie_From_ID(-1,1,1,1))
// ============================================================================
void ScriptClass::Action_PlayMovie(int32 argument) {
    (void)argument;
    Game::PlayMovie(nullptr);
    AdvanceLine();
}

// ============================================================================
// 27 PlayTheme (asm ScriptCmd_PlayTheme -> ThemeClass::Queue_Song(arg))
// ============================================================================
void ScriptClass::Action_PlayTheme(int32 argument) {
    ThemeClass* pTheme = ThemeClass::GetInstance();
    if (pTheme != nullptr) {
        pTheme->Queue_Song(argument);
    }
    AdvanceLine();
}

// ============================================================================
// 28 ReduceOreOnCell (asm ScriptCmd_ReduceOreOnCell)
//   逐成员把所在格的矿石减掉（原版调 Map::ReduceTiberium；本树落在
//   CellClass::Reduce_Tiberium）。脚本参数当作削减量。
// ============================================================================
void ScriptClass::Action_ReduceOreOnCell(int32 argument) {
    if (Team == nullptr || TheMap == nullptr) { AdvanceLine(); return; }

    const int32 amount = (argument > 0) ? argument : 1;
    for (int32 i = 0; i < Team->Members.Count; ++i) {
        TechnoClass* pTech = Team->Members[i];
        if (!IsUsableTechno(pTech)) continue;
        CellStruct cell = Math::CoordToCell(pTech->GetCoords());
        CellClass* pCell = TheMap->GetCellAt(cell);
        if (pCell != nullptr) {
            pCell->Reduce_Tiberium(amount);
        }
    }
    AdvanceLine();
}

// ============================================================================
// 29 BeginProduction (asm case 29 -> Owner->productionEnabled = 1)
// ============================================================================
void ScriptClass::Action_BeginProduction(int32 argument) {
    (void)argument;
    if (Team != nullptr && Team->Owner != nullptr) {
        Team->Owner->ProductionSuspended = false;
    }
    AdvanceLine();
}

// ============================================================================
// 30 ForceSale (asm case 30 -> Owner->Mode = 4，即"全部出售"姿态)
// ============================================================================
void ScriptClass::Action_ForceSale(int32 argument) {
    (void)argument;
    if (Team != nullptr && Team->Owner != nullptr) {
        Team->Owner->SellEverything = true;
    }
    AdvanceLine();
}

// ============================================================================
// 31 Suicide (asm ScriptCmd_Suicide：对每个成员自伤至死)
// ============================================================================
void ScriptClass::Action_Suicide(int32 argument) {
    (void)argument;
    if (Team != nullptr) {
        Team->Suicide();
    }
    AdvanceLine();
}

// ============================================================================
// 32 StartLightningStorm (asm ScriptCmd_StartLightningStorm -> Team_StartLStorm)
// ============================================================================
void ScriptClass::Action_StartLightningStorm(int32 argument) {
    (void)argument;
    if (Team != nullptr) {
        Team->StartLStorm();
    }
    AdvanceLine();
}

// ============================================================================
// 33 EndLightningStorm (asm ScriptCmd_EndLightningStorm -> Team_StopLStorm)
// ============================================================================
void ScriptClass::Action_EndLightningStorm(int32 argument) {
    (void)argument;
    if (Team != nullptr) {
        Team->StopLStorm(nullptr);
    }
    AdvanceLine();
}

// ============================================================================
// 34 CenterView (asm ScriptCmd_CenterView -> TacticalMap_CenterOn(格子, 速度))
// ============================================================================
void ScriptClass::Action_CenterView(int32 argument) {
    CellStruct cell;
    if (!ResolveWaypoint(argument, &cell)) { Action_Wait(0); return; }

    if (DisplayClass::Instance != nullptr) {
        DisplayClass::Instance->CenterOn(Math::CellToCoord(cell));
    }
    AdvanceLine();
}

// ============================================================================
// 35 ShroudMap (asm @@105 -> MapClass::Reveal_The_Map(0))
//   注意：原版符号就叫 ShroudMap，但调用的是 Reveal_The_Map(house=0)。
//   这里照 asm 的行为写，不按名字猜。
// ============================================================================
void ScriptClass::Action_ShroudMap(int32 argument) {
    (void)argument;
    if (TheMap != nullptr) {
        TheMap->Reveal_The_Map(nullptr);
    }
    AdvanceLine();
}

// ============================================================================
// 36 RevealMap (asm @@106 -> MapClass_ClearShroud())
// ============================================================================
void ScriptClass::Action_RevealMap(int32 argument) {
    (void)argument;
    if (TheMap != nullptr) {
        TheMap->ClearShroud();
    }
    AdvanceLine();
}

// ============================================================================
// 37 Leave (asm ScriptCmd_Leave)
//   原版逐成员调两个 vtable 槽（离开地图 + 消失），然后置 actionExecuted。
//   本树落到队伍状态：标记离场/待回收，由 TeamClass_Update 的 LeaveMap 处理。
// ============================================================================
void ScriptClass::Action_Leave(int32 argument) {
    (void)argument;
    if (Team != nullptr) {
        Team->IsLeavingMap = true;
        Team->TimeToDissapear = true;
        Team->NeedsToDelete = true;
    }
    AdvanceLine();
}

// ============================================================================
// 38 ClearGlobal (asm @@43 -> SetGlobalValue(arg, 0))
// ============================================================================
void ScriptClass::Action_ClearGlobal(int32 argument) {
    if (ScenarioClass::Instance != nullptr) {
        ScenarioClass::Instance->SetGlobalValue(argument, false);
    }
    AdvanceLine();
}

// ============================================================================
// 39 SetLocal / 40 ClearLocal (asm @@107 / @@108)
// ============================================================================
void ScriptClass::Action_SetLocal(int32 argument) {
    if (ScenarioClass::Instance != nullptr) {
        ScenarioClass::Instance->SetLocalValue(argument, true);
    }
    AdvanceLine();
}

void ScriptClass::Action_ClearLocal(int32 argument) {
    if (ScenarioClass::Instance != nullptr) {
        ScenarioClass::Instance->SetLocalValue(argument, false);
    }
    AdvanceLine();
}

// ============================================================================
// 41 Unpanic (asm case 41：逐成员 vtable+0x51C = FootClass::Unpanic)
// ============================================================================
void ScriptClass::Action_Unpanic(int32 argument) {
    (void)argument;
    if (Team != nullptr) {
        for (int32 i = 0; i < Team->Members.Count; ++i) {
            TechnoClass* pTech = Team->Members[i];
            if (!IsUsableTechno(pTech)) continue;
            if (pTech->WhatAmI() == AbstractType::Infantry ||
                pTech->WhatAmI() == AbstractType::Unit ||
                pTech->WhatAmI() == AbstractType::Aircraft) {
                static_cast<FootClass*>(pTech)->Unpanic();
            }
        }
    }
    AdvanceLine();
}

// ============================================================================
// 42 SetFacing (asm ScriptCmd_SetFacing -> Team_SetFacing(arg))
// ============================================================================
void ScriptClass::Action_SetFacing(int32 argument) {
    if (Team != nullptr) {
        const DirStruct facing(static_cast<uint8>(argument & 0xFF));
        for (int32 i = 0; i < Team->Members.Count; ++i) {
            TechnoClass* pTech = Team->Members[i];
            if (!IsUsableTechno(pTech)) continue;
            if (pTech->WhatAmI() == AbstractType::Infantry ||
                pTech->WhatAmI() == AbstractType::Unit ||
                pTech->WhatAmI() == AbstractType::Aircraft) {
                static_cast<FootClass*>(pTech)->SetFacing(facing);
            }
        }
    }
    AdvanceLine();
}

// ============================================================================
// 43 WaitUntilLoaded (asm ScriptCmd_WaitUntilLoaded)
//   只要还有成员的载客量没装满就停在本题；全员装满才推进。
// ============================================================================
void ScriptClass::Action_WaitUntilLoaded(int32 argument) {
    (void)argument;
    if (Team == nullptr) { AdvanceLine(); return; }

    for (int32 i = 0; i < Team->Members.Count; ++i) {
        TechnoClass* pTech = Team->Members[i];
        if (!IsUsableTechno(pTech)) continue;
        if (pTech->TechnoType == nullptr) continue;
        if (pTech->TechnoType->Passengers > pTech->PassengerCount) {
            return;                      // asm: jg default（继续等）
        }
    }
    AdvanceLine();
}

// ============================================================================
// 44/45 TRUCK 换型 (asm ScriptCmd_UnloadTRUCKB / LoadTRUCKA)
//   队伍里 TRUCKB<->TRUCKA 互换。过程本身会写 AE，这里清掉后自行推页。
// ============================================================================
void ScriptClass::Action_UnloadTRUCKB(int32 argument) {
    (void)argument;
    if (Team != nullptr) {
        Team->TRUCKBtoTRUCKA(nullptr);    // TRUCKB -> TRUCKA
        Team->ActionExecuted = false;
    }
    AdvanceLine();
}

void ScriptClass::Action_LoadTRUCKA(int32 argument) {
    (void)argument;
    if (Team != nullptr) {
        Team->TRUCKAtoTRUCKB(nullptr);    // TRUCKA -> TRUCKB
        Team->ActionExecuted = false;
    }
    AdvanceLine();
}

// ============================================================================
// 46 AttackEnemyStructure (asm Team_AttackEnemyStructure)
//   参数打包：低 16 位 = BuildingType 下标，高 16 位 = 打分 flags。
//   选到目标就保持本行（持续攻击），选不到才推进。
// ============================================================================
void ScriptClass::Action_AttackEnemyStructure(int32 argument) {
    if (Team == nullptr) { AdvanceLine(); return; }

    if (Team->ITarget == nullptr) {
        Team->AttackEnemyStructure(reinterpret_cast<void*>(
            static_cast<intptr_t>(argument)));
        Team->ActionExecuted = false;
    }

    if (Team->ITarget != nullptr) return;
    AdvanceLine();
}

// ============================================================================
// 47 MoveToEnemyStructure (asm Team_MoveToEnemyStructure)
//   选目标建筑 → 取其邻格开进；队伍还在路上就保持本行。
// ============================================================================
void ScriptClass::Action_MoveToEnemyStructure(int32 argument) {
    if (Team == nullptr) { AdvanceLine(); return; }

    if (LoopCount == 0) {
        LoopCount = 1;
        Team->MoveToEnemyStructure(reinterpret_cast<void*>(
            static_cast<intptr_t>(argument)));
        Team->ActionExecuted = false;
    }

    for (int32 i = 0; i < Team->Members.Count; ++i) {
        TechnoClass* pTech = Team->Members[i];
        if (!IsUsableTechno(pTech)) continue;
        if (pTech->WhatAmI() == AbstractType::Infantry ||
            pTech->WhatAmI() == AbstractType::Unit ||
            pTech->WhatAmI() == AbstractType::Aircraft) {
            if (static_cast<FootClass*>(pTech)->Is_Moving()) return;
        }
    }
    AdvanceLine();
}

// ============================================================================
// 48 Scout (asm Team_Scout)
// ============================================================================
void ScriptClass::Action_Scout(int32 argument) {
    if (Team != nullptr) {
        Team->Scout(reinterpret_cast<void*>(static_cast<intptr_t>(argument)));
        Team->ActionExecuted = false;
    }
    AdvanceLine();
}

// ============================================================================
// 49 RepeatUntilSuccess (asm case 49：actionExecuted=1 且 AchievedSuccess=1)
// ============================================================================
void ScriptClass::Action_RepeatUntilSuccess(int32 argument) {
    (void)argument;
    if (Team != nullptr) {
        Team->AchievedSuccess = true;
    }
    AdvanceLine();
}

// ============================================================================
// 50 Flash (asm case 50：逐成员 FlashData.Duration = arg)
//   本树没有 per-unit FlashData，需求挂在队伍上由绘制层消费
//   （与 TeamClass::SetFlashing 同一落点）。
// ============================================================================
void ScriptClass::Action_Flash(int32 argument) {
    (void)argument;
    if (Team != nullptr && Team->Members.Count > 0) {
        Team->IsFlashing = true;
    }
    AdvanceLine();
}

// ============================================================================
// 51 PlayAnimType (asm Team_PlayAnimType)
//   参数打包：低 16 位 = AnimType 下标，高 16 位 = 循环次数。
// ============================================================================
void ScriptClass::Action_PlayAnimType(int32 argument) {
    if (Team != nullptr) {
        Team->PlayAnimType(reinterpret_cast<void*>(static_cast<intptr_t>(argument)));
        Team->ActionExecuted = false;
    }
    AdvanceLine();
}

// ============================================================================
// 52 DisplayTalkBubble (asm case 52：首成员 TechnoClass_DisplayTalkBubble(arg))
// ============================================================================
void ScriptClass::Action_DisplayTalkBubble(int32 argument) {
    if (Team != nullptr) {
        TechnoClass* pTech = FirstUsableMember(Team);
        if (pTech != nullptr) {
            pTech->DisplayTalkBubble(argument);
        }
    }
    AdvanceLine();
}

// ============================================================================
// 53 GatherAtEnemyBase / 54 GatherAtFriendlyBase (asm Team_GatherAt*)
//   原版不置 +0x80（集结是持续姿态）；本树在"已把队伍开过去"之后推进，
//   否则脚本会永远停在这里。
// ============================================================================
void ScriptClass::Action_GatherAtEnemyBase(int32 argument) {
    if (Team != nullptr && LoopCount == 0) {
        LoopCount = 1;
        Team->GatherAtEnemyBase(reinterpret_cast<void*>(static_cast<intptr_t>(argument)));
        Team->ActionExecuted = false;
    }
    AdvanceLine();
}

void ScriptClass::Action_GatherAtFriendlyBase(int32 argument) {
    if (Team != nullptr && LoopCount == 0) {
        LoopCount = 1;
        Team->GatherAtFriendlyBase(reinterpret_cast<void*>(static_cast<intptr_t>(argument)));
        Team->ActionExecuted = false;
    }
    AdvanceLine();
}

// ============================================================================
// 55 IronCurtain (asm Team_IronCurtain)
//   原版走房主的铁幕超武：对队伍所在格发射。本树用 SuperClass 的
//   IronCurtain 实例（FindByOwner + Launch）实现同一可见效果；超武未就绪时
//   什么都不发生（与原版一致）。
// ============================================================================
void ScriptClass::Action_IronCurtain(int32 argument) {
    (void)argument;
    if (Team == nullptr || Team->Owner == nullptr) { AdvanceLine(); return; }

    TechnoClass* pAnchor = FirstUsableMember(Team);
    if (pAnchor == nullptr) { AdvanceLine(); return; }

    SuperClass* pSW = SuperClass::FindByOwner(Team->Owner, SuperWeaponType::IronCurtain);
    if (pSW != nullptr && pSW->IsAvailable()) {
        pSW->Launch(Math::CoordToCell(pAnchor->GetCoords()));
    }
    AdvanceLine();
}

// ============================================================================
// 56/57 超时空传送建筑 (asm Team_ChronoSphereToStructure / ChronoWarpToStructure)
//   原版需要 House 的超武列表 + SWFire，属 SW/ 侧；这里调用队伍侧过程，
//   它在本树是"记录意图但不发射"的观察实现（见 TeamClass.cpp 注释）。
// ============================================================================
void ScriptClass::Action_ChronoSphereToStructure(int32 argument) {
    if (Team != nullptr) {
        Team->ChronoSphereToStructure(reinterpret_cast<void*>(static_cast<intptr_t>(argument)));
        // 本树的推进在 AdvanceLine()，Team_* 写的 +0x80 必须清掉，
        // 否则 TeamClass::Update 下一帧会再推一次行（见文件头说明）。
        Team->ActionExecuted = false;
    }
    AdvanceLine();
}

void ScriptClass::Action_ChronoWarpToStructure(int32 argument) {
    if (Team != nullptr) {
        Team->ChronoWarpToStructure(reinterpret_cast<void*>(static_cast<intptr_t>(argument)));
        Team->ActionExecuted = false;
    }
    AdvanceLine();
}

// ============================================================================
// 58 MoveToFriendlyStructure (asm Team_MoveToFriendlyStructure)
// ============================================================================
void ScriptClass::Action_MoveToFriendlyStructure(int32 argument) {
    if (Team != nullptr) {
        Team->MoveToFriendlyStructure(reinterpret_cast<void*>(static_cast<intptr_t>(argument)));
        Team->ActionExecuted = false;
    }
    AdvanceLine();
}

// ============================================================================
// 59 AttackStructureAtWaypoint (asm Team_AttackStructureAtWaypoint)
//   路径点上必须是建筑才算目标；否则本行直接推进。
// ============================================================================
void ScriptClass::Action_AttackStructureAtWaypoint(int32 argument) {
    if (Team == nullptr) { AdvanceLine(); return; }

    CellStruct cell;
    if (!ResolveWaypoint(argument, &cell)) { Action_Wait(0); return; }

    if (Team->ITarget == nullptr) {
        CellClass* pCell = (TheMap != nullptr) ? TheMap->GetCellAt(cell) : nullptr;
        ObjectClass* pObject = CellObjectAt(pCell);
        if (pObject != nullptr && pObject->WhatAmI() == AbstractType::Building) {
            OrderTarget(Team, pObject, Mission::Attack);
        }
    }

    if (Team->ITarget != nullptr) return;   // 还在打这座建筑
    AdvanceLine();
}

// ============================================================================
// 60..64 进入建筑族
//   asm: 逐成员调 vtable+0x33C/0x344/0x340/0x348/0x34C（进入磨坊/坦克掩体/
//   生物反应炉/战斗掩体/驻军），返回真则把该成员从队伍摘下。
//   本树没有这几个建筑级"进入"钩子，落点选"最近的本方建筑 + Enter 使命"，
//   这是同一可见行为（部队开进建筑）在现有能力下的最小实现。
// ============================================================================
static void EnterBuildingImpl(ScriptClass* pScript, TeamClass* pTeam, bool bunkerOnly,
                              bool* pAdvance) {
    (void)pScript;
    if (pTeam == nullptr) { *pAdvance = true; return; }

    BuildingClass* pBuilding = FindFriendlyBuilding(pTeam, bunkerOnly);
    if (pBuilding == nullptr && bunkerOnly) {
        pBuilding = FindFriendlyBuilding(pTeam, false);   // 没有驻军建筑就退回任意本方建筑
    }
    if (pBuilding == nullptr) { *pAdvance = true; return; }

    OrderTarget(pTeam, pBuilding, Mission::Enter);
    *pAdvance = true;
}

void ScriptClass::Action_EnterGrinder(int32 argument) {
    (void)argument;
    bool advance = true;
    EnterBuildingImpl(this, Team, false, &advance);
    if (advance) AdvanceLine();
}

void ScriptClass::Action_EnterTankBunker(int32 argument) {
    (void)argument;
    bool advance = true;
    EnterBuildingImpl(this, Team, false, &advance);
    if (advance) AdvanceLine();
}

void ScriptClass::Action_EnterBioReactor(int32 argument) {
    (void)argument;
    bool advance = true;
    EnterBuildingImpl(this, Team, false, &advance);
    if (advance) AdvanceLine();
}

void ScriptClass::Action_EnterBattleBunker(int32 argument) {
    (void)argument;
    bool advance = true;
    EnterBuildingImpl(this, Team, true, &advance);
    if (advance) AdvanceLine();
}

void ScriptClass::Action_GarrisonStructure(int32 argument) {
    (void)argument;
    bool advance = true;
    EnterBuildingImpl(this, Team, true, &advance);
    if (advance) AdvanceLine();
}

void ScriptClass::AdvanceLine() {
    ++CurrentLine;
    LoopCount = 0;                    // 新行的"已下令"标记复位
    if (ScriptType != nullptr && CurrentLine >= ScriptType->GetTotalActionCount()) {
        CurrentLine = ScriptType->GetTotalActionCount();
        IsScriptComplete = true;
    }
}

void ScriptClass::Reset() {
    CurrentLine = 0;
    CurrentAction = 0;
    IsScriptActive = true;
    IsScriptComplete = false;
    WaitTimer = 0;
    ActionTimer = 0;
    RepeatCount = 0;
    LoopCount = 0;
    FailedAttempts = 0;
}

bool ScriptClass::IsComplete() const {
    return IsScriptComplete;
}

void ScriptClass::SetTeam(TeamClass* pTeam) {
    Team = pTeam;
}

TeamClass* ScriptClass::GetTeam() const {
    return Team;
}

int32 ScriptClass::GetAction() const {
    return CurrentAction;
}

int32 ScriptClass::GetLine() const {
    return CurrentLine;
}

bool ScriptClass::SetCurrentLine(int32 idx) {
    CurrentLine = idx;
    LoopCount = 0;
    return true;
}

bool ScriptClass::IsActive() const {
    return IsScriptActive;
}

void ScriptClass::SetActive(bool active) {
    IsScriptActive = active;
}
// ------------------------------------------------------------------------
// asm: void __thiscall ScriptClass_ResetCurrentLine(AIScriptClass *this)   (asm:1348173)
// 的哨位、读取当前行号、步进后报告是否仍有可用行。
// ------------------------------------------------------------------------
void ScriptClass::ResetCurrentLine()
{
    CurrentLine = -1;
}

int32 ScriptClass::GetCurrentLine() const
{
    return CurrentLine;
}

void ScriptClass::StepToNextLine()
{
    ++CurrentLine;
}

// ------------------------------------------------------------------------
// asm: AIScriptClass_NotLastAction (0x5CA2A0)
//   eax = [ecx+24h] / ecx = [ecx+2Ch]
//   cmp ecx, [eax+0A0h] / sbb eax,eax / neg eax
//
// sbb/neg 组合是 **无符号** 比较：CurrentLine < (uint)cntActions 时返回 1。
// 脚本类型为空时原版会解引用空指针，这里返回 0（与"没有下一行"同义）。
// ------------------------------------------------------------------------
bool ScriptClass::Not_Last_Action() const
{
    if (ScriptType == nullptr)
        return false;
    return static_cast<uint32>(CurrentLine) <
           static_cast<uint32>(ScriptType->ActionsCount);   // asm: cmp/sbb/neg
}
