// The film over the way back onto the track: which moment is seen, how long the world stands still, and what the player
// loses of the race's clock. The game's own archive is checked when it is there.

#include "fuelgx/put_back_film.h"
#include "fuelgx/race_flight_sound.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

using namespace fuelgx;

namespace
{
int checks = 0, failures = 0;
void Check(bool ok, const char* what)
{
    ++checks;
    if (!ok)
        ++failures, std::printf("FAIL: %s\n", what);
}

constexpr float kStep = 1.0f / 60.0f;

struct Seen
{
    float all = 0.0f, world = 0.0f, longestJump = 0.0f, movedAt = -1.0f, last = -1.0f;
    bool ran = true; // no picture without the film between its start and its end
};

// Pictures of `steps` steps each; loading ends `loads` seconds after the move.
Seen Play(PutBackClock& clock, int steps, float loads)
{
    Seen s;
    VehicleRecovery r;
    r.active = true;
    ++r.count;
    float sinceMove = 0.0f, before = 0.0f;
    while (r.active && s.all < 60.0f)
    {
        const float dt = kStep * static_cast<float>(steps);
        const bool holds = clock.Hold(r, dt, s.movedAt >= 0.0f && sinceMove < loads);
        for (int i = 0; i < (holds ? 0 : steps); ++i)
        {
            r.time += kStep;
            s.world += kStep;
            r.active = r.time < VehicleRecovery::kDuration;
            if (s.movedAt < 0.0f && r.time >= VehicleRecovery::kMoveTime)
                s.movedAt = clock.Time(r);
            if (clock.Stops(r))
                break;
        }
        s.all += dt;
        sinceMove += s.movedAt >= 0.0f ? dt : 0.0f;
        const float t = clock.Time(r);
        s.ran = s.ran && (t >= 0.0f || !r.active);
        if (r.active)
            s.last = t;
        if (t > before && !(before >= PutBackClock::kLoopStart && before < PutBackClock::kLoopEnd)) // where nothing moves
            s.longestJump = std::max(s.longestJump, t - before);
        before = t;
    }
    return s;
}

void TestClock()
{
    PutBackClock clock;
    VehicleRecovery none;
    Check(clock.Time(none) < 0.0f && !clock.Hold(none, kStep, true) && !clock.Stops(none), "no way back, no film");
    for (int round = 0; round < 2; ++round) // the second one starts from nothing again
        for (const int steps : {1, 2, 3})
        {
            const Seen s = Play(clock, steps, 0.0f);
            Check(s.ran && s.all > 1.9f && s.all < 2.15f, "about 2 s when nothing loads");
            Check(std::fabs(s.world - 1.457f) < 0.03f, "the race loses 1.46 s");
            Check(s.movedAt > 0.96f && s.movedAt < 1.0f, "moved behind the covered picture");
            Check(s.last > 1.9f && s.last <= 2.0f && s.longestJump < 0.12f, "runs to its end without a jump");
        }
    const Seen slow = Play(clock, 2, 2.0f);
    Check(std::fabs(slow.world - 1.457f) < 0.03f && slow.all > 3.9f && slow.all < 4.15f, "a slow place costs no time of the race");
    const Seen never = Play(clock, 2, 1000.0f);
    Check(never.all < 0.97f + PutBackClock::kLongestWait + 0.7f && never.last > 1.9f, "a place that never gets complete ends the wait");
    VehicleRecovery r;
    r.active = true;
    r.time = VehicleRecovery::kMoveTime;
    clock.Hold(none, kStep, false);
    for (int i = 0; i < 200; ++i)
    {
        Check(clock.Hold(r, kStep, true), "waits");
        const float t = clock.Time(r);
        Check(t >= VehicleRecovery::kMoveTime && t < PutBackClock::kLoopEnd, "the covered part repeats");
    }
}

double StripArea(const std::vector<Vec2f>& s)
{
    double area = 0.0;
    for (size_t i = 2u; i < s.size(); ++i)
        area += 0.5 * std::fabs((s[i - 1u].x - s[i - 2u].x) * (s[i].y - s[i - 2u].y) - (s[i].x - s[i - 2u].x) * (s[i - 1u].y - s[i - 2u].y));
    return area;
}

void TestAlpha()
{
    double through = 1.0;
    for (uint32_t i = 0u; i < 18u; ++i)
        through *= 1.0 - PutBackLayerAlpha(0.1f, i) / 255.0;
    Check(std::fabs(through - std::pow(0.9, 18.0)) * 255.0 < 0.05, "18 layers let through as much as 18 tenths");
    Check(PutBackLayerAlpha(1.0f, 0u) == 255u && PutBackLayerAlpha(1.0f, 1u) == 255u && PutBackLayerAlpha(0.0f, 1u) == 0u, "all and nothing");
}

// The black sheet and its shadow as strips: the same planes and the same area as the triangles of the file.
void TestLayers(const char* path, const std::vector<PutBackPart>& parts)
{
    const std::unique_ptr<DpcScene> scene(new DpcScene());
    Check(LoadDpcSceneFromFile(path, scene.get()), "its meshes are read");
    uint32_t sheets = 0u;
    for (const PutBackPart& part : parts)
    {
        const DpcMesh* mesh = scene->FindMesh(part.meshLink);
        if (!mesh || mesh->groups.size() != 2u || mesh->groups[1].primCount != 3168u)
            continue;
        ++sheets;
        const std::vector<PutBackLayer> front = PutBackLayers(*mesh, mesh->groups[0]), shadow = PutBackLayers(*mesh, mesh->groups[1]);
        Check(front.size() == 19u && shadow.size() == 18u, "the sheet, and 18 copies behind it");
        size_t points = 0u;
        for (const PutBackLayer& l : shadow)
        {
            points += l.strip.size();
            Check(l.y < -0.1f && std::fabs(StripArea(l.strip) - StripArea(shadow[0].strip)) < 1e-3 && StripArea(l.strip) > 15.0, "each as large as the first");
        }
        Check(points < 3168u * 3u, "fewer points than corners of triangles");
        std::printf("put_back_film_test: %u points for 3168 triangles, area %.3f\n", static_cast<unsigned>(points), StripArea(shadow[0].strip));

        DpcMesh bent = *mesh; // a corner out of its plane: the draw stays as it is
        const DpcDrawGroup& g = bent.groups[1];
        float y = 5.0f;
        std::memcpy(&bent.vbs[g.vbIndex].bytes[static_cast<size_t>(bent.ibs[g.ibIndex].indices[g.startIndex] + g.baseVertexIndex) * bent.vbs[g.vbIndex].stride + 4u], &y, 4u);
        Check(PutBackLayers(bent, g).empty(), "not when a triangle is tilted");
    }
    Check(sheets == 1u, "the sheet is found");
}

void TestFile(const char* path)
{
    RtcScene scene;
    Check(LoadRtcSceneFromFile(path, &scene) && scene.sequences.size() == 1u, "the film is read");
    const std::vector<PutBackPart> parts = PutBackParts(scene);
    Check(parts.size() == 13u, "13 objects");
    if (scene.sequences.empty())
        return;
    Check(std::fabs(scene.sequences[0].durationSec - 2.0f) < 0.01f, "2 s");
    for (const PutBackPart& p : parts)
    {
        Mat4 a = {}, b = {};
        Check(EvaluateRtcNodeWorld(scene, 0u, p.nodeCrc, 0.0f, &a) && EvaluateRtcNodeWorld(scene, 0u, p.nodeCrc, 1.2f, &b), "placed");
        Check(p.meshLink != 0u, "with a mesh");
    }
    RtcCameraPose cam;
    Check(EvaluateRtcCamera(scene, 0u, 1.2f, &cam) && std::fabs(cam.eye.z + 1.355f) < 0.01f && cam.forward.z > 0.99f, "seen from its camera");
    TestLayers(path, parts);
    SoundRef sound;
    SoundRef* const found[] = {&sound};
    Check(FindArchiveSounds(path, &kPutBackSound, found, 1u) && sound.bytes == 194560u, "with its sound");
}
} // namespace

int main()
{
    TestClock();
    TestAlpha();
    const char* home = std::getenv("HOME");
    const std::string game = std::string(home ? home : "") + "/Projects/fuel-game/RTC/TR_DEATH.DPC";
    if (FILE* f = std::fopen(game.c_str(), "rb"))
    {
        std::fclose(f);
        TestFile(game.c_str());
    }
    std::printf("put_back_film_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
