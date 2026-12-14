// ============================================================================
// WP21/blank 门控 smoke：Game::ProcessCampaignOptions 组包 + 玩家行日志 + 发包。
// asm 255818：来宾名 == 本地玩家名时组 0x1C8 包，遍历 PlayerSlotsX 打印
// 玩家行，对非 dummy 槽发包并冲刷队列。默认路径零副作用、零输出。
// ============================================================================
#include "Game/Game.h"
#include "Game/MPTeams.h"
#include "Houses/HouseClass.h"
#include "Network/MPModes.h"
#include "Network/ModemClass.h"
#include "UI/StartSpotClass.h"
#include <Core/SmokeRegistry.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>

static void WP21_BLANK_Smoke()
{
    if (std::getenv("OPENYR_WP21_BLANK_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    // 闸门：来宾名 == 本地玩家名。
    std::strncpy(ModemClass::GuestName, "WP21HOST", sizeof(ModemClass::GuestName) - 1);
    ModemClass::GuestName[sizeof(ModemClass::GuestName) - 1] = '\0';
    ::wcscpy(MP::PlayerNames[0], L"WP21HOST");

    StartSpotClass host;
    StartSpotClass guest;
    ::wcscpy(host.CSFName, L"WP21HOST");
    host.CountrySentinel = -1; host.CountrySlot = 3;
    host.ColourSentinel  = -1; host.ColourSlot  = 5;
    host.StartSlotSentinel = -1; host.StartSlot = 7;
    ::wcscpy(guest.CSFName, L"WP21GUEST");
    guest.CountrySentinel = -1; guest.CountrySlot = 1;
    guest.ColourSentinel  = -1; guest.ColourSlot  = 2;
    guest.StartSlotSentinel = -1; guest.StartSlot = 4;

    StartSpotClass* nodes[2] = { &host, &guest };
    HouseClass** savedData = NameNodeTypes_Data();
    const int32 savedLen = NameNodeTypes_Length();
    NameNodeTypes_Set(reinterpret_cast<HouseClass**>(nodes), 2);

    Game::ProcessCampaignOptions();

    NameNodeTypes_Set(savedData, savedLen);
    ModemClass::GuestName[0] = '\0';
    MP::PlayerNames[0][0] = L'\0';

    std::fprintf(stderr, "[WP21_BLANK][Game] ProcessCampaignOptions invoked slots=2\n");
}
OPENYR_SMOKE_REGISTER(WP21_BLANK_Smoke)
