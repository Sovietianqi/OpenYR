// ============================================================================
// NET16 受控 smoke（wp16：网络事件同步语义深化）
//
// 验证 NetworkingClass::PreparePacket 按 asm 0x637DF0 的真实语义工作：
//   正例 packet[0]==ev_MEGAMISSION(4, 1-based) -> 写入事件队列；
//   负例其它类型 / 短包 -> 不入队。
// 单独成 TU，CMake GLOB 自动编入 gamerecon，由 OpenYRSmoke::RunAll() 每帧
// 驱动；env 开关 + 一次性 s_done 门控，默认路径零输出、零副作用。
// ============================================================================
#include "Networking.h"
#include <Core/SmokeRegistry.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

static void Net16_Smoke()
{
    if (std::getenv("OPENYR_NET16_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    NetworkingClass net;

    // asm: 112 字节按值包；[0] 为 1-based 事件码，[2] 为 PlayerID。
    uint8 packet[0x70] = {0};
    packet[0x00] = 4;               // ev_MEGAMISSION
    packet[0x02] = 3;               // PlayerID
    const int32 frame = 42;
    const int32 token = 77;
    std::memcpy(packet + 0x03, &frame, sizeof(frame));
    std::memcpy(packet + 0x07, &token, sizeof(token));

    const int32 before = net.EventQueue.GetCount();
    net.PreparePacket(packet, static_cast<int32>(sizeof(packet)));
    const int32 after = net.EventQueue.GetCount();

    // 负例：非 ev_MEGAMISSION 不得入队。
    packet[0x00] = 1;               // ev_POWERON
    net.PreparePacket(packet, static_cast<int32>(sizeof(packet)));
    const int32 afterNeg = net.EventQueue.GetCount();

    // 负例：短包（低于按值 0x70 字节）直接忽略。
    net.PreparePacket(packet, 8);
    const int32 afterShort = net.EventQueue.GetCount();

    const NetworkEvent* queued =
        net.EventQueue.GetCount() > 0 ? &net.EventQueue[0] : nullptr;
    std::fprintf(stderr,
        "[NET16] PreparePacket before=%d after=%d neg=%d short=%d "
        "type=%d player=%d token=%d crc=%08X\n",
        before, after, afterNeg, afterShort,
        queued ? static_cast<int>(queued->Type) : -1,
        queued ? queued->PlayerID : -1,
        queued ? queued->Value1 : -1,
        queued ? queued->CRC : 0u);
}
OPENYR_SMOKE_REGISTER(Net16_Smoke)
