// ============================================================================
// wp21/houses —— HouseClass 符号级缺口的受控探针
//
// 64 个 HouseClass_* 符号中，绝大多数在本树以下划线命名等价实现；
// 本场景按功能族调用一批代表性入口，确认它们能在真实最小 HouseClass
// 场景里被编译、链接并执行，甄别结论见本轮回报。
//
// 门控 OPENYR_WP21_HOUSES_SMOKE，默认路径零输出、零副作用；
// 调度由 Abstract/TechnoClass.cpp 中 OpenYRSmoke::RunAll() 每帧驱动。
// ============================================================================

#include <Core/SmokeRegistry.h>
#include <Core/Definitions.h>
#include <Houses/HouseClass.h>
#include <Abstract/TechnoTypeClass.h>
#include <Audio/VocClass.h>

#include <cstdio>
#include <cstdlib>

namespace {

int32 g_housesCalls = 0;

void WP21_Probe(const char* family, const char* entry, long long a, long long b)
{
    std::fprintf(stderr, "[WP21HOUSES] %s::%s a=%lld b=%lld\n", family, entry, a, b);
}

void WP21_Tick(HouseClass* pHouse)
{
    if (pHouse != nullptr)
        ++g_housesCalls;
}

} // namespace

static void WP21_HOUSES_Smoke()
{
    if (std::getenv("OPENYR_WP21_HOUSES_SMOKE") == nullptr)
        return;
    static bool d = false;
    if (d)
        return;
    d = true;

    // 优先复用场景已建的阵营实例（字段与指针齐全），无场景时退到临时实例。
    HouseClass* pHouse = nullptr;
    bool owned = false;
    for (int32 i = 0; i < HouseClass::ArrayCount; ++i)
    {
        if (HouseClass::Array[i] != nullptr)
        {
            pHouse = HouseClass::Array[i];
            break;
        }
    }
    if (pHouse == nullptr)
    {
        pHouse = new HouseClass(nullptr);
        owned = true;
    }
    WP21_Probe("instance", "select", HouseClass::ArrayCount, owned ? 1 : 0);
    WP21_Tick(pHouse);

    const CellStruct sentinel = HouseClass::DefaultIonCannon_Coords;
    const int32 beforeSound = VocClass::GetPlayGlobalRequestCount();

    // ---- 1) 外交 / 伤害记账 / 电力 / 侦察（asm 554686 / 561536 / 50BDC4）---
    {
        const bool self = pHouse->Allied_With(pHouse->ActLikeIndex);
        pHouse->Make_Enemy_By_Idx(0, false);
        pHouse->Damaged_For_Credits(nullptr, 10);
        pHouse->Create_Power_Outage(60);
        const double power = pHouse->Current_Power_Percentage();
        pHouse->Radar_Blackout(120);
        pHouse->Reshroud_Map();
        WP21_Probe("base", "power/diplomacy",
                   self ? 1 : 0, static_cast<long long>(power * 1000.0));
        WP21_Tick(pHouse);
    }

    // ---- 2) 毁灭族与基地中心 / 目标格（asm 560637 / 594146）--------------
    {
        pHouse->Destroy_All_Buildings();
        pHouse->Destroy_All_Naval();
        pHouse->Destroy_Non_Naval_Non_Buildings();
        pHouse->Set_Base_Center(CellStruct(4, 5));
        pHouse->Set_Target_Cell(CellStruct(6, 7));
        WP21_Probe("destroy", "setters", pHouse->BaseCenter.X + pHouse->TargetCell.Y, 0);
        WP21_Tick(pHouse);
    }

    // ---- 3) 倍率与生产计数（asm 50BDB0 / 568766）-------------------------
    {
        const double cost = pHouse->Get_Cost_Mult(nullptr);
        const double armor = pHouse->Get_Type_Armor_Mult(nullptr);
        const double build = pHouse->Get_Type_Build_Time_Mult(nullptr);
        const double speed = pHouse->Get_Type_Speed_Mult(nullptr);
        const double income = pHouse->Get_Income_Mult();
        const int32 factories = pHouse->Get_Factory_Counts(
            static_cast<int32>(AbstractType::InfantryType), false);
        pHouse->Recalc_Factory_Plants();
        WP21_Probe("economy", "mults",
                   factories, static_cast<long long>((cost + armor + build + speed + income) * 100.0));
        WP21_Tick(pHouse);
    }

    // ---- 4) 自愈步长 / 麻类统计（asm GetInfSelfHealStep / GetTotalWeed）--
    {
        const int32 infStep = pHouse->Get_Inf_Self_Heal_Step();
        const int32 unitStep = pHouse->Get_Unit_Self_Heal_Step();
        const double weed = pHouse->Get_Total_Weed(4, 1);
        WP21_Probe("economy", "heal/weed", infStep + unitStep, static_cast<long long>(weed));
        WP21_Tick(pHouse);
    }

    // ---- 5) 威胁重算 / 心灵控制基地 / 超武拦截与目标选择 -----------------
    {
        pHouse->Recalc_Threats();
        pHouse->MindControl_Base_Of(nullptr);
        pHouse->SW_Defend_Against(nullptr, sentinel);
        const CellStruct target = pHouse->Pick_Offensive_SWTarget();
        const CellStruct waypoint = pHouse->Pick_Offensive_SWTarget_AtWaypoint(0);
        const bool fired = pHouse->SW_Fire(0, sentinel);
        WP21_Probe("sw", "defend/pick/fire", fired ? 1 : 0,
                   static_cast<long long>(target.X + waypoint.Y));
        WP21_Tick(pHouse);
    }

    // ---- 6) AllCheer：asm HouseClass_AllCheer (0x50C8C0 / asm:591879) ----
    // 遍历己方 Techno 触发 Cheer 动画，再按原版参数播放 CheerSound。
    pHouse->CheerAllUnits();
    const int32 soundDelta = VocClass::GetPlayGlobalRequestCount() - beforeSound;
    WP21_Probe("cheer", "AllCheer", soundDelta, 0);
    WP21_Tick(pHouse);

    WP21_Probe("WP21HOUSES", "done", g_housesCalls, 0);

    if (owned)
        delete pHouse;
}

OPENYR_SMOKE_REGISTER(WP21_HOUSES_Smoke)
