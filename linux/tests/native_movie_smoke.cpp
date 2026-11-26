#include <SDL3/SDL.h>

#include <chrono>
#include <cstdio>
#include <string_view>

extern "C" void MediaPlayer_Startup();
extern "C" long MediaPlayer_PlayMovie(void*, bool, const char*);
extern "C" bool MediaPlayer_UpdateMovie();
extern "C" void MediaPlayer_StopMovie();
extern "C" void MediaPlayer_Shutdown();

int main(int argc, char** argv) {
  const bool fullscreen = argc == 3 && std::string_view(argv[2]) == "--fullscreen";
  if (argc != 2 && !fullscreen) {
    std::fprintf(stderr, "usage: native_movie_smoke <movie> [--fullscreen]\n");
    return 2;
  }
  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) {
    std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
    return 1;
  }
  SDL_Window* parent = SDL_CreateWindow("movie smoke", 320, 240, 0);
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
  if (MediaPlayer_PlayMovie(parent, fullscreen, argv[1]) < 0) return 1;
  SDL_Window* movie = nullptr;
  int count = 0;
  SDL_Window** windows = SDL_GetWindows(&count);
  for (int i = 0; i < count; ++i) {
    if (windows[i] != parent) movie = windows[i];
  }
  SDL_free(windows);
  SDL_Renderer* renderer = movie ? SDL_GetRenderer(movie) : nullptr;
  if (!renderer || (SDL_GetWindowFlags(movie) & SDL_WINDOW_HIDDEN) ||
      std::string_view(SDL_GetRendererName(renderer)) != "software") {
    std::fprintf(stderr, "movie window is not presenting with SDL software rendering\n");
    return 1;
  }

  bool saw_picture = false;
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
  while (MediaPlayer_UpdateMovie()) {
    if (!saw_picture) {
      int width = 0;
      int height = 0;
      SDL_GetCurrentRenderOutputSize(renderer, &width, &height);
      const SDL_Rect sample{width / 2 - 50, height / 2 - 50, 100, 100};
      SDL_Surface* frame = SDL_RenderReadPixels(renderer, &sample);
      if (frame) {
        for (int y = 0; y < frame->h && !saw_picture; ++y) {
          for (int x = 0; x < frame->w && !saw_picture; ++x) {
            Uint8 r, g, b;
            saw_picture = SDL_ReadSurfacePixel(frame, x, y, &r, &g, &b, nullptr) &&
                          (r > 24 || g > 24 || b > 24);
          }
        }
        SDL_DestroySurface(frame);
      }
    }
    if (std::chrono::steady_clock::now() >= deadline) {
      std::fprintf(stderr, "movie playback timeout\n");
      return 1;
    }
  }
  if (!saw_picture) {
    std::fprintf(stderr, "no visible video pixels in movie renderer\n");
    return 1;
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
