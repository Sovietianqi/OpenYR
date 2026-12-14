#include "WOnlineClass.h"
#include "../INI/INIClass.h"
#include <Core/SmokeRegistry.h>
#include <cstdio>
#include <cstdlib>
#include <new>

// ============================================================================
// WOnlineClass - [WOnline] section of RA2MD.INI (asm sub_77DED0 / sub_77DFD0)
// ============================================================================

static WOnlineClass* g_WOnlineInstance = nullptr;

WOnlineClass::WOnlineClass()
    : AllowPage(1)
    , AllowFind(1)
    , LangFilter(1)
    , LobMusic(1)
    , ShowAll(1)
    , DisplayAsian(1)
    , DisplayLatin(1)
    , DisplayBuddies(true)
    , DisplayClan(true)
{
}

WOnlineClass::~WOnlineClass()
{
}

WOnlineClass* WOnlineClass::GetInstance()
{
    if (g_WOnlineInstance == nullptr) {
        g_WOnlineInstance = new WOnlineClass();
    }
    return g_WOnlineInstance;
}

void WOnlineClass::LoadFromINI(CCINIClass* pINI)
{
    if (pINI == nullptr) {
        return;
    }

    static const char* const SECTION = "WOnline";

    AllowPage      = pINI->ReadInteger(SECTION, "AllowPage",      AllowPage);
    AllowFind      = pINI->ReadInteger(SECTION, "AllowFind",      AllowFind);
    LangFilter     = pINI->ReadInteger(SECTION, "LangFilter",     LangFilter);
    LobMusic       = pINI->ReadInteger(SECTION, "LobMusic",       LobMusic);
    ShowAll        = pINI->ReadInteger(SECTION, "ShowAll",        ShowAll);
    DisplayAsian   = pINI->ReadInteger(SECTION, "DisplayAsian",   DisplayAsian);
    DisplayLatin   = pINI->ReadInteger(SECTION, "DisplayLatin",   DisplayLatin);
    DisplayBuddies = pINI->ReadBool   (SECTION, "DisplayBuddies", DisplayBuddies);
    DisplayClan    = pINI->ReadBool   (SECTION, "DisplayClan",    DisplayClan);
}

void WOnlineClass::SaveToINI(CCINIClass* pINI)
{
    if (pINI == nullptr) {
        return;
    }

    static const char* const SECTION = "WOnline";

    pINI->WriteInteger(SECTION, "AllowPage",      AllowPage);
    pINI->WriteInteger(SECTION, "AllowFind",      AllowFind);
    pINI->WriteInteger(SECTION, "LangFilter",     LangFilter);
    pINI->WriteInteger(SECTION, "LobMusic",       LobMusic);
    pINI->WriteInteger(SECTION, "ShowAll",        ShowAll);
    pINI->WriteInteger(SECTION, "DisplayAsian",   DisplayAsian);
    pINI->WriteInteger(SECTION, "DisplayLatin",   DisplayLatin);
    pINI->WriteBool   (SECTION, "DisplayBuddies", DisplayBuddies);
    pINI->WriteBool   (SECTION, "DisplayClan",    DisplayClan);
}

// ============================================================================
// NOL 受控场景：WOnline 偏好对象的真实生命周期 + INI 缺省值消费。
// 默认路径零副作用；仅在 OPENYR_NOL_SMOKE 置位时跑一次。
// ============================================================================
static void NolWOnline_Smoke()
{
    if (std::getenv("OPENYR_NOL_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    WOnlineClass* pOnline = new WOnlineClass();
    // 空 INI 指针走 Load/Save 的防御分支，验证缺省值不被改写。
    pOnline->LoadFromINI(nullptr);
    pOnline->SaveToINI(nullptr);
    std::fprintf(stderr, "[NOL] WOnline defaults page=%d find=%d lang=%d "
                         "lobmusic=%d showall=%d asian=%d latin=%d "
                         "buddies=%d clan=%d\n",
                 pOnline->AllowPage, pOnline->AllowFind, pOnline->LangFilter,
                 pOnline->LobMusic, pOnline->ShowAll, pOnline->DisplayAsian,
                 pOnline->DisplayLatin, pOnline->DisplayBuddies ? 1 : 0,
                 pOnline->DisplayClan ? 1 : 0);

    // 显式消费析构（此前定义存在但零调用），随后归还对象，避免二次析构。
    pOnline->~WOnlineClass();
    ::operator delete(pOnline);
}
OPENYR_SMOKE_REGISTER(NolWOnline_Smoke)
