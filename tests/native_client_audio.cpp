// Independent lifecycle contract for the real native client audio owner.
#include "linux_port/client_audio.h"
#include "linux_port/audio_backend.h"
#include "linux_port/module_loader.h"
#include "dacom.h"
#include "soundmanager.h"
#include "soundstreamer.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <utility>

static ICOManager* manager;
static ISoundManager* sound;
static IStreamer2* streamer;
static SDL_Window* window;
static fl_port::ModuleHandle dacom;
static void require(bool ok, const char* message) {
    if (!ok) { std::fprintf(stderr, "client audio: %s\n", message); std::abort(); }
}
static void client_exit() {
    // This has the same registration order as ClientAtExitTeardown in WinMain.
    auto* backend = fl_port::default_audio_backend();
    require(backend && backend->is_initialized() && (SDL_WasInit(SDL_INIT_AUDIO) != 0),
        "audio owner survives into the actual consumer exit callback");
    require(streamer->Release() == 0, "actual worker stops and joins at exit");
    require(sound->ShutdownDevice() == GR_OK && sound->Release() == 0, "actual sound shutdown");
    require(manager->Shutdown() == GR_OK, "actual factory shutdown");
    fl_port::unload_module(dacom); SDL_DestroyWindow(window);
    // Deliberately keep SDL's audio reference for its real owner to release.
    std::puts("actual sound cleanup ran before native audio owner teardown");
}
static void after_owner_exit() {
    require(!fl_port::default_audio_backend() && !SDL_WasInit(SDL_INIT_AUDIO),
        "native owner releases its callback device after client cleanup");
}
int main(int argc, char** argv) {
    require(argc == 3, "module path and lifecycle mode");
    require(std::atexit(after_owner_exit) == 0, "post-owner exit observation");
    std::string error;
    const bool failed_device = std::string(argv[2]) == "failure";
    if (failed_device) {
        require(!fl_port::initialize_client_audio(error) && !error.empty(),
            "actual device startup error is reported");
        require(!fl_port::default_audio_backend(), "failed startup leaves no installed backend");
    }
    if (!failed_device) {
        require(fl_port::initialize_client_audio(error), error.c_str());
        auto* backend = fl_port::default_audio_backend();
        require(backend && backend->is_initialized(), "real callback backend installed");
        require(fl_port::initialize_client_audio(error) && fl_port::default_audio_backend() == backend,
            "repeated initialization retains the same owner");
        if (std::string(argv[2]) == "explicit") {
            fl_port::shutdown_client_audio();
            require(!fl_port::default_audio_backend() && !SDL_WasInit(SDL_INIT_AUDIO),
                "explicit shutdown drops owned audio reference");
            require(fl_port::initialize_client_audio(error), "ordinary reinitialization");
        }
    }
    // WinMain registers client cleanup before DALib loads the sound modules.
    if (!failed_device) require(std::atexit(client_exit) == 0, "early client exit registration");
    require(SDL_Init(SDL_INIT_VIDEO), "video initialization");
    window = SDL_CreateWindow("Client audio exit", 64, 64, SDL_WINDOW_HIDDEN);
    require(window, "actual SDL window");
    const auto modules = std::filesystem::absolute(argv[1]);
    auto loaded = fl_port::load_module(modules / "libdacom.so"); require(bool(loaded), "DACOM load");
    dacom = std::move(*loaded); manager = DACOM_Acquire(); require(manager, "component manager");
    const auto config = "[DACOM]\nIgnoreDACOMEnv=true\nDllPath=" + modules.string() +
        "\n[Libraries]\nReadFile.dll\nSoundManager.dll\nSoundStreamer.dll\n";
    require(manager->SetINIConfig(config.c_str(), 2) == GR_OK, "real component registration");
    FAGGDESC14 descriptor{sizeof(FAGGDESC14), "SoundManager", nullptr, nullptr, 0};
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&descriptor),
        reinterpret_cast<void**>(&sound)) == GR_OK && sound, "actual sound manager");
    if (failed_device) {
        require(sound->StartupDevice(reinterpret_cast<HWND>(window), 0x113) != GR_OK,
            "unavailable device is reported through the real sound consumer");
        require(sound->ShutdownDevice() == GR_OK && sound->Release() == 0,
            "failed actual sound device can be released normally");
        require(manager->Shutdown() == GR_OK, "failed startup factory cleanup");
        fl_port::unload_module(dacom); SDL_DestroyWindow(window);
        return 0;
    }
    require(sound->StartupDevice(reinterpret_cast<HWND>(window), 0x113) == GR_OK,
        "real device activation through the client-owned factory");
    IDirectSound* direct{};
    require(sound->GetDirectSound(&direct) == GR_OK && direct, "actual DirectSound");
    FAGGDESC14 stream_descriptor{sizeof(FAGGDESC14), "SoundStreamer", nullptr, nullptr, 0};
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&stream_descriptor),
        reinterpret_cast<void**>(&streamer)) == GR_OK && streamer, "actual streamer");
    FStreamerInitDesc init{sizeof(FStreamerInitDesc), direct, reinterpret_cast<HWND>(window), 0,0,1.f};
    require(streamer->InitializeDevice(&init) != 0, "actual worker activation"); direct->Release();
    // Main returns without manual owner teardown: exit registration owns order.
}
