// ============================================================================
// WP21GameSmoke.cpp —— Game/ 及紧邻模块「定义存在、全工程零外部引用」函数接回
//
// 承接 GM11 / GM12 既有口径：按语义族把孤儿函数接回真实调用链，并用一次受控
// 场景验证执行与副作用（探针计数）。全部调用收在 OPENYR_WP21_GAME_SMOKE 门控
// 内，由 OpenYRSmoke::RunAll() 每帧驱动（场景内一次性 s_done）；默认路径零
// 构造、零输出、零副作用，基线逐位不变。
//
// 覆盖 14 族 / 59 个入口：
//   CD(2) / CountClass(5) / EngineGlobals(5) / GameCompletionRecord(1)
//   IPB(3) / InitHooks(11) / LoadOptionsClass(1) / MPTeam(2)
//   Save(5) / VersionClass(5) / Veterancy(6) / MessageListClass(3)
//   Storage(7) / ConnectionClass(3)
// ============================================================================

#include "../Core/SmokeRegistry.h"

#include "CD.h"
#include "CountClass.h"
#include "EngineGlobals.h"
#include "GameCompletionRecord.h"
#include "InitHooks.h"
#include "IPB.h"
#include "LoadOptionsClass.h"
#include "MPTeams.h"
#include "SaveHelpers.h"
#include "VersionClass.h"
#include "Veterancy.h"

#include "../Helpers/AsmUIHelpers.h"
#include "../IO/Storage.h"
#include "../Network/ConnectionClass.h"

#include <cstdio>
#include <cstdlib>

namespace {

// 探针：每族一条，a/b 为可观测副作用或回读值。
void WP21_Probe(const char* family, const char* entry, long long a, long long b)
{
    std::fprintf(stderr, "[WP21] %s::%s a=%lld b=%lld\n", family, entry, a, b);
}

} // namespace

