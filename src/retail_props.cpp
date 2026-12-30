// src/retail_props.cpp

#include "fuelgx/retail_props.h"

#include <math.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <iterator>
#include <memory>
#include <unordered_map>

#include "fuelgx/background_job.h"
#include "fuelgx/prop_circles.h"
#include "fuelgx/side_thread.h"
#include "fuelgx/tile_ring.h"
#include "fuelgx/tunable.h"
#include "fuelgx/vita_platform.h"
#ifdef __vita__
#include "gxm_internal.h"
#else
#include <stdio.h>
#define FUELGX_LOG(...) printf("[fuelgx] " __VA_ARGS__)
#endif

namespace fuelgx
{
namespace
{

constexpr float kPropJumpMeters = 300.0f; // farther than this between two updates is a jump
constexpr float kKeepMeters = 100.0f;     // generated props stay this far beyond their reach
constexpr float kListMargin = 40.0f;      // the viewer moves less between two lists
constexpr float kTaskMeters = 250.0f;     // rows of cells that a thread takes at once
constexpr uint16_t kNoProp = 0xFFFFu, kUnknownProp = 0xFFFEu;

// Threads that make the list after a jump, the one of the job counted; 1: as before. While driving it is always one.
tune::Tunable gPropsThreads("propsthreads", 3);
constexpr int32_t kMaxThreads = 4;

int32_t CellOf(float v, float size) { return static_cast<int32_t>(floorf(v / size)); }

void CellWrong(int32_t x, int32_t z)
{
    if (g_propCellsWrong++ < 5u)
        FUELGX_LOG("FAIL ringstep: cell %d, %d of the props\n", static_cast<int>(x), static_cast<int>(z));
}

uint16_t ReachOf(const RetailAutoMesh& generator, PropList kind, int32_t x, int32_t z)
{
    return static_cast<uint16_t>(std::min(ceilf(generator.CellReach(kind, x, z)), 65535.0f));
}

} // namespace

struct RetailProps::Impl
{
    Usa1SectorStreamer* streamer = nullptr;
    RetailAutoMesh generator;
    std::vector<uint16_t> objects[kPropListCount]; // named object of each rule
    std::vector<uint16_t> pays[kPropListCount]; // fuel; 0: no drum

    // The worker owns everything from here to `list` while it is busy.
    struct Cell
    {
        int16_t x = INT16_MIN, z = INT16_MIN;
        uint16_t reach = 0; // metres
        uint16_t prop = kNoProp;
    };
    struct Row
    {
        std::vector<uint16_t> reach; // of every cell
        std::vector<std::pair<bool, Prop>> props; // of the cells AddCells asks for, in its order; false = none
    };
    struct Window
    {
        int32_t size = 0; // cells per side
        std::vector<Cell> cells;
        std::vector<Prop> props;
        std::vector<uint16_t> unused; // of `props`
        std::vector<Row> rows;        // after a jump: what the threads found, for AddCells
    } windows[kPropRoad];
    // Goes through the cells of a window, row after row from (x0, z0): Next() for each cell of a row, NextRow() after it.
    class CellWalk
    {
    public:
        CellWalk(Window& w, int32_t x0, int32_t z0)
            : m_cells(w.cells.data()), m_size(w.size), m_x0(x0), m_x(x0), m_z(z0), m_mode(g_ringStep.get()), m_first(x0, w.size),
              m_column(m_first), m_row(z0, w.size), m_rowCells(m_cells + *m_row * m_size)
        {
        }
        Cell& Next()
        {
            const int32_t column = *m_column, x = m_x++;
            ++m_column;
            if (m_mode == 1)
                return m_rowCells[column];
            Cell& cell = m_cells[RingSlot(m_z, m_size) * m_size + RingSlot(x, m_size)];
            if (m_mode > 1 && &cell != m_rowCells + column + (m_mode == 3 ? 1 : 0))
                CellWrong(x, m_z);
            return cell;
        }
        void NextRow()
        {
            ++m_row;
            ++m_z;
            m_x = m_x0;
            m_column = m_first;
            m_rowCells = m_cells + *m_row * m_size;
        }

