// Draws a menu screen of the original on the Mac, from the retail data of a game directory, without an emulator.
//   tools/menu_preview.sh GAME_DIR OUT.ppm WIDTH HEIGHT [option...]
// Options, applied in this order: bg=FILE.ppm  mode=free|camp|career|challenge  hub=N  stars=N  fuel=N  known=N
//   vehicle=MESH_ID_...  won=RACE:STARS  at=X,Z,YAW  result=PAGE (1 to 4: a page after a race, with made-up times; kind=0 to 2, lost=1)  then in the order given: show=TAB,VIEW,SELECTION  popup=N
//   keys=UDLRXOlrST (T: Square)  time=SECONDS  stick=X,Y,ZOOM,SECONDS (the map)
// Numbers of tabs, views and pop-ups: the enums in fuelgx/menu_screens.h. The output holds retail pictures: keep it out
// of the repository.

#include "fuelgx/dpc_loader.h"
#include "fuelgx/language.h"
#include "fuelgx/menu_game_data.h"
#include "fuelgx/race_results.h"
#include "fuelgx/race_rtc.h"
#include "fuelgx/world_scene.h"
#include "fuelgx/world_streaming.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

using namespace fuelgx;

namespace
{

struct Picture
{
    int w = 0, h = 0, format = 0;
    bool additive = false;
    std::vector<uint8_t> rgba;
};

// DXT1 (14), DXT3 (15), DXT5, first level.
Picture Decode(const uint8_t* p, int w, int h, int format)
{
    Picture out;
    out.w = w;
    out.h = h;
    out.format = format;
    out.rgba.assign(static_cast<size_t>(w * h * 4), 255u);
    for (int by = 0; by < h; by += 4)
        for (int bx = 0; bx < w; bx += 4)
        {
            int alpha[16];
            std::fill(alpha, alpha + 16, 255);
            if (format == 15)
            {
                for (int i = 0; i < 16; ++i)
                    alpha[i] = ((p[i / 2] >> ((i & 1) * 4)) & 15) * 17;
                p += 8;
            }
            else if (format >= 16)
            {
                const int a0 = p[0], a1 = p[1];
                uint64_t bits = 0;
                for (int i = 0; i < 6; ++i)
                    bits |= static_cast<uint64_t>(p[2 + i]) << (8 * i);
                for (int i = 0; i < 16; ++i)
                {
                    const int c = static_cast<int>((bits >> (3 * i)) & 7u);
                    if (c < 2)
                        alpha[i] = c == 0 ? a0 : a1;
                    else if (a0 > a1)
                        alpha[i] = ((8 - c) * a0 + (c - 1) * a1) / 7;
                    else
                        alpha[i] = c == 6 ? 0 : (c == 7 ? 255 : ((6 - c) * a0 + (c - 1) * a1) / 5);
                }
                p += 8;
            }
            const int c0 = p[0] | p[1] << 8, c1 = p[2] | p[3] << 8;
            const uint32_t bits = static_cast<uint32_t>(p[4] | p[5] << 8 | p[6] << 16) | static_cast<uint32_t>(p[7]) << 24;
            p += 8;
            int c[4][3];
            for (int k = 0; k < 2; ++k)
            {
                const int v = k == 0 ? c0 : c1;
                c[k][0] = (v >> 11) * 255 / 31;
                c[k][1] = ((v >> 5) & 63) * 255 / 63;
                c[k][2] = (v & 31) * 255 / 31;
            }
            const bool cut = format == 14 && c0 <= c1;
            for (int k = 0; k < 3; ++k)
            {
                c[2][k] = cut ? (c[0][k] + c[1][k]) / 2 : (2 * c[0][k] + c[1][k]) / 3;
                c[3][k] = cut ? 0 : (c[0][k] + 2 * c[1][k]) / 3;
            }
            for (int i = 0; i < 16; ++i)
            {
                const int x = bx + i % 4, y = by + i / 4;
                if (x >= w || y >= h)
                    continue;
                const uint32_t s = (bits >> (2 * i)) & 3u;
                uint8_t* q = &out.rgba[static_cast<size_t>((y * w + x) * 4)];
                for (int k = 0; k < 3; ++k)
                    q[k] = static_cast<uint8_t>(c[s][k]);
                q[3] = static_cast<uint8_t>(cut && s == 3u ? 0 : alpha[i]);
            }
        }
    return out;
}

struct Assets
{
    SharedArchiveCatalog shared;
    dpc::ResourceRegistry registry;
    MenuFont font[2]; // small, big
    std::vector<Picture> fontPages[2];
    Picture pad, vita;
    std::map<uint32_t, Picture> materials;
    size_t missing = 0;

