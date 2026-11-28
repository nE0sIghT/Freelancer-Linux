#include "linux_port/audio_mixer.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace fl_port {
namespace {
float clamp_gain(float gain) {
  if (!std::isfinite(gain)) return 0.0f;
  return std::clamp(gain, 0.0f, 4.0f);
}
float clamp_pan(float pan) {
  if (!std::isfinite(pan)) return 0.0f;
  return std::clamp(pan, -1.0f, 1.0f);
}
}

AudioMixer::AudioMixer(unsigned output_channels, float master_gain, std::uint32_t output_sample_rate)
    : output_channels_(std::max(1u, output_channels)),
      output_sample_rate_(std::max(1u, output_sample_rate)),
      master_gain_(clamp_gain(master_gain)) {}

int AudioMixer::play(const float* samples, std::size_t frames, unsigned source_channels,
                     bool loop, float gain, float pan, std::uint32_t source_sample_rate) {
  if (!samples || frames == 0 || (source_channels != 1 && source_channels != 2)) return -1;
  Voice voice;
  voice.frames = frames;
  voice.sample_rate = source_sample_rate ? source_sample_rate : output_sample_rate_;
  voice.channels = source_channels;
  voice.loop = loop;
  voice.playing = true;
  voice.gain = voice.target_gain = clamp_gain(gain);
  voice.pan = voice.target_pan = clamp_pan(pan);
  voice.samples.assign(samples, samples + frames * source_channels);

  std::lock_guard<std::mutex> lock(mutex_);
  voice.handle = next_handle_++;
  if (next_handle_ <= 0) next_handle_ = 1;
  voices_.push_back(std::move(voice));
  return voices_.back().handle;
}

int AudioMixer::play_ring_source(std::shared_ptr<AudioRingSource> ring, std::size_t initial_byte,
                                 std::uint32_t block_align, bool loop, float gain, float pan,
                                 std::uint32_t source_sample_rate) {
  if (!ring || !ring->valid() || block_align == 0 || ring->block_align() != block_align) return -1;
  const unsigned channels = ring->channels();
  const std::size_t frames = ring->frame_count();
  if (frames == 0 || (channels != 1 && channels != 2)) return -1;
  const std::size_t ring_bytes = frames * static_cast<std::size_t>(block_align);
  Voice voice;
  voice.frames = frames;
  voice.sample_rate = source_sample_rate ? source_sample_rate : output_sample_rate_;
  voice.channels = channels;
  voice.loop = loop;
  voice.playing = true;
  voice.gain = voice.target_gain = clamp_gain(gain);
  voice.pan = voice.target_pan = clamp_pan(pan);
  voice.block_align = block_align;
  voice.cursor = ring_bytes ? static_cast<double>(initial_byte % ring_bytes) / block_align : 0.0;
  voice.total_frames = voice.cursor;
  voice.ring = ring;

  std::lock_guard<std::mutex> lock(mutex_);
  voice.handle = next_handle_++;
  if (next_handle_ <= 0) next_handle_ = 1;
  voices_.push_back(std::move(voice));
  return voices_.back().handle;
}

void AudioMixer::stop(int handle) {
  std::lock_guard<std::mutex> lock(mutex_);
  voices_.erase(std::remove_if(voices_.begin(), voices_.end(),
                               [handle](const Voice& voice) { return voice.handle == handle; }),
                voices_.end());
}

bool AudioMixer::set_voice(int handle, float gain, float pan, std::uint32_t source_sample_rate) {
  gain = clamp_gain(gain);
  pan = clamp_pan(pan);
  std::lock_guard<std::mutex> lock(mutex_);
  for (auto& voice : voices_) {
    if (voice.handle == handle && voice.playing) {
      if (gain != voice.target_gain || pan != voice.target_pan) {
        voice.target_gain = gain;
        voice.target_pan = pan;
        if (voice.has_mixed) {
          // Ramp over 5 ms to avoid discontinuities at audio callback boundaries.
          voice.ramp_frames_left = std::max(1u, output_sample_rate_ / 200);
        } else {
          voice.gain = gain;
          voice.pan = pan;
        }
      }
      if (source_sample_rate) voice.sample_rate = source_sample_rate;
      return true;
    }
  }
  return false;
}

