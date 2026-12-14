#pragma once

#include "Core/Definitions.h"
#include "Math/CoordStruct.h"

// ============================================================================
// ElectricBoltClass - 电解射线（电弧）的表现描述块
//
//   asm: EBolt_CTOR                  (0x4C1E30 / asm:432499)
//        EBolt_Init_DefaultRoomCoords (asm:432385)
//
//   TechnoClass_FireEBolt（asm:1567520）以 `push 30h / call new /
//   call EBolt_CTOR` 建一个 0x30 字节的电弧块，随后把 [+2Ch] 写成武器的
//   IsAlternateColor，再连同起止坐标交给 EBolt_Fire 绘制。本工程 FireEBolt
//   以直接结算伤害承载命中语义；这里把电弧块按 asm 的字节布局如实建模，
//   供表现/回放链消费，不改变任何既有公共成员布局或签名。
// ============================================================================
class ElectricBoltClass
{
public:
    // asm: EBolt_CTOR —— 整块清零，[+28h] 铺成 0x10000，[+2Ch] 初始为 0。
    ElectricBoltClass();

    // asm: EBolt_Init_DefaultRoomCoords —— xor eax,eax /
    //      mov EBolt_Default_X,eax / Y / Z；把三个默认世界坐标清零。
    static void Init_DefaultRoomCoords();

    // asm: EBolt_Default_X/Y/Z
    static CoordStruct DefaultRoomCoords;

    // 0x00 asm 为指针槽；64 位宿主按原版 32 位槽位建模，保持 0x30 布局。
    uint32 Source;
    int32  field_4;     // 0x04
    int32  field_8;     // 0x08
    int32  field_C;     // 0x0C
    int32  field_10;    // 0x10
    int32  field_14;    // 0x14
    int32  field_18;    // 0x18
    int32  field_1C;    // 0x1C
    int32  field_20;    // 0x20
    int32  field_24;    // 0x24
    int32  field_28;    // 0x28  默认 0x10000
    uint8  field_2C;    // 0x2C  IsAlternateColor
    uint8  pad[3];      // 0x2D..0x2F
};

static_assert(sizeof(ElectricBoltClass) == 0x30,
              "ElectricBoltClass 必须与 asm 的 0x30 字节分配一致");
