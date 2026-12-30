#pragma once
// What is solid near the car has to be seen: a check that lists what is not (tunable `solidcheck`, docs/PROPS.md).
//
// While a picture is checked, the drawing code notes for each node why it was left out or that it was drawn. Afterwards the
// session goes through the solid things near the car and looks each of them up. Off, it costs a comparison per object.
#include <stdint.h>

#include <unordered_map>

#include "fuelgx/tunable.h"

namespace fuelgx
{
namespace solid_check
{

// 1: what is solid near the car is drawn in every quality, and a prop is solid only when it can be drawn; 0: as before
inline tune::Tunable g_solidSeen("solidseen", 1);
inline bool SolidSeen() { return g_solidSeen.get() > 0; }

enum class Fate : uint8_t
{
    NotListed, // no drawing code knows it
    Hidden,    // by the rules of the game, or moved away
    Faded,     // beyond its fade distance or the view distance
    Small,     // on the screen
    NotLoaded, // no part with its textures
    OutOfView,
    Thinned,   // a plant left out by vegdense
    Drawn,
};
constexpr uint32_t kFates = 8u;
inline const char* FateName(Fate fate)
{
    constexpr const char* kNames[kFates] = {"not listed", "hidden", "faded", "small", "not loaded", "out of view", "thinned", "drawn"};
    return kNames[static_cast<uint32_t>(fate) % kFates];
}

struct Notes;
inline Notes* g_notes = nullptr; // null unless this picture is checked

struct Notes
{
    ~Notes()
    {
        if (g_notes == this)
            g_notes = nullptr;
    }
    bool takesNodes = false; // only while the main view is queued
    std::unordered_map<uint32_t, Fate> nodes; // by the link of the node; game thread
    std::unordered_map<uint64_t, Fate> plants; // by PlantKey; the thread that prepares the plants
};

inline void Note(uint32_t node, Fate fate)
{
    if (!g_notes || !g_notes->takesNodes)
        return;
    Fate& kept = g_notes->nodes[node];
    if (fate > kept) // several parts: the best counts
        kept = fate;
}

inline uint64_t PlantKey(float x, float z, bool bush)
{
    const uint64_t ix = static_cast<uint32_t>(static_cast<int32_t>(x * 8.0f)), iz = static_cast<uint32_t>(static_cast<int32_t>(z * 8.0f));
    return (ix << 33) ^ (iz << 1) ^ (bush ? 1u : 0u);
}

inline void NotePlant(float x, float z, bool bush, Fate fate)
{
    if (!g_notes)
        return;
    Fate& kept = g_notes->plants[PlantKey(x, z, bush)];
    if (fate > kept)
        kept = fate;
}

} // namespace solid_check
} // namespace fuelgx
