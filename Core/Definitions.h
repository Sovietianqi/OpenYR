#pragma once

#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <climits>

// 32-bit integer types consistent with x86 binary
using int8 = int8_t;
using uint8 = uint8_t;
using int16 = int16_t;
using uint16 = uint16_t;
using int32 = int32_t;
using uint32 = uint32_t;
using int64 = int64_t;
using uint64 = uint64_t;

// Windows 下必须与 WinSDK 的 typedef 使用完全相同的底层类型，否则一旦某个
// TU 同时包含本头与 windows.h，就会因「同名但不同类型」而编译失败。
#if defined(_WIN32) || defined(_WIN64)
using DWORD = unsigned long;
using WORD  = unsigned short;
using BYTE  = unsigned char;
using LONG  = long;
using ULONG = unsigned long;
using BOOL  = int;
#else
using DWORD = uint32_t;
using WORD = uint16_t;
using BYTE = uint8_t;
using LONG = int32_t;
using ULONG = uint32_t;
using BOOL = int32_t;
#endif

// Windows 下 GUID 由 GUID.h 按 WinSDK 的 GUID_DEFINED 守卫定义，不能再前置
// 声明 struct GUID（会与 SDK 的 typedef struct _GUID GUID 冲突）。
#if !defined(_WIN32) && !defined(_WIN64)
struct GUID;
#endif

#include "GUID.h"

using CLSID = GUID;
using REFIID = const GUID&;
using IID = GUID;

#define MAX_PATH_LEN 260
#define MAX_PLAYERS 8
#define MAX_HOUSES 32
#define MAX_TEAMS 60
#define MAX_TRIGGERS 256
#define MAX_ACTIONS 32
#define MAX_SCRIPT_ACTIONS 50
#define MAX_WEAPONS 128
#define MAX_WARHEADS 64

enum class AbstractType : uint32 {
    None = 0, Unit = 1, Aircraft = 2, AircraftType = 3, Anim = 4, AnimType = 5,
    Building = 6, BuildingType = 7, Bullet = 8, BulletType = 9, Campaign = 10,
    Cell = 11, Factory = 12, House = 13, HouseType = 14, Infantry = 15,
    InfantryType = 16, Isotile = 17, IsotileType = 18, BuildingLight = 19,
    Overlay = 20, OverlayType = 21, Particle = 22, ParticleType = 23,
    ParticleSystem = 24, ParticleSystemType = 25, Script = 26, ScriptType = 27,
    Side = 28, Smudge = 29, SmudgeType = 30, Special = 31, SuperWeaponType = 32,
    TaskForce = 33, Team = 34, TeamType = 35, Terrain = 36, TerrainType = 37,
    Trigger = 38, TriggerType = 39, UnitType = 40, VoxelAnim = 41,
    VoxelAnimType = 42, Wave = 43, Tag = 44, TagType = 45, Tiberium = 46,
    Action = 47, Event = 48, WeaponType = 49, WarheadType = 50, Waypoint = 51,
    Abstract = 52, Object = 53, Techno = 54, TechnoType = 77, Foot = 55,
    Tube = 56, LightSource = 57, EMPulse = 58, TacticalMap = 59,
    Super = 60, AITrigger = 61, AITriggerType = 62, Neuron = 63,
    FoggedObject = 64, AlphaShape = 65, VeinholeMonster = 66, NavyType = 67,
    SpawnManager = 68, CaptureManager = 69, Parasite = 70, Bomb = 71,
    RadSite = 72, Temporal = 73, Airstrike = 74, SlaveManager = 75, DiskLaser = 76,
    Map = 78
};

enum class AbstractFlags : uint32 {
    None = 0x0, Techno = 0x1, Object = 0x2, Foot = 0x4
};

inline AbstractFlags operator|(AbstractFlags a, AbstractFlags b) {
    return static_cast<AbstractFlags>(static_cast<uint32>(a) | static_cast<uint32>(b));
}
inline AbstractFlags operator&(AbstractFlags a, AbstractFlags b) {
    return static_cast<AbstractFlags>(static_cast<uint32>(a) & static_cast<uint32>(b));
}

enum class ArmorType : int32 {
    None = 0, Flak = 1, Plate = 2, Light = 3, Medium = 4,
    Heavy = 5, Wood = 6, Steel = 7, Concrete = 8, Drone = 9, Special_1 = 10
};

