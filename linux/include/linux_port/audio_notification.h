#pragma once
#ifndef FL_LINUX_32BIT
#define FL_LINUX_32BIT 0
#endif

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "linux_port/native_primitives.h"

namespace fl_port {

class AudioNotifyHandle {
 public:
  explicit AudioNotifyHandle(void* event_handle)
      : event_handle_(event_handle) {
    acquired_ = event_handle_ && fl_sync_acquire_handle(event_handle_) != 0;
  }

  ~AudioNotifyHandle() {
    if (acquired_ && event_handle_) {
      fl_sync_release_handle(event_handle_);
    }
  }

  bool acquired() const { return acquired_; }
  void* handle() const { return event_handle_; }

 private:
  void* event_handle_{};
  bool acquired_{false};
};

class AudioNotifyGroup {
 public:
  explicit AudioNotifyGroup(std::size_t byte_size) : byte_size_(byte_size) {}

  void attach(std::size_t offset,
              std::shared_ptr<AudioNotifyHandle> event) {
    if (!event || !event->acquired()) return;
    offsets_.push_back(offset);
    events_.push_back(std::move(event));
  }

  void attach_stop(std::shared_ptr<AudioNotifyHandle> event) {
    if (!event || !event->acquired()) return;
    stop_events_.push_back(std::move(event));
  }

  bool notify_completion() {
    if (stop_events_.empty()) return false;

    bool signaled_any = false;
    for (auto& event : stop_events_) {
      if (!event || !event->acquired()) continue;
      (void)fl_sync_set(event->handle());
      signaled_any = true;
    }
    return signaled_any;
  }

  bool notify_range(std::size_t old_abs_bytes, std::size_t new_abs_bytes) const {
    if (byte_size_ == 0 || events_.empty() || new_abs_bytes <= old_abs_bytes)
      return false;

    const std::size_t moved = new_abs_bytes - old_abs_bytes;
    const std::size_t old = old_abs_bytes % byte_size_;
    const std::size_t new_pos = new_abs_bytes % byte_size_;
    const bool full_wrap = moved >= byte_size_;

    bool signaled_any = false;
    for (std::size_t i = 0; i < events_.size(); ++i) {
      const std::size_t marker = offsets_[i];
      if (marker >= byte_size_) continue;

      bool crossed = false;
      if (full_wrap) {
        crossed = true;
      } else if (old == new_pos) {
        crossed = false;
      } else if (old < new_pos) {
        crossed = marker > old && marker <= new_pos;
      } else {
        crossed = marker > old || marker <= new_pos;
      }

      if (!crossed) continue;
      AudioNotifyHandle* event = events_[i].get();
      if (!event || !event->acquired()) continue;
      // The handle is retained by this shared object while this const member is
      // running.  The underlying event may have been closed by the application,
      // but fl_sync_set validates the registry and cannot touch freed storage.
      (void)fl_sync_set(event->handle());
      signaled_any = true;
    }
    return signaled_any;
  }

  std::size_t size() const { return byte_size_; }
  std::size_t count() const { return offsets_.size() + stop_events_.size(); }

 private:
  std::size_t byte_size_{0};
  std::vector<std::size_t> offsets_{};
  std::vector<std::shared_ptr<AudioNotifyHandle>> events_{};
  std::vector<std::shared_ptr<AudioNotifyHandle>> stop_events_{};
};

}  // namespace fl_port
