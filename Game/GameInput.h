#pragma once

// ============================================================================
// GameInput —— 宿主输入泵（SDL 事件 → 引擎鼠标/键盘语义）
//
// 原版的事件链是：
//     WndProc(MainWindow) → MouseClass / DisplayClass 的 Mouse_* 系列
// 本工程的窗口后端在 Rendering/ScreenOutput.cpp（SDL2），事件在那里轮询；
// 本模块是"事件 → 引擎"的翻译层，独立于后端，便于无头测试直接调用。
//
// 设计要点：
//   * 侧边栏优先。侧边栏是 MouseClass 链上的第一环（原版 gadget 链同理），
//     落在侧边栏矩形内的左键不再进入战场拖拽/选择状态机。
//   * 战场坐标一律是**视口像素**（0..W-1, 0..H-1），与
//     TacticalClass::ScreenToCell / HitTest 用的是同一空间。
//   * 所有入口在 Instance 未建立时安全返回（启动早期就可能收到事件）。
// ============================================================================

#include "Core/Definitions.h"

class Point2D;

namespace GameInput
{
    // ---- 鼠标 ----
    void MouseMove(int32 x, int32 y);
    void LeftButtonDown(int32 x, int32 y);
    void LeftButtonUp(int32 x, int32 y);
    void RightButtonDown(int32 x, int32 y);
    void RightButtonUp(int32 x, int32 y);

    // ---- 键盘 ----
    // key 用 SDL_Keycode（小写字母即 'a'..'z'，功能键用 SDLK_* 数值）。
    // KeyDown 等价于 KeyDownEx(key, false, false)，保留给无头测试直接调用。
    void KeyDown(int32 key);
    // 带修饰键的入口：Ctrl 用于编队（Ctrl+数字 = 设定编组，数字 = 召回），
    //   Shift 预留（原版是"追加选择"）。
    void KeyDownEx(int32 key, bool ctrl, bool shift);
    void KeyUp(int32 key);

    // 每帧一次：处理按键的"持续按住"语义（滚动、编队热点）。
    void PerFrame();

    // 供测试/诊断：注入一次完整的"点击"（按下+抬起）。
    void ClickAt(int32 x, int32 y, bool rightButton);

    // 无头自证剧本（OPENYR_AUTOPLAY=1），每帧调一次。
    void AutoplayTick();
}
