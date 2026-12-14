#pragma once

#include "Core/Definitions.h"

template<typename T> class DynamicVectorClass;

// ============================================================================
// IonBlastClass - 离子炮爆点对象
//
//   asm: IonBlastClass_CTOR (0x53CB80 / asm:691540)
//
//   case 93（离子炮触发，asm:1503165）与心灵控制器开火（asm:688279）都以
//   `new(0x14) / call IonBlastClass_CTOR` 建一个 0x14 字节的爆点：三个世界
//   坐标入 [+0]/[+4]/[+8]，[+0Ch]/[+10h] 清零，再登记进 vec_IonBlasts。
//   本工程以 SW::SpawnIonBlast（爆点动画）+ Ion_Cannon_Strike（范围伤害）
//   承载爆点语义；这里把 ctor 按 asm 布局如实建模并接入同一全局表。
// ============================================================================
class IonBlastClass
{
public:
    // asm: IonBlastClass_CTOR(X, Y, Z)
    IonBlastClass(int32 x, int32 y, int32 z);

    int32 X;         // 0x00  asm: [eax]    = arg_0
    int32 Y;         // 0x04  asm: [eax+4]  = arg_4
    int32 Z;         // 0x08  asm: [eax+8]  = arg_8
    int32 field_C;   // 0x0C  asm: [esi+0Ch] = 0
    int32 field_10;  // 0x10  asm: [esi+10h] = 0

    // asm: vec_IonBlasts
    static DynamicVectorClass<IonBlastClass*>* Array;
};

static_assert(sizeof(IonBlastClass) == 0x14,
              "IonBlastClass 必须与 asm 的 0x14 字节分配一致");
