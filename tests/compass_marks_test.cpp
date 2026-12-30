// The marks of the compass and the small map (compass_marks.h) after 0x004C0260.

#include "fuelgx/compass_marks.h"

#include <cstdio>

using namespace fuelgx;

namespace
{

int g_failures = 0;
#define CHECK(x) \
    do { \
        if (!(x)) \
            std::printf("FAIL %d: %s\n", __LINE__, #x), ++g_failures; \
    } while (0)

constexpr Vec3f kHere = {0.0f, 50.0f, 0.0f};

struct World
{
    CareerCatalog career;
    std::vector<RaceCourse> races, challenges;
    HubTrafficPack traffic;
    PlayerProfileSave profile;
    CompassMarks compass;
    CompassSeen seen;
    Vec3f forward = {0.0f, 0.0f, 1.0f};
    float halfWidth = 1.0f;

    World()
    {
        career.hubs.resize(3u);
        for (uint32_t i = 0u; i < 3u; ++i)
        {
            career.hubs[i].nameCrc = 100u + i;
            career.hubs[i].index = i;
        }
        Race(0u, 1u, {0.0f, 900.0f, 100.0f});
        Race(0u, 2u, {0.0f, 0.0f, 200.0f});
        Race(1u, 3u, {0.0f, 0.0f, 300.0f});
        Race(0u, 4u, {0.0f, 0.0f, 5001.0f});
        Challenge(0u, 11u, {10.0f, 0.0f, 100.0f});
        Challenge(1u, 12u, {10.0f, 0.0f, 200.0f});
        Poi("Teleport", 0u, {5.0f, 0.0f, 5.0f});
        Poi("VP", 0u, {20.0f, 0.0f, 100.0f});
        Poi("VP", 1u, {20.0f, 0.0f, 200.0f});
        Livery(0u, {30.0f, 0.0f, 100.0f}, false);
        Livery(0u, {30.0f, 0.0f, 100.0f}, true);
        const char* const kinds[4] = {"Radar_VistaPoint", "Radar_VehicleLivery", "Radar_Challenge", "Vehicle"};
        for (int i = 0; i < 4; ++i)
        {
            HubTrafficVehicleInfo t;
            t.kind = kinds[i];
            t.triggerRaceName = "CR" + std::to_string(i);
            career.hubTrafficVehicles.push_back(t);
        }
        compass.Build(career, &races, nullptr, &challenges);
        for (uint32_t i = 0u; i < 3u; ++i)
            profile.MarkHubVisited(i);
    }
    void Race(uint32_t hub, uint32_t crc, Vec3f at) { Add(&career.careerRaces, &races, hub, crc, at); }
    void Challenge(uint32_t hub, uint32_t crc, Vec3f at) { Add(&career.challengeRaces, &challenges, hub, crc, at); }
    static void Add(std::vector<CareerRaceInfo>* infos, std::vector<RaceCourse>* courses, uint32_t hub, uint32_t crc, Vec3f at)
    {
        CareerRaceInfo info;
        info.hubNameCrc = 100u + hub;
        info.raceNameCrc = crc;
        infos->push_back(info);
        RaceCourse c;
        c.nameCrc = crc;
        c.startPos = at;
        courses->push_back(c);
    }
    void Poi(const char* type, uint32_t hub, Vec3f at)
    {
        PoiInfo p;
        p.type = type;
        p.hubNameCrc = 100u + hub;
        p.pos = at;
        career.pois.push_back(p);
    }
    void Livery(uint32_t hub, Vec3f at, bool inTheField)
    {
        VehicleLiveryInfo l;
        l.hubNameCrc = 100u + hub;
        l.worldPos = at;
        l.isPoi = inTheField;
        career.vehicleLiveries.push_back(l);
    }
    void Win(uint32_t crc, uint8_t stars)
    {
        CourseRecordSave r;
        r.courseCrc = crc;
        r.completions = 1u;
        r.careerStarsEarned = stars;
        profile.records.push_back(r);
    }
    void Step(int32_t zone, Vec3f player = kHere)
    {
        CompassInput in;
        in.player = player;
        in.zone = zone;
        in.traffic = &traffic;
        in.forward = forward;
        in.halfWidth = halfWidth;
        seen = compass.Step(in, career, &profile);
    }
    uint32_t Count(HudMark mark) const
    {
        uint32_t n = 0u;
        for (uint32_t i = 0u; i < compass.count(); ++i)
            n += compass.marks()[i].mark == mark;
        return n;
    }
};

void TestRaces()
{
    World w;
    CHECK(w.compass.places() == 10u); // without the livery that does not lie in the field
    w.profile.MarkChallengeKnown(0u);
    w.profile.MarkChallengeKnown(1u);
    w.Step(0);
    CHECK(w.Count(HudMark::Career) == 2u && w.Count(HudMark::Challenge) == 1u); // of this zone, up to 5 km on the map
    w.Step(1);
    CHECK(w.Count(HudMark::Career) == 1u && w.Count(HudMark::Challenge) == 1u);
    w.Step(2);
    CHECK(w.Count(HudMark::Career) == 0u && w.Count(HudMark::Challenge) == 0u);
    CHECK(w.Count(HudMark::Livery) == 1u && w.Count(HudMark::Vista) == 2u); // these do not go by the zone
    w.Step(-1);
    CHECK(w.compass.count() == 0u);

    // Won ones stay, with their medal.
    w.Win(1u, 3u);
    w.Win(2u, 1u);
    w.Win(11u, 0u);
    w.Step(0);
    CHECK(w.Count(HudMark::CareerGold) == 1u && w.Count(HudMark::CareerBronze) == 1u && w.Count(HudMark::Career) == 0u);
    CHECK(w.Count(HudMark::ChallengeWon) == 1u && w.Count(HudMark::Challenge) == 0u);
    CourseRecordSave r;
    r.careerStarsEarned = 2u;
    CHECK(CareerMark(&r) == HudMark::CareerSilver && CareerMark(nullptr) == HudMark::Career);
    CHECK(ChallengeMark(&r) == HudMark::Challenge); // driven, not won

    // Before the camp was visited: no career race, and nothing new becomes known.
    w.profile.visitedHubsMask = 0u;
    w.profile.knownChallengesMask[0] = 0u;
    w.Step(0);
    CHECK(!w.profile.IsChallengeKnown(0u));
    CHECK(w.Count(HudMark::CareerGold) == 0u && w.Count(HudMark::ChallengeWon) == 0u);
}

void TestSpotted()
{
    World w;
    w.profile.visitedHubsMask = 2u; // of zone 1 only
    w.Step(0);
    CHECK(w.compass.count() == 0u && !w.seen.liveries && !w.seen.vistas && !w.seen.challenges);
    CHECK(!w.profile.IsVistaSpotted(0u) && !w.profile.IsLiverySpotted(1u));
    // The camp of the zone one is in counts, not that of the thing.
    w.forward = {0.0f, 0.0f, -1.0f};
    w.Step(1);
    CHECK(w.seen.challenges == 1u && w.profile.IsChallengeKnown(1u) && !w.profile.IsChallengeKnown(0u)); // behind one is enough
    CHECK(w.seen.vistas == 0u && w.seen.liveries == 0u && w.Count(HudMark::Vista) == 0u); // these must be on the compass
    w.forward = {0.0f, 0.0f, 1.0f};
    w.halfWidth = 0.15f; // vista 0 lies at 0.2 of the way, vista 1 at 0.1, the livery at 0.3
    w.Step(1);
    CHECK(w.seen.vistas == 1u && w.seen.liveries == 0u && w.profile.IsVistaSpotted(1u) && !w.profile.IsVistaSpotted(0u));
    CHECK(w.Count(HudMark::Vista) == 1u);
    w.halfWidth = 1.0f;
    w.Step(1);
    CHECK(w.seen.vistas == 1u && w.seen.liveries == 1u && w.profile.IsLiverySpotted(1u) && !w.profile.IsLiverySpotted(0u));
    w.Step(1);
    CHECK(!w.seen.vistas && !w.seen.liveries && !w.seen.challenges && w.Count(HudMark::Vista) == 2u); // once
    w.forward = {0.0f, 0.0f, -1.0f};
    w.Step(1);
    CHECK(w.Count(HudMark::Vista) == 2u); // stays a mark, for the small map
    w.Step(0);
    CHECK(w.Count(HudMark::Vista) == 0u); // the camp of this zone was not visited
    w.Step(1);
    w.profile.MarkVistaDiscovered(0u);
    w.Step(1);
    CHECK(w.Count(HudMark::Vista) == 1u);
    // What a truck told of is no news.
    World told;
    told.profile.MarkVistaSpotted(0u);
    told.profile.MarkVistaSpotted(1u);
    told.Step(0);
    CHECK(told.seen.vistas == 0u && told.Count(HudMark::Vista) == 2u);
    // 5 km
    World far;
    far.Step(0, {20.0f, 0.0f, -4901.0f});
    CHECK(far.seen.vistas == 0u);
    far.Step(0, {20.0f, 0.0f, -4899.0f});
    CHECK(far.seen.vistas == 1u && far.profile.IsVistaSpotted(0u));
}

void TestTrucks()
{
    World w;
    w.traffic.initialized = true;
    for (int i = 0; i < 4; ++i)
    {
        static constexpr HubSpecialVehicleKind kKinds[4] = {HubSpecialVehicleKind::DopplerVista, HubSpecialVehicleKind::DopplerLivery,
                                                            HubSpecialVehicleKind::DopplerChallenge, HubSpecialVehicleKind::Maverick};
        HubTrafficVehicle& v = w.traffic.vehicles[i];
        v.active = true;
        v.sourceZoneIndex = i;
        v.specialKind = kKinds[i];
        v.vehState.position = {static_cast<float>(100 * i), 0.0f, 500.0f};
    }
    w.traffic.vehicles[4].active = true; // ordinary traffic
    w.Step(1);
    CHECK(w.Count(HudMark::TruckVista) == 0u && w.Count(HudMark::Maverick) == 0u); // nobody knows where they drive
    for (int i = 0; i < 4; ++i)
        w.Win(ConstZounaNameId(("CR" + std::to_string(i)).c_str()), 1u);
    w.Step(1);
    CHECK(w.seen.truck && w.seen.maverick);
    CHECK(w.Count(HudMark::TruckVista) == 1u && w.Count(HudMark::TruckLivery) == 1u && w.Count(HudMark::TruckChallenge) == 1u &&
          w.Count(HudMark::Maverick) == 1u);
    w.traffic.vehicles[3].captured = true;
    w.Step(1);
    CHECK(w.Count(HudMark::Maverick) == 0u && w.Count(HudMark::TruckVista) == 1u && !w.seen.maverick);
    w.forward = {0.0f, 0.0f, -1.0f};
    w.profile.visitedHubsMask = 0u; // trucks need no camp
    w.Step(1);
    CHECK(w.Count(HudMark::TruckVista) == 1u && !w.seen.truck);
    w.Step(-1);
    CHECK(w.compass.count() == 0u);
}

// The list of near places is made over several pictures; a ride at full speed must never see it miss one.
void TestRide()
{
    World w;
    for (uint32_t i = 0u; i < 250u; ++i)
        w.Livery(0u, {static_cast<float>(i % 7u), 0.0f, 240.0f * static_cast<float>(i)}, true);
    w.compass.Build(w.career, &w.races, nullptr, &w.challenges);
    for (uint64_t& m : w.profile.spottedLiveriesMask)
        m = ~uint64_t{0u};
    for (uint32_t frame = 0u; frame < 3000u; ++frame)
    {
        const Vec3f at = {0.0f, 0.0f, 2.5f * static_cast<float>(frame)}; // 75 m/s at 30 pictures per second
        w.Step(0, at);
        uint32_t want = 0u;
        for (uint32_t i = 0u; i < w.career.vehicleLiveries.size(); ++i)
        {
            const VehicleLiveryInfo& l = w.career.vehicleLiveries[i];
            const float dx = l.worldPos.x - at.x, dz = l.worldPos.z - at.z;
            want += l.isPoi && !w.profile.IsLiveryDiscovered(i) && dx * dx + dz * dz < kCompassReach * kCompassReach;
        }
        if (w.Count(HudMark::Livery) != want)
        {
            CHECK(w.Count(HudMark::Livery) == want);
            break;
        }
    }
    w.Step(0, {0.0f, 0.0f, 55000.0f}); // a jump
    CHECK(w.Count(HudMark::Livery) > 35u);
}

// Found: a vista point or heliport by standing within 4 m on the map, a livery only by touching its wreck.
void TestFinds()
{
    World w; // heliport at (5, 5), vista points at (20, 100) and (20, 200), livery 1 at (30, 100)
    const PlayerProfileSave& p = w.profile;
    CHECK(!w.compass.AtPlace({5.0f, 0.0f, 9.0f}, p) && !w.compass.AtPlace({20.0f, 0.0f, 96.0f}, p)); // 4 m is not near enough
    const CompassPlace* f = w.compass.AtPlace({5.0f, 300.0f, 8.9f}, p); // the height does not count
    CHECK(f && f->kind == CompassPlace::Kind::Heliport && f->index == 0u);
    MarkFound(*f, &w.profile);
    CHECK(p.IsHeliportDiscovered(0u) && !w.compass.AtPlace({5.0f, 0.0f, 5.0f}, p));
    f = w.compass.AtPlace({20.0f, 0.0f, 203.9f}, p);
    CHECK(f && f->kind == CompassPlace::Kind::Vista && f->index == 1u);
    MarkFound(*f, &w.profile);
    CHECK(p.IsVistaDiscovered(1u) && p.IsVistaSpotted(1u) && !p.IsVistaDiscovered(0u));

    // No zone and no visited camp is needed, and the ride past at full speed finds it
    World fast;
    fast.profile = PlayerProfileSave();
    bool met = false;
    for (float z = 60.0f; z < 140.0f; z += 2.5f) // 75 m/s
        met |= fast.compass.AtPlace({22.0f, 0.0f, z}, fast.profile) != nullptr;
    CHECK(met);

    CHECK(!w.compass.AtPlace({30.0f, 0.0f, 100.0f}, p) && !w.compass.NearWreck({30.0f, 0.0f, 116.0f}, p));
    f = w.compass.NearWreck({30.0f, 0.0f, 110.0f}, p);
    CHECK(f && f->kind == CompassPlace::Kind::Livery && f->index == 1u);
    MarkFound(*f, &w.profile);
    CHECK(p.IsLiveryDiscovered(1u) && p.IsLiverySpotted(1u) && !w.compass.NearWreck({30.0f, 0.0f, 110.0f}, p));
    CHECK(p.totalFuel == 0u); // finds pay nothing

    // The wreck: 2 m wide, 1.4 m high, 4 m long. The car: 1.8 m by 4 m, its underside 0.3 m above the ground
    const Vec3f lo = {-1.0f, 0.0f, -2.0f}, hi = {1.0f, 1.4f, 2.0f}, at = {100.0f, 10.0f, 50.0f};
    RetailObstacle car;
    car.half[0] = 0.9f, car.half[1] = 0.6f, car.half[2] = 2.0f;
    const Vec3f flat = {0.0f, 1.0f, 0.0f}, slope = {0.0f, 0.8f, 0.6f}; // the slope falls towards +z, 0.75 m a metre
    const auto touches = [&](float x, float y, float z, const Vec3f& up) {
        car.centre[0] = at.x + x, car.centre[1] = at.y + y, car.centre[2] = at.z + z;
        return TouchesWreck(car, lo, hi, at, up);
    };
    CHECK(touches(0.0f, 0.9f, 3.9f, flat) && !touches(0.0f, 0.9f, 4.1f, flat));
    CHECK(touches(1.8f, 0.9f, 0.0f, flat) && !touches(2.0f, 0.9f, 0.0f, flat));
    CHECK(!touches(0.0f, 2.1f, 0.0f, flat)); // jumped over
    CHECK(!TouchesWreck(car, {-1.0f, 0.0f, 3.0f}, {1.0f, 1.4f, 5.0f}, {car.centre[0], at.y, car.centre[2]}, flat)); // off its middle
    // The wreck leans with the ground: a car that comes up from below touches it, over a level one it would have to fly
    float axis[3][3];
    AxesOnGround(slope, axis);
    CHECK(std::fabs(axis[2][1] + 0.6f) < 1e-5f && std::fabs(axis[2][2] - 0.8f) < 1e-5f && std::fabs(axis[0][0] - 1.0f) < 1e-5f);
    CHECK(std::fabs(axis[0][1] * axis[2][1] + axis[0][0] * axis[2][0] + axis[0][2] * axis[2][2]) < 1e-5f);
    for (int k = 0; k < 3; ++k)
        car.axis[0][k] = axis[0][k], car.axis[1][k] = axis[1][k], car.axis[2][k] = axis[2][k];
    CHECK(touches(0.0f, 0.72f - 0.6f * 3.7f, 0.54f + 0.8f * 3.7f, slope)); // 0.9 m over the slope, 3.7 m down
    CHECK(!touches(0.0f, 0.72f - 0.6f * 3.7f, 0.54f + 0.8f * 3.7f, flat));
}

void TestIcons()
{
    CHECK(HudMarkIcon(HudMark::Livery, true) == SharedUiHudSlot::IconOrb && HudMarkIcon(HudMark::Livery, false) == SharedUiHudSlot::IconLivery);
    CHECK(HudMarkIcon(HudMark::Career, false) == SharedUiHudSlot::IconRaceStar);
    CHECK(HudMarkIcon(HudMark::Maverick, false) == SharedUiHudSlot::IconMaverick);
    CHECK(HudMarkBeam(HudMark::TruckLivery).x < 0.1f && HudMarkBeam(HudMark::TruckChallenge).x == 1.0f);
    CHECK(HudMarkBeam(HudMark::Vista).z < HudMarkBeam(HudMark::Vista).y && HudMarkBeam(HudMark::Maverick).y == 0.0f);
}

} // namespace

int main()
{
    TestRaces();
    TestSpotted();
    TestTrucks();
    TestRide();
    TestFinds();
    TestIcons();
    std::printf("compass_marks_test: %s\n", g_failures ? "FAILED" : "ok");
    return g_failures ? 1 : 0;
}
