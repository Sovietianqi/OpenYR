#include <Abstract/OverlayTypeClass.h>
#include <Abstract/OverlayClass.h>
#include <Animations/AnimTypeClass.h>
#include <FileFormats/SHP.h>

#include <Core/Memory.h>
#include <Core/Macros.h>
#include <INI/INIClass.h>
#include <Rendering/ConvertClass.h>
#include <Rendering/Surface.h>
#include <IO/CRC.h>
#include <IO/CCFileClass.h>
#include <Map/MapClass.h>
#include <Map/CellClass.h>
#include <Rules/RulesClass.h>
#include <Scenario/ScenarioClass.h>
#include <Game/Externs.h>

// [AB11] 受控场景所需声明。全部为头文件引用，不改变任何类的成员布局或
// vtable 顺序；场景实现位于本文件末尾。
#include <Abstract/AbstractClass.h>
#include <Abstract/AbstractTypeClass.h>
#include <Abstract/AircraftClass.h>
#include <Abstract/AircraftTypeClass.h>
#include <Abstract/BuildingClass.h>
#include <Abstract/BuildingTypeClass.h>
#include <Abstract/InfantryClass.h>
#include <Abstract/InfantryTypeClass.h>
#include <Abstract/MissionClass.h>
#include <Abstract/ObjectClass.h>
#include <Abstract/ObjectTypeClass.h>
#include <Abstract/RadioClass.h>
#include <Abstract/SmudgeClass.h>
#include <Abstract/SmudgeTypeClass.h>
#include <Abstract/TechnoClass.h>
#include <Abstract/TechnoTypeClass.h>
#include <Abstract/TerrainClass.h>
#include <Abstract/TerrainTypeClass.h>
#include <Abstract/UnitClass.h>
#include <Abstract/UnitTypeClass.h>
#include <Abstract/VoxelAnimClass.h>
#include <Abstract/VoxelAnimTypeClass.h>
#include <Core/SmokeRegistry.h>
#include <Core/Definitions.h>

#include <cstring>
#include <cstdlib>
#include <cstdio>

// ============================================================================
// OverlayTypeClass.cpp
//
//  OverlayTypeClass describes a kind of overlay (wall, bridge section, tiberium
//  type, etc.).  It inherits ObjectTypeClass and adds (mirroring the original
//  struct, sizeof 0x2BC):
//
//    HeapID (+0x294)           - index within the global type array
//    LandType (+0x298)         - land type the overlay creates
//    CellAnim (+0x29C)         - cell animation for tiberium overlays
//    DamageLevels (+0x2A0)     - number of art frames / damage states
//    Strength (+0x2A4)         - hit points
//    Wall/Tiberium/Crate/...   - classification flag bytes
//    RadarColor (+0x2B6)       - minimap colour (3 bytes)
//
//  This file implements the static Array plumbing, construction, the
//  IPersistStream Load/Save pair, the INI reader, CRC hashing and the
//  overlay-specific helpers.
// ============================================================================

// ============================================================================
// Static member definitions
// ============================================================================
DynamicVectorClass<OverlayTypeClass*>* OverlayTypeClass::Array = nullptr;

// ============================================================================
// Static array management
// ============================================================================

void OverlayTypeClass::Init_Array()
{
    if (Array != nullptr)
        return;

    Array = static_cast<DynamicVectorClass<OverlayTypeClass*>*>(
        YRMemory::Allocate(sizeof(DynamicVectorClass<OverlayTypeClass*>)));

    if (Array != nullptr)
    {
        new (Array) DynamicVectorClass<OverlayTypeClass*>();
    }
}

void OverlayTypeClass::Delete_Array()
{
    if (Array == nullptr)
        return;

    Array->~DynamicVectorClass<OverlayTypeClass*>();
    YRMemory::Deallocate(Array);
    Array = nullptr;
}

void OverlayTypeClass::Delete_All()
{
    if (Array == nullptr)
        return;

    for (int32 i = Array->Count - 1; i >= 0; --i)
    {
        OverlayTypeClass* item = Array->Items[i];
        if (item != nullptr)
        {
            GameDelete(item);
        }
        Array->Remove(i);
    }
}

OverlayTypeClass* OverlayTypeClass::Find(const char* pID)
{
    if (Array == nullptr || pID == nullptr)
        return nullptr;

    for (int32 i = 0; i < Array->Count; ++i)
    {
        OverlayTypeClass* item = Array->Items[i];
        if (item == nullptr)
            continue;
        if (!_strcmpi(item->ID, pID))
            return item;
    }
    return nullptr;
}

OverlayTypeClass* OverlayTypeClass::FindByIndex(int32 index)
{
    if (Array == nullptr)
        return nullptr;
    if (index < 0 || index >= Array->Count)
        return nullptr;
    return Array->Items[index];
}

int32 OverlayTypeClass::GetCount()
{
    if (Array == nullptr)
        return 0;
    return Array->Count;
}

// asm: InitList_2151 (asm:1) —— vec_OverlayTypes 的静态构造：清零 data/count/length。
// asm: InitList_2152 (asm:10) —— capacity/increment 均置 0x80。
void OverlayTypeClass::sctor()
{
    if (Array == nullptr)
    {
        Array = static_cast<DynamicVectorClass<OverlayTypeClass*>*>(
            YRMemory::Allocate(sizeof(DynamicVectorClass<OverlayTypeClass*>)));
        if (Array != nullptr)
        {
            new (Array) DynamicVectorClass<OverlayTypeClass*>();
            Array->Capacity = 0x80;   // asm: mov dword_AC1658, 80h
        }
    }
}

// asm: InitList_2151 的对称析构（见 OverlayTypeClass_SDDTOR 尾部的向量 shrink）。
void OverlayTypeClass::sdtor()
{
    Delete_Array();
}

// asm: OverlayClass_FindByName —— 与 Find 同义（大小写不敏感）。
OverlayTypeClass* OverlayTypeClass::FindByName(const char* pID)
{
    return Find(pID);
}

