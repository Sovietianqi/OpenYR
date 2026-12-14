// ============================================================================
// Render15Smoke.cpp —— C 包语义深化：雷达事件"入队 + 到期移除"受控验证
//
//  C5 指标：建造完成/受袭时 RadarEventClass 入队并到期移除。入队链
//  （HouseClass 受袭 type 3/4/16、BulletClass 核弹 type 13）与
//  RadarEventClass::Add 去重已属真实实现；本轮补齐"到期移除"——
//  RadarEventClass::UpdateAll 在 sub_65FE00 返回 false（寿命到期）时
//  即时把事件从 vec_RadarEvents 摘除并释放，避免死亡事件永久滞留、
//  被 RadarClass 绘制链逐帧重画。
//
//  仅在 OPENYR_RENDER15_SMOKE=1 时执行；默认路径零输出、零副作用。
//  经 OPENYR_SMOKE_REGISTER 挂到既有每帧调度点，不改调度点本身。
//  场景借用真实雷达事件向量，退出前 ClearVector 还原，不触碰呈现面。
// ============================================================================

#include "Rendering/RadarEventClass.h"
#include "Core/SmokeRegistry.h"

#include <cstdio>
#include <cstdlib>

namespace {

void Render15_Smoke()
{
    if (std::getenv("OPENYR_RENDER15_SMOKE") == nullptr)
        return;
    static bool s_done = false;
    if (s_done)
        return;
    s_done = true;

    // 保存现场；清空可能残留的事件，保证计数断言从零基线开始。
    DynamicVectorClass<RadarEventClass*>* oldArray = RadarEventClass::Array;
    RadarEventClass::ClearVector();

    // ---- 1) 入队：受袭(type 3) / 建造完成(type 4) / 盟军受袭(type 16) ----
    const bool enqueuedA = RadarEventClass::Add(3, 10, 10);
    const bool enqueuedB = RadarEventClass::Add(4, 30, 30);
    const bool enqueuedC = RadarEventClass::Add(16, 50, 50);
    const int32 afterAdd = (RadarEventClass::Array != nullptr)
                               ? RadarEventClass::Array->Count : 0;

    // ---- 2) 到期移除 ----
    // 直接把第 0、2 个事件置为"寿命已到"（field_3D=0），等价 sub_65FE00
    // 走到寿命检查分支后的状态；中间一个保持存活。这样即使没有 retail
    // rules（本工程 RulesClass::Instance 为 null，扩张期角度不推进），
    // 也能确定性地驱动到期路径，验证 UpdateAll 的摘除联动。
    RadarEventClass::Array->Items[0]->field_3D = 0;
    RadarEventClass::Array->Items[2]->field_3D = 0;
    RadarEventClass::UpdateAll();
    const int32 afterExpire = (RadarEventClass::Array != nullptr)
                                  ? RadarEventClass::Array->Count : 0;

    // ---- 3) 存活项再推进仍留在队列（移除不得误删存活事件/跳过相邻项）----
    RadarEventClass::UpdateAll();
    const int32 afterAlive = (RadarEventClass::Array != nullptr)
                                 ? RadarEventClass::Array->Count : 0;

    // ---- 还原现场 ----
    RadarEventClass::ClearVector();
    RadarEventClass::Array = oldArray;

    const int32 ok = (enqueuedA && enqueuedB && enqueuedC &&
                      afterAdd == 3 && afterExpire == 1 && afterAlive == 1) ? 1 : 0;
    std::fprintf(stderr,
                 "[RENDER15] radar enqueue=%d%d%d count=%d expire=%d alive=%d expire_removal_ok=%d\n",
                 enqueuedA ? 1 : 0, enqueuedB ? 1 : 0, enqueuedC ? 1 : 0,
                 afterAdd, afterExpire, afterAlive, ok);
}

OPENYR_SMOKE_REGISTER(Render15_Smoke)

} // namespace
