// Actual SoundManager metadata/lifecycle for independently wrapped synthetic MP3.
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
#include <iterator>
#include <vector>

static void require(bool ok, const char* reason) {
    if (!ok) { std::fprintf(stderr, "MP3 RIFF: %s\n", reason); std::exit(1); }
}
static void u16(std::vector<unsigned char>& out, unsigned value) {
    out.push_back(value); out.push_back(value >> 8);
}
static void u32(std::vector<unsigned char>& out, unsigned value) {
    for (unsigned i = 0; i < 4; ++i) out.push_back(value >> (i * 8));
}
static void tag(std::vector<unsigned char>& out, const char* value) {
    out.insert(out.end(), value, value + 4);
}
static unsigned mpeg_samples(const std::vector<unsigned char>& source, unsigned channels) {
    // LAME fixtures are raw MPEG-2 Layer III, 22050 Hz, without ID3 or Xing.
    static constexpr unsigned rates[]{0,8,16,24,32,40,48,56,64,80,96,112,128,144,160};
    std::size_t cursor = 0; unsigned frames = 0;
    while (cursor < source.size()) {
        require(source.size() - cursor >= 4, "complete MPEG frame header");
        const unsigned h = (unsigned(source[cursor]) << 24) | (unsigned(source[cursor+1]) << 16) |
            (unsigned(source[cursor+2]) << 8) | source[cursor+3];
        const unsigned index = (h >> 12) & 15;
        require((h & 0xfffe0c00u) == 0xfff20000u && index > 0 && index < 15,
            "independent MPEG-2 Layer III 22050 Hz header");
        require((((h >> 6) & 3) == 3) == (channels == 1), "MPEG channel mode");
        const unsigned bytes = 72000 * rates[index] / 22050 + ((h >> 9) & 1);
        require(bytes >= 4 && bytes <= source.size() - cursor, "complete MPEG frame");
        cursor += bytes; ++frames;
    }
    require(frames > 0, "nonempty MPEG frame sequence");
    return frames * 576;
}
static void write_riff(const std::filesystem::path& path, const std::vector<unsigned char>& mp3,
                       unsigned channels, unsigned trim, unsigned fact) {
    std::vector<unsigned char> chunks;
    tag(chunks, "fmt "); u32(chunks, 30);
    u16(chunks, 0x55); u16(chunks, channels); u32(chunks, 22050);
    u32(chunks, channels * 8000); u16(chunks, 1); u16(chunks, 0); u16(chunks, 12);
    // MPEGLAYER3WAVEFORMAT extension: MPEG id, padding policy, block size/count/delay.
    u16(chunks, 1); u32(chunks, 2); u16(chunks, channels * 208); u16(chunks, 1); u16(chunks, 0);
    if (trim) { tag(chunks, "trim"); u32(chunks, 4); u32(chunks, trim); }
    if (fact) { tag(chunks, "fact"); u32(chunks, 4); u32(chunks, fact); }
    tag(chunks, "data"); u32(chunks, mp3.size());
    chunks.insert(chunks.end(), mp3.begin(), mp3.end());
    std::vector<unsigned char> bytes;
    tag(bytes, "RIFF"); u32(bytes, 4 + chunks.size()); tag(bytes, "WAVE");
    bytes.insert(bytes.end(), chunks.begin(), chunks.end());
    std::ofstream out(path, std::ios::binary);
    require(bool(out.write(reinterpret_cast<const char*>(bytes.data()), bytes.size())), "write synthetic RIFF");
}
int main(int argc, char** argv) {
    require(argc == 5, "module, fixture directory, mono MP3 and stereo MP3 arguments");
    const auto modules = std::filesystem::absolute(argv[1]);
    const auto fixtures = std::filesystem::absolute(argv[2]);
    std::filesystem::create_directories(fixtures);
    require(SDL_Init(SDL_INIT_VIDEO), "SDL initialization");
    auto* window = SDL_CreateWindow("MP3 RIFF consumer", 64, 64, SDL_WINDOW_HIDDEN);
    require(window, "real window");
    require(fl_port::init_directsound_factory() >= 0, "native DirectSound factory");
    auto dacom = fl_port::load_module(modules / "libdacom.so"); require(bool(dacom), "DACOM");
    auto* manager = DACOM_Acquire(); require(manager, "component manager");
    const auto config = "[DACOM]\nIgnoreDACOMEnv=true\nDllPath=" + modules.string() +
        "\n[Libraries]\nReadFile.dll\nSoundManager.dll\n";
    require(manager->SetINIConfig(config.c_str(), 2) == GR_OK, "real module registration");
    FAGGDESC14 descriptor{sizeof(FAGGDESC14), "SoundManager", nullptr, nullptr, 0};
    ISoundManager* sound{};
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&descriptor),
        reinterpret_cast<void**>(&sound)) == GR_OK && sound, "real sound manager");
    require(sound->StartupDevice(reinterpret_cast<HWND>(window), 0x800) == GR_OK, "device startup");
    for (unsigned channels : {1u, 2u}) {
        std::ifstream input(argv[channels + 2], std::ios::binary);
        std::vector<unsigned char> mp3{std::istreambuf_iterator<char>(input), {}};
        const unsigned total = mpeg_samples(mp3, channels);
        require(total > 2000, "sufficient synthetic frames");
        struct Case { unsigned trim, fact, frames; };
        const Case cases[]{{0,0,total}, {100,0,total-100}, {0,1000,1000},
            {100,1000,1000}, {total-500,1000,500}};
        for (const auto& item : cases) {
            const auto path = fixtures / ("mp3-" + std::to_string(channels) + "-" +
                std::to_string(item.trim) + "-" + std::to_string(item.fact) + ".wav");
            write_riff(path, mp3, channels, item.trim, item.fact);
            const auto name = path.string();
            FFileSystemDesc file{}; file.Size = kFileSystemDescExtendedSize; // DOS descriptor prefix; the MEM-only tail is not supplied.
             file.ComponentName = "FileSystem";
            file.Implementation = "DOS"; file.Path = name.c_str(); file.Access = 0x80000000u;
            file.ShareMode = 1; file.Creation = 3; file.Flags = 0x08000080u; file.Field30 = 0xffffffffu;
            IFileSystem* system{};
            require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&file),
                reinterpret_cast<void**>(&system)) == GR_OK && system, "real file-bound filesystem");
            const int id = sound->CreateArchetypeFromWav(system, 0);
            require(id > 0, "actual compressed WAV archetype");
            ISoundArchetype* archetype{};
            require(sound->QueryArchetype(id, reinterpret_cast<void**>(&archetype)) == GR_OK &&
                archetype, "actual archetype query");
            std::array<unsigned short, 4> format{}; archetype->GetFormat(format.data());
            require(format == std::array<unsigned short,4>{static_cast<unsigned short>(channels),
                2,22050,static_cast<unsigned short>(channels*2)}, "exact public decoded format");
            std::printf("channels=%u trim=%u fact=%u expected=%u actual=%lu\n", channels,
                item.trim, item.fact, item.frames, archetype->GetNumFrames());
            require(archetype->GetNumFrames() == item.frames && archetype->IsReady(),
                "independent MPEG frame count, leading trim then fact cap");
            archetype->Release();
            require(sound->DestroyArchetype(id) == GR_OK, "archetype destruction"); system->Release();
        }
    }
    require(sound->ShutdownDevice() == GR_OK, "device shutdown"); sound->Release();
    require(manager->Shutdown() == GR_OK, "component shutdown");
    fl_port::shutdown_directsound_factory(); fl_port::unload_module(*dacom);
    SDL_DestroyWindow(window); SDL_Quit();
}
