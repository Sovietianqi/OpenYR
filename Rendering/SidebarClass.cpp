#include "Rendering/SidebarClass.h"
#include "Rendering/DisplayClass.h"
#include "Rendering/TacticalClass.h"
#include "Rendering/GScreenClass.h"
#include "Rendering/Surface.h"
#include "Rendering/ConvertClass.h"
#include "Core/Memory.h"
#include "Houses/HouseClass.h"
#include "Scenario/ScenarioClass.h"
#include "Game/Externs.h"
#include "Game/GameInit.h"
#include "Houses/FactoryClass.h"
#include "Abstract/BuildingClass.h"
#include "Abstract/BuildingTypeClass.h"
#include "Abstract/InfantryTypeClass.h"
#include "Abstract/UnitTypeClass.h"
#include "Abstract/AircraftTypeClass.h"
#include "Abstract/TechnoClass.h"
#include "Rendering/MouseClass.h"
#include "Rendering/RadarEventClass.h"
#include "SW/SuperClass.h"
#include "SW/SuperWeaponTypeClass.h"
#include "Audio/VocClass.h"
#include "Audio/VoxClass.h"
#include "Rules/RulesClass.h"
#include "Helpers/AsmUIHelpers.h"
#include "IO/MixFileClass.h"
#include "FileFormats/SHP.h"
#include "UI/ShapeButtonClass.h"   // wp22: 按钮提示条后端

// wp22: UI/TabClass.h 与 Rendering/MouseClass.h 各自定义了同名 TabClass，
// 这里只声明转发入口，避免把两个类带进同一个 TU。
void TabFlash_Tabs(int32 index);
void TabStop_Flash(int32 index);

#include <cstring>
#include <cmath>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cwchar>

// ============================================================================
// SidebarClass.cpp - Sidebar UI implementation
// ============================================================================
// Manages the right-hand command panel: production tabs (Structures,
// Infantry, Vehicles, Aircraft), the build queue strips, the power bar,
// the credit counter, super-weapon buttons, scrolling, keyboard shortcuts
// and the tooltip system. The reconstruction keeps the public surface from
// SidebarClass.h unchanged while fleshing out the rendering and interaction
// logic that the original binary drives through this class.
//
// Because the header is the source of truth and cannot be modified, all
// new behaviour lives either inside the existing declared methods or in
// file-local free functions that operate on the class's public data members.
// ============================================================================

// ----------------------------------------------------------------------------
// Layout constants (match the original 800x600 sidebar geometry).
// ----------------------------------------------------------------------------
namespace
{
    constexpr int32 kSidebarOriginX       = 640;     // sidebar starts at column 640
    constexpr int32 kSidebarOriginY       = 0;
    constexpr int32 kTabStripHeight       = 24;
    constexpr int32 kPowerBarHeight       = 8;
    constexpr int32 kCreditsBarHeight     = 16;
    constexpr int32 kCameosPerColumn      = 2;       // two cameos per row
    constexpr int32 kCameoSpacingX        = 4;
    constexpr int32 kCameoSpacingY        = 4;
    constexpr int32 kMaxTooltipChars      = 0x42;
    constexpr int32 kScrollRepeatDelay    = 12;      // frames before auto-repeat
    constexpr int32 kScrollRepeatRate     = 3;       // frames between repeats
    constexpr int32 kProductionMaxBars    = 54;      // progress bar segments

    // Standard tab labels - displayed in the tab strip and tooltip lookups.
    const char* const kTabNames[SidebarClass::MaxTabs] = {
        "Structures", "Infantry", "Vehicles", "Aircraft"
    };

    // Weak pointer to the rendering surface the sidebar paints onto. Wired by
    // the game's screen manager; tests can override via SetSidebarSurface().
    // DSurface is required because text rendering (DrawText) lives on DSurface,
    // not the base Surface class.
    DSurface* g_SidebarSurface = nullptr;

    // Compute the on-screen rectangle for a given cameo slot in a strip.
    Rectangle ComputeCameoRect(const StripClass& strip, int32 slot)
    {
        if (slot < 0) return Rectangle(0, 0, 0, 0);
        int32 col = slot % kCameosPerColumn;
        int32 row = slot / kCameosPerColumn;
        int32 x = strip.Location.X + col * (SidebarClass::CameoWidth + kCameoSpacingX);
        int32 y = strip.Location.Y + kTabStripHeight +
                  (row - strip.TopRowIndex) * (SidebarClass::CameoHeight + kCameoSpacingY);
        return Rectangle(x, y, SidebarClass::CameoWidth, SidebarClass::CameoHeight);
    }

    // Decide whether a cameo slot is currently visible given the strip's
    // scroll position. Used by hit testing and rendering.
    bool IsCameoVisible(const StripClass& strip, int32 slot)
    {
        if (slot < 0 || slot >= strip.CameoCount) return false;
        int32 row = slot / kCameosPerColumn;
        int32 visibleRows = (strip.Bounds.Height - kTabStripHeight) /
                            (SidebarClass::CameoHeight + kCameoSpacingY);
        if (visibleRows < 1) visibleRows = 1;
        return row >= strip.TopRowIndex &&
               row < strip.TopRowIndex + visibleRows;
    }

    // Map an AbstractType to its canonical tab index, used both for placing
    // new cameos and for keyboard navigation.
    int32 AbstractTypeToTab(AbstractType abs)
    {
        switch (abs) {
            case AbstractType::BuildingType: return 0;
            case AbstractType::InfantryType: return 1;
            case AbstractType::UnitType:     return 2;
            case AbstractType::AircraftType: return 3;
            default: return -1;
        }
    }

    // Power-bar colour given a power ratio (produced / drain).
    // <0.0  -> red   (brownout)
    // <0.8  -> yellow (low power)
    // <1.0  -> orange (marginal)
    // >=1.0 -> green  (healthy)
    DWORD PowerBarColorForRatio(float ratio)
    {
        if (ratio < 0.0f)  return 0x0000E0u;  // bright red
        if (ratio < 0.8f)  return 0x00E0E0u;  // yellow
        if (ratio < 1.0f)  return 0x00A0E0u;  // orange
        return 0x00E000u;                     // green
    }

    // Map a scroll delta to a single-row step.
    int32 ScrollStepForDelta(int32 delta)
    {
        if (delta > 0) return 1;
        if (delta < 0) return -1;
        return 0;
    }

    int32 MaxRowForStrip(const StripClass& strip)
    {
        return strip.CameoCount > 0
            ? (strip.CameoCount - 1) / kCameosPerColumn : 0;
    }

    // ---- Tab/strip manipulation -------------------------------------------

    void SelectTab(SidebarClass& sb, int32 tab)
    {
        if (tab < 0 || tab >= SidebarClass::MaxTabs) return;
        if (tab == sb.ActiveTabIndex) return;
        sb.ActiveTabIndex = tab;
        sb.Tabs[tab].NeedsRedraw = true;
        sb.SidebarNeedsRedraw = true;
    }

    void ScrollStrip(SidebarClass& sb, int32 tab, int32 delta)
    {
        if (tab < 0 || tab >= SidebarClass::MaxTabs) return;
        StripClass& strip = sb.Tabs[tab];
        int32 step = ScrollStepForDelta(delta);
        if (step == 0) return;
        int32 newRow = strip.TopRowIndex + step;
        int32 maxRow = MaxRowForStrip(strip);
        if (newRow < 0) newRow = 0;
        if (newRow > maxRow) newRow = maxRow;
        if (newRow != strip.TopRowIndex) {
            strip.TopRowIndex = newRow;
            strip.NeedsRedraw = true;
            sb.SidebarNeedsRedraw = true;
        }
    }

    void ScrollStripHome(SidebarClass& sb, int32 tab)
    {
        if (tab < 0 || tab >= SidebarClass::MaxTabs) return;
        StripClass& strip = sb.Tabs[tab];
        if (strip.TopRowIndex != 0) {
            strip.TopRowIndex = 0;
            strip.NeedsRedraw = true;
            sb.SidebarNeedsRedraw = true;
        }
    }

    void ScrollStripEnd(SidebarClass& sb, int32 tab)
    {
        if (tab < 0 || tab >= SidebarClass::MaxTabs) return;
        StripClass& strip = sb.Tabs[tab];
        int32 maxRow = MaxRowForStrip(strip);
        if (strip.TopRowIndex != maxRow) {
            strip.TopRowIndex = maxRow;
            strip.NeedsRedraw = true;
            sb.SidebarNeedsRedraw = true;
        }
    }

    void ClearQueue(SidebarClass& sb, int32 tab)
    {
        if (tab < 0 || tab >= SidebarClass::MaxTabs) return;
        StripClass& strip = sb.Tabs[tab];
        for (int32 i = 0; i < strip.CameoCount; ++i) {
            strip.Cameos[i] = BuildType();
        }
        strip.CameoCount = 0;
        strip.TopRowIndex = 0;
        strip.NeedsRedraw = true;
        sb.SidebarNeedsRedraw = true;
    }

    // ---- Hit testing ------------------------------------------------------

    int32 HitTestCameo(const SidebarClass& sb, int32 tab, const Point2D& pt)
    {
        if (tab < 0 || tab >= SidebarClass::MaxTabs) return -1;
        const StripClass& strip = sb.Tabs[tab];
        for (int32 i = 0; i < strip.CameoCount; ++i) {
            Rectangle r = ComputeCameoRect(strip, i);
            if (r.ContainsPoint(pt.X, pt.Y)) return i;
        }
        return -1;
    }

    int32 HitTestTab(const Point2D& pt)
    {
        int32 tabW = SidebarClass::SidebarWidth / SidebarClass::MaxTabs;
        if (pt.Y < kSidebarOriginY ||
            pt.Y >= kSidebarOriginY + kTabStripHeight) return -1;
        if (pt.X < kSidebarOriginX ||
            pt.X >= kSidebarOriginX + SidebarClass::SidebarWidth) return -1;
        int32 idx = (pt.X - kSidebarOriginX) / tabW;
        if (idx < 0 || idx >= SidebarClass::MaxTabs) return -1;
        return idx;
    }

    // ---- Tooltip ----------------------------------------------------------

    void BuildTabTooltip(wchar_t* buf, int32 bufSize, int32 tab)
    {
        if (tab < 0 || tab >= SidebarClass::MaxTabs) { buf[0] = 0; return; }
        const char* name = kTabNames[tab];
        int32 n = 0;
        const wchar_t* prefix = L"Tab: ";
        for (int32 i = 0; prefix[i] && n < bufSize - 1; ++i, ++n) {
            buf[n] = prefix[i];
        }
        for (int32 i = 0; name[i] && n < bufSize - 1; ++i, ++n) {
            buf[n] = static_cast<wchar_t>(name[i]);
        }
        buf[n] = 0;
    }

    void BuildCameoTooltip(wchar_t* buf, int32 bufSize, int32 cameoIdx)
    {
        int32 n = 0;
        const wchar_t* prefix = L"Item #";
        for (int32 i = 0; prefix[i] && n < bufSize - 1; ++i, ++n) {
            buf[n] = prefix[i];
        }
        int32 value = cameoIdx;
        if (value == 0) {
            buf[n++] = L'0';
        } else {
            wchar_t digits[16];
            int32 d = 0;
            while (value > 0 && d < 15) {
                digits[d++] = L'0' + (value % 10);
                value /= 10;
            }
            for (int32 i = d - 1; i >= 0 && n < bufSize - 1; --i) {
                buf[n++] = digits[i];
            }
        }
        buf[n] = 0;
    }

    void SetTooltip(wchar_t* dst, int32 dstSize, const wchar_t* src)
    {
        if (!src) { dst[0] = 0; return; }
        int32 i = 0;
        for (; i < dstSize - 1 && src[i] != 0; ++i) {
            dst[i] = src[i];
        }
        dst[i] = 0;
    }

    void UpdateTooltipForPoint(SidebarClass& sb, const Point2D& pt)
    {
        int32 tab = HitTestTab(pt);
        if (tab >= 0) {
            wchar_t buf[kMaxTooltipChars];
            BuildTabTooltip(buf, kMaxTooltipChars, tab);
            SetTooltip(SidebarClass::TooltipBuffer, kMaxTooltipChars, buf);
            return;
        }
        int32 cameo = HitTestCameo(sb, sb.ActiveTabIndex, pt);
        if (cameo >= 0) {
            wchar_t buf[kMaxTooltipChars];
            BuildCameoTooltip(buf, kMaxTooltipChars, cameo);
            SetTooltip(SidebarClass::TooltipBuffer, kMaxTooltipChars, buf);
            return;
        }
        SidebarClass::TooltipBuffer[0] = 0;
    }

    bool HandleKey(SidebarClass& sb, int32 keyCode)
    {
        switch (keyCode) {
            case '1': case '2': case '3': case '4':
                SelectTab(sb, keyCode - '1');
                return true;
            case 0x21:  // Page Up
                ScrollStrip(sb, sb.ActiveTabIndex, -1);
                return true;
            case 0x22:  // Page Down
                ScrollStrip(sb, sb.ActiveTabIndex, +1);
                return true;
            case 0x24:  // Home
                ScrollStripHome(sb, sb.ActiveTabIndex);
                return true;
            case 0x23:  // End
                ScrollStripEnd(sb, sb.ActiveTabIndex);
                return true;
            case 0x1B:  // Escape
                ClearQueue(sb, sb.ActiveTabIndex);
                return true;
            default:
                return false;
        }
    }
} // anonymous namespace

// ============================================================================
// Static members
// ============================================================================
SidebarClass* SidebarClass::Instance = nullptr;
// ============================================================================
// wp22: ShapeButtonClass 的提示条后端。asm 里 sub_724730/sub_724580 把标题
// 与区域写进 CCToolTip；本树的提示条由 SidebarClass::TooltipBuffer 承载，
// GScreenClass 每帧把它画在光标旁。区域参数在 standalone 后端不建模。
// ============================================================================
namespace {
class SidebarTooltipSink : public ShapeButtonClass::TooltipSink {
public:
    void Set_Tooltip(const int32* pRect, const char* pText) override {
        (void)pRect;   // 区域由 GScreenClass 的命中测试决定
        if (pText == nullptr) {
            SidebarClass::TooltipBuffer[0] = L'\0';
            return;
        }
        int32 i = 0;
        for (; pText[i] != '\0' && i < 0x41; ++i)
            SidebarClass::TooltipBuffer[i] = static_cast<wchar_t>(static_cast<uint8>(pText[i]));
        SidebarClass::TooltipBuffer[i] = L'\0';
    }
};
SidebarTooltipSink g_SidebarTooltipSink;
} // namespace

