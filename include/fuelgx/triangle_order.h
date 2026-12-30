// The triangles of a list in an order in which the chip finds more vertices already worked on (`triorder`). After Forsyth,
// "Linear-Speed Vertex Cache Optimisation" (2006): always the triangle next whose corners were used last, and corners with
// few triangles left first. The size of the chip's cache is not known, and this order needs no exact one: `kept` only says how
// long a vertex is remembered.
#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>

#include <vector>

namespace fuelgx
{

// Same triangles, each with its corners in the same turn. Only for what is not blended: there the order is seen.
class TriangleOrder
{
public:
    static constexpr uint32_t kMostKept = 32u;

    explicit TriangleOrder(uint32_t kept) : m_kept(kept < 4u ? 4u : kept > kMostKept ? kMostKept : kept)
    {
        for (uint32_t i = 0u; i < kMostKept; ++i)
        {
            const float left = i < m_kept && i >= 3u ? 1.0f - static_cast<float>(i - 3u) / static_cast<float>(m_kept - 3u) : 0.0f;
            m_byPlace[i] = i < 3u ? 0.75f : left * sqrtf(left);
        }
        for (uint32_t i = 1u; i < kMostLeft; ++i)
            m_byLeft[i] = 2.0f / sqrtf(static_cast<float>(i));
    }

    void Sort(uint16_t* list, uint32_t count)
    {
        const uint32_t triangles = count / 3u;
        if (triangles < 3u)
            return;
        uint32_t lowest = 0xFFFFu, highest = 0u;
        for (uint32_t i = 0u; i < triangles * 3u; ++i)
        {
            lowest = list[i] < lowest ? list[i] : lowest;
            highest = list[i] > highest ? list[i] : highest;
        }
        const uint32_t vertices = highest - lowest + 1u;
        m_vertex.assign(vertices + 1u, Vertex());
        for (uint32_t i = 0u; i < triangles * 3u; ++i)
            ++m_vertex[list[i] - lowest].left;
        for (uint32_t v = 0u, at = 0u; v < vertices; ++v)
        {
            m_vertex[v].first = at;
            at += m_vertex[v].left;
            m_vertex[v].score = Score(m_vertex[v]);
        }
        m_of.resize(triangles * 3u);
        m_fill.assign(vertices, 0u);
        for (uint32_t i = 0u; i < triangles * 3u; ++i)
        {
            const uint32_t v = list[i] - lowest;
            m_of[m_vertex[v].first + m_fill[v]++] = i / 3u;
        }
        m_done.assign(triangles, 0u);
        m_in.assign(list, list + triangles * 3u);

        uint32_t cache[kMostKept + 3u], cached = 0u, next = 0u, scan = 0u;
        for (uint32_t out = 0u; out < triangles; ++out)
        {
            if (next == kNone)
            {
                while (m_done[scan])
                    ++scan; // the first that is left: neighbours in the file are neighbours on the object
                next = scan;
            }
            m_done[next] = 1u;
            uint32_t fresh[kMostKept + 3u], n = 0u;
            for (uint32_t c = 0u; c < 3u; ++c)
            {
                const uint32_t v = m_in[next * 3u + c] - lowest;
                list[out * 3u + c] = m_in[next * 3u + c];
                Vertex& x = m_vertex[v];
                uint32_t* of = &m_of[x.first];
                for (uint32_t k = 0u; k < x.left; ++k)
                    if (of[k] == next)
                    {
                        of[k] = of[--x.left];
                        break;
                    }
                bool twice = false;
                for (uint32_t k = 0u; k < n; ++k)
                    twice = twice || fresh[k] == v;
                if (!twice)
                    fresh[n++] = v;
            }
            const uint32_t used = n;
            for (uint32_t k = 0u; k < cached; ++k)
            {
                bool again = false;
                for (uint32_t c = 0u; c < used; ++c)
                    again = again || fresh[c] == cache[k];
                if (!again)
                    fresh[n++] = cache[k];
            }
            for (uint32_t k = 0u; k < n; ++k)
            {
                Vertex& x = m_vertex[fresh[k]];
                x.place = k < m_kept ? static_cast<int8_t>(k) : static_cast<int8_t>(-1);
                x.score = Score(x);
            }
            cached = n < m_kept ? n : m_kept;
            memcpy(cache, fresh, cached * sizeof(cache[0]));

            next = kNone;
            float best = -1.0f;
            for (uint32_t k = 0u; k < cached; ++k)
            {
                const Vertex& x = m_vertex[cache[k]];
                for (uint32_t i = 0u; i < x.left; ++i)
                {
                    const uint32_t t = m_of[x.first + i];
                    const float s = m_vertex[m_in[t * 3u] - lowest].score + m_vertex[m_in[t * 3u + 1u] - lowest].score +
                                    m_vertex[m_in[t * 3u + 2u] - lowest].score;
                    if (s > best)
                    {
                        best = s;
                        next = t;
                    }
                }
            }
        }
    }

private:
    static constexpr uint32_t kNone = 0xFFFFFFFFu, kMostLeft = 32u;
    struct Vertex
    {
        uint32_t first = 0u, left = 0u;
        float score = 0.0f;
        int8_t place = -1;
    };
    float Score(const Vertex& v) const
    {
        if (v.left == 0u)
            return -1.0f;
        return (v.place >= 0 ? m_byPlace[v.place] : 0.0f) + m_byLeft[v.left < kMostLeft ? v.left : kMostLeft - 1u];
    }

    uint32_t m_kept;
    float m_byPlace[kMostKept] = {}, m_byLeft[kMostLeft] = {};
    std::vector<Vertex> m_vertex;
    std::vector<uint32_t> m_of, m_fill;
    std::vector<uint8_t> m_done;
    std::vector<uint16_t> m_in;
};

} // namespace fuelgx
