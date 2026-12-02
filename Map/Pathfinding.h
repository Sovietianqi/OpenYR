#pragma once

// ============================================================================
// Pathfinding —— 分层寻路的"逐格 A*"核心
//
// 位置与角色：
//   gamemd 的寻路主体在 CellTypeClass::Find_Path（asm 0x429A90，见
//   Terrain/CellTypeClass.cpp 的重建）与分层快路
//   CellClass::Pathfinding_Hierarchical 里。本文件把"逐格 A* + 代价 + 预约"
//   抽成一个不依赖引擎其余部分的模块：
//
//     * 引擎侧：MapClass::Find_Path 用 CellClass/规则表实现 Grid 适配器，
//       于是地形 Speed / 占用惩罚 / 预约都走同一套代码；
//     * 测试侧：tools/run_pathfinding_test.sh 手绘的网格直接实现 Grid，
//       断言的是与引擎完全相同的算法（不是复制一份）。
//
// 代价约定（与 asm 的 lepton 步长比例一致）：
//   直行一格基准 256，斜行 362（≈ 256 * sqrt(2)）。
//   地形 Speed（[LandCharacteristics] 的倍率，1.0 = 常速）换算成
//     每格代价 = 262144 / clamp(round(Speed*256), 16, 1024)
//   因此 Speed 越高代价越低：1.0 → 1024，2.0 → 512，0.5 → 2048。
//   启发式用 octile*256，因为在上述钳位下任何合法格代价都 ≥ 256，
//   启发式始终可采纳（admissible），A* 不会因启发式高估而返回次优路。
// ============================================================================

