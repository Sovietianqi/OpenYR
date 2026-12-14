// ============================================================================
// Sc13Smoke.cpp —— 第十三轮 Scenario / Rules「函数体在、真实链路零调用」接回场景
//
// 12 个孤儿入口按模块接回真实消费链：
//   * ScenarioClass 成员（9 个）-> 场景装载 / 剧本装载 / 存档回写 / 战役结算链
//   * ScenarioClass 静态入口（含在 9 个内） -> 战役选项 / 多人起点分配链
//   * RulesClass 回写入口（3 个） -> rules INI 解析链（Addition_* 转发 Read_*）
//
// 全部调用收在 OPENYR_SC13_SMOKE 门控内，由 OpenYRSmoke::RunAll() 每帧驱动
// （场景内一次性 s_done）；默认路径零构造、零输出、零副作用。
//
// 安全边界：
//   - 依赖 ScenarioClass::Instance 的入口，单例为空时整条链跳过，避免解引用空
//     单例（与 Sw12Smoke.cpp 同一保护）。
//   - ProceedToNextMission 会调 TheSession->EndGame()；本引擎 TheSession 恒为
//     nullptr（只有 Globals.cpp 的初始化赋值），仅在空会话分支下调用，绝不触发
//     结束游戏。若将来会话非空则如实跳过并打印。
//   - SaveMap / WriteLightingBasic 只写入栈上内存 CCINIClass，不触碰磁盘；
//     ShowCredits 转调的 Game::ProcessCampaignOptions 当前为空体。
// ============================================================================

#include <Core/SmokeRegistry.h>
#include <INI/INIClass.h>
#include <Rules/RulesClass.h>
#include <Scenario/ScenarioClass.h>

#include <cstdio>
#include <cstdlib>

// 仅用于对 ProceedToNextMission 加空会话保护；与 Game/Externs.h 中声明一致。
class SessionClass;
extern SessionClass* TheSession;

namespace {

void SC13_Probe(const char* family, const char* entry,
                long long a = 0, long long b = 0)
{
    std::fprintf(stderr, "[SC13] %s::%s a=%lld b=%lld\n", family, entry, a, b);
}

bool SC13_Enabled()
{
    static const bool on = (std::getenv("OPENYR_SC13_SMOKE") != nullptr);
    return on;
}

} // namespace

static void Sc13_Smoke()
{
    if (!SC13_Enabled()) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    // 1) 场景单例保护：未装载场景时整条链不驱动。
    ScenarioClass* pScenario = ScenarioClass::Instance;
    if (pScenario == nullptr) {
        std::fprintf(stderr, "[SC13] skip: ScenarioClass::Instance == nullptr\n");
        return;
    }
    SC13_Probe("instance", "select", 1, 0);

    // 最小真实场景：一份栈上内存 INI，写入若干键让各读取分支真正跑起来，
    // 同时作为 SaveMap / WriteLightingBasic 的写回目标（不落盘）。
    CCINIClass ini;
    ini.WriteString("VariableNames", "0", "SC13_Var");
    ini.WriteString("Movies", "1", "SC13MOVIE");
    ini.WriteInteger("Maximums", "Players", 2);
    ini.WriteInteger("Easy", "FirePower", 1);

    // ---- ScenarioClass 成员：剧本装载 / 清单 / 会话链 ------------------------
    {
        // [VIRT] 虚函数，签名不变；无秘密实验室时返回空，不解引用 pHouse。
        TechnoTypeClass* pSecret = pScenario->AssignSecretProduction(nullptr);
        SC13_Probe("Scenario", "AssignSecretProduction", pSecret != nullptr ? 1 : 0);

        pScenario->GenerateDropshipLoadout(nullptr);
        SC13_Probe("Scenario", "GenerateDropshipLoadout", 1);

        // 仅在空会话（无 EndGame 副作用）分支进入；非空会话如实跳过。
        if (TheSession == nullptr) {
            pScenario->ProceedToNextMission();
            SC13_Probe("Scenario", "ProceedToNextMission", 1, 0);
        } else {
            std::fprintf(stderr, "[SC13] skip: ProceedToNextMission (TheSession!=nullptr)\n");
        }

        pScenario->ReadGlobalVariables(&ini);
        SC13_Probe("Scenario", "ReadGlobalVariables", 1);
    }

    // ---- ScenarioClass 成员：存档回写 / 战役结算链 ---------------------------
    {
        // 只写内存 INI：SaveWaypoints + WriteLocalVariables + SaveMapToINI。
        pScenario->SaveMap(&ini);
        SC13_Probe("Scenario", "SaveMap", 1);

        // 转调 Game::ProcessCampaignOptions（当前为空体，无发包/弹窗）。
        pScenario->ShowCredits();
        SC13_Probe("Scenario", "ShowCredits", 1);
    }

    // ---- ScenarioClass 静态入口：战役选项 / 多人起点分配链 -------------------
    {
        ScenarioClass::Smth();
        SC13_Probe("Scenario", "Smth", 1);

        ScenarioClass::SmthStartingHouses5();
        SC13_Probe("Scenario", "SmthStartingHouses5", 1);
    }

    // ---- ScenarioClass 成员：[Header]/[Basic]/[Ranking]/[Lighting] 回写 -------
    {
        pScenario->WriteLightingBasic(&ini);
        SC13_Probe("Scenario", "WriteLightingBasic", 1);
    }

    // ---- RulesClass 回写入口：rules INI 解析链 -------------------------------
    {
        // 优先复用场景已建的规则单例（字段齐全），无实例时退到临时对象。
        RulesClass* pRules = RulesClass::Instance;
        bool owned = false;
        if (pRules == nullptr) {
            pRules = new RulesClass();
            owned = true;
        }
        SC13_Probe("Rules", "instance", 1, owned ? 1 : 0);

        pRules->Addition_Movies(&ini);
        SC13_Probe("Rules", "Addition_Movies", 1);

        pRules->Addition_Maximums(&ini);
        SC13_Probe("Rules", "Addition_Maximums", 1);

        pRules->LoadDifficulties_unused(&ini);
        SC13_Probe("Rules", "LoadDifficulties_unused", 1);

        if (owned) {
            delete pRules;
        }
    }

    SC13_Probe("SC13", "done", 12, 0);
}

OPENYR_SMOKE_REGISTER(Sc13_Smoke)
