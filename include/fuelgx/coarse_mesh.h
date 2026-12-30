// A coarser index list over the vertices a mesh already has, for shadows. Vertices, bones and the draw stay as they are; only
// triangles go: first those that no light from above ever meets first, then edges are drawn together while the surface
// moves by less than `error` metres (sum of the squared distances to the planes, Garland and Heckbert 1997).
#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>

#include <algorithm>
#include <unordered_map>
#include <vector>

#include "fuelgx/renderer.h"

namespace fuelgx
{

// The bytes of a vertex buffer as this file sees them: the position in the first 12, a float bone slot at `boneOffset`.
struct CoarseSource
{
    const uint8_t* bytes = nullptr;
    uint32_t count = 0u, stride = 0u, boneOffset = 0u;

    Vec3f At(uint32_t v) const
    {
        Vec3f p;
        memcpy(&p, bytes + static_cast<size_t>(v) * stride, 12u);
        return p;
    }
    float Bone(uint32_t v) const
    {
        float b;
        memcpy(&b, bytes + static_cast<size_t>(v) * stride + boneOffset, 4u);
        return b;
    }
};

// Triangles of the list that are the first thing the light meets in at least one pixel of `texel` metres, for `directions` of
// light spread from straight above down to `lowest` (its y, -1: from everywhere). `bothSides`: triangles have no back.
inline std::vector<uint16_t> TrianglesInLight(const CoarseSource& s, const std::vector<uint16_t>& list, uint32_t directions,
                                              float lowest, float texel, bool bothSides)
{
    std::vector<uint16_t> out;
    if (list.size() < 3u)
        return out;
    Vec3f lo = s.At(list[0]), hi = lo;
    for (const uint16_t v : list)
    {
        const Vec3f p = s.At(v);
        lo = {fminf(lo.x, p.x), fminf(lo.y, p.y), fminf(lo.z, p.z)};
        hi = {fmaxf(hi.x, p.x), fmaxf(hi.y, p.y), fmaxf(hi.z, p.z)};
    }
    const Vec3f mid = {0.5f * (lo.x + hi.x), 0.5f * (lo.y + hi.y), 0.5f * (lo.z + hi.z)};
    const Vec3f size = {hi.x - lo.x, hi.y - lo.y, hi.z - lo.z};
    const int n = static_cast<int>(sqrtf(size.x * size.x + size.y * size.y + size.z * size.z) / texel) + 2;
    if (n > 1024)
        return list;
    const size_t triangles = list.size() / 3u;
    std::vector<uint8_t> met(triangles, 0u);
    std::vector<float> depth(static_cast<size_t>(n) * n);
    std::vector<uint32_t> first(static_cast<size_t>(n) * n);
    for (uint32_t k = 0u; k < directions; ++k)
    {
        const float y = 1.0f - (static_cast<float>(k) + 0.5f) * (1.0f - lowest) / static_cast<float>(directions);
        const float around = 2.39996f * static_cast<float>(k), r = sqrtf(1.0f - y * y);
        const Vec3f d = {r * cosf(around), y, r * sinf(around)};
        const Vec3f right = {-sinf(around), 0.0f, cosf(around)};
        const Vec3f up = {d.y * right.z - d.z * right.y, d.z * right.x - d.x * right.z, d.x * right.y - d.y * right.x};
        std::fill(depth.begin(), depth.end(), -1e30f);
        std::fill(first.begin(), first.end(), UINT32_MAX);
        for (size_t t = 0u; t < triangles; ++t)
        {
            float p[3][3];
            for (int c = 0; c < 3; ++c)
            {
                const Vec3f v = s.At(list[3u * t + c]);
                const Vec3f q = {v.x - mid.x, v.y - mid.y, v.z - mid.z};
                p[c][0] = (q.x * right.x + q.y * right.y + q.z * right.z) / texel + 0.5f * n;
                p[c][1] = (q.x * up.x + q.y * up.y + q.z * up.z) / texel + 0.5f * n;
                p[c][2] = q.x * d.x + q.y * d.y + q.z * d.z;
            }
            const float area = (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (p[1][1] - p[0][1]);
            if (fabsf(area) < 1e-9f || (!bothSides && area > 0.0f))
                continue;
            const int x0 = std::max(0, static_cast<int>(fminf(p[0][0], fminf(p[1][0], p[2][0]))));
            const int x1 = std::min(n - 1, static_cast<int>(fmaxf(p[0][0], fmaxf(p[1][0], p[2][0]))));
            const int y0 = std::max(0, static_cast<int>(fminf(p[0][1], fminf(p[1][1], p[2][1]))));
            const int y1 = std::min(n - 1, static_cast<int>(fmaxf(p[0][1], fmaxf(p[1][1], p[2][1]))));
            const float inv = 1.0f / area;
            for (int py = y0; py <= y1; ++py)
                for (int px = x0; px <= x1; ++px)
                {
                    const float dx = px + 0.5f - p[0][0], dy = py + 0.5f - p[0][1];
                    const float b = (dx * (p[2][1] - p[0][1]) - dy * (p[2][0] - p[0][0])) * inv;
                    const float c = (dy * (p[1][0] - p[0][0]) - dx * (p[1][1] - p[0][1])) * inv;
                    if (b < 0.0f || c < 0.0f || b + c > 1.0f)
                        continue;
                    const float z = p[0][2] + b * (p[1][2] - p[0][2]) + c * (p[2][2] - p[0][2]);
                    const size_t at = static_cast<size_t>(py) * n + px;
                    if (z > depth[at])
                    {
                        depth[at] = z;
                        first[at] = static_cast<uint32_t>(t);
                    }
                }
        }
        for (const uint32_t t : first)
            if (t != UINT32_MAX)
                met[t] = 1u;
    }
    for (size_t t = 0u; t < triangles; ++t)
        if (met[t])
            out.insert(out.end(), list.begin() + 3u * t, list.begin() + 3u * t + 3u);
    return out;
}

// Draws edges together, cheapest first, each time one end onto the other; vertices on different bones never meet.
inline std::vector<uint16_t> DrawEdgesTogether(const CoarseSource& s, const std::vector<uint16_t>& list, float error)
{
    struct Quadric
    {
        double m[10] = {};
        void Plane(double a, double b, double c, double d, double w)
        {
            const double v[4] = {a, b, c, d};
            for (int i = 0, k = 0; i < 4; ++i)
                for (int j = i; j < 4; ++j)
                    m[k++] += w * v[i] * v[j];
        }
        void Add(const Quadric& o)
        {
            for (int i = 0; i < 10; ++i)
                m[i] += o.m[i];
        }
        double At(const Vec3f& p) const
        {
            const double x = p.x, y = p.y, z = p.z;
            return m[0] * x * x + 2 * m[1] * x * y + 2 * m[2] * x * z + 2 * m[3] * x + m[4] * y * y + 2 * m[5] * y * z + 2 * m[6] * y +
                   m[7] * z * z + 2 * m[8] * z + m[9];
        }
    };
    struct Key
    {
        uint32_t w[4];
        bool operator==(const Key& o) const { return memcmp(w, o.w, sizeof(w)) == 0; }
    };
    struct Hash
    {
        size_t operator()(const Key& k) const { return ((k.w[0] * 73856093u) ^ (k.w[1] * 19349663u) ^ (k.w[2] * 83492791u) ^ k.w[3]) * 2654435761u; }
    };
    // One corner for all vertices at the same place on the same bone: seams of texture and normals do not matter here
    std::vector<uint16_t> vertexOf;
    std::vector<uint32_t> cornerOf(s.count, UINT32_MAX);
    std::unordered_map<Key, uint32_t, Hash> found;
    std::vector<uint32_t> tri;
    for (const uint16_t v : list)
    {
        if (cornerOf[v] == UINT32_MAX)
        {
            Key k;
            const Vec3f p = s.At(v);
            const float bone = s.Bone(v);
            memcpy(k.w, &p, 12u);
            memcpy(k.w + 3, &bone, 4u);
            const auto at = found.emplace(k, static_cast<uint32_t>(vertexOf.size()));
            if (at.second)
                vertexOf.push_back(v);
            cornerOf[v] = at.first->second;
        }
        tri.push_back(cornerOf[v]);
    }
    const uint32_t corners = static_cast<uint32_t>(vertexOf.size()), triangles = static_cast<uint32_t>(tri.size() / 3u);
    std::vector<Vec3f> pos(corners);
    std::vector<float> bone(corners);
    for (uint32_t c = 0u; c < corners; ++c)
    {
        pos[c] = s.At(vertexOf[c]);
        bone[c] = s.Bone(vertexOf[c]);
    }
    const auto normal = [&](const Vec3f& a, const Vec3f& b, const Vec3f& c) {
        const Vec3f u = {b.x - a.x, b.y - a.y, b.z - a.z}, v = {c.x - a.x, c.y - a.y, c.z - a.z};
        return Vec3f{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
    };
    std::vector<Quadric> q(corners);
    std::vector<std::vector<uint32_t>> around(corners);
    std::vector<uint8_t> gone(triangles, 0u);
    std::unordered_map<uint64_t, uint32_t> edges; // how many triangles share it
    const auto edgeKey = [](uint32_t a, uint32_t b) { return static_cast<uint64_t>(std::min(a, b)) << 32 | std::max(a, b); };
    for (uint32_t t = 0u; t < triangles; ++t)
    {
        const uint32_t* c = &tri[3u * t];
        if (c[0] == c[1] || c[1] == c[2] || c[2] == c[0])
        {
            gone[t] = 1u;
            continue;
        }
        const Vec3f n = normal(pos[c[0]], pos[c[1]], pos[c[2]]);
        const float length = sqrtf(n.x * n.x + n.y * n.y + n.z * n.z);
        for (int k = 0; k < 3; ++k)
        {
            around[c[k]].push_back(t);
            ++edges[edgeKey(c[k], c[(k + 1) % 3])];
            if (length > 0.0f)
                q[c[k]].Plane(n.x / length, n.y / length, n.z / length,
                              -(n.x * pos[c[0]].x + n.y * pos[c[0]].y + n.z * pos[c[0]].z) / length, 1.0);
        }
    }
    for (uint32_t t = 0u; t < triangles; ++t) // an open edge holds its line: a plane through it, upright on the triangle
        for (int k = 0; !gone[t] && k < 3; ++k)
        {
            const uint32_t a = tri[3u * t + k], b = tri[3u * t + (k + 1) % 3];
            if (edges[edgeKey(a, b)] != 1u)
                continue;
            const Vec3f n = normal(pos[tri[3u * t]], pos[tri[3u * t + 1u]], pos[tri[3u * t + 2u]]);
            const Vec3f e = {pos[b].x - pos[a].x, pos[b].y - pos[a].y, pos[b].z - pos[a].z};
            const Vec3f m = {e.y * n.z - e.z * n.y, e.z * n.x - e.x * n.z, e.x * n.y - e.y * n.x};
            const float length = sqrtf(m.x * m.x + m.y * m.y + m.z * m.z);
            if (!(length > 0.0f))
                continue;
            for (const uint32_t c : {a, b})
                q[c].Plane(m.x / length, m.y / length, m.z / length, -(m.x * pos[a].x + m.y * pos[a].y + m.z * pos[a].z) / length, 1.0);
        }

    struct Step
    {
        float cost;
        uint32_t from, to, fromAge, toAge;
        bool operator<(const Step& o) const { return cost > o.cost; }
    };
    std::vector<Step> heap;
    std::vector<uint32_t> age(corners, 0u);
    const double limit = static_cast<double>(error) * error;
    const auto offer = [&](uint32_t a, uint32_t b) {
        if (bone[a] != bone[b])
            return;
        Quadric sum = q[a];
        sum.Add(q[b]);
        const double toB = sum.At(pos[b]), toA = sum.At(pos[a]);
        const bool ab = toB <= toA;
        const double cost = ab ? toB : toA;
        if (cost > limit)
            return;
        heap.push_back({static_cast<float>(cost), ab ? a : b, ab ? b : a, age[ab ? a : b], age[ab ? b : a]});
        std::push_heap(heap.begin(), heap.end());
    };
    for (const auto& e : edges)
        offer(static_cast<uint32_t>(e.first >> 32), static_cast<uint32_t>(e.first));
    while (!heap.empty())
    {
        const Step step = heap.front();
        std::pop_heap(heap.begin(), heap.end());
        heap.pop_back();
        if (age[step.from] != step.fromAge || age[step.to] != step.toAge)
            continue;
        bool turns = false; // a triangle would turn over
        for (const uint32_t t : around[step.from])
        {
            const uint32_t* c = &tri[3u * t];
            if (gone[t] || c[0] == step.to || c[1] == step.to || c[2] == step.to)
                continue;
            Vec3f p[3];
            for (int k = 0; k < 3; ++k)
                p[k] = pos[c[k] == step.from ? step.to : c[k]];
            const Vec3f a = normal(pos[c[0]], pos[c[1]], pos[c[2]]), b = normal(p[0], p[1], p[2]);
            const float dot = a.x * b.x + a.y * b.y + a.z * b.z;
            if (dot * dot < 0.04f * (a.x * a.x + a.y * a.y + a.z * a.z) * (b.x * b.x + b.y * b.y + b.z * b.z) || dot < 0.0f)
            {
                turns = true;
                break;
            }
        }
        if (turns)
            continue;
        for (const uint32_t t : around[step.from])
        {
            uint32_t* c = &tri[3u * t];
            if (gone[t])
                continue;
            if (c[0] == step.to || c[1] == step.to || c[2] == step.to)
            {
                gone[t] = 1u;
                continue;
            }
            for (int k = 0; k < 3; ++k)
                if (c[k] == step.from)
                    c[k] = step.to;
            around[step.to].push_back(t);
        }
        around[step.from].clear();
        q[step.to].Add(q[step.from]);
        ++age[step.from];
        ++age[step.to];
        auto& near = around[step.to];
        near.erase(std::remove_if(near.begin(), near.end(), [&](uint32_t t) { return gone[t] != 0u; }), near.end());
        std::vector<uint32_t> others;
        for (const uint32_t t : near)
            for (int k = 0; k < 3; ++k)
                if (tri[3u * t + k] != step.to)
                    others.push_back(tri[3u * t + k]);
        std::sort(others.begin(), others.end());
        others.erase(std::unique(others.begin(), others.end()), others.end());
        for (const uint32_t o : others)
            offer(step.to, o);
    }
    std::vector<uint16_t> out;
    for (uint32_t t = 0u; t < triangles; ++t)
        for (int k = 0; !gone[t] && k < 3; ++k)
            out.push_back(vertexOf[tri[3u * t + k]]);
    return out;
}

// The list for a caster on several bones. The bones move, a wheel all the way round, so none hides anything of another one. With
// `standing` the bone with the most triangles, the body, is lit from the sky only; it leans a little.
inline std::vector<uint16_t> CoarseCaster(const CoarseSource& s, const std::vector<uint16_t>& list, uint32_t directions, float texel,
                                          bool bothSides, bool standing, float error)
{
    std::unordered_map<int, std::vector<uint16_t>> bones;
    for (size_t t = 0u; t + 2u < list.size(); t += 3u)
    {
        std::vector<uint16_t>& of = bones[static_cast<int>(s.Bone(list[t]))];
        of.insert(of.end(), list.begin() + static_cast<std::ptrdiff_t>(t), list.begin() + static_cast<std::ptrdiff_t>(t + 3u));
    }
    size_t most = 0u;
    for (const auto& b : bones)
        most = std::max(most, b.second.size());
    std::vector<uint16_t> lit;
    for (const auto& b : bones)
    {
        const bool body = standing && b.second.size() == most;
        const std::vector<uint16_t> part = TrianglesInLight(s, b.second, body ? directions : 2u * directions, body ? -0.1f : -1.0f, texel, bothSides);
        lit.insert(lit.end(), part.begin(), part.end());
    }
    return DrawEdgesTogether(s, lit, error);
}

} // namespace fuelgx
