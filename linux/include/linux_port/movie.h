#pragma once

#include <cstdint>

struct IRenderPipeline;

using MovieFrameSink = bool (*)(void* context, const std::uint8_t* bgra,
                                int width, int height);

extern "C" long MediaPlayer_PlayMovieInGame(const char* path, MovieFrameSink sink, void* context);
extern "C" bool FlRp8BlitMovieFrame(IRenderPipeline* pipeline, const std::uint8_t* bgra,
                                    int width, int height);
using MovieFrameBlit = decltype(&FlRp8BlitMovieFrame);
