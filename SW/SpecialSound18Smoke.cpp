// ============================================================================
// WP18 超武倒计时结束音效接回的受控 smoke 场景。
//
// 造真实 SuperWeaponTypeClass / HouseClass / SuperClass，把 SpecialSound 配成
// 有效索引、SpecialSoundDuration 配成 1，直接走公开 AI() 让倒计时归零，验证
// asm 要求的 Sound_Effect(index, &coord, 0) 确实请求到项目真实接口：
//   1) 请求计数恰好 +1 —— 归零分支只响一次（进入即置 -1）；
//   2) 请求索引 == Type->SpecialSound；
//   3) 请求坐标 == SpecialSoundCoords；
//   4) 触发后计时器为 -1，再驱动一帧不会重复请求。
// SuperClass.cpp 的 [SPSND18] 探针同步打印实际参数；本文件不改任何调度点。
//
// SuperClass 构造默认 IsDonated_=false，AI() 处理完倒计时即在 Donated() 处
// 早退，不进入充能/就绪分支，因此这里只有倒计时结束音效这一条音频请求。
//
// 门控：OPENYR_SPECIALSOUND18_SMOKE + 一次性 s_done。默认路径零输出、零副作用。
// ============================================================================
#include "SuperClass.h"
#include "SuperWeaponTypeClass.h"
#include "../Houses/HouseClass.h"
#include "../Audio/AudioOutput.h"
#include "../Audio/VocClass.h"

#include <Core/SmokeRegistry.h>

#include <cstdio>
#include <cstdlib>

static void SpecialSound18_Smoke()
{
    if (std::getenv("OPENYR_SPECIALSOUND18_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    std::fprintf(stderr, "[SPSND18-SMOKE] begin\n");

    // 真实类型实例：倒计时结束音效的索引由 SpecialSound 字段派生。
    SuperWeaponTypeClass type("SPSND18");
    type.SpecialSound = 18;

    HouseClass house(nullptr);
    SuperClass sw(&type, &house);
    sw.SpecialSoundDuration = 1;
    const CoordStruct coords(123, 456, 789);
    sw.SpecialSoundCoords = coords;

    VocClass::ResetSoundEffectRequests();
    const int32 reqBefore = VocClass::GetSoundEffectRequestCount();

    sw.AI(false);                       // 1 -> 0 -> 请求播放 -> 计时器置 -1

    const int32 reqAfter = VocClass::GetSoundEffectRequestCount();
    const bool firedOnce = (reqAfter == reqBefore + 1);
    const bool indexOk =
        (VocClass::GetLastSoundEffectIndex() == type.SpecialSound);
    const bool posOk = VocClass::GetLastSoundEffectHasPos() &&
                       (VocClass::GetLastSoundEffectPos() == coords);
    const bool timerReset = (sw.SpecialSoundDuration == -1);

    sw.AI(false);                       // 已置 -1，不应再请求
    const int32 reqAfter2 = VocClass::GetSoundEffectRequestCount();
    const bool noRepeat = (reqAfter2 == reqAfter);

    const bool verify = firedOnce && indexOk && posOk && timerReset && noRepeat;

    std::fprintf(stderr,
                 "[SPSND18-SMOKE] requests %d->%d->%d firedOnce=%d "
                 "index=%d(want=%d) pos=(%d,%d,%d) posOk=%d timer=%d "
                 "noRepeat=%d verify=%d\n",
                 reqBefore, reqAfter, reqAfter2, firedOnce ? 1 : 0,
                 VocClass::GetLastSoundEffectIndex(), type.SpecialSound,
                 VocClass::GetLastSoundEffectPos().X,
                 VocClass::GetLastSoundEffectPos().Y,
                 VocClass::GetLastSoundEffectPos().Z,
                 posOk ? 1 : 0, sw.SpecialSoundDuration,
                 noRepeat ? 1 : 0, verify ? 1 : 0);

    std::fprintf(stderr, "[SPSND18-SMOKE] %s\n", verify ? "PASS" : "FAIL");
    std::fprintf(stderr, "[SPSND18-SMOKE] done\n");
}
OPENYR_SMOKE_REGISTER(SpecialSound18_Smoke)
