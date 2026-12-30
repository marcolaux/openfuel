// Numbers of the renderer and the game that a measurement can change without a new build (docs/CONSOLE_TESTING.md,
// "Wave H4"). Without perf.cfg every Tunable keeps its standard value.
//
//     static tune::Tunable shadowReads("shadowreads", 9);   // at file or function scope, one per name
//     if (shadowReads.get() == 4) ...
//
// perf.cfg:      set shadowreads 4                          for the whole run
// pose list:     measure 20 all shadowreads=4 shadowreads=4,objview=500 shadows
//                one measured segment per word: a part to leave out, or values that hold for this segment only
//
// Header only and free of console headers, so code of the host tests can use it. Names: at most 23 characters.
#pragma once

#include <stdint.h>
#include <string.h>

#include <atomic>

namespace fuelgx
{
namespace tune
{

enum class Layer : uint8_t
{
    Preset = 0,
    Config = 1,
    Segment = 2,
};

constexpr int kQualityPerformance = 0; // Preset C++: 30 FPS target at native 960x544 (444/222 MHz)
constexpr int kQualityBalanced = 1;    // "Quality" in the menu: the Performance table plus extras, 20 FPS at least (docs/CONSOLE_TESTING.md)
constexpr int kQualityOriginal = 2;    // Retail look + always-on invisible CPU/GPU optimizations

class Tunable;

struct Override
{
    char name[24];
    int value;
    Layer layer;
};

// Room for the preset that runs, another one in a segment ("set quality=1,..."), perf.cfg and the line itself. With 128 the second
// preset filled the table, was applied in part and the rest of the line was refused.
constexpr uint32_t kMaxOverrides = 384u;

struct Registry
{
    Tunable* first = nullptr;
    Override overrides[kMaxOverrides] = {};
    uint32_t count = 0;
};
inline Registry& Reg()
{
    static Registry r;
    return r;
}

// Goes up whenever a value may have changed.
inline std::atomic<uint32_t>& Generation()
{
    static std::atomic<uint32_t> generation{0u};
    return generation;
}

class Tunable
{
public:
    Tunable(const char* tunableName, int standard) : name_(tunableName), standard_(standard), value_(standard)
    {
        Registry& r = Reg();
        next_ = r.first;
        r.first = this;
        Resolve();
    }
    Tunable(const Tunable&) = delete;
    Tunable& operator=(const Tunable&) = delete;

    int get() const { return value_; }
    int standard() const { return standard_; }
    const char* name() const { return name_; }
    Tunable* next() const { return next_; }

