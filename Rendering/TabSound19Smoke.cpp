// ============================================================================
// wp19/tabsound —— 侧边栏标签切换音效对齐 GUITabSound 的受控 smoke 场景
//
// 原版 asm SidebarClass::MouseMove 在四个标签按钮（80CB-80CF）上播的是
// RulesClass::GUITabSound；本树此前标签切换走的是 GUIMainButtonSound，而
// GUITabSound 全工程只有解析、从未播放。本场景走真实链路取证这一修复：
//
//   SidebarClass::Handle_Mouse_Click（左键命中标签按钮且非当前页）
//       -> Select_Tab
//       -> VocClass::PlayIndexAtPos(RulesClass::Instance->GUITabSound, nullptr, 0)
//       -> VocClass::Sound_Effect(index, nullptr, nullptr)
//
// 取证用请求侧探针（与音频后端无关、无音频后端也不崩）：
//   ResetSoundEffectRequests / GetSoundEffectRequestCount /
//   GetLastSoundEffectIndex / GetLastSoundEffectHasPos。
// 把 GUITabSound 与 GUIMainButtonSound 设成两个可区分的注册索引，触发一次
// 真实标签切换，断言最后一次音效请求的索引等于 GUITabSound 且不等于
// GUIMainButtonSound，并且坐标为 nullptr。
//
// 门控 OPENYR_TABSOUND19_SMOKE=1 + 一次性 s_done；默认路径零副作用、零输出。
// 调度链由主工程每帧 OpenYRSmoke::RunAll() 驱动，本文件不改调度点。
// ============================================================================

#include <Core/SmokeRegistry.h>
#include <Core/Definitions.h>
#include <Rendering/SidebarClass.h>
#include <Rules/RulesClass.h>
#include <Audio/VocClass.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>

namespace {

bool TabSound19Active()
{
    static const bool s_Active = []() -> bool {
        const char* p = std::getenv("OPENYR_TABSOUND19_SMOKE");
        return p != nullptr && p[0] == '1';
    }();
    return s_Active;
}

void TabSound19Probe(const char* pFormat, ...)
{
    if (!TabSound19Active())
        return;
    std::fputs("[TABSOUND19] ", stderr);
    va_list args;
    va_start(args, pFormat);
    std::vfprintf(stderr, pFormat, args);
    va_end(args);
    std::fputc('\n', stderr);
}

int32 g_pass = 0;
int32 g_fail = 0;

void Check(bool ok, const char* label)
{
    if (ok) {
        ++g_pass;
        TabSound19Probe("PASS %s", label);
    } else {
        ++g_fail;
        TabSound19Probe("FAIL %s", label);
    }
}

} // namespace

static void TabSound19_Smoke()
{
    if (!TabSound19Active())
        return;
    static bool s_done = false;
    if (s_done)
        return;
    s_done = true;

    TabSound19Probe("begin");

    // ---- 真实规则实例：设两个可区分的音效索引，全局单例保存/恢复 ----
    RulesClass* const oldRules = RulesClass::Instance;
    RulesClass rules;
    RulesClass::Instance = &rules;

    const int32 tabIdx  = VocClass::RegisterSoundName("TAB19_GUITAB");
    const int32 mainIdx = VocClass::RegisterSoundName("TAB19_MAINBTN");
    rules.GUITabSound        = tabIdx;
    rules.GUIMainButtonSound = mainIdx;
    TabSound19Probe("tabIdx=%d mainIdx=%d", tabIdx, mainIdx);
    Check(tabIdx >= 0 && mainIdx >= 0 && tabIdx != mainIdx,
          "distinct GUITabSound / GUIMainButtonSound indices registered");

    // ---- 真实侧边栏实例：左键点一个非当前页的标签按钮 ----
    SidebarClass* const oldSidebar = SidebarClass::Instance;
    SidebarClass sidebar;
    sidebar.IsSidebarActive = true;
    sidebar.ActiveTabIndex  = 0;

    // 复用 Handle_Mouse_Click 的默认面板（640x400）逻辑找一个标签命中点，
    // 不硬编码布局常量：枚举屏幕点直到 Hit_Test 命中非当前页标签。
    Point2D tabPt(-1, -1);
    int32 targetSlot = -1;
    for (int32 y = 0; y < 400 && targetSlot < 0; ++y)
    {
        for (int32 x = 0; x < 640; ++x)
        {
            int32 slot = -1;
            if (sidebar.Hit_Test(Point2D(x, y), &slot) == 2 && slot != 0)
            {
                tabPt = Point2D(x, y);
                targetSlot = slot;
                break;
            }
        }
    }
    TabSound19Probe("tabPoint=(%d,%d) slot=%d active=%d",
                    tabPt.X, tabPt.Y, targetSlot, sidebar.ActiveTabIndex);
    Check(targetSlot > 0, "found a non-active tab button hit point");

    if (targetSlot > 0)
    {
        VocClass::ResetSoundEffectRequests();
        const int32 q0 = VocClass::GetSoundEffectRequestCount();

        sidebar.Handle_Mouse_Click(tabPt, false);

        const int32 q1    = VocClass::GetSoundEffectRequestCount();
        const int32 last  = VocClass::GetLastSoundEffectIndex();
        const bool  hasPos = VocClass::GetLastSoundEffectHasPos();
        TabSound19Probe("requests=%d->%d lastIdx=%d tabIdx=%d mainIdx=%d "
                        "hasPos=%d active=%d",
                        q0, q1, last, tabIdx, mainIdx, hasPos ? 1 : 0,
                        sidebar.ActiveTabIndex);

        Check(q1 > q0,                  "tab click requested a sound");
        Check(last == tabIdx,           "played GUITabSound");
        Check(last != mainIdx,          "did not play GUIMainButtonSound");
        Check(!hasPos,                  "played with nullptr position");
        Check(sidebar.ActiveTabIndex == targetSlot, "tab actually switched");
    }
    else
    {
        TabSound19Probe("no tab hit point; sound checks cannot run");
        Check(false, "tab click requested a sound");
        Check(false, "played GUITabSound");
        Check(false, "did not play GUIMainButtonSound");
        Check(false, "played with nullptr position");
        Check(false, "tab actually switched");
    }

    // ---- 恢复全局状态（栈对象出作用域前恢复，析构不会误清单例） ----
    SidebarClass::Instance = oldSidebar;
    RulesClass::Instance   = oldRules;

    TabSound19Probe("done pass=%d fail=%d", g_pass, g_fail);
}

OPENYR_SMOKE_REGISTER(TabSound19_Smoke)
