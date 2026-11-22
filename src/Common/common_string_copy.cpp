// Freelancer Decomp: a reimplementation of the Freelancer (2003) game client and engine,
// faithful to the behaviour of the original game.
// This file was reconstructed by reverse engineering the binaries of Freelancer 1.1,
// developed by Digital Anvil.
// Author: Giperion.

#include "common_misc.h"
#include <cstring>

char* __cdecl safe_strcpy(char* Dest, int Size, char const* Src)
{
    // Common.dll.txt 063047d0-063047f1: strncpy with the full Size (zero padding included),
    // then the last byte forced to NUL. No argument checks; the result is strncpy's (Dest).
    char* const Result = strncpy(Dest, Src, (size_t)Size);
    Dest[Size - 1] = '\0';
    return Result;
}

