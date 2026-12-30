#pragma once
// What the draws before this one worked out: for the same question (material, shader, flags, lights ...) the programs, flags and
// textures are the same again. Drawn with it: gxm_drawgame.cpp, tunable "drawmemo". Fixed size, nothing is reserved while driving.

#include <cstdint>
#include <cstring>

namespace fuelgx
{
namespace drawmemo
{

constexpr uint32_t kQuestionWords = 23u;
constexpr uint32_t kTextures = 8u;

struct Question
{
    uint32_t w[kQuestionWords] = {};
    bool operator==(const Question& o) const { return memcmp(w, o.w, sizeof(w)) == 0; }
    uint32_t Hash() const
    {
        uint32_t h = 2166136261u;
        for (const uint32_t x : w)
            h = (h ^ x) * 16777619u;
        return h ^ h >> 15;
    }
};

// A texture that stays the same for as long as the serial number of its slot does.
struct Texture
{
    uint16_t slot = 0u, serial = 0u;
    uint8_t sampler = 0u; // which one of the pixel program
    uint8_t minFilter = 0u, magFilter = 0u, addrU = 0u, addrV = 0u, unused = 0u;
    uint16_t mipFilter = 0u;
    float lodBias = 0.0f;
    bool operator==(const Texture& o) const { return memcmp(this, &o, sizeof(o)) == 0; }
};
static_assert(sizeof(Texture) == 16u, "no padding: compared byte by byte");

struct Answer
{
    const void *vertexInfo = nullptr, *vertexEntry = nullptr, *pixelInfo = nullptr;
    void* pixelProgram = nullptr; // null: no answer
    uint32_t flags = 0u;
    uint16_t pixel = 0u, basePixel = 0u, variant = 0u;
    uint8_t declaration = 0u, textures = 0u;
    uint8_t beam = 0u; // headcull counts: 1 the pair has a night form, 2 and it was taken
    Texture texture[kTextures];

    bool operator==(const Answer& o) const
    {
        if (vertexInfo != o.vertexInfo || vertexEntry != o.vertexEntry || pixelInfo != o.pixelInfo || pixelProgram != o.pixelProgram ||
            flags != o.flags || pixel != o.pixel || basePixel != o.basePixel || variant != o.variant || declaration != o.declaration ||
            textures != o.textures || beam != o.beam)
            return false;
        for (uint32_t i = 0u; i < textures; ++i)
            if (!(texture[i] == o.texture[i]))
                return false;
        return true;
    }
};

// Two places for each question. A question that finds both taken puts the older one out.
template <uint32_t kEntries>
class Table
{
    static_assert(kEntries >= 2u && (kEntries & (kEntries - 1u)) == 0u, "a power of two");

public:
    void Drop()
    {
        for (Entry& e : entries_)
            e.answer.pixelProgram = nullptr;
    }

    // Null: not known. `serials`: of all texture slots; null: an answer counts even though its textures are gone (test).
    const Answer* Find(const Question& q, uint32_t hash, const uint16_t* serials)
    {
        for (uint32_t way = 0u; way < 2u; ++way)
        {
            Entry& e = entries_[(hash ^ way) & (kEntries - 1u)];
            if (!e.answer.pixelProgram || e.hash != hash || !(e.question == q))
                continue;
            for (uint32_t i = 0u; serials && i < e.answer.textures; ++i)
                if (serials[e.answer.texture[i].slot] != e.answer.texture[i].serial)
                    return nullptr;
            e.used = ++clock_;
            return &e.answer;
        }
        return nullptr;
    }

    void Store(const Question& q, uint32_t hash, const Answer& a)
    {
        Entry* to = nullptr;
        for (uint32_t way = 0u; way < 2u; ++way)
        {
            Entry& e = entries_[(hash ^ way) & (kEntries - 1u)];
            const bool same = e.answer.pixelProgram && e.hash == hash && e.question == q;
            if (same || !to || !e.answer.pixelProgram || (to->answer.pixelProgram && clock_ - e.used > clock_ - to->used))
                to = &e;
            if (same)
                break;
        }
        to->question = q;
        to->hash = hash;
        to->answer = a;
        to->used = ++clock_;
    }

private:
    struct Entry
    {
        uint32_t hash = 0u, used = 0u;
        Question question;
        Answer answer;
    };
    Entry entries_[kEntries];
    uint32_t clock_ = 0u;
};

} // namespace drawmemo
} // namespace fuelgx