// ----------------------------------------------------------------------------
// eDamageState —— 原版 ObjectClass_ReceiveDamage / TechnoClass_ReceiveDamage
//   的返回值（dsUnaffected / dsUnchanged / dsNowGreen / dsNowYellow /
//   dsNowRed / dsNowDead / dsPostMortem）。
//
//   asm 依据：ObjectClass_ReceiveDamage（asm:1050238）用
//     cmp tmpTransitionState, dsNowYellow / dsNowRed 判"这一发是否跨过血线"，
//     并在 Health <= 0 时把返回值改成 4（dsNowDead，见 asm:1050720 一带）。
//   调用方（AircraftClass_ReceiveDamage / TechnoClass_ReceiveDamage 末尾的
//     switch）只认 0..4：0 不变、1 绿、2 黄、3 红、4 死。5 = 已被移除（PostMortem）。
// ----------------------------------------------------------------------------
enum class eDamageState : int32 {
    Unchanged = 0,   // 血线未变（dsUnaffected / dsUnchanged 同为 0）
    Green     = 1,   // 健康
    Yellow    = 2,   // 受伤（跨过 ConditionYellow）
    Red       = 3,   // 重创（跨过 ConditionRed）
    Dead      = 4,   // 本发致死
    PostMortem = 5   // 已从场上摘除后仍被扫到
};

enum class HouseType : int32 {
    None = 0, GDI = 1, Nod = 2, Neutral = 3, Special = 4,
    Soviet = 5, Allies = 6, Yuri = 7, Civilian = 8
};

enum class GameMode : int32 {
    Campaign = 0, Skirmish = 1, LAN = 2, Internet = 3
};

enum class TriggerEvent : int32 {
    None = 0, EnteredBy = 1, SpiedBy = 2, ThievedBy = 3, AttackedBy = 4,
    DestroyedBy = 5, AnyEvent = 6, HouseDiscovered = 7, TimeElapsed = 8,
    CreditsExceed = 9, LowPower = 10, AllDestroyed = 11, BuildingExists = 12,
    ElapsedTime = 13, BridgeDestroyed = 14, RandomDelay = 15,
    IronCurtainReady = 16, ChronosphereReady = 17, SuperWeaponReady = 18,
    GlobalSet = 19, GlobalCleared = 20, LocalSet = 21, LocalCleared = 22,
    CrossesHorizontalLine = 23, CrossesVerticalLine = 24, ZoneEntry = 25
};

enum class TriggerAction : int32 {
    None = 0, Win = 1, Lose = 2, EndGame = 3, CreateBuilding = 4,
    DestroyAllOf = 5, FireIronCurtain = 6, LightningStrike = 7,
    PlayAnim = 8, TeleportAll = 9, MindControlHouse = 10,
    ReshroudMap = 11, FlashCameo = 12, RevealWaypoint = 13,
    SetBaseCenter = 14, ClearDefensiveCell = 15, DoExplosion = 16,
    Reinforcement = 17, SpeakText = 18, PlaySound = 19, PlayMovie = 20,
    TriggerOther = 21, TimerSet = 22, TimerAdd = 23, TimerSubtract = 24,
    TimerGo = 25, TimerStop = 26, GlobalSet = 27, GlobalClear = 28,
    LocalSet = 29, LocalClear = 30, AutoCreate = 31, DestroyTrigger = 32,
    DestroyTeam = 33, ChangeHouse = 34, AllowWin = 35, RevealAll = 36,
    RevealAround = 37, Reshroud = 38, DisableTrigger = 39, EnableTrigger = 40,
    FlashTeam = 41, FlashTeamWithDelay = 42, WakeTeam = 43,
    LightningStrikeAt = 44, RemoveParticleSystems = 45, WakeupAttached = 46,
    SetVeinGrowth = 47, SetTiberiumGrowth = 48, SetIceGrowth = 49,
    WakeupAllIdle = 50, WakeupAllHarmless = 51, WakeupGroup = 52,
    PlayerWin = 53, PlayerLose = 54, EndScenario = 55,
    Apply100Damage = 56, SmallLightFlash = 57, MediumLightFlash = 58,
    LargeLightFlash = 59, SellAttached = 60, BerserkAttached = 61,
    SendAttachedOffline = 62, SendAttachedOnline = 63,
    SwitchAttached = 64, SwitchAll = 65, MindControlBuildings = 66,
    RelinquishMindControl = 67, ChronoWarp = 68, IonStorm = 69,
    MeteorShower = 70, LightningStorm = 71, ParaDrop = 72,
    SpyPlane = 73
};

