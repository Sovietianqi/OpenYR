// ============================================================================
// NET13 受控 smoke 场景（wp13：Networking / Connection 孤儿函数接回）
//
// 单独成 TU：CMake GLOB 会把它编进 gamerecon；由 TechnoClass::Update ->
// OpenYRSmoke::RunAll() 每帧驱动。本场景自带 env 开关 + 一次性 s_done 门控，
// 默认路径零输出、零副作用，不改游戏默认模拟行为。
//
// 逐族真实调用 NetworkingClass / NetworkEventQueueClass / ConnectionManager /
// WinsockInterfaceClass 的 27 个「函数体在、工程内零调用」入口。全部用栈上
// 实例，避免污染全局单例；析构自然走到真实 Shutdown / RemoveAllConnections。
// ============================================================================
#include "Networking.h"
#include "ConnectionClass.h"
#include <Core/SmokeRegistry.h>

#include <cstdio>
#include <cstdlib>

namespace {

void Net13_Probe(const char* family, const char* detail)
{
    std::fprintf(stderr, "[NET13] %s::%s\n", family, detail);
}

} // namespace

static void Net13_Smoke()
{
    if (std::getenv("OPENYR_NET13_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    NetworkingClass net;
    NetworkEventQueueClass queue;

    // ---- 1) 玩家管理：注册后才有真实表项可供注销/改帧/反查 ----------------
    net.RegisterPlayer(0, 0);
    net.RegisterPlayer(1, 7);
    net.UnregisterPlayer(0);
    net.SetPlayerFrame(1, 100);
    const int32 houseOwner = net.GetPlayerIDFromHouse(7);
    Net13_Probe("Player", "Register/Unregister/SetFrame/FromHouse");

    // ---- 2) 聊天路由：发送写入槽位后，接收/查询才有真实数据 ---------------
    net.SendChatMessage(1, "net13 hello");
    net.ReceiveChatMessage(1, 0);
    const ChatMessage* chat = net.GetChatMessage(0);
    Net13_Probe("Chat", "Send/Receive/Get");

    // ---- 3) 生命周期 / 帧同步参数 -----------------------------------------
    net.SetHost(true);
    const bool running = net.IsGameRunning();
    net.SetMaxAheadFrames(999);
    const int32 ahead = net.GetMaxAheadFrames();
    Net13_Probe("Lifecycle", "SetHost/IsGameRunning/MaxAhead");

    // ---- 4) 同步统计 -------------------------------------------------------
    const int32 crcBefore = net.GetCRCErrors();
    net.ResetCRCErrors();
    const bool desync = net.IsDesyncDetected();
    Net13_Probe("Stats", "GetCRC/Reset/Desync");

    // ---- 5) NAT 端口不可达 -------------------------------------------------
    net.HandlePortUnreachable(0);
    Net13_Probe("NAT", "HandlePortUnreachable");

    // ---- 6) 事件便捷封装 + 发包校对 + 规划回执 ------------------------------
    net.AddEvent_Generic(NetworkEventType::POWERON, 1, 1, 2, 3, 4);
    net.AddEvent_Animation(1, 5, 6, 7);
    net.AddEvent_Waypoints(1, 8);
    net.AddEvent_ProduceAbandonSuspend(1, 2, 9);
    uint8 packet[8] = {0};
    net.PreparePacket(packet, static_cast<int32>(sizeof(packet)));

    NetworkEvent planning;
    planning.Type = NetworkEventType::MEGAMISSION_F;
    planning.Frame = 0;
    planning.PlayerID = 1;
    planning.Value1 = 8;
    planning.Value2 = 0;
    planning.Value3 = 0;
    planning.Value4 = 0;
    planning.CRC = 0;
    net.RespondTo_PlanningEvent(planning);
    Net13_Probe("Event", "AddFamily/Prepare/RespondPlanning");

    // ---- 7) 网络事件队列 ---------------------------------------------------
    queue.AddEvent(NetworkEventType::IDLE, 1, 2, 3, 4);
    NetworkEvent* queued = queue.GetEvent(0);
    const int32 queuedCount = queue.GetEventCount();
    Net13_Probe("Queue", "GetEvent/GetEventCount");

    // ---- 8) 连接管理：UDPConnectionClass 为合法具体连接，可安全入表/查表 --
    UDPConnectionClass conn;
    ConnectionManager mgr;
    const int32 added = mgr.AddConnection(&conn);
    ConnectionClass* found = mgr.FindConnectionByAddress(conn.GetAddress());
    Net13_Probe("Connection", "AddConnection/FindByAddress");

    // ---- 9) Winsock 维护口：先建通道使 SelectAsync/SetBufferOptions 走真分支
    WinsockInterfaceClass sock;
    sock.Initialize();
    sock.CreateSocket(1);
    const bool asyncOn = sock.SelectAsync();
    const bool buffered = sock.SetBufferOptions(-1);
    sock.CloseSockets();
    const bool asyncOff = sock.SelectAsync();
    Net13_Probe("Winsock", "BufferOptions/CloseSockets/SelectAsync");

    std::fprintf(stderr,
        "[NET13] done houseOwner=%d chat=%d running=%d ahead=%d crc=%d "
        "desync=%d queued=%d/%d added=%d found=%d async=%d/%d buf=%d\n",
        houseOwner, chat != nullptr ? 1 : 0, running ? 1 : 0, ahead, crcBefore,
        desync ? 1 : 0, queued != nullptr ? 1 : 0, queuedCount, added,
        found != nullptr ? 1 : 0, asyncOn ? 1 : 0, asyncOff ? 1 : 0,
        buffered ? 1 : 0);
}
OPENYR_SMOKE_REGISTER(Net13_Smoke)
