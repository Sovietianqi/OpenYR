// ============================================================================
// SUPER14 受控 smoke 场景（D 包超武语义深化验证）
//
// 单独成 TU：CMake GLOB 会把它编进 gamerecon，而 tools 下的最小 TU 集合不含
// 本文件，避免静态注册器引用未链接的 OpenYRSmoke::Register。
//
// 三条断言（全部收在 OPENYR_SUPER14_SMOKE 门控内，默认路径零副作用、零输出）：
//   1) 铁幕：罩住后连打 8 发掉血 0；逐帧到期后打 1 发正常掉血。
//   2) 闪电：LightningCellSpread 覆盖格内单位掉血，范围外对照单位不掉血。
//
// 调度链由主工程每帧的 TechnoClass::Update -> OpenYRSmoke::RunAll() 驱动，
// 本文件不改任何调度点；场景自带 env 开关 + s_done 一次性门控。
// ============================================================================
#include "SuperClass.h"
#include "LightningStormClass.h"
#include "SuperWeaponTypeClass.h"
#include "../Special/SpecialEffects.h"
#include "../Abstract/TechnoClass.h"
#include "../Combat/WarheadTypeClass.h"
#include "../Map/CellClass.h"
#include "../Map/MapClass.h"
#include <Core/SmokeRegistry.h>

#include <cstdio>
#include <cstdlib>
#include <new>

namespace {

// noinit 构造：不进全局数组、不做对象树初始化，只写伤害链真正读取的字段。
// 与 tools/test_superweapon.cpp 的 TestTechno 同构。
struct Super14Techno : TechnoClass {
    Super14Techno() : TechnoClass(noinit) {}
};

Super14Techno* MakeTechno()
{
    void* buf = std::calloc(1, sizeof(Super14Techno));
    if (buf == nullptr)
        return nullptr;
    Super14Techno* t = new (buf) Super14Techno();
    t->Health = 1000;
    t->MaxHealth = 1000;
    t->Alive = 1;
    t->field_6C = 1;   // Damage_At_Cell 的扫描标志门
    t->field_74 = 1;   // 战术层注册标记门
    return t;
}

}  // namespace

static void Super14_Smoke()
{
    if (std::getenv("OPENYR_SUPER14_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    // ---- 1) 铁幕免伤 / 到期掉血 -------------------------------------------
    {
        Super14Techno* t = MakeTechno();
        if (t != nullptr) {
            const int32 hp0 = t->Health;

            // 罩住 4 帧，连打 8 发（TakeDamage 走统一伤害链）。
            Apply_Iron_Curtain(t, 4);
            for (int32 i = 0; i < 8; ++i)
                t->TakeDamage(50, nullptr, nullptr);
            const int32 hpShielded = t->Health;

            // 真实逐帧递减入口：Update_AI 每帧把 IronCurtainTimer -1。
            for (int32 f = 0; f < 4; ++f)
                t->Update_AI();
            const int32 timerAfter = t->IronCurtainTimer;

            t->TakeDamage(50, nullptr, nullptr);
            const int32 hpAfter = t->Health;

            const bool ok = (hpShielded == hp0) && (timerAfter == 0) &&
                            (hpAfter == hp0 - 50);
            std::fprintf(stderr,
                "[SUPER14] iron hp0=%d shielded=%d timerAfter=%d hpAfter=%d ok=%d\n",
                hp0, hpShielded, timerAfter, hpAfter, ok ? 1 : 0);
            std::free(t);
        }
    }

    // ---- 2) 闪电逐格落雷 ---------------------------------------------------
    {
        MapClass* pMap = MapClass::Instance;
        if (pMap == nullptr) {
            std::fprintf(stderr, "[SUPER14] lightning no-map ok=0\n");
        } else {
            // CellSpread=0 的弹头只打所在格，便于逐格断言；Verses 默认 1.0。
            WarheadTypeClass wh("SUPER14-WH");
            wh.CellSpread = 0.0f;

            // 中心 + 两个 spread 内邻格 + 一个范围外对照。
            const int32 kProbes = 4;
            const int16 px[kProbes] = { 8, 9, 8, 20 };
            const int16 py[kProbes] = { 8, 8, 9, 20 };
            Super14Techno* objs[kProbes] = { nullptr, nullptr, nullptr, nullptr };
            int32 hp0[kProbes] = { 0, 0, 0, 0 };
            int32 hp1[kProbes] = { 0, 0, 0, 0 };

            for (int32 i = 0; i < kProbes; ++i) {
                const CellStruct cell(px[i], py[i]);
                if (pMap->GetCellAt(cell) == nullptr)
                    continue;
                Super14Techno* t = MakeTechno();
                if (t == nullptr)
                    continue;
                CoordStruct pos = CellClass::Cell2Coord(cell);
                pos.Z = pMap->GetCellFloorHeight(pos);
                t->Location = pos;
                objs[i] = t;
                hp0[i] = t->Health;
                pMap->GetCellAt(cell)->Add_Occupier(t);
            }

            // 逐格落雷：半径 1 覆盖中心与四邻格；每格 100 伤害。
            const int32 struck = LightningStormClass::StrikeArea(
                CellStruct(8, 8), 1, 100, &wh);

            for (int32 i = 0; i < kProbes; ++i) {
                if (objs[i] != nullptr)
                    hp1[i] = objs[i]->Health;
            }

            const bool ok = (struck > 0) &&
                (hp1[0] < hp0[0]) && (hp1[1] < hp0[1]) && (hp1[2] < hp0[2]) &&
                (hp1[3] == hp0[3]);
            std::fprintf(stderr,
                "[SUPER14] lightning struck=%d in0=%d->%d in1=%d->%d in2=%d->%d"
                " out=%d->%d ok=%d\n",
                struck, hp0[0], hp1[0], hp0[1], hp1[1], hp0[2], hp1[2],
                hp0[3], hp1[3], ok ? 1 : 0);

            // 摘链并释放，避免测试对象留在格子里影响后续帧的渲染/索敌。
            for (int32 i = 0; i < kProbes; ++i) {
                if (objs[i] == nullptr)
                    continue;
                const CellStruct cell(px[i], py[i]);
                if (CellClass* pCell = pMap->GetCellAt(cell))
                    pCell->Remove_Occupier(objs[i]);
                std::free(objs[i]);
            }
        }
    }
}
OPENYR_SMOKE_REGISTER(Super14_Smoke)
