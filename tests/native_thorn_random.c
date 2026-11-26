#include "lua.h"
#include "lualib.h"
#include <math.h>

extern int fl_game_rand(void);
extern void fl_game_srand(unsigned int);

int main(void)
{
    char seed[] = "randomseed(1)";
    char sample[] = "sample = random()";
    char name[] = "sample";
    lua_open();
    lua_mathlibopen();
    fl_game_srand(23);
    if (lua_dostring(seed) != 0 || fl_game_rand() != 41)
        return 1;
    if (lua_dostring(sample) != 0 ||
        fabs(lua_getnumber(lua_getglobal(name)) - 18467.0 / 32767.0) > 0.000001)
        return 2;
    if (fl_game_rand() != 6334)
        return 3;
    lua_close();
    return 0;
}
