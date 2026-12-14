#include "Audio.h"
#include "Audio9Smoke.h"
#include "AudioMixer.h"
#include "AudioSampleBank.h"
#include "ThemeClass.h"
#include "VocClass.h"
#include "IO/CCFileClass.h"
#include "IO/FileSystem.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <string>
#include <vector>
#include <new>

// ============================================================================
// WAV FourCC helpers
// ============================================================================

namespace {
    constexpr uint32 FourCC_RIFF = 0x46464952; // "RIFF"
    constexpr uint32 FourCC_WAVE = 0x45564157; // "WAVE"
    constexpr uint32 FourCC_fmt  = 0x20746D66; // "fmt "
    constexpr uint32 FourCC_data = 0x61746164; // "data"

    FORCEINLINE uint32 MakeFourCC(const char* s) {
        return static_cast<uint32>(s[0]) |
               (static_cast<uint32>(s[1]) << 8) |
               (static_cast<uint32>(s[2]) << 16) |
               (static_cast<uint32>(s[3]) << 24);
    }
}

// ============================================================================
// AudioBase
// ============================================================================

AudioBase::AudioBase() :
    SampleRate(22050),
    BitsPerSample(16),
    NumChannels(1),
    Volume(1.0f),
    Panning(0x2000),
    Muted(false)
{}

AudioBase::~AudioBase() {}

void AudioBase::SetVolume(float vol) {
    Volume = (vol < 0.0f) ? 0.0f : ((vol > 1.0f) ? 1.0f : vol);
}

void AudioBase::SetPanning(int32 pan) {
    Panning = (pan < 0) ? 0 : ((pan > 0x4000) ? 0x4000 : pan);
}

void AudioBase::SetMute(bool mute) {
    Muted = mute;
}

// ============================================================================
// AudioSample
// ============================================================================

AudioSample::AudioSample() :
    SampleData(nullptr),
    DataSize(0),
    CurrentPosition(0),
    Looping(false),
    Pitch(1.0f),
    Playing(false),
    Paused(false)
{
    SampleRate = 22050;
    BitsPerSample = 16;
    NumChannels = 1;
}

AudioSample::AudioSample(const AudioSampleData& sampleData) :
    SampleData(nullptr),
    DataSize(0),
    CurrentPosition(0),
    Looping(false),
    Pitch(1.0f),
    Playing(false),
    Paused(false)
{
    LoadFromMemory(sampleData);
}

AudioSample::~AudioSample() {
    Release();
}

bool AudioSample::LoadFromMemory(const AudioSampleData& sampleData) {
    Release();

    if (!sampleData.Data || sampleData.DataSize == 0) {
        return false;
    }

    SampleRate = sampleData.SampleRate;
    BitsPerSample = sampleData.BitsPerSample;
    NumChannels = sampleData.NumChannels;

    DataSize = sampleData.DataSize;
    SampleData = static_cast<uint8*>(YRMemory::Allocate(DataSize));
    if (!SampleData) {
        return false;
    }

    std::memcpy(SampleData, sampleData.Data, DataSize);
    CurrentPosition = 0;
    return true;
}

bool AudioSample::LoadFromFile(const char* filename) {
    AudioSampleData sampleData;
    if (!Audio_ReadWAVFile(filename, &sampleData)) {
        return false;
    }

    bool result = LoadFromMemory(sampleData);
    sampleData.Release();
    return result;
}

void AudioSample::Release() {
    Stop();
    if (SampleData) {
        YRMemory::Deallocate(SampleData);
        SampleData = nullptr;
    }
    DataSize = 0;
    CurrentPosition = 0;
}

bool AudioSample::Play() {
    // Validate that sample data has been loaded.
    if (!SampleData || DataSize == 0) {
        return false;
    }

    // Validate PCM format parameters: sample rate and channel count must
    // be non-zero, and the bit depth must be a supported PCM size (8 or 16).
    if (SampleRate == 0 || NumChannels == 0) {
        return false;
    }
    if (BitsPerSample != 8 && BitsPerSample != 16) {
        return false;
    }

    // Apply volume from the Volume field, clamped to the valid [0, 1] range.
    // A muted sample still tracks its playback position but produces no output.
    if (Volume < 0.0f) {
        Volume = 0.0f;
    } else if (Volume > 1.0f) {
        Volume = 1.0f;
    }

    if (Paused) {
        // Resume from pause: preserve CurrentPosition so playback continues
        // from the point where it was interrupted rather than restarting.
        Paused = false;
        Playing = true;
        return true;
    }

    // Fresh playback: rewind to the beginning of the sample buffer.
    CurrentPosition = 0;
    Playing = true;
    Paused = false;
    return true;
}

bool AudioSample::Stop() {
    Playing = false;
    Paused = false;
    CurrentPosition = 0;
    return true;
}

bool AudioSample::Pause() {
    // Can only pause a sample that is actively playing.
    if (!Playing) {
        return false;
    }

    // Store the current playback position for resume. CurrentPosition is a
    // persistent member field; Play() checks the Paused flag on re-entry and
    // skips the rewind when resuming, so the position is preserved across
    // the pause/resume cycle. Clamp to valid bounds to guard against overrun.
    if (CurrentPosition > DataSize) {
        CurrentPosition = DataSize;
    }

    Paused = true;
    Playing = false;
    return true;
}

bool AudioSample::IsPlaying() const {
    return Playing && !Paused;
}

void AudioSample::SetLooping(bool loop) {
    Looping = loop;
}

void AudioSample::SetPitch(float pitch) {
    Pitch = (pitch < 0.25f) ? 0.25f : ((pitch > 4.0f) ? 4.0f : pitch);
}

// ============================================================================
// AudioStream
// ============================================================================

