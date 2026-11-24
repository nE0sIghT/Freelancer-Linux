// M6: null audio backend (silent) for Linux bring-up.

#include "linux_port/audio_backend.h"
#include "linux_port/platform.h"

#include <iostream>
#include <atomic>

namespace fl_port {
namespace { std::atomic<AudioBackend*> G_DefaultAudioBackend{nullptr}; }

void set_default_audio_backend(AudioBackend* backend) { G_DefaultAudioBackend.store(backend); }
AudioBackend* default_audio_backend() { return G_DefaultAudioBackend.load(); }

NullAudioBackend::NullAudioBackend() = default;
NullAudioBackend::~NullAudioBackend() { shutdown(); }

bool NullAudioBackend::init(const AudioConfig& config) {
  if (config.channels != 1 && config.channels != 2) return false;
  if (config.sample_rate <= 0 || config.buffer_frames <= 0) return false;
  config_ = config;
  master_volume_ = config.master_volume;
  mixer_.configure_output((unsigned)config.channels, (std::uint32_t)config.sample_rate);
  last_update_frames_ = 0;
  last_update_channels_ = (unsigned)config.channels;
  last_output_bytes_ = 0;
  initialized_ = true;
  std::cout << "[fl-port][audio] null audio backend initialized (rate=" << config.sample_rate
            << " ch=" << config.channels << " buf=" << config.buffer_frames << ")\n";
  return true;
}

void NullAudioBackend::shutdown() {
  if (!initialized_) return;
  initialized_ = false;
  std::cout << "[fl-port][audio] null audio backend shut down\n";
}

int NullAudioBackend::play_sound(const std::string& name, float volume, bool loop) {
  (void)name; (void)volume; (void)loop;
  if (!initialized_) return 0;
  ++play_count_;
  return next_handle_++;
}

int NullAudioBackend::play_pcm(const float* samples, std::size_t frames, unsigned channels,
                               float volume, float pan, bool loop, std::uint32_t sample_rate) {
  if (!initialized_) return -1;
  ++play_count_;
  return mixer_.play(samples, frames, channels, loop, volume, pan, sample_rate);
}

int NullAudioBackend::play_pcm_ring(std::shared_ptr<AudioRingSource> ring, std::size_t initial_byte,
                                    std::uint32_t block_align, float volume, float pan, bool loop,
                                    std::uint32_t sample_rate) {
  if (!initialized_) return -1;
  ++play_count_;
  return mixer_.play_ring_source(std::move(ring), initial_byte, block_align, loop, volume, pan,
                                 sample_rate);
}

bool NullAudioBackend::update_pcm(int handle, float volume, float pan,
                                  std::uint32_t sample_rate) {
  return mixer_.set_voice(handle, volume, pan, sample_rate);
}

bool NullAudioBackend::query_ring_byte_cursor(int handle, std::size_t* byte_cursor,
                                              std::size_t* total_consumed_bytes, bool* playing) const {
  return mixer_.query_ring_byte_cursor(handle, byte_cursor, total_consumed_bytes, playing);
}

bool NullAudioBackend::seek_ring_voice(int handle, std::size_t byte_offset) {
  return mixer_.seek_ring_byte(handle, byte_offset);
}

bool NullAudioBackend::attach_playback_notifications(int handle,
                                                     std::shared_ptr<AudioNotifyGroup> notify_group) {
  return mixer_.attach_playback_notifications(handle, std::move(notify_group));
}

void NullAudioBackend::stop_sound(int handle) {
  mixer_.stop(handle);
}
void NullAudioBackend::stop_all() {
  mixer_.stop_all();
}
bool NullAudioBackend::is_playing(int handle) const {
  return mixer_.is_playing(handle);
}
void NullAudioBackend::set_master_volume(float v) {
  if (v < 0.0f) v = 0.0f;
  if (v > 1.0f) v = 1.0f;
  master_volume_ = v;
}
void NullAudioBackend::update() {
  const std::size_t frames = config_.buffer_frames > 0 ? (std::size_t)config_.buffer_frames : 0;
  const std::size_t channels = config_.channels > 0 ? (std::size_t)config_.channels : 0;
  if (frames == 0 || channels == 0) return;
  std::vector<float> output(frames * channels, 0.0f);
  mixer_.mix(output.data(), frames);
  last_update_frames_ = frames;
  last_update_channels_ = (unsigned)channels;
  last_output_bytes_ = frames * channels * sizeof(float);
}

}  // namespace fl_port
