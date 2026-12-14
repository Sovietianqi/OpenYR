#include "Game/GameInput.h"

#include <cstdio>
#include <cstdlib>

#include "Rendering/DisplayClass.h"
#include "Rendering/SidebarClass.h"
#include "Rendering/TacticalClass.h"
#include "Rendering/MouseClass.h"
#include "Game/Externs.h"
#include "Game/Game.h"
#include "Houses/HouseClass.h"
#include "Houses/FactoryClass.h"

// OPENYR_GAME10_SMOKE：真实键盘入口消费 TogglePause / Cheat_Input。
// 实现在 Game/Game.cpp，门控在函数内部（默认路径只是一次静态布尔判断）。
extern bool Game10_Active();
extern void Game10_OnKey(int32 key);

// ============================================================================
// 输入泵实现说明
//
// 原版（gamemd.exe）的鼠标事件由 WndProc 收下后压进 WWMouseClass 队列，
// 再在 GScreenClass::GetInputAndUpdate 里按"侧边栏 → 战场"的顺序分发：
//   * 落在侧边栏矩形内 → SidebarClass 的 gadget 链（图标点击 / 滚动条）
//   * 其余 → DisplayClass::Mouse_Left_Press / Mouse_Left_Up / Mouse_Move
// 本模块按同一顺序分发，避免"侧边栏点一下顺手把战场框选也启动了"。
//
// 坐标空间：全部是**视口像素**。TacticalClass::ScreenToCell / HitTest 用的
// 就是这套坐标（渲染侧 CoordsToScreen 后再减 GetTacticalOrigin()）。
// ============================================================================

namespace
{
    bool  s_LeftHeld           = false;
    bool  s_DownInSidebar      = false;
    bool  s_DbgCached          = false;
    bool  s_Dbg                = false;
    int32 s_LastX              = 0;
    int32 s_LastY              = 0;

    bool Dbg()
    {
        if (!s_DbgCached)
        {
            s_DbgCached = true;
            s_Dbg = (std::getenv("OPENYR_INPUT_DBG") != nullptr);
        }
        return s_Dbg;
    }

    void Log(const char* what, int32 a, int32 b, const char* extra = "")
    {
        if (!Dbg())
            return;
        std::fprintf(stderr, "[INPUT] %s x=%d y=%d %s\n", what, a, b, extra);
    }

    // 屏幕尺寸：优先战术层（它会从 TheDisplay 同步），退回 640x400。
    void ScreenSize(int32* pW, int32* pH)
    {
        int32 w = 640;
        int32 h = 400;
        if (TacticalClass::Instance != nullptr)
        {
            if (TacticalClass::Instance->ScreenWidth  > 0) w = TacticalClass::Instance->ScreenWidth;
            if (TacticalClass::Instance->ScreenHeight > 0) h = TacticalClass::Instance->ScreenHeight;
        }
        else if (TheDisplay != nullptr)
        {
            if (TheDisplay->ScreenWidth  > 0) w = TheDisplay->ScreenWidth;
            if (TheDisplay->ScreenHeight > 0) h = TheDisplay->ScreenHeight;
        }
        *pW = w;
        *pH = h;
    }

    // 与 SidebarClass::Draw_UI / MouseClass 的 In_Sidebar 共用 Panel_Rect，
    // 保证"画在哪"与"点在哪"同一套换算。
    bool HitSidebar(const Point2D& p)
    {
        int32 w = 640, h = 400;
        ScreenSize(&w, &h);
        const Rectangle r = SidebarClass::Panel_Rect(w, h);
        return (p.X >= r.X && p.X < r.X + r.Width &&
                p.Y >= r.Y && p.Y < r.Y + r.Height);
    }

    DisplayClass* Disp() { return DisplayClass::Instance; }
}

