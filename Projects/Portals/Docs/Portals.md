# Portals

Two linked rifts, what fits through them, and chambers to use them in. The engine has the rifts, the first-person character, the gel and the effects (its page EngineRuntime.md); everything here is the game.

| Scene | What it is |
| --- | --- |
| `Scenes/Menu.swimscene` | The first screen. The behaviour Chamber Menu makes a card for each entity below it with a Menu Choice. |
| `Scenes/PortalLab.swimscene` | One chamber made by hand. |
| `Scenes/Endless.swimscene` | One entity with Endless Chambers: the seed, how hard it begins and whether it begins with a small one. The game designs the rest. |

## Making a chamber

Any scene with a Chamber Start is a chamber, and Play plays it. Copy PortalLab.swimscene to begin with, and add a Menu Choice for it. The view shows the parts and the water as the game does.

| Component | On | What it does |
| --- | --- | --- |
| Chamber Part | a cube | A floor, wall or lamp of that size. Ceramic takes rifts, Stone and Metal do not, Hazard and Glow shine; nothing touches Glow. Its own mesh replaces the cube, with tiles of 2 m that line up with the parts beside it. |
| Chamber Start | an empty entity | Where the player steps in, facing the way it does. One has First on. The others are places to come back to, once the player has stood in their area. |
| Chamber Prop | a mesh with a dynamic Rigidbody | Can be carried, coated with gel and sent through rifts. |
| Chamber Platform | a mesh with a kinematic Rigidbody | Goes to Travel and back, and carries the player. |
| Chamber Door | a mesh with a kinematic Rigidbody | Moves by Travel while a plate holds it open. |
| Chamber Plate | a flat cylinder | Holds its Door open while the player or a prop is on it. |
| Chamber Beacon | anything | The goal. |
| Chamber Water | an empty entity | As wide as it is scaled, with its surface at its height. Whoever falls in starts again. |

Lights, models, particles and behaviours beside these are there in the game too, and so are the scene's Sky and Look. `Source/Chambers/ChamberTypes.h` has the components, `ChamberBuilders.cpp` shows them in the editor and starts the game, `Source/Scenes/PortalLab.cpp` plays them.

## Playing

In the portal scenes, WASD moves, Space jumps, Shift crouches, the mouse buttons open the two rifts, E picks things up and presses buttons, P closes the rifts, and H toggles flight without collision. In `PortalEndless`, the first M powers everything in the chamber and the next goes to its exit.

Both kinds of chamber share `Portals::PortalScene`. Escape opens the pause screen.

For scripted runs there are these console commands: `lab.view <x> <y> <z> [yaw] [pitch]` (stand there and look that way; without arguments it prints where the player and the props are), `lab.fire <0|1>` (shoot the mint or magenta rift where the view points) and `lab.use` (the E key). `PortalEndless` also has `lab.chamber [seed] [difficulty 0-6] [anything]` (start over with those chambers; a third argument starts with a pocket room) and `lab.solve` (the M key), and `lab.look <door|button|ray|stream|bridge|vent|outlet|sentry|gel|water|next> [distance] [walk]` (fly to one and look at it; it also takes how the name of a thing in the chamber begins, as `Plate`, `Walkway` or `Lamp`; a third argument turns flying off; `next` lists the loaded chambers and goes to the next one once it is ready), `lab.gel <1-3>` (spray green, red or white gel), `lab.drop [sentry|ray]` (put a new cube 2.5 m ahead, or move the first sentry there, or into the first ray) and `lab.check` (hold the chamber against its plan: whether a rift fits at each planned spot, and whether anything is in the way of the planned flights. It does not prove that a chamber can be finished).

## The endless chambers

