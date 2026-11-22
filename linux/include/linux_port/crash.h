#pragma once
namespace fl_port
{
    // Native faults remain fatal; no C++ unwinding or game cleanup runs in a signal handler.
    bool install_crash_handlers();
}
