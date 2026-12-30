#pragma once
// Retail FUEL "AutoMesh": the rocks, wrecks, signs, sheds and houses the PC game strews over the land by the rules of
// AutoMesh.txt and RoadMesh.txt (addresses in the comments refer to FUEL.exe).
//
// Cells of 20 m (small things) and 50 m hold at most one prop each, places beside the roads one more, and rows of props
// follow the roads. All of it depends on the position only.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "fuelgx/retail_vegetation.h"

namespace fuelgx
{

enum PropList : uint8_t
{
    kPropSmall,  // radius below 10 m, 20 m cells
    kPropLarge,  // 50 m cells
    kPropPlace,  // in the middle of a levelled place, 50 m cells
    kPropRoad,   // rows along the roads
    kPropListCount,
};

// What the rules need to know of a named object of the world archive (0x0067A060, 0x0067A1E0).
struct PropObject
{
    float radius = -1.0f;    // of the bounding sphere of the node and its children; -1 = no such object
    float viewRange = -1.0f; // metres at which the last part of it has faded out, -1 = never
};
using PropObjectLookup = std::function<PropObject(const std::string& name)>;

// One "ADDMESH:" line (0x0078A450).
struct PropRule
{
    enum Flag : uint8_t
    {
        kOnHub, kNoHub, kAtTheWind, kInDeepWater, kInShallowWater, kOnLakeBeach, kFarFromRoad, kOnTerra, kCloseToRoad,
        kOnRockyArea, kGulchSide, kRoadMiddle, kGroundNormal, kParallelRoad, kDownHill, kCultivatedField, kCountry, kTown,
        kCity, kOnAtvPark, kTakeStoneColor, kOnStormed, kOnIncinerated, kOnFlooded, kOnSanded, kOnSnowed, kNoSnowed,
        kNoStormed, kNoIncinerated, kNoFlooded, kNoSanded, kOnFrozen, kOnDesert, kOnMountain, kNoFrozen, kNoDesert,
        kNoMountain, kOnForest, kNoForest, kNoOcclusion, kLinePosition, kShortCut,
        kRunWay, kHighWay, kBigTarmac, kNormalTarmac, kSmallTarmac, kBigDirt, kNormalDirt, kSmallDirt, kFieldRoad,
        kGoatPath,
        kFlagCount,
    };
    static_assert(kFlagCount <= 64, "one bit each");
    bool Has(Flag f) const { return (flags >> f & 1u) != 0u; }

    std::string name;
    uint64_t flags = 0;
    float radius = 0.0f, viewRange = -1.0f;
    float shift = 0.0f; // of the noise, by the index in the list
    float maxRoad = 1e8f, minRoad = 0.0f;
    float slope = 2.0f, bump = 2.0f; // unevenness over the size of the object
    float probability = 0.1f;
    float frequency = 100.0f, phase = 0.0f, crossing = 20.0f;
    float side = 1e5f, middle = 1e5f;
    float exteriorMin = 0.0f, exteriorMax = -1e6f, interiorMin = 0.0f, interiorMax = -1e6f; // radii of curves
    float placeMax = 0.0f, placeMin = 0.0f;                                                 // half size of a place
    float humidityMin = 0.0f, humidityMax = 1.0f, roughnessMin = 0.0f, roughnessMax = 1.0f;
};

struct Prop
{
    PropList kind = kPropSmall;
    uint16_t rule = 0;
    float rows[3][3] = {}; // the axes of the object in the world
    Vec3f pos = {0.0f, 0.0f, 0.0f};
    Vec3f colour = {1.0f, 1.0f, 1.0f}; // times that of the materials
};

constexpr float PropCellMeters(PropList kind) { return kind == kPropSmall ? 20.0f : 50.0f; }

// Side of the leaf of the terrain tree a point lies in; the original draws the props of the leaves (0x007DFDC0).
float PropLeafMeters(const Vec3f& eye, float x, float z);

class RetailAutoMesh
{
public:
    void LoadRules(const char* autoMesh, size_t autoMeshSize, const char* roadMesh, size_t roadMeshSize,
                   const PropObjectLookup& objects);
    // `vegetation` must be loaded; the generator keeps a copy for its own thread.
    void SetWorld(const RetailVegetation& vegetation);
    // The same rules and world for another thread.
    RetailAutoMesh ThreadCopy() const
    {
        RetailAutoMesh copy = *this;
        copy.SetWorld(*world_);
        return copy;
    }
    bool Ready() const { return field_ != nullptr && !rules_[kPropLarge].empty(); }

    const std::vector<PropRule>& Rules(PropList kind) const { return rules_[kind]; }
    const PropRule& RuleOf(const Prop& prop) const { return rules_[prop.kind][prop.rule]; }

    // Farther from the viewer than this nothing of the cell shows. Cheap, 0 = the cell is empty.
    float CellReach(PropList kind, int32_t cellX, int32_t cellZ) const;
    // The prop of a cell (0x0078B6B0).
    bool CellProp(PropList kind, int32_t cellX, int32_t cellZ, Prop* out) const;
    // The rows along one road (0x0078E2C0), appended.
    void RoadProps(uint32_t line, std::vector<Prop>* out) const;
    // Roads with props within a square, sorted.
    void RoadsNear(float x, float z, float reach, std::vector<uint32_t>* lines) const;
    float LargestReach(PropList kind) const { return largestReach_[kind]; }

    // Whether the leaf still shows an object of this size (0x0078CBF0). The fade is left to the object.
    static bool Shows(PropList kind, const PropRule& rule, float leafMeters);

    // What the random numbers of a cell need of a rule. They ask every rule in thousands of cells, so it is kept small.
    struct Draw
    {
        double shift; // times the factor of the noise
        float probability, reach;
        bool noHub, onHub;
    };

private:
    struct Climate;
    void ParseRules(const char* text, size_t size, PropList kind, const PropObjectLookup& objects);
    float Reach(PropList kind, const PropRule& rule) const;
    float Height(float x, float z) const; // of the 1 m lattice
    Vec3f Normal(float x, float z, float reach) const;
    Vec3f StoneColour(const Vec3f& pos) const;
    Climate ClimateAt(float x, float y, float z) const;
    static bool Suits(const PropRule& rule, const Climate& climate);
    bool Flat(const PropRule& rule, float x, float z) const;
    bool Free(const PropRule& rule, const Vec3f& pos) const;
    void RoadProp(uint16_t rule, Vec3f a, Vec3f b, bool between, bool level, std::vector<Prop>* out) const;

    std::vector<PropRule> rules_[kPropListCount];
    std::vector<Draw> draws_[kPropListCount]; // one per rule
    float noise_[256] = {};                   // the noise bytes as numbers from 0 to 1
    float largestReach_[kPropListCount] = {};
    std::shared_ptr<const RetailVegetation> world_;
    retail_ground::GroundField* field_ = nullptr;
};

} // namespace fuelgx
