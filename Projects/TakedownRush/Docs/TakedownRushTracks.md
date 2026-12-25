# Takedown Rush courses

A course is one scene of this project: `Scenes/<n>_<name>.swimscene`, the number being its place on the menu. The road, the land, the water, what stands where, the colours and the race are in it. The cars and paints are small files in the project's `Assets`. `Swim Engine.exe`, the editor's Play and an exported game all read these files; there is no second copy in code. The game makes no models, pictures or sounds itself: it loads what is in `Assets` (see *Assets and the baker*).

## Changing one

In the editor (the engine's `docs/Editor.md`): open the project and the scene, change something, press Play. The course is drawn in the scene view as the race builds it.

- A change to the road shows at once as a plain strip with the new line, width and banking. The baked course stays as it was made, and the status bar says that *Build > Make Assets* is due, which reads the saved scene and makes the files again. Light, sky and colours that only the picture needs change at once.
- What breaks a rule (below) is counted in the status bar; point at it for the list.
- Play drives what is on the screen, saved or not, with the scene's *Race Rules*.
- Agents have the same through the editor's tools: `spline_edit`, `entity_update`, `scene_settings`, `scene_problems`.

In the console, of the editor while it plays or of the game's own program: `racing_reload` reads the files again, `racing_view <track> <metres>` stands on a course without a race, `racing_tour <track> <folder>` takes pictures of all of it. `TakedownRushTools audit <folder> [tracks...]` lists what breaks a rule and draws a map with the corner numbers; `racing_validate` of the inspector and the tests `Game.Racing*` check the same rules. A file that does not read keeps the course as it was, and the log says what is wrong.

`Swim Editor.exe --scene-dump` and `--scene-build` turn a scene into text and back.

## What is in the scene

Metres, x east, z south, y up. Places on the road are numbers of points of its spline: `3` is the middle of the fourth corner (they count from 0), `3.5` half way to the next. In the scene view they are marks that can be dragged along the road.

| Component | What it is |
| --- | --- |
| Race Course, with a closed Spline of the shape Corners | The road: a point for each corner with its height and radius, joined by straights. A point may have a width (0: what the lanes need) and a banking on top of what the bend gives. The component has the names on the menu, `Lanes Per Side`, `Lane Width`, `Start` (the grid) and `Tunnel Name` (over the mouth). |
| Road Jump (under the course) | A 44 m ramp to the lip, at `At`. With `Gap` there is no road for that many metres after it. `Piece` is the show in the gap (`SetPieces.cpp`), `Title` what the jump is called; no sign in the world says it. Both ends of the road over the gap are finished: a striped edge, broken deck or beams, piers. The player is given the speed to clear it, and no flight goes further than the gap and 65 m however fast the car came (`Track::LimitRise`). `Camera` and `Film` only say where `racing_tour` takes its pictures of it from. |
| Tunnel | From, to: dressed for the scenery (`Tunnels.cpp`), an aquarium on the coast, ice in the Alps. The land stays off it. |
| Shortcut, with a Spline | Leaves the road at `From`, goes by the spline's points and joins at `To`. `Style` is what it runs through; it decides the ground, the fences and what there is to drive through. |
| Side Road, with a Spline | A road off the course. One that joins it again can be raced by a route; one that does not is a street that leads away. A Side Road Jump under it is there when it is raced. |
| Race Route | Another version of the course that races the side roads it names. The stretch each one replaces is shut. |
| Roadside | From, to, side, kind: `Open`, `Dense`, `Park`, `Plaza` (screens and neon), `Cliff`, `Village`, `Woods`, `Works`. |
| Course Water, with a Spline | Closed a sea or lake, open a river of the spline's width. `Waves` makes it the open sea, drawn as the engine's FFT ocean: how high its big waves reach over the calm level (keep it under the quays). Waters that touch need the same level to be one sheet. Not `Wet` is a dry one: a gorge, or under a jump a storm channel, a railway, a fire pit or a motorway, whatever its `Piece` lays on the bottom. |
| Course Hill | `Steep` 0 a round hill, 1 a table mountain. |
| Landmark | The kinds are in `SceneryLandmarks.cpp`. With a Spline it goes along it. Over or in a gap: trains, sharks, the ring of fire. |
| Race Spot | A billboard to smash: it must stand on a road, and on one that some route races. Or a takedown spot: its sign stands at the nearest barrier, or a little along the road when another road leaves there. |
| Anything of the engine | Meshes, models, lights, particles and prefabs beside the road are in the race as well; those with a static body are as solid as a barrier. What the `Scenery` group holds was put there by `TakedownRushTools dress`; the rest is the person's own: the rules below do not check it, and the scenery does not make room for it. |

| Scene settings | |
| --- | --- |
| Course Look | Night, rain, snow, the sky, sun, haze, ground, wall and accent colours, exposure and so on. Haze has the colour of the theme and is thin: a dense, pale one is the white fog that washed the courses out. |
| Course Land | The scenery (`City` to `Freeway`), the seed of the scattering, and the land away from the road: rough, rise, from, to, horizon, sharp. |
| Race Rules | Laps, opponents, takedown target, traffic. They are for Play and for scenes; what is picked on the game's menu goes before them. |

There are no checkpoints: a lap is measured along the road (`RaceDirector`).

A race needs ten courses, `0` to `9`. Another number is another array size in C++ (`TrackCount`).

## Assets and the baker

`Tools/Bake` is the program that makes the models, pictures, materials and sounds that code works out (the engine's `docs/Baking.md`): *Build > Make Assets* in the editor, or `TakedownRushBaker "*"`, or only some with `TakedownRushBaker "Models/SunsetBoulevard/*"`. Nothing of it is in the game. `Tools/Bake/Generators` has the shapes.

| Files | What they are |
| --- | --- |
| `Models/<Place>/Land.glb` | The land and water of a place, in stretches. |
| `Models/<Place>/Tracks/<route>.glb` | The roads, walls and tunnels of one route. |
| `Models/<Place>/Props`, `Landmarks` | One model each: a house, a tree, a lamp, a castle. Many entities of the scene show the same one. |
| `Courses/<Place>/<route>.course` | What the race has to know and nobody sees: the line, collision, the lamps of its tunnels and forks, what can be smashed, what moves (`CourseData.h`). |
| `Models/<Place>/Moving`, `SetPieces/<Kind>` | What moves in a place and in the shows over its jumps, one file each; the game reads such a folder as one kit. `SetPieces/<Kind>.glb` is the part of the show that stands still. |
| `Models/Props` | What can be smashed and the pieces it breaks into, one file each, shared by all places. A place gives them its own colours (`Materials/<Place>`). |
| `Models/Cars`, `Models/Traffic` | The body, glass, wheels and exhausts of a car as named parts; its wreck in `Wrecks`. |
| `Models/Reel` | The street of the loading screens and what stands beside it, in a folder for each kind of country. |
| `Models/Garage` | The room around the car on the car page. `Scenes/Menu.swimscene` says what stands where and has its lamps: open it in the editor to furnish the garage. The car stands on the entity with a `Garage Car`, which also says the one to show while editing; the camera with a `Garage View` is the page's view. |
| `Models/Driver`, `Models/Flame` | The driver a hard crash throws out, a named part for each limb, and the cards of the boost flames. `RaceDrivers` and `RaceFx` move them. |
| `Materials`, `Textures`, `Sounds` | By place, car or use. |

What stands in one place is in its scene, in the group `Scenery`: open the scene in the editor to move, replace or add things. To replace a model everywhere, put another in its file's place and take it out of the baker, or Make Assets overwrites it. The entity stands at the middle of the model's underside.

The scene has the lamps of all three routes. A race lights the ones nearest to its own road, 260 at night and 90 by day with those of the `.course` file (`CourseProps`, `MostLamps`).

After a change to a road or to the land:

1. *Build > Make Assets*, for the road, the land and the `.course` files.
2. `TakedownRushTools dress <track>` when the scenery should follow. It makes the group `Scenery` new, so what was moved in it by hand is lost; things outside the group stay.

## Cars and paints

| File | What it is |
| --- | --- |
| `Assets/Cars/<0-9>_<name>.swimdata` | A `Car`: name, line under it, body, the five stats, pitch of the engine, the paint it comes in and the numbers it drives by (two references). |
| `Assets/Cars/Handling.swimdata` | A `Car Handling`: what the stats mean on the road: speeds, grip, mass, boost, for a car with 0 points and for each point. |
| `Assets/Paints/<0-21>_<name>.swimdata` | A `Paint`: colour, finish and wheels. 0 to 11 are free, the others are won on the ten maps. |

They are data assets (`docs/DataAssets.md` of the engine). Pick one in the editor's assets and change it in the inspector: a race that is being played drives by the new numbers at once, and paints and bodies are there with the next Play. For a car that drives by its own numbers, duplicate `Handling` and drop the copy on the car's *Tuning*.

## Routes

A course number is the track plus 10 for its second route and plus 20 for its third: `racing_race 12` is Red Rock Canyon's second. The menu has a ROUTE row. Every road a race does not use is shut with see-through walls of moving yellow arrows, placed by the baker, so a junction reads as a junction. Where a shortcut leaves the road a striped bumper stands between the two.

## Things to find

Every map has 10 to 12 billboards, three takedown spots and its big jump. `Byways.cpp` places them and the carts, stalls and benches on the shortcuts; `Smash.cpp` breaks them; `RaceProgress.cpp` keeps what was found in the saved setting `racing_progress`. All of a map's finds win its paint (`PaintCount` + track). `TakedownRushTools extras <course>` suggests places for billboards and takedown spots.

## Turns

Every bend that turns more than about 17 degrees gets its signs by itself when it is baked (`SceneryProps.cpp`): lit arrow boards round the outside, on the wall in a tunnel, and a curved arrow on both sides of the road ahead of it.

## Models

`SetPieceModels.cpp` has the shapes that are seen from close by: sharks, planes, trains, lorries, tentacles. They are sculpted (`Engine/Systems/Renderer/Runtime/SculptMesh.h`: ellipsoids, bodies from ribs, fins, round boxes, blended and carved, then skinned) or turned on a lathe. `TakedownRushTools models <folder> <names>` draws one from four sides without starting the game. A show always begins at its beginning, out of sight, however late the player's car reaches the ramp.

## What stands beside the road

- `SceneryProps.cpp` scatters each scenery's buildings, trees and lamps, along every road that some route races as fully as along the first.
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

All of it runs on all three routes and on the roads that are shut. The test `TakedownRushForks*` drives the player's car at every fork: hands off it goes straight on, steered it ends up on the road that was meant.

`FindZFights` (`ZFightCheck.cpp`) finds two colours in one plane, which flicker; `SeparateLayers` moves them apart. The tests run it on every car, and `TakedownRushTools flicker` on all the meshes.

A shortcut that shares the road too long joins at too shallow an angle: move the last point of its spline away from the road, or `To` a little earlier.

Bridges over the road are placed first and come down to the ground on ramps; buildings and trees keep off them.

## Looking at it

| Command | What it does |
| --- | --- |
| `racing_view <track> <metres> [height] [yaw] [pitch] [metres right]` | Stands on a course. From straight above: `racing_view 1 2650 80 0 -89`. |
| `racing_tour <track> <folder> [all\|air\|road\|side\|shortcuts\|roads\|stunts\|tunnels\|extras\|places\|photo] [quit]` | Pictures of a whole course. |
| `racing_film <path>` | Pictures of the next stunt jump of a race, take-off to landing. |
| `racing_cup [races] [one\|random] [autopilot] [laps] [track]` | Straight into a Grand Prix. |
| `racing_ram_test 5` | The autopilot player drives at billboards, carts and stalls and takes every shortcut. |
| `racing_log 1` | Also says, once a place is loaded, how many of its models are shown and how many are missing (always 0). |
| `racing_log 3` | Also reports the frame time by place on the course. |
| `racing_reload` | Reads the courses and cars again. |
| `racing_reel_shot <n>` | Holds the loading reel to one camera (0 is the front of the car; -1 mixes them). |
| `racing_menu [page] [track]` | Opens a page of the menu: main, cup, track, event, car, options, graphics or audio. |
| `racing_pause [page] [row]` | Pauses the race on a page (0 to 4) with that row chosen. |
| `racing_garage [car] [paint] [finish] [accents] [accent paint] [wheels]` | The garage, with that paint job. -1 is "the one that suits it" for the finish, accent paint and wheels. |
| `racing_podium` | Straight to that screen. |
| `racing_press <confirm\|back\|up\|down\|left\|right\|pause>` | Presses a button of the menus. |
| `racing_callout <size> <text> [/ smaller text]` | Shows a line in the middle of a race, to check that its banner fits (80 is the usual size). |

## Interface

Every screen is a prefab in `Assets/Ui`: open one in the editor to move, recolour or retime it. The game only says what is in it, by the names of the elements (`RacingUiTests` lists those it needs). A list has one `Row`; its parts named after a kind of row, with and without `chosen`, are the looks a row can have, and the game shows one of them. The empty boxes `Map`, `Fire` and `Markers` are filled by code: the maps, the boost flames and the arrows over the rivals.

The garage behind the menu is `Scenes/Menu.swimscene`. Its entity with a `Garage Car` is where the car stands, and the camera with a `Garage View` is what the car page sees; the editor shows the car too. Controller vibration (`RaceRumble`) is set in the options, `input_rumble` 0 to 1.

## Loading

While scenes switch, `Showreel` races through the place that is being loaded, with its kind of trees and rocks or a street of houses beside the road (`Models/Reel`, made by `Tools/Bake/Reel.cpp`). There are no still pictures. The files of the course are read on helper threads meanwhile (`PreparedTrack`, `TrackScenery`), and `CourseProps` puts the scene's entities up a few at a time.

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
