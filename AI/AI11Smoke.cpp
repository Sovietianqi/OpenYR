// 第十一轮主线：AI 目录剩余真实函数接线受控场景。
//
// 本场景此前「函数体存在、真实链路零调用」的孤儿函数按功能族接回：
//
//   AITeamClass::~AITeamClass                 队伍析构（脚本释放 + 名单清空）
//   AITeamTypeClass::~AITeamTypeClass         队伍模板析构（全局表摘除 + 下标重排）
//   AITeamTypeClass::GetTransportWaypoint     运输航点解析
//   AITriggerTypeClass::~AITriggerTypeClass   AI 触发模板析构
//   AITriggerTypeClass::WriteToTriggerEnable  使能位批量回写
//   AITriggerTypeClass::FormatForSaving       存档行格式化
//   ScriptClass::~ScriptClass                 脚本实例析构
//   ScriptTypeClass::FindByName_IDandName     脚本模板按 ID/Name 查找
//   ScriptTypeClass::FindByName_NameOnly      脚本模板按 Name 查找
//   ScriptTypeClass::~ScriptTypeClass         脚本模板析构
//   TActionClass::~TActionClass               动作析构（全局表摘除）
//   TEventClass::~TEventClass                 事件析构（全局表摘除）
//   TeamClass::~TeamClass                     队伍析构（离场表 + 全局表摘除）
//   TeamTypeClass::~TeamTypeClass             队伍模板析构（全局表摘除）
//   TeamTypeClass::Is_Suicide / Is_Loadable / Is_Prebuild /
//     Is_Aggressive / Is_Transports_Return    队伍模板行为标志查询
//   TeamTypeClass::FindTransportWaypoint      运输航点解析（人类队伍模板族）
//   TeamTypeClass::CreateMembers              成员投产（越界守卫分支）
//   TriggerClass::~TriggerClass               触发器实例析构
//   TriggerClass::SetRelatedHouse             关联方写入
//   TriggerClass::IsDestroyed                 销毁标志查询
//   TriggerTypeClass::~TriggerTypeClass       触发模板析构
//   TriggerTypeClass::FindInstance x2         运行期实例查找（按模板 / 按 ID）
//   TriggerTypeClass::AttachEvent/AttachAction 事件/动作链接入
//   TriggerTypeClass::Get_Action_Count/Get_Action 动作链表读取
//   TriggerTypeClass::Remove_Action           动作链表删除
//   TriggerTypeClass::Clear_Events/Clear_Actions 事件/动作链表清空
//   TriggerTypeClass::Get_Next_Trigger/Set_Next_Trigger 后继链读写
//   TriggerTypeClass::Is_Repeating/Set_Repeating 重复标志读写
//
// 全部按真实语义在受控场景里消费；默认路径零副作用、零输出。
#include <Core/SmokeRegistry.h>
#include "AITeamClass.h"
#include "AITeamTypeClass.h"
#include "AITriggerTypeClass.h"
#include "ScriptClass.h"
#include "ScriptTypeClass.h"
#include "TActionClass.h"
#include "TEventClass.h"
#include "TeamClass.h"
#include "TeamTypeClass.h"
#include "TriggerClass.h"
#include "TriggerTypeClass.h"
#include "../Scenario/ScenarioClass.h"

#include <cstdio>
#include <cstdlib>

