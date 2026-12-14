// ============================================================================
// Alpha9Smoke.cpp —— AlphaShapeClass 半透明图形 + DiskLaserClass 磁盘激光
//
// 两个函数族此前都有完整函数体，但状态设置函数全树零调用，查询函数没有
// 消费者，渲染入口也没有任何调用点。本文件把它们接回真实链路：
//
//   状态设置 → AlphaShapeClass/DiskLaserClass 对象初始化
//   逐帧更新 → Update() / UpdateAllLasers()（后者由 LogicClass 帧泵驱动）
//   渲染     → Render() / RenderWithRotation() / RenderAtPosition() /
//              DiskLaserManagerClass::RenderAllEffects()
//   查询     → GetPosition/GetAlpha/GetRotation/IsVisibleShape/GetZValue/
//              GetBeamWidth/IsActiveLaser/GetCurrentLifetime/GetCurrentAngle
//
// 全部受 OPENYR_ALPHA9_SMOKE 门控，渲染写入私有离屏 DSurface，不碰呈现面，
// 因此开关打开时 [PRESENT] crc 仍与基线逐位相同。
// ============================================================================

#include "Alpha9Smoke.h"
#include "AlphaShapeClass.h"
#include "DiskLaserClass.h"

#include "../Abstract/TechnoClass.h"
#include "../Map/CellClass.h"
#include "../Map/MapClass.h"
#include "../Rendering/Surface.h"

#include <cstdio>
#include <cstdlib>

// 本工程只前向声明 BlitterClass，并没有它的定义；两个 Render 实现只把它当
// 非空句柄传递、从不解引用。这里为夹具提供一个最小具体类型，使渲染路径
// 能被真实调用（生产侧不会实例化这个类型，默认路径更不会走到这里）。
class BlitterClass {};