wchar_t SidebarClass::TooltipBuffer[0x42] = {0};

// ============================================================================
// SidebarClass implementation
// ============================================================================

SidebarClass::SidebarClass()
    : unknown_5394(0)
    , unknown_5398(0)
    , PlayerInfiltrated(0)
    , ActiveTabIndex(0)
    , unknown_53A0(0)
    , HideObjectNameInTooltip(false)
    , IsSidebarActive(false)
    , SidebarNeedsRedraw(false)
    , SidebarBackgroundNeedsRedraw(false)
    , unknown_bool_53A8(false)
    , unknown_550C(0)
    , DiplomacyNumHouses(0)
    , unknown_bool_5514(false)
    , unknown_bool_5515(false)
{
    Instance = this;
    memset(TooltipBuffer, 0, sizeof(TooltipBuffer));
    // asm: 图标表与起始下标在构造时清零。
    TabCameoList = TabCameoListClass();
    CameoBaseIndex = 0;
    memset(Tabs, 0, sizeof(Tabs));
    memset(DiplomacyHouses, 0, sizeof(DiplomacyHouses));
    memset(DiplomacyKills, 0, sizeof(DiplomacyKills));
    memset(DiplomacyOwned, 0, sizeof(DiplomacyOwned));
    memset(DiplomacyPowerDrain, 0, sizeof(DiplomacyPowerDrain));
    memset(DiplomacyColors, 0, sizeof(DiplomacyColors));
    memset(unknown_544C, 0, sizeof(unknown_544C));
    memset(unknown_546C, 0, sizeof(unknown_546C));
    memset(unknown_548C, 0, sizeof(unknown_548C));
    memset(unknown_54AC, 0, sizeof(unknown_54AC));
    memset(unknown_54CC, 0, sizeof(unknown_54CC));
    memset(unknown_54EC, 0, sizeof(unknown_54EC));
    memset(padding_5516, 0, sizeof(padding_5516));

    // Initialise each strip's identity and bounds.
    for (int32 i = 0; i < MaxTabs; ++i) {
        Tabs[i].Index = i;
        Tabs[i].AllowedToDraw = true;
        Tabs[i].NeedsRedraw = true;
        Tabs[i].TopRowIndex = 0;
        Tabs[i].CameoCount = 0;
        Tabs[i].Progress = 0;
        Tabs[i].Location = Point2D(kSidebarOriginX, kSidebarOriginY);
        Tabs[i].Bounds = Rectangle(kSidebarOriginX, kSidebarOriginY,
                                   SidebarWidth, 0);
    }
}

SidebarClass::~SidebarClass()
{
    if (Instance == this)
        Instance = nullptr;
}

void SidebarClass::Init()
{
    // wp22: 把按钮提示条接到侧栏统一的 TooltipBuffer 后端。
    ShapeButtonClass::Set_Tooltip_Sink(&g_SidebarTooltipSink);

    ActiveTabIndex = 0;
    IsSidebarActive = true;
    SidebarNeedsRedraw = true;
    SidebarBackgroundNeedsRedraw = true;
    HideObjectNameInTooltip = false;
    DiplomacyNumHouses = 0;

    // Reset every strip to a clean slate.
    for (int32 i = 0; i < MaxTabs; ++i) {
        Tabs[i].Index = i;
        Tabs[i].AllowedToDraw = true;
        Tabs[i].NeedsRedraw = true;
        Tabs[i].TopRowIndex = 0;
        Tabs[i].CameoCount = 0;
        Tabs[i].Progress = 0;
    }
}

void SidebarClass::Init_IO()
{
    // Wire up input. In the standalone build this merely marks the strips
    // ready to receive mouse/keyboard events.
    for (int32 i = 0; i < MaxTabs; ++i) {
        Tabs[i].AllowedToDraw = true;
        Tabs[i].NeedsRedraw = true;
    }
    SidebarNeedsRedraw = true;
}

// ============================================================================
// asm: SidebarClass__Set_Cameo_Text_bool (0x5D0A30)
//
//   SidebarClass__Set_Cameo_Text_bool proc near
//                   retn    4
//   SidebarClass__Set_Cameo_Text_bool endp
//
// 原版是**空函数**：YR 里"图标文字"开关已改由 GameOptionsClass 侧
// 直接读 SidebarCameoText 决定，侧边栏不再缓存副本。按 asm 保留空实现，
// 不做任何写入（铁律①：不臆造行为）。
// ============================================================================
void SidebarClass::Set_Cameo_Text(bool on)
{
    (void)on;                        // asm: retn 4 —— 无任何写入
}

void SidebarClass::Init_Clear()
{
    memset(Tabs, 0, sizeof(Tabs));
    TabCameoList = TabCameoListClass();
    CameoBaseIndex = 0;
    ActiveTabIndex = 0;
    SidebarNeedsRedraw = true;
    for (int32 i = 0; i < MaxTabs; ++i) {
        Tabs[i].Index = i;
        Tabs[i].AllowedToDraw = true;
    }
}

void SidebarClass::Init_For_House()
{
    Init();
    // asm: SidebarClass_Init_For_House 在装完 SIDE1..3/ADDON 之后按本房可造
    //   清单填充四个标签页。此前本树只调 Init() —— cameo 表恒为空，于是
    //   Draw_UI 画不出一个图标、ProcessCameoClick 也没有可点的下标。
    Build_Cameo_List();
}

void SidebarClass::SidebarNeedsRepaint(int32 mode)
{
    SidebarNeedsRedraw = true;
    if (mode == 1)
        SidebarBackgroundNeedsRedraw = true;
    if (mode == 2) {
        // Full repaint: mark every strip dirty.
        for (int32 i = 0; i < MaxTabs; ++i) {
            Tabs[i].NeedsRedraw = true;
        }
    }
}

void SidebarClass::RepaintSidebar(int32 tab)
{
    if (tab >= 0 && tab < MaxTabs) {
        ActiveTabIndex = tab;
        Tabs[tab].NeedsRedraw = true;
    }
    SidebarNeedsRedraw = true;
}

bool SidebarClass::AddCameo(AbstractType absType, int32 idxType)
{
    // Prefer the canonical tab for the type, but fall back to any tab with
    // room. This matches the original game's "build anywhere" behaviour when
    // a tab is full.
    int32 preferred = AbstractTypeToTab(absType);
    if (preferred >= 0 && preferred < MaxTabs) {
        StripClass& strip = Tabs[preferred];
        if (strip.CameoCount < MaxCameosPerTab) {
            strip.Cameos[strip.CameoCount] = BuildType(idxType, absType);
            ++strip.CameoCount;
            strip.NeedsRedraw = true;
            SidebarNeedsRedraw = true;
            // asm: 新造单位可用时点亮对应标签页，TabClass_Flash_Tabs 负责
            // 按 Frame 相位闪烁 ShapeButtonClass 并请求整屏重绘。
            strip.NeedsFlash = true;
            TabFlash_Tabs(preferred);
            return true;
        }
    }

    for (int32 i = 0; i < MaxTabs; ++i)
    {
        if (i == preferred) continue;
        StripClass& strip = Tabs[i];
        if (strip.CameoCount < MaxCameosPerTab)
        {
            strip.Cameos[strip.CameoCount] = BuildType(idxType, absType);
            ++strip.CameoCount;
            strip.NeedsRedraw = true;
            SidebarNeedsRedraw = true;
            strip.NeedsFlash = true;
            TabFlash_Tabs(i);
            return true;
        }
    }
    return false;
}

bool SidebarClass::Add_To_List(TechnoTypeClass* pType)
{
    if (!pType) return false;
    return AddCameo(pType->WhatAmI(), pType->GetArrayIndex());
}

bool SidebarClass::Remove_From_List(TechnoTypeClass* pType)
{
    if (!pType) return false;
    // Search the preferred tab first, then all others.
    int32 preferred = AbstractTypeToTab(pType->WhatAmI());
    int32 order[MaxTabs];
    int32 orderCount = 0;
    if (preferred >= 0 && preferred < MaxTabs) {
        order[orderCount++] = preferred;
    }
    for (int32 i = 0; i < MaxTabs; ++i) {
        if (i == preferred) continue;
        order[orderCount++] = i;
    }

    for (int32 o = 0; o < orderCount; ++o) {
        int32 tab = order[o];
        StripClass& strip = Tabs[tab];
        for (int32 i = 0; i < strip.CameoCount; ++i) {
            if (strip.Cameos[i].ItemType == pType->WhatAmI() &&
                strip.Cameos[i].ItemIndex == pType->GetArrayIndex()) {
                // Shift remaining entries down and clear the tail to avoid
                // dangling factory/progress state.
                for (int32 j = i; j < strip.CameoCount - 1; ++j) {
                    strip.Cameos[j] = strip.Cameos[j + 1];
                }
                strip.Cameos[strip.CameoCount - 1] = BuildType();
                --strip.CameoCount;
                strip.NeedsRedraw = true;
                SidebarNeedsRedraw = true;
                return true;
            }
        }
    }
    return false;
}

void SidebarClass::Strip_Update()
{
    // Resolve each strip's dirty flag and propagate to the sidebar. Also
    // clamps scroll positions so the strip never scrolls past its content.
    for (int32 i = 0; i < MaxTabs; ++i)
    {
        StripClass& strip = Tabs[i];
        if (strip.CameoCount <= 0) {
            strip.TopRowIndex = 0;
        } else {
            int32 maxRow = MaxRowForStrip(strip);
            if (strip.TopRowIndex > maxRow) strip.TopRowIndex = maxRow;
            if (strip.TopRowIndex < 0) strip.TopRowIndex = 0;
        }
        if (strip.NeedsRedraw) {
            strip.NeedsRedraw = false;
            SidebarNeedsRedraw = true;
        }
    }
}

void SidebarClass::Tab_Update()
{
    // Recompute tab geometry and mark the active tab for redraw. Called once
    // per frame by the main loop before Draw().
    int32 y = kSidebarOriginY + kCreditsBarHeight + kPowerBarHeight;
    for (int32 i = 0; i < MaxTabs; ++i) {
        Tabs[i].Index = i;
        Tabs[i].Location = Point2D(kSidebarOriginX, y);
        int32 stripHeight = 480 - kTabStripHeight - (y - kSidebarOriginY);
        if (stripHeight < 0) stripHeight = 0;
        Tabs[i].Bounds = Rectangle(kSidebarOriginX, y, SidebarWidth, stripHeight);
    }
    if (ActiveTabIndex >= 0 && ActiveTabIndex < MaxTabs) {
        Tabs[ActiveTabIndex].NeedsRedraw = true;
    }
}

void SidebarClass::One_Time()
{
    Init();
    Tab_Update();
}

int32 SidebarClass::GetObjectTabIdx(AbstractType abs, int32 idxType, int32 unused)
{
    (void)idxType;
    (void)unused;
    // Default: route to first tab (Structures = 0, Infantry = 1, Vehicles = 2, etc.)
    switch (abs)
    {
        case AbstractType::BuildingType: return 0;
        case AbstractType::InfantryType: return 1;
        case AbstractType::UnitType:     return 2;
        case AbstractType::AircraftType: return 3;
        default: return 0;
    }
}

int32 SidebarClass::GetObjectTabIdx(AbstractType abs, BuildCat buildCat, bool isNaval)
{
    if (isNaval) return 3;
    // Naval units always go to the Vehicles/Aircraft tab depending on motion.
    if (buildCat == BuildCat::Combat && abs == AbstractType::UnitType) {
        return 2;
    }
    return GetObjectTabIdx(abs, 0, 0);
}

// ============================================================================
// 侧边栏素材表 + SHP 贴图工具
//
// asm 依据：
//   SidebarClass::Init_For_House (0x6A5820 区) 用 MixFileClass<CCFileClass>::
//     Finder 依次装 SIDE1.SHP / SIDE2.SHP / SIDE3.SHP / ADDON.SHP / GCLOCK2.SHP /
//     SELL.SHP / REPAIR.SHP / TAB%02d.SHP / R-DN.SHP / R-UP.SHP，
//     并把返回句柄分别写进 SIDE1_SHP / SIDE2_SHP / SIDE3_SHP / ADDON_SHP /
//     GCLOCK2_SHP 等全局。
//   SidebarClass::One_Time (0x6A4FDB) 与 StripClass::One_Time (0x6A8190) 装
//     DARKEN.SHP（全局 SidebarClass::StripClass::DarkenShape）。
//   sub_6ABD30 在 SIDE1_SHP 为空时改取 SIDEGDI1/2/3.SHP（mode=0 回落）。
//
// 所有贴图都是 frame 0、Brightness 1000（asm 3E8h）、Convert = 侧边栏调色板；
// 本工程没有独立的侧边栏调色板，按工程约定落到 StandardPalette。CC_Draw_Shape
// 的 ⑩ 段在 Palette 为空时直接返回，故 StandardPalette 为空时整批跳过。
// ============================================================================
namespace
{
    // asm 侧边栏局部坐标锚点：someRect.L = 9Eh = 158（本工程里 = 雷达框底
    // 48+110）。下面所有 +N 偏移都是相对这个锚点的。
    constexpr int32 kSidebarArtAnchor   = 158;
    constexpr int32 kButtonTop          = kSidebarArtAnchor + 7;   // B0B4E0
    constexpr int32 kTabRowTop          = kSidebarArtAnchor + 39;  // B0B4EC
    constexpr int32 kButtonLeft         = 20;                      // B0B4DC
    constexpr int32 kSellButtonPitch    = 64;                      // B0B4E4 (40h, YR)
    constexpr int32 kTabPitch           = 32;                      // B0B4F0 (20h, YR)
    constexpr int32 kTabLeft            = 20;                      // B0B4E8 (14h, YR)
    constexpr int32 kCameoLeft          = 22;                      // B0B4F4 - T + ...
    constexpr int32 kArtRetryFrames     = 240;                     // MIX 未就绪时的重试间隔