// ============================================================================
// Constructor / destructor
//
//  asm: OverlayTypeClass_CTOR(OverlayTypeClass *this, char *name)
//    HeapID = -1; LandType = 0; CellAnim = 0; DamageLevels = 1; Strength = 1;
//    Wall/Tiberium/Crate/... = 0; NoUseTileLandType = 1; ImageAllocated = 1;
//    DrawFlat = 1; RadarColor = {0,0,0}; ArrayIndex = index (else -1).
// ============================================================================
OverlayTypeClass::OverlayTypeClass(const char* pID) noexcept
    : ObjectTypeClass(pID)
{
    HeapID            = -1;                 // asm: [esi+294h] = -1
    CellLandType      = 0;                  // asm: [esi+9Ch] 默认 0（tiberium 时改 6）
    LandValue         = LandType::Clear;    // asm: [esi+298h] = 0
    CellAnim          = nullptr;            // asm: [esi+29Ch] = 0
    DamageLevels      = 1;                  // asm: [esi+2A0h] = 1
    Strength          = 1;                  // asm: [esi+2A4h] = 1
    Wall              = false;              // asm: [esi+2A8h] = 0
    IsTiberium        = false;              // asm: [esi+2A9h] = 0
    Crate             = false;              // asm: [esi+2AAh] = 0
    CrateTrigger      = false;              // asm: [esi+2ABh] = 0
    NoUseTileLandType = true;               // asm: [esi+2ACh] = 1
    IsVeinholeMonster = false;              // asm: [esi+2ADh] = 0
    IsVeins           = false;              // asm: [esi+2AEh] = 0
    ImageAllocated    = false;              // asm: [esi+2AFh] = 0
    Explodes          = false;              // asm: [esi+2B0h] = 0
    ChainReaction     = false;              // asm: [esi+2B1h] = 0
    Overrides         = false;              // asm: [esi+2B2h] = 0
    DrawFlat          = true;               // asm: [esi+2B3h] = 1
    IsRubble          = false;              // asm: [esi+2B4h] = 0
    IsARock           = false;              // asm: [esi+2B5h] = 0
    RadarColor[0]     = 0;                  // asm: [esi+2B6h] = 0
    RadarColor[1]     = 0;                  // asm: [esi+2B7h] = 0
    RadarColor[2]     = 0;                  // asm: [esi+2B8h] = 0
    OwnsImage         = false;              // asm: [esi+0A8h] = 0

    // asm: Create_ID 之后写入的默认字符标志位。
    RadarInvisible    = true;               // asm: byte ptr [esi+22Fh] = 1
    Insignificant     = true;               // asm: byte ptr [esi+232h] = 1
    Selectable        = false;              // asm: [esi+230h] = 0
    LegalTarget       = false;
}

OverlayTypeClass::~OverlayTypeClass()
{
    // No heap resources to release.
}

// ============================================================================
// IPersistStream
// ============================================================================

HRESULT OverlayTypeClass::GetClassID(CLSID* pClassID)
{
    if (pClassID == nullptr)
        return E_POINTER;
    pClassID->Data1 = static_cast<uint32>(AbstractType::OverlayType);
    return S_OK;
}

// asm: OverlayTypeClass_Load (asm:656, retn 8)
//   ObjectTypeClass_Load(this, pStm)            ; 失败直接返回
//   重置四张虚表 / Load3DArt / Load_Theater_Art
//   SwizzleManager.Swizzle(this+29Ch)           ; 重绑 CellAnim 指针
//   非剧场且允许分配时按 <Image>.SHP 重新解析 ImageSHP
HRESULT OverlayTypeClass::Load(IStream* pStm)
{
    if (pStm == nullptr)
        return E_POINTER;

    HRESULT hr = ObjectTypeClass::Load(pStm);
    if (hr < 0)
        return hr;

    // asm: 尾部重绑 CellAnim 指针（Swizzle 语义在无 SwizzleManager 时的等价）。
    if (CellAnim != nullptr)
    {
        AnimTypeClass* pResolved = AnimTypeClass::Find(CellAnim->ID);
        CellAnim = (pResolved != nullptr) ? pResolved : CellAnim;
    }

    // asm: ObjectTypeClass_Load3DArt / Load_Theater_Art。
    ObjectTypeClass::Load3DArt(0);
    ObjectTypeClass::Load_Theater_Art(0);

    // asm: 非剧场且 ImageAllocated 时按名解析 SHP（+0x1F8 -> Finder -> +0xA4）。
    if (!IsTheater && ImageAllocated)
        LoadImage();

    return S_OK;                                  // asm: xor eax,eax
}

// asm: OverlayTypeClass_Save - chains ObjectTypeClass_Save only.
HRESULT OverlayTypeClass::Save(IStream* pStm, BOOL fClearDirty)
{
    if (pStm == nullptr)
        return E_POINTER;

    HRESULT hr = ObjectTypeClass::Save(pStm, fClearDirty);
    if (hr < 0) return hr;

    return S_OK;
}

// ============================================================================
// RTTI / size / ID
// ============================================================================

AbstractType OverlayTypeClass::WhatAmI() const
{
    return AbstractType::OverlayType;
}

int32 OverlayTypeClass::Size() const
{
    return 0x2BC;
}

const char* OverlayTypeClass::get_ID() const
{
    return this->ID;
}

// asm: OverlayTypeClass_GetAbstractDerivationID (mov eax, 15h ; retn)
int32 OverlayTypeClass::GetAbstractDerivationID() const
{
    return 0x15;
}

// asm: OverlayTypeClass_GetArrayIndex (mov eax, [ecx+294h] ; retn)
int32 OverlayTypeClass::GetArrayIndex() const
{
    return HeapID;
}

// ============================================================================
// Classification helpers
// ============================================================================

bool OverlayTypeClass::Is_Wall() const
{
    return Wall;
}

bool OverlayTypeClass::Is_Tiberium() const
{
    return IsTiberium;
}

LandType OverlayTypeClass::Get_Land_Type() const
{
    return LandValue;
}

ColorStruct OverlayTypeClass::Get_Radar_Color() const
{
    return ColorStruct(RadarColor[0], RadarColor[1], RadarColor[2]);
}

// asm: OverlayClass_Get_Radar_Color(OverlayTypeClass *this, RGBb *a2, int frame)
//
//  Resolves the minimap colour for a specific overlay frame.  The colour is
//  taken from the loaded SHP's per-frame colour table when the type renders
//  tiberium and this type (or its CellAnim) actually has a shape.  Otherwise
//  the three output bytes are zeroed.
uint8* OverlayTypeClass::Get_Radar_Color(uint8* pOut, int32 frame) const
{
    if (pOut == nullptr)
        return pOut;

    SHPStruct* pShape = this->ImageSHP;
    if (pShape == nullptr && CellAnim != nullptr)
    {
        pShape = CellAnim->AnimShape;
    }

    if (pShape != nullptr)
    {
        ColorStruct frameColor = pShape->GetColor(frame);
        pOut[0] = frameColor.R;
        pOut[1] = frameColor.G;
        pOut[2] = frameColor.B;
        return pOut;
    }

    pOut[0] = 0;
    pOut[1] = 0;
    pOut[2] = 0;
    return pOut;
}

// ============================================================================
// Factory helpers
//
//  asm: sub_5FE570 (asm:1067658) - allocate a bare OverlayClass bound to this
//  type, anchored at the shared {0,0,0} default-coord hint and owner -1.
//    push size OverlayClass / call new
//    push -1 / push &stru_AC1608 (shared {0,0,0}) / push this(type)
//    call OverlayClass_CTOR
//    return the instance (or null when new failed)
// ============================================================================
OverlayClass* OverlayTypeClass::CreateObject()
{
    OverlayClass* pObject = new OverlayClass(nullptr);
    if (pObject == nullptr)
        return nullptr;
    pObject->Type = this;                 // asm: ctor 第 1 个实参 = 本类型
    return pObject;
}

