#pragma once

// ============================================================================
// OPENYR_ALPHA9_SMOKE=1 的受控接线夹具。
//
// 由 Special/SpecialEffects.cpp 的 SpecialEffects_PerFrameTick() 驱动，后者
// 挂在 LogicClass_Update 第 8 段 DiskLaserManagerClass::UpdateAllLasers() 的
// 末尾——这是本树每帧必然到达的 Special/ 入口。
//
// 默认路径：Enabled() 恒 false，不构造对象、不写像素、不输出探针。
// ============================================================================
namespace Alpha9Smoke
{
// 每进程只执行一次：构造 AlphaShape / DiskLaser，接回状态设置、逐帧更新、
// 渲染链，并让查询函数被探针消费。
void RunOnce();

// 逐帧观察：验证 CreateDiskLaser 产生的实例确实被管理器的帧泵推进，
// 并在观察结束后回收实例，不把测试对象留在全局表里。
void Observe();
}
