#include "dacom.h"
#include "readfile.h"
#include "soundmanager.h"
#include "linux_port/module_loader.h"
#include "linux_port/native_audio_factory.h"
#include <SDL3/SDL.h>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

static void require(bool ok, const char* reason)
{
    if (!ok) { std::fprintf(stderr, "RIFF consumer: FAIL %s\n", reason); std::exit(1); }
}
static void u16(std::vector<unsigned char>& bytes, std::uint16_t value)
{
    bytes.push_back(value & 255); bytes.push_back(value >> 8);
}
static void u32(std::vector<unsigned char>& bytes, std::uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i) bytes.push_back((value >> (8 * i)) & 255);
}
static void tag(std::vector<unsigned char>& bytes, const char* value)
{
    bytes.insert(bytes.end(), value, value + 4);
}
static void write_wave(const std::filesystem::path& path, bool extended)
{
    std::vector<unsigned char> chunks;
    tag(chunks, "fmt "); u32(chunks, extended ? 18 : 16);
    u16(chunks, 1); u16(chunks, 1); u32(chunks, 8000); u32(chunks, 16000);
    u16(chunks, 2); u16(chunks, 16);
    if (extended) u16(chunks, 0);
    tag(chunks, "data"); u32(chunks, 16);
    for (auto sample : std::array<std::int16_t, 8>{0, 4096, 8192, 4096, 0, -4096, -8192, -4096})
        u16(chunks, static_cast<std::uint16_t>(sample));
    std::vector<unsigned char> bytes;
    tag(bytes, "RIFF"); u32(bytes, 4 + chunks.size()); tag(bytes, "WAVE");
    bytes.insert(bytes.end(), chunks.begin(), chunks.end());
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    require(bool(file), "write synthetic standard PCM WAV");
}
int main(int argc, char** argv)
{
    require(argc == 3, "module and fixture directories");
    const auto modules = std::filesystem::absolute(argv[1]);
    const auto fixtures = std::filesystem::absolute(argv[2]);
    std::filesystem::create_directories(fixtures);
    require(SDL_Init(SDL_INIT_VIDEO), "actual SDL initialization");
    auto* window = SDL_CreateWindow("RIFF consumer", 64, 64, SDL_WINDOW_HIDDEN);
    require(window, "actual SDL window");
    require(fl_port::init_directsound_factory() >= 0, "explicit host factory");
    auto dacom = fl_port::load_module(modules / "libdacom.so");
    require(bool(dacom), "actual DACOM");
    auto* manager = DACOM_Acquire(); require(manager, "actual component manager");
    const auto config = "[DACOM]\nIgnoreDACOMEnv=true\nDllPath=" + modules.string() +
        "\n[Libraries]\nReadFile.dll\nSoundManager.dll\n";
    require(manager->SetINIConfig(config.c_str(), 2) == GR_OK, "load real modules");
    FAGGDESC14 descriptor{sizeof(FAGGDESC14), "SoundManager", nullptr, nullptr, 0};
    ISoundManager* sound{};
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&descriptor),
        reinterpret_cast<void**>(&sound)) == GR_OK && sound, "real sound manager");
    require(sound->StartupDevice(reinterpret_cast<HWND>(window), 0x800) == GR_OK,
        "software device startup");
    for (bool extended : {false, true}) {
        const auto path = fixtures / (extended ? "pcm-format18.wav" : "pcm-format16.wav");
        write_wave(path, extended);
        const auto name = path.string();
        FFileSystemDesc file{}; file.Size = kFileSystemDescExtendedSize; file.ComponentName = "FileSystem";
        file.Implementation = "DOS"; file.Path = name.c_str(); file.Access = 0x80000000u;
        file.ShareMode = 1; file.Creation = 3; file.Flags = 0x08000080u; file.Field30 = 0xffffffffu;
        IFileSystem* system{};
        require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&file),
            reinterpret_cast<void**>(&system)) == GR_OK && system, "actual file-bound DOS filesystem");
        const int id = sound->CreateArchetypeFromWav(system, 0);
        require(id > 0, "load the standard WAV through real consumer");
        ISoundArchetype* archetype{};
        require(sound->QueryArchetype(id, reinterpret_cast<void**>(&archetype)) == GR_OK && archetype,
            "actual archetype");
        std::array<unsigned short, 4> format{};
        archetype->GetFormat(format.data()); // The original method's return is incidental data.
        require(format == std::array<unsigned short, 4>{1, 2, 8000, 2}, "exact public PCM shape");
        require(archetype->GetNumFrames() == 8 && archetype->GetChannelCount() == 1,
            "exact eight mono frames");
        require(archetype->GetDurationMs() == 1 && archetype->IsReady(), "duration and readiness");
        archetype->Release();
        require(sound->DestroyArchetype(id) == GR_OK, "ordinary archetype destruction");
        system->Release();
    }
    constexpr unsigned long rate = 44100;
    constexpr unsigned long frames = rate * 100;
    std::array<unsigned short, 4> format{1, 2, rate, 2};
    std::vector<std::int16_t> samples(frames);
    const int id = sound->CreateArchetypePcm(format.data(), samples.size() * sizeof(samples[0]),
                                             0, frames, samples.data(), 0);
    require(id > 0, "create 100 seconds of PCM");
    ISoundArchetype* archetype{};
    require(sound->QueryArchetype(id, reinterpret_cast<void**>(&archetype)) == GR_OK && archetype,
            "query the long PCM archetype");
    require(archetype->GetDurationMs() == 100000, "PCM duration preserves the complete frame count");
    archetype->Release();
    require(sound->DestroyArchetype(id) == GR_OK, "destroy the long PCM archetype");

    require(sound->ShutdownDevice() == GR_OK, "device shutdown"); sound->Release();
    require(manager->Shutdown() == GR_OK, "component teardown");
    fl_port::shutdown_directsound_factory(); fl_port::unload_module(*dacom);
    SDL_DestroyWindow(window); SDL_Quit();
    std::puts("Standard PCM fmt16/fmt18 metadata and lifecycle verified");
}