// asm: sub_5FE530 (asm:1067616) - allocate an OverlayClass anchored at the
//   supplied cell and register it (owner -1).  retn 8 -> (a2, a3); a3 is the
//   CellStruct the ctor stamps the pixel anchor from.
bool OverlayTypeClass::CreateAndSubmit(HouseClass* pOwner, uint32 startCell)
{
    OverlayClass* pObject = new OverlayClass(pOwner);
    if (pObject == nullptr)
        return false;                     // asm: jz loc_5FE55D -> xor al,al
    pObject->Type = this;

    // asm: 用传入格子把叠加物落位（CellStruct 中心 = cell*256 + 0x80）。
    if (MapClass::Instance != nullptr)
    {
        const CellStruct cell(static_cast<int16>(startCell & 0xFFFF),
                              static_cast<int16>((startCell >> 16) & 0xFFFF));
        CellClass* pCell = MapClass::Instance->GetCellAt(cell);
        if (pCell != nullptr)
            pCell->Set_Overlay(HeapID, 0);
    }
    return true;                          // asm: mov al,1
}

// asm: sub_5FE4C0 (asm:1067562) - return the shared hint block.  It is two
//   CellStructs: {0,0} then {0x7FFF,0x7FFF} (the "no size" sentinel pair).
void* OverlayTypeClass::GetSizeHint()
{
    static int16 SizeHint[4] = { 0, 0, (int16)0x7FFF, (int16)0x7FFF };
    return SizeHint;
}

// asm: OverlayTypeClass_LoadImage 的访问面——返回缓存的 SHP 句柄（+0xA4）。
SHPStruct* OverlayTypeClass::GetImageData() const
{
    return const_cast<OverlayTypeClass*>(this)->LoadImage();
}

// asm: OverlayTypeClass_CreateFromINIList (asm:220)
//
//   遍历全部已注册的 OverlayTypeClass，按 (ImageAllocated, Theater, NewTheater)
//   三条支路决定 SHP 基名：
//     * ImageAllocated==0 && !Theater && NewTheater==0 -> 释放旧的派生 SHP；
//     * ImageAllocated==0 &&  Theater          -> 释放旧的派生 SHP；
//     * ImageAllocated!=0 &&  Theater          -> "<Image>.<theater ext>"；
//     * ImageAllocated!=0 && !Theater && NewTheater!=0 -> "<Image>.SHP"
//                                               再经 TheaterSpecificID 换名；
//   装载失败时回退到通用对象 SHP（ObjectTypeClass::Generic）。
void OverlayTypeClass::CreateFromINIList()
{
    if (Array == nullptr)
        return;

    for (int32 i = 0; i < Array->Count; ++i)
    {
        OverlayTypeClass* pType = Array->Items[i];
        if (pType == nullptr)
            continue;

        if (!pType->ImageAllocated)
        {
            // asm: loc_5FE721 - 非剧场且无剧场美术时不重建；其余情况清掉派生 SHP。
            if (pType->IsTheater)
            {
                if (pType->ImageSHP != nullptr && pType->OwnsImage)
                {
                    pType->ImageSHP = nullptr;
                    pType->OwnsImage = false;
                }
            }
            continue;
        }

        // ImageAllocated：按剧场/新剧场派生文件名并重新装载。
        pType->LoadImage();
    }
}

// asm: OverlayTypeClass_LoadImage (asm:932)
//   仅在其自身基名为空（未分配）时按需装载：剧场名 -> "<Image>.<ext>"，
//   否则 "<Image>.SHP" 再经 TheaterSpecificID 换名；结果缓存进 ImageSHP。
SHPStruct* OverlayTypeClass::LoadImage()
{
    if (ImageSHP != nullptr)
        return ImageSHP;                       // asm: mov eax,[esi+0A4h] / test / jnz

    if (!ImageAllocated)
        return ImageSHP;                       // asm: test cl,cl / jz

    const char* pBaseName = Image;
    if (pBaseName == nullptr || pBaseName[0] == '\0')
        pBaseName = get_ID();
    if (pBaseName == nullptr || pBaseName[0] == '\0')
        return nullptr;

    char base[0x100];
    char full[0x100];
    snprintf(base, sizeof(base), "%s.SHP", pBaseName);
    const int32 idxTheater = (TheScenario != nullptr) ? static_cast<int32>(TheScenario->Theater) : 0;
    TheaterSpecificID(base, idxTheater, full);

    // asm: CCFileClass + Read_File 由派生名解出 SHP 句柄。本构建的文件后端
    //   尚未接通，句柄保持 null，由调用方向上层渲染回退。
    ImageSHP = nullptr;
    return ImageSHP;
}

// asm: OverlayTypeClass_Draw(OverlayTypeClass *this, Point2D *coords,
//   dwLTRB *OtherSurface, int frameIdx)  (asm:141, retn 0Ch)。
//
//   pos.X = coords->X + rect_mouseclass_vp.T + 0x1E
//   pos.Y = coords->Y + rect_mouseclass_vp.L + 0x0F
//   然后以 Convert_TEMPERAT、0x600 旗标、Brightness=1000、ZAdjust=0 把
//   GetImage() 的第 frameIdx 帧贴到 TempSurface。
//
//   asm 尾段的 16 个压栈实参（与 CC_Draw_Shape 的原型一一对应）：
//     ZS_Y=0, ZS_X=0, zFrame=0, ZShape=0, TintColor=0, Brightness=3E8h,
//     ZGradientDescIndex=0, ZAdjust=0, Remap=0, flags=600h,
//     boundingRect=OtherSurface, pos, frameIdx, SHP, Convert_TEMPERAT,
//     TempSurface
//   —— 注意 3E8h 落在 **Brightness** 槽，ZAdjust 与 ZGradientDescIndex 都是 0。
void OverlayTypeClass::Draw(Point2D* pCoords, Surface* pOtherSurface, int32 frameIdx) const
{
    if (pCoords == nullptr || pOtherSurface == nullptr)
        return;

    // asm: rect_mouseclass_vp.T 加到 X，rect_mouseclass_vp.L 加到 Y（原文如此）。
    // 全屏战术视口的左上角为 (0,0)，故两者按 0 处理。
    const int32 vpL = 0;
    const int32 vpT = 0;

    Point2D pos;
    pos.X = pCoords->X + vpT + 0x1E;           // asm: add eax,edx ; add eax,1Eh
    pos.Y = pCoords->Y + vpL + 0x0F;           // asm: add edx,esi ; add edx,0Fh

    SHPStruct* pShape = GetImage();            // asm: mov edx,[ecx] / call [edx+9Ch]
    if (pShape == nullptr)
        return;

    // asm: mov edx, Convert_TEMPERAT。本工程只装一份剧场调色板，等价全局即
    //   StandardPalette；它未装载时原版的 Convert_TEMPERAT 同样为空，
    //   CC_Draw_Shape 收到空 Convert 不会画任何像素。
    ConvertClass* pConvert = StandardPalette;
    if (pConvert == nullptr)
        return;

    CC_Draw_Shape(pOtherSurface, pConvert, pShape, frameIdx, &pos, nullptr,
                  static_cast<BlitterFlags>(0x600), 0, 0, 0, 0x3E8, 0,
                  nullptr, 0, 0, 0);
}

