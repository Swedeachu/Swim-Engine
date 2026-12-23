# Cinema: films made from source

`SwimCinema` renders short films whose whole scene is code: the models, the water, the light, the
camera and the sound. It has no window and no editor. The film that plays while the engine starts,
`Assets/Intro/SwimEngine.mp4`, is made by it from `Source/Tools/Cinema/Scenes/SwimIntro*.cpp`.

It needs Windows or Linux with a Vulkan GPU that has ray queries, and a build with
`SWIM_WITH_VIDEO_EXPORT`. The target is not part of the default build, and its shaders
(`Source/Shaders/Slang/Cinema`) never enter a game's shader pack.

```
cmake --build build/windows-release --target SwimCinema
SwimCinema bake                                   simulate the water into the cache
SwimCinema frame --at=1.5,4.5,7 --out=look.png    look at moments (several make a sheet)
SwimCinema render                                 every frame into the cache; resumes where it stopped
SwimCinema sound --out=film.wav                   the soundtrack alone
SwimCinema boost-fire --out=Assets/Textures/Racing   the simulated fire, tyre and streak of Takedown Rush's boost meter
SwimCinema encode --out=SwimEngine.mp4 --bitrate=28000            frames and sound into H.264 and AAC
```

New sound for a film whose pictures stay as they are: write it with `sound`, then swap it in without
touching the video, `ffmpeg -i old.mp4 -i film.wav -map 0:v -map 1:a -c:v copy -c:a aac -b:a 320k new.mp4`.

For quick drafts use `--cell=0.04 --width=960 --height=540 --samples=48 --shutters=2`. Give the same
`--cell` to `bake`, `frame` and `render`: each cell size has its own baked water. `render --force`
is needed after the scene changes, because frames already in the cache are otherwise kept.

## How a frame is made

| Part | Where | What it does |
| --- | --- | --- |
| Models | `CinemaMesh` | Boxes with rounded edges, cylinders, bolts, tubes swept along curves, displaced surfaces |
| Scene | `CinemaScene.h`, `Scenes/` | Meshes and materials, tube lights that switch in groups, soft boxes, the tank of water, and `At(time)`: camera, brightness, exposure |
| Water | `CinemaWater.slang` | MLS-MPM on the GPU, millions of particles; thin spray flies ballistically. 30 states a second are kept and interpolated |
| Surface | `CinemaWater.slang` | A smoothed density field meshed by surface nets, with lone particles as drops |
| Light | `CinemaTrace.slang` | Path tracing with ray queries: refraction and absorption, wet concrete and steel, direct light from tubes and soft boxes, haze |
| Finish | `CinemaFinish.slang` | Denoising, bloom, lens vignette and grain, ACES tone curve |
| Sound | `Scenes/SwimIntroSound.cpp` | Synthesised sample by sample from the same times that drive the picture |

Motion blur is several water surfaces a frame (`--shutters`), with the camera and lights sampled
between them.

## Adding a film

Derive from `Cinema::Scene`, build its meshes in the constructor, answer `At`, `Water` and `Sound`,
and create it in `CinemaMain.cpp`. Keep the times of events as constants shared by the picture and
the sound, as `SwimIntro.h` does.

## Playing it at start-up

`Engine/Runtime/StartupFilm` plays the film over the engine's window from its own thread and graphics
device, so it runs while the main thread creates devices and loads plugins.

- It starts as soon as the window shows. When loading is done it says "Click to skip"; a click, key
  or gamepad button then fades it out. Untouched, it plays to its end. If loading takes longer than
  the film, it holds on black with "Loading".
- The engine's first frame waits for the film to end, and the black lifts once frames are drawn.
- `--intro=off` leaves it out, `--intro=<file>` plays another film. The saved setting
  `engine_startup_film` turns it off for good. Its volume is the setting named by
  `EngineConfig::StartupFilmVolume`: `audio_volume_master` unless the application names its own, as
  the demos do (`demo_volume`).
- Automated runs (`--frames`, `--no-activate`, `--input=none`, headless) go without it unless
  `--intro=on` is given.
- An application embedding the engine sets `EngineConfig::StartupFilm` to its own file, or empties it.
- Windows plays it with Media Foundation and DirectComposition (`StartupFilm.cpp`), Linux with FFmpeg
  and miniaudio in a child window on X11 or a subsurface on Wayland (`StartupFilmLinux.cpp`). Where the
  file or the decoder is missing, the engine starts without a film.
