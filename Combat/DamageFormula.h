#pragma once

#include "../Core/Definitions.h"

// ============================================================================
// Combat/DamageFormula.h —— 技术类伤害的唯一数学核心
//
//  这一层只做"数字怎么变"，不碰任何对象状态：装甲除法、CellSpread/
//  PercentAtMax 距离插值、Verses、匍匐减伤、建筑保底、封顶，全部集中在这里。
//  TechnoClass::TakeDamage_Impl 是它唯一的调用方；Unit / Building / Aircraft
//  三条入口都转调 TakeDamage_Impl，因此三型目标的扣血必然同源同值。
//
//  asm 依据：
//    · 装甲除法 + floor            TechnoClass_ReceiveDamage（asm:1575554，
//                                  fdivr + Float_To_Int_Floor）
//    · CellSpread/PercentAtMax 插值 + Verses + floor
//                                  GetTotalDamage（asm:312607，见函数体注释）
//    · 建筑 !CanC4 保底 1          ObjectClass_ReceiveDamage loc_5F5416
//    · 击杀封顶 predmgHealth       ObjectClass_ReceiveDamage loc_5F54C2
//
//  顺序与原版一致：先除（护甲）→ 再插值（距离）→ 再乘（Verses）→ 再乘
//  （匍匐）→ 保底 → 封顶。每一步乘完立即 floor，绝不留到后面四舍五入
//  （dmg=7、Verses=0.5 → 3，不是 3.5 再进位成 4）。
// ============================================================================
namespace DamageFormula {

struct Params
{
    // 护甲除法之前的原始伤害（可为负，负数视为治疗，直接返回 0 变化）。
    int32  Damage;

    // Owner->Get_Type_Armor_Mult(type) * ArmorMultiplier。<= 0 视为 1。
    // IgnoreDefenses 为真时整段跳过。
    double ArmorDivisor;
    bool   IgnoreDefenses;

    // 弹头参数。HasWarhead == false 时不乘 Verses / 不做距离插值。
    bool   HasWarhead;
    double Verses;          // Verses[armorType]，默认 1.0
    double PercentAtMax;    // 默认 1.0
    double CellSpread;      // 单位：格；<= 0 表示无溅射

    // 目标到爆心的距离（leptons）。0 = 正中心 → 满伤。
    int32  Distance;

    // 匍匐减伤倍率。1.0（或 <=0）= 不减伤；仅匍匐步兵传入弹头的 ProneDamage。
    double ProneMultiplier;

    // 目标是不装 C4 的建筑 → 伤害保底 1 点（asm loc_5F5416..loc_5F5454）。
    bool   IsBuildingNoC4;

    // 扣血前的血量，用于击杀封顶。
    int32  HealthBefore;
};

struct Result
{
    int32 FinalDamage;   // 实际扣掉的血量（已封顶、已保底）
    int32 HealthAfter;   // 扣血后的血量（不会小于 0）
};

// 只做数学，不触发死亡 / 经验 / 音效 —— 那些留在 TechnoClass 层。
Result Resolve(const Params& p);

// ----------------------------------------------------------------------------
// ClassifyState —— 血量百分比 → eDamageState（1 绿 / 2 黄 / 3 红 / 4 死）。
//
//   asm 依据：ObjectClass_ReceiveDamage loc_5F5498..loc_5F5505
//     · 黄线：predmgHealth >= Strength/2 且 扣血后 < Strength/2 → dsNowYellow
//       （Strength/2 是硬编码的 50%）
//     · 红线：predmgHealth > Strength*ConditionRed 且 扣血后 < → dsNowRed
//       （ConditionRed 默认 0.25）
//     · Health <= 0 → 4
//   yellow / red 传入非正数时回落到 0.5 / 0.25（无零售 rules.ini 时也能工作）。
// ----------------------------------------------------------------------------
int32 ClassifyState(int32 health, int32 fullHealth, double yellow, double red);

} // namespace DamageFormula
