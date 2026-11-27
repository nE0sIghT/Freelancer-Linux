// Freelancer Decomp: a reimplementation of the Freelancer (2003) game client and engine,
// faithful to the behaviour of the original game.

#pragma once

#include <cstdint>

// The five 32-bit output fields written by IRenderPipeline::GetDisplayModeEnum.
struct FPipelineDisplayMode
{
    std::uint32_t Index;
    std::int32_t Width;
    std::int32_t Height;
    std::int32_t RefreshRate;
    std::uint32_t Format;
};

static_assert(sizeof(FPipelineDisplayMode) == 20);