AudioStream::AudioStream() :
    BufferedSize(0),
    CurrentBufferPosition(0),
    CurrentBuffer(nullptr),
    HasStreamThread(false)
{
    Streaming.store(false);
    StreamActive.store(false);
    ShouldStop.store(false);
    SampleRate = 22050;
    BitsPerSample = 16;
    NumChannels = 2;
}

AudioStream::~AudioStream() {
    StopStreamThread();
    Stop();

    // Clean up remaining buffers
    std::lock_guard<std::mutex> lock(BufferMutex);
    while (!BufferQueue.empty()) {
        AudioMiniBuffer* buf = BufferQueue.front();
        BufferQueue.pop();
        if (buf) {
            buf->Release();
            delete buf;
        }
    }
    if (CurrentBuffer) {
        CurrentBuffer->Release();
        delete CurrentBuffer;
        CurrentBuffer = nullptr;
    }
}

bool AudioStream::PlayWAV(const char* filename, bool useThread) {
    AudioSampleData sampleData;
    if (!Audio_ReadWAVFile(filename, &sampleData)) {
        return false;
    }

    EnqueueSampleData(sampleData);
    // EnqueueSampleData makes its own internal copy of the data, so release
    // the temporary buffer to avoid a memory leak.
    sampleData.Release();

    if (useThread) {
        StartStreamThread();
    }

    return Play();
}

bool AudioStream::PlayFromMemory(const uint8* data, uint32 size) {
    // Validate the data pointer and size.
    if (!data || size == 0) {
        return false;
    }

    // Ensure the buffer is large enough to contain at least the RIFF header
    // plus one fmt chunk and one data chunk header.
    if (size < sizeof(RIFFHeader) + sizeof(WAVFmtChunk) + sizeof(WAVDataChunkHeader)) {
        return false;
    }

    // Parse the RIFF header to confirm this is a WAVE stream.
    const RIFFHeader* riff = reinterpret_cast<const RIFFHeader*>(data);
    if (riff->ChunkID != FourCC_RIFF || riff->Format != FourCC_WAVE) {
        return false;
    }

    AudioSampleData sampleData;
    uint32 offset = sizeof(RIFFHeader);
    uint32 dataSize = 0;
    const uint8* sampleBuf = nullptr;
    bool foundFmt = false;

    // Walk the WAV sub-chunks, extracting the fmt and data sections.
    while (offset + 8 <= size) {
        const uint32* chunkID = reinterpret_cast<const uint32*>(data + offset);
        const uint32* chunkSize = reinterpret_cast<const uint32*>(data + offset + 4);

        if (*chunkID == FourCC_fmt) {
            // Validate the fmt chunk is large enough for the standard fields
            // before reading from it.
            if (*chunkSize >= 16 && offset + sizeof(WAVFmtChunk) <= size) {
                const WAVFmtChunk* fmt = reinterpret_cast<const WAVFmtChunk*>(data + offset);
                sampleData.SampleRate = fmt->SampleRate;
                sampleData.BitsPerSample = fmt->BitsPerSample;
                sampleData.NumChannels = fmt->NumChannels;
                sampleData.BlockAlign = fmt->BlockAlign;
                sampleData.ByteRate = fmt->ByteRate;
                sampleData.BytesPerSample = fmt->BitsPerSample / 8;
                sampleData.Format = fmt->AudioFormat;
                foundFmt = true;
            }
        } else if (*chunkID == FourCC_data) {
            dataSize = *chunkSize;
            sampleBuf = data + offset + sizeof(WAVDataChunkHeader);
            // Guard against a truncated or corrupt data chunk that claims
            // more bytes than the buffer actually contains.
            if (sampleBuf + dataSize > data + size) {
                dataSize = static_cast<uint32>((data + size) - sampleBuf);
            }
        }

        // Advance past this chunk, accounting for word-alignment padding
        // (WAV chunks are padded to even byte boundaries).
        offset += 8 + *chunkSize + (*chunkSize & 1);
    }

    // Require both a valid fmt chunk and a non-empty data chunk.
    if (!foundFmt || dataSize == 0 || !sampleBuf) {
        return false;
    }

    // Validate the parsed PCM format parameters.
    if (sampleData.SampleRate == 0 || sampleData.NumChannels == 0) {
        return false;
    }
    if (sampleData.BitsPerSample != 8 && sampleData.BitsPerSample != 16) {
        return false;
    }

    // Set up the streaming buffer: copy the PCM data into an owned allocation.
    sampleData.Data = static_cast<uint8*>(YRMemory::Allocate(dataSize));
    if (!sampleData.Data) {
        return false;
    }
    std::memcpy(sampleData.Data, sampleBuf, dataSize);
    sampleData.DataSize = dataSize;

    // Enqueue the sample data into the stream buffer queue.
    // EnqueueSampleData makes its own internal copy, so release our
    // temporary buffer to avoid a memory leak.
    EnqueueSampleData(sampleData);
    sampleData.Release();

    // Start playback.
    return Play();
}

bool AudioStream::Play() {
    // Verify there is buffered audio ready to stream before starting.
    {
        std::lock_guard<std::mutex> lock(BufferMutex);
        if (BufferQueue.empty() && !CurrentBuffer) {
            // Nothing queued and no active buffer; cannot start playback.
            return false;
        }
    }

    // Start (or resume) streaming playback.
    StreamActive.store(true);
    Streaming.store(true);
    ShouldStop.store(false);
    return true;
}

bool AudioStream::Stop() {
    ShouldStop.store(true);
    Streaming.store(false);
    StreamActive.store(false);

    {
        std::lock_guard<std::mutex> lock(BufferMutex);
        while (!BufferQueue.empty()) {
            AudioMiniBuffer* buf = BufferQueue.front();
            BufferQueue.pop();
            if (buf) {
                buf->Release();
                delete buf;
            }
        }
        if (CurrentBuffer) {
            CurrentBuffer->Release();
            delete CurrentBuffer;
            CurrentBuffer = nullptr;
        }
        BufferedSize = 0;
        CurrentBufferPosition = 0;
    }

    return true;
}

