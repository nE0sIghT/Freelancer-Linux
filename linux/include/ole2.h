#pragma once
// Native resolver for the upstream <ole2.h> include (pulled by the vendored
// wine/mingw dplay8.h/dpaddr.h). We reproduce ONLY the macro vocabulary those
// headers need (COM class-context constants + the DPN HRESULT machinery lives
// in dplay8.h itself but relies on MAKE_HRESULT from winerror.h); the full
// OLE-automation runtime family (oleauto.h/oleidl.h/oaidl.h and the Ole* entry
// points) stays pending and unimplemented at this boundary.
#include "linux_port/win32_dx_macros.h"
#include "linux_port/win32_com_sdk_types.h"
#include "../../third_party/mingw-w64/include/winerror.h"
#ifndef LPUNKNOWN
struct IUnknown;
using LPUNKNOWN = IUnknown*;
#endif
#ifndef CLSCTX_INPROC_SERVER
#define CLSCTX_INPROC_SERVER   1
#endif
// Names/values per the installed mingw combaseapi.h (ole2.h consumer set).
#ifndef CLSCTX_INPROC_HANDLER
#define CLSCTX_INPROC_HANDLER  2
#endif
#ifndef CLSCTX_LOCAL_SERVER
#define CLSCTX_LOCAL_SERVER    4
#endif
#define CLSCTX_INPROC          (CLSCTX_INPROC_SERVER | CLSCTX_INPROC_HANDLER)
#define CLSCTX_ALL             (CLSCTX_INPROC | CLSCTX_LOCAL_SERVER)
