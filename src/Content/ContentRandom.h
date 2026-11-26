#pragma once

#include <cstdint>
#include <cstdlib>

// Content's formulas consume draws in [0, 32767]. Keep one draw from the
// shared host CRT stream so existing srand calls still control replay.
inline int ContentRand15()
{
    constexpr std::uint64_t Range = 32768;
    constexpr std::uint64_t HostRange = std::uint64_t{RAND_MAX} + 1;
    return static_cast<int>(static_cast<std::uint64_t>(std::rand()) *
                            Range / HostRange);
}