    // asm: Fetch_Techno_Type —— 定义在本文件后段的匿名命名空间里。
    TechnoTypeClass* Fetch_Techno_Type(int32 abstractID, int32 idx);

    struct SidebarArtCache
    {
        SHPStruct* Side1;
        SHPStruct* Side2;
        SHPStruct* Side3;
        SHPStruct* Addon;
        SHPStruct* Clock;    // GCLOCK2.SHP —— 建造进度饼图覆盖
        SHPStruct* Darken;   // DARKEN.SHP  —— 图标不可用 / 就绪闪烁覆盖
        SHPStruct* Sell;     // SELL.SHP
        SHPStruct* Repair;   // REPAIR.SHP
        SHPStruct* Tab[SidebarClass::MaxTabs];   // TAB%02d.SHP
        int32      LastAttempt;
    };

    SHPStruct* RetrieveSidebarShape(const char* pName)
    {
        if (pName == nullptr)
            return nullptr;
        return Load_SHP(pName);
    }

    // 惰性装载。全部命中后不再查表；缺件时每 kArtRetryFrames 帧重试一次，
    // 避免 MIX 在首帧之后才注册时永远画不出东西，也避免逐帧 CRC 扫描。
    const SidebarArtCache& Sidebar_Art()
    {
        static SidebarArtCache s_art = { nullptr, nullptr, nullptr, nullptr,
                                         nullptr, nullptr, nullptr, nullptr,
                                         { nullptr, nullptr, nullptr, nullptr },
                                         -0x40000000 };

        bool complete = s_art.Side1 != nullptr && s_art.Side2 != nullptr &&
                        s_art.Side3 != nullptr && s_art.Addon != nullptr &&
                        s_art.Clock != nullptr && s_art.Darken != nullptr &&
                        s_art.Sell != nullptr && s_art.Repair != nullptr;
        for (int32 i = 0; i < SidebarClass::MaxTabs && complete; ++i)
            complete = (s_art.Tab[i] != nullptr);
        if (complete)
            return s_art;

        // asm 的 Frame 全局 = 引擎帧号；本工程里等价的是 CurrentFrame
        // （Game::GameLoop 每帧自增），全局 FrameCounter 只在初始化时清零。
        if (CurrentFrame - s_art.LastAttempt < kArtRetryFrames)
            return s_art;
        s_art.LastAttempt = CurrentFrame;

        if (s_art.Side1 == nullptr)
            s_art.Side1 = RetrieveSidebarShape("SIDE1.SHP");
        if (s_art.Side2 == nullptr)
            s_art.Side2 = RetrieveSidebarShape("SIDE2.SHP");
        if (s_art.Side3 == nullptr)
            s_art.Side3 = RetrieveSidebarShape("SIDE3.SHP");
        if (s_art.Addon == nullptr)
            s_art.Addon = RetrieveSidebarShape("ADDON.SHP");
        if (s_art.Clock == nullptr)
            s_art.Clock = RetrieveSidebarShape("GCLOCK2.SHP");
        if (s_art.Darken == nullptr)
            s_art.Darken = RetrieveSidebarShape("DARKEN.SHP");
        if (s_art.Sell == nullptr)
            s_art.Sell = RetrieveSidebarShape("SELL.SHP");
        if (s_art.Repair == nullptr)
            s_art.Repair = RetrieveSidebarShape("REPAIR.SHP");

        // asm sub_6ABD30: SIDE1 缺失 -> SIDEGDI1/2/3.SHP
        if (s_art.Side1 == nullptr)
            s_art.Side1 = RetrieveSidebarShape("SIDEGDI1.SHP");
        if (s_art.Side2 == nullptr)
            s_art.Side2 = RetrieveSidebarShape("SIDEGDI2.SHP");
        if (s_art.Side3 == nullptr)
            s_art.Side3 = RetrieveSidebarShape("SIDEGDI3.SHP");

        for (int32 i = 0; i < SidebarClass::MaxTabs; ++i)
        {
            if (s_art.Tab[i] != nullptr)
                continue;
            char name[16];
            std::snprintf(name, sizeof(name), "TAB%02d.SHP", i);
            s_art.Tab[i] = RetrieveSidebarShape(name);
        }

        return s_art;
    }

    // asm 各 blit 调用点的 CC_Draw_Shape 公共参数：
    //   Remap=0 / ZAdjust=0 / ZGradient=0 / Brightness=3E8h / TintColor=0 /
    //   ZShape=null / ZShapeFrame=0 / XOffset=0 / YOffset=0
    void Sidebar_Blit(Surface* pSrf, const Rectangle& clip, SHPStruct* pSHP,
                      int32 frame, int32 x, int32 y, uint32 flags)
    {
        if (pSHP == nullptr || StandardPalette == nullptr)
            return;
        if (frame < 0 || (pSHP->Frames > 0 && frame >= static_cast<int32>(pSHP->Frames)))
            return;

        Point2D pos(x, y);
        CC_Draw_Shape(pSrf, StandardPalette, pSHP, frame, &pos, &clip,
                      static_cast<BlitterFlags>(flags),
                      0, 0, 0, 1000, 0, nullptr, 0, 0, 0);
    }

    // asm: 每块 SIDE2 的高度取自 SHP 帧高（`movsx eax, word ptr [ebp+4]`）。
    int32 Sidebar_FrameHeight(SHPStruct* pSHP, int32 fallback)
    {
        if (pSHP == nullptr)
            return fallback;
        int32 w = 0;
        int32 h = 0;
        if (pSHP->GetFrameSize(0, w, h) != 0 || h <= 0)
            return fallback;
        return h;
    }

    // 底板：SidebarClass_Draw 0x6A6CCC..0x6A6DEB 的 SIDE1 + N×SIDE2 + SIDE3 +
    // ADDON 链。全部
    //   CC_Draw_Shape(DSurface_Sidebar, SidebarPalette, shp, 0, &pos, &面矩形,
    //                 400h, 0,0,0, 3E8h, 0, 0,0,0,0)
    // SIDE2 从 dword_B0B4F8 起每行贴一块（Y 步进 = SIDE2 帧高），SIDE3 紧接
    // 最后一块，ADDON 紧接 SIDE3（`movsx eax, word ptr [SIDE3+4]`）。
    //
    // includeTopPiece：SIDE1 是"雷达框 + 资金/电力 + 修理出售按钮 + 标签页"
    //   那一整块（0..B0B4F8）。只有在独占 DSurface_Sidebar 的绘制路径上才能贴；
    //   DisplayClass 的合成路径已经把雷达画在同一张面上并随后调用 Draw_UI，
    //   再贴 SIDE1 会把小地图盖掉，故那条路径只补建造格区域（SIDE2/3/ADDON）。
    //
    // 返回实际提交的贴图次数；0 表示素材全缺（调用方决定是否画中性底板）。
    int32 Sidebar_DrawBackdrop(Surface* pSrf, const Rectangle& panel, int32 rows,
                               bool includeTopPiece)
    {
        if (pSrf == nullptr || pSrf->Buffer == nullptr)
            return 0;

        const SidebarArtCache& art = Sidebar_Art();
        Rectangle clip = panel;
        int32 count = 0;

        if (includeTopPiece && art.Side1 != nullptr)
        {
            Sidebar_Blit(pSrf, clip, art.Side1, 0, panel.X, panel.Y, 0x400);
            ++count;
        }

        int32 y = panel.Y + SidebarClass::CameoGridY;
        if (art.Side2 != nullptr)
        {
            const int32 step = Sidebar_FrameHeight(art.Side2, SidebarClass::CameoPitchY + 13);
            for (int32 r = 0; r < rows && y < panel.Y + panel.Height; ++r)
            {
                Sidebar_Blit(pSrf, clip, art.Side2, 0, panel.X, y, 0x400);
                ++count;
                y += step;
            }
        }
        if (art.Side3 != nullptr)
        {
            Sidebar_Blit(pSrf, clip, art.Side3, 0, panel.X, y, 0x400);
            ++count;
            y += Sidebar_FrameHeight(art.Side3, 8);
        }
        if (art.Addon != nullptr)
        {
            Sidebar_Blit(pSrf, clip, art.Addon, 0, panel.X, y, 0x400);
            ++count;
        }
        return count;
    }

    // ShapeButtonClass::Draw_Me 用 [btn+1Eh] 区分"置灰帧(2)"，但素材不一定有
    // 这么多帧；越界帧会被 CC_Draw_Shape 整帧丢弃，故缺帧时退回 frame 0。
    int32 Sidebar_ButtonFrame(SHPStruct* pSHP, int32 frame)
    {
        if (pSHP == nullptr || pSHP->Frames <= 0)
            return 0;
        return (frame < static_cast<int32>(pSHP->Frames)) ? frame : 0;
    }

    // 一个建造格的绘制状态（StripClass::Draw_It 的 var_454/var_478/var_47C）。
    struct SidebarCameoState
    {
        SHPStruct* Shape;          // GetCameo() / SuperWeaponTypeClass.SidebarImage
        bool       Disabled;       // 画 DARKEN.SHP（flags 401h）
        bool       Completed;      // 工厂已完成 -> 不画饼图
        bool       Producing;      // 画 GCLOCK2.SHP
        int32      Progress;       // 0..54
        int32      FlashEndFrame;

        SidebarCameoState()
            : Shape(nullptr), Disabled(false), Completed(false)
            , Producing(false), Progress(0), FlashEndFrame(0)
        {}
    };

    // asm: 图标灰化 = HouseClass::Can_Build(...)==-1 或 ShouldDisableCameo。
    bool Sidebar_CameoDisabled(HouseClass* pHouse, TechnoTypeClass* pType)
    {
        if (pHouse == nullptr || pType == nullptr)
            return true;
        if (!pHouse->Can_Produce_Type(pType))
            return true;
        return pHouse->ShouldDisableCameo(pType);
    }

    void Sidebar_FillCameoFromBuild(SidebarCameoState& out, const BuildType& build,
                                    HouseClass* pHouse)
    {
        TechnoTypeClass* pType = Fetch_Techno_Type(static_cast<int32>(build.ItemType),
                                                   build.ItemIndex);
        if (pType == nullptr)
            return;

        out.Shape    = pType->GetCameo();
        out.Disabled = Sidebar_CameoDisabled(pHouse, pType);

        // asm: var_454 = FactoryClass_GetProgress()；若条目自带进度更大则取均值。
        int32 progress = build.Progress;
        FactoryClass* pFactory = build.CurrentFactory;
        if (pFactory != nullptr)
        {
            const int32 factoryProgress = pFactory->GetProgress();
            progress = (progress > factoryProgress)
                           ? (progress + factoryProgress) / 2
                           : factoryProgress;
            out.Completed = pFactory->IsCompleted();
        }
        else
        {
            out.Completed = (progress >= kProductionMaxBars);
        }

        out.Progress      = progress;
        // asm: 只有"工厂在产"或"已有进度"时才叠 GCLOCK2 饼图；
        //   纯排队（无工厂、进度 0）的图标不覆盖任何东西。
        out.Producing     = !out.Completed && (pFactory != nullptr || progress > 0);
        out.FlashEndFrame = build.FlashEndFrame;
    }

    void Sidebar_FillCameoFromEntry(SidebarCameoState& out, const CameoEntry& entry,
                                    HouseClass* pHouse)
    {
        // asm 6A9747: abstractID == eSpecial(1Fh) -> 超级武器图标，SHP 取
        //   SuperWeaponTypeClass.SidebarImage(+0B8h)，进度取 SuperClass::Anim_Stage。
        if (entry.AbstractID == 0x1F)
        {
            if (pHouse == nullptr || pHouse->SuperWeapons == nullptr ||
                entry.ItemIndex < 0 ||
                entry.ItemIndex >= static_cast<int32>(pHouse->SuperWeapons->Count))
                return;

            SuperClass* pSuper = (*pHouse->SuperWeapons)[entry.ItemIndex];
            if (pSuper == nullptr || pSuper->Type == nullptr)
                return;

            out.Shape     = pSuper->Type->SidebarImage;
            out.Progress  = pSuper->Anim_Stage();
            out.Completed = pSuper->IsReady();
            out.Producing = !out.Completed;
            return;
        }

        TechnoTypeClass* pType = Fetch_Techno_Type(entry.AbstractID, entry.ItemIndex);
        if (pType == nullptr)
            return;

        out.Shape         = pType->GetCameo();
        out.Disabled      = Sidebar_CameoDisabled(pHouse, pType);
        out.Progress      = entry.Progress;
        out.Producing     = (entry.Status == 1 || entry.Status == 2);
        out.Completed     = (entry.Status == 0);
        out.FlashEndFrame = 0;
    }
}

