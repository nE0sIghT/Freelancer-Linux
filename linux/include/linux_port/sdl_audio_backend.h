#pragma once
#include "linux_port/audio_backend.h"
#include <SDL3/SDL_audio.h>
#include <atomic>

namespace fl_port {
// Init/shutdown belong to the runtime owner. Voice controls may run concurrently
// with SDL's pull callback; AudioMixer serializes voices and ring sources.
class SdlAudioBackend final : public AudioBackend {
public:
    ~SdlAudioBackend() override { shutdown(); }
    bool init(const AudioConfig& config = {}) override;
    void shutdown() override;
    bool is_initialized() const override { return initialized_.load() && !failed_.load(); }
    SDL_AudioDeviceID playback_device() const { return device_; }
    int play_sound(const std::string&, float, bool) override { return -1; }
    int play_pcm(const float*, std::size_t, unsigned, float, float, bool,
                 std::uint32_t) override;
    int play_pcm_ring(std::shared_ptr<AudioRingSource>, std::size_t,
                      std::uint32_t, float, float, bool, std::uint32_t) override;
    bool update_pcm(int, float, float, std::uint32_t) override;
    bool query_ring_byte_cursor(int, std::size_t*, std::size_t*, bool*) const override;
    bool seek_ring_voice(int, std::size_t) override;
    bool attach_playback_notifications(int, std::shared_ptr<AudioNotifyGroup>) override;
    void stop_sound(int handle) override { mixer_.stop(handle); }
    void stop_all() override { mixer_.stop_all(); }
    bool is_playing(int handle) const override { return mixer_.is_playing(handle); }
    void set_master_volume(float value) override { mixer_.set_master_gain(value); }
    float master_volume() const override { return mixer_.master_gain(); }
    void update() override {} // SDL owns the device clock and requests PCM itself.
private:
    static void SDLCALL fill(void*, SDL_AudioStream*, int, int);
    SDL_AudioDeviceID device_ = 0;
    SDL_AudioStream* stream_ = nullptr;
    bool audio_reference_ = false;
    std::atomic<bool> initialized_{false}, failed_{false};
    unsigned channels_ = 0;
    std::vector<float> scratch_;
    AudioMixer mixer_{2, 1.0f, 44100};
};
}
