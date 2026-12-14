#include "TimerClass.h"

TimerClass::TimerClass() noexcept
    : Started(0)
    , Accumulated(0)
    , Duration(0)
{
}

void TimerClass::Start()
{
    Started = 1;
    Accumulated = 0;
}

void TimerClass::StartWithDuration(int32 duration)
{
    Started = 1;
    Duration = duration;
    Accumulated = 0;
}

void TimerClass::StartIfEmpty(int32 duration)
{
    if (Started == 0 || Duration == 0) {
        StartWithDuration(duration);
    }
}

int32 TimerClass::GetTimeLeft() const
{
    if (Started == 0) {
        return 0;
    }
    return Duration - Accumulated;
}

int32 TimerClass::GetTimeLeft2() const
{
    const int32 left = GetTimeLeft();
    return (left > 0) ? left : 0;
}

void TimerClass::Stop()
{
    Started = 0;
}

// ============================================================================
// M212 受控场景 —— Math / Helpers / Core 工具函数接回真实计算入口
//
//   由 TechnoClass::Update 每帧经 OpenYRSmoke::RunAll 驱动；本场景自带
//   OPENYR_M212_SMOKE 开关与一次性 s_done 门控，默认路径零副作用、零输出。
//   所有调用都是对应工具函数在引擎里的真实用途（转向限幅 / 三角插值 /
//   向量长度 / 计数复位 / 宽字符串槽赋值 / 帧计时 / 存档指针回填）。
// ============================================================================
#include <Core/SmokeRegistry.h>
#include <Helpers/CounterClass.h>
#include <Helpers/Unicode.h>
#include <Math/FacingStruct.h>
#include <Math/FloatMath.h>
#include <Math/Vector3D.h>
#include <Core/SwizzleManagerClass.h>
#include <cstdio>
#include <cstdlib>
#include <cwchar>

static void M212_ToolsSmoke()
{
    if (std::getenv("OPENYR_M212_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    // FacingStruct：转向限幅 + 进行中判定（飞机/炮塔转向入口）。
    FacingStruct face;
    face.InitTurnable(200);                 // 限幅到 0x7F
    face.FacingCurrent = 10;
    face.FacingTarget = 40;
    face.TurnDuration = 8;
    const bool turning = face.IsSet();      // StartFrame=-1 -> 全时长，delta>0

    // FloatMath：三角插值的反正弦（渲染插值入口）。
    const float asinHalf = FloatMath::arcsin(0.5f);

    // Vector3D：三分量长度（3-4-12 -> 13）。
    const VecFloat3D vec(3.0, 4.0, 12.0);
    const double len = vec.GetLength();

    // CounterClass：命中计数与清零（命中/统计入口）。
    CounterClass counter;
    counter.AddItem(5);
    counter.AddItem(7);
    const int32 cntBefore = counter.GetItemCount();
    counter.ResetToZero();
    const int32 cntAfter = counter.GetItemCount();

    // Unicode：宽字符串槽赋值与数值化（本地化/显示入口）。
    wchar_t* pSlot = nullptr;
    Unicode::AssignString(&pSlot, L"M212");
    const int strLen = (pSlot != nullptr) ? (int)std::wcslen(pSlot) : -1;
    delete[] reinterpret_cast<BYTE*>(pSlot);
    wchar_t* pNum = nullptr;
    Unicode::AssignStringNumeric(&pNum, 1234);
    const int numLen = (pNum != nullptr) ? (int)std::wcslen(pNum) : -1;
    delete[] reinterpret_cast<BYTE*>(pNum);

    // TimerClass：计时器带时长起跑 + 剩余读取（帧计时入口）。
    TimerClass timer;
    timer.StartIfEmpty(10);
    const int32 left = timer.GetTimeLeft2();

    // SwizzleManagerClass：存档指针回填 + 请求量统计（存档还原入口）。
    SwizzleManagerClass swizzle;
    int32 dummy = 0;
    void* out = nullptr;
    const HRESULT hr = swizzle.FetchSwizzleID(&dummy, &out);
    swizzle.Swizzle(1, reinterpret_cast<void**>(&out));
    const int32 saveSize = swizzle.GetSaveSize();

    std::fprintf(stderr,
        "[M212] tools turn=%d rate=%d asin=%g len=%g cnt=%d->%d str=%d num=%d left=%d swiz=%d size=%d\n",
        turning ? 1 : 0, (int)face.TurnRate, (double)asinHalf, len,
        cntBefore, cntAfter, strLen, numLen, left,
        (int)(hr == 0 && out != nullptr), saveSize);
}

OPENYR_SMOKE_REGISTER(M212_ToolsSmoke)
