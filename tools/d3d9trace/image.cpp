#include "image.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <zlib.h>

namespace d3dt {

static constexpr uint32_t FourCC(char a, char b, char c, char d) {
    return uint32_t(uint8_t(a)) | uint32_t(uint8_t(b)) << 8 | uint32_t(uint8_t(c)) << 16 | uint32_t(uint8_t(d)) << 24;
}

FormatInfo GetFormat(uint32_t f) {
    switch (f) {
    case 20: return {"R8G8B8", 1, 3};
    case 21: return {"A8R8G8B8", 1, 4};
    case 22: return {"X8R8G8B8", 1, 4};
    case 23: return {"R5G6B5", 1, 2};
    case 25: return {"A1R5G5B5", 1, 2};
    case 26: return {"A4R4G4B4", 1, 2};
    case 28: return {"A8", 1, 1};
    case 32: return {"A8B8G8R8", 1, 4};
    case 34: return {"G16R16", 1, 4};
    case 36: return {"A16B16G16R16", 1, 8};
    case 50: return {"L8", 1, 1};
    case 51: return {"A8L8", 1, 2};
    case 60: return {"V8U8", 1, 2};
    case 75: return {"D24S8", 1, 4};
    case 77: return {"D24X8", 1, 4};
    case 81: return {"L16", 1, 2};
    case 111: return {"R16F", 1, 2};
    case 112: return {"G16R16F", 1, 4};
    case 113: return {"A16B16G16R16F", 1, 8};
    case 114: return {"R32F", 1, 4};
    case 115: return {"G32R32F", 1, 8};
    case 116: return {"A32B32G32R32F", 1, 16};
    case FourCC('D', 'X', 'T', '1'): return {"DXT1", 4, 8};
    case FourCC('D', 'X', 'T', '3'): return {"DXT3", 4, 16};
    case FourCC('D', 'X', 'T', '5'): return {"DXT5", 4, 16};
    case FourCC('A', 'T', 'I', '2'): return {"ATI2", 4, 16};
    default: {
        std::string s;
        for (int k = 0; k < 4; ++k) s.push_back(char(f >> (8 * k)));
        bool text = std::all_of(s.begin(), s.end(), [](char c) { return c >= 32 && c < 127; });
        return {text ? s : std::to_string(f), 1, 0};
    }
    }
}

uint32_t TightPitch(uint32_t format, uint32_t width) {
    FormatInfo i = GetFormat(format);
    return (width + i.block - 1) / i.block * i.bytes;
}
uint32_t Rows(uint32_t format, uint32_t height) {
    unsigned b = GetFormat(format).block;
    return (height + b - 1) / b;
}

static float Half(uint16_t h) {
    int e = (h >> 10) & 31, m = h & 1023;
    float v = e == 0 ? std::ldexp(float(m), -24) : e == 31 ? (m ? NAN : INFINITY) : std::ldexp(float(m + 1024), e - 25);
    return h & 0x8000 ? -v : v;
}

static void ColorBlock(const uint8_t* p, bool dxt1, float out[16][4]) {
    unsigned c0 = p[0] | p[1] << 8, c1 = p[2] | p[3] << 8;
    float c[4][4];
    auto unpack = [](unsigned v, float* o) {
        o[0] = float(v >> 11) / 31;
        o[1] = float((v >> 5) & 63) / 63;
        o[2] = float(v & 31) / 31;
        o[3] = 1;
    };
    unpack(c0, c[0]);
    unpack(c1, c[1]);
    for (int k = 0; k < 4; ++k) {
        if (c0 > c1 || !dxt1) {
            c[2][k] = (2 * c[0][k] + c[1][k]) / 3;
            c[3][k] = (c[0][k] + 2 * c[1][k]) / 3;
        } else {
            c[2][k] = (c[0][k] + c[1][k]) / 2;
            c[3][k] = 0;
        }
    }
    uint32_t bits;
    memcpy(&bits, p + 4, 4);
    for (int n = 0; n < 16; ++n) memcpy(out[n], c[(bits >> (2 * n)) & 3], 16);
}

static void AlphaBlock(const uint8_t* p, int channel, float out[16][4]) {
    float a[8] = {p[0] / 255.f, p[1] / 255.f};
    if (p[0] > p[1]) {
        for (int k = 1; k < 7; ++k) a[k + 1] = (float(7 - k) * a[0] + float(k) * a[1]) / 7;
    } else {
        for (int k = 1; k < 5; ++k) a[k + 1] = (float(5 - k) * a[0] + float(k) * a[1]) / 5;
        a[6] = 0;
        a[7] = 1;
    }
    uint64_t bits = 0;
    memcpy(&bits, p + 2, 6);
    for (int n = 0; n < 16; ++n) out[n][channel] = a[(bits >> (3 * n)) & 7];
}

std::vector<float> Decode(uint32_t format, uint32_t w, uint32_t h, const uint8_t* data, size_t size, uint32_t pitch) {
    FormatInfo info = GetFormat(format);
    std::vector<float> out;
    if (!info.bytes || !w || !h) return out;
    out.assign(size_t(w) * h * 4, 0);
    if (info.block == 4) {
        for (uint32_t by = 0; by * 4 < h; ++by)
            for (uint32_t bx = 0; bx * 4 < w; ++bx) {
                size_t off = size_t(by) * pitch + size_t(bx) * info.bytes;
                if (off + info.bytes > size) continue;
                const uint8_t* p = data + off;
                float px[16][4] = {};
                if (info.name == "DXT1") {
                    ColorBlock(p, true, px);
                } else if (info.name == "DXT3") {
                    ColorBlock(p + 8, false, px);
                    for (int n = 0; n < 16; ++n) px[n][3] = float((p[n / 2] >> (4 * (n & 1))) & 15) / 15;
                } else if (info.name == "DXT5") {
                    ColorBlock(p + 8, false, px);
                    AlphaBlock(p, 3, px);
                } else { // ATI2: first block is Y (green), second X (red); show reconstructed Z in blue
                    AlphaBlock(p, 1, px);
                    AlphaBlock(p + 8, 0, px);
                    for (auto& q : px) {
                        float x = q[0] * 2 - 1, y = q[1] * 2 - 1;
                        q[2] = std::sqrt(std::max(0.f, 1 - x * x - y * y)) * 0.5f + 0.5f;
                        q[3] = 1;
                    }
                }
                for (uint32_t y = 0; y < 4 && by * 4 + y < h; ++y)
                    for (uint32_t x = 0; x < 4 && bx * 4 + x < w; ++x) memcpy(&out[((by * 4 + y) * size_t(w) + bx * 4 + x) * 4], px[y * 4 + x], 16);
            }
        return out;
    }
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x) {
            size_t off = size_t(y) * pitch + size_t(x) * info.bytes;
            if (off + info.bytes > size) continue;
            const uint8_t* p = data + off;
            float* o = &out[(size_t(y) * w + x) * 4];
            uint16_t s[4] = {};
            float f[4] = {};
            memcpy(s, p, std::min<size_t>(8, info.bytes));
            memcpy(f, p, std::min<size_t>(16, info.bytes));
            o[3] = 1;
            switch (format) {
            case 20: case 21: case 22:
                for (int k = 0; k < 3; ++k) o[k] = p[2 - k] / 255.f;
                if (format == 21) o[3] = p[3] / 255.f;
                break;
            case 32: for (int k = 0; k < 4; ++k) o[k] = p[k] / 255.f; break;
            case 23: o[0] = float(s[0] >> 11) / 31; o[1] = float((s[0] >> 5) & 63) / 63; o[2] = float(s[0] & 31) / 31; break;
            case 25: o[0] = float((s[0] >> 10) & 31) / 31; o[1] = float((s[0] >> 5) & 31) / 31; o[2] = float(s[0] & 31) / 31; o[3] = float(s[0] >> 15); break;
            case 26: o[0] = float((s[0] >> 8) & 15) / 15; o[1] = float((s[0] >> 4) & 15) / 15; o[2] = float(s[0] & 15) / 15; o[3] = float(s[0] >> 12) / 15; break;
            case 28: o[0] = o[1] = o[2] = 1; o[3] = p[0] / 255.f; break;
            case 50: o[0] = o[1] = o[2] = p[0] / 255.f; break;
            case 51: o[0] = o[1] = o[2] = p[0] / 255.f; o[3] = p[1] / 255.f; break;
            case 60: o[0] = float(int8_t(p[0])) / 254.f + .5f; o[1] = float(int8_t(p[1])) / 254.f + .5f; o[2] = 1; break;
            case 81: o[0] = o[1] = o[2] = float(s[0]) / 65535; break;
            case 34: o[0] = float(s[0]) / 65535; o[1] = float(s[1]) / 65535; break;
            case 36: for (int k = 0; k < 4; ++k) o[k] = float(s[k]) / 65535; break;
            case 111: o[0] = o[1] = o[2] = Half(s[0]); break;
            case 112: o[0] = Half(s[0]); o[1] = Half(s[1]); break;
            case 113: for (int k = 0; k < 4; ++k) o[k] = Half(s[k]); break;
            case 114: o[0] = o[1] = o[2] = f[0]; break;
            case 115: o[0] = f[0]; o[1] = f[1]; break;
            case 116: memcpy(o, f, 16); break;
            default: return {};
            }
        }
    return out;
}

