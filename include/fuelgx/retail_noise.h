// fuelgx/retail_noise.h
//
// The noise by place of the PC game (0x00640700): a byte of its permutation table at 12.317513 x + 10.193578 z. It
// decides what grows where and which vehicle of the traffic drives at a place.
#pragma once

#include <math.h>
#include <stdint.h>

namespace fuelgx
{

// Permutation of 0..255 the game builds from its noise seed 0x29 (0x0074E600).
constexpr uint8_t kPlaceNoise[256] = {
    184, 189, 163, 249, 99,  149, 181, 153, 35,  30,  154, 185, 28,  13,  73,  38,  37,  133, 106, 234, 139, 119,
    151, 52,  40,  215, 237, 33,  173, 118, 224, 178, 206, 172, 8,   7,   127, 197, 21,  74,  174, 216, 39,  84,
    41,  144, 165, 105, 171, 176, 131, 11,  49,  104, 146, 239, 158, 198, 242, 212, 152, 18,  100, 228, 209, 32,
    132, 179, 26,  208, 204, 136, 190, 218, 236, 232, 243, 199, 6,   20,  36,  183, 137, 103, 31,  93,  233, 79,
    248, 22,  72,  108, 160, 164, 63,  196, 112, 167, 97,  114, 66,  169, 201, 48,  210, 255, 85,  24,  67,  12,
    203, 156, 96,  56,  140, 87,  220, 57,  244, 142, 50,  124, 77,  213, 116, 145, 17,  194, 200, 192, 60,  68,
    182, 64,  71,  86,  59,  193, 25,  250, 159, 62,  117, 29,  221, 188, 4,   217, 177, 2,   222, 83,  126, 69,
    186, 78,  138, 241, 235, 157, 253, 130, 180, 245, 107, 16,  115, 91,  161, 14,  19,  211, 95,  214, 195, 187,
    27,  76,  202, 227, 5,   54,  148, 252, 75,  92,  9,   70,  44,  0,   240, 43,  166, 90,  135, 23,  219, 125,
    128, 226, 53,  247, 143, 121, 89,  65,  230, 98,  102, 101, 82,  109, 155, 168, 129, 246, 1,   251, 81,  170,
    94,  15,  225, 80,  120, 191, 229, 42,  207, 231, 113, 61,  223, 141, 45,  111, 147, 55,  205, 88,  110, 162,
    34,  10,  175, 58,  122, 47,  150, 254, 123, 46,  134, 51,  238, 3,
};

constexpr float kNoiseByteToUnit = 0.003921569f;
constexpr float kNoiseX = 12.317513f;
constexpr float kNoiseZ = 10.193578f;

// The game runs the x87 unit with rounding towards minus infinity.
inline uint8_t PlaceNoiseByte(double x, double z, double offset = 0.0)
{
    return kPlaceNoise[static_cast<int32_t>(floor(z * kNoiseZ + x * kNoiseX + offset)) & 0xFF];
}

} // namespace fuelgx
