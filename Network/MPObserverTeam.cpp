#include "MPObserverTeam.h"
#include <Core/SmokeRegistry.h>
#include <cstdio>
#include <cstdlib>

MPObserverTeam::MPObserverTeam() noexcept
{
}

void MPObserverTeam::Assign(HouseClass* pHouse)
{
    if (pHouse != nullptr) {
        Members.AddItem(pHouse);
    }
}

bool MPObserverTeam::IsTeamIncluded(const HouseClass* pHouse) const
{
    const int32 count = Members.GetCount();
    for (int32 i = 0; i < count; ++i) {
        if (Members[i] == pHouse) {
            return true;
        }
    }
    return false;
}

// NOL 受控场景：观察者队伍归属查询。空队伍与空指针都走真实线性查找。
static void NolObserver_Smoke()
{
    if (std::getenv("OPENYR_NOL_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    MPObserverTeam team;
    team.Assign(nullptr);                 // 空指针不入队
    const bool included = team.IsTeamIncluded(nullptr);
    std::fprintf(stderr, "[NOL] observer included=%d members=%d\n",
                 included ? 1 : 0, team.Members.GetCount());
}
OPENYR_SMOKE_REGISTER(NolObserver_Smoke)
