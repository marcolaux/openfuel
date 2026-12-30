// src/retail_ai_driver.cpp
//
// See retail_ai_driver.h. Addresses in comments are the original FUEL.exe functions each part implements.

#include "fuelgx/retail_ai_driver.h"

#include <math.h>
#include <string.h>

#include <algorithm>

namespace fuelgx
{

namespace
{

constexpr double kDegToRad = 0.01745329;
constexpr double kRadToDeg = 57.29578;

double Clamp(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }

double SmoothFraction(double rate, double dt) { return 1.0 - 1.0 / pow(rate, dt * 30.30303); } // 0x004100B0

double LengthXZ(const float v[3]) { return sqrt(static_cast<double>(v[0]) * v[0] + static_cast<double>(v[2]) * v[2]); }

void FlattenXZ(float v[3])
{
    const double length = LengthXZ(v);
    if (length * length <= 1e-6)
        return;
    v[0] = static_cast<float>(v[0] / length);
    v[1] = 0.0f;
    v[2] = static_cast<float>(v[2] / length);
}

bool Normalise(float v[3])
{
    const double length = sqrt(static_cast<double>(v[0]) * v[0] + static_cast<double>(v[1]) * v[1] +
                               static_cast<double>(v[2]) * v[2]);
    if (length < 1e-6)
        return false;
    for (int k = 0; k < 3; ++k)
        v[k] = static_cast<float>(v[k] / length);
    return true;
}

double Dot(const float a[3], const float b[3])
{
    return static_cast<double>(a[0]) * b[0] + static_cast<double>(a[1]) * b[1] + static_cast<double>(a[2]) * b[2];
}

struct Quat
{
    double x = 0.0, y = 0.0, z = 0.0, w = 1.0;
};

Quat operator*(const Quat& a, const Quat& b)
{
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y + a.y * b.w + a.z * b.x - a.x * b.z,
            a.w * b.z + a.z * b.w + a.x * b.y - a.y * b.x, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

Quat AxisAngle(const float axis[3], double angle)
{
    const double s = sin(angle * 0.5);
    return {axis[0] * s, axis[1] * s, axis[2] * s, cos(angle * 0.5)};
}

// Shortest rotation between two unit vectors (0x006443A0).
Quat Between(const float a[3], const float b[3])
{
    Quat q;
    q.w = 1.0 + Dot(a, b);
    if (q.w < 1e-6)
        return {0.0, 1.0, 0.0, 0.0};
    q.x = static_cast<double>(a[1]) * b[2] - static_cast<double>(a[2]) * b[1];
    q.y = static_cast<double>(a[2]) * b[0] - static_cast<double>(a[0]) * b[2];
    q.z = static_cast<double>(a[0]) * b[1] - static_cast<double>(a[1]) * b[0];
    const double n = 1.0 / sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return {q.x * n, q.y * n, q.z * n, q.w * n};
}

Quat Load(const float q[4]) { return {q[0], q[1], q[2], q[3]}; }
void Store(float out[4], const Quat& q)
{
    out[0] = static_cast<float>(q.x);
    out[1] = static_cast<float>(q.y);
    out[2] = static_cast<float>(q.z);
    out[3] = static_cast<float>(q.w);
}

Quat Slerp(const Quat& a, Quat b, double t) // 0x00431010
{
    double c = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (c < 0.0)
    {
        c = -c;
        b = {-b.x, -b.y, -b.z, -b.w};
    }
    double ka = 1.0 - t, kb = t;
    if (c < 0.9999)
    {
        const double angle = acos(c), s = 1.0 / sin(angle);
        ka = sin(ka * angle) * s;
        kb = sin(kb * angle) * s;
    }
    Quat q = {a.x * ka + b.x * kb, a.y * ka + b.y * kb, a.z * ka + b.z * kb, a.w * ka + b.w * kb};
    const double n = 1.0 / sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return {q.x * n, q.y * n, q.z * n, q.w * n};
}

void Rotate(const Quat& q, const float v[3], float out[3])
{
    const Quat r = q * Quat{v[0], v[1], v[2], 0.0} * Quat{-q.x, -q.y, -q.z, q.w};
    out[0] = static_cast<float>(r.x);
    out[1] = static_cast<float>(r.y);
    out[2] = static_cast<float>(r.z);
}

constexpr float kLeft[3] = {1.0f, 0.0f, 0.0f}, kUp[3] = {0.0f, 1.0f, 0.0f}, kForward[3] = {0.0f, 0.0f, 1.0f};

// ---------------------------------------------------------------------------------------------------------
// Speed plan
// ---------------------------------------------------------------------------------------------------------

// Compares the race clock with the plan (0x00617610); `adjust` shortens or stretches the rest of it.
double CheckPlan(RetailAiDriver* d, float clock, double share, double due, bool adjust)
{
    double late = static_cast<float>(clock + due - d->firstPlan);
    d->lateness = static_cast<float>(late);
    d->hurry = (late > 0.0) ? 1.1f : 1.0f;
    if (late > 0.0)
        late *= 1.25;
    else if (!adjust)
        return due;
    d->planTimer = 0.0f;
    if (share <= 1e-6)
        return due;
    d->plannedTime = static_cast<float>(std::max(1.0, d->plannedTime - late / share));
    return std::max(1.0, d->plannedTime * share);
}

// Seconds the driver should still need (0x00617380). `gap` > 0: metres behind it the player is.
double TimeDue(RetailAiDriver* d, float clock, double share, double distance, double gap, int rank, float dt)
{
    double apart = fabs(gap);
    if (distance - apart < -50.0)
        apart = distance;
    double due = std::max(1.0, d->plannedTime * share);
    const bool check = d->planTimer >= 5.0f;
    if (d->role != RetailAiRole::Chaser)
    {
        if (check)
            return CheckPlan(d, clock, share, due, true);
        d->planTimer += dt;
        return due;
    }
    if (gap > 0.0)
    {
        d->hurry = 1.0f;
        return due * (1.0 + 0.1 * Clamp(apart * 0.01, 0.0, 1.0));
    }
    if (distance <= 35.0)
        return due;
    const bool leading = rank < 3;
    if (check)
        due = CheckPlan(d, clock, share, due, leading);
    else
        d->planTimer += dt;
    return leading ? due : due * (1.0 - 0.15 * Clamp(apart * 0.02, 0.0, 1.0));
}

double Mix(float road, float offRoad, double unpaved) { return offRoad * unpaved + road * (1.0 - unpaved); }

// Acceleration, and the speed the player's own pace allows (0x00617000).
void PlanAcceleration(RetailAiDriver* d, const RetailAiRace& race, const RetailAiStep& step, double share,
                      double distance, double gap, float dt)
{
    const RetailAiVehicleData& own = *step.vehicle;
    const RetailAiVehicleData& player = race.player ? *race.player : own;
    const double ownTime = Mix(own.timeTo100Road, own.timeTo100OffRoad, step.unpaved);
    double seconds = ownTime;
    const bool nearPlayer = (distance < 100.0 && gap > 0.0) || (distance < 35.0 && gap < 0.0);
    if (d->role != RetailAiRole::Steady && nearPlayer)
    {
        const double done = 1.0 - share;
        double lastPart = 1.0;
        if (d->lateness < 0.0f && done > 0.8f)
        {
            if (done > 0.9f)
            {
                d->accel = static_cast<float>(27.77778 / ownTime);
                return;
            }
            lastPart = 1.0 - (done - 0.8f) * 10.0;
        }
        const double pace = (d->role == RetailAiRole::Scripted)
            ? 0.6
            : (1.0 - Clamp(done * d->waitRate, 0.0, 1.0) * d->waitDepth) * lastPart;
        const double top = Mix(player.topSpeedRoadKmh, player.topSpeedOffRoadKmh, step.unpaved) * 0.2777778 * pace;
        d->speedLimit = static_cast<float>(std::max<double>(d->speedLimit, std::max(top, race.playerSpeed * pace)));
        seconds = Mix(player.timeTo100Road, player.timeTo100OffRoad, step.unpaved) * pace;
    }
    d->accel = static_cast<float>(27.77778 / seconds);
    if (d->drivingTime < 5.0f)
    {
        d->drivingTime += dt;
        const double left = 5.0 - d->drivingTime;
        d->accel = (left > 3.0) ? d->startAccel
                                : static_cast<float>(left * 0.3333333 * (d->startAccel - d->accel) + d->accel);
    }
}

// Speed the driver wants now (0x00616ED0).
double PlanSpeed(RetailAiDriver* d, const RetailAiRace& race, const RetailAiStep& step, float dt)
{
    const double dx = race.playerPosition[0] - d->seenPosition[0], dz = race.playerPosition[2] - d->seenPosition[2];
    const double distance = static_cast<float>(sqrt(dx * dx + dz * dz));
    const double gap = race.playerRemaining - step.remaining;
    // Who does not mind the player, and who is just behind (0x00617380)
    d->wantsShortCuts = d->role == RetailAiRole::Straggler || d->role == RetailAiRole::Steady ||
                        (gap < 0.0 && distance < 35.0);
    if (d->inverseCourse <= 0.0f)
        d->inverseCourse = 1.0f / std::max(1.0f, step.remaining);
    const double share = step.remaining * static_cast<double>(d->inverseCourse);
    const double due = TimeDue(d, race.clock, share, distance, gap, step.rank, dt);
    double speed = d->hurry / due * step.remaining;
    if (step.remaining < 100.0f)
        speed = std::max(speed, LengthXZ(d->velocity));
    d->speedLimit = static_cast<float>(speed);
    PlanAcceleration(d, race, step, share, distance, gap, dt);
    return d->speedLimit;
}

// Speed for the next curves; < 0 = no limit (0x0061DCF0, table 0x0061E540).
double CurveSpeed(const RetailAiDriver& d)
{
    static const float kSpeedByRadius[20] = { // Per 5 m of radius, m/s
        4.16667f, 12.5f,    12.5f,    16.6667f, 20.8333f, 27.7778f, 33.3333f, 36.1111f, 38.8889f, 44.4444f,
        47.2222f, 48.6111f, 50.0f,    51.3889f, 52.7778f, 54.1667f, 55.5556f, 56.9444f, 58.3333f, 61.1111f};
    if (d.curveCount < 1)
        return -1.0;
    double length = 0.0, angle = 0.0;
    for (int i = 0; i < d.curveCount; ++i)
    {
        length += d.curves[i].length;
        angle += d.curves[i].angleDeg;
    }
    const RetailAiCurve& first = d.curves[d.curveCount < 2 ? 0 : 1];
    const double dx = d.position[0] - first.x, dz = d.position[2] - first.z;
    if (sqrt(dx * dx + dz * dz) > 35.0 + (d.curveCount < 2 ? 0.0 : first.length))
        return -1.0;
    const double radius = fabs(length / (angle * kDegToRad));
    return kSpeedByRadius[(radius < 100.0) ? static_cast<int>(radius * 0.2) : 19];
}

// ---------------------------------------------------------------------------------------------------------
// Path
// ---------------------------------------------------------------------------------------------------------

constexpr float kPlayerMargin = 2.0f, kVehicleMargin = 0.2f;
constexpr uint32_t kBoxUse = 0x1C000000u, kBoxMovable = 0x10000000u, kBoxForDrivers = 0x08000000u;

void InsertBlock(RetailAiBlocks* blocks, int at, const RetailAiBlock& block)
{
    if (at >= kRetailAiMaxBlocks)
        return;
    blocks->count = std::min(blocks->count, kRetailAiMaxBlocks - 1); // The furthest one gives way
    memmove(blocks->list + at + 1, blocks->list + at, static_cast<size_t>(blocks->count - at) * sizeof(RetailAiBlock));
    blocks->list[at] = block;
    ++blocks->count;
}

// The part of one piece a small box covers: along it, and to its side.
bool CoverSmall(const RetailAiPathPoint& p, const RetailAiBox& box, double cover[4])
{
    constexpr double kBefore = 3.0;
    const double dx = box.x - p.x, dz = box.z - p.z;
    double reachAlong = 0.0, reachAcross = 0.0;
    for (int k = 0; k < 3; ++k)
    {
        const double x = box.axis[k][0] * box.half[k], z = box.axis[k][1] * box.half[k];
        reachAlong += fabs(x * p.dirX + z * p.dirZ);
        reachAcross += fabs(z * p.dirX - x * p.dirZ);
    }
    const double along = dx * p.dirX + dz * p.dirZ, across = dz * p.dirX - dx * p.dirZ;
    cover[0] = std::max(0.0, along - reachAlong - kBefore);
    cover[1] = std::min<double>(p.length, along + reachAlong);
    cover[2] = across - reachAcross;
    cover[3] = across + reachAcross;
    return along - reachAlong - kBefore <= p.length && along + reachAlong >= 0.0;
}

// The same for a large one, by its edges where they cross the free room.
bool CoverLarge(const RetailAiPathPoint& p, const RetailAiBox& box, double cover[4])
{
    static const uint8_t kEdges[12][2] = {{0, 2}, {2, 3}, {3, 1}, {1, 0}, {4, 6}, {6, 7},
                                          {7, 5}, {5, 4}, {0, 4}, {2, 6}, {3, 7}, {1, 5}};
    double along[8], across[8];
    for (int c = 0; c < 8; ++c)
    {
        double x = box.x - p.x, z = box.z - p.z;
        for (int k = 0; k < 3; ++k)
        {
            const double side = (c >> (2 - k) & 1) ? -box.half[k] : box.half[k];
            x += box.axis[k][0] * side;
            z += box.axis[k][1] * side;
        }
        along[c] = x * p.dirX + z * p.dirZ;
        across[c] = z * p.dirX - x * p.dirZ;
    }
    cover[0] = cover[2] = 1.0e6;
    cover[1] = cover[3] = -1.0e6;
    for (const uint8_t* edge : kEdges)
    {
        double a = along[edge[0]], b = along[edge[1]], u = across[edge[0]], v = across[edge[1]];
        if ((a >= p.length && b >= p.length) || (a <= 0.0 && b <= 0.0) || (u >= p.right && v >= p.right) ||
            (u <= p.left && v <= p.left))
            continue;
        const bool cut = a > p.length || a < 0.0 || b > p.length || b < 0.0;
        if (cut && fabs(b - a) < 0.001)
            continue;
        const double slope = cut ? (v - u) / (b - a) : 0.0;
        const double from = Clamp(a, 0.0, p.length), to = Clamp(b, 0.0, p.length);
        const double first = u + (from - a) * slope, last = v + (to - b) * slope;
        cover[0] = std::min(cover[0], std::min(from, to));
        cover[1] = std::max(cover[1], std::max(from, to));
        cover[2] = std::min(cover[2], std::min(first, last));
        cover[3] = std::max(cover[3], std::max(first, last));
    }
    return cover[1] - cover[0] >= 1.0e-4 && cover[3] - cover[2] >= 1.0e-4;
}

// Seconds until two vehicles touch if both kept their course for two seconds, or -1 (0x00619F40).
double TimeToContact(const float p1[2], const float v1[2], const float p2[2], const float v2[2], double reach)
{
    const double fx = (p2[0] + v2[0] * 2.0) - (p1[0] + v1[0] * 2.0), fz = (p2[1] + v2[1] * 2.0) - (p1[1] + v1[1] * 2.0);
    const double dx = static_cast<double>(p1[0]) - p2[0], dz = static_cast<double>(p1[1]) - p2[1];
    const double ff = fx * fx + fz * fz;
    if (ff < 1e-6)
        return -1.0;
    const double t = (dx * fx + dz * fz) / ff;
    if (t < 0.0)
        return -1.0;
    const double closest = t * t * ff, miss = dx * dx + dz * dz - closest;
    const double room = reach * reach - miss;
    if (room < 0.0)
        return -1.0;
    if (closest <= room)
        return 0.0;
    const double hit = (room < 1e-6) ? t : t - sqrt(room / closest) * t;
    return hit <= 1.0 ? 2.0 * hit : -1.0;
}

// A vehicle beside takes the rest of this piece and the next. The original puts that in front of something further along
// the path and forgets it if nothing is there (0x00619210).
void BlockBeside(const RetailAiPath& path, int piece, float from, float to, RetailAiBlocks* blocks)
{
    const int end = std::min(piece + 2, path.pieces);
    for (int i = 0; i < blocks->count && piece < end; ++i)
    {
        const RetailAiPathPoint& p = path.points[piece];
        if (p.start >= blocks->list[i].start)
            continue;
        InsertBlock(blocks, i, {from, to, p.start, p.start + p.length, RetailAiBlockKind::Vehicle, static_cast<uint8_t>(piece)});
        ++piece;
    }
}

// Vehicles in the way: the lateral room they take and the speed of the one ahead (0x0061A080). Without `blocks` only the speed.
void AvoidVehicles(RetailAiDriver* d, const RetailAiStep& step, const RetailAiPath& path, RetailAiBlocks* blocks)
{
    float dir[3] = {d->direction[0], 0.0f, d->direction[2]};
    FlattenXZ(dir);
    const float own[2] = {d->position[0], d->position[2]};
    float going[3] = {step.vehicleVelocity[0], 0.0f, step.vehicleVelocity[2]};
    FlattenXZ(going);
    const float ownVelocity[2] = {step.vehicleVelocity[0] + 2.5f * going[0], step.vehicleVelocity[2] + 2.5f * going[2]};
    const float radius = step.vehicle->radius;
    const RetailAiPathPoint& here = path.points[d->piece];
    float course[3] = {step.vehicleVelocity[0], 0.0f, step.vehicleVelocity[2]};
    if (LengthXZ(course) > 1.0e-3)
        FlattenXZ(course);
    for (int i = 0; i < step.obstacleCount; ++i)
    {
        const RetailAiObstacle& o = step.obstacles[i];
        const double dx = o.position[0] - own[0], dz = o.position[2] - own[1];
        const double ahead = dx * dir[0] + dz * dir[2];
        if (ahead < -(radius + 1.0) || ahead > radius + 15.0)
            continue;
        const double side = static_cast<float>(dz * dir[0] - dx * dir[2]);
        const double reach = o.radius + radius;
        if (!blocks)
            ; // the speed only
        else if (side <= 0.0)
        {
            const float to = static_cast<float>(std::min(d->lateral - 0.5, d->lateral + side + reach + 1.0));
            if (here.left < to)
                BlockBeside(path, d->piece, -100.0f, to, blocks);
        }
        else
        {
            const float from = static_cast<float>(std::max(d->lateral + 0.5, d->lateral + side - reach - 1.0));
            if (from < here.right)
                BlockBeside(path, d->piece, from, 100.0f, blocks);
        }

        const float other[2] = {o.position[0], o.position[2]}, otherVelocity[2] = {o.velocity[0], o.velocity[2]};
        const double contact = TimeToContact(own, ownVelocity, other, otherVelocity, reach);
        if (contact >= 0.0 && contact < 2.0 && ahead > 0.0)
        {
            const double speed = sqrt(Dot(o.velocity, o.velocity));
            d->followLimit = static_cast<float>(o.isPlayer ? speed - 1.0 : speed);
            d->followHold = o.isPlayer ? 0.5f : 0.01f;
        }

        if (!blocks)
            continue;
        // One that is not getting out of the way is an object as well
        const double vx = static_cast<double>(o.velocity[0]) - step.vehicleVelocity[0];
        const double vz = static_cast<double>(o.velocity[2]) - step.vehicleVelocity[2];
        const double apart = side * side + ahead * ahead, scale = apart > 1.0e-6 ? 1.0 / sqrt(apart) : 1.0;
        if ((side * (vx * course[0] + vz * course[2]) + ahead * (vz * course[0] - vx * course[2])) * scale <= 0.01)
            for (int k = 0; k < o.boxCount; ++k)
                BlockRetailAiPath(path, o.boxes[k], RetailAiBlockKind::Vehicle, o.isPlayer ? kPlayerMargin : kVehicleMargin,
                                  step.vehicle->halfWidth, false, blocks);
    }
}

// Narrows the path around the blocked stretches (0x0061A9D0).
void NarrowPath(const RetailAiDriver& d, const RetailAiBlocks& blocks, RetailAiPath* path)
{
    RetailAiPathPoint& here = path->points[d.piece];
    int next = 0; // Of the list. Pieces whose turn has not come when it reaches the last one of theirs stay as they are
    while (next < blocks.count && blocks.list[next].piece <= d.piece)
    {
        const RetailAiBlock& b = blocks.list[next++];
        if (b.piece != d.piece || b.from > here.right || here.left > b.to)
            continue;
        if (b.from <= here.left && here.right <= b.to)
        {
            here.left = b.from; // Walled in
            here.right = b.to;
            break;
        }
        if ((b.from + b.to) * 0.5 <= d.lateral)
            here.left = b.to;
        else
            here.right = b.from;
    }
    for (int s = d.piece + 1; s < path->pieces; ++s)
    {
        RetailAiPathPoint& p = path->points[s];
        const RetailAiPathPoint& last = path->points[s - 1];
        p.left = std::max(p.left, last.left - last.length * 0.1f);
        p.right = std::min(p.right, last.right + last.length * 0.1f);

        // Keep the widest gap that is left
        double left = p.left, right = p.right, best = -1e6, bestLeft = 0.0, bestRight = 0.0;
        while (next < blocks.count && blocks.list[next].piece == s)
        {
            const RetailAiBlock& b = blocks.list[next++];
            if (left >= b.to || b.from >= right)
                continue;
            if (b.kind == RetailAiBlockKind::Passage)
            {
                left = std::max<double>(left, b.from);
                right = std::min<double>(right, b.to);
                while (next < blocks.count && blocks.list[next].piece == s)
                    ++next;
                break;
            }
            if (b.kind == RetailAiBlockKind::Gap && best < right - left)
            {
                best = right - left;
                bestLeft = std::max<double>(left, b.from);
                bestRight = std::max<double>(right, b.to); // As in the original
            }
            if (left <= b.from)
            {
                const double room = b.from - left;
                if (b.to <= right && room <= right - b.to)
                {
                    if (best < room)
                    {
                        best = room;
                        bestLeft = left;
                        bestRight = b.from;
                        left = b.to;
                    }
                }
                else
                {
                    right = b.from;
                }
            }
            else
            {
                if (right < b.to)
                    right = b.from;
                left = b.to;
            }
        }
        if (right - left < best)
        {
            left = bestLeft;
            right = bestRight;
        }
        if (right - left > 0.0)
        {
            p.left = static_cast<float>(left);
            p.right = static_cast<float>(right);
        }
    }
}

struct LineNode
{
    float nx = 0.0f, nz = 0.0f; // Across the path, to the right
    float cx = 0.0f, cz = 0.0f; // Middle of the free width
    float x = 0.0f, z = 0.0f;   // Racing line
    float reach = 0.0f, offset = 0.0f; // Free to either side of the middle; line from the middle
    float bend = 0.0f;
};

inline void PlaceNode(LineNode* n, float offset)
{
    offset = offset > n->reach ? n->reach : offset;
    offset = offset < -n->reach ? -n->reach : offset;
    n->offset = offset;
    n->x = n->cx + n->nx * offset;
    n->z = n->cz + n->nz * offset;
}

// Straightens the line through the free width and finds the aim point and the curves ahead (0x0061ACB0).
bool FindLine(RetailAiDriver* d, const RetailAiPath& path)
{
    int first = d->piece + 1;
    if (first >= path.pieces)
        return false;
    LineNode nodes[kRetailAiMaxPathPoints + 1];
    nodes[0].cx = nodes[0].x = d->position[0];
    nodes[0].cz = nodes[0].z = d->position[2];
    if (path.points[first].start - d->along < 1.0f)
        ++first;
    int count = 1;
    double acrossX = -path.points[first].dirZ, acrossZ = path.points[first].dirX;
    for (int i = first; i <= path.pieces; ++i, ++count)
    {
        const RetailAiPathPoint &p = path.points[i], &last = path.points[i - 1];
        const RetailAiPathPoint& next = path.points[std::min(i + 1, path.pieces)];
        float dir[3] = {next.x - last.x, 0.0f, next.z - last.z};
        FlattenXZ(dir);
        const double nx = -dir[2], nz = dir[0];
        double lx = p.x + p.left * nx, lz = p.z + p.left * nz;
        double rx = p.x + p.right * nx, rz = p.z + p.right * nz;
        // On the inside of a tight bend the edge would run backwards: stop it at the line across the last point
        const double leftAhead = acrossZ * (lx - last.x) - (lz - last.z) * acrossX;
        const double rightAhead = acrossZ * (rx - last.x) - (rz - last.z) * acrossX;
        if (leftAhead >= 0.0 && rightAhead < 0.0)
        {
            const double t = -rightAhead / (leftAhead - rightAhead);
            rx = lx * t + rx * (1.0 - t);
            rz = lz * t + rz * (1.0 - t);
        }
        else if (leftAhead < 0.0 && rightAhead > 0.0)
        {
            const double t = -leftAhead / (rightAhead - leftAhead);
            lx = rx * t + lx * (1.0 - t);
            lz = rz * t + lz * (1.0 - t);
        }
        const double width = sqrt((rx - lx) * (rx - lx) + (rz - lz) * (rz - lz));
        LineNode& n = nodes[count];
        n.nx = static_cast<float>(nx);
        n.nz = static_cast<float>(nz);
        n.cx = n.x = static_cast<float>((lx + rx) * 0.5);
        n.cz = n.z = static_cast<float>((lz + rz) * 0.5);
        n.reach = static_cast<float>(width * 0.5);
        acrossX = nx;
        acrossZ = nz;
    }

    const int end = count - 1;
    for (int pass = 0; pass < 20; ++pass)
    {
        float ax = nodes[1].x - nodes[0].x, az = nodes[1].z - nodes[0].z;
        float a = sqrtf(ax * ax + az * az);
        for (int k = 1; k < end; ++k)
        {
            const float bx = nodes[k + 1].x - nodes[k].x, bz = nodes[k + 1].z - nodes[k].z;
            const float b = sqrtf(bx * bx + bz * bz);
            if (a > 0.3162278f && b > 0.3162278f)
                nodes[k].bend = (bz * ax - bx * az) / (a * b);
            ax = bx;
            az = bz;
            a = b;
        }
        for (int k = 1; k < end; ++k)
            PlaceNode(&nodes[k], nodes[k].offset +
                                     (nodes[k].bend - (nodes[k + 1].bend + nodes[k - 1].bend) * 0.25f) * 2.5f);
        PlaceNode(&nodes[end], nodes[end].offset - nodes[end - 1].bend);
    }

    const double look = Clamp(sqrt(Dot(d->seenVelocity, d->seenVelocity)) * 0.5, 5.0, 20.0);
    double gone = 0.0, step = 0.0;
    int k = 1;
    for (; k < count; ++k)
    {
        const double dx = nodes[k].x - nodes[k - 1].x, dz = nodes[k].z - nodes[k - 1].z;
        step = sqrt(dx * dx + dz * dz);
        gone += step;
        if (gone > look)
            break;
    }
    if (gone <= 1.0)
        return false;
    const LineNode& before = nodes[k - 1];
    const double t = (gone <= look || step <= 0.01) ? 0.0 : (look - (gone - step)) / step;
    const LineNode& after = nodes[std::min(k, end)];
    double ax = before.x * (1.0 - t) + after.x * t - d->position[0], az = before.z * (1.0 - t) + after.z * t - d->position[2];
    const double reach = sqrt(ax * ax + az * az);
    if (reach > 1e-3)
    {
        ax *= look / reach;
        az *= look / reach;
    }
    d->aim[0] = static_cast<float>(d->position[0] + ax);
    d->aim[1] = d->position[1];
    d->aim[2] = static_cast<float>(d->position[2] + az);

    d->curveCount = 0;
    double seen = 0.0;
    for (int j = 2; j < end && seen < 100.0 && d->curveCount < kRetailAiMaxCurves; ++j)
    {
        const double dx = nodes[j].x - nodes[j - 1].x, dz = nodes[j].z - nodes[j - 1].z;
        const double here = sqrt(dx * dx + dz * dz);
        seen += here;
        const double turn = static_cast<double>(nodes[j].nx) * nodes[j - 1].nz -
                            static_cast<double>(nodes[j].nz) * nodes[j - 1].nx;
        const double angle = asin(Clamp(turn, -1.0, 1.0)) * kRadToDeg;
        if (fabs(angle) <= 10.0)
        {
            if (d->curveCount > 0)
                break;
            continue;
        }
        if (d->curveCount > 0 && (angle > 0.0) != (d->curves[d->curveCount - 1].angleDeg > 0.0f))
            break;
        const double ex = nodes[j + 1].x - nodes[j].x, ez = nodes[j + 1].z - nodes[j].z;
        const double length = sqrt(ex * ex + ez * ez) + (d->curveCount == 0 ? here : 0.0);
        d->curves[d->curveCount++] = {nodes[j].x, nodes[j].z, static_cast<float>(angle), static_cast<float>(length)};
    }
    return true;
}

void FollowPath(RetailAiDriver* d, const RetailAiStep& step) // 0x00619C40
{
    d->piece = std::max(0, LocateOnRetailAiPath(*step.path, d->position[0], d->position[2], &d->reached, &d->lateral, &d->along));
    if (step.path->pieces > 0)
    {
        if (!step.planLine && d->lineFound) // the line stays, so nothing would read the narrowed path
        {
            AvoidVehicles(d, step, *step.path, nullptr);
            return;
        }
        RetailAiPath path = *step.path;
        RetailAiBlocks blocks;
        if (step.blocks)
            blocks = *step.blocks;
        AvoidVehicles(d, step, path, &blocks);
        NarrowPath(*d, blocks, &path);
        d->lineFound = FindLine(d, path);
        if (d->lineFound)
            return;
    }
    for (int k = 0; k < 3; ++k)
        d->aim[k] = d->position[k] + d->direction[k] * 20.0f;
}

// ---------------------------------------------------------------------------------------------------------
// Motion
// ---------------------------------------------------------------------------------------------------------

double ChangeSpeed(const RetailAiDriver& d, double wanted, bool finished, float dt) // 0x0061DE60
{
    double speed = LengthXZ(d.velocity);
    if (finished)
        return std::max(4.0, speed - 0.5 * speed * dt);
    if (wanted <= speed)
    {
        for (double t = 0.0; t < dt; t += 0.001)
            speed *= 0.9985;
        return std::max(speed, wanted);
    }
    const double forward = static_cast<double>(d.velocity[2]) * d.direction[2] +
                           static_cast<double>(d.velocity[0]) * d.direction[0];
    const double accel = d.accel - std::max(0.0, forward) * 0.1;
    return std::min(wanted, speed + accel * dt);
}

void Steer(RetailAiDriver* d, const RetailAiVehicleData& vehicle, const RetailAiStep& step, double speed, float dt) // 0x0061E080
{
    float toAim[3] = {d->aim[0] - d->position[0], d->aim[1] - d->position[1], d->aim[2] - d->position[2]};
    FlattenXZ(toAim);
    float going[3] = {d->velocity[0], d->velocity[1], d->velocity[2]};
    FlattenXZ(going);
    const float before[3] = {d->velocity[0], d->velocity[1], d->velocity[2]};
    if (!d->airborne)
    {
        // Slopes: gain downhill, never slower than a crawl uphill
        float slope[3] = {before[0], before[1], before[2]};
        const double climb = Normalise(slope) ? slope[1] : before[1];
        const double limit = sin(vehicle.climbAngleDeg * kDegToRad);
        if (climb < 0.0)
            speed -= climb * 2.0 * (d->accel / limit) * dt;
        else if (climb > limit * 0.3)
            speed = std::max(speed, climb <= limit * 0.85 ? 10.0 : 20.0);
        for (int k = 0; k < 3; ++k)
            going[k] += toAim[k];
    }
    else
    {
        speed = LengthXZ(before);
        speed -= speed * SmoothFraction(1.015, dt);
        for (int k = 0; k < 3; ++k)
            going[k] = going[k] * 20.0f + toAim[k];
    }
    const double stormX = d->position[0] - step.storm[0], stormZ = d->position[2] - step.storm[2];
    d->inStorm = step.stormRadius > 0.0f && stormX * stormX + stormZ * stormZ < step.stormRadius * step.stormRadius;
    if (d->inStorm) // It goes on as it was, rises and spins
    {
        d->lifted = true;
        d->velocity[1] = static_cast<float>(before[1] + 15.0 * dt);
        Store(d->orientation, AxisAngle(kUp, 5.0 * dt) * Load(d->orientation));
        return;
    }
    if (d->lifted)
    {
        speed = 0.0;
        if (!d->airborne)
        {
            d->lifted = false;
            d->resetWanted = true;
        }
    }
    if (d->reversing)
    {
        speed = 15.0;
        for (int k = 0; k < 3; ++k)
            going[k] = -d->direction[k];
    }
    if (!Normalise(going))
        going[0] = going[1] = going[2] = 0.0f;
    d->velocity[0] = static_cast<float>(going[0] * speed);
    d->velocity[1] = static_cast<float>(before[1] - dt * 9.81);
    d->velocity[2] = static_cast<float>(going[2] * speed);
}

void Move(RetailAiDriver* d, const RetailAiGround& ground, float dt) // 0x0061BE00
{
    memcpy(d->lastPosition, d->position, sizeof(d->position));
    for (int k = 0; k < 3; ++k)
        d->position[k] = static_cast<float>(d->velocity[k] * static_cast<double>(dt) + d->position[k]);
    float height = 0.0f;
    ground.sample(ground.user, d->position[0], d->position[1], d->position[2], &height, d->normal);
    d->airborne = height + 1.0f < d->position[1];
    if (d->airborne || d->position[1] >= height)
        return;
    d->position[1] = height;
    const float* n = d->normal;
    double impact = -Dot(d->velocity, n);
    float along[3];
    for (int k = 0; k < 3; ++k)
        along[k] = static_cast<float>(d->velocity[k] + impact * n[k]);
    if (Dot(along, along) <= 0.01 || !Normalise(along))
        along[0] = along[1] = along[2] = 0.0f;
    double slide = Dot(d->velocity, along), bounce = impact;
    if (impact > 0.0)
    {
        bounce = 0.0;
        if (impact >= 2.0)
        {
            bounce = std::min(2.0, impact * 0.15);
            impact -= bounce;
            if (impact > 20.0)
                slide *= 0.7;
            else if (impact > 5.0)
                slide *= 1.0 - (impact - 5.0) * 0.02;
        }
    }
    for (int k = 0; k < 3; ++k)
        d->velocity[k] = static_cast<float>(n[k] * bounce + along[k] * slide);
}

// One sprung body angle, degrees (0x0061C0C0).
void Lean(float* angle, float* rate, double push, double damping, double limit, float dt)
{
    double r = *rate - (*angle * 10.0 + push) * dt;
    r -= r * SmoothFraction(damping, dt);
    *rate = static_cast<float>(r);
    *angle = static_cast<float>(Clamp(r * dt + *angle, -limit, limit));
}

void Turn(RetailAiDriver* d, const RetailAiVehicleData& vehicle, bool simulated, float dt) // 0x0061C4B0
{
    d->direction[1] = 0.0f;
    Normalise(d->direction);
    float toAim[3] = {d->aim[0] - d->position[0], d->aim[1] - d->position[1], d->aim[2] - d->position[2]};
    if (!Normalise(toAim))
        memcpy(toAim, d->direction, sizeof(toAim));
    const double angle = acos(Clamp(Dot(d->direction, toAim), -1.0, 1.0));
    const double speed = LengthXZ(d->velocity);
    const double most = atan(speed * dt * 0.2);
    if (speed > 0.001 && angle > 0.001)
    {
        if (most <= angle)
        {
            const Quat turn = Slerp(Quat(), Between(d->direction, toAim), most / angle);
            float turned[3];
            Rotate(turn, d->direction, turned);
            memcpy(d->direction, turned, sizeof(turned));
        }
        else
        {
            memcpy(d->direction, toAim, sizeof(toAim));
        }
    }
    FlattenXZ(toAim);
    const Quat target = Between(kUp, d->normal) * Between(kForward, toAim);
    if (simulated)
    {
        Store(d->orientation, target);
        memset(d->lean, 0, sizeof(d->lean));
        memset(d->leanRate, 0, sizeof(d->leanRate));
        return;
    }
    Store(d->orientation,
          Slerp(Load(d->orientation), target, std::min(0.5, (d->airborne ? 0.001 : 0.2) * dt * 30.0)));

    // Pitch under acceleration, roll and slide in curves (0x0061C1B0)
    const Quat pose = Load(d->orientation);
    float forward[3], left[3];
    Rotate(pose, kForward, forward);
    Rotate(pose, kLeft, left);
    const double lengthwise = Dot(d->seenAccel, forward), sideways = Dot(d->seenAccel, left);
    Lean(&d->lean[0], &d->leanRate[0], lengthwise * 20.0, 1.04, vehicle.bike ? 3.5 : 2.0, dt);
    Lean(&d->lean[1], &d->leanRate[1], vehicle.bike ? sideways * 20.0 : -sideways * 18.0, 1.05,
         vehicle.bike ? 45.0 : 6.0, dt);
    Lean(&d->lean[2], &d->leanRate[2], -sideways * 10.0, 1.06, 45.0, dt);
}

void SeeVehicle(RetailAiDriver* d, const RetailAiStep& step, float dt) // 0x00619330
{
    if (step.simulated)
    {
        // The target runs ahead of or behind the vehicle only sideways
        double lead = 0.0;
        for (int k = 0; k < 3; ++k)
            lead += static_cast<double>(step.vehiclePosition[k] - d->position[k]) * d->direction[k];
        for (int k = 0; k < 3; ++k)
            d->position[k] = static_cast<float>(d->position[k] + d->direction[k] * lead);
        d->position[1] = step.vehiclePosition[1];
    }
    const double rate = 1.0 / d->seenDt;
    for (int k = 0; k < 3; ++k)
    {
        const float v = static_cast<float>((step.vehiclePosition[k] - d->seenPosition[k]) * rate);
        d->seenAccel[k] = static_cast<float>((v - d->seenVelocity[k]) * rate);
        d->seenVelocity[k] = v;
        d->seenPosition[k] = step.vehiclePosition[k];
    }
    d->seenDt = dt;
}

void WatchProgress(RetailAiDriver* d, bool racing, float dt) // 0x0061C970
{
    if (d->reversing && d->reverseTime >= 2.0f)
    {
        d->reversing = false;
        d->reverseTime = 0.0f;
    }
    else if (d->reversing)
    {
        d->reverseTime += dt;
    }
    const double dx = d->position[0] - d->lastPosition[0], dy = d->position[1] - d->lastPosition[1],
                 dz = d->position[2] - d->lastPosition[2];
    if (racing && sqrt(dx * dx + dy * dy + dz * dz) <= dt) // Slower than 1 m/s
    {
        d->stillTime += dt;
        if (d->stillTime > 1.0f && !d->reversing)
        {
            d->reversing = true;
        }
        else if (d->stillTime > 4.0f)
        {
            d->resetWanted = true;
            d->reversing = false;
            d->reverseTime = 0.0f;
        }
    }
    else if (!d->reversing)
    {
        d->stillTime = -1.0f;
        d->reverseTime = 0.0f;
    }
}

} // namespace

RetailAiRole RetailAiRoleFor(int index, int count, float* share)
{
    const int slow = std::max(1, std::min(3, static_cast<int>(count * 0.4f)));
    const int fast = std::max(1, std::min(3, static_cast<int>(count * 0.25f)));
    const int middle = count - slow - fast;
    if (index < fast)
    {
        *share = static_cast<float>(fast - index) / static_cast<float>(fast);
        return RetailAiRole::Chaser;
    }
    index -= fast;
    if (index < middle)
    {
        *share = static_cast<float>(middle - index) / static_cast<float>(middle);
        return RetailAiRole::Pack;
    }
    index -= std::max(0, middle);
    *share = static_cast<float>(slow - index) / static_cast<float>(slow);
    return RetailAiRole::Straggler;
}

void AppendRetailAiPath(RetailAiPath* path, float x, float z, float halfWidth)
{
    RetailAiPathPoint* p = path->points;
    int n = (p[0].left != 0.0f) ? path->pieces + 1 : 0;
    if (n >= kRetailAiMaxPathPoints)
        return;
    p[n] = {x, z, -halfWidth, halfWidth, 0.0f, 1.0f, 0.0f, 0.0f};
    if (n == 0)
        return;
    RetailAiPathPoint& last = p[n - 1];
    const double dx = x - last.x, dz = z - last.z;
    const double length = std::max(1e-3, sqrt(dx * dx + dz * dz));
    last.length = static_cast<float>(length);
    last.dirX = p[n].dirX = static_cast<float>(dx / length);
    last.dirZ = p[n].dirZ = static_cast<float>(dz / length);
    p[n].start = static_cast<float>(last.start + length);
    path->pieces = n;
}

// (0x00618780, 0x006178A0)
int LocateOnRetailAiPath(const RetailAiPath& path, float x, float z, float* reached, float* lateral, float* along)
{
    *lateral = *along = 0.0f;
    int found = -1;
    double exact = 0.0;
    for (int i = 0; i < path.pieces; ++i)
    {
        const RetailAiPathPoint& p = path.points[i];
        const double dx = x - p.x, dz = z - p.z;
        const double t = dx * p.dirX + dz * p.dirZ;
        if (t >= p.length)
            continue;
        if (t < 0.0 && found >= 0)
            break;
        const float side = static_cast<float>(dz * p.dirX - dx * p.dirZ);
        if (t < -4.0 && i == 0)
        {
            *lateral = side;
            return -1;
        }
        found = i;
        exact = p.start + t;
        *lateral = side;
        *along = static_cast<float>(t < 0.0 ? p.start : exact);
        // Where two pieces fit, as inside a sharp bend, falling back behind `reached` means the later one
        if (*reached < exact)
            break;
    }
    if (found >= 0)
        *reached = std::max(*reached, static_cast<float>(exact));
    return found;
}

void BlockRetailAiPath(const RetailAiPath& path, const RetailAiBox& box, RetailAiBlockKind kind, float margin,
                       float halfWidth, bool passage, RetailAiBlocks* blocks) // 0x00619D70, 0x006189B0
{
    constexpr float kSmall = 15.0f;
    const uint32_t use = box.flags & kBoxUse;
    if (use == kBoxMovable || (use != kRetailAiBoxPassage && use != kBoxForDrivers && (box.flags & 7u) == 0u))
        return;
    if (use == kRetailAiBoxPassage)
        kind = passage ? RetailAiBlockKind::Passage : RetailAiBlockKind::Gap;
    const double wider = static_cast<double>(halfWidth) + margin;
    // Most boxes are nowhere near most pieces: no corner is further from the middle than this, with a little to spare
    const double most = (static_cast<double>(box.half[0]) + box.half[1] + box.half[2]) * 1.001 + 0.05;
    for (int i = 0; i < path.pieces; ++i)
    {
        const RetailAiPathPoint& p = path.points[i];
        const double dx = box.x - p.x, dz = box.z - p.z, ahead = dx * p.dirX + dz * p.dirZ, across = dz * p.dirX - dx * p.dirZ;
        if (ahead > p.length + most + 3.0 || ahead < -most || across > p.right + most + wider || across < p.left - most - wider)
            continue;
        double cover[4];
        if (!(box.radius <= kSmall ? CoverSmall(p, box, cover) : CoverLarge(p, box, cover)))
            continue;
        const double from = cover[2] - wider, to = cover[3] + wider;
        if (from > p.right || p.left > to)
            continue;
        // One that is not driven along its X axis is only in the way, for this and the following pieces
        if (use == kRetailAiBoxPassage && box.axis[0][0] * p.dirX + box.axis[0][1] * p.dirZ < 0.7f)
            kind = RetailAiBlockKind::Object;
        const RetailAiBlock block = {static_cast<float>(from), static_cast<float>(to), static_cast<float>(cover[0] + p.start),
                                     static_cast<float>(cover[1] + p.start), kind, static_cast<uint8_t>(i)};
        int at = 0;
        while (at < blocks->count && blocks->list[at].start <= block.start)
            ++at;
        InsertBlock(blocks, at, block);
    }
}

void InitRetailAiDriver(RetailAiDriver* driver, const float position[3], float yaw, RetailAiRole role, float share,
                        int row, float courseTime, int difficulty) // 0x00616D70, 0x00617AA0
{
    *driver = RetailAiDriver();
    RetailAiDriver& d = *driver;
    d.role = role;
    d.startAccel = static_cast<float>(20.0 - 0.2 * row);
    double time = std::max(1.0f, courseTime);
    switch (role)
    {
    case RetailAiRole::Pack: time += std::min(25.0, share * time * 0.12); break;
    case RetailAiRole::Chaser: time *= 1.0 + row * 0.005; break;
    case RetailAiRole::Steady: time *= 1.0 + row * 0.0025; break;
    default: break;
    }
    if (role == RetailAiRole::Straggler || role == RetailAiRole::Pack || role == RetailAiRole::Chaser)
    {
        d.waitRate = static_cast<float>(1.0 / (0.85 - difficulty * 0.1));
        d.waitDepth = static_cast<float>(difficulty * 0.05 + 0.1);
    }
    d.plannedTime = d.firstPlan = static_cast<float>(time);
    PlaceRetailAiDriver(&d, position, yaw);
    memcpy(d.seenPosition, position, sizeof(d.seenPosition));
}

void PlaceRetailAiDriver(RetailAiDriver* driver, const float position[3], float yaw)
{
    RetailAiDriver& d = *driver;
    memcpy(d.position, position, sizeof(d.position));
    memcpy(d.lastPosition, position, sizeof(d.lastPosition));
    d.direction[0] = sinf(yaw);
    d.direction[1] = 0.0f;
    d.direction[2] = cosf(yaw);
    memset(d.velocity, 0, sizeof(d.velocity));
    memset(d.lean, 0, sizeof(d.lean));
    memset(d.leanRate, 0, sizeof(d.leanRate));
    Store(d.orientation, AxisAngle(kUp, yaw));
    for (int k = 0; k < 3; ++k)
        d.aim[k] = d.position[k] + d.direction[k] * 20.0f;
    d.airborne = d.reversing = d.resetWanted = d.lifted = d.inStorm = false;
    d.stillTime = d.followHold = -1.0f;
    d.reverseTime = 0.0f;
    d.curveCount = 0;
    d.lineFound = false;
    d.reached = 0.0f;
}

void StepRetailAiDriver(RetailAiDriver* driver, const RetailAiRace& race, const RetailAiStep& step,
                        const RetailAiGround& ground, float dt) // 0x00619650
{
    RetailAiDriver& d = *driver;
    SeeVehicle(&d, step, dt);
    FollowPath(&d, step);
    WatchProgress(&d, !step.finished, dt);

    double speed = PlanSpeed(&d, race, step, dt);
    if (!d.reversing)
    {
        if (d.followHold >= 0.0f)
            speed = std::min<double>(speed, d.followLimit);
        const double curve = CurveSpeed(d);
        if (curve >= 0.0)
            speed = std::min(speed, curve);
    }
    speed = ChangeSpeed(d, speed, step.finished, dt);
    Steer(&d, *step.vehicle, step, speed, dt);
    if (d.followHold >= 0.0f)
        d.followHold -= dt;
    Move(&d, ground, dt);
    Turn(&d, *step.vehicle, step.simulated, dt);
}

void RetailPoseOnGround(const float normal[3], const float direction[3], float out[4])
{
    Store(out, Between(kUp, normal) * Between(kForward, direction));
}

void RetailAiBodyOrientation(const RetailAiDriver& driver, float out[4])
{
    const Quat pose = Load(driver.orientation);
    float axis[3][3];
    Rotate(pose, kLeft, axis[0]);
    Rotate(pose, kForward, axis[1]);
    Rotate(pose, kUp, axis[2]);
    Quat q = pose;
    for (int k = 0; k < 3; ++k)
        q = AxisAngle(axis[k], driver.lean[k] * kDegToRad) * q;
    Store(out, q);
}

} // namespace fuelgx
