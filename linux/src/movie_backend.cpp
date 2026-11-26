#include <SDL3/SDL.h>

#include "linux_port/path_util.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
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

class MoviePlayer {
 public:
  ~MoviePlayer() { close(); }

  long play(SDL_Window* parent, bool fullscreen, const char* requested_path) {
    close();
    if (!requested_path || !requested_path[0]) return -1;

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
    if (audio_index_ >= 0 && !open_codec(audio_index_, audio_codec_)) audio_index_ = -1;

    parent_ = parent;
    int width = video_codec_->width;
    int height = video_codec_->height;
    if (parent_) SDL_GetWindowSize(parent_, &width, &height);
    width = std::max(width, 1);
    height = std::max(height, 1);
    window_ = SDL_CreateWindow("Freelancer", width, height,
        SDL_WINDOW_BORDERLESS | SDL_WINDOW_ALWAYS_ON_TOP |
        SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN);
    if (!window_) return fail_sdl("SDL_CreateWindow");
    if (parent_ && !fullscreen && !(SDL_GetWindowFlags(parent_) & SDL_WINDOW_HIDDEN) &&
        !SDL_SetWindowParent(window_, parent_))
      return fail_sdl("SDL_SetWindowParent");
    if (fullscreen && !SDL_SetWindowFullscreen(window_, true))
      return fail_sdl("SDL_SetWindowFullscreen");
    // An automatic renderer can select a separate OpenGL driver while the game
    // uses Vulkan. These video frames only need the SDL window framebuffer.
    renderer_ = SDL_CreateRenderer(window_, "software");
    if (!renderer_) return fail_sdl("SDL_CreateRenderer");
    texture_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32,
        SDL_TEXTUREACCESS_STREAMING, video_codec_->width, video_codec_->height);
    if (!texture_) return fail_sdl("SDL_CreateTexture");
    if (!SDL_SetTextureScaleMode(texture_, SDL_SCALEMODE_LINEAR) ||
        !SDL_SetTextureBlendMode(texture_, SDL_BLENDMODE_NONE))
      return fail_sdl("configure video texture");

    sws_ = sws_getContext(video_codec_->width, video_codec_->height,
        video_codec_->pix_fmt, video_codec_->width, video_codec_->height,
        AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (!sws_) {
      std::fprintf(stderr, "movie: cannot create video converter\n");
      close();
      return -1;
    }
    rgba_.resize(static_cast<std::size_t>(video_codec_->width) * video_codec_->height * 4);

    if (audio_codec_) open_audio();
    packet_.reset(av_packet_alloc());
    video_frame_.reset(av_frame_alloc());
    audio_frame_.reset(av_frame_alloc());
    if (!packet_ || !video_frame_ || !audio_frame_) {
      close();
      return -1;
    }

    wall_start_ = Clock::now();
    playing_ = true;
    if (!SDL_ShowWindow(window_)) return fail_sdl("SDL_ShowWindow");
    SDL_RaiseWindow(window_);
    return 0;
  }

  bool update() {
    if (!playing_) return false;
    SDL_PumpEvents();
    const bool* keys = SDL_GetKeyboardState(nullptr);
    if (keys && (keys[SDL_SCANCODE_ESCAPE] || keys[SDL_SCANCODE_LSHIFT] ||
                 keys[SDL_SCANCODE_RSHIFT])) {
      close();
      return false;
    }
    if (pending_video_) {
      const auto now = Clock::now();
      auto wait = std::chrono::milliseconds(0);
      const double wall_seconds = media_start_seconds_ +
          std::chrono::duration<double>(now - wall_start_).count();
      if (const auto audio_seconds = audio_clock()) {
        wait = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::duration<double>(pending_seconds_ -
                std::max(*audio_seconds, wall_seconds)));
      } else {
        const auto due = wall_start_ + std::chrono::duration_cast<Clock::duration>(
            std::chrono::duration<double>(pending_seconds_ - media_start_seconds_));
        if (now < due) wait = std::chrono::duration_cast<std::chrono::milliseconds>(due - now);
      }
      if (wait.count() > 0) {
        wait = std::min(wait, std::chrono::milliseconds(10));
        if (wait.count() > 0) SDL_Delay(static_cast<Uint32>(wait.count()));
        return true;
      }
      if (!present_video()) {
        fail_sdl("present video");
        return false;
      }
      pending_video_ = false;
    }

