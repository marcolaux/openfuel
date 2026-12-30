#include "fuelgx/menu_game_data.h"

#include <algorithm>
#include <cstdlib>

namespace fuelgx
{

uint32_t MenuTexts::Load(std::string&& file)
{
    data_ = std::move(file);
    entries_.clear();
    entries_.reserve(2048u);
    const size_t n = data_.size();
    size_t pos = 0u;
    while (pos < n)
    {
        size_t end = data_.find('\n', pos);
        if (end == std::string::npos)
            end = n;
        size_t p = pos;
        while (p < end && (data_[p] == ' ' || data_[p] == '\t'))
            ++p;
        if (p + 3u < end && data_[p] == 'T' && data_[p + 1u] == 'T' && data_[p + 2u] == ' ')
        {
            const int32_t id = static_cast<int32_t>(std::strtol(data_.c_str() + p + 3u, nullptr, 10));
            const size_t open = data_.find('"', p);
            const size_t close = data_.rfind('"', end - 1u);
            if (open < end && close != std::string::npos && close > open)
            {
                data_[close] = '\0';
                entries_.push_back({id, static_cast<uint32_t>(open + 1u)});
            }
        }
        pos = end + 1u;
    }
    std::stable_sort(entries_.begin(), entries_.end(), [](const Entry& a, const Entry& b) { return a.id < b.id; });
    return static_cast<uint32_t>(entries_.size());
}

const char* MenuTexts::Get(int32_t id) const
{
    const auto it = std::lower_bound(entries_.begin(), entries_.end(), id, [](const Entry& e, int32_t v) { return e.id < v; });
    return it != entries_.end() && it->id == id ? data_.c_str() + it->offset : nullptr;
}

int32_t MenuRaceType(const RaceCourse& c)
{
    const auto timed = [&c]() {
        if (c.checkpoints.empty())
            return 1;
        if (c.checkpointBonusSec > 0.0f)
            return 5;
        return c.checkpointBonusesSec.empty() ? 6 : 5;
    };
    switch (c.raceScenario)
    {
    case 1: return 12;
    case 2: return 9;
    case 3: return 7;
    case 4:
    case 5: return timed();
    case 6: return 8;
    case 7: return 12;
    case 8: return 8;
    case 9:
        switch (c.raceMode)
        {
        case 0: return 12;
        case 1: return 9;
        case 2: return 7;
        case 3: return timed();
        case 4: return 8;
        case 5: return 11;
        case 6: return 4;
        default: return 0;
        }
    case 11: return 2;
    case 13: return 3;
    default: return 0;
    }
}

int32_t MenuCareerTypeText(int32_t type)
{
    if (type == 0 || type == 5 || type == 6 || type == 9)
        return 6008;
    return type == 8 || type == 11 ? 6007 : 6003;
}

int32_t MenuChallengeTypeText(int32_t type)
{
    return type <= 0 ? 6000 : (type >= 12 ? 6012 : 6000 + type - 1);
}

namespace
{

const RaceCourse* FindCourse(const std::vector<RaceCourse>* list, uint32_t crc)
{
    if (list)
        for (const RaceCourse& c : *list)
            if (c.nameCrc == crc)
                return &c;
    return nullptr;
}

const CourseRecordSave* FindRecord(const PlayerProfileSave& p, uint32_t crc)
{
    for (const CourseRecordSave& r : p.records)
        if (r.courseCrc == crc)
            return &r;
    return nullptr;
}

int32_t FindEvent(const std::vector<PlayableEvent>* events, uint32_t crc, bool challenge)
{
    if (events)
        for (size_t i = 0; i < events->size(); ++i)
            if ((*events)[i].nameCrc == crc && (*events)[i].isChallenge == challenge && (*events)[i].sourceCourseIndex >= 0)
                return static_cast<int32_t>(i);
    return -1;
}

int32_t Medal(const PlayerProfileSave& p, uint32_t crc, bool challenge)
{
    const CourseRecordSave* r = FindRecord(p, crc);
    if (!r)
        return kMenuMedalNone;
    if (challenge)
        return r->medal > 0u ? 0 : kMenuMedalNone; // won or not
    return kMenuMedalNone - std::min<int32_t>(3, r->careerStarsEarned);
}

// Everything with a bonus code, in the order of 0x00494A40: vehicles, their liveries, those of the driver.
struct BonusEntry
{
    const VehicleSpecEntry* vehicle = nullptr;
    int32_t spec = -1;
    const VehicleLiveryInfo* livery = nullptr;
    const PilotLiveryInfo* driver = nullptr;
};

template <class F>
void ForEachBonus(const MenuGameSources& src, F&& f)
{
    uint32_t n = 0u;
    for (size_t i = 0; i < src.specs->entries.size(); ++i)
    {
        const VehicleSpecEntry& s = src.specs->entries[i];
        if (!s.unlockReq2.empty() && s.unlockReq2 != "NONE")
        {
            BonusEntry e;
            e.vehicle = &s;
            e.spec = static_cast<int32_t>(i);
            f(n++, e);
        }
    }
    for (const VehicleLiveryInfo& l : src.career->vehicleLiveries)
        if (!l.code.empty())
        {
            BonusEntry e;
            e.livery = &l;
            f(n++, e);
        }
    for (const PilotLiveryInfo& l : src.career->pilotLiveries)
        if (!l.code.empty())
        {
            BonusEntry e;
            e.driver = &l;
            f(n++, e);
        }
}

bool IsAlways(const std::string& tag) { return tag == "ALWAYS"; }

int32_t OptionalText(uint32_t id) { return id != 0u ? static_cast<int32_t>(id) : -1; }

MenuRace MakeRace(const MenuGameSources& src, const CareerRaceInfo& info, const std::vector<int32_t>& vehicles)
{
    MenuRace r;
    r.nameTt = OptionalText(info.titleTtId);
    r.name = info.raceName;
    r.event = FindEvent(src.events, info.raceNameCrc, info.isChallenge);
    r.medal = Medal(*src.profile, info.raceNameCrc, info.isChallenge);
    r.surfaceTt = OptionalText(info.surfaceTtId);
    r.vehicleTt = OptionalText(info.vehicleTtId);
    r.textTt = OptionalText(info.ruleDescTtId);
    const RaceCourse* c = FindCourse(info.isChallenge ? src.challengeCourses : src.careerCourses, info.raceNameCrc);
    if (!c)
        c = FindCourse(src.worldCourses, info.raceNameCrc);
    if (c)
    {
        const int32_t type = MenuRaceType(*c);
        r.typeTt = info.isChallenge ? MenuChallengeTypeText(type) : MenuCareerTypeText(type);
        // The 15 races in the world file name no number of drivers. The first one shows 8 on the PC, as many as
        // AddMissionPARAM lists vehicles for; the others are taken the same way.
        const MissionParamInfo* params = c->nbAiHint < 0 ? src.career->FindMissionParamByCrc(info.raceNameCrc) : nullptr;
        r.entrants = (params ? static_cast<int32_t>(params->aiVehicleIds.size()) : std::max<int32_t>(0, c->nbAiHint)) + 1;
    }
    if (const MissionFuelInfo* f = src.career->FindMissionFuelByCrc(info.raceNameCrc))
    {
        r.fuel[0] = static_cast<int32_t>(f->goldFuel);
        r.fuel[1] = static_cast<int32_t>(f->silverFuel);
        r.fuel[2] = static_cast<int32_t>(f->bronzeFuel);
    }
    const MissionNeededVehicleInfo* need = src.career->FindMissionNeededVehicleByCrc(info.raceNameCrc);
    r.damocles = info.raceNameCrc == kDamoclesRace;
    r.fits.reserve(vehicles.size());
    for (int32_t v : vehicles)
    {
        const VehicleSpecEntry& s = src.specs->entries[static_cast<size_t>(v)];
        r.fits.push_back(!need || DoesVehicleMatchMissionRequirement(*need, s.vehClass.c_str(), s.terrainType.c_str(), s.meshId.c_str()) ? 1u : 0u);
    }
    return r;
}

} // namespace

void ListGarageVehicles(const MenuTexts& texts, const VehicleSpecDatabase& specs, std::vector<int32_t>* out)
{
    out->clear();
    for (int32_t tt = 3401; tt <= 3475; ++tt)
    {
        const char* name = texts.Get(tt);
        const int32_t i = name ? specs.FindEntryByMeshId(name) : -1;
        if (i >= 0 && specs.entries[static_cast<size_t>(i)].hasDef)
            out->push_back(i);
    }
}

bool IsVehicleListed(const VehicleSpecEntry& spec, const CareerCatalog& career, uint32_t stars, bool owned)
{
    if (owned || spec.unlockAlways)
        return true;
    if (spec.unlockHubName.empty())
        return false;
    const HubInfo* hub = career.FindHubByName(spec.unlockHubName.c_str());
    return hub && IsHubUnlocked(*hub, stars);
}

void ListRaceUnlocks(const MenuGameSources& src, const RaceUnlockQuery& q, RaceResultData* out,
                     std::vector<int32_t>* bonusSpecs)
{
    const PlayerProfileSave& p = *src.profile;
    const CareerCatalog& career = *src.career;
    const uint32_t stars = p.totalStars;
    const auto add = [out](RaceUnlockKind kind, const char* name = "") { out->unlocks.push_back({kind, name}); };
    const auto text = [&src](int32_t id, const std::string& fallback) {
        const char* t = src.texts->Get(id);
        return t ? t : fallback.c_str();
    };
    bonusSpecs->clear();

    // More stars: camps open, and with them vehicles go on sale (those without a price are never sold).
    if (stars > q.starsBefore)
    {
        for (const VehicleSpecEntry& s : src.specs->entries)
            if (s.hasDef && s.unlockFuelCost >= 0 && !IsVehicleListed(s, career, q.starsBefore, false) &&
                IsVehicleListed(s, career, stars, false))
            {
                add(RaceUnlockKind::Vehicles);
                break;
            }
        uint32_t highest = 0u;
        for (size_t i = 0u; i < career.hubs.size(); ++i)
            if (!IsHubUnlocked(career.hubs[i], q.starsBefore) && IsHubUnlocked(career.hubs[i], stars))
            {
                out->newCamps.push_back(text(static_cast<int32_t>(kMenuStartTexts + i), career.hubs[i].name));
                highest = std::max(highest, career.hubs[i].starsOrFlag);
            }
        if (!out->newCamps.empty())
        {
            // The maps are numbered by how many times camps opened: one for each different count of stars.
            std::vector<uint32_t> steps;
            for (const HubInfo& h : career.hubs)
                if (h.starsOrFlag != 0u && h.starsOrFlag <= highest &&
                    std::find(steps.begin(), steps.end(), h.starsOrFlag) == steps.end())
                    steps.push_back(h.starsOrFlag);
            out->campLevel = static_cast<int32_t>(steps.size());
            add(RaceUnlockKind::Camps);
        }
    }
    if (q.firstWin)
    {
        for (const PilotLiveryInfo& l : career.pilotLiveries)
            if (ConstZounaNameId(l.unlockTag.c_str()) == q.raceNameCrc)
                add(RaceUnlockKind::Gear, text(OptionalText(l.titleTtId), l.partName));
        static constexpr struct
        {
            const char* kind;
            RaceUnlockKind unlock;
        } kTrucks[] = {{"Radar_VehicleLivery", RaceUnlockKind::LiveryTruck},
                       {"Radar_VistaPoint", RaceUnlockKind::VistaTruck},
                       {"Radar_Challenge", RaceUnlockKind::ChallengeTruck},
                       {"Vehicle", RaceUnlockKind::Maverick}};
        for (const auto& truck : kTrucks)
            for (const HubTrafficVehicleInfo& tv : career.hubTrafficVehicles)
                if (q.career && tv.kind == truck.kind && ConstZounaNameId(tv.triggerRaceName.c_str()) == q.raceNameCrc)
                {
                    add(truck.unlock);
                    break;
                }
    }
    if (!q.won)
        return;
    for (size_t i = 0u; i < src.specs->entries.size(); ++i)
    {
        const VehicleSpecEntry& s = src.specs->entries[i];
        const int32_t playable = i < src.playableOfSpec->size() ? (*src.playableOfSpec)[i] : -1;
        if (playable < 0 || ConstZounaNameId(s.unlockReq1.c_str()) != q.raceNameCrc ||
            p.IsVehicleOwned(static_cast<uint32_t>(playable)))
            continue;
        bonusSpecs->push_back(static_cast<int32_t>(i));
        add(RaceUnlockKind::BonusVehicle, text(s.price, s.meshId)); // third number of AddVehicleInfo: the name
    }
}

MenuOptions MenuOptionsOf(const GameOptionsState& o)
{
    MenuOptions m;
    m.raceInfo = o.raceInfo;
    m.rankingInfo = o.rankingInfo;
    m.gps = o.navigator3dEnabled;
    m.speedMeter = o.speedMeter;
    m.miles = o.useMph;
    m.brightness = o.brightness;
    m.vibration = o.vibration;
    m.invertCameraX = o.invertCameraX;
    m.invertCameraY = o.invertCameraY;
    m.sound = (o.sfxVolumePct * 16 + 50) / 100;
    m.music = (o.musicVolumePct * 16 + 50) / 100;
    m.musicChoice = static_cast<int32_t>(o.musicChoice);
    m.mineVolume = o.mineVolume;
    m.performance = o.performance;
    m.navigator = o.navigatorShown;
    return m;
}

void StoreMenuOptions(const MenuOptions& m, GameOptionsState* o)
{
    o->raceInfo = m.raceInfo;
    o->rankingInfo = m.rankingInfo;
    o->navigator3dEnabled = m.gps;
    o->navigatorShown = m.navigator;
    o->speedMeter = m.speedMeter;
    o->useMph = m.miles;
    o->brightness = m.brightness;
    o->vibration = m.vibration;
    o->invertCameraX = m.invertCameraX;
    o->invertCameraY = m.invertCameraY;
    o->sfxVolumePct = static_cast<uint8_t>((m.sound * 100 + 8) / 16);
    o->musicVolumePct = static_cast<uint8_t>((m.music * 100 + 8) / 16);
    o->musicChoice = static_cast<MusicChoice>(m.musicChoice);
    o->mineVolume = static_cast<uint8_t>(MineVolumeIn(m.mineVolume));
    o->performance = m.performance;
}

void UnlockBonus(const MenuGameSources& src, uint32_t index, PlayerProfileSave* profile)
{
    ForEachBonus(src, [&](uint32_t n, const BonusEntry& e) {
        if (n != index || n >= 8u)
            return;
        profile->bonusCodes = static_cast<uint8_t>(profile->bonusCodes | (1u << n));
        const int32_t playable = e.vehicle ? (*src.playableOfSpec)[static_cast<size_t>(e.spec)] : -1;
        if (playable >= 0) // available and bought at once, 0x00569F60
            profile->SetVehicleOwned(static_cast<uint32_t>(playable), true);
    });
}

void GiveStarterVehicles(const MenuGameSources& src, PlayerProfileSave* profile)
{
    profile->purchasedVehiclesMask = 0u;
    profile->ownedVehiclesMaskHi = 0u;
    std::vector<int32_t> list;
    ListGarageVehicles(*src.texts, *src.specs, &list);
    for (int32_t i : list)
    {
        const int32_t playable = (*src.playableOfSpec)[static_cast<size_t>(i)];
        if (src.specs->entries[static_cast<size_t>(i)].unlockAlways && playable >= 0)
            profile->SetVehicleOwned(static_cast<uint32_t>(playable), true);
    }
}

uint32_t RevealHubChallenges(const CareerCatalog& career, uint32_t hubNameCrc, PlayerProfileSave* profile)
{
    uint32_t found = 0u;
    for (size_t i = 0; i < career.challengeRaces.size(); ++i)
        if (career.challengeRaces[i].hubNameCrc == hubNameCrc && !profile->IsChallengeKnown(static_cast<uint32_t>(i)))
        {
            profile->MarkChallengeKnown(static_cast<uint32_t>(i));
            ++found;
        }
    return found;
}

namespace
{

bool TruckCaught(const CareerCatalog& career, const PlayerProfileSave& profile, uint32_t hubNameCrc, const char* kind)
{
    uint32_t radar = 0u; // caught trucks count over all "Radar_" lines in file order
    for (const HubTrafficVehicleInfo& t : career.hubTrafficVehicles)
    {
        if (t.kind.compare(0u, 6u, "Radar_") != 0)
            continue;
        if (profile.IsRadarDiscovered(radar++) && t.hubNameCrc == hubNameCrc && t.kind == kind)
            return true;
    }
    return false;
}

} // namespace

void RevealByTruck(const CareerCatalog& career, HubSpecialVehicleKind kind, uint32_t hubNameCrc, PlayerProfileSave* profile)
{
    if (kind == HubSpecialVehicleKind::DopplerChallenge)
        RevealHubChallenges(career, hubNameCrc, profile);
    else if (kind == HubSpecialVehicleKind::DopplerLivery)
    {
        for (size_t i = 0; i < career.vehicleLiveries.size(); ++i)
            if (career.vehicleLiveries[i].isPoi && career.vehicleLiveries[i].hubNameCrc == hubNameCrc)
                profile->MarkLiverySpotted(static_cast<uint32_t>(i));
    }
    else if (kind == HubSpecialVehicleKind::DopplerVista)
    {
        uint32_t at = 0u;
        for (const PoiInfo& poi : career.pois)
            if (poi.type == "vp" || poi.type == "VP")
            {
                if (poi.hubNameCrc == hubNameCrc)
                    profile->MarkVistaSpotted(at);
                ++at;
            }
    }
}

bool IsVistaKnown(const CareerCatalog& career, const PlayerProfileSave& profile, uint32_t vista)
{
    if (profile.IsVistaDiscovered(vista) || profile.IsVistaSpotted(vista))
        return true;
    uint32_t at = 0u;
    for (const PoiInfo& poi : career.pois)
        if ((poi.type == "vp" || poi.type == "VP") && at++ == vista)
            return TruckCaught(career, profile, poi.hubNameCrc, "Radar_VistaPoint");
    return false;
}

bool IsLiveryKnown(const CareerCatalog& career, const PlayerProfileSave& profile, uint32_t livery)
{
    if (profile.IsLiveryDiscovered(livery) || profile.IsLiverySpotted(livery))
        return true;
    return livery < career.vehicleLiveries.size() && career.vehicleLiveries[livery].isPoi &&
           TruckCaught(career, profile, career.vehicleLiveries[livery].hubNameCrc, "Radar_VehicleLivery");
}

void VisitCamp(const CareerCatalog& career, uint32_t hub, PlayerProfileSave* profile)
{
    if (hub >= career.hubs.size())
        return;
    profile->MarkHubVisited(hub);
    uint32_t left = 3u; // 0x0057A240
    for (size_t i = 0; i < career.challengeRaces.size() && left > 0u; ++i)
        if (career.challengeRaces[i].hubNameCrc == career.hubs[hub].nameCrc)
        {
            profile->MarkChallengeKnown(static_cast<uint32_t>(i));
            --left;
        }
}

void BuildMenuGameData(const MenuGameSources& src, MenuMode mode, uint32_t hub, uint32_t vehicle, MenuGameData* out)
{
    MenuGameData d;
    const PlayerProfileSave& p = *src.profile;
    const CareerCatalog& career = *src.career;
    d.mode = mode;
    d.stars = static_cast<int32_t>(p.totalStars);
    d.maxStars = static_cast<int32_t>(career.careerRaces.size() * 3u);
    d.fuel = static_cast<int32_t>(p.totalFuel);

    std::vector<int32_t> list;
    ListGarageVehicles(*src.texts, *src.specs, &list);

    d.options = MenuOptionsOf(p.options);
    ForEachBonus(src, [&](uint32_t n, const BonusEntry& e) {
        MenuBonus b;
        b.code = e.vehicle ? e.vehicle->unlockReq2 : (e.livery ? e.livery->code : e.driver->code);
        b.nameTt = e.driver ? OptionalText(e.driver->titleTtId) : -1;
        b.picture = MenuNameId(e.vehicle ? e.vehicle->locKey.c_str() : "VIGNETTE_GENERIC_LIVERIE");
        b.unlocked = n < 8u && ((p.bonusCodes >> n) & 1u) != 0u;
        d.bonuses.push_back(std::move(b));
    });
    const auto codeKnown = [&d](const std::string& code) {
        for (const MenuBonus& b : d.bonuses)
            if (b.unlocked && b.code == code)
                return true;
        return false;
    };

    if (hub < career.hubs.size())
    {
        const HubInfo& h = career.hubs[hub];
        d.campId = static_cast<int32_t>(hub);
        d.campNameTt = static_cast<int32_t>(kMenuStartTexts + hub);
        d.campName = h.name;
        d.campOpen = IsHubUnlocked(h, p.totalStars);
        d.campVisited = p.IsHubVisited(hub);
        for (const CareerRaceInfo& r : career.careerRaces)
            if (r.hubNameCrc == h.nameCrc)
                d.career.push_back(MakeRace(src, r, list));
        for (size_t i = 0; i < career.challengeRaces.size(); ++i)
            if (career.challengeRaces[i].hubNameCrc == h.nameCrc && p.IsChallengeKnown(static_cast<uint32_t>(i)))
                d.challenges.push_back(MakeRace(src, career.challengeRaces[i], list));
    }
    for (size_t i = 0; i < career.hubs.size(); ++i)
        if (IsHubUnlocked(career.hubs[i], p.totalStars))
        {
            MenuCamp c;
            c.nameTt = static_cast<int32_t>(kMenuStartTexts + i);
            c.name = career.hubs[i].name;
            c.id = static_cast<int32_t>(i);
            d.camps.push_back(std::move(c));
        }

    BuildMenuMapData(src, &d.map);

    d.vehicles.reserve(list.size());
    for (int32_t i : list)
    {
        const VehicleSpecEntry& s = src.specs->entries[static_cast<size_t>(i)];
        const int32_t playable = (*src.playableOfSpec)[static_cast<size_t>(i)];
        MenuVehicle v;
        const char* name = src.texts->Get(s.price); // third number of AddVehicleInfo: the name, not a price
        v.name = name ? name : s.meshId.c_str();
        v.meshId = MenuNameId(s.meshId.c_str());
        v.picture = MenuNameId(s.locKey.c_str());
        v.id = playable;
        v.owned = playable >= 0 && p.IsVehicleOwned(static_cast<uint32_t>(playable));
        v.available = playable >= 0 && IsVehicleListed(s, career, p.totalStars, v.owned);
        v.price = s.unlockFuelCost;
        const float* f = s.interfaceParams; // in the file: speed, acceleration, grip, brake, asphalt, off-road, reliability
        const float values[7] = {f[0], f[1], f[2], f[3], f[6], f[4], f[5]};
        std::copy(values, values + 7, v.values);
        v.liverySets = 0;
        for (size_t k = 0; k < career.vehicleLiveries.size(); ++k)
        {
            const VehicleLiveryInfo& l = career.vehicleLiveries[k];
            if (l.meshIdCrc == s.meshIdCrc && l.slot >= 1u && l.slot <= 31u &&
                (IsAlways(l.unlockTag) || codeKnown(l.code) || p.IsLiveryDiscovered(static_cast<uint32_t>(k))))
                v.liverySets |= 1 << (l.slot - 1u);
        }
        if (playable >= 0 && playable < 128)
        {
            v.livery = p.vehicleLivery[playable];
            v.paint = p.vehiclePaint[playable];
        }
        v.paints.reserve(s.liveries.size());
        for (const VehicleLiveryColor& c : s.liveries)
            v.paints.push_back({static_cast<float>(c.r) / 255.0f, static_cast<float>(c.g) / 255.0f, static_cast<float>(c.b) / 255.0f, 1.0f});
        if (playable == static_cast<int32_t>(vehicle))
            d.vehicle = static_cast<int32_t>(d.vehicles.size());
        d.vehicles.push_back(std::move(v));
    }

    d.driver.type[0] = p.driverOutfit.helmetVariant + 1;
    d.driver.type[1] = p.driverOutfit.torsoVariant + 1;
    d.driver.type[2] = p.driverOutfit.legsVariant + 1;
    for (int32_t i = 0; i < 3; ++i)
        d.driver.livery[i] = p.driverLivery[i];
    d.driver.skin = p.driverSkin;
    d.driver.liveries.reserve(career.pilotLiveries.size());
    for (const PilotLiveryInfo& l : career.pilotLiveries)
    {
        MenuDriverLivery m;
        m.part = MenuNameId(l.partName.c_str());
        m.slot = static_cast<int32_t>(l.slot);
        m.nameTt = OptionalText(l.titleTtId);
        m.unlocked = IsAlways(l.unlockTag) || codeKnown(l.code);
        if (!m.unlocked)
            if (const CourseRecordSave* r = FindRecord(p, ConstZounaNameId(l.unlockTag.c_str())))
                m.unlocked = r->medal > 0u || r->careerStarsEarned > 0u; // the race has been won
        d.driver.liveries.push_back(m);
    }
    BuildMenuProfile(src, d, &d.profile);
    *out = std::move(d);
}

} // namespace fuelgx