// AITriggerCondition —— 与 asm 跳转表 off_41EACC 逐项对齐（索引 = 值 + 1）。
//   原枚举把 2..13 写成了 CivilianOwns/HouseCredits/BuildingCount/... 一整套，
//   与 gamemd.exe 的实际语义整体错位：原版只有 -1..7 这一小段，8 及以上一律
//   落 default（恒 false）。上一版据此实现的"建筑数/单位数/电力/超武"等分支
//   在游戏里永远走不到，反而把 2..7 的电力/资金/中立条件全判错。
//   依据：AITriggerTypeClass_ConditionMet（0x41E8F0..0x41E9E1）的
//   `inc eax / cmp eax,8 / ja default / jmp off_41EACC[eax*4]`，以及
//   GetCRC（0x41E63F）只在 ConditionType ∈ {0,1,4,7} 时混入 params ——
//   恰好吃操作数的那四类（敌拥有/自拥有/资金/中立拥有）。
enum class AITriggerCondition : int32 {
    None              = -1,   // 无条件：直接进入队伍判定
    EnemyOwns         = 0,    // 目标房（敌房）拥有 ConditionObject 的数量
    HouseOwns         = 1,    // 本房拥有 ConditionObject 的数量
    EnemyPowerYellow  = 2,    // 目标房电力盈余 < 100（黄）
    EnemyPowerRed     = 3,    // 目标房电力盈余 < 0（红）
    EnemyCredits      = 4,    // 目标房可用资金与 params 比较
    IronCurtainReady  = 5,    // 本房铁幕已充能
    ChronosphereReady = 6,    // 本房超时空已充能
    CivilianOwns      = 7,    // 中立（Civilian）房拥有 ConditionObject 的数量
    Count             = 8
};

enum class AITriggerHouseType : int32 {
    None = 0, Single = 1, Any = 2, Team = 3
};

enum class ScriptAction : int32 {
    Attack = 0, AttackWaypoint = 1, MoveToWaypoint = 2, MoveToCell = 3,
    GuardArea = 4, JumpToLine = 5, PlayerCheck = 6, Wait = 7, Unload = 8,
    Deploy = 9, Follow = 10, LoadIntoTransport = 11, Spy = 12,
    Patrol = 13, EnterTunnel = 14, ChronoWarp = 15, ChronoSphere = 16,
    IronCurtain = 17, Sell = 18, Repair = 19, SelfDestruct = 20,
    ChangeTeam = 21, ChangeScript = 22, ChangeMission = 23,
    Fear = 24, Retreat = 25, Scatter = 26, Stop = 27, Sleep = 28,
    Group = 29, Recruit = 30, Flash = 31, LoadOntoTransports = 32,
    Chronominimum = 33, ChronoMaximum = 34, ForceMove = 35,
    Circle = 36, SearchAndDestroy = 37, Harmless = 38, Suicide = 39,
    Recycle = 40, Repeat = 41, Protect = 42, Sticky = 43,
    Emergency = 44, TakeCover = 45, Gibber = 46, IronCurtainMe = 47,
    ChronoSphereMe = 48, Win = 49, Lose = 50
};

struct ScriptActionNode {
    int32 Action;
    int32 Argument;
};

// NetworkEventType — 事件编号严格对齐原版 gamemd.exe
// 依据汇编 Networking_RespondToEvent 跳转表 off_4C8114（46 分支）
enum class NetworkEventType : int32 {
    // 0x00 - 0x10：常规玩家指令
    POWERON      = 0x00,
    POWEROFF     = 0x01,
    ALLY         = 0x02,
    MEGAMISSION_F= 0x03,
    MEGAMISSION_G= 0x04,
    IDLE         = 0x05,
    SCATTER      = 0x06,
    DESTRUCT     = 0x07,
    DEPLOY       = 0x08,
    DETONATE     = 0x09,
    PLACE        = 0x0A,
    OPTIONS      = 0x0B,
    GAMESPEED    = 0x0C,
    PRODUCE      = 0x0D,
    SUSPEND      = 0x0E,
    ABANDON      = 0x0F,
    PRIMARY      = 0x10,

    // 0x11 - 0x1F
    SPECIAL_PLACE= 0x11,
    EXIT         = 0x12,
    ANIMATION    = 0x13,
    REPAIR       = 0x14,
    SELL         = 0x15,
    SELLCELL     = 0x16,
    SPECIAL      = 0x17,
    PACKETTIMING = 0x18,   // 0x18-0x1B 复用
    RESPONSE_TIME= 0x1A,
    SAVEGAME     = 0x1C,
    ARCHIVE      = 0x1D,
    ADDPLAYER    = 0x1E,
    TIMING       = 0x1F,

    // 0x20 - 0x2D
    PROCESS_TIME = 0x20,
    PAGEUSER     = 0x21,
    REMOVEPLAYER = 0x22,
    LATENCYFUDGE = 0x23,
    ABOUTTOEXIT  = 0x26,
    FALLBACKHOST = 0x27,
    ADDRESSCHANGE= 0x28,
    PLANNODEDELETE= 0x29,  // 0x29-0x2B 复用
    ALLCHEER     = 0x2C,
    ABANDON_ALL  = 0x2D,

    Count        = 0x2E    // 46 个事件
};

struct NetworkEvent {
    NetworkEventType Type;
    int32 Frame;
    int32 PlayerID;
    int32 Value1;
    int32 Value2;
    int32 Value3;
    int32 Value4;
    uint32 CRC;
};

