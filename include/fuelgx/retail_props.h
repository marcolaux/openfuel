#pragma once
// Puts the props of RetailAutoMesh around the viewer into the world streamer, which loads and draws them like the nodes
// of the world. A worker thread generates them; the game thread only takes finished lists over.

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "fuelgx/loose_objects.h"
#include "fuelgx/retail_automesh.h"
#include "fuelgx/world_streaming.h"

namespace fuelgx
{

// The fuel drums of the rules can be collected. IT_Fuel01 is of the class IT_DYNCOLLECT1_G and pays 100, the group IT_Fuel02 of
// IT_DYNCOLLECT2_G and pays 400 (0x0051D900, 0x0051DAD0, clone.tsc). It counts as four and takes the single ones around it along (0x0051D600).
constexpr uint32_t kFuelDrumPays = 100u, kFuelDrumGroupPays = 400u, kFuelDrumsOfGroup = 4u;
constexpr float kFuelDrumGroupMeters = 5.0f;
constexpr float kFuelBarrelCollectRadiusMeters = 4.0f;
inline std::atomic<uint32_t> g_propCellsWrong{0u}; // `ringstep` 2 and 3: cells the two ways did not agree on
constexpr float kFuelBarrelSolidMeters = 1.4f; // its solid shapes reach no farther from its middle

struct FuelDrumsTaken
{
    uint32_t fuel = 0u;  // to pay
    uint32_t drums = 0u; // for the counter of the profile
};

class RetailProps
{
public:
    RetailProps();
    ~RetailProps();
    RetailProps(const RetailProps&) = delete;
    RetailProps& operator=(const RetailProps&) = delete;

    // The texts of AutoMesh.txt and RoadMesh.txt. `streamer` must be open and outlive this object.
    bool Init(const std::string& autoMesh, const std::string& roadMesh, const RetailVegetation& world,
              Usa1SectorStreamer* streamer);
    void Release();
    bool Ready() const;

    // Before each update of the streamer. After a jump of the viewer it waits until everything is generated and lets the
    // streamer load everything at once.
    void Update(const Vec3f& eye);

    // The first half of such a jump, for a loader that has other things to do meanwhile: takes the props of the old place
    // away, starts the list of the new one and returns. The next Update there waits for it. A second call for another
    // place or race gives the first one up. False: no jump, Update does it all.
    bool Ahead(const Vec3f& eye);
    bool Waiting() const; // between Ahead and that Update
    Vec3f AheadEye() const;
    uint32_t ListMicros() const; // how long the last finished list took; not while one is made
    // Of the calling thread: what the last Update needed to take a finished list over, the last CollectBarrels to put it right.
    uint32_t TakeMicros() const;
    uint32_t CollectMicros() const;

    // Takes the drums within reach of the car away. `nose`: how far the corners of the car's hull are from its origin, and what it
    // drives until the next call: a long one would hit the drum before it is within the radius. fuel 0: there was none.
    // `nodes`: the numbers of their parts, appended. The streamer keeps their solid shapes until its next step, so the caller
    // has to take them out of the collision world (LooseObjects::Remove), or the car hits what is no longer there.
    FuelDrumsTaken CollectBarrels(const Vec3f& car, float nose, std::vector<uint32_t>* nodes);

    // Before each Update and Ahead: the objects of the props and of the map that were hit since the last call. Nothing new is made where
    // they stood (prop_circles.h). A prop that was hit stays, whatever becomes of its ground, until the viewer is 500 m away.
    void Hit(const std::vector<LooseTouch>& touches);
    // After each Update and Ahead: the parts that went away in that manner, for LooseObjects::Restore. The next call empties it.
    const std::vector<uint32_t>& Forgotten();

    // Around the last viewer, those that the distance rules show.
    const std::vector<Prop>& Props() const;
    const RetailAutoMesh& Generator() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fuelgx
