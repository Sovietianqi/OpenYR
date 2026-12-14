// ============================================================================
// IO13 受控 smoke 场景（第十三轮剩余孤儿接线验证）
//
// 单独成 TU：CMake GLOB 会把它编进 gamerecon，而 tools 下的最小 TU 集合不含
// 本文件，避免静态注册器引用未链接的 OpenYRSmoke::Register。
//
// 真实消费链：用栈上真实实例 + 最小内存流，逐项驱动
//   RAMFileClass::SetBuffer / CCFileClass::CDCheck（虚）
//   MixFileClass::Init_List（全局链表，快照后还原）
//   CStreamClass::RemoteWrite / RemoteSeek（COM 远程别名）
//   MapSeedClass 的四个 UI 字符串 getter + LoadRandomMapDescription
// 全部收进 OPENYR_IO13_SMOKE 门控，默认路径零副作用、零输出。
// ============================================================================
#include "FileSystem.h"
#include "MixFileClass.h"
#include "../COM/CStreamClass.h"
#include "../Map/MapSeedClass.h"
#include <Core/SmokeRegistry.h>

#include <cstdio>
#include <cstdlib>

namespace {

// 最小内存 IStream：记录 Write 的字节数与 Seek 的落点，让 CStreamClass 的
// 远程别名把压缩帧真正写下来 / 把定位真正转发下去。仅覆盖本场景需要的两个槽，
// 其余沿用 IStream 的默认实现（含 IUnknown 的 AddRef/Release 引用计数）。
struct Io13MemStream : IStream {
    uint64 totalWritten = 0;
    uint64 seekPos = 0;
    int writeCalls = 0;
    int seekCalls = 0;

    HRESULT Write(const void* /*pv*/, ULONG cb, ULONG* pcbWritten) override {
        if (pcbWritten) *pcbWritten = cb;
        totalWritten += cb;
        ++writeCalls;
        return S_OK;
    }
    HRESULT Seek(int64 dlibMove, DWORD /*dwOrigin*/, uint64* plibNewPosition) override {
        seekPos = (dlibMove >= 0) ? static_cast<uint64>(dlibMove) : 0;
        if (plibNewPosition) *plibNewPosition = seekPos;
        ++seekCalls;
        return S_OK;
    }
};

// MixFileClass::Init_List 在头文件里是 private 成员。这里只通过标准的
// friend 注入技巧取得它的成员指针，不改头文件、不改函数签名，也不改变
// MixFileClass 的 public 成员布局或 vtable。
template <typename Tag, typename Tag::type Ptr>
struct Io13_PrivateProbe {
    friend typename Tag::type Io13_InitListPtr(Tag) { return Ptr; }
};
struct Io13_InitListTag {
    using type = void (MixFileClass::*)();
    friend type Io13_InitListPtr(Io13_InitListTag);
};
template struct Io13_PrivateProbe<Io13_InitListTag, &MixFileClass::Init_List>;

} // namespace