    void SetFont(const dpc::LoadedFont* f, int which)
    {
        std::vector<MenuGlyph> glyphs;
        for (unsigned i = 0; i < f->rawGlyphCount; ++i)
        {
            const auto& g = f->rawGlyphs[i];
            glyphs.push_back({g.charKey, g.materialIndex, g.descentOffset, g.x0, g.y0, g.x1, g.y1});
        }
        font[which].Set(std::move(glyphs));
        for (unsigned i = 0; i < f->pageCount; ++i)
        {
            const auto* b = f->pages[i].bitmap;
            fontPages[which].push_back(b ? Decode(b->pixels, static_cast<int>(b->width()), static_cast<int>(b->height()), static_cast<int>(b->formatCode())) : Picture());
        }
    }

    bool Open(const std::string& root)
    {
        const dpc::Archive* a = nullptr;
        if (!shared.AddArchive((root + "/DATAS/SHARED.DPC").c_str()) ||
            !registry.LoadArchiveFromFile((root + "/DATAS/FONTES.DPC").c_str(), &a, nullptr) || a->fontCount == 0u)
            return false;
        SetFont(a->fonts[a->fontCount - 1u], 0);
        SetFont(a->fonts[0], 1);
        pad.w = kMenuPadCell * static_cast<int>(MenuPadSymbol::Count);
        pad.h = kMenuPadCell;
        pad.rgba.resize(static_cast<size_t>(pad.w * pad.h * 4));
        DrawMenuPadSymbols(pad.rgba.data(), pad.w);
        vita.w = kMenuVitaTexelsW;
        vita.h = kMenuVitaTexelsH;
        vita.rgba.resize(static_cast<size_t>(vita.w * vita.h * 4));
        DrawMenuVita(vita.rgba.data(), vita.w);
        return true;
    }

    const Picture* Material(uint32_t id)
    {
        const auto it = materials.find(id);
        if (it != materials.end())
            return it->second.w ? &it->second : nullptr;
        Picture& t = materials[id];
        DpcMaterial m;
        DpcBitmap b;
        if (shared.FindMaterialByLinkId(shared.FindMaterialLinkByName(id), &m) && shared.FetchBitmapByLinkId(m.textureLinkIds[0], &b))
        {
            t = Decode(b.pixels.data(), static_cast<int>(b.width), static_cast<int>(b.height), static_cast<int>(b.formatCode));
            t.additive = (m.flags & 0x1000u) != 0u;
            return &t;
        }
        ++missing;
        return nullptr;
    }
};

struct Canvas
{
    int w, h;
    std::vector<float> rgb;
    Canvas(int width, int height) : w(width), h(height), rgb(static_cast<size_t>(width * height * 3), 0.0f) {}

    bool Load(const char* path)
    {
        FILE* f = std::fopen(path, "rb");
        int fw = 0, fh = 0, max = 0;
        if (!f || std::fscanf(f, "P6 %d %d %d", &fw, &fh, &max) != 3 || fw != w || fh != h)
        {
            if (f)
                std::fclose(f);
            return false;
        }
        std::fgetc(f);
        std::vector<uint8_t> b(rgb.size());
        const size_t n = std::fread(b.data(), 1u, b.size(), f);
        std::fclose(f);
        for (size_t i = 0; i < n; ++i)
            rgb[i] = static_cast<float>(b[i]) / 255.0f;
        return true;
    }

    bool Save(const char* path) const
    {
        FILE* f = std::fopen(path, "wb");
        if (!f)
            return false;
        std::fprintf(f, "P6\n%d %d\n255\n", w, h);
        for (float v : rgb)
            std::fputc(static_cast<int>(std::min(1.0f, std::max(0.0f, v)) * 255.0f + 0.5f), f);
        return std::fclose(f) == 0;
    }