#include <Core/Definitions.h>

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace Pathfind {

// 直行 / 斜行基准代价（256 = 一格，斜行取 sqrt(2) 的定点近似）。
static constexpr int32 StepStraight = 256;
static constexpr int32 StepDiagonal = 362;

// 不可达 / 未访问的哨兵值（留出加法余量，避免溢出）。
static constexpr int32 CostInfinity = 0x3FFFFFFF;

// 由地形 Speed 倍率换算每格代价；Speed <= 0 表示不可通行，返回 0。
int32 SpeedToStepCost(double speed);

// ----------------------------------------------------------------------------
// Grid —— A* 需要的最小地图视图。
//   Passable   : 该格地形本身能否落脚（水域/墙/岩石由适配器判掉）。
//   StepCost   : 落脚代价，>= 1；0 视为不可通行。
//   ExtraCost  : 额外惩罚（占用/预约），不改变可通行性，只让路线绕开。
//   越界坐标一律由 FindPath 先挡掉，Grid 实现可以假定 x/y 在范围内。
// ----------------------------------------------------------------------------
class Grid {
public:
    virtual ~Grid() = default;

    virtual int32 Width() const = 0;
    virtual int32 Height() const = 0;
    virtual bool  Passable(int32 x, int32 y) const = 0;
    virtual int32 StepCost(int32 x, int32 y) const = 0;
    virtual int32 ExtraCost(int32 x, int32 y) const { (void)x; (void)y; return 0; }
};

// ----------------------------------------------------------------------------
// ReservationTable —— 多单位同帧抢同一落点的预约表。
//
//   原版在 FootClass/NavCom 侧用"格 → 占用者"判重，本树没有独立预约结构，
//   这里做成旁路表：键是 (x,y) 打包的格号，值是预约者 id（调用方给，
//   Drive 用移动器自己的稳定编号）。不改 CellClass / MapClass 布局。
//
//   语义：同一格只允许一个 id 持有；重复预约同一格是幂等的；
//         释放只对"当前持有者就是自己"生效，避免误伤已换主的格。
// ----------------------------------------------------------------------------
class ReservationTable {
public:
    // 预约成功（自己已持有也算成功）；被别人持有则失败。
    bool TryReserve(const CellStruct& cell, int32 unitId);

    // 只释放自己持有的那一格。
    void Release(const CellStruct& cell, int32 unitId);

    // 释放该 id 持有的所有格。
    void ReleaseAll(int32 unitId);

    // 当前持有者 id；无人持有返回 -1。
    int32 Holder(const CellStruct& cell) const;

    int32 Size() const { return static_cast<int32>(table_.size()); }
    void  Clear() { table_.clear(); }

private:
    static uint32 Key(const CellStruct& cell);
    std::unordered_map<uint32, int32> table_;
};

// ----------------------------------------------------------------------------
// Options
// ----------------------------------------------------------------------------
struct Options {
    bool  AllowDiagonal   = true;   // 8 邻域；false 时只走 4 邻域
    bool  NoCornerCut     = true;   // 斜行要求两个正交邻格都可通行
    int32 MaxExpansions   = 0;      // 0 = 不限（闭合集保证必然终止）
    int32 ReservationPenalty = 0;   // 被别人预约的中间格附加代价

    // 目标格被别人预约时，允许在其 1..MaxGoalRing 环内改判落点（"在邻格
    // 停下等"）。0 表示不许改判：目标被占则直接返回失败。
    int32 MaxGoalRing     = 0;
};

// ----------------------------------------------------------------------------
// Result
// ----------------------------------------------------------------------------
struct Result {
    std::vector<CellStruct> Cells;   // 含起点与最终落点；Found 为假时为空
    CellStruct Goal;                 // 实际采用的落点（可能被改判到邻格）
    int32 Cost       = 0;            // 路径总代价
    int32 Expansions = 0;            // A* 展开的节点数（性能/测试用）
    bool  Found      = false;

    void Clear() {
        Cells.clear();
        Goal = CellStruct();
        Cost = 0;
        Expansions = 0;
        Found = false;
    }
};

// ----------------------------------------------------------------------------
// FindPath —— 逐格 A*。
//
//   start / goal 越界、或起点被完全围死 → 返回 Found=false（不死循环）。
//   goal 地形不可通行（墙/水面）时降级到 3 环内最近的可落格（result.Goal
//   与 Cells.back() 都是改判后的格）；找不到也返回 Found=false。
//   reservations 非空时：
//     * 中间格被他人预约 → 追加 ReservationPenalty（软代价，不封路）；
//     * 目标格被他人预约 → 若 MaxGoalRing > 0，改判到最近的可落邻格；
//       否则返回失败。
//   unitId = -1 表示"不参与预约"（只看表、不豁免自己的格）。
// ----------------------------------------------------------------------------
Result FindPath(const Grid& grid, const CellStruct& start, const CellStruct& goal,
                const Options& options,
                const ReservationTable* reservations = nullptr,
                int32 unitId = -1);

// ----------------------------------------------------------------------------
// PathFollower —— 路径游标（引擎与测试共用同一份推进规则）。
//
//   语义：Cells[0] 是起点；游标指向"下一个要走到的格"。走到后调用
//   Advance()。NeedsRepath() 用于"前方放了一堵墙 / 格被别人抢了"时判定
//   需要重新寻路（G4）。
// ----------------------------------------------------------------------------
class PathFollower {
public:
    void Assign(const Result& result);
    void Clear();

    bool        Empty() const { return cells_.empty(); }
    bool        Valid() const { return cursor_ < static_cast<int32>(cells_.size()); }
    int32       Index() const { return cursor_; }
    int32       Count() const { return static_cast<int32>(cells_.size()); }
    CellStruct  Start() const { return cells_.empty() ? CellStruct() : cells_.front(); }
    CellStruct  Goal() const { return cells_.empty() ? CellStruct() : cells_.back(); }
    CellStruct  Next() const { return Valid() ? cells_[cursor_] : CellStruct(); }

    // 到达 Next() 后推进；已到末尾则返回 false。
    bool Advance();

    // 前方下一格当前不可走（地形变墙 / 被别人预约）→ true，需要重算。
    bool NeedsRepath(const Grid& grid, const ReservationTable* reservations,
                     int32 unitId) const;

    const std::vector<CellStruct>& Cells() const { return cells_; }

private:
    std::vector<CellStruct> cells_;
    int32 cursor_ = 0;
};

} // namespace Pathfind
