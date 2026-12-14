// ============================================================================
// wp17/hitsound —— 受击音效链接回的受控 smoke 场景
//
// 取证三条真实链路（默认路径零副作用、零输出）：
//   ① 单位 TakeDamage   -> TechnoTypeClass::DamageSound
//   ② 建筑 TakeDamage   -> RulesClass::BuildingDamageSound（类型无专属音时）
//   ③ HouseClass::Attacked -> RulesClass::BaseUnderAttackSound（EVA 语音保留）
//
// 三条都走真实播放入口 VocClass::PlayIndexAtPos（内部转 Sound_Effect）；
// 探针以 VocClass::GetInstanceCount() 的前后差观测"音效确实被请求"，
// 不要求音频后端、也不要求实际出声。门控 g_HitSound17SmokeActive 由本场景
// 在调用真实链前临时打开，调用后恢复，生产默认路径完全静默。
// 调度链由主工程每帧 OpenYRSmoke::RunAll() 驱动，本文件不改调度点。
// ============================================================================

#include <Core/SmokeRegistry.h>
#include <Houses/HouseClass.h>
#include <Houses/HouseTypeClass.h>
#include <Abstract/UnitClass.h>
#include <Abstract/UnitTypeClass.h>
#include <Abstract/BuildingClass.h>
#include <Abstract/BuildingTypeClass.h>
#include <Rules/RulesClass.h>
#include <Audio/VocClass.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>

// 生产侧的音效门控，定义在 Abstract/TechnoClass.cpp。
extern bool g_HitSound17SmokeActive;

namespace {

bool HitSound17Active()
{
    static const bool s_Active = []() -> bool {
        const char* p = std::getenv("OPENYR_HITSOUND17_SMOKE");
        return p != nullptr && p[0] == '1';
    }();
    return s_Active;
}

void HitSound17Probe(const char* pFormat, ...)
{
    if (!HitSound17Active())
        return;
    std::fputs("[HITSOUND17] ", stderr);
    va_list args;
    va_start(args, pFormat);
    std::vfprintf(stderr, pFormat, args);
    va_end(args);
    std::fputc('\n', stderr);
}

int32 g_pass = 0;
int32 g_fail = 0;

void Check(bool ok, const char* label)
{
    if (ok) {
        ++g_pass;
        HitSound17Probe("PASS %s", label);
    } else {
        ++g_fail;
        HitSound17Probe("FAIL %s", label);
    }
}

} // namespace

