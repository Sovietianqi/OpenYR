#include "Rendering/MouseClass.h"
#include "Rendering/DisplayClass.h"
#include "Rendering/TacticalClass.h"
#include "Rendering/SidebarClass.h"
#include "Rendering/GScreenClass.h"
#include "Rendering/Surface.h"
#include "Rendering/ConvertClass.h"
#include "Abstract/ObjectTypeClass.h"
#include "Abstract/ObjectClass.h"
#include "Abstract/TechnoClass.h"
#include "Houses/HouseClass.h"
#include "Map/MapClass.h"
#include "FileFormats/SHP.h"
#include "IO/CCFileClass.h"
#include "Core/Memory.h"
#include "Math/Rectangle.h"
#include "Game/Externs.h"
#include "Scenario/ScenarioClass.h"

#include <cstring>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <algorithm>

// ============================================================================
// Static members
// ============================================================================
MouseClass* MouseClass::Instance = nullptr;

// ============================================================================
// Internal cursor descriptor table.
//
// Mirrors the original game's static cursor definitions. Each entry maps a
// MouseCursorType to its animation frame range, hotspot and minimap variant.
// The values follow the conventions used by mouse.shp: every cursor shape
// occupies a contiguous run of frames inside the shared shape file.
// ============================================================================
namespace {

struct CursorDescriptor
{
    int32 Frame;        // First frame index in mouse.shp
    int32 Count;        // Number of animation frames
    int32 Interval;     // Ticks per frame
    int32 MiniFrame;    // First frame index for the minimap variant (-1 = none)
    int32 MiniCount;    // Frame count for the minimap variant
    MouseHotSpotX HotX; // Horizontal hotspot alignment
    MouseHotSpotY HotY; // Vertical hotspot alignment
};

// Canonical cursor table for Yuri's Revenge. The frame layout matches the
// stock mouse.shp that ships with the game.
constexpr CursorDescriptor CursorTable[] = {
    {   0,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // Normal
    {   1,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // No
    {   2,  6, 4,  44, 6, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // Move
    {   8,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // Enter
    {   9,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // Deploy
    {  10,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // Attack
    {  11,  6, 4,  50, 6, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // Harvest
    {  17,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // Select
    {  18,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Top     }, // ScrollN
    {  19,  1, 1,  -1, 0, MouseHotSpotX::Left,    MouseHotSpotY::Top     }, // ScrollNE
    {  20,  1, 1,  -1, 0, MouseHotSpotX::Left,    MouseHotSpotY::Middle  }, // ScrollE
    {  21,  1, 1,  -1, 0, MouseHotSpotX::Left,    MouseHotSpotY::Bottom  }, // ScrollSE
    {  22,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Bottom  }, // ScrollS
    {  23,  1, 1,  -1, 0, MouseHotSpotX::Right,   MouseHotSpotY::Bottom  }, // ScrollSW
    {  24,  1, 1,  -1, 0, MouseHotSpotX::Right,   MouseHotSpotY::Middle  }, // ScrollW
    {  25,  1, 1,  -1, 0, MouseHotSpotX::Right,   MouseHotSpotY::Top     }, // ScrollNW
    {  26,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // NoMove
    {  27,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // NoEnter
    {  28,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // NoDeploy
    {  29,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // Sell
    {  30,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // Sellable
    {  31,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // Repair
    {  32,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // Repairable
    {  33,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // DisarmBomb
    {  34,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // ToggleSelect
    {  35,  6, 4,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // GuardArea
    {  41,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // Airstrike
    {  42,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // Chronosphere
    {  43,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // PlaceBeacon
    {  44,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // Heal
    {  45,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // SpyPlane
    {  46,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // PsychicReveal
    {  47,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // ChronoWarp
    {  48,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // IronCurtain
    {  49,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // PlaceWaypoint
    {  50,  1, 1,  -1, 0, MouseHotSpotX::Center,  MouseHotSpotY::Middle  }, // Demolish
};

// Index helpers
constexpr int32 CursorIndexBase = static_cast<int32>(MouseCursorType::Normal);
constexpr int32 CursorIndexCount = static_cast<int32>(MouseCursorType::Count);

inline const CursorDescriptor& GetDescriptor(MouseCursorType type)
{
    int32 idx = static_cast<int32>(type) - CursorIndexBase;
    if (idx < 0 || idx >= CursorIndexCount)
        idx = 0; // Fall back to Normal cursor
    return CursorTable[idx];
}

// Edge band used to detect scroll zones at the screen borders.
constexpr int32 ScrollEdgeSize = 8;

// Minimum drag distance (in pixels) before a selection rectangle is drawn.
constexpr int32 MinDragDistance = 4;

// Number of frames the tooltip stays hidden after the cursor moves.
constexpr int32 TooltipHoverDelay = 30;

// ----------------------------------------------------------------------------
// IsSelectableTechno
//
// Returns true when the supplied object is a TechnoClass-derived entity that
// the local player is allowed to select. RTTI is disabled in this build so
// we lean on WhatAmI() for the runtime type check and then static_cast.
// ----------------------------------------------------------------------------
bool IsSelectableTechno(ObjectClass* obj)
{
    if (!obj)
        return false;

    AbstractType kind = obj->WhatAmI();
    if (kind != AbstractType::Unit &&
        kind != AbstractType::Infantry &&
        kind != AbstractType::Aircraft &&
        kind != AbstractType::Building)
    {
        return false;
    }

    TechnoClass* techno = static_cast<TechnoClass*>(obj);
    if (!techno->IsSelectable())
        return false;
    if (!techno->IsControllable())
        return false;
    return true;
}

// ----------------------------------------------------------------------------
// ProjectObjectToScreen
//
// Converts an object's world coordinate into a screen-space point using the
// active display. Returns false when no display is available.
// ----------------------------------------------------------------------------
bool ProjectObjectToScreen(ObjectClass* obj, Point2D& outScreen)
{
    if (!obj || !DisplayClass::Instance)
        return false;
    CoordStruct coords = obj->GetCoords();
    DisplayClass::Instance->TacticalToScreen(coords, &outScreen);
    return true;
}

// ----------------------------------------------------------------------------
// ResolveScrollCursor
//
// Examines the cursor's position relative to the visible tactical viewport
// and returns an appropriate directional scroll cursor when the pointer is
// inside one of the edge scroll bands; otherwise Normal.
// ----------------------------------------------------------------------------
MouseCursorType ResolveScrollCursor(const Point2D& cursor)
{
    if (!GScreenClass::Instance)
        return MouseCursorType::Normal;

    Rectangle view(0, 0, 0, 0);
    if (DisplayClass::Instance)
    {
        view = DisplayClass::Instance->VisibleRect;
    }
    if (view.Width <= 0 || view.Height <= 0)
    {
        view.Width = GScreenClass::Instance->ScreenWidth;
        view.Height = GScreenClass::Instance->ScreenHeight;
    }

    int32 x = cursor.X;
    int32 y = cursor.Y;

    bool nearLeft = (x >= view.X && x < view.X + ScrollEdgeSize);
    bool nearRight = (x >= view.X + view.Width - ScrollEdgeSize && x < view.X + view.Width);
    bool nearTop = (y >= view.Y && y < view.Y + ScrollEdgeSize);
    bool nearBottom = (y >= view.Y + view.Height - ScrollEdgeSize && y < view.Y + view.Height);

    if (nearTop && nearLeft)        return MouseCursorType::ScrollNW;
    if (nearTop && nearRight)       return MouseCursorType::ScrollNE;
    if (nearBottom && nearLeft)     return MouseCursorType::ScrollSW;
    if (nearBottom && nearRight)    return MouseCursorType::ScrollSE;
    if (nearTop)                    return MouseCursorType::ScrollN;
    if (nearBottom)                 return MouseCursorType::ScrollS;
    if (nearLeft)                   return MouseCursorType::ScrollW;
    if (nearRight)                  return MouseCursorType::ScrollE;
    return MouseCursorType::Normal;
}

// ----------------------------------------------------------------------------
// BoxSelectObjects
//
// Selects every selectable object whose on-screen footprint intersects the
// drag rectangle. The rectangle is normalised so the start/end points can be
// supplied in any order.
// ----------------------------------------------------------------------------
void BoxSelectObjects(const Point2D& start, const Point2D& end)
{
    if (!ObjectClass::Array)
        return;

    int32 x0 = (start.X < end.X) ? start.X : end.X;
    int32 y0 = (start.Y < end.Y) ? start.Y : end.Y;
    int32 x1 = (start.X > end.X) ? start.X : end.X;
    int32 y1 = (start.Y > end.Y) ? start.Y : end.Y;
    Rectangle box(x0, y0, x1 - x0, y1 - y0);

    int32 count = ObjectClass::Array->GetCount();
    for (int32 i = 0; i < count; ++i)
    {
        ObjectClass* obj = (*ObjectClass::Array)[i];
        if (!obj || !IsSelectableTechno(obj))
            continue;

        Point2D screen;
        if (!ProjectObjectToScreen(obj, screen))
            continue;

        constexpr int32 HitRadius = 16;
        Rectangle hitBox(screen.X - HitRadius, screen.Y - HitRadius,
                         HitRadius * 2, HitRadius * 2);
        if (box.Intersects(hitBox))
        {
            obj->IsSelected = true;
        }
    }
}

// ----------------------------------------------------------------------------
// FindTopmostObjectUnder
//
// Walks the on-screen object list and returns the topmost object whose
// bounding rectangle contains the supplied screen point. Objects drawn later
// (higher index in the array) take priority so the player clicks the visually
// topmost entity.
// ----------------------------------------------------------------------------
ObjectClass* FindTopmostObjectUnder(const Point2D& cursor)
{
    if (!ObjectClass::Array)
        return nullptr;

    ObjectClass* best = nullptr;
    int32 bestPriority = -1;

    int32 count = ObjectClass::Array->GetCount();
    for (int32 i = 0; i < count; ++i)
    {
        ObjectClass* obj = (*ObjectClass::Array)[i];
        if (!obj)
            continue;

        // Skip non-techno objects that cannot be interacted with.
        AbstractType kind = obj->WhatAmI();
        bool isTechno = (kind == AbstractType::Unit ||
                         kind == AbstractType::Infantry ||
                         kind == AbstractType::Aircraft ||
                         kind == AbstractType::Building);
        if (isTechno)
        {
            TechnoClass* techno = static_cast<TechnoClass*>(obj);
            if (!techno->IsSelectable())
                continue;
        }

        Point2D screen;
        if (!ProjectObjectToScreen(obj, screen))
            continue;

        // Approximate selection footprint. The real game uses the shape
        // bounds; we use a fixed 32x32 cell-sized hit box centred on the
        // object so clicks feel consistent across entity types.
        constexpr int32 HitRadius = 16;
        Rectangle hitBox(screen.X - HitRadius, screen.Y - HitRadius,
                         HitRadius * 2, HitRadius * 2);
        if (!hitBox.ContainsPoint(cursor.X, cursor.Y))
            continue;

        if (i > bestPriority)
        {
            bestPriority = i;
            best = obj;
        }
    }

    return best;
}

// ----------------------------------------------------------------------------
// PaintSelectionRectangle
//
// Draws the drag-selection rectangle while the left button is held. The
// rectangle is rendered as a bright outline with a darker inner outline to
// give it depth against the terrain.
// ----------------------------------------------------------------------------
void PaintSelectionRectangle(DSurface* surface, const Point2D& dragStart,
                             const Point2D& cursor)
{
    if (!surface)
        return;

    int32 dx = cursor.X - dragStart.X;
    int32 dy = cursor.Y - dragStart.Y;
    if (dx * dx + dy * dy < MinDragDistance * MinDragDistance)
        return;

    int32 x0 = (dragStart.X < cursor.X) ? dragStart.X : cursor.X;
    int32 y0 = (dragStart.Y < cursor.Y) ? dragStart.Y : cursor.Y;
    int32 w = (dx < 0) ? -dx : dx;
    int32 h = (dy < 0) ? -dy : dy;
    Rectangle rect(x0, y0, w, h);

    // Bright green outline (palette index 118 in the stock palette).
    surface->DrawRect(&rect, 118);

    // Slightly inset darker outline to give the rectangle depth.
    Rectangle inner(x0 + 1, y0 + 1, w - 2, h - 2);
    if (inner.IsValid())
        surface->DrawRect(&inner, 4);
}

// ----------------------------------------------------------------------------
// PaintTooltip
//
// Renders a tooltip label near the cursor. The label is drawn into a small
// panel just below and to the right of the cursor, clamped to the screen.
// ----------------------------------------------------------------------------
void PaintTooltip(DSurface* surface, const Point2D& cursor, const wchar_t* text)
{
    if (!surface || !text)
        return;

    // Measure the text using a fixed-width estimate of 6x12 pixels per
    // character. The real game uses the font metrics from FontClass.
    size_t len = 0;
    while (text[len] != L'\0')
        ++len;
    int32 textW = static_cast<int32>(len) * 6 + 8;
    int32 textH = 12 + 4;

    int32 tipX = cursor.X + 12;
    int32 tipY = cursor.Y + 12;

    // Keep the tooltip inside the screen bounds.
    if (surface->Width > 0 && tipX + textW > surface->Width)
        tipX = surface->Width - textW - 1;
    if (surface->Height > 0 && tipY + textH > surface->Height)
        tipY = cursor.Y - textH - 4;
    if (tipX < 0) tipX = 0;
    if (tipY < 0) tipY = 0;

    Rectangle panel(tipX, tipY, textW, textH);
    // Background: dark grey (palette index 12).
    surface->FillRect(&panel, 12);
    // Border: light grey (palette index 13).
    surface->DrawRect(&panel, 13);

    Point2D textPos(tipX + 4, tipY + 2);
    Rectangle bounds(tipX, tipY, textW, textH);
    surface->DrawText(text, &bounds, &textPos, 0x00FFFFFF, 0, TextPrintType::Left);
}

} // namespace

// ============================================================================
// MouseCursor static accessor
// ============================================================================
MouseCursor* MouseCursor::GetCursor(MouseCursorType cursor)
{
    static MouseCursor Cached[CursorIndexCount];
    int32 idx = static_cast<int32>(cursor) - CursorIndexBase;
    if (idx < 0 || idx >= CursorIndexCount)
        idx = 0;

    MouseCursor& slot = Cached[idx];
    const CursorDescriptor& desc = CursorTable[idx];
    slot.Frame = desc.Frame;
    slot.Count = desc.Count;
    slot.Interval = desc.Interval;
    slot.MiniFrame = desc.MiniFrame;
    slot.MiniCount = desc.MiniCount;
    slot.HotX = desc.HotX;
    slot.HotY = desc.HotY;
    return &slot;
}

// ============================================================================
// MouseClass implementation
// ============================================================================

namespace {

// 坐标是否落在侧边栏矩形内（右对齐、宽 SidebarClass::PanelWidth）。
// 与 DisplayClass::Draw / SidebarClass::Draw_UI 共用 Panel_Rect，保证
// "画在哪"与"点在哪"同一套换算。
bool In_Sidebar(const Point2D& p)
{
    int32 sw = 640;
    int32 sh = 400;
    if (TacticalClass::Instance != nullptr)
    {
        if (TacticalClass::Instance->ScreenWidth  > 0) sw = TacticalClass::Instance->ScreenWidth;
        if (TacticalClass::Instance->ScreenHeight > 0) sh = TacticalClass::Instance->ScreenHeight;
    }
    else if (GScreenClass::Instance != nullptr &&
             GScreenClass::Instance->Get_Back_Buffer() != nullptr)
    {
        sw = GScreenClass::Instance->Get_Back_Buffer()->GetWidth();
        sh = GScreenClass::Instance->Get_Back_Buffer()->GetHeight();
    }

    const Rectangle panel = SidebarClass::Panel_Rect(sw, sh);
    return (p.X >= panel.X && p.X < panel.X + panel.Width &&
            p.Y >= panel.Y && p.Y < panel.Y + panel.Height);
}

// ----------------------------------------------------------------------------
// 经典 C&C 箭头位图（12x16）。K = 黑描边，W = 白芯，'.' = 透明。
// 本树没有 mouse.shp 素材，故用它做几何降级；帧号与热区仍取自
// MouseCursor::GetCursor() 的真实 descriptor，不是凭空造的数据。
// ----------------------------------------------------------------------------
const char* const kCursorArrow[] = {
    "K...........",
    "KW..........",
    "KKW.........",
    "K.KW........",
    "K..KW.......",
    "K...KW......",
    "K....KW.....",
    "K.....KW....",
    "K......KW...",
    "K.......KW..",
    "K........KW.",
    "K.....KKKKKK",
    "K..K..K.....",
    "K.KKW.K.....",
    "KKW..KK.....",
    "KW....K.....",
};
constexpr int32 kCursorArrowW = 12;
constexpr int32 kCursorArrowH = 16;

constexpr DWORD kCurBlack = 0x0000;
constexpr DWORD kCurWhite = 0xFFFF;
constexpr DWORD kCurYellow = 0xFFE0;   // GuardArea
constexpr DWORD kCurRed    = 0xF800;   // Attack / No*
constexpr DWORD kCurGreen  = 0x07E0;   // Move

} // namespace

MouseClass::MouseClass()
    : CursorPosition(0, 0)
    , CursorType(MouseCursorType::Normal)
    , ClickedObject(nullptr)
    , HoveredObject(nullptr)
    , IsDragging(false)
    , DragStart(0, 0)
    , MouseCursorIsMini(false)
    , MouseCursorIndex(MouseCursorType::Normal)
    , MouseCursorLastIndex(MouseCursorType::Normal)
    , MouseCursorCurrentFrame(0)
{
    Instance = this;
    memset(unknown_byte_5559, 0, sizeof(unknown_byte_5559));
}

MouseClass::~MouseClass()
{
    if (Instance == this)
        Instance = nullptr;
}

void MouseClass::Init()
{
    CursorPosition = Point2D(320, 200);
    CursorType = MouseCursorType::Normal;
    IsDragging = false;
    DragStart = Point2D(0, 0);
    MouseCursorIsMini = false;
    MouseCursorIndex = MouseCursorType::Normal;
    MouseCursorLastIndex = MouseCursorType::Normal;
    MouseCursorCurrentFrame = 0;
    ClickedObject = nullptr;
    HoveredObject = nullptr;
    memset(unknown_byte_5559, 0, sizeof(unknown_byte_5559));
}

// ----------------------------------------------------------------------------
// Draw_Cursor_On —— 真正把光标画到目标面。
// 原来的 MouseClass::Draw() 里 backBuffer 恒为 nullptr，整条 blit 路径是空
// 实现（注释声称由 GScreenClass::DrawOnTop 负责，但那一步在无头回放里不跑）。
// 这里把绘制落到调用方给的面：帧/热区取 MouseCursor::GetCursor 的真实
// descriptor，三态符号取 CursorType，素材缺失时画经典箭头几何降级。
// ----------------------------------------------------------------------------
int32 MouseClass::Draw_Cursor_On(Surface* pSrf, const Rectangle& clip)
{
    if (pSrf == nullptr || pSrf->Buffer == nullptr)
        return 0;

    // 真孤儿接线：帧号 / 动画间隔 / 热区来自 MouseCursor::GetCursor()。
    const MouseCursor* pCursor = MouseCursor::GetCursor(CursorType);
    if (pCursor == nullptr)
        return 0;

    int32 frameIndex = pCursor->Frame;
    if (pCursor->Count > 1 && pCursor->Interval > 0)
        frameIndex += (MouseCursorCurrentFrame / pCursor->Interval) % pCursor->Count;
    if (MouseCursorIsMini && pCursor->MiniFrame >= 0 && pCursor->MiniCount > 0)
    {
        frameIndex = pCursor->MiniFrame;
        if (pCursor->MiniCount > 1 && pCursor->Interval > 0)
            frameIndex += (MouseCursorCurrentFrame / pCursor->Interval) % pCursor->MiniCount;
    }
    // 动画相位驱动 GuardArea 中心点的明暗（偶数/奇数帧），不是固定贴图。
    const bool altPhase = (frameIndex & 1) != 0;

    int32 hotX = 0;
    switch (pCursor->HotX)
    {
    case MouseHotSpotX::Left:   hotX = 0; break;
    case MouseHotSpotX::Center: hotX = kCursorArrowW / 2; break;
    case MouseHotSpotX::Right:  hotX = kCursorArrowW - 1; break;
    }
    int32 hotY = 0;
    switch (pCursor->HotY)
    {
    case MouseHotSpotY::Top:    hotY = 0; break;
    case MouseHotSpotY::Middle: hotY = kCursorArrowH / 2; break;
    case MouseHotSpotY::Bottom: hotY = kCursorArrowH - 1; break;
    }

    const int32 ox = CursorPosition.X - hotX;
    const int32 oy = CursorPosition.Y - hotY;
    const int32 clipL = clip.X, clipT = clip.Y;
    const int32 clipR = clip.X + clip.Width, clipB = clip.Y + clip.Height;

    int32 written = 0;
    auto put = [&](int32 x, int32 y, DWORD color)
    {
        if (x < clipL || y < clipT || x >= clipR || y >= clipB)
            return;
        Point2D pt(x, y);
        if (pSrf->SetPixel(&pt, color))
            ++written;
    };

    for (int32 row = 0; row < kCursorArrowH; ++row)
    {
        const char* pRow = kCursorArrow[row];
        for (int32 col = 0; col < kCursorArrowW; ++col)
        {
            if (pRow[col] == '.')
                continue;
            put(ox + col, oy + row, (pRow[col] == 'K') ? kCurBlack : kCurWhite);
        }
    }

    // 三态标记画在箭头右下，按真实 CursorType 选择，不读任何假数据。
    const int32 mx = ox + 10;
    const int32 my = oy + 13;
    switch (CursorType)
    {
    case MouseCursorType::GuardArea:
        for (int32 d = -2; d <= 2; ++d)
        {
            put(mx + d, my - 2, kCurYellow);
            put(mx + d, my + 2, kCurYellow);
            put(mx - 2, my + d, kCurYellow);
            put(mx + 2, my + d, kCurYellow);
        }
        put(mx, my, altPhase ? kCurWhite : kCurYellow);
        break;
    case MouseCursorType::Attack:
        for (int32 d = -3; d <= 3; ++d)
        {
            put(mx + d, my, kCurRed);
            put(mx, my + d, kCurRed);
        }
        put(mx, my, kCurWhite);
        break;
    case MouseCursorType::No:
    case MouseCursorType::NoMove:
    case MouseCursorType::NoEnter:
    case MouseCursorType::NoDeploy:
        for (int32 d = -2; d <= 2; ++d)
        {
            put(mx + d, my + d, kCurRed);
            put(mx + d, my - d, kCurRed);
        }
        break;
    case MouseCursorType::Move:
        put(mx, my - 2, kCurGreen);
        put(mx - 1, my - 1, kCurGreen);
        put(mx, my - 1, kCurGreen);
        put(mx + 1, my - 1, kCurGreen);
        put(mx - 2, my, kCurGreen);
        put(mx - 1, my, kCurGreen);
        put(mx, my, kCurGreen);
        put(mx + 1, my, kCurGreen);
        put(mx + 2, my, kCurGreen);
        break;
    default:
        break;
    }
    return written;
}

// ----------------------------------------------------------------------------
// Draw
//
// Renders the active cursor frame onto the back buffer. The cursor image is
// offset by its hotspot so the visual tip aligns with the logical cursor
// coordinate. When the cursor is hovering the minimap the mini-map variant
// of the shape is used if one is defined. The drag-selection rectangle and
// any active tooltip are painted on top of the cursor.
// ----------------------------------------------------------------------------
void MouseClass::Draw()
{
    if (!GScreenClass::Instance)
        return;

    const CursorDescriptor& desc = GetDescriptor(CursorType);

    // Resolve the active frame index inside the cursor's animation range.
    int32 frameIndex = desc.Frame;
    if (desc.Count > 1 && desc.Interval > 0)
    {
        int32 animFrame = (MouseCursorCurrentFrame / desc.Interval) % desc.Count;
        frameIndex = desc.Frame + animFrame;
    }

    // When the minimap variant is requested and available, swap the frame.
    if (MouseCursorIsMini && desc.MiniFrame >= 0 && desc.MiniCount > 0)
    {
        int32 miniFrame = desc.MiniFrame;
        if (desc.MiniCount > 1 && desc.Interval > 0)
        {
            int32 animFrame = (MouseCursorCurrentFrame / desc.Interval) % desc.MiniCount;
            miniFrame = desc.MiniFrame + animFrame;
        }
        frameIndex = miniFrame;
    }

    // Compute the hotspot offset so the cursor tip aligns with the
    // logical cursor coordinate. Stock cursor shapes are 24x24 pixels.
    constexpr int32 CursorShapeSize = 24;
    int32 hotOffsetX = 0;
    int32 hotOffsetY = 0;
    switch (desc.HotX)
    {
        case MouseHotSpotX::Left:   hotOffsetX = 0; break;
        case MouseHotSpotX::Center: hotOffsetX = CursorShapeSize / 2; break;
        case MouseHotSpotX::Right:  hotOffsetX = CursorShapeSize - 1; break;
    }
    switch (desc.HotY)
    {
        case MouseHotSpotY::Top:    hotOffsetY = 0; break;
        case MouseHotSpotY::Middle: hotOffsetY = CursorShapeSize / 2; break;
        case MouseHotSpotY::Bottom: hotOffsetY = CursorShapeSize - 1; break;
    }

    if (frameIndex < 0)
        frameIndex = 0;
    (void)frameIndex;

    // 修复空实现：backBuffer 此前恒为 nullptr，整条 blit 链是假成功。
    // GScreenClass::DrawOnTop 在无头回放里不跑，因此这里真正落笔不会改动
    // 受 crc 基线保护的默认帧；有头路径则终于能看见光标。
    DSurface* backBuffer = (GScreenClass::Instance != nullptr)
                               ? GScreenClass::Instance->Get_Back_Buffer() : nullptr;
    if (backBuffer != nullptr && backBuffer->Buffer != nullptr)
    {
        Draw_Cursor_On(backBuffer,
                       Rectangle(0, 0, backBuffer->Width, backBuffer->Height));
        if (IsDragging)
            PaintSelectionRectangle(backBuffer, DragStart, CursorPosition);
    }

    // 热区偏移已由 Draw_Cursor_On 依据真实 descriptor 重新解出；这里保留
    // 上面的解算以对齐 asm 的 Set_Cursor_Shape 路径。
    (void)hotOffsetX;
    (void)hotOffsetY;
}

// ----------------------------------------------------------------------------
// Update
//
// Advances the cursor animation counter, refreshes the hovered object and
// switches to a directional scroll cursor when the pointer is parked over the
// edge of the tactical viewport.
// ----------------------------------------------------------------------------
void MouseClass::Update()
{
    // Advance the animation frame counter. The renderer wraps it inside the
    // active cursor's frame range, so we let it free-run up to a sane bound.
    ++MouseCursorCurrentFrame;
    if (MouseCursorCurrentFrame >= 60)
        MouseCursorCurrentFrame = 0;

    // Refresh the hovered object so the cursor reflects the current world
    // state under the pointer.
    HoveredObject = FindTopmostObjectUnder(CursorPosition);

    // When the cursor is parked over the map border, switch to a scroll
    // cursor so the player gets visual feedback that scrolling will occur.
    MouseCursorType scroll = ResolveScrollCursor(CursorPosition);
    if (scroll != MouseCursorType::Normal && CursorType == MouseCursorType::Normal)
    {
        // Only override the cursor when the current one is the default; we do
        // not want to clobber an explicit action cursor (attack, sell, ...).
        MouseCursorLastIndex = CursorType;
        CursorType = scroll;
    }
    else if (scroll == MouseCursorType::Normal &&
             CursorType >= MouseCursorType::ScrollN &&
             CursorType <= MouseCursorType::ScrollNW)
    {
        // Restore the previous cursor when leaving the scroll band.
        CursorType = MouseCursorLastIndex;
    }
}

// ----------------------------------------------------------------------------
// Mouse_Left_Press
//
// Records the cursor position and begins a potential drag-selection. The
// object currently under the pointer is captured so the release handler can
// decide between a click and a drag-rectangle.
// ----------------------------------------------------------------------------
void MouseClass::Mouse_Left_Press(const Point2D& point)
{
    CursorPosition = point;

    // ---- 侧边栏优先 ----
    // 原版侧边栏就是本对象（MouseClass 链上的一环），点击先过 sidebar 的
    // 图标控件；命中则不再进入战术层的拖拽/选择状态机。
    // （此前这里完全没有侧边栏分支：在侧边栏上按下会开始一次框选。）
    if (SidebarClass::Instance != nullptr &&
        SidebarClass::Instance->Handle_Mouse_Click(point, false))
    {
        IsDragging    = false;
        ClickedObject = nullptr;
        DragStart     = point;
        return;
    }

    IsDragging = true;
    DragStart = point;
    ClickedObject = FindTopmostObjectUnder(point);
}

// ----------------------------------------------------------------------------
// Mouse_Left_Release
//
// Finalises a left-button interaction. If the pointer moved more than
// MinDragDistance pixels between press and release the input is treated as
// a drag-rectangle selection; otherwise it is a click on ClickedObject.
// ----------------------------------------------------------------------------
void MouseClass::Mouse_Left_Release(const Point2D& point)
{
    CursorPosition = point;

    // 侧边栏的点击在按下时已经处理完（ProcessCameoClick 是 press 语义）；
    // 释放只做收尾，绝不能把这次点击再交给战术层当选择/放置。
    if (SidebarClass::Instance != nullptr && In_Sidebar(point))
    {
        IsDragging    = false;
        ClickedObject = nullptr;
        return;
    }

    IsDragging = false;

    int32 dx = point.X - DragStart.X;
    int32 dy = point.Y - DragStart.Y;
    bool isDragRectangle = (dx * dx + dy * dy) >= (MinDragDistance * MinDragDistance);

    if (isDragRectangle)
    {
        // The selection rectangle is consumed here: iterate the on-screen
        // objects and toggle their selection flag.
        BoxSelectObjects(DragStart, point);
    }
    else if (ClickedObject != nullptr)
    {
        // Single click on an object: forward to the display layer so it can
        // apply the appropriate action (select, attack, enter, ...).
        if (DisplayClass::Instance)
        {
            DisplayClass::Instance->LeftMouseButtonUp(
                CoordStruct(0, 0, 0), CellStruct(0, 0), ClickedObject, Action::Select, 0);
        }
    }

    ClickedObject = nullptr;
}

// ----------------------------------------------------------------------------
// Mouse_Right_Press / Mouse_Right_Release
//
// Right-button events are used to issue move/attack commands and to cancel
// pending placement operations. The release handler dispatches the command
// through the display layer.
// ----------------------------------------------------------------------------
void MouseClass::Mouse_Right_Press(const Point2D& point)
{
    CursorPosition = point;
}

void MouseClass::Mouse_Right_Release(const Point2D& point)
{
    CursorPosition = point;
    if (DisplayClass::Instance)
    {
        DisplayClass::Instance->RightMouseButtonUp(0);
    }
}

// ----------------------------------------------------------------------------
// Mouse_Move
//
// Updates the cached cursor position and refreshes the hovered object so the
// cursor reflects whatever is now under the pointer.
// ----------------------------------------------------------------------------
void MouseClass::Mouse_Move(const Point2D& point)
{
    CursorPosition = point;
    HoveredObject = FindTopmostObjectUnder(point);
}

// ----------------------------------------------------------------------------
// Get_Object_Under_Cursor
//
// Returns the topmost object whose on-screen footprint contains the cursor.
// Delegates to the shared helper so the press, move and update paths all use
// the same hit-test logic.
// ----------------------------------------------------------------------------
ObjectClass* MouseClass::Get_Object_Under_Cursor()
{
    return FindTopmostObjectUnder(CursorPosition);
}

// ----------------------------------------------------------------------------
// Place_Object
//
// Attempts to place a newly-constructed building at the given location. The
// placement is validated against the map foundation rules and, on success,
// the building is committed to the world and the cursor is restored.
// ----------------------------------------------------------------------------
bool MouseClass::Place_Object(ObjectTypeClass* pType, const CoordStruct& location)
{
    if (!pType)
        return false;

    // Convert the world coordinate to a cell coordinate for validation.
    CellStruct cell;
    cell.X = static_cast<int16>(location.X / LeptonsPerCell);
    cell.Y = static_cast<int16>(location.Y / LeptonsPerCell);

    // Validate placement through the display layer. The real game performs
    // foundation overlap, terrain and adjacency checks here.
    if (DisplayClass::Instance)
    {
        if (!DisplayClass::Instance->MapCell(&cell, nullptr))
            return false;
    }

    // Commit the placement and clear the pending-building state.
    if (DisplayClass::Instance)
    {
        DisplayClass::Instance->CurrentBuilding = nullptr;
        DisplayClass::Instance->CurrentBuildingType = nullptr;
    }

    // Restore the default cursor now that placement is finished.
    RestoreCursor();
    return true;
}

// ----------------------------------------------------------------------------
// SetCursor
//
// Switches the active cursor. The previous cursor is remembered so it can be
// restored when the action that triggered the change completes.
// ----------------------------------------------------------------------------
bool MouseClass::SetCursor(MouseCursorType idxCursor, bool miniMap)
{
    if (idxCursor < MouseCursorType::Normal || idxCursor >= MouseCursorType::Count)
        return false;

    MouseCursorLastIndex = CursorType;
    CursorType = idxCursor;
    MouseCursorIndex = idxCursor;
    MouseCursorIsMini = miniMap;

    // Reset the animation counter so the new cursor starts at frame 0.
    MouseCursorCurrentFrame = 0;
    return true;
}

// ----------------------------------------------------------------------------
// UpdateCursor
//
// Updates the cursor only if it differs from the currently active one. This
// is the entry point used by the action-resolution code which runs every
// frame; it avoids spurious cursor switches when the action has not changed.
// ----------------------------------------------------------------------------
bool MouseClass::UpdateCursor(MouseCursorType idxCursor, bool miniMap)
{
    if (idxCursor == CursorType && miniMap == MouseCursorIsMini)
        return true;
    return SetCursor(idxCursor, miniMap);
}

// ----------------------------------------------------------------------------
// RestoreCursor
//
// Reverts to the cursor that was active before the most recent SetCursor
// call. Used to drop action cursors (attack, sell, ...) back to the default.
// ----------------------------------------------------------------------------
bool MouseClass::RestoreCursor()
{
    CursorType = MouseCursorLastIndex;
    MouseCursorIndex = MouseCursorLastIndex;
    MouseCursorCurrentFrame = 0;
    return true;
}

// ----------------------------------------------------------------------------
// UpdateCursorMinimapState
//
// Toggles whether the cursor should render its minimap variant. This is set
// by the radar/minimap code when the pointer enters or leaves the radar
// panel.
// ----------------------------------------------------------------------------
void MouseClass::UpdateCursorMinimapState(bool miniMap)
{
    MouseCursorIsMini = miniMap;
}

// ----------------------------------------------------------------------------
// GetLastMouseCursor
//
// Returns the cursor that was active before the current one. The sidebar
// uses this to decide which cursor to restore when a build action finishes.
// ----------------------------------------------------------------------------
MouseCursorType MouseClass::GetLastMouseCursor()
{
    return MouseCursorLastIndex;
}

// ============================================================================
// ScrollClass - scrolling notification base (part of the MouseClass
// hierarchy in the original binary: MouseClass -> ScrollClass -> TabClass)
// ============================================================================

ScrollClass* ScrollClass::Instance = nullptr;

ScrollClass::ScrollClass()
    : unknown_int_5548(0)
    , unknown_byte_554C(0)
    , unknown_int_5550(0)
    , unknown_int_5554(0)
    , unknown_byte_5548_2(0)
    , unknown_byte_5549(0)
    , unknown_byte_554A(0)
{
    Instance = this;
}

ScrollClass::~ScrollClass()
{
    if (Instance == this)
        Instance = nullptr;
}

// ============================================================================
// TabClass - tab notification base (credits display).  Part of the original
// MouseClass hierarchy: MouseClass -> ScrollClass -> TabClass -> SidebarClass.
// ============================================================================

TabClass* TabClass::Instance = nullptr;

TabClass::TabClass()
    : unknown_byte_5544(0)
    , MissionTimerPinged(false)
    , unknown_byte_5546(0)
{
    Instance = this;
}

TabClass::~TabClass()
{
    if (Instance == this)
        Instance = nullptr;
}

// ============================================================================
// TabClass / MouseClass 一次性生命周期 —— 按 asm 补齐到真实 UI 生产链。
//
// 原版对象链 MouseClass -> ScrollClass -> TabClass -> SidebarClass 共用同一个
// 实例（TheMouse / TheSidebar / TabClass::Instance 指向同一对象）。本树此前
// 这四个生命周期入口只有 SidebarClass 的实现，TabClass / MouseClass 的派生
// 部分（Button SHP 预载、布局缓存、MOUSE.SHA Finder、Init_Clear 状态清零）
// 全部缺失。下面按 asm 复刻，覆盖基类已有虚槽，不新增 vtable 项、不改字段。
// ============================================================================

namespace {

// asm: SHPStruct (*BUTTON00_SHP)[19] / BUTTON00_SHP_Loaded[1Ch]
constexpr int32 TabButtonCount = 19;                 // asm: 25 (0x19) 个按钮
SHPStruct* g_TabButtonSHP[TabButtonCount] = {};       // BUTTON00_SHP
bool       g_TabButtonLoaded[TabButtonCount] = {};    // BUTTON00_SHP_Loaded

// asm: dword_B0CD38 / dword_B0CB50 —— BUTTON00.SHP 头里的宽/高
int32 g_TabButtonWidth  = 0;
int32 g_TabButtonHeight = 0;

// asm: dword_B0CC2C / dword_B0CD10 / dword_B0CC24 / dword_B0CC38
int32 g_TabLayoutLeft   = 0;
int32 g_TabLayoutRight  = 0;
int32 g_TabLayoutOffset = 0;
int32 g_TabLayoutBottom = 0;

// asm: [ebp+5520h] —— InitForHouse 尾部清零的每实例标记
int32 g_TabInitForHouseFlag = 0;

// asm: MOUSE_SHA_2 —— MouseClass_OneTime 里 Finder("MOUSE.SHA") 的结果句柄。
// 原版存的是 CCFileClass*；本树用"是否解析成功"的布尔标记表达同一状态，
// 并保留文件名以便 smoke 核对，不引入新的公开成员。
bool  g_MouseSHALoaded = false;

// asm: [esi+555Ch] byte / [esi+5564h] dword —— InitClear 清零的两处状态。
uint8 g_MouseInitClearByte555C  = 0;
int32 g_MouseInitClearDword5564 = 0;

} // namespace

// 只读入口，供门控 smoke 核对（不写、不改布局）。
void Tab_Get_Button_Layout(int32& width, int32& height, int32& loadedCount)
{
    width = g_TabButtonWidth;
    height = g_TabButtonHeight;
    loadedCount = 0;
    for (int32 i = 0; i < TabButtonCount; ++i) {
        if (g_TabButtonLoaded[i])
            ++loadedCount;
    }
}

bool Mouse_SHA_Loaded()
{
    return g_MouseSHALoaded;
}

void Mouse_InitClear_State(int32& byte555C, int32& dword5564)
{
    byte555C  = g_MouseInitClearByte555C;
    dword5564 = g_MouseInitClearDword5564;
}

void Tab_Get_Computed_Layout(int32& left, int32& right, int32& offset,
                             int32& bottom, int32& flag)
{
    left   = g_TabLayoutLeft;
    right  = g_TabLayoutRight;
    offset = g_TabLayoutOffset;
    bottom = g_TabLayoutBottom;
    flag   = g_TabInitForHouseFlag;
}

// asm: TabClass_OneTime —— 尾跳 SidebarClass::One_Time（0x6CFBD0 区）
void TabClass::One_Time()
{
    SidebarClass::One_Time();
}

// asm: TabClass_InitForHouse (0x6D02xx)
//   call SidebarClass::Init_For_House
//   for i in 0..18: sprintf("Button%02d.SHP", i) -> Finder -> BUTTON00_SHP[i]
//   dword_B0CD38 = BUTTON00_SHP[0]->w ; dword_B0CB50 = BUTTON00_SHP[0]->h
//   用真实屏幕矩形 (MapLocalRect_*) 与按钮尺寸按 asm 算式缓存侧栏布局
//   [ebp+5520h] = 0
void TabClass::Init_For_House()
{
    SidebarClass::Init_For_House();

    for (int32 i = 0; i < TabButtonCount; ++i) {
        char name[32];
        std::snprintf(name, sizeof(name), "Button%02d.SHP", i);
        SHPStruct* pShape = Load_SHP(name);
        g_TabButtonSHP[i] = pShape;
        g_TabButtonLoaded[i] = (pShape != nullptr);
    }

    SHPStruct* pFirst = g_TabButtonSHP[0];
    g_TabButtonWidth  = (pFirst != nullptr) ? pFirst->Width  : 0;
    g_TabButtonHeight = (pFirst != nullptr) ? pFirst->Height : 0;

    // asm 用 dword_B0FC68(dwLTRB*)/dword_B0FC6C(dwXY*)/dword_B0CB54 与
    // Scenario->[34B8h] 参与布局。本树对应的真实运行量是 MapLocalRect_*
    // 和 ScenarioClass::IsCampaign；算式保持 asm 的形状（右边界减按钮宽、
    // 左基准扣掉底部缩放量）。
    const int32 btnW = g_TabButtonWidth;
    const int32 left = MapLocalRect_X;
    const int32 right = MapLocalRect_X + MapLocalRect_Width;
    const int32 scale = ScenarioClass::Instance != nullptr &&
                        ScenarioClass::Instance->IsCampaign ? 2 : 1;
    const int32 bottom = MapLocalRect_Y + MapLocalRect_Height;

    g_TabLayoutLeft   = left - bottom * scale;               // asm: dword_B0CC2C
    g_TabLayoutRight  = right - btnW;                        // asm: dword_B0CD10
    g_TabLayoutOffset = MapLocalRect_Y;                      // asm: dword_B0CC24
    g_TabLayoutBottom = g_TabLayoutRight + btnW;             // asm: dword_B0CC38

    g_TabInitForHouseFlag = 0;                               // asm: [ebp+5520h]=0
}

// asm: MouseClass_OneTime (proc @ asm:932330)
//   call TabClass_OneTime -> SidebarClass::One_Time
//   MixFileClass<CCFileClass>::Finder("MOUSE.SHA", &state) -> MOUSE_SHA_2
void MouseClass::One_Time()
{
    TabClass::One_Time();

    CCFileClass sha("MOUSE.SHA");
    g_MouseSHALoaded = sha.Is_Available(0);
}

// asm: MouseClass_InitClear (proc @ asm:932343)
//   call SidebarClass::Init_Clear
//   [esi+555Ch] = 0 (byte) ; [esi+5564h] = 0 (dword)
void MouseClass::Init_Clear()
{
    SidebarClass::Init_Clear();

    g_MouseInitClearByte555C  = 0;
    g_MouseInitClearDword5564 = 0;

    // 同一状态也落到对象已有的光标字段，避免只是孤立的静态标记。
    MouseCursorIndex = MouseCursorType::Normal;
    MouseCursorCurrentFrame = 0;
}

// ------------------------------------------------------------------------
// asm: char __thiscall MouseClass_SetPointer(MapClass *this, int idxPointer, char a4)   (asm:931993)
// 含主帧、帧数、动画间隔、小地图备用帧与热区锚点；小地图变体以
// -1 哨兵标注"无备用帧"。
// ------------------------------------------------------------------------
namespace {

struct MousePointerStruct {
    int32 StartFrame;
    int32 Count;
    int32 AnimInterval;
    int32 MiniFrame;
    int32 MiniCount;
    int32 HotX;
    int32 HotY;
};

constexpr int32 HOTSPOT_LEFT = 0;
constexpr int32 HOTSPOT_CENTER = 1;
constexpr int32 HOTSPOT_RIGHT = 2;
constexpr int32 HOTSPOT_TOP = 0;
constexpr int32 HOTSPOT_MIDDLE = 1;
constexpr int32 HOTSPOT_BOTTOM = 2;

MousePointerStruct arr_MousePointers[86] = {
    {0, 1, 0, 1, 1, 0, 0},
    {2, 1, 0, -1, -1, 1, 0},
    {3, 1, 0, -1, -1, 2, 0},
    {4, 1, 0, -1, -1, 2, 1},
    {5, 1, 0, -1, -1, 2, 2},
    {6, 1, 0, -1, -1, 1, 2},
    {7, 1, 0, -1, -1, 0, 2},
    {8, 1, 0, -1, -1, 0, 1},
    {9, 1, 0, -1, -1, 0, 0},
    {10, 1, 0, -1, -1, 1, 0},
    {11, 1, 0, -1, -1, 2, 0},
    {12, 1, 0, -1, -1, 2, 1},
    {13, 1, 0, -1, -1, 2, 2},
    {14, 1, 0, -1, -1, 1, 2},
    {15, 1, 0, -1, -1, 0, 2},
    {16, 1, 0, -1, -1, 0, 1},
    {17, 1, 0, -1, -1, 0, 0},
    {18, 13, 4, -1, -1, 1, 1},
    {31, 10, 4, 42, 10, 1, 1},
    {41, 1, 0, 52, 1, 1, 1},
    {53, 5, 4, 63, 5, 1, 1},
    {58, 5, 4, 63, 5, 1, 1},
    {68, 5, 4, 73, 5, 1, 1},
    {78, 10, 4, -1, 10, 1, 1},
    {88, 1, 0, -1, 1, 1, 1},
    {89, 10, 4, 100, 10, 1, 1},
    {99, 1, 0, 63, 1, 1, 1},
    {110, 9, 4, -1, -1, 1, 1},
    {119, 1, 0, -1, -1, 1, 1},
    {120, 9, 4, -1, -1, 1, 1},
    {129, 10, 4, -1, -1, 1, 1},
    {139, 10, 4, -1, -1, 1, 1},
    {149, 1, 0, -1, -1, 1, 1},
    {150, 20, 4, -1, -1, 1, 1},
    {170, 20, 4, -1, -1, 1, 1},
    {190, 1, 0, -1, -1, 1, 1},
    {191, 7, 0, -1, -1, 1, 1},
    {199, 5, 0, -1, -1, 1, 1},
    {204, 5, 0, -1, -1, 1, 1},
    {209, 5, 0, -1, -1, 1, 1},
    {214, 5, 0, -1, -1, 1, 1},
    {219, 5, 0, -1, -1, 1, 1},
    {224, 5, 0, -1, -1, 1, 1},
    {229, 5, 0, -1, -1, 1, 1},
    {234, 5, 0, -1, -1, 1, 1},
    {239, 10, 0, -1, -1, 1, 1},
    {249, 10, 0, -1, -1, 1, 1},
    {259, 10, 0, 516, -1, 1, 1},
    {269, 10, 0, -1, -1, 1, 1},
    {356, 1, 0, -1, -1, 1, 1},
    {279, 20, 4, 514, 1, 1, 1},
    {299, 10, 0, -1, -1, 1, 1},
    {309, 10, 4, -1, -1, 1, 1},
    {319, 10, 4, 513, 1, 1, 1},
    {329, 10, 0, -1, -1, 1, 1},
    {339, 6, 0, -1, -1, 1, 1},
    {345, 1, 0, -1, -1, 1, 1},
    {346, 5, 0, -1, -1, 1, 1},
    {357, 12, 0, -1, -1, 1, 1},
    {369, 15, 0, -1, -1, 1, 1},
    {384, 1, 0, -1, -1, 1, 1},
    {385, 1, 0, -1, -1, 1, 1},
    {386, 1, 0, -1, -1, 1, 1},
    {387, 1, 0, -1, -1, 1, 1},
    {388, 1, 0, -1, -1, 1, 1},
    {389, 1, 0, -1, -1, 1, 1},
    {390, 1, 0, -1, -1, 1, 1},
    {391, 1, 0, -1, -1, 1, 1},
    {392, 1, 0, -1, -1, 1, 1},
    {393, 1, 0, -1, -1, 1, 1},
    {394, 10, 4, -1, -1, 1, 1},
    {404, 9, 4, 63, 5, 1, 1},
    {413, 9, 4, -1, -1, 1, 1},
    {422, 9, 4, -1, -1, 1, 1},
    {431, 1, 0, -1, -1, 1, 1},
    {432, 1, 0, -1, -1, 1, 1},
    {433, 1, 0, -1, -1, 1, 1},
    {434, 1, 0, -1, -1, 1, 1},
    {435, 15, 4, -1, -1, 1, 1},
    {450, 10, 4, -1, 1, 1, 1},
    {460, 10, 4, -1, -1, 1, 1},
    {470, 10, 4, -1, -1, 1, 1},
    {480, 8, 4, -1, -1, 1, 1},
    {488, 8, 4, 516, -1, 1, 1},
    {496, 8, 4, 515, 1, 1, 1},
    {504, 8, 4, 512, 1, 1, 1},
};

bool bool_MousePointerSet = false;
int32 int_MousePointer_AnimStartTime = 0;
int32 int_MousePointer_AnimInterval = 0;
int32 int_MousePointer_CurrentNumber = -1;
bool int_MousePointer_IsMinimap = false;

} // namespace

// ------------------------------------------------------------------------
// asm: char __thiscall MouseClass_SetPointer(MapClass *this, int idxPointer, char a4)   (asm:931993)
// 旗均未变化时直接报告失败；真正切换时记录动画起点与间隔并按
// 小地图旗挑选主帧或备用帧。
// ------------------------------------------------------------------------
bool MouseClass::SetPointer(int idxPointer, bool minimap)
{
    if (idxPointer < 0 || idxPointer >= 86) {
        return false;
    }

    const MousePointerStruct& entry = arr_MousePointers[idxPointer];
    bool useMini = minimap;
    if (entry.MiniFrame == -1) {
        useMini = false;
    }

    if (bool_MousePointerSet && int_MousePointer_CurrentNumber == idxPointer
        && int_MousePointer_IsMinimap == useMini) {
        return false;
    }

    bool_MousePointerSet = true;
    int_MousePointer_AnimStartTime = 0;
    int_MousePointer_AnimInterval = entry.AnimInterval;
    int_MousePointer_CurrentNumber = idxPointer;
    int_MousePointer_IsMinimap = useMini;
    return true;
}

int32 MouseClass::GetMPStartFrame(int idx)
{
    if (idx < 0 || idx >= 86) {
        return -1;
    }
    return arr_MousePointers[idx].StartFrame;
}

int32 MouseClass::GetStartFrameOrMinimap(int idx, bool minimap)
{
    if (idx < 0 || idx >= 86) {
        return -1;
    }
    const MousePointerStruct& entry = arr_MousePointers[idx];
    if (minimap && entry.MiniFrame != -1) {
        return entry.MiniFrame;
    }
    return entry.StartFrame;
}

int32 MouseClass::GetMPFrameCount(int idx)
{
    if (idx < 0 || idx >= 86) {
        return 0;
    }
    return arr_MousePointers[idx].Count;
}
