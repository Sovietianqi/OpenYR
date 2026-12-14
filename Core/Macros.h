#pragma once

#include "Definitions.h"

#define DECLARE_PROPERTY(type, name) type name

#define PROTECTED_PROPERTY(type, name) type name

#define R0 return 0
#define RX {}
#define RT(type) return static_cast<type>(0)
#define JMP_THIS(addr) {}
#define JMP_STD(addr) {}
#define THISCALL_EX(x, addr) {}

#define ABSTRACTTYPE_ARRAY(class_name, address) \
public: \
    static DynamicVectorClass<class_name*>* Array;

#define NOVTABLE

// -----------------------------------------------------------------------------
// COM 替身类型 / 项目专用宏（与 Definitions.h 的 DWORD / BOOL / CLSID 属同一
// 约定）：本树的 HRESULT 统一用“负小整数”替身，不与系统 COM 混用，因此两
// 个平台都要定义，不能被 windows.h 的 SDK 类型替换掉。
// -----------------------------------------------------------------------------
#define STDMETHODCALLTYPE __stdcall
#define STDMETHODIMP __stdcall

// Windows 下 HRESULT 必须与 WinSDK 的 typedef LONG HRESULT 一致；借用 SDK
// 自己的 _HRESULT_DEFINED 守卫，使 windows.h 先/后包含都只有一份定义。
#if defined(_WIN32) || defined(_WIN64)
#ifndef _HRESULT_DEFINED
#define _HRESULT_DEFINED
using HRESULT = LONG;
#endif
#else
#define HRESULT int32
#endif
#define S_OK 0
#define E_FAIL -1
#define E_POINTER -2
#define E_NOTIMPL -3
#define E_NOINTERFACE -4
// 原版是 0x80070057；取值只要互不相同即可，不与系统 COM 混用。
#define E_INVALIDARG -5

#define VARIANT_BOOL int32
#define VARIANT_TRUE 1
#define VARIANT_FALSE 0

#define FORCEINLINE inline
#define CONSTEXPR constexpr

// -----------------------------------------------------------------------------
// 以下是“在非 Windows 上模拟 MSVC 关键字 / CRT 名字”的垫片，Windows 原生
// 编译时必须禁用：编译器 / SDK 自带原生定义——sprintf_s 映射会与 <cstdio>
// 的 C linkage 声明冲突；空的 __stdcall / __declspec 会破坏 WinAPI 签名；
// _strcmpi 在 Windows 是原生 CRT 函数，不该换成 strcasecmp。
// -----------------------------------------------------------------------------
#if !defined(_WIN32) && !defined(_WIN64)
#define _strcmpi strcasecmp
#define sprintf_s snprintf
#define __stdcall
#define __declspec(x)
#define __fastcall
#define __forceinline inline
#endif

// MinGW-w64 的 <cstdint> 链会在 _mingw.h 里提供 __forceinline；MSVC 则原生
// 提供。两种情况下都不应覆盖，仅在确实缺失时（个别独立 TU）补等价定义。
#if (defined(_WIN32) || defined(_WIN64)) && !defined(__forceinline)
#define __forceinline inline
#endif

// =============================================================================
// Disable copy/move
// =============================================================================

#define DISABLE_COPY(Class) \
    Class(const Class&) = delete; \
    Class& operator=(const Class&) = delete;

#define DISABLE_MOVE(Class) \
    Class(Class&&) = delete; \
    Class& operator=(Class&&) = delete;

#define DISABLE_COPY_AND_MOVE(Class) \
    DISABLE_COPY(Class); \
    DISABLE_MOVE(Class)

// =============================================================================
// Safe delete
// =============================================================================

#define SAFE_DELETE(p)  do { if (p) { delete (p); (p) = nullptr; } } while(0)
#define SAFE_DELETE_ARRAY(p) do { if (p) { delete[] (p); (p) = nullptr; } } while(0)

#define GameCreateArray(T, n) static_cast<T*>(YRMemory::Allocate(sizeof(T) * (n)))
#define GameDeleteArray(p) YRMemory::Deallocate(p)