// ----------------------------------------------------------------------------
// Sidebar_Smoke_Tick —— OPENYR_SIDEBAR_SMOKE=1 时的无头点击回归驱动。
//
// 存在的理由：本树没有输入回放设施，而"点侧边栏 → 进队列 → 扣钱 → 图标
// 变建造中"这条链必须能被自动验证。这里用**真实的** Handle_Mouse_Click
// （即 MouseClass 会走的同一个入口）在固定坐标上模拟一次左键，随后逐帧把
// 队列深度 / 资金 / 进度打到 stderr；tools/run_sidebar_click_test.sh 断言。
// 该分支只在环境变量存在时执行，不改变正常运行路径。
// ----------------------------------------------------------------------------
static void Sidebar_Smoke_Tick(SidebarClass* pSidebar, const Rectangle& panel)
{
    if (std::getenv("OPENYR_UI_DBG") != nullptr)
    {
        static int s_calls = 0;
        if (s_calls < 3)
        {
            ++s_calls;
            std::fprintf(stderr, "[SMOKE] call=%d sidebar=%p smoke=%s frame=%d\n",
                         s_calls, static_cast<void*>(pSidebar),
                         std::getenv("OPENYR_SIDEBAR_SMOKE") ? "set" : "null",
                         static_cast<int>(CurrentFrame));
        }
    }
    if (pSidebar == nullptr || std::getenv("OPENYR_SIDEBAR_SMOKE") == nullptr)
        return;

    // 拍号用 Draw_UI 的调用次数，不用 CurrentFrame：同一帧内 UI 会因为
    //   分离面/双缓冲被画多次，而 CurrentFrame 在这一帧里是常量（实测
    //   第一帧内连调 3 次、frame 全是 0），按帧号算 t 永远到不了 3。
    static int32 s_tick = 0;
    const int32 t = s_tick++;

    // 第一格（tab 当前页的第 0 个图标）中心：局部 (22+30, 227+24)。
    const Point2D slotPoint(panel.X + SidebarClass::CameoGridX +
                                SidebarClass::CameoSlotW / 2,
                            panel.Y + SidebarClass::CameoGridY +
                                SidebarClass::CameoSlotH / 2);

    if (t == 3)
    {
        const int32 hit = pSidebar->Hit_Test(slotPoint);
        pSidebar->Strip_Update_Entries();
        const int32 typeIdx = (pSidebar->TabCameoList.Count > 0)
                                  ? pSidebar->TabCameoList.Entries[0].ItemIndex : -1;
        std::fprintf(stderr,
                     "[SIDEBAR] click t=%d hit=%d count=%d type=%d\n",
                     t, hit, (int)pSidebar->TabCameoList.Count, (int)typeIdx);
        pSidebar->Handle_Mouse_Click(slotPoint, false);
    }

    // 第 60 帧右键：建造中应当暂停（asm: ev_SUSPEND 分支）。
    if (t == 60)
    {
        std::fprintf(stderr, "[SIDEBAR] rightclick t=%d\n", t);
        pSidebar->Handle_Mouse_Click(slotPoint, true);
    }

    if (t < 3 || t > 80)
        return;
    // 一帧内会被画多次，状态行每 3 拍打一次即可（数值相同）。
    if ((t % 3) != 0)
        return;

    pSidebar->Strip_Update_Entries();

    HouseClass* pHouse = HouseClass::Player;
    const int32 credits = (pHouse != nullptr) ? pHouse->Credits : -1;
    const int32 available = (pHouse != nullptr) ? pHouse->GetAvailableMoney() : -1;

    int32 queue = 0, progress = 0, est = 0, status = 0, hold = 0, producing = 0;
    if (pSidebar->TabCameoList.Count > 0)
    {
        const CameoEntry& e = pSidebar->TabCameoList.Entries[0];
        status = e.Status;
        progress = e.Progress;
        if (e.Factory != nullptr)
        {
            queue     = e.Factory->GetQueueCount();
            est       = e.Factory->Get_EstimateFrames();
            hold      = e.Factory->IsOnHold() ? 1 : 0;
            producing = e.Factory->Is_Producing() ? 1 : 0;
            if (e.Factory->Get_Product() != nullptr)
                ++queue;                       // 在线产品也算一单
        }
    }

    // 没有工厂时 Factory 指针为空，queue 恒 0；真正能证明"已下单"的是
    //   House 的生产计数器（BeginProductionOf 会置位）。
    int32 counter0 = 0;
    if (pHouse != nullptr && pSidebar->TabCameoList.Count > 0)
    {
        const CameoEntry& e0 = pSidebar->TabCameoList.Entries[0];
        counter0 = pHouse->Get_Counter(e0.AbstractID, false, e0.BuildCat) ? 1 : 0;
    }
    std::fprintf(stderr,
                 "[SIDEBAR] t=%d credits=%d available=%d queue=%d counter=%d status=%d"
                 " producing=%d hold=%d progress=%d est=%d\n",
                 t, credits, available, queue, counter0, status, producing, hold,
                 progress, est);
}

// ----------------------------------------------------------------------------
// Draw_UI - 侧边栏内容（底板 / 修理出售按钮 / 标签页 / 建造格）
//
// 坐标全部是侧边栏局部坐标（DSurface_Sidebar 的 (0,0) 起），由 panel.X/Y 平移到
// 当前目标面。布局常量来自 SidebarClass::StripClass::Init_IO (0x6A8241) 与
// sub_6A5130 (0x6A5130)：
//   建造格 gadget 尺寸 3Ch×30h（60×48），横向步进 B0B4FC=40h(64)，纵向步进
//   B0B500=32h(50)，两列（gadget 下标 = 2*col+row）。
// ----------------------------------------------------------------------------
int32 SidebarClass::Draw_UI(Surface* pSrf, const Rectangle& panel)
{
    if (pSrf == nullptr || pSrf->Buffer == nullptr)
        return 0;
    if (panel.Width <= 0 || panel.Height <= 0)
        return 0;

    // 每帧先做一次条带维护（asm: StripClass::Update）：把各页非法滚动位置
    //   夹回 [0, maxRow]，并把条带脏标记并进侧边栏，然后才画。
    Strip_Update();

    const SidebarArtCache& art = Sidebar_Art();
    Rectangle clip = panel;          // CC_Draw_Shape / FillRectEx 要非 const 裁剪框
    int32 drawn = 0;                 // 提交的绘制次数（[UI] 调试统计用）

    // 无头点击回归（OPENYR_SIDEBAR_SMOKE=1）：走真实的 Handle_Mouse_Click。
    Sidebar_Smoke_Tick(this, panel);

    const int32 originX = panel.X;
    const int32 originY = panel.Y;
    const int32 bottom  = panel.Y + panel.Height;

    // ---- 可见建造行数 ----------------------------------------------------
    // asm Draw_It: rows = (someRect.B - B0B4F8 - 18h + someRect.L - 7) / 32h。
    // 本工程把 B0B4F8 折成局部 SidebarClass::CameoGridY，等价于
    //   rows = (面板高 - CameoGridY) / CameoPitchY
    int32 rows = (panel.Height - SidebarClass::CameoGridY) / CameoPitchY;
    if (rows < 1) rows = 1;
    if (rows > 16) rows = 16;

    // ====================================================================
    // 1) 建造格区域底板：每行一块 SIDE2 + SIDE3 + ADDON
    //
    // asm SidebarClass_Draw 0x6A6CCC..0x6A6DEB：flags 400h、frame 0、
    //   Convert = SidebarPalette、Brightness 3E8h。SIDE1（雷达框那一整块）
    //   只在独占侧边栏面的 Draw() 里贴，理由见 Sidebar_DrawBackdrop。
    // ====================================================================
    drawn += Sidebar_DrawBackdrop(pSrf, panel, rows, false);

    // ====================================================================
    // 2) 修理 / 出售按钮（SHP 按钮，不是几何图形）
    //
    // asm 0x6A56xx：Repair 在 gadget(B0B4DC, B0B4E0) = 局部 (14h, 锚点+7)；
    //   Sell   在 X = B0B4DC + B0B4E4 = 14h + 40h = 54h（YR 布局）。
    //   ShapeButtonClass::Draw_Me 的 flags 只有在 [btn+55h] 置位时才加 800h，
    //   常规态为 0；frame = 0（就绪态）。
    // ====================================================================
    Sidebar_Blit(pSrf, clip, art.Repair, 0,
                 originX + kButtonLeft, originY + kButtonTop, 0);
    if (art.Repair != nullptr)
        ++drawn;

    Sidebar_Blit(pSrf, clip, art.Sell, 0,
                 originX + kButtonLeft + kSellButtonPitch, originY + kButtonTop, 0);
    if (art.Sell != nullptr)
        ++drawn;

    // ====================================================================
    // 3) 四个建造分类标签页（TAB%02d.SHP）
    //
    // asm 0x6A541C：X = B0B4E8 + B0B4F0*i = 14h + 20h*i，Y = B0B4EC = 锚点+27h；
    //   按钮号 [btn+24h] = 0CBh + i；frame 由 ShapeButtonClass::Draw_Me 决定：
    //   [btn+1Eh] 置位（该页无图标，被 Gadget_40 置灰）时 frame = 2，否则 0.
    // ====================================================================
    for (int32 i = 0; i < MaxTabs; ++i)
    {
        if (art.Tab[i] == nullptr)
            continue;
        const int32 frame = Sidebar_ButtonFrame(art.Tab[i],
                                                (Tabs[i].CameoCount > 0) ? 0 : 2);
        Sidebar_Blit(pSrf, clip, art.Tab[i], frame,
                     originX + kTabLeft + i * kTabPitch, originY + kTabRowTop, 0);
        ++drawn;
    }

    // ====================================================================
    // 4) 建造格（cameo + 灰化 + 就绪闪烁 + 进度饼图）
    //
    // asm StripClass::Draw_It 0x6A9A43 起：
    //   pos = (Location.X + B0B4FC*col - someRect.T, Location.Y + B0B500*row + 1)
    //       = 局部 (16h + 40h*col, B0B4F8 + 32h*row + 1)
    //   ~CC_Draw_Shape(面, Convert_CAMEO,  type->GetCameo(), 0, &pos, &面矩形,
    //                  400h, 0,0,0, 3E8h, 0, 0,0,0,0)          ; 图标
    //   ~CC_Draw_Shape(面, SidebarPalette, DarkenShape, 0, &pos, &面矩形,
    //                  401h, ... )                            ; 不可用灰化
    //   ~CC_Draw_Shape(面, SidebarPalette, DarkenShape, 0, &pos, &面矩形,
    //                  404h, ... )                            ; 就绪闪烁
    //   ~CC_Draw_Shape(面, SidebarPalette, GCLOCK2_SHP, var_454+1, &pos, &面矩形,
    //                  404h, ... )                            ; 进度饼图
    // ====================================================================
    const bool useEntries = (TabCameoList.Count > 0);
    HouseClass* pHouse = HouseClass::Player;
    const int32 tabIndex = ActiveTabIndex;

    // 每帧从真实工厂同步 状态/进度（C2/C6 的数据源；原版 StripClass::Update）。
    if (useEntries)
        Strip_Update_Entries();

    int32 firstRow = 0;
    int32 cameoCount = 0;
    if (useEntries)
    {
        firstRow   = TabCameoList.CurrentRow;
        cameoCount = TabCameoList.Count;
    }
    else if (tabIndex >= 0 && tabIndex < MaxTabs)
    {
        firstRow   = Tabs[tabIndex].TopRowIndex;
        cameoCount = Tabs[tabIndex].CameoCount;
    }

    if (firstRow < 0)
        firstRow = 0;

    const int32 clockFrames = (art.Clock != nullptr && art.Clock->Frames > 0)
                                  ? static_cast<int32>(art.Clock->Frames)
                                  : (kProductionMaxBars + 1);

    for (int32 row = 0; row < rows; ++row)
    {
        for (int32 col = 0; col < CameoColumns; ++col)
        {
            const int32 slot = (firstRow + row) * CameoColumns + col;

            const int32 x = originX + kCameoLeft + col * CameoPitchX;
            const int32 y = originY + CameoGridY + row * CameoPitchY + 1;

            if (y >= bottom)
                break;

            const bool inRange = (slot >= 0 && slot < cameoCount);

            SidebarCameoState cameo;
            if (inRange)
            {
                if (useEntries)
                    Sidebar_FillCameoFromEntry(cameo, TabCameoList.Entries[slot], pHouse);
                else
                    Sidebar_FillCameoFromBuild(cameo, Tabs[tabIndex].Cameos[slot], pHouse);
            }

            // ---- 中性格底板 ------------------------------------------------
            // 素材缺失（零售素材不在本树里）时仍然把"格位"画出来：与
            // DisplayClass 原来的空建造格降级绘制同一套颜色与几何，保证
            // 侧边栏不是一整块纯黑，也让状态条/进度条有底可依。
            // 有真实 cameo 贴图时整段跳过，不会盖住美术。
            if (cameo.Shape == nullptr)
            {
                Rectangle slotRect(x, y, CameoSlotW, CameoSlotH);
                Rectangle area = slotRect.Intersection(clip)
                                     .Intersection(Rectangle(0, 0, pSrf->GetWidth(),
                                                             pSrf->GetHeight()));
                if (area.Width > 0 && area.Height > 0)
                {
                    pSrf->FillRectEx(nullptr, &area, 0x2104);
                    ++drawn;

                    Rectangle inner(x + 2, y + 2, CameoSlotW - 4, CameoSlotH - 4);
                    area = inner.Intersection(clip)
                                .Intersection(Rectangle(0, 0, pSrf->GetWidth(),
                                                        pSrf->GetHeight()));
                    if (area.Width > 0 && area.Height > 0)
                    {
                        pSrf->FillRectEx(nullptr, &area, 0x18E3);
                        ++drawn;
                    }

                    Point2D tl(x, y);
                    Point2D tr(x + CameoSlotW - 1, y);
                    Point2D bl(x, y + CameoSlotH - 1);
                    Point2D br(x + CameoSlotW - 1, y + CameoSlotH - 1);
                    Rectangle lineClip = clip;
                    pSrf->DrawLineEx(&lineClip, &tl, &tr, 0x1082);
                    pSrf->DrawLineEx(&lineClip, &tl, &bl, 0x1082);
                    pSrf->DrawLineEx(&lineClip, &bl, &br, 0x5AEB);
                    pSrf->DrawLineEx(&lineClip, &tr, &br, 0x5AEB);
                }
            }

            if (!inRange)
                continue;

            if (cameo.Shape != nullptr)
            {
                Sidebar_Blit(pSrf, clip, cameo.Shape, 0, x, y, 0x400);
                ++drawn;
            }

            // 灰化：Remap|Transparent，用 DARKEN.SHP 盖在原图标上。
            if (cameo.Disabled && art.Darken != nullptr)
            {
                Sidebar_Blit(pSrf, clip, art.Darken, 0, x, y, 0x401);
                ++drawn;
            }

            // 就绪闪烁：asm 用 `cmp FlashEndFrame, Frame` 与 `Frame & 0Fh > 8`
            // 两道闸门，命中时把 DARKEN.SHP 以 50% 半透明再叠一次。
            if (cameo.FlashEndFrame > CurrentFrame &&
                (CurrentFrame & 0x0F) > 8 && art.Darken != nullptr)
            {
                Sidebar_Blit(pSrf, clip, art.Darken, 0, x, y, 0x404);
                ++drawn;
            }

            // 进度：GCLOCK2.SHP 的 frame = 进度 + 1，50% 半透明叠加。
            if (cameo.Producing && art.Clock != nullptr)
            {
                int32 frame = cameo.Progress + 1;
                if (frame < 0)
                    frame = 0;
                if (frame >= clockFrames)
                    frame = clockFrames - 1;
                Sidebar_Blit(pSrf, clip, art.Clock, frame, x, y, 0x404);
                ++drawn;
            }

            // ---- C2/C6：素材缺失时的几何降级 --------------------------------
            // 只在图标贴图缺席时绘制（有美术就走上面的 GCLOCK2/DARKEN 原版
            // 通路，不额外涂东西）：
            //   * 底部 3px 状态条 —— 不可造灰 / 可造亮绿 / 建造中琥珀闪烁；
            //   * 其上 4px 进度条 —— 宽度 = Progress/54，颜色随进度绿→黄。
            // 数据源是 FactoryClass（Strip_Update_Entries 每帧同步）。
            if (cameo.Shape == nullptr)
            {
                const int32 stripY = y + CameoSlotH - 4;
                DWORD stripColor = 0x07E0;                 // 可造：亮绿
                if (cameo.Disabled)
                    stripColor = 0x7BEF;                   // 不可造：灰
                else if (cameo.Producing)
                    stripColor = ((CurrentFrame >> 2) & 1) ? 0xFE60 : 0xB5A0;

                Rectangle strip(x + 2, stripY, CameoSlotW - 4, 3);
                Rectangle area = strip.Intersection(clip)
                                      .Intersection(Rectangle(0, 0, pSrf->GetWidth(),
                                                              pSrf->GetHeight()));
                if (area.Width > 0 && area.Height > 0)
                {
                    pSrf->FillRectEx(nullptr, &area, stripColor);
                    ++drawn;
                }

                if (cameo.Producing)
                {
                    int32 p = cameo.Progress;
                    if (p < 0) p = 0;
                    if (p > kProductionMaxBars) p = kProductionMaxBars;

                    Rectangle barBg(x + 2, stripY - 6, CameoSlotW - 4, 4);
                    area = barBg.Intersection(clip)
                                .Intersection(Rectangle(0, 0, pSrf->GetWidth(),
                                                        pSrf->GetHeight()));
                    if (area.Width > 0 && area.Height > 0)
                    {
                        pSrf->FillRectEx(nullptr, &area, 0x0000);
                        ++drawn;
                    }

                    const int32 fillW =
                        (CameoSlotW - 4) * p / kProductionMaxBars;
                    if (fillW > 0)
                    {
                        Rectangle barFill(x + 2, stripY - 6, fillW, 4);
                        area = barFill.Intersection(clip)
                                     .Intersection(Rectangle(0, 0, pSrf->GetWidth(),
                                                             pSrf->GetHeight()));
                        if (area.Width > 0 && area.Height > 0)
                        {
                            pSrf->FillRectEx(nullptr, &area,
                                             (p >= (kProductionMaxBars * 3) / 4)
                                                 ? 0xFFE0     // 快好了：黄
                                                 : 0x07E0);   // 建造中：绿
                            ++drawn;
                        }
                    }
                }
            }
        }
    }

    return drawn;
}

