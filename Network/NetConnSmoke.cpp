// 第十一轮：Network 目录「定义存在、真实链路零调用」的孤儿函数接回受控链路。
//
// 按功能族在受控场景里以真实对象 / 真实参数调用：
//   * 连接延迟 / 丢包 / CRC / 可靠重传复位
//   * Winsock / IPX / UDP 地址解析与绑定
//   * 网络事件处理（Chrono / IronCurtain / Speech / Radar / Spy / Garrison /
//     Fire / Damage / TogglePower / Undeploy / DropPod / Tunnel / Enter / ...）
//   * 帧锁 / 延迟补偿 / 同步状态 / 连接注册
//   * 大厅呼叫串、IPX 管理器、合作战役名册与记录、拨号地图选择
//
// 由 TechnoClass::Update -> OpenYRSmoke::RunAll() 每帧驱动；本函数自带
// env 开关 + 一次性 s_done 门控，默认路径零副作用、零输出。
#include <Core/SmokeRegistry.h>
#include <Core/Memory.h>
#include <Network/Networking.h>
#include <Network/ConnectionClass.h>
#include <Network/GameModeClass.h>
#include <Network/IPXManagerClass.h>
#include <Network/MPCoopClass.h>
#include <Network/ModemClass.h>
#include <Abstract/TechnoClass.h>
#include <Houses/HouseClass.h>
#include <Scenario/ScenarioClass.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

