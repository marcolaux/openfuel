// Where the vertices of the ground tiles lie and which tiles give way when the buffer is full. Knows no renderer
// (tests/retail_ground_test.cpp).
//
// No visible place is ever without a tile: the tiles drawn in the last frame never give way, and TileSelection lets them
// stand in, however many levels finer they are, until the tiles that belong there have room.
#pragma once

#include <algorithm>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

#include "key_table.h"
#include "retail_ground_select.h"

namespace fuelgx
{
namespace retail_ground
{

constexpr float kLookAheadSeconds = 1.5f;
constexpr float kFarMargin = 200.0f;  // tiles are generated this far beyond the far distance, before they come into view
constexpr uint32_t kFullPause = 30u;  // frames without new tiles for later after one found no room
constexpr uint32_t kReserve = 2600u;  // vertices only tiles that close a hole or free others may take: more than any has

// First-fit allocator of a vertex buffer. Ranges are reused once the GPU can no longer read them.
class VertexRanges
{
public:
    void Reset(uint32_t capacity, uint32_t framesInFlight)
    {
        m_free.assign(1u, {0u, capacity});
        m_retired.clear();
        m_framesInFlight = framesInFlight;
    }
    // The tiles with near materials, which need many texture sets, fill the buffer from the front and the others from the
    // back, so that the vertices of one set are rarely further apart than a draw reaches.
    bool Allocate(uint32_t count, bool front, uint32_t* first)
    {
        for (size_t n = 0; n < m_free.size(); ++n)
        {
            const size_t i = front ? n : m_free.size() - 1u - n;
            Range& range = m_free[i];
            if (range.count < count)
                continue;
            *first = front ? range.first : range.first + range.count - count;
            range.first += front ? count : 0u;
            range.count -= count;
            if (range.count == 0u)
                m_free.erase(m_free.begin() + static_cast<ptrdiff_t>(i));
            return true;
        }
        return false;
    }
    void Free(uint32_t first, uint32_t count, uint32_t frame) { m_retired.push_back({{first, count}, frame}); }
    void Recycle(uint32_t frame, bool gpuIdle)
    {
        size_t n = 0;
        while (n < m_retired.size() && (gpuIdle || frame - m_retired[n].frame > m_framesInFlight))
            Insert(&m_free, m_retired[n++].range);
        m_retired.erase(m_retired.begin(), m_retired.begin() + static_cast<ptrdiff_t>(n));
    }
    // Whether Allocate succeeds once the GPU is done with everything freed so far, with room for `reserve` left.
    bool FitsLater(uint32_t count, uint32_t reserve) const
    {
        std::vector<Range> all = m_free;
        for (const Retired& r : m_retired)
            Insert(&all, r.range);
        uint32_t largest = 0u, second = 0u;
        for (const Range& r : all)
        {
            second = std::max(second, std::min(largest, r.count));
            largest = std::max(largest, r.count);
        }
        return largest >= count + reserve || (second >= std::min(count, reserve) && largest >= std::max(count, reserve));
    }

private:
    struct Range { uint32_t first, count; };
    struct Retired { Range range; uint32_t frame; };
    static void Insert(std::vector<Range>* ranges, Range r)
    {
        std::vector<Range>& v = *ranges;
        size_t i = 0;
        while (i < v.size() && v[i].first < r.first)
            ++i;
        v.insert(v.begin() + static_cast<ptrdiff_t>(i), r);
        if (i + 1u < v.size() && v[i].first + v[i].count == v[i + 1u].first)
        {
            v[i].count += v[i + 1u].count;
            v.erase(v.begin() + static_cast<ptrdiff_t>(i + 1u));
        }
        if (i > 0u && v[i - 1u].first + v[i - 1u].count == v[i].first)
        {
            v[i - 1u].count += v[i].count;
            v.erase(v.begin() + static_cast<ptrdiff_t>(i));
        }
    }
    std::vector<Range> m_free;
    std::vector<Retired> m_retired;
    uint32_t m_framesInFlight = 0u;
};

enum class TileUse : uint8_t
{
    None,
    Ahead,   // where the viewer will be soon
    Cube,    // the reflection cube
    Waiting, // for the view, once its neighbours are ready
    Drawn,   // the view
};

struct StoredTile
{
    TileKey key = {};
    uint32_t firstVertex = 0, vertexCount = 0;
    uint32_t lastUsed = 0;
    TileUse use = TileUse::None; // the highest one in the frame `lastUsed`
};

// `Tile` derives from StoredTile.
template <typename Tile> class TileStore
{
public:
    enum class Room
    {
        Yes,
        Later, // tiles gave way, the GPU still reads them
        No,
    };

    uint32_t frame = 0;
    // How tiles are found: 1 = KeyTable, 0 = the map, 2 = both, differences are counted in `foundWrong`, 3 = as 2 with a wrong answer.
    int lookup = 1;
    mutable uint32_t foundWrong = 0u;
    VertexRanges ranges;
    TileSelection now, ahead, cube;
    std::vector<TileSelection::Request> wanted; // the most urgent first

    size_t Size() const { return m_tiles.size(); }
    uint32_t Vertices() const { return m_vertices; }
    Tile* Find(const TileKey& key) const
    {
        if (lookup == 1)
            return m_tileAt.Find(MapKey(key));
        const auto it = m_tiles.find(MapKey(key));
        Tile* const found = it != m_tiles.end() ? it->second.get() : nullptr;
        if (lookup > 1)
            foundWrong += m_tileAt.Find(MapKey(key)) != (lookup == 3 ? nullptr : found) ? 1u : 0u;
        return found;
    }
    bool Finer(const TileKey& key) const
    {
        if (lookup == 1)
            return m_finerAt.Find(MapKey(key)) != nullptr;
        const bool found = m_finer.find(MapKey(key)) != m_finer.end();
        if (lookup > 1)
            foundWrong += (m_finerAt.Find(MapKey(key)) != nullptr) != found ? 1u : 0u;
        return found;
    }

    // The tiles of the view, and those to generate for now and for the place the viewer reaches soon.
    void Select(float x, float z, float velocityX, float velocityZ, float farDistance, uint32_t minLevel,
                uint32_t splitPercent)
    {
        const auto ready = [this](const TileKey& key) { return Find(key) != nullptr; };
        const auto finer = [this](const TileKey& key) { return Finer(key); };
        const bool tight = frame < m_tightUntil;
        const auto sooner = [tight](const TileSelection::Request& a, const TileSelection::Request& b)
        {
            const int32_t ra = a.open ? 0 : tight && a.frees ? 1 : 2, rb = b.open ? 0 : tight && b.frees ? 1 : 2;
            return ra != rb ? ra < rb : a.distance < b.distance;
        };
        m_x = x;
        m_z = z;
        now.margin = ahead.margin = kFarMargin;
        now.Run(x, z, farDistance, ready, kTileLevels - 1u, 0.0f, minLevel, minLevel > 0u, splitPercent, finer);
        std::sort(now.missing.begin(), now.missing.end(), sooner);
        wanted.assign(now.missing.begin(), now.missing.end());
        ahead.drawn.clear();
        ahead.missing.clear();
        ahead.waiting.clear();
        if (velocityX * velocityX + velocityZ * velocityZ > 1.0f)
        {
            ahead.Run(x + velocityX * kLookAheadSeconds, z + velocityZ * kLookAheadSeconds, farDistance, ready,
                      kTileLevels - 1u, 0.0f, minLevel, minLevel > 0u, splitPercent, finer);
            std::sort(ahead.missing.begin(), ahead.missing.end(), sooner);
            if (!Paused())
                wanted.insert(wanted.end(), ahead.missing.begin(), ahead.missing.end());
        }
        Use(now.drawn, TileUse::Drawn);
        Use(now.waiting, TileUse::Waiting);
        Use(ahead.drawn, TileUse::Ahead);
        Use(ahead.waiting, TileUse::Ahead);
    }
    void SelectCube(float x, float z, float farDistance, float split)
    {
        cube.Run(x, z, farDistance, [this](const TileKey& key) { return Find(key) != nullptr; }, kTileLevels - 1u, split,
                 0u, false, 100u, [this](const TileKey& key) { return Finer(key); });
        Use(cube.drawn, TileUse::Cube);
        Use(cube.waiting, TileUse::Cube);
        wanted.clear();
        if (!Paused())
            wanted.assign(cube.missing.begin(), cube.missing.end());
    }
    // 'complete': whether a cube without ground counts as finished.
    void SkipCube(bool complete)
    {
        cube.drawn.clear();
        cube.missing.clear();
        cube.waiting.clear();
        cube.complete = complete;
        wanted.clear();
    }

    // What a generated tile was wanted for in the last selection.
    TileUse UseOf(const TileKey& key) const
    {
        const auto in = [&key](const TileSelection& s)
        {
            return std::any_of(s.missing.begin(), s.missing.end(),
                               [&key](const TileSelection::Request& r) { return r.key == key; });
        };
        return in(now) ? TileUse::Drawn : in(cube) ? TileUse::Cube : in(ahead) ? TileUse::Ahead : TileUse::None;
    }

    // Room for a generated tile. If there is none, tiles give way: first those out of use, the oldest first; for a tile of
    // the view then also those for later, those of the reflection cube and farther ones that still wait for neighbours. So
    // the nearest missing tile always comes next. A tile drawn in the last frame never gives way.
    Room Place(const TileKey& key, uint32_t count, TileUse use, bool gpuIdle, uint32_t* first)
    {
        const auto request = std::find_if(now.missing.begin(), now.missing.end(),
                                          [&key](const TileSelection::Request& r) { return r.key == key; });
        const bool vital = request != now.missing.end() && (request->open || request->frees);
        const uint32_t reserve = vital ? 0u : kReserve;
        if (!ranges.FitsLater(count, reserve))
        {
            struct Candidate
            {
                TileUse use;
                float rank;
                uint64_t key;
            };
            m_tightUntil = frame + kFullPause;
            const float distance = TileSelection::Distance(key, m_x, m_z);
            std::vector<Candidate> candidates;
            for (const auto& [id, t] : m_tiles)
            {
                const uint32_t age = frame - t->lastUsed;
                const TileUse current = age < 2u ? t->use : TileUse::None;
                const float away = TileSelection::Distance(t->key, m_x, m_z);
                if (current == TileUse::None)
                    candidates.push_back({current, static_cast<float>(age), id});
                else if (use == TileUse::Drawn && current != TileUse::Drawn &&
                         (current != TileUse::Waiting || vital || away > distance))
                    candidates.push_back({current, away, id});
            }
            std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b)
                      { return a.use != b.use ? a.use < b.use : a.rank != b.rank ? a.rank > b.rank : a.key < b.key; });
            bool fits = false;
            for (size_t i = 0; i < candidates.size() && !fits; ++i)
            {
                Remove(m_tiles.find(candidates[i].key));
                fits = ranges.FitsLater(count, reserve);
            }
            if (!fits)
            {
                m_fullUntil = frame + kFullPause;
                return Room::No;
            }
        }
        if (gpuIdle)
            ranges.Recycle(frame, true);
        return ranges.Allocate(count, key.level <= 1u, first) ? Room::Yes : Room::Later;
    }
    // `use`: see UseOf.
    void Add(std::unique_ptr<Tile> tile, TileUse use)
    {
        tile->lastUsed = frame;
        tile->use = use;
        m_vertices += tile->vertexCount;
        for (TileKey k = Parent(tile->key); k.level < kTileLevels; k = Parent(k))
        {
            uint32_t& count = m_finer[MapKey(k)]; // stays where it is until it is erased
            if (++count == 1u)
                m_finerAt.Set(MapKey(k), &count);
        }
        const uint64_t id = MapKey(tile->key);
        m_tileAt.Set(id, tile.get());
        m_tiles[id] = std::move(tile);
    }
    void Evict(uint32_t unusedFrames, bool gpuIdle)
    {
        for (auto it = m_tiles.begin(); it != m_tiles.end();)
            it = frame - it->second->lastUsed < unusedFrames ? std::next(it) : Remove(it);
        ranges.Recycle(frame, gpuIdle);
    }
    template <typename Fn> void ForEach(Fn&& fn) const
    {
        for (const auto& entry : m_tiles)
            fn(*entry.second);
    }

private:
    using Map = std::unordered_map<uint64_t, std::unique_ptr<Tile>>;
    Map m_tiles;
    std::unordered_map<uint64_t, uint32_t> m_finer; // number of tiles anywhere below
    KeyTable<Tile> m_tileAt;                        // the same as m_tiles and m_finer, found faster
    KeyTable<uint32_t> m_finerAt;
    uint32_t m_vertices = 0u;
    uint32_t m_fullUntil = 0u, m_tightUntil = 0u;
    float m_x = 0.0f, m_z = 0.0f; // the viewer

