// ============================================================================
// SW12 受控 smoke 场景（第十二轮剩余孤儿接线验证）
//
// 单独成 TU：CMake GLOB 会把它编进 gamerecon，而 tools 下的最小 TU 集合不含
// 本文件，避免静态注册器引用未链接的 OpenYRSmoke::Register。
//
// 真实消费链：构造最小动作记录 + 触发器实例 -> TActionClass::ExecuteAction
//   -> AC12_SmokeChain（asm 同位置的栈上 ActionClass 适配器）
//   -> 39 个剩余 ActionClass 动作实现 -> [AC12] 探针。
// 全部收进 OPENYR_AC12_SMOKE 门控，默认路径零副作用、零输出。
// ============================================================================
#include "../AI/TActionClass.h"
#include "../AI/TriggerClass.h"
#include "../AI/TriggerTypeClass.h"
#include "../Scenario/ScenarioClass.h"
#include <Core/SmokeRegistry.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

static void Sw12_Smoke()
{
    if (std::getenv("OPENYR_AC12_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    // 两个 _unused 入口直接用 ScenarioClass::Instance 解析路点，必须确保
    // 场景已装载；未装载时整条链不驱动，避免解引用空单例。
    if (ScenarioClass::Instance == nullptr)
        return;

    TActionClass action(noinit);
    TriggerClass trigger(static_cast<TriggerTypeClass*>(nullptr));

    // Production 是不结束游戏、不弹影片、不改游戏状态的安全 case：AC12 的
    // 回接发生在 switch 之前，用它即可驱动整条链而不放大原 case 副作用。
    action.ActionKind = TAction::Production;
    action.ActionIndex = static_cast<int32>(TAction::Production);
    action.Waypoint = 0;
    action.P1_House = nullptr;
    action.P2_Object = nullptr;
    action.P3_Value = 0;
    action.P4_Value = 1;
    action.P5_Value = 0;
    action.P6_Value = 0;
    action.P7_Value = 2;
    action.P8_Value = 0;
    action.Trigger = nullptr;
    action.IsGlobal = false;
    action.TeamType = nullptr;
    action.TriggerType = nullptr;
    action.TagPtr = nullptr;
    std::memset(action.InlineName, 0, sizeof(action.InlineName));
    std::memset(action.Text, 0, sizeof(action.Text));

    action.ExecuteAction(&trigger);
    std::fprintf(stderr, "[AC12] smoke driven via ExecuteAction kind=%d\n",
                 static_cast<int32>(action.ActionKind));
}
OPENYR_SMOKE_REGISTER(Sw12_Smoke)
