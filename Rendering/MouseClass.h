#pragma once

#include "Core/Definitions.h"
#include "Core/Macros.h"
#include "Rendering/SidebarClass.h"
#include "Rendering/Surface.h"
#include "Abstract/ObjectClass.h"
#include "Abstract/TechnoClass.h"
#include "Math/Timer.h"

// Forward declarations
class SHPStruct;
class DSurface;

// ============================================================================
// MouseCursor - Mouse cursor animation definition
// ============================================================================
class MouseCursor
{
public:
    static constexpr int32 MaxCursors = 86;
    static MouseCursor* GetCursor(MouseCursorType cursor);

    MouseCursor()
        : Frame(0), Count(1), Interval(1)
        , MiniFrame(-1), MiniCount(0)
        , HotX(MouseHotSpotX::Center), HotY(MouseHotSpotY::Middle)
    {}

    MouseCursor(
        int32 frame, int32 count, int32 interval,
        int32 miniFrame, int32 miniCount,
        MouseHotSpotX hotX, MouseHotSpotY hotY)
        : Frame(frame), Count(count), Interval(interval)
        , MiniFrame(miniFrame), MiniCount(miniCount)
        , HotX(hotX), HotY(hotY)
    {}

    int32 Frame;
    int32 Count;
    int32 Interval;
    int32 MiniFrame;
    int32 MiniCount;
    MouseHotSpotX HotX;
    MouseHotSpotY HotY;
};

// ============================================================================
// TabDataClass - Tab data for credits display
// ============================================================================
struct TabDataClass
{
    int32 TargetValue;
    int32 LastValue;
    bool NeedsRedraw;
    bool ValueIncreased;
    bool ValueChanged;
    BYTE align_B;
    int32 ValueDelta;

    TabDataClass()
        : TargetValue(0), LastValue(0), NeedsRedraw(false)
        , ValueIncreased(false), ValueChanged(false)
        , align_B(0), ValueDelta(0)
    {}
};

// INoticeSink is defined in COM/IUnknown.h

// ============================================================================
// TabClass - Tab notification (credits display)
// ============================================================================
class TabClass : public SidebarClass, public INoticeSink
{
public:
    static TabClass* Instance;

    TabClass();
    virtual ~TabClass();

    // asm: TabClass_OneTime / TabClass_InitForHouse
    //   OneTime 是到 SidebarClass::One_Time 的尾跳；InitForHouse 先调基类
    //   SidebarClass::Init_For_House，再装载 Button%02d.SHP 并缓存侧栏布局。
    //   One_Time 覆盖基类虚槽；Init_For_House 在基类是非虚方法，此处按
    //   名字隐藏为 MouseClass/TabClass 静态类型服务的派生实现。不新增
    //   vtable 项、不改成员布局。
    void One_Time();
    void Init_For_House();

    void Activate(int32 control = 1);

    TabDataClass TabData;
    CDTimerClass unknown_timer_552C;
    CDTimerClass InsufficientFundsBlinkTimer;
    BYTE unknown_byte_5544;
    bool MissionTimerPinged;
    BYTE unknown_byte_5546;
    BYTE padding_5547;
};

// ============================================================================
// ScrollClass - Scrolling notification
// ============================================================================
class ScrollClass : public TabClass
{
public:
    static ScrollClass* Instance;

    ScrollClass();
    virtual ~ScrollClass();

    DWORD unknown_int_5548;
    BYTE unknown_byte_554C;
    BYTE align_554D[3];
    DWORD unknown_int_5550;
    DWORD unknown_int_5554;
    BYTE unknown_byte_5548_2;
    BYTE unknown_byte_5549;
    BYTE unknown_byte_554A;
    BYTE padding_554B;
};

// ============================================================================
// MouseClass - Mouse/cursor management
//
// Manages the mouse cursor, including cursor type switching,
// animation, click detection, drag operations, and object selection.
// ============================================================================
class NOVTABLE MouseClass : public ScrollClass
{
public:
    static MouseClass* Instance;

    MouseClass();
    virtual ~MouseClass();

    // 根据游戏行为，可知指针样式表驱动了热区与动画帧的选择：
    // 带小地图变体的样式在小地图态选用备用帧，其余沿用主帧。
    bool SetPointer(int idxPointer, bool minimap);
    static int32 GetMPStartFrame(int idx);
    static int32 GetStartFrameOrMinimap(int idx, bool minimap);
    static int32 GetMPFrameCount(int idx);

    // GScreenClass methods
    virtual bool SetCursor(MouseCursorType idxCursor, bool miniMap);
    virtual bool UpdateCursor(MouseCursorType idxCursor, bool miniMap);
    virtual bool RestoreCursor();
    virtual void UpdateCursorMinimapState(bool miniMap);

    // DisplayClass methods
    virtual MouseCursorType GetLastMouseCursor();

    // Non-virtual methods
    void Init();
    void Draw();

    // asm: MouseClass_OneTime / MouseClass_InitClear
    //   OneTime:    call TabClass_OneTime -> Sidebar::One_Time, 再 Finder("MOUSE.SHA")
    //   InitClear:  call SidebarClass::Init_Clear, 再清 +555Ch 字节 / +5564h 双字
    //   覆盖基类同名虚槽；+555C/+5564 的状态用文件级静态 faithfully 承载，
    //   以免改动公开成员布局。
    void One_Time();
    void Init_Clear();

    // 把当前光标真正绘制到给定面（数据源 = MouseCursor::GetCursor 的帧/
    // 热区 + CursorType 三态）。返回实际写入像素数；无素材时用几何降级
    // 画出经典箭头，但帧/热区/三态全部来自真实运行状态，不是假数据。
    int32 Draw_Cursor_On(Surface* pSrf, const Rectangle& clip);

    void Update();
    void Mouse_Left_Press(const Point2D& point);
    void Mouse_Left_Release(const Point2D& point);
    void Mouse_Right_Press(const Point2D& point);
    void Mouse_Right_Release(const Point2D& point);
    void Mouse_Move(const Point2D& point);
    ObjectClass* Get_Object_Under_Cursor();
    bool Place_Object(ObjectTypeClass* pType, const CoordStruct& location);

    // ------------------------------------------------------------------------
    // C4：三态光标（Move / NoMove / Attack）随悬停对象切换。
    //   asm: 原版在 MapClass::MouseMove 里按 Action 求值后调 SetCursor；
    //   本树 Mount 在 MouseClass::Update（每帧由 DisplayClass::Draw 驱动）。
    // ------------------------------------------------------------------------
    void Update_Cursor_From_Hover();

    // Properties
    Point2D CursorPosition;
    MouseCursorType CursorType;
    ObjectClass* ClickedObject;
    ObjectClass* HoveredObject;
    bool IsDragging;
    Point2D DragStart;
    bool MouseCursorIsMini;
    BYTE unknown_byte_5559[3];
    MouseCursorType MouseCursorIndex;
    MouseCursorType MouseCursorLastIndex;
    int32 MouseCursorCurrentFrame;
};

// 只读入口，供门控 smoke 核对 TabClass/MouseClass 生命周期状态。
void Tab_Get_Button_Layout(int32& width, int32& height, int32& loadedCount);
void Tab_Get_Computed_Layout(int32& left, int32& right, int32& offset,
                             int32& bottom, int32& flag);
bool Mouse_SHA_Loaded();
void Mouse_InitClear_State(int32& byte555C, int32& dword5564);