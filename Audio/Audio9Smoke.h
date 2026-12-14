#pragma once

// ============================================================================
// Audio9Smoke —— wp7/audio9 音频函数族接线的统一门控
//
// 所有新增接线都只在 OPENYR_AUDIO9_SMOKE=1 时生效；默认路径不读额外状态、
// 不输出任何字符、不改变任何既有控制流。与已有的 OPENYR_AUDIO_SMOKE /
// OPENYR_VOICE_SMOKE（别的链）互不复用。
// ============================================================================

#include <cstdarg>
#include <cstdio>
#include <cstdlib>

inline bool Audio9SmokeActive()
{
    static const bool s_Active = []() -> bool {
        const char* p = std::getenv("OPENYR_AUDIO9_SMOKE");
        return p != nullptr && p[0] == '1';
    }();
    return s_Active;
}

inline void Audio9Probe(const char* pFormat, ...)
{
    if (!Audio9SmokeActive())
        return;

    std::fputs("[AUDIO9] ", stderr);
    va_list args;
    va_start(args, pFormat);
    std::vfprintf(stderr, pFormat, args);
    va_end(args);
    std::fputc('\n', stderr);
}

// 受控场景的素材目录；只在门控打开时读 OPENYR_AUDIO9_DIR。
// 默认路径原样返回传入的文件名，不产生任何额外路径语义。
inline const char* Audio9_Path(const char* pName)
{
    static char s_Buffer[512];
    if (pName == nullptr) {
        s_Buffer[0] = '\0';
        return s_Buffer;
    }
    if (!Audio9SmokeActive()) {
        std::snprintf(s_Buffer, sizeof(s_Buffer), "%s", pName);
        return s_Buffer;
    }
    const char* pDir = std::getenv("OPENYR_AUDIO9_DIR");
    if (pDir != nullptr && pDir[0] != '\0')
        std::snprintf(s_Buffer, sizeof(s_Buffer), "%s/%s", pDir, pName);
    else
        std::snprintf(s_Buffer, sizeof(s_Buffer), "%s", pName);
    return s_Buffer;
}

// 由 AudioOutput::Pump() 在游戏每帧的音频滴答里驱动的受控场景。
// 定义放在 Audio.cpp；默认路径下该函数立即返回。
void Audio9_RunTick();
