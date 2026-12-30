// The picture of a camera, pixel by pixel, for host tests that ask what is seen of the ground (hill_pieces_test.cpp, lake_bed_test.cpp).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstring>

#include "fuelgx/world_lod.h"
#include "hill_cameras.h"

namespace fuelgx
{

constexpr int kW = 960, kH = 544;

struct Lens
{
    Vec3f eye, right, up, forward;
    float tanX, tanY;
    Vec4f planes[4];
};

inline Vec3f Unit(const Vec3f& v)
{
    const float l = 1.0f / std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    return {v.x * l, v.y * l, v.z * l};
}
inline Vec3f Cross(const Vec3f& a, const Vec3f& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float Dot(const Vec3f& a, const Vec3f& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

inline Lens MakeLens(const HillCamera& c)
{
    Lens l;
    l.eye = {c.eye[0], c.eye[1], c.eye[2]};
    l.forward = Unit({c.target[0] - c.eye[0], c.target[1] - c.eye[1], c.target[2] - c.eye[2]});
    l.right = Unit(Cross({0.0f, 1.0f, 0.0f}, l.forward));
    l.up = Cross(l.forward, l.right);
    l.tanY = std::tan(c.fovY * 0.00872664626f);
    l.tanX = l.tanY * kW / kH;
    for (int i = 0; i < 4; ++i)
    {
        const Vec3f& side = i < 2 ? l.right : l.up;
        const float sign = (i & 1) ? -1.0f : 1.0f, t = i < 2 ? l.tanX : l.tanY;
        const Vec3f n = Unit({l.forward.x * t + side.x * sign, l.forward.y * t + side.y * sign, l.forward.z * t + side.z * sign});
        l.planes[i] = {n.x, n.y, n.z, -Dot(n, l.eye)};
    }
    return l;
}

// Calls pixel(index, 1 / depth) for the pixel centres in a triangle.
template <typename Pixel>
void Raster(const Lens& l, const Vec3f* p, Pixel&& pixel)
{
    constexpr float kNearPlane = 0.25f;
    float in[3][3], v[4][3];
    for (int i = 0; i < 3; ++i)
    {
        const Vec3f d = {p[i].x - l.eye.x, p[i].y - l.eye.y, p[i].z - l.eye.z};
        in[i][0] = Dot(d, l.right) / l.tanX;
        in[i][1] = Dot(d, l.up) / l.tanY;
        in[i][2] = Dot(d, l.forward);
    }
    int n = 0;
    for (int i = 0; i < 3; ++i)
    {
        const float *a = in[i], *b = in[(i + 1) % 3];
        if (a[2] >= kNearPlane)
            std::memcpy(v[n++], a, sizeof(v[0]));
        if ((a[2] >= kNearPlane) != (b[2] >= kNearPlane))
        {
            const float k = (kNearPlane - a[2]) / (b[2] - a[2]);
            for (int j = 0; j < 3; ++j)
                v[n][j] = a[j] + k * (b[j] - a[j]);
            ++n;
        }
    }
    double s[4][3];
    for (int i = 0; i < n; ++i)
    {
        s[i][0] = (v[i][0] / v[i][2] * 0.5 + 0.5) * kW;
        s[i][1] = (0.5 - v[i][1] / v[i][2] * 0.5) * kH;
        s[i][2] = 1.0 / v[i][2];
    }
    for (int k = 1; k + 1 < n; ++k)
    {
        const double *a = s[0], *b = s[k], *c = s[k + 1];
        const double area = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
        if (area == 0.0)
            continue;
        const auto clampTo = [](double x, int hi) { return static_cast<int>(std::min(std::max(x, 0.0), static_cast<double>(hi))); };
        const int x0 = clampTo(std::floor(std::min({a[0], b[0], c[0]}) - 0.5), kW), x1 = clampTo(std::ceil(std::max({a[0], b[0], c[0]}) + 0.5), kW);
        const int y0 = clampTo(std::floor(std::min({a[1], b[1], c[1]}) - 0.5), kH), y1 = clampTo(std::ceil(std::max({a[1], b[1], c[1]}) + 0.5), kH);
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x)
            {
                const double X = x + 0.5, Y = y + 0.5;
                const double w1 = ((X - a[0]) * (c[1] - a[1]) - (Y - a[1]) * (c[0] - a[0])) / area;
                const double w2 = ((b[0] - a[0]) * (Y - a[1]) - (b[1] - a[1]) * (X - a[0])) / area;
                constexpr double kEdge = -1e-9; // both triangles at an edge have its pixels
                if (w1 >= kEdge && w2 >= kEdge && 1.0 - w1 - w2 >= kEdge)
                    pixel(y * kW + x, static_cast<float>(a[2] + w1 * (b[2] - a[2]) + w2 * (c[2] - a[2])));
            }
    }
}

} // namespace fuelgx
