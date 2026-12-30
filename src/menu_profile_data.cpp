// The values of the profile pages from the career catalog and the saved profile. Rules and the addresses of the
// original's functions: docs/MENUS.md, "Profile".
#include "fuelgx/language.h"
#include "fuelgx/menu_game_data.h"

#include <algorithm>
#include <cstdio>

namespace fuelgx
{

namespace
{

const CourseRecordSave* Record(const PlayerProfileSave& p, uint32_t crc)
{
    for (const CourseRecordSave& r : p.records)
        if (r.courseCrc == crc)
            return &r;
    return nullptr;
}

const char* Text(const MenuGameSources& src, uint32_t tt, const char* fallback)
{
    const char* t = tt != 0u ? src.texts->Get(static_cast<int32_t>(tt)) : nullptr;
    return t ? t : fallback;
}

const char* HubText(const MenuGameSources& src, size_t hub)
{
    // The third value of SetHubTargetInfos: "Offshore Shack" (938 and up are the same names in capitals).
    return Text(src, src.career->hubs[hub].uid, src.career->hubs[hub].name.c_str());
}

size_t HubOf(const CareerCatalog& career, uint32_t crc)
{
    for (size_t i = 0u; i < career.hubs.size(); ++i)
        if (career.hubs[i].nameCrc == crc)
            return i;
    return career.hubs.size();
}

MenuListLine Heading(const char* name, bool bright)
{
    MenuListLine l;
    l.left = name;
    l.heading = true;
    l.bright = bright ? kLineBrightLeft : 0u;
    return l;
}

MenuListLine Pair(const char* left, const char* right, bool known)
{
    MenuListLine l;
    l.left = known ? left : nullptr;
    l.right = known ? right : nullptr;
    l.hasRight = true;
    l.bright = known ? (kLineBrightLeft | kLineBrightRight | kLineBrightBar) : 0u;
    return l;
}

std::vector<MenuListLine>& List(MenuProfile& p, MenuList l) { return p.lists[static_cast<int>(l)]; }

// Career races and challenges, zone by zone (0x00498700, 0x00498C50).
void Completion(const MenuGameSources& src, const std::vector<CareerRaceInfo>& races, bool challenge,
                std::vector<MenuListLine>* out)
{
    const CareerCatalog& career = *src.career;
    const PlayerProfileSave& p = *src.profile;
    for (size_t h = 0u; h < career.hubs.size(); ++h)
    {
        const bool open = IsHubUnlocked(career.hubs[h], p.totalStars);
        bool first = true;
        for (const CareerRaceInfo& race : races)
        {
            if (race.hubNameCrc != career.hubs[h].nameCrc)
                continue;
            if (first)
                out->push_back(Heading(HubText(src, h), open));
            first = false;
            MenuListLine l;
            l.left = open ? Text(src, race.titleTtId, race.raceName.c_str()) : nullptr;
            if (const CourseRecordSave* r = Record(p, race.raceNameCrc))
                l.medal = challenge ? (r->medal > 0u ? 0 : 3) : static_cast<int8_t>(3 - std::min<int>(3, r->careerStarsEarned));
            l.bright = l.medal != 3 ? (kLineBrightLeft | kLineBrightBar) : 0u;
            out->push_back(l);
        }
    }
}

} // namespace

std::string LoadingStatistic(const MenuGameSources& src, uint32_t which, bool miles)
{
    const PlayerProfileSave& p = *src.profile;
    const ProfileStats& s = p.stats;
    const float speed = miles ? 2.236936f : 3.6f, far = miles ? 0.000621371f : 0.001f;
    const uint32_t speedUnit = miles ? 1217u : 1216u, farUnit = miles ? 1210u : 1219u;
    // Order, texts and units of the original; its format is "%s : %0.1f %s"
    const struct
    {
        uint32_t label, unit;
        float value;
        const char *name, *unitName;
    } lines[kLoadingStatistics] = {
        {741u, speedUnit, s.peakSpeedMps * speed, "Peak speed", miles ? "mph" : "km/h"},
        {742u, 1211u, p.longestJumpMeters, "Longest jump (length)", "m"},
        {743u, 0u, p.maxAirTimeSec, "Max time spent in air", "s"},
        {746u, farUnit, static_cast<float>(s.freeRideMeters) * far, "Distance covered in free ride", miles ? "mi" : "km"},
        {747u, farUnit, static_cast<float>(s.raceMeters) * far, "Distance covered in race", miles ? "mi" : "km"},
        {749u, farUnit, static_cast<float>(s.onRoadMeters) * far, "Distance covered on road", miles ? "mi" : "km"},
        {750u, farUnit, static_cast<float>(s.offRoadMeters) * far, "Distance covered off road", miles ? "mi" : "km"},
    };
    const auto& line = lines[which % kLoadingStatistics];
    char out[160];
    std::snprintf(out, sizeof(out), "%s : %0.1f %s", Text(src, line.label, line.name), static_cast<double>(line.value),
                  Text(src, line.unit, line.unitName));
    return out;
}

void BuildMenuProfile(const MenuGameSources& src, const MenuGameData& d, MenuProfile* out)
{
    MenuProfile m;
    const PlayerProfileSave& p = *src.profile;
    const CareerCatalog& career = *src.career;
    const ProfileStats& s = p.stats;
    const auto count = [](size_t n) { return static_cast<int32_t>(n); };

    m.fuel = p.totalFuel;
    m.playedSeconds = s.playedSeconds;
    m.peakSpeedMps = s.peakSpeedMps;
    m.longestJumpMeters = p.longestJumpMeters;
    m.airSeconds = p.maxAirTimeSec;
    m.totalMeters = static_cast<uint32_t>(std::max(0.0f, p.totalDistanceMeters));
    m.freeRideMeters = s.freeRideMeters;
    m.raceMeters = s.raceMeters;
    m.onRoadMeters = s.onRoadMeters;
    m.offRoadMeters = s.offRoadMeters;
    m.heliportUses = s.heliportUses;
    m.fuelDrums = p.fuelDrumsCollected;

    // Progression (0x0049A200)
    m.zones.of = count(career.hubs.size());
    for (const HubInfo& h : career.hubs)
        m.zones.have += IsHubUnlocked(h, p.totalStars) ? 1 : 0;
    m.racesFinished.of = m.racesGold.of = count(career.careerRaces.size());
    for (const CareerRaceInfo& race : career.careerRaces)
        if (const CourseRecordSave* r = Record(p, race.raceNameCrc))
        {
            m.racesFinished.have += r->completions > 0u || r->careerStarsEarned > 0u ? 1 : 0;
            m.racesGold.have += r->careerStarsEarned >= 3u ? 1 : 0;
        }
    m.stars = {count(p.totalStars), count(career.careerRaces.size() * 3u)};
    m.challenges.of = count(career.challengeRaces.size());
    for (const CareerRaceInfo& race : career.challengeRaces)
        if (const CourseRecordSave* r = Record(p, race.raceNameCrc))
            m.challenges.have += r->medal > 0u ? 1 : 0;
    m.gear.of = count(d.driver.liveries.size());
    for (const MenuDriverLivery& l : d.driver.liveries)
        m.gear.have += l.unlocked ? 1 : 0;
    m.radars = {count(p.CountDiscoveredRadars()), count(career.CountRadarTrucks())};
    m.mavericks = {count(p.CountDiscoveredMavericks()), count(career.CountMavericks())};

    // Vehicles (0x0049A3D0) and their collection (0x00497A50), in the order of the garage.
    std::vector<int32_t> garage;
    ListGarageVehicles(*src.texts, *src.specs, &garage);
    const auto codeKnown = [&d](const std::string& code) {
        for (const MenuBonus& b : d.bonuses)
            if (b.unlocked && !code.empty() && b.code == code)
                return true;
        return false;
    };
    uint32_t farthest = 0u;
    for (int32_t i : garage)
    {
        const VehicleSpecEntry& spec = src.specs->entries[static_cast<size_t>(i)];
        const int32_t playable = (*src.playableOfSpec)[static_cast<size_t>(i)];
        const bool owned = playable >= 0 && p.IsVehicleOwned(static_cast<uint32_t>(playable));
        const char* name = src.texts->Get(spec.price); // the name's text number
        if (!name)
            name = spec.meshId.c_str();
        // The bonus vehicle that has liveries from codes only is not counted: the PC shows 74 of 75.
        const bool counted = std::any_of(career.vehicleLiveries.begin(), career.vehicleLiveries.end(), [&spec](const VehicleLiveryInfo& l) {
            return l.meshIdCrc == spec.meshIdCrc && l.unlockTag != "CHEAT";
        });
        m.vehicles.of += counted ? 1 : 0;
        m.vehicles.have += counted && owned ? 1 : 0;
        static const char* const kTypes[] = {"BIKE", "BUGGY", "MUSCLE", "QUAD", "SUV", "TRUCK"};
        for (uint32_t t = 0u; t < 6u; ++t)
            if (spec.vehClass == kTypes[t])
            {
                m.vehicleTypesAll |= 1u << t;
                m.vehicleTypes |= owned ? 1u << t : 0u;
            }
        // The favourite: the one driven farthest; before any distance, the one in use.
        if (playable >= 0 && playable < static_cast<int32_t>(kProfileVehicleSlots) && s.vehicleMeters[playable] > farthest)
        {
            farthest = s.vehicleMeters[playable];
            m.favourite = name;
        }
        if (farthest == 0u && d.vehicle >= 0 && d.vehicle < count(d.vehicles.size()) && d.vehicles[static_cast<size_t>(d.vehicle)].id == playable)
            m.favourite = name;
        // Listed are the vehicles the garage offers (0x0047A7D0); the counts take all.
        const bool listed = playable >= 0 && IsVehicleListed(spec, career, p.totalStars, owned);
        if (listed)
            List(m, MenuList::Vehicles).push_back(Heading(name, owned));
        for (size_t k = 0u; k < career.vehicleLiveries.size(); ++k)
        {
            const VehicleLiveryInfo& l = career.vehicleLiveries[k];
            if (l.meshIdCrc != spec.meshIdCrc || l.unlockTag == "CHEAT")
                continue;
            const bool have = (l.unlockTag == "ALWAYS" && owned) || codeKnown(l.code) || p.IsLiveryDiscovered(static_cast<uint32_t>(k));
            const size_t hub = HubOf(career, l.hubNameCrc);
            if (listed)
            {
                // A spotted livery, or one a truck told of, is named in dim before it is found (0x00497A50).
                MenuListLine line = Pair(Text(src, l.titleTtId, ""), hub < career.hubs.size() ? HubText(src, hub) : "",
                                         have || IsLiveryKnown(career, p, static_cast<uint32_t>(k)));
                if (!have)
                    line.bright = 0u;
                List(m, MenuList::Vehicles).push_back(line);
            }
            ++m.liveries.of;
            m.liveries.have += have ? 1 : 0;
        }
    }

    // Vista points (0x00497EC0): the bit of the profile is the number among the "VP" entries.
    for (const PoiInfo& poi : career.pois)
        m.vistas.of += poi.type == "VP" ? 1 : 0;
    for (size_t h = 0u; h < career.hubs.size(); ++h)
    {
        uint32_t index = 0u;
        bool first = true;
        for (const PoiInfo& poi : career.pois)
        {
            if (poi.type != "VP")
                continue;
            const uint32_t at = index++;
            if (poi.hubNameCrc != career.hubs[h].nameCrc)
                continue;
            if (first)
                List(m, MenuList::Vista).push_back(Heading(HubText(src, h), IsHubUnlocked(career.hubs[h], p.totalStars)));
            first = false;
            const bool seen = p.IsVistaDiscovered(at);
            m.vistas.have += seen ? 1 : 0;
            MenuListLine line;
            line.left = seen ? Text(src, poi.id, poi.name.c_str()) : nullptr;
            line.bright = seen ? (kLineBrightLeft | kLineBrightBar) : 0u;
            List(m, MenuList::Vista).push_back(line);
        }
    }

    // Driver gear by zone (0x00498280): the races of an open zone that award one.
    for (size_t h = 0u; h < career.hubs.size(); ++h)
    {
        if (!IsHubUnlocked(career.hubs[h], p.totalStars))
            continue;
        bool first = true;
        for (const CareerRaceInfo& race : career.careerRaces)
        {
            if (race.hubNameCrc != career.hubs[h].nameCrc)
                continue;
            for (size_t k = 0u; k < career.pilotLiveries.size() && k < d.driver.liveries.size(); ++k)
            {
                const PilotLiveryInfo& l = career.pilotLiveries[k];
                if (ConstZounaNameId(l.unlockTag.c_str()) != race.raceNameCrc)
                    continue;
                if (first)
                    List(m, MenuList::Pilot).push_back(Heading(HubText(src, h), true));
                first = false;
                List(m, MenuList::Pilot).push_back(
                    Pair(Text(src, l.titleTtId, l.partName.c_str()), Text(src, race.titleTtId, race.raceName.c_str()), d.driver.liveries[k].unlocked));
            }
        }
    }

    // Trophies, in the order of their numbers: the name, then what it asks. Trophy.tsc hides a few until they are won.
    // The game has no page for them; on the consoles of its time the system showed them.
    std::vector<const TrophyInfo*> trophies;
    for (const TrophyInfo& t : career.trophies)
        trophies.push_back(&t);
    std::sort(trophies.begin(), trophies.end(), [](const TrophyInfo* a, const TrophyInfo* b) { return a->id < b->id; });
    for (const TrophyInfo* t : trophies)
    {
        const bool won = p.IsTrophyUnlocked(t->id), secret = t->hidden && !won;
        MenuListLine name;
        name.heading = true;
        name.left = secret ? nullptr : Text(src, 1700u + t->id, "Trophy");
        name.bright = won ? (kLineBrightLeft | kLineBrightBar) : kLineBrightLeft; // readable either way; won: orange
        List(m, MenuList::Trophies).push_back(name);
        MenuListLine what;
        what.left = !t->isOffline ? PortText(PortWord::OnlineOnly) : (secret ? nullptr : Text(src, 1753u + t->id, ""));
        what.bright = won ? (kLineBrightLeft | kLineBrightBar) : kLineBrightLeft;
        List(m, MenuList::Trophies).push_back(what);
    }

    Completion(src, career.careerRaces, false, &List(m, MenuList::Career));
    Completion(src, career.challengeRaces, true, &List(m, MenuList::Challenges));
    *out = std::move(m);
}

} // namespace fuelgx
