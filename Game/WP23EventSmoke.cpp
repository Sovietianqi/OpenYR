// wp23/event 受控探针：仅 OPENYR_WP23_EVENT_SMOKE=1 生效，默认路径零副作用。
// 覆盖 EventClass_HasOccured / EventClass_Setf54 / GetEventFlags_ /
// GetEventFlags__ / Event_Mempool_Allocate / Fetch_Resource 的真实调用。
#include <Core/SmokeRegistry.h>

#include "../AI/TEventClass.h"
#include "EventClass.h"
#include "../Helpers/AsmUIHelpers.h"
#include "../Core/Memory.h"

#include <cstdio>
#include <cstdlib>
#include <cstdint>

static void WP23_EVENT_Smoke()
{
    if (std::getenv("OPENYR_WP23_EVENT_SMOKE") == nullptr)
        return;
    static bool done = false;
    if (done)
        return;
    done = true;

    int32 hits = 0;

    // 1) 构造真实 TEventClass（asm 的 EventClass）。EventKind=13 是
    //    SecondsHaveElapsed：param<=0 且无显式计时器 -> HasOccured 恒真。
    {
        TEventClass evt("WP23EventProbe");
        evt.EventKind = 13;   // asm +0x2C
        evt.Data = 0;         // asm +0x34

        bool repeating = false;
        const bool occured = EventClass_HasOccured(&evt, 13, nullptr, nullptr,
                                                   nullptr, nullptr, &repeating);
        if (occured)
            ++hits;

        // +0x54 的 House 字段：Setf54 写指针，GetHouse 读回；语义化
        // SetHouse/GetHouse 也需要与偏移访问一致。
        HouseClass* sentinel =
            reinterpret_cast<HouseClass*>(static_cast<uintptr_t>(0x1234u));
        EventClass_Setf54(&evt, sentinel);
        if (EventClass_GetHouse(&evt) == sentinel)
            ++hits;
        evt.SetHouse(nullptr);
        if (evt.GetHouse() == nullptr)
            ++hits;

        // kind 不匹配时走第二跳转表的 kindMatch 分支，返回假（不崩）。
        evt.EventKind = 1;
        bool repeating2 = false;
        if (!EventClass_HasOccured(&evt, 2, nullptr, nullptr,
                                   nullptr, nullptr, &repeating2))
            ++hits;
    }

    // 2) 事件谓词：byte_71F978 / byte_71F9E8 的边界值逐项断言。
    {
        if (!GetEventFlags_(5) && !GetEventFlags_(8) &&
            GetEventFlags_(1) && GetEventFlags_(59) &&
            !GetEventFlags_(60) && !GetEventFlags_(0))
            ++hits;
        if (!GetEventFlags__(5) && !GetEventFlags__(30) &&
            !GetEventFlags__(43) && !GetEventFlags__(58) &&
            GetEventFlags__(1) && GetEventFlags__(59))
            ++hits;
    }

    // 3) 事件内存池：(stride+8)*count+8 布局 + 链式空闲表 + null 终止。
    {
        const int32 count = 4;
        const int32 stride = 16;
        const int32 nodeStride = stride + 8;
        uint8* pool = static_cast<uint8*>(Event_Mempool_Allocate(count, stride));
        if (pool != nullptr) {
            uint8* cur = *reinterpret_cast<uint8**>(pool);
            bool linked = (cur == pool + 8);
            int32 nodes = 0;
            while (cur != nullptr && nodes < count) {
                uint8* next = *reinterpret_cast<uint8**>(cur);
                if (next != nullptr && next != cur + nodeStride) {
                    linked = false;
                    break;
                }
                cur = next;
                ++nodes;
            }
            if (linked && nodes == count && cur == nullptr)
                ++hits;
            YRMemory::Deallocate(pool);
        }
    }

    // 4) Fetch_Resource：登记 -> Find/Load/Lock 命中；错键返回 null。
    {
        static const uint8 blob[4] = { 1, 2, 3, 4 };
        AsmUI_RegisterResource(0xF7, 5, blob, 4);
        void* found = Fetch_Resource(0xF7, 5);
        void* missing = Fetch_Resource(0xF7, 6);
        if (found == blob && missing == nullptr)
            ++hits;
        AsmUI_ClearResources();
    }

    std::fprintf(stderr,
                 "[WP23-EVENT] smoke hits=%d/8 hasOccured+setf54+flags+mempool+resource\n",
                 hits);
}
OPENYR_SMOKE_REGISTER(WP23_EVENT_Smoke)
