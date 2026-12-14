// wp17/theme —— 主题音乐 Scan 与自动切歌链的受控场景。
//
// 验证三处可观测行为（全部由 [THEME17] 探针输出，默认路径零输出/零副作用）：
//   1. ThemeClass::Scan() 走真实 CCFileClass::Is_Available 穿 MIX/磁盘探测
//      "<Sound>.WAV"，把结果写进每首的 IsAvailable；
//   2. 已开播曲目在 Still_Playing() 转假后，Update() 经 Next() 自动推进到
//      下一首可用曲目；
//   3. 失败/胜利页/asm 可证的 SCORE 曲目选择（ScoreScreenClass -> From_Name
//      -> Play_Song）以及菜单/战斗状态切换在 asm_export 中无 Process AI 反汇编，
//      只验证 From_Name 的查表行为，不臆造状态机。
//
// 构造独立的真实 ThemeClass 实例（不碰全局单例），自带 env 开关与 s_done
// 一次性门控；由主工程每帧的 OpenYRSmoke::RunAll 驱动，不改调度点。
#include "ThemeClass.h"
#include "Audio.h"
#include "AudioOutput.h"

#include <INI/INIClass.h>
#include <Core/SmokeRegistry.h>
#include <IO/CCFileClass.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

bool Theme17Active()
{
    static const bool s_Active = []() -> bool {
        const char* p = std::getenv("OPENYR_THEME17_SMOKE");
        return p != nullptr && p[0] == '1';
    }();
    return s_Active;
}

void Probe(const char* pFormat, ...)
{
    if (!Theme17Active())
        return;
    std::fputs("[THEME17] ", stderr);
    va_list args;
    va_start(args, pFormat);
    std::vfprintf(stderr, pFormat, args);
    va_end(args);
    std::fputc('\n', stderr);
}

// 输出一个最小可解析的 16-bit PCM WAV：44 字节头 + 512 帧静音。
// Is_Available 只看文件存在性；PlayWAV 只要求合法 RIFF/WAVE 头。
void Put16(unsigned char* p, uint32 v)
{
    p[0] = static_cast<unsigned char>(v & 0xFF);
    p[1] = static_cast<unsigned char>((v >> 8) & 0xFF);
}

void Put32(unsigned char* p, uint32 v)
{
    p[0] = static_cast<unsigned char>(v & 0xFF);
    p[1] = static_cast<unsigned char>((v >> 8) & 0xFF);
    p[2] = static_cast<unsigned char>((v >> 16) & 0xFF);
    p[3] = static_cast<unsigned char>((v >> 24) & 0xFF);
}

bool WriteMinimalWav(const char* pPath)
{
    const uint32 frames = 512;
    const uint32 dataBytes = frames * 2;
    unsigned char buf[44 + 1024];

    std::memcpy(buf + 0, "RIFF", 4);
    Put32(buf + 4, 36 + dataBytes);
    std::memcpy(buf + 8, "WAVEfmt ", 8);
    Put32(buf + 16, 16);   // fmt chunk 长度
    Put16(buf + 20, 1);    // PCM
    Put16(buf + 22, 1);    // 单声道
    Put32(buf + 24, 22050);
    Put32(buf + 28, 22050 * 2);
    Put16(buf + 32, 2);
    Put16(buf + 34, 16);
    std::memcpy(buf + 36, "data", 4);
    Put32(buf + 40, dataBytes);
    std::memset(buf + 44, 0, dataBytes);

    std::FILE* f = std::fopen(pPath, "wb");
    if (f == nullptr)
        return false;
    const size_t written = std::fwrite(buf, 1, sizeof(buf), f);
    std::fclose(f);
    return written == sizeof(buf);
}

const char* THEME17_INI = "THEME17_THEME.INI";
const char* THEME17_WAV_A = "THEME17_A.WAV";
const char* THEME17_WAV_B = "THEME17_B.WAV";

int32 Availability(ThemeClass* pTheme, const char* pName)
{
    const int32 idx = pTheme->From_Name(pName);
    ThemeControl* pTrack = pTheme->GetItem(idx);
    if (pTrack == nullptr)
        return -1;
    return pTrack->IsAvailable ? 1 : 0;
}

