#include "fuelgx/gps_route.h"

#include <algorithm>
#include <cmath>

namespace fuelgx
{
namespace
{
constexpr size_t kMostEntries = 6000u;  // about 200 KiB while a search runs
constexpr float kRoadReach = 4000.0f;   // from the vehicle or the objective to a road (0x004A253B)
constexpr float kOffRoute = 60.0f;      // further from the route than this: search again
constexpr float kSearchEvery = 2.0f;    // seconds, at least
constexpr uint32_t kPiecesPerFrame = 32u;
constexpr uint32_t kNone = 0xFFFFFFFFu;
// A race, or a vehicle off the route (0x004A2250)
constexpr float kRouteBeyond = 1500.0f; // the track shown past the next gate
constexpr float kOnRoute = 10.0f;       // closer than this: on the route
constexpr float kWindow = 100.0f;       // the place on the route is looked for so far back and ahead ...
constexpr float kLost = 30.0f;          // ... and up to the next gate when it is further away than this (0x00628824)
constexpr float kLookEvery = 0.5f, kRejoinEvery = 0.2f; // seconds
constexpr float kDetourRoad = 50.0f;    // a road this close may lead to the gate (0x004A2A5A)

float Apart(RouteVec a, RouteVec b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z)); }

float Length(const std::vector<RouteVec>& p)
{
    float total = 0.0f;
    for (size_t i = 1u; i < p.size(); ++i)
        total += Apart(p[i - 1u], p[i]);
    return total;
}

// The nearest point of segment a-b to p.
RouteVec Project(RouteVec p, RouteVec a, RouteVec b)
{
    const float ex = b.x - a.x, ez = b.z - a.z, sq = ex * ex + ez * ez;
    const float t = sq > 0.0f ? std::min(1.0f, std::max(0.0f, ((p.x - a.x) * ex + (p.z - a.z) * ez) / sq)) : 0.0f;
    return {a.x + ex * t, a.z + ez * t};
}

RouteVec Lerp(RouteVec a, RouteVec b, float t) { return {a.x + (b.x - a.x) * t, a.z + (b.z - a.z) * t}; }

// The point `metres` along `p`; its last one beyond the end.
RouteVec Along(const std::vector<RouteVec>& p, float metres)
{
    for (size_t i = 1u; i < p.size(); ++i)
    {
        const float length = Apart(p[i - 1u], p[i]);
        if (metres <= length)
            return length > 0.0f ? Lerp(p[i - 1u], p[i], std::max(0.0f, metres) / length) : p[i];
        metres -= length;
    }
    return p.back();
}

// The nearest point of the segments [from, to) of `p`. Returns its distance.
float NearestOn(const std::vector<RouteVec>& p, size_t from, size_t to, RouteVec at, size_t* segment, RouteVec* on)
{
    float best = 1.0e30f;
    for (size_t i = from; i < to && i + 1u < p.size(); ++i)
    {
        const RouteVec q = Project(at, p[i], p[i + 1u]);
        const float d = Apart(at, q);
        if (d < best)
        {
            best = d;
            *segment = i;
            *on = q;
        }
    }
    return best;
}
} // namespace

void RouteSearch::Release()
{
    std::unordered_map<uint32_t, Entry>().swap(entries_);
    std::vector<Open>().swap(open_);
    std::vector<RouteVec>().swap(scratch_);
}

void RouteSearch::Push(uint32_t key, float cost, uint32_t parent, RouteVec exit)
{
    const auto it = entries_.find(key);
    if (it != entries_.end() && (it->second.closed || it->second.cost <= cost))
        return;
    entries_[key] = {cost, parent, false};
    open_.push_back({cost + Apart(exit, to_), key});
    std::push_heap(open_.begin(), open_.end(), [](const Open& a, const Open& b) { return a.estimate > b.estimate; });
}