bool AudioStream::Pause() {
    // Cannot pause a stream that is not active or has been stopped.
    if (!StreamActive.load() || ShouldStop.load()) {
        return false;
    }

    // Halt buffer consumption while keeping the stream alive so it can be
    // distinguished from a fully stopped stream and resumed later.
    // CurrentBuffer and CurrentBufferPosition are left untouched so that
    // playback resumes seamlessly from the paused point.
    Streaming.store(false);
    return true;
}

bool AudioStream::IsPlaying() const {
    return Streaming.load() && !ShouldStop.load();
}

void AudioStream::EnqueueBuffer(AudioMiniBuffer* buffer) {
    if (!buffer || !buffer->IsValid) return;

    std::lock_guard<std::mutex> lock(BufferMutex);
    BufferQueue.push(buffer);
    BufferedSize += buffer->Size;
}

void AudioStream::EnqueueSampleData(const AudioSampleData& sampleData) {
    if (!sampleData.Data || sampleData.DataSize == 0) return;

    uint8* buf = static_cast<uint8*>(YRMemory::Allocate(sampleData.DataSize));
    if (!buf) return;

    std::memcpy(buf, sampleData.Data, sampleData.DataSize);
    AudioMiniBuffer* miniBuf = new AudioMiniBuffer(buf, sampleData.DataSize);

    EnqueueBuffer(miniBuf);

    SampleRate = sampleData.SampleRate;
    BitsPerSample = sampleData.BitsPerSample;
    NumChannels = sampleData.NumChannels;
}

uint32 AudioStream::GetBufferedCount() const {
    std::lock_guard<std::mutex> lock(const_cast<std::mutex&>(BufferMutex));
    return static_cast<uint32>(BufferQueue.size());
}

uint32 AudioStream::GetTotalBufferedSize() const {
    std::lock_guard<std::mutex> lock(const_cast<std::mutex&>(BufferMutex));
    return BufferedSize;
}

void AudioStream::SetStreamVolume(float vol) {
    SetVolume(vol);
}

void AudioStream::SetStreamPanning(int32 pan) {
    SetPanning(pan);
}

void AudioStream::StartStreamThread() {
    if (HasStreamThread) return;
    HasStreamThread = true;
    StreamThread = std::thread(&AudioStream::StreamWorker, this);
}

void AudioStream::StopStreamThread() {
    ShouldStop.store(true);
    if (HasStreamThread && StreamThread.joinable()) {
        StreamThread.join();
    }
    HasStreamThread = false;
}

bool AudioStream::IsStreamThreadRunning() const {
    return HasStreamThread && Streaming.load();
}

