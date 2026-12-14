// ============================================================================
// NUKE15 受控 smoke 场景（wp15：核弹 / 基因变异超武伤害链接回验证）
//
// 验证链：真实 SuperClass + 真实 SuperWeaponTypeClass
//   LaunchNuke -> UpdateNukeFiring -> DetonateNuke -> DamageArea::ApplyCellDamage
//   LaunchGeneticMutator -> UpdateGeneticMutatorFiring -> ActivateGeneticMutator
//     -> DamageArea::ApplyCellDamage
//
// 断言：激活帧范围内单位掉血 > 0，范围外对照单位血量不变。
// 默认路径零副作用、零输出：env 开关 + 一次性 s_done 门控；
// 调度由主工程每帧的 TechnoClass::Update -> OpenYRSmoke::RunAll() 驱动，
// 本文件不改任何调度点。
// ============================================================================
#include "SuperClass.h"
#include "SuperWeaponTypeClass.h"
#include "../Abstract/InfantryClass.h"
#include "../Abstract/TechnoClass.h"
#include "../Combat/WarheadTypeClass.h"
#include "../Map/CellClass.h"
#include "../Map/MapClass.h"
#include "../Rules/RulesClass.h"
#include <Core/SmokeRegistry.h>

#include <cstdio>
#include <cstdlib>
#include <new>

namespace {

// noinit 构造：不进全局数组、不做对象树初始化，只写伤害链真正读取的字段。
// 与 SW/Super14Smoke.cpp 的同名脚手架同构。
struct Nuke15Techno : TechnoClass {
    Nuke15Techno() : TechnoClass(noinit) {}
};

Nuke15Techno* MakeTechno(MapClass* pMap, int16 cx, int16 cy)
{
    if (pMap == nullptr)
        return nullptr;

    const CellStruct cell(cx, cy);
    if (pMap->GetCellAt(cell) == nullptr)
        return nullptr;

    void* buf = std::calloc(1, sizeof(Nuke15Techno));
    if (buf == nullptr)
        return nullptr;
    Nuke15Techno* t = new (buf) Nuke15Techno();
    t->Health = 1000;
    t->MaxHealth = 1000;
    t->Alive = 1;
    t->field_6C = 1;   // Damage_At_Cell 的扫描标志门
    t->field_74 = 1;   // 战术层注册标记门

    CoordStruct pos = CellClass::Cell2Coord(cell);
    pos.Z = pMap->GetCellFloorHeight(pos);
    t->Location = pos;
    pMap->GetCellAt(cell)->Add_Occupier(t);
    return t;
}

void ReleaseTechno(MapClass* pMap, int16 cx, int16 cy, Nuke15Techno* t)
{
    if (t == nullptr)
        return;
    if (pMap != nullptr) {
        if (CellClass* pCell = pMap->GetCellAt(CellStruct(cx, cy)))
            pCell->Remove_Occupier(t);
    }
    std::free(t);
}

}  // namespace