void RouteSearch::Start(const RouteRoads& roads, RouteVec from, RouteVec to, float reach)
{
    Release();
    route_.clear();
    found_ = false;
    from_ = from;
    to_ = to;
    state_ = State::Searching;
    bestKey_ = kNone;
    bestLeft_ = Apart(from, to);
    if (!roads.Nearest(from, reach, &fromLine_, &fromSegment_, &fromOn_) ||
        !roads.Nearest(to, reach, &toLine_, &toSegment_, &toOn_) || bestLeft_ < 40.0f)
    {
        Finish(roads, kNone, false);
        return;
    }
    if (fromLine_ == toLine_)
    { // along the one piece
        route_.push_back(from_);
        route_.push_back(fromOn_);
        roads.Points(fromLine_, &scratch_);
        if (fromSegment_ <= toSegment_)
            for (size_t i = fromSegment_ + 1u; i <= toSegment_ && i < scratch_.size(); ++i)
                route_.push_back(scratch_[i]);
        else
            for (size_t i = fromSegment_; i > toSegment_; --i)
                route_.push_back(scratch_[i]);
        route_.push_back(toOn_);
        route_.push_back(to_);
        state_ = State::Done;
        found_ = true;
        Release();
        return;
    }
    // Out of the first piece, towards either end: an entry "at the other end" without a parent.
    roads.Points(fromLine_, &scratch_);
    if (scratch_.size() < 2u || fromSegment_ + 1u >= scratch_.size())
    {
        Finish(roads, kNone, false);
        return;
    }
    for (uint32_t toLast = 0u; toLast < 2u; ++toLast)
    {
        float cost = 0.0f;
        RouteVec at = fromOn_;
        if (toLast)
            for (size_t i = fromSegment_ + 1u; i < scratch_.size(); ++i)
                cost += Apart(at, scratch_[i]), at = scratch_[i];
        else
            for (size_t i = fromSegment_ + 1u; i-- > 0u;)
                cost += Apart(at, scratch_[i]), at = scratch_[i];
        Push(fromLine_ * 2u + (toLast ? 0u : 1u), cost, kNone, at);
        // (Its cost already counts the way through it.)
    }
}

RouteSearch::State RouteSearch::Step(const RouteRoads& roads, uint32_t pieces)
{
    if (state_ != State::Searching)
        return state_;
    const auto later = [](const Open& a, const Open& b) { return a.estimate > b.estimate; };
    while (pieces > 0u)
    {
        if (open_.empty() || entries_.size() >= kMostEntries)
        {
            Finish(roads, bestKey_, false);
            break;
        }
        std::pop_heap(open_.begin(), open_.end(), later);
        const uint32_t key = open_.back().key;
        open_.pop_back();
        Entry& entry = entries_[key];
        if (entry.closed)
            continue;
        entry.closed = true;
        --pieces;
        const uint32_t line = key / 2u;
        const bool enteredAtLast = (key & 1u) != 0u;
        const bool first = entry.parent == kNone;
        const float cost = entry.cost;
        if (line == toLine_ && !first)
        {
            Finish(roads, key, true);
            break;
        }
        roads.Points(line, &scratch_);
        if (scratch_.size() < 2u)
            continue;
        const RouteVec exit = enteredAtLast ? scratch_.front() : scratch_.back();
        // The first piece was paid for on the way in.
        const float atExit = first ? cost : cost + Length(scratch_);
        if (Apart(exit, to_) < bestLeft_)
        {
            bestLeft_ = Apart(exit, to_);
            bestKey_ = key;
        }
        roads.AtEnd(line, !enteredAtLast, &near_);
        for (uint32_t next : near_)
        {
            roads.Points(next, &scratch_);
            if (scratch_.size() < 2u)
                continue;
            const bool atLast = Apart(scratch_.back(), exit) < Apart(scratch_.front(), exit);
            Push(next * 2u + (atLast ? 1u : 0u), atExit, key, atLast ? scratch_.back() : scratch_.front());
        }
    }
    return state_;
}

void RouteSearch::Finish(const RouteRoads& roads, uint32_t lastKey, bool found)
{
    std::vector<uint32_t> chain;
    for (uint32_t key = lastKey; key != kNone && chain.size() < entries_.size();)
    {
        chain.push_back(key);
        const auto it = entries_.find(key);
        key = it == entries_.end() ? kNone : it->second.parent;
    }
    route_.clear();
    route_.push_back(from_);
    if (!chain.empty())
    {
        std::reverse(chain.begin(), chain.end());
        route_.push_back(fromOn_);
    }
    for (size_t n = 0u; n < chain.size(); ++n)
    {
        const uint32_t line = chain[n] / 2u;
        const bool enteredAtLast = (chain[n] & 1u) != 0u;
        std::vector<RouteVec> p;
        roads.Points(line, &p);
        if (p.size() < 2u)
            continue;
        // The indices driven, in order.
        const bool backwards = enteredAtLast;
        size_t begin = backwards ? p.size() - 1u : 0u;
        size_t end = backwards ? 0u : p.size() - 1u;
        if (n == 0u)
            begin = backwards ? fromSegment_ : fromSegment_ + 1u;
        const bool last = found && n + 1u == chain.size();
        if (last)
            end = backwards ? toSegment_ + 1u : toSegment_;
        for (size_t i = begin; backwards ? i + 1u > end : i <= end; backwards ? --i : ++i)
        {
            if (i >= p.size())
                break;
            route_.push_back(p[i]);
            if (backwards && i == 0u)
                break;
        }
    }
    if (found)
        route_.push_back(toOn_);
    route_.push_back(to_);
    state_ = State::Done;
    found_ = found;
    Release();
}

