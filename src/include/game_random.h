#pragma once

#include <cstdint>
#include <cstdlib>

#if defined(__linux__)
extern "C" int fl_game_rand();
#endif

// Game formulas consume draws in [0, 32767]. Native Linux game modules
// share the compatibility generator with their wrapped rand/srand calls.
inline int GameRand15()
{
#if defined(__linux__)
    return fl_game_rand();
#else
    constexpr std::uint64_t Range = 32768;
    constexpr std::uint64_t HostRange = std::uint64_t{RAND_MAX} + 1;
    return static_cast<int>(static_cast<std::uint64_t>(std::rand()) *
                            Range / HostRange);
#endif
}
