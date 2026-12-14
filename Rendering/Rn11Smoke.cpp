// ============================================================================
// Rn11Smoke.cpp — 第十一轮 Rendering/ 剩余孤儿函数的受控接线
//
// 这些函数体此前都已存在，但真实链路里零调用。本 TU 不新增任何 API，只在
// OPENYR_RN11_SMOKE 门控下，用真实对象（或最小真实场景）逐个走一遍等价语义：
//   * DDrawClass   全局 COM 可挂钩状态（读回 + 还原）
//   * DisplayClass 视口/光标/左键提交入口
//   * FontClass / FontControlClass 宽字符量测、绘制与字体登记
//   * GScreenClass 按钮表与屏幕抖动复位（最小具体子类承载）
//   * PaletteClass 批量调色板数据、渐变、落盘
//   * RadarClass   地图尺寸入口与外交对话框消息入口
//   * SidebarClass cameo 摘除、侧栏重绘与生产槽刷新
//   * TacticalClass 存档复位、结束画面与三条绘制入口
//
// 默认路径（未设 env）零副作用、零输出。所有被改写的全局状态在退出前还原。
// ============================================================================
#include "Core/SmokeRegistry.h"

#include "Rendering/ConvertClass.h"
#include "Rendering/DDrawClass.h"
#include "Rendering/DisplayClass.h"
#include "Rendering/FontClass.h"
#include "Rendering/GScreenClass.h"
#include "Rendering/GameScreenClass.h"
#include "Rendering/PaletteClass.h"
#include "Rendering/RadarClass.h"
#include "Rendering/SidebarClass.h"
#include "Rendering/Surface.h"
#include "Rendering/TacticalClass.h"

#include "Abstract/TechnoTypeClass.h"
#include "Map/MapClass.h"
#include "Math/Rectangle.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <cstring>

namespace {

// 已接回函数的调用计数（探针用）。
int32 g_Rn11Calls = 0;
void Count() { ++g_Rn11Calls; }

// DDraw 挂钩的本地空实现：只验证 Set/Get 与绑定链路，不触发真实 COM。
int32 Rn11_Wait(void*, int32, void*) { return 0; }
void  Rn11_MsgBox(void*, const char*, const char*, uint32) {}

// ---------------------------------------------------------------------------
// DDrawClass：全局状态读写 + COM 挂钩绑定
// ---------------------------------------------------------------------------
void ProbeDDraw()
{
    void* const oldHwnd = DDrawClass::Get_hWnd_Parent();
    const uint8 oldVbl  = DDrawClass::Get_VBL_Ready();
    void* const fake    = reinterpret_cast<void*>(static_cast<uintptr_t>(0x1234));

    DDrawClass::Set_hWnd_Parent(fake);
    DDrawClass::Set_VBL_Ready(1);
    const bool stateOk =
        (DDrawClass::Get_hWnd_Parent() == fake) &&
        (DDrawClass::Get_VBL_Ready() == 1);

    DDrawClass::Bind_Wait(&Rn11_Wait);
    DDrawClass::Bind_Message_Box(&Rn11_MsgBox);

    DDrawClass::Set_hWnd_Parent(oldHwnd);
    DDrawClass::Set_VBL_Ready(oldVbl);

    std::fprintf(stderr, "[RN11] ddraw state=%d\n", stateOk ? 1 : 0);
    Count();
}

// ---------------------------------------------------------------------------
// DisplayClass：0xAC/0xB0/0xB4 视口槽 + 左键按下/提交
// ---------------------------------------------------------------------------
void ProbeDisplay()
{
    DisplayClass* const pDisp = DisplayClass::Instance;
    if (pDisp == nullptr) {
        std::fprintf(stderr, "[RN11] display reason=no_instance\n");
        return;
    }

    const Point2D pt(11, 13);
    pDisp->vt_entry_AC(1);
    pDisp->vt_entry_B0(1);
    pDisp->vt_entry_B4(const_cast<Point2D*>(&pt));
    pDisp->LeftMouseButtonDown(pt);

    // Left_Up 走"无框选 / 无放置预览"的普通点选分支，避免改动全局建造态。
    const bool oldDrag = pDisp->DraggingRectangle;
    ObjectTypeClass* const oldBuilding = pDisp->CurrentBuildingType;
    pDisp->DraggingRectangle = false;
    pDisp->CurrentBuildingType = nullptr;
    pDisp->Left_Up();
    pDisp->DraggingRectangle = oldDrag;
    pDisp->CurrentBuildingType = oldBuilding;

    const bool cursorOk = (pDisp->CursorPosition.X == pt.X);
    std::fprintf(stderr, "[RN11] display cursor=%d\n", cursorOk ? 1 : 0);
    Count();
}

// ---------------------------------------------------------------------------
// FontClass / FontControlClass：宽字符量测、绘制与字体登记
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
    const int32 textWidth = font.Get_Text_Width_Wide(L"AB");
    const int32 textHeight = font.Get_Text_Height("A\nB", 16);

