// wp11/audio —— 第十一轮「孤儿函数接回真实链路」受控场景。
//
// 这里把 Audio/ 下「函数体存在、真实链路零调用」的函数按功能族接回真实语义：
//   * Audio.cpp      : AudioStream / AudioIndexTable 析构、AudioManager 关机链
//   * VocClass.cpp   : VocClass 析构/流式开关/元数据查询、VocManager 批量控制
//                      与析构、声音名注册表、静态音效实例链表与存档
//   * VoxClass.cpp   : 队列停止、语音开关/阵营/当前条目/后端回调、VoxClass 析构
//
// 全部逻辑收在 OPENYR_AU11_SMOKE=1 的一次性门控里；默认路径零副作用、零输出。
#include "Audio.h"
#include "VocClass.h"
#include "VoxClass.h"

#include <Core/SmokeRegistry.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

namespace {

bool Au11Active()
{
    static const bool s_Active = []() -> bool {
        const char* p = std::getenv("OPENYR_AU11_SMOKE");
        return p != nullptr && p[0] == '1';
    }();
    return s_Active;
}

void Au11Probe(const char* pFormat, ...)
{
    if (!Au11Active())
        return;
    std::fputs("[AU11] ", stderr);
    va_list args;
    va_start(args, pFormat);
    std::vfprintf(stderr, pFormat, args);
    va_end(args);
    std::fputc('\n', stderr);
}

// VoxClass 的音频后端替身：真实接住一次 EVA 样本投递，返回 true 表示已开播。
bool Au11VoiceBackend(const char* pFileName)
{
    Au11Probe("voice backend file=%s", pFileName != nullptr ? pFileName : "<null>");
    return true;
}

// VocClass::SaveData 的 IStream 替身：累计写入次数与字节数。
class Au11SaveStream : public VocSaveStream
{
public:
    bool Write(const void* pData, int32 length) override
    {
        if (pData == nullptr || length <= 0)
            return false;
        ++Writes;
        Bytes += length;
        return true;
    }

    int32 Writes = 0;
    int32 Bytes  = 0;
};

} // namespace