// ----------------------------------------------------------------------------
// Draw - main sidebar paint entry point.
//
// 原版的侧边栏底板是 SidebarClass_Draw 里那条 SIDE1.SHP + N×SIDE2.SHP +
// SIDE3.SHP + ADDON.SHP 的贴图链（见 Sidebar_DrawBackdrop），资金/电力与雷达
// 由 TabClass / RadarClass 画到同一张面上。本工程只在素材（含 StandardPalette）
// 全部缺失时才退回到中性色块 + 文字，绝不拿矩形冒充 SIDE1.SHP 的美术。
// ----------------------------------------------------------------------------
void SidebarClass::Draw(DWORD dwUnk)
{
    // dwUnk 非 0 时强制重画底板（原版强制重绘路径）。
    if (dwUnk != 0)
        SidebarBackgroundNeedsRedraw = true;

    Surface* srf = g_SidebarSurface;
    if (srf == nullptr && TacticalClass::Instance != nullptr)
        srf = TacticalClass::Instance->Target_Surface();
    if ((srf == nullptr || srf->Buffer == nullptr) && TheGScreen != nullptr)
        srf = TheGScreen->Get_Back_Buffer();
    if (srf == nullptr || srf->Buffer == nullptr)
        return;

    const int32 srfW = srf->GetWidth();
    const int32 srfH = srf->GetHeight();
    if (srfW <= 0 || srfH <= 0)
        return;

    int32 panelW = PanelWidth;
    if (panelW > srfW) panelW = srfW;
    Rectangle panel(srfW - panelW, 0, panelW, srfH);

    int32 rows = (panel.Height - SidebarClass::CameoGridY) / CameoPitchY;
    if (rows < 1) rows = 1;

    const int32 backdrop = Sidebar_DrawBackdrop(srf, panel, rows, true);
    if (backdrop == 0)
    {
        // 素材缺失：只需要一块中性底，让后面的几何/文字可读。
        srf->FillRectEx(nullptr, &panel, 0x4208);
        Rectangle leftEdge(panel.X, 0, 1, panel.Height);
        srf->FillRectEx(nullptr, &leftEdge, 0x8410);

        Rectangle topBar(panel.X + 1, 0, panel.Width - 1, 46);
        srf->FillRectEx(nullptr, &topBar, 0x2104);

        HouseClass* player = HouseClass::Player;
        const int32 credits = (player != nullptr) ? player->Credits : 0;
        const int32 powerOut = (player != nullptr) ? player->PowerOutput : 0;
        const int32 powerDrain = (player != nullptr) ? player->PowerDrain : 0;

        wchar_t line[48];
        std::swprintf(line, 48, L"$%d", credits);
        Point2D ret(0, 0);
        Point2D cLoc(panel.X + 8, 5);
        Fancy_Text_Print_Wide(ret, line, srf, panel, cLoc, 0xFE60, 0x0000,
                              TextPrintType::NoShadow);

        std::swprintf(line, 48, L"PWR %d/%d", powerOut, powerDrain);
        Point2D pLoc(panel.X + 8, 17);
        Fancy_Text_Print_Wide(ret, line, srf, panel, pLoc,
                              (powerDrain > powerOut) ? 0xF800 : 0x07E0,
                              0x0000, TextPrintType::NoShadow);
    }

    Draw_UI(srf, panel);

    SidebarBackgroundNeedsRedraw = false;
    SidebarNeedsRedraw = false;
}

void SidebarClass::RedrawSidebar(int32 mode)
{
    SidebarNeedsRepaint(mode);
}

bool SidebarClass::vt_entry_D8(int32 nUnknown)
{
    (void)nUnknown;
    // The original virtual slot D8 is used to refresh the production queue
    // state after a factory event. We mirror that by marking every strip
    // dirty so the next Draw() rebuilds the queue visuals.
    for (int32 i = 0; i < MaxTabs; ++i) {
        Tabs[i].NeedsRedraw = true;
    }
    SidebarNeedsRedraw = true;
    return true;
}

// ============================================================================
// asm: SidebarClass_ProcessCameoClick (0x6AACB0，1205 行，retn 0Ch)
//
// 侧边栏图标点击总入口。原版把"改生产状态"的请求打包成网络事件
// （Networking_AddEvent_ProduceAbandonSuspend / AddEvent_Place /
// AddEvent_SWPlace）投进事件队列，由事件处理器落到真实的生产接口上。
// OpenYR 的 Networking 已换成另一套事件模型，这里按铁律③直调最终落点：
//   ev_PRODUCE / ev_SUSPEND / ev_ABANDON(_ALL)
//       -> HouseClass::BeginProductionOf / SuspendProductionOf / AbandonProductionOf
//   ev_PLACE      -> HouseClass::UnitFromFactory（产品出厂）
//   ev_SPECIAL_PLACE -> SuperClass::Launch（无目标超武就地引爆）
// 点击分支：左键建造/继续、左键取消/暂停、右键取消/暂停、Shift 连点排队、
// 超武图标就绪判定、建筑与防御的建造厂归并。
// ============================================================================

namespace
{
    // asm: Factory_BuildSpeedMult (.data) —— 建造速度倍率，由网络事件
    //   ev_RESPONSE_TIME 写入；侧边栏用它折算进度条格数。
    int32 Factory_BuildSpeedMult = 0;

    // asm: unk_88099A / 88099B / 88099C —— 与 PlaceTech 一起被清空的放置状态
    //   三联字节（sub_4FB840 与 6AAF46 分支）。原版是 .data 里相邻的三个字节。
    uint8 unk_88099A = 0;
    uint8 unk_88099B = 0;
    uint8 unk_88099C = 0;

    // asm: unk_880D68 —— 每档 3988 字节（= 一张 TabCameoListClass 的大小）。
    //   产线被挂起时把 [标签页序号 * 3988] 处置 1。
    uint8 unk_880D68[SidebarClass::MaxTabs * 3988];

    // ------------------------------------------------------------------------
    // 命中测试选中的 cameo 绝对下标（-1 = 未指定）。
    //
    // asm 6AAD23: cameoIdx = [this+30h] + TabCameoList.CurrentRow * 2。
    //   原版由点击它的那个 cameo 控件在调用前把"本格下标"写进 [this+30h]
    //   （+0x30 只是一个栈槽，绘制期不用它），所以这里用一份等价的临时槽：
    //   Handle_Mouse_Click 命中后写入，ProcessCameoClick 读一次即清。
    //   走默认路径（未指定）时保持原版公式，行为不变。
    // ------------------------------------------------------------------------
    int32 g_PendingCameoSlot = -1;

    // asm: Fetch_Techno_Type(abstractID, idx) —— 按（类型类别, 下标）取类型。
    //   OpenYR 的 TechnoTypeClass::Array 把各子类合成统一索引表，故直接按
    //   全局下标取；abstractID 仅用于原版的分类数组选择。
    // asm: Fetch_Techno_Type —— abstractID 决定查哪张类型表，idx 是该表内的
    //   下标。本树的 TechnoTypeClass::Array（基类指针表）在运行时是空的，
    //   必须分发到四个派生数组；直接 FindByIndex 会一律返回 nullptr，
    //   表现是"点图标没有反应"。
    TechnoTypeClass* Fetch_Techno_Type(int32 abstractID, int32 idx)
    {
        if (idx < 0) return nullptr;
        switch (abstractID) {
        case static_cast<int32>(AbstractType::BuildingType):
            return (BuildingTypeClass::Array != nullptr
                    && idx < BuildingTypeClass::Array->Count)
                       ? BuildingTypeClass::Array->Items[idx] : nullptr;
        case static_cast<int32>(AbstractType::InfantryType):
            return (InfantryTypeClass::Array != nullptr
                    && idx < InfantryTypeClass::Array->Count)
                       ? InfantryTypeClass::Array->Items[idx] : nullptr;
        case static_cast<int32>(AbstractType::UnitType):
            return (UnitTypeClass::Array != nullptr
                    && idx < UnitTypeClass::Array->Count)
                       ? UnitTypeClass::Array->Items[idx] : nullptr;
        case static_cast<int32>(AbstractType::AircraftType):
            return (AircraftTypeClass::Array != nullptr
                    && idx < AircraftTypeClass::Array->Count)
                       ? AircraftTypeClass::Array->Items[idx] : nullptr;
        default:
            return TechnoTypeClass::FindByIndex(idx);
        }
    }

    // asm: Is_Techno —— 判断一个对象是不是 Techno 系（四个子类之一）。
    bool Is_Techno_Object(ObjectClass* pObj)
    {
        if (pObj == nullptr)
            return false;
        switch (pObj->WhatAmI()) {
        case AbstractType::Unit:
        case AbstractType::Infantry:
        case AbstractType::Aircraft:
        case AbstractType::Building:
            return true;
        default:
            return false;
        }
    }

    // ------------------------------------------------------------------------
    // 进入建筑放置时构造脚印偏移表（CellStruct，{0x7FFF,0x7FFF} 结尾）。
    //
    //   BuildingTypeClass::InitFoundations 把覆盖格记成 y*w+x 的线性下标
    //   （见 Abstract/BuildingTypeClass.cpp），这里按同一次序还原成相对原点
    //   的 (x,y) 偏移。原点取脚印左上角 —— 与 DisplayClass::Place_Object 的
    //   `target = cell + offset`、MarkFoundation、Draw_Placement_Grid 同一约定。
    //   表放在本 TU 的静态缓冲：同一时刻只有一个待放置项，可安全复用。
    // ------------------------------------------------------------------------
    CellStruct* BuildFoundationOffsetsForType(BuildingTypeClass* pType)
    {
        static CellStruct s_offsets[66];
        int32 n = 0;
        int32 w = 1, h = 1;
        if (pType != nullptr) {
            const int32 fw = pType->X_Foundation_Value();
            const int32 fh = pType->Y_Foundation_Value(false);
            if (fw > 0) w = fw;
            if (fh > 0) h = fh;
        }
        if (static_cast<long long>(w) * h > 64) {     // 兜底：绝不越界
            w = 1;
            h = 1;
        }
        for (int32 y = 0; y < h; ++y)
            for (int32 x = 0; x < w; ++x)
                s_offsets[n++] = CellStruct(static_cast<int16>(x),
                                            static_cast<int16>(y));
        s_offsets[n++] = CellStruct(0x7FFF, 0x7FFF);
        return s_offsets;
    }
}

