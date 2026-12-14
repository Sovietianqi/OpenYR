#pragma once

#include "Rendering/Surface.h"

// ============================================================================
// OPENYR_RENDER9_SMOKE=1 门控的「显示 / 调色板 / 字体 / 显示模式」查询接线夹具。
//
// 与 OPENYR_RENDER_SMOKE 是两条独立的链：后者接的是调色板填充 / 颜色量化 /
// 光标帧等入口，本文件只接本轮点名的显示族函数。两条链互不复用开关、互不
// 共享探针前缀。
//
// 只在 ScreenOutput::Present 的真实呈现入口里调用一次。默认路径仅一次
// getenv 判空，不构造对象、不写像素、不输出探针、不改任何全局状态，
// 因此 [PRESENT] 指纹逐位不变。
// ============================================================================
namespace Render9Smoke
{
void Maybe_Run(Surface* pPresentSurface);
}
