# Engine runtime (Phases 22 and 23)

This page describes the assembled Swim Engine runtime: what `Swim Engine` constructs, how one frame runs, how scenes, behaviours, engine state and time work, the rendering and UI path and what is still missing. Phase 22 removed OpenGL and the editor. Phase 23 replaced the transitional `VulkanRenderer` and its resource pools with the modern renderer. The removed code is archived under [`Deprecated/`](../Deprecated/README.md).

![The Sandbox project (SwiftShader, headless)](validation/images/Phase22-23-overview.jpg)

## What the engine owns

`Engine::SwimEngine` (`Source/Engine/SwimEngine.h`) owns every runtime service directly. There is no service locator and no system manager.

| Owner | Contents |
| --- | --- |
| Platform | `PlatformSystem` (SDL3). The engine window is omitted with `--headless`, which uses SDL's offscreen video driver for the Vulkan loader. |
| Core services | `JobSystem` (enkiTS), `AsyncIoService`, `AssetSystem`, `FrameArena`, `InputSystem`, `CommandRegistry` |
| Runtime state | `EngineStateMachine` (Playing / Paused / Stopped), `SimulationClock`, `TagRegistry` |
| Simulation | `PhysicsSystem` (PhysX or Jolt), `CameraSystem` (main camera), `SceneSystem` (scene catalog, behaviour registry, active scene) |
| Rendering | `RenderDevice` (RHI Vulkan device, swapchain or headless), `FrameRenderer` (the frame graph and every GPU subsystem), `SceneRenderBridge` (ECS → GPU scene, lights, emitters, skins) |
| UI | `UiRuntime`: fonts, theme, glyph atlas, canvas router, input bridge and the UI draw list |

`RenderServices` (`Renderer/Runtime/RenderServices.h`) hands scenes the renderer, mesh and material libraries, settings, statistics, the render bridge and the UI runtime. With `--no-render` only the UI runtime is set (`HasRenderer()` is false). Scenes then build their entities without GPU meshes. Tests use this mode.

## One frame

`SwimEngine::Tick` runs these steps in order:

1. **Platform events.** Window events, then input events into `InputSystem`.
2. **Time.** The real frame delta (or `--fixed-delta`) goes into `input.AdvanceFrame()`, `frameArena.BeginFrame()` and `clock.Advance()`, which returns the frame's `SimulationFrame`: real delta, scaled delta, fixed step count, alpha and the paused/stepped flags.
3. **Loading screen and scene `BeginFrame`.** `LoadingScreen::Update`, then a requested scene switch or Stop reset is applied, transform tracking starts, and the scene's loader gets its share of the frame (see [Loading scenes](#loading-scenes)).
4. **Renderer `BeginFrame`.** Waits for the previous GPU frame, reads its timings, retires resources, and updates residency and the material table.
5. **UI.** `UiRuntime::Sync` mirrors the scene's `UiCanvas` components. `ApplyInput` routes this frame's pointer, keyboard, text and gamepad input. The result says whether the UI owns the pointer or keyboard; the fly camera and the ball shooter check this.
6. **Fixed steps.** For each step: `SceneSystem::FixedUpdate` runs the behaviours' `FixedUpdate`, then `Scene::FixedUpdatePhysics` steps physics and dispatches collision callbacks to behaviours.
7. **Physics interpolation.** `UpdatePhysics(alpha)`.
8. **`Update`.** Behaviours get the Behaviors-domain delta: the scaled simulation delta, or the real delta for `UsesRealTime()` behaviours.
9. **Camera components**, then **render bridge** `Update`: transforms and renderables, lights and shadow slots, emitters, skinned instances.
10. **UI `Finish`.** Re-layout, animation and the draw list. World canvases come first, then screen canvases by order.
11. **`FrameRenderer::Render`**, then present, or export in headless mode. An optional capture reads back the final image.

## Engine state and time (Phase 22)

- **`EngineStateMachine`** holds exactly one of `Playing`, `Paused` or `Stopped`. `Play`, `Pause`, `Resume`, `Stop` and `TogglePause` return false when the transition is not allowed. Listeners see every transition in order and may unsubscribe while they are being notified. The initial state (`--state=`) is not a transition.
- **Stop** resets the active scene at the start of the next frame (Exit, then Init). **Play** always starts from that fresh state.
- **`SimulationClock`** provides:
  - a fixed-step accumulator (default 60 Hz), clamped for long frames, with the excess dropped and counted;
  - a time scale from 0 to 100;
  - pause;
  - single steps (`Step(n)`), which run exactly one fixed step per frame while paused;
  - per-domain participation: physics, animation, particles, behaviours and audio can each follow simulation time or real time.
- **Behaviours** run in the states of their entity's mask (`BehaviorComponents`; Playing by default).
  - A single step runs as Playing (`Scene::GetExecutionState`).
  - Real-time behaviours (the fly camera, the HUD) receive wall-clock deltas.
  - All behaviours receive `OnPlay`, `OnPause`, `OnResume` and `OnStop`, then the scene receives `OnStateChanged`.
  - Lifecycle: Awake on attach; Init before the first Update or FixedUpdate (or, for behaviours with neither, at the start of the next update phase, so collision hooks see an initialised behaviour); Exit once, on removal or scene exit. Only behaviours that have run Init receive Exit.
  - Scheduling (`BehaviorScheduler`): each execution state keeps dense Update and FixedUpdate lists of behaviour pointers. A behaviour joins only the phases it overrides (`BehaviorTraitsOf<T>`, detected at compile time when registered), and only for the states in its mask. Ticks walk the lists directly: no per-frame entity snapshot, view iteration, component lookup or allocation. Behaviours added during a tick start next tick; removed ones are nulled and compacted when no run is in progress. `SetEnabledStates` moves the slots.
- **Tags** are FNV-1a `TagId`s with display names in `TagRegistry`. An entity can have several tags (`TagSet`). The scene keeps an index (`GetEntitiesWithTag`, `CountWithTag`, `ForEachWithTag` over a reused scratch list, safe against nested calls and tag changes), and tags can also change through the command buffer. `EntityName` supports `FindByName`.
- **The fly camera** is `Engine::FlyCameraController`, a real-time behaviour:
  - hold the right mouse button to look;
  - WASD to move, Space/Shift for up/down, Ctrl to boost;
  - the mouse wheel scales speed while looking, and otherwise zooms (the field of view eases toward the new zoom, 0.6× to 8×);
  - the middle mouse button eases the zoom back to the default.

  `FlyCameraController::Apply` and `ApplyZoom` are pure functions that the tests exercise directly.