    void Draw(Assets* assets, const MenuQuad& q)
    {
        const Picture* t = nullptr;
        float u0 = q.u0, v0 = q.v0, u1 = q.u1, v1 = q.v1;
        if (q.source == MenuQuadSource::Material)
        {
            t = assets->Material(q.id);
            if (!t)
                return;
            u0 *= static_cast<float>(t->w);
            u1 *= static_cast<float>(t->w);
            v0 *= static_cast<float>(t->h);
            v1 *= static_cast<float>(t->h);
        }
        else if (q.source == MenuQuadSource::SmallFont || q.source == MenuQuadSource::BigFont)
            t = &assets->fontPages[q.source == MenuQuadSource::BigFont ? 1 : 0][q.id];
        else if (q.source == MenuQuadSource::PadSymbol)
        {
            t = &assets->pad;
            u0 = (u0 + static_cast<float>(q.id)) * kMenuPadCell;
            u1 = (u1 + static_cast<float>(q.id)) * kMenuPadCell;
            v0 *= kMenuPadCell;
            v1 *= kMenuPadCell;
        }
        else if (q.source == MenuQuadSource::Vita)
        {
            t = &assets->vita;
            u0 *= static_cast<float>(t->w), u1 *= static_cast<float>(t->w);
            v0 *= static_cast<float>(t->h), v1 *= static_cast<float>(t->h);
        }
        const float ax = q.x[1] - q.x[0], ay = q.y[1] - q.y[0], bx = q.x[3] - q.x[0], by = q.y[3] - q.y[0];
        const float det = ax * by - ay * bx;
        if (std::fabs(det) < 1e-9f)
            return;
        const bool triangle = q.x[2] == q.x[3] && q.y[2] == q.y[3]; // the map fills with these
        const int xMin = std::max(0, static_cast<int>(std::floor(*std::min_element(q.x, q.x + 4))));
        const int xMax = std::min(w - 1, static_cast<int>(std::ceil(*std::max_element(q.x, q.x + 4))));
        const int yMin = std::max(0, static_cast<int>(std::floor(*std::min_element(q.y, q.y + 4))));
        const int yMax = std::min(h - 1, static_cast<int>(std::ceil(*std::max_element(q.y, q.y + 4))));
        for (int y = yMin; y <= yMax; ++y)
            for (int x = xMin; x <= xMax; ++x)
            {
                float sum[4] = {};
                for (int k = 0; k < 4; ++k) // four samples a pixel
                {
                    const float px = static_cast<float>(x) + (k & 1 ? 0.75f : 0.25f) - q.x[0];
                    const float py = static_cast<float>(y) + (k & 2 ? 0.75f : 0.25f) - q.y[0];
                    const float s = (px * by - py * bx) / det, r = (ax * py - ay * px) / det;
                    if (s < 0.0f || r < 0.0f || s >= 1.0f || r >= 1.0f || (triangle && s + r >= 1.0f))
                        continue;
                    float c[4] = {1.0f, 1.0f, 1.0f, 1.0f};
                    if (t)
                        Sample(*t, u0 + (u1 - u0) * s - 0.5f, v0 + (v1 - v0) * r - 0.5f, c);
                    const float a = c[3] * q.color.a;
                    sum[0] += c[0] * q.color.r * a;
                    sum[1] += c[1] * q.color.g * a;
                    sum[2] += c[2] * q.color.b * a;
                    sum[3] += a;
                }
                float* o = &rgb[static_cast<size_t>((y * w + x) * 3)];
                const float keep = t && t->additive ? 1.0f : 1.0f - sum[3] * 0.25f;
                for (int k = 0; k < 3; ++k)
                    o[k] = std::min(1.0f, o[k] * keep + sum[k] * 0.25f);
            }
    }

