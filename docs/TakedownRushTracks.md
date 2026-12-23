# Takedown Rush courses

A course is one text file: `Assets/Racing/Tracks/<n>_<name>.json`. The road, the land, the water, what stands where and the colours are all in it. Nothing about a course is in code.

## Changing one

1. Edit the file.
2. `racing_reload` in the console, then `racing_view <track> <metres>` to stand on it (no race needed).
3. Check it: `TakedownRushTools audit <folder> [tracks...]` lists what breaks a rule and draws a map of each course with its corner numbers. The inspector's `racing_validate` checks the same rules.
4. `racing_tour <track> <folder>` takes pictures of all of it.
5. The tests `Game.Racing.*` check every course again.

A file that does not read keeps the course as it was, and the log says what is wrong.

## The file

Coordinates are metres, x east, z south. Places on the road are corner numbers: `3` is the middle of the fourth corner in the list (they count from 0), `3.5` is half way to the next.

| Field | What it is |
| --- | --- |
| `name`, `region`, `seed` | The names on the menu. The seed decides what the scattering does. |
| `scenery` | `city`, `harbor`, `canyon`, `alpine`, `eastern`, `tropical`, `refinery`, `forest`, `italian` or `freeway`. |
| `lanesPerSide`, `laneWidth`, `night`, `rain`, `snow` | The road and the weather. |
| `look` | Colours: `zenith`, `horizon`, `sun`, `haze`, `ground`, `wall`, `accent`; the sun's `sunElevation`, `sunAzimuth`, `sunStrength`; `fill`, `hazeDensity`, `exposure`, `saturation`, `temperature`, `clouds`. Haze has the colour of the theme and is thin: a dense, pale one is the white fog that washed the courses out. |
| `corners` | `[x, z, height, radius]` each, joined by straights. |
| `start`, `photo` | Where the grid stands (corner number); where `racing_tour <n> <folder> photo` takes its picture (metres). |
| `jumps` | `{"at", "height", "gap", "piece", "name", "camera", "film"}`: a 44 m ramp to the lip, at `at`. With `gap` there is no road for that many metres after the lip. `piece` is the show in the gap (`SetPieces.cpp`: `shark`, `kraken`, `dragon`, `train`, `avalanche` and the others) and `name` what the jump is called in the files; no sign in the world says it. Both ends of the road over the gap are finished: a striped edge, broken deck or beams, piers. The player is given the speed to clear it, and no flight goes further than `gap` + 65 m however fast the car came (`Track::LimitRise`). The race camera stays with the car; `camera` (-1 or 1) and `film` only say where `racing_tour` takes its pictures of it from. |
| `tunnels` | `{"from", "to"}`: a tunnel dressed for the scenery (`Tunnels.cpp`): an aquarium on the coast, ice in the Alps. The land stays off it. `tunnelName` is the sign over the mouth. |
| `shortcuts` | `{"from", "to", "via": [[x, z], ...], "covered", "jump", "style"}`: leaves the road at `from`, joins at `to`. `jump` is 0 to 1 along it. `style` is what it runs through: `street`, `market`, `stairs` (up a flight and down another), `dirt`, `workshop`, `boardwalk` or `yard`; it decides the ground, the fences and what there is to drive through. |
| `roads` | `{"from", "to", "via", "radius"}`: a side road off the course. With `to` it joins the course again and a route can race it; without, it is a street that leads away. |
| `routes` | `{"name", "roads": [0]}`: another version of the course that races those roads. The stretch of course each one replaces is shut. |
| `boards` | `[x, z]` each: billboards to smash. They must stand on a road, and each on one that some route races. |
| `targets` | `{"at", "name"}`: the takedown spots. The sign stands at the barrier nearest to `at`, or a little along the road when another road leaves there. |
| `zones` | `{"from", "to", "side", "kind"}`: what stands beside the road: `open`, `dense`, `park`, `plaza` (screens and neon), `cliff`, `village`, `woods`, `works`. |
| `water` | A river or gorge along `points` (`[x, z, level]`) with `width`, `bank`, `depth`, or with `"area": true` a sea or lake inside them. `waves` makes an area the open sea, drawn as the engine's FFT ocean: how high its big waves reach over the calm level, in metres (keep it under the quays). Waters that touch need the same level to be one sheet. `"wet": false` is a dry one: a gorge, or under a jump a storm channel, a railway, a fire pit or a motorway, whatever its `piece` lays on the bottom. |
| `hills` | `{"at", "radius", "height", "steep"}`: 0 a round hill, 1 a table mountain. |
| `landmarks` | `{"kind", "at", "yaw", "size"}`, or with `path` and `speed` one that moves. The kinds are in `SceneryLandmarks.cpp`. Over or in a gap: `train`, `sharks`, `firering`. |
| `relief` | The land away from the road: `rough`, `rise`, `from`, `to`, `horizon`, `sharp`. |

