#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace fl_port {

class AudioRingSource {
 public:
  AudioRingSource();
  ~AudioRingSource();

  bool set_format(std::size_t byte_size, unsigned channels, std::uint32_t block_align,
                  unsigned format_tag, unsigned bits_per_sample);
  bool write_bytes_at(std::size_t byte_offset, const unsigned char* source,
                      std::size_t bytes);
  bool read_frame(std::size_t source_frame, float* samples) const;
  bool copy_raw_to(std::size_t byte_offset, unsigned char* dest, std::size_t bytes) const;

  std::size_t byte_size() const;
  std::size_t frame_count() const;
  std::uint32_t block_align() const;
  unsigned channels() const;
  bool valid() const;

 private:
  mutable std::mutex mutex_;
  std::vector<unsigned char> raw_;
  std::vector<float> decoded_;
  std::size_t byte_size_{0};
  std::size_t frame_count_{0};
  std::uint32_t block_align_{0};
  unsigned channels_{0};
  unsigned format_tag_{0};
  unsigned bits_per_sample_{0};
  bool valid_{false};
};

}  // namespace fl_port
