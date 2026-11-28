#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

#include "linux_port/audio_ring_source.h"
#include "linux_port/audio_notification.h"

namespace fl_port {

// Software PCM mixer shared by native device sinks and offline contract tests.
class AudioMixer {
 public:
  explicit AudioMixer(unsigned output_channels, float master_gain = 1.0f,
                      std::uint32_t output_sample_rate = 44100);

  int play(const float* interleaved_samples, std::size_t frames, unsigned source_channels,
           bool loop, float gain = 1.0f, float pan = 0.0f,
           std::uint32_t source_sample_rate = 0);
  int play_ring_source(std::shared_ptr<AudioRingSource> ring, std::size_t initial_byte,
                       std::uint32_t block_align, bool loop, float gain = 1.0f,
                       float pan = 0.0f, std::uint32_t source_sample_rate = 0);
  void stop(int handle);
  bool set_voice(int handle, float gain, float pan, std::uint32_t source_sample_rate = 0);
  bool query_ring_byte_cursor(int handle, std::size_t* byte_cursor,
                              std::size_t* total_consumed_bytes, bool* playing) const;
  bool seek_ring_byte(int handle, std::size_t byte_offset);
  bool attach_playback_notifications(int handle,
                                     std::shared_ptr<AudioNotifyGroup> notify_group);
  void stop_all();
  bool is_playing(int handle) const;
  void set_master_gain(float gain);
  float master_gain() const;
  void mix(float* output, std::size_t frames);
  void configure_output(unsigned output_channels, std::uint32_t output_sample_rate);

 private:
  struct Voice {
    int handle{};
    std::vector<float> samples;
    std::shared_ptr<AudioRingSource> ring;
    std::size_t frames{};
    double cursor{};
    std::uint32_t sample_rate{};
    unsigned channels{};
    bool loop{};
    bool playing{};
    float gain{};
    float pan{};
    float target_gain{};
    float target_pan{};
    std::uint32_t ramp_frames_left{};
    bool has_mixed{};
    std::uint32_t block_align{};
    double total_frames{};
    std::shared_ptr<AudioNotifyGroup> notify_group;
  };

  void notify_crossed(const Voice& voice, double old_frames, double new_frames) const;

  unsigned output_channels_;
  std::uint32_t output_sample_rate_;
  float master_gain_;
  int next_handle_{1};
  mutable std::mutex mutex_;
  std::vector<Voice> voices_;
};

}  // namespace fl_port
