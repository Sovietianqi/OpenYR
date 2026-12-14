// wp25/building 受控门控 smoke：锁定 building 族甄别结论对应的真实行为。
// 默认路径零副作用、零输出；仅在 OPENYR_WP25_BUILDING_SMOKE 置位时运行。
//
// 本轮对 /tmp/yrnet/building.txt 六个候选的甄别结论（均以 asm 为准）：
//   BuildingClass_AC   (asm:223869) 纯十六进制槽位名，函数体只是把
//                     BuildingClass+坐标结构体各轴 -0x80 拷贝出去，无语义名、
//                     无调用者 -> 跳过，不造假实现。
//   BuildingClass_DC   (asm:202142) 同为十六进制槽位名，是出售/损毁时整条
//                     产线 Abandon 的流程；本树已由 BuildingClass::Abandon /
//                     OnDestroyed + FactoryClass::Abandon 覆盖 -> 跳过。
//   BuildingLightClass_CTOR/SDDTOR (asm:156181/158845) 生命周期已覆盖：
//     本树 inline ctor 复刻字段清零，ObjectClass 基类负责增删表，LogicClass
//     每帧 Sweep_Object_Array(BuildingLightClass::Array) 统一析构。本 smoke
//     构造/析构真实实例并断言 ctor 字段初值与 SetBehaviour 入口语义。
//   FactoryClass_GetSpecialItem (asm:449679: mov eax,[ecx+68h]) /
//   FactoryClass_IsOnHold (asm:448919: mov al,[ecx+OnHold]) 本树已有逐字等价
//     实现（Houses/FactoryClass.h），并接入真实生产链（侧边栏/LogicClass），
//     wp23/factory 已加门控 smoke -> 本处仅再锁一次取值，不重复补方法。
#include <Core/SmokeRegistry.h>

#include <Abstract/BuildingClass.h>
#include <Abstract/BuildingLightClass.h>
#include <Houses/FactoryClass.h>

#include <cstdio>
#include <cstdlib>

static void WP25_BUILDING_Smoke()
{
    if (std::getenv("OPENYR_WP25_BUILDING_SMOKE") == nullptr)
        return;
    static bool s_done = false;
    if (s_done)
        return;
    s_done = true;

    // --- BuildingLightClass CTOR / SDDTOR 生命周期 -------------------------
    // 与 wp23/aircraft 的受控场景同构：真实 new/delete 走 ctor / 虚析构链。
    BuildingClass* owner = new BuildingClass(nullptr);
    BuildingLightClass* light = new BuildingLightClass();

    int ctorOk = 0;
    int latchOk = 0;
    if (owner != nullptr && light != nullptr)
    {
        // asm +0xE4 = owner（本树 ctor 无参，显式接线宿主）。
        light->OwnerBuilding = owner;
        ctorOk = (light->field_B0 == 0 && light->field_B4 == 0 &&
                  light->field_D0 == 0 && light->field_D4 == 0 &&
                  light->BehaviourMode == BuildingLightClass::Behaviour_None &&
                  light->TrackingObject == nullptr &&
                  light->OwnerBuilding == owner &&
                  light->WhatAmI() == AbstractType::BuildingLight) ? 1 : 0;

        // asm SetBehaviour 入口：清 B0/B4、latch 模式，非 Track 直接返回。
        light->SetBehaviour(BuildingLightClass::Behaviour_Idle);
        latchOk = (light->field_B0 == 0 && light->field_B4 == 0 &&
                   light->BehaviourMode == BuildingLightClass::Behaviour_Idle) ? 1 : 0;

        delete light;   // -> ~BuildingLightClass -> ObjectClass 基类析构
        light = nullptr;
    }
    delete owner;
    owner = nullptr;

    // --- FactoryClass 两个访问器：逐字锁定 asm 取值 --------------------------
    FactoryClass factory(nullptr, nullptr);
    const int hold0    = factory.IsOnHold() ? 1 : 0;     // ctor: [+0x70]=0
    factory.Suspend(true);
    const int hold1    = factory.IsOnHold() ? 1 : 0;     // Suspend: [+0x70]=1
    const int special0 = factory.GetSpecialItem();       // ctor: [+0x68]=-1

    std::fprintf(stderr,
        "[WP25-BUILDING] light_ctor=%d latch=%d hold=%d->%d special=%d\n",
        ctorOk, latchOk, hold0, hold1, special0);
    std::fflush(stderr);
}
OPENYR_SMOKE_REGISTER(WP25_BUILDING_Smoke)