- **Chambers:** `Source/Chambers/Arena.*` generates each chamber as a grid of cells with floor and ceiling heights, areas, devices and jobs, in one of 12 shapes. `ArenaSolver.cpp` finds the moves between areas (walks, hops, leaps, flings, rays, streams, vents, bridges, red gel and so on, with its own copies of the player's numbers, so change both) and searches for a way to finish every job. A candidate is rejected if it cannot be finished, or is too easy. It must use what it was made around, or need a fling, and flings score highest. Of those left, the one that scores best and is least like the last 5 wins. Each chamber has one of three sizes (`Arena::Size`, `Carver::Span`): most are small or medium, mostly 44-76 m on a side. Large ones are rarely asked for, and not right after another, but a room that does not work out gets larger after enough tries. `AddPlay` adds cube dispensers, gel and often a vent, and most rooms have sentries to take out. Generation runs on another thread; it takes a few seconds. The solver only knows the moves it models: a player can find others, and green gel nozzles are left out of it. `PortalEndlessRooms.cpp` builds the rooms, the biome's look and the window rooms, `PortalEndlessDevices.cpp` makes the devices, `PortalEndlessTrails.cpp` runs the trails, `PortalEndlessMovers.cpp` has the platforms, vents and sentries, and `PortalEndless.cpp` runs the rest. The one behind, the current one and the next are loaded, as are older ones with a rift in them: those keep simulating, however far away the player is. A plan that would have to take the place of one of those is made again, up to 3 times; then the old chamber goes. A player who goes back to an older chamber with no way on, and no rift ahead, goes on from there. The next one is added only once it has been generated and the current one's entry door is shut. Each chamber releases its own meshes when it unloads, because the geometry heap holds a limited number. Water sends the player back to the start of the chamber.
- **Pocket rooms:** every third chamber is a small one, about 20-28 m by 24-56 m (`MakePocket` in `ArenaPockets.cpp`), around one of 11 ideas (`Arena::Puzzle`). Each also has sentries to take out, and a cube dispenser and gel where they fit without getting around the idea. In the ray room, sentries stand in the turned ray. Its layout is written by hand with some freedom, and none of the last 4 ideas comes again. The solver must find a way to finish it that needs the move it is about. Then more walls turn white wherever that stays true. Pocket rooms are left out of the history that large chambers are compared with.
- **Doors, trails and walls:** a trail runs up the exit door's frame, in its own lane, to its lamp on the panel above. No wall corner may fill a slab that is already there (`Arena::IsSlab`): `BuildWalls` and `CornersOf` in `ArenaSolver.cpp` both follow that rule, so change both. Frost (blended) and ivy (masked) are flat planes 3 mm off the wall, just under the trails (`GetCoverMaterial`). Their shape is all in their textures.
- **Vents:** a vent pulls from up to 22.5 m. A rift draws for it only within 12 m of its mouth, close to its axis and facing it, and the other rift then pulls from 9 m when the first is at the mouth, down to 4 m at 12 m, in front of it only. The outlet blows away what is in front of it or in its flare, until that is going 11 m/s out of it. What reaches its mouth travels through the tube (`Vent::Route`) to the outlet and is blown out there. The player moves along the route without collision (`PortalCharacter::Ride`). Props fly along it as bodies, and one that strays more than 1 m is put back on it. A vent leaves what it threw alone for 3 seconds (`Vent::Thrown`), or it would catch it in the air. Vents are never switched off by a job.
- **Sentries:** they sweep a laser around, lock on while it stays near the player (longer the farther away they are), then fire where they look, also through rifts. When they lose the player they search for a while, and they have to lock on again. A ray sets one on fire, and about 3 seconds later it explodes (`UpdateFires`, `Explode`): that throws what is near, sets fire to sentries beside it, and counts as down. They are tall enough for rays that leave a rift at the foot of a wall.
- **Fling music:** `PortalScene::UpdateFling` looks ahead along the flight, also through rifts (`PortalCharacter::LookAhead`), and starts a phrase up to 0.45-1.1 s before its speed is reached. It skips one if the player would land too soon, and only landing starts the set over.
- **Gel:** `Engine::GelField` (`Systems/Portals/GelField.*`) moves the blobs, also through rifts and along streams, and keeps a grid of 0.25 m cells for each painted face. It knows three kinds, and the game says what they are (`Source/Chambers/PortalRules.h`): green is fast, red bounces and white takes rifts. The player only asks what a surface feels like (`SurfaceFeel`). `Engine::GelSurfaces` (`Shaders/Slang/Features/Gel.slang`) draws it: each blob is a quad that traces one surface merged with its neighbours, and the coats are drawn from the cells. `PortalSystem::AcceptsAt` lets white gel make a surface take a rift. Each blob carries a stretch, a damped spring that its movement and impacts stir, and nearby blobs of one kind pull on each other. The first blob that hits a prop coats all of it in place of any other coat (`PortalScene::CoatProp`): red makes it bounce, green makes it slide, and white or water cleans it. `GelField::OnBody` says where a blob hit a body, how fast and how big it was, and each hit also knocks the prop and spins it (`PortalScene::HitProp`). Red gel makes it hop up and away from the hit at once, at most every 0.35 s, so it can knock a sentry over.

To report a chamber that cannot be finished, run `lab.spot` in the console: it prints the seed, the difficulty and the chamber's number. It only moves the player if it is given a number. `lab.check` compares the plan with the room that was built, and looks for anything solid behind or in front of every planned rift (vents' tubes too), and on every planned flight. The plan keeps white faces away from baskets and tubes (`DarkenBeside`) and the exit's passage away from open cells, or something would stick out right in front of a rift. It closes the rifts.

## Files

The portals themselves (what is seen through them, passing through, gels, cutting walls) are the engine's: `Engine/Systems/Portals` and the renderer. Here are only the chambers, the devices, the caster and the menu.

- `Models/Fittings`: what the endless chambers are furnished with, a file for each part, as large as it is there (cubes, pipes, eyes and bolts are 1 m across and scaled). Parts in the material `Signal` take on the colour that code gives them. Colliders are in the code: keep to the size. `Models/Devices`: rings, rotors, glass, blades, the sentry. `Models/Caster.glb`: the caster in the hand. `Materials/*.swimmat`, `Textures/Panes/*.png`: what they are made of. `PortalArt` asks for them by name while the loading screen is up.
- `Tools/Bake` makes them: `PortalsBaker`, or *Build > Make Assets*. A file that somebody changed by hand is kept.
- Colours that depend on the signal or the chamber are varied from those materials at run time (`GetPaneMaterial`, `GetColored`).
- Walls, floors and vent tubes are made at run time, because every chamber is laid out anew.

## Sounds

`Tools/PortalSounds.scd` makes the files in `Assets/Audio/PortalLab` with SuperCollider. `PortalScene.cpp` lists them with their loudness.
