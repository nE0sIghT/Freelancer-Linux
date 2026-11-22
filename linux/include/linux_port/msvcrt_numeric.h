#pragma once
#include <errno.h>
#include <stddef.h>
#include <stdlib.h>

// C-compatible secure conversion used by both embedded Lua 3.2 runtimes.
// glibc's reentrant decimal converter supplies digits, decimal position and sign.
static inline int _ecvt_s(char* buffer, size_t capacity, double value,
                         int digits, int* point, int* sign)
{
    if (!buffer || !capacity || !point || !sign || digits < 0) {
        if (buffer && capacity) buffer[0] = 0;
        return EINVAL;
    }
    if (ecvt_r(value,digits,point,sign,buffer,capacity) != 0) {
        buffer[0] = 0;
        return ERANGE;
    }
    return 0;
}