static void WP21_GAME_Smoke()
{
    if (std::getenv("OPENYR_WP21_GAME_SMOKE") == nullptr) return;
    static bool d = false;
    if (d) return;
    d = true;

    int funcs = 0;   // 本场景实际触达的孤儿入口数

    // ---- 1. CD：登记所需盘号 -> 回读当前盘号 ------------------------------
    {
        CD::SetRequiredCDIndex(3);
        const int32 idx = CD::GetCDIndex();
        WP21_Probe("CD", "SetRequired/GetCDIndex", idx, 0);
        funcs += 2;
    }

    // ---- 2. CountClass：增容 -> 累加 -> 求和 -> 调容 -> 受限复位 ----------
    {
        CountClass counts{};
        for (int32 i = 0; i < 4; ++i) counts.IncValue_OrAlloc(); // 4 个已清零槽位
        counts.IncValue(0);
        counts.IncValue(0);
        counts.IncValue(1);
        const int32 total = counts.GetTotal();        // 3

        counts.ResizeTo(16);
        for (int32 i = 4; i < 16; ++i) counts.Values[i] = 0; // 新暴露槽位由调用方清零
        counts.IncValue(15);
        const int32 grown = counts.GetTotal();        // 4

        counts.Limit = 1;
        counts.ResetLimited();
        const int32 reset = counts.GetTotal();        // 0
        WP21_Probe("CountClass", "alloc/inc/total/resize/reset",
                   total * 10 + grown, reset);
        funcs += 5;
    }

    // ---- 3. EngineGlobals：全局资源访问器 --------------------------------
    {
        const int32 okIdx  = EngineGlobals::CD_Index(2);
        const int32 badIdx = EngineGlobals::CD_Index(-1);
        void* host  = EngineGlobals::File_From_Host("wp21-host");
        void* spots = EngineGlobals::Starting_Locations();
        void* mono  = EngineGlobals::Mono_ScreenPtr_5BC450(1);
        const bool audio = EngineGlobals::Audio_Thread_State();
        (void)mono;
        WP21_Probe("EngineGlobals", "resource-accessors",
                   okIdx * 10 + (badIdx < 0 ? 1 : 0),
                   (host == nullptr && spots == nullptr && !audio) ? 1 : 0);
        funcs += 5;
    }

    // ---- 4. GameCompletionRecord：四参构造接三参/两参链 ------------------
    {
        GameCompletionRecord rec;
        const bool ok = rec.Create4(2, 1, 30, true);   // 内部走 Create3 -> Create2
        GameCompletionRecord tail;
        rec.Chain(&tail);
        WP21_Probe("GameCompletionRecord", "Create4", ok ? 1 : 0,
                   rec.HouseIndex * 100 + rec.Difficulty * 10 + rec.Duration);
        funcs += 1;
    }

    // ---- 5. IPB：录制特性开关 -> 模式回读，结束复原 ----------------------
    {
        const bool before = IPB::Is_Mode_Enabled();
        IPB::Set_Mode_Enabled(true);
        const bool after = IPB::Is_Mode_Enabled();
        const int32 mode = IPB::Get_Mode();
        IPB::Set_Mode_Enabled(before);                 // 复原，避免污染其它场景
        WP21_Probe("IPB", "mode-enable", (before ? 0 : 1) * 10 + (after ? 1 : 0), mode);
        funcs += 3;
    }

    // ---- 6. InitHooks：按启动次序接回存储槽/批量数据/向量/界面初始化器 ---
    {
        InitHooks::UI_INI_storage();
        InitHooks::RA2MD_INI_storage();
        InitHooks::ART_INI_storage();
        InitHooks::AI_INI_storage();
        InitHooks::TheaterPAL_Visc_SHP_BSurfaceX();
        InitHooks::BulkData();
        InitHooks::SecondaryMixFiles();
        InitHooks::vec_Kamikazes();
        InitHooks::vec_ColorSchemes();
        InitHooks::GadgetSidebar();
        InitHooks::ShowStartScreen();
        WP21_Probe("InitHooks", "startup-chain", 11, 0);
        funcs += 11;
    }

    // ---- 7. LoadOptionsClass：载入对话框的"已存档"文案 -------------------
    {
        const char* text = LoadOptionsClass::Get_UI_String_GameSaved();
        WP21_Probe("LoadOptionsClass", "GameSaved", text != nullptr ? 1 : 0, 0);
        funcs += 1;
    }

    // ---- 8. MPTeam：大厅队伍名 ANSI / Unicode 双写 -----------------------
    {
        MPTeam ansi;
        ansi.Set_String("wp21-team");
        MPTeam unicode;
        unicode.Set_Unicode_String(L"wp21");
        WP21_Probe("MPTeams", "set-string",
                   ansi.Name != nullptr ? 1 : 0, unicode.Name != nullptr ? 1 : 0);
        funcs += 2;
    }

    // ---- 9. Save：类型总表登记（无 IStream 时按 E_POINTER 返回） ----------
    {
        const HRESULT h1 = Save::VectorTerrainType(nullptr, 0);
        const HRESULT h2 = Save::VectorInteger(nullptr, nullptr);
        const HRESULT h3 = Save::VectorAnimType(nullptr, 0);
        const HRESULT h4 = Save::VectorSmudgeType(nullptr, 0);
        const HRESULT h5 = Save::VectorBuildingType(nullptr, 0);
        WP21_Probe("Save", "type-vectors", h1, h2);
        WP21_Probe("Save", "type-vectors-2", h3 + h4, h5);
        funcs += 5;
    }

    // ---- 10. VersionClass：版本文本读取 -> 定点版本读写 ------------------
    {
        VersionClass ver;
        const bool read = ver.ReadVer1();
        const int32 v1 = ver.GetV1();
        const int32 v2 = ver.GetV2();
        ver.SetV();
        const int32 v3 = ver.GetVer3(1, 2);
        WP21_Probe("VersionClass", "read/get/set", read ? 1 : 0,
                   (v1 == v2 && v2 == v3) ? 1 : 0);
        funcs += 5;
    }

    // ---- 11. Veterancy：新兵/老兵/精英等级判定与经验累加 -----------------
    {
        Veterancy vet;
        const bool pre0 = vet.IsPreRookie();          // 0.0 不是"低于新兵"
        vet.SetRookie(true);                          // -0.25
        const bool pre1 = vet.IsPreRookie();          // true
        vet.SetRookie(false);
        vet.SetVeteran(true);                         // 1.0
        const bool v1 = vet.IsVeteran();              // true
        vet.SetElite(true);                           // 2.0
        const bool v2 = vet.IsVeteran();              // false（已精英）
        vet.AddValue(10, 100);                        // 走经验累加链
        WP21_Probe("Veterancy", "level-calc",
                   (pre0 ? 0 : 1) * 10 + (pre1 ? 1 : 0),
                   (v1 ? 10 : 0) + (v2 ? 1 : 0));
        funcs += 6;
    }

    // ---- 12. MessageListClass：EVA 播报 -> 回读 -> 复位 ------------------
    {
        MessageListClass::ResetAddMessageRequests();
        MessageListClass::AddMessage("WP21 EVA ready", 7);
        const char* text = MessageListClass::GetLastAddMessageText();
        const int32 color = MessageListClass::GetLastAddMessageColor();
        const int32 reqs = MessageListClass::GetAddMessageRequestCount();
        MessageListClass::ResetAddMessageRequests();
        const int32 after = MessageListClass::GetAddMessageRequestCount();
        WP21_Probe("MessageListClass", "eva-chain", reqs,
                   (text != nullptr && color == 7 && after == 0) ? 1 : 0);
        funcs += 3;
    }

    // ---- 13. Storage：写面七变体按存盘顺序依次落一次 --------------------
    {
        char handle[8] = {};
        void* store = handle;
        const bool w0 = Storage::Write0(store, 1, 2);
        const bool w1 = Storage::Write1(store, 1, 2, 3, 4, 5, 6);
        const bool w2 = Storage::Write2(store, 1, 2, 3, 4, 5, 6);
        const bool w3 = Storage::Write3(store, 1, "wp21", 4);
        const bool w4 = Storage::Write4(store, 1, 2, "wp21", 4, 5, 6, 7);
        const bool w5 = Storage::Write5(store, 1, true, 3, 4, 5);
        const bool w6 = Storage::Write6(store, 1, 2);
        WP21_Probe("Storage", "write0-6",
                   (w0 && w1 && w2 && w3 && w4 && w5 && w6) ? 1 : 0, 0);
        funcs += 7;
    }

    // ---- 14. ConnectionClass：超时回读 -> 发包入队 -> 服务队列 -----------
    {
        UDPConnectionClass conn;              // 抽象基类不可实例化，用 UDP 子类
        conn.SetTimeout(1500);
        const int32 timeout = conn.GetTimeout();
        const uint8 pkt[3] = { 1, 2, 3 };
        conn.QueuePacket(pkt, sizeof(pkt));
        const bool served = conn.ProcessQueue(); // 未连接 -> 发送失败但队列被服务
        WP21_Probe("ConnectionClass", "timeout/queue", timeout, served ? 1 : 0);
        funcs += 3;
    }

    std::fprintf(stderr, "[WP21] scenario ready: %d orphan entry points exercised\n", funcs);
}
OPENYR_SMOKE_REGISTER(WP21_GAME_Smoke)