## Routes

A course number is the track plus 10 for its second route and plus 20 for its third: `racing_race 12` is Red Rock Canyon's second. The menu has a ROUTE row. Every road a race does not use is shut with see-through walls of moving yellow arrows, placed by the generator, so a junction reads as a junction. Where a shortcut leaves the road a striped bumper stands between the two.

## Things to find

Every map has 10 to 12 billboards, three takedown spots and its big jump. `Byways.cpp` places them and the carts, stalls and benches on the shortcuts; `Smash.cpp` breaks them; `RaceProgress.cpp` keeps what was found in the saved setting `racing_progress`. All of a map's finds win its paint (`PaintCount` + track). `TakedownRushTools extras <course>` suggests places for `boards` and `targets`.

## Turns

Every bend that turns more than about 17 degrees gets its signs by itself (`SceneryProps.cpp`): lit arrow boards round the outside, on the wall in a tunnel, and a curved arrow on both sides of the road ahead of it.

## Models

`SetPieceModels.cpp` has the shapes that are seen from close by: sharks, planes, trains, lorries, tentacles. They are sculpted (`Engine/Systems/Renderer/Runtime/SculptMesh.h`: ellipsoids, bodies from ribs, fins, round boxes, blended and carved, then skinned) or turned on a lathe. `TakedownRushTools models <folder> <names>` draws one from four sides without starting the game. A show always begins at its beginning, out of sight, however late the player's car reaches the ramp.

## What stands beside the road

- `SceneryProps.cpp` scatters each scenery's buildings, trees and lamps.
- `LocalPlaces.cpp` has the places people use: sawmill, camp, pool, big wheel, motel, mine, ski lift, ice rink, dry dock, fish market, piazza, windmill. To add one, write its function and a row with its size in the list of its scenery. It is put on level ground every 165 m, in turn, and other props keep off it.
- `SceneryLife.cpp` has what moves: roof parties, cranes, window cleaners, birds, the plane with the banner. It also has the districts of the ironworks town.

## Grand Prix

1 to 10 races (3 unless changed), on one map with a different route each time, on maps picked one by one, or drawn. 10, 7, 5, 3 and 1 points, and the grid of the next race is the order of the last (`GrandPrix.cpp`). Rivals still on the road when the player finishes are given the time they are on course for.

## The rules

`CourseAudit.cpp` has them all. A course fails when:

- a jump's longest flight and 60 m more do not fit before the next bend (60 m in all on a shortcut), the next bend already asks for less than full speed where that flight ends, it flies into a tunnel or takes off out of a bend;
- a bridge, gantry or anything else is in the way of any flight, at any speed (`Track::FlightHeight`);
- a bend is too tight, a grade is over 13 % (steps may be steeper), or there is no straight of 300 m;
- a lap is not 3600 to 6500 m;
- a shortcut saves less than 15 m or more than 420 m, runs over the road again, joins it from the far side or shares it for more than 125 m;
- two roads run through each other, or a barrier is missing with nothing behind it;
- land lies over the road, or the road hangs over land without being a bridge;
- a billboard stands on a ramp, or a takedown spot has no barrier near it;
- a building or prop floats, or anything stands in the lanes;
- a sign or screen cuts into the ground, a rock, a building or another sign (`ClipCheck.cpp`);
- two walls or props of different colours lie in one plane and flicker, where a road is near enough to see it (`FlickerCheck.cpp`). Buildings step off a neighbour's wall and roof planes by themselves (`OwnLine` in `SceneryProps.cpp`);
- the road cannot be driven (`DriveCheck.cpp`): it follows every road and junction as a car would and finds steps, holes, two surfaces over each other where roads part or meet, and gaps that cannot be cleared.