    void Resolve() // Segment > Config (perf.cfg) > Preset (ApplyQualityPreset) > standard
    {
        const Registry& r = Reg();
        int v = standard_;
        int bestLayer = -1;
        for (uint32_t i = 0; i < r.count; ++i)
        {
            const Override& o = r.overrides[i];
            if (strcmp(o.name, name_) != 0 || static_cast<int>(o.layer) < bestLayer)
                continue;
            v = o.value;
            bestLayer = static_cast<int>(o.layer);
        }
        value_ = v;
    }

private:
    const char* name_;
    int standard_;
    int value_;
    Tunable* next_ = nullptr;
};

inline void ResolveAll()
{
    for (Tunable* t = Reg().first; t; t = t->next())
        t->Resolve();
    ++Generation(); // last: a thread that sees it sees the new values too, and drops what it kept meanwhile
}

inline bool Known(const char* name)
{
    for (const Tunable* t = Reg().first; t; t = t->next())
        if (strcmp(t->name(), name) == 0)
            return true;
    return false;
}

inline bool HasOverride(const char* name, Layer layer)
{
    const Registry& r = Reg();
    for (uint32_t i = 0; i < r.count; ++i)
        if (r.overrides[i].layer == layer && strcmp(r.overrides[i].name, name) == 0)
            return true;
    return false;
}

inline void ClearLayer(Layer layer)
{
    Registry& r = Reg();
    uint32_t kept = 0;
    for (uint32_t i = 0; i < r.count; ++i)
        if (r.overrides[i].layer != layer)
            r.overrides[kept++] = r.overrides[i];
    r.count = kept;
}

inline bool SetRaw(const char* name, int value, Layer layer)
{
    Registry& r = Reg();
    if (!name || !*name || strlen(name) >= sizeof(Override::name))
        return false;
    uint32_t i = 0;
    while (i < r.count && (r.overrides[i].layer != layer || strcmp(r.overrides[i].name, name) != 0))
        ++i;
    if (i == kMaxOverrides)
        return false;
    if (i == r.count)
    {
        strcpy(r.overrides[i].name, name);
        r.overrides[i].layer = layer;
        ++r.count;
    }
    r.overrides[i].value = value;
    return true;
}

// Applies a verified PS Vita quality preset (0 = Performance, 1 = Quality, 2 = Original) at `layer`.
// Clears prior Preset-layer entries when applying to Layer::Preset so switching presets leaves no stale knobs.
inline void ApplyQualityPreset(int preset, Layer layer = Layer::Preset)
{
    if (preset < kQualityPerformance)
        preset = kQualityPerformance;
    else if (preset > kQualityOriginal)
        preset = kQualityOriginal;

    if (layer == Layer::Preset)
        ClearLayer(Layer::Preset);

    SetRaw("quality", preset, layer);

    struct KV { const char* name; int value; };
    if (preset == kQualityPerformance || preset == kQualityBalanced)
    {
        static const KV kPerf[] = {
            {"pace", 2},         {"spare", 8},        {"submitahead", 1},
            {"directbb", 1},     {"shadowreads", 1},  {"shadowslices", 1}, {"shadowplain", 1},  {"landnear", 1},
            {"shadowmask", 1}, // without it landnear makes the plants' worker go through every plant twice, and the game waits for it
            {"shadowevery", 4},  {"castermin", 400},  {"casterlod", 400}, {"casterlod0", 200},  {"shadowcull", 1},
            {"partshadow", 0},   {"blendshadow", 0},  {"lodscale", 50},    {"objlod", 0},     {"objauto", 1},     {"keeplook", 2200}, {"objview", 300},
            {"objminpx", 3},     {"objheavypx", 6},     {"vehminpx", 0},     {"riderlod", 0},     {"groundlod", 1},    {"groundsplit", 70}, {"ground1bump", 1},
            {"groundnobump", 60},{"grassreach", 50},  {"grassdense", 50},  {"vegreach", 30},    {"treereach", 100},    {"vegdense", 50},
            {"treecard", 30},    {"cubeevery", 0},    {"cubedetail", 100}, {"waterfar", 1},
            {"waterlod", 2},     {"mistoff", 1},      {"blendfar", 100},   {"partscale", 100},
            {"partdist", 200},   {"partquads", 6},    {"partarea", 90},   {"partview", 1},
            {"farview", 8000},   {"hazescale", 100},  {"bloom", 0},        {"radialblur", 0},
            {"expevery", 8},     {"fastshade", 63},   {"softshadow", 10},  {"softwide", 1},     {"softmarks", 4},     {"grasssoft", 0},
            {"shadowgrid", 42},  {"shadowrows", 512}, {"softview", 1},     {"shadowregion", 1},
            {"lakebed", 1},      {"lakelid", 1}, // the bed under opaque water; needs groundedges, and lakebed needs the lid
            {"lakefoam", 1}, // the foam at the shores of opaque water
            {"groundedges", 1}, {"hillpieces", 1}, // 3 costs the worker 1.5 ms and the chip gains nothing (console, CR20); never 3 without the edges
            {"groundfade", 30},  {"drywet", 20},      {"screendrops", 1},  {"hazereach", 3},
            {"headres", 2},      {"headrange", 130},    {"trackcheap", 1},
            {"menutint", 1},     {"mistfull", 1},     {"mistgain", 130},  {"casterholes", 45},
            {"farshade", 1},     {"carbias", 100},     {"sparks", 10},     {"dmgsmoke", 2},
            {"dmgarea", 240},   {"rainmist", 0}, {"winddust", 3}, {"carpatches", 60},
            {"landhide", 3},     {"wallquick", 1}, {"wallsize", 100}, {"wallrest", 1}, // ground behind the deck of CR20, where the chip needs it
            {"wallradius", 30}, // 8 (halls and containers of CR57 too): no gain of the chip, more waiting for the workers (console, CR20 and CR57)
            {"thinghide", 1}, // objects there: 1.0 +-0.7 ms of the chip in CR20 in Quality
            {"carcaster", 3},
            {"cutbig", 3}, // great draws in pieces, shadow and picture: not measured on the console yet
            {"coarseshadow", 20}, // this, landhide and cutbig: read while a place or vehicle loads: the same in Quality, so a jump may change the mode
            {"detailstep", 0},   {"headplants", 0},
            // The night shift of every pixel needs the finished world as a texture, at full size too (docs/LIGHTING.md).
            {"nightshift", 0},
            {"nightless", 100}, // what blending can do of it
            // Measured in races on the console, 2026-12-29 (docs/CONSOLE_TESTING.md, "Several switches in one drive"):
            {"regmask", 1},      {"carhaze", 4},      {"groundext", 1},
            {"skysectors", 1}, // 0.36 +-0.25 ms of the chip in CR20; nothing shown in Quality
            {"tileahead", 1}, // 1.2 to 1.8 ms less of the processor in CR57 and CR3
            {"drawmemo", 1}, // 2.6 ms less of the submit thread in CR57 in Quality
            {"worldsearch", 1}, // with drawmemo: CR57 in Quality from 92 to 98 % of the pictures on time
            {"hudwrite", 1}, // 0.6 to 0.9 ms of the game thread by its own numbers, not measured alone
            {"menublur", 1}, // no measurable time on the console, pause menu and results page
        };
        for (const KV& kv : kPerf)
            SetRaw(kv.name, kv.value, layer);
        if (layer == Layer::Preset) // not from the line of a list: gxm_autores.cpp, On()
            SetRaw("autores", 1, layer);
        // Quality starts from Performance; only what differs is listed here. It keeps pace 2: on the console no picture of
        // two whole races took longer than 50 ms, and 83 to 93 % came at 33.3 (pace 3 had some above 50). The rest is the
        // set "rich" of docs/CONSOLE_TESTING.md: all grass and trees, objects twice as far, the whole camp smoke, all mist.
        static const KV kQuality[] = {
            {"mistoff", 0},      {"headrange", 130},  {"shadowevery", 2},  {"objview", 600},    {"grassreach", 100},
            {"grassdense", 100}, {"vegdense", 100},   {"blendfar", 0},     {"partscale", 100},  {"partdist", 0},
            {"partquads", 0},    {"partarea", 0},     {"mistfull", 0},     {"mistgain", 0},
            {"sparks", 14},      {"dmgsmoke", 3},    {"dmgarea", 350},  {"rainmist", 2}, {"winddust", 2},
            {"carpatches", 120}, {"grasssoft", 1},   {"groundrock", 1},
            {"detailstep", 1},   {"headplants", 1},
            {"groundgloss", 1},  {"skysectors", 0},
        };
        if (preset == kQualityBalanced)
            for (const KV& kv : kQuality)
                SetRaw(kv.name, kv.value, layer);
        // The low-sun look (docs/LIGHTING.md, "Horizon glow"), over both presets; Original stays without.
        // This one constant switches it.
        constexpr bool kLowSunLook = true;
        static const KV kLook[] = {
            {"hglow", 120},        {"hglowhdr", 50},        {"hglowsun", 180},      {"hglowveilsize", 110},
            {"hglowveilflat", 30}, {"hglowveilmost", 60},   {"hglowveilground", 20}, {"hglowspillmost", 22},
            {"hglowday", 70},      {"hglowsky", 20},        {"hglownear", 30},      {"hglowevery", 3},      {"hglowthings", 60},
            {"hglowopen", 10},     {"hglowbloom", 45},    {"hglowauto", 1},      {"headdusk", 0},
            {"hglowdaybloom", 100}, {"hglowdaysky", 100}, {"hglowleast", 10}, {"hglowgreen", 90}, {"hglowdaymost", 15},
        };
        if (kLowSunLook)
        {
            for (const KV& kv : kLook)
                SetRaw(kv.name, kv.value, layer);
            if (preset == kQualityPerformance)
                SetRaw("partarea", 240, layer); // the smoke catches the light; Quality has no limit at all
        }
    }
    else if (layer == Layer::Segment)
    {
        // Segment-level Original override must explicitly shadow any underlying Preset-layer knobs.
        static const KV kOrig[] = {
            {"pace", 1},         {"spare", 0},        {"submitahead", 0},
            {"directbb", 0},     {"shadowreads", 9},  {"shadowslices", 4}, {"shadowplain", 0},  {"landnear", 3},
            {"shadowmask", 0},
            {"treereach", 0},    {"shadowevery", 1},  {"castermin", 100},  {"casterlod", 100},  {"shadowcull", 0},
            {"partshadow", 1},   {"blendshadow", 1},  {"lodscale", 100},   {"objlod", 0},     {"objauto", 0},     {"keeplook", 0},    {"objview", 1000}, {"objfar", 0},
            {"objminpx", 0},     {"objheavypx", 0},     {"vehminpx", 0},     {"riderlod", 0},     {"groundlod", 0},    {"groundsplit", 100}, {"ground1bump", 0},
            {"groundnobump", 0}, {"grassreach", 100}, {"vegreach", 100},   {"vegdense", 100},
            {"treecard", 140},   {"treedense", 0},  {"cubeevery", 1},    {"cubedetail", 100}, {"waterfar", 0},
            {"waterlod", 0},     {"mistoff", 0},      {"blendfar", 0},     {"partscale", 100},
            {"partdist", 0},     {"partquads", 0},    {"partarea", 0},    {"partview", 0},
            {"farview", 0},      {"hazescale", 100},  {"bloom", 2},        {"radialblur", 1},
            {"expevery", 8},     {"fastshade", 0},    {"softshadow", 0},   {"softwide", 0},     {"softmarks", 0},     {"grasssoft", 0},
            {"shadowgrid", 0},   {"shadowrows", 1024}, {"softview", 0},     {"shadowregion", 0},
            {"groundedges", 1}, {"hillpieces", 1},     {"lakebed", 0},      {"lakelid", 0},      {"lakefoam", 0},
            {"groundfade", 100}, {"drywet", 1},       {"screendrops", 0},  {"hazereach", 0},
            {"headres", 1},      {"headrange", 0},    {"trackcheap", 0},
            {"menutint", 0},     {"autores", 0},      {"mistfull", 0},     {"mistgain", 0},
            {"hglow", 0},        {"headdusk", 0},     {"hglowevery", 1},   {"casterholes", 0},
            {"farshade", 0},     {"carbias", 160},     {"sparks", 20},      {"dmgsmoke", 4},
            {"dmgarea", 0},     {"rainmist", 4}, {"winddust", 1}, {"carpatches", 200}, {"groundrock", 0},
            {"landhide", 0},     {"wallquick", 0},     {"wallsize", 0},      {"wallrest", 0},      {"wallradius", 30},      {"thinghide", 0},     {"skysectors", 0},
            {"cutbig", 0},         {"coarseshadow", 0},   {"carcaster", 0},    {"detailstep", 0},   {"headplants", 0},
            {"nightshift", 1},   {"nightless", 0},
            {"groundgloss", 0},  {"groundext", 0},    {"regmask", 0},      {"carhaze", 0},
            {"tileahead", 0},    {"drawmemo", 0},     {"worldsearch", 0},  {"hudwrite", 0},
            {"menublur", 0}, // it has the original's pass
        };
        for (const KV& kv : kOrig)
            SetRaw(kv.name, kv.value, layer);
    }
    ResolveAll();
}

// What the player sees, in races, free ride and camps alike: the choice GRAPHICS of the display page.
constexpr int PresetOfOption(bool performance) { return performance ? kQualityPerformance : kQualityBalanced; }

// Returns false when the name is too long or the table is full.
inline bool Set(const char* name, int value, bool segment)
{
    if (!name || !*name || strlen(name) >= sizeof(Override::name))
        return false;
    if (strcmp(name, "quality") == 0)
    {
        if (segment)
        {
            ApplyQualityPreset(value, Layer::Segment);
            return true;
        }
        ApplyQualityPreset(value, Layer::Preset);
        const bool ok = SetRaw(name, value < kQualityPerformance ? kQualityPerformance
                                   : value > kQualityOriginal    ? kQualityOriginal
                                                                 : value,
                               Layer::Config);
        ResolveAll();
        return ok;
    }
    if (!SetRaw(name, value, segment ? Layer::Segment : Layer::Config))
        return false;
    ResolveAll();
    return true;
}

// "name=value,name=value". Returns false at the first part that is not of this form; the ones before it hold.
inline bool SetSegment(const char* text)
{
    while (text && *text)
    {
        const char* eq = strchr(text, '=');
        char name[sizeof(Override::name)];
        if (!eq || eq == text || static_cast<size_t>(eq - text) >= sizeof(name))
            return false;
        memcpy(name, text, static_cast<size_t>(eq - text));
        name[eq - text] = 0;
        const char* p = eq + 1;
        const bool negative = *p == '-';
        p += negative ? 1 : 0;
        if (*p < '0' || *p > '9')
            return false;
        int value = 0;
        for (; *p >= '0' && *p <= '9'; ++p)
            value = value * 10 + (*p - '0');
        if ((*p != 0 && *p != ',') || !Set(name, negative ? -value : value, true))
            return false;
        text = *p == ',' ? p + 1 : p;
    }
    return true;
}

inline void ClearSegment()
{
    ClearLayer(Layer::Segment);
    ResolveAll();
}

} // namespace tune
} // namespace fuelgx
