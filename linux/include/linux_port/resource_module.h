#pragma once
#include "linux_port/win32_compat.h"

namespace fl_port {
HMODULE load_game_resource_module(const char* data_root, const char* name);
// Resource handles are separate from ELF loader handles. No code or imports in
// the input PE are executed. False means this is not a live resource module.
bool release_resource_module(HMODULE module);
}
