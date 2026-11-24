#pragma once

// D3D8 native C++ COM vocabulary. DXVK Native uses ordinary virtual member calls;
// DACOM's separate stdcall interfaces retain their existing convention.
#include "linux_port/win32_compat.h"

#ifndef GUID_DEFINED
#define GUID_DEFINED
// The facade (win32_compat.h) owns the GUID definition; the marker above keeps
// a vendored windows_base.h GUID block inert if the full MinGW set is imported.
#endif

#ifndef WINBOOL
using WINBOOL = int; // legacy DDraw/D3D BOOL alias used by d3d8types.h
#endif

#ifndef WINSCW
#define WINSCW
#endif

// The SDK uses 32-bit integer literals even when the host's long is wider.
// Preserve its literal signedness instead of casting high-bit flags to LONG.
#ifndef __MSABI_LONG
#if __SIZEOF_LONG__ == 4
#define __MSABI_LONG(value) value##L
#else
#define __MSABI_LONG(value) value
#endif
#endif

#ifndef MAKE_HRESULT
#define MAKE_HRESULT(severity, facility, code) \
    static_cast<HRESULT>((static_cast<DWORD>(severity) << 31) | \
                        (static_cast<DWORD>(facility) << 16) | static_cast<DWORD>(code))
#endif

// --- upstream interface-macro vocabulary (original definitions) --------------
#ifndef _LINUX_PORT_WIN32_DX_MACROS
#define _LINUX_PORT_WIN32_DX_MACROS



// Legacy vocabulary the upstream d3d8.h signatures reference but the facade
// omits (names and layouts per the Windows SDK convention; layout-only):
#ifndef _LINUX_PORT_D3D_LEGACY_TYPES
#define _LINUX_PORT_D3D_LEGACY_TYPES
using HMONITOR = void*;      // monitor "handle" (opaque, like H*)
struct PALETTEENTRY { BYTE peRed, peGreen, peBlue, peFlags; };
struct RGNDATAHEADER {
  DWORD dwSize;
  DWORD iType;
  DWORD nCount;
  DWORD nRgnSize;
  RECT rcBound;
};
struct RGNDATA { RGNDATAHEADER rdh; char Buffer[1]; };
static_assert(sizeof(PALETTEENTRY) == 4, "native palette entry");
static_assert(sizeof(RGNDATAHEADER) == 32, "native region header");
#endif // _LINUX_PORT_D3D_LEGACY_TYPES

struct IUnknown
{
    virtual HRESULT QueryInterface(const GUID& /*riid*/, void** /*ppvObject*/) = 0;
    virtual ULONG AddRef() = 0;
    virtual ULONG Release() = 0;
};

#ifndef DECLARE_INTERFACE
#define DECLARE_INTERFACE(x) struct x
#endif
#ifndef DECLARE_INTERFACE_
#define DECLARE_INTERFACE_(x, y) struct x : public y
#endif

#ifndef STDMETHOD
// Native DXVK interface methods use the plain C++ member ABI.
#define STDMETHOD(name) virtual HRESULT name
#endif
#ifndef STDMETHOD_
#define STDMETHOD_(type, name) virtual type name
#endif

#ifndef PURE
#define PURE = 0
#endif
#ifndef THIS_
#define THIS_
#endif
#ifndef THIS
#define THIS
#endif
#ifndef BEGIN_INTERFACE
#define BEGIN_INTERFACE
#endif
#ifndef END_INTERFACE
#define END_INTERFACE
#endif

#ifndef DEFINE_GUID
#define DEFINE_GUID(name, l, w1, w2, b1, b2, b3, b4, b5, b6, b7, b8) \
    constexpr GUID name{ l, w1, w2, { b1, b2, b3, b4, b5, b6, b7, b8 } }
#endif

// C11 anonymous union/struct member-name macros used by the legacy SDK shape.
#ifndef DUMMYUNIONNAME
#define DUMMYUNIONNAME
#endif
#ifndef DUMMYSTRUCTNAME
#define DUMMYSTRUCTNAME
#endif
#ifndef DUMMYUNIONNAME2
#define DUMMYUNIONNAME2
#define DUMMYUNIONNAME3
#define DUMMYUNIONNAME4
#define DUMMYUNIONNAME5
#define DUMMYUNIONNAME6
#define DUMMYUNIONNAME7
#define DUMMYUNIONNAME8
#define DUMMYSTRUCTNAME2
#define DUMMYSTRUCTNAME3
#define __C89_NAMELESSUNIONNAME
#define __C89_NAMELESSUNIONNAME1
#define __C89_NAMELESSUNIONNAME2
#define __C89_NAMELESSUNIONNAME3
#define __C89_NAMELESSUNIONNAME4
#define __C89_NAMELESSUNIONNAME5
#define __C89_NAMELESSUNIONNAME6
#define __C89_NAMELESSUNIONNAME7
#define __C89_NAMELESSUNIONNAME8
#define __C89_NAMELESS
#endif
#endif // _LINUX_PORT_DX_COM_MACROS
