#include "linux_port/crash.h"
#include <csignal>
#include <unistd.h>

namespace
{
    void FatalSignal(int signal)
    {
        const char message[] = "Freelancer: fatal native signal; inspect the system core dump and game log.\n";
        const auto ignored = ::write(STDERR_FILENO, message, sizeof(message) - 1);
        (void)ignored;
        // SA_RESETHAND already restored the default action. The pending signal
        // terminates this thread/process once the handler returns.
        ::raise(signal);
    }
}

bool fl_port::install_crash_handlers()
{
    struct sigaction action{};
    action.sa_handler = FatalSignal;
    action.sa_flags = SA_RESETHAND;
    ::sigemptyset(&action.sa_mask);
    const int signals[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT};
    for (int signal : signals)
        if (::sigaction(signal, &action, nullptr) != 0) return false;
    return true;
}
