// ============================================================================
// SUPER13 受控 smoke 场景（Super / Veinhole 剩余孤儿接线验证）
//
// 单独成 TU：CMake GLOB 会把它编进 gamerecon，而 tools 下的最小 TU 集合不含
// 本文件，避免静态注册器引用未链接的 OpenYRSmoke::Register。
//
// 真实消费链：构造最小真实场景（SuperWeaponTypeClass + HouseClass +
//   SuperClass）-> 逐项调用 GetTargetCoord / GetNoCursor / Grant / Revoke /
//   IRTTITypeInfo_GetClassID，再用最小内存 IStream 驱动
//   VeinholeMonsterClass::Load_All -> [SUPER13] 探针。
// 全部收进 OPENYR_SUPER13_SMOKE 门控，默认路径零副作用、零输出。
// ============================================================================
#include "SuperClass.h"
#include "SuperWeaponTypeClass.h"
#include "../Houses/HouseClass.h"
#include "../Special/VeinholeMonsterClass.h"
#include "../COM/IUnknown.h"
#include <Core/SmokeRegistry.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

// Load_All 需要 IStream；本工程的 IStream 基类各槽默认返回 E_NOTIMPL，这里
// 给一个最小只读内存流：读出的字节全清 0（areaCount=0 -> 不重建怪物），
// 保证整条读链返回 S_OK、流位置一致，同时不触碰 INI / 真实地图数据。
class Super13_MemoryStream : public IStream {
public:
    HRESULT Read(void* pv, ULONG cb, ULONG* pcbRead) override {
        if (pv != nullptr && cb > 0)
            std::memset(pv, 0, static_cast<size_t>(cb));
        if (pcbRead != nullptr)
            *pcbRead = cb;
        return S_OK;
    }
    HRESULT Write(const void*, ULONG cb, ULONG* pcbWritten) override {
        if (pcbWritten != nullptr)
            *pcbWritten = cb;
        return S_OK;
    }
};

}  // namespace

static void Super13_Smoke()
{
    if (std::getenv("OPENYR_SUPER13_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    // ---- 1. 最小真实类型对象 ----
    SuperWeaponTypeClass swType("SUPER13-TEST");
    // 构造函数只置槽位不拷贝 pID，显式写入以便探针可辨识。
    std::strncpy(swType.ID, "SUPER13-TEST", sizeof(swType.ID) - 1);
    swType.Type = SuperWeaponType::MultiMissile;
    swType.Action = 812;
    swType.RechargeTime = 120;
    swType.NoCursor = 4242;      // GetNoCursor 的返回值来源
    swType.Cursor = 99;
    swType.PreSound = 11;
    swType.EVA_Ready = 22;
    std::strncpy(swType.Message_Ready, "SUPER13 ready",
                 sizeof(swType.Message_Ready) - 1);

    // ---- 2. 最小真实 HouseClass（优先用场景已装载的 0 号阵营）----
    HouseClass* pHouse = HouseClass::GetHouseByIndex(0);
    HouseClass localHouse(nullptr);
    if (pHouse == nullptr)
        pHouse = &localHouse;

    // ---- 3. 最小真实 SuperClass 实例 ----
    SuperClass sw(&swType, pHouse);

    // GetTargetCoord：先 SetTarget 写入目标坐标状态，再读回真实坐标。
    const CellStruct targetCell(10, 20);
    sw.SetTarget(targetCell);
    const CoordStruct targetCoord = sw.GetTargetCoord();
    std::fprintf(stderr, "[SUPER13] GetTargetCoord cell=(%d,%d) coord=(%d,%d,%d)\n",
                 static_cast<int32>(targetCell.X), static_cast<int32>(targetCell.Y),
                 static_cast<int32>(targetCoord.X), static_cast<int32>(targetCoord.Y),
                 static_cast<int32>(targetCoord.Z));

    // GetNoCursor：读关联 Type 的 NoCursor。
    std::fprintf(stderr, "[SUPER13] GetNoCursor cursor=%d type=%s\n",
                 static_cast<int32>(sw.GetNoCursor()), swType.ID);

    // Grant：把实例置成 Idle 且充能归零，走到 OnReady()（Type+Owner 齐备）。
    sw.State = SWState::Idle;
    sw.RechargeTimer = 0;
    sw.Grant();
    std::fprintf(stderr, "[SUPER13] Grant granted=%d state=%d ready=%d owner=%s\n",
                 sw.IsGranted ? 1 : 0, static_cast<int32>(sw.State),
                 sw.IsReady_ ? 1 : 0, (pHouse != nullptr) ? "yes" : "no");

    // Revoke：撤销授予并回到 Idle / 未就绪。
    sw.Revoke();
    std::fprintf(stderr, "[SUPER13] Revoke granted=%d state=%d ready=%d\n",
                 sw.IsGranted ? 1 : 0, static_cast<int32>(sw.State),
                 sw.IsReady_ ? 1 : 0);

    // IRTTITypeInfo_GetClassID：COM 接口方法，传合法 CLSID 指针；
    // 该实现固定返回 0x39（与 pClassID 无关），探针核对返回码。
    CLSID clsid = {};
    const HRESULT hr = sw.IRTTITypeInfo_GetClassID(&clsid);
    std::fprintf(stderr, "[SUPER13] IRTTITypeInfo_GetClassID hr=0x%lX clsid=%u\n",
                 static_cast<unsigned long>(hr), static_cast<uint32>(clsid.Data1));

    // ---- 4. VeinholeMonsterClass::Load_All ----
    // 先走判空分支（pStm == nullptr 直接返回 false），再走最小内存流主链。
    const bool nullResult = VeinholeMonsterClass::Load_All(nullptr);
    Super13_MemoryStream stream;
    const bool streamResult = VeinholeMonsterClass::Load_All(&stream);
    std::fprintf(stderr, "[SUPER13] Load_All null=%d stream=%d monsters=%d\n",
                 nullResult ? 1 : 0, streamResult ? 1 : 0,
                 (VeinholeMonsterClass::Array != nullptr)
                     ? VeinholeMonsterClass::Array->Count : 0);
}
OPENYR_SMOKE_REGISTER(Super13_Smoke)
