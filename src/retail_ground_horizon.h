// Ground that hills in front of it hide. Knows no renderer (tests/retail_ground_test.cpp).
#pragma once

#include <arm_neon.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "fuelgx/world_lod.h"
#include "retail_ground_mesh.h"

namespace fuelgx
{
namespace retail_ground
{

// A square piece of ground between two heights.
struct HorizonBlock
{
    float x, z, size; // corner with the lowest coordinates
    float minY, maxY;
    float nearest, farthest; // horizontal distance from the eye
    uint32_t id;
    const BlockPieces* pieces = nullptr; // for RunPieces
};

// The view is divided into columns, each with the steepest slope up to which the ground seen so far fills it. The ground
// of a block is nowhere below its minY, so a line of sight below that slope has met it. The eye must be above the ground.
class GroundHorizon
{
public:
    // Calls hidden(id) for the blocks no line of sight reaches. `forward` is the direction of the view.
    template <typename Hidden>
    void Run(const Vec3f& eye, const Vec3f& forward, std::vector<HorizonBlock>* blocks, Hidden&& hidden)
    {
        const float length = std::sqrt(forward.x * forward.x + forward.z * forward.z);
        if (length < 0.1f || blocks->empty())
            return; // straight down or empty
        const float fx = forward.x / length;
        const float fz = forward.z / length;
        const float colScale = (0.5f * kColumns) / kHalfWidth;
        const float colCenter = 0.5f * kColumns;
        std::fill(m_slope, m_slope + kColumns, -1e30f);

        // Project every block once (4 divides/block instead of 16 across Raise + IsHidden) and keep only blocks that
        // can raise the horizon or be hidden by it.
        const size_t n = blocks->size();
        m_proj.clear();
        m_proj.reserve(n);
        m_nearOrder.clear();
        m_nearOrder.reserve(n);
        m_farOrder.clear();
        m_farOrder.reserve(n);

        for (size_t i = 0; i < n; ++i)
        {
            const HorizonBlock& b = (*blocks)[i];
            const float dx0 = b.x - eye.x;
            const float dz0 = b.z - eye.z;
            const float dx1 = dx0 + b.size;
            const float dz1 = dz0 + b.size;

            const float d00 = dx0 * fx + dz0 * fz;
            const float d10 = dx1 * fx + dz0 * fz;
            const float d01 = dx0 * fx + dz1 * fz;
            const float d11 = dx1 * fx + dz1 * fz;
            if (d00 < 0.5f || d10 < 0.5f || d01 < 0.5f || d11 < 0.5f)
                continue;

            const float c00 = ((dz0 * fx - dx0 * fz) / d00) * colScale + colCenter;
            const float c10 = ((dz0 * fx - dx1 * fz) / d10) * colScale + colCenter;
            const float c01 = ((dz1 * fx - dx0 * fz) / d01) * colScale + colCenter;
            const float c11 = ((dz1 * fx - dx1 * fz) / d11) * colScale + colCenter;

            const float left = std::min(std::min(c00, c10), std::min(c01, c11));
            const float right = std::max(std::max(c00, c10), std::max(c01, c11));
            const float minDepth = std::min(std::min(d00, d10), std::min(d01, d11));
            const float maxDepth = std::max(std::max(d00, d10), std::max(d01, d11));

            const float clLeft = left < 0.0f ? 0.0f : (left > static_cast<float>(kColumns) ? static_cast<float>(kColumns) : left);
            const float clRight = right < 0.0f ? 0.0f : (right > static_cast<float>(kColumns) ? static_cast<float>(kColumns) : right);
            const int32_t raiseFirst = static_cast<int32_t>(std::ceil(clLeft));
            const int32_t raiseLast = static_cast<int32_t>(clRight);
            const bool canRaise = raiseFirst < raiseLast;
            const bool canTest = left >= 0.0f && right < static_cast<float>(kColumns);
            if (!canRaise && !canTest)
                continue;

            const uint32_t pi = static_cast<uint32_t>(m_proj.size());
            Projected p;
            p.nearest = b.nearest;
            p.farthest = b.farthest;
            const float yLo = b.minY - eye.y;
            p.raiseSlope = yLo / (yLo > 0.0f ? maxDepth : minDepth);
            const float yHi = b.maxY - eye.y;
            p.testSlope = yHi / (yHi > 0.0f ? minDepth : maxDepth);
            p.id = b.id;
            p.raiseFirst = static_cast<uint8_t>(raiseFirst);
            p.raiseLast = static_cast<uint8_t>(raiseLast);
            p.testFirst = canTest ? static_cast<uint8_t>(static_cast<int32_t>(left)) : 0u;
            p.testLast = canTest ? static_cast<uint8_t>(static_cast<int32_t>(right)) : 0u;
            m_proj.push_back(p);

            if (canTest)
                m_nearOrder.push_back({FloatSortKey(b.nearest), pi});
            if (canRaise)
                m_farOrder.push_back({FloatSortKey(b.farthest), pi});
        }

        if (m_nearOrder.empty() || m_farOrder.empty())
            return;

        RadixSortKeys(m_nearOrder, m_scratch);
        RadixSortKeys(m_farOrder, m_scratch);

        size_t next = 0;
        const size_t farCount = m_farOrder.size();
        for (const SortKey& nk : m_nearOrder)
        {
            const Projected& block = m_proj[nk.index];
            for (; next < farCount; ++next)
            {
                const Projected& r = m_proj[m_farOrder[next].index];
                if (r.farthest > block.nearest)
                    break;
                const float rs = r.raiseSlope;
                for (uint32_t c = r.raiseFirst; c < r.raiseLast; ++c)
                    if (rs > m_slope[c])
                        m_slope[c] = rs;
            }
            const float ts = block.testSlope;
            bool visible = false;
            for (uint32_t c = block.testFirst; c <= block.testLast; ++c)
            {
                if (ts >= m_slope[c])
                {
                    visible = true;
                    break;
                }
            }
            if (!visible)
                hidden(block.id);
        }
    }