bool AudioMixer::query_ring_byte_cursor(int handle, std::size_t* byte_cursor,
                                        std::size_t* total_consumed_bytes, bool* playing) const {
  if (!byte_cursor || !playing) return false;
  std::lock_guard<std::mutex> lock(mutex_);
  for (const auto& voice : voices_) {
    if (voice.handle != handle) continue;
    if (!voice.ring || !voice.ring->valid() || voice.block_align == 0 || voice.frames == 0) return false;
    *playing = voice.playing;
    const std::size_t frame = static_cast<std::size_t>(
        voice.frames ? std::fmod(voice.cursor, static_cast<double>(voice.frames)) : 0.0);
    *byte_cursor = frame * voice.block_align;
    if (total_consumed_bytes) {
      const std::uint64_t total_frames =
          voice.total_frames > 0.0 ? static_cast<std::uint64_t>(voice.total_frames) : 0u;
      *total_consumed_bytes = static_cast<std::size_t>(total_frames * voice.block_align);
    }
    return true;
  }
  return false;
}

bool AudioMixer::seek_ring_byte(int handle, std::size_t byte_offset) {
  std::lock_guard<std::mutex> lock(mutex_);
  for (auto& voice : voices_) {
    if (voice.handle != handle) continue;
    if (!voice.ring || !voice.ring->valid() || voice.block_align == 0 || voice.frames == 0) return false;
    const std::size_t ring_bytes = voice.frames * voice.block_align;
    const std::size_t offset = ring_bytes ? byte_offset % ring_bytes : 0;
    voice.cursor = static_cast<double>(offset / voice.block_align);
    return true;
  }
  return false;
}

bool AudioMixer::attach_playback_notifications(int handle,
                                               std::shared_ptr<AudioNotifyGroup> notify_group) {
  std::lock_guard<std::mutex> lock(mutex_);
  for (auto& voice : voices_) {
    if (voice.handle == handle) {
      voice.notify_group = std::move(notify_group);
      return true;
    }
  }
  return false;
}

void AudioMixer::stop_all() {
  std::lock_guard<std::mutex> lock(mutex_);
  voices_.clear();
}

bool AudioMixer::is_playing(int handle) const {
  std::lock_guard<std::mutex> lock(mutex_);
  for (const auto& voice : voices_) if (voice.handle == handle) return voice.playing;
  return false;
}

void AudioMixer::configure_output(unsigned output_channels, std::uint32_t output_sample_rate) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (output_channels == 0 || output_sample_rate == 0) return;
  output_channels_ = output_channels;
  output_sample_rate_ = output_sample_rate;
}

void AudioMixer::set_master_gain(float gain) {
  std::lock_guard<std::mutex> lock(mutex_);
  master_gain_ = clamp_gain(gain);
}

float AudioMixer::master_gain() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return master_gain_;
}

