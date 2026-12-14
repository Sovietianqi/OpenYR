// 门控 smoke：CellClass::DrawOverlay（asm CellClass_Draw_Overlay）受控接线。
//
// 默认路径零副作用、零输出；设 OPENYR_MAP_OVERLAY_SMOKE 时在临时离屏面上
// 真实走一遍「无覆盖物 / 0xA7 跳过档 / 真实覆盖物」三条分支并打印探针。
#include <Core/SmokeRegistry.h>
#include <Map/CellClass.h>
#include <Map/MapClass.h>
#include <Abstract/OverlayTypeClass.h>
#include <Rendering/ConvertClass.h>
#include <Rendering/Surface.h>
#include <Rendering/TacticalClass.h>
#include <Math/CoordStruct.h>
#include <FileFormats/SHP.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static void MapOverlay_Smoke()
{
    if (std::getenv("OPENYR_MAP_OVERLAY_SMOKE") == nullptr)
        return;
    static bool s_done = false;
    if (s_done)
        return;
    s_done = true;

    MapClass* pMap = MapClass::Instance;
    if (pMap == nullptr) {
        std::fprintf(stderr, "[MAPOV] no map instance\n");
        return;
    }
    CellClass* pCell = pMap->GetCellAt(1, 1);
    if (pCell == nullptr) {
        std::fprintf(stderr, "[MAPOV] no cell at (1,1)\n");
        return;
    }

    // 真实格心像素与净偏移（与 TacticalClass::Draw_Overlay 同一套换算）。
    Point2D pix(0, 0);
    if (TacticalClass::Instance != nullptr)
        pix = TacticalClass::Instance->To_Pixel(pCell->Get_CellCoords());
    const Point2D off = pCell->Get_Overlay_Draw_Offset();
    std::fprintf(stderr, "[MAPOV] cell=(%d,%d) pix=(%d,%d) offset=(%d,%d)\n",
                 (int)pCell->MapCoords.X, (int)pCell->MapCoords.Y,
                 pix.X, pix.Y, off.X, off.Y);

    // 临时 16bpp 离屏面（CC_Draw_Shape 只接受 16bpp 战术面）：
    // 只在本场景内绘制，不触碰主画面，基线不受影响。
    const int32 w = 128;
    const int32 h = 128;
    XSurface srf(w, h);
    uint16* buffer = new uint16[static_cast<size_t>(w) * h]();
    srf.Buffer = buffer;
    srf.BytesPerPixel = 2;
    srf.Pitch = w * 2;
    srf.IsAllocated = true;

    const int32 savedOverlay = pCell->Overlay;
    const uint8 savedFrame = pCell->OverlayFrame;

    // 1) 无覆盖物：Overlay == -1 -> 类型表取不到 -> 不绘制。
    pCell->Overlay = -1;
    const bool rNone = pCell->DrawOverlay(&srf, StandardPalette, pix, -1);

    // 2) asm 明示的跳过档 0xA7：直接 retn，不绘制。
    pCell->Overlay = 0xA7;
    const bool rSkip = pCell->DrawOverlay(&srf, StandardPalette, pix, -1);

    // 3) 真实覆盖物：注入一帧最小 SHP（8x8 未压缩），确保 CC_Draw_Shape
    //    真正落笔，而不是只走素材缺失的早退分支。
    struct MinSHP {
        SHPFile file;
        uint8   pixels[8 * 8];
    } shp;
    shp.file.Type = 0;                       // 非 reference：GetData()->AsFile()
    shp.file.Width = 8;
    shp.file.Height = 8;
    shp.file.Frames = 1;
    std::memset(&shp.file.FirstFrame, 0, sizeof(SHPFrame));
    shp.file.FirstFrame.Left = 0;
    shp.file.FirstFrame.Top = 0;
    shp.file.FirstFrame.Width = 8;
    shp.file.FirstFrame.Height = 8;
    shp.file.FirstFrame.Flags = 0;           // 未压缩：像素直读
    shp.file.FirstFrame.Offset = static_cast<int32>(
        reinterpret_cast<uint8*>(shp.pixels) - reinterpret_cast<uint8*>(&shp.file));
    for (int i = 0; i < 8 * 8; ++i)
        shp.pixels[i] = 5;

    OverlayTypeClass::FindOrAllocate("MAPOV_TEST");
    const int32 testIdx = (OverlayTypeClass::Array != nullptr)
                        ? OverlayTypeClass::Array->Count - 1 : -1;
    OverlayTypeClass* pType = (testIdx >= 0)
                            ? (*OverlayTypeClass::Array)[testIdx] : nullptr;
    SHPStruct* savedImage = nullptr;
    if (pType != nullptr) {
        savedImage = pType->ImageSHP;
        pType->ImageSHP = &shp.file;
        pCell->Overlay = testIdx;
        pCell->OverlayFrame = 0;
    }
    const bool rReal = pCell->DrawOverlay(&srf, StandardPalette, pix, -1);

    // 格心可能落在面外（本图 pix.X=-15），再往面内中心画一次做像素级校验。
    const Point2D center(w / 2, h / 2);
    const bool rCenter = pCell->DrawOverlay(&srf, StandardPalette, center, -1);
    const bool painted = buffer[static_cast<size_t>(center.Y) * w + center.X] != 0;

    std::fprintf(stderr,
                 "[MAPOV] none=%d skipTier=%d real=%d center=%d painted=%d overlay=%d frame=%d\n",
                 (int)rNone, (int)rSkip, (int)rReal, (int)rCenter, (int)painted,
                 savedOverlay, (int)savedFrame);

    if (pType != nullptr) pType->ImageSHP = savedImage;
    pCell->Overlay = savedOverlay;
    pCell->OverlayFrame = savedFrame;
    delete[] buffer;
}

OPENYR_SMOKE_REGISTER(MapOverlay_Smoke)
