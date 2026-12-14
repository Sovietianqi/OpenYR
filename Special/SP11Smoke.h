#pragma once

// ============================================================================
// OPENYR_SP11_SMOKE=1 的受控接线夹具（第十一轮 Special/ 孤儿函数回收）。
//
// 由 Special/SpecialEffects.cpp 的 SpecialEffects_PerFrameTick() 驱动，
// 后者挂在 LogicClass 帧泵上，是本树每帧必然到达的 Special/ 入口。
//
// 默认路径：Enabled() 恒 false，不构造对象、不写像素、不输出探针。
// 开关打开时所有绘制只写私有离屏 DSurface，世界坐标放在地图外，
// 呈现帧 [PRESENT] crc 与基线逐位相同。
// ============================================================================
namespace SP11Smoke
{
// 每进程只执行一次：把此前"函数体存在、cpp 内零调用"的 setter / getter /
// 管理器入口接回真实对象与管理器，并让查询函数被探针实际消费。
void RunOnce();

// 逐帧观察：验证 CreateEMPulse 产生的实例确实被 EMPulseManagerClass
// 的帧泵推进，观察结束后回收实例，不把测试对象留在全局表里。
void Observe();
}
