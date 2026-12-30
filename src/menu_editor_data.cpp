#include "fuelgx/menu_editor.h"

#include "fuelgx/ingame_hud_menu.h"

#include <algorithm>
#include <cstdio>

namespace fuelgx
{
static_assert(kEditorSlots == kMaxSavedCustomRaces && kEditorMaxPoints == kMaxCustomRaceWaypoints, "slots of the save");

void FillEditorRaces(const PlayerProfileSave& profile, MenuEditorData* out)
{
    for (uint32_t i = 0u; i < kEditorSlots; ++i)
    {
        const CustomRaceSlotSave& s = profile.customRaces[i];
        EditorRaceInfo& r = out->races[i];
        r = EditorRaceInfo();
        if (!s.used)
            continue;
        r.used = true;
        r.loop = s.ruleMode == static_cast<uint8_t>(ChallengeRuleMode::CircuitRace) ||
                 s.ruleMode == static_cast<uint8_t>(ChallengeRuleMode::KnockOut);
        r.name.assign(s.name, std::find(s.name, s.name + sizeof(s.name), '\0'));
        for (uint32_t k = 0u; k < std::min<uint32_t>(s.checkpointCount, kEditorMaxPoints); ++k)
            r.points.push_back({s.waypointsXZ[k][0], s.waypointsXZ[k][1]});
    }
}

bool StoreEditedRace(const EditorRaceInfo& race, uint32_t slot, const CareerCatalog& career, PlayerProfileSave* profile)
{
    if (!profile || slot >= kEditorSlots || race.points.size() < 2u || race.points.size() > kEditorMaxPoints)
        return false;
    CustomRaceSlotSave s = profile->customRaces[slot];
    if (!s.used)
    {
        s = CustomRaceSlotSave();
        s.ruleMode = static_cast<uint8_t>(ChallengeRuleMode::CareerCheckpoint);
        s.aiCount = 5u;
    }
    s.used = 1u;
    s.checkpointCount = static_cast<uint8_t>(race.points.size());
    for (uint32_t k = 0u; k < kEditorMaxPoints; ++k)
    {
        s.waypointsXZ[k][0] = k < race.points.size() ? race.points[k].x : 0.0f;
        s.waypointsXZ[k][1] = k < race.points.size() ? race.points[k].z : 0.0f;
    }
    std::snprintf(s.name, sizeof(s.name), "%s", race.name.c_str());
    // The zone of the start, counted as the course builder counts them.
    std::vector<WorldMapHubNode> nodes;
    ComputeHubMapNodes(career, *profile, &nodes);
    float best = 0.0f;
    for (size_t i = 0u; i < nodes.size(); ++i)
    {
        const float dx = nodes[i].worldPos.x - race.points[0].x, dz = nodes[i].worldPos.z - race.points[0].z;
        if (i == 0u || dx * dx + dz * dz < best)
        {
            best = dx * dx + dz * dz;
            s.zoneIdx = static_cast<uint8_t>(i);
        }
    }
    return profile->SaveCustomRaceSlot(slot, s);
}

} // namespace fuelgx
