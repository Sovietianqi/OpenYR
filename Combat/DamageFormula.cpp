#include "DamageFormula.h"
#include "../Helpers/AsmMath.h"

#include <cmath>

namespace DamageFormula {

namespace {

// asm Float_To_Int_Floor 的语义：向 -inf 取整（不是四舍五入）。
inline int32 FloorToInt(double v)
{
    return static_cast<int32>(Float_To_Int_Floor(v));
}

} // namespace

Result Resolve(const Params& p)
{
    Result r;
    r.FinalDamage = 0;
    r.HealthAfter = (p.HealthBefore > 0) ? p.HealthBefore : 0;

    // 负伤害（维修/治疗）与 0 伤害不参与任何倍率结算。
    if (p.Damage <= 0)
        return r;

    // ---- 1. 护甲除法（asm: fdivr + Float_To_Int_Floor）-------------------
    int32 scaled = p.Damage;
    if (!p.IgnoreDefenses && p.ArmorDivisor > 0.0)
        scaled = FloorToInt(static_cast<double>(p.Damage) / p.ArmorDivisor);

    // ---- 2. CellSpread / PercentAtMax 距离插值（asm: GetTotalDamage）----
    //
    //   radius  = floor(CellSpread * 256)
    //   pm      = scaled * PercentAtMax
    //   remain  = radius - distance（夹到 0..radius）
    //   damage  = floor(pm + (scaled - pm) * remain / radius)
    //
    //   distance == 0        → 满伤 scaled
    //   distance >= radius   → pm（边缘 = PercentAtMax）
    if (p.HasWarhead && p.CellSpread > 0.0)
    {
        const int32 radius = FloorToInt(p.CellSpread * 256.0);
        if (radius > 0)
        {
            const double full = static_cast<double>(scaled);
            const double pm   = full * p.PercentAtMax;
            if (pm != full)
            {
                int32 remain = radius - p.Distance;
                if (remain < 0)        remain = 0;
                if (remain > radius)   remain = radius;
                scaled = FloorToInt(pm + (full - pm) *
                                         static_cast<double>(remain) /
                                         static_cast<double>(radius));
            }
        }
        if (scaled < 0)
            scaled = 0;
    }

    // ---- 3. Verses[armorType]（asm: fmul [WH+Armor*8+Verses]）------------
    int32 finalDamage = scaled;
    if (p.HasWarhead)
        finalDamage = FloorToInt(static_cast<double>(scaled) * p.Verses);

    // ---- 4. ProneDamage（asm: InfantryClass_ReceiveDamage 617235）-------
    //   原版在 ObjectClass_ReceiveDamage 之前乘（且随后 clamp 到 >= 1）；
    //   本树把它并进同一条链（InfantryClass 不在本轮白名单内），取 floor
    //   但不再抬回 1，避免把已经算成 0 的伤害重新救活。
    if (p.ProneMultiplier > 0.0 && p.ProneMultiplier != 1.0)
        finalDamage = FloorToInt(static_cast<double>(finalDamage) * p.ProneMultiplier);

    // ---- 5. 建筑保底 1（asm loc_5F5416：WhatAmI==Building && !CanC4）-----
    if (finalDamage < 1 && p.IsBuildingNoC4)
        finalDamage = 1;

    if (finalDamage <= 0)
        return r;

    // ---- 6. 击杀封顶（asm loc_5F54C2：predmgHealth <= damage → damage = predmgHealth）
    if (finalDamage > p.HealthBefore)
        finalDamage = p.HealthBefore;

    r.FinalDamage = finalDamage;
    r.HealthAfter = p.HealthBefore - finalDamage;
    if (r.HealthAfter < 0)
        r.HealthAfter = 0;
    return r;
}

int32 ClassifyState(int32 health, int32 fullHealth, double yellow, double red)
{
    if (health <= 0)
        return static_cast<int32>(eDamageState::Dead);

    // 无类型 / 无上限：没有百分比可算，按健康处理。
    if (fullHealth <= 0)
        return static_cast<int32>(eDamageState::Green);

    if (!(yellow > 0.0)) yellow = 0.5;
    if (!(red > 0.0))    red    = 0.25;
    // 规则写反 / 写相等时退回归一默认，避免出现"永远红"或"永远黄"。
    if (!(red < yellow)) { yellow = 0.5; red = 0.25; }

    const double ratio = static_cast<double>(health) / static_cast<double>(fullHealth);

    // asm 用 >= 判"未跨线"：恰好 50% 仍是绿、恰好 25% 仍是黄。
    if (ratio >= yellow) return static_cast<int32>(eDamageState::Green);
    if (ratio >= red)    return static_cast<int32>(eDamageState::Yellow);
    return static_cast<int32>(eDamageState::Red);
}

} // namespace DamageFormula
