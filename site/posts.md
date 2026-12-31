<!--
History / Devlog entries for the OpenFUEL website (newest first).

Log changes to the port, engine, tools and releases only — never add entries for
website-only changes (layout, copy, CSS, or GitHub Pages deployment).

Whenever something gets done on the port, prepend a new entry below this comment using this format:

## YYYY-MM-DD | Category | Short factual title
<!- - id: yyyy-mm-dd-short-slug - ->

Plain paragraphs, `- ` bullet points, `inline code`, **bold**, [links](install.html),
and single-line screenshots `![Caption](../docs/images/example.jpg)`.

Then run:
    python3 tools/build_site.py
-->

## 2026-12-31 | Memory & Streaming | Version 1.0.1: the ramps of the first race are solid
<!-- id: 2026-12-31-first-race-ramps -->

A player reported that in the first career race the car goes straight through the ramps instead of jumping off them. It is a fault of version 1.0, for everybody and in both graphics modes.

- **Cause:** the ramps and much of the scenery of that race come in a file of their own, which the port drew but took for objects still waiting to be placed. None of them was solid. Most of the other race files lost one to eleven objects in the same way.
- **Now** everything in these files that has a solid shape in the game's data is solid.

The repair is in [version 1.0.1](https://github.com/marcolaux/openfuel/releases/latest). To update, install the new VPK over the old one; the game files and the saved game stay as they are. In the Vita3K emulator a motorbike now jumps off the ramps it went through before; the new version has not been driven on a PS Vita yet.

## 2026-12-31 | Menus & Controls | The controls page shows how to change the camera
<!-- id: 2026-12-31-change-camera-label -->

L + START has always switched between the three camera views, near, hood and far, but the picture of the console in the options did not say so. In [version 1.0.1](https://github.com/marcolaux/openfuel/releases/latest) it does.

- **On the picture:** "L + START: Change camera", with a line from each of the two buttons. It is the only thing in the game done with two buttons at once.
- **In the list of the buttons** the action is called "Change camera" as well, in all five languages. There it can still be put on a single button; label and lines then go, and that button is named instead.

![The controls page: a line from L and one from START meet at "Change camera"](../docs/images/controls-pad.jpg)

## 2026-12-30 | Project | Version 1.0 is out
<!-- id: 2026-12-30-version-1-0 -->

Ten days after the first commit, [the first release](https://github.com/marcolaux/openfuel/releases/tag/1.0) for the PS Vita is public, together with its source code: career races, challenges and free ride in the whole world of FUEL, with its menus, films and trophies.

- **Two versions of the same program:** a small one of 10 MB, and one of 350 MB with the music written for this port.
- **No game files are in it.** It reads the files of your own copy of the PC game: [installing](install.html).
- The final build was played on a PS Vita the same day, before it was published.

## 2026-12-30 | Audio & Films | The procedural music is as loud as the game's own
<!-- id: 2026-12-30-music-loudness -->

Played on the console, the music written for this port was far too quiet beside the original. In a race it was about 10 decibels below the game's own tracks, in free ride about 1.5 below.

- **Races** are now about 9 decibels louder and within 1.5 of the original's average.
- **Free ride** is about 3 decibels louder, a little above the average of the original, whose loud passages lie there.
- **It still breathes:** calm and hectic parts are about as far apart as before. The drums' highest peaks are turned down 4 milliseconds before they are heard, so nothing is cut off.

The numbers were measured on a computer with the code of the game. On a PS Vita it was played the same day and judged by ear: all is well.

## 2026-12-30 | Audio & Films | The option for radio voices is gone
<!-- id: 2026-12-30-radio-voices-removed -->

Playing the game on the console brought up Spanish voices that nobody could explain. They came from the port's own option RADIO VOICES, off by default, which played recordings from the PC game's `MUSIC/DIALOG` folder. These turned out to be dialogue of an earlier game of the studio, not messages of FUEL, and FUEL itself never plays them. The option and its menu row are removed. Saves stay as they are, and the folder is no longer needed (about 50 MB).

## 2026-12-30 | Console & Speed | An hour on the console without a restart
<!-- id: 2026-12-30-final-build-hour -->

The build before the two sound changes above ran on a PS Vita for 58 minutes without a new start: 16 career races, two of them in Performance, and time in the free ride at three camps.

- It did not crash or run out of memory, and the music had no gaps.
- **The last races ran like the first:** race 5 at 29.9 pictures a second both times, race 2 at 29.6 and 29.5.
- **Still there:** a few single pictures took longer, the longest 0.1 seconds. For one of them the cause is known, the first rain or snow, see the next entry. The others are not explained yet.
- A session of many hours has not been tried.

## 2026-12-30 | Performance | One short stutter gone, another only partly
<!-- id: 2026-12-30-signs-and-rain -->

All 72 career races were measured on the console. In a few of them, single pictures took much longer than the rest. Two causes were found.

- **Signs of far gates**: once a second the game worked out the exact ground below every checkpoint sign of the race, even kilometres away. That took up to 0.07 seconds. Far signs now use a simpler height until you come closer.
- **First rain or snow**: the drops and flakes were made in one go when it first rained or snowed, which took up to 0.06 seconds. They are now made in small steps, as long as the graphics memory has room for them.

Measured on the console later that day: the signs are gone from the long pictures, and the longest in race 22 is 0.05 seconds instead of 0.07. The rain is only partly solved. After a fresh start the longest picture of race 28 is 0.05 seconds instead of 0.08, but in a longer session, with less memory free, the picture can still stop once for about 0.06 seconds.

## 2026-12-30 | Console & Speed | All 72 career races driven on the console
<!-- id: 2026-12-30-all-72-races -->

Last night a PS Vita drove every career race by itself, the first 90 seconds of each, in Quality, the default. On average they ran at 29.8 pictures a second, and 99.1 % of the pictures came on time. No race crashed or ran out of memory.

- **The slowest races** are 3 and 60, with 29.3 pictures a second and 95 to 96 % on time. No race is below 95 %.
- **The slowest second** of a race has 28.7 pictures in the middle race. In 59 of the 72 races it has 27 or more.
- **In six races** one second had fewer than 25 pictures. In races 3, 29 and 60 the graphics chip is at its limit. In races 36, 61 and 68 it was the short film while the vehicle is put back on the track.
- **Two stops** of about 0.15 seconds were found in races 5 and 13, where a large camp comes near.

The film and the stop near a camp have been repaired since, as the entries below tell. These numbers are from before that. Driven again on the console later that day, races 36 and 61 play the film and races 5 and 13 pass the camp without a stop.

## 2026-12-30 | Build & Tools | Tidied up for the release, with every licence in the package
<!-- id: 2026-12-30-tidy-and-licences -->

Before the first release the code was gone through once more, and the package now says what is in it.

- About 1,000 lines that nothing used any more are gone: functions, constants and four switches of dropped experiments. The game looks and plays the same.
- `NOTICE` names every library linked into the program and the six CC0 sample sets behind the new music. The licence texts are in `licenses/` and inside the VPK.
- The release script refuses a package that lacks one of these texts.

## 2026-12-30 | Performance | No more stop when a camp comes near
<!-- id: 2026-12-30-camp-slices -->

When you drove towards a camp, the picture could stop for about 0.15 seconds while the camp was given to the graphics chip. On the console this was seen in Career Races 5 and 13.

- The work is now cut into small pieces, one a picture, and part of it moved to the thread that reads the camp from the memory card.
- In the emulator the longest piece takes 1.7 to 2.7 ms instead of 32 to 48. The camp is there a little sooner than before and looks the same.

On the console, measured later that day, the longest single picture is now 59 ms in race 5 and 53 ms in race 13, instead of 162 and 151.

## 2026-12-29 | Console & Speed | Getting back on the track without a stutter
<!-- id: 2026-12-29-way-back-film -->

In race 36 the console once took 0.15 seconds for a single picture. The tornado passing by looked guilty, but it was the short film that covers the picture while the vehicle is put back on the track.

- **The cause**: the black sheet of that film has a soft shadow made of 18 layers, and for a few pictures all of them lie over the whole screen. Each was drawn with the full lighting of the world, only to come out black.
- **The change**: sheet and shadow are now drawn as plain black. The film looks the same. On the console, measured on 30 December, the longest picture while it plays takes 48 ms in race 36 instead of 150, and 42 ms in race 61 instead of 117.

## 2026-12-29 | Project | Renamed to OpenFUEL and linked the GitHub repository
<!-- id: 2026-12-29-openfuel-rename -->

Adopted **OpenFUEL** (`openfuel`) as the project name to reflect the broader multi-platform plan beyond PlayStation Vita — targeting **Windows, Linux, macOS** and potentially **Nintendo 3DS** after the Vita 1.0 release.

- Public repository at [github.com/marcolaux/openfuel](https://github.com/marcolaux/openfuel).
- The files to download for the PlayStation Vita are called `openfuel-vita-1.0.vpk` and `openfuel-vita-1.0-with-music.vpk`. The name under the icon stays FUEL.

## 2026-12-29 | Console & Speed | Foam at the lakes, a calm sun, and new numbers from the console
<!-- id: 2026-12-29-foam-and-numbers -->

Measured on a PS Vita in Quality, with nothing late or missing: race 20 now averages 29.6 to 29.7 pictures a second, its slowest whole second 25.5 to 26.0; race 57 averages 29.9 with 28.5 in the slowest second, race 3 29.5 to 29.6 with 24.2 to 24.5.

- **The ground under the lakes**, no longer drawn, saves 1.5 ms of the graphics chip per picture in race 20 and about 2 ms at its bridge. In race 3 it brings nothing that can be shown.
- **Smoke outside the picture and the faster smaller-of-two-numbers** save 0.4 and 0.5 ms of the processor in race 3. Finding plants and ground without divisions brings nothing that can be shown; it stays, the picture is the same.
- **Foam at the shores** of the lakes is back in Performance and Quality. The opaque water had lost it. Its edge is harder than in the original. It takes about 1 ms of the graphics chip beside a shore and up to 2.8 ms with a whole lake in view.
- **The sun behind camp smoke** is no longer a hard yellow or magenta disc by day.
- **The light of the sun** no longer jumps between two states in the dark corners of the picture.
- **Red flags before a low sun** stay red. In a strong glow they had turned olive, seen on the console at the first camp at 21:00. The green ground there in the late afternoon is gone too.
- **Mornings at Crater Lake** were too golden: the glow took the sun for hidden, because the map it asked does not know the hollow the camp lies in. It asks the real ground now, and flags and trees there look as in the original again.
- **A lesson:** the emulator cannot read its own picture and guesses how bright it has to be, at Sand Dunes at dusk nearly twice too bright. The console's picture there is close to the PC. Pictures are compared at the console's brightness from now on.

## 2026-12-29 | Console & Speed | Measured on the console: what helped, what went back, and the ground under the lakes
<!-- id: 2026-12-29-evening-build -->

The last build drove 20 times through races 20, 57 and 3 on a PS Vita, with nothing late or missing. In Quality, race 57 averages 29.9 pictures a second, race 20 29.4 to 29.5 and race 3 29.5. The slowest whole second was 28.4 in race 57, 25.0 in race 20 and 24.4 in race 3. Two changes of the entry below brought nothing there and are off again: the smaller pieces of ground behind hills, and halls and containers as walls that hide things.

New since then, not measured on the console yet:

- **The ground under the lakes** is no longer drawn. The water is opaque in Performance and Quality, but its bed was sent all the same: 19,000 to 24,000 of about 60,000 triangles of ground and water at the slowest place of race 20, counted on the Mac. Thin cracks between water tiles are nearly gone with it.
- **Less work for the processor** at the start of a race: smoke outside the picture is left out, taking the smaller of two numbers no longer goes through the C library, and plants and ground find their tiles without divisions.
- **Heavy things far away** (`objheavypx`) fade out once they cover only a few pixels; in race 20 these are scrap cars. On in Performance and Quality.
- **Dust in the wind** no longer ends in a straight line on the ground.
- **Tyre tracks** keep the shadow of the vehicle; before, they shone through it as a pale patch.
- **Less green in the golden light** of the late afternoon. At the first camp at 18:30 it had come out greener than in the original.
- **Graphics: Quality or Performance** is one option for the whole game now, races and free ride alike, with a note that explains both. Quality is the default.

## 2026-12-29 | Console & Speed | Gaps in the ground closed, and less work for what nobody sees
<!-- id: 2026-12-29-ground-gaps-unseen-work -->

Where ground tiles of two sizes meet, a thin gap could let the sky or far ground show through, for example across a distant road. Tiles now hang a small wall from their edge, and a count from 124 cameras finds no gap pixel left. This is on in all three modes.

A search through everything that was drawn without being seen ended with these changes, all on in Performance and Quality:

- **Ground behind hills** is looked for in smaller pieces: 3,000 to 8,400 triangles less a picture, counted on the Mac.
- **Halls and containers** hide what stands behind them too, not only the largest walls and decks. Objects behind great walls are left out like the ground; that saves about 1 ms of the graphics chip in race 20 on the console.
- **The golden glow** skips its work where it would add nothing, for example when driving away from the sun: 41 % of the glow pictures of race 20 in the emulator.
- **Small repeated objects** such as trees and tyres lie in video memory: up to 5.9 MiB more main memory free in the emulator.

Except where the console is named, these are counts from the emulator or the Mac. The console runs are under way.

## 2026-12-29 | Console & Speed | Detail of far objects follows the load, and a lighter shadow for the player's vehicle
<!-- id: 2026-12-29-detail-follows-load -->

Far objects carry up to several simpler versions of themselves in the game's own data. When they are used now depends on how hard the graphics chip has to work:

- **Detail by load (`objauto`):** the simpler versions start at 50 % of the original's distances. When the picture has had to be drawn smaller for about ten seconds they slide to 35 %, over eight seconds, so objects change one after the other. A step to 25 % was tried and taken out again: a hall beside the road lost its windows. On in Performance and Quality; replayed on 13 recorded console races, not yet driven on the console.
- **Shadow of the player's vehicle (`carcaster`):** it is cast from a simpler version, 2,200 triangles instead of 5,000 to 8,000, with 630 KiB less memory on average. On in Performance and Quality, not yet measured on the console.
- **Heavy things far away (`objheavypx`):** a new switch, off for now, fades out far things of 600 triangles or more once they cover only a few pixels. In race 20 these are two kinds of scrap cars. Barriers, arrow boards and tyre stacks have fewer triangles and stay, and so do guard rails.

## 2026-12-29 | Console & Speed | Great objects are drawn in pieces
<!-- id: 2026-12-29-great-objects-in-pieces -->

Bridge decks, buildings and walls that surround the car used to be drawn whole, however little of them was in view. While a place loads, their triangles are now sorted into pieces that lie together, and the picture and the sun's shadow map draw only the pieces in view (`cutbig`, on in Performance and Quality, off in Original).

- In the emulator race 20 saves 700 to 4,700 triangles in the picture and 4,700 to 8,800 in the shadow map, depending on the place; race 57 saves 1,300 to 5,800 in the picture.
- The pictures are the same with and without it. The gain on a real Vita is not measured yet.

## 2026-12-29 | Console & Speed | Sky dome trimmed to the view, bridge occlusion by need, and tiles ahead of submit
<!-- id: 2026-12-29-sky-sectors-and-bridge -->

Three speed changes landed on the main line as the heaviest career races (races 3, 20 and 57) close in on the 98 % on-time goal on hardware:

- **Sky dome by view (`skysectors`):** Performance mode now draws only the patches of the sky dome inside the camera frustum — 1,624 triangles instead of 9,216 from a car, with the same sky and `0.36 ms` less work on the Vita's graphics chip measured in a flip drive of race 20.
- **Hidden ground by GPU need (`landhide 3`):** leaving out ground hidden behind the great bridge deck of race 20 helps that race on the chip but cost processor time in races without bridges. Turning it on automatically only while the graphics chip is the bottleneck keeps it active for 90 to 95 % of race 20 and nearly dormant in race 57.
- **Tiles before the wait (`tileahead`):** plant and ground tiles now update before the main thread waits on the render-submit thread, saving `1.5 ms` of processor time per picture in race 57 (`1.2 ms` in Quality) and `1.8 ms` in race 3 on the console.
- Two further switches landed off by default for upcoming console flip drives: spatial table lookup for placed world objects (`worldsearch`) and bridge-wall culling for placed objects (`thinghide`).

## 2026-12-29 | Build & Tools | Inspecting compiled GXM shaders on a computer, and macOS builds without xz
<!-- id: 2026-12-29-gxptool-and-mac-tar -->

Added `tools/gxptool.py`, which fetches VitaGX's `gxptool` at a pinned commit into `.deps/` and builds it on the computer so compiled `.gxp` shader binaries from the cache or release packs can be disassembled and inspected directly. Reading the listings confirmed that 16-bit half inputs are already fetched at 16-bit width by Sony's compiler.

On the setup side, `./build.sh` now unpacks the FFmpeg source archive for Bink films and **MY MUSIC** on macOS through the system `bsdtar` even when no separate `xz` program is installed, and names `xz-utils` explicitly in the Debian and Ubuntu prerequisites.

## 2026-12-29 | Memory & Streaming | Driving 72 races in a row without running out of memory
<!-- id: 2026-12-29-races-in-a-row-memory -->

Driving race after race in one session exposed a memory cliff around the sixth career race: the archive of the camp you came from stayed in RAM regardless of how far away the race took place, and freed graphics blocks waited for a rendered frame before returning — which never happens while a black loading screen is up.

- Distant camp archives are now dropped when memory is needed (`leavecamps`), and retired world resources give their memory back behind the black screen before the incoming place loads (`leavefirst`).
- Verified across **all 72 career races driven back-to-back** in both Performance and Quality in the emulator without a single allocation refusal; hardware confirmation is queued for the next console wave.

## 2026-12-29 | Console & Speed | Whole-race PCH-2000 benchmarks, single-drive flip testing, and steady sun glow
<!-- id: 2026-12-29-wave-e12-console-speed -->

Measured full career races from start to finish on a PCH-2000 console with player settings. "On time" counts pictures delivered within `33.3 ms` (30 pictures a second):

- **Performance (default in races):** race 9 at **99.6 %**, race 57 at **97.9 / 97.9 %**, race 3 at **96.8 %**, and race 20 at **96.6 / 96.8 %** (29.5 to 29.9 fps on average; about 24 fps in the heaviest second).
- **Quality (default in free ride, optional in races):** race 57 at **92.1 / 92.4 %** and race 20 at **92.8 / 91.4 %**; evening free ride from the first camp holds **99.4 %** over five minutes.
- **Single-drive A/B testing (`flip` and `tools/flip_report.py`):** because two runs of a race vary by more than half a millisecond as AI packs spread differently, pose drives can now toggle switches every few moments inside a single drive alongside a no-op control switch. Console flip drives proved and enabled partial vertex-register copies (`regmask`, `-0.9` to `-1.7 ms` CPU), per-vehicle centre haze (`carhaze`, `-0.6` to `-1.3 ms` GPU), full daytime road brightness in Performance (`groundext`), and original edge blur behind pause and result menus (`menublur`).
- **Lighting hitches and flicker closed:** pre-allocating horizon-glow targets during loading removed a `160–195 ms` stall on the first frame the glow appeared in a race, and marking sky pixels cleanly (`hglowskymark`) stopped the daytime sun glow from oscillating between frames.

![A race on a motorbike at the edge of a forest: grass around the rider, the low sun behind the trees](../docs/images/race-forest.jpg)

## 2026-12-29 | Audio & Films | Straight into the menu, reliable zone-film audio, MY MUSIC VOLUME, and dual VPKs
<!-- id: 2026-12-29-menu-boot-films-and-vpks -->

Polished the player flow from launch to race results and finalized the two-package release layout:

- **Straight into the camp menu:** after the intro film (skippable with any button) and the `LOADING` title picture, the menu of the first camp now opens by itself — **10 seconds** from launch without the film (**33 seconds** with it), while the 3D camp world finishes streaming behind the menu (**41 seconds** total without the film). In a brand-new game, the first zone's briefing film now waits until you first drive out of camp so the menu opens just as quickly as on an existing save.
- **Zone films keep their sound after heavy races:** Bink film playback now claims its audio output port and worker threads *before* allocating video frame buffers, preventing silent zone cutscenes when heap space is tight after a race. Confirmed on the PS Vita across four post-race transitions (`2,190` audio blocks, `0` late, `0` errors).
- **MY MUSIC VOLUME and NEON resampling:** when `Options > Audio > MUSIC` is set to `ALL`, a new **MY MUSIC VOLUME** row lets you step louder personal tracks down from `100 %` to `10 %` in `10 %` increments without quieting the game's original or procedural music. The 48 kHz resampler now processes eight filter taps at once in ARM NEON without divisions.
- **Two VPKs from one build:** `./build.sh` produces `openfuel-vita-1.0.vpk` (`10 MB`, without procedural packs) and `openfuel-vita-1.0-with-music.vpk` (`350 MB`, bundling CC0 procedural packs *Tide*, *Motor*, *Diesel* and *Long Road*), sharing the exact same `eboot.bin` and offering FFmpeg's source archive alongside as required by the LGPL.

![The Audio page with MUSIC on ALL: MY MUSIC VOLUME below it, the two memory-card folders, supported formats and file counts](../docs/images/my-music.jpg)

## 2026-12-28 | Audio & Films | Drive to your own records
<!-- id: 2026-12-28-my-music -->

The option MUSIC became a choice of four: the original songs, the procedural music, the player's own files, or all of them in one draw.

- **My Music** plays files from two folders on the memory card, one for free ride and one for races.
- **Little room:** a race leaves only 4 to 14 MiB of memory free. The decoders for MP3, AAC and the others are a module of their own, loaded only while such music plays. All of it together takes 1.2 MiB.
- Files from anywhere cannot be trusted, so thousands of tones were damaged on purpose until none of them could stop the player.

## 2026-12-28 | World & Look | A hundred times too much fog
<!-- id: 2026-12-28-fog -->

Beside the PC game a burnt forest lay under thick blue fog here, while the original was dry, brown and clear. The original raises the fog of its map to the fourth power before it reaches the air, so a little fog is as good as none. The port had taken the square root, which makes a lot out of a little. With the fog went a green tint on the trees and a yellow sky, and some races got their golden light back.

The same day the bare soil between the grass appeared, all over the map. Two layers of the ground had been missing, because the tool that turns the old program back into readable code had silently dropped the two lines that make them.

## 2026-12-28 | Console & Speed | A drive that compares with itself
<!-- id: 2026-12-28-flip-measuring -->

What was left to save came in pieces of half a millisecond, and two drives of the same race differ by more than that. So the game now turns one switch after the other on and off every few moments during a single drive, and a program on the computer sorts the pictures afterwards. One of the switches does nothing at all. If it seems to make a difference, the drive is not to be believed.

## 2026-12-27 | Vehicles | Dents, sparks and lost doors
<!-- id: 2026-12-27-damage -->

Damage became visible, by the original's rules. Scraping at speed throws sparks, a battered engine smokes white and then black, and the body bends where it was hit. The game's vehicles carry the dents already; the port only had to find and use them.

- **Loose parts:** doors, bumpers and mud flaps hang on springs, rattle after hits and fly off in the end.
- **Riders** let go of a wrecked bike and tumble until it is put back on the road.
- **The hovercraft** drives on water. It had sunk in the first lake, and with it the only challenge that is driven with it.

## 2026-12-27 | World & Look | Lightning, a tornado and falling towers
<!-- id: 2026-12-27-storms -->

Races start and end with the weather and hour the original gives them. Rain, clouds and fog in free ride come from the maps in the game's own files, and on high ground snow falls.

![The tornado of Drownington Cove at sunset, its funnel reaching up into dark clouds](../docs/images/tornado.jpg)

- **Lightning** strikes where the clouds are full, up to four kilometres away.
- **The tornado** travels along the race beside the drivers, carries off whoever stays in it for more than a second, and throws trees, boards and even a car.
- **Things fall down beside the road:** lightning splits dead trees and a fire tower, and the storm tears barns and pylons apart.

![A fire tower breaks in two beside a dirt road in race 9](../docs/images/fire-tower.jpg)

## 2026-12-27 | World & Look | Something to find
<!-- id: 2026-12-27-finds -->

The finds of the free ride look like the original's. A vista point is a post with a FUEL flag that hangs rolled up until somebody comes by. The wrecks that carry a new livery had been drawn one part at a time, so in two places out of three there stood only a door. Now it is the whole car, dented.

![A tall post with a waving red FUEL flag among ferns and yellow flowers, evening sky behind it](../docs/images/vista-flag.jpg)

![The wreck of a livery: a dented grey car with a green front on a shore, a door on the ground beside it](../docs/images/livery-wreck.jpg)

## 2026-12-27 | Menus & Controls | Trophies, five languages and buttons to choose
<!-- id: 2026-12-27-trophies-languages-buttons -->

- **The game's own 45 trophies** are announced when won and listed under PROFILE.
- **Languages:** the texts follow the language of the console, or the one chosen in the options.
- **The buttons of the ride can be changed,** on a page like the PC game's "Custom Config".

![The trophy list: names with what each asks, one of them won and written in orange](../docs/images/trophies.jpg)

## 2026-12-27 | Audio & Films | The films play, and one file is enough
<!-- id: 2026-12-27-films-and-package -->

The intro plays at the start, and a film for every zone when you first reach its camp, straight from the files of your own copy. The shader programs now travel inside the VPK. So a console no longer spends hours compiling, and nothing of ours has to be copied by hand.

## 2026-12-26 | Console & Speed | Work for things nobody sees
<!-- id: 2026-12-26-unseen-work -->

A look at more of the 72 races in the night showed that the two measured so far were not the heaviest. In race 58 only 78.5% of the pictures came on time, and drawing smaller did not help: the processor was late, not the graphics chip. Of the race's 243 places with smoke or fire, 190 were moved in every picture, most of them too far away to be drawn. Now smoke stands still until one comes near. In the first 20 seconds of the race, 99% of the pictures were then on time.

The time saved went back into the picture: races had no grass at all until then.

![A race on a motorbike at the edge of a forest: grass around the rider, the low sun behind the trees](../docs/images/race-forest.jpg)

## 2026-12-26 | World & Look | Three more camps held against the PC
<!-- id: 2026-12-26-camps-against-pc -->

Dunes, snow under a dam and a pine forest, by day and at dusk. Light and colours were close, but the smoke over the camps was thin and the red glow of the fires nearly gone. The fast way of drawing cuts everything brighter than white, and smoke in the sun is several times brighter. Its colour and density are now worked out so that the result comes near the original's, and the low sun shines through the smoke again.

## 2026-12-25 | Audio & Films | Music written for this port
<!-- id: 2026-12-25-procedural-music -->

In free ride the same songs tend to come round again. So the port got music of its own: written as text and played by a model of a player's hands from free recordings of real guitars, basses and drums. In "Tide", slow, dark riffs come in and go out like waves and leave quiet, lonely guitars behind. The game's original music stays the default.

## 2026-12-25 | Console & Speed | Drawing a little smaller when it gets heavy
<!-- id: 2026-12-25-automatic-resolution -->

When a moment is heavy, the world is drawn in fewer pixels and stretched, while menus and the race display stay sharp. That got the heavier of the two measured races over the line in Performance: 29.9 pictures a second on average, 99.5% of them on time.

## 2026-12-25 | Build & Tools | One command from a clone to the console
<!-- id: 2026-12-25-one-command -->

`./build.sh` builds everything from your own copy of the game: it fetches what it needs, compiles the program and prepares the files for the memory card. A run that was stopped goes on where it was.

## 2026-12-24 | Menus & Controls | The map, the race editor and the way into a race
<!-- id: 2026-12-24-map-editor-race-start -->

- **The map** shows the zones with their camps; closed ones lie under fog.
- **The race editor** sets the points of a race on the map, checks it, saves it and lets you try it.
- **A race begins as in the original:** a flight over the grid with the helicopter, then 3, 2, 1.
- **Profile, result and unlock pages** followed the same day.

![The race editor: a map with the roads in white, the first race point and a summary](../docs/images/race-editor.jpg)

## 2026-12-24 | Console & Speed | Whole races measured for the first time
<!-- id: 2026-12-24-first-whole-races -->

In the night whole races were measured on a PS Vita. The first held 30 pictures a second on 99.2% of its pictures, the second, heavier one on 93.6%. There were wrong guesses along the way: cheaper dust halved the number of dust pieces and gained almost nothing in the slow moments, and the system's fourth processor core gave the game no time at all.

At night the headlights came on.

![The buggy's headlights on the ground at night, lamps of a camp ahead](../docs/images/night.jpg)

## 2026-12-23 | World & Look | Ground, roads and rivers the original's way
<!-- id: 2026-12-23-world-like-original -->

FUEL's world is not stored as one model: ground, roads and plants are built from maps and rules while one drives. The port's stand-ins were thrown out, and the terrain, its materials, the roads, rivers and puddles are now built as the original builds them.

![A buggy at a camp with lorries, banners and hills, seen from behind](../docs/images/world-original.jpg)

At the first camp one picture took 33 milliseconds in Performance, 63 to 76 in the middle setting and 153 to 172 in Original. For 30 pictures a second, 33 are allowed.

## 2026-12-22 | Vehicles | The PC game's own driving
<!-- id: 2026-12-22-vehicle-physics -->

The first versions drove with simple physics of the port's own. Now the vehicle step of the PC game is ported: the body, the tyres, the drive train, the driving aids and the contacts of the hull, with the hundreds of tuning numbers every vehicle has in the game's files. Computer drivers and traffic got the same step the same day.

![A race: riders on motorbikes, a fence of tyres, floodlights and lorries](../docs/images/race.jpg)

## 2026-12-22 | World & Look | A world in a mirror
<!-- id: 2026-12-22-mirrored-world -->

On the morning when fixed views of the port were first compared with the PC version, a fix went in with the line "Fix the mirrored world": the port had been drawing the whole world mirror-imaged. Cameras, steering, wheel sides, shadows, the display on screen and the maps all had to follow. Since that day "it looks about right" no longer counts; every look is held against the PC.

## 2026-12-22 | Menus & Controls | The original's menus
<!-- id: 2026-12-22-original-menus -->

The first menu had coloured bars for buttons:

![A white screen with a car, the game's logo and bars in yellow, blue, cyan and green](../docs/images/first-menu.jpg)

A tidier one of the port's own followed, and it was thrown away too. FUEL describes its menu pages in one of its own files, where every picture and line of text stands, on 146 pages. The port now reads that description and draws the original's menus.

![The camp menu: career, challenges, change camp and save, on an orange picture of the camp](../docs/images/camp-menu.jpg)

## 2026-12-21 | Project | The first drive
<!-- id: 2026-12-21-first-drive -->

In the night a vehicle drove through the world in the emulator for the first time, and in the afternoon on a real PS Vita. White ground, a patchwork road and a flat green frame as a checkpoint: placeholders everywhere, and the game's files only half understood.

![A vehicle on a road made of dark patches, white ground to the horizon, a green frame as a gate](../docs/images/first-drive.jpg)

That morning the first test programs had run on the console, with the same colours to the pixel as in the emulator.

## 2026-12-21 | Performance | Half a second instead of 168
<!-- id: 2026-12-21-shader-pack -->

The Vita compiles a shader program in about a second, so the compiled ones are kept. Loading 1,584 of them as single files from the memory card took 168 seconds; packed into one file it takes half a second. Programs that can throw away single pixels, for leaves and fences, turned out to be slow even where they throw away nothing: variants without that were 3 to 66 times faster in a test.

## 2026-12-20 | Build & Tools | The game's own shaders, translated
<!-- id: 2026-12-20-shader-translator -->

FUEL brings its shaders as source text for Windows, Xbox 360 and PlayStation 3. The Vita speaks a different dialect. A translator was written first in Python and then again in C++, so that the Vita can run it itself, and the two were compared until they gave the same text for all 1,603 different programs. In the evening the first picture was drawn with the game's own shaders, and in the night the first 3D models came from its files. Here they are on the console the next day:

![A blue motorbike and a yellow question mark on a dark blue background](../docs/images/first-model.jpg)

## 2026-12-20 | Project | The first commit and the first triangle
<!-- id: 2026-12-20-first-triangle -->

FUEL exists for Windows, the Xbox 360 and the PlayStation 3. Its source code was never released, and there is no version for the PS Vita. So a port means writing a new program that understands the game's files and behaves like the original. It began with the question how the game's drawing part would look on the Vita's graphics interface.

About half an hour after the first commit the emulator showed this:

![A coloured triangle and two checkerboard squares on a dark background](../docs/images/first-triangle.jpg)

It looks like nothing, and it proves a lot: the graphics chip is set up, textures work, one picture can be drawn into another, and the Vita's shader compiler accepts programs written for this project. The whole story, with more of the wrong turns, is told in [the journey](journey.html).