constexpr int32 LeptonsPerCell = 256;
constexpr int32 CellHeight = 208;
constexpr int32 LevelHeight = 104;
constexpr int32 CellWidthInPixels = 60;
constexpr int32 CellHeightInPixels = 30;

struct Point2D {
    int32 X;
    int32 Y;
    Point2D() : X(0), Y(0) {}
    Point2D(int32 x, int32 y) : X(x), Y(y) {}
    Point2D operator+(const Point2D& other) const {
        return Point2D(X + other.X, Y + other.Y);
    }
    Point2D operator-(const Point2D& other) const {
        return Point2D(X - other.X, Y - other.Y);
    }
    Point2D& operator+=(const Point2D& other) {
        X += other.X; Y += other.Y; return *this;
    }
    Point2D& operator-=(const Point2D& other) {
        X -= other.X; Y -= other.Y; return *this;
    }
    bool operator==(const Point2D& other) const {
        return X == other.X && Y == other.Y;
    }
    bool operator!=(const Point2D& other) const {
        return !(*this == other);
    }
};

struct CellStruct {
    int16 X;
    int16 Y;
    CellStruct() : X(0), Y(0) {}
    CellStruct(int16 x, int16 y) : X(x), Y(y) {}
    CellStruct(int32 x, int32 y) : X(static_cast<int16>(x)), Y(static_cast<int16>(y)) {}
    static const CellStruct Empty;
    bool operator==(const CellStruct& other) const {
        return X == other.X && Y == other.Y;
    }
    bool operator!=(const CellStruct& other) const {
        return !(*this == other);
    }
};

struct CoordStruct {
    int32 X;
    int32 Y;
    int32 Z;
    CoordStruct() : X(0), Y(0), Z(0) {}
    CoordStruct(int32 x, int32 y, int32 z) : X(x), Y(y), Z(z) {}

    bool operator==(const CoordStruct& other) const {
        return X == other.X && Y == other.Y && Z == other.Z;
    }
    bool operator!=(const CoordStruct& other) const {
        return !(*this == other);
    }
    CoordStruct operator+(const CoordStruct& other) const {
        return CoordStruct(X + other.X, Y + other.Y, Z + other.Z);
    }
    CoordStruct operator-(const CoordStruct& other) const {
        return CoordStruct(X - other.X, Y - other.Y, Z - other.Z);
    }
    int32 DistanceFrom(const CoordStruct& other) const {
        int32 dx = X - other.X;
        int32 dy = Y - other.Y;
        int32 dz = Z - other.Z;
        return static_cast<int32>(std::sqrt(static_cast<double>(dx*dx + dy*dy + dz*dz)));
    }
    int64 DistanceSquaredFrom(const CoordStruct& other) const {
        int64 dx = static_cast<int64>(X - other.X);
        int64 dy = static_cast<int64>(Y - other.Y);
        int64 dz = static_cast<int64>(Z - other.Z);
        return dx * dx + dy * dy + dz * dz;
    }
};

struct ColorStruct {
    uint8 R;
    uint8 G;
    uint8 B;
    uint8 A;
    ColorStruct() : R(0), G(0), B(0), A(255) {}
    ColorStruct(uint8 r, uint8 g, uint8 b) : R(r), G(g), B(b), A(255) {}
    ColorStruct(uint8 r, uint8 g, uint8 b, uint8 a) : R(r), G(g), B(b), A(a) {}
    bool operator==(const ColorStruct& other) const {
        return R == other.R && G == other.G && B == other.B && A == other.A;
    }
    bool operator!=(const ColorStruct& other) const {
        return !(*this == other);
    }
};

struct RectangleStruct {
    int32 X;
    int32 Y;
    int32 Width;
    int32 Height;
    RectangleStruct() : X(0), Y(0), Width(0), Height(0) {}
    RectangleStruct(int32 x, int32 y, int32 w, int32 h) : X(x), Y(y), Width(w), Height(h) {}
};

struct RandomStruct {
    int32 Min;
    int32 Max;
    RandomStruct() : Min(0), Max(0) {}
    RandomStruct(int32 min, int32 max) : Min(min), Max(max) {}
    int32 GetRandom() const {
        if (Max <= Min) return Min;
        return Min + (rand() % (Max - Min + 1));
    }
};

class NOVTABLE {
};

struct noinit_t {};

constexpr noinit_t noinit{};

struct DirStruct {
    uint8 Value;
    DirStruct() : Value(0) {}
    explicit DirStruct(uint8 v) : Value(v) {}
};

enum class DirType : uint8 {
    N = 0, NE = 16, E = 32, SE = 48, S = 64, SW = 80, W = 96, NW = 112, COUNT = 128
};

using FacingType = DirType;

