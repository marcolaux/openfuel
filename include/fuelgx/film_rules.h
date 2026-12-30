// film_rules.h - when the films of the original play and how one is skipped (FUEL.exe 0x0073AA90, 0x0058A920, 0x00481E40).
// No SDK in here: tests/film_rules_test.cpp. The player is film_player.h.
#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>

namespace fuelgx
{

inline constexpr const char* kFilmFolder = "ux0:data/fuel/VIDEOS/720P/"; // of the copied game
inline constexpr const char* kIntroFilm = "Intro";
inline constexpr const char* kTitleFilm = "VIDGMPL";

// Any button seen after the first quarter of a second counts, but the film shows at least 1.5 s; then the picture goes black
// within a second while the sound goes on, and the film is over.
class FilmSkip
{
public:
    static constexpr float kListensFrom = 0.25f, kShowsAtLeast = 1.5f, kFade = 1.0f;

    // `seconds`: how far the film is.
    void Step(float seconds, bool anyButton)
    {
        asked_ = asked_ || (anyButton && seconds > kListensFrom);
        if (asked_ && fadeFrom_ < 0.0f && seconds > kShowsAtLeast)
            fadeFrom_ = seconds;
        if (fadeFrom_ >= 0.0f)
            light_ = std::clamp(1.0f - (seconds - fadeFrom_) / kFade, 0.0f, 1.0f);
    }
    float Light() const { return light_; } // of the picture
    bool Skipped() const { return fadeFrom_ >= 0.0f; }
    bool Over() const { return light_ <= 0.0f; }

private:
    bool asked_ = false;
    float fadeFrom_ = -1.0f, light_ = 1.0f;
};

// The film of a zone has the name of its camp, "Lake Powell" -> "Lake_Powell".
inline std::string ZoneFilm(std::string_view camp)
{
    std::string name(camp);
    std::replace(name.begin(), name.end(), ' ', '_');
    return name;
}

// What came of starting a film.
enum class FilmStart
{
    Plays,  // it was shown, to its end or until it was skipped
    Never,  // nothing to show: no file, a broken one, a program without the decoder, a console too slow for films
    NotNow, // the file is there, but it did not open, or there was no memory: another time it may
};

// The zones whose film is still to be shown, a bit for each. A zone owes its film from the first visit of its camp on. It
// plays on the next arrival in that zone, in the free ride or at the camp, not before a race; mostly that is the first visit
// itself. In a new game the menu opens in the first zone before the world is loaded, so there it is the first way out of it.
// A film that cannot be shown just then stays owed until the next arrival.
class OwedFilms
{
public:
    void Owe(uint32_t zone) { zones_ |= Bit(zone); }
    bool Owed(uint32_t zone) const { return (zones_ & Bit(zone)) != 0u; }
    // The player arrives in `zone`: is its film to be tried now? Once for each arrival, and Tried says what came of it.
    bool DueAt(uint32_t zone, bool race) const { return !race && Owed(zone); }
    // True: it is settled.
    bool Tried(uint32_t zone, FilmStart start)
    {
        if (start == FilmStart::NotNow)
            return false;
        zones_ &= ~Bit(zone);
        return true;
    }
    // The visited zones for the save. `startZone`, where the next game begins, is left out while its film is owed: that game
    // visits the camp again before its menu opens, and so owes the film again. Any other zone would miss its races and marks
    // until the player came to its camp, so it is saved as visited, and its film is owed only until this game ends.
    uint32_t VisitedToSave(uint32_t visited, uint32_t startZone) const { return visited & ~(zones_ & Bit(startZone)); }

private:
    static uint32_t Bit(uint32_t zone) { return zone < 32u ? 1u << zone : 0u; }
    uint32_t zones_ = 0u;
};

inline std::string FilmFile(std::string_view film) { return std::string(kFilmFolder) + std::string(film) + ".bik"; }

// The title film alone has a sound track per language. `text`: number of the text file (ttNN); the track, from 0. Others: English.
inline int FilmAudioTrack(std::string_view film, int text)
{
    return (film == kTitleFilm && text >= 2 && text <= 5) ? (text - 1) : 0;
}

enum class FilmMode : int
{
    Off = 0,
    Player = 1,  // not in the runs of the tests: they never wait for a film
    Scripts = 2, // in a scripted normal start too
    All = 3,     // as 2, and every film in a row after the first one (memory check)
};

inline bool FilmsPlay(int mode, bool automated, bool scripted)
{
    return mode >= static_cast<int>(scripted ? FilmMode::Scripts : FilmMode::Player) && !automated;
}

} // namespace fuelgx
