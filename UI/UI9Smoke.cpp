// ============================================================================
// UI/UI9Smoke.cpp —— 控件状态/绘制函数族的无头回路驱动
//
// 本树把 gamemd.exe 的 Gadget 控件族逐个复刻了出来，但引擎主循环里没有
// Gadget 树的逐帧泵（GScreenClass::DrawOnTop 在无头回放里不跑），所以这些
// 控件此前只停留在“函数体存在、零调用”的状态。这里把 UI 子系统**自己的**
// 绘制/输入入口接起来：
//
//   GadgetHelpers::DrawGadgetTree / UpdateGadgetTree / DispatchEvent
//     -> MessageBoxClass::Draw / HandleEvent
//     -> ProgressBarClass::Draw（GetPercentage 消费点）
//     -> SliderClass::Draw（GetNormalized 消费点）
//     -> TextButtonClass::Draw / HandleEvent（SetAutoRepeat 连发消费点）
//   再通过 ShapeButtonClass::Draw_Me + 该类的状态入口覆盖形状所有权、
//   闪烁位、选中/悬停态。
//
// 全部只在 OPENYR_UI9_SMOKE 存在时执行；默认路径零输出、零副作用。
// 绘制落在一张私有 DSurface 上，不触碰 [PRESENT] 基线帧。
// ============================================================================

#include <UI/Gadget.h>
#include <UI/MessageBox.h>
#include <UI/TextButton.h>
#include <UI/ProgressBar.h>
#include <UI/Slider.h>
#include <UI/ShapeButtonClass.h>

#include <Rendering/Surface.h>

#include <cstdio>

// GadgetHelpers 只在 Gadget.cpp 内定义、未进公共头；这里按原签名 extern 声明，
// 不改公共头文件（避免触碰类布局/vtable）。
namespace GadgetHelpers {
    void DrawGadgetTree(GadgetClass* pRoot, Surface* pSurface);
    bool DispatchEvent(GadgetClass* pRoot, const GadgetEvent& event) noexcept;
    bool UpdateGadgetTree(GadgetClass* pRoot) noexcept;
}
#include <cstdlib>

namespace
{
    int32 s_Blits    = 0;
    int32 s_LastFrame = -1;
    int32 s_Callbacks = 0;

    bool UI9_ShapeBlit(void* /*pShape*/, int32 frame, int32 /*x*/, int32 /*y*/,
                       int32 /*w*/, int32 /*h*/, uint32 /*flags*/)
    {
        ++s_Blits;
        s_LastFrame = frame;
        return true;
    }

    void UI9_ButtonCallback(GadgetClass* /*pGadget*/, int32 /*actionID*/,
                            void* /*pUserData*/)
    {
        ++s_Callbacks;
    }

    GadgetEvent MakeEvent(GadgetEventType type, int32 x, int32 y, int32 key = 0)
    {
        GadgetEvent ev;
        ev.Type = type;
        ev.MousePos = Point2D(x, y);
        ev.Key = key;
        ev.WheelDelta = 0;
        ev.Modifiers = 0;
        return ev;
    }
}

