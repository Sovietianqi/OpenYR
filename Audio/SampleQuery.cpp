#include "SampleQuery.h"
#include "Audio.h"
#include "AudioSampleBank.h"
#include "AudFile.h"

#include <cstring>

namespace {

// 探针计数：每个入口进入时加一，便于 smoke 证明函数体真的执行。
int32 g_FindIndexCalls = 0;
int32 g_InfoCalls      = 0;
int32 g_ReadCalls      = 0;
int32 g_SizeCalls      = 0;

uint16 LE16(const uint8* p)
{
    return static_cast<uint16>(static_cast<uint16>(p[0]) |
                               (static_cast<uint16>(p[1]) << 8));
}

uint32 LE32(const uint8* p)
{
    return static_cast<uint32>(p[0]) |
           (static_cast<uint32>(p[1]) << 8) |
           (static_cast<uint32>(p[2]) << 16) |
           (static_cast<uint32>(p[3]) << 24);
}

bool IsRiffHeader(const uint8* p, uint32 bytes)
{
    return bytes >= 44 && p[0] == 'R' && p[1] == 'I' &&
           p[2] == 'F' && p[3] == 'F';
}

} // namespace

int32 SampleQuery::GetFindIndexCallCount() { return g_FindIndexCalls; }
int32 SampleQuery::GetInfoCallCount()      { return g_InfoCalls; }
int32 SampleQuery::GetReadCallCount()      { return g_ReadCalls; }
int32 SampleQuery::GetSizeCallCount()      { return g_SizeCalls; }

// asm: Audio_FindSampleIndex（0x40152C）对 0x24 定长表做 strcmpi 二分，
// 命中算下标，未命中 -1。本树同一张表由 AudioIndexTable 持有。
int32 SampleQuery::FindSampleIndex(const char* pName)
{
    ++g_FindIndexCalls;
    return Audio_FindSampleIndex(pName);
}

// asm: Audio_GetSampleInformation（0x401623）按索引从索引条目回填 7 个
// DWORD 的描述块。本树的 audio.idx 条目只有名字+偏移，采样率/声道/位深
// 必须从 bag 里的真实样本头取；拿不到样本就返回 false，不编造元数据。
bool SampleQuery::GetSampleInformation(int32 index, AudioSampleInformation* pInfo)
{
    ++g_InfoCalls;
    if (index < 0 || pInfo == nullptr)
        return false;

    uint32 bytes = 0;
    const uint8* p = AudioSampleBank::Instance().GetByIndex(index, &bytes);
    if (p == nullptr || bytes == 0)
        return false;

    std::memset(pInfo, 0, sizeof(*pInfo));
    pInfo->StructSize = 4;
    pInfo->DataSize   = static_cast<int32>(bytes);

    int32 rate = 22050;   // asm 中无法识别格式时的裸数据默认值
    int32 channels = 1;
    int32 bits = 16;

    if (IsRiffHeader(p, bytes))
    {
        // asm: WAV fmt 块的 channel / sampleRate / bitsPerSample 偏移。
        channels = LE16(p + 22);
        rate     = static_cast<int32>(LE32(p + 24));
        bits     = LE16(p + 34);
    }
    else if (Is_AUD_Data(p, static_cast<int32>(bytes)))
    {
        // AudFile.h 的 12 字节头：+0 采样率、+10 flags(bit0 立体声 / bit1 16 位)。
        rate     = LE16(p);
        channels = (p[10] & 1) ? 2 : 1;
        bits     = (p[10] & 2) ? 16 : 8;
    }

    if (rate <= 0)     rate = 22050;
    if (channels < 1)  channels = 1;
    if (bits != 8 && bits != 16) bits = 16;

    pInfo->SampleRate     = rate;
    pInfo->Channels       = channels;
    pInfo->BytesPerSample = bits / 8;
    pInfo->Stereo         = (channels >= 2) ? 1 : 0;
    return true;
}

// asm: Audio_ReadCurrentSampleData（0x4018BE）——从当前样本读请求字节，
// 返回实际读到的长度；本树的"当前样本"就是采样库按索引切出的那一段。
// 读不到（库未挂载/下标越界）返回 0，不假报成功。
bool SampleQuery::ReadCurrentSampleData(int32 index, void* pBuffer, int32 size)
{
    ++g_ReadCalls;
    if (pBuffer == nullptr || size <= 0)
        return false;

    const int32 available = GetSampleSize(index);
    if (available <= 0)
        return false;

    uint32 bytes = 0;
    const uint8* p = AudioSampleBank::Instance().GetByIndex(index, &bytes);
    if (p == nullptr || bytes == 0)
        return false;

    const int32 n = (size < available) ? size : available;
    std::memcpy(pBuffer, p, static_cast<size_t>(n));
    return n == size;
}

// asm: Audio_GetSampleSize（0x4015E1）——索引条目里记录的样本字节数；
// 越界返回 0。本树对应采样库切片的真实长度，缺失返回 -1 以便区分。
int32 SampleQuery::GetSampleSize(int32 index)
{
    ++g_SizeCalls;
    if (index < 0)
        return -1;

    uint32 bytes = 0;
    if (AudioSampleBank::Instance().GetByIndex(index, &bytes) == nullptr || bytes == 0)
        return -1;
    return static_cast<int32>(bytes);
}

// asm: Audio_GetSampleName（0x40155C）——越界返回 "Invalid"。
const char* SampleQuery::GetSampleName(int32 index)
{
    if (g_pAudioIndexTable != nullptr)
        return g_pAudioIndexTable->GetName(index);

    const char* name = AudioSampleBank::Instance().GetName(index);
    return (name != nullptr && name[0] != '\0') ? name : "Invalid";
}
