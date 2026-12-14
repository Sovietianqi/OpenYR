#pragma once

#include <cstdint>

// ============================================================================
// GUID - standard COM-style globally unique identifier
//
// The uint32/uint16/uint8 aliases below mirror those declared in
// Core/Definitions.h. Redeclaring an identical alias is permitted by C++, so
// this header remains self-contained and also composes correctly when
// Core/Definitions.h (which includes this file) is processed first.
// ============================================================================
using uint32 = uint32_t;
using uint16 = uint16_t;
using uint8  = uint8_t;

#if defined(_WIN32) || defined(_WIN64)
// WinSDK 用 GUID_DEFINED 守卫 struct _GUID 的定义（guiddef.h）。这里按同样
// 的布局定义，使 windows.h 先于或后于本头被包含时都只有一份 GUID 类型。
// 本树未使用下方的成员比较运算符，故 Windows 分支无需提供。
#ifndef GUID_DEFINED
#define GUID_DEFINED
struct _GUID {
    unsigned long Data1;
    unsigned short Data2;
    unsigned short Data3;
    unsigned char Data4[8];
};
typedef struct _GUID GUID;
#endif

// 与 WinSDK 同名的比较运算符；windows.h/guiddef.h 若已提供则不重复定义。
#if !defined(_SYS_GUID_OPERATOR_EQ_) && !defined(_NO_SYS_GUID_OPERATOR_EQ_)
#define _SYS_GUID_OPERATOR_EQ_
inline bool operator==(const GUID& a, const GUID& b)
{
    if (a.Data1 != b.Data1 || a.Data2 != b.Data2 || a.Data3 != b.Data3)
        return false;
    for (int i = 0; i < 8; ++i)
        if (a.Data4[i] != b.Data4[i]) return false;
    return true;
}
inline bool operator!=(const GUID& a, const GUID& b) { return !(a == b); }
#endif
#else
struct GUID {
    uint32 Data1;
    uint16 Data2;
    uint16 Data3;
    uint8  Data4[8];

    bool operator==(const GUID& other) const {
        if (Data1 != other.Data1) return false;
        if (Data2 != other.Data2) return false;
        if (Data3 != other.Data3) return false;
        for (int i = 0; i < 8; ++i) {
            if (Data4[i] != other.Data4[i]) return false;
        }
        return true;
    }

    bool operator!=(const GUID& other) const {
        return !(*this == other);
    }
};
#endif
