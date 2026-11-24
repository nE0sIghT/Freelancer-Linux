#pragma once
#include "linux_port/win32_dx_macros.h"
#include "linux_port/win32_com_sdk_types.h"
#ifndef EXTERN_C
#define EXTERN_C extern "C"
#endif
// Use SDK format declarations, including the game's MP3-in-WAVE extensions.
#include "../../third_party/mingw-w64/include/mmreg.h"
static_assert(sizeof(WAVEFORMATEX) == 18, "RIFF/ACM format prefix is exactly 18 bytes");
typedef const WAVEFORMATEX* LPCWAVEFORMATEX;
