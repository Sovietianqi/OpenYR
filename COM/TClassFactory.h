#pragma once

#include "../COM/IUnknown.h"
#include "../Core/Definitions.h"
#include "../Core/Macros.h"

// ============================================================================
// TClassFactory - COM class factory
//
//  根据游戏行为，可知原版用一套模板化类工厂承载各可实例化类型的
//  COM 面板：CreateInstance 造出对象并转发接口查询，LockServer 把
//  工厂锁在内存里，引用计数三槽转发到工厂自身。重构按两类可实例化
//  类型（超武型表、网络流）给出两组槽位。
// ============================================================================

class TClassFactory {
public:
    TClassFactory() noexcept;
    virtual ~TClassFactory();

    // ------------------------------------------------------------------------
    // asm: TClassFactory_SuperWeaponTypeClass_CTOR (0x5C0B40)
    //   mov dword ptr [eax+4], 0     ; +4 槽清零
    //   mov dword ptr [eax], vt      ; TClassFactory<SuperWeaponTypeClass>::vftable
    //   mov eax, esi / retn
    //
    // 降级点：模板特化的 vtable 在 C++ 里由编译器给出，无法手写；本类唯一的
    // +4 槽是 RefCount，故只保留"清零"这一步。
    // ------------------------------------------------------------------------
    void Construct_SuperWeaponTypeFactory() noexcept { RefCount = 0; }

    // IUnknown（工厂自身）
    HRESULT QueryInterface(REFIID iid, LPVOID* ppvObject);
    ULONG AddRef();
    ULONG Release();

    // ------------------------------------------------------------------------
    // 根据游戏行为，可知工厂的实例面：创建即构造新对象并交出请求的
    // 接口；服务器锁在单机形态下直接成功。
    // ------------------------------------------------------------------------

    // 超武型表工厂槽位
    HRESULT SuperWeaponTypeClass_QueryInterface(REFIID iid, LPVOID* ppvObject);
    ULONG SuperWeaponTypeClass_AddRef();
    ULONG SuperWeaponTypeClass_Release();
    HRESULT SuperWeaponTypeClass_CreateInstance(LPVOID pUnkOuter, REFIID iid, LPVOID* ppvObject);
    HRESULT SuperWeaponTypeClass_LockServer(BOOL fLock);

    // 网络流工厂槽位
    HRESULT CStreamClass_QueryInterface(REFIID iid, LPVOID* ppvObject);
    ULONG CStreamClass_AddRef();
    ULONG CStreamClass_Release();
    HRESULT CStreamClass_CreateInstance(LPVOID pUnkOuter, REFIID iid, LPVOID* ppvObject);
    HRESULT CStreamClass_LockServer(BOOL fLock);

    ULONG RefCount;
};

// ============================================================================
// COM 工厂注册表
//
//  原版把两组槽位填进 TClassFactory<...>::vftable，再由 CoRegisterClassObject
//  注册；本树没有 Windows COM 运行时，这里用同样形状的槽位表（5 个函数指针）
//  承载它们，并把工厂以 ClassFactoryView 的形式交给"客户端"。这样槽位方法
//  不再只是定义：它们经槽位表被真实的激活链调用。
//
//  这是独立新增的视图对象，不改变 TClassFactory 的成员布局与虚表槽位。
// ============================================================================
namespace OpenYR_COM
{
    enum FactoryKind { SuperWeaponTypeFactory = 0, CStreamFactory = 1, FactoryKindCount = 2 };

    class ClassFactoryView {
    public:
        // 槽位分派全部经 TClassFactory 的五个方法完成。
        HRESULT QueryInterface(REFIID iid, LPVOID* ppvObject);
        ULONG   AddRef();
        ULONG   Release();
        HRESULT CreateInstance(LPVOID pUnkOuter, REFIID iid, LPVOID* ppvObject);
        HRESULT LockServer(BOOL fLock);

        explicit ClassFactoryView(int kind) noexcept : Kind(kind) {}
        int Get_Kind() const { return Kind; }
    private:
        int Kind;
    };

    // 注册表入口：按工厂种类取已登记的工厂视图（懒构造，进程内唯一）。
    ClassFactoryView* GetClassFactory(int kind);
}
