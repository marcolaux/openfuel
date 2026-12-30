#include "fuelgx/falling_scenery.h"

#include <algorithm>
#include <cmath>

#include "fuelgx/sand_storm.h"
#include "fuelgx/vehicle_rig.h"

namespace fuelgx
{

namespace
{

constexpr float kStill = 0.002f;     // metres: the pose of a wreck that lies changes less than this in a step
constexpr float kPoseReach = 250.0f; // metres from the vehicle; farther away the boxes of a wheel that still turns stay as they are

float Difference(const Mat4& a, const Mat4& b)
{
    float most = 0.0f;
    for (int i = 0; i < 15; ++i)
        most = std::max(most, std::fabs(a.m[i] - b.m[i]));
    return most;
}

} // namespace

void FallingScenery::Load(const std::vector<FallingPlace>& places, const std::function<const WorldSkinRig*(uint32_t)>& rigOf,
                          const std::function<const ParticlesDef*(uint32_t)>& effectOf, PhysicWorldIndex* world)
{
    Clear(world);
    for (const FallingPlace& place : places)
    {
        const WorldSkinRig* const rig = rigOf(place.objectLinkId);
        if (!rig || !rig->falls)
            continue;
        Thing thing;
        thing.place = place;
        thing.rig = rig;
        for (const WorldClip::Message& m : rig->second.messages)
            thing.defs.push_back(m.kind == WorldClip::Message::Kind::Particles ? effectOf(m.name) : nullptr);
        things_.push_back(static_cast<Thing&&>(thing));
    }
}

void FallingScenery::Reset(PhysicWorldIndex* world)
{
    for (Thing& thing : things_)
    {
        if (thing.played >= 0.0f)
            SetBoneBoxesGone(world, thing.place.nodeLinkId, false);
        thing.played = -1.0f;
        thing.nextMessage = 0u;
        thing.lies = false;
        thing.bones.clear();
    }
    fallen_.clear();
    effects_.clear();
    effectStates_.clear();
    sounds_.clear();
    if (!boxes_.empty())
    {
        boxes_.clear();
        SetMovingBoxes(boxes_, world);
    }
}

Mat4 FallingScenery::BoneWorld(const Thing& thing, size_t bone) const
{
    Mat4 m = MultiplyAffine(thing.bones[bone], thing.place.world);
    for (int row = 0; row < 3; ++row) // Its place and direction count, not its size (0x00677C20)
    {
        float* const v = m.m + 4 * row;
        const float length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        for (int k = 0; k < 3; ++k)
            v[k] = length > 1.0e-6f ? v[k] / length : (k == row ? 1.0f : 0.0f);
    }
    return m;
}

void FallingScenery::Say(size_t index, size_t message)
{
    Thing& thing = things_[index];
    const WorldClip::Message& m = thing.rig->second.messages[message];
    const size_t bone = static_cast<size_t>(std::max(thing.rig->skeleton.FindBone(m.boneCrc), 0));
    const Mat4 at = BoneWorld(thing, bone);
    if (m.kind == WorldClip::Message::Kind::Sound)
    {
        Sound sound;
        sound.object = thing.place.nodeLinkId ^ m.name; // One object has two sounds at a time
        sound.soundLinkId = m.name;
        sound.at = {at.m[12], at.m[13], at.m[14]};
        sound.volume = m.volume;
        sound.scale = thing.place.scale;
        sounds_.push_back(sound);
        return;
    }
    const ParticlesDef* const def = thing.defs[message];
    if (!def)
        return;
    for (size_t e = 0u; e < effects_.size(); ++e) // The same one at the same bone lasts longer instead (0x004EE560)
        if (effects_[e].def == def && effectStates_[e].thing == index && effectStates_[e].bone == bone)
        {
            effectStates_[e].age = 0.0f;
            return;
        }
    SceneryEffect effect;
    effect.id = kSceneryEffectNode + nextEffect_;
    nextEffect_ = (nextEffect_ + 1u) % (kSceneryEffectEnd - kSceneryEffectNode);
    effect.def = def;
    effect.world = at;
    effects_.push_back(effect);
    effectStates_.push_back({index, bone, 0.0f});
}

void FallingScenery::Step(const Vec3f& vehicle, float dt, PhysicWorldIndex* world)
{
    bool moved = false;
    std::vector<Mat4> before;
    for (size_t i = 0u; i < things_.size(); ++i)
    {
        Thing& thing = things_[i];
        const WorldClip& clip = thing.rig->second;
        const bool starts = thing.played < 0.0f && (startAll_ || PointInPlacedBox(thing.place.startBox, vehicle));
        if (starts)
        {
            thing.played = 0.0f;
            SetBoneBoxesGone(world, thing.place.nodeLinkId, true);
        }
        else if (thing.played >= 0.0f)
            thing.played += dt;
        else
            continue;
        fallen_[thing.place.nodeLinkId] = thing.played;

        const bool speaks = thing.nextMessage < clip.messages.size();
        const float dx = thing.place.world.m[12] - vehicle.x, dz = thing.place.world.m[14] - vehicle.z;
        const bool ended = thing.played > std::max(clip.duration, clip.tailEnd);
        if (thing.lies || (ended && !speaks && dx * dx + dz * dz > kPoseReach * kPoseReach))
            continue;
        before.swap(thing.bones);
        thing.bones.resize(thing.rig->skeleton.bones.size());
        EvalWorldClip(thing.rig->skeleton, clip, clip.TimeAt(thing.played), thing.bones.data());
        float change = 0.0f;
        for (size_t b = 0u; b < before.size(); ++b)
            change = std::max(change, Difference(before[b], thing.bones[b]));
        thing.lies = ended && dt > 0.0f && !before.empty() && change < kStill * dt * 30.0f;
        moved = true;
        for (; thing.nextMessage < clip.messages.size() && clip.messages[thing.nextMessage].time <= thing.played; ++thing.nextMessage)
            Say(i, thing.nextMessage);
    }

    startAll_ = false;

    for (size_t e = 0u; e < effects_.size();)
    {
        Effect& state = effectStates_[e];
        state.age += dt;
        const std::vector<ParticleEmitterDef>& emitters = effects_[e].def->emitters;
        if (state.age > kEffectLives * (emitters.empty() ? 0.0f : emitters[0].duration))
        {
            effects_.erase(effects_.begin() + static_cast<ptrdiff_t>(e));
            effectStates_.erase(effectStates_.begin() + static_cast<ptrdiff_t>(e));
            continue;
        }
        if (!things_[state.thing].lies)
            effects_[e].world = BoneWorld(things_[state.thing], state.bone);
        ++e;
    }

    if (!moved)
        return;
    boxes_.clear();
    for (const Thing& thing : things_)
        for (size_t b = 0u; thing.played >= 0.0f && b < thing.rig->boxes.size(); ++b)
        {
            const size_t bone = thing.rig->boxBones[b];
            MovingBox box;
            box.nodeLinkId = thing.place.nodeLinkId;
            box.box = thing.rig->boxes[b];
            box.world = MultiplyAffine(MultiplyAffine(thing.rig->skeleton.bones[bone].inverseRest, thing.bones[bone]), thing.place.world);
            boxes_.push_back(box);
        }
    SetMovingBoxes(boxes_, world);
}

void FallingScenery::Apply(PhysicWorldIndex* world) const
{
    for (const Thing& thing : things_)
        if (thing.played >= 0.0f)
            SetBoneBoxesGone(world, thing.place.nodeLinkId, true);
    SetMovingBoxes(boxes_, world);
}

std::vector<uint32_t> FallingScenery::SoundLinks() const
{
    std::vector<uint32_t> links;
    for (const Thing& thing : things_)
        for (const WorldClip::Message& m : thing.rig->second.messages)
            if (m.kind == WorldClip::Message::Kind::Sound && std::find(links.begin(), links.end(), m.name) == links.end())
                links.push_back(m.name);
    return links;
}

std::vector<const ParticlesDef*> FallingScenery::EffectDefs() const
{
    std::vector<const ParticlesDef*> all;
    for (const Thing& thing : things_)
        for (const ParticlesDef* def : thing.defs)
            if (def && std::find(all.begin(), all.end(), def) == all.end())
                all.push_back(def);
    return all;
}

} // namespace fuelgx
