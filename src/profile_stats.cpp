#include "fuelgx/profile_stats.h"

#include <cmath>
#include <cstring>
#include <initializer_list>

namespace fuelgx
{

namespace
{

void Add(uint32_t& whole, float& rest, float value)
{
    if (!(value > 0.0f) || !std::isfinite(value))
        return;
    rest += value;
    const float n = std::floor(rest);
    rest -= n;
    const uint32_t add = n < 4.0e9f ? static_cast<uint32_t>(n) : 0u;
    whole = add > UINT32_MAX - whole ? UINT32_MAX : whole + add;
}

void Put(uint8_t*& p, uint32_t v)
{
    for (int i = 0; i < 4; ++i)
        *p++ = static_cast<uint8_t>(v >> (8 * i));
}

uint32_t Take(const uint8_t*& p)
{
    uint32_t v = 0u;
    for (int i = 0; i < 4; ++i)
        v |= static_cast<uint32_t>(*p++) << (8 * i);
    return v;
}

} // namespace

void CountPlayedTime(ProfileStats& s, float seconds)
{
    Add(s.playedSeconds, s.restSeconds, seconds);
}

void CountDriving(ProfileStats& s, float meters, float speedMps, uint32_t vehicle, bool inRace, bool onRoad)
{
    if (inRace)
        Add(s.raceMeters, s.restRace, meters);
    else
        Add(s.freeRideMeters, s.restFree, meters);
    if (onRoad)
        Add(s.onRoadMeters, s.restOn, meters);
    else
        Add(s.offRoadMeters, s.restOff, meters);
    if (vehicle < kProfileVehicleSlots) // under a metre goes to the next vehicle after a change
        Add(s.vehicleMeters[vehicle], s.restVehicle, meters);
    if (std::isfinite(speedMps) && speedMps > s.peakSpeedMps)
        s.peakSpeedMps = speedMps;
}

void WriteProfileStats(const ProfileStats& s, uint8_t* out)
{
    uint32_t speed = 0u;
    std::memcpy(&speed, &s.peakSpeedMps, 4u);
    for (uint32_t v : {s.playedSeconds, s.freeRideMeters, s.raceMeters, s.onRoadMeters, s.offRoadMeters, speed, s.heliportUses})
        Put(out, v);
    for (uint32_t v : s.vehicleMeters)
        Put(out, v);
}

void ReadProfileStats(const uint8_t* in, ProfileStats* out)
{
    ProfileStats s;
    uint32_t speed = 0u;
    for (uint32_t* v : {&s.playedSeconds, &s.freeRideMeters, &s.raceMeters, &s.onRoadMeters, &s.offRoadMeters, &speed, &s.heliportUses})
        *v = Take(in);
    std::memcpy(&s.peakSpeedMps, &speed, 4u);
    if (!std::isfinite(s.peakSpeedMps) || s.peakSpeedMps < 0.0f)
        s.peakSpeedMps = 0.0f;
    for (uint32_t& v : s.vehicleMeters)
        v = Take(in);
    *out = s;
}

} // namespace fuelgx
