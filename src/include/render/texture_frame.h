#pragma once

#include <cstddef>
#include <cstdint>

// The texture library supplies a native GPU handle followed by the UV rectangle.
struct FTextureFrameResult
{
    std::uintptr_t Handle;
    float Uv[4]; // U0, V0, U1, V1
};

static_assert(offsetof(FTextureFrameResult, Uv) == sizeof(std::uintptr_t));
static_assert(sizeof(FTextureFrameResult) == sizeof(std::uintptr_t) + 4 * sizeof(float));