static void Put32(std::vector<uint8_t>& v, uint32_t x) {
    for (int s = 24; s >= 0; s -= 8) v.push_back(uint8_t(x >> s));
}
static void Chunk(std::vector<uint8_t>& out, const char* type, const std::vector<uint8_t>& data) {
    Put32(out, uint32_t(data.size()));
    size_t at = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    Put32(out, uint32_t(crc32(0, out.data() + at, uInt(out.size() - at))));
}
static bool WriteFile(const std::string& path, const std::vector<uint8_t>& data) {
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    return fclose(f) == 0 && ok;
}

bool WritePng(const std::string& path, const std::vector<float>& rgba, uint32_t w, uint32_t h) {
    std::vector<uint8_t> raw;
    raw.reserve((size_t(w) * 4 + 1) * h);
    for (uint32_t y = 0; y < h; ++y) {
        raw.push_back(0);
        for (uint32_t x = 0; x < w * 4; ++x) {
            float v = rgba[size_t(y) * w * 4 + x];
            raw.push_back(uint8_t(std::lround((v > 0 ? std::min(v, 1.f) : 0.f) * 255)));
        }
    }
    uLongf size = compressBound(uLong(raw.size()));
    std::vector<uint8_t> z(size);
    if (compress2(z.data(), &size, raw.data(), uLong(raw.size()), 3) != Z_OK) return false;
    z.resize(size);
    std::vector<uint8_t> out = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'}, head;
    Put32(head, w);
    Put32(head, h);
    head.insert(head.end(), {8, 6, 0, 0, 0});
    Chunk(out, "IHDR", head);
    Chunk(out, "IDAT", z);
    Chunk(out, "IEND", {});
    return WriteFile(path, out);
}

