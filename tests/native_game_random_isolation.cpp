#include "common_misc.h"

#include <cmath>
#include <cstdlib>

extern "C" void fl_game_srand(unsigned int);
extern "C" int fl_game_rand();

int main()
{
    std::srand(23);
    const int host_first = std::rand();
    const int host_second = std::rand();
    std::srand(23);
    if (std::rand() != host_first)
        return 1;
    fl_game_srand(1);
    const Vector position = random_inside_box(1.f, 1.f, 1.f);
    if (std::fabs(position.x - 41.f / 32768.f) > 0.000001f ||
        std::fabs(position.y - 18467.f / 32768.f) > 0.000001f ||
        std::fabs(position.z - 6334.f / 32768.f) > 0.000001f)
        return 2;
    if (fl_game_rand() != 26500 || std::rand() != host_second)
        return 3;
    return 0;
}
