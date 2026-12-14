// ============================================================================
// W14 受控 smoke 场景（wp14：Warhead 字段在伤害结算的生效核对）
//
// 背景：07_功能指标矩阵 B3 列出 Warhead 的 Verses / ProneDamage / Wall /
// Tiberium / IonCannon / PsychicDamage / CellSpread / PercentAtMax 等字段，
// 要求「改字段 → 伤害/命中按公式变」。本场景不改默认路径上的任何规则数据，
// 只在 OPENYR_WARHEAD14_SMOKE=1 时经真实结算链逐项取证：
//
//   ① Verses 整除顺序：DamageFormula::Resolve(dmg=7, verses=0.5) == 3，
//      且经 TechnoClass::TakeDamage_Impl（护甲除法 → Verses → floor）同值；
//   ② ProneDamage：同一枚弹头打站立步兵与卧倒步兵，后者伤害 ×ProneDamage。
//      卧倒用 InfantryClass::Prone() 置真实姿态字段 IsProneNow（不靠派生类
//      隐藏的 CurrentSequence），覆盖 TakeDamage_Impl 的真实判据；
//   ③ PsychicDamage：ImmuneToPsionicWeapons 目标吃心灵弹 → 0 伤害；
//   ④ Wall：WeaponTypeClass::CanHitWall 读弹头 Wall 字段；
//   ⑤ Tiberium / Wall 破坏：字段驱动 IsTiberiumDestroyerWeapon /
//      IsWallDestroyerWeapon 判据（DamageArea.cpp:198/213 与
//      MapDamageAtCell.cpp:307-315 据此清矿、拆墙）；
//   ⑥ CellSpread / PercentAtMax：距离 = 0 满伤，距离 ≥ radius 取 PercentAtMax；
//   ⑦ IonCannon：asm 与 INI 键均无此 Warhead 字段，属于 SuperWeapon/Anim
//      概念，按「语义推不出就写进报告说明」处理，不在此编造弹头分支。
//
// 一切收进 OPENYR_WARHEAD14_SMOKE 门控 + 一次性 s_done，默认路径零副作用、
// 零输出。调度链由主工程每帧驱动，本文件不改调度点。
// ============================================================================
#include "DamageFormula.h"
#include "WarheadTypeClass.h"
#include "WeaponTypeClass.h"
#include "../Abstract/InfantryClass.h"
#include "../Abstract/InfantryTypeClass.h"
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
        std::fprintf(stderr, "[WARHEAD14] PASS %s\n", label);
    } else {
        ++g_fail;
        std::fprintf(stderr, "[WARHEAD14] FAIL %s\n", label);
    }
}

// 造一份弹头参数：全部 Verses 设为给定值，其余保持默认值。
WarheadTypeClass* MakeWarhead(const char* id, float verses, float prone)
{
    WarheadTypeClass* pWH = WarheadTypeClass::FindOrAllocate(id);
    if (pWH == nullptr) return nullptr;
    for (int32 i = 0; i < 11; ++i)
        pWH->SetVersus(i, verses);
    pWH->ProneDamage = prone;
    pWH->PsychicDamage = false;
    pWH->IsTiberiumDestroyer = false;
    pWH->IsWallDestroyer = false;
    pWH->CellSpread = 0.0f;
    pWH->PercentAtMax = 1.0f;
    return pWH;
}

DamageFormula::Params BaseParams()
{
    DamageFormula::Params p{};
    p.Damage = 7;
    p.ArmorDivisor = 1.0;
    p.IgnoreDefenses = false;
    p.HasWarhead = true;
    p.Verses = 1.0;
    p.PercentAtMax = 1.0;
    p.CellSpread = 0.0;
    p.Distance = 0;
    p.ProneMultiplier = 1.0;
    p.IsBuildingNoC4 = false;
    p.HealthBefore = 1000;
    return p;
}

} // namespace

