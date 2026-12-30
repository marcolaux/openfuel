// Several switches measured in one drive (docs/CONSOLE_TESTING.md, "Several switches in one drive"). A line of a pose list
//
//     flip 90 carhaze 0 4 shadowmask 0 1 groundext+groundgloss 0 1 nothing 0 1
//
// sets the next combination every 90 pictures (at 30 a second) of the races that follow. The order is that of Walsh functions: over a period
// each switch has its second value half of the time, and any two of them are independent of each other. `flipphase 1` drives the
// opposite of phase 0 everywhere, so two drives give both values at each place. Free of console headers.
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace fuelgx
{
namespace flip
{
constexpr uint32_t kMost = 15u;

struct Switch
{
    char name[48]; // one name, or several joined by + that change together
    int value[2];
};
struct Plan
{
    uint32_t every = 0u; // pictures, 0: no plan
    uint32_t count = 0u;
    Switch switches[kMost] = {};
};

constexpr const char* kNothing = "nothing"; // changes nothing: what the report finds for it is the error of the method

// Only what is read anew for each picture; every name here was looked up in the code. landhide: 1 to 3 load the walls, 2 does not use them, 3 where the chip needs it.
// lakebed: with lakelid 1, or it does nothing. wallradius: with wallload at the smaller of the two values, or the smaller walls are not there.
inline const char* WhyNot(const char* name, int a, int b)
{
    static const char* const kFree[] = {"carhaze",   "skinblend", "regmask",   "shadowmask",  "casterorder",   "skysectors", "wallquick",
                                        "wallsize",  "wallrest",  "groundext", "groundgloss", "tileahead", "worldsearch", "drawmemo", "hudwrite",
                                        "fastmin", "partsave", "ringstep", "groundfind", "hglowdaybloom", "thinghide", "hglowleast", "hglowrows", "hillpieces", "lakebed",
                                         "wallradius", kNothing};
    if (a == b)
        return "both values are the same";
    if (strcmp(name, "landhide") == 0)
        return a >= 1 && a <= 3 && b >= 1 && b <= 3 ? nullptr : "read while a place loads: take the values 2 (loaded, not used) and 1";
    if (strcmp(name, "groundedges") == 0)
        return a >= 1 && a <= 2 && b >= 1 && b <= 2 ? nullptr : "read while tiles are made: take the values 2 (made, not drawn) and 1";
    for (const char* free : kFree)
        if (strcmp(name, free) == 0)
            return nullptr;
    return "not known to be read anew for each picture: measure it with a pair of runs";
}

// Calls `each(name)` for the parts of "a+b".
template <typename F>
inline void ForNames(const char* names, F each)
{
    char part[sizeof(Switch::name)];
    while (*names)
    {
        const size_t n = strcspn(names, "+");
        memcpy(part, names, n);
        part[n] = 0;
        each(static_cast<const char*>(part));
        names += n + (names[n] ? 1u : 0u);
    }
}

// "90 name a b name a b ...". False: nothing is set, and `why` says what is wrong.
inline bool Parse(const char* text, Plan* plan, char* why, size_t room)
{
    *plan = Plan();
    Plan p;
    int used = 0, every = 0;
    if (sscanf(text, "%d%n", &every, &used) != 1 || every < 20 || every > 10000)
    {
        snprintf(why, room, "the first number is the pictures between two changes, 20 or more");
        return false;
    }
    text += used;
    char name[sizeof(Switch::name)];
    while (sscanf(text, " %47s%n", name, &used) == 1)
    {
        text += used;
        int a = 0, b = 0;
        if (sscanf(text, " %d %d%n", &a, &b, &used) != 2)
        {
            snprintf(why, room, "%s: two values are missing", name);
            return false;
        }
        text += used;
        if (p.count == kMost)
        {
            snprintf(why, room, "more than %u switches", static_cast<unsigned>(kMost));
            return false;
        }
        bool ok = true;
        ForNames(name, [&](const char* one) {
            const char* reason = WhyNot(one, a, b);
            for (uint32_t i = 0u; i < p.count && !reason; ++i)
                ForNames(p.switches[i].name, [&](const char* other) { reason = strcmp(one, other) == 0 ? "named twice" : reason; });
            if (reason && ok)
                snprintf(why, room, "%s: %s", one, reason);
            ok = ok && !reason;
        });
        if (!ok)
            return false;
        Switch& s = p.switches[p.count++];
        strcpy(s.name, name);
        s.value[0] = a;
        s.value[1] = b;
    }
    if (p.count == 0u)
    {
        snprintf(why, room, "no switch is named");
        return false;
    }
    p.every = static_cast<uint32_t>(every);
    *plan = p;
    return true;
}

inline uint32_t Period(uint32_t count) // stretches until all combinations have been
{
    uint32_t n = 2u;
    while (n <= count)
        n *= 2u;
    return n;
}

// Bit i: switch i has its second value.
inline uint32_t Bits(uint32_t count, uint32_t stretch, uint32_t phase)
{
    uint32_t bits = 0u;
    for (uint32_t i = 0u; i < count; ++i)
    {
        uint32_t common = (stretch % Period(count)) & (i + 1u), odd = phase & 1u;
        for (; common; common &= common - 1u)
            odd ^= 1u;
        bits |= odd << i;
    }
    return bits;
}

// The name of the csv's column, which tells tools/flip_report.py the switches: "flip:carhaze=0/4;shadowmask=0/1".
inline void ColumnName(const Plan& plan, char* out, size_t room)
{
    size_t at = static_cast<size_t>(snprintf(out, room, "flip:"));
    for (uint32_t i = 0u; i < plan.count && at < room; ++i)
        at += static_cast<size_t>(snprintf(out + at, room - at, "%s%s=%d/%d", i ? ";" : "", plan.switches[i].name, plan.switches[i].value[0],
                                           plan.switches[i].value[1]));
}
} // namespace flip
} // namespace fuelgx
