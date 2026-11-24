#include "linux_port/audio_ring_source.h"

#include <algorithm>
#include <chrono>
#include <cstring>

namespace fl_port {
namespace {
constexpr float clamp_sample(float value) {
  return value < -1.0f ? -1.0f : (value > 1.0f ? 1.0f : value);
}

void convert_raw(const unsigned char* raw, std::vector<float>& out, unsigned channels,
                 unsigned format_tag, unsigned bits_per_sample) {
  if (raw == nullptr || channels == 0 || bits_per_sample == 0 || bits_per_sample % 8 != 0) {
    std::fill(out.begin(), out.end(), 0.0f);
    return;
  }
  const unsigned bytes_per_sample = bits_per_sample / 8u;
  const std::size_t count = out.size();
  for (std::size_t i = 0; i < count; ++i) {
    const unsigned char* p = raw + i * bytes_per_sample;
    float sample = 0.0f;
    if (format_tag == 3 && bits_per_sample == 32) {
      std::memcpy(&sample, p, sizeof(sample));
      if (!(sample >= -1.0f && sample <= 1.0f)) sample = 0.0f;
    } else if (bits_per_sample == 8) {
      sample = (static_cast<float>(static_cast<int>(p[0]) - 128) / 128.0f);
    } else if (bits_per_sample == 16) {
      std::int16_t value{};
      std::memcpy(&value, p, sizeof(value));
      sample = static_cast<float>(value) / 32768.0f;
    } else if (bits_per_sample == 24) {
      std::int32_t value = static_cast<std::int32_t>(p[0]) |
                           (static_cast<std::int32_t>(p[1]) << 8) |
                           (static_cast<std::int32_t>(p[2]) << 16);
      if (value & 0x800000) value |= static_cast<std::int32_t>(0xff000000);
      sample = static_cast<float>(value) / 8388608.0f;
    } else if (bits_per_sample == 32) {
      std::int32_t value{};
      std::memcpy(&value, p, sizeof(value));
      sample = static_cast<float>(value) / 2147483648.0f;
    }
    out[i] = clamp_sample(sample);
  }
}
}

AudioRingSource::AudioRingSource() = default;
AudioRingSource::~AudioRingSource() = default;

bool AudioRingSource::set_format(std::size_t byte_size, unsigned channels,
                                 std::uint32_t block_align, unsigned format_tag,
                                 unsigned bits_per_sample) {
  std::lock_guard<std::mutex> lock(mutex_);
  const bool pcm = format_tag == 1 &&
      (bits_per_sample == 8 || bits_per_sample == 16 ||
       bits_per_sample == 24 || bits_per_sample == 32);
  const bool ieee = format_tag == 3 && bits_per_sample == 32;
  if (byte_size == 0 || (channels != 1 && channels != 2) || (!pcm && !ieee) ||
      block_align != channels * (bits_per_sample / 8u) ||
      byte_size % block_align != 0) {
    valid_ = false;
    raw_.clear();
    decoded_.clear();
    byte_size_ = 0;
    frame_count_ = 0;
    channels_ = 0;
    block_align_ = 0;
    format_tag_ = 0;
    bits_per_sample_ = 0;
    return false;
  }
  const std::size_t frames = byte_size / block_align;
  const bool same_layout = valid_ && byte_size_ == byte_size && frame_count_ == frames &&
                           channels_ == channels && block_align_ == block_align &&
                           format_tag_ == format_tag && bits_per_sample_ == bits_per_sample;
  if (same_layout) return true;
  byte_size_ = byte_size;
  frame_count_ = frames;
  channels_ = channels;
  block_align_ = block_align;
  format_tag_ = format_tag;
  bits_per_sample_ = bits_per_sample;
  raw_.assign(byte_size, 0);
  decoded_.assign(frames * channels, 0.0f);
  valid_ = true;
  return true;
}

bool AudioRingSource::write_bytes_at(std::size_t byte_offset, const unsigned char* source,
                                     std::size_t bytes) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!valid_ || byte_size_ == 0) return false;
  if (bytes == 0) return true;
  if (source == nullptr || bytes > byte_size_) return false;
  const std::size_t offset = byte_offset % byte_size_;
  const std::size_t first = std::min(bytes, byte_size_ - offset);
  std::memcpy(raw_.data() + offset, source, first);
  if (bytes > first) std::memcpy(raw_.data(), source + first, bytes - first);
  convert_raw(raw_.data(), decoded_, channels_, format_tag_, bits_per_sample_);
  return true;
}

bool AudioRingSource::copy_raw_to(std::size_t byte_offset, unsigned char* dest, std::size_t bytes) const {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!dest || bytes == 0 || !valid_ || byte_size_ == 0) return false;
  if (bytes > byte_size_) return false;
  const std::size_t offset = byte_offset % byte_size_;
  const std::size_t first = std::min(bytes, byte_size_ - offset);
  std::memcpy(dest, raw_.data() + offset, first);
  if (bytes > first) std::memcpy(dest + first, raw_.data(), bytes - first);
  return true;
}

bool AudioRingSource::read_frame(std::size_t source_frame, float* samples) const {
  if (!samples) return false;
  std::lock_guard<std::mutex> lock(mutex_);
  if (!valid_ || frame_count_ == 0) return false;
  const std::size_t frame = source_frame % frame_count_;
  for (unsigned i = 0; i < channels_; ++i) {
    samples[i] = decoded_[frame * channels_ + i];
  }
  return true;
}

std::size_t AudioRingSource::byte_size() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return byte_size_;
}

std::size_t AudioRingSource::frame_count() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return frame_count_;
}

std::uint32_t AudioRingSource::block_align() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return block_align_;
}

unsigned AudioRingSource::channels() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return channels_;
}

bool AudioRingSource::valid() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return valid_;
}

}  // namespace fl_port