enum class TriggerEventType : int32 {
    None = 0, EnteredBy = 1, SpiedBy = 2, ThievedBy = 3, AttackedBy = 4,
    DestroyedBy = 5, AnyEvent = 6, HouseDiscovered = 7, TimeElapsed = 8,
    CreditsExceed = 9, LowPower = 10, AllDestroyed = 11, BuildingExists = 12,
    ElapsedTime = 13, BridgeDestroyed = 14, RandomDelay = 15,
    IronCurtainReady = 16, ChronosphereReady = 17, SuperWeaponReady = 18,
    GlobalSet = 19, GlobalCleared = 20, LocalSet = 21, LocalCleared = 22,
    CrossesHorizontalLine = 23, CrossesVerticalLine = 24, ZoneEntry = 25
};

enum class DamageType : int32 {
    Normal = 0,
    Fire = 1,
    Electric = 2,
    Radiation = 3,
    Sonic = 4,
    Psychic = 5,
    Special = 6
};

// The value stored in MissionClass::CurrentMission doubles as the index into
// MissionControls[] and into the mission name table, so the numbering below is
// fixed by the tables the rules parser walks.
enum class Mission : int32 {
    None = -1,
    Sleep = 0, Attack, Move, QMove, Retreat, Guard, Sticky, Enter, Capture,
    Eaten, Harvest, AreaGuard, Return, Stop, Ambush, Hunt, Unload, Sabotage,
    Construction, Selling, Repair, Rescue, Missile, Harmless, Open, Patrol,
    ParaDropApproach, ParaDropOverfly, Wait, AttackMove,
    SpyPlaneApproach, SpyPlaneOverfly,
    Count = 32,
    // Script level pseudo missions.  These never reach MissionControls[] - the
    // script actions that name them are carried out directly by the team logic
    // instead of being dispatched through a mission handler.
    Deploy = 32, Follow, Spy, EnterTunnel, ChronoWarp, ChronoSphere,
    IronCurtain, SelfDestruct, Circle, Recycle, Emergency, TakeCover, Gibber
};

enum class Sequence : int32 {
    Ready = 0, Guard = 1, Prone = 2, Walk = 3, FireUp = 4, Down = 5,
    FireProne = 6, Idle1 = 7, Idle2 = 8, Die1 = 9, Die2 = 10, Die3 = 11,
    Die4 = 12, Die5 = 13, Swim = 14, WetIdle1 = 15, WetIdle2 = 16,
    WetDie1 = 17, WetDie2 = 18, Crawl = 19, Fly = 20, FireFly = 21,
    IdleFly = 22, DieFly = 23, Tumble = 24, Deploy = 25, Deployed = 26,
    DeployedFire = 27, DeployedIdle = 28, Undeploy = 29, Paradrop = 30,
    Enter = 31, Unload = 32, Deploy2 = 33, Harvest = 34, Count = 35
};

enum class RadioCommand : int32 {
    None = 0, RequestDock = 1, Dock = 2, RequestUnload = 3, Unload = 4,
    RequestMove = 5, Move = 6, RequestLink = 7, Link = 8,
    RequestBugOut = 9, BugOut = 10, RequestPark = 11, Park = 12
};

enum class Action : int32 {
    None = 0, Move = 1, NoMove = 2, Enter = 3, Self = 4, Attack = 5,
    Harvest = 6, Select = 7, ToggleSelect = 8, Capture = 9, Eaten = 10,
    Repair = 11, Sell = 12, SellUnit = 13, NoSell = 14, NoRepair = 15,
    Sabotage = 16, Tote = 17, DontUse2 = 18, DontUse3 = 19, Nuke = 20,
    DontUse4 = 21, DontUse5 = 22, DontUse6 = 23, DontUse7 = 24,
    DontUse8 = 25, GuardArea = 26, Heal = 27, Damage = 28, GRepair = 29,
    NoDeploy = 30, NoEnter = 31, NoGRepair = 32, TogglePower = 33,
    NoTogglePower = 34, EnterTunnel = 35, NoEnterTunnel = 36,
    IronCurtain = 37, LightningStorm = 38, ChronoSphere = 39, ChronoWarp = 40,
    ParaDrop = 41, PlaceWaypoint = 42, TibSunBug = 43, EnterWaypointMode = 44,
    FollowWaypoint = 45, SelectWaypoint = 46, LoopWaypointPath = 47,
    DragWaypoint = 48, AttackWaypoint = 49, EnterWaypoint = 50,
    PatrolWaypoint = 51, AreaAttack = 52, IvanBomb = 53, NoIvanBomb = 54,
    Detonate = 55, DetonateAll = 56, DisarmBomb = 57, SelectNode = 58,
    AttackSupport = 59, PlaceBeacon = 60, SelectBeacon = 61,
    AttackMoveNav = 62, AttackMoveTar = 63, Demolish = 64,
    AmerParaDrop = 65, PsychicDominator = 66, SpyPlane = 67,
    GeneticConverter = 68, ForceShield = 69, NoForceShield = 70,
    Airstrike = 71, PsychicReveal = 72
};

