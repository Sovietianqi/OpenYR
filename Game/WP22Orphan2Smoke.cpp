// wp22/orphan2 受控 smoke：接回的孤立函数只在本开关打开时驱动一次，
// 默认路径零副作用、零输出。
#include <Core/SmokeRegistry.h>

#include "../Audio/AudioMixer.h"
#include "../Audio/SampleQuery.h"
#include "../Audio/VoxClass.h"
#include "../COM/IUnknown.h"
#include "../COM/TClassFactory.h"
#include "../UI/DropshipLoadoutClass.h"
#include "../UI/KeyboardClass.h"
#include "../Rendering/Surface.h"

#include <cstdio>
#include <cstdlib>

// COM 面板用的 IID（与 TClassFactory.cpp 中的定义同值）。
namespace {
const GUID kIID_IClassFactorySmoke = { 0x00000001u, 0x0000, 0x0000,
    { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
const GUID kIID_IStreamSmoke = { 0x0000000Cu, 0x0000, 0x0000,
    { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
const GUID kIID_IPersistStreamSmoke = { 0x0000010Cu, 0x0000, 0x0000,
    { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
} // namespace

static void WP22_ORPHAN2_Smoke()
{
    if (std::getenv("OPENYR_WP22_ORPHAN2_SMOKE") == nullptr)
        return;
    static bool done = false;
    if (done)
        return;
    done = true;

    // ---- 1) 音频探针访问器 ---------------------------------------------
    // 这些 *CallCount 是给诊断探针准备的读取面：生产链只递增内部计数，
    // 唯一合法的调用方就是探针本身。GetSampleName 是按索引取 VOC 名的
    // asm 访问器，同样只由探针消费。
    const int32 mixerCalls = AudioMixer::GetOutputFormatCallCount();
    const int32 findCalls  = SampleQuery::GetFindIndexCallCount();
    const int32 infoCalls  = SampleQuery::GetInfoCallCount();
    const int32 readCalls  = SampleQuery::GetReadCallCount();
    const int32 sizeCalls  = SampleQuery::GetSizeCallCount();
    const char* sample0 = SampleQuery::GetSampleName(0);
    const char* sampleBad = SampleQuery::GetSampleName(-1);
    const int32 lastEVA = VoxClass::GetLastPlayEVAIndexCallCount();
    const int32 resetEVA = VoxClass::GetResetPlayEVARequestsCallCount();
    std::fprintf(stderr,
        "[WP22-ORPHAN2] audio mixer=%d find=%d info=%d read=%d size=%d "
        "sample0=%s bad=%s evaIdx=%d evaReset=%d\n",
        (int)mixerCalls, (int)findCalls, (int)infoCalls, (int)readCalls,
        (int)sizeCalls, sample0 ? sample0 : "(null)",
        sampleBad ? sampleBad : "(null)", (int)lastEVA, (int)resetEVA);

    // ---- 2) COM 工厂注册 / QueryInterface / CreateInstance -------------
    // 单机复刻不经过 Windows COM 激活，工厂由注册表视图承载；这里驱动
    // 完整的一次 CoCreateInstance 形态：取工厂 -> QI -> CreateInstance ->
    // LockServer -> Release，覆盖两组槽位方法。
    OpenYR_COM::ClassFactoryView* pSWFactory =
        OpenYR_COM::GetClassFactory(OpenYR_COM::SuperWeaponTypeFactory);
    OpenYR_COM::ClassFactoryView* pStreamFactory =
        OpenYR_COM::GetClassFactory(OpenYR_COM::CStreamFactory);

    LPVOID pUnknown = nullptr;
    HRESULT hrSWFactory = (pSWFactory != nullptr)
        ? pSWFactory->QueryInterface(kIID_IClassFactorySmoke, &pUnknown)
        : E_POINTER;

    LPVOID pSWObject = nullptr;
    HRESULT hrSWCreate = (pSWFactory != nullptr)
        ? pSWFactory->CreateInstance(nullptr, kIID_IPersistStreamSmoke, &pSWObject)
        : E_POINTER;
    HRESULT hrSWLock = (pSWFactory != nullptr)
        ? pSWFactory->LockServer(1) : E_POINTER;

    LPVOID pStreamObject = nullptr;
    HRESULT hrStreamCreate = (pStreamFactory != nullptr)
        ? pStreamFactory->CreateInstance(nullptr, kIID_IStreamSmoke, &pStreamObject)
        : E_POINTER;
    HRESULT hrStreamLock = (pStreamFactory != nullptr)
        ? pStreamFactory->LockServer(1) : E_POINTER;

    // 引用计数成对：AddRef 后再 Release，避免把注册工厂减到 0。
    ULONG refsBefore = (pSWFactory != nullptr) ? pSWFactory->AddRef() : 0;
    ULONG refsAfter  = (pSWFactory != nullptr) ? pSWFactory->Release() : 0;

    if (pSWObject != nullptr) {
        IPersistStream* pStream = static_cast<IPersistStream*>(pSWObject);
        pStream->Release();
    }
    if (pStreamObject != nullptr) {
        IStream* pStream = static_cast<IStream*>(pStreamObject);
        pStream->Release();
    }

    std::fprintf(stderr,
        "[WP22-ORPHAN2] com swFactory=%d swQI=0x%X swCreate=0x%X swLock=0x%X "
        "streamCreate=0x%X streamLock=0x%X refs=%u->%u\n",
        pSWFactory != nullptr ? 1 : 0,
        (unsigned)hrSWFactory, (unsigned)hrSWCreate, (unsigned)hrSWLock,
        (unsigned)hrStreamCreate, (unsigned)hrStreamLock,
        (unsigned)refsBefore, (unsigned)refsAfter);

    // ---- 3) 运兵船装载条目的写入入口 -----------------------------------
    // 本树没有独立的装载画面，也没有它依赖的字体/配色后端；Write_Unit
    // 的四行 DrawText 无法在无该后端的探针阶段安全执行。这里在真实
    // DSurface 上触发入口的居中计算与空单位守卫，说明仅 smoke 触达的原因。
    DSurface shape(64, 48, true, false);
    DSurface dc(160, 120, true, false);
    DropshipLoadoutClass::HiddenSurface = &dc;
    DropshipLoadoutClass loadout;
    loadout.Write_Unit(&shape, &dc, nullptr, true);
    loadout.Write_Unit(&shape, &dc, nullptr, false);
    DropshipLoadoutClass::HiddenSurface = nullptr;

    const int32 commands = (KeyboardClass::Commands != nullptr)
                         ? KeyboardClass::Commands->Count : 0;
    std::fprintf(stderr, "[WP22-ORPHAN2] loadout ok, hotkey commands=%d\n",
                 (int)commands);
}
OPENYR_SMOKE_REGISTER(WP22_ORPHAN2_Smoke)
