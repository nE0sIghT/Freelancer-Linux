#include <SDL3/SDL.h>

#include "linux_port/movie.h"
#include "linux_port/path_util.h"
#include "linux_port/platform.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/adler32.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

struct CodecContextDeleter {
  void operator()(AVCodecContext* value) const { avcodec_free_context(&value); }
};
struct FrameDeleter {
  void operator()(AVFrame* value) const { av_frame_free(&value); }
};
struct PacketDeleter {
  void operator()(AVPacket* value) const { av_packet_free(&value); }
};

struct VideoFrame {
  std::unique_ptr<AVFrame, FrameDeleter> image;
  double seconds;
};

constexpr std::size_t kVideoQueueDepth = 8;
constexpr int kHdIntroWidth = 1440;
constexpr int kHdIntroHeight = 960;
constexpr int kHdIntroBorder = 176;

bool is_hd_edition_intro(const AVCodecContext& codec, const AVPacket& first_packet) {
  // HD Edition v0.7.1 uses the same encoded picture in the English file and
  // in the remux with Russian audio. Identify it without relying on the filename.
  return codec.codec_id == AV_CODEC_ID_VC1 &&
      codec.width == kHdIntroWidth && codec.height == kHdIntroHeight &&
      first_packet.size == 6368 &&
      av_adler32_update(1, first_packet.data, first_packet.size) == 0xc828a9ea;
}

class MoviePlayer {
 public:
  ~MoviePlayer() { close(); }

