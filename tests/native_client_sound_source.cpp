#include "DALib.h"
#include "common_id.h"
#include "dacom.h"
#include "dacom_iids.h"
#include "menu_sound_arch.h"
#include "perf_options.h"
#include "readfile.h"
#include "sound_archetype.h"
#include "sound_config.h"
#include "soundmanager.h"
#include "soundstreamer.h"

#include "linux_port/audio_backend.h"
#include "linux_port/module_loader.h"
#include "linux_port/native_audio_factory.h"
#include "linux_port/sdl_audio_backend.h"

#include <SDL3/SDL.h>

#include <array>
#include <chrono>
#include <cmath>
#include <limits>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

static std::filesystem::path g_disk_output;

static constexpr unsigned kOutputRate = 44100;
static constexpr unsigned short kOutputChannels = 2;
static constexpr std::size_t kAnalyzeFrames = 11025;

static void require(bool ok, const char* reason)
{
    if (!ok) {
        std::fprintf(stderr, "native client sound source: FAIL %s\n", reason);
        std::fflush(stderr);
        std::exit(1);
    }
    std::printf("OK %s\n", reason);
    std::fflush(stdout);
}

static unsigned float_bits(float value)
{
    unsigned bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

static std::size_t file_size_or_zero(const std::filesystem::path& path)
{
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) || !std::filesystem::is_regular_file(path, ec))
        return 0;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec)
        return 0;
    return static_cast<std::size_t>(size);
}

static unsigned short read_u16_le(const unsigned char* bytes)
{
    unsigned short value = 0;
    std::memcpy(&value, bytes, sizeof(value));
    return value;
}

static std::uint32_t read_u32_le(const unsigned char* bytes)
{
    std::uint32_t value = 0;
    std::memcpy(&value, bytes, sizeof(value));
    return value;
}

struct RiffFixtureInfo
{
    bool ok = false;
    std::size_t file_bytes = 0;
    unsigned short format_tag = 0;
    unsigned short channels = 0;
    unsigned long sample_rate = 0;
    unsigned long avg_bytes_per_sec = 0;
    unsigned short block_align = 0;
    unsigned short bits_per_sample = 0;
    unsigned long fmt_size = 0;
    unsigned long data_size = 0;
};

