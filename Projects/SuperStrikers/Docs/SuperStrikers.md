# Super Strikers

Arcade street football in Swim Engine: captains and their crews, walls, charged shots, power-ups and super strikes, over a real football simulation. The other games named under *What it borrows* are inspiration for how things feel. No asset, name, sound, character or line of code comes from them.

## What it borrows, and what it does with it

| From | Idea | Here |
| --- | --- | --- |
| Super Mario Strikers and its sequels | A captain with sidekicks, no fouls, walls, items earned by being hit off the ball, a ball that heats up as it is passed, a held shot that turns into a two-goal strike with a timing bar | Captain plus minions and a keeper; the ball's *heat*; the *hype* meter; the two-stop super strike; eight power-ups; twelve captains' moves |
| FIFA Street | Skill moves on the second stick, walls to pass off, goal replays between bars, small teams in cages | Fifteen skill moves, wall passes and the wall pop, cinema replays, caged grounds |
| FIFA | The button layout, a page of sliders for each side, cards, tactics, set plays | Same layout, 63 sliders in 17 sections, live in the pause menu, referee, styles |
| Football management games | Matches simulated from attributes, leagues, watching | Every AI match is the same simulation, stepped without a picture; manager control |

### From papers and talks

- **Ball flight.** Drag on a football drops sharply above roughly 12-18 m/s (the drag crisis), which is why hard shots seem to carry. Lift from spin saturates. `Ball.cpp` blends the drag coefficient over that range and caps the spin lift.
- **Interception.** As in RoboCup simulation teams, every player's earliest meeting point with the ball is found on its predicted path; who chases, who a pass is safe to and when a keeper comes out all read the same prediction.
- **Pass choice.** Pass probability follows Spearman's pitch-control work: the difference between the receiver's and the nearest opponent's arrival time through a logistic curve. The value of where the ball would be is a small expected-threat surface.
- **Shape.** Situation-based positioning: formation spots that shift with the ball, then local adjustments (marking, runs, spacing).
- **Keeper.** On the bisector of ball and posts, off the line by the ball's distance, committed after a reaction time.
- **Difficulty** changes how soon and how well the AI sees and decides. It never changes speed or the ball in secret. Help for the side behind is visible: better power-ups.

The research digest lists sources and which numbers are only estimates; the ones used are in the code as named constants.

## Rules of the house

- Coordinates: pitch on y = 0, x along it, z across; the camera stands on +z. Metres, seconds, radians. The home side attacks +x and never changes ends (a side-on game reads better so).
- `Source/Sim` is plain C++ and glm: deterministic, no engine. The same seed plays the same match.
- Everything drawn comes from a `MatchSnapshot`, so a live match, a replay and another channel are one code path.
- `Tuning` (sliders), `MatchRules` and `Weather` are read every tick and can change mid-match.

## Controls