    static void Sample(const Picture& t, float u, float v, float* c)
    {
        const int iu = static_cast<int>(std::floor(u)), iv = static_cast<int>(std::floor(v));
        const float fu = u - static_cast<float>(iu), fv = v - static_cast<float>(iv);
        std::fill(c, c + 4, 0.0f);
        for (int k = 0; k < 4; ++k)
        {
            const int x = std::min(t.w - 1, std::max(0, iu + (k & 1))), y = std::min(t.h - 1, std::max(0, iv + (k >> 1)));
            const float weight = (k & 1 ? fu : 1.0f - fu) * (k & 2 ? fv : 1.0f - fv);
            for (int i = 0; i < 4; ++i)
                c[i] += weight * static_cast<float>(t.rgba[static_cast<size_t>((y * t.w + x) * 4 + i)]) / 255.0f;
        }
    }
};

std::string ReadFile(const std::string& path)
{
    std::string s;
    if (FILE* f = std::fopen(path.c_str(), "rb"))
    {
        char b[65536];
        for (size_t n; (n = std::fread(b, 1u, sizeof(b), f)) > 0u;)
            s.append(b, n);
        std::fclose(f);
    }
    return s;
}

uint32_t KeyOf(char c)
{
    switch (c)
    {
    case 'U': return kMenuUp;
    case 'D': return kMenuDown;
    case 'L': return kMenuLeft;
    case 'R': return kMenuRight;
    case 'X': return kMenuAccept;
    case 'O': return kMenuBack;
    case 'l': return kMenuPrevTab;
    case 'r': return kMenuNextTab;
    case 'S': return kMenuStart;
    case 'T': return kMenuTarget;
    default: return 0u;
    }
}

const char* TextOf(void* user, int32_t id) { return static_cast<const MenuTexts*>(user)->Get(id); }

const char* Option(int argc, char** argv, const char* name)
{
    const size_t n = std::strlen(name);
    for (int i = 5; i < argc; ++i)
        if (std::strncmp(argv[i], name, n) == 0 && argv[i][n] == '=')
            return argv[i] + n + 1;
    return nullptr;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 5)
        return std::fprintf(stderr, "usage: menu_preview GAME_DIR OUT.ppm WIDTH HEIGHT [option...]\n"), 2;
    const std::string root = argv[1];
    static Assets assets;
    MenuScript script;
    MenuTexts texts;
    if (!assets.Open(root) || !script.Open((root + "/GameTsc/Interface/InterfacesInfosPacked.tsc").c_str()) ||
        texts.Load(ReadFile(root + "/trtext/" + (Option(argc, argv, "lang") ? Option(argc, argv, "lang") : "tt01") + ".pc")) == 0u)
        return std::fprintf(stderr, "game data not found\n"), 1;

    CareerCatalog career;
    VehicleSpecDatabase specs;
    const std::string hubs = ReadFile(root + "/GameTsc/Story/hubinfos.tsc");
    ParseHubInfosFromTscText(hubs.data(), hubs.size(), &career);
    LoadVehicleSpecDatabaseFromDir(root.c_str(), &specs);
    std::vector<RaceCourse> careerCourses, challengeCourses, worldCourses;
    ExtractMissionCoursesFromDpcFile((root + "/WORLD/USA1.DPC").c_str(), &worldCourses);
    ParseEmdCoursesFromTscFile((root + "/GameTsc/Story/miss_official.tsc").c_str(), &careerCourses);
    ParseEmdCoursesFromTscFile((root + "/GameTsc/Story/missChallenge.tsc").c_str(), &challengeCourses);
    // The camps stand in the world file; the poi list gives heliports and vista points.
    const std::string poi = ReadFile(root + "/GameTsc/Story/poi.tsc");
    ParsePoiFromTscText(poi.data(), poi.size(), &career);
    {
        WorldScene world;
        RaceCourseObjects objects;
        std::vector<Usa1HubCampSpawn> camps;
        if (LoadCourseSceneFromDpcFile((root + "/WORLD/USA1.DPC").c_str(), &world, &objects))
            ExtractUsa1HubCampSpawnsFromWorldScene(world, &camps);
        for (const Usa1HubCampSpawn& c : camps)
            for (HubInfo& h : career.hubs)
                if (h.nameCrc == c.hubNameCrc)
                    h.campPos = c.startPos, h.hasCampPos = true;
    }
    std::vector<PlayableEvent> events;
    BuildPlayableEventListWithChallenges(career, worldCourses, careerCourses, challengeCourses, &events);
    const std::string pois = ReadFile(root + "/GameTsc/Story/poi.tsc");
    ParsePoiFromTscText(pois.data(), pois.size(), &career);
    std::vector<int32_t> playable(specs.entries.size());
    for (size_t i = 0; i < playable.size(); ++i)
        playable[i] = static_cast<int32_t>(i);