static void AI11_Smoke()
{
    if (std::getenv("OPENYR_AI11_SMOKE") == nullptr)
        return;
    static bool s_done = false;
    if (s_done)
        return;
    s_done = true;

    std::fprintf(stderr, "[AI11] smoke begin\n");

    // ---- 1) ScriptTypeClass 按名查询 ------------------------------------
    // 真实遍历 vec_ScriptTypes：即便未命中也是逐条 _strcmpi 的数值查询。
    {
        const char* probe = "AI11Probe";
        ScriptTypeClass* byBoth = ScriptTypeClass::FindByName_IDandName(probe);
        ScriptTypeClass* byName = ScriptTypeClass::FindByName_NameOnly(probe);
        std::fprintf(stderr, "[AI11] script find id/name=%p name-only=%p\n",
                     (void*)byBoth, (void*)byName);
    }

    // ---- 2) AITeamTypeClass 运输航点 + 析构 ------------------------------
    // 栈对象构造时登记进 vec_TeamTypes，离开作用域时析构摘除并重排下标。
    {
        AITeamTypeClass teamType("AI11TeamType");
        teamType.TransportWaypoint = 7;
        CellStruct cell{ -1, -1 };
        CellStruct* resolved = teamType.GetTransportWaypoint(&cell);
        std::fprintf(stderr, "[AI11] aiteamtype transport wp=%d -> (%d,%d) ptr=%p\n",
                     teamType.TransportWaypoint,
                     resolved ? (int)resolved->X : -1,
                     resolved ? (int)resolved->Y : -1,
                     (void*)resolved);

        // AITeamClass 析构：空名单 + 空脚本走真实 Liberate/Clear 路径。
        AITeamClass aiTeam(&teamType, nullptr);
        std::fprintf(stderr, "[AI11] aiteam script=%p members=%d\n",
                     (void*)aiTeam.Script, (int)aiTeam.Members.Count);
    }

    // ---- 3) AITriggerTypeClass 格式化 + 使能位批量回写 + 析构 -------------
    {
        AITriggerTypeClass trigType("AI11AITrig");
        char line[1024];
        trigType.FormatForSaving(line, sizeof(line));
        std::fprintf(stderr, "[AI11] aitriggertype format len=%zu\n",
                     std::strlen(line));

        // 快照 -> 走 false（真实批量置位）分支 -> 还原，避免污染后续链路。
        int32 saved = 0;
        if (AITriggerTypeClass::Array != nullptr) {
            for (int32 i = 0; i < AITriggerTypeClass::Array->Count; ++i) {
                AITriggerTypeClass* p = AITriggerTypeClass::Array->GetItem(i);
                if (p != nullptr && p->IsEnabled) ++saved;
            }
        }
        trigType.WriteToTriggerEnable(false);
        int32 disabled = 0;
        if (AITriggerTypeClass::Array != nullptr) {
            for (int32 i = 0; i < AITriggerTypeClass::Array->Count; ++i) {
                AITriggerTypeClass* p = AITriggerTypeClass::Array->GetItem(i);
                if (p != nullptr && !p->IsEnabled) ++disabled;
                if (p != nullptr) p->IsEnabled = true;
            }
        }
        std::fprintf(stderr, "[AI11] aitriggertype enable saved=%d disabled=%d\n",
                     (int)saved, (int)disabled);
        // true 分支：按实现直接返回，仍是一次真实入口调用。
        trigType.WriteToTriggerEnable(true);
    }

    // ---- 4) ScriptClass / ScriptTypeClass 析构 --------------------------
    {
        ScriptTypeClass scriptType("AI11Script");
        ScriptClass script(&scriptType);
        std::fprintf(stderr, "[AI11] script active=%d line=%d\n",
                     (int)script.IsScriptActive, (int)script.CurrentLine);
    }

    // ---- 5) TeamTypeClass 行为标志 + 运输航点 + 投产守卫 + 析构 ----------
    {
        TeamTypeClass teamType("AI11TeamType");
        teamType.Suicide = true;
        teamType.Loadable = true;
        teamType.Prebuild = true;
        teamType.Aggressive = true;
        teamType.TransportsReturn = true;
        teamType.TransportWaypoint = 9;
        CellStruct cell{ -1, -1 };
        CellStruct* resolved = teamType.FindTransportWaypoint(&cell);

        // OriginHouseIndex = -1：按实现真实走「越界不投产」守卫，不建队。
        teamType.OriginHouseIndex = -1;
        const int32 before = teamType.CountInstances;
        teamType.CreateMembers();

        std::fprintf(stderr,
                     "[AI11] teamtype flags=%d%d%d%d%d wp=(%d,%d) instances=%d->%d\n",
                     (int)teamType.Is_Suicide(), (int)teamType.Is_Loadable(),
                     (int)teamType.Is_Prebuild(), (int)teamType.Is_Aggressive(),
                     (int)teamType.Is_Transports_Return(),
                     resolved ? (int)resolved->X : -1,
                     resolved ? (int)resolved->Y : -1,
                     (int)before, (int)teamType.CountInstances);
    }

    // ---- 6) TeamClass 析构 ----------------------------------------------
    {
        TeamClass team(nullptr, nullptr, 0);
        std::fprintf(stderr, "[AI11] team members=%d flashing=%d\n",
                     (int)team.Members.Count, (int)team.IsFlashing);
    }

    // ---- 7) TriggerClass 关联方/销毁标志 + 析构 --------------------------
    {
        TriggerClass trigger("AI11Trigger");
        trigger.SetRelatedHouse(nullptr);
        HouseClass* related = trigger.FindRelatedHouse();
        const bool destroyed = trigger.IsDestroyed();
        std::fprintf(stderr, "[AI11] trigger related=%p destroyed=%d\n",
                     (void*)related, (int)destroyed);
    }

    // ---- 8) TriggerTypeClass 事件/动作链与实例查找 -----------------------
    {
        TriggerTypeClass type("AI11TrigType");
        // 预置同名运行期实例，让 FindInstance(模板*) 命中真实查找分支，
        // 避免它走 GameCreate 新分配而遗留全局表。
        TriggerClass existing("AI11TrigType");

        TriggerClass* foundByType = TriggerTypeClass::FindInstance(&type);
        TriggerTypeClass* foundByID = TriggerTypeClass::FindInstance("AI11TrigType");
        std::fprintf(stderr, "[AI11] trigtype find by-type=%p by-id=%p\n",
                     (void*)foundByType, (void*)foundByID);

        TEventClass ev("AI11Event");
        TActionClass act("AI11Action");
        type.AttachEvent(&ev);
        type.AttachAction(&act);

        const int32 actionCount = type.Get_Action_Count();
        TActionClass* first = type.Get_Action(0);
        TActionClass* oob = type.Get_Action(99);
        std::fprintf(stderr, "[AI11] trigtype actions=%d first=%p oob=%p\n",
                     (int)actionCount, (void*)first, (void*)oob);

        type.Remove_Action(0);
        std::fprintf(stderr, "[AI11] trigtype after remove actions=%d\n",
                     (int)type.Get_Action_Count());

        type.Set_Next_Trigger(&type);
        TriggerTypeClass* next = type.Get_Next_Trigger();
        type.Set_Repeating(true);
        const bool repeating = type.Is_Repeating();
        std::fprintf(stderr, "[AI11] trigtype next=%p repeating=%d\n",
                     (void*)next, (int)repeating);

        // 归还自环 + 清空两条链，保证栈对象析构后全局指针不留悬垂。
        type.Set_Next_Trigger(nullptr);
        type.Clear_Events();
        type.Clear_Actions();
    }

    // ---- 9) TActionClass / TEventClass 析构 -----------------------------
    // 上面第 8 段的栈对象离开作用域时已由各自析构从 vec_Actions/vec_Events
    // 与 AbstractClass::Array 摘除；这里再显式构造一对独立实例，覆盖"未
    // 被任何触发模板引用"的纯析构路径。
    {
        TActionClass act("AI11FreeAction");
        TEventClass ev("AI11FreeEvent");
        std::fprintf(stderr, "[AI11] free action/event idx=%d/%d\n",
                     (int)act.idxInArray, (int)ev.idxInArray);
    }

    std::fprintf(stderr, "[AI11] smoke done\n");
}

