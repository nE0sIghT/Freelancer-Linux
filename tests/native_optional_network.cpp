// Actual DALib client construction must work before warning handlers exist.
#include "dalib_net.h"
#include "linux_port/native_com.h"
#include <cstdio>

namespace {
CDPClient startupClient;
unsigned activations, warnings, failures;
void check(bool result, const char* name) {
    std::printf("%s %s\n", result ? "OK" : "FAIL", name);
    failures += !result;
}
HRESULT unavailable(REFIID iid, void** output) {
    ++activations;
    check(iid == IID_IDirectPlay8Client,"activation requests actual DirectPlay client IID");
    *output = nullptr;
    return E_FAIL;
}
bool warning(unsigned int id, const char*) {
    ++warnings;
    check(id == 0xd4,"multiplayer error retains original warning ID");
    return false;
}
}
int main() {
    check(CriticalWarningFn == nullptr,"startup does not need a warning callback");
    check(fl_port::register_com_class(CLSID_DirectPlay8Client,unavailable),
          "install explicit failing transport factory");
    {
        CDPClient client;
        check(activations == 0,"constructing single-player client does not activate transport");
        check(client.GetClient() == nullptr && activations == 1 && warnings == 0,
              "capability probe fails safely without startup UI");
        check(!client.EnumerateHosts() && activations == 2 && warnings == 0,
              "unavailable multiplayer is safe without warning handler");
        check(client.GetConnectResult() < 0,"failed activation records failure");
        CriticalWarningFn = warning;
        check(!client.EnumerateHosts() && activations == 3 && warnings == 1,
              "explicit multiplayer request reports failure once");
        client.Cleanup();
        CriticalWarningFn = nullptr;
    }
    check(fl_port::unregister_com_class(CLSID_DirectPlay8Client),"unregister test factory");
    check(startupClient.GetClient() != nullptr && activations == 3 && warnings == 1,
          "the built-in provider is available after removing the failing override");
    return failures ? 1 : 0;
}