int32 SidebarClass::ProcessCameoClick(int32 a2, int32 a3, char a4)
{
    // ---- 局部量（全部先声明，后面的 goto 才能跨标签） ----------------------
    DisplayClass*  pMap   = DisplayClass::Instance;
    HouseClass*    pHouse = HouseClass::Player;
    TabCameoListClass& tab = this->TabCameoList;

    CameoEntry*     pEntry        = nullptr;
    int32           cameoIdx      = 0;
    int32           idx           = 0;   // asm: idx 槽（后段复用为 naval 字节）
    int32           abstractId    = 0;   // asm: ebp
    int32           buildCat      = 0;   // asm: BuildCat 槽
    FactoryClass*   pEntryFactory = nullptr;  // asm: Fact_ 槽（后段复用为 naval）
    TechnoTypeClass* pType        = nullptr;  // asm: var_84
    TechnoTypeClass* pType2       = nullptr;  // 重新取的类型
    SuperClass*     pSuper        = nullptr;
    SuperWeaponTypeClass* pSWType = nullptr;
    TechnoClass*    pProduct      = nullptr;
    TechnoClass*    pHandoff      = nullptr;
    FactoryClass*   pFac          = nullptr;
    bool            leftClick     = false;  // asm: var_99（后段复用为 disable）
    bool            paused        = false;  // asm: var_8D
    bool            enableNew     = false;  // asm: var_8E
    bool            counter       = false;  // asm: var_8F
    int32           progressVal   = 0;
    int32           curProgress   = 0;
    int32           avg           = 0;
    int32           frames        = 0;
    int32           buildSpeedMult = 0;
    int32           funds         = 0;
    int32           need          = 0;
    int32           cost          = 0;
    int32           lower         = 0;
    int32           q             = 0;
    int32           q54           = 0;
    int32           x             = 0;
    int32           hi            = 0;
    int64           full          = 0;

    if (pMap == nullptr || pHouse == nullptr) {
        return 1;
    }

    // asm 6AAD0C: MouseClass_SetPointer(Map, 0, 0) —— 复位鼠标指针图案。
    if (MouseClass::Instance != nullptr) {
        MouseClass::Instance->SetPointer(0, false);
    }

    // asm 8422: cameoIdx = [this+30h] + CurrentRow * 2
    //   命中测试路径把被点中的绝对下标放进 g_PendingCameoSlot（见其注释），
    //   这里优先采用；默认仍走原公式，保持与 asm 一致。
    if (g_PendingCameoSlot >= 0) {
        cameoIdx = g_PendingCameoSlot;
        g_PendingCameoSlot = -1;
    } else {
        cameoIdx = this->CameoBaseIndex + tab.CurrentRow * 2;
    }

    // asm 8450: 越界（cameoIdx >= [tab+54h]）-> a2 = 0，走收尾。
    if (cameoIdx < 0 || cameoIdx >= tab.Count) {
        a2 = 0;
        goto cc_tail;
    }

    pEntry      = &tab.Entries[cameoIdx];
    idx         = pEntry->ItemIndex;
    abstractId  = pEntry->AbstractID;
    buildCat    = pEntry->BuildCat;
    pEntryFactory = pEntry->Factory;

    // asm 8445: var_99 = a4 & 1 —— 本次是不是"左键"。
    leftClick = (a4 & 1) != 0;

    // asm 8452: 超武图标（abstractID == 1Fh）走独立分支。
    if (abstractId == static_cast<int32>(AbstractType::SuperWeaponType)) {
        goto cc_sw;
    }

    // asm 8455: type = Fetch_Techno_Type(abstractID, idx)；空 -> 收尾。
    pType = Fetch_Techno_Type(abstractId, idx);
    if (pType == nullptr) {
        a2 = 0;
        goto cc_tail;
    }
    if ((a2 & 8) != 0) {          // asm: and al,0F7h —— 清掉 bit3
        a2 &= ~8;
    }

    // asm 8474: bit4 = 右键；否则走左键主路径。
    if ((a2 & 0x10) != 0) {
        goto cc_right;
    }
    goto cc_main;

// ---------------------------------------------------------------------------
cc_sw:   // asm 6AAE6D: 超级武器图标
    if (idx == -1) {
        a2 = 0;
        goto cc_tail;
    }
    if ((a2 & 8) != 0) {
        a2 &= ~8;
    }
    // asm 6AAE90: 右键 -> dword_8809A0 = -1（取消超武目标模式）。
    if ((a2 & 0x10) != 0) {
        pMap->CurrentSWTypeIndex = -1;
    }
    // asm 6AAE9A: 左键才继续；idx 必须落在超武表范围内。
    if ((a2 & 1) == 0) {
        goto cc_tail;
    }
    if (pHouse->SuperWeapons == nullptr ||
        static_cast<uint32>(idx) >=
            static_cast<uint32>(pHouse->SuperWeapons->Count)) {
        goto cc_tail;
    }

    // asm 6AAEB4: VocClass_Play(RulesData->GUIBuildSound, 1.0f, 0)
    if (RulesClass::Instance != nullptr) {
        VocClass::PlayIndexAtPos(RulesClass::Instance->GUIBuildSound, nullptr, 0);
    }

    // asm 6AAEC7: super = [house+258h][idx]
    pSuper = (*pHouse->SuperWeapons)[idx];
    if (pSuper == nullptr) {
        goto cc_tail;
    }
    // asm 6AAED2: 未就绪 -> SuperClass_IgnoreClick（提示音），不进入目标模式。
    if (!pSuper->IsReadyToFire()) {
        pSuper->IgnoreClick(true);
        goto cc_tail;
    }

    pSWType = pSuper->Type;
    // asm 6AAEE9: Action == 0 -> 无需选目标，直接就地引爆（ev_SPECIAL_PLACE，
    //   原版把 4 字节 CELL 清零后投递，Launch 内部按默认坐标处理）。
    if (pSWType != nullptr && pSWType->Action == 0) {
        pSuper->Launch(CellStruct(0, 0));
        goto cc_tail;
    }

    // asm 6AAF46: 进入选目标模式。
    pMap->Cancel_Placement();          // Set_Cursor_Shape(0) 的等价实现
    pMap->RepairMode = false;          // Repair_Mode_Control(0)
    pMap->SellMode   = false;          // Sell_Mode_Control(0)
    unk_88099A = unk_88099B = unk_88099C = 0;
    pMap->CurrentSWTypeIndex = idx;    // dword_8809A0 = idx
    TacticalClass::DeselectAll();      // Unselect_All
    VoxClass::PlayFromName("EVA_SelectTarget", -1, -1);
    goto cc_tail;

// ---------------------------------------------------------------------------
cc_right:   // asm 6AADB5: 右键
    if (pEntryFactory != nullptr) {
        // asm 6AADFD: 若待放置位置挂着 Techno，先清掉放置状态。
        if (Is_Techno_Object(pMap->CurrentBuilding)) {
            pMap->Cancel_Placement();
        }
        // asm 6AADFD: 生产线在推进且未被玩家挂起 -> 暂停；否则整单取消。
        if (pEntryFactory->Is_Producing() && !pEntryFactory->IsOnHold()) {
            // asm 6AAFE1: EVA_OnHold + ev_SUSPEND
            if (RulesClass::Instance != nullptr) {
                VocClass::PlayIndexAtPos(
                    RulesClass::Instance->GUIMainButtonSound, nullptr, 0);
            }
            VoxClass::PlayFromName("EVA_OnHold", -1, -1);
            if (pType != nullptr) {
                pHouse->SuspendProductionOf(pType);
            }
            // asm 6AB088: unk_880D68[[tab+38h] * 3988] = 1
            if (tab.TabIndex >= 0 && tab.TabIndex < MaxTabs) {
                unk_880D68[tab.TabIndex * 3988] = 1;
            }
        }
        else {
            // asm 6AAE13: EVA_Canceled + ev_ABANDON_ALL（左键）/ ev_ABANDON
            if (RulesClass::Instance != nullptr) {
                VocClass::PlayIndexAtPos(
                    RulesClass::Instance->GUIMainButtonSound, nullptr, 0);
            }
            VoxClass::PlayFromName("EVA_Canceled", -1, -1);
            if (pType != nullptr) {
                pHouse->AbandonProductionOf(pType);
            }
        }
        // 原版两条路径都落到 6AB28F。
        goto cc_main;
    }

    // asm 6AB0AC: 图标绑定的工厂槽为空 —— 直接对"已排队"的图标下手。
    if (pEntry->Status == 1) {
        pEntry->Status = 2;            // 1 -> 2（暂停）
        tab.NeedsRedraw = 1;
        GScreen_FlagToRedraw(nullptr, 0);
        if (RulesClass::Instance != nullptr) {
            VocClass::PlayIndexAtPos(RulesClass::Instance->GUIMainButtonSound,
                                     nullptr, 0);
        }
        VoxClass::PlayFromName("EVA_OnHold", -1, -1);
        if (pType != nullptr) {
            pHouse->SuspendProductionOf(pType);
        }
    }

    // asm 6AB18D: 取工厂，若该类型确实排在它的队列里就取消。
    pFac = pHouse->Fetch_Factory(abstractId,
                                 pType != nullptr && pType->Naval, buildCat);
    if (pFac != nullptr && pType != nullptr && pFac->IsXQueued(pType)) {
        if (RulesClass::Instance != nullptr) {
            VocClass::PlayIndexAtPos(RulesClass::Instance->GUIMainButtonSound,
                                     nullptr, 0);
        }
        pHouse->AbandonProductionOf(pType);
    }
    goto cc_main;

// ---------------------------------------------------------------------------
cc_main:   // asm 6AB28F: 左键主路径
    if ((a2 & 1) == 0) {
        goto cc_tail;
    }
    // asm 6AB296: 没有工厂，或"在推进但未被挂起" -> 走开工/继续分支。
    if (pEntryFactory == nullptr) {
        goto cc_resume;
    }
    if (pEntryFactory->Is_Producing() && !pEntryFactory->IsOnHold()) {
        goto cc_resume;
    }

    // asm 6AB2BB: 产品是否已完成？
    if (!pEntryFactory->IsCompleted()) {
        goto cc_notCompleted;
    }

    // asm 6AB2C3: 已完成 -> 取在线产品。
    pProduct = pEntryFactory->Get_Product();
    if (pProduct == nullptr) {
        // asm 6AB2CE: 特殊奖励项（-1 = 没有）-> 选超武槽 1。
        if (pEntryFactory->GetSpecialItem() == -1) {
            goto cc_tail;
        }
        pMap->CurrentSWTypeIndex = 1;
        goto cc_tail;
    }

    // asm 6AB2F6: 产品就绪提示音。
    if (RulesClass::Instance != nullptr) {
        VocClass::PlayIndexAtPos(RulesClass::Instance->GUIMainButtonSound,
                                 nullptr, 0);
    }

    // asm 6AB30F: product->vt+190h(0, 0) 取"要交付的对象"。OpenYR 的工厂在线
    //   产品本身就是待交付对象，故直接沿用 pProduct；对象已失效则按
    //   "无法执行"处理。
    pHandoff = pProduct;
    if (pHandoff == nullptr || pHandoff->IsDead()) {
        // asm 6AB325: ev_ABANDON + EVA_UnableToComply
        if (pType != nullptr) {
            pHouse->AbandonProductionOf(pType);
        }
        VoxClass::PlayFromName("EVA_UnableToComply", -1, -1);
        goto cc_tail;
    }

    // asm 6AB3BB: 建筑 -> sub_4FB840，进入放置模式。
    if (pHandoff->WhatAmI() == AbstractType::Building) {
        BuildingClass* pBldg = static_cast<BuildingClass*>(pHandoff);
        TacticalClass::DeselectAll();        // Unselect_All
        pMap->RepairMode = false;            // Repair_Mode_Control(0)
        pMap->SellMode   = false;            // Sell_Mode_Control(0)
        unk_88099A = unk_88099B = unk_88099C = 0;
        pMap->CurrentSWTypeIndex = -1;
        pMap->CurrentBuilding     = pBldg;   // unk_88098C
        pMap->CurrentBuildingType = pBldg->Type;  // ptr_BuildingTypeClass_ToPlace
        // 进入放置时装载脚印偏移表：Place_Object / Draw_Placement_Grid /
        //   MarkFoundation 都按 CurrentFoundation_Data 逐格处理。此前这里不设，
        //   于是整条放置链退化成"单格"，地基格标记/预览无从谈起。
        pMap->CurrentFoundation_Data =
            BuildFoundationOffsetsForType(static_cast<BuildingTypeClass*>(pBldg->Type));
        pMap->unknown_11AC = static_cast<DWORD>(pHouse->PlayerNumber);
        pMap->MarkToRedraw();
        goto cc_tail;
    }

    // asm 6AB3D9: ev_PLACE —— 把在线产品从工厂放出来（集结点、登记计数）。
    pHouse->UnitFromFactory(pProduct, pEntryFactory->GetFactoryBuilding(), false);
    goto cc_tail;

// ---------------------------------------------------------------------------
cc_notCompleted:   // asm 6AB463: 左键，工厂还没做完
    if (RulesClass::Instance != nullptr) {
        VocClass::PlayIndexAtPos(RulesClass::Instance->GUIMainButtonSound,
                                 nullptr, 0);
    }
    // asm 6AB47B: 步兵（abstractID == 10h）播 EVA_Training，其余 EVA_Building。
    VoxClass::PlayFromName(abstractId == 0x10 ? "EVA_Training" : "EVA_Building",
                           -1, -1);

    // asm 6AB4A4: 重新取类型，只为了拿到 naval 字节。
    pType2 = Fetch_Techno_Type(abstractId, idx);

    // asm 6AB4CC: EnableCounter(player, abstractID, type->Naval, BuildCat)。
    pHouse->Enable_Counter(abstractId, pType != nullptr && pType->Naval, buildCat);

    // asm 6AB4E6: ev_PRODUCE —— 再排一个（isNaval 由类型自带）。
    if (pType2 != nullptr) {
        pHouse->BeginProductionOf(pType2);
    }

    // asm 6AB573: status = 1；进度取平均后写回。
    pEntry->Status = 1;
    progressVal = (pEntryFactory != nullptr) ? pEntryFactory->GetProgress() : 0;
    curProgress = pEntry->Progress;
    avg = (curProgress > progressVal) ? (progressVal + curProgress) / 2
                                      : progressVal;
    pEntry->Progress = avg;

    // asm 6AB5B3: 进度结构（+14h/+8/+0Ch/+10h，以及 +28h）。
    frames = (pEntryFactory != nullptr)
                 ? pEntryFactory->GetBuildTimeFrames() + 1
                 : 1;
    pEntry->Frames2    = frames;          // +0x28
    pEntry->StartFrame = CurrentFrame;    // +0x1C
    pEntry->ThisSlot   = 0;               // +0x20（原版写未初始化的栈槽）
    pEntry->Frames     = frames;          // +0x24

    tab.NeedsRedraw = 1;                  // asm: [tab+3Ch] = 1
    GScreen_FlagToRedraw(nullptr, 0);
    SidebarNeedsRedraw = true;            // asm: byte_884B8F = 1
    goto cc_tail;

// ---------------------------------------------------------------------------
cc_resume:   // asm 6AB602: 没有工厂，或"在推进且未被挂起"
    pEntryFactory = pHouse->Fetch_Factory(
        abstractId, pType != nullptr && pType->Naval, buildCat);

    // asm 6AB60C: 重新取类型（naval 字节写到 Fact_ 槽的低字节）。
    pType2 = Fetch_Techno_Type(abstractId, idx);

    // asm 9262: var_99 = ShouldDisableCameo(player, type)
    leftClick = pHouse->ShouldDisableCameo(pType2);

    // asm 9264: paused = (在推进 && 未被挂起) || 有在线产品 || 队列非空。
    paused = false;
    if (pEntryFactory != nullptr) {
        if ((pEntryFactory->Is_Producing() && !pEntryFactory->IsOnHold()) ||
            pEntryFactory->Get_Product() != nullptr ||
            pEntryFactory->Has_Queued()) {
            paused = true;
        }
    }

    if (paused) {
        // asm 6AB67F: var_8D = 1；建筑（abstractID == 7）报"无法执行"。
        if (abstractId == 7) {
            VoxClass::PlayFromName("EVA_UnableToComply", -1, -1);
            goto cc_tail;
        }
    }
    else {
        // asm 6AB69D: var_8D = 0；未置灰时播建造语音。
        if (!leftClick) {
            VoxClass::PlayFromName(
                abstractId == 0x10 ? "EVA_Training" : "EVA_Building", -1, -1);
        }
    }

    // asm 6AB6CE: counter = GetCounter(player, abstractID, type->Naval, BuildCat)
    counter = pHouse->Get_Counter(abstractId, pType != nullptr && pType->Naval,
                                  buildCat);

    enableNew = false;
    if (!leftClick) {
        if (RulesClass::Instance != nullptr) {
            VocClass::PlayIndexAtPos(RulesClass::Instance->GUIMainButtonSound,
                                     nullptr, 0);
        }
        // asm 6AB72C: 没有工厂且计数为零 -> 点亮计数并记下"本次新开"。
        if (pEntryFactory == nullptr && !counter) {
            pHouse->Enable_Counter(abstractId,
                                   pType != nullptr && pType->Naval, buildCat);
            enableNew = true;
        }
        // asm 6AB741: ev_PRODUCE（isNaval 由类型自带）。
        if (pType2 != nullptr) {
            pHouse->BeginProductionOf(pType2);
        }
    }

    // asm 6AB7CC / 6AB7D4 / 6AB7E0: 只要（新开、无计数、非暂停、非置灰）
    //   任一不满足就收尾。
    if (!enableNew) {
        if (counter || paused || leftClick) {
            goto cc_tail;
        }
    }

    // asm 9431: status = 1；标签页置脏并请求重绘。
    pEntry->Status = 1;
    tab.NeedsRedraw = 1;
    GScreen_FlagToRedraw(nullptr, 0);

    // asm 9443: 再取一次类型，用来估算进度条格数。
    pType2 = Fetch_Techno_Type(abstractId, idx);
    if (pType2 == nullptr) {
        goto cc_tail;
    }

    // asm 9452: need = (GetActualCost(owner) * Factory_BuildSpeedMult) / 54。
    buildSpeedMult = Factory_BuildSpeedMult;
    funds = pType2->GetActualCost(pHouse);          // asm: vt+84h(type, house)
    x = static_cast<int32>(static_cast<uint32>(funds) *
                           static_cast<uint32>(buildSpeedMult));
    full = static_cast<int64>(0x4BDA12F7) * static_cast<int64>(x);
    hi   = static_cast<int32>(full >> 32);
    need = hi / 16;                                 // asm: sar 4 + 符号修正

    // asm 9465: 可用资金不足 -> 收尾（asm: vt+18h(house+24h)）。
    if (pHouse->GetAvailableMoney() < need) {
        goto cc_tail;
    }
    // asm 9477: vt+94h(type, 1, 0, 0, house) -> 可否建造。
    if (!pHouse->CanBuild(pType2)) {
        goto cc_tail;
    }

    // asm 9489: cost = vt+88h(type)；建筑且是墙则按 Rules 的墙体系数折算。
    cost = pType2->GetCost();
    if (pType2->WhatAmI() == AbstractType::BuildingType &&
        static_cast<BuildingTypeClass*>(pType2)->IsWall()) {
        const double wallFactor = (RulesClass::Instance != nullptr)
                                      ? RulesClass::Instance
                                            ->WallBuildSpeedCoefficient
                                      : 0.0;
        cost = static_cast<int32>(std::floor(static_cast<double>(cost) *
                                             wallFactor));
    }

    // asm 6AB8DC: cost = max(cost, BuildSpeedMult + 15)。
    lower = buildSpeedMult + 15;
    if (cost <= lower) {
        cost = lower;
    }

    // asm 6AB8E9: q = cost / 54，再按 54*q < lower 进一位。
    full = static_cast<int64>(0x4BDA12F7) * static_cast<int64>(cost);
    hi   = static_cast<int32>(full >> 32);
    q    = hi / 16;
    q54  = static_cast<int32>(static_cast<uint32>(q) * 54u);
    if (q54 < lower) {
        ++q;
    }
    // asm 6AB907: 夹到 [1, 0FFh]。
    if (q < 1) {
        q = 1;
    }
    if (q > 0xFF) {
        q = 0xFF;
    }

    // asm 6AB920: 清零进度并写入进度结构。
    pEntry->Progress   = 0;
    pEntry->Frames2    = q;               // +0x28
    pEntry->StartFrame = CurrentFrame;    // +0x1C
    pEntry->ThisSlot   = 0;               // +0x20（原版写未初始化的栈槽）
    pEntry->Frames     = q;               // +0x24
    goto cc_tail;

// ---------------------------------------------------------------------------
cc_tail:   // asm 6AB94F / 6AB95A: Control_7C(Map, a2, a3, 0)；返回 1
    // 原版把点击结果交回控件层（ShapeButtonClass::Control_7C）：它负责刷新
    // 控件状态并转发给子控件。OpenYR 的控件层以"标脏 + 请求重绘"表达同一
    // 结果，故这里把本标签页与地图一起置脏。
    (void)a3;
    tab.NeedsRedraw = 1;
    pMap->MarkToRedraw();
    return 1;
}

