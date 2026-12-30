// film_player.h - plays one film of the copied PC game (.bik) with the decoder of src/bink_pipeline.h. Vita only. A program
// that was built without FFmpeg (tools/build_ffmpeg_vita.sh) opens none and says so in the log.
//
// The picture is a hardware YUV texture of the 2D draws; it needs no shader program of its own. All memory is taken in Open
// and given back in Close, and Close says what was left over. When a film plays and how it is skipped: film_rules.h.
#pragma once

#include "fuelgx/film_rules.h"

#include <cstdint>
#include <memory>

namespace fuelgx
{

class Renderer;
struct EngineMaterial;

class FilmPlayer
{
public:
    FilmPlayer();
    ~FilmPlayer();
    FilmPlayer(const FilmPlayer&) = delete;
    FilmPlayer& operator=(const FilmPlayer&) = delete;

    // Anything but Plays: one line in the log says why. `volume` 0 to 1.
    // `soundTrack`: of a film with several, from 0.
    // `withSoundOnly`: NotNow when there is a film but just now no sound for it; else it plays without.
    FilmStart Open(const char* path, float volume, int soundTrack, bool withSoundOnly);
    // Once a picture, before drawing: takes the next frame when it is time for it. False: over, or broken.
    bool Step();
    // Fills the screen, the proportions stay. `light` 0 (black) to 1.
    void Draw(Renderer* r, const EngineMaterial* solid, float light);
    void Close();

    float Seconds() const; // since the first frame
    bool TooSlow() const;  // the film ended because the console cannot decode it in time

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

#ifdef FUELGX_HAVE_FFMPEG
// Console test: decodes the first `pictures` pictures of a film as fast as it goes, shows nothing, one log line.
void MeasureBinkFilm(const char* path, int workers, int pictures);
#endif

} // namespace fuelgx