static void Au11_Smoke()
{
    if (!Au11Active())
        return;
    static bool s_done = false;
    if (s_done)
        return;
    s_done = true;

    // ── 族 1：Audio.cpp ───────────────────────────────────────────────────
    // AudioStream 析构：真实停线程、停播并清空挂着的缓冲队列。
    {
        alignas(AudioStream) unsigned char storage[sizeof(AudioStream)];
        AudioStream* pStream = ::new (storage) AudioStream();
        uint8* pcm = static_cast<uint8*>(YRMemory::Allocate(16));
        if (pcm != nullptr) {
            std::memset(pcm, 0, 16);
            pStream->EnqueueBuffer(new AudioMiniBuffer(pcm, 16));
        }
        Au11Probe("stream queued=%u", pStream->GetBufferedCount());
        pStream->~AudioStream();
        Au11Probe("stream dtor done");
    }

    // AudioIndexTable 析构：真实 Clear() 释放索引项。
    {
        alignas(AudioIndexTable) unsigned char storage[sizeof(AudioIndexTable)];
        AudioIndexTable* pTable = ::new (storage) AudioIndexTable();
        Au11Probe("index loaded=%d find=%d",
                  pTable->IsLoaded() ? 1 : 0,
                  static_cast<int>(pTable->FindIndex("AU11")));
        pTable->~AudioIndexTable();
        Au11Probe("index dtor done");
    }

    // AudioManager 关机链：独立实例构造 → 显式析构 → 归还内存。
    AudioManager::Au11_ExerciseLifecycle();
    Au11Probe("manager lifecycle done");

    // ── 族 2：VocClass 本体 ───────────────────────────────────────────────
    // SetStreaming 分配 16KB 流式缓冲；析构经 Unload() 释放。
    {
        alignas(VocClass) unsigned char storage[sizeof(VocClass)];
        VocClass* pVoc = ::new (storage) VocClass();
        pVoc->SetStreaming(true);
        const bool was3D = pVoc->Is3DVoc();
        pVoc->Set3D(true);
        const bool now3D = pVoc->Is3DVoc();
        Au11Probe("voc rate=%d ch=%d bits=%d dur=%d freq=%d loaded=%d playing=%d 3d=%d->%d",
                  pVoc->GetSampleRate(), pVoc->GetChannels(), pVoc->GetBitsPerSample(),
                  pVoc->GetDuration(), pVoc->GetFrequency(),
                  pVoc->IsLoadedVoc() ? 1 : 0, pVoc->IsPlayingVoc() ? 1 : 0,
                  was3D ? 1 : 0, now3D ? 1 : 0);
        pVoc->~VocClass();
        Au11Probe("voc dtor done");
    }

    // ── 族 3：VocManagerClass 批量控制 ────────────────────────────────────
    {
        VocManagerClass mgr;
        mgr.SetGlobalVolume(8192);
        mgr.SetAmbientVolume(4096);
        mgr.SetMute(false);
        mgr.SetListenerPosition(11, 22, 33);
        mgr.Set3DSettings(1.0f, 1.5f, 2.0f);
        mgr.PauseAll();
        mgr.ResumeAll();
        Au11Probe("mgr global=%d ambient=%d mute=%d listener=(%d,%d,%d) "
                  "doppler=%.2f rolloff=%.2f dist=%.2f ch0voc=%p",
                  mgr.GlobalVolume, mgr.AmbientVolume, mgr.GlobalMute ? 1 : 0,
                  mgr.ListenerPosition.X, mgr.ListenerPosition.Y, mgr.ListenerPosition.Z,
                  mgr.DopplerScale, mgr.RolloffScale, mgr.DistanceFactor,
                  static_cast<void*>(mgr.GetChannelVoc(0)));
    }
    {
        alignas(VocManagerClass) unsigned char storage[sizeof(VocManagerClass)];
        VocManagerClass* pMgr = ::new (storage) VocManagerClass();
        pMgr->~VocManagerClass();
        Au11Probe("mgr dtor done");
    }

    // ── 族 4：声音名注册表 / 音效总开关 ───────────────────────────────────
    // 先把既有注册表完整备份，场景结束后逐名恢复，默认链路状态不变。
    {
        const int32 oldCount = VocClass::GetSoundCount();
        char saved[64][64];
        int32 savedCount = 0;
        for (int32 i = 0; i < oldCount && savedCount < 64; ++i) {
            const char* pName = VocClass::GetSoundName(i);
            if (pName != nullptr && pName[0] != '\0')
                std::snprintf(saved[savedCount++], sizeof(saved[0]), "%s", pName);
        }

        const int32 added = VocClass::RegisterSoundName("AU11SAVE");
        Au11Probe("sound register idx=%d name=%s", added, VocClass::FindNameByIndex(added));
        Au11Probe("sound find=%s addIndex=%d",
                  VocClass::FindSound("AU11SAVE") != nullptr ? "yes" : "no",
                  VocClass::AddSampleIndex(added));

        VocClass::ClearSoundRegistry();
        for (int32 i = 0; i < savedCount; ++i)
            VocClass::RegisterSoundName(saved[i]);
        Au11Probe("sound registry restored count=%d", VocClass::GetSoundCount());

        const bool oldFx = VocClass::Get_Sound_Effect_Enabled();
        VocClass::Set_Sound_Effect_Enabled(false);
        Au11Probe("sound effect now=%d", VocClass::Get_Sound_Effect_Enabled() ? 1 : 0);
        VocClass::Set_Sound_Effect_Enabled(oldFx);
    }

    // ── 族 5：静态音效实例链表 + SaveData ─────────────────────────────────
    {
        const int32 oldCount = VocClass::GetInstanceCount();
        const int32 oldPeak  = VocClass::GetInstancePeak();

        VocInstance* pInst = VocClass::AllocInstance();
        if (pInst != nullptr) {
            const char* pName = VocClass::GetSoundName(0);
            const bool needRegister = (pName == nullptr || pName[0] == '\0');
            if (needRegister) {
                VocClass::RegisterSoundName("AU11INST");
                pName = VocClass::GetSoundName(VocClass::GetSoundCount() - 1);
            }
            SoundDefinition def;
            def.SetName(pName != nullptr ? pName : "");
            pInst->Owner = &def;
            pInst->Position = CoordStruct(11, 22, 33);
            VocClass::AddInstanceToNewest(pInst);

            Au11SaveStream sink;
            const bool saved = VocClass::SaveData(&sink);
            Au11Probe("instances count=%d->%d peak=%d save=%d writes=%d bytes=%d",
                      oldCount, VocClass::GetInstanceCount(), oldPeak,
                      saved ? 1 : 0, sink.Writes, sink.Bytes);

            VocClass::RemoveInstanceFromList(pInst);
            VocClass::FreeInstance(pInst);
            if (needRegister)
                VocClass::ClearSoundRegistry();
        } else {
            Au11Probe("instance alloc failed count=%d peak=%d", oldCount, oldPeak);
        }

        // 链表前驱查询：按原版 __fastcall 语义直接把节点当作 VocClass 头部。
        VocClassHeader head;
        VocClassHeader node;
        head.NearLink = &node; head.FarLink = &node;
        node.NearLink = &head; node.FarLink = &head;
        VocClassHeader* pPrevNode = reinterpret_cast<VocClass*>(&node)->GetPreviousFromList();
        VocClassHeader* pPrevHead = reinterpret_cast<VocClass*>(&head)->GetPreviousFromHeadEntry();
        Au11Probe("link prevNode=%d prevHead=%d",
                  pPrevNode == &head ? 1 : 0, pPrevHead == &node ? 1 : 0);
    }

    // ── 族 6：VoxClass EVA 队列 ───────────────────────────────────────────
    {
        const bool oldSpeech = VoxClass::Get_Speech_Enabled();
        const int32 oldSide  = VoxClass::Get_Voice_Side();
        VoxClass* oldCurrent = VoxClass::Get_Current();

        VoxClass::Set_Voice_Backend(&Au11VoiceBackend);
        VoxClass::Set_Speech_Enabled(true);
        VoxClass::Set_Voice_Side(2);
        Au11Probe("vox speech=%d side=%d current=%p",
                  VoxClass::Get_Speech_Enabled() ? 1 : 0,
                  VoxClass::Get_Voice_Side(),
                  static_cast<void*>(VoxClass::Get_Current()));

        const bool hadArray = (VoxClass::Array != nullptr);
        if (VoxClass::Array == nullptr)
            VoxClass::Array = new DynamicVectorClass<VoxClass*>();

        const int32 base = VoxClass::Array->Count;
        VoxClass* pA = new VoxClass();
        VoxClass* pB = new VoxClass();
        std::strncpy(pA->ID, "AU11A", sizeof(pA->ID));
        std::strncpy(pB->ID, "AU11B", sizeof(pB->ID));
        std::strncpy(pA->Allied, "AU11A", sizeof(pA->Allied));
        std::strncpy(pB->Allied, "AU11B", sizeof(pB->Allied));
        VoxClass::Array->Add(pA);
        VoxClass::Array->Add(pB);

        // 同一帧内两条都进队；StopIndex 真实摘掉挂着的队列节点。
        Au11Probe("vox before playA");
        VoxClass::PlayFromIndex(base, -1, -1);
        Au11Probe("vox after playA");
        VoxClass::StopIndex(base);
        Au11Probe("vox after stopA");
        VoxClass::PlayFromIndex(base + 1, -1, -1);
        Au11Probe("vox after playB");
        VoxClass::StopIndex(base + 1);
        Au11Probe("vox after stopB");

        // 只移除本场景新建的两条，不动 GameInit 铺好的 DialogList。
        VoxClass::Array->Remove(base + 1);
        VoxClass::Array->Remove(base);
        delete pA;
        delete pB;
        if (!hadArray) {
            delete VoxClass::Array;
            VoxClass::Array = nullptr;
        }

        VoxClass::Set_Speech_Enabled(oldSpeech);
        VoxClass::Set_Voice_Side(oldSide);
        VoxClass::Set_Voice_Backend(nullptr);
        Au11Probe("vox stop done current=%p restored (%p)",
                  static_cast<void*>(VoxClass::Get_Current()),
                  static_cast<void*>(oldCurrent));
    }

    // VoxClass 析构（空体但真实执行）。
    {
        alignas(VoxClass) unsigned char storage[sizeof(VoxClass)];
        VoxClass* pVox = ::new (storage) VoxClass();
        pVox->~VoxClass();
        Au11Probe("vox dtor done");
    }

    Au11Probe("scenario complete");
}

OPENYR_SMOKE_REGISTER(Au11_Smoke)
