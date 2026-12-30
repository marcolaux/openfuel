// The signs at vista points. See vista_signs.h.
#include "fuelgx/vista_signs.h"

#include <algorithm>
#include <cmath>

namespace fuelgx
{

void AddVistaSign(uint32_t lod, const Vec3f& ground, bool found, std::vector<MovedObjects::Piece>* out)
{
    if (lod == 0u)
        return;
    MovedObjects::Piece piece;
    piece.lodLinkId = lod;
    piece.hollow = true;
    piece.clip = found ? kVistaClipWaving : kVistaClipRolledUp;
    piece.world = {};
    piece.world.m[0] = piece.world.m[5] = piece.world.m[10] = piece.world.m[15] = 1.0f;
    piece.world.m[12] = ground.x;
    piece.world.m[13] = ground.y;
    piece.world.m[14] = ground.z;
    out->push_back(piece);
}

void FadeVistaSigns(uint32_t lod, const Vec3f& player, std::vector<MovedObjects::Piece>* signs)
{
    constexpr float kPerMetre = 0.05f, kLeast = 0.1f; // 0x00996158, 0x0099648C
    for (MovedObjects::Piece& piece : *signs)
        if (piece.lodLinkId == lod && piece.hollow && piece.clip == kVistaClipWaving)
        {
            const float far = std::hypot(player.x - piece.world.m[12], player.z - piece.world.m[14]);
            piece.alpha = std::min(std::max(far * kPerMetre, kLeast), 1.0f);
        }
}

} // namespace fuelgx