void AudioStream::StreamWorker() {
    while (!ShouldStop.load()) {
        if (Streaming.load()) {
            ProcessStreamBuffer();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

bool AudioStream::ProcessStreamBuffer() {
    std::lock_guard<std::mutex> lock(BufferMutex);

    if (CurrentBuffer && CurrentBuffer->IsDone()) {
        CurrentBuffer->Release();
        delete CurrentBuffer;
        CurrentBuffer = nullptr;
        CurrentBufferPosition = 0;
    }

    if (!CurrentBuffer && !BufferQueue.empty()) {
        CurrentBuffer = BufferQueue.front();
        BufferQueue.pop();
        CurrentBufferPosition = 0;
        if (CurrentBuffer) {
            BufferedSize -= CurrentBuffer->Size;
        }
    }

    if (!CurrentBuffer) {
        return false;
    }

    // Simulate buffer consumption (~10ms worth of audio)
    uint32 bytesPerFrame = (SampleRate * (BitsPerSample / 8) * NumChannels) / 100;
    uint32 consumed = CurrentBuffer->Read(nullptr, bytesPerFrame);
    CurrentBufferPosition += consumed;

    return true;
}

// ============================================================================
// AudioManager
// ============================================================================

AudioManager* AudioManager::s_Instance = nullptr;

AudioManager* AudioManager::Instance() {
    if (!s_Instance) {
        s_Instance = new AudioManager();
    }
    return s_Instance;
}

AudioManager::AudioManager() :
    MasterVolume(1.0f),
    SFXVolume(1.0f),
    MusicVolume(1.0f),
    Muted(false),
    Initialized(false),
    VoiceCount(0),
    VoiceCapacity(0),
    StaticSoundCount(0),
    StaticSoundCapacity(0)
{}

AudioManager::~AudioManager() {
    Shutdown();
}

bool AudioManager::Initialize() {
    if (Initialized) return true;

    MasterVolume = 1.0f;
    SFXVolume = 1.0f;
    MusicVolume = 1.0f;
    Muted = false;
    Initialized = true;

    return true;
}

void AudioManager::Au11_ExerciseLifecycle()
{
    // 只在 OPENYR_AU11_SMOKE 受控场景里被调用：原生内存上构造一个独立实例，
    // 显式执行析构（内部走 Shutdown），再归还内存，绝不碰进程单例。
    void* pRaw = ::operator new(sizeof(AudioManager));
    AudioManager* pTemp = ::new (pRaw) AudioManager();
    pTemp->~AudioManager();
    ::operator delete(pRaw);
}

void AudioManager::Shutdown() {
    StopAllSamples();
    StopAllStreams();

    // wp7/audio9：真实关机链把样本/流对象彻底释放（默认路径保持原样）。
    if (Audio9SmokeActive()) {
        const int32 samples = ActiveSamples.Count;
        const int32 streams = ActiveStreams.Count;
        while (ActiveSamples.Count > 0)
            ReleaseSample(ActiveSamples[0]);
        while (ActiveStreams.Count > 0)
            ReleaseStream(ActiveStreams[0]);
        Audio9Probe("manager shutdown samples=%d streams=%d", samples, streams);
    }

    Initialized = false;
}

AudioSample* AudioManager::LoadSample(const char* filename) {
    // wp7/audio9：文件样本走 AudioManager::ReadWAVFile → LoadSampleFromMemory，
    // 把静态读 WAV 入口接回真实的"按文件加载样本"链。
    if (Audio9SmokeActive()) {
        AudioSampleData data;
        if (!ReadWAVFile(filename, &data)) {
            Audio9Probe("loadsample file failed name=%s", filename);
            return nullptr;
        }
        AudioSample* sample = LoadSampleFromMemory(data);
        data.Release();
        Audio9Probe("loadsample file=%s bytes=%u ok=%d",
                    filename, (sample != nullptr) ? sample->GetTotalSamples() : 0u,
                    (sample != nullptr) ? 1 : 0);
        return sample;
    }

    AudioSample* sample = new AudioSample();
    if (!sample->LoadFromFile(filename)) {
        delete sample;
        return nullptr;
    }
    ActiveSamples.Add(sample);
    return sample;
}

AudioSample* AudioManager::LoadSampleFromMemory(const AudioSampleData& data) {
    AudioSample* sample = new AudioSample(data);
    if (!sample->IsPlaying() && sample->GetTotalSamples() == 0) {
        delete sample;
        return nullptr;
    }
    ActiveSamples.Add(sample);
    if (Audio9SmokeActive())
        Audio9Probe("loadsample memory bytes=%u rate=%u", sample->GetTotalSamples(),
                    sample->GetSampleRate());
    return sample;
}

void AudioManager::ReleaseSample(AudioSample* sample) {
    if (!sample) return;
    for (int32 i = 0; i < ActiveSamples.Count; ++i) {
        if (ActiveSamples[i] == sample) {
            ActiveSamples.Remove(i);
            break;
        }
    }
    delete sample;
}

AudioStream* AudioManager::CreateStream() {
    AudioStream* stream = new AudioStream();
    ActiveStreams.Add(stream);
    return stream;
}

void AudioManager::ReleaseStream(AudioStream* stream) {
    if (!stream) return;
    for (int32 i = 0; i < ActiveStreams.Count; ++i) {
        if (ActiveStreams[i] == stream) {
            ActiveStreams.Remove(i);
            break;
        }
    }
    delete stream;
}

void AudioManager::SetMasterVolume(float vol) {
    MasterVolume = (vol < 0.0f) ? 0.0f : ((vol > 1.0f) ? 1.0f : vol);
}

void AudioManager::SetSFXVolume(float vol) {
    SFXVolume = (vol < 0.0f) ? 0.0f : ((vol > 1.0f) ? 1.0f : vol);
}

void AudioManager::SetMusicVolume(float vol) {
    MusicVolume = (vol < 0.0f) ? 0.0f : ((vol > 1.0f) ? 1.0f : vol);
    if (Audio9SmokeActive())
        Audio9Probe("music volume=%.3f", static_cast<double>(MusicVolume));
}

void AudioManager::MuteAll(bool mute) {
    Muted = mute;
    if (Audio9SmokeActive())
        Audio9Probe("mute=%d", mute ? 1 : 0);
}

// ============================================================================
// DumpPoolStats - sub_406760 (asm 0x406760)
//
//   Gated on the audio event pool actually being live.  Two lines are then
//   formatted and handed to the caller's callback:
//
//     "AudioEvents : %05d - Max: %05d"
//     "StaticSounds: %05d - Max: %05d"
//
//   The counts come from the audio-event and static-sound pools, both
//   reproduced here as their live count against their capacity.
// ============================================================================
void AudioManager::DumpPoolStats(void (*pCallback)(const char*))
{
    if (pCallback == nullptr)
        return;

    // The original bails out when the audio event pool is not initialised;
    // the shutdown path leaves the sample table empty and that is the
    // equivalent condition here.
    if (!Initialized && ActiveSamples.Count == 0)
        return;

    char buffer[0xC8];

    std::snprintf(buffer, sizeof(buffer), "AudioEvents : %05d - Max: %05d",
                  VoiceCount, VoiceCapacity);
    pCallback(buffer);

    std::snprintf(buffer, sizeof(buffer), "StaticSounds: %05d - Max: %05d",
                  StaticSoundCount, StaticSoundCapacity);
    pCallback(buffer);
}

void AudioManager::PlaySample(AudioSample* sample, float volume, int32 panning) {
    if (!sample || !Initialized) return;
    if (Muted) return;

    float effectiveVolume = volume * MasterVolume * SFXVolume;
    sample->SetVolume(effectiveVolume);
    sample->SetPanning(panning);
    sample->Play();
    if (Audio9SmokeActive())
        Audio9Probe("play sample vol=%.3f pan=%d playing=%d",
                    static_cast<double>(effectiveVolume), panning,
                    sample->IsPlaying() ? 1 : 0);
}

void AudioManager::StopAllSamples() {
    for (int32 i = 0; i < ActiveSamples.Count; ++i) {
        if (ActiveSamples[i]) {
            ActiveSamples[i]->Stop();
        }
    }
}

void AudioManager::StopAllStreams() {
    for (int32 i = 0; i < ActiveStreams.Count; ++i) {
        if (ActiveStreams[i]) {
            ActiveStreams[i]->Stop();
        }
    }
}

bool AudioManager::ReadWAVFile(const char* filename, AudioSampleData* pSampleData) {
    return Audio_ReadWAVFile(filename, pSampleData);
}

bool AudioManager::ReadWAVFile(CCFileClass* pFile, AudioSampleData* pSampleData) {
    return Audio_ReadWAVFile(pFile, pSampleData);
}

// ============================================================================
// Audio_ReadWAVFile - WAV file parser
// ============================================================================

bool Audio_ReadWAVFile(const char* filename, AudioSampleData* pSampleData) {
    if (!filename || !pSampleData) return false;

    // 音频通常只存在于 audio(md).mix 里，必须走归档流而不是裸 fopen。
    FILE* f = File_Open_Archive_Stream(filename);
    if (!f) return false;

    bool result = false;

    RIFFHeader riffHeader;
    if (std::fread(&riffHeader, sizeof(RIFFHeader), 1, f) != 1) {
        std::fclose(f);
        return false;
    }

    if (riffHeader.ChunkID != FourCC_RIFF || riffHeader.Format != FourCC_WAVE) {
        std::fclose(f);
        return false;
    }

    bool foundFmt = false;
    bool foundData = false;

    while (!foundData) {
        uint32 chunkID;
        uint32 chunkSize;

        if (std::fread(&chunkID, sizeof(uint32), 1, f) != 1) break;
        if (std::fread(&chunkSize, sizeof(uint32), 1, f) != 1) break;

        if (chunkID == FourCC_fmt) {
            WAVFmtChunk fmtChunk;
            if (chunkSize > sizeof(WAVFmtChunk)) {
                std::fseek(f, static_cast<long>(chunkSize), SEEK_CUR);
                continue;
            }

            if (std::fread(&fmtChunk, chunkSize, 1, f) != 1) break;

            pSampleData->Format = fmtChunk.AudioFormat;
            pSampleData->NumChannels = fmtChunk.NumChannels;
            pSampleData->SampleRate = fmtChunk.SampleRate;
            pSampleData->ByteRate = fmtChunk.ByteRate;
            pSampleData->BlockAlign = fmtChunk.BlockAlign;
            pSampleData->BytesPerSample = fmtChunk.BitsPerSample / 8;
            foundFmt = true;
        } else if (chunkID == FourCC_data) {
            if (!foundFmt) {
                std::fclose(f);
                return false;
            }

            pSampleData->DataSize = chunkSize;
            pSampleData->Data = static_cast<uint8*>(YRMemory::Allocate(chunkSize));
            if (!pSampleData->Data) {
                std::fclose(f);
                return false;
            }

            if (std::fread(pSampleData->Data, 1, chunkSize, f) != chunkSize) {
                pSampleData->Release();
                std::fclose(f);
                return false;
            }

            foundData = true;
            result = true;
        } else {
            // Skip unknown chunks
            std::fseek(f, static_cast<long>(chunkSize), SEEK_CUR);
        }
    }

    std::fclose(f);
    return result;
}

bool Audio_ReadWAVFile(CCFileClass* pFile, AudioSampleData* pSampleData) {
    if (!pFile || !pSampleData) return false;

    // Read entire file into memory buffer
    int32 fileSize = pFile->GetSize();
    if (fileSize <= 0) return false;

    uint8* fileBuffer = static_cast<uint8*>(YRMemory::Allocate(static_cast<size_t>(fileSize)));
    if (!fileBuffer) return false;

    if (pFile->Read(fileBuffer, fileSize) != fileSize) {
        YRMemory::Deallocate(fileBuffer);
        return false;
    }

    RIFFHeader* riffHeader = reinterpret_cast<RIFFHeader*>(fileBuffer);
    if (riffHeader->ChunkID != FourCC_RIFF || riffHeader->Format != FourCC_WAVE) {
        YRMemory::Deallocate(fileBuffer);
        return false;
    }

    bool foundFmt = false;
    bool foundData = false;
    uint32 offset = sizeof(RIFFHeader);

    while (offset + 8 <= static_cast<uint32>(fileSize)) {
        uint32 chunkID = *reinterpret_cast<uint32*>(fileBuffer + offset);
        uint32 chunkSize = *reinterpret_cast<uint32*>(fileBuffer + offset + 4);

        if (chunkID == FourCC_fmt && chunkSize >= 16) {
            WAVFmtChunk* fmtChunk = reinterpret_cast<WAVFmtChunk*>(fileBuffer + offset);
            pSampleData->Format = fmtChunk->AudioFormat;
            pSampleData->NumChannels = fmtChunk->NumChannels;
            pSampleData->SampleRate = fmtChunk->SampleRate;
            pSampleData->ByteRate = fmtChunk->ByteRate;
            pSampleData->BlockAlign = fmtChunk->BlockAlign;
            pSampleData->BytesPerSample = fmtChunk->BitsPerSample / 8;
            foundFmt = true;
        } else if (chunkID == FourCC_data) {
            if (!foundFmt) {
                YRMemory::Deallocate(fileBuffer);
                return false;
            }

            pSampleData->DataSize = chunkSize;
            pSampleData->Data = static_cast<uint8*>(YRMemory::Allocate(chunkSize));
            if (!pSampleData->Data) {
                YRMemory::Deallocate(fileBuffer);
                return false;
            }

            std::memcpy(pSampleData->Data, fileBuffer + offset + 8, chunkSize);
            foundData = true;
            break;
        }

        offset += 8 + chunkSize;
    }

    YRMemory::Deallocate(fileBuffer);
    return foundData;
}
// ============================================================================
// AudioIndexTable
// ============================================================================

AudioIndexTable* g_pAudioIndexTable = nullptr;

namespace {
    constexpr uint32 IDX_VERSION    = 0x00000001;
    constexpr int32  IDX_ENTRY_SIZE = 0x24;

    int AudioIndexEntryCompare(const void* pA, const void* pB)
    {
        const AudioIndexEntry* pEntryA = static_cast<const AudioIndexEntry*>(pA);
        const AudioIndexEntry* pEntryB = static_cast<const AudioIndexEntry*>(pB);
        return strcasecmp(pEntryA->Name, pEntryB->Name);
    }
}

AudioIndexTable::AudioIndexTable()
    : Entries(nullptr), Count(0), Capacity(0)
{
    Directory[0] = '\0';
}

AudioIndexTable::~AudioIndexTable()
{
    Clear();
}

void AudioIndexTable::Clear()
{
    if (Entries) {
        delete[] Entries;
        Entries = nullptr;
    }
    Count = 0;
    Capacity = 0;
}

// The index file holds a 0xC byte header followed by one 0x24 byte record per
// sample.  Version 1 records carry a 0x20 byte name that is read verbatim and
// then zeroed in the trailing dword; any other version leaves the records
// alone.  The table is sorted afterwards so it can be binary searched.
bool AudioIndexTable::Load(const char* pFileName, const char* pDirectory)
{
    Clear();

    if (!pFileName || !pFileName[0])
        return false;

    char baseName[0x104];
    std::strncpy(baseName, pFileName, sizeof(baseName) - 1);
    baseName[sizeof(baseName) - 1] = '\0';

    char* pExt = std::strrchr(baseName, '.');
    if (pExt)
        *pExt = '\0';

    char indexName[0x104];
    char bagName[0x104];

    std::snprintf(indexName, sizeof(indexName), "%s.idx", baseName);
    std::snprintf(bagName, sizeof(bagName), "%s.bag", baseName);

    CCFileClass indexFile(indexName);
    if (!indexFile.IsAvailable())
        return false;

    CCFileClass bagFile(bagName);
    if (!bagFile.IsAvailable())
        return false;

    if (!indexFile.Open(static_cast<int32>(FileAccessMode::Read)))
        return false;

    bagFile.Open(static_cast<int32>(FileAccessMode::Read));

    uint32 header[3] = { 0, 0, 0 };
    if (indexFile.Read(header, sizeof(header)) != static_cast<int32>(sizeof(header)))
        return false;

    Capacity = static_cast<int32>(header[2]);
    if (Capacity <= 0)
        return false;

    Entries = new AudioIndexEntry[Capacity];
    if (!Entries) {
        Capacity = 0;
        return false;
    }

    std::memset(Entries, 0, sizeof(AudioIndexEntry) * static_cast<size_t>(Capacity));

    // 记录是定长 0x24：name[0x20] + u32 offset。必须整条读，只读 0x20
    // 会让第二条起全部错位（名字变成上一条的 offset + 下一条名字前 28 字节）。
    if (header[0] == 0 && header[1] == IDX_VERSION) {
        uint8 record[IDX_ENTRY_SIZE];
        for (int32 i = 0; i < Capacity; ++i) {
            if (indexFile.Read(record, IDX_ENTRY_SIZE) != IDX_ENTRY_SIZE) {
                Clear();
                return false;
            }
            std::memcpy(Entries[i].Name, record, 0x20);
            Entries[i].Name[0x1F] = '\0';
            Entries[i].Offset =
                static_cast<uint32>(record[0x20]) |
                (static_cast<uint32>(record[0x21]) << 8) |
                (static_cast<uint32>(record[0x22]) << 16) |
                (static_cast<uint32>(record[0x23]) << 24);
        }
    } else {
        // 版本不认识时不能假装解析成功：调用方会按名字查下标，
        // 空名字表只会让它静默全部落空。
        Clear();
        return false;
    }

    Count = Capacity;

    std::qsort(Entries, static_cast<size_t>(Count), IDX_ENTRY_SIZE,
               AudioIndexEntryCompare);

    if (pDirectory && pDirectory[0]) {
        std::strncpy(Directory, pDirectory, sizeof(Directory) - 1);
        Directory[sizeof(Directory) - 1] = '\0';

        size_t len = std::strlen(Directory);
        if (len > 0 && Directory[len - 1] == '\\')
            Directory[len - 1] = '\0';
    }

    return true;
}

int32 AudioIndexTable::FindIndex(const char* pName) const
{
    if (!Entries || Count <= 0 || !pName)
        return -1;

    const void* pFound = bsearch(pName, Entries, static_cast<size_t>(Count),
                                 IDX_ENTRY_SIZE, AudioIndexEntryCompare);
    if (!pFound)
        return -1;

    const AudioIndexEntry* pEntry = static_cast<const AudioIndexEntry*>(pFound);
    return static_cast<int32>(pEntry - Entries);
}

uint32 AudioIndexTable::GetOffset(int32 index) const
{
    if (!Entries || index < 0 || index >= Count)
        return 0;
    return Entries[index].Offset;
}

const char* AudioIndexTable::GetName(int32 index) const
{
    if (!Entries || index < 0 || index >= Count)
        return "Invalid";

    return Entries[index].Name;
}

int32 Audio_FindSampleIndex(const char* pName)
{
    if (!g_pAudioIndexTable)
        return -1;

    return g_pAudioIndexTable->FindIndex(pName);
}

bool Audio_LoadSampleIndex(const char* pFileName, const char* pDirectory)
{
    // 索引表在第一次加载时创建：原版是全局对象，这里用惰性构造表达同一
    // 语义，避免静态初始化顺序问题。
    if (!g_pAudioIndexTable)
        g_pAudioIndexTable = new AudioIndexTable();

    return g_pAudioIndexTable->Load(pFileName, pDirectory);
}

// ============================================================================
// wp7/audio9 —— 由游戏每帧音频滴答驱动的受控场景
//
//   场景素材由 tools/run_audio9_test.sh 预先生成在 OPENYR_AUDIO9_DIR（默认
//   test_assets/audio9）：一条 16bit PCM WAV、一份 audio.idx/audio.bag。
//   这里只调用真实类的公共 API，按"索引 → 加载 → 播放 → 音量/声像 →
//   3D → 释放"顺序逐帧推进；所有输出以 [AUDIO9] 前缀，默认路径零输出。
// ============================================================================

namespace {

void Audio9_Put16(std::vector<uint8>& out, uint16 v)
{
    out.push_back(static_cast<uint8>(v & 0xFF));
    out.push_back(static_cast<uint8>(v >> 8));
}

void Audio9_Put32(std::vector<uint8>& out, uint32 v)
{
    out.push_back(static_cast<uint8>(v & 0xFF));
    out.push_back(static_cast<uint8>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8>((v >> 16) & 0xFF));
    out.push_back(static_cast<uint8>((v >> 24) & 0xFF));
}

void Audio9_MakeWav(std::vector<uint8>& out)
{
    const uint32 rate = 22050;
    const uint32 frames = 512;
    const uint32 dataBytes = frames * 2;

    out.clear();
    out.reserve(44 + dataBytes);

    const char* header = "RIFF";
    while (*header) out.push_back(static_cast<uint8>(*header++));
    Audio9_Put32(out, 36 + dataBytes);
    header = "WAVEfmt ";
    while (*header) out.push_back(static_cast<uint8>(*header++));
    Audio9_Put32(out, 16);          // fmt chunk 长度
    Audio9_Put16(out, 1);           // PCM
    Audio9_Put16(out, 1);           // 单声道
    Audio9_Put32(out, rate);
    Audio9_Put32(out, rate * 2);
    Audio9_Put16(out, 2);           // block align
    Audio9_Put16(out, 16);          // bits per sample
    header = "data";
    while (*header) out.push_back(static_cast<uint8>(*header++));
    Audio9_Put32(out, dataBytes);

    for (uint32 i = 0; i < frames; ++i) {
        const double s = std::sin(2.0 * 3.141592653589793 * 440.0 *
                                  static_cast<double>(i) / static_cast<double>(rate));
        Audio9_Put16(out, static_cast<uint16>(static_cast<int16>(s * 12000.0)));
    }
}

void Audio9_MakeIndex(std::vector<uint8>& out)
{
    out.clear();
    Audio9_Put32(out, 0);           // version hi
    Audio9_Put32(out, 1);           // version lo
    Audio9_Put32(out, 1);           // 记录数
    char name[0x20];
    std::memset(name, 0, sizeof(name));
    std::strcpy(name, "AUDIO9TONE");
    out.insert(out.end(), name, name + 0x20);
    Audio9_Put32(out, 0);           // audio.bag 内偏移
}

bool Audio9_SaveFile(const char* pPath, const std::vector<uint8>& bytes)
{
    std::FILE* f = std::fopen(pPath, "wb");
    if (f == nullptr)
        return false;
    const size_t written = std::fwrite(bytes.data(), 1, bytes.size(), f);
    std::fclose(f);
    return written == bytes.size();
}

struct Audio9State {
    int32           Phase = 0;
    AudioSample*    SampleFile = nullptr;
    AudioSample*    SampleMem = nullptr;
    AudioStream*    StreamFile = nullptr;
    AudioStream*    StreamMem = nullptr;
    AudioStream*    StreamThread = nullptr;
    std::vector<uint8> Wav;
    AudioSampleData DataFile;
    AudioSampleData DataMem;
    AudioIndexTable Table;
};

Audio9State& Audio9_State()
{
    static Audio9State s_State;
    return s_State;
}

} // namespace

void Audio9_RunTick()
{
    if (!Audio9SmokeActive())
        return;

    Audio9State& st = Audio9_State();
    AudioManager* mgr = AudioManager::Instance();

    if (st.Phase == 0) {
        Audio9_MakeWav(st.Wav);
        std::vector<uint8> index;
        Audio9_MakeIndex(index);

        const bool wavOk = Audio9_SaveFile(Audio9_Path("AUDIO9TONE.WAV"), st.Wav);
        const bool idxOk = Audio9_SaveFile(Audio9_Path("audio.idx"), index);
        const bool bagOk = Audio9_SaveFile(Audio9_Path("audio.bag"), st.Wav);
        Audio9Probe("assets wav=%d idx=%d bag=%d", wavOk ? 1 : 0,
                    idxOk ? 1 : 0, bagOk ? 1 : 0);

        // AudioIndexTable::GetOffset —— 按名取样链。
        if (st.Table.Load(Audio9_Path("audio.idx"), "")) {
            const int32 found = st.Table.FindIndex("AUDIO9TONE");
            Audio9Probe("idx count=%d found=%d offset=%u", st.Table.GetCount(),
                        found, st.Table.GetOffset(found));
        } else {
            Audio9Probe("idx load failed");
        }
        Audio_LoadSampleIndex(Audio9_Path("audio.idx"), "");
        AudioSampleBank::Instance().Open(Audio9_Path("audio.idx"));

        // AudioManager::ReadWAVFile 的两个重载。
        const bool fromName = AudioManager::ReadWAVFile(
            Audio9_Path("AUDIO9TONE.WAV"), &st.DataFile);
        CCFileClass file(Audio9_Path("AUDIO9TONE.WAV"));
        const bool fromFile = AudioManager::ReadWAVFile(&file, &st.DataMem);
        Audio9Probe("readwav name=%d file=%d bytes=%u/%u", fromName ? 1 : 0,
                    fromFile ? 1 : 0, st.DataFile.DataSize, st.DataMem.DataSize);

        // 样本加载 / 播放 / 音乐音量 / 静音。
        mgr->Initialize();
        mgr->SetMusicVolume(0.5f);
        mgr->MuteAll(false);
        st.SampleFile = mgr->LoadSample(Audio9_Path("AUDIO9TONE.WAV"));
        st.SampleMem = mgr->LoadSampleFromMemory(st.DataFile);
        if (st.SampleFile != nullptr)
            mgr->PlaySample(st.SampleFile, 0.6f, 0x2000);
        if (st.SampleMem != nullptr)
            mgr->PlaySample(st.SampleMem, 0.4f, 0x3000);

        // 流式播放：文件 WAV、内存 WAV、独立流线程三路。
        st.StreamFile = mgr->CreateStream();
        st.StreamFile->SetStreamVolume(mgr->GetMusicVolume());
        st.StreamFile->SetStreamPanning(0x2000);
        const bool okFile = st.StreamFile->PlayWAV(
            Audio9_Path("AUDIO9TONE.WAV"), false);
        Audio9Probe("stream file ok=%d buffered=%u size=%u vol=%.3f pan=%d",
                    okFile ? 1 : 0, st.StreamFile->GetBufferedCount(),
                    st.StreamFile->GetTotalBufferedSize(),
                    static_cast<double>(st.StreamFile->GetVolume()),
                    st.StreamFile->GetPanning());

        st.StreamMem = mgr->CreateStream();
        const bool okMem = st.StreamMem->PlayFromMemory(
            st.Wav.data(), static_cast<uint32>(st.Wav.size()));
        st.StreamMem->SetStreamVolume(0.25f);
        st.StreamMem->SetStreamPanning(0x1000);
        Audio9Probe("stream mem ok=%d buffered=%u size=%u vol=%.3f pan=%d",
                    okMem ? 1 : 0, st.StreamMem->GetBufferedCount(),
                    st.StreamMem->GetTotalBufferedSize(),
                    static_cast<double>(st.StreamMem->GetVolume()),
                    st.StreamMem->GetPanning());

        st.StreamThread = mgr->CreateStream();
        const bool okThread = st.StreamThread->PlayWAV(
            Audio9_Path("AUDIO9TONE.WAV"), true);
        Audio9Probe("stream thread ok=%d running=%d buffered=%u",
                    okThread ? 1 : 0,
                    st.StreamThread->IsStreamThreadRunning() ? 1 : 0,
                    st.StreamThread->GetBufferedCount());

        // 主题曲切换：PlayTrack / Previous（Play_Song 接回流播放）。
        ThemeClass* theme = ThemeClass::GetInstance();
        if (theme->GetCount() == 0) {
            ThemeControl* pTrack = new ThemeControl();
            std::memset(pTrack, 0, sizeof(*pTrack));
            std::strcpy(pTrack->Sound, "AUDIO9TONE");
            pTrack->Length = 1.0f;
            pTrack->Normal = true;
            pTrack->Repeat = true;
            pTrack->IsAvailable = true;
            pTrack->Side = -1;
            theme->Add(pTrack);
        }
        theme->PlayTrack(0);
        const int32 before = theme->Track;
        theme->Previous();
        Audio9Probe("theme track=%d previous=%d", before, theme->Track);

        // 语音 3D 定位。
        VocClass voc;
        voc.Set3D(true);
        voc.Set3DPosition(100, 200, 0);
        voc.Set3DDistance(50, 500);
        voc.Calculate3DVolumeAndPan(CoordStruct(0, 0, 0));
        Audio9Probe("voc3d vol=%d pan=%d", voc.GetVolume(), voc.GetPan());

        // 混音器按句柄停路。
        AudioMixer& mixer = AudioMixer::Instance();
        const int32 handle = mixer.AddVoice(
            nullptr, st.DataFile.Data, st.DataFile.DataSize, st.DataFile.SampleRate,
            static_cast<int32>(st.DataFile.NumChannels),
            static_cast<int32>(st.DataFile.BitsPerSample), 0.5f, 0.0f, false);
        const bool wasActive = mixer.IsVoiceActive(handle);
        const bool stopped = mixer.StopVoice(handle);
        Audio9Probe("mixer voice=%d active=%d stopped=%d", handle,
                    wasActive ? 1 : 0, stopped ? 1 : 0);

        // 共享样本缓存清理。
        VocClass* shared = VocClass::FindOrLoadShared("AUDIO9TONE");
        VocClass::ClearSharedCache();
        Audio9Probe("cache shared=%d cleared", shared != nullptr ? 1 : 0);

        st.Phase = 1;
        return;
    }

    if (st.Phase == 1) {
        Audio9Probe("streams buffered=%u/%u thread=%d",
                    (st.StreamFile != nullptr) ? st.StreamFile->GetBufferedCount() : 0u,
                    (st.StreamMem != nullptr) ? st.StreamMem->GetBufferedCount() : 0u,
                    (st.StreamThread != nullptr && st.StreamThread->IsStreamThreadRunning()) ? 1 : 0);
        st.Phase = 2;
        return;
    }

    if (st.Phase == 2) {
        if (st.StreamThread != nullptr) {
            st.StreamThread->StopStreamThread();
            mgr->ReleaseStream(st.StreamThread);
            st.StreamThread = nullptr;
        }
        if (st.StreamFile != nullptr) {
            mgr->ReleaseStream(st.StreamFile);
            st.StreamFile = nullptr;
        }
        if (st.StreamMem != nullptr) {
            mgr->ReleaseStream(st.StreamMem);
            st.StreamMem = nullptr;
        }
        if (st.SampleFile != nullptr) {
            mgr->ReleaseSample(st.SampleFile);
            st.SampleFile = nullptr;
        }
        if (st.SampleMem != nullptr) {
            mgr->ReleaseSample(st.SampleMem);
            st.SampleMem = nullptr;
        }
        st.DataFile.Release();
        st.DataMem.Release();
        ThemeClass::GetInstance()->Stop();
        Audio9Probe("released samples/streams");
        Audio9Probe("scenario complete");
        st.Phase = 3;
    }
}