bool WriteDds(const std::string& path, uint32_t format, const std::vector<MipData>& mips) {
    if (mips.empty()) return false;
    uint32_t h[32] = {0x20534444, 124, 0x1007 | 0x20000, mips[0].height, mips[0].width, TightPitch(format, mips[0].width), 0, uint32_t(mips.size())};
    h[19] = 32;
    h[27] = 0x1000 | (mips.size() > 1 ? 0x400008 : 0);
    struct Mask { uint32_t f, flags, bits, r, g, b, a; };
    static const Mask kMasks[] = {
        {21, 0x41, 32, 0xFF0000, 0xFF00, 0xFF, 0xFF000000}, {22, 0x40, 32, 0xFF0000, 0xFF00, 0xFF, 0}, {23, 0x40, 16, 0xF800, 0x7E0, 0x1F, 0},
        {25, 0x41, 16, 0x7C00, 0x3E0, 0x1F, 0x8000}, {26, 0x41, 16, 0xF00, 0xF0, 0xF, 0xF000}, {28, 2, 8, 0, 0, 0, 0xFF},
        {50, 0x20000, 8, 0xFF, 0, 0, 0}, {51, 0x20001, 16, 0xFF, 0, 0, 0xFF00}, {60, 0x80000, 16, 0xFF, 0xFF00, 0, 0}};
    auto m = std::find_if(std::begin(kMasks), std::end(kMasks), [&](const Mask& x) { return x.f == format; });
    if (m != std::end(kMasks)) {
        h[20] = m->flags; h[22] = m->bits; h[23] = m->r; h[24] = m->g; h[25] = m->b; h[26] = m->a;
    } else { // FourCC codes and float formats, which DDS stores as their D3DFORMAT number
        h[20] = 4;
        h[21] = format;
    }
    std::vector<uint8_t> out(reinterpret_cast<uint8_t*>(h), reinterpret_cast<uint8_t*>(h) + 128);
    for (auto& mip : mips) {
        uint32_t tight = TightPitch(format, mip.width);
        for (uint32_t y = 0; y < Rows(format, mip.height); ++y) {
            size_t off = size_t(y) * mip.pitch;
            if (off + tight <= mip.data->size()) out.insert(out.end(), mip.data->begin() + long(off), mip.data->begin() + long(off + tight));
            else out.resize(out.size() + tight);
        }
    }
    return WriteFile(path, out);
}

} // namespace d3dt