// ============================================================================
// 鼠标接线（C1 / C2 / C6）
//
// 这一段补的是"功能写完了没人调"的那一环：
//   * SidebarClass / MouseClass 在本树从未被实例化（Game/ 的 4.5 段只建了
//     RadarClass），于是 SidebarClass::Instance 恒为 nullptr，DisplayClass
//     走的是"空建造格"降级绘制，ProcessCameoClick 永远没有调用者。
//   * 本段提供 Ensure_Instance（惰性建单例）/ Build_Cameo_List（填表）/
//     Hit_Test（命中）/ Handle_Mouse_Click（点击路由）/ Strip_Update_Entries
//     （逐帧同步工厂状态）。
//   入口是 DisplayClass::Draw → Ensure_Instance，MouseClass::Mouse_*
//   → Handle_Mouse_Click。Game/ 侧真正把窗口消息喂给 MouseClass 仍是待接线
//   项（见审计报告）。
// ============================================================================

// ----------------------------------------------------------------------------
// Panel_Rect —— 侧边栏在目标面上的绝对矩形。
//
// asm num_168 = 168：右侧固定 168px 归侧边栏。DisplayClass::Draw 与
// SidebarClass::Draw 用的都是同一个公式，这里抽出来给命中测试复用，
// 保证"画在哪"与"点在哪"永远同一套坐标。
// ----------------------------------------------------------------------------
Rectangle SidebarClass::Panel_Rect(int32 surfaceWidth, int32 surfaceHeight)
{
    int32 w = PanelWidth;
    if (w > surfaceWidth) w = surfaceWidth;
    if (w < 0) w = 0;
    if (surfaceHeight < 0) surfaceHeight = 0;
    return Rectangle(surfaceWidth - w, 0, w, surfaceHeight);
}

// ----------------------------------------------------------------------------
// Cameo_Center —— 第 slot 个 cameo 格中心的绝对屏幕坐标。
//
// 布局与 Draw_UI / Hit_Test 完全一致：
//   col = slot % CameoColumns, row = slot / CameoColumns
//   x = panel.X + CameoLeft + col * CameoPitchX + CameoSlotW/2
//   y = panel.Y + CameoGridY + (row - CurrentRow) * CameoPitchY + CameoSlotH/2
// 越界时返回点 (0,0)（调用方据此判空）。
// ----------------------------------------------------------------------------
Point2D SidebarClass::Cameo_Center(int32 slot) const
{
    if (slot < 0)
        return Point2D(0, 0);

    int32 sw = 640, sh = 400;
    if (TacticalClass::Instance != nullptr)
    {
        if (TacticalClass::Instance->ScreenWidth  > 0) sw = TacticalClass::Instance->ScreenWidth;
        if (TacticalClass::Instance->ScreenHeight > 0) sh = TacticalClass::Instance->ScreenHeight;
    }
    const Rectangle panel = Panel_Rect(sw, sh);

    const int32 col = slot % CameoColumns;
    const int32 row = slot / CameoColumns;
    const int32 firstRow = (TabCameoList.CurrentRow > 0) ? TabCameoList.CurrentRow : 0;

    Point2D out;
    out.X = panel.X + CameoGridX + col * CameoPitchX + CameoSlotW / 2;
    out.Y = panel.Y + CameoGridY + (row - firstRow) * CameoPitchY + CameoSlotH / 2;
    return out;
}

// ----------------------------------------------------------------------------
// Ensure_Instance —— 惰性建立 UI 单例并填充 cameo 表。
//
// 原版里 Sidebar 不是一个独立对象：对象链是
//   MouseClass -> ScrollClass -> TabClass -> SidebarClass，
// 全局 TheMouse / TheSidebar 指向同一个实例（MouseClass 在最外层）。所以
// 这里 new 的是 MouseClass —— 它一旦构造，SidebarClass::Instance /
// TabClass::Instance / MouseClass::Instance 三个全局同时就位。
// ----------------------------------------------------------------------------
SidebarClass* SidebarClass::Ensure_Instance()
{
    if (MouseClass::Instance == nullptr)
    {
        MouseClass* pMouse = GameCreate<MouseClass>();
        if (pMouse == nullptr)
            return nullptr;

        // 构造链已经把 Instance 填好；这里做 Init（清标签页/滚动位）与
        // Init_For_House（按玩家阵营填 cameo）。
        pMouse->Init();
        pMouse->Init_For_House();
        return SidebarClass::Instance;
    }

    // 单例已经在别处（Game 初始化）建好时也得填表 —— 否则四个标签页全是
    //   空的，画面上只剩一片灰格子。原版 SidebarClass_Init_For_House 在
    //   房屋确定后调用一次；本树的 Player 可能晚于 MouseClass 建立，故在此
    //   按"玩家换了/还没填过"补一次。用文件级 static 记住填过的玩家，避免
    //   每帧重建（玩家没有可造项时 Count 恒 0，会变成死循环重建）。
    static HouseClass* s_filledFor = nullptr;
    if (SidebarClass::Instance != nullptr &&
        HouseClass::Player != nullptr &&
        s_filledFor != HouseClass::Player)
    {
        SidebarClass::Instance->Init_For_House();
        s_filledFor = HouseClass::Player;
    }

    return SidebarClass::Instance;
}

