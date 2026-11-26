#include <SDL3/SDL.h>

#include "linux_port/movie.h"

#include <chrono>
#include <csignal>
#include <cstdio>

extern "C" void MediaPlayer_Startup();
extern "C" bool MediaPlayer_UpdateMovie();
extern "C" void MediaPlayer_StopMovie();
extern "C" void MediaPlayer_Shutdown();

static bool inspect_frame(void* context, const std::uint8_t* pixels, int width, int height)
{
  if (!pixels || width <= 0 || height <= 0)
    return false;
  auto& saw_picture = *static_cast<bool*>(context);
  for (int y = 0; y < height && !saw_picture; ++y) {
    const auto* p = pixels + std::size_t(y) * width * 4;
    for (int x = 0; x < width && !saw_picture; ++x, p += 4)
      saw_picture = p[0] > 24 || p[1] > 24 || p[2] > 24;
  }
  return true;
}

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: native_movie_smoke <movie>\n");
    return 2;
  }
  if (!SDL_Init(SDL_INIT_EVENTS | SDL_INIT_AUDIO)) {
    std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
    return 1;
  }

  bool saw_picture = false;
  MediaPlayer_Startup();
  if (MediaPlayer_PlayMovieInGame("/definitely/missing/movie.wmv", inspect_frame, &saw_picture) >= 0 ||
      MediaPlayer_UpdateMovie()) {
    std::fprintf(stderr, "missing movie contract failed\n");
    return 1;
  }
  if (MediaPlayer_PlayMovieInGame(argv[1], inspect_frame, &saw_picture) < 0) return 1;
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
  while (MediaPlayer_UpdateMovie()) {
    if (std::chrono::steady_clock::now() >= deadline) {
      std::fprintf(stderr, "movie playback timeout\n");
      return 1;
    }
  }
  if (!saw_picture) {
    std::fprintf(stderr, "no visible decoded video pixels\n");
    return 1;
  }
  MediaPlayer_StopMovie();
  if (MediaPlayer_PlayMovieInGame(argv[1], inspect_frame, &saw_picture) < 0) return 1;
  // The game owns the event queue and handles termination during startup.
  std::raise(SIGINT);
  if (!MediaPlayer_UpdateMovie() || !SDL_HasEvent(SDL_EVENT_QUIT)) {
    std::fprintf(stderr, "movie update did not return control for SDL quit\n");
    return 1;
  }
  MediaPlayer_StopMovie();
  MediaPlayer_Shutdown();
  SDL_Quit();
  std::puts("native_movie_smoke: PASS");
  return 0;
}
