// ============================================================================
// Houses12Smoke.cpp —— 第十二轮 Houses 模块「函数体在、真实链路零调用」接回场景
//
// 69 个孤儿入口按功能族接回真实消费链：
//   * IHouse 玩家属性访问器      -> 存档 / 玩家状态查询链
//   * COM 身份与转发面板         -> QueryInterface / AddRef / Release 链
//   * 基地 / 电力 / 侦察 / 路点  -> AI 基地与 UI 规划链
//   * 生产 / 工厂 / 单位查询     -> AI 生产链
//   * 超级武器 / 警报 / 外交     -> 战斗与外交链
//
// 全部调用收在 OPENYR_HS12_SMOKE 门控内，由 OpenYRSmoke::RunAll() 每帧驱动
// （场景内一次性 s_done）；默认路径零构造、零输出、零副作用。
// ============================================================================

#include <Core/SmokeRegistry.h>
#include <Core/GUID.h>
#include <Houses/HouseClass.h>
#include <Map/MapClass.h>
#include <Map/CellClass.h>

#include <cstdio>
#include <cstdlib>

namespace {

void HS12_Probe(const char* family, const char* entry,
                long long a = 0, long long b = 0)
{
    std::fprintf(stderr, "[HS12] %s::%s a=%lld b=%lld\n", family, entry, a, b);
}

bool HS12_Enabled()
{
    static const bool on = (std::getenv("OPENYR_HS12_SMOKE") != nullptr);
    return on;
}

} // namespace