All of it runs on all three routes and on the roads that are shut. The test `Game.RacingForks*` drives the player's car at every fork: hands off it goes straight on, steered it ends up on the road that was meant.

`FindZFights` (`ZFightCheck.cpp`) finds two colours in one plane, which flicker; `SeparateLayers` moves them apart. The tests run it on every car, and `TakedownRushTools flicker` on all the meshes.

A shortcut that shares the road too long joins at too shallow an angle: move its last `via` point away from the road, or `to` a little earlier.

Bridges over the road are placed first and come down to the ground on ramps; buildings and trees keep off them.

## Looking at it

| Command | What it does |
| --- | --- |
| `racing_view <track> <metres> [height] [yaw] [pitch] [metres right]` | Stands on a course. From straight above: `racing_view 1 2650 80 0 -89`. |
| `racing_tour <track> <folder> [all\|air\|road\|side\|shortcuts\|roads\|stunts\|tunnels\|extras\|places\|photo] [quit]` | Pictures of a whole course. |
| `racing_film <path>` | Pictures of the next stunt jump of a race, take-off to landing. |
| `racing_cup [races] [one\|random] [autopilot] [laps] [track]` | Straight into a Grand Prix. |
| `racing_ram_test 5` | The autopilot player drives at billboards, carts and stalls and takes every shortcut. |
| `racing_log 3` | Also reports the frame time by place on the course. |
| `racing_reload` | Reads the files again. |
| `racing_reel_shot <n>` | Holds the loading reel to one camera (0 is the front of the car; -1 mixes them). |
| `racing_menu [page] [track]` | Opens a page of the menu: main, cup, track, event, car, options, graphics or audio. |
| `racing_garage [car] [paint] [finish] [accents] [accent paint] [wheels]` | The garage, with that paint job. -1 is "the one that suits it" for the finish, accent paint and wheels. |
| `racing_podium` | Straight to that screen. |

## Loading

While scenes switch, `Showreel` races through the place that is being loaded: its own trees, rocks and buildings beside the road (`BuildRoadside`), made on a helper thread. There are no still pictures.

From one screen to the next is a swipe to the left (`ScreenSwipe`): the old screen, menus and all, is kept as a picture and pushed out by the new one, edge to edge (`TransitionPush` at the `AfterUi` stage).

## Paint jobs

A `CarLook` (`RaceTypes.h`) is a paint, a finish (gloss, metallic, pearl, candy, satin, matte, chrome, colour shift), accents (factory, none, stripes, flash, two-tone, stripes and flash), the accents' colour and the wheels' colour. Each paint has a finish and wheels it comes with; rivals drive those. The garage has a row for each part.

- The finish is `MaterialDesc::CarPaint`: `PaintSurface.slang` adds the flakes and the colour the paint turns to at a glancing angle, in the raster and path traced renderers alike. The red channel of the surface texture says where there is paint.
- Accents are cut into the body mesh (`Shell::Accents` in `CarBody.cpp`, `FlatMesh::Recolour`), never laid on top, so they cannot flicker. A triangle's swatch is `SwLivery` plus the set of accents that cover it, and the palette of a look decides which of them show, so every look shares one mesh. Call `FlatMesh::CloseSeams` after the last cut.

## The picture

`racing_picture` picks the look (modern, arcade, retro, tv, PS2 and the others) and `racing_aspect` the shape: `screen`, `16:9`, `4:3`, `5:4`, `21:9`, or `4:3-stretched` and `5:4-stretched`, which fill the screen as an old picture on a wide one does. Arcade and TV are a curved tube with scanlines that follow the brightness, phosphor stripes and, on TV, colour crawl. PS2 has hard pixels and no anti-aliasing. The HUD stays inside the picture.

Land is coloured by its place in the world (`LandSurface.slang`), so nothing repeats.

## Speed

- `MeshDetail.h` (`AddDetailLevels`) gives the scenery levels that leave out pieces too small to see from far off.
- With reflections and ambient occlusion off (Low), haze is worked out with the surfaces (`RenderSettings::SurfaceFog`) instead of after them, so the scene is drawn into one target instead of seven. This is the largest part of what Low saves.
- Dents are worked out on a helper thread (`CarDamage`).
