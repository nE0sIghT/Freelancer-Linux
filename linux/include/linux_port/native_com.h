#pragma once
#include "linux_port/win32_compat.h"

struct IDirectPlay8Server;
struct IDirectPlay8Client;

namespace fl_port {
// Factories create a requested interface with its initial owned reference.
// Register before activation; unregister before unloading factory code.
using NativeComFactory = HRESULT (*)(REFIID, void**);
bool register_com_class(REFCLSID clsid, NativeComFactory factory);
bool unregister_com_class(REFCLSID clsid);
// The session and callbacks advance on the server's simulation thread.
void pump_directplay_server(IDirectPlay8Server* server);
void pump_directplay_client(IDirectPlay8Client* client);
void set_directplay_client_source_port(IDirectPlay8Client* client, unsigned long port);
}
