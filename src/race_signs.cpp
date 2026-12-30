// Signs of a race: which stand where. See race_signs.h.
#include "fuelgx/race_signs.h"

#include <algorithm>
#include <cmath>

namespace fuelgx
{
namespace
{

constexpr float kSunk = 0.3f;                // 0x009DCC94
constexpr float kLeastSignHalfWidth = 10.0f; // Start and finish signs (0x00996154, the whole width)
constexpr float kLeastHalfWidth = 8.0f;      // Vehicle parameter 0x5A0
constexpr float kSamePlace = 0.1f;           // Start and finish closer than this are one (0x0099648C)

struct Heading
{
    Vec3f left, forward; // unit, level
};

// The signs stand upright: only the way the pose looks counts (0x004FBF10).
Heading HeadingOf(const Vec4f& q)
{
    const float x = 2.0f * (q.x * q.z + q.w * q.y), z = 1.0f - 2.0f * (q.x * q.x + q.y * q.y);
    const float length = std::sqrt(x * x + z * z);
    const Vec3f forward = length > 1e-6f ? Vec3f{x / length, 0.0f, z / length} : Vec3f{0.0f, 0.0f, 1.0f};
    return {{forward.z, 0.0f, -forward.x}, forward};
}

// `side` metres to the left of `at`. `back`: the front of the model looks at the drivers who come.
void Add(const RaceSignModels& models, RaceSign sign, const Vec3f& at, const Heading& heading, float side, bool back,
         const RaceSignWorld& world, std::vector<MovedObjects::Piece>* out)
{
    const uint32_t lod = models.lod[static_cast<uint32_t>(sign)];
    if (lod == 0u)
        return;
    Vec3f place = {at.x + heading.left.x * side, at.y, at.z + heading.left.z * side};
    if (world.ground)
        place.y = world.ground(world.user, place);
    place.y -= kSunk;
    const float turn = back ? -1.0f : 1.0f;
    MovedObjects::Piece piece;
    piece.lodLinkId = lod;
    piece.world = {};
    float* m = piece.world.m;
    m[0] = turn * heading.left.x;
    m[2] = turn * heading.left.z;
    m[5] = 1.0f;
    m[8] = turn * heading.forward.x;
    m[10] = turn * heading.forward.z;
    m[12] = place.x;
    m[13] = place.y;
    m[14] = place.z;
    m[15] = 1.0f;
    out->push_back(piece);
}

void AddPair(const RaceSignModels& models, RaceSign left, RaceSign right, const Vec3f& at, const Heading& heading,
             float halfWidth, bool back, const RaceSignWorld& world, std::vector<MovedObjects::Piece>* out)
{
    const float side = std::max(halfWidth, kLeastHalfWidth);
    Add(models, left, at, heading, side, back, world, out);
    Add(models, right, at, heading, -side, back, world, out);
}

} // namespace

const char* RaceSignName(RaceSign sign)
{
    static const char* const kNames[kRaceSignCount] = {
        "MISSIONSTARTMIDDLE",     "MISSIONSTARTLEFT",        "MISSIONSTARTRIGHT",
        "MISSIONFINISHMIDDLE",    "CHECKPOINT_FLAG_LEFT",    "CHECKPOINT_FLAG_RIGHT",
        "CHECKPOINT_FLAG_LEFT02", "CHECKPOINT_FLAG_RIGHT02", "CHECKPOINT_FLAG_LIGHT",
    };
    return sign < RaceSign::Count ? kNames[static_cast<uint32_t>(sign)] : "";
}

void AddStartSigns(const RaceSignModels& models, const Vec3f& start, const Vec4f& rotation, float halfWidth,
                   const RaceSignWorld& world, std::vector<MovedObjects::Piece>* out)
{
    const Heading heading = HeadingOf(rotation);
    AddPair(models, RaceSign::StartLeft, RaceSign::StartRight, start, heading, std::max(halfWidth, kLeastSignHalfWidth), true,
            world, out);
    Add(models, RaceSign::StartMiddle, start, heading, 0.0f, true, world, out);
}

void AddRaceSigns(const RaceSignModels& models, const RaceCourse& course, uint32_t nextGate, float startHalfWidth,
                  const RaceSignWorld& world, std::vector<MovedObjects::Piece>* out)
{
    // The races of the map have their start and finish built into it
    const bool ownSigns = course.source != RaceCourseSource::MissionCourseScene && !course.hideStartEnd;
    for (uint32_t i = 0u; i < course.checkpoints.size(); ++i)
    {
        const RaceCheckpointGate& gate = course.checkpoints[i];
        const Heading heading = HeadingOf(gate.rotationQuat);
        if (gate.typeFlag != 4u && gate.typeFlag != 0u)
        {
            if (gate.typeFlag == 1u)
                AddPair(models, RaceSign::FlagLeft, RaceSign::FlagRight, gate.center, heading, gate.halfWidth, false, world, out);
            else if (gate.typeFlag == 2u)
                AddPair(models, RaceSign::FlagLeft02, RaceSign::FlagRight02, gate.center, heading, gate.halfWidth, false, world,
                        out);
            if (i == nextGate)
                AddPair(models, RaceSign::Light, RaceSign::Light, gate.center, heading, gate.halfWidth, false, world, out);
        }
    }
    if (!ownSigns)
        return;
    AddStartSigns(models, course.startPos, course.startRotQuat, startHalfWidth, world, out);
    const RaceCheckpointGate& end = course.finishGate;
    const float dx = end.center.x - course.startPos.x, dz = end.center.z - course.startPos.z;
    if (course.hasFinishGate && course.rawNbLoop == 0u && std::sqrt(dx * dx + dz * dz) > kSamePlace)
    {
        const Heading heading = HeadingOf(end.rotationQuat);
        AddPair(models, RaceSign::StartLeft, RaceSign::StartRight, end.center, heading,
                std::max(end.halfWidth, kLeastSignHalfWidth), true, world, out);
        Add(models, RaceSign::FinishMiddle, end.center, heading, 0.0f, true, world, out);
    }
}

} // namespace fuelgx