static RiffFixtureInfo parse_riff_fixture(const std::filesystem::path& path)
{
    RiffFixtureInfo info;
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
        return info;
    stream.seekg(0, std::ios::end);
    info.file_bytes = static_cast<std::size_t>(stream.tellg());
    stream.seekg(0, std::ios::beg);
    std::vector<unsigned char> bytes(info.file_bytes);
    if (!stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
        return info;
    if (info.file_bytes < 12)
        return info;
    if (read_u32_le(bytes.data()) != 0x46464952 || read_u32_le(bytes.data() + 8) != 0x45564157)
        return info;

    info.ok = true;
    std::size_t cursor = 12;
    while (cursor + 8 <= bytes.size()) {
        const unsigned long id = read_u32_le(bytes.data() + cursor);
        const unsigned long size = read_u32_le(bytes.data() + cursor + 4);
        const std::size_t body = cursor + 8;
        if (body + size > bytes.size())
            break;
        if (id == 0x20746D66 && size >= 16) {
            info.format_tag = read_u16_le(bytes.data() + body);
            info.channels = read_u16_le(bytes.data() + body + 2);
            info.sample_rate = read_u32_le(bytes.data() + body + 4);
            info.avg_bytes_per_sec = read_u32_le(bytes.data() + body + 8);
            info.block_align = read_u16_le(bytes.data() + body + 12);
            info.bits_per_sample = size >= 16 ? read_u16_le(bytes.data() + body + 14) : 0;
            info.fmt_size = size;
        } else if (id == 0x61746164) {
            info.data_size = size;
        }
        cursor = body + size;
    }
    return info;
}

static void print_fixture_identity(const RiffFixtureInfo& info, const char* label)
{
    std::printf("fixture %s: tag=0x%04X channels=%u rate=%lu avg=%lu block=%u bits=%u fmt=%lu data=%lu file=%zu\n",
                label, static_cast<unsigned>(info.format_tag), static_cast<unsigned>(info.channels),
                info.sample_rate, info.avg_bytes_per_sec, static_cast<unsigned>(info.block_align),
                static_cast<unsigned>(info.bits_per_sample), info.fmt_size, info.data_size, info.file_bytes);
    std::fflush(stdout);
}

static bool wait_for_growth_with_client_ticks(std::size_t start_bytes,
                                               std::size_t min_growth_bytes,
                                               unsigned timeout_ms)
{
    for (unsigned waited = 0; waited < timeout_ms; waited += 25) {
        TickClientSoundMixer(nullptr, 0.025f);
        if (file_size_or_zero(g_disk_output) >= start_bytes + min_growth_bytes)
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    return false;
}

static bool wait_for_growth_without_client_ticks(std::size_t start_bytes,
                                                  std::size_t min_growth_bytes,
                                                  unsigned timeout_ms)
{
    for (unsigned waited = 0; waited < timeout_ms; waited += 25) {
        if (file_size_or_zero(g_disk_output) >= start_bytes + min_growth_bytes)
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    return false;
}

static float goertzel_magnitude(const std::vector<float>& samples, std::size_t channel,
                                 unsigned long sample_rate, std::size_t frames, double frequency)
{
    if (frames == 0 || sample_rate == 0)
        return 0.0f;
    const double omega = 2.0 * M_PI * frequency / static_cast<double>(sample_rate);
    const double coeff = 2.0 * std::cos(omega);
    double s0 = 0.0;
    double s1 = 0.0;
    double s2 = 0.0;
    for (std::size_t frame = 0; frame < frames; ++frame) {
        const double x = static_cast<double>(samples[frame * 2 + channel]);
        s0 = x + coeff * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    const double real = s1 - s2 * std::cos(omega);
    const double imag = s2 * std::sin(omega);
    return static_cast<float>(std::sqrt(real * real + imag * imag) / static_cast<double>(frames));
}

struct CaptureMetrics
{
    std::size_t segment_start_bytes = 0;
    std::size_t available_bytes = 0;
    std::size_t analyzed_bytes = 0;
    std::size_t frames = 0;
    std::array<float, 2> peak{};
    std::array<float, 2> rms{};
    std::size_t nonzero[2]{};
    std::array<std::array<float, 2>, 2> dominant{};
};

static CaptureMetrics analyze_disk_capture(const std::filesystem::path& path, std::size_t start_bytes,
                                            std::size_t min_frames)
{
    CaptureMetrics metrics;
    metrics.segment_start_bytes = start_bytes;
    const std::size_t file_bytes = file_size_or_zero(path);
    if (file_bytes <= start_bytes || kOutputChannels != 2)
        return metrics;
    const std::size_t frame_bytes = static_cast<std::size_t>(kOutputChannels) * sizeof(float);
    metrics.available_bytes = file_bytes - start_bytes;
    metrics.frames = metrics.available_bytes / frame_bytes;
    if (metrics.frames == 0)
        return metrics;

    std::size_t wanted_frames = metrics.frames;
    if (min_frames != 0 && wanted_frames > min_frames)
        wanted_frames = min_frames;
    metrics.frames = wanted_frames;
    metrics.analyzed_bytes = metrics.frames * frame_bytes;

    std::ifstream stream(path, std::ios::binary);
    if (!stream)
        return metrics;
    stream.seekg(static_cast<std::streamoff>(start_bytes), std::ios::beg);
    std::vector<unsigned char> raw(metrics.analyzed_bytes);
    if (!stream.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(raw.size())))
        return metrics;

    std::vector<float> samples(metrics.frames * kOutputChannels);
    double squared[2]{};
    for (std::size_t frame = 0; frame < metrics.frames; ++frame) {
        for (std::size_t channel = 0; channel < kOutputChannels; ++channel) {
            float sample = 0.0f;
            std::memcpy(&sample, raw.data() + frame * frame_bytes + channel * sizeof(float), sizeof(sample));
            samples[frame * kOutputChannels + channel] = sample;
            const double magnitude = std::fabs(static_cast<double>(sample));
            if (magnitude > metrics.peak[channel])
                metrics.peak[channel] = static_cast<float>(magnitude);
            if (magnitude > 1.0e-6)
                metrics.nonzero[channel]++;
            squared[channel] += magnitude * magnitude;
        }
    }
    for (std::size_t channel = 0; channel < kOutputChannels; ++channel) {
        metrics.rms[channel] = static_cast<float>(std::sqrt(squared[channel] / static_cast<double>(metrics.frames)));
        metrics.dominant[channel][0] = goertzel_magnitude(samples, channel, kOutputRate, metrics.frames, 337.0);
        metrics.dominant[channel][1] = goertzel_magnitude(samples, channel, kOutputRate, metrics.frames, 941.0);
    }
    return metrics;
}

static void print_capture_identity(const CaptureMetrics& metrics, const char* label)
{
    std::printf("capture %s: output=F32 stereo rate=%u start=%zu available=%zu analyzed=%zu frames=%zu "
                "peak_l=%.6f peak_r=%.6f rms_l=%.6f rms_r=%.6f nonzero_l=%zu nonzero_r=%zu "
                "goertzel337_l=%.6f goertzel941_l=%.6f goertzel337_r=%.6f goertzel941_r=%.6f\n",
                label, kOutputRate, metrics.segment_start_bytes, metrics.available_bytes, metrics.analyzed_bytes,
                metrics.frames, metrics.peak[0], metrics.peak[1], metrics.rms[0], metrics.rms[1],
                metrics.nonzero[0], metrics.nonzero[1], metrics.dominant[0][0], metrics.dominant[0][1],
                metrics.dominant[1][0], metrics.dominant[1][1]);
    std::fflush(stdout);
}

static void require_capture_identity(const CaptureMetrics& metrics, const char* label,
                                      unsigned short source_channels)
{
    require(metrics.frames >= kAnalyzeFrames, "captured disk segment contains at least a quarter output second");
    require(metrics.peak[0] > 0.05f && metrics.peak[1] > 0.05f,
            "captured disk samples are non-silent on both SDL output channels");
    if (source_channels == 1) {
        require(metrics.dominant[0][0] > 0.02f && metrics.dominant[1][0] > 0.02f,
                "mono captured samples contain 337 Hz energy in both output channels");
        require(metrics.dominant[0][0] > metrics.dominant[0][1] * 1.5f &&
                metrics.dominant[1][0] > metrics.dominant[1][1] * 1.5f,
                "mono captured samples identify 337 Hz instead of 941 Hz");
    } else {
        require(metrics.dominant[0][0] > 0.02f && metrics.dominant[1][1] > 0.02f,
                "stereo captured samples contain left 337 Hz and right 941 Hz energy");
        require(metrics.dominant[0][0] > metrics.dominant[0][1] * 1.5f &&
                metrics.dominant[1][1] > metrics.dominant[1][0] * 1.5f,
                "stereo captured samples identify left 337 Hz and right 941 Hz by channel");
    }
}

static void require_public_archetype_identity(ISoundManager* sound, int arch_id,
                                               const RiffFixtureInfo& fixture,
                                               const char* label)
{
    require(arch_id >= 0, "original client source has a SoundManager archetype id");
    void* raw = nullptr;
    require(sound->QueryArchetype(arch_id, &raw) == GR_OK && raw != nullptr,
            "public ISoundManager QueryArchetype succeeds for the original client source");
    ISoundArchetype* public_arch = static_cast<ISoundArchetype*>(raw);

    unsigned short format[4]{};
    const GENRESULT rate_result = public_arch->GetFormat(format);
    const unsigned short rate = static_cast<unsigned short>(rate_result);
    std::printf("public archetype %s: GetFormat rate_result=%ld rate_low16=%u fmt=%u/%u/%u/%u frames=%lu duration=%lu ready=%lu\n",
                label, static_cast<long>(rate_result), rate, format[0], format[1], format[2], format[3],
                public_arch->GetNumFrames(), public_arch->GetDurationMs(), public_arch->IsReady());
    std::fflush(stdout);
    require(format[0] == fixture.channels && format[2] == fixture.sample_rate,
            "public archetype format matches independently parsed fixture channels and rate");
    require(public_arch->GetNumFrames() > 0, "archetype has PCM frames");
    require(public_arch->GetDurationMs() > 0, "archetype duration is public and nonzero");
    require(public_arch->IsReady() != 0, "public ISoundArchetype readiness");
    (void)label;
    public_arch->Release();
}

static void test_client_manager_source(ISoundManager* sound, const std::filesystem::path& fixtures,
                                       const char* nickname, const char* fixture_name,
                                       unsigned short expected_channels, bool spatial)
{
    ID_String id{};
    id.Id = CreateID(nickname);
    void* arch = LookupClientSoundArch(&id);
    require(arch != nullptr, "original client [Sound] nickname is registered");

    const std::string rel_path(fixture_name);
    const RiffFixtureInfo fixture = parse_riff_fixture(fixtures / rel_path);
    require(fixture.ok, "independent RIFF fixture parser reads the client fixture");
    require(fixture.channels == expected_channels && fixture.sample_rate == 22050,
            "independent fixture parser reports 22050 Hz and the expected source channel count");
    print_fixture_identity(fixture, fixture_name);

    unsigned play_key[6]{};
    if (spatial) {
        play_key[1] = 2u;
        play_key[2] = float_bits(0.0f);
        play_key[3] = float_bits(0.0f);
        play_key[4] = float_bits(0.0f);
        play_key[5] = float_bits(0.0f);
    }

    void* handle_raw = nullptr;
    require(PlayClientSoundArch(arch, spatial ? play_key : nullptr, &handle_raw, 0) != 0,
            "original PlayClientSoundArch started a client source");
    ISoundSource* source = static_cast<ISoundSource*>(handle_raw);
    require(source != nullptr, "original PlayClientSoundArch returned an ISoundSource handle");
    require((source->Is3d() != 0) == spatial, "original source spatial mode matches the requested class");
    require(source->IsActive() != 0, "client source is live after original Start");
    require(CountClientSoundArchSources(arch) == 1, "client source is registered in the client playing list");

    require_public_archetype_identity(sound, source->GetArchId(), fixture, fixture_name);

    TickClientSoundMixer(nullptr, 0.025f);
    require(sound->GetAttachedCount() > 0, "original client mixer attached the client play key");
    {
        require(sound->GetPlayingCount() > 0, "original client mixer created a SoundManager instance");

        for (int i = 0; i < 3; ++i)
            TickClientSoundMixer(nullptr, 0.025f);
        require(sound->GetPlayingCount() > 0, "SoundManager instance remains playing under original TickClientSoundMixer");

        void* status_raw = nullptr;
        require(sound->QueryInterface(Iids::SoundManagerStatus, &status_raw) == GR_OK && status_raw != nullptr,
                "public ISoundManagerStatus is available for the client instance");
        ISoundManagerStatus* status = static_cast<ISoundManagerStatus*>(status_raw);
        FSoundInstanceStatus instance_status{};
        require(status->GetInstanceStatus(0, &instance_status) == GR_OK,
                "public GetInstanceStatus reads the client source instance");
        require(instance_status.PlayKey == source, "sound status preserves the client source address");
        require((instance_status.StatusFlags & 0x40u) != 0, "DirectSound Play accepted the client source instance");
        status->Release();

        const std::size_t capture_start = file_size_or_zero(g_disk_output);
        require(wait_for_growth_with_client_ticks(capture_start, kAnalyzeFrames * kOutputChannels * sizeof(float), 8000),
                "SDL disk output advanced while the original client source was attached");
        const CaptureMetrics capture = analyze_disk_capture(g_disk_output, capture_start, kAnalyzeFrames);
        print_capture_identity(capture, fixture_name);
        require_capture_identity(capture, fixture_name, fixture.channels);
    }

    StopClientSoundArch(arch);
    require(CountClientSoundArchSources(arch) == 0, "original StopClientSoundArch removed the client source");
    require(source->IsActive() == 0, "client source reports inactive after original Stop");

    for (int i = 0; i < 4; ++i)
        TickClientSoundMixer(nullptr, 0.025f);
    require(sound->GetAttachedCount() == 0, "client mixer detach removed the attached key count");
    require(sound->GetPlayingCount() == 0, "client mixer detach removed the SoundManager instance");

    require(source->Release() == 0, "ordinary handle release destroys the original client source");
}

static void test_spatial_range(ISoundManager* sound, float distance, bool expected_accepted)
{
    ID_String id{}; id.Id = CreateID("client_spatial_mono");
    void* arch = LookupClientSoundArch(&id);
    require(arch, "spatial range archetype");
    unsigned play_key[6]{}; play_key[1] = 2;
    play_key[2] = float_bits(distance);
    void* raw = nullptr;
    require(PlayClientSoundArch(arch, play_key, &raw, 0) != 0 && raw,
            "original spatial source starts for range comparison");
    auto* source = static_cast<ISoundSource*>(raw);
    require(source->Is3d() != 0, "range case uses the original spatial source");
    float maximum = 0.0f;
    require(source->GetMaxDistance(&maximum) == GR_OK && maximum == 15000.0f,
            "original INI parser and performance callback supply the exact range");
    const float listener[3]{};
    source->ComputeMixerScore(listener);
    const float score = GetClientSoundSourceMixerScore(source);
    const bool accepted = score != std::numeric_limits<float>::max();
    std::printf("spatial range distance=%g maximum=%g accepted=%d score=%g\n",
                double(distance), double(maximum), int(accepted), double(score));
    require(accepted == expected_accepted,
            "original client score gate accepts its boundary and rejects outside sources");
    StopClientSoundArch(arch);
    for (unsigned i = 0; i != 4; ++i) TickClientSoundMixer(nullptr, 0.025f);
    require(sound->GetAttachedCount() == 0, "range case ordinary detach");
    require(source->Release() == 0, "range case ordinary source release");
}

static void test_client_streamed_source(ISoundManager* sound, const std::filesystem::path& fixtures,
                                        const char* nickname, const char* fixture_name,
                                        unsigned short expected_channels)
{
    ID_String id{};
    id.Id = CreateID(nickname);
    void* arch = LookupClientSoundArch(&id);
    require(arch != nullptr, "original client [Sound] stream nickname is registered");

    const std::string rel_path(fixture_name);
    const RiffFixtureInfo fixture = parse_riff_fixture(fixtures / rel_path);
    require(fixture.ok, "independent RIFF fixture parser reads the streamed client fixture");
    require(fixture.channels == expected_channels && fixture.sample_rate == 22050,
            "independent stream fixture parser reports 22050 Hz and the expected source channel count");
    print_fixture_identity(fixture, fixture_name);

    void* handle_raw = nullptr;
    require(PlayClientSoundArch(arch, nullptr, &handle_raw, 0) != 0,
            "original PlayClientSoundArch started an original Sound::StreamedSource");
    ISoundSource* source = static_cast<ISoundSource*>(handle_raw);
    require(source != nullptr, "original stream play returned an ISoundSource handle");
    require(source->IsActive() != 0, "original Sound::StreamedSource is live after Start");
    require(CountClientSoundArchSources(arch) == 1, "original Sound::StreamedSource is registered in the client list");

    const std::size_t capture_start = file_size_or_zero(g_disk_output);
    require(wait_for_growth_with_client_ticks(capture_start, kAnalyzeFrames * kOutputChannels * sizeof(float), 8000),
            "SDL disk output advanced while the original streamed source was active");
    const CaptureMetrics capture = analyze_disk_capture(g_disk_output, capture_start, kAnalyzeFrames);
    print_capture_identity(capture, fixture_name);
    require_capture_identity(capture, fixture_name, fixture.channels);

    PauseAllClientSounds();
    require(source->IsPaused() != 0, "original PauseAllClientSounds pauses the streamed source");
    TickClientSoundMixer(nullptr, 0.025f);

    ResumePausedClientSounds();
    require(source->IsPaused() == 0, "original ResumePausedClientSounds resumes the streamed source");
    const std::size_t resume_start = file_size_or_zero(g_disk_output);
    require(wait_for_growth_with_client_ticks(resume_start, 2205 * kOutputChannels * sizeof(float), 4000),
            "SDL disk output advanced again after the original streamed source resumed");

    StopClientSoundArch(arch);
    require(CountClientSoundArchSources(arch) == 0, "original StopClientSoundArch removed the streamed source");
    require(source->IsActive() == 0, "original Sound::StreamedSource reports inactive after Stop");

    for (int i = 0; i < 4; ++i)
        TickClientSoundMixer(nullptr, 0.025f);

    require(source->Release() == 0, "ordinary handle release destroys the original Sound::StreamedSource");
}

static GENRESULT create_named_component(ICOManager* manager, const char* name, void** out)
{
    FAGGDESC14 desc{};
    desc.Size = sizeof(FAGGDESC14);
    desc.NameAt4 = name;
    desc.OuterUnknown = nullptr;
    desc.InnerUnknown = nullptr;
    desc.Reserved10 = 0;
    return manager->CreateInstance(reinterpret_cast<AGGDESC*>(&desc), out);
}

int main(int argc, char** argv)
{
    if (argc != 3) {
        std::fprintf(stderr, "usage: native_client_sound_source module_dir fixtures_dir\n");
        return 2;
    }

    const std::string module_dir = std::filesystem::absolute(argv[1]).string();
    const std::filesystem::path fixtures = std::filesystem::absolute(argv[2]);
    g_disk_output = fixtures / "client_audio.raw";
    std::error_code ec;
    std::filesystem::remove(g_disk_output, ec);

    require(SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy"), "SDL dummy video hint");
    require(SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "disk"), "SDL disk audio driver hint");
    require(SDL_SetHint(SDL_HINT_AUDIO_DISK_OUTPUT_FILE, g_disk_output.c_str()), "SDL disk audio output hint");
    require(SDL_SetHint(SDL_HINT_AUDIO_DISK_TIMESCALE, "0"), "SDL disk audio timescale hint");
    require(SDL_Init(SDL_INIT_VIDEO), "actual SDL video initialization");

    SDL_Window* window = SDL_CreateWindow("Native client sound source", 64, 64, SDL_WINDOW_HIDDEN);
    require(window != nullptr, "actual hidden host window");

    require(fl_port::init_directsound_factory() >= 0, "explicit native DirectSound factory setup");

    auto dacom_module = fl_port::load_module(module_dir + "/libdacom.so");
    require(bool(dacom_module), "actual DACOM module");
    ICOManager* manager = DACOM_Acquire();
    require(manager != nullptr, "actual component manager");

    const std::string config =
        "[DACOM]\nIgnoreDACOMEnv=true\nDllPath=" + module_dir +
        "\n[Libraries]\nReadFile.dll\nSoundManager.dll\nSoundStreamer.dll\n";
    require(manager->SetINIConfig(config.c_str(), 2) == GR_OK, "actual DACOM sound module configuration");

    DALib::Dacom = manager;
    DALib::OpenData(fixtures.c_str());
    require(DALib::Data != nullptr, "DALib::OpenData created the production ReadFile DOS FileSystem");

    require(create_named_component(manager, "SoundManager",
                                   reinterpret_cast<void**>(&DALib::Sound)) == GR_OK && DALib::Sound != nullptr,
            "actual DACOM created SoundManager into DALib::Sound");

    fl_port::AudioConfig audio_config{};
    audio_config.null_backend = false;
    audio_config.sample_rate = kOutputRate;
    audio_config.channels = kOutputChannels;
    audio_config.buffer_frames = 1024;
    audio_config.master_volume = 1.0f;
    audio_config.device_name = "default";
    fl_port::SdlAudioBackend backend;
    require(backend.init(audio_config), "actual SDL disk audio backend initialized");
    require(backend.is_initialized(), "SDL disk audio backend reports initialized");
    fl_port::set_default_audio_backend(&backend);
    require(fl_port::default_audio_backend() == &backend, "production default audio backend installed");

    require(DALib::Sound->StartupDevice(reinterpret_cast<HWND>(window), 0x113u) == GR_OK,
            "SoundManager StartupDevice 0x113");
    require(DALib::Sound->SetMaxChannels(32) == GR_OK, "SoundManager SetMaxChannels");
    require(DALib::Sound->GetMaxChannels() == 32, "SoundManager mixer channel capacity is visible");

    IDirectSound* direct = nullptr;
    require(DALib::Sound->GetDirectSound(&direct) == GR_OK && direct != nullptr,
            "SoundManager owns an actual DirectSound object");

    require(create_named_component(manager, "SoundStreamer",
                                   reinterpret_cast<void**>(&DALib::Streamer)) == GR_OK && DALib::Streamer != nullptr,
            "actual DACOM created SoundStreamer into DALib::Streamer");

    FStreamerInitDesc init_desc{};
    init_desc.Size = sizeof(init_desc);
    init_desc.DirectSound = direct;
    init_desc.Window = reinterpret_cast<HWND>(window);
    init_desc.Gain = 1.0f;
    require(DALib::Streamer->InitializeDevice(&init_desc) != 0,
            "SoundStreamer worker starts from the manager DirectSound");
    direct->Release();

    void* unavailable = DALib::Streamer->CreateStream("missing-audio-fixture.wav", DALib::Data, 0);
    require(unavailable == InvalidSoundStreamHandle(), "missing audio returns the invalid stream marker");
    require(DALib::Streamer->StopStream(unavailable) == 0 &&
            DALib::Streamer->DestroyStream(unavailable) == 0 &&
            DALib::Streamer->QueryStatus(unavailable) == 0, "invalid stream is safe to discard");
    const std::string rooted_wave = (fixtures / "acm_mono.wav").string();
    HANDLE exclusive = CreateFileA(rooted_wave.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    require(exclusive != INVALID_HANDLE_VALUE, "open the existing WAV with exclusive access");
    void* blocked_stream = DALib::Streamer->CreateStream("acm_mono.wav", DALib::Data, 0);
    const int open_error = DALib::Data->GetFileSystemError();
    require(CloseHandle(exclusive), "release exclusive access to the WAV");
    require(blocked_stream == nullptr && open_error == ERROR_FILE_NOT_FOUND,
            "failed nested open keeps its error through stream cleanup");
    void* rooted_stream = DALib::Streamer->CreateStream(rooted_wave.c_str(), nullptr, 0);
    require(IsValidSoundStreamHandle(rooted_stream), "streamer opens a WAV through an owned filesystem");
    require(DALib::Streamer->DestroyStream(rooted_stream) == 1, "owned filesystem stream is released");

    require(file_size_or_zero(g_disk_output) > 0 || wait_for_growth_without_client_ticks(0, 8, 1500),
            "SDL disk audio output file exists and contains samples");

    // Set the public option record through its real production callback; other
    // graphics preference callbacks are outside this sound-only runtime slice.
    for (const char* name : {"sound_max_dist_scale", "USE_3D_SOUNDS"}) {
        auto* option = FindPerfOption(name);
        require(option && option->Apply, "real sound performance option");
        option->Value = 1.0f; option->Apply(option->Value); option->Applied = option->Value;
    }
    require(GetPerfOptionSlot(2) == 1.0f && GetPerfOptionSlot(4) == 1.0f,
            "sound performance callbacks enable original spatial source playback");
    SetClientAudioSfxVolume(1.0f);
    SetClientAudioInterfaceVolume(1.0f);
    SetClientAudioVoiceVolume(1.0f);
    SetClientAudioMusicVolume(1.0f);
    SetClientAudioAmbientVolume(1.0f);

    const std::string ini_path = (fixtures / "sound_arch.ini").string();
    const int registered = LoadClientSoundArchIni(ini_path.c_str(), false);
    std::printf("client sound ini registered=%d path=%s\n", registered, ini_path.c_str());
    std::fflush(stdout);
    require(registered == 6, "LoadClientSoundArchIni registered every original [Sound] fixture");

    test_client_manager_source(DALib::Sound, fixtures, "client_pcm_mono", "acm_mono.wav", 1, false);
    test_client_manager_source(DALib::Sound, fixtures, "client_mp3_mono", "acm_mono_mp3.wav", 1, false);
    test_client_manager_source(DALib::Sound, fixtures, "client_mp3_stereo", "acm_stereo_mp3.wav", 2, false);
    test_client_manager_source(DALib::Sound, fixtures, "client_spatial_mono", "acm_mono.wav", 1, true);
    test_spatial_range(DALib::Sound, 15000.0f, true);
    test_spatial_range(DALib::Sound, 15001.0f, false);
    test_client_streamed_source(DALib::Sound, fixtures, "client_stream_pcm_mono", "acm_mono.wav", 1);
    test_client_streamed_source(DALib::Sound, fixtures, "client_stream_mp3_stereo", "acm_stereo_mp3.wav", 2);

    StopAllClientSounds();
    ShutdownClientSoundArch();

    DALib::CloseData();
    DALib::Shutdown(reinterpret_cast<HWND>(window));

    fl_port::set_default_audio_backend(nullptr);
    backend.shutdown();
    fl_port::shutdown_directsound_factory();
    fl_port::unload_module(*dacom_module);

    SDL_DestroyWindow(window);
    SDL_Quit();

    const std::size_t disk_bytes = file_size_or_zero(g_disk_output);
    require(disk_bytes > 0, "SDL disk audio output recorded original client source samples");
    std::printf("done disk_output_bytes=%zu\n", disk_bytes);
    std::fflush(stdout);
    return 0;
}
