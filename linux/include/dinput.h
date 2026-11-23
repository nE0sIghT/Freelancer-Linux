#pragma once
// Port-side wrapper: supplies the COM/OLE vocabulary (IUnknown, STDMETHOD
// macros, GUID type, MAKE_HRESULT machinery from the vendored winerror.h)
// before the unchanged vendored SDK header. The vendored dinput.h keeps the
// Wine-project notices; LGPL-2.1-or-later terms as in the snapshot third_party.

#include "linux_port/win32_compat.h"
#include "linux_port/win32_file.h"
#include "linux_port/win32_dx_macros.h"
#include "linux_port/win32_com_sdk_types.h"
#include "ole2.h"

// The upstream chain supplies FIELD_OFFSET via objbase.h -> ntdef.h
// (definition under __GNUC__: __builtin_offsetof). The port wrapper stands in
// for that leg so the vendored dinput.h's DIMOFS_*/DIJOFS_* offsets compile
// unchanged.
#ifndef FIELD_OFFSET
#define FIELD_OFFSET(Type, Field) __builtin_offsetof(Type, Field)
#endif
#ifndef OFFSET_OF
#define OFFSET_OF(Type, Field) FIELD_OFFSET(Type, Field)
#endif

#include "../../third_party/mingw-w64/include/dinput.h"

// --- host correction for the header's "special property GUIDs" trick ---------
// The unchanged vendored header defines DIPROP_BUFFERSIZE etc. as
// `(*(const GUID *)(1))` — in the Windows build the small int stands for the
// DirectInput property id and the C++ form never survives evaluation on a
// demand-paged host (reading a GUID from address 1 faults; verified with a
// SIGSEGV on this toolchain). The port therefore re-binds MAKEDIPROP after the
// include to a static table of GUIDs whose Data1 carries the property id
// (the documented DirectInput convention: DIPROP_* are small numeric ids);
// consumers/providers compare with IsEqualGUID. Nothing on disk diverges from
// the vendored header; this is port-side glue.
#ifndef LINUX_PORT_DINPUT_PROPS
#define LINUX_PORT_DINPUT_PROPS
namespace linux_port_detail {
// Port-side DEFINITION of the header's "special property GUIDs" (ids go up to
// 26 in DIPROP_TYPENAME; the table covers 0..31 immutably). A property
// pseudo-GUID carries its numeric id in Data1 and zeroes elsewhere; every TU
// including this wrapper (window facade, client consumers, provider) sees the
// same constexpr objects, so IsEqualGUID comparisons are coherent across the
// boundary. Out-of-range ids clamp to slot 0 rather than fabricating reads.
constexpr GUID k_di_prop_table[32] = {
    {0u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {1u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {2u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {3u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {4u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {5u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {6u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {7u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {8u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {9u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {10u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {11u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {12u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {13u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {14u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {15u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {16u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {17u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {18u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {19u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {20u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {21u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {22u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {23u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {24u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {25u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {26u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {27u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {28u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {29u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {30u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
    {31u, 0u, 0u, {0u,0u,0u,0u,0u,0u,0u,0u}},
};
inline const GUID& di_prop(unsigned id) {
    return k_di_prop_table[id < 32u ? id : 0u];
}
} // namespace
#undef MAKEDIPROP
#define MAKEDIPROP(prop) (linux_port_detail::di_prop((unsigned)(prop)))
#endif