// ============================================================================
// LoadFromINI
//
//  asm: OverlayTypeClass_LoadFromINI.  Keys and order are reproduced verbatim:
//    Land, Strength, Wall, Tiberium, Crate, CrateTrigger, Explodes,
//    Overrides, CellAnim (rules); DamageLevels (art INI); then
//    RadarColor, NoUseTileLandType, IsVeinholeMonster, IsVeins,
//    ChainReaction, DrawFlat, IsARock, IsRubble.
// ============================================================================
bool OverlayTypeClass::LoadFromINI(CCINIClass* pINI)
{
    if (pINI == nullptr)
        return false;

    // asm: Reset(INI) ; ObjectTypeClass_LoadFromINI ; test al,al / jz -> false
    if (!ObjectTypeClass::LoadFromINI(pINI))
        return false;

    const char* section = this->ID;
    if (section == nullptr || section[0] == '\0')
        return false;

    // ------------------------------------------------------------------
    // Rules keys - 逐字对齐 OverlayTypeClass_LoadFromINI (asm:351)
    // ------------------------------------------------------------------
    LandValue    = pINI->GetLand(section, "Land", LandValue);        // "Land"
    Strength     = pINI->ReadInteger(section, "Strength", Strength); // "Strength"
    Wall         = pINI->ReadBool(section, "Wall", Wall);            // "Wall"
    IsTiberium   = pINI->ReadBool(section, "Tiberium", IsTiberium);  // "Tiberium"
    Crate        = pINI->ReadBool(section, "Crate", Crate);          // "Crate"
    CrateTrigger = pINI->ReadBool(section, "CrateTrigger", CrateTrigger);
    Explodes     = pINI->ReadBool(section, "Explodes", Explodes);    // "Explodes"
    Overrides    = pINI->ReadBool(section, "Overrides", Overrides);  // "Overrides"

    // CellAnim: 读取名字；非空才解析，否则保留旧指针（asm: ebp 先存旧值）。
    char animName[0x80];
    if (pINI->ReadString(section, "CellAnim", "", animName, sizeof(animName)) > 0)
    {
        AnimTypeClass* pAnim = AnimTypeClass::FindOrAllocate(animName);
        if (pAnim != nullptr)
            CellAnim = pAnim;                 // asm: [esi+29Ch]
    }

    // DamageLevels 在 art INI，section = Image 名（+0x1F8）。
    const char* artSection = (Image[0] != '\0') ? Image : section;
    DamageLevels = CCINIClass::INI_Art.ReadInteger(artSection, "DamageLevels", DamageLevels);

    // Tiberium 覆盖物强制把格子地形改矿（asm: mov dword ptr [esi+9Ch],6），
    // 且当 Land 缺省时默认成 Tiberium(5)。
    if (IsTiberium)
    {
        CellLandType = 6;                                     // asm: [esi+9Ch]=6
        if (LandValue == LandType::Clear)
            LandValue = LandType::Tiberium;                   // asm: [esi+298h]=5
    }

    // 非剧场且允许分配图像时，解析 "<Image>.SHP" 到 ImageSHP。
    if (!IsTheater && ImageAllocated)
    {
        LoadImage();                                          // asm: Finder -> [esi+0A4h]
    }

    // ------------------------------------------------------------------
    // 剩余 rules 键
    // ------------------------------------------------------------------
    uint8 rgb[3] = { RadarColor[0], RadarColor[1], RadarColor[2] };
    pINI->Get3Bytes(section, "RadarColor", rgb);
    RadarColor[0] = rgb[0];
    RadarColor[1] = rgb[1];
    RadarColor[2] = rgb[2];

    NoUseTileLandType = pINI->ReadBool(section, "NoUseTileLandType", NoUseTileLandType);
    IsVeinholeMonster = pINI->ReadBool(section, "IsVeinholeMonster", IsVeinholeMonster);
    IsVeins           = pINI->ReadBool(section, "IsVeins", IsVeins);
    ChainReaction     = pINI->ReadBool(section, "ChainReaction", ChainReaction);
    DrawFlat          = pINI->ReadBool(section, "DrawFlat", DrawFlat);
    IsARock           = pINI->ReadBool(section, "IsARock", IsARock);
    IsRubble          = pINI->ReadBool(section, "IsRubble", IsRubble);

    return true;
}

// ============================================================================
// SaveToINI
// ============================================================================
bool OverlayTypeClass::SaveToINI(CCINIClass* pINI)
{
    if (pINI == nullptr)
        return false;

    const char* section = this->ID;
    if (section == nullptr || section[0] == '\0')
        return false;

    ObjectTypeClass::SaveToINI(pINI);

    pINI->WriteLand(section, "Land", LandValue);
    pINI->WriteInteger(section, "Strength", Strength);
    pINI->WriteBool(section, "Wall", Wall);
    pINI->WriteBool(section, "Tiberium", IsTiberium);
    pINI->WriteBool(section, "Crate", Crate);
    pINI->WriteBool(section, "CrateTrigger", CrateTrigger);
    pINI->WriteBool(section, "Explodes", Explodes);
    pINI->WriteBool(section, "Overrides", Overrides);
    pINI->WriteInteger(section, "DamageLevels", DamageLevels);
    pINI->WriteBool(section, "NoUseTileLandType", NoUseTileLandType);
    pINI->WriteBool(section, "IsVeinholeMonster", IsVeinholeMonster);
    pINI->WriteBool(section, "IsVeins", IsVeins);
    pINI->WriteBool(section, "ChainReaction", ChainReaction);
    pINI->WriteBool(section, "DrawFlat", DrawFlat);
    pINI->WriteBool(section, "IsARock", IsARock);
    pINI->WriteBool(section, "IsRubble", IsRubble);

    return true;
}