static void Nuke15_Smoke()
{
    if (std::getenv("OPENYR_NUKE15_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    MapClass* pMap = MapClass::Instance;
    if (pMap == nullptr) {
        std::fprintf(stderr, "[NUKE15] skip: no map\n");
        return;
    }

    const int16 cx = 8, cy = 8;
    const int16 ix = 9, iy = 8;    // 半径内（1 格）
    const int16 ox = 20, oy = 20;  // 半径外对照

    // InfantryClass::Array 在无场景初始化时可以为空；激活函数已加 null 门，
    // 这里补一张空表以防遍历分支在 smoke 下被完全跳过。
    bool madeInfantryArray = false;
    if (InfantryClass::Array == nullptr) {
        InfantryClass::Array = new DynamicVectorClass<InfantryClass*>();
        madeInfantryArray = true;
    }

    // ---- 1) 核弹 ----------------------------------------------------------
    {
        SuperWeaponTypeClass type("NUKE15N");
        type.Type = SuperWeaponType::MultiMissile;
        type.NukeDamage = 100;
        type.NukeRadius = 2;
        type.SWAnim = nullptr;
        type.CameraAnim = nullptr;

        WarheadTypeClass wh("Nuke");
        wh.CellSpread = 2.0f;
        bool whAdded = false;
        if (WarheadTypeClass::Array != nullptr &&
            WarheadTypeClass::Find("Nuke") == nullptr) {
            WarheadTypeClass::Array->Add(&wh);
            whAdded = true;
        }
        WarheadTypeClass* savedRulesWH = nullptr;
        if (RulesClass::Instance != nullptr) {
            savedRulesWH = RulesClass::Instance->NukeWarhead;
            RulesClass::Instance->NukeWarhead = &wh;
        }

        Nuke15Techno* inU = MakeTechno(pMap, ix, iy);
        Nuke15Techno* outU = MakeTechno(pMap, ox, oy);
        const int32 in0 = (inU != nullptr) ? inU->Health : 0;
        const int32 out0 = (outU != nullptr) ? outU->Health : 0;

        SuperClass sw(&type, nullptr);
        sw.TargetCoord = CellClass::Cell2Coord(CellStruct(cx, cy));
        sw.TargetCoord.Z = pMap->GetCellFloorHeight(sw.TargetCoord);

        sw.LaunchNuke();
        for (int32 f = 0; f < 60; ++f)
            sw.UpdateNukeFiring();

        const int32 in1 = (inU != nullptr) ? inU->Health : 0;
        const int32 out1 = (outU != nullptr) ? outU->Health : 0;
        const bool ok = (inU != nullptr && outU != nullptr) &&
                        (in1 < in0) && (out1 == out0);
        std::fprintf(stderr,
            "[NUKE15] nuke in=%d->%d out=%d->%d ok=%d\n",
            in0, in1, out0, out1, ok ? 1 : 0);

        ReleaseTechno(pMap, ix, iy, inU);
        ReleaseTechno(pMap, ox, oy, outU);
        if (RulesClass::Instance != nullptr)
            RulesClass::Instance->NukeWarhead = savedRulesWH;
        if (whAdded && WarheadTypeClass::Array != nullptr) {
            for (int32 i = 0; i < WarheadTypeClass::Array->Count; ++i) {
                if ((*WarheadTypeClass::Array)[i] == &wh) {
                    WarheadTypeClass::Array->Remove(i);
                    break;
                }
            }
        }
    }

    // ---- 2) 基因变异 ------------------------------------------------------
    {
        WarheadTypeClass wh("NUKE15MUT");
        wh.CellSpread = 2.0f;

        SuperWeaponTypeClass type("NUKE15G");
        type.Type = SuperWeaponType::GeneticConverter;
        type.GenetixMutatorDamage = 100;
        type.GeneticMutatorRadius = 2;
        type.GeneticMutatorWarhead = &wh;
        type.SWAnim = nullptr;
        type.GeneticMutatorExplosion = nullptr;

        Nuke15Techno* inU = MakeTechno(pMap, ix, iy);
        Nuke15Techno* outU = MakeTechno(pMap, ox, oy);
        const int32 in0 = (inU != nullptr) ? inU->Health : 0;
        const int32 out0 = (outU != nullptr) ? outU->Health : 0;

        SuperClass sw(&type, nullptr);
        sw.TargetCoord = CellClass::Cell2Coord(CellStruct(cx, cy));
        sw.TargetCoord.Z = pMap->GetCellFloorHeight(sw.TargetCoord);

        sw.LaunchGeneticMutator();
        for (int32 f = 0; f < 30; ++f)
            sw.UpdateGeneticMutatorFiring();

        const int32 in1 = (inU != nullptr) ? inU->Health : 0;
        const int32 out1 = (outU != nullptr) ? outU->Health : 0;
        const bool ok = (inU != nullptr && outU != nullptr) &&
                        (in1 < in0) && (out1 == out0);
        std::fprintf(stderr,
            "[NUKE15] genetic in=%d->%d out=%d->%d ok=%d\n",
            in0, in1, out0, out1, ok ? 1 : 0);

        ReleaseTechno(pMap, ix, iy, inU);
        ReleaseTechno(pMap, ox, oy, outU);
    }

    if (madeInfantryArray) {
        delete InfantryClass::Array;
        InfantryClass::Array = nullptr;
    }
}
OPENYR_SMOKE_REGISTER(Nuke15_Smoke)
