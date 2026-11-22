#pragma once
// Minimal COM/SDK typedef block the DirectPlay/DirectSound vendored headers
// need but the bring-up facade omits. Names/layouts per the Windows SDK
// convention (windef.h); no API behaviour declared here.
#ifndef WIN32_COM_SDK_TYPES
#define WIN32_COM_SDK_TYPES
using PDWORD  = DWORD*;
using PWORD   = WORD*;
using PBYTE   = BYTE*;
using PVOID   = void*;
using LPCSTR  = const char*;
using LPSTR   = char*;
using LPCWSTR = const WCHAR*;
using LPGUID  = GUID*;
#endif
using PWSTR  = wchar_t*;
using PSTR   = char*;
using LPLONG = LONG*;
using LPUNKNOWN = IUnknown*;  // SDK ole2.h binding (COM base already declared by win32_dx_macros.h)
// SDK wtypes/windef LP32 alias (winerror.h MAKE_HRESULT machinery)
#ifndef __LONG32
#define __LONG32 int
#endif
// GCC has no MS __thiscall spelling; the vendored wine/mingw dsound.h
// references it. Scope a narrow preprocessor alias for non-clang compilers
// only (clang accepts the -fms-extensions keyword form).
#if defined(__GNUC__) && !defined(__clang__) && !defined(__thiscall)
#define __thiscall
#endif
// SDK windef.h alias for 32-bit integer literals in macro definitions.
#ifndef __MSABI_LONG
#define __MSABI_LONG(x) ((LONG)(x))
#endif
