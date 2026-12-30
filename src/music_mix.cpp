// fuelgx/music_mix.cpp
#include "fuelgx/music_mix.h"

#include "fuelgx/fuel_audio.h"

#include <algorithm>

namespace fuelgx
{

namespace
{
constexpr float kRestFade = 4.0f;    // In a rest, which lasts about nine seconds
constexpr float kLateFade = 12.0f;   // None has come in time
constexpr float kChoiceFade = 2.5f;  // The player has changed the option and waits for it
constexpr float kCoverFade = 0.25f;  // While the picture goes to black
constexpr float kArriveFade = 0.8f;  // Shorter than MusicManager waits after a Restart. The song of the loading screen
constexpr float kHalfSong = 53.0f;   // The songs of freeride.wav last 65 to 130 seconds
} // namespace

float MusicMix::Chance()
{
    random_ ^= random_ << 13;
    random_ ^= random_ >> 17;
    random_ ^= random_ << 5;
    return static_cast<float>(random_ >> 8) / 16777216.0f;
}

void MusicMix::Forget()
{
    if (piece_ != Piece::None && length_ > 0.0f && age_ > 0.0f)
    {
        const size_t k = static_cast<size_t>(piece_) - 1u;
        seen_[k] = std::min(seen_[k] + 1.0f, 200.0f);
        mean_[k] += (age_ - mean_[k]) / seen_[k];
    }
    piece_ = next_ = Piece::None;
}

// The files of this place cannot be played: something else is drawn.
void MusicMix::None(uint32_t place)
{
    length_ = 0.0f; // This was no piece
    Forget();
    if (place == MyMusic::kRace)
        raceDrawn_ = false;
}

void MusicMix::Begin(Piece piece)
{
    Forget();
    piece_ = piece;
    age_ = leaving_ = quiet_ = 0.0f;
    level_ = 1.0f;
    length_ = kShortest + (kLongest - kShortest) * Chance();
    ++pieces_;
}

// Every draw stands alone. `byTime`: the shares are of the time, so a kind whose pieces last longer is drawn less often.
MusicMix::Piece MusicMix::Draw(MusicChoice choice, bool packs, bool files, bool byTime)
{
    if (choice != MusicChoice::All)
        return choice == MusicChoice::Procedural && packs ? Piece::Procedural : Piece::Original;
    const MusicShares& s = kMusicShares[packs][files];
    const float w[3] = {s.original / (byTime ? mean_[0] : 1.0f), s.procedural / (byTime ? mean_[1] : 1.0f), s.mine / (byTime ? mean_[2] : 1.0f)};
    const float at = Chance() * (w[0] + w[1] + w[2]);
    return at < w[1] ? Piece::Procedural : (at < w[1] + w[2] ? Piece::Mine : Piece::Original);
}

MusicMix::Do MusicMix::Decide(const Seen& s)
{
    Do out;
    const auto draw = [&] { return Draw(s.choice, s.there, s.files, true); };
    const auto can = [&](Piece p) { // What was drawn a while ago may be gone
        return p == Piece::Procedural ? s.there && s.choice != MusicChoice::Original : p == Piece::Mine ? s.files && s.choice == MusicChoice::All : p == Piece::Original;
    };
    const auto begin = [&](Piece p) {
        Begin(p);
        out.startSong = p == Piece::Original;
        out.procedural = p == Piece::Procedural;
        out.file = p == Piece::Mine;
        return out;
    };
    if (!s.here)
    {
        Forget();
        return out;
    }
    if (piece_ == Piece::Procedural && !s.open && age_ > 0.0f) // Closed for a jump or a film: what comes now is a new piece
        Forget();
    if (piece_ == Piece::Mine && !can(piece_))
        Forget();
    if (piece_ == Piece::None)
    {
        const Piece first = draw();
        if (first != Piece::Original && s.songPlays) // Which gives way first
        {
            piece_ = Piece::Original;
            age_ = length_ = 0.0f; // It counts as none
            next_ = first;
            leaving_ = leaves_ = out.fadeSong = kArriveFade;
            return out;
        }
        begin(first);
        out.startSong = false; // The manager plays already, or begins on its own
        return out;
    }
    age_ += s.dt;

    if (piece_ == Piece::Mine)
    {
        out.file = true;
        return out;
    }
    if (piece_ == Piece::Original)
    {
        if (leaving_ > 0.0f)
        {
            leaving_ -= s.dt;
            if (leaving_ <= 0.0f)
                return begin(next_ != Piece::Original && can(next_) ? next_ : draw());
        }
        else if (s.there && s.choice == MusicChoice::Procedural)
        {
            next_ = Piece::Procedural;
            leaving_ = leaves_ = out.fadeSong = kChoiceFade;
        }
        else if (s.choice == MusicChoice::All && s.songLeft <= kRestFade && age_ + s.songLeft >= length_ - kHalfSong)
        {
            const Piece next = draw();
            if (next == Piece::Original)
                Begin(next); // The next song simply follows
            else
            {
                next_ = next;
                leaving_ = leaves_ = out.fadeSong = std::max(s.songLeft, 0.5f);
            }
        }
        return out;
    }

    // The generated music
    if (leaving_ > 0.0f && s.choice == MusicChoice::Procedural)
        leaving_ = 0.0f; // It stays after all
    if (leaving_ > 0.0f)
    {
        leaving_ -= s.dt;
        level_ = std::min(level_, std::max(leaving_, 0.0f) / leaves_);
        if (leaving_ <= 0.0f)
            return begin(next_ != Piece::Procedural && can(next_) ? next_ : Piece::Original);
    }
    else
    {
        level_ = std::min(1.0f, level_ + s.dt / kChoiceFade);
        if (s.choice == MusicChoice::Original)
            leaving_ = leaves_ = kChoiceFade * level_;
        else if (s.choice == MusicChoice::All)
        {
            if (next_ == Piece::None && age_ >= length_ - kEarly)
                next_ = draw();
            const bool goes = next_ != Piece::None && next_ != Piece::Procedural;
            quiet_ = s.rests || (s.light && age_ >= length_) ? quiet_ + s.dt : 0.0f;
            if (goes && quiet_ > 0.6f) // What is made now is heard half a second later
            {
                leaving_ = leaves_ = kRestFade;
                ++rested_;
            }
            else if (goes && age_ >= length_ + kLate)
            {
                leaving_ = leaves_ = kLateFade;
                ++unrested_;
            }
            else if (next_ == Piece::Procedural && age_ >= length_)
                Begin(Piece::Procedural); // It simply goes on
        }
        else
            next_ = Piece::None;
        leaving_ = std::max(leaving_, 0.0f);
    }
    out.procedural = true;
    out.gain = level_ * level_ * (3.0f - 2.0f * level_);
    return out;
}

void MusicMix::Step(const Input& in, AudioMixer* mixer, MusicPlayer* songs, MusicManager* manager, ProceduralMusicPlayer* made, MyMusic* mine,
                    const char* pack, const char* otherPack)
{
    manager->SetVaried(in.choice == MusicChoice::All);
    for (UserMusicPlayer& p : mine->player)
    {
        p.SetVolume(MineVolume(in.choice, in.mineVolume));
        p.Update();
    }
    UserMusicPlayer& file = mine->player[place_];
    const uint32_t place = in.race ? MyMusic::kRace : MyMusic::kRide;
    const bool drawn = in.choice == MusicChoice::All && (in.race ? raceFile_ : piece_ == Piece::Mine);
    const bool wanted = (in.choice == MusicChoice::Mine || drawn) && (in.here || in.race);
    if (in.choice != MusicChoice::Mine && in.choice != MusicChoice::All)
        noFiles_[MyMusic::kRide] = noFiles_[MyMusic::kRace] = false; // Looked for again when it is chosen again
    // Memory and decoders go some frames after the sound. The game's songs need not wait for that, the next file and the music for races do.
    mineHolds_ = !mine->player[MyMusic::kRide].Released() || !mine->player[MyMusic::kRace].Released();
    if (mine_ && !file.Active()) // Stopped here, closed from outside, or it has found nothing
    {
        mine_ = false;
        noFiles_[place_] = (in.choice == MusicChoice::Mine || in.choice == MusicChoice::All) && (file.State() == UserMusicState::Nothing || file.State() == UserMusicState::Failed);
        if (noFiles_[place_])
            None(place_);
        Forget();
        songFades_ = 0.0f;
        manager->Restart(songs);
    }
    if (mine_)
    {
        age_ += in.dt;
        if (!mineEnds_ && (!wanted || place != place_ || in.cover > 0.0f)) // A race and the free ride after it begin with a file of their own
        {
            mineEnds_ = true;
            file.Stop(in.cover >= 1.0f || !(in.here || in.race) ? 0.0f : in.cover > 0.0f ? kCoverFade : kChoiceFade);
        }
        return;
    }
    if (wanted && !noFiles_[place] && !procedural_ && in.cover <= 0.0f)
    {
        if (mineHolds_)
            fileWaits_ = songs->Playing() ? 0.0f : fileWaits_ + in.dt;
        else if (songs->Playing() && songFades_ <= 0.0f)
            songs->Stop(songFades_ = kChoiceFade);
        else if (songs->Playing() && songFades_ > in.dt)
            songFades_ -= in.dt;
        else
        {
            if (!drawn)
                Forget();
            songFades_ = 0.0f;
            songs->Stop(0.0f);
            place_ = place;
            mine_ = mine->player[place].Start(mixer, MyMusic::kFolder[place], seed_);
            noFiles_[place] = !mine_;
            fileWaits_ = 0.0f;
            if (mine_ && drawn && in.here)
                mine->player[place].LastFile(); // One piece is one file
            if (!mine_)
                None(place);
            mineEnds_ = false;
        }
        return;
    }
    songFades_ = fileWaits_ = 0.0f;
    Seen s;
    s.choice = in.choice == MusicChoice::Mine ? MusicChoice::Original : in.choice; // The generated music makes room as for a song
    s.here = in.here;
    failed_ = failed_ && in.choice != MusicChoice::Original; // Looked for again when the option has been off
    s.there = in.packs && !failed_;
    s.files = in.files && !noFiles_[place];
    s.open = made->IsOpen();
    s.songPlays = songs->Playing();
    s.dt = in.dt;
    if (in.choice == MusicChoice::All && in.here && !s.open)
        s.songLeft = songs->SectionLeft();
    if (LooksForRest() && s.open)
    {
        const ProceduralMusicStats stats = made->GetStats();
        const auto silent = [&](ProceduralLayer l) { return stats.clip[static_cast<size_t>(l)] < 0; };
        s.light = silent(ProceduralLayer::Drums) && silent(ProceduralLayer::Bass);
        s.rests = s.light && silent(ProceduralLayer::Harmony);
    }
    const bool was = procedural_;
    const Do d = Decide(s);
    if (d.procedural)
    {
        const bool open = made->SetActive(true, mixer, pack, random_, otherPack);
        if (open && !s.open)
            songs->Stop(0.0f);
        procedural_ = open;
        failed_ = !open;
        if (open)
            mixer->SetMusicStreamGain(d.gain * (1.0f - in.cover));
    }
    else
    {
        made->SetActive(false, mixer, nullptr);
        procedural_ = false;
    }
    if (d.fadeSong > 0.0f)
        songs->Stop(d.fadeSong);
    if (d.file) // It begins with the next step
    {
        songs->Stop(0.0f);
        fileWaits_ = in.dt;
    }
    else if (d.startSong || (was && !procedural_))
        manager->Restart(songs);
}

bool MusicMix::StepRace(const RaceInput& in, AudioMixer* mixer, MusicPlayer* songs, MusicManager* manager, RaceMusicPlayer* made)
{
    manager->SetVaried(in.choice == MusicChoice::All);
    if (in.here && (!raceDrawn_ || in.choice != raceChoice_))
    {
        raceFresh_ = !raceDrawn_;
        raceFailed_ = false;
        raceDrawn_ = true;
        raceChoice_ = in.choice;
        const Piece kind = Draw(in.choice, in.packCount > 0u, in.files && !noFiles_[MyMusic::kRace], false); // Every race counts the same
        raceMade_ = kind == Piece::Procedural;
        raceFile_ = kind == Piece::Mine;
    }
    const bool wanted = in.here && raceMade_ && !raceFailed_ && in.packCount > 0u;
    if (made->IsOpen())
    {
        // It is faded from outside: when the option changes, and when the race is left without a black screen
        raceLeaves_ = wanted ? 0.0f : (raceLeaves_ > 0.0f ? raceLeaves_ : (in.here ? kChoiceFade : kArriveFade));
        if (raceLeaves_ > 0.0f)
        {
            raceLevel_ -= in.dt / raceLeaves_;
            if (raceLevel_ <= 0.0f)
            {
                made->Close();
                raceLeaves_ = 0.0f;
                Forget();
                manager->Restart(songs);
                return false;
            }
        }
        else
            raceLevel_ = std::min(1.0f, raceLevel_ + in.dt / kChoiceFade);
        // Half a second is made already when the car turns over: until the band breaks off by itself, it is turned down
        raceDown_ = in.down ? raceDown_ + in.dt : 0.0f;
        const float dip = in.down && raceDown_ < 0.5f ? 0.35f : 1.0f;
        raceDip_ += std::min(std::max(dip - raceDip_, -in.dt * 12.0f), in.dt * 6.0f);
        mixer->SetMusicStreamGain(raceLevel_ * raceLevel_ * (3.0f - 2.0f * raceLevel_) * raceDip_ * (1.0f - in.cover));
        return true;
    }
    raceLeaves_ = raceDown_ = 0.0f;
    raceDip_ = 1.0f;
    if (!wanted || mine_ || mineHolds_) // A file of the player leaves first, see Step
    {
        raceSongFades_ = 0.0f;
        return false;
    }
    if (songs->Playing())
    {
        if (raceSongFades_ <= 0.0f)
            songs->Stop(raceSongFades_ = raceFresh_ ? kArriveFade : kChoiceFade);
        else
            raceSongFades_ = std::max(raceSongFades_ - in.dt, 1.0e-3f);
        songs->Update(in.dt);
        return true;
    }
    raceSongFades_ = 0.0f;
    raceLevel_ = 1.0f;
    int riff = static_cast<int>(in.race % in.packCount); // Neighbours differ, and a race has its own
    if (in.choice == MusicChoice::All && riff == riff_)
        riff = (riff + 1) % static_cast<int>(in.packCount);
    Chance();
    raceResult_ = made->Open(mixer, in.packs[riff], random_);
    raceFailed_ = raceResult_ != RaceMusicPlayer::Result::Open;
    if (raceFailed_)
        manager->Restart(songs);
    else
        riff_ = riff;
    return !raceFailed_;
}

void MusicMix::Close(ProceduralMusicPlayer* made, MyMusic* mine)
{
    made->Close();
    for (UserMusicPlayer& file : mine->player)
        file.Stop(0.0f);
}

} // namespace fuelgx