## Loading scenes

A scene that needs more than a moment adds parts to its `SceneLoader` (`Scene::GetLoader()`) in `Init`, or later to start over:

- **`AddTask`** runs on a thread of its own and must not touch the scene. Tasks right after each other run side by side. They get a flag that is set when the scene is left.
- **`AddStep`** runs on the main thread again and again, and returns how far along it is. **`AddCall`** runs once.

Until all parts are done, `SceneSystem` skips the scene's `Update` and `FixedUpdate`, and physics does not step. The scene's physics world is made before `Init` all the same, so what the loader builds can add bodies to it directly. The engine gives the loader 6 ms of each frame (`SceneSystem::SetLoadingBudget`), but a single step can take longer. Without a renderer the budget is 0, so everything is done at the start of the next frame. An error drops the remaining parts and is thrown on.

`LoadingScreen` (`Runtime/LoadingScreen.*`) is an engine overlay below the console. `load <scene> [title]` fades it in over the old scene, switches, shows the loader's text and progress, and fades out once frames are steady. It also appears, without fading in, when a scene that was reached some other way has something to load. It has the pointer and the keyboard until it fades out.

A loading card that shows the 3D scene behind it calls `UiRuntime::SetSceneOpacity`, which fades the scene's own screen canvases with the card, so the old scene's menu or HUD never shows under it.

Work of seconds must not be a `JobSystem` job: a thread that waits for a job may run other ones, so the renderer could get stuck in it. `Swim::Jobs::BackgroundTask<T>` (`Jobs/BackgroundTask.h`) has its own thread, a flag for cancelling, and a result or an error to take. Materials made in code use `PaintSurfaceMaps` (`Renderer/Runtime/SurfaceMaps.h`), which turns one function of u and v into color, normal and roughness pixels on any thread. `RegisterSurfaceMaps` then uploads them on the main thread.

## Rendering (Phase 23)

`FrameRenderer` (`Renderer/Runtime/FrameRenderer.cpp`) owns one RenderGraph per frame. The steps are:

- **Uploads:** a white fallback texture on the first frame, residency imports (`GeometryHeap`, `TextureResidency`), GPU skinning, the material table, the GPU scene and the GPU light buffer.
- **Persistent resources:** the BRDF LUT is built once. The environment (a prefiltered cube and irradiance) is rebuilt only when the sky changes.
- **Sky pass:** clears the seven Forward+ targets and depth, and draws the procedural sky.
- **Scene passes** (only when geometry pages exist):
  - shadow planning and `ShadowRenderer` (cascaded sun, spot and point atlas), using its own visibility instance;
  - GPU visibility (frustum and LOD culling, binning, compaction, indirect commands);
  - light clusters;
  - opaque and transparent clustered Forward+ with IBL and shadow sampling.
- **Effects:** GPU particle simulation, screen-space GTAO, SSR and height fog, then render features at `BeforeTemporal` (for example volumetric clouds), then the particle draw over that color (depth-tested; drawing them before the composite let the fog and clouds erase them near the horizon), then TAA.
- **Render features** at `BeforePostProcess` (sun shafts, lens flare), see [Render features](RenderFeatures.md).
- **Post:** auto exposure, bloom, grading and tone mapping into an RGBA8 output, then render features at `AfterPostProcess`.
- **UI:** `UiRenderer` draws each canvas. World canvases are depth-tested and fade with distance.
- **Output:** a present pass onto the swapchain, or an export when headless. An optional capture readback writes a binary PPM.

Scenes feed the renderer through components that the `SceneRenderBridge` reads:

| Component | Purpose |
| --- | --- |
| `MeshRenderer` | Mesh parts (`MeshLibrary` handle and material id) and render flags |
| `Light` | Directional, point or spot: colour, intensity, range, cones, shadow casting and priority |
| `ParticleEmitter` | A `Swim::Render::ParticleEmitterDesc`. Bumping `Revision` rebuilds the emitter. |
| `SkinnedMeshRenderer` | A skinned mesh (registered with the bridge), a palette and `PoseRevision` |
| `UiCanvas` | A UI document as a screen overlay, world panel or billboard |
| `CameraComponent` | Drives the main camera from an entity |

`MeshLibrary` publishes procedural meshes as assets and streams them through `AssetResidencyService`. Its built-ins are box, plane, sphere, cylinder, cone, torus and capsule, plus skinned columns. `MaterialLibrary` builds GPU material table entries from `MaterialDesc`. `ShaderLibrary` loads the runtime shader set from a generated build catalog: engine programs declare `RUNTIME_NAME` and `REQUIRED` beside their compilation roots, and render-feature programs use `swim_add_runtime_shader`, compiled from Slang at build time into `Shaders/Runtime` next to the executable (`SWIM_SHADER_DIR` overrides the location). Compute programs expose their descriptors by Slang parameter name, which is what `RenderFeatureContext::Compute` binds.

