# 7. Sound

[Contents](README.md) · [Before](06-menus.md) · [Next](08-comparison.md)

The vehicles sound the way the PC game makes them sound: the same recordings, chosen, tuned and mixed by the same rules,
with engine layers, the limiter, skidding, gravel, impacts and suspension, and the mix changes with the view. Cones, signs
and barrels clack as they fly off. Music comes from the game's own files.

## Music that does not repeat

One extra is the port's own idea, also off by default. In free ride the same songs tend to come round again. A program on
the computer separates two songs of your copy into guitars, bass and drums, and the port puts them together anew while you
drive, by where and how you drive. The singer of one of them stays out: cut into pieces, he would be the first thing one
notices. Clips made this way come from your game, stay on your computer and must never be passed on.

## Procedural music

Cut clips carry remains of other instruments, and they can never be given to anybody. So on 25 December a second pack was
made, "Desert": written for this project as text, played by a model of a player's hands from free (CC0) recordings of
real guitars, basses and drums, through an amplifier and a room that are calculated. The first attempts sounded too tame;
with more fuzz and bass the direction was right. Driving, it still was too much of a good thing: the pack a release
brings is "Tide", in which slow, dark riffs come in and go out like waves and leave quiet, lonely guitars behind. The game's original music stays the default; a release installs this pack beside it, to be
switched on in the audio options ([credits](../../data/music/README.md)).

Then came the wish to have both. Since 28 December the option is a choice: the original music, the procedural music, or both in turn. "In turn" is drawn by chance for every piece, so that nobody
can tell what comes next, and the procedural music waits for one of its rests before it makes room for a song. A fourth
choice followed on the same day, for everybody who would rather drive to their own records: two folders on the memory card, one for free ride and one for races.
Soon after, the last value of the option, ALL, became what its name says: the original, the procedural music and the player's files in one draw. And because the packs make up most of the download,
every release comes with and without them; the game offers what it finds.

On the console the first version of the cut clips stuttered: 139 gaps in each of two test drives. The repair made the same sound cost less.

Played on the console, our music turned out much too quiet: its recordings leave room for everything that may sound together, and in a race it lay about 10 dB below the game's tracks.
Since 30 December the players turn it up as their last step and catch the peaks 4 ms before they are heard, so that nobody has to reach for the volume when the music changes.

## My Music

On 28 December came the wish to play files of the player's choice. FFmpeg was in the program already, for the films, but its decoders for
MP3, AAC and the others bring tables of several MiB, and a race leaves only 4 to 14 MiB free. So they became a module of their own, loaded
while such music plays and gone afterwards, with the tables cut down; all of it together takes 1.2 MiB. Files from anywhere cannot be trusted:
thousands of tones were damaged on purpose until none of them could stop the player.

Mixed with the rest, such files often stood out: music on sale is mastered louder than the game's. A fixed correction would have been wrong for
the next file, and measuring each one takes time and still does not know what the player likes. So it became a setting, MY MUSIC VOLUME.

Sources: [vehicle sound](../VEHICLE_AUDIO.md), [game audio](../GAME_AUDIO.md), [procedural music](../PROCEDURAL_MUSIC.md), [its recordings](../../data/music/README.md), [race music](../RACE_MUSIC.md), [My Music](../USER_MUSIC.md),
[progress](../PROGRESS.md).
