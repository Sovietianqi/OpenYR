#include "LightningStormClass.h"
#include "SuperClass.h"
#include "../Combat/DamageArea.h"
#include "../Combat/WarheadTypeClass.h"
#include "../Map/CellClass.h"
#include "../Map/MapClass.h"

#include <cstdio>
#include <cstdlib>

// ------------------------------------------------------------------------
// LightningStormClass::StrikeArea —— 按 LightningCellSpread 逐格落雷。
//
//   super 武器每发落雷原版只在随机一格生成带电柱动画、由该动画的弹头结算
//   伤害；LightningCellSpread 决定落点抖动半径。本树此前 DoLightningStrike
//   也只在单格调一次 DamageArea，于是覆盖范围内其余单位完全吃不到伤害。
//   这里按半径逐格展开，每格都走同一个 DamageArea::ApplyCellDamage 真实入口
//   （弹头 CellSpread / Verses / 铁幕免伤全部沿用统一伤害链），并裁剪到地图
//   边界。cellSpread<=0 / damage<=0 / 无弹头时零副作用返回 0。
// ------------------------------------------------------------------------
int32 LightningStormClass::StrikeArea(const CellStruct& center, int32 cellSpread,
                                      int32 damage, WarheadTypeClass* pWarhead)
{
    if (cellSpread <= 0 || damage <= 0 || pWarhead == nullptr)
        return 0;

    MapClass* pMap = MapClass::Instance;
    if (pMap == nullptr)
        return 0;

    int32 struck = 0;
    const int32 radiusSq = cellSpread * cellSpread;

    for (int32 dy = -cellSpread; dy <= cellSpread; ++dy)
    {
        for (int32 dx = -cellSpread; dx <= cellSpread; ++dx)
        {
            if (dx * dx + dy * dy > radiusSq)
                continue;

            CellStruct cell(static_cast<int16>(center.X + dx),
                            static_cast<int16>(center.Y + dy));
            if (cell.X < 0 || cell.Y < 0 ||
                cell.X >= pMap->MapWidth || cell.Y >= pMap->MapHeight)
                continue;

            CoordStruct pos = CellClass::Cell2Coord(cell);
            pos.Z = pMap->GetCellFloorHeight(pos);
            DamageArea::ApplyCellDamage(pos, damage, nullptr, pWarhead,
                                        true, nullptr);
            ++struck;
        }
    }
    return struck;
}

// ------------------------------------------------------------------------
// asm 686402..686422 LightningStorm_HasDeferment：
//   al = LightningStorm_Active; if (al) -> true
//   eax = LightningStorm_LightningDeferment; if (eax > 0) -> true
//   否则 false。
// 原实现只读 Active，漏掉倒计时分支；这里按 asm 补齐。该函数在 asm
// 1470254 被 SuperClass::Discharged 调用（CODE XREF: +187h），本轮通过
// Discharged 的 smoke 分支把它接回真实链路。
// ------------------------------------------------------------------------
bool LightningStormClass::HasDeferment()
{
    const bool active = SuperClass::LightningStorm_Active;
    const bool deferred = SuperClass::LightningStorm_LightningDeferment > 0;
    const bool result = active || deferred;

    if (std::getenv("OPENYR_SW_SMOKE") != nullptr) {
        std::fprintf(stderr,
                     "[SW-SMOKE] fn=HasDeferment defer=%d active=%d deferCount=%d\n",
                     result ? 1 : 0, active ? 1 : 0,
                     static_cast<int32>(SuperClass::LightningStorm_LightningDeferment));
    }
    return result;
}

// 世界坐标 → 格，再交给统一的落雷入口。SuperClass::LightningStorm_Strike
// 会从 Rules->WeatherConBolts 随机取雷电动画在该格生成，并以
// LightningDamage / LightningWarhead 结算伤害（真实现，见 SW/SuperClass.cpp）。
void LightningStormClass::Strike(const CoordStruct& pos)
{
    const CellStruct cell = CellClass::Coord2Cell(pos);
    SuperClass::LightningStorm_Strike(cell);
}

// 播报需要 MessageListClass / HouseClass 的文案表，本轮未接线（见报告"未做"）。
void LightningStormClass::PrintMessage(int32 houseIndex)
{
    (void)houseIndex;
}
