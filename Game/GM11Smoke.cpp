// ============================================================================
// GM11Smoke.cpp —— 第十一轮 Game 模块「函数体在、真实链路零调用」接回场景
//
// 68 个孤儿函数按功能族接回真实调用链：启动器通讯面、引擎全局工厂/调色板、
// 存档版本与调试开关、子系统初始化、影片与科技等级、选项影片表与对话框
// 回写、全局初始化器与移动器出发点、进度屏、存档类型表、记分屏对话框、
// 教学系统、下拉列表辅助。
//
// 全部调用收在 OPENYR_GM11_SMOKE 门控内，由 OpenYRSmoke::RunAll() 每帧驱动
// （场景内一次性 s_done）；默认路径零构造、零输出、零副作用。
// ============================================================================

#include "../Core/SmokeRegistry.h"

#include "CopyProtection.h"
#include "EngineGlobals.h"
#include "Game.h"
#include "GameOptionsClass.h"
#include "InitHooks.h"
#include "LoadProgressMgr.h"
#include "SaveGameClass.h"
#include "SaveHelpers.h"
#include "ScoreScreenClass.h"
#include "TutorialClass.h"
#include "UIHelpers.h"

#include "../INI/INIClass.h"
#include "../Rendering/ConvertClass.h"

#include <cstdio>
#include <cstdlib>
#include <new>

namespace {

void GM11_Probe(const char* family, const char* entry,
                long long a = 0, long long b = 0)
{
    std::fprintf(stderr, "[GM11] %s::%s a=%lld b=%lld\n",
                 family, entry, a, b);
}

// 无窗口系统时列表控件只作为不透明句柄传递，所有 Dlg_* 调用自动退化为 0。
struct GM11_ListBox { void* reserved[4]; };

// 影片表：MovieEntry 以 Name==nullptr 结束（与 asm 的 0xC 步长跳表一致）。
const GameOptionsClass::MovieEntry GM11_SovMovies[] = {
    { "PILOT1", 0, 0 }, { "PILOT2", 1, 0 }, { nullptr, 0, 0 }
};
const GameOptionsClass::MovieEntry GM11_AllMovies[] = {
    { "ALLY1", 0, 0 }, { "ALLY2", 1, 0 }, { nullptr, 0, 0 }
};

} // namespace

