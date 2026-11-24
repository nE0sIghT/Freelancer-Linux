#pragma once
#include "linux_port/native_com.h"

namespace fl_port {
// One host owns factory registration in the shared native audio runtime.
// Register before activation; release sound objects and unregister before unload.
// Repeated init returns S_FALSE and adds no separate ownership reference.
HRESULT init_directsound_factory();
void shutdown_directsound_factory();
}