void UI9_RunSmoke()
{
    if (std::getenv("OPENYR_UI9_SMOKE") == nullptr)
        return;
    // 一次性门控：本场景由 TechnoClass::Update 每帧调度，跑一次即止，
    // 避免每帧重建控件树导致探针刷屏与资源反复分配。
    static bool s_done = false;
    if (s_done)
        return;
    s_done = true;

    DSurface surface(320, 240);
    surface.Allocate(320, 240);

    GadgetClass root(0, 0, 320, 240, 900);
    int32 treeDraws = 0;
    int32 treeUpdates = 0;
    int32 treeEvents = 0;

    // ---- 1) MessageBoxClass：标志入口 + 居中显示 --------------------------
    MessageBoxClass* pBox =
        new MessageBoxClass("UI9", "state and draw chain", MB_OKCANCEL);
    pBox->ShowCentered(640, 400);
    // 标志变化必须重建按钮（真实入口，不直接写 MsgFlags）。
    pBox->SetFlags(MB_YESNOCANCEL);
    root.Children.Add(pBox);
    std::fprintf(stderr, "[UI9] msgbox flags=0x%X buttons=%d center=(%d,%d)\n",
                 static_cast<unsigned>(static_cast<uint32>(pBox->GetFlags())),
                 pBox->Children.Count, pBox->GetX(), pBox->GetY());

    // ---- 2) ProgressBarClass：百分比查询 + 跑马灯模式 ---------------------
    ProgressBarClass* pBar = new ProgressBarClass(10, 10, 200, 20, 0, 100, 1);
    pBar->SetValue(42);
    root.Children.Add(pBar);
    const int32 pct = pBar->GetPercentage();
    pBar->SetMarquee(true);
    const int32 marqueeOn = pBar->IsMarquee() ? 1 : 0;
    int32 barDraws = 0;
    GadgetHelpers::DrawGadgetTree(pBar, &surface);
    ++barDraws;
    pBar->SetMarquee(false);
    const int32 marqueeOff = pBar->IsMarquee() ? 1 : 0;
    GadgetHelpers::DrawGadgetTree(pBar, &surface);
    ++barDraws;
    std::fprintf(stderr, "[UI9] progress pct=%d marquee=%d/%d draws=%d\n",
                 pct, marqueeOn, marqueeOff, barDraws);

    // ---- 3) SliderClass：归一化取值进入绘制链 ----------------------------
    SliderClass* pSlider = new SliderClass(10, 40, 200, 20, 0, 100, 2);
    pSlider->SetValue(75);
    root.Children.Add(pSlider);
    const float norm = pSlider->GetNormalized();
    const int32 thumb = pSlider->GetThumbPosition();
    // 键盘输入经真实事件处理器推进一格，再走绘制。
    pSlider->HandleEvent(MakeEvent(GadgetEventType::KeyDown, 0, 0, 39));
    GadgetHelpers::DrawGadgetTree(pSlider, &surface);
    std::fprintf(stderr, "[UI9] slider norm=%.3f after=%d thumb=%d value=%d\n",
                 norm, pSlider->GetValue(), thumb, pSlider->GetValue());

    // ---- 4) ShapeButtonClass：形状所有权 / 闪烁 / 选中 / 悬停 ------------
    ShapeButtonClass::Set_Shape_Blit(UI9_ShapeBlit);
    ShapeButtonClass shapeBtn(7, nullptr, 0);
    uint8* ownedShape = new uint8(0);
    shapeBtn.SetShape(ownedShape, false);   // 先装载，不拥有
    shapeBtn.SetOwnsShape(true);            // 再转移所有权（+0x5C）
    shapeBtn.SetDimensions(32, 16);
    shapeBtn.SetTopLeft(4, 4);
    shapeBtn.Flash(4, 0, 1);
    shapeBtn.SetDisabled(true);             // 禁用态下 AI 推进闪烁而不立即清除
    shapeBtn.AI();
    const int32 flash = shapeBtn.GetFlashFlag() ? 1 : 0;
    shapeBtn.SetSelected(true);
    shapeBtn.SetHovered(true);
    shapeBtn.Draw_Me(true);
    shapeBtn.SetDisabled(false);
    std::fprintf(stderr,
                 "[UI9] shape loaded=%d owns=%d flash=%d selected=%d hovered=%d frame=%d blits=%d\n",
                 shapeBtn.Shape != nullptr ? 1 : 0,
                 shapeBtn.OwnsShape ? 1 : 0, flash,
                 shapeBtn.Selected ? 1 : 0, shapeBtn.IsHovered ? 1 : 0,
                 s_LastFrame, s_Blits);

    // ---- 5) TextButtonClass：长按连发 ------------------------------------
    TextButtonClass* pBtn = new TextButtonClass(10, 70, 80, 24, "UI9", 3);
    pBtn->SetAutoRepeat(true, 1, 1);
    pBtn->SetCallback(UI9_ButtonCallback, nullptr);
    root.Children.Add(pBtn);

    // 输入链：真实 DispatchEvent 命中子按钮 -> HandleEvent(MouseDown)。
    if (GadgetHelpers::DispatchEvent(&root,
                                     MakeEvent(GadgetEventType::MouseDown, 20, 80)))
        ++treeEvents;
    // 绘制链：每帧 Draw 推进连发计时器。
    for (int32 i = 0; i < 3; ++i)
    {
        GadgetHelpers::DrawGadgetTree(&root, &surface);
        ++treeDraws;
    }
    if (GadgetHelpers::DispatchEvent(&root,
                                     MakeEvent(GadgetEventType::MouseUp, 20, 80)))
        ++treeEvents;
    const int32 repeats = s_Callbacks;
    std::fprintf(stderr, "[UI9] textbtn repeat=%d callbacks=%d\n",
                 pBtn->IsAutoRepeat() ? 1 : 0, repeats);

    // 整棵树的更新/绘制链都真实走一遍。
    if (GadgetHelpers::UpdateGadgetTree(&root))
        ++treeUpdates;
    GadgetHelpers::DrawGadgetTree(&root, &surface);
    ++treeDraws;
    std::fprintf(stderr, "[UI9] tree draws=%d updates=%d events=%d\n",
                 treeDraws, treeUpdates, treeEvents);

    surface.Free();
}

// 驱动改由 TechnoClass::Update 的每帧调度点调用（与 MIND/VET/WH9 同模式）。
// 旧的静态引导在 main() 之前、全局构造未完成时运行，导致 GadgetClass 析构
// 访问未初始化全局而 SIGSEGV；移除后由运行时 tick 驱动，生命周期安全。
