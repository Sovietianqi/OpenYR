#pragma once

#include "../Abstract/AbstractClass.h"
#include "../Core/Definitions.h"
#include "../Core/Macros.h"
#include "../Core/Memory.h"
#include "../Containers/DynamicVectorClass.h"

class ScriptTypeClass;
class TeamClass;

class ScriptClass {
public:
    static DynamicVectorClass<ScriptClass*>* Array;
    ScriptClass(ScriptTypeClass* pScriptType) noexcept;
    ScriptClass(ScriptTypeClass* pScriptType, TeamClass* pTeam) noexcept;
    ~ScriptClass();

    void Execute();
    void Reset();
    bool IsComplete() const;
    bool IsActive() const;
    void SetActive(bool active);
    void SetTeam(TeamClass* pTeam);
    TeamClass* GetTeam() const;
    int32 GetAction() const;
    int32 GetLine() const;

    // ------------------------------------------------------------------------
    // asm: AIScriptClass_NotLastAction (0x5CA2A0, __fastcall, retn)
    //   eax = [ecx+24h]           ; ScriptType
    //   ecx = [ecx+2Ch]           ; CurrentLine
    //   cmp ecx, [eax+0A0h]       ; vs ScriptType->cntActions
    //   sbb eax, eax / neg eax    ; **无符号**小于 -> 1
    // TeamClass_Update 用它判断"脚本还有下一行可执行"。
    // ------------------------------------------------------------------------
    bool Not_Last_Action() const;

    // AIScriptClass::SetCurrentLine (asm 0x754E5D): stores idx into the
    // current-line slot (+0x2C) and always reports success.
    // 根据游戏行为，可知脚本执行面补全行游标的三步推进：回卷、
    // 读取与步进。
    void ResetCurrentLine();
    int32 GetCurrentLine() const;
    void StepToNextLine();

    bool SetCurrentLine(int32 idx);

    // ------------------------------------------------------------------------
    // 原版动作语义表（asm: switch_Team_ScriptCmd 跳转表，65 项）
    //
    //   kActionNames[0..64] 与跳转表逐项对应，名称取自表内
    //   `ScriptCmd_*` 符号。用于日志与离线对拍（tools/run_script_table_test.sh）。
    //   越界返回 "Invalid"。纯静态函数，不改对象布局。
    // ------------------------------------------------------------------------
    static const char* GetActionName(int32 action);
    static int32 GetActionCount();

    // 当前实现分派到哪个成员函数（调试/对拍用）。未覆盖的编号返回 "None"。
    static const char* GetActionHandlerName(int32 action);

private:
    void DispatchAction(int32 action, int32 argument);
    void AdvanceLine();

    // 参数形态helper：waypoint 编号校验（越界→退化为 Wait(0)）。
    bool ResolveWaypoint(int32 argument, CellStruct* pOut) const;
    // 内部兜底：本行什么都不做、直接推进（等价 Action_Wait(0)）。
    void Action_Wait(int32 argument);

    // ---- 与原版跳转表 0..64 一一对应 --------------------------------------
    void Action_AttackTargetType(int32 argument);        // 0
    void Action_AttackWaypoint(int32 argument);          // 1
    void Action_GoBerzerk(int32 argument);               // 2
    void Action_MoveToWaypoint(int32 argument);          // 3
    void Action_MoveIntoCellTag(int32 argument);         // 4
    void Action_GuardArea(int32 argument);               // 5
    void Action_JumpToLine(int32 argument);              // 6
    void Action_ForcePlayerWin(int32 argument);          // 7
    void Action_Unload(int32 argument);                  // 8
    void Action_Deploy(int32 argument);                  // 9
    void Action_FollowFriendlies(int32 argument);        // 10
    void Action_AssignNewMission(int32 argument);        // 11
    void Action_SetGlobal(int32 argument);               // 12
    void Action_PlayIdleAnim(int32 argument);            // 13
    void Action_LoadOntoTransport(int32 argument);       // 14
    void Action_SpyStructureAtWaypoint(int32 argument);  // 15
    void Action_PatrolToWaypoint(int32 argument);        // 16
    void Action_JumpToScriptType(int32 argument);        // 17
    void Action_JoinTeam(int32 argument);                // 18
    void Action_Panic(int32 argument);                   // 19
    void Action_SetOwningHouseType(int32 argument);      // 20
    void Action_Scatter(int32 argument);                 // 21
    void Action_RunToShroud(int32 argument);             // 22
    void Action_ForcePlayerLoss(int32 argument);         // 23
    void Action_PlayVox(int32 argument);                 // 24
    void Action_PlayVoc(int32 argument);                 // 25
    void Action_PlayMovie(int32 argument);               // 26
    void Action_PlayTheme(int32 argument);               // 27
    void Action_ReduceOreOnCell(int32 argument);         // 28
    void Action_BeginProduction(int32 argument);         // 29
    void Action_ForceSale(int32 argument);               // 30
    void Action_Suicide(int32 argument);                 // 31
    void Action_StartLightningStorm(int32 argument);     // 32
    void Action_EndLightningStorm(int32 argument);       // 33
    void Action_CenterView(int32 argument);              // 34
    void Action_ShroudMap(int32 argument);               // 35
    void Action_RevealMap(int32 argument);               // 36
    void Action_Leave(int32 argument);                   // 37
    void Action_ClearGlobal(int32 argument);             // 38
    void Action_SetLocal(int32 argument);                // 39
    void Action_ClearLocal(int32 argument);              // 40
    void Action_Unpanic(int32 argument);                 // 41
    void Action_SetFacing(int32 argument);               // 42
    void Action_WaitUntilLoaded(int32 argument);         // 43
    void Action_UnloadTRUCKB(int32 argument);            // 44
    void Action_LoadTRUCKA(int32 argument);              // 45
    void Action_AttackEnemyStructure(int32 argument);    // 46
    void Action_MoveToEnemyStructure(int32 argument);    // 47
    void Action_Scout(int32 argument);                   // 48
    void Action_RepeatUntilSuccess(int32 argument);      // 49
    void Action_Flash(int32 argument);                   // 50
    void Action_PlayAnimType(int32 argument);            // 51
    void Action_DisplayTalkBubble(int32 argument);       // 52
    void Action_GatherAtEnemyBase(int32 argument);       // 53
    void Action_GatherAtFriendlyBase(int32 argument);    // 54
    void Action_IronCurtain(int32 argument);             // 55
    void Action_ChronoSphereToStructure(int32 argument); // 56
    void Action_ChronoWarpToStructure(int32 argument);   // 57
    void Action_MoveToFriendlyStructure(int32 argument); // 58
    void Action_AttackStructureAtWaypoint(int32 argument);// 59
    void Action_EnterGrinder(int32 argument);            // 60
    void Action_EnterTankBunker(int32 argument);         // 61
    void Action_EnterBioReactor(int32 argument);         // 62
    void Action_EnterBattleBunker(int32 argument);       // 63
    void Action_GarrisonStructure(int32 argument);       // 64

public:
    ScriptTypeClass* ScriptType;
    int32 CurrentAction;
    int32 CurrentLine;
    bool IsScriptActive;
    bool IsScriptComplete;
    int32 WaitTimer;
    int32 LoopCount;
    int32 RepeatCount;
    int32 ActionTimer;
    TeamClass* Team;
    int32 FailedAttempts;
    int32 LastExecutedFrame;
};