void GpsGuide::Clear()
{
    if (active_)
        *this = GpsGuide();
}

// The leg to the next gate and what follows it, as the route.
void GpsGuide::TakeTrack(const RouteTrack& track, const RouteTrackPlace& place)
{
    track_ = track.points;
    trackCount_ = track.count;
    gate_ = place.nextGate;
    lap_ = place.lap;
    curves_ = track.curves;
    route_.clear();
    detour_.clear();
    search_ = RouteSearch();
    passed_ = end_ = 0u;
    if (track.gateCount == 0u || track.count < 2u)
        return;
    const auto add = [&](size_t from, size_t to) { // points [from, to]
        for (size_t i = from; i <= to && i < track.count; ++i)
            route_.push_back({track.points[i].x, track.points[i].z});
    };
    const size_t last = track.gateCount - 1u;
    size_t gate = std::min<size_t>(place.nextGate, last);
    uint32_t lap = std::max(1u, place.lap);
    if (gate > 0u)
        add(track.gates[gate - 1u], track.gates[gate]);
    else if (lap > 1u && track.closed)
        add(track.gates[last], track.count - 1u);
    else
        add(0u, track.gates[0]);
    if (route_.size() < 2u)
        route_.insert(route_.begin(), {track.points[0].x, track.points[0].z});
    end_ = route_.size() - 1u;
    target_ = route_.back();
    // The legs after it, over the end of a lap too
    for (float beyond = 0.0f; beyond < kRouteBeyond;)
    {
        size_t from = track.gates[gate], to;
        if (gate < last)
        {
            to = track.gates[++gate];
        }
        else if (lap < place.laps && track.closed)
        {
            to = track.count - 1u;
            gate = 0u;
            ++lap;
        }
        else
        {
            break;
        }
        for (size_t i = from + 1u; i <= to && beyond < kRouteBeyond; ++i)
        {
            const RouteVec p = {track.points[i].x, track.points[i].z};
            beyond += Apart(route_.back(), p);
            route_.push_back(p);
        }
        if (to <= from) // gates on one spot
            beyond += 1.0f;
    }
}

// Where a vehicle off the route is led back to it: the point of the way to the next gate that shortens the way the
// most and can be reached, else the nearest point (0x004A2D78).
RouteVec GpsGuide::Rejoin(const RouteRoads* roads, RouteVec vehicle, RouteVec on, size_t* segment) const
{
    struct Choice
    {
        float score;
        RouteVec at;
        size_t segment;
    };
    constexpr size_t kChoices = 30u, kTried = 4u;
    Choice choices[kChoices];
    const float step = std::min(100.0f, std::max(10.0f, off_ * 0.25f));
    size_t count = 0u, i = *segment;
    RouteVec at = on;
    for (float left = 0.0f; count < kChoices; left = step)
    {
        // `left` metres on, not past the gate
        while (i < end_ && left > Apart(at, route_[i + 1u]))
        {
            left -= Apart(at, route_[i + 1u]);
            at = route_[++i];
        }
        const bool gate = i >= end_;
        if (!gate && left > 0.0f)
            at = Lerp(at, route_[i + 1u], left / Apart(at, route_[i + 1u]));
        choices[count] = {Apart(vehicle, at) - static_cast<float>(count) * step * 0.5f, at, i};
        ++count;
        if (gate)
            break;
    }
    std::sort(choices, choices + count, [](const Choice& a, const Choice& b) { return a.score < b.score; });
    for (size_t k = 0u; k < std::min(count, kTried); ++k)
        if (!roads || roads->Passable(vehicle, choices[k].at))
        {
            *segment = choices[k].segment;
            return choices[k].at;
        }
    return on;
}

