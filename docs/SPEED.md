# Speed on a PS Vita

What version 1.0 reaches on a real console, and what was measured how. The single measurements and the way they are taken: [CONSOLE_TESTING.md](CONSOLE_TESTING.md).

The goal is 30 pictures a second. "On time" means that a picture came within 33 ms of the one before. In the night to 30 December 2026 a PCH-2000 drove the first
90 seconds of **all 72 career races** in Quality, the default (build `eb80b39f`):

| All 72 career races, Quality | On the whole | Lowest race |
|---|---|---|
| Pictures a second, on average | 29.8 | 29.3 (races 3 and 60) |
| On time | 99.1 % | 95.3 % (race 60) |
| In the slowest second of a race | 28.7 in the middle race | 15.5 (race 68) |

In 59 of the 72 races no second fell below 27 pictures. In six one fell below 25. In races 36, 61 and 68 that was the short black film while the vehicle is put back onto the
track; in races 3, 29 and 60 (24.2 to 24.6) the graphics chip is at its limit. No race crashed or ran out of memory.

Two faults found that night are repaired, and 16 of the races were driven again on 30 December (build `9a7463e5`). In races 36 and 61 that film no longer holds the picture up: the longest
picture while it plays takes 48 and 42 ms instead of 150 and 117 (race 68 did not come to it this time). A stop of about 0.15 seconds near a large camp in races 5 and 13 is gone; their
longest pictures now take 59 and 53 ms. In none of the 16 races did a second fall below 26 pictures. Races 3, 29 and 60 were not among them: there a second with about 24 pictures remains.

Each of these races began with a fresh start of the game. Build `4464d413`, the same as version 1.0 except for the loudness of the procedural music and one option less, was also left running for 58 minutes without one, on 30 December: 16 races, two of them in Performance, and time
in the free ride at three camps. It did not crash or run out of memory, the music had no gaps, and the races at the end ran like the ones at the start: race 5 at 29.9 pictures a second both times, race 2 at 29.6 and 29.5. A much longer session has not been tried on a console.

Three heavy races, driven whole on 29 December; two numbers are two runs (Quality: build `eb80b39f`, Performance: `5d03efe3`):

| Graphics | Race | Pictures a second, on average | In the slowest second | On time |
|---|---|---|---|---|
| Quality (default) | Race 20 | 29.5 / 29.6 | 25.0 / 25.1 | 96.8 / 97.2 % |
| Quality (default) | Race 3 | 29.5 | 24.0 | 97.2 % |
| Quality (default) | Race 57 | 29.9 | 28.5 | 99.4 % |
| Performance | Race 20 | 29.8 | 26.5 | 98.9 % |
| Performance | Race 57 | 29.9 | 28.8 | 99.6 % |

Free ride in Quality, measured earlier the same day (`2054eee2`): 99.4 % on time in a drive of five minutes from the first camp in the evening, 91.0 % in
one of ten minutes at 22:00. Several savings have been added since.

When a moment is too heavy, the world is drawn a little smaller, down to 640x368 instead of 960x544; menus and the race display always stay
sharp. In race 20 that is the case most of the time.

| Waiting, on the same console | Seconds |
|---|---|
| Start to the title picture | 4 (27 with the intro film, which any button skips) |
| Start to the menu | 10 (33 with the film) |
| Start to the world of the first camp, which loads behind the menu | 41 (64 with the film) |
| Into a race | 13 (race 20) to 19 (race 57) |
| Restart of a race | about 3 |