enum class BuildCat : int32 {
    DontCare = 0, Tech = 1, Resource = 2, Power = 3,
    Infrastructure = 4, Combat = 5,
    Count = 6
};

enum class VisualType : int32 {
    Normal = 0, Hidden = 1, Cloaked = 2, Shadow = 3
};

enum class Layer : int32 {
    Underground = 0, Surface = 1, Ground = 2, Air = 3, Top = 4,
    Count = 5
};

enum class Move : int32 {
    OK = 0, No = 1, Temp = 2, Destructible = 3
};

enum class MarkType : int32 {
    Up = 0, Down = 1
};

enum class ZGradient : int32 {
    None = 0, Ground = 1, Degrade = 2
};

enum class FireError : int32 {
    OK = 0, No = 1, Ammo = 2, ROT = 3, Ill = 4, Movement = 5,
    Recharge = 6, Range = 7, Area = 8, NoAmmo = 9, NotReady = 10
};

constexpr int32 MAX_SCRIPT_ACTIONS_COUNT = 50;
constexpr int32 MAX_VERSES = 11;

// Additional types needed by game engine
// Windows 下与 WinSDK 的 typedef DWORD COLORREF 保持一致，避免与 windows.h
// 的同名 typedef 冲突（DWORD 在本文件已按平台对齐）。
#if defined(_WIN32) || defined(_WIN64)
using COLORREF = DWORD;
#else
using COLORREF = uint32;
#endif

// Movement zone types
enum class MovementZone : int32 {
    Normal = 0, Crusher = 1, Destroyer = 2,
    AmphibiousDestroyer = 3, AmphibiousCrusher = 4, Amphibious = 5,
    Subterannean = 6, Infantry = 7, InfantryDestroyer = 8, Fly = 9,
    Water = 10, WaterBeach = 11, CrusherAll = 12,
    Count = 13
};

// =============================================================================
// eAbilities —— asm: enum eAbilities, mappedto_65   (asm:41080)
//
//   TechnoTypeClass::VeteranAbilities / EliteAbilities 的数组下标；
//   TechnoClass::HasAbility(idx) 读这两个数组。
//
// asm 权威定义（逐项对齐，勿改数值）：
//     FASTER=0 STRONGER=1 FIREPOWER=2 SCATTER=3 ROF=4 SIGHT=5 CLOAK=6
//     TIBERIUM_PROOF=7 VEIN_PROOF=8 SELF_HEAL=9 EXPLODES=0Ah
//     RADAR_INVISIBLE=0Bh SENSORS=0Ch FEARLESS=0Dh C4=0Eh
//     TIBERIUM_HEAL=0Fh GUARD_AREA=10h CRUSHER=11h
// =============================================================================
enum Abilities : int32 {
    ABILITY_FASTER          = 0x00,   // asm: FASTER
    ABILITY_STRONGER        = 0x01,   // asm: STRONGER
    ABILITY_FIREPOWER       = 0x02,   // asm: FIREPOWER
    ABILITY_SCATTER         = 0x03,   // asm: SCATTER
    ABILITY_ROF             = 0x04,   // asm: ROF
    ABILITY_SIGHT           = 0x05,   // asm: SIGHT
    ABILITY_CLOAK           = 0x06,   // asm: CLOAK
    ABILITY_TIBERIUM_PROOF  = 0x07,   // asm: TIBERIUM_PROOF
    ABILITY_VEIN_PROOF      = 0x08,   // asm: VEIN_PROOF
    ABILITY_SELF_HEAL       = 0x09,   // asm: SELF_HEAL
    ABILITY_EXPLODES        = 0x0A,   // asm: EXPLODES
    ABILITY_RADAR_INVISIBLE = 0x0B,   // asm: RADAR_INVISIBLE
    ABILITY_SENSORS         = 0x0C,   // asm: SENSORS
    ABILITY_FEARLESS        = 0x0D,   // asm: FEARLESS
    ABILITY_C4              = 0x0E,   // asm: C4      （FootClass_Mi_Capture 用）
    ABILITY_TIBERIUM_HEAL   = 0x0F,   // asm: TIBERIUM_HEAL
    ABILITY_GUARD_AREA      = 0x10,   // asm: GUARD_AREA
    ABILITY_CRUSHER         = 0x11,   // asm: CRUSHER
};