  long play(const char* requested_path, MovieFrameSink sink, void* context,
            SDL_AudioDeviceID audio_device) {
    close();
    if (!requested_path || !requested_path[0] || !sink) return -1;
    sink_ = sink;
    sink_context_ = context;

    const auto path = fl_port::normalize_path_separators(requested_path);
    const auto resolved = fl_port::resolve_path_case_insensitive({}, path);
    const auto open_path = resolved ? resolved->string() : path;
    if (avformat_open_input(&format_, open_path.c_str(), nullptr, nullptr) < 0) {
      std::fprintf(stderr, "movie: cannot open '%s'\n", path.c_str());
      close();
      return -1;
    }
    if (avformat_find_stream_info(format_, nullptr) < 0) {
      std::fprintf(stderr, "movie: cannot read stream information for '%s'\n", path.c_str());
      close();
      return -1;
    }

    video_index_ = av_find_best_stream(format_, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    audio_index_ = av_find_best_stream(format_, AVMEDIA_TYPE_AUDIO, -1, video_index_, nullptr, 0);
    if (video_index_ < 0 || !open_codec(video_index_, video_codec_)) {
      std::fprintf(stderr, "movie: no usable video stream in '%s'\n", path.c_str());
      close();
      return -1;
    }
    if (audio_index_ >= 0 && !open_codec(audio_index_, audio_codec_)) {
      audio_codec_.reset();
      audio_index_ = -1;
    }

    if (audio_codec_) open_audio(audio_device);
    packet_.reset(av_packet_alloc());
    video_frame_.reset(av_frame_alloc());
    audio_frame_.reset(av_frame_alloc());
    if (!packet_ || !video_frame_ || !audio_frame_) {
      close();
      return -1;
    }

    wall_start_ = Clock::now();
    playing_ = true;
    fl_port::log_message(fl_port::LogLevel::Info, "movie: playing '" + open_path + "'");
    return 0;
  }

  bool update() {
    if (!playing_) return false;
    SDL_PumpEvents();
    if (SDL_HasEvent(SDL_EVENT_QUIT)) return true;
    const bool* keys = SDL_GetKeyboardState(nullptr);
    if (keys && (keys[SDL_SCANCODE_ESCAPE] || keys[SDL_SCANCODE_LSHIFT] ||
                 keys[SDL_SCANCODE_RSHIFT])) {
      close();
      return false;
    }
    // Keep demuxing while a future frame is waiting for its presentation time.
    // Audio packets can be interleaved between frames with distant timestamps.
    for (int work = 0; work < 64 && video_queue_.size() < kVideoQueueDepth; ++work) {
      if (receive_video()) continue;
      if (!playing_) return false;
      receive_audio();

      if (input_eof_) {
        drain_decoders();
        if (receive_video()) continue;
        if (!playing_) return false;
        receive_audio();
        break;
      }

      const int result = av_read_frame(format_, packet_.get());
      if (result < 0) {
        input_eof_ = true;
        continue;
      }
      AVCodecContext* codec = nullptr;
      if (packet_->stream_index == video_index_) {
        codec = video_codec_.get();
        if (!seen_video_packet_) {
          crop_hd_intro_ = is_hd_edition_intro(*codec, *packet_);
          seen_video_packet_ = true;
        }
      }
      else if (packet_->stream_index == audio_index_) codec = audio_codec_.get();
      if (codec) {
        const int sent = avcodec_send_packet(codec, packet_.get());
        if (sent < 0 && sent != AVERROR(EAGAIN)) {
          std::fprintf(stderr, "movie: decoder rejected a packet\n");
        }
      }
      av_packet_unref(packet_.get());
    }
    if (!video_queue_.empty()) {
      const double wall_seconds = media_start_seconds_ +
          std::chrono::duration<double>(Clock::now() - wall_start_).count();
      const double audio_seconds = audio_clock().value_or(wall_seconds);
      const double delay = video_queue_.front().seconds - std::max(audio_seconds, wall_seconds);
      if (delay >= 0.001) {
        SDL_Delay(static_cast<Uint32>(std::min(delay * 1000, 10.0)));
        return true;
      }

      if (!present_video(*video_queue_.front().image)) {
        close();
        return false;
      }
      video_queue_.pop_front();
      return true;
    }

    if (video_drained_ && audio_drained_ && !wait_for_audio()) {
      playing_ = false;
      fl_port::log_message(fl_port::LogLevel::Info, "movie: playback finished");
    }
    return playing_;
  }

  void close() {
    playing_ = false;
    if (audio_stream_) SDL_DestroyAudioStream(audio_stream_);
    audio_stream_ = nullptr;
    sink_ = nullptr;
    sink_context_ = nullptr;
    if (swr_) swr_free(&swr_);
    if (sws_) sws_freeContext(sws_);
    sws_ = nullptr;
    video_codec_.reset();
    audio_codec_.reset();
    video_frame_.reset();
    audio_frame_.reset();
    packet_.reset();
    if (format_) avformat_close_input(&format_);
    format_ = nullptr;
    video_index_ = -1;
    audio_index_ = -1;
    input_eof_ = false;
    seen_video_packet_ = false;
    crop_hd_intro_ = false;
    video_flush_sent_ = false;
    audio_flush_sent_ = false;
    video_drained_ = false;
    audio_drained_ = true;
    video_queue_.clear();
    have_media_start_ = false;
    have_audio_start_ = false;
    audio_start_seconds_ = 0.0;
    audio_submitted_bytes_ = 0;
    last_queued_audio_ = -1;
    bgra_.clear();
    audio_buffer_.clear();
  }

 private:
  bool open_codec(int stream_index, std::unique_ptr<AVCodecContext, CodecContextDeleter>& out) {
    AVStream* stream = format_->streams[stream_index];
    const AVCodec* decoder = avcodec_find_decoder(stream->codecpar->codec_id);
    if (!decoder) return false;
    out.reset(avcodec_alloc_context3(decoder));
    return out && avcodec_parameters_to_context(out.get(), stream->codecpar) >= 0 &&
        avcodec_open2(out.get(), decoder, nullptr) >= 0;
  }

  void open_audio(SDL_AudioDeviceID device) {
    AVChannelLayout stereo;
    av_channel_layout_default(&stereo, 2);
    if (swr_alloc_set_opts2(&swr_, &stereo, AV_SAMPLE_FMT_S16, 48000,
          &audio_codec_->ch_layout, audio_codec_->sample_fmt, audio_codec_->sample_rate,
          0, nullptr) < 0 || swr_init(swr_) < 0) {
      av_channel_layout_uninit(&stereo);
      swr_free(&swr_);
      audio_codec_.reset();
      audio_index_ = -1;
      audio_drained_ = true;
      return;
    }
    av_channel_layout_uninit(&stereo);
    SDL_AudioSpec spec{SDL_AUDIO_S16, 2, 48000};
    if (device) {
      audio_stream_ = SDL_CreateAudioStream(&spec, nullptr);
      if (audio_stream_ && !SDL_BindAudioStream(device, audio_stream_)) {
        SDL_DestroyAudioStream(audio_stream_);
        audio_stream_ = nullptr;
      }
    } else {
      audio_stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,
          &spec, nullptr, nullptr);
      if (audio_stream_ && !SDL_ResumeAudioStreamDevice(audio_stream_)) {
        SDL_DestroyAudioStream(audio_stream_);
        audio_stream_ = nullptr;
      }
    }
    if (!audio_stream_) {
      std::fprintf(stderr, "movie: audio output unavailable: %s\n", SDL_GetError());
      swr_free(&swr_);
      audio_codec_.reset();
      audio_index_ = -1;
      audio_drained_ = true;
      return;
    }
    audio_drained_ = false;
  }