    while (playing_ && !pending_video_) {
      if (receive_video()) break;
      receive_audio();

      if (input_eof_) {
        drain_decoders();
        if (receive_video()) break;
        receive_audio();
        if (video_drained_ && audio_drained_) {
          if (audio_stream_ && SDL_GetAudioStreamQueued(audio_stream_) > 0) {
            SDL_Delay(5);
            return true;
          }
          playing_ = false;
          return false;
        }
        continue;
      }

      const int result = av_read_frame(format_, packet_.get());
      if (result < 0) {
        input_eof_ = true;
        continue;
      }
      AVCodecContext* codec = nullptr;
      if (packet_->stream_index == video_index_) codec = video_codec_.get();
      else if (packet_->stream_index == audio_index_) codec = audio_codec_.get();
      if (codec) {
        const int sent = avcodec_send_packet(codec, packet_.get());
        if (sent < 0 && sent != AVERROR(EAGAIN)) {
          std::fprintf(stderr, "movie: decoder rejected a packet\n");
        }
      }
      av_packet_unref(packet_.get());
    }
    return playing_;
  }

  void close() {
    playing_ = false;
    if (audio_stream_) SDL_DestroyAudioStream(audio_stream_);
    audio_stream_ = nullptr;
    if (texture_) SDL_DestroyTexture(texture_);
    texture_ = nullptr;
    if (renderer_) SDL_DestroyRenderer(renderer_);
    renderer_ = nullptr;
    if (window_) SDL_DestroyWindow(window_);
    window_ = nullptr;
    if (parent_) SDL_RaiseWindow(parent_);
    parent_ = nullptr;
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
    video_flush_sent_ = false;
    audio_flush_sent_ = false;
    video_drained_ = false;
    audio_drained_ = true;
    pending_video_ = false;
    have_media_start_ = false;
    have_audio_start_ = false;
    audio_start_seconds_ = 0.0;
    audio_submitted_bytes_ = 0;
    rgba_.clear();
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

  long fail_sdl(const char* operation) {
    std::fprintf(stderr, "movie: %s failed: %s\n", operation, SDL_GetError());
    close();
    return -1;
  }

  void open_audio() {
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
    audio_stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,
        &spec, nullptr, nullptr);
    if (!audio_stream_) {
      std::fprintf(stderr, "movie: audio output unavailable: %s\n", SDL_GetError());
      swr_free(&swr_);
      audio_codec_.reset();
      audio_index_ = -1;
      audio_drained_ = true;
      return;
    }
    SDL_ResumeAudioStreamDevice(audio_stream_);
    audio_drained_ = false;
  }

  bool receive_video() {
    if (!video_codec_ || video_drained_) return false;
    const int result = avcodec_receive_frame(video_codec_.get(), video_frame_.get());
    if (result == AVERROR_EOF) {
      video_drained_ = true;
      return false;
    }
    if (result < 0) return false;
    const auto timestamp = video_frame_->best_effort_timestamp;
    pending_seconds_ = timestamp == AV_NOPTS_VALUE ? 0.0 :
        timestamp * av_q2d(format_->streams[video_index_]->time_base);
    if (!have_media_start_) {
      media_start_seconds_ = pending_seconds_;
      wall_start_ = Clock::now();
      have_media_start_ = true;
    }
    std::uint8_t* output[] = {rgba_.data(), nullptr, nullptr, nullptr};
    int strides[] = {video_codec_->width * 4, 0, 0, 0};
    sws_scale(sws_, video_frame_->data, video_frame_->linesize, 0,
        video_codec_->height, output, strides);
    pending_video_ = true;
    av_frame_unref(video_frame_.get());
    return true;
  }

  void receive_audio() {
    if (!audio_codec_ || audio_drained_) return;
    for (;;) {
      const int result = avcodec_receive_frame(audio_codec_.get(), audio_frame_.get());
      if (result == AVERROR_EOF) {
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
        const int bytes = converted * 4;
        if (SDL_PutAudioStreamData(audio_stream_, audio_buffer_.data(), bytes))
          audio_submitted_bytes_ += static_cast<std::uint64_t>(bytes);
      }
      av_frame_unref(audio_frame_.get());
    }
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
    if (!video_flush_sent_) {
      avcodec_send_packet(video_codec_.get(), nullptr);
      video_flush_sent_ = true;
    }
    if (audio_codec_ && !audio_flush_sent_) {
      avcodec_send_packet(audio_codec_.get(), nullptr);
      audio_flush_sent_ = true;
    }
    if (!audio_codec_) audio_drained_ = true;
  }

  bool present_video() {
    int width = 0;
    int height = 0;
    if (!SDL_UpdateTexture(texture_, nullptr, rgba_.data(), video_codec_->width * 4) ||
        !SDL_GetCurrentRenderOutputSize(renderer_, &width, &height))
      return false;
    const float scale = std::min(static_cast<float>(width) / video_codec_->width,
                                 static_cast<float>(height) / video_codec_->height);
    SDL_FRect destination{
        (width - video_codec_->width * scale) * 0.5f,
        (height - video_codec_->height * scale) * 0.5f,
        video_codec_->width * scale,
        video_codec_->height * scale};
    return SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255) &&
           SDL_RenderClear(renderer_) &&
           SDL_RenderTexture(renderer_, texture_, nullptr, &destination) &&
           SDL_RenderPresent(renderer_);
  }

  AVFormatContext* format_ = nullptr;
  std::unique_ptr<AVCodecContext, CodecContextDeleter> video_codec_;
  std::unique_ptr<AVCodecContext, CodecContextDeleter> audio_codec_;
  std::unique_ptr<AVFrame, FrameDeleter> video_frame_;
  std::unique_ptr<AVFrame, FrameDeleter> audio_frame_;
  std::unique_ptr<AVPacket, PacketDeleter> packet_;
  SwsContext* sws_ = nullptr;
  SwrContext* swr_ = nullptr;
  SDL_Window* parent_ = nullptr;
  SDL_Window* window_ = nullptr;
  SDL_Renderer* renderer_ = nullptr;
  SDL_Texture* texture_ = nullptr;
  SDL_AudioStream* audio_stream_ = nullptr;
  int video_index_ = -1;
  int audio_index_ = -1;
  bool playing_ = false;
  bool input_eof_ = false;
  bool video_flush_sent_ = false;
  bool audio_flush_sent_ = false;
  bool video_drained_ = false;
  bool audio_drained_ = true;
  bool pending_video_ = false;
  bool have_media_start_ = false;
  bool have_audio_start_ = false;
  double pending_seconds_ = 0.0;
  double media_start_seconds_ = 0.0;
  double audio_start_seconds_ = 0.0;
  std::uint64_t audio_submitted_bytes_ = 0;
  Clock::time_point wall_start_{};
  std::vector<std::uint8_t> rgba_;
  std::vector<std::int16_t> audio_buffer_;
};

MoviePlayer g_player;

}  // namespace

extern "C" __attribute__((visibility("default"))) void MediaPlayer_SetApproach(int) {}
extern "C" __attribute__((visibility("default"))) void MediaPlayer_Startup() {}
extern "C" __attribute__((visibility("default"))) long MediaPlayer_PlayMovie(
    void* window, bool fullscreen, const char* path) {
  return g_player.play(static_cast<SDL_Window*>(window), fullscreen, path);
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
