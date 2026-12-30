#pragma once
// Which of the placed world objects a view has to look at (tunable `worldsearch`). A few numbers per object lie side by side in a
// table, so that the many that are out of view or faded out are passed over without loading the object itself into the cache.
//
// The choice is never too small: it uses the rules of world_lod.h with a margin, and the draw loops apply the exact rules to what
// is left. So the picture does not depend on it. Portable, header only (tests/world_search_test.cpp).
#include <math.h>
#include <stddef.h>
#include <stdint.h>

#include <vector>

#include "fuelgx/tunable.h"
#include "fuelgx/world_lod.h"

namespace fuelgx
{

// 0: every object is looked at. 1: only those chosen here. 2: every one, with a line "FAIL worldsearch" for one that is drawn and was not
// chosen. 3: as 2 with too few chosen, so that it must complain.
inline tune::Tunable g_worldSearch("worldsearch", 0);

constexpr float kSearchMargin = 0.05f; // metres: more than two ways of rounding the same formula differ by

// By the sphere: the objects of an archive, whose parts are known.
struct SearchSphere
{
    Vec3f center;
    float radius;
    uint32_t node; // link, for what was moved
};

// By the distance at which it has faded out: the nodes of the map and the placed objects, whose radius is known only when loaded.
struct SearchPoint
{
    Vec3f pivot;
    float endSquared; // SetSearchEnds
    float fadeStart;  // metres at fadeScale 1
    float cut;       // metres
    uint32_t node;
    bool solid;
};

inline float SearchMargin(int mode, float tooFew) { return mode == 3 ? tooFew : kSearchMargin; }

constexpr float kNeverFades = 1.0e9f;

inline SearchPoint MakeSearchPoint(const Vec3f& pivot, float fadeDistance, const DpcDrawRange& range, float nodeScale, bool solid,
                                   uint32_t node)
{
    return {pivot, 0.0f, fadeDistance != 0.0f ? fadeDistance * kLodUnitMeters * nodeScale : kNeverFades,
            range.farCut != 0.0f ? range.farCut * kFarCutUnitMeters : kNeverFades, node, solid};
}

// `filter` as MovedObjects::filter, null: nothing was moved. What may have been moved is always looked at.
inline bool SearchMayBeMoved(const uint32_t* filter, uint32_t node)
{
    return filter && (filter[(node >> 5) & 15u] >> (node & 31u) & 1u) != 0u;
}

struct SearchLeftOut
{
    uint32_t small = 0u, outOfView = 0u, faded = 0u;
};

// The places in `all` of those to look at, in their order. `margin` below 0: too few, to try the check.
inline void SearchSpheres(const std::vector<SearchSphere>& all, const WorldCullView& view, const uint32_t* filter, float margin,
                          std::vector<uint32_t>* out, SearchLeftOut* left)
{
    out->resize(all.size());
    uint32_t* next = out->data();
    for (size_t i = 0u; i < all.size(); ++i)
    {
        const SearchSphere& s = all[i];
        if (!SearchMayBeMoved(filter, s.node))
        {
            if (view.minRadius > 0.0f && s.radius < view.minRadius)
            {
                ++left->small;
                continue;
            }
            if (!SphereInView(view, s.center, s.radius + margin))
            {
                ++left->outOfView;
                continue;
            }
        }
        *next++ = static_cast<uint32_t>(i);
    }
    out->resize(static_cast<size_t>(next - out->data()));
}

// From `end` metres on ObjectFade is 0, SolidFadeScale included. To be done again when one of the three changes.
inline void SetSearchEnds(std::vector<SearchPoint>* all, float fadeScale, bool solidSeen, float margin)
{
    for (SearchPoint& p : *all)
    {
        float start = p.fadeStart * fadeScale;
        if (p.solid && solidSeen && fadeScale < 1.0f)
            start = fmaxf(start, fminf(p.fadeStart, kSolidSeenMeters));
        const float end = fmaxf(0.0f, fminf(start + kFadeBandMeters, p.cut) * 1.0001f + margin);
        p.endSquared = end * end;
    }
}

inline void SearchPoints(const std::vector<SearchPoint>& all, const Vec3f& eye, const uint32_t* filter, std::vector<uint32_t>* out,
                         SearchLeftOut* left)
{
    out->resize(all.size());
    uint32_t* next = out->data();
    for (size_t i = 0u; i < all.size(); ++i)
    {
        const SearchPoint& p = all[i];
        const float dx = p.pivot.x - eye.x, dy = p.pivot.y - eye.y, dz = p.pivot.z - eye.z;
        if (dx * dx + dy * dy + dz * dz > p.endSquared && !SearchMayBeMoved(filter, p.node))
            continue;
        *next++ = static_cast<uint32_t>(i);
    }
    out->resize(static_cast<size_t>(next - out->data()));
    left->faded += static_cast<uint32_t>(all.size() - out->size());
}

// Goes with the full loop when `worldsearch` checks: was this one chosen?
class SearchCheck
{
public:
    explicit SearchCheck(const std::vector<uint32_t>& chosen) : chosen_(chosen) {}
    bool Chosen(size_t index) // in rising order
    {
        while (at_ < chosen_.size() && chosen_[at_] < index)
            ++at_;
        return at_ < chosen_.size() && chosen_[at_] == index;
    }

private:
    const std::vector<uint32_t>& chosen_;
    size_t at_ = 0u;
};

} // namespace fuelgx