    PlayerProfileSave profile;
    MenuGameSources src;
    src.career = &career;
    src.profile = &profile;
    src.specs = &specs;
    src.texts = &texts;
    src.events = &events;
    src.careerCourses = &careerCourses;
    src.challengeCourses = &challengeCourses;
    src.worldCourses = &worldCourses;
    src.playableOfSpec = &playable;
    GiveStarterVehicles(src, &profile);
    const auto number = [&](const char* name, int fallback) { const char* v = Option(argc, argv, name); return v ? std::atoi(v) : fallback; };
    profile.totalStars = static_cast<uint32_t>(number("stars", 0));
    profile.totalFuel = static_cast<uint32_t>(number("fuel", 0));
    for (int i = 0; i < number("known", 3); ++i)
        profile.MarkChallengeKnown(static_cast<uint32_t>(i));
    if (const char* won = Option(argc, argv, "won"))
        if (const char* colon = std::strrchr(won, ':'))
        {
            CourseRecordSave r;
            r.courseCrc = ConstZounaNameId(std::string(won, colon).c_str());
            r.medal = r.careerStarsEarned = static_cast<uint8_t>(std::atoi(colon + 1));
            profile.records.push_back(r);
        }
    const char* vehicleName = Option(argc, argv, "vehicle");
    const int32_t vehicle = specs.FindEntryByMeshId(vehicleName ? vehicleName : "MESH_ID_BUGGY_OFF_3");
    MenuMode mode = MenuMode::Camp;
    if (const char* m = Option(argc, argv, "mode"))
        mode = !std::strcmp(m, "free") ? MenuMode::FreeRide : (!std::strcmp(m, "career") ? MenuMode::CareerRace : (!std::strcmp(m, "challenge") ? MenuMode::ChallengeRace : MenuMode::Camp));

    MenuLayout layout;
    layout.screenW = static_cast<float>(std::atoi(argv[3]));
    layout.screenH = static_cast<float>(std::atoi(argv[4]));
    layout.small = &assets.font[0];
    layout.big = &assets.font[1];
    layout.text = &TextOf;
    layout.user = &texts;
    Canvas canvas(std::atoi(argv[3]), std::atoi(argv[4]));
    if (const char* bg = Option(argc, argv, "bg"))
        if (!canvas.Load(bg))
            std::fprintf(stderr, "background not used: %s\n", bg);

