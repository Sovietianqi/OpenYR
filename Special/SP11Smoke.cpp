// ============================================================================
// SP11Smoke.cpp —— 第十一轮 Special/ 孤儿函数接线
//
// 这些函数此前都有完整函数体，但除定义自身外 cpp 里一次都没被提到：
//   EMPulse 状态设置/查询与 CreateEMPulse、LightSource 九个 setter 与池查找、
//   PixelFX 偏移/终结、SlaveManager 槽位 API、SpawnManager 查询、
//   Temporal::JustLetGo、Tiberium::Setup_Remap、Veinhole 九个 setter 与
//   四个 getter 及管理器入口、AlphaShape::LoadShapeFromFile。
//
// 本文件按功能族把它们接回真实对象与真实管理器：
//   状态设置 → 对象初始化 → 逐帧 Update → 查询消费 → 管理器回收。
// 全部受 OPENYR_SP11_SMOKE 门控；绘制只写私有离屏 DSurface，
// 受影响的三维坐标放在地图外，因此开关打开时呈现像素与基线逐位相同。
// ============================================================================

#include "SP11Smoke.h"

#include "AlphaShapeClass.h"
#include "DiskLaserClass.h"
#include "EMPulseClass.h"
#include "LightSourceClass.h"
#include "PixelFXClass.h"
#include "SlaveManagerClass.h"
#include "SpawnManagerClass.h"
#include "TemporalClass.h"
#include "TiberiumClass.h"
#include "VeinholeMonsterClass.h"

#include "../Abstract/AircraftTypeClass.h"
#include "../Abstract/TechnoClass.h"
#include "../Game/Game.h"
#include "../IO/CCFileClass.h"
#include "../Map/CellClass.h"
#include "../Map/MapClass.h"
#include "../Rendering/Surface.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstdint>

// 与本树其它 Special/ 夹具一致：BlitterClass 只有前向声明，渲染入口
// 只把它当非空句柄传递、从不解引用。这里给出最小具体类型。
class BlitterClass {};

