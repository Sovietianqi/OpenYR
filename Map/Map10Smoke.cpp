// 第十轮主线：Map 目录剩余真实函数接线受控场景。
//
// 接回的函数（此前定义存在、真实链路零引用）：
//   MapClass::Place_Wall / Remove_Wall       —— 城墙覆盖物的放置与清除
//   MapClass::Flush_Global_Units             —— 全局单位表清空/复位
//   CellClass::Get_AbstractDerivationID      —— 格子抽象类型派生 ID
//   CellClass::Is_Clear_For_Subterranean     —— 地下层通行判定
//   WaypointPathClass::GetWaypointAfter      —— 航点链取下一跳
//
// 全部按真实语义在受控场景里消费；默认路径零副作用、零输出。
#include <Core/SmokeRegistry.h>
#include <Map/MapClass.h>
#include <Map/CellClass.h>
#include <Map/WaypointPathClass.h>
#include <Math/CoordStruct.h>
#include <cstdio>
#include <cstdlib>

static void Map10_Smoke()
{
    if (std::getenv("OPENYR_MAP10_SMOKE") == nullptr)
        return;
    static bool s_done = false;
    if (s_done)
        return;
    s_done = true;

    MapClass* pMap = MapClass::Instance;
    if (pMap == nullptr) {
        std::fprintf(stderr, "[MAP10] no map instance\n");
        return;
    }

    // 1) 格子抽象派生 ID + 地下通行判定（真实 CellClass 查询）
    CellClass* pCell = pMap->GetCellAt(1, 1);
    if (pCell != nullptr) {
        std::fprintf(stderr, "[MAP10] derivation=%d\n",
                     (int)pCell->Get_AbstractDerivationID());
        const bool clear = pCell->Is_Clear_For_Subterranean();
        std::fprintf(stderr, "[MAP10] subterranean clear=%d\n", (int)clear);

        // 2) 城墙放置/清除：真实改写格子 Land/Overlay 状态
        pMap->Place_Wall(1, 1, 1);
        const int landAfterPlace = (int)pCell->Land;
        std::fprintf(stderr, "[MAP10] wall placed land=%d overlay=%d\n",
                     landAfterPlace, (int)pCell->Overlay);
        pMap->Remove_Wall(1, 1);
        std::fprintf(stderr, "[MAP10] wall removed land=%d overlay=%d\n",
                     (int)pCell->Land, (int)pCell->Overlay);
    }

    // 3) 航点链取下一跳：构造真实两点航线并查询 (1,1) 的后继
    WaypointPathClass path(-1); // 不登记进全局 vec_WaypointPaths
    const CellStruct a{1, 1};
    const CellStruct b{2, 2};
    path.AddWaypoint(a);
    path.AddWaypoint(b);
    const CellStruct next = path.GetWaypointAfter(a);
    std::fprintf(stderr, "[MAP10] waypoint after=(%d,%d) count=%d\n",
                 (int)next.X, (int)next.Y, path.GetWaypointCount());

    // 4) 全局单位表清空/复位（真实语义：清引用 + Count 归零）
    MapClass::Flush_Global_Units();
    std::fprintf(stderr, "[MAP10] flush done\n");
}

OPENYR_SMOKE_REGISTER(Map10_Smoke)