    private:
        Cell* m_cells;
        int32_t m_size, m_x0, m_x, m_z, m_mode;
        RingStep m_first, m_column, m_row;
        Cell* m_rowCells;
    };
    std::unordered_map<uint32_t, std::vector<Prop>> roads;
    Vec3f buildEye = {0.0f, 0.0f, 0.0f};
    std::vector<Prop> list;
    std::vector<Vec2f> buildCircles;   // `circles` as the job got it, in the order of their x
    std::vector<uint32_t> buildAbsent; // `absent` as the job got it
    uint32_t buildTakenCount = 0u;
    int32_t buildRace = -1;
    Usa1SectorStreamer::PlacedList parts; // of `list`, without:
    struct Blocked                        // what stands in a circle or is absent already
    {
        std::vector<Usa1SectorStreamer::ActiveNodeDraw> draws;
        std::vector<WorldNode> effects;
        std::vector<Vec3f> fires;
        std::vector<Usa1SectorStreamer::PlacedCards> cards;
    } blocked;
    bool jump = false;                    // the list of a new place: everything is generated
    uint32_t micros = 0;
    uint32_t takeMicros = 0, collectMicros = 0; // of the game thread

    std::atomic<bool> giveUp{false}; // nobody wants the list that is being made: what is there of it stays unused
    bool ahead = false;              // the job makes the list of a place the game goes to

    std::vector<Prop> shown; // the last finished list without the drums that are gone
    std::vector<Vec2f> circles; // the oldest first
    uint32_t takenCount = 0u; // goes up with every find of a drum
    std::vector<Usa1SectorStreamer::ActiveNodeDraw> touched; // props that were hit and still are somewhere
    std::vector<uint32_t> absent; // parts, sorted, that the ground around has but that were not made with it
    std::vector<uint32_t> leaving; // touched ones that the list of the job no longer has
    std::vector<uint32_t> forgotten, told; // of these, for LooseObjects
    Vec3f eye = {1.0e9f, 0.0f, 1.0e9f};

    void Build();
    void AddCells(PropList kind);
    void GenerateRow(const RetailAutoMesh& from, PropList kind, int32_t row);
    bool Generate(const std::vector<uint32_t>& lines, int32_t threads);
    // Squared distance of the viewer from a cell.
    float CellDistance2(float size, int32_t x, int32_t z) const
    {
        const float x0 = static_cast<float>(x) * size - buildEye.x, z0 = static_cast<float>(z) * size - buildEye.z;
        const float dx = std::max(std::max(x0, -x0 - size), 0.0f), dz = std::max(std::max(z0, -z0 - size), 0.0f);
        return dx * dx + dz * dz;
    }
    void AddShown(const Prop& prop);
    Usa1SectorStreamer::PlacedObject Placed(const Prop& prop) const;
    void ListParts(const std::vector<Prop>& props, int32_t race, Usa1SectorStreamer::PlacedList* out, bool order = true) const;
    void ListOpenParts(const std::vector<Prop>& props, int32_t race, const std::vector<Vec2f>& sorted, const std::vector<uint32_t>& without,
                       Usa1SectorStreamer::PlacedList* out, Blocked* in) const;
    std::vector<Vec2f> SortedCircles() const;
    bool IsAbsent(uint32_t id) const { return std::binary_search(absent.begin(), absent.end(), id); }
    void HandOver(Usa1SectorStreamer::PlacedList* list, const Blocked& in);
    void ForgetCircles(const Vec3f& to);
    void LeaveFar();
    void TakeList();
    void Start(const Vec3f& at, bool toNewPlace);
    void DropJob();
    uint32_t Pays(const Prop& p) const { return pays[p.kind][p.rule]; }

