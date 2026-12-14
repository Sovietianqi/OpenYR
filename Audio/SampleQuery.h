#pragma once

#include "../Core/Definitions.h"
#include "../Core/Macros.h"
#include "../Core/Memory.h"

// ------------------------------------------------------------------------
// Audio_GetSampleInformation（asm 0x401623）回填的采样描述块。原版缓冲区
// 是 7 个 DWORD，+0x14 保留；字段语义按 asm 的写入偏移命名。
// ------------------------------------------------------------------------
struct AudioSampleInformation {
    int32 StructSize;      // +0x00，原版恒填 4
    int32 Stereo;          // +0x04，flags & 8
    int32 SampleRate;      // +0x08，索引条目 +0x18
    int32 Channels;        // +0x0C，flags & 1 ? 2 : 1
    int32 BytesPerSample;  // +0x10，flag 8/4 决定 2 或 1
    int32 Reserved;        // +0x14
    int32 DataSize;        // +0x18，索引条目 +0x20
};

// ------------------------------------------------------------------------
// 根据游戏行为，可知采样查询面按名字与索引两条通道取样本元数据。
// 本类只是 audio.idx / audio.bag 的受控查询门面：结果一律来自真实索引表
// 与采样库切片，没有缓存的元数据。
// ------------------------------------------------------------------------
class SampleQuery {
public:
    static int32 FindSampleIndex(const char* pName);
    static bool GetSampleInformation(int32 index, AudioSampleInformation* pInfo);
    static bool ReadCurrentSampleData(int32 index, void* pBuffer, int32 size);
    static int32 GetSampleSize(int32 index);
    static const char* GetSampleName(int32 index);

    // 探针：各入口的累计调用次数（只增，不受门控影响；默认路径没人调）。
    static int32 GetFindIndexCallCount();
    static int32 GetInfoCallCount();
    static int32 GetReadCallCount();
    static int32 GetSizeCallCount();
};