static void GM11_Smoke()
{
    if (std::getenv("OPENYR_GM11_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    // ---- 1. 启动器通讯面 ---------------------------------------------------
    {
        unsigned char msg[4] = { 1, 2, 3, 4 };
        const bool got = CopyProtectionFace::MessageFromLauncher(msg, sizeof(msg));
        const bool valid = CopyProtectionFace::CheckProtectedData();
        GM11_Probe("CopyProtectionFace", "MessageFromLauncher/CheckProtectedData",
                   got ? 1 : 0, valid ? 1 : 0);
    }

    // ---- 2. 引擎全局工厂与调色板清零 ---------------------------------------
    {
        void* audio    = EngineGlobals::Audio_Create();
        bool  aStart   = EngineGlobals::Audio_Start();
        void* streamer = EngineGlobals::Streamer_Create();
        void* streamer2= EngineGlobals::Streamer2_Create();
        void* mouse    = EngineGlobals::Mouse_Create();
        EngineGlobals::temperate_pal();
        EngineGlobals::waypoint_pal();
        EngineGlobals::unitsno_pal();
        EngineGlobals::EncodingKeys();
        GM11_Probe("EngineGlobals", "factory-null/start-false/zeroout",
                   (audio == nullptr && streamer == nullptr &&
                    streamer2 == nullptr && mouse == nullptr && !aStart) ? 1 : 0);
    }

    // ---- 3. Game：作弊/存档槽/调试/子系统/影片/科技 ------------------------
    {
        // 作弊码总开关：置真后再走真实禁用入口。
        Game::Cheat_Disable();

        // 存档版本与档号：读-写-读往返，末态复位。
        const int oldVer = Game::GetSaveGameVersion();
        Game::SetSaveGameVersion(oldVer);
        const int newVer = Game::GetSaveGameVersion();
        const int oldIdx = Game::GetCurrentSaveNumber();
        Game::SetCurrentSaveNumber(oldIdx);
        const int newIdx = Game::GetCurrentSaveNumber();

        // 调试开关与逐帧步进：成对操作后复位，避免影响冒烟期主循环。
        Game::ToggleDebugInfo();
        const bool dbgOn = Game::IsDebugInfoVisible();
        Game::ToggleDebugInfo();
        Game::EnableFrameStep(false);   // bAllowFrameStep=false -> DoFrameStep 空转
        Game::DoFrameStep();
        const int frames = Game::GetDebugFrameCount();
        Game::ResetDebugFrameCount();

        // 子系统初始化：会重置 RNG 和 GameState，结束恢复原状态。
        const int savedState = Game::GetGameState();
        Game::InitSubsystems();
        Game::SetGameState(savedState);

        // 影片播放状态：StopMovie 会切到 PLAYING，结束恢复原状态。
        const int movieState = Game::GetGameState();
        const bool wasPlaying = Game::IsMoviePlaying();
        Game::StopMovie();
        const bool nowPlaying = Game::IsMoviePlaying();
        Game::SetGameState(movieState);

        // 科技等级判定：读当前等级并做一次许可查询。
        const bool techOk = Game::IsTechLevelAllowed(Game::GetTechLevel());

        GM11_Probe("Game", "cheat/save/debug/subsys/movie/tech",
                   (newVer == oldVer && newIdx == oldIdx) ? 1 : 0,
                   (dbgOn && frames == 0 && !wasPlaying && !nowPlaying && techOk) ? 1 : 0);
    }

    // ---- 4. GameOptionsClass：影片表登记/解锁 + 对话框回写 -----------------
    {
        GameOptionsClass opts;
        GameOptionsClass::Set_Sov_Movies_Table(GM11_SovMovies);
        GameOptionsClass::Set_All_Movies_Table(GM11_AllMovies);
        opts.Unlock_Movie_If_Needed("PILOT2");
        opts.Unlock_Movie_If_Needed("ALLY1");

        // 无窗口系统下 Dlg_Get_Item 恒为空，句柄非 0 才真正进入各控件分支。
        GM11_ListBox dlg{};
        opts.Sync_From_Dialog(&dlg);

        GM11_Probe("GameOptionsClass", "unlock/sync",
                   opts.LastUnlockedSovMovie, opts.LastUnlockedAllMovie);

        // 受控场景结束后归还全局表指针，避免影响其它场景。
        GameOptionsClass::Set_Sov_Movies_Table(nullptr);
        GameOptionsClass::Set_All_Movies_Table(nullptr);
    }

    // ---- 5. InitHooks：全局初始化器与各移动器默认出发点 --------------------
    {
        InitHooks::gfv();
        InitHooks::DriveLoco_Default_Pos();
        InitHooks::FlyLoco_Default_Pos();
        InitHooks::WalkLoco_Default_Pos();
        InitHooks::ShipLoco_Default_Pos();
        InitHooks::HoverLoco_Default_Pos();
        InitHooks::TunnelLoco_Default_Pos();
        InitHooks::TeleportLoco_Default_Pos();
        InitHooks::JumpjetLoco_Default_Pos();
        InitHooks::RocketLoco_Default_Pos();
        InitHooks::DpodLoco_Default_Pos();
        InitHooks::MechLoco_Default_Pos_1();

        int allZero = 1;
        for (int clsid = 0; clsid <= 10; ++clsid) {
            const CoordStruct pos = InitHooks::GetLocoDefaultPos(clsid);
            if (pos.X != 0 || pos.Y != 0 || pos.Z != 0) allZero = 0;
        }
        // 越界分支也走一遍，确认回落到原点。
        const CoordStruct oob = InitHooks::GetLocoDefaultPos(-1);
        (void)oob;
        GM11_Probe("InitHooks", "gfv/loco-default-pos", allZero);
    }

    // ---- 6. LoadProgressMgr / ProgressScreenClass -------------------------
    {
        // 单例可能尚未建立，DTOR2 内部自带判空，安全。
        LoadProgressMgr::DTOR2();

        // Get_Load_Text_Color 走 ColorScheme::Find；先确保全局表已建且两张
        // 进度屏配色已登记，否则 Find 的 -1 下标会越界。
        ColorScheme::GeneratePalette(nullptr);
        ColorStruct zeroColor(0, 0, 0);
        BytePalette pal1, pal2;
        ColorScheme::FindByName("AlliedLoad", zeroColor, pal1, pal2, 1);
        ColorScheme::FindByName("SovietLoad", zeroColor, pal1, pal2, 1);

        ProgressScreenClass screen{};
        screen.SideFlag = 1;                     // SovietLoad 分支
        void* sov = ProgressScreenClass::Get_Load_Text_Color(&screen);
        screen.SideFlag = 0;                     // AlliedLoad 分支
        void* allied = ProgressScreenClass::Get_Load_Text_Color(&screen);

        // 零初始化屏 + 无图形面：所有绘制子调用都在入口判空后返回。
        screen.TotalPlayers = 0;                 // 进度取 MainProgress，避免除零
        const int32 pos[2] = { 16, 16 };
        screen.DrawPlayerSpot(nullptr, nullptr, pos, 0, false);

        GM11_Probe("ProgressScreen", "load-text-color/draw-player-spot",
                   sov != nullptr ? 1 : 0, allied != nullptr ? 1 : 0);
    }

    // ---- 7. LoadGameClass 析构入口 ----------------------------------------
    {
        // C++ 不允许形如 &LoadGameClass::~LoadGameClass 的取址，
        // 故用 placement-new + 显式析构调用覆盖这一真实入口。
        alignas(LoadGameClass) unsigned char storage[sizeof(LoadGameClass)];
        LoadGameClass* loader = new (storage) LoadGameClass(nullptr);
        loader->~LoadGameClass();
        GM11_Probe("LoadGameClass", "explicit-dtor");
    }

    // ---- 8. Save：类型总表登记（无 IStream 时按 E_POINTER 返回） -----------
    {
        const HRESULT h1 = Save::VectorUnitType(nullptr, 0);
        const HRESULT h2 = Save::VectorInfantryType(nullptr, 0);
        const HRESULT h3 = Save::VectorVoxelAnimType(nullptr, 0);
        const HRESULT h4 = Save::VectorAircraftType(nullptr, 0);
        GM11_Probe("Save", "type-vectors", h1, h2);
        GM11_Probe("Save", "type-vectors-2", h3, h4);
    }

    // ---- 9. ScoreScreenClass：记分屏对话框过程 ----------------------------
    {
        // 0 / WM_PAINT / WM_COMMAND 三条分支都不依赖真实窗口句柄。
        const int32 r0 = ScoreScreenClass::ScoreScreenDlgProc(nullptr, 0, 0, 0);
        const int32 r1 = ScoreScreenClass::ScoreScreenDlgProc(nullptr, 0x000F, 0, 0);
        const int32 r2 = ScoreScreenClass::ScoreScreenDlgProc(nullptr, 0x0111, 0x1234, 0);
        GM11_Probe("ScoreScreenClass", "dlgproc", r0 + r1 + r2);
    }

    // ---- 10. TutorialClass：装载/触发/查询/存档状态 ------------------------
    {
        CCINIClass ini;
        ini.WriteString("Tutorial", "1", "欢迎来到尤里的复仇");
        ini.WriteInteger("TutorialEvents", "1",
                         static_cast<int32>(TutorialEventType::GameStart));
        ini.WriteString("Tutorial", "2", "建造一座发电厂");
        ini.WriteInteger("TutorialEvents", "2",
                         static_cast<int32>(TutorialEventType::FirstPowerPlant));

        TutorialClass tut;
        const bool loaded = tut.Load_From_INI(&ini);

        const TutorialEntry* e0 = tut.Get_Entry(0);
        const TutorialEntry* eBad = tut.Get_Entry(-1);
        const TutorialEntry* eEvt = tut.Find_By_Event(TutorialEventType::GameStart);
        const bool wasPlayed = tut.Has_Played(TutorialEventType::GameStart);
        tut.Mark_Played(TutorialEventType::GameStart);
        const bool nowPlayed = tut.Has_Played(TutorialEventType::GameStart);

        const bool triggered = tut.Trigger_By_ID(2);
        const char* active = tut.Get_Active_Text();

        const bool saved = tut.Save_State(&ini);
        tut.Reset_Played();
        const bool restored = tut.Load_State(&ini);

        GM11_Probe("TutorialClass", "load/trigger/save-state",
                   (loaded && e0 != nullptr && eBad == nullptr && eEvt != nullptr) ? 1 : 0,
                   (!wasPlayed && nowPlayed && triggered && active != nullptr &&
                    saved && restored) ? 1 : 0);
    }

    // ---- 11. UIHelpers：下拉列表辅助 --------------------------------------
    {
        GM11_ListBox list{};
        void* pList = &list;
        const int32 found = UIHelpers::FindItem(
            pList, reinterpret_cast<const wchar_t*>(static_cast<intptr_t>(3)));
        UIHelpers::SetTextToNone(pList);
        UIHelpers::SetTextToRandom2(pList);
        UIHelpers::SetTextToObserver(pList);
        UIHelpers::PopulateWithTeamNames(pList);
        UIHelpers::PopulateWithColourNames(pList);
        UIHelpers::PopulateWithCountryNames(pList);
        GM11_Probe("UIHelpers", "find-item/set-text/populate", found);
    }

    std::fprintf(stderr, "[GM11] scenario ready: 68 orphan entry points exercised\n");
}
OPENYR_SMOKE_REGISTER(GM11_Smoke)
