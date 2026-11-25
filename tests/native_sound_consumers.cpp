#include "dacom.h"
#include "soundmanager.h"
#include "soundstreamer.h"
#include "linux_port/module_loader.h"
#include "linux_port/native_audio_factory.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

static void require(bool ok, const char* reason)
{
    if (!ok) { std::fprintf(stderr, "sound consumers: FAIL %s\n", reason); std::exit(1); }
    std::printf("OK %s\n", reason); std::fflush(stdout);
}
int main(int argc, char** argv)
{
    require(argc == 2 || (argc == 3 && std::strcmp(argv[2], "--own-device") == 0),
        "module directory and optional own-device mode");
    const bool own_device = argc == 3;
    const auto directory = std::filesystem::absolute(argv[1]);
    require(SDL_Init(SDL_INIT_VIDEO), "actual SDL video initialization");
    auto window = SDL_CreateWindow("Native sound consumer acceptance", 64, 64, SDL_WINDOW_HIDDEN);
    require(window, "actual native host window");
    require(fl_port::init_directsound_factory() >= 0, "explicit host factory setup");
    auto dacom = fl_port::load_module(directory / "libdacom.so");
    require(bool(dacom), "actual DACOM module");
    auto* components = DACOM_Acquire();
    require(components, "actual component manager");
    const auto config = "[DACOM]\nIgnoreDACOMEnv=true\nDllPath=" + directory.string() +
        "\n[Libraries]\nReadFile.dll\nSoundManager.dll\nSoundStreamer.dll\n";
    require(components->SetINIConfig(config.c_str(), 2) == GR_OK, "actual sound module configuration");
    FAGGDESC14 sound_desc{sizeof(FAGGDESC14), "SoundManager", nullptr, nullptr, 0};
    ISoundManager* sound{};
    require(components->CreateInstance(reinterpret_cast<AGGDESC*>(&sound_desc),
        reinterpret_cast<void**>(&sound)) == GR_OK && sound, "actual SoundManager instance");
    unsigned short format[4]{};
    require(sound->GetPcmFormat(format) == GR_OK && format[0] == 2 &&
        format[2] == 22050 && format[3] == 2, "public default PCM format");
    require(sound->StartupDevice(reinterpret_cast<HWND>(window), 0x800) == GR_OK,
        "real SoundManager software device startup");
    IDirectSound* direct{};
    require(sound->GetDirectSound(&direct) == GR_OK && direct, "owned device from actual manager");
    DSCAPS caps{}; caps.dwSize = sizeof(caps);
    require(direct->GetCaps(&caps) == 0, "actual DirectSound interface is live");
    FAGGDESC14 streamer_desc{sizeof(FAGGDESC14), "SoundStreamer", nullptr, nullptr, 0};
    IStreamer2* streamer{};
    require(components->CreateInstance(reinterpret_cast<AGGDESC*>(&streamer_desc),
        reinterpret_cast<void**>(&streamer)) == GR_OK && streamer, "actual SoundStreamer instance");
    FStreamerInitDesc initialize{sizeof(FStreamerInitDesc), own_device ? nullptr : direct,
        reinterpret_cast<HWND>(window), 0, 0, 1.0f};
    require(streamer->InitializeDevice(&initialize) != 0,
        own_device ? "streamer opens its own device and activates worker" : "actual streamer worker activates");
    direct->Release();
    require(streamer->Release() == 0, "ordinary streamer release stops and joins worker");
    require(sound->ShutdownDevice() == GR_OK, "actual manager device shutdown");
    require(sound->Release() == 0, "ordinary manager release");
    require(components->Shutdown() == GR_OK, "actual component factory teardown");
    fl_port::shutdown_directsound_factory();
    fl_port::unload_module(*dacom);
    SDL_DestroyWindow(window); SDL_Quit();
    std::puts("Actual sound consumer initialization and ordinary teardown completed");
}