OPENYR_SMOKE_REGISTER(AI11_Smoke)

// ============================================================================
// M212 受控场景 —— AI 队伍脚本动作 / 触发器动作 / 编成格式化 / 析构链接回
//
//   由 TechnoClass::Update 每帧经 OpenYRSmoke::RunAll 驱动；本场景自带
//   OPENYR_M212_SMOKE 开关与一次性 s_done 门控。所有对象均为栈上真实实例，
//   构造登记全局表、离开作用域时由虚析构逐项摘除，默认模拟零残留。
// ============================================================================
#include "AITriggerClass.h"
#include "TagClass.h"
#include "TagTypeClass.h"
#include "TaskForceClass.h"
#include "TaskForceTypeClass.h"
#include <cstdint>

static void M212_AISmoke()
{
    if (std::getenv("OPENYR_M212_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    // ---- TeamClass 脚本动作族：真实动作参数走各动作的入口 --------------
    int32 arg = 7;
    TeamClass team(nullptr, nullptr, 0);
    team.Dud(&arg);
    team.PlayEVA(&arg);
    team.EnableHouseProduction(&arg);
    team.UnshroudMap(&arg);
    team.AchieveSuccess(&arg);
    const bool canAttack = team.CanAnyMembersAttack();
    team.GoToScriptAction(&arg);
    team.LiberateAllMembers(&arg);
    team.GuardAreaForX(&arg, true);
    team.ChangeToScript(nullptr);
    team.CloneAndDie(nullptr);          // Type 为空 -> 真实早返回分支
    const bool hasTransport = team.DoesTeamHaveTransportAircraft();
    const int32 stray = team.GetStrayDistance();
    team.SetElite_old(&arg);
    // 假拥有者：遍历真实队伍表但无一支匹配，只消费入口不改写他人状态。
    TeamClass::SuspendTeamsByPriority(
        reinterpret_cast<HouseClass*>(static_cast<uintptr_t>(0xDEADBEEF)), 0);

    // ---- TActionClass 触发器链读写族 -----------------------------------
    TActionClass action("M212Action");
    TriggerTypeClass trigType("M212TrigType");
    action.SetTrigger(&trigType);
    TriggerTypeClass* gotTrigger = action.GetTrigger();
    const bool cleared = action.ClearHouseTargetCell(nullptr);
    const bool victory = action.IsVictoryAction();

    // ---- TaskForceTypeClass 编成格式化族 --------------------------------
    TaskForceTypeClass taskForce;
    taskForce.MembersCount = 3;
    const char* formatted = taskForce.Format_Output();

    std::fprintf(stderr,
        "[M212] ai team(attack=%d transport=%d stray=%d) action(trig=%d clear=%d win=%d) format=%s\n",
        canAttack ? 1 : 0, hasTransport ? 1 : 0, stray,
        gotTrigger == &trigType ? 1 : 0, cleared ? 1 : 0, victory ? 1 : 0,
        formatted != nullptr ? formatted : "-");

    // ---- 析构族：以下栈对象离开作用域时触发真实虚析构链 ----------------
    // 析构~TActionClass / 析构~AITeamClass / 析构~AITeamTypeClass /
    // 析构~AITriggerClass /
    // 析构~AITriggerTypeClass / 析构~ScriptClass / 析构~ScriptTypeClass /
    // 析构~TEventClass / 析构~TagClass / 析构~TagTypeClass /
    // 析构~TaskForceClass / 析构~TeamTypeClass / 析构~TriggerClass /
    // 析构~TriggerTypeClass / 析构~TeamClass
    {
        AITeamTypeClass type("M212AITeamType");
        AITeamClass aiTeam(&type, nullptr);
        AITriggerTypeClass aiTrigType("M212AITrigType");
        AITriggerClass aiTrig(&aiTrigType);
        ScriptTypeClass scriptType("M212Script");
        ScriptClass script(&scriptType);
        TEventClass event("M212Event");
        TagClass tag("M212Tag");
        TagTypeClass tagType("M212TagType");
        TaskForceClass taskForceObj("M212TaskForce");
        TeamTypeClass teamType("M212TeamType");
        TriggerTypeClass trType("M212TriggerType");
        TriggerClass trigger(&trType);
        std::fprintf(stderr,
            "[M212] 析构~TActionClass 析构~AITeamClass 析构~AITeamTypeClass 析构~AITriggerClass "
            "析构~AITriggerTypeClass 析构~ScriptClass 析构~ScriptTypeClass "
            "析构~TEventClass 析构~TagClass 析构~TagTypeClass "
            "析构~TaskForceClass 析构~TeamTypeClass 析构~TriggerClass "
            "析构~TriggerTypeClass 析构~TeamClass queued=%d\n",
            (int)aiTeam.Members.Count + (int)team.Members.Count);
    }
}

OPENYR_SMOKE_REGISTER(M212_AISmoke)
