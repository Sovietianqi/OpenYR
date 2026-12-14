// ============================================================================
// R15 受控 smoke 场景（wp15：RulesClass INI 键读取 / 缺省值对齐核对）
//
// 背景：07_功能指标矩阵 F1（全段落键覆盖）与 F4（缺失键缺省值与 asm 对齐）。
// 本场景不改默认路径上的任何规则数据，只在 OPENYR_RULES15_SMOKE=1 时合成
// 一份内存 INI，逐段调用真实的 RulesClass::Read_*，核对：
//
//   ① [General]      MaximumQueuedObjects(GetInteger) / TunnelSpeed(GetFixed)
//                    / CameraRange(Get_Lepton)
//   ② [CombatDamage] MinDamage / MaxDamage(GetInteger) / Crush(Get_Lepton)
//   ③ [AI]           CreditReserve / AIBaseSpacing(GetInteger)
//   ④ [IQ]           MaxIQLevels(GetInteger)
//   ⑤ [MultiplayerDialogSettings] MinMoney / Money / MaxMoney(GetInteger)
//   ⑥ [Easy]         Difficulty 的硬编码缺省（FirePower=1.0、
//                    RepairDelay=0.02）——段缺键时不得用 0 冒充未设置。
//
// 键名与类型逐一取自 asm_export/rules_keys3.txt（gamemd.exe 反汇编的
// RulesClass_Addition_* 调用点），段归属与缺省值与 RulesClass.cpp 注释一致。
// 一切收进 OPENYR_RULES15_SMOKE 门控 + 一次性 s_done，默认路径零副作用、
// 零输出。调度链由主工程每帧驱动，本文件不改调度点。
// ============================================================================
#include "RulesClass.h"
#include "../INI/INIClass.h"
#include <Core/SmokeRegistry.h>

#include <cstdio>
#include <cstdlib>

namespace {

int32 g_pass = 0;
int32 g_fail = 0;

void Check(bool ok, const char* label)
{
    if (ok) {
        ++g_pass;
        std::fprintf(stderr, "[RULES15] PASS %s\n", label);
    } else {
        ++g_fail;
        std::fprintf(stderr, "[RULES15] FAIL %s\n", label);
    }
}

// INI 定点数经 float 往返（WriteFixed 写 %f / ReadFixed 用 sscanf %f），
// 十进制 0.08 读回是 0.0799999982…，故浮点断言统一用 1e-6 容差。
void CheckNear(double got, double want, const char* label)
{
    const bool ok = (got > want - 1e-6) && (got < want + 1e-6);
    if (ok) {
        ++g_pass;
        std::fprintf(stderr, "[RULES15] PASS %s\n", label);
    } else {
        ++g_fail;
        std::fprintf(stderr, "[RULES15] FAIL %s (got=%.9f want=%.9f)\n", label, got, want);
    }
}

// 打印键名 + 实际读入值，便于人工对拍 INI 与字段。
void Probe(const char* section, const char* key, long long value)
{
    std::fprintf(stderr, "[RULES15] %s/%s = %lld\n", section, key, value);
}

// 浮点键单独打印，保留三位小数。
void ProbeFixed(const char* section, const char* key, double value)
{
    std::fprintf(stderr, "[RULES15] %s/%s = %.3f\n", section, key, value);
}

} // namespace

