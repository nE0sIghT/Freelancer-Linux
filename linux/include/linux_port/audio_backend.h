#pragma once

// Native PCM backend interface. SDL supplies the device clock; the explicit
// NullAudioBackend is for offline tests and is never a device-error fallback.

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "linux_port/audio_ring_source.h"
#include "linux_port/audio_mixer.h"

namespace fl_port {

struct AudioConfig {
  bool null_backend{true};   // true = silence (no real audio device)
  int sample_rate{44100};
  int channels{2};
  int buffer_frames{1024};
  float master_volume{1.0f};
  std::string device_name{"default"};
};

class AudioBackend {
 public:
  AudioBackend() = default;
  virtual ~AudioBackend() = default;

  virtual bool init(const AudioConfig& config = {}) = 0;
  virtual void shutdown() = 0;
  virtual bool is_initialized() const = 0;

  // Playback control (no-op in null backend).
  virtual int play_sound(const std::string& name, float volume = 1.0f, bool loop = false) = 0;
  // Submit decoded interleaved float PCM to the software mixer. Samples are copied before
  // returning, so callers may release their decode buffer immediately.
  virtual int play_pcm(const float* samples, std::size_t frames, unsigned channels,
                       float volume = 1.0f, float pan = 0.0f, bool loop = false,
                       std::uint32_t sample_rate = 0) {
    (void)samples; (void)frames; (void)channels; (void)volume; (void)pan; (void)loop; (void)sample_rate;
    return -1;
  }
  virtual bool update_pcm(int handle, float volume, float pan, std::uint32_t sample_rate = 0) {
    (void)handle; (void)volume; (void)pan; (void)sample_rate;
    return false;
  }
  virtual int play_pcm_ring(std::shared_ptr<AudioRingSource> ring, std::size_t initial_byte,
                            std::uint32_t block_align, float volume = 1.0f, float pan = 0.0f,
                            bool loop = false, std::uint32_t sample_rate = 0) {
    (void)ring; (void)initial_byte; (void)block_align; (void)volume; (void)pan;
    (void)loop; (void)sample_rate;
    return -1;
  }
  virtual bool query_ring_byte_cursor(int handle, std::size_t* byte_cursor,
                                      std::size_t* total_consumed_bytes, bool* playing) const {
    (void)handle; (void)byte_cursor; (void)total_consumed_bytes; (void)playing;
    return false;
  }
  virtual bool seek_ring_voice(int handle, std::size_t byte_offset) {
    (void)handle; (void)byte_offset;
    return false;
  }
  virtual bool attach_playback_notifications(int handle,
                                             std::shared_ptr<AudioNotifyGroup> notify_group) {
    (void)handle; (void)notify_group;
    return false;
  }
  virtual void stop_sound(int handle) = 0;
  virtual void stop_all() = 0;
  virtual bool is_playing(int handle) const = 0;
  virtual void set_master_volume(float v) = 0;
  virtual float master_volume() const = 0;

  // Explicit advancement for offline/polled sinks. SDL uses its device callback.
  virtual void update() = 0;
};

// Current engine-facing sink, installed by the Linux client during startup.
void set_default_audio_backend(AudioBackend* backend);
AudioBackend* default_audio_backend();

// Null (silent) audio backend.
class NullAudioBackend : public AudioBackend {
 public:
  NullAudioBackend();
  ~NullAudioBackend() override;

  bool init(const AudioConfig& config = {}) override;
  void shutdown() override;
  bool is_initialized() const override { return initialized_; }

  int play_sound(const std::string& name, float volume = 1.0f, bool loop = false) override;
  int play_pcm(const float* samples, std::size_t frames, unsigned channels, float volume,
               float pan, bool loop, std::uint32_t sample_rate) override;
  int play_pcm_ring(std::shared_ptr<AudioRingSource> ring, std::size_t initial_byte,
                    std::uint32_t block_align, float volume, float pan, bool loop,
                    std::uint32_t sample_rate) override;
  bool update_pcm(int handle, float volume, float pan,
                  std::uint32_t sample_rate) override;
  bool query_ring_byte_cursor(int handle, std::size_t* byte_cursor,
                              std::size_t* total_consumed_bytes, bool* playing) const override;
  bool seek_ring_voice(int handle, std::size_t byte_offset) override;
  bool attach_playback_notifications(int handle,
                                     std::shared_ptr<AudioNotifyGroup> notify_group) override;
  void stop_sound(int handle) override;
  void stop_all() override;
  bool is_playing(int handle) const override;
  void set_master_volume(float v) override;
  float master_volume() const override { return master_volume_; }

  void update() override;

  // Diagnostics.
  int play_count() const { return play_count_; }
  std::size_t last_update_frames() const { return last_update_frames_; }
  unsigned last_update_channels() const { return last_update_channels_; }
  std::size_t last_output_bytes() const { return last_output_bytes_; }

 private:
  AudioConfig config_{};
  bool initialized_{false};
  float master_volume_{1.0f};
  int next_handle_{1};
  int play_count_{0};
  std::size_t last_update_frames_{0};
  unsigned last_update_channels_{0};
  std::size_t last_output_bytes_{0};
  AudioMixer mixer_{2, 1.0f, 44100};
};

}  // namespace fl_port
