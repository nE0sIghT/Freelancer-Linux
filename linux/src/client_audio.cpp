#include "linux_port/client_audio.h"
#include "linux_port/native_audio_factory.h"
#include "linux_port/sdl_audio_backend.h"
#include <SDL3/SDL.h>

namespace fl_port {
namespace {
class ClientAudio {
public:
    ~ClientAudio() { shutdown(); }
    bool initialize(std::string& error) {
        error.clear();
        if (backend_.is_initialized()) return true;
        if (default_audio_backend()) {
            error = "another native audio backend is already installed";
            return false;
        }
        AudioConfig config;
        config.null_backend = false;
        if (!backend_.init(config)) {
            error = SDL_GetError();
            return false;
        }
        const auto result = init_directsound_factory();
        if (result < 0) {
            error = "cannot register the native DirectSound factory";
            backend_.shutdown();
            return false;
        }
        owns_factory_ = result == S_OK;
        set_default_audio_backend(&backend_);
        return true;
    }
    void shutdown() {
        if (owns_factory_) shutdown_directsound_factory();
        owns_factory_ = false;
        if (default_audio_backend() == &backend_) set_default_audio_backend(nullptr);
        backend_.shutdown();
    }
    SDL_AudioDeviceID playback_device() const { return backend_.playback_device(); }
private:
    SdlAudioBackend backend_;
    bool owns_factory_ = false;
};
ClientAudio& owner() {
    // First use registers destruction before WinMain registers its atexit
    // callback. LIFO exit order keeps the backend alive during client cleanup.
    static ClientAudio runtime;
    return runtime;
}
}
bool initialize_client_audio(std::string& error) { return owner().initialize(error); }
std::uint32_t client_audio_playback_device() { return owner().playback_device(); }
void shutdown_client_audio() { owner().shutdown(); }
}
