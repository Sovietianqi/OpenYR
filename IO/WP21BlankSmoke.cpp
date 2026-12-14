// ============================================================================
// WP21/blank 门控 smoke：IO 层 RAMFileClass::SetFileName 转发语义验证。
// 默认路径零副作用、零输出；仅当 OPENYR_WP21_BLANK_SMOKE=1 时跑一次。
// asm 0x65C580 转发到 RawFileClass_SetFileName (0x65CAB0)：
//   null -> false，空串 -> false，非空串 -> true。
// ============================================================================
#include "FileSystem.h"
#include <Core/SmokeRegistry.h>

#include <cstdio>
#include <cstdlib>

static void WP21_BLANK_Smoke()
{
    if (std::getenv("OPENYR_WP21_BLANK_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    RAMFileClass ram(16);
    const bool nullRejected  = !ram.SetFileName(nullptr);
    const bool emptyRejected = !ram.SetFileName("");
    const bool nameAccepted  = ram.SetFileName("wp21_blank.ram");

    std::fprintf(stderr,
                 "[WP21_BLANK][IO] SetFileName null=%d empty=%d named=%d\n",
                 nullRejected ? 1 : 0, emptyRejected ? 1 : 0, nameAccepted ? 1 : 0);
}
OPENYR_SMOKE_REGISTER(WP21_BLANK_Smoke)
