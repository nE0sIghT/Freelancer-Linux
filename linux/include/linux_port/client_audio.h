#pragma once
#include <cstdint>
#include <string>

namespace fl_port {
// Initialize after the DATA/EULA gates and before registering client teardown.
// The process owner outlives ClientAtExitTeardown, including sound worker joins.
bool initialize_client_audio(std::string& error);
std::uint32_t client_audio_playback_device();
void shutdown_client_audio();
}