namespace SP11Smoke {
namespace {

constexpr int32 FAR_AWAY = -30000;   // 地图外，任何格扫描都落不到有效格

bool Enabled()
{
    static const bool on = (std::getenv("OPENYR_SP11_SMOKE") != nullptr);
    return on;
}

int64 InkSum(const DSurface& s)
{
    if (s.Buffer == nullptr) return 0;
    const uint16* pixels = static_cast<const uint16*>(s.Buffer);
    int64 sum = 0;
    for (int32 y = 0; y < s.Height; ++y)
        for (int32 x = 0; x < s.Width; ++x)
            sum += pixels[static_cast<size_t>(y) * s.Width + x];
    return sum;
}

// ============================================================================
// 1) EMPulse：状态设置 → Initialize → Update 扩张 → 查询 → 管理器创建/回收
// ============================================================================

EMPulseClass* g_observedPulse = nullptr;
int32 g_observedIndex = -1;
int32 g_observeLeft = 0;
int32 g_observeDuration[3] = { 0, 0, 0 };
int32 g_observeRadius[3] = { 0, 0, 0 };

void EmpScenario()
{
    const CoordStruct far(FAR_AWAY, FAR_AWAY, 0);

    // ── 对象自身：全部 setter 先写，Initialize 建立真实初态 ─────────────
    EMPulseClass pulse;
    pulse.Initialize(far, 64, 120, 25);
    pulse.SetRadius(64);
    pulse.SetDuration(120);
    pulse.SetDisableDuration(30);
    pulse.SetDamageAmount(25);
    pulse.SetPulseColor(ColorStruct(255, 64, 32));
    pulse.SetMaxPulses(4);
    pulse.SetPulseInterval(3);
    pulse.SetOwnerHouse(-1);
    pulse.SetPosition(far);

    const int32 r0 = pulse.GetCurrentRadius();
    const int32 d0 = pulse.GetCurrentDuration();
    const bool active0 = pulse.IsActivePulse();
    const bool expanded0 = pulse.HasExpandedFully();

    for (int32 i = 0; i < 40; ++i)
        pulse.Update();                      // ExpandSpeed=2 → 40 拍扩张到 64

    const int32 r1 = pulse.GetCurrentRadius();
    const int32 d1 = pulse.GetCurrentDuration();
    const bool active1 = pulse.IsActivePulse();
    const bool expanded1 = pulse.HasExpandedFully();
    const bool empOk = r0 == 0 && d0 == 0 && active0 && !expanded0
                    && r1 == 64 && d1 == 40 && active1 && expanded1;
    std::fprintf(stderr,
        "[SP11] emp state r=%d->%d d=%d->%d active=%d->%d expanded=%d->%d ok=%d\n",
        r0, r1, d0, d1, active0 ? 1 : 0, active1 ? 1 : 0,
        expanded0 ? 1 : 0, expanded1 ? 1 : 0, empOk ? 1 : 0);

    // ── 管理器：CreateEMPulse → GetEMPulse → 查询 → RemoveEMPulse ────────
    EMPulseManagerClass* pMgr = EMPulseManagerClass::GetInstance();
    if (pMgr == nullptr) return;

    const int32 index = pMgr->CreateEMPulse(far, 32, 8, 10);
    EMPulseClass* pPulse = pMgr->GetEMPulse(index);
    const bool created = (index >= 0 && pPulse != nullptr
                          && pPulse->IsActivePulse());
    std::fprintf(stderr, "[SP11] emp create idx=%d active=%d ok=%d\n",
        index, (pPulse != nullptr && pPulse->IsActivePulse()) ? 1 : 0,
        created ? 1 : 0);

    // 留一个实例给帧泵观察；它半径 32、中心在地图外，Update 不会碰任何格。
    g_observedIndex = index;
    g_observedPulse = pPulse;
    g_observeLeft = 3;
}

void EmpObserve()
{
    if (g_observeLeft <= 0 || g_observedPulse == nullptr)
        return;

    const int32 slot = 3 - g_observeLeft;
    g_observeDuration[slot] = g_observedPulse->GetCurrentDuration();
    g_observeRadius[slot] = g_observedPulse->GetCurrentRadius();
    --g_observeLeft;

    if (g_observeLeft == 0) {
        const bool advanced = g_observeDuration[2] > g_observeDuration[1]
                           && g_observeDuration[1] > g_observeDuration[0]
                           && g_observeRadius[2] >= g_observeRadius[1]
                           && g_observeRadius[1] >= g_observeRadius[0];
        std::fprintf(stderr, "[SP11] emp pump d=%d,%d,%d r=%d,%d,%d ok=%d\n",
            g_observeDuration[0], g_observeDuration[1], g_observeDuration[2],
            g_observeRadius[0], g_observeRadius[1], g_observeRadius[2],
            advanced ? 1 : 0);
        if (EMPulseManagerClass* pMgr = EMPulseManagerClass::GetInstance())
            pMgr->RemoveEMPulse(g_observedIndex);
        g_observedPulse = nullptr;
        g_observedIndex = -1;
    }
}

// ============================================================================
// 2) LightSource：九个 setter → 强度/衰减计算 → ToggleActive → 池查找
// ============================================================================

void LightScenario()
{
    const CoordStruct far(FAR_AWAY, FAR_AWAY, 0);
    LightSourceClass light;
    light.Initialize(far, 128, 180, ColorStruct(200, 150, 100));

    // 九个孤儿 setter 全部在真实对象上落位。
    light.SetIntensity(180);
    light.SetRadius(128);
    light.SetFlicker(true, 0.4f, 2);
    light.SetPulse(true, 0.08f);
    light.SetFalloffType(LightFalloffType::Quadratic, 1.5f);
    light.SetSpotlight(true, 45.0f, 2.0f, CoordStruct(1.0f, 0.0f, 0.0f));
    light.SetZRange(3, 7);
    light.SetOverlayAlpha(64);
    const bool wasActive = light.IsActive;
    light.ToggleActive();
    const bool toggled = (light.IsActive != wasActive);
    light.ToggleActive();

    light.Update();                          // 消费 Flicker / Pulse 状态
    light.Update();
    int32 r = 0, g = 0, b = 0;
    light.CalculateIntensity(r, g, b);
    const float falloffNear = light.CalculateFalloff(16);
    const float spot = light.CalculateSpotlightFactor(CoordStruct(FAR_AWAY + 16, FAR_AWAY, 0));
    const bool lightOk = toggled && light.GetSize() > 0
                      && falloffNear > 0.0f && spot >= 0.0f;
    std::fprintf(stderr,
        "[SP11] light int=%d/%d,%d,%d falloff=%.3f spot=%.3f toggle=%d ok=%d\n",
        light.Intensity, r, g, b, static_cast<double>(falloffNear),
        static_cast<double>(spot), toggled ? 1 : 0, lightOk ? 1 : 0);

    // ── 池：分配 → FindLightAtPosition → 立即归还 ─────────────────────────
    LightSourcePoolClass* pPool = LightSourcePoolClass::GetInstance();
    if (pPool == nullptr) return;
    LightSourceClass* pLight = pPool->AllocateLight();
    if (pLight != nullptr) {
        const CoordStruct probePos(100, 100, 0);
        pLight->SetPosition(probePos);
        pLight->SetActive(true);
        LightSourceClass* pFound = pPool->FindLightAtPosition(probePos, 16);
        const LightSourceClass* pMiss = pPool->FindLightAtPosition(
            CoordStruct(FAR_AWAY, FAR_AWAY, 0), 4);
        std::fprintf(stderr, "[SP11] light pool found=%d miss=%d ok=%d\n",
            pFound == pLight ? 1 : 0, pMiss == nullptr ? 1 : 0,
            (pFound == pLight && pMiss == nullptr) ? 1 : 0);
        pPool->ReleaseLight(pLight);          // 归还后帧泵不会再刷它的格灯光
    }

    // ── 待刷新格冲刷器：预算耗尽路径，不写任何格 ──────────────────────────
    // pThis 是 asm 里按整数参与的"时间预算"；给 1 表示预算已耗尽，
    // 第一阶段立即退出、第二阶段因 remainingD < 0 被跳过。
    LightSourceClass::UpdatePendingCells(
        reinterpret_cast<const void*>(static_cast<intptr_t>(1)), false);
    std::fprintf(stderr, "[SP11] light pending frame=%d\n",
        static_cast<int>(LightSourceClass::PendingFrame));
}

// ============================================================================
// 3) PixelFX：Process → SetOffset → IsFinished → Update
// ============================================================================

void PixelScenario()
{
    PixelFXClass fx;
    fx.Process(4);
    const int32 colorBefore = fx.ColorR;
    fx.SetOffset(3, -2);
    const bool done0 = fx.IsFinished(0);      // Duration 0 → 真
    fx.Update();                              // Duration = 1
    const bool done1 = fx.IsFinished(1);      // 1-1=0 → 真
    const bool ok = colorBefore == 224 && fx.OffsetX == 3 && fx.OffsetY == -2
                 && done0 && done1 && fx.Duration == 0;
    std::fprintf(stderr,
        "[SP11] pixel color=%d off=%d,%d done=%d,%d ok=%d\n",
        colorBefore, fx.OffsetX, fx.OffsetY, done0 ? 1 : 0, done1 ? 1 : 0,
        ok ? 1 : 0);
}

// ============================================================================
// 4) SlaveManager：槽位 API GetSlaveAt / Add_Slave / Remove_Slave /
//    SlaveTo / ReplaceWhichBelongsToUnit
// ============================================================================

void SlaveScenario()
{
    TechnoClass owner;
    TechnoClass slaveA;
    TechnoClass slaveB;
    owner.Owner = nullptr;
    owner.SlaveManager = nullptr;

    // SlaveType 为空使 SpawnSlave 立即返回，num=2 只建两个空槽位，
    // 不会把测试单位写进全局表；Add_Slave 随后复用这两个槽。
    SlaveManagerClass mgr(&owner, nullptr, 2, 10, 10);
    const bool addA = mgr.Add_Slave(&slaveA);
    const bool addB = mgr.Add_Slave(&slaveB);
    TechnoClass* pAt0 = mgr.GetSlaveAt(0);
    TechnoClass* pAt1 = mgr.GetSlaveAt(1);
    const bool dup = mgr.Add_Slave(&slaveA);   // 已在册 → 幂等 true
    const bool removed = mgr.Remove_Slave(&slaveA);
    const bool readded = mgr.Add_Slave(&slaveA); // 复用阵亡槽位
    mgr.SlaveTo(&slaveB, &owner);              // Owner->Owner 为空 → 边界路径

    mgr.ReplaceWhichBelongsToUnit(&owner);
    const bool rebound = (owner.SlaveManager == &mgr);

    const bool ok = addA && addB && pAt0 == &slaveA && pAt1 == &slaveB
                 && dup && removed && readded && rebound;
    std::fprintf(stderr,
        "[SP11] slave add=%d,%d at=%d,%d dup=%d rm=%d re=%d rebind=%d ok=%d\n",
        addA ? 1 : 0, addB ? 1 : 0, pAt0 == &slaveA ? 1 : 0,
        pAt1 == &slaveB ? 1 : 0, dup ? 1 : 0, removed ? 1 : 0,
        readded ? 1 : 0, rebound ? 1 : 0, ok ? 1 : 0);

    owner.SlaveManager = nullptr;             // 不让栈对象留下悬空反向链接
}

// ============================================================================
// 5) SpawnManager：CountReadyNodes / CountReadySpawns / IsMissileSpawnType
// ============================================================================

void SpawnScenario()
{
    TechnoClass carrier;
    AircraftTypeClass missileType;
    missileType.IsMissileSpawn = true;
    SpawnManagerClass mgr(&carrier, &missileType, 0, 10, 10);

    // 两个节点：一个整备完毕、一个补机中。查询必须只数"就绪"的那个。
    SpawnManagerClass::SpawnControl* pReady =
        new SpawnManagerClass::SpawnControl();
    pReady->Unit = nullptr;
    pReady->Status = SpawnManagerClass::Node_Docked;
    pReady->SpawnTimer.TimeStart = -1;
    pReady->SpawnTimer.field_4 = 0;
    pReady->SpawnTimer.TimeLeft = 0;
    pReady->IsSpawnMissile = false;
    SpawnManagerClass::SpawnControl* pRespawn =
        new SpawnManagerClass::SpawnControl();
    pRespawn->Unit = nullptr;
    pRespawn->Status = SpawnManagerClass::Node_Respawn;
    pRespawn->SpawnTimer = pReady->SpawnTimer;
    pRespawn->IsSpawnMissile = true;
    mgr.SpawnedNodes.Add(pReady);
    mgr.SpawnedNodes.Add(pRespawn);

    const int32 readyNodes = mgr.CountReadyNodes();   // 1（非 Node_Respawn）
    const int32 readySpawns = mgr.CountReadySpawns(); // 1（Docked/Empty）
    const bool missile = mgr.IsMissileSpawnType(&missileType);
    const bool normal = mgr.IsMissileSpawnType(nullptr);
    const bool ok = readyNodes == 1 && readySpawns == 1 && missile && !normal;
    std::fprintf(stderr,
        "[SP11] spawn nodes=%d spawns=%d missile=%d,%d ok=%d\n",
        readyNodes, readySpawns, missile ? 1 : 0, normal ? 1 : 0, ok ? 1 : 0);
    // mgr 析构走 KillNodes，delete 两个节点并清空表。
}

// ============================================================================
// 6) Temporal：JustLetGo 真实断链
// ============================================================================

void TemporalScenario()
{
    TemporalClass a;
    TemporalClass b;
    TechnoClass victim;
    victim.IsBeingWarpedOutFlag = true;
    victim.TemporalTargettingMe = &a;

    a.Victim = &victim;
    a.NextTemporal = &b;
    b.PrevTemporal = &a;
    a.SourceSW = reinterpret_cast<void*>(0x1234);

    a.JustLetGo();

    const bool ok = !victim.IsBeingWarpedOutFlag
                 && victim.TemporalTargettingMe == nullptr
                 && a.Victim == nullptr && a.NextTemporal == nullptr
                 && a.PrevTemporal == nullptr && a.SourceSW == nullptr
                 && b.PrevTemporal == nullptr && b.NextTemporal == nullptr;
    std::fprintf(stderr, "[SP11] temporal justletgo victim=%d,%d chain=%d,%d ok=%d\n",
        victim.IsBeingWarpedOutFlag ? 1 : 0,
        victim.TemporalTargettingMe == nullptr ? 1 : 0,
        a.NextTemporal == nullptr ? 1 : 0,
        b.PrevTemporal == nullptr ? 1 : 0, ok ? 1 : 0);
}

// ============================================================================
// 7) Tiberium：Setup_Remap（真实遍历全局动画表）
// ============================================================================

void TiberiumScenario()
{
    // 函数自身对空表有边界保护；开关下真实调用，表非空时逐格重映射。
    TiberiumClass::Setup_Remap();
    const int32 count = TiberiumClass::GetCount();
    std::fprintf(stderr, "[SP11] tiberium remap done types=%d\n", count);
}

// ============================================================================
// 8) Veinhole：九个 setter + 四个 getter + 管理器入口 + 离屏渲染
// ============================================================================

void VeinScenario()
{
    const CoordStruct far(FAR_AWAY, FAR_AWAY, 0);
    VeinholeMonsterClass m;                    // ctor 登记进全局 Array
    m.Initialize(far, 0, 1000);                // 半径 0 → GrowVeins 不铺矿
    m.SetGrowthRate(4);
    m.SetMaxRadius(16);
    m.SetLifetime(500);
    m.SetSpawnInterval(7);
    m.SetMaxSpawnCount(3);
    m.SetBuildingDamage(11);
    m.SetUnitDamage(13);
    m.SetTactileCount(4);
    m.SetSpawning(false);
    m.SetTargetBuilding(9);
    m.SetPosition(far);

    const int32 radius = m.GetCurrentGrowthRadius();
    const int32 life = m.GetLifeTimer();
    const bool active = m.IsActiveMonster();
    const bool dying0 = m.IsMonsterDying();
    m.IsDying = true;
    const bool dying1 = m.IsMonsterDying();
    m.IsDying = false;
    const bool ok = radius == 0 && life == 0 && active && !dying0 && dying1;
    std::fprintf(stderr,
        "[SP11] vein state r=%d life=%d active=%d dying=%d->%d ok=%d\n",
        radius, life, active ? 1 : 0, dying0 ? 1 : 0, dying1 ? 1 : 0,
        ok ? 1 : 0);

    // ── 管理器：CreateMonster → GetMonster → 渲染 → RemoveMonster ─────────
    VeinholeMonsterManagerClass* pMgr = VeinholeMonsterManagerClass::GetInstance();
    if (pMgr == nullptr) return;
    const int32 index = pMgr->CreateMonster(far, 0, 1000);
    VeinholeMonsterClass* pMon = pMgr->GetMonster(index);
    if (pMon != nullptr) {
        pMon->SetTactileCount(4);
        pMon->SetPosition(CoordStruct(20, 20, 0));  // 离屏面内的像素坐标
        pMon->TactileLength = 8;
        pMon->TactileAngleOffset = 0.0f;
        pMon->TactileAnimationPhase = 0.0f;

        DSurface surface(64, 64);
        surface.Allocate(64, 64);
        BlitterClass blitter;
        pMgr->RenderAllTactiles(&blitter, &surface);
        const int64 inkMgr = InkSum(surface);

        surface.Allocate(64, 64);
        m.Draw_All(&blitter, &surface);         // 实现只走静态 vec_VeinholeMonsters
        const int64 inkAll = InkSum(surface);
        surface.Free();

        std::fprintf(stderr, "[SP11] vein render mgr=%lld all=%lld idx=%d ok=%d\n",
            static_cast<long long>(inkMgr), static_cast<long long>(inkAll),
            index, (inkMgr > 0 && inkAll > 0 && index >= 0) ? 1 : 0);
    }
    const bool removed = pMgr->RemoveMonster(index);
    std::fprintf(stderr, "[SP11] vein remove idx=%d ok=%d\n", index, removed ? 1 : 0);
}

// ============================================================================
// 9) AlphaShape：LoadShapeFromFile（真实文件读取入口）
// ============================================================================

void AlphaShapeScenario()
{
    const char* path = "sp11_shape.bin";
    FILE* f = std::fopen(path, "wb");
    if (f == nullptr) return;

    // 8x8、2 帧、16bpp 的最小合法形状文件。
    const uint8 header[6] = { 8, 0, 8, 0, 2, 0 };
    uint8 pixels[8 * 8 * 2 * 2];
    for (size_t i = 0; i < sizeof(pixels); ++i)
        pixels[i] = static_cast<uint8>((i % 13) + 1);
    const bool wrote = (std::fwrite(header, 1, sizeof(header), f) == sizeof(header))
                    && (std::fwrite(pixels, 1, sizeof(pixels), f) == sizeof(pixels));
    std::fclose(f);
    if (!wrote) {
        std::remove(path);
        return;
    }

    AlphaShapeClass shape;
    const bool loaded = shape.LoadShapeFromFile(path);
    std::fprintf(stderr, "[SP11] alpha loadfile=%d ok=%d\n",
        loaded ? 1 : 0, loaded ? 1 : 0);
    std::remove(path);
}

} // namespace

void RunOnce()
{
    if (!Enabled()) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    EmpScenario();
    LightScenario();
    PixelScenario();
    SlaveScenario();
    SpawnScenario();
    TemporalScenario();
    TiberiumScenario();
    VeinScenario();
    AlphaShapeScenario();
}

void Observe()
{
    if (!Enabled()) return;
    EmpObserve();
}

} // namespace SP11Smoke
