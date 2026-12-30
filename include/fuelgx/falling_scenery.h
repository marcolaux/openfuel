// fuelgx/falling_scenery.h
//
// Barns, pylons, towers and wind wheels that fall when the player's vehicle comes near (class IT_ANIMATED). The races 9, 36 and
// 54 have 14 of them. Which code each rule is from: docs/WORLD_OBJECTS.md, "Scenery that falls".
#pragma once

#include <stdint.h>

#include <functional>
#include <vector>

#include "fuelgx/physic_collision.h"
#include "fuelgx/race_rtc.h"
#include "fuelgx/world_skin.h"
#include "fuelgx/world_streaming.h"

namespace fuelgx
{

class FallingScenery
{
public:
    static constexpr float kEffectLives = 3.0f; // times the duration of its first emitter (0x004EF150)

    struct Sound
    {
        uint32_t object = 0u, soundLinkId = 0u;
        Vec3f at = {0.0f, 0.0f, 0.0f};
        float volume = 1.0f, scale = 1.0f;
    };

    // `places`: ExtractFallingPlaces of a race. `rigOf`: by Lod_Z link; what does not fall or has none is left out.
    // `effectOf`: by name. Both stay in use.
    void Load(const std::vector<FallingPlace>& places, const std::function<const WorldSkinRig*(uint32_t)>& rigOf,
              const std::function<const ParticlesDef*(uint32_t)>& effectOf, PhysicWorldIndex* world);
    void Clear(PhysicWorldIndex* world) { Reset(world), things_.clear(); }
    // Everything stands again.
    void Reset(PhysicWorldIndex* world);
    // A step of the game: starts what `vehicle` has reached, moves what falls.
    void Step(const Vec3f& vehicle, float dt, PhysicWorldIndex* world);
    // For pictures: every object falls with the next step, wherever the vehicle is.
    void StartAll() { startAll_ = true; }
    // After the index was built anew or its placed objects were replaced.
    void Apply(PhysicWorldIndex* world) const;

    const FallenNodes& fallen() const { return fallen_; }
    const std::vector<SceneryEffect>& effects() const { return effects_; }
    const std::vector<Sound>& sounds() const { return sounds_; } // since ClearSounds
    void ClearSounds() { sounds_.clear(); }
    std::vector<uint32_t> SoundLinks() const; // of all that may be heard
    std::vector<const ParticlesDef*> EffectDefs() const; // of all that may be seen
    size_t size() const { return things_.size(); }

private:
    struct Thing
    {
        FallingPlace place;
        const WorldSkinRig* rig = nullptr;
        std::vector<const ParticlesDef*> defs; // by message of the clip
        float played = -1.0f;                  // < 0: stands
        size_t nextMessage = 0u;
        bool lies = false; // moves no more
        std::vector<Mat4> bones; // bone space to the object's space
    };
    struct Effect // of effects_, at the same index
    {
        size_t thing = 0u;
        size_t bone = 0u;
        float age = 0.0f;
    };
    Mat4 BoneWorld(const Thing& thing, size_t bone) const;
    void Say(size_t thing, size_t message);

    std::vector<Thing> things_;
    FallenNodes fallen_;
    std::vector<SceneryEffect> effects_;
    std::vector<Effect> effectStates_;
    std::vector<Sound> sounds_;
    std::vector<MovingBox> boxes_;
    uint32_t nextEffect_ = 0u;
    bool startAll_ = false;
};

} // namespace fuelgx
