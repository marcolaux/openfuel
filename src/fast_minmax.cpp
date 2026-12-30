// fminf and fmaxf for the whole program, in place of those of the C library (fast_minmax.h). The linker takes the library's only for a
// name nobody has defined.
#include "fuelgx/fast_minmax.h"

#ifdef __vita__

#include <math.h>

#include "fuelgx/tunable.h"
#include "gxm_internal.h"

namespace fuelgx
{
namespace
{

// 1: in one comparison, 0: as the C library, 2: both and compared, a difference is a line "FAIL fastmin", 3: as 2 but one of them is
// wrong, that has to complain
tune::Tunable gFastMin("fastmin", 1);

// Its own function, so that 0 costs what the library's call of __fpclassifyf did.
__attribute__((noinline)) bool NotANumber(float x)
{
    uint32_t bits;
    memcpy(&bits, &x, sizeof(bits));
    bits &= 0x7FFFFFFFu;
    if (bits == 0u || bits - 0x00800000u < 0x7F000000u || bits - 1u <= 0x007FFFFEu)
        return false;
    return bits != 0x7F800000u;
}

float Checked(const char* name, float x, float y, float library, float fast)
{
    static uint32_t said = 0u;
    if (gFastMin.get() == 3 && x == 1.0f)
        fast = 2.0f;
    if (!SameBits(library, fast) && said < 5u)
    {
        ++said;
        FUELGX_LOG("FAIL fastmin: %s(%g, %g) is %g, not %g\n", name, static_cast<double>(x), static_cast<double>(y),
                   static_cast<double>(library), static_cast<double>(fast));
    }
    return library;
}

__attribute__((noinline)) float OtherMin(float x, float y)
{
    const float library = NotANumber(x) ? y : NotANumber(y) ? x : x < y ? x : y;
    return gFastMin.get() < 2 ? library : Checked("fminf", x, y, library, LesserOf(x, y));
}
__attribute__((noinline)) float OtherMax(float x, float y)
{
    const float library = NotANumber(x) ? y : NotANumber(y) ? x : x > y ? x : y;
    return gFastMin.get() < 2 ? library : Checked("fmaxf", x, y, library, GreaterOf(x, y));
}

} // namespace
} // namespace fuelgx

extern "C" float fminf(float x, float y)
{
    return __builtin_expect(fuelgx::gFastMin.get() == 1, 1) ? fuelgx::LesserOf(x, y) : fuelgx::OtherMin(x, y);
}
extern "C" float fmaxf(float x, float y)
{
    return __builtin_expect(fuelgx::gFastMin.get() == 1, 1) ? fuelgx::GreaterOf(x, y) : fuelgx::OtherMax(x, y);
}

#endif // __vita__