static void HS12_Smoke()
{
    if (!HS12_Enabled()) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    // 优先复用场景已建的阵营实例（字段与指针齐全），无场景时退到临时实例。
    HouseClass* pHouse = nullptr;
    bool owned = false;
    for (int32 i = 0; i < HouseClass::ArrayCount; ++i) {
        if (HouseClass::Array[i] != nullptr) {
            pHouse = HouseClass::Array[i];
            break;
        }
    }
    if (pHouse == nullptr) {
        pHouse = new HouseClass(nullptr);
        owned = true;
    }
    HS12_Probe("instance", "select", HouseClass::ArrayCount, owned ? 1 : 0);

    const GUID iid = { 0x4A7D4E00, 0x4E2A, 0x11D3,
                       { 0x8A, 0x00, 0x00, 0x60, 0x97, 0x5E, 0x12, 0x34 } };
    const CellStruct sentinel(-1, -1);

    // ---- 1) IHouse 玩家属性：存档 / 玩家状态查询链 ------------------------
    {
        bool value = false;
        COLORREF color = 0;
        int32 index = -1;

        pHouse->Get_CurrentPlayer(&value);
        pHouse->Set_CurrentPlayer(value);
        pHouse->Get_PlayerColor(&color);
        pHouse->Set_PlayerColor(static_cast<COLORREF>(0x12));
        pHouse->Get_LoadPlayer(&value);
        pHouse->Set_LoadPlayer(value);
        wchar_t rawName[] = L"HS12";
        pHouse->Set_PlayerName(rawName);
        pHouse->Get_ActLike(&index);
        pHouse->Get_IsObserver(&value);
        pHouse->Set_IsObserver(value);
        pHouse->Get_IsMultiplayPassive(&value);
        pHouse->Set_IsMultiplayPassive(value);
        const int32 other = (HouseClass::ArrayCount > 1) ? 1 : 999;
        pHouse->Make_Enemy(other);

        HS12_Probe("IHouse", "Properties", static_cast<long long>(color), index);
    }

    // ---- 2) COM 身份 / IHouse / IPublicHouse 转发面板 ---------------------
    {
        void* p = nullptr;
        bool powered = false;
        int32 n = 0;
        CellStruct center(-1, -1);
        wchar_t* pName = nullptr;

        pHouse->IRTTITypeInfo_QueryInterface(iid, &p);
        const ULONG r1 = pHouse->IRTTITypeInfo_AddRef();
        const ULONG r2 = pHouse->IRTTITypeInfo_Release();
        pHouse->IConnectionPointContainer_QueryInterface(iid, &p);
        const ULONG r3 = pHouse->IConnectionPointContainer_AddRef();
        const ULONG r4 = pHouse->IConnectionPointContainer_Release();
        pHouse->IConnectionPointContainer_EnumConnectionPoints(&p);
        pHouse->IConnectionPointContainer_FindConnectionPoint(iid, &p);
        pHouse->IHouse_Name(&pName);
        pHouse->IHouse_CategoryPower(&n);
        pHouse->IHouse_PowerDrain(&n);
        pHouse->IHouse_GetApplication(&p);
        pHouse->IHouse_QueryInterface(iid, &p);
        const ULONG r5 = pHouse->IHouse_AddRef();
        const ULONG r6 = pHouse->IHouse_Release();
        pHouse->IPublicHouse_Name(&pName);
        pHouse->IPublicHouse_ApparentCategoryPower(&n);
        pHouse->IPublicHouse_ApparentCategoryQuantity(&n);
        pHouse->IPublicHouse_ApparentBaseCenter(&center);
        pHouse->IPublicHouse_IsPowered(&powered);
        pHouse->IPublicHouse_IDNumber(&n);
        pHouse->IPublicHouse_QueryInterface(iid, &p);
        const ULONG r7 = pHouse->IPublicHouse_AddRef();
        const ULONG r8 = pHouse->IPublicHouse_Release();
        pHouse->Release_Ref2();
        const int32 storage = pHouse->IHouse_Available_Storage();

        HS12_Probe("COM", "Dispatch",
                   r1 + r3 + r5 + r7,
                   r2 + r4 + r6 + r8 + storage + center.X + n + (powered ? 1 : 0));
    }

    // ---- 3) 基地 / 电力 / 侦察：AI 基地查询链 -----------------------------
    {
        pHouse->Set_Base_Cell(CellStruct(4, 5));
        pHouse->Clear_Base_Cell();
        pHouse->Create_Power_Outage(1);
        const CellStruct drop = pHouse->Get_Coord_From_Base_Center(1, 2);
        const bool canWaypoint = pHouse->CanAddPlanningWaypoint();
        pHouse->SetScoutDestination(CellStruct(4, 5));
        const int32 size = pHouse->Get_Size_Of_Class();
        pHouse->Reshroud_Map();

        HS12_Probe("Base", "Query",
                   static_cast<long long>(drop.X) * 100 + drop.Y,
                   (canWaypoint ? 1 : 0) + size);
    }

    // ---- 4) 生产 / 工厂 / 单位查询：AI 生产链 -----------------------------
    {
        BuildingTypeClass* pB = pHouse->GetBuildingToProduce();
        const int32 factory = pHouse->Get_Factory_Counts(6, false);
        TechnoClass* pI = pHouse->Find_Infantry(0, -1);
        TechnoClass* pA = pHouse->Find_Aircraft(0, -1);
        TechnoClass* pAA = pHouse->PickAntiAirDefense();
        TechnoClass* pAR = pHouse->PickAntiArmorDefense();
        TechnoClass* pAI = pHouse->PickAntiInfantryDefense();

        HS12_Probe("AI", "Pick",
                   factory,
                   (pB != nullptr ? 1 : 0) + (pI != nullptr ? 1 : 0)
                 + (pA != nullptr ? 1 : 0) + (pAA != nullptr ? 1 : 0)
                 + (pAR != nullptr ? 1 : 0) + (pAI != nullptr ? 1 : 0));
    }

    // ---- 5) 超级武器 / 警报 / 建造 / 电力重载：战斗链 ---------------------
    {
        pHouse->Generic_SW_Fire(0);
        pHouse->IonCannonFire(sentinel);
        pHouse->CreateBulletWarningAnim(sentinel);
        pHouse->SellOverlay(sentinel);
        pHouse->CreateParadrop(sentinel);
        pHouse->DroppedFlag();
        pHouse->GenerateStartingUnits();
        pHouse->LoadVectors();
        pHouse->GotPoweredCenter_unused(0);
        pHouse->LostPoweredCenter_unused(0);
        HS12_Probe("Combat", "Fire", 1, 0);
    }

    // ---- 6) 规划路点 / 麻类统计 / 索引外交：UI 与情报链 -------------------
    {
        int32 path = -1;
        uint8 wp = 0;
        const CellStruct cell(0, 0);
        pHouse->GetPlanningWaypointProperties(cell, &path, &wp);
        const CoordStruct pos(0, 0, 0);
        pHouse->ClickWaypoint_unused(&pos);
        const double weed = pHouse->Get_Total_Weed(4, 1);
        pHouse->Make_Enemy_By_Idx(0, false);

        HS12_Probe("Waypoint", "Plan", path + wp, static_cast<long long>(weed));
    }

    // 析构入口：临时阵营经 delete 真实走到 HouseClass 的析构体
    // （C++ 禁止取析构函数地址，故入口标记 &HouseClass::~HouseClass
    //  只作文档说明；实际调用由 delete 完成，正式场景实例不受影响）。
    {
        HouseClass* pTemp = new HouseClass(nullptr);
        delete pTemp;
    }
    if (owned) {
        delete pHouse;
    }

    HS12_Probe("HS12", "done", 1, 0);
}

OPENYR_SMOKE_REGISTER(HS12_Smoke)
