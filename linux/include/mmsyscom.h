#pragma once
#include "linux_port/win32_dx_macros.h"
#include "linux_port/win32_com_sdk_types.h"
#ifndef DECLARE_HANDLE
#define DECLARE_HANDLE(name) typedef HANDLE name
#endif
#include "../../third_party/mingw-w64/include/mmsyscom.h"
