#pragma once
// M10: ALSA (Advanced Linux Sound Architecture) backend for 32-bit bring-up.
// Minimal scaffold: opens a PCM device and writes silence each update().
#if defined(FL_LINUX_32BIT)

#include "linux_port/audio_backend.h"
#include "linux_port/audio_mixer.h"
#include <cstddef>
#include <cstdint>
#include <string>

namespace fl_port {

class AlsaAudioBackend : public AudioBackend {
 public:
  AlsaAudioBackend();
  ~AlsaAudioBackend() override;

  bool init(const AudioConfig& config = {}) override;
  void shutdown() override;
  bool is_initialized() const override { return initialized_; }

  int play_sound(const std::string& name, float volume = 1.0f, bool loop = false) override;
  int play_pcm(const float* samples, std::size_t frames, unsigned channels,
               float volume = 1.0f, float pan = 0.0f, bool loop = false,
               std::uint32_t sample_rate = 0) override;
  int play_pcm_ring(std::shared_ptr<AudioRingSource> ring, std::size_t initial_byte,
                    std::uint32_t block_align, float volume = 1.0f, float pan = 0.0f,
                    bool loop = false, std::uint32_t sample_rate = 0) override {
    if (!initialized_) return -1;
    return mixer_.play_ring_source(std::move(ring), initial_byte, block_align, loop, volume, pan,
                                   sample_rate);
  }
  bool update_pcm(int handle, float volume, float pan, std::uint32_t rate = 0) override { return mixer_.set_voice(handle, volume, pan, rate); }
  bool query_ring_byte_cursor(int handle, std::size_t* byte_cursor,
                              std::size_t* total_consumed_bytes, bool* playing) const override {
    return mixer_.query_ring_byte_cursor(handle, byte_cursor, total_consumed_bytes, playing);
  }
  bool seek_ring_voice(int handle, std::size_t byte_offset) override {
    return mixer_.seek_ring_byte(handle, byte_offset);
  }
  bool attach_playback_notifications(int handle,
                                     std::shared_ptr<AudioNotifyGroup> notify_group) override {
    if (!initialized_) return false;
    return mixer_.attach_playback_notifications(handle, std::move(notify_group));
  }
  void stop_sound(int handle) override;
  void stop_all() override;
  bool is_playing(int handle) const override { return mixer_.is_playing(handle); }
  void set_master_volume(float v) override;
  float master_volume() const override { return master_volume_; }

  void update() override;

  unsigned device_channels() const { return device_channels_; }
  std::uint32_t device_sample_rate() const { return device_sample_rate_; }
  std::size_t device_frames() const { return device_frames_; }
  std::size_t last_update_frames() const { return last_update_frames_; }
  unsigned last_update_channels() const { return last_update_channels_; }
  std::size_t last_output_bytes() const { return last_output_bytes_; }

 private:
  bool initialized_{false};
  void* pcm_{nullptr};  // snd_pcm_t*
  AudioConfig config_{};
  float master_volume_{1.0f};
  unsigned device_channels_{0};
  std::uint32_t device_sample_rate_{0};
  std::size_t device_frames_{0};
  std::size_t last_update_frames_{0};
  unsigned last_update_channels_{0};
  std::size_t last_output_bytes_{0};
  AudioMixer mixer_{2, 1.0f, 44100};
};

}  // namespace fl_port

#endif  // FL_LINUX_32BIT
