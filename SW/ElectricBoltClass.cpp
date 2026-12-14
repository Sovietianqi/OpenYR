#include "SW/ElectricBoltClass.h"

CoordStruct ElectricBoltClass::DefaultRoomCoords = CoordStruct(0, 0, 0);

// ============================================================================
// EBolt_CTOR (asm:432499)
//   push esi / edi；xor ecx,ecx / edx,edx / esi,esi
//   [+00]=0 [+04]=0 [+08]=0 [+0C..+17]=0 [+18]=0 [+1C]=0 [+20]=0
//   [+24]=0 [+28]=10000h [+2C]=cl(0)
// ============================================================================
ElectricBoltClass::ElectricBoltClass()
    : Source(0)
    , field_4(0)
    , field_8(0)
    , field_C(0)
    , field_10(0)
    , field_14(0)
    , field_18(0)
    , field_1C(0)
    , field_20(0)
    , field_24(0)
    , field_28(0x10000)
    , field_2C(0)
    , pad{0, 0, 0}
{
}

// ============================================================================
// EBolt_Init_DefaultRoomCoords (asm:432385)
//   xor eax,eax / mov EBolt_Default_X,eax / Y / Z / retn
//   静态初始化入口；与 ParticleClass/EMPulseClass 的同族初始化等价。
// ============================================================================
void ElectricBoltClass::Init_DefaultRoomCoords()
{
    DefaultRoomCoords.X = 0;   // asm: mov EBolt_Default_X, eax
    DefaultRoomCoords.Y = 0;   // asm: mov EBolt_Default_Y, eax
    DefaultRoomCoords.Z = 0;   // asm: mov EBolt_Default_Z, eax
}
