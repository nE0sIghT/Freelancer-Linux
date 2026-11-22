#include "portable_comparison_c.h"
#include "portable_lua_number.h"
#include <math.h>
#include <stdio.h>

int main(void)
{
    unsigned converted = 0;
    int negative = 0;
    const double integer = -255.0, fractional = 2.5, zero = -0.0;
    const double nan = NAN;
    if (!PortableLuaClassifyNumber(&integer, 255, &converted, &negative) ||
        converted != 255 || negative != 1) return 1;
    if (PortableLuaClassifyNumber(&integer, 254, &converted, &negative)) return 2;
    if (PortableLuaClassifyNumber(&fractional, 255, &converted, &negative)) return 3;
    if (!PortableLuaClassifyNumber(&zero, 255, &converted, &negative) || negative) return 4;
    feclearexcept(FE_ALL_EXCEPT);
    if (!PortableDoubleEqualOrUnordered(&nan, &zero) || !fetestexcept(FE_INVALID)) return 5;
    if (PortableDoubleEqualOrUnordered(&integer, &zero)) return 6;
    puts("Lua number boundary fixtures passed");
    return 0;
}
