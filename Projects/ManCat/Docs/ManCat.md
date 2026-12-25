# Man Cat

Man Cat is a rooftop brawler in the rain. A cat in black cat-eared armour guards the port city of Port Feline.

Everything in it is original: the names, the city, the meshes, the textures, the sounds and the music.

| Scene | What it is |
| --- | --- |
| `Scenes/Title.swimscene` | The start: the loading reel, then the title screen. The game's scene class `ManCatOpening` runs it. The editor shows the city there, Man Cat on his roof and the title's interface. |
| `Scenes/PortFeline.swimscene` | The city and its fights. Play begins the night here. |

## Changing the city

Open `Scenes/PortFeline.swimscene`. None of this needs a build.

- **Port Feline** (component): makes the scene the city, with the storm over it. Under it stands a model for each block, the square, the docks and so on, each with its **Lights**, **Steam**, **Perches** and **Collision** below it. Move a block and all of it comes along. **Barrier** is how far he can glide out.
- What has a static box **Rigidbody** is solid for the cat, the thugs, the grapnel, the camera and the rain. Keep such boxes straight along the axes.
- **Fight**: a crowd round its entity, which gives the fight its name: the radius, how many thugs, bat thugs and ninjas, and the sound of the place. The editor shows its ring.
- **City Place**: **Chair** is a chair the fight above it can throw, **Start** is where the night begins, **Perch** is a stone cat to sit on.
- **Storm**, **Hero Moves** and **Fight Rules** (the scene's settings, seen with nothing selected): weather and light, how the cat moves, how hard the fights are.
- Models, lights, particles and behaviours put beside these are there in the game too.
- A **Model** stands with the middle of the bottom of its file at its entity, not with the file's own origin. Whoever replaces a block by one with other bounds has to move the entity so that the streets meet again. The test `TheGroundIsSeenWhereItIs` compares what is seen with what is solid.

In `Scenes/Title.swimscene`, **Title Place** says where the title's moments happen: on the roof, in the street, on a wall, in the sky, and where the grapnel line of the wall is caught. Move or turn them. The city round them is always the one of `PortFeline.swimscene`.

## Changing the interface

All of it is prefabs in `Assets/Ui`, to be opened, looked at and changed in the editor: `Hud`, `Menu` (the title), `Pause`, `Settings` and `LoadingCard`. The code only fills in words and values, repeats the parts meant for it (a tab, a row of each kind) and plays the movements. It finds parts by name: keep the names. How this works: the engine's `docs/UiPrefabs.md`.

`Source/City/CityScene.cpp` has these types and reads the scene. What a scene leaves out keeps the value written there.

## Models, pictures and materials

The game makes none of its art while it runs. It loads files, and any of them can be replaced by one from a modelling or painting program:

| Files in `Assets` | What |
| --- | --- |
| `Models/City/*.glb` | The city, a file for each block. |
| `Models/Cast/*.glb` | The hero, the thugs, the ninja and the cape. The game moves the joints itself: keep the skeleton and the names **Body**, **Fur** and **Eyes**. |
| `Models/Props/*.glb` | The gadgets, the star and the chair, a file for each. The game finds them by the names of their nodes. |
| `Animations/<Folder>/*.swimanim` | Every movement: blows, reactions, idling, the run cycles, the slide and the poses in the air (see [Animations](#animations)). |
| `Materials`, `Textures` | Materials by name, and their pictures. `Textures/Sky/Storm.png` is the sky: six square faces side by side. |

The first version of all these was made by `ManCatBaker` (`Tools/Bake`, **Build > Make Assets** in the editor; see the engine's `docs/Baking.md`). It leaves files alone that were changed by hand since. The boxes, lights and perches in the scene belong to these blocks: they do not follow when the baker builds others.

### Animations

Channels are the joints with an axis (`Left Forearm X`), in degrees, and `Body X/Y/Z`, the body moved, in metres. On arms and legs +X swings forward, on the trunk and the head it leans back; +Y turns to the left. What has no channel stays at 0. `ManCatBaker` drew the first version of each file (`Tools/Bake/Moves.cpp`); one that was changed since is kept. A running game or edited scene takes over a saved file at once.

A double click on one opens it in the editor's Animation panel, on Man Cat (without his cape) or a thug (`Plugins/CatAnimation`; see the engine's `docs/Editor.md`). `Fights`, `Hurt` and `Thugs` are shown with the carry and whip of a fight, the rest as they are; what is added on top of others is shown alone.

- `Fights`, `Hurt`, `Thugs` (but for `Hurt/Dizzy`, a cycle, and the poses `Frozen` and `Lying`): played once, keys in seconds. The event `Impact` is when the blow lands, and the last key is the end: the fight's timing follows both. Between keys the joints keep their speed, and they whip into the impact (`Sample`), so few keys are enough.
- `Movement/Walk`, `Jog`, `Sprint`: one round is two steps, the left leg swinging forward first. They are blended by speed, and how far a round carries him is the code's.
- `Movement/Slide` and `Air/Leap` run from 0 to 1 over the whole move; `Air/Rise and Fall` is falling at 0 and rising at 1; `Air/Launch` is in seconds.
- Added on top of others: `Idle/Breathing`, `Bounce`, `Look About`, `Perch Look`, `Air/Bank Left`, `Air/Paddle`. What turns left is mirrored for the right.

In code is what follows from the moment: feet and hands put where they belong, leaning into turns and out of stops, the shiver in the wind, the tail, the ears and the cape, the small sway nobody holds still without, the twist and mirroring of each blow, ragdolls.

## Controls

| Action | Keyboard and mouse | Controller |
| --- | --- | --- |
| Move / camera | WASD / mouse | Left stick / right stick |
| Strike | Left mouse | X |
| Critical strike | Left mouse, in rhythm just after a hit lands | X, in rhythm |
| Counter / parry (signal over a thug's head), then riposte | Right mouse or V, then left mouse | Y, then X |
| Cape stun (three quickly: ultra stun) | Middle mouse, X, or Shift in a fight | B (in a fight) |
| Hurdle over a thug / slam a stunned one | Double-tap Space at or near him | Double-tap A |
| Beatdown | Mash strike on a stunned thug (8+ presses a second) | Mash X |
| Evade (in a fight, nobody to hurdle) / dodge roll (on open ground) | Double-tap Space | Double-tap A |
| Wall run / kick off the wall | Jump or glide into a wall / Space | A |
| Run | Hold Space | Hold A |
| Slide | Shift while running | B while sprinting |
| Jump / glide | Tap Space / press Space in the air with a drop below (tap Space again to fold) | A / A in the air |
| Glide pitch | Look down to dive, look up to pull up (the mouse steers the glide); Shift dives steep | Left stick forward / back, B |
| Grapple to the marked ledge | F | RB |
| Grapnel boost | Hold F (or tap Space) while reeling | Hold RB (or tap A) while reeling |
| Gadgets: caterang, claw, explosive gel, zapper, ice | Mouse wheel or 1–5 to pick (1–5 also aims), left mouse to fire, right mouse to put it away; double-tap 1–5 to quickfire | D-pad to pick, LT to aim, RT to fire (RT alone quickfires) |
| Set off a gel charge | Look at it (it glows), double-tap 3 | Look at it, quickfire gel |
| Specials: takedown, storm, whirl, Nine Lives (combo meter 5, 8, 6, 12) | E, Q, R, T | LB + X, Y, A, B |
| Cat Vision (x-ray skeletons of the nearest 24 thugs within 50 m, chairs within 60 m, a sonar sweep of the world) | C | Left stick click |
| Controls card | H | Not bound |
| Pause | Escape | Start |

## Traversal

- **Glide:** physics, not a rail. The glide holds a flight path angle: pitching down trades height for speed, pulling up trades speed back for height until it runs out. Drag and gravity are tuned so a level glide sinks gently. Pulling out of a fast dive swoops. The body tilts with the flight path and banks into turns.
- **Glide with the mouse:** the camera flies him. Looking down dives, looking up pulls up, and with no keys held he turns toward where the camera faces. A gamepad's left stick still pitches directly.
- **Into the glide:** the wings open over 0.45 s from whatever pose he was in, with a push forward and a gentle pitch flare. The camera eases out more slowly while he glides or launches.
- **Glide or roll:** pressing Space in the air opens the glide only with more than 3.2 m of drop below him, so off ledges and after boosts. Over flat ground, a second tap of Space is a long dodge roll forward instead.
- **Slide:** Shift while running fast. It surges to at least 16.5 m/s, lasts 1.15 s, and knocks thugs in the way off their feet.
- **Grapnel:** the pull steers the hero's velocity toward the ledge with a little gravity sag. He faces and leans along the line he is travelling, rolling into turns, instead of sliding on a rail.
- **Grapnel target:** the ledge must be visible from the camera and from the hero, and the line of the pull itself must be clear at three heights on the body, so a ledge round the far side of a nearer building is never picked. The building the crosshair is on wins over an edge behind it that only peeks out nearby. The pull is solid: a swing into something slides off it, a low lip in the way is hopped over, and anything that holds him up for 0.45 s (or a pull longer than 6 s) lets go into a fall instead of passing through.
- **Grapnel boost:** hold F (or tap Space) during the pull, or just after arriving. He shoots straight up head first like a bullet, arms pinned and turning one corkscrew, the camera pulled wide. From 19 m/s of climb he noses over hard, the momentum bending forward along his heading, and the wings open while he is still rising, about 0.7 s after the launch, into a glide already flying level.
- **Wall run:** jump or glide into a wall at speed (4.5 m/s or more) where there is at least 2.5 m of wall above. A glancing hit runs along the wall for up to 1.5 s, the body tipped away from it; a head-on hit runs straight up it for up to 0.9 s. Space kicks off outward and up with a back flip, carrying the run (the stick picks the way off), and holding Space after opens the wings. Reaching the top climbs over. Four wall runs at most, and not the same wall twice, before the feet touch the ground again.
- **Flying takedown:** kicking off a wall with a standing thug out in front (within 16 m, roughly the way he kicks off or the stick points) turns the kick off into a flying kick at him: a ballistic leap that homes on his chest, the thug frozen in surprise. It always knocks him out. Striking in mid-air (a jump, a fall, a wall run) does the same at a thug within 13 m below and ahead, and knocks him down hard (out if he has been down before). Either way Man Cat flips back off him with the wall runs reset, ready to chain the next wall or the next thug.
- **Running and turning:** off the mark fast (a jog in a couple of steps at 46 m/s², then 30 m/s² up to a sprint). Turns ease in and out instead of snapping. The stride has hip roll, shoulder counter-swing, knee drive and two bounces per stride. He leans into turns through the hips, spine and chest with the head held level and looking into the turn, and at speed the whole body banks in (up to about 9 degrees flat out), following the eased lean so a quick left-right flick never tips him.
- **Follow-through and life:** every character's own acceleration drives an underdamped spring: the head nods and the arms swing on starts and stops, lean out of turns, and the knees give on landings, then it all wobbles back. On top, a slow never-repeating drift through the spine, head, arms and hands (different per character) keeps anyone from standing like a mannequin. Standing idle, the weight shifts from leg to leg with the hip out over the loaded one; in a fight they bounce, rock and circle their guard.
- **Glide body:** the legs trail and shiver in the rush of air (harder the faster he flies), the feet paddle a little, the arms tremble on the wings; a turn rolls the body and dips the inside wing, twists the hips, bends the inside knee and turns the head into it.
- **Slide:** a beat of crouch, down into the slide, then the legs gather under him over its last quarter so he runs straight out of it; the crossfade out is 0.3 s.
- **Blending:** every movement state crossfades from the last pose shown, over its own time (the wings slowly, a landing quickly). Actions blend in from the current pose and ease back out.

## Combat

- **Strikes:** 24 blows, none of the last four repeated: jab, cross, hook, body hook, uppercut, haymaker, hammer fist, elbow, downward elbow, spinning back elbow, double palm, headbutt, knee, flying knee, front kick, push kick, side kick, low kick, roundhouse, axe kick, spin kick, jumping spin kick, leg sweep and tail whip (plus the flying kick, drop kick and backfist chosen by range and angle). Up close he picks from the tight ones. Each blow plays on either side of the body at random (a mirrored pose, so a left jab becomes a right one), with its own small twist of the spine and head, a little lower or taller, and its tempo nudged by up to 8%.
- **Thug attacks:** thugs throw a straight right, a looping left hook or a front kick; bat thugs bring the bat down overhead or swing it round flat; ninjas thrust or spin kick. Each windup leads into its own swing, and a counter catches whatever is swinging (the wrist, or the ankle of a kick). Hit, they take it by what hit them: kicks and body shots fold them over, chin shots snap the head back, others spin them half round, mirrored at random.
- **Freeflow:** a strike flies to the thug you are looking at (the stick, or the camera without it), up to 14 m away, or 19 m once freeflow is on. The pick favours how closely you look at a thug over how near he is, so look, click, look at the next one, click. Long leaps arc. Looking at another thug and striking leaves the current one at once; moving the stick cancels the recovery, so you can go hit to hit to hit.
- **Whiffs:** a strike that lands on nobody breaks the combo. So does taking a hit, or 2.2 s without a hit.
- **Critical strikes:** a strike in the window 0.04–0.32 s after an impact is a crit and counts double.
- **Counters:** a signal shows over a thug before he swings, in blue, amber or red by thug type. A counter answers up to three attackers at once, plus any thrown chair. It overrides everything: mid strike, mid evade, staggered by a hit, aiming a gadget. A press waits 0.22 s for a swing to answer, so a little early still parries; three presses in a row that answer nothing lock it out for 0.5 s.
- **Parry and riposte:** a countered swing never lands. Man Cat steps in and his left hand closes on the swinging wrist (arm IK onto the thug's hand); the thug is held there, frozen in his swing with his fist short of its mark, while the right hand strikes. The grip lets go as the blow lands. Any other thugs in the counter have their swings knocked aside and reel off them. There is no pop-up text: the catch is a grab sound, a spark at the wrist and a beat of hit stop. Man Cat is untouchable through the counter's recovery and for 0.7 s after it. A strike in that window is the riposte: a guaranteed critical straight back at the thug he parried, which puts him down for good.
- **Hits:** knockback slides a thug back over a few frames instead of snapping him there. Taking a hit rocks Man Cat from the side it came from, with hit stop, a beat of slow motion, a camera knock and red at the edges. What is drawn eases toward the simulation, so a strike turning him to his target, or a shove, never pops: his facing catches up within about 0.12 s, and any jump faster than 55 m/s slides out.
- **Dazed and out cold:** a stunned, floored or beaten-down thug has five little gold stars whirling quickly round his head (about one and a half turns a second, tipped with his head when he lies). A knockout is its own moment: a heavy blow with a bony crack and a sub drop under it, then the big finishing hit (the takedown sound, heard at full however far away), a beat of hit stop and a camera kick, and the stars burst away from his head (they appear just to burst if he was never dazed).
- **Knocked-out bodies:** the ragdoll is only frozen once it lies still on something (under 0.35 m/s for 0.8 s with the pelvis within 0.9 m of the ground), never mid-flight; a body asleep in the air is woken to fall. A thug flung onto a roof (or off the plaza) who gets up there drops back to the edge of his fight after 3 s, so an arena always finishes.
- **Cape stun:** middle mouse, X, or Shift in a fight. Every thug in front is stunned for 2.6 s (ninjas 2.8 s).
- **Ultra stun:** three cape stuns inside 1.4 s. A spinning cape catches every thug within 7.5 m all round and stuns them 1.6 times as long, with slow motion.
- **Hurdle:** double-tap Space with a thug within 3.6 m ahead. A hand on his back, over him, and down 1.7 m beyond him; he staggers forward from the shove.
- **Stun slam:** double-tap Space at a stunned thug within 4.2 m. Up off his shoulders, a beat at the top, and down on him with a ground pound: he is out cold, and every standing thug within 3.4 m is thrown off his feet.
- **Getting hit:** every blow, given or taken, jolts the body from the side it came from through a spring on the spine, neck and limbs, so reactions work from any angle and in any state. Heads track the hero.
- **Beatdown:** only when you mash (5 presses inside 0.55 s) while looking at a stunned thug within 3.6 m. Each press is a blow; after ten blows, or a pause, the uppercut finisher knocks him out. Looking at another thug and striking breaks the beatdown and flies to him.
- **Gadget limits:** every gadget is ready again 1 s after use. At most three charges of explosive gel can be out (stuck or flying); set them off before placing more.
- **Zapper:** the bolt flies dead straight along the aim at 42 m/s (no homing), on until it hits a thug or a wall (swept, so it never skips through either) and gone after 10 s if it hits nothing. Current wraps the bodies it hits: arcs spiral round the surface along the trunk, legs and arms instead of cutting straight through them.
- **Gadgets:** each one is a model: a flat caterang with a cat's ears on its leading edge, a three-pronged claw on a launcher barrel, a gel spray canister, a coil-wrapped zapper pistol, an ice grenade with crystals breaking out of it. The caterang, claw and ice grenade fly as themselves. While aiming, Man Cat turns square to the crosshair and raises his right arm along it with the gadget in his hand; the reticle locks onto the thug under it; gel and ice trace their lob in drifting dots to a disc where they will land. The mouse wheel steps through the five; the HUD strip shows each one's icon.
- **Claw:** pulls the thug in and hits him hard as he arrives; the hero is not tied to him afterwards.
- **Explosive gel:** gadget 3 lobs a charge that sticks to the floor (or at a thug's feet), up to four at once. Looking at one lights its outline; double-tap 3 sets it off. Thugs within 4.8 m go down (out within 2.6 m), chairs fly.
- **Attack pressure:** two thugs commit at a time, three in crowds over 12, one more once the combo reaches 12. Thugs fetching a chair don't hold up the others.
- **Thugs:**
  - Plain thugs: 4 health.
  - Bat thugs: 5 health. They throw chairs, and a thrown chair can be countered back at them.
  - Ninjas: 6 health. They block 60% of strikes to the front and riposte. Stun them first.
  - A knocked-down thug gets up after 2.6 s unless he's out.
- **Arenas:** five of them:
  - Clocktower Square: 30 thugs
  - Ferry Docks: 30
  - Helipad Rooftop: 18
  - Neon Row: 24
  - Lantern Market: 25

  A cleared arena refills when you come back.

  Thugs are there before he arrives: an arena fills when he comes within 120 m, and its thugs loiter, strolling and talking, until one notices him (or gets hit). Only then does the fight start: the banner, the fight music and the fight camera. Thugs far from the hero think less often (every 0.25 s beyond 80 m, 0.1 s beyond 40 m). In a fight they spread round him with separation, alignment and cohesion, strafing and backpedalling with their shoulders square to him.

## Feel

All the screen effects go through `ManCatGame::Kick` and `Flash`, and are applied each frame in `ApplyScreenJuice`:

- zoom blur at the screen edges;
- an FOV kick;
- chromatic aberration;
- a coloured flash;
- vignette and object motion blur.

Speed feeds the same effects: sprinting, the grapple reel, the grapnel boost, diving and pulling out of a dive all streak the edges and shake the camera. Fast glides, dives and grapnel pulls also fling streaks of rain and air past the hero.

Hits get a white-hot flash under the sparks, and heavy ones knock up grit. Hard landings, thugs slammed to the ground and gel blasts kick up a ring of dust.

Blows, counters and fast moves open the motion blur's shutter (exposure 0.5 to 1.0, longer streaks): fists, feet, the cape and thugs flying off hits smear in world space by their own motion (skinned vertices included), then it closes again for clean reads.

The camera rides along with the hero and trails him by a set fraction of his eased velocity, so the lag is the same at any frame rate and a 40 m/s dive no longer shudders as frame times wobble. In front of a wall it pulls in over a few hundredths of a second (never a one-frame pop) and eases back out; over a rooftop edge it lifts quickly and comes down gently.

Slow motion stays smooth: Man Cat runs the clock with scaled steps (`timescale <scale> smooth`), so below a time scale of 1 the physics step shrinks with the scale and ragdolls move every rendered frame instead of every few. Bodies still flying keep their full-rate update however far away they are.

Electric current (`Engine::ElectricArcs`): the zapper's charge flies as a ball of arcs with a tail of current, the muzzle discharges in a spray of short arcs, a zapped thug crawls with arcs between his joints (now and then one finds the ground), and the zap leaps on down the chain in a forking bolt. Each arc is a jagged channel (midpoint displacement, sideways offsets shrinking each pass, short forks) that re-forms 28 times a second from a time-bucketed seed, so it crawls and flickers rather than sliding, and its brightness jumps between shapes and now and then drops out. It is drawn as camera-facing ribbons with a white-hot core inside a blue glow, overlapping at the joints, bright enough for bloom to carry the halo. The technique follows the usual real-time recipe from talks and graphics write-ups on lightning: fractal channels, regenerated at a fixed rate, with an HDR core and bloom.

The pause screen's GAMEPLAY page scales the camera shake and the screen effects, and can turn the slow motion off.

## The look of the city

Gloomy, but every surface still reads. The values live in `NightCity::ApplySettings` (`ManCatLook.cpp`):

- a cold moon key and enough sky bounce that unlit walls stay visible;
- a lit blue haze, so the buildings stand in layers instead of fading to black;
- a horizon warmed by the city's sodium glow;
- exposure set for night streets, with a gentle bloom on lamps and neon.

The city adds its own light:

- a sodium street lamp on every block side;
- neon signs round the crossing and along the avenues;
- rooftop billboards on posts on about half the towers over 22 m, each throwing its colour onto the street;
- coloured light washing up the base of the tallest towers.

Materials are full PBR. Every texture has a normal map made from its relief, and its own roughness and metal:

- the suit's atlas has bevelled rubberised plates, brushed gunmetal, twill, brass and skin, with seams and wear;
- the cape is charcoal ripstop with creases and a heavier hem;
- the ground textures are large (24 m of asphalt, 12 m of paving, 12 m of roof gravel a tile), so the repeat is hard to see;
- up to 900 puddles of four different shapes are scattered at random sizes and turns, blended over the ground so the paving shows through and the lamps smear across them.

## Graphics profiles

The engine's (`Runtime/GameGraphics.h`): the GRAPHICS page of the pause and settings screens, saved as this game's own console variables (`mancat_graphics_profile`, `mancat_shadows`, ...). `mancat_graphics_profile` is `low` (the classic renderer: FXAA, no shadows, reflections or bloom), `medium`, `high` (default), `extreme` or `swim` (Extreme with full path tracing, always upscaled). Changing a single option renames the profile to the one it matches, or Custom. `mancat_picture` is separate and works on any profile: `modern`, `arcade`, `tv` or `pixels` (the 2000s cabinet and console pictures).

The first time a run turns on path tracing or upscaling, the engine rebuilds the render device and the scene starts again.

## Cat Vision

No text: the colours say it all (red armed, amber unarmed, pale blue down or stunned, blue out cold; chairs green).

- **The world** (`Engine::ScanVision`, one full-screen pass after tone mapping): sinks to a cold, dark tint of its own brightness; its geometry's edges glow faintly, brighter near the eye. Edges come from the curvature of the view distance over a cross of pixels (relative to the distance), which is about zero across any flat surface however it slopes, so only folds and silhouettes light. A sonar pulse sweeps out from Man Cat as the vision comes on (38 m/s), brightening the edges it crosses and showing a faint world-space grid, then a softer ping every 3.5 s.
- **The thugs** (`Engine::Outline`): an x-ray skeleton through walls, a rod for every bone (thicker down the spine) and a ball for the skull and hips, filled with a broad rim glow. The outline's mask is ray cast at half resolution (`SetMaskScale(2)`), a quarter of the rays, and its composite reads only the fields it needs, so a crowd of skeletons costs much less.

## Title screen and pause

- **Title screen:** each menu item and each settings row puts Man Cat in one of eleven frozen moments: on watch, freeflow, flying kick, counter, uppercut, cape stun, grapnel, glide, dive bomb, explosive gel and ground pound. Every moment happens on a set where it makes sense, and changing set is a hard cut:
  - the roof: on his stone cat over the square;
  - the street: an arena floor, with up to three thugs frozen around him (taking the punch, winding up a bat, dazed by the cape, down on the ground);
  - the wall: hanging a few metres off a tower on the grapnel line, caught on a stone cat on the cornice;
  - the sky: high over the square, filmed from behind and above with the city below.

  Within a set he snaps through a burst of motion into the next pose. The rain, the lightning and the wind in his cape keep going, and a key and rim light ride with the camera.
- **Loading screen:** a reel instead of black. Man Cat glides through the storm down an endless street canyon below the rooftops: wet asphalt with lane dashes, kerbs and pavements, street lamps each side, parked cars, buildings with lit windows and neon signs, while the camera cuts between a chase, a side, a head-on and a high shot every 3.4 s. The tip sits low on the left, the emblem breathes in the corner. Until the reel itself is ready a card is up (`ManCatLoadingCard`: moon, skyline, rain, tip, progress bar; the tips are in `Assets/Loading Tips.swimdata`), and it stays up over the scene change. Characters, sky, city textures and meshes are made on helper threads (`StartContent`), and the main thread hands over at most 3 ms of them per frame (`UpdateContent`). `Game::Shutdown` stops that work when the program ends in the middle of loading.
- **Pause:** Escape or Start opens Man Cat's own pause screen. It has four pages:
  - MENU: resume, restart the night, the title screen, quit.
  - CONTROLS
  - AUDIO: master, music, effects, ambience and interface volumes.
  - GAMEPLAY: look sensitivity, invert look, camera shake, screen effects, slow motion.

  The title screen's SETTINGS opens the same pages.

The pause screen is `Engine::ThemedPause` (`Runtime/ThemedPause.h`), skinned with the game's own theme: fonts, colours, a kicker and title, row slant, and pages of buttons, sliders, toggles and information rows. It works with keyboard, mouse and any gamepad.

The volumes are kept in the `demo_volume*` console variables, the same names in every game that uses the engine's volumes.

## Code

`Source/ManCat.cpp` lists the game's types, scenes and commands.

| File | What it does |
| --- | --- |
| `City/CityScene` | The scene's own types, the city as the editor shows it, and the level the game plays. |
| `City/ManCatCity` | What the game asks of the city: the ground, walls, ledges and lines of sight (`GroundAt`, `PushOut`, `FindLedge`, `LineOfSight`) and the roofs that keep the rain off. |
| `City/ManCatArt` | Loads the models, materials and the sky, behind the loading screen. |
| `Cast/ManCatMoves` | The animation files: reads them, takes over changed ones, and blends the cycles and poses of moving about. |
| `Cast/ManCatRig`, `ManCatActors.cpp` | The skinned rig, playing a clip, the pose crossfades and body lean, ragdolls, and the fur shells on the hero's head. Two-bone IK (`SolveLimb`): the feet planted on the ground under them (`PlantFeet`) and a hand reaching a point (`ReachHand`: the counter's catch, the gadget aim). |
| `Cast/ManCatCape` | Cloth simulation for the cape (11 × 16 particles), pinned to the shoulders and the chest. It collides with seven torso spheres and nine limb capsules swept through each substep, so it doesn't pass through the legs. The air acts on each panel by its angle to the wind and the body's own motion, with travelling gusts; in a glide it holds a wing shape with a belly and a rippling trailing edge. |
| `City/ManCatLook` | The night look: rain (few drops near the camera, `Weather::MistSheets` drifting far off), wetness, lightning, fog and the storm edge. |
| `Play/ManCatPlayer.cpp` | Traversal: ground, slide, air, glide, dive, grapple, climb, and the storm barrier. |
| `Play/ManCatCombat.cpp` | Strikes, counters, stuns, beatdowns, specials, gadgets and gel, the thugs' state machine, chairs, arenas, the dazed stars. |
| `Play/ManCatGadgets.cpp` | The held gadget and the aim (the thug under the crosshair, the arm pose, the lob arc and landing disc). |
| `Ui/ManCatHud.cpp`, `ManCatUi` | The HUD: combo block, counter signals, gadget strip with icons, fight rating, the Cat Vision title. |
| `City/TitleScene` | The places of the title's moments, and the title scene as the editor shows it. |
| `Ui/ManCatPause` | The pause screen and the title's settings over `Pause.swimprefab` and `Settings.swimprefab`, the settings (`GetSettings`), and the CONTROLS, GRAPHICS, AUDIO and GAMEPLAY pages. |
| `Ui/ManCatLoadingCard` | The loading card that stays up between scenes. |
| `Scenes/ManCatScenes` | The title screen and its frozen moments, the loading screen, and the console commands. |
| `Play/ManCatAutopilot` | A bot that plays the game, for checking the flow. |

## Console commands

- `mancat [menu|play|autopilot] [arena]`: open the title menu, start playing, or start the autopilot (optionally at an arena).
- `mancat_shots <folder> <every> <count>`: save a PPM capture every `<every>` seconds of game time.
- `mancat_hud on|off`: hides the HUD, for clean pictures.

For headless captures, two environment variables help:

- `SWIM_PAUSE_TEST="<frames> <page>"` opens any themed pause screen on a page after that many frames.
- `SWIM_TITLE_POSE=<n>` holds one of the title screen's moments.
- `SWIM_VISION=1` holds Cat Vision on (for captures and timing).

## Autopilot

`mancat autopilot` plays the game. It:

- travels by grappling, boosting, gliding and dive bombing;
- frames each fight with the camera;
- counters every signal 0.12 s after it shows;
- strikes, with crits in the rhythm window;
- leaves thugs who are winding up for the counter, and uses specials and gadgets.

With `mancat_log 2` it logs one line per fight: best combo, hits, counters, crits, specials, gadgets, hits taken, attacks begun and wound up, and the fight's length.

Run it headless:

```
.swim\Binaries\ManCat.exe --project . --headless --rhi=d3d12 --exec="mancat autopilot 0" --frames=9600 --fixed-delta=0.016667
```

## Audio

`Tools/mancat_audio.py` (numpy and scipy) writes every sound and loop into `Assets/Audio/ManCat`. That covers:

- effects, including knockouts and the gel's stick, arm and blast;
- cat sounds and thunder;
- city and wind beds (no rain loop);
- the ambience for each arena;
- two music loops: an ambient theme in D minor and a 140 bpm fight theme.

Music loops fold their tails back to the start, and noise beds crossfade, so every loop is seamless. The grapnel fires with a soft thump and a short line hiss; the reel is silent.

The rush of air at speed (`glide_loop`) is like wind round a helmet: a deep soft body, a broad smooth rush and a breath of air on top, drifting in slow gusts, with no swept band, tone or beat in it. It plays when moving through the air (gliding, diving, on the grapnel, after a boost, on a wall): a glide always has some on it (0.2), and speed brings it up from 6 m/s to a full rush at 30 m/s (0.8), its pitch rising with speed. The wind bed is weather: it grows with height and barely with speed.

Nothing rings during a fight: the plaza bed lost its bell, the docks their buoy bell and the market its wind chimes; the critical strike lost its ringing partial and the cape stun its chime. A knockout is a heavy blow with a bony crack, a sub drop and the body slamming down.
