#include "fuelgx/zone_notice.h"

#include <cctype>
#include <cstring>

namespace fuelgx {

int WorldRegionAt(const GenWorldInfo& gen, float x, float z)
{
    const size_t verts = gen.regionVertices.size();
    for (size_t r = 0u; r < gen.regions.size(); ++r)
    {
        // Even-odd rule: the edges are pairs of vertices, their order does not matter.
        bool inside = false;
        for (const uint32_t e : gen.regions[r].edges)
        {
            if (e >= gen.regionEdges.size())
                continue;
            const uint32_t ia = gen.regionEdges[e][0];
            const uint32_t ib = gen.regionEdges[e][1];
            if (ia >= verts || ib >= verts)
                continue;
            const Vec2f& a = gen.regionVertices[ia];
            const Vec2f& b = gen.regionVertices[ib];
            if ((a.y > z) != (b.y > z) && x < a.x + (b.x - a.x) * (z - a.y) / (b.y - a.y))
                inside = !inside;
        }
        if (inside)
            return static_cast<int>(r);
    }
    return -1;
}

int32_t WorldRegionHub(const GenWorldInfo& gen, int region, const CareerCatalog& career)
{
    if (region < 0 || static_cast<size_t>(region) >= gen.regions.size())
        return -1;
    // The name fills the first seven words of the region's header.
    char name[29] = {};
    memcpy(name, gen.regions[static_cast<size_t>(region)].header, sizeof(name) - 1u);
    for (size_t h = 0u; h < career.hubs.size(); ++h)
    {
        const std::string& hub = career.hubs[h].name;
        size_t i = 0u;
        while (i < hub.size() && name[i] != '\0' &&
               std::tolower(static_cast<unsigned char>(hub[i])) == std::tolower(static_cast<unsigned char>(name[i])))
            ++i;
        if (i == hub.size() && name[i] == '\0')
            return static_cast<int32_t>(h);
    }
    return -1;
}

uint32_t WorldRegionNameTt(const GenWorldInfo& gen, int region, const CareerCatalog& career)
{
    const int32_t hub = WorldRegionHub(gen, region, career);
    return hub < 0 ? kTextOutOfArea : career.hubs[static_cast<size_t>(hub)].uid;
}

uint32_t ZoneNoticeStatusTt(bool race, bool challenge, bool edited)
{
    if (!race)
        return kTextInFreeRide;
    if (edited)
        return kTextInEditedRace;
    return challenge ? kTextInChallenge : kTextInCareerRace;
}

float StepZoneNotice(ZoneNotice* notice, int region, bool raceCountdown, float nowSec, float* startSec)
{
    if (region != notice->region)
    {
        if (notice->region != -2) // the first one counts from the start of the event
            *startSec = nowSec;
        notice->region = region;
    }
    if (region < 0)
        *startSec = nowSec;
    if (raceCountdown)
    {
        *startSec = nowSec - 3.0f;
        return 0.0f;
    }
    return HudBannerAlpha(nowSec - *startSec);
}

} // namespace fuelgx
