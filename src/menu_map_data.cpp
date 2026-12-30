// What the MAP tab shows about the game (menu_map.h), from the career catalog, the courses and the profile.

#include "fuelgx/menu_game_data.h"
#include "fuelgx/world_scene.h"

#include <algorithm>
#include <cctype>

namespace fuelgx
{

namespace
{

int32_t ZoneOf(const CareerCatalog& career, uint32_t crc, const std::string& name)
{
    for (size_t i = 0u; i < career.hubs.size() && i < kMapZones; ++i)
    {
        const std::string& h = career.hubs[i].name;
        if (career.hubs[i].nameCrc == crc ||
            (h.size() == name.size() && std::equal(h.begin(), h.end(), name.begin(), [](char a, char b) {
                 return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
             })))
            return static_cast<int32_t>(i);
    }
    return -1;
}

const RaceCourse* CourseOf(const std::vector<RaceCourse>* first, const std::vector<RaceCourse>* second, uint32_t crc)
{
    for (const std::vector<RaceCourse>* v : {first, second})
        if (v)
            for (const RaceCourse& c : *v)
                if (c.nameCrc == crc)
                    return &c;
    return nullptr;
}

const CourseRecordSave* RecordOf(const PlayerProfileSave& p, uint32_t crc)
{
    for (const CourseRecordSave& r : p.records)
        if (r.courseCrc == crc)
            return &r;
    return nullptr;
}

} // namespace

void BuildMenuMapData(const MenuGameSources& src, MenuMapData* out)
{
    *out = MenuMapData();
    const CareerCatalog& career = *src.career;
    const PlayerProfileSave& p = *src.profile;
    out->items.reserve(512u);
    const auto add = [out](MapItemKind kind, int32_t zone, float x, float z) -> MapItem& {
        MapItem it;
        it.kind = kind;
        it.zone = static_cast<uint8_t>(zone);
        it.pos = {x, z};
        out->items.push_back(std::move(it));
        return out->items.back();
    };

    for (size_t i = 0u; i < career.hubs.size() && i < kMapZones; ++i)
    {
        const HubInfo& h = career.hubs[i];
        MapZoneInfo& z = out->zones[i];
        z.open = IsHubUnlocked(h, p.totalStars);
        z.starsNeeded = z.open ? 0 : static_cast<int32_t>(h.starsOrFlag - p.totalStars);
    }

    for (const CareerRaceInfo& r : career.careerRaces)
    {
        const int32_t zone = ZoneOf(career, r.hubNameCrc, r.hubName);
        if (zone < 0)
            continue;
        MapZoneInfo& z = out->zones[zone];
        const CourseRecordSave* rec = RecordOf(p, r.raceNameCrc);
        z.careerStarsMax += 3;
        z.careerStars += rec ? rec->careerStarsEarned : 0;
        const RaceCourse* c = z.open ? CourseOf(src.careerCourses, src.worldCourses, r.raceNameCrc) : nullptr;
        if (!c)
            continue;
        MapItem& it = add(MapItemKind::Career, zone, c->startPos.x, c->startPos.z);
        it.nameTt = static_cast<int32_t>(r.titleTtId);
        it.name = r.raceName;
        it.stars = rec ? rec->careerStarsEarned : 0;
        it.medal = it.stars > 0 ? std::max(0, 3 - it.stars) : 3;
        it.bestTime = rec ? rec->bestTimeSec : 0.0f;
    }

    for (size_t i = 0u; i < career.challengeRaces.size(); ++i)
    {
        const CareerRaceInfo& r = career.challengeRaces[i];
        const int32_t zone = ZoneOf(career, r.hubNameCrc, r.hubName);
        if (zone < 0)
            continue;
        MapZoneInfo& z = out->zones[zone];
        const CourseRecordSave* rec = RecordOf(p, r.raceNameCrc);
        const bool done = rec && rec->completions > 0u;
        ++z.challengesMax;
        z.challenges += done ? 1 : 0;
        const RaceCourse* c = z.open && p.IsChallengeKnown(static_cast<uint32_t>(i))
            ? CourseOf(src.challengeCourses, src.worldCourses, r.raceNameCrc) : nullptr;
        if (!c)
            continue;
        MapItem& it = add(MapItemKind::Challenge, zone, c->startPos.x, c->startPos.z);
        it.nameTt = static_cast<int32_t>(r.titleTtId);
        it.name = r.raceName;
        it.done = done;
        it.bestTime = rec ? rec->bestTimeSec : 0.0f;
    }

    // Discovery bits of heliports and vista points count in file order, as CompassMarks::Build does.
    uint32_t vista = 0u;
    for (const PoiInfo& poi : career.pois)
    {
        std::string type = poi.type;
        for (char& c : type)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const bool heli = type == "teleport", vp = type == "vp";
        const uint32_t vistaIndex = vp ? vista++ : 0u;
        const int32_t zone = ZoneOf(career, poi.hubNameCrc, poi.hubName);
        if (zone < 0 || (!heli && !vp))
            continue;
        MapZoneInfo& z = out->zones[zone];
        const bool found = vp && p.IsVistaDiscovered(vistaIndex);
        const bool known = vp && IsVistaKnown(career, p, vistaIndex);
        z.vistasMax += vp ? 1 : 0;
        z.vistas += found ? 1 : 0;
        if (z.open && (heli || known))
        {
            MapItem& it = add(heli ? MapItemKind::Heliport : MapItemKind::Vista, zone, poi.pos.x, poi.pos.z);
            it.name = poi.name;
            it.done = found;
        }
    }

    for (size_t i = 0u; i < career.vehicleLiveries.size(); ++i)
    {
        const VehicleLiveryInfo& v = career.vehicleLiveries[i];
        const int32_t zone = v.isPoi ? ZoneOf(career, v.hubNameCrc, v.hubName) : -1;
        if (zone < 0)
            continue;
        MapZoneInfo& z = out->zones[zone];
        const bool found = p.IsLiveryDiscovered(static_cast<uint32_t>(i));
        ++z.liveriesMax;
        z.liveries += found ? 1 : 0;
        if (z.open && IsLiveryKnown(career, p, static_cast<uint32_t>(i)))
        {
            MapItem& it = add(MapItemKind::Livery, zone, v.worldPos.x, v.worldPos.z);
            it.done = found;
            it.nameTt = static_cast<int32_t>(v.titleTtId);
            it.name = v.meshId;
        }
    }

    // Trucks and Mavericks stand on the map once their race is won and until they are caught; where they are is for the
    // caller to fill in (they drive).
    uint32_t radar = 0u, maverick = 0u;
    for (const HubTrafficVehicleInfo& t : career.hubTrafficVehicles)
    {
        const bool isRadar = t.kind.compare(0u, 6u, "Radar_") == 0;
        const uint32_t number = isRadar ? radar++ : maverick++;
        const bool caught = isRadar ? p.IsRadarDiscovered(number) : p.IsMaverickDiscovered(number);
        const int32_t zone = ZoneOf(career, t.hubNameCrc, t.hubName);
        if (zone < 0)
            continue;
        if (isRadar)
        {
            ++out->zones[zone].dopplerMax;
            out->zones[zone].doppler += caught ? 1 : 0;
        }
        const CourseRecordSave* rec = RecordOf(p, ConstZounaNameId(t.triggerRaceName.c_str()));
        if (caught || !rec || rec->careerStarsEarned == 0u)
            continue;
        MapItem& it = add(isRadar ? MapItemKind::Doppler : MapItemKind::Maverick, zone, 0.0f, 0.0f);
        it.truck = t.kind == "Radar_VistaPoint" ? 0u : t.kind == "Radar_VehicleLivery" ? 1u : 2u;
        it.number = static_cast<uint8_t>(number);
        it.placed = false;
    }

    if (src.running)
    {
        const RaceCourse& race = *src.running;
        for (size_t i = src.nextGate; i < race.checkpoints.size(); ++i)
            add(MapItemKind::Checkpoint, 0, race.checkpoints[i].center.x, race.checkpoints[i].center.z);
        if (race.hasFinishGate)
            add(MapItemKind::Finish, 0, race.finishGate.center.x, race.finishGate.center.z);
    }

    // Last: camps are drawn and picked over everything else.
    for (size_t i = 0u; i < career.hubs.size() && i < kMapZones; ++i)
    {
        const HubInfo& h = career.hubs[i];
        const MapPoint at = h.hasCampPos ? MapPoint{h.campPos.x, h.campPos.z} : MapZoneCentre(static_cast<uint32_t>(i));
        add(MapItemKind::Camp, static_cast<int32_t>(i), at.x, at.z).nameTt = static_cast<int32_t>(kMenuStartTexts + i);
    }
}

} // namespace fuelgx
