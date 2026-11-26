#include <cstdint>

namespace {
thread_local std::uint32_t state = 1;
}

extern "C" int fl_game_rand()
{
    state = state * 214013u + 2531011u;
    return static_cast<int>((state >> 16) & 0x7fffu);
}

extern "C" void fl_game_srand(unsigned int seed)
{
    state = seed;
}

extern "C" int __wrap_rand() { return fl_game_rand(); }
extern "C" void __wrap_srand(unsigned int seed) { fl_game_srand(seed); }
