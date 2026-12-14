#include "SW/IonBlastClass.h"

#include "Core/Memory.h"

DynamicVectorClass<IonBlastClass*>* IonBlastClass::Array = nullptr;

// ============================================================================
// IonBlastClass_CTOR (asm:691540)
//   [+0]=arg_0 / [+4]=arg_4 / [+8]=arg_8 / [+0Ch]=0 / [+10h]=0
//   vec_IonBlasts.length++ / vec_IonBlasts.data[len] = this
// ============================================================================
IonBlastClass::IonBlastClass(int32 x, int32 y, int32 z)
    : X(x)
    , Y(y)
    , Z(z)
    , field_C(0)
    , field_10(0)
{
    if (!Array) {
        Array = new DynamicVectorClass<IonBlastClass*>();
    }
    Array->Add(this);   // asm: vec_IonBlasts.length++ / data[len]=esi
}