// Off the track but on a road that leads to the gate without going far round: that road (0x004A2A03 to 0x004A2CC1).
bool GpsGuide::FollowDetour(const RouteRoads* roads, RouteVec vehicle, RouteVec on)
{
    uint32_t line = 0u, piece = 0u;
    RouteVec road;
    if (roads && search_.state() == RouteSearch::State::Idle && sinceSearch_ >= kSearchEvery)
    {
        sinceSearch_ = 0.0f;
        if (roads->Nearest(vehicle, std::min(kDetourRoad, off_ + 5.0f), &line, &piece, &road))
            search_.Start(*roads, vehicle, target_);
        else
            detour_.clear();
    }
    if (roads && search_.state() != RouteSearch::State::Idle &&
        search_.Step(*roads, kPiecesPerFrame) == RouteSearch::State::Done)
    {
        detour_.clear();
        if (search_.Found() && Length(search_.Route()) <= 1.2f * Apart(on, target_) + 1.5f * off_)
            detour_.swap(search_.Route());
        search_ = RouteSearch();
    }
    if (detour_.empty())
        return false;
    size_t at = 0u;
    if (NearestOn(detour_, 0u, detour_.size(), vehicle, &at, &road) > kLost)
    {
        detour_.clear();
        return false;
    }
    if (Apart(vehicle, road) > 4.0f)
        ahead_.push_back(road);
    ahead_.insert(ahead_.end(), detour_.begin() + static_cast<ptrdiff_t>(at + 1u), detour_.end());
    ahead_.insert(ahead_.end(), route_.begin() + static_cast<ptrdiff_t>(end_ + 1u), route_.end());
    return true;
}

void GpsGuide::Follow(const RouteRoads* roads, RouteVec vehicle, float dt)
{
    ahead_.clear();
    ahead_.push_back(vehicle);
    off_ = 0.0f;
    if (route_.size() < 2u)
    {
        ahead_.push_back(target_);
        return;
    }
    // The place on the route moves with the vehicle: a loop or a crossing does not make it jump ahead.
    size_t from = passed_, to = passed_ + 1u;
    for (float back = 0.0f; from > 0u && back < kWindow; --from)
        back += Apart(route_[from], route_[from - 1u]);
    for (float on = 0.0f; to < end_ && on < kWindow; ++to)
        on += Apart(route_[to], route_[to + 1u]);
    RouteVec on = route_[passed_];
    off_ = NearestOn(route_, from, std::min(to, end_), vehicle, &passed_, &on);
    sinceLook_ += dt;
    if (look_ || (off_ > kLost && sinceLook_ >= kLookEvery))
    { // put back, a bend cut short, or the first time
        look_ = false;
        sinceLook_ = 0.0f;
        size_t at = passed_;
        RouteVec there = on;
        const float d = NearestOn(route_, 0u, end_, vehicle, &at, &there);
        if (d < off_)
            off_ = d, passed_ = at, on = there;
    }
    size_t segment = passed_;
    sinceRejoin_ += dt;
    if (off_ > kOnRoute)
    {
        if (race_ && passed_ + 1u >= end_ && Apart(on, route_[end_]) < 1.0f)
        { // beside or behind a gate not driven through: back to it
            ahead_.push_back(route_[end_]);
            return;
        }
        if (race_ && !curves_ && FollowDetour(roads, vehicle, on))
            return;
        if (!curves_)
        {
            if (sinceRejoin_ >= kRejoinEvery || rejoinSegment_ < passed_)
            {
                sinceRejoin_ = 0.0f;
                rejoinSegment_ = passed_;
                rejoin_ = Rejoin(roads, vehicle, on, &rejoinSegment_);
            }
            on = rejoin_;
            segment = rejoinSegment_;
        }
    }
    else
    {
        sinceRejoin_ = kRejoinEvery; // chosen anew when it leaves again
        detour_.clear();
    }
    if (Apart(vehicle, on) > 4.0f)
        ahead_.push_back(on);
    ahead_.insert(ahead_.end(), route_.begin() + static_cast<ptrdiff_t>(segment + 1u), route_.end());
}

