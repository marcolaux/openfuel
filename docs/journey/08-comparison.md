# 8. Holding it against the PC

[Contents](README.md) · [Before](07-sound.md) · [Next](09-speed.md)

"It looks about right" turned out to be worth little. The method since 22 December: stand the vehicle at fixed places at
the first camp, take the picture in the port and in the PC version, and look at them side by side, then measure.

The comparisons led to many corrections; one example is a sun flare that the port had added and the original does not
have, which was taken out again.

It also found mistakes in the measuring itself:

- Some early brightness numbers were wrong because screenshots of the emulator's window carry the colour profile of the
  computer screen. They have to be converted before numbers are read from them.
- The port sets its exposure from the finished picture. It came out two thirds too high at the first camp, because the
  compass, map and dials were left out of the measurement, and under them are bright sky and ground markings.

Some attempts did not reach the PC look and were dropped, among them a glow taken from the picture before and a drawn sun.

On 26 December three more camps were held against the PC: dunes, snow under a dam and a pine forest, by day and at dusk. Light and
colours were close, but the smoke over the camps was thin and the red glow of the fires nearly gone. The fast way of drawing cuts
everything brighter than white, and smoke in the sun is several times brighter. Now its colour and density are worked out so
that the result comes near the original's. The low sun was lost in the same way: its disc shines through thin smoke on the PC and had faded into
the sky here, so it now shines through again.

One difference stayed for a day: hills cast no shadow from afar, so the camp under the dam lay in the sun at dusk and not in the
shade as on the PC. Drawing the hills into the shadow map a second time was too expensive. Now the processor works out, for every
few metres of ground, how high one has to stand to see the sun, and everything on the ground takes its light from that. The camp's
smoke was forgotten at first and kept shining in the shade; it asks the same map now. The cars gave themselves away longest: their
paint went on mirroring the evening sky as if they stood in the sun, and the little picture they mirror had been taken before the hill
was there.

At ten in the evening the same camp was warm red-brown on the PC and grey-green here. Ground, sky and exposure were all innocent. The
original simply stops drawing shadows at half past nine, while the port went on as long as the sun was above the horizon, and
at ten it still is, by a hair. So the last red light was taken away as shade. One rule about the clock put it right.

Then the dark corners were too red. The original has a small step that lets every dark pixel turn bluish at night, as eyes do, and
leaves fire and sky alone. The fast way of drawing had left it out, because a pixel here cannot see its own finished colour. A short
detour of the picture through memory, where it can, gave tyres and ground at the first camp the PC's colour to within one or two levels. The detour
costs the console 1.3 to 3.2 milliseconds a picture, too much for this, so it is switched off again in the fast modes.
Then it turned out that the step takes nearly the same few shades of red from everything that is dark. That much can be done blindly: the frame that darkens the corners
of every picture anyway now subtracts it on the way, and the dark corners at ten are nearly grey for free.

The steep wall beside the camp under the dam had big dark blotches: from 40 metres on only a coarse rock texture was left there. Fine
textures everywhere cost the console too much time, so now only the rock on slopes keeps them. The blotches are gone; the wall is still darker than on the PC.

At a camp in a canyon the PC's ground was cracked and ours was covered in pebbles. It looked like a slip of the PC game, a wrong picture
bound once, and was written down as one. Another day, another session, the same cracks. So the ground was read straight from the memory of the
running original, point by point, and there were two layers the port had never heard of: the bare soil between the grass, all over the
map. The tool that turns the old program back into readable code had silently dropped the two lines that make them.

At dusk in the dunes the golden glow was then too much of a good thing: it lay over lorries and flags that are dark on the PC, and
made the whole sky bright. With the sun in open sky it now stays off near things and is much weaker; behind a hill it is half as strong as at first,
because the console shows that scene brighter than the emulator, in which the glow had been chosen.

By day the fast settings looked darker than Original in the first race. The larger part of that was a fault of the ruler: the tool that works out the
brightness on the Mac took the white letters of the race display for strong lamps. The rest was real. Where sunlit grass is so
yellow that red and green are at their limit, the light meter took it for something as bright as the sun and turned the picture down.
It no longer does.

What was left turned out to be shade. On the PC the trees beside the track throw long shadows over the meadow, and the light meter
opens up for them until the sunlit grass between glows. The fast settings had no shadows of trees near the car, so the meadow was evenly
lit and evenly dull. The trees now go into the shadow map, a few hundred triangles, and the glow came back by itself.

Then the PC was set beside the port at a stop in a burnt forest, and ours lay under thick blue fog while the PC was dry, brown and clear. The
fog on the map was there, but tiny. The original raises it to the fourth power before it reaches the air, so a little fog is as good as none. The port had
taken the square root, which makes a lot out of a little: more than a hundred times too much at the start of one race. The function is only a page long; it
overwrites the fog with another number half way down, and nobody had noticed. To be sure, its machine code was run on its own and asked. With the
fog went a green tint on the trees and a yellow sky, and some races got their golden light back.

One place still looked wrong: a bend in a pine wood, looking towards the sun. On the PC the trees below the sun are yellow-green and seem to glow, ours stood
dark and blue before a white sky. Parts were switched one at a time, and only one mattered: the bloom, the light that spills from a very bright sky
over what stands before it. The fast settings had a stand-in for it, but only for a low sun. Now the port works out from the original's own formulas how
much light spills round the sun, and in which colour, and the stand-in gives that. It has the right colour below the sun and is still too weak to
the sides, though since the evening it reaches trees at the edge of the picture, which it had left dark.
That light then lay over the sky as well, where the PC has none to add: a white sky cannot get whiter. Now the trees keep it and the open sky does not.
That in turn made the light jump, most of all with the sun at the edge of the picture: each picture takes its light from the one before, and took more out of the sky than had been put in, so strong
and weak followed each other. Now every pixel says how much it got.

In the same bend the road was too dark as well. The first guess, the sun's reflection on the tarmac, was only half of it. So each number that goes
into a road pixel was painted onto the road as a strip of colour, once with the original's program and once with the fast one. Six strips were alike and one was not: the
clearness of the air, which the original lets rise a little above one. The fast program sent it through a channel of the chip made for colours, and that ends at one.
Every road had been too dark by day, by up to a quarter, since the fast programs exist. Both settings have it right now; the reflection only Quality. It had been kept out of the
races for fear of its cost, until a measurement on the console found none.

The quality setting called Original exists for this comparison; it is too slow for the console. Performance and Quality,
the settings one plays with, were built up from the fast side and measured against it. Which of them runs when: chapter 9.

![A buggy on a sandy plain, camp buildings ahead, speed dial bottom right](../images/drive.jpg)

Sources: [lighting](../LIGHTING.md), [progress](../PROGRESS.md), [conventions](../CONVENTIONS_CHECK.md).
