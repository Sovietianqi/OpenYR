// wp25/ui —— UI 族生命周期/字体/菜单项入口的受控场景。
//
// 验证四组由 asm 补齐的真实语义（全部由 [UI25] 探针输出，默认路径零输出、
// 零副作用；绘制不触碰 [PRESENT] 基线帧）：
//   1. BitText_LoadGameFNT 走真实 GAME.FNT 装载链并挂上全局 GameFont；
//   2. GraphicMenuItem::ReadFromINI 按 "Type" 分派并把 ID/Keys/SelectSound
//      落到具体项，On_Click 链不崩；
//   3. MouseClass::One_Time 调 Sidebar::One_Time 并 Finder("MOUSE.SHA")，
//      Init_Clear 调 Sidebar::Init_Clear 后清零 +555C/+5564 状态；
//   4. TabClass::Init_For_House 预载 Button%02d.SHP 并缓存宽/高布局，
//      TabClass::One_Time 走 Sidebar::One_Time 尾跳。
//
// 自带 env 开关与一次性门控；由主工程每帧的 OpenYRSmoke::RunAll 驱动。
#include "FileFormats/BitText.h"
#include "Graphics/GraphicMenuItem.h"
#include "Rendering/MouseClass.h"
#include "INI/INIClass.h"
#include "Core/SmokeRegistry.h"
#include "Game/Externs.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

bool UI25Active()
{
    static const bool s_Active = []() -> bool {
        const char* p = std::getenv("OPENYR_UI25_SMOKE");
        return p != nullptr && p[0] == '1';
    }();
    return s_Active;
}

void Probe(const char* fmt, ...)
{
    if (!UI25Active())
        return;
    std::fputs("[UI25] ", stderr);
    va_list args;
    va_start(args, fmt);
    std::vfprintf(stderr, fmt, args);
    va_end(args);
    std::fputc('\n', stderr);
}

void UI25_Smoke()
{
    if (!UI25Active())
        return;
    static bool s_done = false;
    if (s_done)
        return;
    s_done = true;

    // ---- 1) 字体装载：GAME.FNT -> 全局 GameFont --------------------------
    BitText_LoadGameFNT();
    BitTextClass* pFont = Get_GameFont();
    Probe("font installed=%d glyphDesc=%d",
          pFont != nullptr ? 1 : 0,
          (pFont != nullptr && pFont->Field_04 != nullptr) ? 1 : 0);

    // ---- 2) 菜单项 INI 分派：Shortcut + ID/Keys/SelectSound --------------
    static const char iniData[] =
        "[0]\n"
        "Type=Shortcut\n"
        "ID=7\n"
        "Keys=A,B,C\n"
        "SelectSound=OK.WAV\n";
    CCINIClass ini;
    ini.LoadFromBuffer(iniData, sizeof(iniData) - 1);
    GraphicMenuItem* pItem = GraphicMenuItem::ReadFromINI(&ini, "0", 0, 0);
    int32 itemType = -1;
    int32 shortcutID = -1;
    int32 keysOk = 0;
    int32 soundOk = 0;
    if (pItem != nullptr) {
        itemType = pItem->Type;
        soundOk = (pItem->pSelectVQ != nullptr &&
                   std::strcmp(pItem->pSelectVQ, "OK.WAV") == 0) ? 1 : 0;
        if (pItem->Type == GraphicMenuItem_Shortcut) {
            GraphicMenuShortcutItem* pShortcut =
                static_cast<GraphicMenuShortcutItem*>(pItem);
            shortcutID = pShortcut->ID;
            keysOk = (pShortcut->pKeys != nullptr &&
                      std::strcmp(pShortcut->pKeys, "A,B,C") == 0) ? 1 : 0;
        }
    }
    Probe("menu type=%d id=%d keys=%d sound=%d",
          itemType, shortcutID, keysOk, soundOk);
    delete pItem;

    // ---- 3) 鼠标生命周期：One_Time / Init_Clear --------------------------
    MouseClass* pMouse = MouseClass::Instance;
    if (pMouse != nullptr) {
        pMouse->One_Time();
        const int sha = Mouse_SHA_Loaded() ? 1 : 0;
        pMouse->Init_Clear();
        int32 byte555C = -1, dword5564 = -1;
        Mouse_InitClear_State(byte555C, dword5564);
        Probe("mouse sha=%d clear555C=%d clear5564=%d cursor=%d",
              sha, byte555C, dword5564,
              static_cast<int32>(pMouse->MouseCursorIndex));
    } else {
        Probe("mouse instance=0 (生命周期场景跳过)");
    }

    // ---- 4) 标签页生命周期：Init_For_House / One_Time --------------------
    if (TabClass::Instance != nullptr) {
        TabClass::Instance->Init_For_House();
        int32 w = -1, h = -1, loaded = -1;
        Tab_Get_Button_Layout(w, h, loaded);
        int32 left = 0, right = 0, offset = 0, bottom = 0, flag = -1;
        Tab_Get_Computed_Layout(left, right, offset, bottom, flag);
        TabClass::Instance->One_Time();
        Probe("tab buttons=%d dim=%dx%d layout=%d,%d,%d,%d flag=%d",
              loaded, w, h, left, right, offset, bottom, flag);
    } else {
        Probe("tab instance=0 (生命周期场景跳过)");
    }

    Probe("scenario complete");
}

} // namespace

OPENYR_SMOKE_REGISTER(UI25_Smoke)