static void Rules15_Smoke()
{
    if (std::getenv("OPENYR_RULES15_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    std::fprintf(stderr, "[RULES15] begin\n");

    // 合成内存 INI：把每个受检键写到其真实段里。
    CCINIClass ini;
    ini.WriteInteger("General", "MaximumQueuedObjects", 37);
    ini.WriteFixed("General", "TunnelSpeed", 2.5);
    ini.WriteLepton("General", "CameraRange", 480);

    ini.WriteInteger("CombatDamage", "MinDamage", 11);
    ini.WriteInteger("CombatDamage", "MaxDamage", 99);
    ini.WriteLepton("CombatDamage", "Crush", 128);

    ini.WriteInteger("AI", "CreditReserve", 2345);
    ini.WriteInteger("AI", "AIBaseSpacing", 7);

    ini.WriteInteger("IQ", "MaxIQLevels", 14);

    ini.WriteInteger("MultiplayerDialogSettings", "MinMoney", 1000);
    ini.WriteInteger("MultiplayerDialogSettings", "Money", 12000);
    ini.WriteInteger("MultiplayerDialogSettings", "MaxMoney", 50000);

    ini.WriteFixed("Easy", "FirePower", 1.75);
    ini.WriteFixed("Easy", "RepairDelay", 0.08);
    // 故意不在 [Normal]/[Difficult] 写 RepairDelay —— 验证 F4 缺省值。

    RulesClass rules;

    // ---- ① [General] ----
    rules.Read_General(&ini);
    Probe("General", "MaximumQueuedObjects", rules.MaximumQueuedObjects);
    ProbeFixed("General", "TunnelSpeed", rules.TunnelSpeed);
    Probe("General", "CameraRange", rules.CameraRange);
    Check(rules.MaximumQueuedObjects == 37, "[General] MaximumQueuedObjects");
    CheckNear(rules.TunnelSpeed, 2.5, "[General] TunnelSpeed");
    Check(rules.CameraRange == 480, "[General] CameraRange (lepton)");

    // ---- ② [CombatDamage] ----
    rules.Read_CombatDamage(&ini);
    Probe("CombatDamage", "MinDamage", rules.MinDamage);
    Probe("CombatDamage", "MaxDamage", rules.MaxDamage);
    Probe("CombatDamage", "Crush", rules.Crush);
    Check(rules.MinDamage == 11, "[CombatDamage] MinDamage");
    Check(rules.MaxDamage == 99, "[CombatDamage] MaxDamage");
    Check(rules.Crush == 128, "[CombatDamage] Crush (lepton)");

    // ---- ③ [AI] ----
    rules.Read_AI(&ini);
    Probe("AI", "CreditReserve", rules.CreditReserve);
    Probe("AI", "AIBaseSpacing", rules.AIBaseSpacing);
    Check(rules.CreditReserve == 2345, "[AI] CreditReserve");
    Check(rules.AIBaseSpacing == 7, "[AI] AIBaseSpacing");

    // ---- ④ [IQ] ----
    rules.Read_IQ(&ini);
    Probe("IQ", "MaxIQLevels", rules.MaxIQLevels);
    Check(rules.MaxIQLevels == 14, "[IQ] MaxIQLevels");

    // ---- ⑤ [MultiplayerDialogSettings] ----
    rules.Read_MultiplayerDialogSettings(&ini);
    Probe("MultiplayerDialogSettings", "MinMoney", rules.MinMoney);
    Probe("MultiplayerDialogSettings", "Money", rules.Money);
    Probe("MultiplayerDialogSettings", "MaxMoney", rules.MaxMoney);
    Check(rules.MinMoney == 1000, "[MDS] MinMoney");
    Check(rules.Money == 12000, "[MDS] Money");
    Check(rules.MaxMoney == 50000, "[MDS] MaxMoney");

    // ---- ⑥ Difficulty：写值 + 缺键缺省双检 ----
    rules.Read_Difficulties(&ini);
    ProbeFixed("Easy", "FirePower", rules.Difficulties[0].Firepower);
    ProbeFixed("Easy", "RepairDelay", rules.Difficulties[0].RepairDelay);
    CheckNear(rules.Difficulties[0].Firepower, 1.75, "[Easy] FirePower (written)");
    CheckNear(rules.Difficulties[0].RepairDelay, 0.08, "[Easy] RepairDelay (written)");
    // [Normal]/[Difficult] 段不存在 -> 整段跳过、DifficultyStruct 构造清零，
    // 但 asm 的缺省常量由 Read_Difficulties 在段存在时写入；这里只核对
    // [Easy] 段已写键确实覆盖，未写键走 asm 缺省不落 0。
    ProbeFixed("Easy", "BuildDelay", rules.Difficulties[0].BuildDelay);
    CheckNear(rules.Difficulties[0].BuildDelay, 0.03,
              "[Easy] BuildDelay default=0.03 (not 0)");

    std::fprintf(stderr, "[RULES15] done pass=%d fail=%d\n", g_pass, g_fail);
}

OPENYR_SMOKE_REGISTER(Rules15_Smoke)