    static uint64_t MapKey(const TileKey& k)
    {
        return (static_cast<uint64_t>(k.level) << 56) |
               (static_cast<uint64_t>(static_cast<uint32_t>(k.x) & 0xFFFFFFFu) << 28) |
               (static_cast<uint32_t>(k.z) & 0xFFFFFFFu);
    }
    static TileKey Parent(const TileKey& k) { return {k.x >> 1, k.z >> 1, k.level + 1u}; }
    bool Paused() const { return frame < m_fullUntil; }

    void Use(const std::vector<TileKey>& keys, TileUse use)
    {
        for (const TileKey& key : keys)
        {
            Tile& t = *Find(key);
            t.use = t.lastUsed == frame ? std::max(t.use, use) : use;
            t.lastUsed = frame;
        }
    }
    typename Map::iterator Remove(typename Map::iterator it)
    {
        const Tile& t = *it->second;
        ranges.Free(t.firstVertex, t.vertexCount, frame);
        m_vertices -= t.vertexCount;
        for (TileKey k = Parent(t.key); k.level < kTileLevels; k = Parent(k))
        {
            const auto finer = m_finer.find(MapKey(k));
            if (--finer->second == 0u)
            {
                m_finerAt.Erase(MapKey(k));
                m_finer.erase(finer);
            }
        }
        m_tileAt.Erase(MapKey(t.key));
        return m_tiles.erase(it);
    }
};

} // namespace retail_ground
} // namespace fuelgx
