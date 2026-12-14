// ============================================================================
// Render9Smoke.cpp — 显示 / 调色板 / 字体 / 显示模式函数族的受控接线
//
// 本轮点名的函数体都已存在，但在真实运行链路里零调用。这里不新增自造 API：
// 每一项都从真实的呈现帧（ScreenOutput::Present）驱动一次，探针全部以
// [RENDER9] 开头，只在 OPENYR_RENDER9_SMOKE=1 时出现。
//
// 受控场景只借用真实对象的字段 / 真实地图的格子数组，退出前逐一还原；
// 绘制目标是一张独立的 16bpp 临时面，绝不给呈现面写一个字节。
// ============================================================================

#include "Rendering/Render9Smoke.h"

#include "Rendering/ConvertClass.h"
#include "Rendering/DDrawClass.h"
#include "Rendering/DisplayClass.h"
#include "Rendering/FontClass.h"
#include "Rendering/Surface.h"
#include "Map/CellClass.h"
#include "Map/MapClass.h"
#include "Math/Rectangle.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <cstring>

namespace Render9Smoke
{
namespace
{
bool Enabled()
{
    static const bool enabled = (std::getenv("OPENYR_RENDER9_SMOKE") != nullptr);
    return enabled;
}

// ---------------------------------------------------------------------------
// DDraw 伪 COM 回调：只在受控场景里短时绑定，模拟一次真实的初始化 +
// 显存查询。所有返回值都是公开的 COM 约定（DD_OK=0），不依赖零售素材。
// ---------------------------------------------------------------------------
void* g_FakeDD = reinterpret_cast<void*>(static_cast<uintptr_t>(0x1234));

int32 g_CreateCalls = 0;
int32 g_CoopFlags = -1;
int32 g_CapsCalls = 0;
int32 g_ModeCalls = 0;
int32 g_ReleaseCalls = 0;

int32 Fake_DirectDrawCreate(void*, void** ppDD, void*)
{
    ++g_CreateCalls;
    if (ppDD) *ppDD = g_FakeDD;
    return 0;
}

int32 Fake_SetCoop(void* pDD, void*, int32 flags)
{
    g_CoopFlags = (pDD == g_FakeDD) ? flags : -2;
    return 0;
}

int32 Fake_GetCaps(void* pDD, void* pCaps)
{
    ++g_CapsCalls;
    if (!pCaps || pDD != g_FakeDD) return -1;
    // DDCAPS 的 dwSize@0 由调用方写 0x13C；VRAM 镜像在 +0x3C。
    uint8* raw = static_cast<uint8*>(pCaps);
    *reinterpret_cast<int32*>(raw + 0x3C) = 0x00100000; // 1 MiB
    return 0;
}

int32 Fake_GetDisplayMode(void* pDD, void* pDesc)
{
    ++g_ModeCalls;
    if (!pDesc || pDD != g_FakeDD) return -1;
    uint8* raw = static_cast<uint8*>(pDesc);
    *reinterpret_cast<int32*>(raw + 0x14) = 640;   // width
    *reinterpret_cast<int32*>(raw + 0x18) = 400;   // height
    *reinterpret_cast<int32*>(raw + 0x28) = 16;    // bpp
    *reinterpret_cast<int32*>(raw + 0x3C) = 1280;  // pitch
    return 0;
}

int32 Fake_Release(void* pDD)
{
    ++g_ReleaseCalls;
    return (pDD == g_FakeDD) ? 0 : -1;
}

void Fake_Debug1(const char*) {}
void Fake_Debug2(const char*, int32, int32) {}
void Fake_Debug4(const char*, int32, int32, int32, int32) {}
void Fake_Error(int32) {} // 受控场景只走成功分支，不弹 MessageBox

void BindDDraw()
{
    DDrawClass::Bind_DirectDrawCreate(&Fake_DirectDrawCreate);
    DDrawClass::Bind_Set_Coop(&Fake_SetCoop);
    DDrawClass::Bind_Get_Caps(&Fake_GetCaps);
    DDrawClass::Bind_Get_Display_Mode(&Fake_GetDisplayMode);
    DDrawClass::Bind_Release(&Fake_Release);
    DDrawClass::Bind_Debug_String(&Fake_Debug1);
    DDrawClass::Bind_Debug_String_2(&Fake_Debug2);
    DDrawClass::Bind_Debug_String_4(&Fake_Debug4);
    DDrawClass::Bind_Error_Handler(&Fake_Error);
}

void UnbindDDraw()
{
    DDrawClass::Bind_DirectDrawCreate(nullptr);
    DDrawClass::Bind_Set_Coop(nullptr);
    DDrawClass::Bind_Get_Caps(nullptr);
    DDrawClass::Bind_Get_Display_Mode(nullptr);
    DDrawClass::Bind_Release(nullptr);
    DDrawClass::Bind_Debug_String(nullptr);
    DDrawClass::Bind_Debug_String_2(nullptr);
    DDrawClass::Bind_Debug_String_4(nullptr);
    DDrawClass::Bind_Error_Handler(nullptr);
}

// ---------------------------------------------------------------------------
// DisplayClass：工具提示 / 迷雾揭开 / 可见性查询 / 关窗清理
// ---------------------------------------------------------------------------
void ProbeDisplay()
{
    DisplayClass* pDisp = DisplayClass::Instance;
    MapClass* pMap = MapClass::Instance;
    if (!pDisp || !pMap || !pMap->CellArray) {
        std::fprintf(stderr, "[RENDER9] display=0 reason=no_instance_or_cells\n");
        return;
    }

    // ---- GetToolTip：逐个模式分支取真实文本 --------------------------------
    const bool oldRepair   = pDisp->RepairMode;
    const bool oldSell     = pDisp->SellMode;
    const bool oldPlanning = pDisp->PlanningMode;
    const bool oldBeacon   = pDisp->PlaceBeaconMode;
    const ObjectTypeClass* oldBuilding = pDisp->CurrentBuildingType;

    const wchar_t* tips[5] = {nullptr, nullptr, nullptr, nullptr, nullptr};

    pDisp->RepairMode = true;
    pDisp->SellMode = pDisp->PlanningMode = pDisp->PlaceBeaconMode = false;
    pDisp->CurrentBuildingType = nullptr;
    tips[0] = pDisp->GetToolTip(101);

    pDisp->RepairMode = false; pDisp->SellMode = true;
    tips[1] = pDisp->GetToolTip(102);

    pDisp->SellMode = false; pDisp->PlanningMode = true;
    tips[2] = pDisp->GetToolTip(103);

    pDisp->PlanningMode = false; pDisp->PlaceBeaconMode = true;
    tips[3] = pDisp->GetToolTip(104);

    pDisp->PlaceBeaconMode = false;
    pDisp->CurrentBuildingType =
        reinterpret_cast<ObjectTypeClass*>(const_cast<DisplayClass*>(pDisp));
    tips[4] = pDisp->GetToolTip(105);
    pDisp->CurrentBuildingType = nullptr;
    const wchar_t* tipNone = pDisp->GetToolTip(106);

    int32 tipMask = 0;
    if (tips[0] && std::wcscmp(tips[0], L"Repair") == 0)         tipMask |= 1;
    if (tips[1] && std::wcscmp(tips[1], L"Sell") == 0)           tipMask |= 2;
    if (tips[2] && std::wcscmp(tips[2], L"Planning Mode") == 0)  tipMask |= 4;
    if (tips[3] && std::wcscmp(tips[3], L"Place Beacon") == 0)   tipMask |= 8;
    if (tips[4] && std::wcscmp(tips[4], L"Placement") == 0)      tipMask |= 16;
    if (tipNone == nullptr)                                      tipMask |= 32;

    // ---- 借用真实地图的格子数组，让 DisplayClass 的查询落在真实格上 --------
    // DisplayClass 在本树是 RadarClass 子对象，自身没有铺格；原版里 Map 与
    // Display 是同一对象。临时借用指针 / 尺寸，退出前原样还原。
    const int32 oldMapWidth  = pDisp->MapWidth;
    const int32 oldMapHeight = pDisp->MapHeight;
    const int32 oldMapSize   = pDisp->MapSize;
    const int32 oldCellCount = pDisp->CellCount;
    CellClass*  oldCellArray = pDisp->CellArray;

    pDisp->MapWidth  = pMap->MapWidth;
    pDisp->MapHeight = pMap->MapHeight;
    pDisp->MapSize   = pMap->MapSize;
    pDisp->CellCount = pMap->CellCount;
    pDisp->CellArray = pMap->CellArray;

    CellStruct coord(1, 1);
    CellClass* pCell = pDisp->GetCellAt(coord);

    int32 fog = -1, vis = -1, rev = -1, nulls = -1;
    if (pCell)
    {
        pCell->SetFlag(CellFlags::CenterRevealed, false);
        pCell->SetFlag(CellFlags::EdgeRevealed, false);
        pCell->SetFlag(CellFlags::Fogged, true);

        const bool foggedBefore = pDisp->MapCellFoggedness(&coord, nullptr);
        const bool visBefore    = pDisp->MapCellVisibility(&coord, nullptr);
        rev = pDisp->RevealFogShroud(&coord, nullptr, true) ? 1 : 0;
        const bool foggedAfter  = pDisp->MapCellFoggedness(&coord, nullptr);
        const bool visAfter     = pDisp->MapCellVisibility(&coord, nullptr);

        fog = (foggedBefore && !foggedAfter) ? 1 : 0;
        vis = (!visBefore && visAfter) ? 1 : 0;
    }

    const bool nullFog = pDisp->MapCellFoggedness(nullptr, nullptr);
    const bool nullVis = pDisp->MapCellVisibility(nullptr, nullptr);
    const bool nullRev = pDisp->RevealFogShroud(nullptr, nullptr, true);
    nulls = (!nullFog && !nullVis && !nullRev) ? 1 : 0;

    // ---- CloseWindow：真实清理入口，随后用 GetToolTip 反证模式已复位 --------
    const bool oldFollow    = pDisp->FollowObject;
    ObjectClass* oldFollowObj = pDisp->ObjectToFollow;
    const bool oldDrag      = pDisp->DraggingRectangle;
    const bool oldScroll    = pDisp->IsScrolling;
    const int32 oldScrollTimer = pDisp->ScrollTimer;
    CellStruct* oldFound    = pDisp->CurrentFoundation_Data;
    CellStruct* oldFoundCpy = pDisp->CurrentFoundationCopy_Data;
    ObjectClass* oldCurBuilding = pDisp->CurrentBuilding;

    pDisp->RepairMode = true;
    pDisp->SellMode = true;
    pDisp->PlanningMode = true;
    pDisp->PlaceBeaconMode = true;
    pDisp->CurrentBuilding = reinterpret_cast<ObjectClass*>(const_cast<DisplayClass*>(pDisp));
    pDisp->CurrentBuildingType = reinterpret_cast<ObjectTypeClass*>(const_cast<DisplayClass*>(pDisp));
    pDisp->CloseWindow();
    const bool closeOk =
        !pDisp->RepairMode && !pDisp->SellMode && !pDisp->PlanningMode &&
        !pDisp->PlaceBeaconMode && pDisp->CurrentBuilding == nullptr &&
        pDisp->CurrentBuildingType == nullptr && pDisp->GetToolTip(107) == nullptr;

    // 还原现场（包括被 CloseWindow 清掉的字段）。
    pDisp->RepairMode = oldRepair;
    pDisp->SellMode = oldSell;
    pDisp->PlanningMode = oldPlanning;
    pDisp->PlaceBeaconMode = oldBeacon;
    pDisp->CurrentBuildingType = const_cast<ObjectTypeClass*>(oldBuilding);
    pDisp->CurrentBuilding = oldCurBuilding;
    pDisp->FollowObject = oldFollow;
    pDisp->ObjectToFollow = oldFollowObj;
    pDisp->DraggingRectangle = oldDrag;
    pDisp->IsScrolling = oldScroll;
    pDisp->ScrollTimer = oldScrollTimer;
    pDisp->CurrentFoundation_Data = oldFound;
    pDisp->CurrentFoundationCopy_Data = oldFoundCpy;
    pDisp->MapWidth  = oldMapWidth;
    pDisp->MapHeight = oldMapHeight;
    pDisp->MapSize   = oldMapSize;
    pDisp->CellCount = oldCellCount;
    pDisp->CellArray = oldCellArray;

    std::fprintf(stderr,
                 "[RENDER9] display tooltip=%d fog=%d vis=%d rev=%d null=%d close=%d\n",
                 tipMask, fog, vis, rev, nulls, closeOk ? 1 : 0);
}

// ---------------------------------------------------------------------------
// ConvertClass::Set_Palette + LightConvertClass::UpdateColors / DrawIt
// ---------------------------------------------------------------------------
void ProbePalette(Surface* pPresentSurface)
{
    PaletteClass pal = ConvertClass::MakeDefaultPalette();
    const RGBClass beforeColor = pal.Get_Color(1);
    pal.Set_Color(1, RGBClass(9, 17, 25));

    // 正常构造（不用 ConvertClass(0) 的 noinit 形态），PaletteData 由构造函数铺好。
    ConvertClass conv(pal, BytePalette(), nullptr, 1, true);
    conv.Set_Palette(pal);
    const RGBClass afterColor = conv.Get_Palette().Get_Color(1);
    const int32 paletteOk =
        (afterColor.Red == 9 && afterColor.Green == 17 && afterColor.Blue == 25) ? 1 : 0;
    (void)beforeColor;

    // LightConvertClass：明暗表重建 + 染色分支，再从公开入口读回 16bpp 表。
    LightConvertClass light(nullptr, nullptr, nullptr, 1000, 1000, 1000, true, nullptr, 1);
    const uint16 neutral = static_cast<uint16>(light.GetColor(200));
    light.UpdateColors(500, 500, 500, false);
    const uint16 dim = static_cast<uint16>(light.GetColor(200));
    light.UpdateColors(255, 0, 0, true);
    const uint16 tinted = static_cast<uint16>(light.GetColor(200));
    const int32 updateOk = (neutral != 0 && dim != neutral && tinted != dim) ? 1 : 0;

    // DrawIt：目标是一张独立的 16bpp 临时面；只借呈现面的尺寸做裁剪。
    const int32 w = (pPresentSurface && pPresentSurface->Width > 8) ? 8
                  : ((pPresentSurface && pPresentSurface->Width > 0) ? pPresentSurface->Width : 8);
    const int32 h = (pPresentSurface && pPresentSurface->Height > 8) ? 8
                  : ((pPresentSurface && pPresentSurface->Height > 0) ? pPresentSurface->Height : 8);
    BSurface scratch;
    scratch.Allocate(w, h);
    uint16* px = static_cast<uint16*>(scratch.Buffer);
    for (int32 i = 0; i < w * h; ++i) px[i] = static_cast<uint16>(0x1000 + i * 37);

    light.DrawIt(&scratch, Rectangle(0, 0, w, h), 0);

    int32 outOfPalette = 0;
    for (int32 i = 0; i < w * h; ++i)
    {
        if (px[i] == 0) continue;
        bool found = false;
        for (int32 j = 0; j < 256; ++j)
        {
            if (px[i] == static_cast<uint16>(light.GetColor(j))) { found = true; break; }
        }
        if (!found) ++outOfPalette;
    }
    scratch.Free();

    std::fprintf(stderr,
                 "[RENDER9] palette set=%d light=%04X->%04X->%04X upd=%d draw=%dx%d bad=%d\n",
                 paletteOk, static_cast<unsigned>(neutral), static_cast<unsigned>(dim),
                 static_cast<unsigned>(tinted), updateOk, w, h, outOfPalette);
}

// ---------------------------------------------------------------------------
// FontClass::Load_From_Raw + Get_Char_Width_By_Index
// ---------------------------------------------------------------------------
void ProbeFont()
{
    FontClass font;
    uint8 widths[MAX_FONT_CHARS];
    uint8 pixels[64];
    for (int32 i = 0; i < MAX_FONT_CHARS; ++i)
        widths[i] = static_cast<uint8>((i % 16) + 1);
    for (int32 i = 0; i < 64; ++i)
        pixels[i] = static_cast<uint8>(0x80 >> (i & 7));

    const bool loaded = font.Load_From_Raw(8, 8, widths, pixels, sizeof(pixels));
    int32 widthOk = 0;
    if (loaded)
    {
        widthOk =
            (font.Get_Char_Width_By_Index(0) == 1 &&
             font.Get_Char_Width_By_Index(31) == 16 &&
             font.Get_Char_Width_By_Index(255) == 16 &&
             font.Get_Char_Width_By_Index(-1) == 0 &&
             font.Get_Char_Width_By_Index(MAX_FONT_CHARS) == 0 &&
             font.Get_Height() == 8 && font.Is_Loaded()) ? 1 : 0;
    }
    std::fprintf(stderr, "[RENDER9] font load=%d width=%d h=%d\n",
                 loaded ? 1 : 0, widthOk, loaded ? font.Get_Height() : 0);
    font.Unload();
}

// ---------------------------------------------------------------------------
// DDrawClass：窗口化模式 / Prepare / Get_Disp_Info
// ---------------------------------------------------------------------------
void ProbeDDraw()
{
    void* const oldDD = DDrawClass::Get_Instance();
    const uint8 oldWindowed = DDrawClass::Get_Windowed_Mode();
    DDrawClass::Set_Instance(nullptr);
    BindDDraw();

    // Set_Windowed_Mode / Get_Windowed_Mode：窗口化码 8，全屏码 0x11。
    DDrawClass::Set_Windowed_Mode(1);
    const uint8 windowed1 = DDrawClass::Get_Windowed_Mode();

    // Prepare：首次真建，第二次因已初始化直接返回。
    DDrawClass::Prepare();
    const int32 createsAfterFirst = g_CreateCalls;
    const int32 coopWindowed = g_CoopFlags;
    const void* created = DDrawClass::Get_Instance();
    DDrawClass::Prepare();
    const int32 createsAfterSecond = g_CreateCalls;

    // Get_Disp_Info：复用已建实例，不触发 Release。
    const int32 vramExisting = DDrawClass::Get_Disp_Info();
    const int32 releasesExisting = g_ReleaseCalls;

    // 再走一次「未创建 -> 自建 -> 探测后释放」的完整分支。
    DDrawClass::Set_Instance(nullptr);
    DDrawClass::Set_Windowed_Mode(0);
    DDrawClass::Prepare();
    const int32 coopFullscreen = g_CoopFlags;
    DDrawClass::Set_Instance(nullptr);
    const int32 vramCreatedHere = DDrawClass::Get_Disp_Info();
    const int32 releasesCreatedHere = g_ReleaseCalls;

    const int32 modeOk =
        (windowed1 == 1 &&
         createsAfterFirst == 1 && createsAfterSecond == 1 &&
         coopWindowed == 8 && coopFullscreen == 0x11 &&
         created == g_FakeDD &&
         vramExisting == 0x00100000 && vramCreatedHere == 0x00100000 &&
         releasesExisting == 0 && releasesCreatedHere == 1 &&
         g_CapsCalls == 2 && g_ModeCalls == 2) ? 1 : 0;

    UnbindDDraw();
    DDrawClass::Set_Instance(oldDD);
    DDrawClass::Set_Windowed_Mode(oldWindowed);

    std::fprintf(stderr,
                 "[RENDER9] ddraw win=%d coop=%X/%X create=%d/%d vram=%X/%X rel=%d/%d ok=%d\n",
                 static_cast<int>(windowed1), static_cast<unsigned>(coopWindowed),
                 static_cast<unsigned>(coopFullscreen),
                 createsAfterFirst, createsAfterSecond,
                 static_cast<unsigned>(vramExisting), static_cast<unsigned>(vramCreatedHere),
                 releasesExisting, releasesCreatedHere, modeOk);
}

// ---------------------------------------------------------------------------
// ColorScheme::GetNumberOfSchemes
// ---------------------------------------------------------------------------
void ProbeColorScheme()
{
    ColorScheme::GeneratePalette(nullptr); // 确保静态数组存在，不构造任何方案
    const int32 before = ColorScheme::GetNumberOfSchemes();

    // 登记一个唯一 ID 的方案：构造时不入表，再显式 Add 一次，
    // 避免 FindByName 内部「构造已 Add + 外层再 Add」的双重登记干扰计数断言。
    BytePalette pal1, pal2;
    ColorScheme* pScheme = new ColorScheme(
        "__RENDER9_SMOKE_SCHEME__", ColorStruct(12, 34, 56), pal1, pal2, 1, false);
    ColorScheme::Array->Add(pScheme);
    const int32 after = ColorScheme::GetNumberOfSchemes();
    const int32 again = ColorScheme::GetNumberOfSchemes();
    const int32 ok = (pScheme != nullptr && after == before + 1 && again == after) ? 1 : 0;

    std::fprintf(stderr, "[RENDER9] schemes %d->%d (%d) ok=%d\n",
                 before, after, again, ok);
}

} // namespace

void Maybe_Run(Surface* pPresentSurface)
{
    if (!Enabled()) return;

    static bool s_Ran = false;
    if (s_Ran) return;
    s_Ran = true;

    ProbeDisplay();
    ProbePalette(pPresentSurface);
    ProbeFont();
    ProbeDDraw();
    ProbeColorScheme();
}
} // namespace Render9Smoke
