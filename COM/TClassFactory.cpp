#include "TClassFactory.h"
#include "CStreamClass.h"
#include "../SW/SuperWeaponTypeClass.h"

#include <new>

// ============================================================================
// COM 工厂注册表
//
//  原版 IID 对照（与 CStreamClass.cpp 中的 kIID_* 同值）：
//    IID_IUnknown      00000000-0000-0000-C000-000000000046
//    IID_IClassFactory 00000001-0000-0000-C000-000000000046
//    IID_IStream       0000000C-0000-0000-C000-000000000046
//    IID_IPersistStream 0000010C-0000-0000-C000-000000000046
// ============================================================================
namespace {

const GUID kIID_IUnknown = { 0x00000000u, 0x0000, 0x0000,
    { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
const GUID kIID_IClassFactory = { 0x00000001u, 0x0000, 0x0000,
    { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
const GUID kIID_IStream = { 0x0000000Cu, 0x0000, 0x0000,
    { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
const GUID kIID_IPersistStream = { 0x0000010Cu, 0x0000, 0x0000,
    { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };

// 超武型表对象的 COM 面：原版 SuperWeaponTypeClass 实现 IPersistStream，
// 本树类型是普通 C++ 对象，这里用适配器把它的 GetClassID/Load/Save 暴露为
// 真正的 COM 接口。适配器本身是新增类型，不改变被适配类的布局。
class SWPersistStreamAdapter : public IPersistStream {
public:
    explicit SWPersistStreamAdapter(SuperWeaponTypeClass* pType) noexcept
        : Refs(1), Type(pType) {}

    HRESULT QueryInterface(REFIID iid, LPVOID* ppvObject) override {
        if (ppvObject == nullptr) return E_POINTER;
        *ppvObject = nullptr;
        if (iid == kIID_IUnknown || iid == kIID_IPersistStream) {
            *ppvObject = static_cast<IPersistStream*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    ULONG AddRef() override { return ++Refs; }
    ULONG Release() override {
        const ULONG left = --Refs;
        if (left == 0) delete this;
        return left;
    }
    HRESULT GetClassID(CLSID* pClassID) override {
        return (Type != nullptr) ? Type->GetClassID(pClassID) : E_POINTER;
    }
    HRESULT Load(IStream* pStm) override {
        return (Type != nullptr && pStm != nullptr) ? Type->Load(pStm) : E_POINTER;
    }
    HRESULT Save(IStream* pStm, BOOL fClearDirty) override {
        return (Type != nullptr && pStm != nullptr) ? Type->Save(pStm, fClearDirty) : E_POINTER;
    }
private:
    ~SWPersistStreamAdapter() override { delete Type; }
    ULONG Refs;
    SuperWeaponTypeClass* Type;
};

// IClassFactory 形状的槽位表：五个函数指针，分别落到两组工厂方法上。
typedef HRESULT (*FactoryQueryInterface)(REFIID, LPVOID*);
typedef ULONG   (*FactoryRefCount)();
typedef HRESULT (*FactoryCreateInstance)(LPVOID, REFIID, LPVOID*);
typedef HRESULT (*FactoryLockServer)(BOOL);

struct FactorySlots {
    FactoryQueryInterface  QueryInterface;
    FactoryRefCount        AddRef;
    FactoryRefCount        Release;
    FactoryCreateInstance  CreateInstance;
    FactoryLockServer      LockServer;
};

} // namespace

// ============================================================================
// TClassFactory
// ============================================================================

TClassFactory::TClassFactory() noexcept
    : RefCount(1)
{
}

TClassFactory::~TClassFactory()
{
}

HRESULT TClassFactory::QueryInterface(REFIID /*iid*/, LPVOID* ppvObject)
{
    // 工厂自身只实现 IClassFactory 面板；面板视图由注册表投递。
    if (ppvObject)
        *ppvObject = nullptr;
    return E_NOINTERFACE;
}

ULONG TClassFactory::AddRef()
{
    return ++RefCount;
}

ULONG TClassFactory::Release()
{
    const ULONG remaining = --RefCount;
    if (remaining == 0)
        delete this;
    return remaining;
}

// ----------------------------------------------------------------------------
// 超武型表工厂槽位
// ----------------------------------------------------------------------------

HRESULT TClassFactory::SuperWeaponTypeClass_QueryInterface(REFIID iid, LPVOID* ppvObject)
{
    return QueryInterface(iid, ppvObject);
}

ULONG TClassFactory::SuperWeaponTypeClass_AddRef()
{
    return AddRef();
}

ULONG TClassFactory::SuperWeaponTypeClass_Release()
{
    return Release();
}

HRESULT TClassFactory::SuperWeaponTypeClass_CreateInstance(LPVOID pUnkOuter, REFIID iid, LPVOID* ppvObject)
{
    // asm: CoCreateInstance 形态 —— 不支持聚合；按 IID 交出真实接口。
    if (ppvObject == nullptr) return E_POINTER;
    *ppvObject = nullptr;
    if (pUnkOuter != nullptr) return E_FAIL;   // 聚合创建不支持
    if (iid == kIID_IUnknown || iid == kIID_IPersistStream) {
        SuperWeaponTypeClass* pType = new (std::nothrow) SuperWeaponTypeClass("");
        if (pType == nullptr) return static_cast<HRESULT>(-2); // E_OUTOFMEMORY
        SWPersistStreamAdapter* pAdapter = new (std::nothrow) SWPersistStreamAdapter(pType);
        if (pAdapter == nullptr) {
            delete pType;
            return static_cast<HRESULT>(-2);
        }
        *ppvObject = static_cast<IPersistStream*>(pAdapter);
        return S_OK;
    }
    return E_NOINTERFACE;
}

HRESULT TClassFactory::SuperWeaponTypeClass_LockServer(BOOL /*fLock*/)
{
    // 单机形态下服务器锁直接成功（COM 标准语义）。
    return S_OK;
}

// ----------------------------------------------------------------------------
// 网络流工厂槽位
// ----------------------------------------------------------------------------

HRESULT TClassFactory::CStreamClass_QueryInterface(REFIID iid, LPVOID* ppvObject)
{
    return QueryInterface(iid, ppvObject);
}

ULONG TClassFactory::CStreamClass_AddRef()
{
    return AddRef();
}

ULONG TClassFactory::CStreamClass_Release()
{
    return Release();
}

HRESULT TClassFactory::CStreamClass_CreateInstance(LPVOID pUnkOuter, REFIID iid, LPVOID* ppvObject)
{
    if (ppvObject == nullptr) return E_POINTER;
    *ppvObject = nullptr;
    if (pUnkOuter != nullptr) return E_FAIL;
    if (iid == kIID_IUnknown || iid == kIID_IStream) {
        CStreamClass* pStream = new (std::nothrow) CStreamClass();
        if (pStream == nullptr) return static_cast<HRESULT>(-2);
        // QueryInterface 内部已经 AddRef，这里抵消构造时的引用。
        const HRESULT hr = pStream->QueryInterface(iid, ppvObject);
        pStream->Release();
        return hr;
    }
    return E_NOINTERFACE;
}

HRESULT TClassFactory::CStreamClass_LockServer(BOOL /*fLock*/)
{
    return S_OK;
}

// ============================================================================
// 槽位表 + 注册表
// ============================================================================
namespace {

TClassFactory* g_pFactory = nullptr;        // 进程内唯一，懒构造
OpenYR_COM::ClassFactoryView g_Views[OpenYR_COM::FactoryKindCount] = {
    OpenYR_COM::ClassFactoryView(OpenYR_COM::SuperWeaponTypeFactory),
    OpenYR_COM::ClassFactoryView(OpenYR_COM::CStreamFactory)
};

TClassFactory* Factory()
{
    if (g_pFactory == nullptr)
        g_pFactory = new (std::nothrow) TClassFactory();
    return g_pFactory;
}

// 五个槽位的 thunk —— 真实调用到 TClassFactory 的对应方法。
HRESULT SW_QI(REFIID iid, LPVOID* ppv) {
    TClassFactory* p = Factory();
    if (p == nullptr) return E_POINTER;
    HRESULT hr = p->SuperWeaponTypeClass_QueryInterface(iid, ppv);
    if ((iid == kIID_IClassFactory || iid == kIID_IUnknown) && ppv != nullptr) {
        *ppv = &g_Views[OpenYR_COM::SuperWeaponTypeFactory];
        return S_OK;
    }
    return hr;
}
ULONG SW_AddRef() {
    TClassFactory* p = Factory();
    return (p != nullptr) ? p->SuperWeaponTypeClass_AddRef() : 0;
}
ULONG SW_Release() {
    TClassFactory* p = Factory();
    return (p != nullptr) ? p->SuperWeaponTypeClass_Release() : 0;
}
HRESULT SW_Create(LPVOID outer, REFIID iid, LPVOID* ppv) {
    TClassFactory* p = Factory();
    return (p != nullptr) ? p->SuperWeaponTypeClass_CreateInstance(outer, iid, ppv) : E_POINTER;
}
HRESULT SW_Lock(BOOL lock) {
    TClassFactory* p = Factory();
    return (p != nullptr) ? p->SuperWeaponTypeClass_LockServer(lock) : E_POINTER;
}

HRESULT CS_QI(REFIID iid, LPVOID* ppv) {
    TClassFactory* p = Factory();
    if (p == nullptr) return E_POINTER;
    HRESULT hr = p->CStreamClass_QueryInterface(iid, ppv);
    if ((iid == kIID_IClassFactory || iid == kIID_IUnknown) && ppv != nullptr) {
        *ppv = &g_Views[OpenYR_COM::CStreamFactory];
        return S_OK;
    }
    return hr;
}
ULONG CS_AddRef() {
    TClassFactory* p = Factory();
    return (p != nullptr) ? p->CStreamClass_AddRef() : 0;
}
ULONG CS_Release() {
    TClassFactory* p = Factory();
    return (p != nullptr) ? p->CStreamClass_Release() : 0;
}
HRESULT CS_Create(LPVOID outer, REFIID iid, LPVOID* ppv) {
    TClassFactory* p = Factory();
    return (p != nullptr) ? p->CStreamClass_CreateInstance(outer, iid, ppv) : E_POINTER;
}
HRESULT CS_Lock(BOOL lock) {
    TClassFactory* p = Factory();
    return (p != nullptr) ? p->CStreamClass_LockServer(lock) : E_POINTER;
}

const FactorySlots g_Slots[OpenYR_COM::FactoryKindCount] = {
    { &SW_QI, &SW_AddRef, &SW_Release, &SW_Create, &SW_Lock },
    { &CS_QI, &CS_AddRef, &CS_Release, &CS_Create, &CS_Lock }
};

} // namespace

namespace OpenYR_COM {

ClassFactoryView* GetClassFactory(int kind)
{
    if (kind < 0 || kind >= FactoryKindCount) return nullptr;
    // 触发工厂与槽位表的构造，等价于原版的 CoRegisterClassObject 注册步。
    Factory();
    return &g_Views[kind];
}

HRESULT ClassFactoryView::QueryInterface(REFIID iid, LPVOID* ppvObject)
{
    const FactorySlots& slots = g_Slots[Kind];
    return slots.QueryInterface(iid, ppvObject);
}

ULONG ClassFactoryView::AddRef()
{
    return g_Slots[Kind].AddRef();
}

ULONG ClassFactoryView::Release()
{
    return g_Slots[Kind].Release();
}

HRESULT ClassFactoryView::CreateInstance(LPVOID pUnkOuter, REFIID iid, LPVOID* ppvObject)
{
    return g_Slots[Kind].CreateInstance(pUnkOuter, iid, ppvObject);
}

HRESULT ClassFactoryView::LockServer(BOOL fLock)
{
    return g_Slots[Kind].LockServer(fLock);
}

} // namespace OpenYR_COM