    MenuGameData data;
    BuildMenuGameData(src, mode, static_cast<uint32_t>(number("hub", 0)), static_cast<uint32_t>(std::max(0, vehicle)), &data);
    if (const int music = number("music", -1); music >= 0) // the option MUSIC, and `files` of the player's own
        data.musicPacks = number("packs", 1) != 0, data.options.musicChoice = music, data.musicFiles[0] = static_cast<uint32_t>(number("files", 0)), data.musicFiles[1] = static_cast<uint32_t>(number("racefiles", 0)),
        data.options.mineVolume = number("mine", 0); // place in kMineVolumes
    if (const char* lang = Option(argc, argv, "lang"))
        SetPortLanguage(std::atoi(lang + 2));
    std::printf("races %zu challenges %zu camps %zu vehicles %zu texts %zu\n", data.career.size(), data.challenges.size(),
                data.camps.size(), data.vehicles.size(), texts.count());
    // The player stands at the camp of `hub`, or at at=X,Z,YAW.
    data.map.hasPlayer = true;
    const HubInfo* here = static_cast<size_t>(number("hub", 0)) < career.hubs.size() ? &career.hubs[static_cast<size_t>(number("hub", 0))] : nullptr;
    if (here)
        data.map.player = {here->campPos.x, here->campPos.z};
    if (const char* at = Option(argc, argv, "at"))
        std::sscanf(at, "%f,%f,%f", &data.map.player.x, &data.map.player.z, &data.map.playerYaw);
    MenuScreens menu(&script, &TextOf, &texts);
    menu.Open(std::move(data));
    for (int i = 5; i < argc; ++i)
    {
        int a = 0, b = 0, c = 0;
        if (std::sscanf(argv[i], "show=%d,%d,%d", &a, &b, &c) == 3)
            menu.Show(static_cast<MenuTab>(a), static_cast<MenuView>(b), c);
        else if (std::sscanf(argv[i], "popup=%d", &a) == 1)
            menu.ShowPopup(static_cast<MenuPopup>(a));
        else if (std::strncmp(argv[i], "keys=", 5u) == 0)
            for (const char* k = argv[i] + 5; *k; ++k)
            {
                const MenuEvent ev = menu.Step(layout, KeyOf(*k), 1.0f / 30.0f);
                std::printf("%c: tab %d view %d sel %d popup %d event %d value %d extra %d sound %d\n", *k, static_cast<int>(menu.tab()),
                            static_cast<int>(menu.screen()), menu.selection(), static_cast<int>(menu.popup()),
                            static_cast<int>(ev.kind), ev.value, ev.extra, static_cast<int>(ev.sound));
            }
        else if (std::strncmp(argv[i], "stick=", 6u) == 0)
        {
            float x = 0.0f, y = 0.0f, z = 0.0f, t = 0.0f;
            std::sscanf(argv[i] + 6, "%f,%f,%f,%f", &x, &y, &z, &t);
            menu.SetMapSticks(x, y, z);
            for (; t > 0.0f; t -= 1.0f / 30.0f)
                menu.Step(layout, 0u, 1.0f / 30.0f);
            menu.SetMapSticks(0.0f, 0.0f, 0.0f);
        }
        else if (std::strncmp(argv[i], "time=", 5u) == 0)
            for (float t = static_cast<float>(std::atof(argv[i] + 5)); t > 0.0f; t -= 1.0f / 30.0f)
                menu.Step(layout, 0u, 1.0f / 30.0f);
    }
    std::vector<MenuQuad> quads;
    menu.Build(layout, &quads);
    RaceResults results(&script, &TextOf, &texts);
    if (const int page = number("result", 0); page > 0 && !menu.data().career.empty())
    {
        const MenuRace& race = menu.data().career.front();
        RaceResultData r;
        r.kind = static_cast<RaceResultKind>(number("kind", 0));
        r.won = number("lost", 0) == 0;
        r.timeSec = 83.45f;
        r.reward[0] = RaceRewardState::NotWon;
        r.reward[1] = RaceRewardState::New;
        r.reward[2] = RaceRewardState::Earlier;
        if (r.kind == RaceResultKind::Challenge)
            r.reward[0] = RaceRewardState::New;
        for (int i = 0; i < 3; ++i)
            r.fuel[i] = race.fuel[i];
        r.fuelTotal = 4321;
        const uint32_t picture = menu.data().vehicles.empty() ? 0u : menu.data().vehicles.front().picture;
        r.ranking = {{"PLAYER", 83.45f, true, picture}, {"DRIVER 2", 85.1f, false, picture}, {"DRIVER 3", 0.0f, false, 0u}};
        r.raceName = race.nameTt >= 0 && texts.Get(race.nameTt) ? texts.Get(race.nameTt) : race.name;
        r.location = "Offshore Shack";
        r.campName = "Offshore Shack";
        r.typeTt = race.typeTt;
        r.vehicleTt = race.vehicleTt;
        r.entrants = race.entrants;
        if (const int unlock = number("unlock", -1); unlock >= 0)
        {
            r.unlocks = {{static_cast<RaceUnlockKind>(unlock), "PREVIEW NAME"}};
            r.newCamps = {"CAMP ONE", "CAMP TWO"};
            r.campLevel = number("level", 2);
        }
        results.Open(std::move(r));
        for (int i = 1; i < page; ++i)
            results.Step(kMenuAccept);
        results.Build(layout, &quads);
    }
    for (const MenuQuad& q : quads)
        canvas.Draw(&assets, q);
    std::vector<uint32_t> needed;
    if (results.isOpen())
        results.CollectMaterials(&needed);
    else
        menu.CollectMaterials(&needed);
    size_t unlisted = 0u;
    for (const auto& m : assets.materials)
        unlisted += std::find(needed.begin(), needed.end(), m.first) == needed.end() ? 1u : 0u;
    size_t full = 0u, trimmed = 0u;
    for (const uint32_t id : needed)
        if (assets.Material(id))
        {
            const Picture& p = assets.materials[id];
            const size_t blocks = static_cast<size_t>((p.w + 3) / 4) * static_cast<size_t>((p.h + 3) / 4) * (p.format == 14 ? 8u : 16u);
            full += blocks;
            trimmed += std::max(p.w, p.h) > 256 ? blocks / 4u : blocks;
            if (Option(argc, argv, "list"))
                std::printf("  %08x %dx%d format %d\n", id, p.w, p.h, p.format);
        }
    std::printf("texture bytes %zu, trimmed to 256 texels %zu\n", full, trimmed);
    std::printf("quads %zu, materials %zu (missing in the archive %zu, not announced %zu), unknown script lines %u\n", quads.size(),
                needed.size(), assets.missing, unlisted, script.unknownLines());
    return canvas.Save(argv[2]) ? 0 : 1;
}
