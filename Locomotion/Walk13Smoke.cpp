// ============================================================================
// Walk13 受控 smoke 场景（第十三轮 WalkLocomotion 孤儿函数接线验证）
//
// 单独成 TU：CMake GLOB 会把它编进 gamerecon，而 tools 下的最小 TU 集合不含
// 本文件，避免静态注册器引用未链接的 OpenYRSmoke::Register。
//
// 真实消费链：CreateInstance(CLSIDs::Walk) -> Link_To_Object(FootClass)
//   -> WalkLocomotionClass* 逐项调用 BeginCrawl / EndCrawl 与 IPiggyback_* 面板
//   -> [WALK13] 探针。全部收进 OPENYR_WALK13_SMOKE 门控，默认零副作用、零输出。
//
// 说明：IPiggyback_QueryInterface 的 REFIID 是 const GUID&，不能传 nullptr，
//   这里用项目已有的 CLSID GUID 常量安全构造；基类 QueryInterface 内联返回
//   E_FAIL，正是该面板在真实运行时（无 RTTI）的行为，函数体不改动。
// ============================================================================
#include "WalkLocomotionClass.h"
#include "../Abstract/FootClass.h"
#include <Core/SmokeRegistry.h>

#include <cstdio>
#include <cstdlib>

static void Walk13_Smoke()
{
    if (std::getenv("OPENYR_WALK13_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    // 真实装配入口：与游戏里 FootClass 装配移动器的路径一致。
    FootClass* pFoot = new FootClass();
    LocomotionClass* pBase = LocomotionClass::CreateInstance(
        LocomotionClass::CLSIDs::Walk);
    WalkLocomotionClass* pWalk = static_cast<WalkLocomotionClass*>(pBase);
    if (pFoot == nullptr || pWalk == nullptr) {
        std::fprintf(stderr, "[WALK13] skip alloc foot=%p walk=%p\n",
                     static_cast<void*>(pFoot), static_cast<void*>(pWalk));
        delete pBase;
        delete pFoot;
        return;
    }
    pWalk->Link_To_Object(pFoot);

    int invoked = 0;

    // ---- 1/2 爬行者开关：同时经 Owner->SetSequence 走真实载体序列切换 ----
    pWalk->BeginCrawl();                                                       ++invoked;
    const bool crawlOn = pWalk->IsCrawling && pWalk->StepSize == 4;
    pWalk->EndCrawl();                                                         ++invoked;
    const bool crawlOff = !pWalk->IsCrawling && pWalk->StepSize == 8;

    // ---- 3 COM 三件套：QI 用有效 REFIID 走基类 E_FAIL 分支 ----
    const GUID& iid = LocomotionClass::CLSIDs::Get(LocomotionClass::CLSIDs::Walk);
    void* pv = nullptr;
    const HRESULT hrQI = pWalk->IPiggyback_QueryInterface(iid, &pv);           ++invoked;

    // ---- 4/5 AddRef / Release：引用计数一增一减 ----
    const ULONG rcAdd = pWalk->IPiggyback_AddRef();                            ++invoked;
    const ULONG rcRel = pWalk->IPiggyback_Release();                           ++invoked;

    // ---- 6 初始未搭车 ----
    const bool piggy0 = pWalk->IPiggyback_IsPiggybacking();                    ++invoked;

    // ---- 7 无搭车时 IsOKToEnd 为 false ----
    const bool ok0 = pWalk->IPiggyback_IsOKToEnd();                           ++invoked;

    // ---- 8 EndPiggyback 空出参 -> E_POINTER ----
    const HRESULT hrEndNull = pWalk->IPiggyback_EndPiggyback(nullptr);         ++invoked;

    // ---- 9 BeginPiggyback 空搭车对象 -> E_POINTER ----
    const HRESULT hrBeginNull = pWalk->IPiggyback_BeginPiggyback(nullptr);     ++invoked;

    // ---- 10 PiggybackCLSID 无搭车 -> E_POINTER ----
    GUID outGuid = {};
    const HRESULT hrCls0 = pWalk->IPiggyback_PiggybackCLSID(&outGuid);         ++invoked;

    // ---- 11 造一个真实搭车对象并登记 ----
    LocomotionClass* pPig = LocomotionClass::CreateInstance(
        LocomotionClass::CLSIDs::Drive);
    const HRESULT hrBegin = pWalk->IPiggyback_BeginPiggyback(pPig);            ++invoked;
    const bool piggy1 = pWalk->IPiggyback_IsPiggybacking();                    ++invoked;

    // ---- 12 已停下 + 仍挂搭车 -> IsOKToEnd 为 true ----
    const bool ok1 = pWalk->IPiggyback_IsOKToEnd();                            ++invoked;

    // ---- 13 PiggybackCLSID 有搭车 -> 转交 GetClassID 返回 S_OK ----
    const HRESULT hrCls1 = pWalk->IPiggyback_PiggybackCLSID(&outGuid);         ++invoked;

    // ---- 14/15 EndPiggyback 成功交出并清槽 ----
    ILocomotion* pOut = nullptr;
    const HRESULT hrEnd = pWalk->IPiggyback_EndPiggyback(&pOut);               ++invoked;
    const bool piggy2 = pWalk->IPiggyback_IsPiggybacking();                    ++invoked;

    std::fprintf(stderr,
                 "[WALK13] invoked=%d/16 crawl=%d/%d qi=%d add=%lu rel=%lu "
                 "piggy0=%d ok0=%d endNull=%d beginNull=%d cls0=%d "
                 "begin=%d piggy1=%d ok1=%d cls1=%d end=%d piggy2=%d out=%p\n",
                 invoked, crawlOn ? 1 : 0, crawlOff ? 1 : 0,
                 static_cast<int>(hrQI), static_cast<unsigned long>(rcAdd),
                 static_cast<unsigned long>(rcRel), piggy0 ? 1 : 0, ok0 ? 1 : 0,
                 static_cast<int>(hrEndNull), static_cast<int>(hrBeginNull),
                 static_cast<int>(hrCls0), static_cast<int>(hrBegin),
                 piggy1 ? 1 : 0, ok1 ? 1 : 0, static_cast<int>(hrCls1),
                 static_cast<int>(hrEnd), piggy2 ? 1 : 0,
                 static_cast<void*>(pOut));

    // 清理：先解开载体侧指针，避免析构链回踩已交接的对象。
    pFoot->Locomotion = nullptr;
    pFoot->Locomotor = nullptr;
    delete pPig;
    delete pBase;
    delete pFoot;
}
OPENYR_SMOKE_REGISTER(Walk13_Smoke)