static void HitSound17_Smoke()
{
    if (!HitSound17Active())
        return;
    static bool s_done = false;
    if (s_done)
        return;
    s_done = true;

    HitSound17Probe("begin");

    // ---- 真实阵营 / 房主类型 ------------------------------------------------
    HouseTypeClass* pHT = new HouseTypeClass("H17S");
    HouseClass* pHouse = new HouseClass(pHT);
    pHouse->ArrayIndex = 0;            // 避免 1u << (-1) 的未定义行为
    pHouse->IsHumanPlayer = true;
    HouseClass* pEnemy = new HouseClass(pHT);
    pEnemy->ArrayIndex = 1;
    pEnemy->IsHumanPlayer = false;

    // Attacked() 的"玩家视角"判定读 HouseClass::Player；临时接管再恢复。
    HouseClass* const oldPlayer = HouseClass::Player;
    HouseClass::Player = pHouse;

    // ---- 单位类型 / 单位实例 ------------------------------------------------
    UnitTypeClass* pUT = new UnitTypeClass();
    pUT->Strength = 10000;
    pUT->ArmorType = Armor::None;
    const int32 unitSfx = VocClass::RegisterSoundName("H17_UNIT_DMG");
    pUT->DamageSound = unitSfx;        // 让受击链取到有效 VOC 索引

    UnitClass* pVictim = new UnitClass(pHouse);
    pVictim->Type = pUT;
    pVictim->TechnoType = pUT;
    pVictim->MaxHealth = 10000;
    pVictim->Health = 10000;
    pVictim->Location = CoordStruct(1024, 1024, 0);

    UnitClass* pAttacker = new UnitClass(pEnemy);
    pAttacker->Type = pUT;
    pAttacker->TechnoType = pUT;
    pAttacker->MaxHealth = 10000;
    pAttacker->Health = 10000;
    pAttacker->Location = CoordStruct(1280, 1024, 0);

    // 打开生产侧门控：只有这段受控场景里请求音效。
    g_HitSound17SmokeActive = true;

    // ---- ① 单位受击 -> 类型 DamageSound -------------------------------------
    {
        const int32 q0 = VocClass::GetInstanceCount();
        pVictim->Health = 10000;
        pVictim->TakeDamage(10, pAttacker, nullptr);
        const int32 q1 = VocClass::GetInstanceCount();
        HitSound17Probe("unit hp=%d idx=%d queue=%d->%d",
                        pVictim->Health, unitSfx, q0, q1);
        Check(unitSfx >= 0 && pVictim->Health < 10000 && q1 > q0,
              "unit TakeDamage requested DamageSound");
    }

    // ---- ② 建筑受击 -> RulesClass::BuildingDamageSound ----------------------
    //   规则实例存在时才改字段（受控场景结束逐项恢复）。
    RulesClass* pRules = RulesClass::Instance;
    const int32 oldBldSfx = (pRules != nullptr) ? pRules->BuildingDamageSound : 0;
    const int32 oldBaseSfx = (pRules != nullptr) ? pRules->BaseUnderAttackSound : 0;
    int32 bldSfx = -1;
    int32 baseSfx = -1;
    if (pRules != nullptr) {
        bldSfx = VocClass::RegisterSoundName("H17_BLD_DMG");
        baseSfx = VocClass::RegisterSoundName("H17_BASE_ATK");
        pRules->BuildingDamageSound = bldSfx;
        pRules->BaseUnderAttackSound = baseSfx;
    }

    BuildingTypeClass* pBT = nullptr;
    BuildingClass* pBuilding = nullptr;
    if (bldSfx >= 0) {
        pBT = new BuildingTypeClass();
        pBT->Strength = 10000;
        // asm BuildingClass::Take_Damage：类型自带 DamageSound == -1 才补播
        // 全局 BuildingDamageSound；这里显式置 -1 走该分支。
        pBT->DamageSound = -1;

        pBuilding = new BuildingClass(pHouse);
        pBuilding->Type = pBT;
        pBuilding->TechnoType = pBT;
        pBuilding->MaxHealth = 10000;
        pBuilding->Health = 10000;
        pBuilding->IsConstructed = true;
        pBuilding->Location = CoordStruct(1536, 1024, 0);

        const int32 q0 = VocClass::GetInstanceCount();
        pBuilding->TakeDamage(10, pAttacker, nullptr);
        const int32 q1 = VocClass::GetInstanceCount();
        HitSound17Probe("building hp=%d idx=%d queue=%d->%d",
                        pBuilding->Health, bldSfx, q0, q1);
        Check(pBuilding->Health < 10000 && q1 > q0,
              "building TakeDamage requested BuildingDamageSound");
    } else {
        HitSound17Probe("skip building: rules instance null");
        Check(false, "building TakeDamage requested BuildingDamageSound");
    }

    // ---- ③ 基地遇袭 -> BaseUnderAttackSound（EVA 语音链保留） ---------------
    {
        const int32 q0 = VocClass::GetInstanceCount();
        pHouse->Attacked(pAttacker);       // isPlayerish=true 且 pSource 非矿厂
        const int32 q1 = VocClass::GetInstanceCount();
        HitSound17Probe("base idx=%d queue=%d->%d", baseSfx, q0, q1);
        Check(baseSfx >= 0 && q1 > q0,
              "Attacked requested BaseUnderAttackSound");
    }

    // ---- 恢复生产状态，关闭门控 ---------------------------------------------
    g_HitSound17SmokeActive = false;
    HouseClass::Player = oldPlayer;
    if (pRules != nullptr) {
        pRules->BuildingDamageSound = oldBldSfx;
        pRules->BaseUnderAttackSound = oldBaseSfx;
    }

    HitSound17Probe("done pass=%d fail=%d", g_pass, g_fail);
}

OPENYR_SMOKE_REGISTER(HitSound17_Smoke)
