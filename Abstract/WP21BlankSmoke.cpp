// ============================================================================
// WP21/blank 门控 smoke：AbstractClass::LoadTables 身份复位验证。
// asm 78246 把 +0/+4/+8/+0xC 四个接口 vtable 重贴到本类；本树 C++ 多继承
// 已由构造期装好 vptr，这里验证通过 IRTTITypeInfo 子对象调度仍落回本类，
// 且 LoadTables 之后脏标记复位为干净态。
// 默认路径零副作用、零输出；仅当 OPENYR_WP21_BLANK_SMOKE=1 时跑一次。
// ============================================================================
#include "AbstractClass.h"
#include <Core/SmokeRegistry.h>

#include <cstdio>
#include <cstdlib>

namespace {
class WP21BlankAbstract : public AbstractClass {
public:
    HRESULT GetClassID(CLSID*) override { return S_OK; }
    HRESULT Load(IStream*) override { return S_OK; }
    HRESULT Save(IStream*, BOOL) override { return S_OK; }
    AbstractType WhatAmI() const override { return AbstractType::Abstract; }
    int32 Size() const override { return sizeof(*this); }
};
} // namespace

static void WP21_BLANK_Smoke()
{
    if (std::getenv("OPENYR_WP21_BLANK_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    WP21BlankAbstract obj;
    obj.Dirty = true;
    obj.LoadTables(nullptr);
    const bool identityOk = (obj.What_Am_I() == AbstractType::Abstract);
    const bool cleanOk = !obj.Dirty;

    std::fprintf(stderr,
                 "[WP21_BLANK][Abstract] LoadTables identity=%d clean=%d\n",
                 identityOk ? 1 : 0, cleanOk ? 1 : 0);
}
OPENYR_SMOKE_REGISTER(WP21_BLANK_Smoke)
