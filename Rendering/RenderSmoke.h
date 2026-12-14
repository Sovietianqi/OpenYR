#pragma once

#include "Rendering/Surface.h"

// ============================================================================
// OPENYR_RENDER_SMOKE=1 的渲染链接线夹具。
//
// 只在 ScreenOutput::Present 的真实呈现入口里调用一次。默认路径仅多一次
// getenv 判空，不构造对象、不写像素、不输出探针，因此 [PRESENT] crc 逐位不变。
// ============================================================================
namespace RenderSmoke
{
void Maybe_Run(Surface* pPresentSurface);
}