// =============================================================================
// eActions —— asm: enum eActions, mappedto_66   (asm:41098)
//   DisplayClass/TacticalClass 的点击动作码（ClickedMission 返回它）。
// =============================================================================
enum Actions : int32 {
    ACTION_None           = 0x00,
    ACTION_Move           = 0x01,
    ACTION_NoMove         = 0x02,
    ACTION_Enter          = 0x03,
    ACTION_Self_Deploy    = 0x04,
    ACTION_Attack         = 0x05,
    ACTION_Harvest        = 0x06,
    ACTION_Select         = 0x07,
    ACTION_ToggleSelect   = 0x08,
    ACTION_Capture        = 0x09,
    ACTION_Eaten          = 0x0A,
    ACTION_Repair         = 0x0B,
    ACTION_Sell           = 0x0C,
};

// Number of external units a single structure may power (asm BuildingTypeClass
// slots at +0xF8C, each 0x44 bytes wide).
static constexpr int32 BUILDING_POWERED_UNIT_COUNT = 3;

// ============================================================================
// ProjectileTypeFlags - the projectile capability / target-class bitmask used// by TechnoClass::Greatest_Threat and every SelectAutoTarget override.
// Values match the original binary's equates exactly.
// ============================================================================
enum ProjectileTypeFlags : int32 {
    ttNone         = 0x0000,
    e01            = 0x0001,   // ground target: general military sweep
    e02            = 0x0002,   // ground target: secondary sweep
    ttAircraft     = 0x0004,   // can engage aircraft
    ttInf          = 0x0008,   // can engage infantry
    ttVeh          = 0x0010,   // can engage vehicles
    ttBuild        = 0x0020,   // can engage buildings
    ttHarvest      = 0x0040,   // can engage harvesters
    eCapture       = 0x0200,   // can capture (enemy priority)
    ttPower        = 0x0800,   // can engage power plants
    ttFactories    = 0x1000,   // can engage factories
    ttBaseDefense  = 0x2000,   // can engage base defences
    ttFriendlies   = 0x4000,   // include friendly units in the sweep
    ttOccupiable   = 0x8000,   // can engage occupiable structures
    ttTechCapture  = 0x10000,  // can capture tech structures
    ttAllGround    = 0x0801,   // general sweep mask tested by Greatest_Threat
    ttSweepMask    = 0x0E01    // the "caller asked for a full sweep" mask
};

// Land types
enum class LandType : int32 {
    Clear = 0, Road = 1, Water = 2, Rock = 3, Wall = 4,
    Tiberium = 5, Beach = 6, Rough = 7, Ice = 8,
    Railroad = 9, Tunnel = 10, Weeds = 11,
    Count = 12
};

// Speed types
enum class SpeedType : int32 {
    Foot = 0, Track = 1, Wheel = 2, Hover = 3,
    Winged = 4, Float = 5, Amphibious = 6, FloatBeach = 7,
    Count = 8
};

// Damage area result
enum class DamageAreaResult : int32 {
    None = 0, Hit = 1, Miss = 2
};

// Theater types
enum class TheaterType : int32 {
    Temperate = 0, Snow = 1, Urban = 2, Desert = 3,
    NewUrban = 4, Lunar = 5
};

// Armor types
enum class Armor : int32 {
    None = 0, Flak = 1, Plate = 2, Light = 3, Medium = 4,
    Heavy = 5, Wood = 6, Steel = 7, Concrete = 8,
    Special_1 = 9, Special_2 = 10,
    Count = 11
};

// TechnoType classification shown in the sidebar and used by the AI when
// picking counter-units.  Both the long and the abbreviated spelling are
// accepted by the parser.
enum class Category : int32 {
    Soldier = 0, Civilian = 1, VIPAgent = 2, ReconVehicle = 3,
    ArmoredFightingVehicle = 4, InfantryFightingVehicle = 5,
    IndirectFireSupport = 6, MiscSupportVehicle = 7,
    TransportVehicle = 8, AirCombatSupport = 9, AirTransport = 10,
    Count = 11
};

// Voxel hit-point scan behaviour
enum class VHPScan : int32 {
    None = 0, Normal = 1, Strong = 2,
    Count = 3
};

// Building footprints.  Index maps onto the footprint table the renderer
// uses when stamping the foundation outline.
enum class Foundation : int32 {
    _1x1 = 0, _2x1 = 1, _1x2 = 2, _2x2 = 3, _2x3 = 4,
    _3x2 = 5, _3x3 = 6, _3x5 = 7, _4x2 = 8, _3x3Refinery = 9,
    _1x3 = 10, _3x1 = 11, _4x3 = 12, _1x4 = 13, _1x5 = 14,
    _2x6 = 15, _2x5 = 16, _5x3 = 17, _4x4 = 18, _3x4 = 19,
    _6x4 = 20, _0x0 = 21,
    Count = 22
};

