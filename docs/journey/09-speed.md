# 9. Speed on the console

[Contents](README.md) · [Before](08-comparison.md) · [Next](10-now.md)

The emulator runs on a fast computer and says nothing about speed. What counts is measured on a PS Vita, a PCH-2000. The
goal: 30 pictures a second, evenly, in a whole race.

On 23 December the three settings stood like this at the first camp, in milliseconds for one picture (33 are allowed):
Performance 33, the middle setting 63 to 76, Original 153 to 172.

## The work on Performance

The fast shader programs (chapter 3), cheaper dust and haze, fewer pieces from far-away opponents, pictures handed to the
screen by their own thread. On the night of 24 December whole races were measured for the first time: the first held 30
on 99.2% of its pictures, the second, heavier one on 93.6%.

Wrong guesses along the way: the sun's glint on the water was thought to be half of one slowdown; the last run did not
confirm it. Cheaper dust halved the number of dust pieces and gained almost nothing in the slow moments. Asking the
system for its fourth processor core gave the game no time at all.

## Drawing a little smaller

What got the heavy race over the line is automatic resolution: when a moment is heavy, the world is drawn at 832x472,
720x408 or, since 28 December, 640x368 instead of 960x544 and stretched; menus and the race display stay sharp. At first Quality waited until 27 pictures
a second before it did so; since 28 December there is one rule, 30 pictures a second, everywhere. The fourth, smallest size
took race 20 in Quality from 72% of its pictures on time to 82%, and in Performance from about 84% to 92%.

Measured on 25 December 2026 (the heavier of the two races on build `1370284`, the rest on `0eaecae`; automatic resolution on):

- **Performance:** the heavier race 29.9 pictures a second on average, 99.5% of the pictures on time; the other race
  99.8% (measured on the build before, `b7e2f3e`).
- **Quality** (more plants, objects and mist): the heavier race 29.4 pictures a second, 96% on time; the other 29.6,
  98%; a camp at night 29.5. For about two thirds of the heavier race the world is drawn smaller.

Older numbers without automatic resolution are lower and not comparable.

## Work for things nobody sees

A look at more of the 72 races on the night of 25 December showed that these two were not the heaviest. In race 58 only
78.5% of the pictures came on time, and drawing smaller did not help: the processor was late, not the graphics chip.

Splitting its time into named parts gave the answer. Race 58 has 243 places with smoke or fire, and 190 of them were
moved in every picture, most of them too far away to be drawn: 8 of the 33 milliseconds. Now smoke stands still until one
comes near, and catches up before it can be seen. The second part was the riders: almost all of their time went into
working out how each one sits, not into drawing them. That is cheaper now and done by another processor core.

The first 20 seconds of seven heavy races, Performance, pictures on time (light and settings the same):

| Race | Before | After (build `93ac78c`) |
|---|---|---|
| 58 | 78.5% | 99.0 to 99.7% |
| 56 | 90.7% | 99.3 to 99.7% |
| 3 | 95.8% | 96.5 to 96.7% |
| 57 | 96.0% | 98.7% |
| 20 | 96.2% | 96.5% |
| 48 | 99.3% | 99.3% |
| 7 | 99.5% | 99.8% |

Quality did not hold 30 in the heaviest of them then: 86.5% in race 58, 96.2% in 56, 82.5% in 3 and 86.1% in 57.

## Beauty where you look around, speed where you race

Until then the player had to choose one of the two for the whole game. That was the wrong question. In free ride one
looks around, and a slightly slower moment hurts nobody; in a race every late picture is felt. From 26 December on the game
chose by itself: free ride and camps in Quality, races in Performance. The change hides behind the black screen that is
there anyway on the way into a race. Whoever leaves a race on the spot gets a black moment of its own, because grass
and trees popping up around the car would look like a fault. It took three seconds at first and less than one since the free ride's vehicles
are read while the results are still on the screen. One switch was left: Quality in races too.

Three days later races had become faster in Quality too (race 57 from 86 to 99% on time), and splitting the game in two no longer seemed worth it. Since 29 December Quality is the default everywhere, and the
options have one row for everything, Graphics: Quality or Performance. While it is selected two lines say what each of them means.

Free ride also brought out a fault no race had shown. A car stuck on the spot with its wheels spinning laid one skid
mark over the other, thousands of them on a few square metres, and the console fell from 30 to 20 pictures a second. Now
only the newest marks of such a heap stay.

The time saved during the day went back into the picture. Until then the races had no grass at all. Now tufts and bushes grow
near the car and smoke is seen from 200 m instead of 80. The four heaviest races were driven on the console without, with and
again without: the pictures on time stayed within half a percent, except that the world is drawn smaller a little more often.