void AudioMixer::mix(float* output, std::size_t frames) {
  if (!output) return;
  std::fill(output, output + frames * output_channels_, 0.0f);

  std::vector<std::shared_ptr<AudioNotifyGroup>> pending_notify_group;
  std::vector<std::size_t> pending_old_bytes;
  std::vector<std::size_t> pending_new_bytes;
  std::vector<std::shared_ptr<AudioNotifyGroup>> pending_completion;

  {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& voice : voices_) {
    if (!voice.playing) continue;
    if (voice.ring) {
      if (voice.ring->frame_count() != voice.frames || voice.ring->channels() != voice.channels) continue;
    } else if (voice.samples.size() / voice.channels != voice.frames) {
      continue;
    }
    const double old_total_frames = voice.total_frames;
    for (std::size_t frame = 0; frame < frames; ++frame) {
      if (voice.cursor >= static_cast<double>(voice.frames)) {
        if (voice.loop) {
          voice.cursor = std::fmod(voice.cursor, static_cast<double>(voice.frames));
        } else {
          voice.playing = false;
          break;
        }
      }
      const std::size_t source_frame = static_cast<std::size_t>(voice.cursor);
      const std::size_t next_frame = source_frame + 1 < voice.frames ? source_frame + 1
          : (voice.loop ? 0 : source_frame);
      const float fraction = static_cast<float>(voice.cursor - static_cast<double>(source_frame));
      float left0 = 0.0f;
      float right0 = 0.0f;
      float left1 = 0.0f;
      float right1 = 0.0f;
      float frame0[2] = {0.0f, 0.0f};
      float frame1[2] = {0.0f, 0.0f};
      if (voice.ring) {
        voice.ring->read_frame(source_frame, frame0);
        voice.ring->read_frame(next_frame, frame1);
      } else {
        const std::size_t source = source_frame * voice.channels;
        const std::size_t next = next_frame * voice.channels;
        frame0[0] = voice.samples.at(source);
        frame1[0] = voice.samples.at(next);
        if (voice.channels == 2) {
          frame0[1] = voice.samples.at(source + 1);
          frame1[1] = voice.samples.at(next + 1);
        }
      }
      left0 = frame0[0];
      right0 = voice.channels == 2 ? frame0[1] : left0;
      left1 = frame1[0];
      right1 = voice.channels == 2 ? frame1[1] : left1;
      float left = left0 + (left1 - left0) * fraction;
      float right = right0 + (right1 - right0) * fraction;
      const float gain = master_gain_ * voice.gain;
      left *= gain;
      right *= gain;
      if (output_channels_ == 1) {
        output[frame] += ((left + right) * 0.5f);
      } else {
        const float left_scale = voice.pan > 0.0f ? 1.0f - voice.pan : 1.0f;
        const float right_scale = voice.pan < 0.0f ? 1.0f + voice.pan : 1.0f;
        output[frame * output_channels_] += left * left_scale;
        output[frame * output_channels_ + 1] += right * right_scale;
      }
      voice.has_mixed = true;
      if (voice.ramp_frames_left != 0) {
        const float remaining = static_cast<float>(voice.ramp_frames_left);
        voice.gain += (voice.target_gain - voice.gain) / remaining;
        voice.pan += (voice.target_pan - voice.pan) / remaining;
        --voice.ramp_frames_left;
      }
      const double step = static_cast<double>(voice.sample_rate) / output_sample_rate_;
      voice.cursor += step;
      voice.total_frames += step;
    }
      if (voice.ring && voice.notify_group && voice.block_align != 0 &&
          voice.total_frames > old_total_frames) {
        const auto consumed_bytes = [](double total_frames,
                                      std::uint32_t block_align) {
          if (total_frames <= 0.0 || block_align == 0) return std::size_t{0};
          return static_cast<std::size_t>(total_frames) *
                 static_cast<std::size_t>(block_align);
        };
        pending_notify_group.push_back(voice.notify_group);
        pending_old_bytes.push_back(consumed_bytes(old_total_frames, voice.block_align));
        pending_new_bytes.push_back(consumed_bytes(voice.total_frames, voice.block_align));
      }
      if (!voice.loop && voice.cursor >= static_cast<double>(voice.frames) &&
          old_total_frames < static_cast<double>(voice.frames)) {
        voice.playing = false;
        if (voice.notify_group) pending_completion.push_back(voice.notify_group);
      }
  }
  const auto sample_count = frames * output_channels_;
  for (std::size_t i = 0; i < sample_count; ++i) output[i] = std::clamp(output[i], -1.0f, 1.0f);
  voices_.erase(std::remove_if(voices_.begin(), voices_.end(),
                               [](const Voice& voice) { return !voice.playing; }),
                voices_.end());
  }

  for (std::size_t i = 0; i < pending_notify_group.size(); ++i) {
    if (pending_notify_group[i]) {
      pending_notify_group[i]->notify_range(pending_old_bytes[i],
                                            pending_new_bytes[i]);
    }
  }

  for (auto& group : pending_completion) {
    if (group) group->notify_completion();
  }
}

}  // namespace fl_port
