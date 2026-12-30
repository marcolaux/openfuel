#pragma once

#include <cstdint>

namespace fuelgx
{

// A fault that comes back every picture is written down the 1st, 2nd, 4th, 8th ... time: each line costs time on the card.
constexpr bool LogThis(uint32_t times) { return times != 0u && (times & (times - 1u)) == 0u; }

} // namespace fuelgx