    // The same with 3 x 3 pieces of every block, each between its own lowest and highest point, and twice the columns: a block is hidden
    // when all its pieces are. A crest hides more than a whole block with it, whose lowest point lies at its foot. Blocks are taken from
    // near to far as in Run. Only those that are not hidden as a whole are cut up, and only they can raise the horizon.
    template <typename Hidden>
    void RunPieces(const Vec3f& eye, const Vec3f& forward, const std::vector<HorizonBlock>& blocks, Hidden&& hidden)
    {
        const float length = std::sqrt(forward.x * forward.x + forward.z * forward.z);
        if (length < 0.1f || blocks.empty())
            return;
        const float fx = forward.x / length, fz = forward.z / length;
        std::fill(m_fine, m_fine + kFineColumns, -1e30f);
        const size_t n = blocks.size();
        m_nearOrder.clear();
        m_farOrder.clear();
        m_firstRaise.assign(n, {0u, 0u});
        m_raises.resize(n * (kPieces + 1u));
        for (size_t i = 0; i < n; ++i)
        {
            m_nearOrder.push_back({ShortSortKey(blocks[i].nearest), static_cast<uint32_t>(i)});
            m_farOrder.push_back({ShortSortKey(blocks[i].farthest), static_cast<uint32_t>(i)});
        }
        RadixSortKeys<16>(m_nearOrder, m_scratch);
        RadixSortKeys<16>(m_farOrder, m_scratch);

        RaiseColumns* const first = m_raises.data();
        RaiseColumns* out = first;
        size_t next = 0;
        for (const SortKey& key : m_nearOrder)
        {
            const HorizonBlock& b = blocks[key.index];
            // Blocks that end before this one begins: they come before it in this order, so their pieces are known.
            for (; next < n && blocks[m_farOrder[next].index].farthest <= b.nearest; ++next)
            {
                const RaiseRange range = m_firstRaise[m_farOrder[next].index];
                for (uint32_t k = range.first; k < range.end; ++k)
                    Apply(first[k]);
            }
            const float dx = b.x - eye.x, dz = b.z - eye.z;
            Span whole;
            if (!Project(dx, dz, dx + b.size, dz + b.size, fx, fz, &whole))
                continue; // not all of it is ahead
            const float yLo = b.minY - eye.y, yHi = b.maxY - eye.y;
            const float slope = std::max(yHi * whole.invNear, yHi * whole.invFar);
            const bool inside = whole.left >= 0.0f && whole.right < static_cast<float>(kFineColumns);
            if (inside && Hides(static_cast<uint32_t>(whole.left), static_cast<uint32_t>(whole.right), slope))
            {
                hidden(b.id);
                continue;
            }
            RaiseColumns* const begin = out;
            // One piece will do where less than a pixel of height lies between the lowest and the highest point.
            if (b.maxY - b.minY < kFlat * b.nearest)
            {
                const float most = static_cast<float>(kFineColumns);
                out->slope = std::min(yLo * whole.invNear, yLo * whole.invFar);
                out->first = static_cast<uint16_t>(std::ceil(std::min(std::max(whole.left, 0.0f), most)));
                out->last = static_cast<uint16_t>(std::min(std::max(whole.right, 0.0f), most));
                out += out->first < out->last;
            }
            else if (Cut(b, dx, dz, fx, fz, yLo, inside, &out))
                hidden(b.id);
            m_firstRaise[key.index] = {static_cast<uint32_t>(begin - first), static_cast<uint32_t>(out - first)};
        }
    }
    size_t PieceBytes() const // what RunPieces needs beyond Run
    {
        return m_raises.capacity() * sizeof(RaiseColumns) + m_firstRaise.capacity() * sizeof(RaiseRange);
    }

private:
    struct Span // of a square on the ground: columns, and 1 / depth of its nearest and farthest corner
    {
        float left, right, invNear, invFar;
    };
    struct RaiseColumns
    {
        float slope;
        uint16_t first, last;
    };
    // To the last bits of a float, without the slow divider
    static float32x4_t Inverse(float32x4_t v)
    {
        float32x4_t r = vrecpeq_f32(v);
        r = vmulq_f32(r, vrecpsq_f32(v, r));
        return vmulq_f32(r, vrecpsq_f32(v, r));
    }
    static float Least(float32x4_t v)
    {
        const float32x2_t two = vmin_f32(vget_low_f32(v), vget_high_f32(v));
        return vget_lane_f32(vpmin_f32(two, two), 0);
    }
    static float Most(float32x4_t v)
    {
        const float32x2_t two = vmax_f32(vget_low_f32(v), vget_high_f32(v));
        return vget_lane_f32(vpmax_f32(two, two), 0);
    }
    static bool Project(float x0, float z0, float x1, float z1, float fx, float fz, Span* out) // false: not all of it is ahead
    {
        const float xs[4] = {x0, x1, x0, x1}, zs[4] = {z0, z0, z1, z1};
        const float32x4_t x = vld1q_f32(xs), z = vld1q_f32(zs);
        const float32x4_t depth = vmlaq_n_f32(vmulq_n_f32(x, fx), z, fz);
        if (Least(depth) < 0.5f)
            return false;
        const float32x4_t inv = Inverse(depth);
        const float32x4_t column = vmlaq_f32(vdupq_n_f32(0.5f * kFineColumns), vmlsq_n_f32(vmulq_n_f32(z, fx * kColumnScale), x, fz * kColumnScale), inv);
        *out = {Least(column), Most(column), Most(inv), Least(inv)};
        return true;
    }
    // Does the horizon hide all up to this slope in these columns?
    bool Hides(uint32_t first, uint32_t last, float slope) const
    {
        for (uint32_t c = first; c <= last; ++c)
            if (slope >= m_fine[c])
                return false;
        return true;
    }
    void Apply(const RaiseColumns& r)
    {
        static const float kNone = -1e30f;
        static const uint32_t kUse[8] = {~0u, ~0u, ~0u, ~0u, 0u, 0u, 0u, 0u};
        float* at = m_fine + r.first;
        int32_t left = static_cast<int32_t>(r.last) - static_cast<int32_t>(r.first);
        const float32x4_t slope = vdupq_n_f32(r.slope);
        for (; left >= 4; left -= 4, at += 4)
            vst1q_f32(at, vmaxq_f32(vld1q_f32(at), slope));
        if (left > 0) // columns up to three beyond the last one stay
            vst1q_f32(at, vmaxq_f32(vld1q_f32(at), vbslq_f32(vld1q_u32(kUse + 4 - left), slope, vdupq_n_f32(kNone))));
    }
    // The pieces of a block that lies ahead; true: all are hidden, and nothing is noted. Notes what the others will hide.
    bool Cut(const HorizonBlock& b, float x0, float z0, float fx, float fz, float yLo, bool inside, RaiseColumns** noted) const
    {
        // Four lines between the pieces each way, from the edge with the highest coordinates on
        const float cell = b.size * (1.0f / kBlockPieces);
        static const float kSteps[4] = {3.0f, 2.0f, 1.0f, 0.0f};
        const float32x4_t x = vmlaq_n_f32(vdupq_n_f32(x0), vld1q_f32(kSteps), cell);
        const float32x4_t depthX = vmulq_n_f32(x, fx), acrossX = vmulq_n_f32(x, -fz * kColumnScale);
        const float32x4_t middle = vdupq_n_f32(0.5f * kFineColumns), most = vdupq_n_f32(static_cast<float>(kFineColumns)), zero = vdupq_n_f32(0.0f);
        float32x4_t left[4], right[4], invNear[4], invFar[4]; // of a line of pieces, then of the pieces
        for (int32_t j = 0; j <= kBlockPieces; ++j)
        {
            const float z = z0 + cell * static_cast<float>(kBlockPieces - j);
            const float32x4_t inv = Inverse(vaddq_f32(depthX, vdupq_n_f32(z * fz)));
            const float32x4_t column = vmlaq_f32(middle, vaddq_f32(acrossX, vdupq_n_f32(z * fx * kColumnScale)), inv);
            const float32x4_t inv1 = vextq_f32(inv, inv, 1), column1 = vextq_f32(column, column, 1);
            left[j] = vminq_f32(column, column1);
            right[j] = vmaxq_f32(column, column1);
            invNear[j] = vmaxq_f32(inv, inv1);
            invFar[j] = vminq_f32(inv, inv1);
        }
        const float32x4_t base = vdupq_n_f32(yLo);
        const float step = (b.maxY - b.minY) * (1.0f / 255.0f);
        const uint8x16_t heights = vld1q_u8(b.pieces->low), rest = vld1q_u8(b.pieces->low + 2);
        const uint8x8_t low[3] = {vget_low_u8(heights), vget_low_u8(vextq_u8(heights, heights, 3)), vget_low_u8(vextq_u8(heights, heights, 6))};
        const uint8x8_t high[3] = {vget_low_u8(vextq_u8(rest, rest, 7)), vget_low_u8(vextq_u8(rest, rest, 10)), vget_low_u8(vextq_u8(rest, rest, 13))};
        const auto over = [&](uint8x8_t h) { return vmlaq_n_f32(base, vcvtq_f32_u32(vmovl_u16(vget_low_u16(vmovl_u8(h)))), step); };
        bool open = !inside;
        RaiseColumns* out = *noted;
        for (int32_t j = 0; j < kBlockPieces; ++j)
        {
            const float32x4_t l = vmaxq_f32(vminq_f32(vminq_f32(left[j], left[j + 1]), most), zero), r = vmaxq_f32(vminq_f32(vmaxq_f32(right[j], right[j + 1]), most), zero);
            const float32x4_t nearest = vmaxq_f32(invNear[j], invNear[j + 1]), farthest = vminq_f32(invFar[j], invFar[j + 1]);
            const float32x4_t lo = over(low[j]);
            float raise[4], test[4];
            uint32_t from[4], begin[4], end[4];
            vst1q_f32(raise, vminq_f32(vmulq_f32(lo, nearest), vmulq_f32(lo, farthest)));
            vst1q_u32(begin, vsubq_u32(vdupq_n_u32(kFineColumns), vcvtq_u32_f32(vsubq_f32(most, l)))); // rounded up
            vst1q_u32(end, vcvtq_u32_f32(r));
            if (!open)
            {
                const float32x4_t hi = over(high[j]);
                vst1q_f32(test, vmaxq_f32(vmulq_f32(hi, nearest), vmulq_f32(hi, farthest)));
                vst1q_u32(from, vcvtq_u32_f32(l));
                for (int32_t i = 0; i < kBlockPieces && !open; ++i)
                    open = !Hides(from[i], end[i], test[i]);
            }
            for (int32_t i = 0; i < kBlockPieces; ++i)
            {
                *out = {raise[i], static_cast<uint16_t>(begin[i]), static_cast<uint16_t>(end[i])};
                out += begin[i] < end[i];
            }
        }
        if (open)
            *noted = out;
        return !open;
    }