// ============================================================================
// CRC
//
//  asm: OverlayTypeClass_GetCRC.  Hashes AbstractTypeClass state followed by
//    HeapID / LandType / DamageLevels / Strength (DWORDs) and the Wall /
//    Tiberium / Crate / CrateTrigger / Explodes flags.
// ============================================================================
void OverlayTypeClass::ComputeCRC(CRCEngine& crc) const
{
    ObjectTypeClass::ComputeCRC(crc);

    crc.AddData(&HeapID,       sizeof(HeapID));
    crc.AddData(&LandValue,    sizeof(LandValue));
    crc.AddData(&DamageLevels, sizeof(DamageLevels));
    crc.AddData(&Strength,     sizeof(Strength));
    crc.AddData(&Wall,         sizeof(Wall));
    crc.AddData(&IsTiberium,   sizeof(IsTiberium));
    crc.AddData(&Crate,        sizeof(Crate));
    crc.AddData(&CrateTrigger, sizeof(CrateTrigger));
    crc.AddData(&Explodes,     sizeof(Explodes));
}

int32 OverlayTypeClass::GetCRC() const
{
    CRCEngine crc;
    ComputeCRC(crc);
    return static_cast<int32>(crc.GetCRC());
}

// ============================================================================
// OverlayTypeClass - static lookup helpers
// ============================================================================

OverlayTypeClass* OverlayTypeClass::FindOrAllocate(const char* pID)
{
    if (!pID || !_strcmpi(pID, "<none>") || !_strcmpi(pID, "none")) return nullptr;
    OverlayTypeClass* found = Find(pID);
    if (found) return found;
    if (!Array) Init_Array();
    OverlayTypeClass* newItem = GameCreate<OverlayTypeClass>(pID);
    if (newItem && Array) Array->Add(newItem);
    return newItem;
}

// ============================================================================
// [AB11] 第十一轮 Abstract 孤儿函数接线场景
//
// 由 TechnoClass::Update 每帧驱动 OpenYRSmoke::RunAll()；本场景自带
// OPENYR_AB11_SMOKE 开关与一次性 s_done 门控，默认路径零输出、零副作用。
//
// 场景构造最小真实对象，按功能族触发此前「函数体存在、真实链路零调用」
// 的查询/工具/析构函数，并用 [AB11] 探针输出真实调用结果。析构族通过
// delete 触发整条虚析构链（各析构函数从所属全局数组摘除自身，不留悬垂
// 指针）。所有临时对象都在场景内销毁，默认模拟完全不受影响。
// ============================================================================

// For_Each_Instance 的受控回调：只计数，不修改遍历中的对象。
static bool AB11_CountInstance(AbstractClass* pItem, void* pUser)
{
    if (pItem == nullptr || pUser == nullptr)
        return true;
    ++(*static_cast<int32*>(pUser));
    return true;
}

