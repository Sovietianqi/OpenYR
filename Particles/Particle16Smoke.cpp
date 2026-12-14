// wp16/particle: 粒子生命周期语义深化的受控验证场景。
//   门 OPENYR_PARTICLE16_SMOKE + 一次性 s_done；默认路径零输出、零副作用。
//   验证三点：
//     1) 剩余帧数从粒子类型初始化（非零），并随每帧真实递减；
//     2) 到期粒子从 AttachedParticles 与 ParticleClass::Array 真实摘除并
//        销毁（无幽灵、无泄漏）；
//     3) 粒子耗尽后系统的"无粒子自动摘除"判据（field_F8 && Count==0）生效。
//   全部走真实链路：ParticleSystemClass::Update_Smoke ->
//   AdvanceAttachedParticles -> ParticleClass::Update_All/Update_2，
//   以及 ParticleClass 析构 -> ObjectClass 摘除链。
#include "ParticleClass.h"
#include "ParticleSystemClass.h"
#include "../Core/SmokeRegistry.h"

#include <cstdio>
#include <cstdlib>

static bool P16_Enabled()
{
    return std::getenv("OPENYR_PARTICLE16_SMOKE") != nullptr;
}

static void Particle16_Smoke()
{
    if (!P16_Enabled()) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    // 真实类型 + 真实系统装配（本场景不依赖 s_partSmoke 门）。
    ParticleTypeClass* pType = new ParticleTypeClass("P16TEST");
    pType->BehavesLike = 0;              // Smoke
    pType->MaxLifetime = 4;
    pType->MaxEC = 3;                    // 剩余帧数：3 帧后收束
    pType->MaxDC = 2;
    pType->MaxParticles = 4;
    pType->EmissionRate = 0;             // 只验证单粒子推进，不自动发射
    pType->EmissionDelay = 1;

    ParticleSystemTypeClass* sysType = new ParticleSystemTypeClass();
    sysType->SetName("P16Sys");
    sysType->ParticleType = pType;
    sysType->ParticleTypeIndex = -1;
    sysType->BehavesLike = 0;            // Smoke
    sysType->ParticleCap = 4;

    ParticleSystemClass* sys = new ParticleSystemClass();
    sys->Type = sysType;
    sys->Initialize(pType, CoordStruct(4000, 4000, 0));
    sys->SetDuration(64);

    const int32 arrBase = (ParticleClass::Array != nullptr)
        ? ParticleClass::Array->Count : 0;

    CoordStruct from(4000, 4000, 0);
    ParticleClass* p = sys->AddParticle(pType, from);
    std::printf("[P16] spawn remEC=%u remDC=%u attached=%d arrDelta=%d\n",
                p ? (unsigned)p->RemainingEC : 0u,
                p ? (unsigned)p->RemainingDC : 0u,
                sys->AttachedParticles.Count,
                (ParticleClass::Array != nullptr ? ParticleClass::Array->Count : 0) - arrBase);

    // 逐帧走系统 Update_Smoke -> AdvanceAttachedParticles（真实推进链）。
    // MaxEC=3：两次推进后 RemainingEC 归零，第三次推进开头即回收粒子。
    // 只跑 4 帧——此时发射计时器尚未到 5，不会补发新粒子。
    for (int32 f = 0; f < 4; ++f) {
        sys->Update_Smoke();
        std::printf("[P16] frame=%d attached=%d arrDelta=%d active=%d\n",
                    f, sys->AttachedParticles.Count,
                    (ParticleClass::Array != nullptr ? ParticleClass::Array->Count : 0) - arrBase,
                    sys->GetActiveParticleCount());
    }

    // 关掉行为分派（BehavesLike=-1）以停止后续发射，再置 ctxAdd 失效标记，
    // 验证系统"无粒子自动摘除"判据 (field_F8 && Count==0) 真实生效。
    sysType->BehavesLike = -1;
    sys->field_F8 = true;
    sys->Update();
    std::printf("[P16] reap active=%d count=%d alive=%d\n",
                (int)sys->IsActiveSystem(), sys->AttachedParticles.Count,
                (int)sys->IsAlive());

    // 回收场景对象：系统析构 -> Destroy -> DeleteParticles（此时表已空）。
    delete sys;
    if (ParticleSystemTypeClass::Array != nullptr) {
        for (int32 i = ParticleSystemTypeClass::Array->Count - 1; i >= 0; --i) {
            if ((*ParticleSystemTypeClass::Array)[i] == sysType) {
                ParticleSystemTypeClass::Array->Remove(i);
                break;
            }
        }
    }
    delete sysType;
    if (ParticleTypeClass::Array != nullptr) {
        for (int32 i = ParticleTypeClass::Array->Count - 1; i >= 0; --i) {
            if ((*ParticleTypeClass::Array)[i] == pType) {
                ParticleTypeClass::Array->Remove(i);
                break;
            }
        }
    }
    delete pType;
}
OPENYR_SMOKE_REGISTER(Particle16_Smoke)
