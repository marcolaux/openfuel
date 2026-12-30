#pragma once
// fminf and fmaxf of the console's C library, twice: LibraryMin and LibraryMax step by step as the library has them (newlib,
// s_fmin.c: every call asks __fpclassifyf about both numbers, about 45 instructions), LesserOf and GreaterOf with the same results in
// one comparison. src/fast_minmax.cpp puts the second pair in the place of the library's functions for the whole program.

#include <stdint.h>
#include <string.h>

namespace fuelgx
{

inline bool SameBits(float a, float b)
{
    uint32_t x, y;
    memcpy(&x, &a, sizeof(x));
    memcpy(&y, &b, sizeof(y));
    return x == y;
}

inline float LibraryMin(float x, float y)
{
    if (__builtin_isnan(x))
        return y;
    if (__builtin_isnan(y))
        return x;
    return x < y ? x : y;
}
inline float LibraryMax(float x, float y)
{
    if (__builtin_isnan(x))
        return y;
    if (__builtin_isnan(y))
        return x;
    return x > y ? x : y;
}

// One comparison sets the flags for both lines; past them one of the two is not a number.
inline float LesserOf(float x, float y)
{
    if (x >= y)
        return y;
    if (x < y)
        return x;
    return x != x ? y : x;
}
inline float GreaterOf(float x, float y)
{
    if (x <= y)
        return y;
    if (x > y)
        return x;
    return x != x ? y : x;
}

} // namespace fuelgx