![A race on a motorbike at the edge of a forest: grass around the rider, the low sun behind the trees](../images/race-forest.jpg)

![The start of a race: a rider on a motorbike before the starting gate, rivals ahead, checkpoints and ranking](../images/race-start.jpg)

## Measuring what is smaller than the noise

By 28 December the picture had come much closer to the PC, and the races had paid for it: race 20 was down to between 84 and 88% of its pictures on
time in Performance, race 57 to between 90 and 97%. What was left to save came in pieces of half a millisecond, and two drives of the same race differ by more than that. A switch
that seemed to help in the morning seemed to hurt in the evening.

So a drive now compares with itself. While the car goes through the race, the game turns one switch after the other on and off every few
moments, and a program on the computer sorts the pictures afterwards. One of the switches does nothing at all. If it seems to
make a difference, the drive is not to be believed.

Two old habits turned out to be expensive:

- With every single thing it drew, the game handed the chip the complete table of numbers for the shader program, 3,500 bytes, though a program
  reads about 600 of them. Copying only those saved the processor 0.9 to 1.7 milliseconds a picture.
- The haze over cars and riders was worked out anew for each of their thousands of points. A car is a few metres long; the haze in its middle and a slope are
  enough. That saved the chip 0.6 to 1.3 milliseconds.

Other good ideas brought nothing and stay off: testing things with a tighter box, looking for hidden ground in smaller pieces, halls and containers as walls that hide things.
Leaving out the ground hidden behind a bridge helped the race on the bridge and slowed another one that has none. Now the game does it only while the graphics chip is the one that is late.

The rest was work nobody could see. The bed of the lakes was drawn under water one cannot look through; leaving it out saved the chip 1.5 milliseconds in race 20.
The processor chose shader programs and textures anew for things it had drawn a moment before, and looked at 930 objects to draw 90. Remembering the first and asking
a small table for the second took race 57 in Quality from 92 to 98% of its pictures on time.

Pictures that took almost a fifth of a second had two causes. The glow at the horizon made its workspace the moment it was first needed, in the middle of a race; it
is made while loading now. And since the trees throw shadows near the car, the game went through all plants twice; now it asks first where a
shadow can be seen at all.

Whole races on the console on 29 December (Quality: build `eb80b39f`, Performance: `5d03efe3`); two numbers are two drives:

| Race | Graphics | Pictures a second, on average | In the slowest second | On time |
|---|---|---|---|---|
| 20 | Quality | 29.5 / 29.6 | 25.0 / 25.1 | 96.8 / 97.2% |
| 3 | Quality | 29.5 | 24.0 | 97.2% |
| 57 | Quality | 29.9 | 28.5 | 99.4% |
| 20 | Performance | 29.8 | 26.5 | 98.9% |
| 57 | Performance | 29.9 | 28.8 | 99.6% |

The older tables above count a little less grass, shade and light in each picture.

## The whole career in one night

Until then the speed was known from a handful of races, chosen because they were heavy. In the night to 30 December the console drove all 72 career races by itself, the first 90
seconds of each, in Quality (build `eb80b39f`). It took about three and a half hours. On average they ran at 29.8 pictures a second, with 99.1% of the pictures on time. No race was below 95%, none crashed, and none ran out of memory.

The night was worth it for the exceptions. In six races one second had fewer than 25 pictures. Three of them, 3, 29 and 60, are simply as much as the graphics chip can do. The other three,
36, 61 and 68, had the same surprise: the short black film while the vehicle is put back onto the track. Its black sheet has a soft shadow made of 18 layers. Each layer was drawn with the full light of the world, only to come out black.
In races 5 and 13 the picture stopped for about 0.15 seconds, because a large camp came near and was handed to the graphics chip in too large a piece.

Both have been repaired since, and the console agrees. Driven again on 30 December (build `9a7463e5`), the longest picture under the film took 48 ms in race 36 and 42 in race 61, instead of 150 and 117.
In races 5 and 13 the camp comes in without a stop, and no picture takes longer than 59 ms. Race 68 did not need the film this time. What remains are the three races that are simply too much for one second.

## Waiting

A long wait is lost speed too. From the start to the world of the first camp it took 69 seconds on 24 December, now 41, and the menu is there after 10, because
the world loads behind it. The way there was a list of small things: 599 little reads of plants became 47, the water of the first picture is made
beside everything else and not after it, and work that waited in a queue is spread over the three processor cores. Some of it proved to be no gain on the console, whatever the
emulator had said. A race loads in 13 to 19 seconds, a restart takes about 3.

Sources: [progress](../PROGRESS.md), [console testing](../CONSOLE_TESTING.md).
