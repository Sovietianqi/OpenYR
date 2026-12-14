#pragma once

#include "../Core/Definitions.h"
#include "../Core/Macros.h"
#include "../Core/Memory.h"
#include "../Math/CoordStruct.h"

class WarheadTypeClass;

// ------------------------------------------------------------------------
// 根据游戏行为，可知闪电风暴的运行面是：延迟期查询、落雷与
// 屏幕播报三件事。
// ------------------------------------------------------------------------
class LightningStormClass {
public:
    static bool HasDeferment();
    static void Strike(const CoordStruct& pos);
    static void PrintMessage(int32 houseIndex);

    // 逐格落雷：以 center 为圆心，在 cellSpread 半径内逐格调用 DamageArea，
    // 让 LightningCellSpread 覆盖范围内的单位都吃到落雷伤害。
    // 原版每次落雷的伤害由雷电动画弹头承担，这里把"每格一发"显式展开，
    // 使超武的 LightningCellSpread 真正决定受击面而非只决定落点抖动。
    // 返回实际结算的格数（静态函数，不改 vtable / 成员布局）。
    static int32 StrikeArea(const CellStruct& center, int32 cellSpread,
                            int32 damage, WarheadTypeClass* pWarhead);
};