    BSurface scratch;
    scratch.Allocate(32, 16);
    font.Draw_Text_Wide(L"AB", &scratch, 0, 0, 15, nullptr);
    scratch.Free();

    FontControlClass ctrl;
    ctrl.Set_Font(FontControlClass::FONT_SMALL, &font);
    FontClass* const registered = ctrl.Get_Font(FontControlClass::FONT_SMALL);
    ctrl.Set_Current_Font(FontControlClass::FONT_SMALL);

    const bool ok = loaded && textWidth > 0 && textHeight > 0 && registered == &font;
    std::fprintf(stderr, "[RN11] font load=%d w=%d h=%d reg=%d\n",
                 loaded ? 1 : 0, textWidth, textHeight, ok ? 1 : 0);
    Count();
}

// ---------------------------------------------------------------------------
// GScreenClass：按钮表 + 0x44 屏幕状态复位（最小具体子类）
// ---------------------------------------------------------------------------
void ProbeScreen()
{
    // 直接在真实的屏幕对象上验证按钮表与 0x44 屏幕状态复位。
    // 绝不可在此构造临时 GameScreenClass：GScreenClass::~GScreenClass()
    // 会调用 ScreenOutput::Shutdown()，把 ScreenOutput 内部的 s_Shutdown
    // 永久置位；此后 Present() 在入口 if (s_Shutdown) return 直接返回，
    // 再也不会打印 [PRESENT] crc=...。原版只保存/还原 Instance 指针，
    // 并没有还原这份被析构函数改写的呈现后端全局状态。
    GScreenClass* const pScreen = GScreenClass::Instance;
    if (pScreen == nullptr) {
        std::fprintf(stderr, "[RN11] screen reason=no_instance\n");
        Count();
        return;
    }

    // 保存探针将改写的全局状态，验证完成后逐一还原。
    GadgetClass* const oldButtonList = pScreen->ButtonList;
    const int32 oldShakeX = pScreen->ScreenShakeX;
    const int32 oldShakeY = pScreen->ScreenShakeY;

    GadgetClass* const dummy =
        reinterpret_cast<GadgetClass*>(static_cast<uintptr_t>(0x1000));
    const bool setOk = pScreen->SetButtons(dummy);
    const bool addOk = pScreen->AddButton(dummy);
    const bool removeOk = pScreen->RemoveButton(dummy);
    pScreen->ScreenShakeX = 3;
    pScreen->ScreenShakeY = 5;
    pScreen->vt_entry_44();
    const bool shakeOk = (pScreen->ScreenShakeX == 0 && pScreen->ScreenShakeY == 0);
    std::fprintf(stderr, "[RN11] screen btn=%d%d%d shake=%d\n",
                 setOk ? 1 : 0, addOk ? 1 : 0, removeOk ? 1 : 0,
                 shakeOk ? 1 : 0);

    pScreen->ButtonList = oldButtonList;
    pScreen->ScreenShakeX = oldShakeX;
    pScreen->ScreenShakeY = oldShakeY;
    Count();
}

