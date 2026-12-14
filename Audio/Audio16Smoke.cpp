// wp16/audio —— 音频播放链「语义质量审查与深化」受控场景。
//
// 验证两处确凿缺口已修复（均由 asm InitGame 0x52C8xx 佐证）：
//   1. TheTheme 全局此前恒为 nullptr，结算界面/选项里的 TheTheme-> 调用点
//      全被空指针守卫挡掉；Init_Sound 现在把它指向 ThemeClass 单例。
//   2. ThemeClass::Process 此前从未被调用，播放列表恒空；Init_Sound 现在
//      加载 THEMEMD.INI 并走 Process。
//   3. Play_Song 此前仅在音频冒烟里才真正开流；现在「已启用输出后端」
//      也开流，使胜利/失败的 SCORE 曲目在真实音频会话里出声。
//
// 全部逻辑收在 OPENYR_AUDIO16_SMOKE=1 的一次性门控里；默认路径零副作用、
// 零输出。调度链由主工程每帧驱动，不改调度点。
#include "ThemeClass.h"
#include "Audio.h"
#include "AudioOutput.h"

#include <INI/INIClass.h>
#include <Game/Externs.h>
#include <Core/SmokeRegistry.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

bool Audio16Active()
{
    static const bool s_Active = []() -> bool {
        const char* p = std::getenv("OPENYR_AUDIO16_SMOKE");
        return p != nullptr && p[0] == '1';
    }();
    return s_Active;
}

void Audio16Probe(const char* pFormat, ...)
{
    if (!Audio16Active())
        return;
    std::fputs("[AUDIO16] ", stderr);
    va_list args;
    va_start(args, pFormat);
    std::vfprintf(stderr, pFormat, args);
    va_end(args);
    std::fputc('\n', stderr);
}

const char* AUDIO16_THEME_INI = "AUDIO16_THEME.INI";

void Audio16_Smoke()
{
    if (!Audio16Active())
        return;
    static bool s_done = false;
    if (s_done)
        return;
    s_done = true;

    // (1) 全局 Theme 指针已在 Init_Sound 里指向真实单例。
    ThemeClass* pTheme = TheTheme;
    Audio16Probe("theme-global %s", pTheme != nullptr ? "ok" : "null");
    if (pTheme == nullptr)
        return;
    Audio16Probe("theme-singleton %s",
                 pTheme == ThemeClass::GetInstance() ? "ok" : "mismatch");

    // (2) Process 把 [Themes] 读进播放列表——走真实 INI 装载入口。
    {
        std::FILE* f = std::fopen(AUDIO16_THEME_INI, "wb");
        if (f != nullptr) {
            const char ini[] =
                "[Themes]\n"
                "0=AUDIO16TRACK\n"
                "\n"
                "[AUDIO16TRACK]\n"
                "Sound=AUDIO16TRACK\n"
                "Normal=yes\n"
                "Repeat=yes\n"
                "Side=-1\n";
            std::fwrite(ini, 1, sizeof(ini) - 1, f);
            std::fclose(f);

            const int32 before = pTheme->GetPlaylistCount();
            if (CCINIClass* pINI = CCINIClass::LoadINIFile(AUDIO16_THEME_INI)) {
                pTheme->Process(pINI);
                CCINIClass::UnloadINIFile(pINI);
            }
            std::remove(AUDIO16_THEME_INI);
            const int32 after = pTheme->GetPlaylistCount();
            Audio16Probe("theme-process before=%d after=%d from-name=%d",
                         before, after, pTheme->From_Name("AUDIO16TRACK"));
        }
    }

    if (pTheme->GetPlaylistCount() <= 0) {
        Audio16Probe("theme-playlist empty");
        return;
    }

    // (3) 启用输出后端后，Play_Song 真正开一路流（不再只在冒烟里出声）。
    //     InitFromEnv 幂等；测试命令用 OPENYR_AUDIO=wav:/tmp/... 打开后端。
    AudioOutput::Instance().InitFromEnv();
    Audio16Probe("audio-backend enabled=%d",
                 AudioOutput::Instance().IsEnabled() ? 1 : 0);

    const int32 idx = pTheme->From_Name("AUDIO16TRACK");
    pTheme->Stop();
    pTheme->Play_Song(idx);
    Audio16Probe("theme-play-song track=%d stream=%s",
                 pTheme->Track, pTheme->SomeStream != nullptr ? "open" : "null");

    pTheme->Stop();
    Audio16Probe("theme-stop stream=%s",
                 pTheme->SomeStream != nullptr ? "open" : "null");

    Audio16Probe("scenario complete");
}

} // namespace

OPENYR_SMOKE_REGISTER(Audio16_Smoke)