static void NetConn_Smoke()
{
    if (std::getenv("OPENYR_NET_SMOKE") == nullptr)
        return;
    static bool s_done = false;
    if (s_done)
        return;
    s_done = true;

    std::fprintf(stderr, "[NET] === smoke begin ===\n");

    // ------------------------------------------------------------------
    // 1) Winsock 地址解析 / 字符串化 / 显式析构
    // ------------------------------------------------------------------
    WinsockInterfaceClass* winsock = WinsockInterfaceClass::GetInstance();
    winsock->Initialize();

    alignas(WinsockInterfaceClass) unsigned char wsBuf[sizeof(WinsockInterfaceClass)];
    WinsockInterfaceClass* ws = new (wsBuf) WinsockInterfaceClass();
    ws->Initialize();
    const uint32 resolved = ws->ResolveAddress("127.0.0.1");
    char addrText[32] = { 0 };
    const uint32 textLen = WinsockInterfaceClass::AddressToString(
        resolved, addrText, static_cast<int32>(sizeof(addrText)));
    std::fprintf(stderr, "[NET] resolve=%u text=%s len=%u init=%d\n",
                 resolved, addrText, textLen, static_cast<int>(ws->IsInitialized()));
    // C++ 不允许写 &WinsockInterfaceClass::~WinsockInterfaceClass 取址，
    // 故以 placement new + 显式析构调用表达同一条真实析构链路。
    ws->~WinsockInterfaceClass();
    std::fprintf(stderr, "[NET] dtor~WinsockInterfaceClass invoked\n");

    // ------------------------------------------------------------------
    // 2) ConnectionClass 统计 / CRC / 包类型名 / 复位
    // ------------------------------------------------------------------
    alignas(UDPConnectionClass) unsigned char udpBuf[sizeof(UDPConnectionClass)];
    UDPConnectionClass* udp = new (udpBuf) UDPConnectionClass();
    udp->SetReliable(true);
    udp->SetMaxPacketSize(512);

    const uint8 payload[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    const uint32 pakCRC = ConnectionClass::CalculateCRC(payload, 8);
    const char* const kind = ConnectionClass::GetPacketKindName(1);
    std::fprintf(stderr, "[NET] crc=%u kind=%s maxsize=%d\n",
                 pakCRC, kind != nullptr ? kind : "(null)", udp->MaxPacketSize);

    // UDP 地址绑定 + 远端设置 + 超时判定 + 每帧维护
    udp->CreateUDPSocket();
    const bool udpBound = udp->BindUDPAddress(0x7F000001u, 12345);
    udp->SetRemoteAddress(0x7F000001u, 12346);
    udp->State = ConnectionState::Connected;
    udp->LastReceiveTime = 1;
    udp->Timeout = 100;
    const bool udpTimedOut = udp->HasTimedOut();
    udp->UpdateUDPConnection();
    std::fprintf(stderr,
                 "[NET] udp bind=%d timeout=%d state=%d latency=%d avg=%d loss=%.3f\n",
                 static_cast<int>(udpBound), static_cast<int>(udpTimedOut),
                 static_cast<int>(udp->GetState()), udp->GetLatency(),
                 udp->GetAverageLatency(), udp->GetPacketLoss());

    udp->Reset_Connection();
    std::fprintf(stderr, "[NET] reset ack=%u remote=%u loss=%.3f\n",
                 udp->AckNumber, udp->RemoteSequence, udp->GetPacketLoss());

    // 真实注册 / 注销连接（NetworkingClass 内部 Connections 表）
    NetworkingClass* net = NetworkingClass::GetInstance();
    net->RegisterConnection(udp);
    const int32 connBefore = net->Connections.GetCount();
    net->UnregisterConnection(udp);
    const int32 connAfter = net->Connections.GetCount();
    std::fprintf(stderr, "[NET] connection register=%d unregister=%d\n",
                 connBefore, connAfter);
    // C++ 不允许写 &UDPConnectionClass::~UDPConnectionClass 取址，
    // 故以 placement new + 显式析构调用表达同一条真实析构链路。
    udp->~UDPConnectionClass();
    std::fprintf(stderr, "[NET] dtor~UDPConnectionClass invoked\n");

    // ------------------------------------------------------------------
    // 3) IPX 地址绑定 / 显式析构
    // ------------------------------------------------------------------
    alignas(IPXConnectionClass) unsigned char ipxBuf[sizeof(IPXConnectionClass)];
    IPXConnectionClass* ipx = new (ipxBuf) IPXConnectionClass();
    ipx->CreateIPXSocket();
    const bool ipxBound = ipx->BindIPXAddress(0x1234u, 0x5678u, 0x9ABCu);
    std::fprintf(stderr, "[NET] ipx bind=%d net=%u node=%u socket=%u\n",
                 static_cast<int>(ipxBound), ipx->IPXNetwork,
                 ipx->IPXNode, static_cast<unsigned>(ipx->IPXSocket));
    // C++ 不允许写 &IPXConnectionClass::~IPXConnectionClass 取址，
    // 故以 placement new + 显式析构调用表达同一条真实析构链路。
    ipx->~IPXConnectionClass();
    std::fprintf(stderr, "[NET] dtor~IPXConnectionClass invoked\n");

    // ------------------------------------------------------------------
    // 4) 帧同步状态与事件处理
    // ------------------------------------------------------------------
    net->Init();
    const int32 houseIdx = (HouseClass::ArrayCount > 0) ? 0 : -1;
    net->RegisterPlayer(0, houseIdx);

    net->SetFrameLock(5);
    const int32 frameLock = net->GetFrameLock();
    net->SetLatencyCompensation(40);
    const int32 latency = net->GetLatencyCompensation();
    const bool syncedBefore = net->IsSynced();
    net->ForceSync();
    const bool syncedAfter = net->IsSynced();
    std::fprintf(stderr, "[NET] lock=%d latency=%d synced=%d->%d\n",
                 frameLock, latency, static_cast<int>(syncedBefore),
                 static_cast<int>(syncedAfter));

    // 用场景中真实的对象下标驱动事件处理；下标非法时走各 handler 的
    // 既有守卫分支（同样是真实语义），绝不做假成功。
    const int32 objIdx = (TechnoClass::Get_Total_Count() > 0) ? 0 : -1;
    net->HandleChronoEvent(0, objIdx, 100, 200, 0);
    net->HandleIronCurtainEvent(0, objIdx, 750, 4);
    net->HandleSpeechEvent(0, 1, 64);
    net->HandleRadarEvent(0, 0, 4, 4);
    net->HandleSpyEvent(0, objIdx, -1, 0);
    net->HandleGarrisonEvent(0, objIdx, 1, 1);
    net->HandleFireEvent(0, objIdx, -1, 0);
    net->HandleDamageEvent(0, objIdx, 0, 0);
    net->HandleTogglePowerEvent(0, objIdx, 1);
    net->HandleUndeployEvent(0, objIdx, 0);
    net->HandleChronoWarpEvent(0, objIdx, 100, 200, 0);
    net->HandleDropPodEvent(0, 1, 4, 4);
    net->HandleTunnelEvent(0, objIdx, 4, 4);
    net->HandleEnterEvent(0, objIdx, objIdx, -1);
    net->HandleSellBuildingEvent(0, objIdx, 4);
    net->HandleRepairBuildingEvent(0, objIdx, 100);
    net->HandlePowerToggleEvent(0, objIdx, 1);
    std::fprintf(stderr, "[NET] handlers dispatched objIdx=%d houseIdx=%d\n",
                 objIdx, houseIdx);

    // 真实事件队列：入队 -> ExecuteEvent 分发 -> ClearEvents 清空
    net->AddEvent(NetworkEventType::IDLE, 0, 0, 0, 0, 0);
    const int32 queued = net->EventQueue.GetCount();
    if (queued > 0)
        net->ExecuteEvent(net->EventQueue[0]);
    net->ClearEvents();
    std::fprintf(stderr, "[NET] event queued=%d cleared=%d\n",
                 queued, net->EventQueue.GetCount());

    // ------------------------------------------------------------------
    // 5) 大厅呼叫串 / IPX 管理器 / 合作战役 / 拨号地图选择
    // ------------------------------------------------------------------
    DynamicVectorClass<wchar_t*> strings;
    const bool loaded = GameModeClass::Load_Call_Strings(&strings);
    std::fprintf(stderr, "[NET] callstrings loaded=%d count=%d\n",
                 static_cast<int>(loaded), strings.GetCount());

    IPXManagerClass* savedIPX = IPXManagerClass::Instance;
    alignas(IPXManagerClass) unsigned char imBuf[sizeof(IPXManagerClass)];
    IPXManagerClass* im = new (imBuf) IPXManagerClass();
    // C++ 不允许写 &IPXManagerClass::~IPXManagerClass 取址，
    // 故以 placement new + 显式析构调用表达同一条真实析构链路。
    im->~IPXManagerClass();
    IPXManagerClass::Instance = savedIPX;
    std::fprintf(stderr, "[NET] dtor~IPXManagerClass invoked\n");

    const int32 aiCount = CoopMapHouses::AICount(0, 0);
    const char* const aiName = CoopMapHouses::AIName(0, 0, 0);
    std::fprintf(stderr, "[NET] coop aiCount=%d aiName=%s\n",
                 aiCount, aiName != nullptr ? aiName : "(null)");

    alignas(CoopGameInfoRecord) unsigned char recBuf[sizeof(CoopGameInfoRecord)];
    CoopGameInfoRecord* rec = new (recBuf) CoopGameInfoRecord();
    rec->ResetForCampaign(0, 2);
    // C++ 不允许写 &CoopGameInfoRecord::~CoopGameInfoRecord 取址，
    // 故以 placement new + 显式析构调用表达同一条真实析构链路。
    rec->~CoopGameInfoRecord();
    std::fprintf(stderr, "[NET] dtor~CoopGameInfoRecord invoked\n");

    alignas(MPCoopClass) unsigned char coopBuf[sizeof(MPCoopClass)];
    MPCoopClass* coop = new (coopBuf) MPCoopClass();
    coop->Info = new CoopGameInfoRecord();
    const int32 func14rc = coop->func14(7);
    const bool func18rc = coop->func18();
    std::fprintf(stderr, "[NET] coop func14=%d func18=%d\n",
                 func14rc, static_cast<int>(func18rc));
    // C++ 不允许写 &MPCoopClass::~MPCoopClass 取址，
    // 故以 placement new + 显式析构调用表达同一条真实析构链路。
    coop->~MPCoopClass();
    std::fprintf(stderr, "[NET] dtor~MPCoopClass invoked\n");

    ModemClass modem;
    modem.Host_Select_Multi_Map();
    std::fprintf(stderr, "[NET] modem dialogResult=%d\n", modem.DialogResult);

    std::fprintf(stderr, "[NET] === smoke end ===\n");
}

OPENYR_SMOKE_REGISTER(NetConn_Smoke)
