#include "fuelgx/compass_marks.h"
#include "fuelgx/world_terrain.h"

#include <algorithm>
#include <cmath>

namespace fuelgx
{

namespace
{

constexpr float kMargin = 100.0f; // the list of near places is a few pictures old

float DistanceSq(const Vec3f& a, const Vec3f& b) // on the map
{
    const float dx = a.x - b.x, dz = a.z - b.z;
    return dx * dx + dz * dz;
}

const CourseRecordSave* RecordOf(const PlayerProfileSave& p, uint32_t crc)
{
    for (const CourseRecordSave& r : p.records)
        if (r.courseCrc == crc)
            return &r;
    return nullptr;
}

const RaceCourse* CourseOf(const std::vector<RaceCourse>* list, uint32_t crc)
{
    if (list)
        for (const RaceCourse& c : *list)
            if (c.nameCrc == crc)
                return &c;
    return nullptr;
}

int8_t HubOf(const CareerCatalog& career, uint32_t crc)
{
    for (size_t i = 0u; i < career.hubs.size() && i < 32u; ++i)
        if (career.hubs[i].nameCrc == crc)
            return static_cast<int8_t>(i);
    return -1;
}

} // namespace

HudMark CareerMark(const CourseRecordSave* r)
{
    switch (r ? r->careerStarsEarned : 0u)
    {
    case 0u: return HudMark::Career;
    case 1u: return HudMark::CareerBronze;
    case 2u: return HudMark::CareerSilver;
    default: return HudMark::CareerGold;
    }
}

HudMark ChallengeMark(const CourseRecordSave* r)
{
    return r && r->completions > 0u ? HudMark::ChallengeWon : HudMark::Challenge;
}

HudMark TruckMark(HubSpecialVehicleKind kind)
{
    switch (kind)
    {
    case HubSpecialVehicleKind::DopplerVista: return HudMark::TruckVista;
    case HubSpecialVehicleKind::DopplerLivery: return HudMark::TruckLivery;
    case HubSpecialVehicleKind::DopplerChallenge: return HudMark::TruckChallenge;
    default: return HudMark::Maverick;
    }
}

void CompassMarks::Build(const CareerCatalog& career, const std::vector<RaceCourse>* careerCourses,
                         const std::vector<RaceCourse>* worldCourses, const std::vector<RaceCourse>* challengeCourses)
{
    places_.clear();
    const auto add = [&](CompassPlace::Kind kind, size_t index, uint32_t hubCrc, const Vec3f& pos, uint32_t race) {
        CompassPlace p;
        p.kind = kind;
        p.index = static_cast<uint16_t>(index);
        p.hub = HubOf(career, hubCrc);
        p.pos = pos;
        p.raceCrc = race;
        if (p.hub >= 0 || (kind != CompassPlace::Kind::Career && kind != CompassPlace::Kind::Challenge))
            places_.push_back(p);
    };
    for (size_t i = 0u; i < career.careerRaces.size(); ++i)
    {
        const CareerRaceInfo& r = career.careerRaces[i];
        const RaceCourse* c = CourseOf(careerCourses, r.raceNameCrc);
        if (!c)
            c = CourseOf(worldCourses, r.raceNameCrc);
        if (c)
            add(CompassPlace::Kind::Career, i, r.hubNameCrc, c->startPos, r.raceNameCrc);
    }
    for (size_t i = 0u; i < career.challengeRaces.size(); ++i)
    {
        const CareerRaceInfo& r = career.challengeRaces[i];
        const RaceCourse* c = CourseOf(challengeCourses, r.raceNameCrc);
        if (!c)
            c = CourseOf(worldCourses, r.raceNameCrc);
        if (c)
            add(CompassPlace::Kind::Challenge, i, r.hubNameCrc, c->startPos, r.raceNameCrc);
    }
    for (size_t i = 0u; i < career.vehicleLiveries.size(); ++i)
        if (career.vehicleLiveries[i].isPoi)
            add(CompassPlace::Kind::Livery, i, career.vehicleLiveries[i].hubNameCrc, career.vehicleLiveries[i].worldPos, 0u);
    size_t vista = 0u, heliport = 0u; // the profile counts the lines of each type in file order
    for (const PoiInfo& poi : career.pois)
    {
        const uint32_t type = ConstZounaNameId(poi.type.c_str()); // does not tell upper from lower case
        if (type == ConstZounaNameId("VP"))
            add(CompassPlace::Kind::Vista, vista++, poi.hubNameCrc, poi.pos, 0u);
        else if (type == ConstZounaNameId("TELEPORT"))
            add(CompassPlace::Kind::Heliport, heliport++, poi.hubNameCrc, poi.pos, 0u);
    }

    truckRace_.clear();
    for (const HubTrafficVehicleInfo& t : career.hubTrafficVehicles)
        truckRace_.push_back(ConstZounaNameId(t.triggerRaceName.c_str()));

    near_.clear();
    next_.clear();
    near_.reserve(places_.size());
    next_.reserve(places_.size());
    marks_.clear();
    marks_.reserve(places_.size() + kMaxHubTrafficVehicles);
    at_ = 0u;
    fresh_ = true;
}

void CompassMarks::Look(const Vec3f& player, uint32_t count)
{
    constexpr float kReachSq = (kCompassReach + kMargin) * (kCompassReach + kMargin);
    const uint32_t total = places();
    for (uint32_t i = 0u; i < count && at_ < total; ++i, ++at_)
        if (places_[at_].kind != CompassPlace::Kind::Heliport && DistanceSq(places_[at_].pos, player) < kReachSq)
            next_.push_back(static_cast<uint16_t>(at_));
    if (at_ < total)
        return;
    near_.swap(next_);
    next_.clear();
    at_ = 0u;
}

CompassSeen CompassMarks::Step(const CompassInput& in, const CareerCatalog& career, PlayerProfileSave* profile)
{
    CompassSeen seen;
    marks_.clear();
    if (fresh_ || DistanceSq(last_, in.player) > kMargin * kMargin * 0.25f) // the first time, and after a jump
    {
        next_.clear();
        at_ = 0u;
        Look(in.player, places());
        fresh_ = false;
    }
    else
        Look(in.player, kPerStep);
    last_ = in.player;
    if (in.zone < 0 || static_cast<size_t>(in.zone) >= career.hubs.size())
        return seen; // 0x004C0260 shows nothing outside the zones

    // The camp of the zone the player is in opens everything around, also what lies over its border (+0x248).
    const bool visited = profile->IsHubVisited(static_cast<uint32_t>(in.zone));
    const auto inStrip = [&in](const Vec3f& p) { // 0x004C10C0
        const float dx = p.x - in.player.x, dz = p.z - in.player.z;
        const float ahead = dx * in.forward.x + dz * in.forward.z;
        const float aside = dx * in.forward.z - dz * in.forward.x;
        return ahead > 0.0f && std::fabs(aside) <= in.halfWidth * ahead;
    };

    for (const uint16_t n : near_)
    {
        const CompassPlace& p = places_[n];
        if (DistanceSq(p.pos, in.player) >= kCompassReach * kCompassReach)
            continue;
        switch (p.kind)
        {
        case CompassPlace::Kind::Career:
            if (p.hub == in.zone && visited) // known with the first visit (0x0057A100)
                marks_.push_back({p.pos, CareerMark(RecordOf(*profile, p.raceCrc))});
            break;
        case CompassPlace::Kind::Challenge:
            if (p.hub != in.zone)
                break;
            if (!profile->IsChallengeKnown(p.index)) // 0x004C0150: near is enough, it need not be in front
            {
                if (!visited || in.halfWidth <= 0.0f)
                    break;
                profile->MarkChallengeKnown(p.index);
                ++seen.challenges;
            }
            marks_.push_back({p.pos, ChallengeMark(RecordOf(*profile, p.raceCrc))});
            break;
        case CompassPlace::Kind::Livery:
            if (!visited || profile->IsLiveryDiscovered(p.index))
                break;
            if (!profile->IsLiverySpotted(p.index)) // 0x004C00C0
            {
                if (!inStrip(p.pos))
                    break;
                profile->MarkLiverySpotted(p.index);
                ++seen.liveries;
            }
            marks_.push_back({p.pos, HudMark::Livery});
            break;
        case CompassPlace::Kind::Vista:
            if (!visited || profile->IsVistaDiscovered(p.index))
                break;
            if (!profile->IsVistaSpotted(p.index)) // 0x004C01D0
            {
                if (!inStrip(p.pos))
                    break;
                profile->MarkVistaSpotted(p.index);
                ++seen.vistas;
            }
            marks_.push_back({p.pos, HudMark::Vista});
            break;
        case CompassPlace::Kind::Heliport: break; // on the map only
        }
    }

    // The original looks the truck up in the table of the zone the player is in, by its number in its own zone; near a
    // border that is another truck. Here it is always the truck itself.
    if (in.traffic && in.traffic->initialized)
        for (const HubTrafficVehicle& v : in.traffic->vehicles)
        {
            if (!v.active || v.captured || v.sourceZoneIndex < 0 || static_cast<size_t>(v.sourceZoneIndex) >= truckRace_.size())
                continue;
            const CourseRecordSave* won = RecordOf(*profile, truckRace_[static_cast<size_t>(v.sourceZoneIndex)]);
            if (!won || won->careerStarsEarned == 0u) // the race that tells where it drives, as on the map
                continue;
            marks_.push_back({v.vehState.position, TruckMark(v.specialKind)});
            if (inStrip(v.vehState.position))
                (v.specialKind == HubSpecialVehicleKind::Maverick ? seen.maverick : seen.truck) = true;
        }
    return seen;
}

const CompassPlace* CompassMarks::AtPlace(const Vec3f& player, const PlayerProfileSave& profile) const
{
    for (const CompassPlace& p : places_)
        if ((p.kind == CompassPlace::Kind::Vista || p.kind == CompassPlace::Kind::Heliport) &&
            DistanceSq(p.pos, player) < kFindReach * kFindReach &&
            !(p.kind == CompassPlace::Kind::Vista ? profile.IsVistaDiscovered(p.index) : profile.IsHeliportDiscovered(p.index)))
            return &p;
    return nullptr;
}

const CompassPlace* CompassMarks::NearWreck(const Vec3f& player, const PlayerProfileSave& profile) const
{
    const CompassPlace* best = nullptr;
    float bestSq = kWreckReach * kWreckReach;
    for (const CompassPlace& p : places_)
    {
        if (p.kind != CompassPlace::Kind::Livery)
            continue;
        const float d = DistanceSq(p.pos, player);
        if (d < bestSq && !profile.IsLiveryDiscovered(p.index))
            bestSq = d, best = &p;
    }
    return best;
}

void MarkFound(const CompassPlace& place, PlayerProfileSave* profile)
{
    switch (place.kind)
    {
    case CompassPlace::Kind::Vista:
        profile->MarkVistaDiscovered(place.index);
        profile->MarkVistaSpotted(place.index);
        break;
    case CompassPlace::Kind::Livery:
        profile->MarkLiveryDiscovered(place.index);
        profile->MarkLiverySpotted(place.index);
        break;
    case CompassPlace::Kind::Heliport: profile->MarkHeliportDiscovered(place.index); break;
    default: break;
    }
}

bool TouchesWreck(const RetailObstacle& a, const Vec3f& lo, const Vec3f& hi, const Vec3f& at, const Vec3f& up)
{
    float axis[3][3]; // as the wreck is drawn
    AxesOnGround(up, axis);
    const float mid[3] = {(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
    const float half[3] = {(hi.x - lo.x) * 0.5f, (hi.y - lo.y) * 0.5f, (hi.z - lo.z) * 0.5f};
    float d[3] = {at.x - a.centre[0], at.y - a.centre[1], at.z - a.centre[2]};
    for (int k = 0; k < 3; ++k)
        for (int j = 0; j < 3; ++j)
            d[k] += axis[j][k] * mid[j];

    const auto apart = [&](const float n[3]) {
        const auto dot = [n](const float v[3]) { return n[0] * v[0] + n[1] * v[1] + n[2] * v[2]; };
        float reach = 0.0f;
        for (int k = 0; k < 3; ++k)
            reach += a.half[k] * std::fabs(dot(a.axis[k])) + half[k] * std::fabs(dot(axis[k]));
        return std::fabs(dot(d)) > reach;
    };
    for (int k = 0; k < 3; ++k)
        if (apart(a.axis[k]) || apart(axis[k]))
            return false;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
        {
            const float* u = a.axis[i];
            const float* v = axis[j];
            const float n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
            if (n[0] * n[0] + n[1] * n[1] + n[2] * n[2] > 1e-6f && apart(n))
                return false;
        }
    return true;
}

} // namespace fuelgx