namespace GameInput
{

void MouseMove(int32 x, int32 y)
{
    s_LastX = x;
    s_LastY = y;

    DisplayClass* pDisp = Disp();
    if (pDisp == nullptr)
        return;

    const Point2D p(x, y);

    // DisplayClass::Mouse_Move 更新 CursorPosition 与放置预览的跟随；
    // 按住左键时再走 Mouse_Left_Held 推进框选带。
    pDisp->Mouse_Move(p);
    if (s_LeftHeld)
        pDisp->Left_Held();
}

void LeftButtonDown(int32 x, int32 y)
{
    s_LastX = x;
    s_LastY = y;

    const Point2D p(x, y);

    // 1) 侧边栏优先：命中即由 gadget 链消费，不进入战场状态机。
    if (HitSidebar(p))
    {
        s_DownInSidebar = true;
        if (SidebarClass::Instance != nullptr)
            SidebarClass::Instance->Handle_Mouse_Click(p, false);
        Log("left-down/sidebar", x, y);
        return;
    }

    s_DownInSidebar = false;
    s_LeftHeld      = true;

    if (Disp() != nullptr)
    {
        // 走 DisplayClass::Left_Press()（原版 vtable 槽）：它内部用
        //   CursorPosition 调 Mouse_Left_Press。先把光标同步到事件坐标，
        //   否则在没有先行 mouse-motion 的情况下会用到上一次的位置。
        Disp()->CursorPosition = p;
        Disp()->Left_Press();
    }

    Log("left-down", x, y);
}

void LeftButtonUp(int32 x, int32 y)
{
    s_LastX = x;
    s_LastY = y;

    const Point2D p(x, y);
    const bool wasSidebar = s_DownInSidebar;
    s_DownInSidebar = false;
    s_LeftHeld      = false;

    // 侧边栏的点击在按下时已处理完（ProcessCameoClick 是 press 语义）；
    // 释放只收尾，绝不能把这次点击再交给战场当选择/放置。
    if (wasSidebar)
    {
        Log("left-up/sidebar", x, y);
        return;
    }

    if (Disp() != nullptr)
    {
        Disp()->CursorPosition = p;
        Disp()->Left_Release();
    }

    Log("left-up", x, y);
}

void RightButtonDown(int32 x, int32 y)
{
    s_LastX = x;
    s_LastY = y;

    const Point2D p(x, y);

    // 侧边栏右键 = 取消当前生产项（原版行为），不进战场。
    if (HitSidebar(p))
    {
        if (SidebarClass::Instance != nullptr)
            SidebarClass::Instance->Handle_Mouse_Click(p, true);
        Log("right-down/sidebar", x, y);
        return;
    }

    if (Disp() != nullptr)
    {
        Disp()->CursorPosition = p;
        Disp()->Right_Press();
    }

    Log("right-down", x, y);
}

void RightButtonUp(int32 x, int32 y)
{
    s_LastX = x;
    s_LastY = y;

    if (Disp() != nullptr)
        Disp()->RightMouseButtonUp(0);

    Log("right-up", x, y);
}

void KeyDown(int32 key)
{
    KeyDownEx(key, false, false);
}

void KeyDownEx(int32 key, bool ctrl, bool shift)
{
    (void)shift;

    // wp10/game10：每个真实按键先过一次受控钩子（TogglePause / Cheat_Input）。
    if (Game10_Active())
        Game10_OnKey(key);

    DisplayClass* pDisp = Disp();

    // ── 编组（Ctrl+数字 = 设定，数字 = 召回）──────────────────────────────
    //   原版 TacticalClass 的 0..9 热键；本树对应的成员写好了却没人调：
    //   DefineSelectionAsTeamXX / EraseTeamXX / CountMembersOfTeamXX /
    //   UnselectedTeamMembersExist / CollectSelectedIDs。
    if (key >= '0' && key <= '9')
    {
        const int32 team = key - '0';
        TacticalClass* pTac = TacticalClass::Instance;
        if (pTac != nullptr)
        {
            if (ctrl)
            {
                // 已有该组的成员先清空（原版 Ctrl+数字 是覆盖语义）
                if (pTac->CountMembersOfTeamXX(team) > 0)
                    pTac->EraseTeamXX(team);

                if (pTac->SelectedObjects.Count > 0)
                {
                    pTac->DefineSelectionAsTeamXX(team);
                    Log("key/team-set", team, pTac->SelectedObjects.Count);
                }
            }
            else if (pTac->CountMembersOfTeamXX(team) > 0)
            {
                // 召回：先清选择，再把该组成员选上（原版同样整组选中）。
                for (int32 i = 0; i < pTac->SelectedObjects.Count; ++i)
                {
                    ObjectClass* pOld = pTac->SelectedObjects[i];
                    if (pOld != nullptr)
                        pOld->Deselect();
                }
                pTac->SelectedObjects.Clear();
                pTac->SelectedTeamIds.Clear();

                int32 picked = 0;
                if (TechnoClass::Array != nullptr)
                {
                    for (int32 i = 0; i < TechnoClass::Array->Count; ++i)
                    {
                        TechnoClass* pObj = TechnoClass::Array->Items[i];
                        if (pObj == nullptr || pObj->Group != static_cast<int8>(team))
                            continue;
                        if (pObj->IsDead() || pObj->IsInLimbo)
                            continue;
                        // 组号本身就是"玩家此前亲手设定的成员"这一事实，
                        //   不再按 Owner 过滤 —— 原版 Ctrl+数字 只可能把
                        //   自己的单位编进组，多一道 Owner 判定反而会把
                        //   老存档/切换阵营后的合法成员挡在外面。
                        pObj->Select();
                        pTac->SelectedObjects.Add(pObj);
                        pTac->SelectedTeamIds.Add(team);
                        ++picked;
                    }
                }
                if (picked > 0)
                {
                    if (DisplayClass::Instance != nullptr)
                        DisplayClass::Instance->MarkToRedraw();
                    Log("key/team-recall", team, picked);
                }
            }
        }
    }


    switch (key)
    {
    case 27:   // ESC —— 取消放置 / 退出命令模式（原版同义）
        if (pDisp != nullptr)
            pDisp->RightMouseButtonUp(0);
        Log("key/esc", 0, 0);
        break;

    case 9:    // Tab —— 侧边栏切页
        if (SidebarClass::Instance != nullptr)
        {
            const int32 next = (SidebarClass::Instance->ActiveTabIndex + 1) % 4;
            SidebarClass::Instance->Select_Tab(next);
        }
        Log("key/tab", 0, 0);
        break;

    // Q/W/E/R —— 直接跳到第 1..4 页（建造 / 防御 / 步兵 / 车辆）。
    //   原版这套是 SidebarClass 的 gadget 热键，本树侧边栏没有热键表，
    //   这里按页序给出等价入口。第 4 页是飞行器，本树 4 页与 asm 的
    //   TabCount 一致（见 SidebarClass::MaxTabs）。
    case 'q': case 'Q':
        if (SidebarClass::Instance) SidebarClass::Instance->Select_Tab(0);
        break;
    case 'w': case 'W':
        if (SidebarClass::Instance) SidebarClass::Instance->Select_Tab(1);
        break;
    case 'e': case 'E':
        if (SidebarClass::Instance) SidebarClass::Instance->Select_Tab(2);
        break;
    case 'r': case 'R':
        if (SidebarClass::Instance) SidebarClass::Instance->Select_Tab(3);
        break;

    // S —— 出售模式开/关（原版：Sell_Mode_Control 的键盘等价入口）。
    case 's': case 'S':
        if (pDisp != nullptr)
        {
            pDisp->SellMode = !pDisp->SellMode;
            if (pDisp->SellMode) pDisp->RepairMode = false;
            pDisp->MarkToRedraw();
        }
        Log("key/sell", pDisp ? (pDisp->SellMode ? 1 : 0) : -1, 0);
        break;

    // G —— 警戒/守卫模式（RepairMode 的邻居位，原版 G 是 Guard）。
    case 'g': case 'G':
        if (pDisp != nullptr)
        {
            if (TacticalClass::Instance != nullptr &&
                TacticalClass::SelectedObjects.Count > 0)
            {
                for (int32 i = 0; i < TacticalClass::SelectedObjects.Count; ++i)
                {
                    ObjectClass* pObj = TacticalClass::SelectedObjects[i];
                    if (pObj == nullptr) continue;
                    TechnoClass* pT = static_cast<TechnoClass*>(pObj);
                    if (pT->IsDead()) continue;
                    pT->DispatchMission(Mission::Guard);
                }
            }
        }
        Log("key/guard", 0, 0);
        break;

    default:
        break;
    }
}

void KeyUp(int32 key)
{
    (void)key;
}

void PerFrame()
{
    // 目前没有需要逐帧推进的按键状态（滚动走边缘检测、编队是即时命令）。
    // 保留入口以便后续接入"按住右键拖动地图"这类持续语义。
}

// ============================================================================
// AutoplayTick —— 无头自证脚本（OPENYR_AUTOPLAY=1）
//
// 沙箱里没有 X11，真实鼠标事件进不来，于是"点击→下单→选中→下令"这条链
// 只能靠注入事件来证明。本函数按帧号走一个固定剧本：
//   20 帧：点侧边栏第 0 个图标（进生产队列）
//   40 帧：点地图上玩家第一个单位（选中）
//   60 帧：右键该单位斜上方 80,40 像素（移动命令）
// 每一步都会走与真实点击完全相同的入口（GameInput::ClickAt），因此能
// 覆盖 SDL → GameInput → DisplayClass/SidebarClass 的整条路由。
// ============================================================================
void AutoplayTick()
{
    if (std::getenv("OPENYR_AUTOPLAY") == nullptr)
        return;

    const int32 f = Game::GetCurrentFrame();

    static bool s_clickedCameo = false;
    static bool s_selected     = false;
    static bool s_ordered      = false;
    static Point2D s_unitScreen(0, 0);

    if (!s_clickedCameo && f >= 20)
    {
        s_clickedCameo = true;
        if (SidebarClass::Instance != nullptr &&
            SidebarClass::Instance->TabCameoList.Count > 0)
        {
            const Point2D p = SidebarClass::Instance->Cameo_Center(0);
            std::fprintf(stderr, "[AUTO] cameo click at (%d,%d)\n", p.X, p.Y);
            ClickAt(p.X, p.Y, false);
        }
        else
        {
            std::fprintf(stderr, "[AUTO] no cameo available\n");
        }
    }

    // ── 建造队列：右键取消 ───────────────────────────────────────────────
    //   帧 20 的左键已经把这个图标推进队列；这里在 28 帧右键同一图标，
    //   走 SidebarClass 的 cc_right 分支 → HouseClass::AbandonProductionOf。
    //   本脚本只证明"右键事件确实路由到了侧边栏"，队列数量的增减由
    //   tools/run_production_test.sh（OPENYR_PROD_SMOKE）单独断言 ——
    //   默认场景的玩家不一定有兵营/战车工厂，硬在这里读队列会得到 -1
    //   而看起来像失败。
    static bool s_cameoCancel = false;
    if (!s_cameoCancel && f >= 28)
    {
        s_cameoCancel = true;
        if (SidebarClass::Instance != nullptr)
        {
            const Point2D p = SidebarClass::Instance->Cameo_Center(0);
            std::fprintf(stderr, "[AUTO] cameo right-click at (%d,%d)\n", p.X, p.Y);
            ClickAt(p.X, p.Y, true);
        }
    }

    if (!s_selected && f >= 40)
    {
        s_selected = true;

        TechnoClass* pPick = nullptr;
        Point2D pickScreen(0, 0);

        if (TechnoClass::Array != nullptr && TacticalClass::Instance != nullptr)
        {
            const Point2D origin = TacticalClass::Instance->GetTacticalOrigin();

            for (int32 i = 0; i < TechnoClass::Array->Count; ++i)
            {
                TechnoClass* pT = TechnoClass::Array->GetItem(i);
                if (pT == nullptr || pT->IsDead() || pT->IsInLimbo)
                    continue;

                const CoordStruct c = pT->GetCoords();
                Point2D sc = TacticalClass::Instance->CoordsToScreen(c);
                sc.X -= origin.X;
                sc.Y -= origin.Y - TacticalClass::AdjustForZ(c.Z);

                // 只挑**屏幕内**的对象：默认场景里很多单位在视口外，
                //   点在屏幕外什么也选不中（会把 sel 留成 0）。
                if (sc.X < 8 || sc.X > 460 || sc.Y < 8 || sc.Y > 392)
                    continue;

                // 默认场景里玩家房与"第一个有单位的房"不一定是同一个
                //   （gamerecon 生成 Russians，玩家是 Americans）。
                //   自证剧本只验证"点得到、选得中"，不限定阵营。
                pPick = pT;
                pickScreen = sc;
                break;
            }
        }

        if (pPick != nullptr)
        {
            s_unitScreen = pickScreen;

            std::fprintf(stderr, "[AUTO] select unit at (%d,%d)\n",
                         pickScreen.X, pickScreen.Y);
            ClickAt(pickScreen.X, pickScreen.Y, false);
        }
        else
        {
            std::fprintf(stderr, "[AUTO] no player unit found\n");
        }
    }

    if (!s_ordered && f >= 60)
    {
        s_ordered = true;
        const int32 tx = s_unitScreen.X + 80;
        const int32 ty = s_unitScreen.Y + 40;
        std::fprintf(stderr, "[AUTO] move order to (%d,%d) sel=%d\n",
                     tx, ty, (int)TacticalClass::SelectedObjects.Count);
        ClickAt(tx, ty, true);
    }

    // 编组自证：100 帧 Ctrl+1 设为 1 组；110 帧按 1 召回（应先清选择再整组选上）。
    //   覆盖 TacticalClass 的 DefineSelectionAsTeamXX / EraseTeamXX /
    //   CountMembersOfTeamXX / CollectSelectedIDs 这条此前无人调用的链。
    static bool s_teamSet = false;
    static bool s_teamRecall = false;

    if (!s_teamSet && f >= 100)
    {
        s_teamSet = true;
        const int32 before = (TacticalClass::Instance != nullptr)
                                 ? TacticalClass::SelectedObjects.Count : -1;
        KeyDownEx('1', true, false);          // Ctrl+1
        const int32 members = (TacticalClass::Instance != nullptr)
                                  ? TacticalClass::Instance->CountMembersOfTeamXX(1) : -1;
        std::fprintf(stderr, "[AUTO] team set: sel_before=%d members=%d\n",
                     before, members);
    }

    if (!s_teamRecall && f >= 110)
    {
        s_teamRecall = true;
        KeyDownEx('1', false, false);         // 1
        const int32 after = (TacticalClass::Instance != nullptr)
                                ? TacticalClass::SelectedObjects.Count : -1;
        std::fprintf(stderr, "[AUTO] team recall: sel=%d\n", after);
    }

    // 末态：150 帧后把被选中对象的坐标/任务打出来，用于判定"右键真的让它
    //   走了"（坐标应偏离初始 (s_unitScreen) 对应的位置）。
    static bool s_reported = false;
    if (!s_reported && f >= 150)
    {
        s_reported = true;
        if (TacticalClass::SelectedObjects.Count > 0)
        {
            TechnoClass* pT =
                static_cast<TechnoClass*>(TacticalClass::SelectedObjects[0]);
            if (pT != nullptr && TacticalClass::Instance != nullptr)
            {
                const CoordStruct c = pT->GetCoords();
                const Point2D origin = TacticalClass::Instance->GetTacticalOrigin();
                Point2D sc = TacticalClass::Instance->CoordsToScreen(c);
                sc.X -= origin.X;
                sc.Y -= origin.Y - TacticalClass::AdjustForZ(c.Z);
                std::fprintf(stderr,
                             "[AUTO] end screen=(%d,%d) start=(%d,%d) "
                             "mission=%d health=%d\n",
                             sc.X, sc.Y, s_unitScreen.X, s_unitScreen.Y,
                             static_cast<int>(pT->GetMission()),
                             static_cast<int>(pT->Health));
            }
        }
        else
        {
            std::fprintf(stderr, "[AUTO] end: selection empty\n");
        }
    }
}

void ClickAt(int32 x, int32 y, bool rightButton)
{
    GameInput::MouseMove(x, y);
    if (rightButton)
    {
        GameInput::RightButtonDown(x, y);
        GameInput::RightButtonUp(x, y);
    }
    else
    {
        GameInput::LeftButtonDown(x, y);
        GameInput::LeftButtonUp(x, y);
    }
}

} // namespace GameInput