    static constexpr int32_t kColumns = 128;
    static constexpr int32_t kFineColumns = 2 * kColumns;
    static constexpr uint32_t kPieces = static_cast<uint32_t>(kBlockPieces * kBlockPieces);
    static constexpr float kFlat = 0.002f; // a pixel of a picture 544 high is 0.0024 to 0.0036
    static constexpr float kHalfWidth = 1.5f; // tangent of the half angle the columns cover
    static constexpr float kColumnScale = (0.5f * kFineColumns) / kHalfWidth;

    struct Projected
    {
        float nearest, farthest;
        float raiseSlope, testSlope;
        uint32_t id;
        uint8_t raiseFirst, raiseLast;
        uint8_t testFirst, testLast;
    };
    struct RaiseRange // in m_raises
    {
        uint32_t first, end;
    };
    struct SortKey
    {
        uint32_t key;
        uint32_t index;
    };

    static uint32_t FloatSortKey(float v)
    {
        if (v <= 0.0f)
            return 0u;
        uint32_t bits = 0u;
        std::memcpy(&bits, &v, 4u);
        return bits;
    }

    // 16 bits, 11 of them behind the point: half the work. Blocks that change places by it lose a raise at the most.
    static uint32_t ShortSortKey(float v)
    {
        constexpr uint32_t kOne = 0x3F800000u;
        const uint32_t bits = FloatSortKey(v);
        return bits <= kOne ? 0u : std::min((bits - kOne) >> 12, 0xFFFFu);
    }