static void Warhead14_Smoke()
{
    if (std::getenv("OPENYR_WARHEAD14_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    std::fprintf(stderr, "[WARHEAD14] begin\n");

    // ① Verses 整除顺序（B4）：dmg=7, verses=0.5 → floor(3.5)=3，不是 4。
    {
        DamageFormula::Params p = BaseParams();
        p.Verses = 0.5;
        const int32 got = DamageFormula::Resolve(p).FinalDamage;
        std::fprintf(stderr, "[WARHEAD14] verses floor dmg=7 x0.5 = %d (want 3)\n", got);
        Check(got == 3, "verses floor dmg7 x0.5 == 3");
    }

    // 弹头 + 步兵类型 + 步兵实例：后续探针共用。
    if (WarheadTypeClass::Array == nullptr ||
        InfantryTypeClass::Array == nullptr ||
        InfantryClass::Array == nullptr)
    {
        std::fprintf(stderr, "[WARHEAD14] skip: type/object arrays not initialized\n");
        return;
    }

    WarheadTypeClass* pWH = MakeWarhead("W14WH", 0.5f, 0.5f);
    InfantryTypeClass* pIT = InfantryTypeClass::FindOrAllocate("W14IT");
    if (pWH == nullptr || pIT == nullptr) {
        std::fprintf(stderr, "[WARHEAD14] skip: type alloc failed\n");
        return;
    }
    pIT->ArmorType = Armor::None;
    pIT->Strength = 10000;

    InfantryClass* pInf = new InfantryClass(nullptr);
    if (pInf == nullptr) {
        std::fprintf(stderr, "[WARHEAD14] skip: infantry alloc failed\n");
        return;
    }
    pInf->TechnoType = pIT;
    pInf->Type = pIT;
    pInf->MaxHealth = 10000;
    pInf->Health = 10000;
    pInf->SetSequence(Sequence::Ready);
    pWH->CellSpread = 0.0f;
    pWH->PercentAtMax = 1.0f;
    pWH->PsychicDamage = false;

    // ①续 经真实 TakeDamage_Impl：护甲除法(÷1) → Verses(×0.5) → floor。
    {
        int32 final = -1;
        pInf->Health = 10000;
        pInf->SetSequence(Sequence::Ready);
        pInf->TakeDamage_Impl(7, nullptr, pWH, &final, false, 0);
        std::fprintf(stderr, "[WARHEAD14] impl verses dmg=7 final=%d hp=%d (want 3)\n",
                     final, pInf->Health);
        Check(final == 3 && pInf->Health == 9997, "TakeDamage_Impl Verses 0.5 -> 3");
    }

    // ② ProneDamage：站立吃满 Verses 后的伤害，卧倒再乘 0.5。
    //   用 Prone()/Unprone() 切真实姿态（IsProneNow），这是实战里步兵受压
    //   趴下后 MM 写到的字段；旧实现只查 FootClass::GetSequence()，被
    //   InfantryClass 的同名隐藏成员遮蔽，真实战斗永远读不到卧倒。
    {
        int32 stand = -1, prone = -1;
        pInf->Health = 10000;
        pInf->Unprone();
        pInf->TakeDamage_Impl(10, nullptr, pWH, &stand, false, 0);
        pInf->Health = 10000;
        pInf->Prone();
        pInf->TakeDamage_Impl(10, nullptr, pWH, &prone, false, 0);
        pInf->Unprone();
        std::fprintf(stderr, "[WARHEAD14] prone stand=%d prone=%d (want 5 / 2)\n",
                     stand, prone);
        // 站立：floor(10 × 0.5) = 5；卧倒：floor(floor(10 × 0.5) × 0.5) = 2。
        Check(stand == 5 && prone == 2, "ProneDamage halves damage for prone infantry");
    }

    // ③ PsychicDamage：免疫心灵武器类型 → 0 伤害（TakeDamage_Impl 免疫门）。
    {
        pIT->ImmuneToPsionicWeapons = true;
        pWH->PsychicDamage = true;
        pInf->Health = 10000;
        pInf->SetSequence(Sequence::Ready);
        int32 final = -1;
        pInf->TakeDamage_Impl(10, nullptr, pWH, &final, false, 0);
        std::fprintf(stderr, "[WARHEAD14] psychic immune final=%d hp=%d (want 0/10000)\n",
                     final, pInf->Health);
        Check(final == 0 && pInf->Health == 10000, "PsychicDamage immunity gate -> 0 damage");
        pIT->ImmuneToPsionicWeapons = false;
        pWH->PsychicDamage = false;
    }

    // ⑥ CellSpread / PercentAtMax：距离 0 满伤，距离 ≥ radius 取 PercentAtMax。
    {
        DamageFormula::Params p = BaseParams();
        p.Damage = 10;
        p.Verses = 1.0;
        p.CellSpread = 2.0;          // radius = floor(2 × 256) = 512
        p.PercentAtMax = 0.5;
        p.Distance = 0;
        const int32 center = DamageFormula::Resolve(p).FinalDamage;
        p.Distance = 512;            // 边缘 = PercentAtMax
        const int32 edge = DamageFormula::Resolve(p).FinalDamage;
        std::fprintf(stderr, "[WARHEAD14] spread center=%d edge=%d (want 10 / 5)\n",
                     center, edge);
        Check(center == 10 && edge == 5, "CellSpread/PercentAtMax distance falloff");
    }

    // ④ Wall：WeaponTypeClass::CanHitWall 直接读弹头 Wall 字段。
    {
        WeaponTypeClass* pW = WeaponTypeClass::FindOrAllocate("W14WG");
        if (pW != nullptr) {
            pW->Warhead = pWH;
            pWH->Wall = true;
            const bool on = pW->CanHitWall();
            pWH->Wall = false;
            const bool off = pW->CanHitWall();
            std::fprintf(stderr, "[WARHEAD14] wall canHit on=%d off=%d (want 1/0)\n",
                         on ? 1 : 0, off ? 1 : 0);
            Check(on && !off, "Warhead.Wall drives CanHitWall");
        } else {
            Check(false, "Warhead.Wall drives CanHitWall (weapon alloc)");
        }
    }

    // ⑤ Tiberium / Wall 破坏判据：字段 → getter 的真实接线。
    //   DamageArea::ApplyToCell（Combat/DamageArea.cpp:198/213）与
    //   MapClass::Damage_At_Cell（Map/MapDamageAtCell.cpp:307-315）分别用
    //   IsTiberiumDestroyerWeapon() / IsWallDestroyerWeapon() 与生成的
    //   Tiberium / Wall 字段决定清矿、拆墙。这里验证字段驱动这两个判据。
    {
        WarheadTypeClass* pDWH = MakeWarhead("W14DWH", 1.0f, 1.0f);
        if (pDWH != nullptr) {
            pDWH->IsTiberiumDestroyer = true;
            pDWH->IsWallDestroyer = false;
            const bool tibOn = pDWH->IsTiberiumDestroyerWeapon();
            const bool wallOff = pDWH->IsWallDestroyerWeapon();
            pDWH->IsTiberiumDestroyer = false;
            pDWH->IsWallDestroyer = true;
            const bool tibOff = pDWH->IsTiberiumDestroyerWeapon();
            const bool wallOn = pDWH->IsWallDestroyerWeapon();
            std::fprintf(stderr,
                         "[WARHEAD14] destroy tibOn=%d tibOff=%d wallOn=%d wallOff=%d"
                         " (want 1/0/1/0)\n",
                         tibOn ? 1 : 0, tibOff ? 1 : 0, wallOn ? 1 : 0, wallOff ? 1 : 0);
            Check(tibOn && !tibOff && wallOn && !wallOff,
                  "Tiberium/Wall destroyer flags drive settlement predicates");
        } else {
            Check(false, "Tiberium/Wall destroyer flags (warhead alloc)");
        }
    }

    // ⑦ IonCannon 不是 Warhead 字段：明确记录，避免被当成漏接线。
    std::fprintf(stderr,
                 "[WARHEAD14] ioncannon=not-a-warhead-field (SuperWeapon/Anim concept)\n");

    delete pInf;    // 析构会把实例从 InfantryClass::Array 摘掉，不留悬垂指针。
    std::fprintf(stderr, "[WARHEAD14] done pass=%d fail=%d\n", g_pass, g_fail);
}

OPENYR_SMOKE_REGISTER(Warhead14_Smoke)
