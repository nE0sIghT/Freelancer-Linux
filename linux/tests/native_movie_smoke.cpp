#include <SDL3/SDL.h>

#include <chrono>
#include <cstdio>

extern "C" void MediaPlayer_Startup();
extern "C" long MediaPlayer_PlayMovie(void*, bool, const char*);
extern "C" bool MediaPlayer_UpdateMovie();
extern "C" void MediaPlayer_StopMovie();
extern "C" void MediaPlayer_Shutdown();

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: native_movie_smoke <movie>\n");
    return 2;
  }
  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) {
    std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
    return 1;
  }
  SDL_Window* parent = SDL_CreateWindow("movie smoke", 320, 240, SDL_WINDOW_HIDDEN);
  if (!parent) {
    std::fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
    SDL_Quit();
    return 1;
  }

  MediaPlayer_Startup();
  if (MediaPlayer_PlayMovie(parent, false, "/definitely/missing/movie.wmv") >= 0 ||
      MediaPlayer_UpdateMovie()) {
    std::fprintf(stderr, "missing movie contract failed\n");
    return 1;
  }
  if (MediaPlayer_PlayMovie(parent, false, argv[1]) < 0) return 1;
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
  while (MediaPlayer_UpdateMovie()) {
    if (std::chrono::steady_clock::now() >= deadline) {
      std::fprintf(stderr, "movie playback timeout\n");
      return 1;
    }
  }
  MediaPlayer_StopMovie();
  if (MediaPlayer_PlayMovie(parent, false, argv[1]) < 0) return 1;
  MediaPlayer_StopMovie();
  MediaPlayer_Shutdown();
  SDL_DestroyWindow(parent);
  SDL_Quit();
  std::puts("native_movie_smoke: PASS");
  return 0;
}