    BackgroundJob job; // last: its end comes before that of the data
};

void RetailProps::Impl::AddShown(const Prop& prop)
{
    const PropRule& rule = generator.RuleOf(prop);
    if (rule.viewRange > 0.0f && Distance(prop.pos, buildEye) > rule.viewRange + rule.radius + kListMargin)
        return;
    if (RetailAutoMesh::Shows(prop.kind, rule, PropLeafMeters(buildEye, prop.pos.x, prop.pos.z)))
        list.push_back(prop);
}

void RetailProps::Impl::AddCells(PropList kind)
{
    Window& w = windows[kind];
    const float size = PropCellMeters(kind);
    const int32_t cx = CellOf(buildEye.x, size), cz = CellOf(buildEye.z, size), half = w.size / 2;
    CellWalk walk(w, cx - half, cz - half);
    for (int32_t z = cz - half; z < cz - half + w.size && !giveUp; ++z, walk.NextRow())
    {
        const Row* const row = w.rows.empty() ? nullptr : &w.rows[static_cast<size_t>(z - cz + half)];
        size_t next = 0u;
        for (int32_t x = cx - half; x < cx - half + w.size; ++x)
        {
            Cell& cell = walk.Next();
            const auto drop = [&](uint16_t to) {
                if (cell.prop < kUnknownProp)
                    w.unused.push_back(cell.prop);
                cell.prop = to;
            };
            if (cell.x != x || cell.z != z)
            {
                drop(kUnknownProp);
                cell.x = static_cast<int16_t>(x);
                cell.z = static_cast<int16_t>(z);
                cell.reach = row ? row->reach[static_cast<size_t>(x - cx + half)] : ReachOf(generator, kind, x, z);
            }
            if (cell.reach == 0u || cell.prop == kNoProp)
                continue;
            const float dist2 = CellDistance2(size, x, z), reach = static_cast<float>(cell.reach) + kListMargin;
            if (dist2 > (reach + kKeepMeters) * (reach + kKeepMeters))
                drop(kUnknownProp);
            if (dist2 > reach * reach)
                continue;
            if (cell.prop == kUnknownProp)
            {
                std::pair<bool, Prop> made;
                if (row)
                    made = row->props[next++];
                else
                    made.first = generator.CellProp(kind, x, z, &made.second);
                if (!made.first)
                {
                    cell.prop = kNoProp;
                    continue;
                }
                if (w.unused.empty())
                {
                    w.unused.push_back(static_cast<uint16_t>(w.props.size()));
                    w.props.emplace_back();
                }
                cell.prop = w.unused.back();
                w.unused.pop_back();
                w.props[cell.prop] = made.second;
            }
            AddShown(w.props[cell.prop]);
        }
    }
    std::vector<Row>().swap(w.rows);
}

// What AddCells will ask the generator for in this row. Changes nothing but the row, so the threads do not meet.
void RetailProps::Impl::GenerateRow(const RetailAutoMesh& from, PropList kind, int32_t row)
{
    Window& w = windows[kind];
    Row& out = w.rows[static_cast<size_t>(row)];
    const float size = PropCellMeters(kind);
    const int32_t half = w.size / 2, x0 = CellOf(buildEye.x, size) - half, z = CellOf(buildEye.z, size) - half + row;
    out.reach.resize(static_cast<size_t>(w.size));
    CellWalk walk(w, x0, z);
    for (int32_t x = x0; x < x0 + w.size; ++x)
    {
        const Cell& cell = walk.Next();
        const bool fresh = cell.x != x || cell.z != z;
        const uint16_t cells = fresh ? ReachOf(from, kind, x, z) : cell.reach;
        out.reach[static_cast<size_t>(x - x0)] = cells;
        const float dist2 = CellDistance2(size, x, z), reach = static_cast<float>(cells) + kListMargin;
        if (cells == 0u || dist2 > reach * reach || (!fresh && cell.prop != kUnknownProp))
            continue;
        out.props.emplace_back();
        out.props.back().first = from.CellProp(kind, x, z, &out.props.back().second);
    }
}

// Generates everything of a new place in several threads. The list itself is put together afterwards by one, in the order
// it always has. False: given up, nothing is kept.
bool RetailProps::Impl::Generate(const std::vector<uint32_t>& lines, int32_t threads)
{
    struct Task
    {
        PropList kind;
        int32_t first, end; // rows, or indices into `missing`
    };
    std::vector<Task> tasks;
    for (const PropList kind : {kPropSmall, kPropLarge, kPropPlace})
    {
        Window& w = windows[kind];
        w.rows.assign(static_cast<size_t>(w.size), Row());
        const int32_t step = static_cast<int32_t>(kTaskMeters / PropCellMeters(kind));
        for (int32_t row = 0; row < w.size; row += step)
            tasks.push_back({kind, row, std::min(row + step, w.size)});
    }
    std::vector<uint32_t> missing;
    for (const uint32_t line : lines)
        if (roads.find(line) == roads.end())
        {
            tasks.push_back({kPropRoad, static_cast<int32_t>(missing.size()), static_cast<int32_t>(missing.size()) + 1});
            missing.push_back(line);
        }
    std::vector<std::vector<Prop>> made(missing.size());

    std::atomic<size_t> next{0u};
    const auto work = [&](const RetailAutoMesh& from) {
        for (size_t i; (i = next++) < tasks.size();)
            for (int32_t at = tasks[i].first; at < tasks[i].end && !giveUp; ++at)
                if (tasks[i].kind == kPropRoad)
                    from.RoadProps(missing[static_cast<size_t>(at)], &made[static_cast<size_t>(at)]);
                else
                    GenerateRow(from, tasks[i].kind, at);
    };
    {
        // The ground keeps what it works on, so every thread has a generator of its own.
        const int32_t others = std::min(threads, kMaxThreads) - 1;
        std::vector<RetailAutoMesh> copies;
        copies.reserve(static_cast<size_t>(others));
        std::unique_ptr<SideThread> beside[kMaxThreads - 1]; // end before their generators
        for (int32_t i = 0; i < others; ++i)
        {
            copies.push_back(generator.ThreadCopy());
            const RetailAutoMesh* const from = &copies.back();
            beside[i].reset(new SideThread("fuelgx_props_side", [&work, from] { work(*from); }));
        }
        work(generator);
    }
    if (giveUp)
    {
        for (Window& w : windows)
            std::vector<Row>().swap(w.rows);
        return false;
    }
    for (size_t i = 0u; i < missing.size(); ++i)
        roads[missing[i]] = std::move(made[i]);
    return true;
}

void RetailProps::Impl::Build()
{
    const uint64_t start = platform::GetProcessTimeMicros();
    list.clear();
    const float reach = generator.LargestReach(kPropRoad);
    std::vector<uint32_t> lines;
    generator.RoadsNear(buildEye.x, buildEye.z, reach + kListMargin, &lines);
    const int32_t threads = jump ? gPropsThreads.get() : 1;
    if (threads > 1 && !Generate(lines, threads))
        return;
    for (const PropList kind : {kPropSmall, kPropLarge, kPropPlace})
        AddCells(kind);

    for (const uint32_t line : lines)
    {
        if (giveUp)
            return;
        const auto known = roads.find(line);
        std::vector<Prop>& props = known != roads.end() ? known->second : roads[line];
        if (known == roads.end())
            generator.RoadProps(line, &props);
        for (const Prop& prop : props)
            AddShown(prop);
    }
    generator.RoadsNear(buildEye.x, buildEye.z, reach + kListMargin + kKeepMeters, &lines);
    for (auto it = roads.begin(); it != roads.end();)
        it = std::binary_search(lines.begin(), lines.end(), it->first) ? std::next(it) : roads.erase(it);
    ListOpenParts(list, buildRace, buildCircles, buildAbsent, &parts, &blocked);
    micros = static_cast<uint32_t>(platform::GetProcessTimeMicros() - start);
}

void RetailProps::Impl::Start(const Vec3f& at, bool toNewPlace)
{
    jump = toNewPlace;
    buildEye = at;
    buildRace = streamer->budget().activeCareerRaceNumber;
    LeaveFar();
    buildCircles = SortedCircles();
    buildAbsent = absent;
    buildTakenCount = takenCount;
    job.Start();
}

// Ends a running job without its list.
void RetailProps::Impl::DropJob()
{
    giveUp = true;
    job.TakeResult(true);
    giveUp = false;
    ahead = false;
    forgotten.insert(forgotten.end(), leaving.begin(), leaving.end());
    leaving.clear();
}

// Only being set down far away empties the ring; then all ground is made anew (0x0057E650, 0x00641680).
void RetailProps::Impl::ForgetCircles(const Vec3f& to)
{
    const float dx = to.x - eye.x, dz = to.z - eye.z;
    if (dx * dx + dz * dz < kPropCirclesEndMeters * kPropCirclesEndMeters)
        return;
    circles.clear();
    absent.clear();
    for (const auto& t : touched)
        forgotten.push_back(t.nodeLinkId);
    touched.clear();
    ++takenCount;
}

// Props that were hit go once the viewer is far from where they are now (0x00531660), and are not in the next list.
void RetailProps::Impl::LeaveFar()
{
    const MovedObjects* const moved = streamer->movedObjects();
    for (size_t i = touched.size(); i-- > 0u;)
    {
        const uint32_t id = touched[i].nodeLinkId;
        const float* const m = touched[i].world.m;
        const MovedObjects::Pose* const pose = moved ? moved->Find(id) : nullptr;
        if (Distance(pose && !pose->gone ? pose->to : Vec3f{m[12], m[13], m[14]}, eye) <= kPropTouchedMeters)
            continue;
        if (!IsAbsent(id))
            absent.insert(std::lower_bound(absent.begin(), absent.end(), id), id);
        leaving.push_back(id);
        touched.erase(touched.begin() + static_cast<ptrdiff_t>(i));
    }
}

std::vector<Vec2f> RetailProps::Impl::SortedCircles() const
{
    std::vector<Vec2f> sorted = circles;
    std::sort(sorted.begin(), sorted.end(), [](const Vec2f& a, const Vec2f& b) { return a.x < b.x; });
    return sorted;
}

Usa1SectorStreamer::PlacedObject RetailProps::Impl::Placed(const Prop& p) const
{
    Usa1SectorStreamer::PlacedObject object;
    object.object = objects[p.kind][p.rule];
    memcpy(object.axes, p.rows, sizeof(object.axes));
    object.position = p.pos;
    object.colour = p.colour;
    return object;
}

void RetailProps::Impl::ListParts(const std::vector<Prop>& props, int32_t race, Usa1SectorStreamer::PlacedList* out, bool order) const
{
    std::vector<Usa1SectorStreamer::PlacedObject> placed;
    placed.reserve(props.size());
    for (const Prop& p : props)
        placed.push_back(Placed(p));
    streamer->ListPlacedParts(placed, race, out, order);
}

// The original asks for each part, not for each prop (0x00778AEB).
void RetailProps::Impl::ListOpenParts(const std::vector<Prop>& props, int32_t race, const std::vector<Vec2f>& sorted,
                                      const std::vector<uint32_t>& without, Usa1SectorStreamer::PlacedList* out, Blocked* in) const
{
    ListParts(props, race, out, false);
    in->draws.clear();
    in->effects.clear();
    in->fires.clear();
    in->cards.clear();
    const auto closed = [&](uint32_t id, const Mat4& at) {
        return InSortedPropCircle(sorted, at.m[12], at.m[14]) || std::binary_search(without.begin(), without.end(), id);
    };
    if (!sorted.empty() || !without.empty())
    {
        const auto split = [](auto* from, auto* to, const auto& is) {
            size_t kept = 0u;
            for (size_t i = 0u; i < from->size(); ++i)
                if (is((*from)[i]))
                    to->push_back((*from)[i]);
                else if (kept++ != i)
                    (*from)[kept - 1u] = (*from)[i];
            from->resize(kept);
        };
        split(&out->draws, &in->draws, [&](const auto& draw) { return closed(draw.nodeLinkId, draw.world); });
        split(&out->cards, &in->cards, [&](const auto& cards) { return closed(cards.nodeLinkId, cards.world); });
        split(&out->effects, &in->effects, [&](const WorldNode& node) { return closed(node.linkId, node.worldMatrix); });
        split(&out->fires, &in->fires, [&](const Vec3f& at) { return InSortedPropCircle(sorted, at.x, at.z); });
    }
    out->draws.reserve(out->draws.size() + 2u * kPropCircles); // for HandOver
    Usa1SectorStreamer::OrderPlacedParts(out);
    out->order.reserve(out->draws.size() + 2u * kPropCircles);
}

// Of the closed parts those stay that are there: a circle only stops new ones. Then what was hit, wherever its ground is.
void RetailProps::Impl::HandOver(Usa1SectorStreamer::PlacedList* now, const Blocked& in)
{
    std::vector<uint32_t> missing;
    const auto wasHit = [&](uint32_t id) {
        return std::any_of(touched.begin(), touched.end(), [&](const auto& t) { return t.nodeLinkId == id; });
    };
    for (const auto& draw : in.draws)
    {
        if (wasHit(draw.nodeLinkId))
            continue;
        if (streamer->PlacedPart(draw.nodeLinkId) && !IsAbsent(draw.nodeLinkId))
            Usa1SectorStreamer::AddPlacedPart(now, draw);
        else
            missing.push_back(draw.nodeLinkId);
    }
    for (const auto& draw : touched)
        if (!Usa1SectorStreamer::FindPlacedPart(*now, draw.nodeLinkId))
            Usa1SectorStreamer::AddPlacedPart(now, draw);
    for (const WorldNode& node : in.effects)
    {
        const auto& before = streamer->placedEffects();
        if (!IsAbsent(node.linkId) &&
            std::any_of(before.begin(), before.end(), [&](const WorldNode& other) { return other.linkId == node.linkId; }))
            now->effects.push_back(node);
        else
            missing.push_back(node.linkId);
    }
    for (const auto& cards : in.cards)
    {
        const auto& before = streamer->placedCards();
        if (!IsAbsent(cards.nodeLinkId) &&
            std::any_of(before.begin(), before.end(), [&](const auto& other) { return other.nodeLinkId == cards.nodeLinkId; }))
            now->cards.push_back(cards);
        else
            missing.push_back(cards.nodeLinkId);
    }
    for (const Vec3f& fire : in.fires)
        if (std::any_of(streamer->placedFires().begin(), streamer->placedFires().end(),
                        [&](const Vec3f& at) { return at.x == fire.x && at.y == fire.y && at.z == fire.z; }))
            now->fires.push_back(fire);
    std::sort(missing.begin(), missing.end());
    absent.swap(missing);
    shown.erase(std::remove_if(shown.begin(), shown.end(),
                               [&](const Prop& p) { return Pays(p) != 0u && !streamer->PlacedObjectStands(*now, Placed(p)); }),
                shown.end());
    now->objects = static_cast<uint32_t>(shown.size());
    streamer->SetPlacedParts(now);
}

// Hands the finished list over.
void RetailProps::Impl::TakeList()
{
    const uint64_t start = platform::GetProcessTimeMicros();
    shown.swap(list);
    if (takenCount != buildTakenCount)
        ListOpenParts(shown, buildRace, SortedCircles(), absent, &parts, &blocked);
    HandOver(&parts, blocked);
    forgotten.insert(forgotten.end(), leaving.begin(), leaving.end());
    leaving.clear();
    takeMicros = static_cast<uint32_t>(platform::GetProcessTimeMicros() - start);
}

RetailProps::RetailProps() = default;
RetailProps::~RetailProps() = default;

bool RetailProps::Init(const std::string& autoMesh, const std::string& roadMesh, const RetailVegetation& world,
                       Usa1SectorStreamer* streamer)
{
    Release();
    if (!streamer || !streamer->IsOpen())
        return false;
    impl_.reset(new Impl());
    Impl& s = *impl_;
    s.streamer = streamer;
    s.generator.LoadRules(autoMesh.data(), autoMesh.size(), roadMesh.data(), roadMesh.size(), [&](const std::string& name) {
        const Usa1SectorStreamer::NamedObject object = streamer->FindNamedObject(name);
        return PropObject{object.radius, object.viewRange};
    });
    s.generator.SetWorld(world);
    if (!s.generator.Ready())
    {
        Release();
        return false;
    }
    for (const PropList kind : {kPropSmall, kPropLarge, kPropPlace, kPropRoad})
        for (const PropRule& rule : s.generator.Rules(kind))
        {
            s.objects[kind].push_back(streamer->FindNamedObject(rule.name).index);
            s.pays[kind].push_back(rule.name == "IT_Fuel01" ? kFuelDrumPays : rule.name == "IT_Fuel02" ? kFuelDrumGroupPays : 0u);
        }
    for (const PropList kind : {kPropSmall, kPropLarge, kPropPlace})
    {
        const float reach = s.generator.LargestReach(kind) + kListMargin;
        s.windows[kind].size = 2 * static_cast<int32_t>(ceilf(reach / PropCellMeters(kind))) + 1;
        s.windows[kind].cells.resize(static_cast<size_t>(s.windows[kind].size) * s.windows[kind].size);
    }
    // Below the plants, which show the lack of time sooner.
    if (!s.job.Open("fuelgx_props", 9, [&s] { s.Build(); }))
    {
        Release();
        return false;
    }
    return true;
}

void RetailProps::Release()
{
    if (impl_)
        impl_->giveUp = true;
    impl_.reset();
}

bool RetailProps::Ready() const { return impl_ != nullptr; }

bool RetailProps::Ahead(const Vec3f& eye)
{
    if (!impl_ || !isfinite(eye.x) || !isfinite(eye.z))
        return false;
    Impl& s = *impl_;
    const float dx = eye.x - s.eye.x, dz = eye.z - s.eye.z, dist2 = dx * dx + dz * dz;
    if (s.ahead ? dist2 < 1.0f && s.buildRace == s.streamer->budget().activeCareerRaceNumber
                : dist2 <= kPropJumpMeters * kPropJumpMeters)
        return s.ahead;
    s.ForgetCircles(eye);
    s.DropJob();
    s.shown.clear();
    Usa1SectorStreamer::PlacedList none;
    s.streamer->SetPlacedParts(&none);
    s.streamer->SetPlacedView(eye, true);
    s.eye = eye;
    s.ahead = true;
    s.Start(eye, true);
    return true;
}

bool RetailProps::Waiting() const { return impl_ && impl_->ahead; }
Vec3f RetailProps::AheadEye() const { return impl_ ? impl_->eye : Vec3f{0.0f, 0.0f, 0.0f}; }
uint32_t RetailProps::ListMicros() const { return impl_ ? impl_->micros : 0u; }
uint32_t RetailProps::TakeMicros() const { return impl_ ? impl_->takeMicros : 0u; }
uint32_t RetailProps::CollectMicros() const { return impl_ ? impl_->collectMicros : 0u; }

void RetailProps::Update(const Vec3f& eye)
{
    if (!impl_ || !isfinite(eye.x) || !isfinite(eye.z))
        return;
    Impl& s = *impl_;
    s.takeMicros = 0u;
    const float jx = eye.x - s.eye.x, jz = eye.z - s.eye.z;
    const bool far = jx * jx + jz * jz > kPropJumpMeters * kPropJumpMeters;
    s.ForgetCircles(eye);
    const bool arrives = s.ahead && !far && s.buildRace == s.streamer->budget().activeCareerRaceNumber;
    const bool jump = far || (s.ahead && !arrives);
    s.eye = eye;
    if (jump)
        s.DropJob();
    else if (s.job.TakeResult(arrives))
        s.TakeList();
    s.ahead = false;
    if (!s.job.Busy() && !arrives)
    {
        s.Start(eye, jump);
        if (jump && s.job.TakeResult(true))
            s.TakeList();
    }
    s.streamer->SetPlacedView(eye, jump || arrives);
}

FuelDrumsTaken RetailProps::CollectBarrels(const Vec3f& car, float nose, std::vector<uint32_t>* nodes)
{
    FuelDrumsTaken out;
    if (!impl_)
        return out;
    Impl& s = *impl_;
    const float reach = std::max(kFuelBarrelCollectRadiusMeters, nose + kFuelBarrelSolidMeters);
    const auto near = [](const Vec3f& a, const Vec3f& b, float metres) {
        const float dx = a.x - b.x, dz = a.z - b.z;
        return dx * dx + dz * dz <= metres * metres;
    };
    std::vector<Prop> gone;
    for (const uint32_t pays : {kFuelDrumGroupPays, kFuelDrumPays})
        for (const Prop& p : s.shown)
        {
            if (s.Pays(p) != pays)
                continue;
            const bool along = pays == kFuelDrumPays && std::any_of(gone.begin(), gone.end(), [&](const Prop& group) {
                                   return s.Pays(group) == kFuelDrumGroupPays && near(p.pos, group.pos, kFuelDrumGroupMeters);
                               });
            if (!along && (!near(p.pos, car, reach) || fabsf(p.pos.y - car.y) > 3.5f))
                continue;
            gone.push_back(p);
            if (along)
                continue;
            out.fuel += pays;
            out.drums += pays == kFuelDrumGroupPays ? kFuelDrumsOfGroup : 1u;
        }
    if (!gone.empty())
    {
        const uint64_t start = platform::GetProcessTimeMicros();
        for (const Prop& p : gone)
            AddPropCircle(&s.circles, p.pos.x, p.pos.z);
        ++s.takenCount;
        const int32_t race = s.streamer->budget().activeCareerRaceNumber;
        Usa1SectorStreamer::PlacedList now; // the job may be busy with the other one
        s.ListParts(gone, race, &now);
        for (const auto& draw : now.draws)
        {
            const uint32_t id = draw.nodeLinkId;
            nodes->push_back(id);
            s.touched.erase(std::remove_if(s.touched.begin(), s.touched.end(), [&](const auto& t) { return t.nodeLinkId == id; }),
                            s.touched.end());
            if (!s.IsAbsent(id))
                s.absent.insert(std::lower_bound(s.absent.begin(), s.absent.end(), id), id);
        }
        Impl::Blocked in;
        s.ListOpenParts(s.shown, race, s.SortedCircles(), s.absent, &now, &in);
        s.HandOver(&now, in);
        s.collectMicros = static_cast<uint32_t>(platform::GetProcessTimeMicros() - start);
    }
    return out;
}

void RetailProps::Hit(const std::vector<LooseTouch>& touches)
{
    if (!impl_)
        return;
    Impl& s = *impl_;
    for (const LooseTouch& touch : touches)
    {
        AddPropCircle(&s.circles, touch.at.x, touch.at.z);
        const auto* const draw = s.streamer->PlacedPart(touch.node); // null: of the map
        if (draw && std::none_of(s.touched.begin(), s.touched.end(), [&](const auto& t) { return t.nodeLinkId == touch.node; }))
            s.touched.push_back(*draw);
    }
}

const std::vector<uint32_t>& RetailProps::Forgotten()
{
    static const std::vector<uint32_t> none;
    if (!impl_)
        return none;
    impl_->told.clear();
    impl_->told.swap(impl_->forgotten);
    return impl_->told;
}

const std::vector<Prop>& RetailProps::Props() const
{
    static const std::vector<Prop> none;
    return impl_ ? impl_->shown : none;
}

const RetailAutoMesh& RetailProps::Generator() const { return impl_->generator; }

} // namespace fuelgx
