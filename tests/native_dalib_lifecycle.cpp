// Real DALib ownership and caller-selected audio failure policy, without game data.
#include "DALib.h"
#include "linux_port/audio_backend.h"
#include "linux_port/client_audio.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace {
unsigned warnings;
bool continue_without_audio;

void require(bool ok, const char* reason)
{
    if (!ok)
    {
        std::fprintf(stderr, "DALib lifecycle: %s\n", reason);
        std::exit(1);
    }
}

bool __cdecl warning_policy(unsigned code, const char* text)
{
    require(code == 0xd3 && text == nullptr, "documented audio warning arguments");
    ++warnings;
    return continue_without_audio;
}
}

int main(int argc, char** argv)
{
    require(argc == 3, "module directory and lifecycle mode");
    const std::string mode = argv[2];
    const bool device = mode == "success";
    continue_without_audio = mode == "no-device-continue";
    require(device || continue_without_audio || mode == "no-device-abort", "known fixture mode");
    std::filesystem::current_path(std::filesystem::absolute(argv[1]));
    require(SDL_Init(SDL_INIT_VIDEO), "SDL video");
    auto* window = SDL_CreateWindow("DALib lifecycle", 64, 64, SDL_WINDOW_HIDDEN);
    require(window != nullptr, "real SDL host window");

    std::string error;
    const bool initialized = fl_port::initialize_client_audio(error);
    require(initialized == device, "actual SDL device initialization result");
    if (!device)
        require(!error.empty() && !fl_port::default_audio_backend(), "device failure is explicit");

    // This is the documented host policy boundary, not a replacement audio service.
    ::CriticalWarningFn = warning_policy;
    const bool started = DALib::Startup(reinterpret_cast<HWND>(window), "DACOM.INI");
    require(started == (device || continue_without_audio), "Startup follows caller audio-failure policy");
    require(warnings == (device ? 0u : 1u), "warning policy invoked exactly for missing audio");
    require(DALib::Engine && DALib::Pipeline && DALib::MatAnimLibrary && DALib::VMeshLibrary,
            "actual non-audio subsystem globals acquired");
    require((DALib::Sound != nullptr) == device && (DALib::Streamer != nullptr) == device,
            "failed audio consumers dropped instead of advertised as ready");

    // No fixture-owned releases of DALib's acquired component references.
    DALib::Shutdown(reinterpret_cast<HWND>(window));
    require(!DALib::MatAnimLibrary && !DALib::VMeshLibrary,
            "Shutdown clears its acquired material-animation and mesh library references");
    require(!DALib::Dacom && !DALib::Engine && !DALib::Pipeline && !DALib::Sound && !DALib::Streamer,
            "ordinary Shutdown clears subsystem globals");
    ::CriticalWarningFn = nullptr;
    fl_port::shutdown_client_audio();
    SDL_DestroyWindow(window);
    SDL_Quit();
    std::puts("original DALib lifecycle and explicit caller policy passed");
}
