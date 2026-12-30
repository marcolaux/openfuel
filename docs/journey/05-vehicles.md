# 5. Vehicles

[Contents](README.md) · [Before](04-world.md) · [Next](06-menus.md)

The first versions drove with simple physics of the port's own. But how a vehicle leans, slides and lands is much of what
makes a driving game.

On 22 December the vehicle step of the PC game was ported: the body, the tyres, the drive train, the driving aids and the
contacts of the hull. Every vehicle brings some hundreds of tuning numbers in the game's files; the port reads them.
Computer drivers and traffic got the same step the same day. Details came with it, such as the five vehicles with six
wheels, which the original treats in its own way.

What one sees was done beside what one feels: riders that sit on their bikes, liveries, dirt, wheel tracks, dust and
water spray.

![A race: riders on motorbikes, a fence of tyres, floodlights and lorries](../images/race.jpg)

On 27 December damage became visible. The original's rules were read from the program: scraping at speed throws sparks, a
battered engine smokes white and then black, and the body bends where it was hit. The game's vehicles carry the dents
already, as an offset for each point of the sheet metal; the port only had to find and use them.
Doors, bumpers and mud flaps hang on springs the game describes in plain text: they rattle after hits, and in the end they fly off.
The same text makes engines and exhaust pipes shake with the engine speed, and the fans of the hovercraft turn.
The hovercraft itself could not do what it is for: it sank in the first lake, and with it the only challenge that is driven with it. One value
in its description, which no other vehicle has, tells the original that water carries it.
The other vehicles seemed to float a little, until they got the soft dark patches that the original lays under them.
Riders let go of a wrecked bike and tumble for the second until it is put back on the road.

On the roads of the free ride 15 rare vehicles go round, the Mavericks. Until 27 December an ordinary vehicle of the same class stood in
for each. Now each is loaded when one comes near its roads, in the olive paint the original gives them. One of them, an SUV, was plain white at
first: the port had looked for its pictures by the wrong name, and 14 more vehicles had worn the wrong ones without anybody noticing.

![A tall truck with olive and turquoise paint on huge tyres, on a dirt road in red hills](../images/maverick.jpg)

While driving, Square, Triangle and Circle do what they do in the PlayStation 3 version.

Sources: [vehicle physics](../VEHICLE_DYNAMICS.md), [effects](../VEHICLE_EFFECTS.md), [camera and controls](../RETAIL_CAMERA.md).