The usual ones. All of it can be changed (Settings, CONTROLS, or the pause screen's CONTROLS): two places for the keyboard and the mouse, two for a gamepad.

| | Pad | Keyboard and mouse | Keyboard alone |
| --- | --- | --- | --- |
| Move, aim | Left stick | WASD | WASD |
| **With the ball:** shoot (hold for power); clear | B | Left click | Space |
| Pass | A | Right click | F |
| Cross, long ball | X | E | G |
| Through ball | Y | R | T |
| Hold for a chip | LB | Left Ctrl | B |
| Hold for a driven ball | RB | V | N |
| Skill move | Right stick | Q and a direction | H and a direction |
| **Without it:** standing tackle | B | Left click | Space |
| Slide tackle | X | Right click | F |
| Big hit | Y | R | T |
| Switch player | A or LB | Q | H |
| Keeper comes out | D-pad up | 2 | B |
| **Any time:** sprint | RT | Left Shift | Right Shift |
| Close control, finesse, shielding; volleys and bicycle kicks in the air; jockey | LT | C or mouse 4 | C |
| Use the power-up | Left stick click, D-pad right | X or mouse 5 | X |
| Swap the two | D-pad left | Z or wheel down | Z |
| The captain's own move | Right stick click | 1 or middle click | 1 |
| Skill move that way; switch to the player over there | Right stick | Arrow keys | Arrow keys |
| Next song | Back | Tab or M | Tab or M |
| Pause (Escape and Start cannot be changed) | Start | Escape or P | Escape or P |

- **`StrikersBindings`** is the table: what there is to do (`Act`), its usual keys, `Assign`, `Save` and `Load`. An act counts with the ball, without it, or always; one key may have one of each of the first two, never two that count at once. A key that is in use changes places with the one it replaces. The saved variable `strikers_controls` holds only what differs from the usual.
- **`StrikersInput`** reads the devices through the table. What is pressed in a menu, on the pause screen or to skip something does nothing in play until it has been let go (`Poll`'s `live`, `Spend`). The menus' own keys are fixed.
- Prompts (`PromptPress`, `ButtonLabel`, `MakeGlyph`) always show what is bound, for the device used last; `PromptStamp` changes when they may look different. Of a mouse button and its key, the one used last is shown.
- `Ui/StrikersBindList` is the list to change them in, for the menu and over the pause screen.
- Chip and driven change what is pressed with them: a shot is chipped, or low and hard; a pass or a through ball is lifted, or fast; a driven cross stays on the ground. Both held: a tap winds a shot up all the way by itself, in the usual time.
- A short shot in the own third is a clearance, unless chip, driven or close control is held.
- Pass or cross during a charge is a fake shot. Close control with a cross near goal is a chip.
- Skill moves go by where the second stick (or, with the skill key, the way one is running) points against the way the player faces: ahead heel flick (nutmeg with somebody there), slanting body feint, sideways step over (ball roll standing, wall pop beside the boards), slanting back roulette, back drag back. With close control held: rainbow (sombrero from the air), heel to heel, elastico, scoop, around the world.
- A button pressed while the ball is on its way is played first time. Shoot held then is a charged volley.
- Close control held with a shot at a ball in the air makes it a show: a scissor kick at hip height, a bicycle kick above the head, a scorpion when it comes from behind, a diving header at a low cross. They are hit harder and reach further, and are less sure.
- Chip held as a ball comes, or with a skill move, flicks it up to be hit out of the air. Driven held as a pass comes lets it run.
- A skill move ahead while sprinting knocks the ball on and it has to be run after (with somebody in the way it is the nutmeg).
- Close control without a direction, somebody near: the back is turned to them and the ball kept on the far side.
- A pass at a sprint is a give and go: whoever gave it keeps running.
- Driven held without the ball sends a second player in.
- A super strike: hype bar full, captain on the ball, charge all the way, then stop the marker in the green.

## The ball and the bodies

- **Nobody carries the ball.** `Dribble` (`MatchBall.cpp`) hits it, now and then, to where the player will be; in between it rolls by itself. Short touches when jogging or turning, long ones at a sprint. `Technique`, balance, pressure, wet ground and tired legs decide how far a touch strays. *Length of touch* and *Touch error* change it. Only tricks, throws and the keeper's hands hold it (`Carry`).
- A ball away from the foot is anybody's: `Contest` lets whoever reaches it first take it, and a body in between shields it.
- `Separate` and `Bump`: shoulders push by weight and speed and cost balance, which comes back over a second. Low on it, a player wobbles, stumbles, falls.
- `Strike` asks `Miss` how cleanly the ball is met: where it lies, turning, speed, pressure, balance. That sets the spread, the pace and the spin. The dice only choose the side; *Chance* scales it.
- `ReadPerson` bends a run towards a loose ball, more when it is near and the stick agrees (*Help to loose balls*).
- **Bodies are bodies.** `BodyParts` gives each player a head, trunk, hips, arms, thighs and shins where the pose has them. A ball meets the part it hits, along the way it flew (`FirstTouched`), and comes off that part; a tackle is a leg against a leg (`DeepestPair`). A kick or header happens only when the foot or head is at the ball (`Meets`); the swing and the jump are timed to it (`FindContact`), it is never moved to them.
- **Passes go where the stick points.** `AimPass` looks for a mate in a cone round the stick and weighs who can be reached; with nobody there it goes into the space. `AimThrough` solves for the place where ball and runner meet. The aim follows the stick until the foot strikes (`Follow`). *Aiming help* (Passing) sets how much is corrected.
- A button pressed before the ball is there is kept (1.15 s): the player runs to it and plays it first time.
- Keepers have hands only in their own box (`MayHandle`); outside they use their feet and body. A perfect super strike can be parried, a poor one more often.

## When the whistle goes

- `StopPlay` starts `Phase::Stoppage`: the ball runs out, the one who was hit suffers, the card comes out after a second. Then `Dead` puts the ball down and the kick is taken. The heavier the foul, the longer it lasts (0.75 to 3.6 s).
- The scene shows a foul again when it was a blue or red card or a hard yellow, from one or two sides, behind a wipe in both sides' colours (`Wipe.swimprefab`, `StrikersHud::Wipe`). Goals go into and out of their replays the same way. Any button skips.
- `Match::Skip` ends any break: walk-on, celebration, card, a ball on its way out, a taker walking to it. A does it. Where players would have to walk a long way they are cut there with the camera (`MatchSnapshot::Cuts`), first to a close-up of the taker, then back to the pitch.
- Before the kick-off both sides warm up (`Animations/Warm Up`), then the captains are shown and everybody takes their place.
- The arena has none of that: the ball goes straight back, and after a save the keeper throws it to you (rolls it out of the box when you stand at its feet), goes back to its line and leaves the ball alone on the way.

## Sliders

`Sim/Tuning.cpp` is the table: name, section, range, usual value and what it does. A new one is a line there and one in `enum class Slider`. The sections (`SliderGroup`) are a list of their own on the page; each says how many of its sliders were changed, and the key for AS USUAL puts a whole section back.

## The AI

- Three layers: the side (shape, line, who presses, when the keeper goes up), the player without the ball (runs, marking, cover, chasing by earliest meeting time), and the one on it (every shot, pass, lob, through ball, dribble, skill and clearance is scored by odds and worth, and the best one done).
- `Difficulty` and the two *Mind* sliders change how soon and how well they see and choose. Styles per team change what they like.
- The keeper goes up for set plays when a late goal is needed, by aggression and `KeeperRoam`.
- How fast each captain's own move comes back is set from simulated leagues (`AbilityPace` in `MatchShow.cpp`), so that all twelve sides are worth about the same.

The ball's true radius is `BallRadius` (0.14 m, a little larger than life so that it reads from the stand); the presets scale it: 80% in Pro and Manager, 150% in Mutant Mayhem.

Two equal AIs at the usual difficulty, in simulated matches (goals of both sides together):

| Preset | Goals a match | Shots a side | Passes completed |
| --- | --- | --- | --- |
| Super Strikers | 8.2 | 10.8 | 66% |
| Street | 5.7 | 12.0 | 67% |
| Mutant Mayhem | 16.0 | 17.1 | 67% |
| Classic Fives | 5.8 | 13.5 | 63% |
| Pro | 2.7 | 11.1 | 73% |
| Manager | 1.6 | 8.6 | 79% |

Over 528 matches of the house game the twelve sides took between 1.3 and 1.64 points a match; captains score about half of the goals.

One tick costs about 10 microseconds (35 in Mutant Mayhem), so a whole match is simulated in a fraction of a second.

## The match scene

`Scenes/StrikersMatch` plays everything: exhibition, cup matches, watching and the arena.

- **Loading** is files read on helper threads behind the poster; uploads need drawn frames, so the scene goes through stages (`Making`, `Ground`, `People`, `Settle`, `Leaving`) and only then swipes away.
- **`Sim/MatchDay`** steps the match on screen and, on a cup's day, the others being played at the same time. Switching channel is a swipe to a match that has been going on all along.
- **`Play/MatchReel`** keeps the last seconds of snapshots. `ReplayDirector` plays them from two angles, slowed at the strike, between bars; any button skips. Nothing else has to know that it is a replay.
- **`Play/MatchCamera`** is the broadcast camera, the walk-on, close-ups, super strikes and goals.
- **`Play/MatchFeel`** is what is felt: the controller's rumble for tackles, falls, posts, shots and goals, and stands that jump after a goal. `Stakes` says how much a goal is worth (late, level or in front only since now, a knockout, a final); the rumble, the camera's shake and how long the crowd goes on follow it. Settings: *Controller vibration* (the engine's `input_rumble`) and *Camera shake*.
- **`Play/PitchThings`** draws power-ups and marks, **`Play/MatchFx`** what bursts and burns, **`Play/ArenaCoach`** runs the arena's drills.
- With `strikers_log` above 0 the match starts at a fixed frame (about 505), so that captures can be compared.

Commands: `strikers_match`, `strikers_watch`, `strikers_arena`, `strikers_cup`, `strikers_menu`, `strikers_results`; each explains itself with `help`. `input.key <name> [frames]` is an engine command that presses a key as if it were typed, so a headless run can walk the menus and play: `--exec="strikers_menu; after 300 input.key Enter"`.

## Audio

Files: `Tools/strikers_audio.py` (makes every sound), `Assets/Audio` (238 WAV files, 48 kHz 16-bit, 65 MB), `StrikersAudio.{h,cpp}` (the mix, the crowd, the music's rules), `Engine/Runtime/MusicPlayer` (the engine's player).

### The files

- All synthesised with numpy and scipy; no samples. `python scripts/audio/strikers_audio.py [names]` writes them (about 40 s for all; every file has its own seed, so one made alone is the same file), `--check` measures them: peak, loudness, DC, loop seams, brightness, rise time.
- Each kind is written equally loud (loudest 50 ms for one-shots, the whole file for loops). How loud something is in the game is decided only in the `Sounds` table of `StrikersAudio.cpp`. That table and the script's `@sound` lines must name the same files; the test `Game.Strikers.Audio.EverySoundIsThere` compares them.
- **The crowd is made of people.** Each voice is a glottal pulse train with its own pitch, jitter and throat, moving through vowels in phrases, shouts, held cries, laughs. Each has a seat (near, middle, far: air loss and room by distance). Hundreds are sung one by one; the thousands behind are the far rows again at other speeds and places.
- Loops are built on a circular timeline and a circular convolution, so there is no seam to hide.

### In a match

- `Start`, then `Update` every frame with the snapshot on screen, and `OnEvent` for every event. `PlayUi` for menus.
- `CrowdMood` holds what the crowd feels, without any sound, and also drives how the stands look (`Excitement`, `CheeringTeam`). Up within half a second, down over two or three. It hushes for penalties and super strikes and stands still during replays and pauses.
- Four crowd loops are crossfaded by it. Reactions go by whose ground it is: an away goal is one corner going wild and a groan from the rest. Chants start only after a calm spell and stop when something happens.
- **Replays need no events.** The sounds of the ball and bodies are remembered with their tick and played again, slowed, as the replay's ticks pass them. A second camera angle starts them over.
- Pile-ups share a budget (`Bang`), each sound has a cooldown, no take is played twice running, and a limiter on the master has the last word.
- Echo and reverb by ground are in the `Grounds` table. The crowd has a bus and a saved volume of its own, `audio_volume_crowd`.
- `Thunder()` is for whoever draws the lightning. Until its first call a storm thunders by itself.

### Music

- One player for the program (`Game::SharedMusic()`, the same as `Racing::Music()`). `strikers_music_folder` says where the songs are; empty means the racer's folder.
- `StrikersMusic::Enter` in every scene, `Update` every frame with the place. `WantedMusic` is the whole rule for when it plays. Where it does not, the song fades out and is held, and goes on from the same spot later.
- For a replay it is there with the first picture (`FadeMusic`): in within a tenth of a second, not turned down for the crowd. During play a new song is opened unheard and run for four seconds, past the silence it begins with, then held.
- From the ground's horns: one effect chain, faded in and out as a whole, so the option can change at any time. The menus and the results are always clean.

## Grounds, cast and interface

- **`Art/Stadium`, `Art/Crowd`:** the crusher, the docks, the rooftop, the foundry and the colosseum. What stands round the pitch comes from files (*Files made by the baker*); walls and goals are laid from baked pieces to the simulation's own sizes (`Art/PitchLayout`), so they are right at any size, with or without walls. Floor, lines, swept lines and court colours are baked sheets (`Sheets.glb`) for the pitches of all game styles; with another number of players, size or goal in the options they are laid while the match loads. The big screens are live views (`docs/LiveViews.md`), drawn every fifth frame and only while one is in the picture. Fans cast no shadows and have three levels of detail; `GroundsStayCheap` fails above 1.1 million triangles.
- **Shadows** are drawn from whole meshes: whatever casts one has `WholeShadow` as its `LodBias`, else the shadow maps leave out masts, rails and fence posts.
- **`Art/MatchLook`:** sky, hour, weather, wet ground and floodlights. It sets the shadow cascades itself. Preview: `load StrikersStadiumLab`, set up by the environment variable `STRIKERS_LAB`.
- **`Art/Cast*`:** twelve captains, their minions and keepers, and the ball: poses, faces and what happens to them, over baked bodies. Preview: `load StrikersCastLab` and `strikers_cast <words>`. Figures are few meshes each: the renderer can hold 128 skinned meshes at once, all clubs in the menu included.
- **Mirror matches:** both sides may pick the same captain. `SidesOf` (`Sim/Teams.h`) then makes the away side the club's evil twin, a team number past the twelve. `GetTeam` answers it with "Evil ..." names, EVL on the scoreboard and opposite colours (`AddEvilTwins`), so everything that asks `GetTeam` follows. The body is the club's own mesh with other pictures, painted by `TurnEvil` (`Tools/Bake/CastModels.cpp`). The picks that are saved stay the club's. Cup ties are always between two clubs.
- **`Assets/Ui/`:** every screen and panel is a UI prefab: where things are, their size, look and movements. Double click one in the editor to see and change it, with **Motion** and **Animate** for how it moves (`docs/UiPrefabs.md`). Names of elements are what the code looks for; an element that is renamed or gone is passed over. Lists have one pattern row, which the code repeats; how many rows fit follows from the heights in the prefab.
  - Menu: `MenuTitle`, `MenuCaptain`, `MenuList` (the match and the settings), `MenuShort` (new cup, arena), `MenuCup`, `MenuControls`, `Help...`, `MusicFolder`. Then `Results`, `Pause` with `PauseControls`, and `LoadingCard`.
  - Match: `Hud`, `Callout`, `LowerThird`, `Board`, `SuperStrike`, `Replay`, `Wipe`, `Channels`, `Song`.
- **`Source/Ui/`:** says what is in them. `StrikersLook` registers the fonts, `StrikersArt` reads the pictures of `Assets/Textures/Interface` and colours crests; `StrikersRows` fills a list of settings, `StrikersBoards` tables, brackets and figures. Drawn by code, inside a named empty element: keys to press (they look like what is bound), the dots of the map, confetti.
- `Scenes/StrikersMenu` counts cups won; the match must not.
- **Saves** are console variables in the user's config (`strikers_rules`, `strikers_tuning`, `strikers_weather`, `strikers_options`, `strikers_cup_save`, `strikers_career`, `strikers_controls`).

## Files made by the baker

Nothing is modelled or painted while the game runs. `Tools/Bake` holds the code that shapes figures, grounds and pictures; it is built into `SuperStrikersBaker` only. **Build > Make Assets** in the editor runs it (`docs/Baking.md`): about a minute, and the same input gives the same files.

| Files | What |
| --- | --- |
| `Models/Grounds/<Ground>/<Small, Medium, Large>/` | stands, surroundings, backdrop, screens, snow and machines, cut into parts that can be culled |
| `Prefabs/Grounds/<Ground> <Size>.swimprefab` | those parts put together, with lamps, seats, flags, sparks and smoke |
| `Models/Grounds/<Ground>/Pitch.glb`, `Word *.glb` | pieces of walls, fences and goals, and the words on the floor |
| `Models/Grounds/<Ground>/<Size>/Sheets.glb` | floor, lines, swept lines and court colours, one set for each pitch of the game styles; the name ends with its measures |
| `Models/Showcase`, `Prefabs/Showcase` | the street behind the menus |
| `Models/Cast`, `Models/Crowd`, `Models/Goal Nets`, `Models/Pitch Things` | bodies (`.glb` with their joints, data assets with their measures), fans and flags, nets as knots and cords (`.swimnet`), power-ups and marks |
| `Animations/<Folder>/*.swimanim` | every kick, save, trick, celebration, tantrum, protest and fall, and how they stand and carry themselves (see [Animations](#animations)) |
| `Materials`, `Textures` | for all of these. Every club has its pictures for home, away and evil twin; a shirt's number is a small picture of its back |
| `Textures/Interface` | crests, icons and torn paper for the prefabs in `Assets/Ui`. Their colour is already multiplied by their alpha, as the interface draws them |

- **After changing a club's colours or a ground's players, pitch size or walls, run Make Assets.** Clothes, banners and boards are pictures, and a ground is built round the size its scene says. A match of another size takes the nearest of the three and moves its parts out or in (`MakeRoom`).
- A file that somebody changed by hand is left alone by the baker.
- Make Assets also brings the *Ground parts* in the scene files up to date. After running `SuperStrikersBaker` by hand, open a changed ground's scene and save it; an export always has the newest.
- Large meshes outside the walls are stored compressed (`SetCompressed`), good to a millimetre. The pieces of the pitch are not: they have to fit the simulation exactly.
- Still worked out while playing, since it moves or depends on the match: running and what the moment adds to a pose, nets and cloth, particles, lines and floor of a pitch that no game style uses, the weather, marks and colours of the two clubs on shared pictures.

### Animations

`Tools/Bake/CastMoves*.cpp` drew the first version of each file; one that was changed since is kept. A double click opens one in the editor's Animation panel, on any captain, keeper or minion (`Plugins/CastAnimation`; see the engine's `docs/Editor.md`).

- **Time:** a move is counted in beats: 0 is where it starts, 1 the contact with the ball, 2 the end. How long a beat takes is the match's. Loops run from 0 to 1.
- **Channels** are parts of the body with plain meanings (`Right Leg Knee`), in degrees; `Shift` is in leg lengths, so one file fits a king and a snowman. All are drawn for the right foot and mirrored for the left.
- **`Stand`** at 1 keeps that foot where it is on the ground, and the leg follows.
- **Settings:** `With` is what goes to the ball around the contact, `Window` from how many beats before it, `Gaze` how far the head follows the ball, `Quick` the most seconds the first beat may take, `Lies` that more than feet touch the ground.
- `Celebrations/Captains` has what only one captain does.

The panel shows the file and feet that stand. The match adds running, balance, reaching for the ball, steps and the ground under a body that lies (`Art/CastPoser`), so a last look belongs in `load StrikersCastLab`.

## Cost

High at 1600x900 on an RTX 4070 Laptop, in a match: 5.7 to 7.1 ms on the GPU by ground, about 2.1 ms for the scene on the CPU. Low, Extreme and larger pictures were not measured.

## Choices made where the brief was open

- Sides do not change ends at half time: the home side always attacks to the right.
- A super strike counts two in the house game and can be set from one to three.
- Manager mode is a switch in the pause menu as well as a preset, so one can hand over and take back mid-match.
- A cup match left early is not counted and can be played again.

## Known gaps

- Path tracing without ray reconstruction (not an NVIDIA RTX card) leaves moving players grainy.
- Close up, the fans look like dolls.
- The loading poster shows crests, not figures.

## As a project

Open `Projects/SuperStrikers` in the Swim Editor.

- `Scenes/Menu` is what the game starts with: the place behind the menus and the results. All of it stands in the scene and Play uses exactly that: the street (`Assets/Prefabs/Showcase/Street`), the lamps (*Menu Lamp*: which club's colour), where captains stand (*Menu Captain*; the scene shows one in his club's colours, Play whoever is chosen), a camera for each view (*Menu View*), the sky and the look. *MenuTitle* is an instance of the title's interface, to be looked at; the game fills in and moves its own.
- The five other scenes are the grounds: open one and it stands there as in a match. *Street Ground* says which ground, how many players, the size of the pitch, walls and the two clubs; *Match Weather* the hour and the weather. Play starts a match there.
- What stands round the pitch is the entity *Ground parts*, an instance of a prefab in `Assets/Prefabs/Grounds`: stands, surroundings, machines, lamps, seats and flags, each to be moved, replaced or removed. The pitch itself is laid by the game, to the size the scene says.
- Seven and eleven a side use the ground's *Medium* and *Large* prefab in place of *Ground parts*: what is changed in *Ground parts* has to be changed there as well.
- What is put into a ground's scene (models, lights, particles) stands there in every match on that ground. The simulation does not know of it: the ball and the players go through.
- `Assets/Clubs`: the twelve clubs, one file each: names, colours, the numbers of the captain, the others and the keeper, how they play, the captain's move. `Assets/Grounds`: name, text, light and colours of the five grounds. A change of a colour is seen at once in an open ground. The number a file begins with is its place.
- The moves and the rules of the simulation are C++ (`Source`). There are places for twelve clubs and five grounds; one more of either needs a figure or a builder in `Tools/Bake`.
- `Source/GameFiles` reads the files, `Source/GroundScene` lays a ground, and is its preview and Play, `Source/SuperStrikers.cpp` what the editor sees of the game.
- `Tools/strikers_audio.py` makes the sounds again.