void GpsGuide::Update(const RouteRoads* roads, RouteVec vehicle, RouteVec target, float dt)
{
    if (race_)
        Clear();
    const bool moved = !active_ || Apart(target, target_) > 5.0f;
    target_ = target;
    active_ = true;
    sinceSearch_ += dt;
    bool again = moved;
    if (!again && search_.state() != RouteSearch::State::Searching && sinceSearch_ >= kSearchEvery)
        again = off_ > kOffRoute;
    if (moved)
    { // the old way leads elsewhere
        route_.clear();
        passed_ = end_ = 0u;
    }
    if (again && roads)
    {
        search_.Start(*roads, vehicle, target, kRoadReach);
        sinceSearch_ = 0.0f;
    }
    if (roads && search_.state() != RouteSearch::State::Idle)
    {
        if (search_.Step(*roads, kPiecesPerFrame) == RouteSearch::State::Done)
        {
            route_.swap(search_.Route());
            search_ = RouteSearch();
            passed_ = 0u;
            end_ = route_.size() - 1u;
            sinceRejoin_ = kRejoinEvery;
        }
    }
    Follow(roads, vehicle, dt);
}

void GpsGuide::UpdateRace(const RouteRoads* roads, RouteVec vehicle, const RouteTrack& track, const RouteTrackPlace& place,
                          float dt)
{
    const Vec3f* gate = nullptr;
    if (track.gateCount > 0u)
        gate = &track.points[track.gates[std::min<size_t>(place.nextGate, track.gateCount - 1u)]];
    const bool same = active_ && race_ && track_ == track.points && trackCount_ == track.count;
    const bool other = !same || (gate && gate_ == place.nextGate && Apart(target_, {gate->x, gate->z}) > 1.0f); // another race
    if (other)
    {
        Clear();
        sinceSearch_ = kSearchEvery;
    }
    active_ = race_ = true;
    if (other || gate_ != place.nextGate || lap_ != place.lap)
    {
        look_ = other || place.nextGate == 0u; // a gate that was driven through is where the next leg begins
        TakeTrack(track, place);
        sinceRejoin_ = kRejoinEvery;
    }
    sinceSearch_ += dt;
    Follow(roads, vehicle, dt);
}

uint32_t GpsGuide::Chevrons(RouteVec forward, RouteChevron (&out)[kRouteChevrons]) const
{
    // The original's effect runs along this line (0x004BC367 to 0x004BC73C): 25 m ahead of the vehicle to begin with, turned
    // in five steps to the point 35 m along the route when that lies elsewhere, then the route every 10 m.
    constexpr float kFirst = 35.0f, kSpacing = 10.0f, kLead = 25.0f, kStraight = 0.1f, kMostAway = 200.0f;
    if (ahead_.size() < 2u)
        return 0u;
    const float length = Length(ahead_);
    // Beside a circuit it is 35 m from the nearest point of the track on
    const float to35 = curves_ && off_ > kOnRoute ? off_ + kFirst : kFirst;
    const RouteVec vehicle = ahead_.front(), first = Along(ahead_, to35);
    const float away = Apart(vehicle, first);
    if (length < to35 || away >= kMostAway || away < 0.01f)
        return 0u;
    std::vector<RouteVec> line;
    line.reserve(16u);
    const RouteVec to = {(first.x - vehicle.x) / away, (first.z - vehicle.z) / away};
    const float turn = std::atan2(forward.x * to.z - forward.z * to.x, forward.x * to.x + forward.z * to.z);
    if (std::fabs(turn) > kStraight)
        for (int k = 0; k <= 4; ++k)
        {
            const float t = 0.25f * static_cast<float>(k), c = std::cos(turn * t), s = std::sin(turn * t);
            const float reach = kLead + (away - kLead) * t;
            const RouteVec way = {forward.x * c - forward.z * s, forward.x * s + forward.z * c};
            line.push_back({vehicle.x + way.x * reach, vehicle.z + way.z * reach});
        }
    else
        line.push_back({vehicle.x + forward.x * kLead, vehicle.z + forward.z * kLead});
    const RouteVec beside = {line.back().x - first.x, line.back().z - first.z};
    float share = 0.8f;
    for (float at = to35 + kSpacing; at < length && line.size() < 16u; at += kSpacing, share = std::max(0.0f, share - 0.2f))
    {
        const RouteVec p = Along(ahead_, at);
        line.push_back({p.x + beside.x * share, p.z + beside.z * share});
    }
    const float whole = Length(line);
    uint32_t count = 0u;
    for (float at = kFirst - kLead; count < kRouteChevrons && at <= whole; at += kSpacing)
    {
        // It points the way of the line round it, not of the one piece
        const RouteVec a = Along(line, at - 0.5f * kSpacing), b = Along(line, at + 0.5f * kSpacing);
        const float apart = Apart(a, b);
        if (apart > 0.1f)
            out[count++] = {Along(line, at), {(b.x - a.x) / apart, (b.z - a.z) / apart}};
    }
    return count;
}

} // namespace fuelgx
