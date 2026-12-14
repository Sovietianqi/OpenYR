// ============================================================================
// WP25CoreSmoke.cpp —— core 族补齐件的受控冒烟探针
//
// 覆盖本轮新增的两个向量操作：
//   VectorClass_Copy   —— asm 0x478720，深拷贝（自赋值保护 + 逐元素复制）
//   VectorClass_Import —— asm 0x5AD680，复位后深拷贝
//
// 入口收在 OPENYR_WP25_CORE_SMOKE 门控内，由 OpenYRSmoke::RunAll() 每帧驱动
// （场景内一次性 s_done）。默认路径零构造、零输出、零副作用，像素/CRC 基线
// 逐位不变。
// ============================================================================

#include "../Core/SmokeRegistry.h"
#include "../Containers/VectorClass.h"

#include <cstdio>
#include <cstdlib>

namespace {

void WP25Core_Probe(const char* entry, int32 a, int32 b)
{
    std::fprintf(stderr, "[WP25-CORE] %s a=%d b=%d\n", entry, a, b);
}

int32 Sum(const VectorClass<int32>& v)
{
    int32 s = 0;
    for (int32 i = 0; i < v.GetCount(); ++i)
        s += v[i];
    return s;
}

} // namespace

static void WP25_Core_Smoke()
{
    if (std::getenv("OPENYR_WP25_CORE_SMOKE") == nullptr) return;
    static bool done = false;
    if (done) return;
    done = true;

    VectorClass<int32> src;
    for (int32 i = 0; i < 4; ++i)
        src.Add(i * 11);                        // 0, 11, 22, 33 -> sum 66

    // Copy: 覆盖一个已有元素的向量，验证旧缓冲被释放且元素逐位复制。
    VectorClass<int32> dst;
    dst.Add(999);
    dst.Copy(src);
    WP25Core_Probe("VectorClass_Copy", dst.GetCount(), Sum(dst)); // 4, 66

    // Import: 先填充再复位导入，验证 count 与元素均取自源。
    VectorClass<int32> imp;
    for (int32 i = 0; i < 3; ++i)
        imp.Add(100 + i);
    imp.Import(src);
    WP25Core_Probe("VectorClass_Import", imp.GetCount(), Sum(imp)); // 4, 66

    // 自赋值保护：两条路径都不得清空自身。
    dst.Copy(dst);
    imp.Import(imp);
    WP25Core_Probe("self-guard", dst.GetCount(), imp.GetCount());   // 4, 4

    // 空源：导入后为空向量。
    VectorClass<int32> empty;
    VectorClass<int32> out;
    out.Add(7);
    out.Import(empty);
    WP25Core_Probe("empty-src", out.GetCount(), Sum(out));          // 0, 0
}

OPENYR_SMOKE_REGISTER(WP25_Core_Smoke)
