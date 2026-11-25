#pragma once
#include <string>

namespace fl_port {
// Initialize after the DATA/EULA gates and before registering client teardown.
// The process owner outlives ClientAtExitTeardown, including sound worker joins.
bool initialize_client_audio(std::string& error);
void shutdown_client_audio();
}
