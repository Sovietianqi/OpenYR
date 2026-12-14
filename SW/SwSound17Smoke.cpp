// ============================================================================
// WP17 超级武器就绪音效/播报接回的受控 smoke 场景。
//
// 造真实 SuperWeaponTypeClass / HouseClass / SuperClass，配齐就绪播报三类
// 字段（ReadySound / EVA_Ready / Message_Ready），直接走公开就绪入口
// OnReady() 触发，验证三类播放请求确实到达项目真实接口：
//   1) VocClass::PlayGlobal         —— 全局就绪音（内部走 PlayIndexAtPos）
//   2) VoxClass::PlayEVAMessage    —— EVA 就绪语音（内部走 PlayFromIndex）
//   3) MessageListClass::AddMessage —— 就绪提示文字（内部走 PrintMessage 回调）
// 三条请求各有独立可观测计数；SuperClass.cpp 的 [SWSND17] 探针同步打印
// 实际参数；本文件不改任何调度点。
//
// 门控：OPENYR_SWSound17_SMOKE + 一次性 s_done。默认路径零输出、零副作用。
// ============================================================================
#include "SuperClass.h"
#include "SuperWeaponTypeClass.h"
#include "../Houses/HouseClass.h"
#include "../Audio/VocClass.h"
#include "../Audio/VoxClass.h"
#include "../Helpers/AsmUIHelpers.h"

#include <Core/SmokeRegistry.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

static void SwSound17_Smoke()
{
    if (std::getenv("OPENYR_SWSound17_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    std::fprintf(stderr, "[SWSND17-SMOKE] begin\n");

    // 真实类型实例：就绪音 / EVA / 文字三类判据都由这些字段派生。
    SuperWeaponTypeClass type("SWSND17");
    type.RechargeTime = 0;              // 构造后即已充能，OnReady 后 IsReady() 为真
    type.ReadySound = 17;
    type.ReadySoundPriority = 1;
    type.EVA_Ready = 0;
    const char readyText[] = "SWSND17 READY";
    std::memcpy(type.Message_Ready, readyText, sizeof(readyText));

    HouseClass house(nullptr);          // OnReady 只检查 Owner 非空
    SuperClass sw(&type, &house);

    const bool configured = type.HasSound() && type.HasEVA() && type.HasMessage();
    const int32 instBefore = VocClass::GetInstanceCount();
    const int32 vocReqBefore = VocClass::GetPlayGlobalRequestCount();
    const int32 voxReqBefore = VoxClass::GetPlayEVARequestCount();
    const int32 msgReqBefore = MessageListClass::GetAddMessageRequestCount();

    sw.OnReady();                       // 真实就绪入口

    const int32 instAfter = VocClass::GetInstanceCount();
    const int32 vocReqAfter = VocClass::GetPlayGlobalRequestCount();
    const int32 voxReqAfter = VoxClass::GetPlayEVARequestCount();
    const int32 msgReqAfter = MessageListClass::GetAddMessageRequestCount();
    const bool ready = sw.IsReady();
    const bool soundRequested = (instAfter > instBefore);
    const bool allRequested = (vocReqAfter > vocReqBefore) &&
                              (voxReqAfter > voxReqBefore) &&
                              (msgReqAfter > msgReqBefore);

    std::fprintf(stderr,
                 "[SWSND17-SMOKE] configured=%d ready=%d sound=%d eva=%d "
                 "message=%d sound-inst=%d->%d sound-requested=%d "
                 "requests voc=%d->%d vox=%d->%d msg=%d->%d all-requested=%d "
                 "verify=%d\n",
                 configured ? 1 : 0, ready ? 1 : 0,
                 type.HasSound() ? 1 : 0, type.HasEVA() ? 1 : 0,
                 type.HasMessage() ? 1 : 0, instBefore, instAfter,
                 soundRequested ? 1 : 0,
                 vocReqBefore, vocReqAfter, voxReqBefore, voxReqAfter,
                 msgReqBefore, msgReqAfter, allRequested ? 1 : 0,
                 (configured && ready && soundRequested && allRequested) ? 1 : 0);

    // OnReady 内的 [SWSND17] ready-sound / eva-ready / ready-message 三条
    // 探针已同步输出；三类播放请求的可观测证据即这三条探针。
    // 取证接口的完整消费：音量探针读取本次全局音的实际音量；重置探针在
    // 场景末尾把请求计数清零，避免后续同进程内其它 smoke 误读到陈旧计数。
    const float lastVolume = VocClass::GetLastPlayGlobalVolume();
    std::fprintf(stderr, "[SWSND17-SMOKE] last-volume=%.2f\n", lastVolume);
    VocClass::ResetPlayGlobalRequests();

    std::fprintf(stderr, "[SWSND17-SMOKE] done\n");
}
OPENYR_SMOKE_REGISTER(SwSound17_Smoke)
