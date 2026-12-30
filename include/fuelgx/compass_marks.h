#pragma once
// What the compass and the small map mark in free ride, after 0x004C0260: the career races and challenges of the zone the
// player is in, with their medal, liveries and vista points spotted and not found yet, and the Doppler trucks and Mavericks whose
// place is known. See docs/MENUS.md, "Compass, finds and notices".

#include "fuelgx/ai_traffic.h"
#include "fuelgx/ingame_hud_menu.h"
#include "fuelgx/race_rtc.h"
#include "fuelgx/retail_vehicle_dynamics.h"

#include <cstdint>
#include <vector>

namespace fuelgx
{

inline constexpr float kCompassReach = 5000.0f; // 0x009DCFD0 is its square
inline constexpr float kFindReach = 4.0f;       // of vista points and heliports, on the map (0x004ED0A0: its square, 16)
inline constexpr float kWreckReach = 15.0f;     // from here on a wreck is tried for contact; longer than any two halves together

struct CompassPlace
{
    enum class Kind : uint8_t { Career, Challenge, Livery, Vista, Heliport };
    Vec3f pos = {0.0f, 0.0f, 0.0f};
    Kind kind = Kind::Career;
    int8_t hub = -1;     // the zone it belongs to, a number of CareerCatalog::hubs
    uint16_t index = 0u; // in the profile's masks
    uint32_t raceCrc = 0u;
};

struct CompassInput
{
    Vec3f player = {0.0f, 0.0f, 0.0f};
    int32_t zone = -1;                       // the zone the player is in, -1: none
    const HubTrafficPack* traffic = nullptr; // the trucks that are there, as far as 1000 m
    Vec3f forward = {0.0f, 0.0f, 1.0f};      // of the camera
    float halfWidth = 0.0f; // tangent of half the angle the compass covers; 0: nothing is spotted
};

// What came onto the compass for the first time in one step.
struct CompassSeen
{
    uint8_t challenges = 0u, liveries = 0u, vistas = 0u;
    bool truck = false, maverick = false; // on it now, whether for the first time or not
};

class CompassMarks
{
public:
    // Places looked at per picture; a full round over the game's 590 or so takes 13 pictures.
    static constexpr uint32_t kPerStep = 48u;

    // Lists every place once. Allocates: call it with the world, not while riding.
    void Build(const CareerCatalog& career, const std::vector<RaceCourse>* careerCourses,
               const std::vector<RaceCourse>* worldCourses, const std::vector<RaceCourse>* challengeCourses);
    // One picture of free ride: looks for near places in one part of the list and makes the marks of those known to be near.
    // Notes in the profile what is spotted.
    CompassSeen Step(const CompassInput& in, const CareerCatalog& career, PlayerProfileSave* profile);
    void Clear() { marks_.clear(); }
    // The vista point or heliport not found yet that the vehicle stands at, or null. Looks at every place, so it does not
    // depend on the compass being shown.
    const CompassPlace* AtPlace(const Vec3f& player, const PlayerProfileSave& profile) const;
    // The nearest livery not found yet within kWreckReach, or null. It is found by touching its wreck (TouchesWreck).
    const CompassPlace* NearWreck(const Vec3f& player, const PlayerProfileSave& profile) const;

    const HudMarkAt* marks() const { return marks_.data(); }
    uint32_t count() const { return static_cast<uint32_t>(marks_.size()); }
    const std::vector<CompassPlace>& allPlaces() const { return places_; }
    uint32_t places() const { return static_cast<uint32_t>(places_.size()); }
    uint32_t nearCount() const { return static_cast<uint32_t>(near_.size()); }

private:
    void Look(const Vec3f& player, uint32_t count);

    std::vector<CompassPlace> places_;
    std::vector<uint16_t> near_, next_; // numbers of places_: in use, and being gathered
    std::vector<HudMarkAt> marks_;
    std::vector<uint32_t> truckRace_;   // per truck of the catalog: the race that tells where it drives
    uint32_t at_ = 0u;
    Vec3f last_ = {0.0f, 0.0f, 0.0f};
    bool fresh_ = true;
};

// Mark of a career race or a challenge by the record of its best result (0x004C0260: +0x120).
HudMark CareerMark(const CourseRecordSave* record);
HudMark ChallengeMark(const CourseRecordSave* record);
HudMark TruckMark(HubSpecialVehicleKind kind);

// Notes the place as found. What is found counts as spotted too.
void MarkFound(const CompassPlace& place, PlayerProfileSave* profile);

// Whether the box of a vehicle meets the wreck: the bounds `lo`, `hi` of its mesh, standing at `at` on ground with the normal `up`
// (0x0051F6C0 asks the physics for the contact and lets the vehicle drive on).
bool TouchesWreck(const RetailObstacle& vehicle, const Vec3f& lo, const Vec3f& hi, const Vec3f& at, const Vec3f& up);

} // namespace fuelgx
