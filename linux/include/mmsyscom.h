#pragma once
#include "linux_port/win32_dx_macros.h"
#include "linux_port/win32_com_sdk_types.h"
#ifndef DECLARE_HANDLE
#define DECLARE_HANDLE(name) typedef HANDLE name
#endif
#include "../../third_party/mingw-w64/include/mmsyscom.h"
// WinMM normally supplies this alias before msacm.h uses its driver FOURCCs.
#ifndef mmioFOURCC
#define mmioFOURCC(ch0, ch1, ch2, ch3) MAKEFOURCC(ch0, ch1, ch2, ch3)
#endif