    template <int Bits = 32>
    static void RadixSortKeys(std::vector<SortKey>& data, std::vector<SortKey>& tmp)
    {
        const size_t n = data.size();
        if (n < 32u)
        {
            for (size_t i = 1; i < n; ++i)
            {
                const SortKey v = data[i];
                size_t j = i;
                while (j > 0 && data[j - 1].key > v.key)
                {
                    data[j] = data[j - 1];
                    --j;
                }
                data[j] = v;
            }
            return;
        }
        tmp.resize(n);
        SortKey* src = data.data();
        SortKey* dst = tmp.data();
        // Non-negative finite floats: 4 passes of 8 bits sort in exact ascending order.
        for (int shift = 0; shift < Bits; shift += 8)
        {
            uint32_t count[256] = {};
            for (size_t i = 0; i < n; ++i)
                ++count[(src[i].key >> shift) & 0xFFu];
            uint32_t sum = 0u;
            bool trivial = false;
            for (int b = 0; b < 256; ++b)
            {
                if (count[b] == n)
                {
                    trivial = true;
                    break;
                }
                const uint32_t c = count[b];
                count[b] = sum;
                sum += c;
            }
            if (trivial)
                continue;
            for (size_t i = 0; i < n; ++i)
                dst[count[(src[i].key >> shift) & 0xFFu]++] = src[i];
            std::swap(src, dst);
        }
        if (src != data.data())
            data.swap(tmp);
    }

    float m_slope[kColumns] = {};
    float m_fine[kFineColumns + 3] = {}; // Apply writes four at a time
    std::vector<RaiseColumns> m_raises;
    std::vector<RaiseRange> m_firstRaise; // per block
    std::vector<Projected> m_proj;
    std::vector<SortKey> m_nearOrder;
    std::vector<SortKey> m_farOrder;
    std::vector<SortKey> m_scratch;
};

} // namespace retail_ground
} // namespace fuelgx
