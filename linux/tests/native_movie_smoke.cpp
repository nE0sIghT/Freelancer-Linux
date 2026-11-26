#include <SDL3/SDL.h>

#include "linux_port/movie.h"
#include "linux_port/sdl_audio_backend.h"

#include <chrono>
#include <csignal>
#include <cstdio>
#include <string_view>

extern "C" void MediaPlayer_Startup();
extern "C" bool MediaPlayer_UpdateMovie();
extern "C" void MediaPlayer_StopMovie();
extern "C" void MediaPlayer_Shutdown();

struct FrameProbe {
  unsigned count = 0;
  bool saw_picture = false;
};

static bool inspect_frame(void* context, const std::uint8_t* pixels, int width, int height)
{
  if (!pixels || width <= 0 || height <= 0) return false;
  auto& probe = *static_cast<FrameProbe*>(context);
  ++probe.count;
  for (int y = 0; y < height && !probe.saw_picture; ++y) {
    const auto* p = pixels + std::size_t(y) * width * 4;
    for (int x = 0; x < width && !probe.saw_picture; ++x, p += 4)
      probe.saw_picture = p[0] > 24 || p[1] > 24 || p[2] > 24;
  }
  return true;
}

int main(int argc, char** argv) {
  const bool interrupt = argc > 1 && std::string_view(argv[1]) == "--interrupt";
  const int first = interrupt ? 2 : 1;
  if (argc <= first) {
    std::fprintf(stderr, "usage: native_movie_smoke [--interrupt] <movie>...\n");
    return 2;
  }
  if (!SDL_Init(SDL_INIT_EVENTS)) {
    std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
    return 1;
  }
  fl_port::SdlAudioBackend audio;
  if (!audio.init()) {
    std::fprintf(stderr, "game audio: %s\n", SDL_GetError());
    return 1;
  }

  MediaPlayer_Startup();
  FrameProbe probe;
  const auto device = audio.playback_device();
  if (MediaPlayer_PlayMovieInGame("/definitely/missing/movie.wmv", inspect_frame, &probe, device) >= 0 ||
      MediaPlayer_UpdateMovie()) {
    std::fprintf(stderr, "missing movie contract failed\n");
    return 1;
  }
  for (int i = first; i < argc; ++i) {
    probe = {};
    const auto start = std::chrono::steady_clock::now();
    if (MediaPlayer_PlayMovieInGame(argv[i], inspect_frame, &probe, device) < 0) return 1;
    while (MediaPlayer_UpdateMovie()) {
      const auto elapsed = std::chrono::steady_clock::now() - start;
      if (elapsed >= std::chrono::minutes(5)) {
        std::fprintf(stderr, "movie playback timeout\n");
        return 1;
      }
      if (interrupt && probe.saw_picture && elapsed >= std::chrono::seconds(3)) {
        std::raise(SIGINT);
        if (!MediaPlayer_UpdateMovie() || !SDL_HasEvent(SDL_EVENT_QUIT)) {
          std::fprintf(stderr, "movie update did not return control for SDL quit\n");
          return 1;
        }
        SDL_FlushEvent(SDL_EVENT_QUIT);
        break;
      }
    }
    if (!probe.saw_picture) {
      std::fprintf(stderr, "no visible decoded video pixels\n");
      return 1;
    }
    MediaPlayer_StopMovie();
    const auto elapsed = std::chrono::steady_clock::now() - start;
    std::printf("%s: %u frames in %.2f seconds\n", argv[i], probe.count,
                std::chrono::duration<double>(elapsed).count());
  }
  MediaPlayer_Shutdown();
  audio.shutdown();
  SDL_Quit();
  std::puts("native_movie_smoke: PASS");
  return 0;
}