  bool receive_video() {
    if (!video_codec_ || video_drained_) return false;
    const int result = avcodec_receive_frame(video_codec_.get(), video_frame_.get());
    if (result == AVERROR_EOF || (video_flush_sent_ && result < 0)) {
      video_drained_ = true;
      return false;
    }
    if (result < 0) return false;
    const auto timestamp = video_frame_->best_effort_timestamp;
    const double seconds = timestamp == AV_NOPTS_VALUE ? 0.0 :
        timestamp * av_q2d(format_->streams[video_index_]->time_base);
    if (!have_media_start_) {
      media_start_seconds_ = seconds;
      wall_start_ = Clock::now();
      have_media_start_ = true;
    }

    std::unique_ptr<AVFrame, FrameDeleter> frame(av_frame_clone(video_frame_.get()));
    av_frame_unref(video_frame_.get());
    if (!frame) {
      std::fprintf(stderr, "movie: could not queue video frame\n");
      playing_ = false;
      return false;
    }
    video_queue_.push_back({std::move(frame), seconds});
    return true;
  }

  bool present_video(const AVFrame& frame) {
    const int frame_width = frame.width;
    const int frame_height = frame.height;
    sws_ = sws_getCachedContext(sws_, frame_width, frame_height,
        static_cast<AVPixelFormat>(frame.format), frame_width, frame_height,
        AV_PIX_FMT_BGRA, SWS_BILINEAR, nullptr, nullptr, nullptr);
    bgra_.resize(static_cast<std::size_t>(frame_width) * frame_height * 4 +
                 AV_INPUT_BUFFER_PADDING_SIZE);
    std::uint8_t* output[] = {bgra_.data(), nullptr, nullptr, nullptr};
    int strides[] = {frame_width * 4, 0, 0, 0};
    if (!sws_ || sws_scale(sws_, frame.data, frame.linesize, 0,
                          frame_height, output, strides) != frame_height) {
      std::fprintf(stderr, "movie: video conversion failed\n");
      return false;
    }
    // Remove the encoded margins before the game renderer fits the picture.
    const int border = crop_hd_intro_ && frame_width == kHdIntroWidth &&
        frame_height == kHdIntroHeight ? kHdIntroBorder : 0;
    const auto* picture = bgra_.data() + std::size_t(border) * strides[0];
    if (!sink_(sink_context_, picture, frame_width, frame_height - 2 * border)) {
      std::fprintf(stderr, "movie: could not present frame in the game window\n");
      return false;
    }
    return true;
  }

  void receive_audio() {
    if (!audio_codec_ || audio_drained_) return;
    for (;;) {
      const int result = avcodec_receive_frame(audio_codec_.get(), audio_frame_.get());
      if (result == AVERROR_EOF || (audio_flush_sent_ && result < 0)) {
        flush_audio();
        audio_drained_ = true;
        return;
      }
      if (result < 0) return;
      const int samples = static_cast<int>(av_rescale_rnd(
          swr_get_delay(swr_, audio_codec_->sample_rate) + audio_frame_->nb_samples,
          48000, audio_codec_->sample_rate, AV_ROUND_UP));
      audio_buffer_.resize(static_cast<std::size_t>(samples) * 2);
      std::uint8_t* output[] = {
          reinterpret_cast<std::uint8_t*>(audio_buffer_.data()), nullptr};
      const int converted = swr_convert(swr_, output, samples,
          const_cast<const std::uint8_t**>(audio_frame_->extended_data),
          audio_frame_->nb_samples);
      if (converted > 0 && audio_stream_) {
        if (!have_audio_start_) {
          const auto timestamp = audio_frame_->best_effort_timestamp;
          audio_start_seconds_ = timestamp == AV_NOPTS_VALUE ? media_start_seconds_ :
              timestamp * av_q2d(format_->streams[audio_index_]->time_base);
          have_audio_start_ = true;
        }
        queue_audio(converted);
      }
      av_frame_unref(audio_frame_.get());
    }
  }

  void queue_audio(int samples) {
    const int bytes = samples * 4;
    if (SDL_PutAudioStreamData(audio_stream_, audio_buffer_.data(), bytes))
      audio_submitted_bytes_ += static_cast<std::uint64_t>(bytes);
  }