**Frame pacing.** `BeginFrame` no longer waits for the GPU: the previous frame keeps executing while the engine runs UI, gameplay, physics and render extraction for the next one, and `Render` waits for it right before acquiring and recording. One submission is still in flight at a time (the executor's contract); see [Performance analysis](PerformanceAnalysis.md) for the next step.

The indirect draw path uses `DrawIndexedIndirectCount` when the device supports it. It falls back to zero-filled `DrawIndexedIndirect` on SwiftShader (vendor 0x1AE0), with `SWIM_FORCE_INDIRECT_FALLBACK=1`, or with `FrameRendererDesc::ForceIndirectFallback`.

## Path tracing: scenes, lights and small print

- **New scenes.** On a camera cut or a scene change, or when more than a fifth of the geometry has no acceleration structure, all missing ones are built in that frame, largest first. Otherwise a budget spreads them (`BlasBuildsPerFrame`, `BlasIndicesPerFrame`). When the pool is full the old scene's go first.
- **Lights.** Each pixel picks lamps by how much they may add there, and keeps its pick over frames. A lamp that is hidden from the surface counts as none at once; it must not stay in the history, or its pixels go black. Picks are only taken over from the same surface.
- **Textures.** Hits choose their mip by the width of the ray. Bumps finer than that make the surface rougher instead, or wet asphalt glitters.
- **Ray starts.** A ray leaves the surface by a distance that grows with the largest coordinate, not with each axis' own: roads lie at height 0 far out in the world.
- **Denoiser.** Ray reconstruction also gets the picture before smoke, fire and glass were drawn.

`MaterialDesc::Atlas` is for textures that hold many small cells: no anisotropic filtering, which reaches into the next cells at low angles. Only the first three mips are used, so give cells at least 32 texels: 8 are then left in the smallest.

## Pipelined rendering

`EngineConfig::PipelinedRendering` is off by default. When on, each tick renders the frame simulated in the previous tick on a blocking job, while the main thread simulates the next frame. The displayed frame is one simulation step behind.

Work that waits for files runs on a third of the machine's threads (one to six), at a lower priority than the game, plus one thread that takes only `JobPriority::High`: a frame's render never waits behind a file. `SceneContent::Read` spreads a scene's models and textures over them; what is read goes to the GPU on the main thread, within 3 ms per frame.

Order of a tick:
1. Housekeeping runs while no frame renders: profiler, console commands, device recovery, pacing, platform events, input.
2. Scene switches and the renderer's begin-frame collection run, still with no frame rendering.
3. The previous tick's frame is extracted on the main thread: render bridge, shader hot reload, UI layout and paint, and a camera snapshot. The UI items are copied.
4. That frame starts rendering on its job.
5. The main thread simulates beside it: UI sync and input, fixed steps with physics, behaviours, camera components, audio.
6. The tick waits for the render job, runs the changes deferred meanwhile, and ends.

With no job system, the frame renders in order on the main thread.

UI documents are painted on the main thread when a pipelined frame is prepared, and the render job draws those copies (`UiDrawItem::Painted`): the next tick's update lays the documents out and edits them while the frame renders, and painting them on the job raced with that and corrupted the heap.

The tick that enters another scene launches no render: its frame would be the old scene's, UI and camera included. The last picture stays up for that tick (`SceneSystem::GetEnterCount`).

Glyphs that are not in the atlas yet are drawn on every core before a document paints (`UiDocument::Paint` with a `parallelFor`), so a new screen's text does not stop the frame.

Moved transforms reach the GPU scene through the scene's moved-transform list, which each extraction reads. With a renderer, the list restarts right after every extraction (in step 3 when pipelined, at the end of the tick otherwise), not at the start of the tick, so moves made anywhere between two extractions are kept. Restarting it at the start of a pipelined tick emptied it before the extraction read it, and moving objects only updated when something else refreshed them.

While a frame renders, gameplay can keep calling most render services directly. The frame renders from copies taken at extraction, and the libraries stage their changes:
- `RenderSettings`: `FrameRenderer::ExtractFeatures` sanitizes the settings and copies them; the frame renders the copy.
- Features: `AddFeature`, `RemoveFeature`, `FindFeature` and `Enabled` act on the owner thread's list. The frame runs the features that were enabled at extraction.
- The engine's own features copy their public settings and lists in `RenderFeature::Extract`. That covers sky, clouds, sun shafts, lens flare, camera effects, weather, lightning, ocean, underwater, pyro volumes, block fire and lava. `Lightning::Strike` queues the strike until extraction.
- `MaterialLibrary`: `Create` and `GetOrCreate` return their set at once. `Update`, `Release` and the visibility routing are staged.
- `MeshLibrary`: `Register`, `Load` and `RegisterTexture` publish the asset and return its handle at once, and `Find` sees it. The library's tables and the residency requests change when the frame finishes.
- `SceneViewports`: `Create` returns its handle at once; the texture and its bindless index are made when the frame finishes (until then `GetImage` is empty and `IsIdle` false, and a failure there is logged and the handle goes invalid). `Draw`, `Destroy` and `RequestReadback` are applied when the frame finishes. `IsIdle`, `GetStats` and `TakeReadback` answer from the last finished frame.
- `FrameRenderer::SetGlintTexture`, `SetSkyCubemap`, `ClearSkyCubemap`, `SetOverlay` and `ClearOverlay` keep the latest value and apply it when the frame finishes. `HasSkyCubemap` answers with the latest value.
- `ParticleSystem` and `GpuLightBuffer` (`FrameRenderer::GetParticles`, `GetLights`) lock every call, so emitters and lights can be created, changed and released directly. A change lands in the frame that records after it. `VfxDirector` uses them this way.
- `FrameRenderer::GetStats()` returns the stats of the last finished frame.

Anything else that changes the renderer goes through `RenderServices::DeferRender(change)` or `SwimEngine::DeferRender`. That includes the GPU scene, portals, program replacement, and the inputs of host features that have no `Extract` of their own. Either call runs the change at once when no frame is rendering, and otherwise after the frame finishes, in the same tick. `SwimEngine::IsRenderInFlight()` reports which case applies.

Debug builds flag direct calls that are still unsafe. These are `FrameRenderer::SetPortals`, `ReplaceProgram` and `SetConstantsOverride`. When one of them is called from the simulating thread while a frame renders, the engine logs it once per call site (`Engine::PipelineCheck`). Release builds compile the check away.

A host feature whose inputs gameplay changes overrides `RenderFeature::Extract()`. Extract runs on the main thread once per frame for each enabled feature, after the behaviours and before the frame starts rendering, with no frame in flight. The feature copies or swaps its inputs there, and its render callbacks read only that copy. The view a render uses comes from the frame it was launched for.

Each frame first waits for the GPU to finish the frame that last used its frame slot. `EngineConfig::PipelinedWait` chooses where a pipelined frame does that (`SWIM_PIPELINED_GPU_WAIT=job|launch|join` overrides it): `RenderJob` waits in the render job, as unpipelined rendering does; `BeforeLaunch` waits on the main thread after extraction (`FrameRenderer::WaitForFrameSlot`), so the job only records and submits; `AtJoin` (the default) waits right after the join, for the next frame. `AtJoin` measured best: with MSAA off it gave about 15 fps more than `RenderJob`, and it was no worse when GPU-bound. The frame's CPU phases name where the wait went.

`FrameProfiler::Add` can be called from any thread. On a capture frame it takes a lock; with no capture running, Add returns at an atomic check.

A slow frame's breakdown (`FrameProfiler::GetHitch`) is logged at debug level 2 or higher only, through `Logging::WriteDeferred`: a background writer thread, started on first use, writes it so the dump does not cost the next frames. Its queue holds 64 entries and drops the oldest when full; `Logging::Shutdown` writes what is queued and ends the thread.

Test: `RHI.{Vulkan,D3D12}.Smoke.PipelinedRenderingMatchesAndDefersChanges`.

## Render tuning

Some render choices give the same image but run faster one way on one GPU and the other way on another (a depth prepass, for example). `RenderTuner` (Runtime/RenderTuner.h) measures them while the app runs instead of guessing:

- The app registers each choice with its option count and a fallback (`Add`), and reads the option to use each frame (`Get`).
- Each fresh GPU frame time goes to `Sample` (`RenderStats::GpuSamples` counts fresh timings; `GpuMilliseconds` repeats between them).
- One choice is measured at a time. Its options alternate in blocks (2 warm-up samples dropped, then 6 samples; the block median counts), for 6 rounds, so a scene that changes during the trial weighs on every option alike. Another option replaces the fallback only if it is at least 3% faster.
- `Interrupt` drops the block in progress (a hitch). `Retune` measures again.
- Results are kept per device and context (`SetContext`; the app picks the context, such as backend, MSAA and a resolution band) and saved as tab-separated lines (`Save`, `Load`). Other devices' lines are kept.

With the default timing interval (every 8th frame), two two-way choices settle in about 200 samples, a couple of seconds at a few hundred fps.

Test: `Engine.RenderTuner.*`.

## Editor views and input

- **Pointer:** `InputSystem::SetCursorShape` (system shapes) or `SetCursorImage` (a shared `Platform::CursorImage`: RGBA8, at most 256 pixels a side, hot spot inside) holds until changed; setting a shape drops the image. The engine applies it once a frame after the update. `Window` caches one OS cursor per shape and per distinct image (64 images at most) and compares against the platform's current cursor, so a cursor changed elsewhere is put back.
- **Rumble:** `InputSystem::Rumble(low, high, seconds)` shakes the controller in use, fading out; the stronger of what runs at once is felt, and nothing while keyboard and mouse are used, the game is paused or the window is in the background. `StopRumble` ends it. The saved variable `input_rumble` (0 to 1, 1 as delivered) scales it: put it in the game's settings.
- **Shortcuts:** `ActionMap` bindings take modifiers (`InputBinding::Modifiers`, text `Ctrl+Shift+Z`). A binding with modifiers needs exactly those held; one without yields that frame to a live chord on the same input (Ctrl+Z over Z). `FindAllConflicts`, `SaveBindingsJson` (changes from the defaults) and `LoadBindingsJson` (defaults, then the file) sit beside the existing reset and `bind` console support.
- **Preview cameras:** `OrbitCamera` (`Renderer/Runtime/ViewportCamera.h`) orbits, pans and zooms around a target, or looks straight down orthographically (`SetTopDown`). `Build(width, height)` gives the row-major view and reverse-Z projection for a `SceneViewportScene`.
- **Studio:** `SceneViewports::DrawStudio(handle, scene, materials)` draws a scene with one `MaterialDesc` for each item (textures, normal map, roughness, metal, glow, cut-outs, car paint) in a fixed studio light, before a grey backdrop. It waits for the textures and uses no light, probe or history of the main view.
- **Clay:** `SceneViewportScene::Clay` draws every item untextured in `ClayColor`, flat shaded and lit.
- **Overlays:** `SceneOverlay` (`Renderer/Runtime/SceneOverlay.h`) holds world-space lines, polylines, points (circle, square, diamond), filled triangles and grids, sized in pixels and antialiased.
  - A viewport draws `SceneViewportScene::Overlay` after the region's meshes, optionally depth tested.
  - `FrameRenderer::SetOverlay` draws one over the main view after post and before the UI.
  - `PickOverlay`, `ProjectToPixels`, `PointerRay` and `WorldPerPixel` work in an `OverlayView` (view, projection and pixel size).
  - `TranslateGizmo` draws axis arrows, plane squares and a screen-plane centre into an overlay, hit-tests them, and drags along an axis or across a plane, with optional grid snapping.

## Assets

Development builds read loose assets from the repository's `Assets/` folder directly: CMake bakes its path into the engine (`SWIM_DEVELOPMENT_ASSET_ROOT`), the engine cooks new or changed `.gltf`/`.glb` sources on startup into `Assets/Cooked/` next to them, and `SwimAssetCooker` (and `scripts/recook-sassets.*`) cooks the same folder. There is one cooked cache and nothing is copied next to the executable. `--assets=<dir>` overrides the root; `-DSWIM_DEPLOY_ASSETS=ON` copies `Assets/` next to the executable after each build for packaged runs (the engine then reads `<exe dir>/Assets`).

A cooked model is current when its compiler-profile hash and its source-file hashes match; otherwise it is re-cooked. Cook and load errors are printed as `[Assets] [stage] <file>: <message>`.

## Running

```text
Swim Engine [options]
  --graphics=auto|vulkan              Graphics backend (auto = vulkan)
  --physics=auto|physx|jolt           Physics backend
  --state=playing|paused|stopped      Initial engine state
  --scene=<name>                      Startup scene
  --assets=<dir>                      Loose-asset root (default: the repository's Assets/)
  --size=<W>x<H>, --vsync=on|off      Window (vsync is off by default)
  --validation[=on|off]               GPU validation layers (on by default in Debug)
  --fixed-rate=<hz>, --time-scale=<x> Simulation clock
  --intro=on|off|<file>               The film while the engine loads (docs/Cinema.md)
  --headless                          Render offscreen without a window
  --no-render                         Run without a GPU (simulation and UI logic only)
  --frames=<n>, --fixed-delta=<s>     Automation
  --capture=<file.ppm>                Save the last frame
  --exec=<command>                    Run a command after startup (repeatable)
```

Engine commands (for `--exec` and the command registry):

| Command | Effect |
| --- | --- |
| `play`, `pause`, `resume`, `stop` | Change the engine state |
| `step [n]` | Pause if playing, then run n single fixed steps |
| `timescale <x>` | Set the simulation time scale |
| `scene <name>`, `reload` | Switch scenes, or reset the active one, at the next frame |
| `load <scene> [title]` | Switch scene behind the loading screen |
| `capture [file.ppm]` | Capture the next rendered frame |
| `capture.sequence <prefix> <after> <count>` | Capture `count` consecutive frames, starting `after` frames from now, as `<prefix>_000.ppm`, ... (frame-to-frame artefacts: ghosting, shimmer) |
| `after <frames> <command...>` | Run a console line that many frames from now (`timescale 0` then `after 40 timescale 1` holds moving objects in place while reflections settle, then lets them move) |
| `camera ex ey ez [tx ty tz]` | Place the main camera (scenes stop moving it) |
| `render.stats [n]` | Print the renderer's frame stats (every n frames) |
| `render.toggles [filter]`, `render.toggle <name\|group.*\|all> [0\|1]` | List or flip the profiling switches (every pass, feature and scene part; docs/Profiling.md) |
| `render.set [<knob> <value>]` | List or set the numeric quality knobs (cluster tile, SSR steps, half resolution, shadow sizes, probe budget) |
| `profile <frames> [warmup] [csv\|-] [label] [quit]` | Capture per-zone CPU and per-pass GPU statistics |
| `bench <csv> <frames> <warmup> <ablate\|base> <label=cmd;cmd\|...> [quit]` | Run scenarios (and ablations) back to back into one CSV |
| `quit` | Exit |

Projects add their own (the Sandbox's `sandbox.*`, `lab.*` of Portals: their `Docs` folders).

Example: a deterministic 1280x720 offscreen capture of a project's program (the physics playground of the Sandbox):

```sh
SWIM_SHADER_DIR=build/windows-release/Shaders/Runtime Projects/Sandbox/.swim/Binaries/Sandbox.exe \
  --project Projects/Sandbox --assets Assets --headless --size=1280x720 --frames=400 --fixed-delta=0.033 \
  --exec="sandbox.view 3" --exec="sandbox.drop 25" --capture=physics.ppm
```

## Portals

The project Portals shows these at work (`Projects/Portals/Docs/Portals.md`). A first-person body uses view groups (`RenderObjectFlags::ViewGroup0`-`3`): `RenderSettings::HiddenViewGroups` leaves a group out of the main view only, so mirrors, shadows and portals still show it, and `RenderPortal::HiddenViewGroups` does the same for the view straight through one portal.

- **Leaving rifts:** before a rift moves or closes, `PortalSystem` keeps its old pose. In the next step, before the walls are rebuilt, `LeaveOpenings` moves out whatever was partly in it, and `OnLeave` does that for the player. `PortalCharacter::Unstick` only moves to places with no portal surface between them and where the player was last clear, so it cannot end up behind a wall. Floor rifts and slanted ones have a least speed out for players. Props get enough to clear rifts that face up, and one that stays halfway in is pushed out, unless it is held.
- **Getting through rifts:** what bodies, rays and the player go through is a rectangle 3 cm larger than the rift (`PortalSystem::InsideHole`), and the colliders around it are cut to that. Only the drawing uses the oval. An object's copy past the other rift (its echo) is 12 mm smaller all around, so it does not catch on the edge of a level floor, and it does not collide with its body's layer while that body is close by. An object that is not held and reaches past the edge of the hole is steered into it. `TraceRay` is one leg of a ray and the rift it goes into, and `Raycast` follows a ray through them. In both, the corners of the hole outside the oval count as the wall. An open door's halves are not solid (`SetBoxSolid`): they slide into the wall, where a rift may be.
- **Where rifts cannot go:** `PortalSystem::AddKeepOut` adds an oriented box that no rift may overlap (plates, launch pads, buttons). `RemoveKeepOut` takes it away. On walls and slants, `FindSpot` only places upright rifts. On floors and ceilings it also tries other turns.
- **Light effects:** `Engine::EnergySurfaces` (a render feature, `Shaders/Slang/Features/EnergySurface.slang`) draws light bridges (`Deck`), dissolve fields (`Field`), tractor streams (`Stream`; these three share one woven, pulsing pattern), rays (`Ray`), signal trails (`Trail`, all in one draw) and the pieces of a dissolving object. Stream motes are placed along the whole path, so they carry on through rifts.
- **Water and warps:** `Engine::MurkSurfaces` (`Murk.slang`) draws opaque, muddy water with waves, also in portal views. `Engine::AirWarps` (`AirWarp.slang`) bends the opaque scene behind a patch, for the vents. It needs the scene copy, so it draws in the main view only, and transparent things do not bend.
- **Features through portals:** a render feature whose `DrawsInPortals()` is true is also drawn in portal views. `ExternalGeometryDraws::InPortals` tells it which kind of view it is drawing.
- **Gel:** `Engine::GelField` (`Systems/Portals/GelField.*`) moves the blobs, also through rifts and along streams, and keeps a grid of 0.25 m cells for each painted face. It knows three kinds, and the game says what they do. `Engine::GelSurfaces` (`Shaders/Slang/Features/Gel.slang`) draws it: each blob is a quad that traces one surface merged with its neighbours, and the coats are drawn from the cells. `PortalSystem::AcceptsAt` lets gel make a surface take a rift. `GelField::OnBody` says where a blob hit a body, how fast and how big it was.

### What a portal game uses from the engine

| Part | Where |
| --- | --- |
| Linked portals, echoes, cut colliders, rays | `Systems/Portals/PortalSystem.*`, `ConvexCutter.*` |
| First-person character (walking, crouching, carrying, streams, flight, portals) | `Systems/Portals/PortalCharacter.*` |
| Gel in flight and on surfaces | `Systems/Portals/GelField.*` |
| Loading, background work | `SceneLoader`, `LoadingScreen`, `BackgroundTask` |
| Pause screen, a scene's own render settings and camera, a scene's own sounds | `Runtime/PauseMenu.*`, `Systems/Scene/SceneLook.*`, `Systems/Audio/SceneAudio.*` |
| Stand-in character, joined meshes, materials made in code | `PrimitiveFigure`, `ProceduralMeshes::AppendMesh`, `SurfaceMaps` (all in `Renderer/Runtime`) |
| Springs, rotations, repeatable noise and seeds | `Math/Spring.h`, `Rotation.h`, `Noise.h`, `Hash.h` |

`RandFloat` and its siblings are seeded differently in every run, so they are only for effects. Anything that has to come out the same from a seed uses `HashCoords`, `HashUnit`, `PcgHash` or its own generator.

These systems are still missing, and the project has its own version of each:

- **Signals:** inputs, what they power and the trails between them. The chambers use bits (`Needs`, `Source`).
- **Triggers:** volumes and pressure plates with enter, stay and leave events. The scenes measure distances by hand.
- **Interaction:** things that can be used, with their prompts and outlines (`IsUsable`, `Use`).
- **Movers:** doors, platforms and other kinematic bodies on a path, which carry what stands on them.
- **Force volumes:** streams, vents and updrafts for both bodies and characters.
- **A character controller without portals,** and carrying as a part of its own. Both are inside `PortalCharacter`.
- **Prefabs or a level format with parts and materials.** Rooms and devices are built in code.
- **Streamed areas:** building and removing part of a scene over several frames (`AddChamber`, `BuildSome`, `RemoveChamber`).
- **Effect presets:** pooled one-shot bursts with a light and a sound.
- **Collision filters for pairs of bodies.** Echoes change their layer masks instead, which means making the body again.

## Tests

The Phase 22 and 23 tests are in `Source/Tests/Suites/Engine`; projects have their own (`Tests` in their folders):

| Suite | Covers |
| --- | --- |
| `Engine.StateMachine` | Transitions, rejected transitions, listener order and unsubscribe, names |
| `Engine.SimulationClock` | Accumulation, time scale, pause and single steps, the spiral guard, per-domain participation |
| `Engine.SceneRuntime` | A real headless engine (`--no-render`) with probe behaviours: lifecycle order, pause and step, time scale versus real-time behaviours, Stop reset and Play, initial states, deferred scene switches, the tag index and names, the command buffer, physics collisions, raycasts and pause, and scaled colliders resting on their surface plus initial velocities applied after the body exists |
| `Engine.UiRuntime` | Bundled fonts, draw-list order (world canvases, then screen canvases by order), hidden canvases, canvases following the scene |
| `Engine.Camera`, `Engine.FlyCamera` | Reverse-Z projection equal to the renderer's, view conventions, look, move, boost, wheel limits, eased wheel zoom with clamps, middle-click reset and outside field-of-view changes |
| `Engine.ProceduralMeshes` | Winding versus normals, tangent space, bounds and counts, mesh asset layout, skinned column weights |

The GPU path is checked by headless captures. See [the Phase 22/23 validation record](validation/Phase22-23-2026-09-25.md).

## Findings

These historical notes are documentation only. The findings translation unit and its synchronization script have been removed; new validation evidence belongs in the relevant system documentation.

<!-- findings:begin -->

| Status | Finding | Detail |
| --- | --- | --- |
| Fixed | Behaviour Exit ran twice on scene exit | InternalSceneExit called every behaviour's Exit and then DestroyAllEntities called it again. Scene exit now destroys the entities once, after the scene's own Exit, so every behaviour exits exactly once. |
| Fixed | Cached component pointers dangled | Behaviours cached their Transform pointer; EnTT moves components when storage grows, so the pointer could dangle. Behavior::GetTransform now looks the component up on every call. |
| Fixed | Single step did nothing for gameplay | Stepping while paused advanced physics but Playing-only behaviours stayed idle. Scenes now run a stepped frame under the Playing execution state (Scene::GetExecutionState). |
| Fixed | Stop kept the played-out scene | Stop now resets the active scene to its initial state at the start of the next frame (deferred, because Stop is often requested from a UI callback inside the scene update); Play starts from that fresh state. |
| Fixed | Headless runs had no Vulkan loader | The headless platform skipped SDL's video subsystem, which also provides the Vulkan loader. Headless now initialises video with SDL's offscreen driver (no display needed) and falls back to events only. |
| Workaround | Forward+ loads every target without Clear | With ForwardPlusTargets::Clear = false the opaque pass loads all seven colour targets and depth, so the sky pass that runs first clears all of them in the same render pass. |
| Workaround | Page slots must match exactly | Forward+ and shadows require the visibility bins to cover exactly the frame's page slots, so the runtime rebuilds its visibility instances whenever the number of GeometryHeap index pages in use changes. |
| Fixed | Sky constants exceeded 128 bytes | An inverse view-projection plus the sky parameters did not fit the guaranteed push-constant budget; the sky pass now passes the camera's frustum basis (three vectors) instead. |
| Fixed | Push-constant stage masks | Slang reflects push-constant ranges for both graphics stages; writes must name every stage of the range or the RHI rejects them. |
| Fixed | Timings before the first frame | RenderGraphExecutor::ReadTimings throws until a graph has executed; the frame renderer reads timings only after a submission. |
| Fixed | DrawParameters on software rasterisers | SV_VertexID/SV_InstanceID need the DrawParameters capability, which SwiftShader lacks. The UI, particle, sky and present shaders now use SV_VulkanVertexID/InstanceID: their draws start at vertex and instance 0, so the values are identical. |
| Workaround | SwiftShader draw-indirect-count stub | SwiftShader advertises drawIndirectCount but its vkCmdDrawIndexedIndirectCount draws nothing. The frame renderer selects the zero-filled DrawIndexedIndirect path on SwiftShader (or with SWIM_FORCE_INDIRECT_FALLBACK=1). |
| Fixed | EnTT const storage access | In EnTT 3.13, registry.storage<entt::entity>() on a const registry returns a pointer; entity counting now handles it. |
| Fixed | Billboards behind the camera stopped the engine | A constant-screen-size billboard whose anchor is behind the camera has no valid placement; the UI math throws and the exception ended the run. UiRuntime now skips such canvases for the frame (not drawn, not interactive). |
| Fixed | UI bindings reported initial values as changes | The HUD's value/checked/text watchers fired once on their first poll, which snapped the camera back to the first bookmark after a startup --exec. The binding manager has since been removed; document interaction callbacks never report programmatic initialization as input. |
| Fixed | MSVC rejected a default-initialized initializer_list member | MeshSpawn::Tags was a std::initializer_list with a {} default member initializer: MSVC stops with C2797 (and the list would dangle after the braced initializer anyway). It is a std::vector now. |
| Workaround | One material per GPU scene object | Instances carry a single material set and the submesh material slot is not used by visibility or Forward+. Cooked models are regrouped by material at import (Sponza: 103 primitives become 25 meshes); per-submesh materials in the GPU scene would remove the regrouping. |
| Workaround | KTX2/Basis textures could not be uploaded | TextureResidency uploads uncompressed native mip chains only, so KHR_texture_basisu textures fell back to white. The cooker now transcodes Basis Universal KTX2 (ETC1S/BasisLZ and UASTC) into BC7 mip chains with the Basis transcoder (compiler-only; the runtime links none), and the sandbox loads the Draco + KTX2 Sponza GLB. |
| Fixed | Cooked textures were uncompressed | Every cooked texture was an RGBA8 mip chain (442 MB of cooked objects for the sandbox) and was copied four times on its way to the GPU. The cooker now writes BC7 (Basis KTX2 transcoded directly, PNG/JPEG/WebP encoded through UASTC), the RHI copies BC formats block by block, and the texture residency uploads the cooked bytes as they are (adopting them from the unloading asset). Cooked objects are 123 MB and texture memory is a quarter. |
| Fixed | PhysX contacts of destroyed bodies crashed the step | After a body is destroyed, PhysX still reports its lost-touch pairs with the released actor flagged as removed; resolving that actor (a virtual call) was an access violation once the sandbox's balls expired. Removed actors and shapes are skipped now, and the shared physics contract destroys a resting body to cover it. |
| Fixed | Swapchain rebuild before the first frame | Windows can request a resize before anything was submitted; the RHI requires a same-device retirement timeline for swapchain replacement and the frame failed. RenderDevice now passes an already-signalled timeline then. |
| Fixed | Sandbox colliders were scaled twice | The physics bridge multiplies collider sizes by the Transform's world scale, but the sandbox passed world-unit sizes to scaled entities: balls rested half sunk into the floor, stacked boxes overlapped and the ramp collider was nearly flat. Collider sizes are now mesh-local (radius 0.5, half extents 0.5 for the unit meshes) and a test pins a scaled sphere resting exactly on the floor. |
| Fixed | Fired balls dropped straight down | Adding the Rigidbody component creates the physics body at once, so SetInitialLinearVelocity called afterwards (the order BallShooter and ball rain use) was never applied. The bridge now applies pending initial velocities to existing bodies before the next step. |
| Fixed | Unlit screen tiles among many lights | Cluster light lists were capped at MaxLightsPerCluster and the rest dropped in index order, so over a dense swarm (especially seen from afar, where one cluster covers many lights) neighbouring clusters kept different subsets and showed as square, darker tiles (an overflowing 2^20 index pool made it worse). Clusters now keep a bitmask over every local light plus occupancy words: nothing is ever truncated, memory is bounded by clusters x lights / 8 bytes, and MaxLightsPerCluster is only the heatmap scale. |
| Fixed | Jagged shadows and cascade pops | Shadows compared a point-sampled 3x3 texel box (stair-stepped edges) and switched cascades abruptly. Sampling is now bilinear-weighted PCF (the box slides continuously over the texels), cascades cross-fade over the far 20 % of their range and the last one fades out, and cascades are 2048 texels over 70 m. |
| Fixed | Forward+ shaded hidden surfaces | The opaque pass rasterised both faces and discarded back faces in the shader, which disabled early depth testing, so every overlapping surface ran the full clustered lighting loop. A depth prepass now lays down the nearest depth and the shading pass tests it with early fragment tests and no depth writes, so each pixel is lit once. |
| Fixed | Development assets were copied next to the executable | Every engine build copied Assets/ beside the executable and the engine cooked into that copy, while the build scripts and SwimAssetCooker cooked the repository's Assets/Cooked: two caches, copies that only refreshed when the engine relinked, and deleted sources that lingered in the copy. Development builds now read and cook the repository's Assets/ directly (SWIM_DEVELOPMENT_ASSET_ROOT, --assets overrides it), cook/load errors and the cooked models found are logged, and SWIM_DEPLOY_ASSETS copies assets only for packaged runs. |
| Workaround | CPU and GPU frames ran back to back | FrameRenderer::BeginFrame waited for the previous frame before gameplay, physics and extraction ran, so a frame took about CPU + GPU time. The wait now happens right before the next frame is recorded, overlapping the game update with GPU work; recording is still serialized with the GPU (one submission in flight per executor). Two executors used alternately are the next step (docs/PerformanceAnalysis.md). |
| Fixed | Ground collider shorter than the floor | The checkered plane is 130 m square but its box collider had 40 m half extents, so bodies fell through the outer 25 m of every edge (including under Sponza). Both now come from one GroundSize, and a test drops balls near all four edges. |
| Fixed | Particles erased near the horizon | Particles were drawn into the Forward+ colour before the screen-space composite and the cloud feature: the fog re-fogged them with the depth behind them and the clouds were composited over them wherever sky showed through. They are now drawn over the composited colour, after the BeforeTemporal features (and are not fogged). |
| Fixed | Sponza missing on a fresh checkout | The Draco + KTX2 Sponza GLB had been dropped from Assets/Models/Sponza/ in a commit, so only the light swarm appeared. It is restored; verify-build-layout.py fails when it is missing and when an include's case does not match the file. |
| Fixed | SSR edges aliased to the march stride | A ray near a silhouette hit or missed depending on where its samples landed, so reflected edges were stair-stepped and TAA smeared them. Crossings between samples are now refined by bisection, and the hit colour is sampled at the exact hit position (bilinear, luminance-weighted). |
| Fixed | SSR grain and flicker | Rays toward the camera spread their steps over a projected line far off screen, leaving one or two samples on screen, and self-intersections and silhouettes the ray passed behind counted as hits, so hits came and went with the per-frame jitter. The march now covers only the on-screen segment, ignores the start pixel's tangent plane, rejects discontinuous grazing hits and fades edge-on hits: 2.5 % of hit pixels flicker in the stability test, down from 17 %. |
| Fixed | Chrome balls showed a fuzzy blue inner ball | Reflection rays that ended beyond the 20 m SSR range or left the screen fell back to the environment, whose ground was sea blue, and the distance fade blurred the boundary. The sandbox traces 70 m rays and its environment ground is sand, the colour of the floor. |
| Fixed | Dark UI displayed as grey | UI colours are linear and encoded to sRGB at composition, but the theme palette and the sandbox panels were written as sRGB numbers, so every near-black showed as mid grey and the accent was washed out. Colours are now authored with UiSrgb / UiSrgbHex; panels are near-opaque and the accent borders and slider track are thicker. |
| Fixed | No reflections of reflections | Reflection rays read the current frame's colour, which has no reflections yet, so chrome balls showed each other without their own reflections. With TAA on, hits now read the previous resolved frame at the position the hit's motion vector gives (TemporalAntiAliasing::ImportPreviousOutput). |
| Fixed | Sky below the horizon grey or brown | The procedural sky's ground colour served both the visible void and the reflection fallback, and its gentle horizon-to-ground blend left reflections of the floor sky-blue. RenderSettings::SkyBackgroundGround draws the void blue while ProceduralSky::GroundFalloff gives lighting and reflections a floor-like ground right under the horizon. |
| Fixed | Fuzzy, fading reflections on flat glossy faces | Rough metals got mirror-sharp reflections whose hits moved with a per-frame jitter (grain TAA could not resolve), and hits on surfaces seen at a shallow angle (the floor, in most of what a wall reflects) faded out over a wide facing range. The jitter is now fixed per pixel, the composite softens reflections by roughness over same-surface taps, and only surfaces seen nearly edge-on fade. |
| Fixed | Engine start was slow | Every start re-hashed every cooked .sasset (six SHA-256 passes per file) to decide whether it was current: 10.6 s in Release, minutes in Debug. Sources are now stamped with size and write time, cooked files are read once and chunk hashes are only verified with SWIM_VERIFY_ASSETS=1; with BC7 textures the bootstrap takes about 0.2 s. |
| Open | Render surfaces are not mirrored yet | UiCanvas supports screen overlays, world panels and billboards; RenderSurface canvases (UI rendered into a texture sampled by a material) exist in the UI renderer but the runtime does not route them yet. |
| Open | Occlusion culling is not enabled | The runtime uses single-phase GPU frustum culling; the two-phase HZB occlusion path (HzbBuilder) is built and tested but not wired into the frame yet. |
| Open | Desktop validation is partial | The runtime is built and captured on Linux with SwiftShader and on Windows on the RTX 4070 (the full suite, the validated screen-space and particle smokes, and 1080p headless captures). The four validation profiles over every smoke and the 1080p pass budgets are still to be recorded. |
| Open | No HDR output toggle or device-loss recovery | The swapchain is SDR (BGRA8; vsync off by default, --vsync=on for FIFO). The post stack can tone map to HDR10/scRGB and the RHI supports HDR swapchains, but the runtime neither offers the toggle nor recreates the device after a loss. |
| Open | Physics backend and gravity are fixed at startup | --physics selects PhysX or Jolt at launch; switching from the panel would rebuild every body, and PhysicsWorld has no runtime gravity setter yet. |
| Open | Playground extras not built | No domino run, trigger volumes or per-body inspector yet; the entity browser shows names, tags and transforms. Entity context menus and camera bookmarks beyond the five presets are also missing. |
| Open | Shadow and debug-view controls are partial | The panel toggles shadows and shows the cluster heat map; cascade count, resolution, bias and cascade debug views, wireframe and overdraw views are not exposed. |
| Fixed | Reflections fell back to a floor-coloured sky | Screen-space reflection misses used the global environment with a floor-albedo ground colour, so chrome showed a sandy blur below the horizon, touching spheres showed dark blobs and objects beside a mirror reflected sliced. Reflections are now a hierarchy: SSR (with back-face thickness and hidden-side rejection) -> time-sliced, parallax-corrected local probes captured by the Forward+ pipeline -> the global environment with clouds. |
| Fixed | Probe parallax stopped at occluder silhouettes | The probe march took the first sample beyond the captured distance as the hit, so rays passing behind a nearby object (as the probe saw it) stopped at its silhouette and reflections beside a mirror smeared in bands, one per march step. A crossing now counts only when the refined point lies on the captured surface, and the march offset is jittered per pixel for the temporal resolve. |
| Open | One procedural sky, no HDR environment maps | The global environment is built from the procedural sky with the volumetric clouds folded in; local reflection probes now cover nearby geometry, but loading HDR environment maps waits for Phase 24. |
| Open | Probe reflections are limited by what the probe sees | A probe stores one distance per direction, so a reflected surface hidden from the probe's centre (behind another object) cannot be found; the march then falls back to the ray direction. The sandbox's probes are 256 px per face; flat mirrors and chrome sphere caps use planar captures, but other sharp surfaces still show soft probe reflections off screen. |
| Open | Depth of field is physically weak at wide angles | The thin-lens CoC follows the camera's field of view (60 degrees is a 21 mm lens on full frame), so the sandbox view shows little blur even at f/1.4; narrow the field of view in the Camera/Post tab for shallow focus. Autofocus reads the centre of the depth buffer each frame without smoothing. |
| Fixed | Black-hole lensing sampled the frame with the thin-lens formula | The first lensing pass bent the rendered frame by the weak-field angle and lensed a rasterized disk, which sliced the disk where its depth crossed the lens plane and drew the horizon sphere into the Einstein ring. Each pixel's ray is now traced as a Schwarzschild geodesic through the hole's region, crossing a volumetric gas instead of a textured disk; only the escaped ray's background comes from the frame. |
| Fixed | Black-hole image flickered along the lensed horizon | Tracing each bent ray against the depth buffer (to stop the image being cut at the depth its unbent pixel had) made the lensed floor near the horizon alias into moire and sky-coloured stripes that flickered with every frame's jitter. The lens is back to a warp of the frame: the escaped ray goes on for the pixel's own distance and the frame is sampled once where that lands, which is as smooth as the frame; objects at a depth edge right behind the hole can show a seam again. |
| Open | Black-hole backgrounds are screen space | The lensed image is the rendered frame: what is off screen or hidden behind nearer surfaces cannot be seen through the lens (a ray that leaves the screen fades to the pixel's own colour, as does one bent behind the camera). |
| Open | 240 FPS not reached yet | Every pass and feature can be switched off, profiled and benchmarked (docs/Profiling.md). Half-resolution reflections and AO, deferred local lights, the colour-only sky pass, faster cluster masks and the cascade cache took the Sponza atrium from 14 to 10 ms and the overview from 7.3 to 6.7 ms on the RTX 4070 laptop at 1080p; the frame is GPU-bound (shadows, local lights, the reflection composite, lensing and clouds lead). |

<!-- findings:end -->
