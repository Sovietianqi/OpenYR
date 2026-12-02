#include "Pathfinding.h"

#include <algorithm>
#include <queue>
#include <utility>

namespace Pathfind {

// ============================================================================
// SpeedToStepCost —— 地形 Speed 倍率 → 每格代价（Speed 越高代价越低）
//
//   262144 = 256 * 1024：Speed=1.0（定点 256）时正好 1024/格，是直行基准
//   256 的 4 倍；speed 钳到 [16,1024]（0.0625x .. 4x），保证代价下限 256，
//   从而使 octile*256 的启发式始终可采纳。
// ============================================================================
int32 SpeedToStepCost(double speed)
{
    if (!(speed > 0.0)) {
        return 0;                       // 0 / 负数 / NaN → 不可通行
    }

    double units = speed * 256.0;
    if (units < 16.0)   units = 16.0;
    if (units > 1024.0) units = 1024.0;

    const int32 scaled = static_cast<int32>(units + 0.5);
    return 262144 / scaled;             // 262144 / 256 = 1024
}

// ============================================================================
// ReservationTable
// ============================================================================
uint32 ReservationTable::Key(const CellStruct& cell)
{
    return (static_cast<uint32>(static_cast<uint16>(cell.X)) << 16)
         |  static_cast<uint32>(static_cast<uint16>(cell.Y));
}

bool ReservationTable::TryReserve(const CellStruct& cell, int32 unitId)
{
    if (unitId < 0) {
        return false;
    }

    const uint32 key = Key(cell);
    auto it = table_.find(key);
    if (it == table_.end()) {
        table_.emplace(key, unitId);
        return true;
    }
    return it->second == unitId;
}

void ReservationTable::Release(const CellStruct& cell, int32 unitId)
{
    const uint32 key = Key(cell);
    auto it = table_.find(key);
    if (it != table_.end() && it->second == unitId) {
        table_.erase(it);
    }
}

void ReservationTable::ReleaseAll(int32 unitId)
{
    for (auto it = table_.begin(); it != table_.end(); ) {
        if (it->second == unitId) {
            it = table_.erase(it);
        } else {
            ++it;
        }
    }
}

int32 ReservationTable::Holder(const CellStruct& cell) const
{
    auto it = table_.find(Key(cell));
    return (it == table_.end()) ? -1 : it->second;
}

// ============================================================================
// A* 内部
// ============================================================================
namespace {

inline int32 AbsI(int32 v) { return (v < 0) ? -v : v; }

// octile 距离，单位与直行基准一致（256/格）。
inline int32 Octile(int32 ax, int32 ay, int32 bx, int32 by)
{
    const int32 dx = AbsI(bx - ax);
    const int32 dy = AbsI(by - ay);
    const int32 diag = (dx < dy) ? dx : dy;
    const int32 straight = dx + dy - 2 * diag;
    return straight * StepStraight + diag * StepDiagonal;
}

inline int32 Diagonalize(int32 cost)
{
    // cost * 362 / 256，四舍五入
    return (cost * StepDiagonal + StepStraight / 2) / StepStraight;
}

} // namespace

// ============================================================================
// FindPath
// ============================================================================
Result FindPath(const Grid& grid, const CellStruct& start, const CellStruct& goal,
                const Options& options,
                const ReservationTable* reservations,
                int32 unitId)
{
    Result result;
    result.Goal = goal;

    const int32 width  = grid.Width();
    const int32 height = grid.Height();
    if (width <= 0 || height <= 0) {
        return result;
    }

    const int32 sx = static_cast<int32>(start.X);
    const int32 sy = static_cast<int32>(start.Y);
    const int32 gx = static_cast<int32>(goal.X);
    const int32 gy = static_cast<int32>(goal.Y);

    if (sx < 0 || sy < 0 || sx >= width || sy >= height) {
        return result;
    }
    if (gx < 0 || gy < 0 || gx >= width || gy >= height) {
        return result;
    }

    // ---- 目标格判定：地形不可走 / 被别的单位预约 ------------------------
    //   原版对"目标格进不去"的处置是降级到邻格（见
    //   进度报告_目的地邻格降级_生产级.md）：点水面、点被建筑压住的格都
    //   应该走到最近的可落格，而不是整条命令失败。目标被别的单位预约时
    //   同理（G3：多单位同时发往同一格，后到的停在邻格等）。
    //   两者都找不到落点才返回失败。
    const bool goalTerrainOk = grid.Passable(gx, gy) && grid.StepCost(gx, gy) > 0;

    int32 targetX = gx;
    int32 targetY = gy;

    bool goalReservedByOther = false;
    if (reservations != nullptr && unitId >= 0) {
        const int32 holder = reservations->Holder(goal);
        goalReservedByOther = (holder >= 0 && holder != unitId);
    }

    if (!goalTerrainOk || goalReservedByOther) {
        int32 ringLimit = options.MaxGoalRing;
        if (!goalTerrainOk && ringLimit < 3) {
            ringLimit = 3;              // 地形不可达：至少试 3 环
        }
        if (goalReservedByOther && options.MaxGoalRing <= 0) {
            ringLimit = 0;              // 预约冲突且调用方不许改判：直接失败
        }
        if (ringLimit <= 0) {
            return result;
        }

        bool  haveCandidate = false;
        int32 bestScore = CostInfinity;
        int32 bestTie   = CostInfinity;

        for (int32 r = 1; r <= ringLimit && !haveCandidate; ++r) {
            for (int32 oy = -r; oy <= r; ++oy) {
                for (int32 ox = -r; ox <= r; ++ox) {
                    // 只看本环的边
                    if (AbsI(ox) != r && AbsI(oy) != r) {
                        continue;
                    }
                    const int32 cx = gx + ox;
                    const int32 cy = gy + oy;
                    if (cx < 0 || cy < 0 || cx >= width || cy >= height) {
                        continue;
                    }
                    if (!grid.Passable(cx, cy) || grid.StepCost(cx, cy) <= 0) {
                        continue;
                    }
                    const CellStruct probe(static_cast<int16>(cx),
                                           static_cast<int16>(cy));
                    if (reservations != nullptr && unitId >= 0 &&
                        reservations->Holder(probe) >= 0) {
                        continue;           // 邻格也被人预约了
                    }

                    // 以"离起点更近"为优；平手取较小格号，保证确定性。
                    const int32 score = Octile(sx, sy, cx, cy);
                    const int32 tie   = cy * width + cx;
                    if (score < bestScore ||
                        (score == bestScore && tie < bestTie)) {
                        bestScore = score;
                        bestTie   = tie;
                        targetX   = cx;
                        targetY   = cy;
                        haveCandidate = true;
                    }
                }
            }
        }

        if (!haveCandidate) {
            return result;
        }
        result.Goal = CellStruct(static_cast<int16>(targetX),
                                 static_cast<int16>(targetY));
    }

    if (sx == targetX && sy == targetY) {
        result.Cells.push_back(start);
        result.Cost  = 0;
        result.Found = true;
        return result;
    }

    // ---- 启发式缩放：取全场最小可通行代价（钳到 [256,1024]） -----------
    //   代价越低说明地形越好；用最小代价做缩放既保证可采纳，又避免在
    //   全是"高代价草地"的地图上退化成 Dijkstra。
    int32 minCost = 1024;
    for (int32 y = 0; y < height; ++y) {
        for (int32 x = 0; x < width; ++x) {
            if (!grid.Passable(x, y)) {
                continue;
            }
            const int32 c = grid.StepCost(x, y);
            if (c > 0 && c < minCost) {
                minCost = c;
            }
        }
    }
    if (minCost < StepStraight) minCost = StepStraight;
    if (minCost > 1024)         minCost = 1024;

    const int32 total = width * height;
    std::vector<int32> gScore(static_cast<size_t>(total), CostInfinity);
    std::vector<int32> parent(static_cast<size_t>(total), -1);
    std::vector<uint8> closed(static_cast<size_t>(total), 0);

    const int32 startIdx  = sy * width + sx;
    const int32 targetIdx = targetY * width + targetX;

    typedef std::pair<int32, int32> OpenEntry;    // (f, index)
    std::priority_queue<OpenEntry, std::vector<OpenEntry>,
                        std::greater<OpenEntry> > openList;

    struct Heuristic {
        int32 scale;
        int32 operator()(int32 ax, int32 ay, int32 bx, int32 by) const {
            const int32 octile = Octile(ax, ay, bx, by);
            return static_cast<int32>(
                (static_cast<int64>(octile) * scale) / StepStraight);
        }
    } heuristic{ minCost };

    gScore[startIdx] = 0;
    openList.push(OpenEntry(heuristic(sx, sy, targetX, targetY), startIdx));

    static const int8 dirDx[8] = {  0,  1,  1,  1,  0, -1, -1, -1 };
    static const int8 dirDy[8] = { -1, -1,  0,  1,  1,  1,  0, -1 };

    const int32 maxExpansions = (options.MaxExpansions > 0)
                              ? options.MaxExpansions
                              : total + 8;   // 闭合集保证每个格最多展开一次

    bool  reached = false;
    int32 expansions = 0;

    while (!openList.empty())
    {
        const OpenEntry top = openList.top();
        openList.pop();

        const int32 cur = top.second;
        if (closed[cur] != 0) {
            continue;                       // 堆里的陈旧条目
        }
        closed[cur] = 1;
        ++expansions;

        if (cur == targetIdx) {
            reached = true;
            break;
        }
        if (expansions >= maxExpansions) {
            break;                          // 上限保护（异常大地图时不卡死）
        }

        const int32 cx = cur % width;
        const int32 cy = cur / width;
        const int32 baseG = gScore[cur];

        for (int32 d = 0; d < 8; ++d)
        {
            if (!options.AllowDiagonal && (d & 1) != 0) {
                continue;                   // 只走 N/E/S/W
            }

            const int32 nx = cx + dirDx[d];
            const int32 ny = cy + dirDy[d];
            if (nx < 0 || ny < 0 || nx >= width || ny >= height) {
                continue;
            }
            if (!grid.Passable(nx, ny)) {
                continue;
            }

            int32 stepCost = grid.StepCost(nx, ny);
            if (stepCost <= 0) {
                continue;
            }

            const bool diagonal = (d & 1) != 0;
            if (diagonal) {
                if (options.NoCornerCut) {
                    // 斜穿墙角需要两个正交邻格都可通行
                    if (!grid.Passable(cx + dirDx[d], cy) ||
                        !grid.Passable(cx, cy + dirDy[d])) {
                        continue;
                    }
                }
                stepCost = Diagonalize(stepCost);
            }

            stepCost += grid.ExtraCost(nx, ny);

            if (reservations != nullptr && unitId >= 0) {
                const CellStruct probe(static_cast<int16>(nx), static_cast<int16>(ny));
                const int32 holder = reservations->Holder(probe);
                if (holder >= 0 && holder != unitId) {
                    stepCost += options.ReservationPenalty;
                }
            }

            const int32 nIdx = ny * width + nx;
            if (closed[nIdx] != 0) {
                continue;
            }

            const int32 tentative = baseG + stepCost;
            if (tentative < gScore[nIdx]) {
                gScore[nIdx] = tentative;
                parent[nIdx] = cur;
                openList.push(OpenEntry(tentative + heuristic(nx, ny, targetX, targetY),
                                        nIdx));
            }
        }
    }

    result.Expansions = expansions;
    if (!reached) {
        return result;                      // 完全封死：空路径，调用方不会卡住
    }

    // ---- 回溯路径（终点 → 起点再反转） ----
    std::vector<CellStruct> reversed;
    for (int32 c = targetIdx; c != -1; c = parent[c]) {
        reversed.push_back(CellStruct(static_cast<int16>(c % width),
                                      static_cast<int16>(c / width)));
        if (c == startIdx) {
            break;
        }
    }
    std::reverse(reversed.begin(), reversed.end());

    result.Cells.swap(reversed);
    result.Cost  = gScore[targetIdx];
    result.Found = true;
    return result;
}

// ============================================================================
// PathFollower
// ============================================================================
void PathFollower::Assign(const Result& result)
{
    cells_ = result.Cells;
    // Cells[0] 是起点：游标从 1 开始，Next() 返回第一步要进入的格。
    cursor_ = (cells_.size() > 1) ? 1 : 0;
}

void PathFollower::Clear()
{
    cells_.clear();
    cursor_ = 0;
}

bool PathFollower::Advance()
{
    if (!Valid()) {
        return false;
    }
    ++cursor_;
    return Valid();
}

bool PathFollower::NeedsRepath(const Grid& grid, const ReservationTable* reservations,
                               int32 unitId) const
{
    if (!Valid()) {
        return false;
    }

    const CellStruct cell = Next();
    const int32 x = static_cast<int32>(cell.X);
    const int32 y = static_cast<int32>(cell.Y);
    if (x < 0 || y < 0 || x >= grid.Width() || y >= grid.Height()) {
        return true;
    }
    if (!grid.Passable(x, y) || grid.StepCost(x, y) <= 0) {
        return true;
    }
    if (reservations != nullptr && unitId >= 0) {
        const int32 holder = reservations->Holder(cell);
        if (holder >= 0 && holder != unitId) {
            return true;
        }
    }
    return false;
}

} // namespace Pathfind