void Theme17_Smoke()
{
    if (!Theme17Active())
        return;
    static bool s_done = false;
    if (s_done)
        return;
    s_done = true;

    // 音频后端由测试命令通过 OPENYR_AUDIO 打开；InitFromEnv 幂等。
    AudioOutput::Instance().InitFromEnv();
    AudioManager::Instance()->Initialize();
    const bool audioOn = AudioOutput::Instance().IsEnabled();
    Probe("audio-backend enabled=%d", audioOn ? 1 : 0);

    // (1) 构造真实 ThemeClass 实例并装载一个两曲目的 INI。
    ThemeClass theme;

    // 先只放 A 的 WAV：用于验证 Scan 区分「有文件 / 无文件」。
    WriteMinimalWav(THEME17_WAV_A);
    std::remove(THEME17_WAV_B);

    std::FILE* f = std::fopen(THEME17_INI, "wb");
    if (f == nullptr) {
        Probe("ini create failed");
        return;
    }
    std::fputs("[Themes]\n"
               "0=THEME17_A\n"
               "1=THEME17_B\n"
               "\n"
               "[THEME17_A]\n"
               "Sound=THEME17_A\n"
               "Normal=yes\n"
               "Repeat=yes\n"
               "Side=-1\n"
               "\n"
               "[THEME17_B]\n"
               "Sound=THEME17_B\n"
               "Normal=yes\n"
               "Repeat=yes\n"
               "Side=-1\n", f);
    std::fclose(f);

    if (CCINIClass* pINI = CCINIClass::LoadINIFile(THEME17_INI)) {
        theme.Process(pINI);
        CCINIClass::UnloadINIFile(pINI);
    }
    std::remove(THEME17_INI);

    const int32 a = theme.From_Name("THEME17_A");
    const int32 b = theme.From_Name("THEME17_B");
    Probe("playlist count=%d a=%d b=%d", theme.GetCount(), a, b);

    // (2) Scan：A 有 WAV -> IsAvailable=1；B 无 WAV -> 0。
    theme.Scan();
    Probe("scan a-avail=%d b-avail=%d",
          Availability(&theme, "THEME17_A"), Availability(&theme, "THEME17_B"));

    // (3) 自动切歌：让 B 也有 WAV 并重新 Scan，使两首都在轮转表内。
    WriteMinimalWav(THEME17_WAV_B);
    theme.Scan();
    Probe("scan-rescan a-avail=%d b-avail=%d",
          Availability(&theme, "THEME17_A"), Availability(&theme, "THEME17_B"));

    if (audioOn && a >= 0 && b >= 0) {
        theme.Stop();
        theme.Play_Song(a);
        const bool started = static_cast<AudioStream*>(theme.SomeStream) != nullptr &&
                             static_cast<AudioStream*>(theme.SomeStream)->IsPlaying();
        Probe("play-song track=%d started=%d", theme.Track, started ? 1 : 0);

        // 模拟曲目自然播完：把流置为停播，再走一次每帧 AI。
        if (AudioStream* pStream = static_cast<AudioStream*>(theme.SomeStream))
            pStream->Stop();
        Probe("still-playing=%d", theme.Still_Playing() ? 1 : 0);

        const int32 before = theme.Track;
        theme.Update();
        Probe("auto-next before=%d after=%d", before, theme.Track);
    } else {
        Probe("auto-next skipped (audio=%d a=%d b=%d)", audioOn ? 1 : 0, a, b);
    }

    // (4) 状态切歌的可证部分：胜负页用 From_Name("SCORE") 选曲；本测试 INI
    //     没有 SCORE，故查表应得 -1（Play_Song(-1) 是空操作）。
    Probe("score-lookup=%d", theme.From_Name("SCORE"));

    // 清理并释放流。
    theme.Stop();
    std::remove(THEME17_WAV_A);
    std::remove(THEME17_WAV_B);
    Probe("scenario complete");
}

} // namespace

OPENYR_SMOKE_REGISTER(Theme17_Smoke)