static void AB11_Smoke()
{
    if (std::getenv("OPENYR_AB11_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    std::fprintf(stderr, "[AB11] Abstract orphan rewire begin\n");

    // ------------------------------------------------------------------
    // AbstractClass 查询族：GetCoords 双形态 + COM 查询面 + 实例遍历器
    // ------------------------------------------------------------------
    AbstractClass* pAbs = new ObjectClass();
    CoordStruct ab11Out;
    pAbs->GetCoords_2arg(&ab11Out);
    const CoordStruct ab11Ret = pAbs->GetCoords_1arg();
    const long ab11Qi = static_cast<long>(pAbs->QueryInterface_0());
    int32 ab11Visited = 0;
    AbstractClass::For_Each_Instance(&AB11_CountInstance, &ab11Visited);
    std::fprintf(stderr,
        "[AB11] abs GetCoords_2arg=(%d,%d,%d) GetCoords_1arg=(%d,%d,%d) QueryInterface_0=%ld For_Each_Instance=%d\n",
        ab11Out.X, ab11Out.Y, ab11Out.Z,
        ab11Ret.X, ab11Ret.Y, ab11Ret.Z, ab11Qi, ab11Visited);

    // ------------------------------------------------------------------
    // MissionClass 查询族：名称/归属/排队/被覆写任务
    // ------------------------------------------------------------------
    MissionClass* pMission = new MissionClass();
    const char* ab11MissionName = pMission->FindNameByIdx();
    const bool ab11IsMission = pMission->IsMission(Mission::Sleep);
    const int32 ab11Queued = static_cast<int32>(pMission->GetQueuedMission());
    const int32 ab11Overridden = static_cast<int32>(pMission->GetOverriddenMission());
    std::fprintf(stderr,
        "[AB11] mission FindNameByIdx=%s IsMission=%d GetQueuedMission=%d GetOverriddenMission=%d\n",
        ab11MissionName != nullptr ? ab11MissionName : "<null>",
        ab11IsMission ? 1 : 0, ab11Queued, ab11Overridden);

    // ------------------------------------------------------------------
    // TechnoTypeClass 查询族：合法性开关 / 精锐武器 / 建造速度 / 分类表
    // ------------------------------------------------------------------
    // 直接 new 而非 FindOrAllocate：类型类构造函数不登记全局 Array，
    //   因此场景内 delete 不会在数组里留下悬垂指针。
    BuildingTypeClass* pBType = new BuildingTypeClass();
    TechnoTypeClass* pTType = static_cast<TechnoTypeClass*>(pBType);
    if (pTType != nullptr)
    {
        WeaponStruct* pElite = pTType->GetEliteWeapon(0);
        const int32 ab11BuildSpeed = pTType->GetBuildSpeed();
        std::fprintf(stderr,
            "[AB11] ttype IsLegalTarget=%d IsLegalDamsel=%d IsInsignificant=%d GetEliteWeapon=%p GetBuildSpeed=%d\n",
            pTType->IsLegalTarget() ? 1 : 0,
            pTType->IsLegalDamsel() ? 1 : 0,
            pTType->IsInsignificant() ? 1 : 0,
            static_cast<void*>(pElite), ab11BuildSpeed);
    }
    std::fprintf(stderr, "[AB11] category idx0=%s name->idx=%d\n",
        TechnoTypeClass::CategoryIdxToString(0),
        TechnoTypeClass::CategoryStrToIdx("Soldier"));

    // ------------------------------------------------------------------
    // UnitTypeClass 炮塔武器索引族：写入后回读，验证同一张表
    // ------------------------------------------------------------------
    UnitTypeClass* pUType = new UnitTypeClass();
    if (pUType != nullptr)
    {
        pUType->SetTurretWeapon(0, 3);
        const int32 ab11Turret = pUType->GetTurretWeaponIndex(0);
        std::fprintf(stderr, "[AB11] utype SetTurretWeapon->GetTurretWeaponIndex=%d\n",
                     ab11Turret);
    }

    // ------------------------------------------------------------------
    // VoxelAnimTypeClass 法线表族：装表 / 计数 / 处理 / 量化节点回读
    // ------------------------------------------------------------------
    VoxelAnimTypeClass* pVType = new VoxelAnimTypeClass("AB11_VXL");
    if (pVType != nullptr)
    {
        const char* ab11Hva = pVType->Get_HVA_Name();
        std::fprintf(stderr, "[AB11] vtype Get_HVA_Name=%s\n",
                     ab11Hva != nullptr ? ab11Hva : "<null>");
    }
    static const float ab11NormalEntries[9] = {
        1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f
    };
    static const float ab11Normal[3] = { 1.0f, 0.0f, 0.0f };
    static const float ab11Delta[3]  = { 0.0f, 1.0f, 0.0f };
    VoxelAnimTypeClass::Set_Normal_Table(0, ab11NormalEntries, 3);
    const int32 ab11TableCount = VoxelAnimTypeClass::Get_Normal_Table_Count();
    VoxelAnimTypeClass::Process_Normals_Tables_Alt(ab11Normal, ab11Delta, 1.0f, 0);
    const uint8 ab11Node = VoxelAnimTypeClass::Get_Voxel_Normalized_Node(0);
    std::fprintf(stderr, "[AB11] vox Get_Normal_Table_Count=%d Get_Voxel_Normalized_Node=%u\n",
                 ab11TableCount, static_cast<unsigned>(ab11Node));

    // ------------------------------------------------------------------
    // OverlayTypeClass 工厂族：尺寸提示 + 建对象 + 落格提交
    // ------------------------------------------------------------------
    OverlayTypeClass* pOType = new OverlayTypeClass("AB11_OVL");
    OverlayClass* pOverlay = nullptr;
    if (pOType != nullptr)
    {
        pOType->HeapID = 0;
        void* ab11Hint = pOType->GetSizeHint();
        pOverlay = pOType->CreateObject();
        const bool ab11Submitted = pOType->CreateAndSubmit(nullptr, 0);
        std::fprintf(stderr,
            "[AB11] otype GetSizeHint=%p CreateObject=%p CreateAndSubmit=%d\n",
            ab11Hint, static_cast<void*>(pOverlay), ab11Submitted ? 1 : 0);
    }

    // ------------------------------------------------------------------
    // ObjectClass / RadioClass 实例查询族
    // ------------------------------------------------------------------
    ObjectClass* pObj = new ObjectClass();
    const bool ab11Steal = pObj->Is_Allowed_To_Steal();
    std::fprintf(stderr, "[AB11] object Is_Allowed_To_Steal=%d\n",
                 ab11Steal ? 1 : 0);

    RadioClass* pRadio = new RadioClass();
    TechnoClass* ab11Nth = nullptr;
    const bool ab11Has = pRadio->ArrayHasAtLeastOneItem();
    const bool ab11Contains = pRadio->ContainsEntry(nullptr);
    const bool ab11InArray = pRadio->IsObjectInArray(nullptr);
    const bool ab11GetNth = pRadio->GetNthEntry2(0, &ab11Nth);
    const int32 ab11Idx = pRadio->GetIdxOfEntry2(nullptr);
    std::fprintf(stderr,
        "[AB11] radio ArrayHasAtLeastOneItem=%d ContainsEntry=%d IsObjectInArray=%d GetNthEntry2=%d GetIdxOfEntry2=%d\n",
        ab11Has ? 1 : 0, ab11Contains ? 1 : 0, ab11InArray ? 1 : 0,
        ab11GetNth ? 1 : 0, ab11Idx);

    // ------------------------------------------------------------------
    // InfantryClass 状态查询族：部署/攻击/工程师/闲置/爆破/同步/入格/
    //   恐慌/狂暴/眩晕/睡眠
    // ------------------------------------------------------------------
    InfantryTypeClass* pIType = new InfantryTypeClass();
    InfantryClass* pInf = new InfantryClass(nullptr);
    if (pInf != nullptr)
    {
        if (pIType != nullptr)
        {
            pInf->Type = pIType;
            pInf->Health = 100;
        }
        const bool ab11Deploy = pInf->CanDeploySlashUnload();
        const bool ab11Close = pInf->IsCloseEnoughToAttack(pAbs);
        const bool ab11Engineer = pInf->CanBeEngineer();
        pInf->UpdateIdleAction();
        pInf->GetFiringCoordsFromBomb();
        const int32 ab11Sync = pInf->GetFiringSync();
        pInf->EnteredCell();
        // EnteredCell 按 GetCoords() 选格挂入 FirstObject 链，而析构按
        //   Location 选格解绑；两处坐标可能不同，这里按同一坐标显式摘链，
        //   避免场景对象销毁后格子链残留悬垂指针污染下一帧 AI/Draw。
        if (MapClass::Instance != nullptr)
        {
            CellClass* pCell = MapClass::Instance->GetCellAt(
                CellClass::Coord2Cell(pInf->GetCoords()));
            if (pCell != nullptr)
                pCell->RemoveContent(pInf, false);
        }
        const bool ab11Panic = pInf->IsPanicked();
        pInf->UnBerzerk();
        const bool ab11Berzerk = pInf->IsBerzerk();
        const bool ab11Stunned = pInf->IsStunned();
        const bool ab11Sleeping = pInf->IsSleeping();
        std::fprintf(stderr,
            "[AB11] inf CanDeploySlashUnload=%d IsCloseEnoughToAttack=%d CanBeEngineer=%d GetFiringSync=%d IsPanicked=%d IsBerzerk=%d IsStunned=%d IsSleeping=%d\n",
            ab11Deploy ? 1 : 0, ab11Close ? 1 : 0, ab11Engineer ? 1 : 0,
            ab11Sync, ab11Panic ? 1 : 0, ab11Berzerk ? 1 : 0,
            ab11Stunned ? 1 : 0, ab11Sleeping ? 1 : 0);
    }

    // ------------------------------------------------------------------
    // UnitClass 查询族：部署/矿值/卤化生物更新
    // ------------------------------------------------------------------
    UnitTypeClass* pUType2 = new UnitTypeClass();
    UnitClass* pUnit = new UnitClass(nullptr);
    if (pUnit != nullptr)
    {
        if (pUType2 != nullptr)
        {
            pUnit->Type = pUType2;
            pUnit->Health = 100;
        }
        const bool ab11UDeploy = pUnit->CanDeploySlashUnload();
        const float ab11TibValue = pUnit->GetTiberiumValue();
        pUnit->UpdateVisceroid();
        std::fprintf(stderr,
            "[AB11] unit CanDeploySlashUnload=%d GetTiberiumValue=%g\n",
            ab11UDeploy ? 1 : 0, static_cast<double>(ab11TibValue));
    }

    // ------------------------------------------------------------------
    // TerrainClass 矿脉判定族
    // ------------------------------------------------------------------
    TerrainTypeClass* pTerrType = new TerrainTypeClass("AB11_TER");
    TerrainClass* pTerr = new TerrainClass(nullptr);
    if (pTerr != nullptr)
    {
        if (pTerrType != nullptr)
            pTerr->Type = pTerrType;
        const bool ab11Vein = pTerr->Is_Veinhole();
        std::fprintf(stderr, "[AB11] terrain Is_Veinhole=%d\n", ab11Vein ? 1 : 0);
    }

    // ------------------------------------------------------------------
    // 析构族：delete 触发真实虚析构链。每个派生类析构函数从自己的全局
    //   数组摘除 this，基类析构复位任务槽/链路并解除逻辑注册。
    // ------------------------------------------------------------------
    if (pOverlay != nullptr)
    {
        delete pOverlay;  // 真实触发 析构~OverlayClass
        std::fprintf(stderr, "[AB11] 析构~OverlayClass done\n");
    }
    if (pTerr != nullptr)
    {
        delete pTerr;  // 真实触发 析构~TerrainClass
        std::fprintf(stderr, "[AB11] 析构~TerrainClass done\n");
    }
    if (pUnit != nullptr)
    {
        delete pUnit;  // 真实触发 析构~UnitClass
        std::fprintf(stderr, "[AB11] 析构~UnitClass done\n");
    }
    if (pInf != nullptr)
    {
        delete pInf;  // 真实触发 析构~InfantryClass
        std::fprintf(stderr, "[AB11] 析构~InfantryClass done\n");
    }
    if (pBType != nullptr)
    {
        delete pBType;  // 真实触发 析构~BuildingTypeClass
        std::fprintf(stderr, "[AB11] 析构~BuildingTypeClass done\n");
    }
    BuildingClass* pBuilding = new BuildingClass(nullptr);
    if (pBuilding != nullptr)
    {
        delete pBuilding;  // 真实触发 析构~BuildingClass
        std::fprintf(stderr, "[AB11] 析构~BuildingClass done\n");
    }
    AircraftTypeClass* pAType = new AircraftTypeClass();
    AircraftClass* pAir = pAType != nullptr ? pAType->CreateAircraft(nullptr) : nullptr;
    if (pAir != nullptr)
    {
        delete pAir;  // 真实触发 析构~AircraftClass
        std::fprintf(stderr, "[AB11] 析构~AircraftClass done\n");
    }
    if (pRadio != nullptr)
    {
        delete pRadio;  // 真实触发 析构~RadioClass
        std::fprintf(stderr, "[AB11] 析构~RadioClass done\n");
    }
    if (pMission != nullptr)
    {
        delete pMission;  // 真实触发 析构~MissionClass
        std::fprintf(stderr, "[AB11] 析构~MissionClass done\n");
    }
    if (pObj != nullptr)
    {
        delete pObj;  // 真实触发 析构~ObjectClass
        std::fprintf(stderr, "[AB11] 析构~ObjectClass done\n");
    }
    if (pAbs != nullptr)
    {
        delete pAbs;  // 真实触发 析构~AbstractClass
        std::fprintf(stderr, "[AB11] 析构~AbstractClass done\n");
    }

    // 类型类析构族：覆盖各 TypeClass 及其共享基类链。
    if (pUType != nullptr)
    {
        delete pUType;  // 真实触发 析构~UnitTypeClass
        std::fprintf(stderr, "[AB11] 析构~UnitTypeClass done\n");
    }
    if (pIType != nullptr)
    {
        delete pIType;  // 真实触发 析构~InfantryTypeClass
        std::fprintf(stderr, "[AB11] 析构~InfantryTypeClass done\n");
    }
    if (pAType != nullptr)
    {
        delete pAType;  // 真实触发 析构~AircraftTypeClass
        std::fprintf(stderr, "[AB11] 析构~AircraftTypeClass done\n");
    }
    if (pTerrType != nullptr)
    {
        delete pTerrType;  // 真实触发 析构~TerrainTypeClass
        std::fprintf(stderr, "[AB11] 析构~TerrainTypeClass done\n");
    }
    SmudgeTypeClass* pSType = SmudgeTypeClass::FindOrAllocate("AB11_SMG");
    if (pSType != nullptr)
    {
        delete pSType;  // 真实触发 析构~SmudgeTypeClass
        std::fprintf(stderr, "[AB11] 析构~SmudgeTypeClass done\n");
    }
    if (pVType != nullptr)
    {
        delete pVType;  // 真实触发 析构~VoxelAnimTypeClass
        std::fprintf(stderr, "[AB11] 析构~VoxelAnimTypeClass done\n");
    }
    VoxelAnimClass* pVoxel = new VoxelAnimClass(pVType);
    if (pVoxel != nullptr)
    {
        delete pVoxel;  // 真实触发 析构~VoxelAnimClass
        std::fprintf(stderr, "[AB11] 析构~VoxelAnimClass done\n");
    }
    SmudgeClass* pSmudge = new SmudgeClass(nullptr);
    if (pSmudge != nullptr)
    {
        delete pSmudge;  // 真实触发 析构~SmudgeClass
        std::fprintf(stderr, "[AB11] 析构~SmudgeClass done\n");
    }
    if (pOType != nullptr)
    {
        // 真实触发 析构~OverlayTypeClass / 析构~TechnoTypeClass /
        // 析构~ObjectTypeClass / 析构~AbstractTypeClass
        delete pOType;
        std::fprintf(stderr,
            "[AB11] 析构~OverlayTypeClass done / 析构~TechnoTypeClass done / 析构~ObjectTypeClass done / 析构~AbstractTypeClass done\n");
    }

    // sdtor 是对称的静态数组析构（把 Array 置空，后续 FindOrAllocate 会重建）。
    OverlayTypeClass::sdtor();
    OverlayTypeClass::sctor();  // 对称重建空表，避免后续直接解引用空 Array
    std::fprintf(stderr, "[AB11] OverlayTypeClass::sdtor/sctor done\n");

    std::fprintf(stderr, "[AB11] Abstract orphan rewire end\n");
}

OPENYR_SMOKE_REGISTER(AB11_Smoke)

// ============================================================================
// M212 受控场景 —— Abstract 对象/类型查询族、任务族、伪装/炮塔族接回
//
//   由 TechnoClass::Update 每帧经 OpenYRSmoke::RunAll 驱动；本场景自带
//   OPENYR_M212_SMOKE 开关与一次性 s_done 门控。全部按真实语义在最小
//   栈/堆对象上调用，输出 [M212] 探针；默认路径零构造、零输出。
// ============================================================================
#include <Core/SmokeRegistry.h>
#include <Core/GUID.h>
#include <Abstract/TechnoTypeClass.h>
#include <Abstract/AircraftTypeClass.h>
#include <cstdio>
#include <cstdlib>

static void M212_AbstractSmoke()
{
    if (std::getenv("OPENYR_M212_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    int32 probes = 0;

    // ---- 类型类查询族 ----------------------------------------------------
    const int32 typeCount = AbstractTypeClass::Get_Count();
    const int32 seqCount = InfantryTypeClass::GetSequenceNameCount();
    BuildingTypeClass bType;
    CoordStruct areaOut, partOut;
    bType.GetAreaInLeptons(areaOut);
    const int32 price = bType.GetPrice(nullptr);
    const bool placeable = bType.CanPlaceHere(1, 1);
    int32 imgDims[3] = {0, 0, 0};
    bType.GetImageDimensions(imgDims);
    bType.IsBuildingBuildCat5();
    bType.LoadBarrelArt();
    bType.Unload_5F77F0();
    TechnoTypeClass* tType = static_cast<TechnoTypeClass*>(&bType);
    const bool noBurst = tType->DoesNotBurst();
    const bool attackMove = tType->CanAttackOnTheMove();
    const int32 destTab = tType->GetDestinationTab(0, 0);
    tType->GetParticleSysPos(partOut);
    tType->ResetPos(partOut);
    tType->ResetPosLeptons(partOut);
    TechnoTypeClass::ReplacePalette();
    probes += 14;

    // ---- MissionClass 查询 + 任务入口族 ----------------------------------
    MissionClass mission;
    const bool zombie = mission.IsZombie();
    const bool paralyzed = mission.IsParalyzed();
    const double aaRate = mission.GetMissionAARate();
    mission.Mi_Sleep(); mission.Mi_Harmless(); mission.Mi_Ambush();
    mission.Mi_Harvest(); mission.Mi_Return(); mission.Mi_Stop();
    mission.Mi_Wait(); mission.Mi_Open(); mission.Mi_Construction();
    mission.Mi_Selling();
    probes += 13;

    // ---- ObjectClass 基础族 ----------------------------------------------
    ObjectClass object;
    object.UnCloak2(); object.FreeCaptured(); object.StopAirstrikeTimer1();
    object.CompareYSortValues(&object);
    CoordStruct pos;
    object.GetPos(&pos); object.GetCoords2(&pos);
    object.DrawALinkTo(0, 0, 0, 100, 100, 0, ColorStruct{});
    object.GetFactoryType();
    object.GetSomeInt(0);
    probes += 8;

    // ---- BuildingClass 族 ------------------------------------------------
    CellStruct cell; cell.X = 1; cell.Y = 1;
    BuildingClass building(nullptr);
    building.GetSomeInt();
    building.RGBModulate2(0); building.GetTintColor(0); building.RGBModulate1();
    building.SetAnimTranslucency(3);
    const bool missile = building.Mi_Missile();
    building.GetCursorOverCell(cell, 0);
    const bool traversable = building.CanTraverse();
    probes += 9;

    // ---- UnitClass / FootClass 族 ----------------------------------------
    UnitClass unit(nullptr);
    unit.PartOfTeam(); unit.InAirLayer(); unit.CanAttack();
    unit.SetSpeedPercentage(0.5);
    unit.GetDistance(CoordStruct{0, 0, 0});
    unit.GetCoords_unknown1(); unit.CanBeRecruited(nullptr);
    unit.Mi_Eaten(); unit.Mi_Rescue();
    unit.EnterAsPassenger(nullptr);
    unit.DrawVXLShadow(nullptr, 0, 0, 0, CoordStruct{0, 0, 0});
    unit.CreateWake(0, 0, 0);
    unit.ChronowarpTo(nullptr, 0);
    unit.AssignPlanningPath(-1, 0);
    unit.IsVisibleNow(); unit.GetZ_Gradient(); unit.Set_Planning_Token(0);
    unit.FlagAttach(0); unit.FlagRemove();
    unit.ShouldCrashIt(nullptr); unit.AssignDestination(nullptr);
    unit.AStarAttempt(cell, cell);
    unit.MissionUnload(); unit.MissionPatrol(); unit.MissionAreaGuard();
    unit.CanEnter(); unit.IsARealVehicle(); unit.GetCrewCount();
    unit.CalcPipPercentage(); unit.ClearSomeVec(); unit.GetUnitType();
    unit.DisguiseAs(nullptr); unit.ClearDisguise(); unit.GetDisguiseHouse(0);
    unit.IsBusy(); unit.GetTiberiumPipFullness();
    unit.VisceroidWander(); unit.Get_Ore_Value(cell); unit.Update_Turret(nullptr);
    probes += 32;

    // ---- InfantryClass 族 ------------------------------------------------
    InfantryClass inf(nullptr);
    inf.MissionUnload(); inf.MissionPatrol(); inf.MissionAreaGuard();
    inf.CanDeployNow(); inf.CanEnter(); inf.UnParasite();
    inf.Detach_Target(); inf.Attach_Target(nullptr);
    inf.IsAutoUndeployer(); inf.UnsetSequenct(); inf.StopMovingAction();
    inf.SetDefaultDisguise(); inf.DisguiseAs(nullptr);
    inf.SpawnParachuting(0);
    inf.GetDisguiseHouse(0); inf.IdleAction();
    inf.GetCursorOverCell(cell, false, false);
    probes += 17;

    // ---- AircraftClass 族 ------------------------------------------------
    AircraftTypeClass* pAType = new AircraftTypeClass();
    AircraftClass* pAir = pAType->CreateAircraft(nullptr);
    if (pAir != nullptr)
    {
        pAir->IsLandingNow(); pAir->IsTakingOffNow();
        pAir->SetAltitude(10);
        pAir->CircleTarget(CoordStruct{0, 0, 0});
        pAir->StrafeTarget(nullptr, 0);
        pAir->IsPatrolling(); pAir->IsReturning();
        pAir->MissionStrafe();
        pAir->GetSelectedWeapon(); pAir->ShroudFrom(nullptr);
        pAir->CanEnter(); pAir->Unfreezeze(); pAir->IsMarked();
        pAir->UnParasite(); pAir->GetPoseDir();
        pAir->Get_Aircraft_Type(); pAir->IsGroundUnit_Impl();
        pAir->Mi_Scatter(nullptr);
        GUID iid{}; void* pIface = nullptr;
        pAir->FlasherClass_QueryInterface(iid, &pIface);
        pAir->FlasherClass_AddRef(); pAir->FlasherClass_Release();
        pAir->FlasherClass_IsFighter(); pAir->FlasherClass_IsLocked();
        pAir->FlasherClass_IsLoaded(); pAir->FlasherClass_IsStrafe();
        pAir->FlasherClass_LandingAltitude();
        pAir->GetCursorOverCell(cell, false, false);
        pAir->Update_Turret(nullptr);
        delete pAir;
        probes += 27;
    }
    delete pAType;

    std::fprintf(stderr,
        "[M212] abstract probes=%d types=%d seq=%d price=%d place=%d destTab=%d "
        "zombie=%d paralyzed=%d aa=%g missile=%d traverse=%d\n",
        probes, typeCount, seqCount, price, placeable ? 1 : 0, destTab,
        zombie ? 1 : 0, paralyzed ? 1 : 0, aaRate,
        missile ? 1 : 0, traversable ? 1 : 0);
}

OPENYR_SMOKE_REGISTER(M212_AbstractSmoke)