// ----------------------------------------------------------------------------
// Build_Cameo_List —— 用本房可造清单填四个标签页。
//
// asm 依据：SidebarClass_Init_For_House 遍历各类型数组，对
//   HouseClass::Can_Build(type) 为真的项调用 StripClass::Add（即本树的
//   AddCameo）。放在这里的好处是 Can_Produce_Type 的判断完全复用 House 侧
//   实现（Owner 位图 / TechLevel / IsBuildable），侧边栏只负责归页。
//
// 判定用 Can_Produce_Type（"这个类型我能不能造"），不用 ShouldDisableCameo
//   —— 后者含"前置未满足"这种临时状态，原版仍然把图标画出来并置灰。
// ----------------------------------------------------------------------------
void SidebarClass::Build_Cameo_List()
{
    for (int32 i = 0; i < MaxTabs; ++i)
        Tabs[i].CameoCount = 0;

    HouseClass* pHouse = HouseClass::Player;
    if (pHouse == nullptr || TechnoTypeClass::Array == nullptr)
        return;                                  // 场景未就绪：保持空表

    // ★ 逐个遍历四个派生类型数组，不要用 TechnoTypeClass::Array：
    //   本树的基类指针数组在运行时是空的（实测 types=0），可建造类型分散
    //   在各派生类的 Array 里。原版 SidebarClass_Init_For_House 也是按
    //   BuildingType/InfantryType/UnitType/AircraftType 四趟 Add 的。
    auto addArray = [&](auto* pArray, AbstractType abs)
    {
        if (pArray == nullptr)
            return;
        for (int32 i = 0; i < pArray->Count; ++i)
        {
            TechnoTypeClass* pType = pArray->Items[i];
            if (pType == nullptr)
                continue;
            // 图标是否**显示**只看"这类东西属不属于本阵营、本身可不可建"，
            //   不查 TechLevel/前置建筑 —— 原版侧边栏对暂时造不了的项照样
            //   画图标，只用灰模表示禁用（ShouldDisableCameo）。
            //   若这里用 Can_Produce_Type，玩家科技等级一旦是 0（本树
            //   HouseClass::Init_Data 未被调用时就是 0），整个侧边栏会空白。
            if (!pType->IsBuildable_)
                continue;
            if (const int32* pOwners = nullptr)
                (void)pOwners;   // 保持下方 mask 判定可读
            {
                HouseTypeClass* pHouseType = pHouse->Type;
                const int32 ownerBit = 1 << ((pHouseType != nullptr)
                                                 ? (pHouseType->GetArrayIndex() & 0x1F) : 0);
                if ((pType->GetOwners() & ownerBit) == 0)
                    continue;
            }

            // 通过公开的 Add_To_List 逐个登记（原版 SidebarClass_Init_For_House
            //   就是四趟 Add_To_List）。它内部按类型选页、满了再退让到有空位的
            //   页，和此前的手写追加等价，且把 Add_To_List 接进了真实初始化链。
            (void)abs;
            Add_To_List(pType);
        }
    };

    addArray(BuildingTypeClass::Array, AbstractType::BuildingType);
    addArray(InfantryTypeClass::Array, AbstractType::InfantryType);
    addArray(UnitTypeClass::Array,     AbstractType::UnitType);
    addArray(AircraftTypeClass::Array, AbstractType::AircraftType);

    SidebarNeedsRedraw = true;
    Select_Tab(ActiveTabIndex);

    if (std::getenv("OPENYR_UI_DBG") != nullptr)
    {
        int32 nCan = 0, nTypes = 0;
        {
            auto scan = [&](auto* pArray) {
                if (pArray == nullptr) return;
                nTypes += pArray->Count;
                for (int32 i = 0; i < pArray->Count; ++i)
                {
                    TechnoTypeClass* pT = pArray->Items[i];
                    if (pT != nullptr && pHouse->Can_Produce_Type(pT)) ++nCan;
                }
            };
            scan(BuildingTypeClass::Array);
            scan(InfantryTypeClass::Array);
            scan(UnitTypeClass::Array);
            scan(AircraftTypeClass::Array);
        }
        std::fprintf(stderr,
                     "[CAMEO] rulesTech=%d scenTech=%d houseTech=%d\n",
                     (TheRules != nullptr) ? (int)TheRules->TechLevel : -999,
                     (ScenarioClass::Instance != nullptr) ? (int)ScenarioClass::Instance->TechLevel : -999,
                     (int)pHouse->TechLevel);
        std::fprintf(stderr,
                     "[CAMEO] types=%d canProduce=%d tabs=%d/%d/%d/%d active=%d\n",
                     nTypes, nCan, Tabs[0].CameoCount, Tabs[1].CameoCount,
                     Tabs[2].CameoCount, Tabs[3].CameoCount, ActiveTabIndex);
        // 头三个类型的原始判定因子（定位 canProduce=0 到底卡在哪一道门）
        if (UnitTypeClass::Array != nullptr)
        {
            for (int32 i = 0; i < UnitTypeClass::Array->Count && i < 3; ++i)
            {
                TechnoTypeClass* pT = UnitTypeClass::Array->Items[i];
                if (pT == nullptr) continue;
                std::fprintf(stderr,
                             "[CAMEO]   type[%d] buildable=%d owners=%08x houseBit=%08x tech=%d houseTech=%d\n",
                             i, (int)pT->IsBuildable_, (unsigned)pT->GetOwners(),
                             (unsigned)(1 << (pHouse->Type ? (pHouse->Type->GetArrayIndex() & 0x1F) : 0)),
                             (int)pT->TechLevel, (int)pHouse->TechLevel);
            }
        }
    }
}
// Select_Tab —— 切页并重建 TabCameoList（点击与绘制共用的那张表）。
//
// 原版 TabCameoList（[this+2C]）是"当前标签页的图标表"，切页时整表替换。
// 这里从 Tabs[tab].Cameos 重建：把 BuildType 的 (ItemIndex, ItemType) 抄成
// CameoEntry 的 (ItemIndex, AbstractID)，其余（Factory/Status/Progress）交给
// Strip_Update_Entries 每帧从真实工厂同步，不在这里编造。
// ----------------------------------------------------------------------------
void SidebarClass::Select_Tab(int32 tab)
{
    if (tab < 0 || tab >= MaxTabs)
        tab = 0;

    ActiveTabIndex = tab;

    // asm: 选中页签后停止该页的闪烁提示（TabClass_6A7760）。
    Tabs[tab].NeedsFlash = false;
    TabStop_Flash(tab);

    TabCameoList.Count      = 0;
    TabCameoList.CurrentRow = 0;
    TabCameoList.TabIndex   = tab;
    TabCameoList.NeedsRedraw = 1;

    const StripClass& strip = Tabs[tab];
    int32 count = strip.CameoCount;
    if (count > kTabCameoCount) count = kTabCameoCount;

    for (int32 i = 0; i < count; ++i)
    {
        CameoEntry& e = TabCameoList.Entries[i];
        e = CameoEntry();
        e.ItemIndex  = strip.Cameos[i].ItemIndex;
        e.AbstractID = static_cast<int32>(strip.Cameos[i].ItemType);
        e.BuildCat   = static_cast<int32>(BuildCat::DontCare);
    }
    TabCameoList.Count = count;

    CameoBaseIndex = 0;
    for (int32 i = 0; i < MaxTabs; ++i)
        Tabs[i].NeedsRedraw = true;
    SidebarNeedsRedraw = true;

    // 原版切页后会走 SidebarClass::RepaintSidebar（把该页标脏并清背景）；
    //   这里补上同一次调用，避免 Tabs[tab] 的其余状态（背景/滚动条）留在旧页。
    RepaintSidebar(tab);
}

// ----------------------------------------------------------------------------
// Hit_Test —— 只覆盖"图标格"与"四个标签页"，其余区域一律返回 0。
//
// 布局与 Draw_UI 同一套常量：
//   cameo 格  (22 + 64*col, 227 + 50*row) 60x48，两列；
//   标签页     (20 + 32*i, 197)   —— 高度取 TAB 贴图帧高，素材缺失时 22px。
// 命中返回 1 并把绝对 cameo 下标写进 *outSlot；命中标签页返回 2 并写页号。
// ----------------------------------------------------------------------------
int32 SidebarClass::Hit_Test(const Point2D& point, int32* outSlot,
                             const Rectangle* panelOverride) const
{
    Rectangle panel;
    if (panelOverride != nullptr)
    {
        panel = *panelOverride;
    }
    else
    {
        int32 sw = 640;
        int32 sh = 400;
        if (TacticalClass::Instance != nullptr)
        {
            if (TacticalClass::Instance->ScreenWidth  > 0)
                sw = TacticalClass::Instance->ScreenWidth;
            if (TacticalClass::Instance->ScreenHeight > 0)
                sh = TacticalClass::Instance->ScreenHeight;
        }
        else if (TheGScreen != nullptr && TheGScreen->Get_Back_Buffer() != nullptr)
        {
            sw = TheGScreen->Get_Back_Buffer()->GetWidth();
            sh = TheGScreen->Get_Back_Buffer()->GetHeight();
        }
        panel = Panel_Rect(sw, sh);
    }

    if (panel.Width <= 0 || panel.Height <= 0)
        return 0;
    if (point.X < panel.X || point.X >= panel.X + panel.Width ||
        point.Y < panel.Y || point.Y >= panel.Y + panel.Height)
        return 0;

    const int32 lx = point.X - panel.X;
    const int32 ly = point.Y - panel.Y;

    // ---- 标签页 ----
    const SidebarArtCache& art = Sidebar_Art();
    int32 tabH = 22;   // TAB%02d.SHP 帧高（素材缺失时的命中高度）
    if (art.Tab[0] != nullptr)
        tabH = Sidebar_FrameHeight(art.Tab[0], 0);
    if (tabH <= 0) tabH = 22;

    if (ly >= kTabRowTop && ly < kTabRowTop + tabH)
    {
        for (int32 i = 0; i < MaxTabs; ++i)
        {
            const int32 x0 = kTabLeft + i * kTabPitch;
            if (lx >= x0 && lx < x0 + kTabPitch)
            {
                if (outSlot != nullptr) *outSlot = i;
                return 2;
            }
        }
    }

    // ---- 建造格 ----
    int32 rows = (panel.Height - CameoGridY) / CameoPitchY;
    if (rows < 1) rows = 1;
    if (rows > 16) rows = 16;

    int32 firstRow = TabCameoList.CurrentRow;
    if (firstRow < 0) firstRow = 0;

    for (int32 row = 0; row < rows; ++row)
    {
        for (int32 col = 0; col < CameoColumns; ++col)
        {
            const int32 x = kCameoLeft + col * CameoPitchX;
            const int32 y = CameoGridY + row * CameoPitchY;
            if (lx >= x && lx < x + CameoSlotW &&
                ly >= y && ly < y + CameoSlotH)
            {
                const int32 slot = (firstRow + row) * CameoColumns + col;
                if (slot < 0 || slot >= TabCameoList.Count)
                    return 0;                    // 空格：仍然吃掉这次点击
                if (outSlot != nullptr) *outSlot = slot;
                return 1;
            }
        }
    }

    return 0;
}

// ----------------------------------------------------------------------------
// Handle_Mouse_Click —— 鼠标事件落到侧边栏时的总入口。
//
// 返回 true = 该坐标属于侧边栏（调用方不要再把它当成战术层点击）。
//   左键 cameo -> ProcessCameoClick(a2 = 1, a4 = 1)
//   右键 cameo -> ProcessCameoClick(a2 = 0x10, a4 = 0)   （暂停 / 取消）
//   左键标签页 -> Select_Tab
// ----------------------------------------------------------------------------
bool SidebarClass::Handle_Mouse_Click(const Point2D& point, bool rightButton)
{
    if (!IsSidebarActive)
        return false;

    int32 slot = -1;
    const int32 hit = Hit_Test(point, &slot);

    if (hit == 2)
    {
        if (!rightButton && slot != ActiveTabIndex)
        {
            Select_Tab(slot);
            if (RulesClass::Instance != nullptr)
                VocClass::PlayIndexAtPos(RulesClass::Instance->GUITabSound,
                                         nullptr, 0);
            GScreen_FlagToRedraw(nullptr, 0);
        }
        return true;
    }

    if (hit == 1)
    {
        if (std::getenv("OPENYR_UI_DBG") != nullptr && slot >= 0
            && slot < TabCameoList.Count)
        {
            const CameoEntry& e = TabCameoList.Entries[slot];
            TechnoTypeClass* pT = Fetch_Techno_Type(e.AbstractID, e.ItemIndex);
            HouseClass* pH = HouseClass::Player;
            std::fprintf(stderr,
                         "[CLICK] slot=%d id=%s disable=%d prereq=%d tech=%d/%d\n",
                         slot, (pT != nullptr) ? pT->ID : "?",
                         (pH != nullptr && pT != nullptr) ? (int)pH->ShouldDisableCameo(pT) : -1,
                         (pH != nullptr && pT != nullptr) ? (int)pH->PrerequisiteIsAvailable(pT) : -1,
                         (pT != nullptr) ? (int)pT->TechLevel : -1,
                         (pH != nullptr) ? (int)pH->TechLevel : -1);
        }
        g_PendingCameoSlot = slot;
        const int32 modifiers = rightButton ? 0x10 : 0x01;
        ProcessCameoClick(modifiers, 0, rightButton ? 0 : 1);
        g_PendingCameoSlot = -1;
        return true;
    }

    // 命中侧边栏但不在图标/标签页上（雷达、底板空白、维修出售按钮）：
    // 仍然吃掉点击，避免在侧边栏上按下拖动框选。
    Rectangle panel;
    int32 sw = 640, sh = 400;
    if (TacticalClass::Instance != nullptr)
    {
        if (TacticalClass::Instance->ScreenWidth  > 0) sw = TacticalClass::Instance->ScreenWidth;
        if (TacticalClass::Instance->ScreenHeight > 0) sh = TacticalClass::Instance->ScreenHeight;
    }
    panel = Panel_Rect(sw, sh);
    return (point.X >= panel.X && point.X < panel.X + panel.Width &&
            point.Y >= panel.Y && point.Y < panel.Y + panel.Height);
}

// ----------------------------------------------------------------------------
// Strip_Update_Entries —— 每帧从真实工厂同步 cameo 状态（C2/C6 的数据源）。
//
// asm: StripClass::Update 对每个图标做三件事：
//   1) 重新解析类型并按 (abstractID, Naval, BuildCat) 取本房产线 —— 工厂可能
//      在建造过程中才上线（兵营刚造好），所以不能只在填充时取一次；
//   2) 有产线：Status = 建造中(1) / 被挂起(2)，Progress = 工厂进度；
//   3) 无产线且队列里有这个类型：Status 保持 0（排队中，画"待造"态）。
//
// 这里只读 FactoryClass（GetProgress / Is_Producing / IsOnHold / Has_Queued），
// 不改任何 House/Factory 成员。
// ----------------------------------------------------------------------------
void SidebarClass::Strip_Update_Entries()
{
    HouseClass* pHouse = HouseClass::Player;
    if (pHouse == nullptr || TabCameoList.Count <= 0)
        return;

    for (int32 i = 0; i < TabCameoList.Count; ++i)
    {
        CameoEntry& e = TabCameoList.Entries[i];

        TechnoTypeClass* pType = Fetch_Techno_Type(e.AbstractID, e.ItemIndex);
        if (pType == nullptr)
        {
            e.Factory = nullptr;
            e.Status  = 0;
            continue;
        }

        FactoryClass* pFactory = pHouse->Fetch_Factory(
            e.AbstractID, pType->Naval, e.BuildCat);
        e.Factory = pFactory;

        if (pFactory != nullptr)
        {
            if (pFactory->Is_Producing())
            {
                e.Status   = pFactory->IsOnHold() ? 2 : 1;
                e.Progress = pFactory->GetProgress();
            }
            else if (pFactory->IsCompleted())
            {
                e.Status   = 0;
                e.Progress = kProductionMaxBars;
            }
            else
            {
                e.Status   = 0;
                e.Progress = 0;
            }
        }
        else
        {
            // 无产线：仍在别的工厂队列里排队时保持"待造"，否则也归 0。
            e.Status   = 0;
            e.Progress = 0;
        }
    }
}