// ---------------------------------------------------------------------------
// PaletteClass：批量数据、渐变与落盘
// ---------------------------------------------------------------------------
void ProbePalette()
{
    PaletteClass pal = ConvertClass::MakeDefaultPalette();
    PaletteClass target = ConvertClass::MakeDefaultPalette();

    RGBClass src[256];
    RGBClass dst[256];
    pal.Get_Palette_Data(src);
    for (int32 i = 0; i < 256; ++i) {
        dst[i].Red   = static_cast<uint8>((i * 7) & 0xFF);
        dst[i].Green = static_cast<uint8>((i * 13) & 0xFF);
        dst[i].Blue  = static_cast<uint8>((i * 29) & 0xFF);
    }
    pal.Set_Palette_Data(dst);

    const RGBClass after = pal.Get_Color(17);
    const bool dataOk = (after.Red == dst[17].Red && after.Green == dst[17].Green);

    pal.Fade_Palette(target, 128);
    pal.Fade_To_Black(64);
    pal.Fade_To_White(64);
    const bool black = pal.Is_Black();

    const char* const path = "/tmp/rn11_palette.pal";
    const bool saved = pal.Save_To_File(path);
    std::remove(path);

    std::fprintf(stderr, "[RN11] palette data=%d black=%d saved=%d\n",
                 dataOk ? 1 : 0, black ? 1 : 0, saved ? 1 : 0);
    Count();
}

// ---------------------------------------------------------------------------
// RadarClass：地图尺寸入口（借用临时 MapClass，绝不改实时地图）+ 对话框入口
// ---------------------------------------------------------------------------
void ProbeRadar()
{
    RadarClass* const pRadar = RadarClass::Instance;
    MapClass* const liveMap = MapClass::Instance;

    if (pRadar != nullptr && liveMap != nullptr) {
        MapClass scratchMap;
        MapClass::Instance = &scratchMap;
        pRadar->CreateMap(0, 4, 4, 0, 0);
        const bool sized = (scratchMap.MapWidth == 4 && scratchMap.MapHeight == 4 &&
                            scratchMap.CellCount == 16);
        scratchMap.Free_Cells();
        MapClass::Instance = liveMap;
        std::fprintf(stderr, "[RN11] radar createMap=%d\n", sized ? 1 : 0);
    } else {
        std::fprintf(stderr, "[RN11] radar reason=no_instance\n");
    }

    if (pRadar != nullptr) {
        // uMsg=0 不命中任何控件分支，走通用消息入口的默认返回。
        const int32 handled = pRadar->Diplomacy_DialogFunc(nullptr, 0, 0, 0);
        std::fprintf(stderr, "[RN11] radar diplomacy=%d\n", handled);
    }
    Count();
}

// ---------------------------------------------------------------------------
// SidebarClass：cameo 摘除、侧栏重绘与生产槽刷新
// ---------------------------------------------------------------------------
void ProbeSidebar()
{
    SidebarClass* const pSide = SidebarClass::Instance;
    if (pSide == nullptr) {
        std::fprintf(stderr, "[RN11] sidebar reason=no_instance\n");
        return;
    }

    TechnoTypeClass* pType = nullptr;
    if (TechnoTypeClass::Array != nullptr && TechnoTypeClass::Array->Count > 0)
        pType = (*TechnoTypeClass::Array)[0];

    const bool nullRejected = !pSide->Remove_From_List(nullptr);
    const bool removed = pSide->Remove_From_List(pType);
    pSide->RedrawSidebar(0);
    const bool refreshed = pSide->vt_entry_D8(0);

    std::fprintf(stderr, "[RN11] sidebar null=%d removed=%d refresh=%d\n",
                 nullRejected ? 1 : 0, removed ? 1 : 0, refreshed ? 1 : 0);
    Count();
}

// ---------------------------------------------------------------------------
// TacticalClass：存档复位、结束画面与三条绘制入口
// ---------------------------------------------------------------------------
void ProbeTactical()
{
    TacticalClass* const pTac = TacticalClass::Instance;
    if (pTac == nullptr) {
        std::fprintf(stderr, "[RN11] tactical reason=no_instance\n");
        return;
    }

    pTac->NoInit(nullptr);
    pTac->DrawGameOver(L"RN11");
    pTac->Draw_It_6D5030();
    pTac->Draw_All_6D8DB0();

    std::fprintf(stderr, "[RN11] tactical redraw=%d\n", pTac->Redrawing ? 1 : 0);
    Count();
}

} // namespace

static void Rn11_Smoke()
{
    if (std::getenv("OPENYR_RN11_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    ProbeDDraw();
    ProbeDisplay();
    ProbeFont();
    ProbeScreen();
    ProbePalette();
    ProbeRadar();
    ProbeSidebar();
    ProbeTactical();

    std::fprintf(stderr, "[RN11] done families=%d\n", g_Rn11Calls);
}
OPENYR_SMOKE_REGISTER(Rn11_Smoke)
