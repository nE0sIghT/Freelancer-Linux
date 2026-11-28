#pragma once
#include "linux_port/win32_compat.h"

struct IDirectPlay8Server;

namespace fl_port {
// Factories create a requested interface with its initial owned reference.
// Register before activation; unregister before unloading factory code.
using NativeComFactory = HRESULT (*)(REFIID, void**);
bool register_com_class(REFCLSID clsid, NativeComFactory factory);
bool unregister_com_class(REFCLSID clsid);
// The session and callbacks advance on the server's simulation thread.
void pump_directplay_server(IDirectPlay8Server* server);
}