namespace Alpha9Smoke {
namespace {

bool Enabled()
{
    static const bool on = (std::getenv("OPENYR_ALPHA9_SMOKE") != nullptr);
    return on;
}

// DSurface 是 16bpp，Pitch = Width*2；直接读 uint16 比 GetPixel() 的低字节
// 更能区分淡入淡出造成的 alpha 差异。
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
// 半透明贴片：初始化 → 动画 → 特效 → 渲染 → 查询
// ============================================================================
void ShapeScenario(BlitterClass* pBlitter)
{
    uint8 frameData[8 * 8 * 2];
    for (int32 i = 0; i < static_cast<int32>(sizeof(frameData)); ++i)
        frameData[i] = static_cast<uint8>((i % 7) + 1);   // 全非零，便于像素计数

    AlphaShapeClass shape;
    const bool loaded = shape.LoadShape(frameData, 8, 8, 2);

    // ── 状态设置 → 对象初始化 ────────────────────────────────────────────
    shape.SetPosition(20, 20, 7);
    shape.SetTranslucency(0.75f);                    // AlphaLevel = 191
    shape.SetBlendMode(AlphaBlendMode::Additive);    // 混合模式可切换
    shape.SetBlendMode(AlphaBlendMode::Normal);
    shape.SetScale(1.0f, 1.0f);
    shape.SetRotation(370.0f);                       // 归一化到 10 度
    shape.SetCenter(4, 4);
    shape.SetZValue(33);
    shape.SetShadow(true, 80, 1, 1);
    // 0x00FFFFFF != 默认哨兵 0xFFFFFFFF，会真实走 ApplyColorTint；
    // 本树 tint 是按 3-3-2 调色板分量近似，亮色保证像素不被量化成 0。
    shape.SetColorTint(0x00FFFFFF);
    shape.SetVisible(true);

    int32 px = 0, py = 0, pz = 0;
    shape.GetPosition(px, py, pz);
    const bool initOk = loaded && px == 20 && py == 20 && pz == 7
                     && shape.GetAlpha() == 191
                     && shape.GetRotation() == 10.0f
                     && shape.GetZValue() == 33
                     && shape.IsVisibleShape();
    std::fprintf(stderr,
        "[ALPHA9] shape init load=%d pos=%d,%d,%d alpha=%d rot=%d z=%d vis=%d ok=%d\n",
        loaded ? 1 : 0, px, py, pz, shape.GetAlpha(),
        static_cast<int>(shape.GetRotation()), shape.GetZValue(),
        shape.IsVisibleShape() ? 1 : 0, initOk ? 1 : 0);

    // ── 动画：播放 / 变速 / 暂停 / 恢复 / 停止 ───────────────────────────
    shape.PlayAnimation(true);
    shape.SetAnimationSpeed(2);
    shape.Update();
    shape.Update();                                  // 2 拍 → 第 1 帧
    const int32 frame1 = shape.GetCurrentFrame();

    shape.PauseAnimation();
    shape.Update(); shape.Update(); shape.Update(); shape.Update();
    const bool pausedOk = shape.GetCurrentFrame() == frame1 && !shape.IsPlaying();

    shape.ResumeAnimation();
    shape.Update();
    shape.Update();                                  // 再 2 拍 → 回绕第 0 帧
    const int32 frame2 = shape.GetCurrentFrame();
    shape.StopAnimation();
    const bool animOk = frame1 == 1 && pausedOk && frame2 == 0 && !shape.IsPlaying();
    std::fprintf(stderr,
        "[ALPHA9] shape anim f1=%d paused=%d f2=%d stopped=%d ok=%d\n",
        static_cast<int>(frame1), pausedOk ? 1 : 0, static_cast<int>(frame2),
        !shape.IsPlaying() ? 1 : 0, animOk ? 1 : 0);

    // ── 闪光：ApplyFlashEffect 真实消费 alpha ─────────────────────────────
    shape.SetFlash(4, 0xFFFFFFFF);
    const int32 flashed = shape.ApplyFlashEffect(200);
    shape.SetFlash(0, 0xFFFFFFFF);                   // 清掉，避免干扰淡入测试
    const bool flashOk = flashed > 0 && flashed < 200;
    std::fprintf(stderr, "[ALPHA9] shape fx flash=%d ok=%d\n",
        static_cast<int>(flashed), flashOk ? 1 : 0);

    // ── 渲染：普通 / 旋转 / 指定位置 / 淡入 / 淡出 / 隐藏 ─────────────────
    DSurface target(64, 64);
    target.Allocate(64, 64);
    shape.Render(pBlitter, &target);
    const int64 inkPlain = InkSum(target);

    target.Allocate(64, 64);
    shape.RenderWithRotation(pBlitter, &target, 123.0f);
    const int64 inkRot = InkSum(target);
    const bool rotKept = shape.GetRotation() == 10.0f;   // RenderWithRotation 恢复现场

    target.Allocate(64, 64);
    shape.RenderAtPosition(pBlitter, &target, 40, 30);
    const int64 inkAt = InkSum(target);
    int32 ax = 0, ay = 0, az = 0;
    shape.GetPosition(ax, ay, az);
    const bool posKept = ax == 20 && ay == 20 && az == 7; // RenderAtPosition 恢复现场

    shape.SetVisible(false);
    target.Allocate(64, 64);
    shape.Render(pBlitter, &target);
    const int64 inkHidden = InkSum(target);
    const bool hiddenOk = !shape.IsVisibleShape() && inkHidden == 0;
    shape.SetVisible(true);

    shape.StartFadeIn(4);
    shape.Update(); shape.Update();                  // FadeInTimer = 2 → alpha 减半
    target.Allocate(64, 64);
    shape.Render(pBlitter, &target);
    const int64 inkFadeIn = InkSum(target);

    shape.StartFadeOut(4);
    shape.Update(); shape.Update();                  // FadeOutTimer = 2 → alpha 减半
    target.Allocate(64, 64);
    shape.Render(pBlitter, &target);
    const int64 inkFadeOut = InkSum(target);

    const bool renderOk = inkPlain > 0 && inkRot == inkPlain && inkAt == inkPlain
                       && inkFadeIn > 0 && inkFadeIn < inkPlain
                       && inkFadeOut > 0 && inkFadeOut < inkPlain;
    std::fprintf(stderr,
        "[ALPHA9] shape render plain=%lld rot=%lld at=%lld hidden=%lld"
        " fadein=%lld fadeout=%lld rotkept=%d poskept=%d hidden=%d ok=%d\n",
        static_cast<long long>(inkPlain), static_cast<long long>(inkRot),
        static_cast<long long>(inkAt), static_cast<long long>(inkHidden),
        static_cast<long long>(inkFadeIn), static_cast<long long>(inkFadeOut),
        rotKept ? 1 : 0, posKept ? 1 : 0, hiddenOk ? 1 : 0, renderOk ? 1 : 0);
    target.Free();
}

// ============================================================================
// 磁盘激光：初始化 → 逐帧更新 → 伤害结算 → 渲染 → 查询
// ============================================================================
DiskLaserClass* g_pLaser = nullptr;
int32 g_laserIndex = -1;
int32 g_observeLeft = 0;
int32 g_observeLife[3] = { 0, 0, 0 };
float g_observeAngle[3] = { 0.0f, 0.0f, 0.0f };

void LaserScenario(BlitterClass* pBlitter)
{
    DiskLaserManagerClass* pMgr = DiskLaserManagerClass::GetInstance();
    if (pMgr == nullptr) return;

    // ── 状态设置 → 真实对象创建 ──────────────────────────────────────────
    const CoordStruct origin(0, 0, 0);
    const CoordStruct aim(10 * LeptonsPerCell, 0, 0);
    const int32 idx = pMgr->CreateDiskLaser(origin, aim, 25, 40);
    DiskLaserClass* pLaser = pMgr->GetDiskLaser(idx);
    if (pLaser == nullptr) return;

    pLaser->SetBeamWidth(6);
    pLaser->SetRotationSpeed(0.25f);
    pLaser->SetScanRange(30.0f);
    pLaser->SetScanning(false);
    pLaser->SetTracking(true);
    pLaser->SetDamagePerTick(25);
    pLaser->SetDamageInterval(2);
    pLaser->SetLifetime(40);
    pLaser->SetColors(ColorStruct(255, 32, 16), ColorStruct(255, 255, 0),
                      ColorStruct(0, 255, 255));
    pLaser->SetColorSpeed(0.05f);
    pLaser->SetFadeInTime(4);
    pLaser->SetFadeOutTime(4);
    pLaser->SetOwnerHouse(-1);                       // 冒烟目标不属于任何阵营
    pLaser->SetTarget(aim);

    const bool initOk = idx >= 0 && pLaser->GetBeamWidth() == 6
                     && pLaser->IsActiveLaser()
                     && pLaser->GetCurrentLifetime() == 0
                     && pLaser->GetCurrentAngle() == 0.0f;
    std::fprintf(stderr,
        "[ALPHA9] laser init idx=%d width=%d active=%d life=%d angle=%d ok=%d\n",
        static_cast<int>(idx), pLaser->GetBeamWidth(),
        pLaser->IsActiveLaser() ? 1 : 0, pLaser->GetCurrentLifetime(),
        static_cast<int>(pLaser->GetCurrentAngle()), initOk ? 1 : 0);

    // ── 伤害结算：沿光束临时挂一个受击对象，验证逐帧伤害真能落到目标上 ────
    const CellStruct fromCell(static_cast<int16>(10), static_cast<int16>(10));
    const CellStruct hitCell(static_cast<int16>(11), static_cast<int16>(10));
    const CellStruct toCell(static_cast<int16>(20), static_cast<int16>(10));
    CellClass* pHitCell = (MapClass::Instance != nullptr)
                        ? MapClass::Instance->GetCellAt(hitCell) : nullptr;
    bool damageOk = false;
    if (pHitCell != nullptr) {
        pLaser->SetPosition(CellClass::Cell2Coord(fromCell));
        pLaser->SetTarget(CellClass::Cell2Coord(toCell));
        pLaser->CurrentAngle = 0.0f;
        pLaser->ScanAngle = 0.0f;

        TechnoClass target;
        target.Health = 100000;
        target.MaxHealth = 100000;
        ObjectClass* saved = pHitCell->Occupier;
        pHitCell->Occupier = &target;
        pLaser->ApplyBeamDamage();                   // 真实伤害入口
        pHitCell->Occupier = saved;
        damageOk = target.Health < 100000;
        std::fprintf(stderr, "[ALPHA9] laser damage hp=100000->%d ok=%d\n",
            static_cast<int>(target.Health), damageOk ? 1 : 0);
    } else {
        std::fprintf(stderr, "[ALPHA9] laser damage hp=0 reason=no_cell ok=0\n");
    }

    // ── 逐帧更新：扫描角与旋转角推进，伤害计时器按间隔复位 ────────────────
    pLaser->SetScanning(true);
    const float angle0 = pLaser->GetCurrentAngle();
    pLaser->Update();
    pLaser->Update();
    pLaser->Update();
    const float angle3 = pLaser->GetCurrentAngle();
    const bool tickOk = pLaser->GetCurrentLifetime() == 3 && angle3 > angle0;
    std::fprintf(stderr, "[ALPHA9] laser tick life=%d angle=%.2f->%.2f ok=%d\n",
        static_cast<int>(pLaser->GetCurrentLifetime()),
        static_cast<double>(angle0), static_cast<double>(angle3), tickOk ? 1 : 0);

    // ── 渲染：走管理器的真实渲染入口，写入私有离屏面 ─────────────────────
    pLaser->SetPosition(CoordStruct(20, 20, 0));
    pLaser->SetTarget(CoordStruct(120, 20, 0));
    pLaser->CurrentAngle = 0.0f;
    pLaser->ScanAngle = 0.0f;

    DSurface target(64, 64);
    target.Allocate(64, 64);
    pMgr->RenderAllEffects(pBlitter, &target);
    const int64 ink = InkSum(target);
    std::fprintf(stderr, "[ALPHA9] laser render ink=%lld width=%d ok=%d\n",
        static_cast<long long>(ink), pLaser->GetBeamWidth(),
        (ink > 0 && pLaser->GetBeamWidth() == 6) ? 1 : 0);
    target.Free();

    // 留下实例，让后续帧由管理器的 UpdateAllLasers() 自行推进；
    // 伤害置 0、坐标移出地图，保证观察期间不影响任何游戏对象。
    pLaser->SetDamagePerTick(0);
    pLaser->SetPosition(CoordStruct(-10000, -10000, 0));
    pLaser->SetTarget(CoordStruct(-9000, -10000, 0));
    g_pLaser = pLaser;
    g_laserIndex = idx;
    g_observeLeft = 3;
}

} // namespace

void RunOnce()
{
    if (!Enabled()) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    BlitterClass blitter;
    ShapeScenario(&blitter);
    LaserScenario(&blitter);
}

void Observe()
{
    if (!Enabled() || g_observeLeft <= 0 || g_pLaser == nullptr) return;

    const int32 slot = 3 - g_observeLeft;
    g_observeLife[slot] = g_pLaser->GetCurrentLifetime();
    g_observeAngle[slot] = g_pLaser->GetCurrentAngle();
    --g_observeLeft;

    if (g_observeLeft == 0) {
        const bool advanced = g_observeLife[2] > g_observeLife[1]
                           && g_observeLife[1] > g_observeLife[0]
                           && g_observeAngle[2] > g_observeAngle[1]
                           && g_observeAngle[1] > g_observeAngle[0];
        std::fprintf(stderr,
            "[ALPHA9] laser pump life=%d,%d,%d angle=%.2f,%.2f,%.2f ok=%d\n",
            static_cast<int>(g_observeLife[0]), static_cast<int>(g_observeLife[1]),
            static_cast<int>(g_observeLife[2]),
            static_cast<double>(g_observeAngle[0]), static_cast<double>(g_observeAngle[1]),
            static_cast<double>(g_observeAngle[2]), advanced ? 1 : 0);

        if (DiskLaserManagerClass* pMgr = DiskLaserManagerClass::GetInstance())
            pMgr->RemoveDiskLaser(g_laserIndex);
        g_pLaser = nullptr;
        g_laserIndex = -1;
    }
}

} // namespace Alpha9Smoke