  void flush_audio() {
    // Drain both resamplers. SDL may otherwise retain input below its lookahead
    // requirement when the output device runs at a different sample rate.
    if (!audio_stream_) return;
    audio_buffer_.resize(256 * 2);
    std::uint8_t* output[] = {reinterpret_cast<std::uint8_t*>(audio_buffer_.data())};
    for (int converted; (converted = swr_convert(swr_, output, 256, nullptr, 0)) > 0;)
      queue_audio(converted);
    SDL_FlushAudioStream(audio_stream_);
  }

  bool wait_for_audio() {
    if (!audio_stream_) return false;
    const int queued = SDL_GetAudioStreamQueued(audio_stream_);
    if (queued <= 0) return false;
    const auto now = Clock::now();
    if (queued != last_queued_audio_) {
      last_queued_audio_ = queued;
      audio_progress_ = now;
    } else if (now - audio_progress_ > std::chrono::seconds(2)) {
      std::fprintf(stderr, "movie: audio stopped draining (%d bytes queued)\n", queued);
      return false;
    }
    SDL_Delay(5);
    return true;
  }

  std::optional<double> audio_clock() const {
    if (!audio_stream_ || !have_audio_start_) return std::nullopt;
    const int queued = std::max(SDL_GetAudioStreamQueued(audio_stream_), 0);
    if (audio_drained_ && queued == 0) return std::nullopt;
    const std::uint64_t consumed = audio_submitted_bytes_ > static_cast<std::uint64_t>(queued)
        ? audio_submitted_bytes_ - static_cast<std::uint64_t>(queued) : 0;
    return audio_start_seconds_ + static_cast<double>(consumed / 4) / 48000.0;
  }

  void drain_decoders() {
    if (!video_drained_ && !video_flush_sent_)
      video_flush_sent_ = avcodec_send_packet(video_codec_.get(), nullptr) != AVERROR(EAGAIN);
    if (audio_codec_ && !audio_drained_ && !audio_flush_sent_)
      audio_flush_sent_ = avcodec_send_packet(audio_codec_.get(), nullptr) != AVERROR(EAGAIN);
    if (!audio_codec_) audio_drained_ = true;
  }

  AVFormatContext* format_ = nullptr;
  std::unique_ptr<AVCodecContext, CodecContextDeleter> video_codec_;
  std::unique_ptr<AVCodecContext, CodecContextDeleter> audio_codec_;
  std::unique_ptr<AVFrame, FrameDeleter> video_frame_;
  std::unique_ptr<AVFrame, FrameDeleter> audio_frame_;
  std::unique_ptr<AVPacket, PacketDeleter> packet_;
  SwsContext* sws_ = nullptr;
  SwrContext* swr_ = nullptr;
  MovieFrameSink sink_ = nullptr;
  void* sink_context_ = nullptr;
  SDL_AudioStream* audio_stream_ = nullptr;
  int video_index_ = -1;
  int audio_index_ = -1;
  int last_queued_audio_ = -1;
  bool playing_ = false;
  bool input_eof_ = false;
  bool seen_video_packet_ = false;
  bool crop_hd_intro_ = false;
  bool video_flush_sent_ = false;
  bool audio_flush_sent_ = false;
  bool video_drained_ = false;
  bool audio_drained_ = true;
  bool have_media_start_ = false;
  bool have_audio_start_ = false;
  double media_start_seconds_ = 0.0;
  double audio_start_seconds_ = 0.0;
  std::uint64_t audio_submitted_bytes_ = 0;
  Clock::time_point wall_start_{};
  Clock::time_point audio_progress_{};
  std::deque<VideoFrame> video_queue_;
  std::vector<std::uint8_t> bgra_;
  std::vector<std::int16_t> audio_buffer_;
};

MoviePlayer g_player;

}  // namespace

extern "C" __attribute__((visibility("default"))) void MediaPlayer_SetApproach(int) {}
extern "C" __attribute__((visibility("default"))) void MediaPlayer_Startup() {}
extern "C" __attribute__((visibility("default"))) long MediaPlayer_PlayMovieInGame(
    const char* path, MovieFrameSink sink, void* context, std::uint32_t audio_device) {
  return g_player.play(path, sink, context, audio_device);
}
extern "C" __attribute__((visibility("default"))) bool MediaPlayer_UpdateMovie() {
  return g_player.update();
}
extern "C" __attribute__((visibility("default"))) void MediaPlayer_StopMovie() {
  g_player.close();
}
extern "C" __attribute__((visibility("default"))) void MediaPlayer_FreeMovie() {
  g_player.close();
}
extern "C" __attribute__((visibility("default"))) void MediaPlayer_Shutdown() {
  g_player.close();
}
