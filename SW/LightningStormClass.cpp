#include "LightningStormClass.h"
#include "SuperClass.h"
#include "../Map/CellClass.h"

// ------------------------------------------------------------------------
// 根据游戏行为，可知延迟期查询看风暴是否仍在倒计时；落雷把世界
// 坐标折算成格位后交给超武面处理；播报按参战方挑选文案。
// ------------------------------------------------------------------------
bool LightningStormClass::HasDeferment()
{
    return SuperClass::LightningStorm_Active;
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
