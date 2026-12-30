// D3D9 texture formats: names, sizes, decoding, PNG and DDS files.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace d3dt {

struct FormatInfo {
    std::string name;
    unsigned block = 1;  // 4 for block compressed formats
    unsigned bytes = 0;  // per pixel or per block; 0 = unknown
};
FormatInfo GetFormat(uint32_t format);
uint32_t TightPitch(uint32_t format, uint32_t width);
uint32_t Rows(uint32_t format, uint32_t height);

// RGBA float pixels, empty when the format is unknown.
std::vector<float> Decode(uint32_t format, uint32_t width, uint32_t height, const uint8_t* data, size_t size, uint32_t pitch);
bool WritePng(const std::string& path, const std::vector<float>& rgba, uint32_t width, uint32_t height);

struct MipData {
    uint32_t width, height, pitch;
    const std::vector<uint8_t>* data;
};
bool WriteDds(const std::string& path, uint32_t format, const std::vector<MipData>& mips);

} // namespace d3dt