// What the pips drawn under a selected unit represent
enum class PipScale : int32 {
    None = 0, Ammo = 1, Tiberium = 2, Passengers = 3,
    Power = 4, MindControl = 5,
    Count = 6
};

// Add DistanceSquaredFrom to CoordStruct
inline int64 DistanceSquaredFrom(const CoordStruct& a, const CoordStruct& b) {
    int64 dx = static_cast<int64>(a.X - b.X);
    int64 dy = static_cast<int64>(a.Y - b.Y);
    int64 dz = static_cast<int64>(a.Z - b.Z);
    return dx * dx + dy * dy + dz * dz;
}

struct VoxelIndexKey { int32 dummy; };
class WeaponTypeClass;
struct WeaponStruct {
    WeaponTypeClass* WeaponType;  // resolved WeaponTypeClass for this slot (null if unset)
    int32 dummy;
    // asm: TechnoClass_GetFLH 从 GetWeapon(idx) 的返回值读 +4/+8/+0Ch —— 即每槽
    //  独立的炮口偏移 FLH（Forward/Lateral/Height）。同一结构在 TechnoClass_Fire
    //  中只用到 +0（WeaponType*），故此处补全三分量。
    int32 FLH_X;                  // 前向偏移
    int32 FLH_Y;                  // 侧向偏移
    int32 FLH_Z;                  // 高度偏移
};
class IStream;
class IPersistStream;
class IPersist;
class INoticeSink;
class INoticeSource;
class IRTTITypeInfo;
class ILocomotion;
class IPiggyback;
class ObjectTypeClass;
class TechnoTypeClass;
class HouseClass;
class HouseTypeClass;
class TechnoClass;
class FootClass;
class ObjectClass;
class AbstractClass;
class AnimClass;
class AnimTypeClass;
class BuildingClass;
class BuildingTypeClass;
class CellClass;
class CCINIClass;
class CRCEngine;
class BulletTypeClass;
class ParticleTypeClass;
class ParticleSystemTypeClass;
class VoxelAnimTypeClass;
class WarheadTypeClass;
class WeaponTypeClass;
class SuperClass;
class TriggerTypeClass;
class TriggerClass;
class TActionClass;
class TEventClass;
class TeamTypeClass;
class TeamClass;
class ScriptTypeClass;
class ScriptClass;
class TaskForceClass;
class TagClass;
class TagTypeClass;
class AITriggerTypeClass;
class AITeamTypeClass;
class AITeamClass;
class InfantryTypeClass;
class UnitTypeClass;
class AircraftTypeClass;
class AircraftClass;
class InfantryClass;
class UnitClass;
class SuperWeaponTypeClass;
class MPGameModeClass;
class SessionClass;
class IPXManagerClass;
class ShapeButtonClass;
class LineTrail;
class BombClass;
class VoxelAnimClass;
class SHPStruct;
class OverlayClass;
class OverlayTypeClass;
class SmudgeClass;
class SmudgeTypeClass;
class TerrainClass;
class TerrainTypeClass;
class TiberiumClass;
class WaveClass;
class RadarClass;
class RadarEventClass;
class RadioClass;
class SpawnManagerClass;
class CaptureManagerClass;
class ParasiteClass;
class EMPulseClass;
class RadSiteClass;
class TemporalClass;
class AirstrikeClass;
class SlaveManagerClass;
class DiskLaserClass;
class ParticleClass;
class ParticleSystemClass;
class AlphaShapeClass;
class VeinholeMonsterClass;
class BuildingLightClass;
class FactoryClass;
class SideClass;
class CampaignClass;
class ScenarioClass;
class RulesClass;
class MapClass;
class DisplayClass;
class TacticalClass;
class GScreenClass;
class MouseClass;
class MessageListClass;
class EventClass;
class SidebarClass;
class TabClass;
class ControlClass;
class NetworkEvent;
struct NodeNameType;
struct SessionOptionsClass;
class WinsockInterfaceClass;
class ConnectionClass;
class IPXConnectionClass;
class UDPConnectionClass;
class UDPInterfaceClass;
class NetworkingClass;
class LocomotionClass;
class WalkLocomotionClass;
class DriveLocomotionClass;
class ShipLocomotionClass;
class FlyLocomotionClass;
class JumpjetLocomotionClass;
class RocketLocomotionClass;
class TeleportLocomotionClass;
class TunnelLocomotionClass;
class DropPodLocomotionClass;
class BulletClass;
class DamageArea;

class GlobalFiring;
class CCFileClass;
class FileSystem;
class IUnknown;
class TimerStruct;
class CDTimerClass;
class RateTimer;
class ColorScheme;
class VoxClass;
class VocClass;
class ThemeClass;
class Theater;
class StringTable;
class Randomizer;
class Audio;
class Matrix3D;
class Quaternion;
class AITriggerTypeClass;
class AITeamTypeClass;
class AITeamClass;