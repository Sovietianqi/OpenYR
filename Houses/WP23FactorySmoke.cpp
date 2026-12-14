// wp23/factory 受控 smoke：用真实 FactoryClass 场景验证 IsOnHold /
// GetSpecialItem 的取值与副作用。默认路径零副作用、零输出。
//
// asm 依据：
//   FactoryClass_IsOnHold  (0x4C9BA0)  -> mov al,[ecx+OnHold]
//   FactoryClass_GetSpecialItem (0x4CA150) -> mov eax,[ecx+68h]
//   FactoryClass_CTOR       (0x4C98xx)  -> mov dword [esi+68h],0FFFFFFFFh
// 本树已有等价实现，本 smoke 只做行为锁定，不重复补方法。
#include <Core/SmokeRegistry.h>

#include "../Houses/FactoryClass.h"

#include <cstdio>
#include <cstdlib>

static void WP23_FACTORY_Smoke()
{
    if (std::getenv("OPENYR_WP23_FACTORY_SMOKE") == nullptr)
        return;
    static bool done = false;
    if (done)
        return;
    done = true;

    // 真实工厂实例（空建筑/空房主在生产链里是合法状态）。
    FactoryClass factory(nullptr, nullptr);

    // 1) IsOnHold：ctor=0 -> Suspend=1 -> 重复 Suspend 不再生效。
    const int hold0 = factory.IsOnHold() ? 1 : 0;
    const int suspended = factory.Suspend(true) ? 1 : 0;
    const int hold1 = factory.IsOnHold() ? 1 : 0;
    const int suspendedAgain = factory.Suspend(false) ? 1 : 0;

    // 2) GetSpecialItem：ctor 把 +0x68 置 -1；Abandon 无在制品时不改它。
    const int special0 = factory.GetSpecialItem();
    const bool abandoned = factory.Abandon();
    const int special1 = factory.GetSpecialItem();

    // 3) 同族队列位置方法：空队列语义。
    const int queueCount = factory.GetQueueCount();
    const int countThis = factory.CountThisInQueue(nullptr);
    const int isXQueued = factory.IsXQueued(nullptr) ? 1 : 0;

    std::fprintf(stderr,
        "[WP23-FACTORY] hold %d->%d suspend=%d again=%d "
        "special=%d/%d abandon=%d queue=%d count=%d queued=%d\n",
        hold0, hold1, suspended, suspendedAgain, special0, special1,
        abandoned ? 1 : 0, queueCount, countThis, isXQueued);
}
OPENYR_SMOKE_REGISTER(WP23_FACTORY_Smoke)
