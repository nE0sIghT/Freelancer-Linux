#include "linux_port/sdl_audio_backend.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstring>
#include <limits>
#include <new>

namespace fl_port {
bool SdlAudioBackend::init(const AudioConfig& config)
{
    shutdown();
    if ((config.channels != 1 && config.channels != 2) || config.sample_rate <= 0 ||
        config.buffer_frames <= 0 || config.buffer_frames >
        std::numeric_limits<int>::max() / (config.channels * int(sizeof(float)))) {
        SDL_SetError("Invalid native audio channel/rate/period configuration");
        return false;
    }
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) return false;
    audio_reference_ = true;
    SDL_AudioDeviceID selected = SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
    if (!config.device_name.empty() && config.device_name != "default") {
        int count = 0;
        auto* devices = SDL_GetAudioPlaybackDevices(&count);
        selected = 0;
        for (int i = 0; i < count; ++i) {
            const char* name = SDL_GetAudioDeviceName(devices[i]);
            if (name && config.device_name == name) { selected = devices[i]; break; }
        }
        SDL_free(devices);
        if (!selected) {
            SDL_SetError("Requested native audio device is unavailable");
            shutdown(); return false;
        }
    }
    channels_ = unsigned(config.channels);
    try { scratch_.resize(std::size_t(config.buffer_frames) * channels_); }
    catch (const std::bad_alloc&) { shutdown(); SDL_OutOfMemory(); return false; }
    mixer_.configure_output(channels_, std::uint32_t(config.sample_rate));
    mixer_.set_master_gain(config.master_volume);
    failed_ = false;
    SDL_AudioSpec spec{SDL_AUDIO_F32, config.channels, config.sample_rate};
    device_ = SDL_OpenAudioDevice(selected, &spec);
    if (!device_) { shutdown(); return false; }
    stream_ = SDL_CreateAudioStream(&spec, nullptr);
    if (!stream_ || !SDL_SetAudioStreamGetCallback(stream_, fill, this) ||
        !SDL_BindAudioStream(device_, stream_)) { shutdown(); return false; }
    initialized_ = true;
    if (!SDL_ResumeAudioDevice(device_)) { shutdown(); return false; }
    return true;
}
void SdlAudioBackend::shutdown()
{
    initialized_ = false;
    if (stream_) {
        // This setter waits for an in-flight callback to complete, establishing
        // the lifetime barrier before scratch_, mixer and userdata are released.
        SDL_SetAudioStreamGetCallback(stream_, nullptr, nullptr);
        SDL_DestroyAudioStream(stream_); stream_ = nullptr;
    }
    if (device_) { SDL_CloseAudioDevice(device_); device_ = 0; }
    mixer_.stop_all();
    scratch_.clear(); channels_ = 0;
    if (audio_reference_) { SDL_QuitSubSystem(SDL_INIT_AUDIO); audio_reference_ = false; }
}
void SDLCALL SdlAudioBackend::fill(void* context, SDL_AudioStream* stream,
                                 int additional, int)
{
    auto& self = *static_cast<SdlAudioBackend*>(context);
    if (additional <= 0 || !self.is_initialized()) return;
    const std::size_t frameBytes = self.channels_ * sizeof(float);
    std::size_t remaining = (std::size_t(additional) + frameBytes - 1) / frameBytes;
    try {
        while (remaining) {
            const auto frames = std::min(remaining, self.scratch_.size() / self.channels_);
            self.mixer_.mix(self.scratch_.data(), frames);
            if (!SDL_PutAudioStreamData(stream, self.scratch_.data(), int(frames * frameBytes))) {
                self.failed_ = true; return;
            }
            remaining -= frames;
        }
    } catch (...) { self.failed_ = true; } // Never unwind into SDL's C callback.
}
int SdlAudioBackend::play_pcm(const float* pcm, std::size_t frames, unsigned channels,
                             float gain, float pan, bool loop, std::uint32_t rate)
{
    return is_initialized() ? mixer_.play(pcm, frames, channels, loop, gain, pan, rate) : -1;
}
int SdlAudioBackend::play_pcm_ring(std::shared_ptr<AudioRingSource> ring, std::size_t offset,
                                  std::uint32_t alignment, float gain, float pan,
                                  bool loop, std::uint32_t rate)
{
    return is_initialized() ? mixer_.play_ring_source(std::move(ring), offset, alignment,
                                                     loop, gain, pan, rate) : -1;
}
bool SdlAudioBackend::update_pcm(int handle, float gain, float pan, std::uint32_t rate)
{ return mixer_.set_voice(handle, gain, pan, rate); }
bool SdlAudioBackend::query_ring_byte_cursor(int handle, std::size_t* cursor,
                                             std::size_t* consumed, bool* playing) const
{ return mixer_.query_ring_byte_cursor(handle, cursor, consumed, playing); }
bool SdlAudioBackend::seek_ring_voice(int handle, std::size_t offset)
{ return mixer_.seek_ring_byte(handle, offset); }
bool SdlAudioBackend::attach_playback_notifications(int handle,
                                                    std::shared_ptr<AudioNotifyGroup> notify)
{ return mixer_.attach_playback_notifications(handle, std::move(notify)); }
}