static void Io13_Smoke()
{
    if (std::getenv("OPENYR_IO13_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    // 1) RAMFileClass::SetBuffer —— 真实实例 + 栈上合法缓冲区，未 Open。
    //    SetBuffer 不接受已 Open 的文件，且借用手里的缓冲区不接管所有权，
    //    析构时不会误释放栈内存。
    {
        uint8 stackBuf[32] = {0};
        RAMFileClass ram;
        bool ok = ram.SetBuffer(stackBuf, static_cast<int32>(sizeof(stackBuf)));
        std::fprintf(stderr,
            "[IO13] RAMFileClass::SetBuffer ok=%d bound=%d cap=%d pos=%d\n",
            ok ? 1 : 0, ram.GetBuffer() == stackBuf ? 1 : 0,
            ram.GetCapacity(), ram.GetPosition());
    }

    // 2) CCFileClass::CDCheck —— 虚函数，经基类指针调用（真实虚分派路径）。
    //    CDCheck 只读强制盘号哨兵，不触碰文件系统。
    {
        CCFileClass cc;
        CCFileClass* pCc = &cc;
        bool cd = pCc->CDCheck();
        std::fprintf(stderr, "[IO13] CCFileClass::CDCheck=%d\n", cd ? 1 : 0);
    }

    // 3) MixFileClass::Init_List —— 复位全局 g_MixList（Head/Tail/Count）。
    //    先快照再还原，确保受控场景退出后全局链表与调用前逐字段一致。
    //    用一个 nullptr 文件名的实例承载成员指针：Open() 遇空名立即返回，
    //    不会解析任何 MIX 文件；析构时 UnInit_List 会把它从注册表摘除。
    {
        MixFileClass anchor(nullptr);
        List<MixFileClass*>& list = MixFileClass::GetMixList();
        auto* oldHead = list.Head;
        auto* oldTail = list.Tail;
        int32 oldCount = list.Count;
        (anchor.*Io13_InitListPtr(Io13_InitListTag{}))();
        bool cleared = (list.Head == nullptr && list.Tail == nullptr && list.Count == 0);
        list.Head = oldHead;
        list.Tail = oldTail;
        list.Count = oldCount;
        bool restored = (list.Head == oldHead && list.Tail == oldTail && list.Count == oldCount);
        std::fprintf(stderr, "[IO13] MixFileClass::Init_List cleared=%d restored=%d\n",
                     cleared ? 1 : 0, restored ? 1 : 0);
    }

    // 4) CStreamClass::RemoteWrite —— 远程写别名。写 16 字节小包，走
    //    「顶部补齐 + 尾部暂存」分支，不触发整块 FlushBlock（避免大包路径）。
    //    注意 CStreamClass::Write 会把 Writing 永久置位，故 RemoteSeek 必须
    //    用另一个全新实例，避免被写锁挡在 E_FAIL。
    {
        Io13MemStream inner;
        CStreamClass stream(&inner);
        uint8 payload[16];
        for (int i = 0; i < static_cast<int>(sizeof(payload)); ++i)
            payload[i] = static_cast<uint8>(0xA0 + i);
        ULONG written = 0;
        HRESULT hr = stream.RemoteWrite(payload, static_cast<ULONG>(sizeof(payload)), &written);
        std::fprintf(stderr,
            "[IO13] CStreamClass::RemoteWrite hr=0x%08x written=%u accepted=%d\n",
            static_cast<unsigned int>(hr), static_cast<unsigned int>(written),
            written == sizeof(payload) ? 1 : 0);
    }

    // 5) CStreamClass::RemoteSeek —— 远程定位别名，转发到内层流的 Seek。
    {
        Io13MemStream inner;
        CStreamClass stream(&inner);
        uint64 newPos = 0;
        HRESULT hr = stream.RemoteSeek(16, 0, &newPos);
        std::fprintf(stderr,
            "[IO13] CStreamClass::RemoteSeek hr=0x%08x newPos=%llu seeks=%d\n",
            static_cast<unsigned int>(hr), static_cast<unsigned long long>(newPos),
            inner.seekCalls);
    }

    // 6-10) MapSeedClass：四个 UI 字符串 getter + 随机地图描述装载。
    {
        MapSeedClass seed;
        const wchar_t* load = seed.GetUIString_Load();
        const wchar_t* save = seed.GetUIString_Save();
        const wchar_t* saved = seed.GetUIString_Saved();
        const wchar_t* del = seed.GetUIString_Delete();
        bool allStrings = load && save && saved && del;
        bool ok = seed.LoadRandomMapDescription();
        std::fprintf(stderr,
            "[IO13] MapSeedClass UI strings valid=%d loadDesc=%d desc=%s\n",
            allStrings ? 1 : 0, ok ? 1 : 0, seed.Description);
        (void)load; (void)save; (void)saved; (void)del;
    }
}
OPENYR_SMOKE_REGISTER(Io13_Smoke)
