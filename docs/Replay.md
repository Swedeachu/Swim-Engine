# Replay: scene recording, playback and the tool server

A generic recorder for the rendered scene. A recording keeps nodes, assets, events and the camera, so it needs no per-type game code. Playback rebuilds the scene through a resolver, and every frame can be edited. A small MCP tool server lets an agent or script drive cameras, edits and the environment.

| Folder | Contents | Builds into |
| --- | --- | --- |
| `Systems/Replay/` | Types, file format, recorder, tracks, project, player, replay tools | Engine and SwimTests (headless: std plus the animation math) |
| `Systems/Tooling/` | `Json`, `ToolServer` (MCP JSON-RPC) | Engine and SwimTests |
| `Systems/Replay/Runtime/` | `SceneReplaySource`, `SceneReplayPresenter` (entity scene adapters) | Engine |
| `Systems/Tooling/Runtime/` | `HttpToolTransport` (Streamable HTTP), `StdioToolTransport` | Engine |

## Model

A frame is a sorted list of **nodes** plus the **events** since the last frame.

**`NodeState`** fields:
- `Id`
- `Parent`
- `Kind` (an interned name)
- `Visible`
- `Pose` (position, rotation, scale)
- `Assets` (asset ids)
- `Props` (a sorted list of name to `Value`)

A `Value` is one of: bool, int64, float, vec2, vec3, vec4, string or asset id.

The built-in kinds are `mesh`, `light`, `camera`, `emitter` and `sound` (an event). Any other kind is the game's own.

**Assets** are `AssetRecord{Kind, Key, Hash, Data}`. They are stored by a stable **key** when the game can resolve that key at playback. Bytes are cached only when there is no such key, for example procedural meshes or textures changed at runtime. Cached bytes are deduplicated by content hash across keys.

`ReplayRecorderDesc::IsResolvable` decides which assets get cached. The default, `DefaultIsResolvable`, works like this:
- Sounds resolve by key.
- Meshes and textures resolve by key unless the key is empty or starts with `Procedural/`.
- Everything else is cached.

## Recording

```cpp
Swim::Replay::ReplayRecorder recorder;
recorder.AddSource(sceneSource);          // Any IReplayCaptureSource.
recorder.Start("match.swrp", { .KeyframeInterval = 5.0, .Metadata = "{...}" });
// Each frame:
recorder.Capture(time);
recorder.Stop();
```

A source fills `ReplayCapture` with three calls:
- `Node(id)` returns the node's state from the last frame, which the source then updates. Nodes it doesn't touch disappear.
- `Asset(kind, key, bytes)`
- `Event(...)`

`GetSession()` changes on each `Start`, so sources can reset their per-recording asset caches.

A source that builds part of its scene on a worker (so starting a recording never stalls) overrides `IsReady()` and returns false until it has caught up with the scene at the start. The recording's first frame waits for every source, up to `MaxStartWait` (2 s), so time 0 already shows the whole scene. Frames captured meanwhile are not written, and their events go into the first frame.

`SceneReplaySource` records an entity scene with no game code:

| Scene content | Recorded as |
| --- | --- |
| Each `MeshRenderer` part | A `mesh` node: world pose, assets [mesh, material], `castShadows` |
| `Light` | A `light` node |
| `ParticleEmitter` | An `emitter` node (the desc is an Effect asset) |
| The main camera | Node 1 (`fov`, `near`, `far`) |
| `AudioSystem` plays | `sound` events (`volume`, `pitch`, `positional`) |

More details:
- Node ids are `((entity + 1) << 16) | slot`.
- Materials are stored as a small JSON asset. Their textures are assets of the recording too.
- A material asset is its identity (name, textures, blend, alpha cutoff, sidedness, sampling) with the parameters it had when first recorded. Later changes to its colours and factors, such as lighting or hurt tints rewritten in place, become node properties over the same asset: `material.baseColor` (Vec4), `material.emissive` (Vec3), `material.metallic`, `material.roughness`, `material.occlusionStrength` and `material.normalScale`. They are written only where the material differs from what its asset stored (`ReplayAssets::RecordMaterialParameters`), so a part whose material changes every few seconds keeps one asset.
- Procedural meshes and textures are captured from the data they were registered with, through a `MeshLibrary` observer. Create the source before the game registers runtime content.
- `ReplayAnnotation{Kind, Props, Members}` adds an entity as a node of its own kind. Mesh parts below it, or listed in `Members`, get an `owner` prop pointing at that node.
- `ReplayIgnore` leaves out an entity and its descendants.
- First-person overlay parts are skipped by default (`SkipOverlay`).

## File format (`.swrp`)

The file starts with the header `"SWRP"`, a u32 version and a metadata string. Chunks follow, each as `[u8 type][u32 size][payload]`:

| Type | Chunk |
| --- | --- |
| 1 | New names |
| 2 | Asset |
| 3 | Keyframe (every node) |
| 4 | Delta |
| 5 | Index |

- A delta lists the added and changed nodes with a field mask (parent, kind, visible, position, rotation, scale, assets, props). Its props hold only the entries that changed or were removed. It also lists the removed node ids and the events.
- Integers are varints.
- The writer streams from its own thread.
- `Stop` writes an index of frame offsets and keyframes, then a footer.
- A file without a footer, such as one from a crash, is recovered by scanning its chunks (`WasRecovered`).
- Seeking jumps to the nearest keyframe at or before the target and applies deltas from there.

## Playback

```cpp
Swim::Replay::ReplayPlayer player;
player.Open("match.swrp");
player.GetProject().Load("match.project.json"); // Optional saved edits.
Engine::SceneReplayPresenter presenter({ .Scene = &replayScene, .Render = render, .Player = &player,
	.Cameras = &cameras, .Audio = &audio, .Commands = &commands });
presenter.RegisterKind("terrain", terrainPresenter); // Game kinds.
// Each frame:
player.Update(dt);
player.Present(presenter);
```

`ReplayPlayer` does the following:
- **Evaluation:** it interpolates between the two recorded frames around the time. Transforms blend, as do float and vector props.
- **Edits:** it applies the project's edits.
- **Camera:** it evaluates the active camera.
- **Events:** events fire only while rolling forward. Seeks don't fire them.
- **Presenting:** `Present` calls `OnAdd`, `OnUpdate` or `OnRemove` only for nodes that changed. It then calls `OnEvent`, `OnCamera`, and `OnEnvironment` when the environment changed.
- **Transport:** `Play`, `Pause`, `SetSpeed` (±64), `Seek`, `Step(frames)`.
- **Peek:** `Peek(time)` returns the view at another time (camera, nodes, environment, no events) and leaves the transport, the presented view and the frame cache as they were. Previews, contact sheets and trajectories use it.
- **Safe cameras:** the evaluated camera is always finite. A non-finite pose (a NaN key, a degenerate path) falls back to the recorded camera, or to the last good pose. The fov is clamped to 1..170 and focus and aperture to 0 or more. Paths evaluate finitely when they are empty, have one point, have duplicate points or zero-length segments, or contain a NaN point, and the arc-length table rebuilds itself whenever `Kind`, `Closed` or `Points` change. Shots, cuts, jumps, markers and track keys refuse non-finite times.

`SceneReplayPresenter` turns nodes back into entities:

| Node | Becomes |
| --- | --- |
| `mesh` | A `MeshRenderer` |
| `light` | A `Light` |
| `emitter` | A `ParticleEmitter` |

- Sounds play through the `AudioSystem`.
- The presenter drives the main camera, including depth of field when the camera has an aperture.
- **Camera cuts:** the first pose after `Clear` (a seek, a clip cut), a change of shot or rig, and a jump of more than `CutDistance` metres or `CutDegrees` degrees in one frame request a camera cut. The renderer then drops its histories and snaps exposure to the new view. Without it, auto-exposure adapts from the old view and a dim shot after a bright one shows nearly black for most of a second. If late entities appear within 60 updates of a cut, the exposure snaps once more. `GetStats().CameraCuts` counts the requests. A host that moves the camera itself must call `CameraSystem::RequestCameraCut` on its own cuts.
- Environment values set console variables of the same name.
- Cached meshes and textures are registered as `Replay/mesh/<hash>` and `Replay/texture/<hash>`.
- Key-only meshes use `MeshLibrary::Find`, then `Load`. Key-only materials use `MaterialLibrary::FindByName`.
- `ResolveMesh` and `ResolveMaterial` let the game resolve its own keys first.
- `Clear()` restores the camera, depth of field, console variables and post-processing.
- `ReleaseAssets()` (also run by the destructor) clears, then unregisters the meshes and textures the presenter registered and releases the materials it created. Call it when a replay session ends, so repeated sessions don't fill the bindless table.
- Environment keys named `post.exposure`, `post.ev100`, `grade.temperature`, `grade.tint`, `grade.contrast`, `grade.saturation`, `grade.slope`, `grade.offset`, `grade.power` and `bloom.intensity` drive `RenderSettings::Post` directly. They apply on top of the settings found before the first such key, and those settings come back when no such key is left. Other names still set console variables.
- The game's camera controller must leave the camera alone while a replay is presented.

## Project (edits)

`ReplayProject` is the editable layer beside a recording. It is saved as readable JSON (`"format": "swim-replay-project"`), and all times are timeline seconds.

- **Eases:** every keyed track (node edits, cameras, paths, time scale, lighting, sequence effects and grade) takes the same eases: `step`, `linear`, `smooth`, `in`, `out`, `spline` (Catmull-Rom through the neighbours; rotations slerp), `bezier` (key handles), and the standard families `sine`, `quad`, `cubic`, `quart`, `quint`, `expo`, `circ` and `back`, each as `_in`, `_out` or `_in_out` (for example `cubic_in_out`, `expo_out`, `back_out`). All hit 0 and 1 exactly at the ends; all but `back` stay within 0..1 and never turn back. `back` overshoots by the key's `Overshoot` (default 1.70158, about 10%; `back_in_out` uses 1.525 times it on each half), saved as `overshoot` in JSON and set by the `overshoot` tool argument beside `ease`. In code: `EaseSpec{ ease, overshoot }`, `Track::Set(time, value, spec)`, `ApplyEase(ease, t, overshoot)`.
- **Spatial tangents (Vec3 tracks):** a key can carry `SpatialIn` and `SpatialOut` offsets (optional, relative to the key). This key's out and the next key's in make the path between them a cubic Bezier, travelled at constant speed so the ease only sets the timing (like motion paths with spatial handles). A segment with neither keeps its straight or spline shape, so older projects play back unchanged. `AutoSpatialTangents(track, index)` gives smooth starting handles (Catmull-Rom through the neighbours); `SamplePath(track, perSegment)` returns path points for drawing; `SpatialPathPoint(a, b, fraction)` evaluates one segment. Saved as `sin` and `sout` (arrays of 3) in JSON only when set.
- **Node edits:** each is keyed on its own track with an ease. Edit types:
  - Visibility: applies from its key onward.
  - Transform: offset or override.
  - Asset swaps (by kind and key).
  - Props.
- **Added nodes:** their ids have the high bit set. They can be attached to a recorded node.
- **Cameras:** named rigs with keyed position, rotation, look-at (a point or a node plus an offset), relative-to node, fov, roll, focus distance, aperture and focus node.
  - **Path:** a rig with `Path` moves along that path by its `Progress` track (arc-length 0..1; key eases shape the speed). With `RelativeTo` the path is in the node's frame; `FollowRotation = false` keeps only the node's position.
  - **Aim:** `auto` (look-at keys, then the node, then rotation keys), `rotation`, `point` (the `LookAt` track), `node`, `direction` (the `LookDirection` track, or the direction of travel when none is keyed) or `path` (a point moving along `LookPath` by `LookProgress`).
  - **Orbit:** with `OrbitNode` set or `OrbitCenter` keyed, the rig circles the centre (the node's world position plus `OrbitCenter`, or `OrbitCenter` in world space) at `OrbitRadius` (default 4) and `OrbitHeight` (default 1.5) above it. The angle is `OrbitAngle` degrees plus `OrbitSpeed` degrees per second, integrated from the speed track's first key (0 is the +Z side). Auto aim looks at the centre plus `LookAtOffset`.
  - **Follow:** `RelativeTo` plus `Position` as the offset, aimed at a node, is a follow camera. Smoothing makes it lag naturally.
  - **Handheld sway:** off by default (no amplitude). `SwayRotation` (degrees pitch, yaw, roll) and `SwayPosition` (metres, camera space) are keyed amplitudes of three octaves of seeded gradient noise at `SwayFrequency` Hz (default 0.5; the phase is the integral of the frequency, so keying it never jumps). `SwayReact` adds amplitude with the rig's own motion before damping: at 1, a degree per 90 degrees a second of turning and a centimetre per metre a second of travel. `SwaySeed` picks the noise. Sway is added after the damping, so it never feeds the springs, and it is a pure function of the timeline time: playing, seeking and scrubbing agree. With every amplitude zero the pose is untouched. It exists only in the replay camera, never in a live camera.
  - **Smoothing:** `PositionHalfLife` and `RotationHalfLife` (seconds, 0 = off) run critically damped springs on the camera position and on the point it looks at (look-at damping), for any rig. The spring is evaluated from the recording over the last six half-lives (at most 3 s), on a 1/60 s grid of unsmoothed samples that are cached per player and cleared by `Refresh`. Playing, seeking and scrubbing therefore give the same picture.
- **Paths:** named splines (`ReplayPath.h`): `linear`, `catmull_rom`, `centripetal` (no cusps or self-loops on uneven spacing) and `bezier` (per-point in/out tangent offsets, filled in automatically when none are given), open or closed. An arc-length table (64 samples per segment) makes `Sample(fraction)` move at constant speed.
- **Shots:** a camera over `[Start, End)`. The shot covering a time wins over cuts, and consecutive shots cut instantly. A shot may move along a path by itself from `ProgressFrom` to `ProgressTo` (eased); its rig, when given, supplies aim, fov and focus, and without one the camera looks along the path. `SetShot` trims or splits the shots it overlaps.
- **Cuts:** these pick the active rig outside shots. Before the first cut, or on an empty name, the recorded camera is used.
- **Jump keys:** forward playback reaching `From` teleports to `To` (cut a stretch out, or repeat one). Seeks ignore them. `ReplayPlayer::GetDiscontinuities()` counts seeks, steps and jumps, so anything following the timeline can resync.
- **Environment:** keyed values by name.
- **Markers:** a time, a name and a kind (`user`, `beat`, `downbeat`, `onset`, `section` or a game's own).
- **Time remap:** keys from timeline time to recording time, for slow motion, holds and reversing.
- **Time scale:** world speed over timeline time (1 = real time). `BakeTimeScale(recordingLength)` integrates it into the time remap, so eased keys give smooth ramps. Steps are at most 1/30 s, never straddle a key and use Simpson's rule, so step and linear keys bake exactly.
- **Music:** a file, the timeline time where it starts and a volume.
- **Undo and redo:** `Checkpoint()` before a change, then `Undo()` or `Redo()`, keeping 256 snapshots.

## Editing helpers

`ReplayEditing.h` builds common edits from those primitives:

- `CreateShot(project, ShotDesc)`: a shot from a preset, with its rig and path named `shot:<name>`. Presets:
  - `static`: a fixed camera looking at the target.
  - `orbit`: circles the target (`Radius`, `Height`, `StartAngle`, `Degrees`).
  - `dolly`: moves from `Radius` to `EndRadius` toward the target.
  - `follow`: rides at `Offset` in the target's frame, looking at it.
  - `flythrough`: flies along `Points`, looking where it goes.
  The target is a node (moving presets then ride in its frame, position only) or a world point.
- `CutsToBeats(project, BeatCutDesc)`: consecutive shots cut at every n-th time in a range, rotating through sources (shot names are copied as templates, other names are rigs). Shots inside the range are replaced and neighbours are trimmed.
- `CollectSnapTargets(project)`: markers, shot edges, cuts and jump keys, sorted.
- `AddLight(project, LightDesc)`: an added `light` node with type, colour, intensity, range, cones and shadows as props.
- `ApplyLightingPreset(project, name, time, ease)`: keys exposure and grading environment values for `neutral`, `golden_hour`, `night`, `noir`, `studio` or `neon`. Two presets at different times blend.
- `SyncRegion(project, RegionSyncDesc, recordingLength)`: retimes a song region so that chosen moments land on beats.
  - Over the timeline range `[From, To]` (where the music plays), the content currently shown between `From` and `ContentTo` plays instead.
  - The time scale there is replaced by a fitted curve that passes each anchor exactly: linear speed ramps when `Smooth`, otherwise constant speed between anchors.
  - Anchors are `Pairs` (beat time, event time). Without pairs, each of `Events` lands on the nearest of `Beats` within `MaxShift` of where an even retime would put it.
  - Anchors that need a speed outside `MinScale..MaxScale` are dropped. A region that cannot fit at all throws.
  - Before `From` nothing moves, which is exact when the keys there are step or linear. After `To` the old speed resumes.
  - Markers of `RetimeMarkerKind` move with their content. Shots and cuts keep their timeline times.
  - It bakes the remap and reports the anchors, the mean speeds and the largest miss.
- `SuggestTimeScale(TimeScaleSuggestDesc)`: time scale keys from the music for a range.
  - `calm`: the speed follows the onset energy, slower in quiet passages, with smooth keys about every two beats.
  - `punchy`: real time, with a slow-motion hit (down to `Low`, then up to `High` and back) on each section start and on the strongest fifth of onsets. Hits snap to beats and are at least four beats apart.

## Previews and drawing data

`ReplayPreview.h`:

- `PreviewRequest` holds a timeline time, a `CameraPose`, a size and an opaque string map of host options (for example `hud: off`).
- The host renders through a `PreviewRenderer`. That is a function taking the request and a reply, and it calls `reply(image, error)` once, now or on a later frame. Images are `Tooling::Image` (RGBA8, top row first).
- `RenderPreviews` issues requests one after another and collects the images.
- `SampleTimes(from, to, n)` returns the centres of n equal parts.
- `SampleCamera(player, from, to, n)` returns the evaluated camera at those times, using `Peek`.
- `MakeFrustum(pose, aspect, near, far)` returns the apex, the axes and the near and far corners.
- `SamplePathViz(path, samples, ticks)` returns the curve, the control points, absolute Bezier handles and equal arc-length ticks with directions.

`Tooling/ImageEncoding.h` provides:

- `EncodePng` and `WritePng`: RGBA8 with per-row filters and fixed-Huffman deflate.
- `EncodeBase64`.
- `ImageContent`: an MCP image content item.
- `TileImages`: contact sheets with aspect-kept cells.

A tool result object can carry extra MCP content items in `"$content"`. The server moves them into the result's `content` after the text and keeps them out of `structuredContent`.

## Sequences

`ReplaySequence.h` plays several recordings back to back.

- **Items:** each `SequenceItem` names a recording, an optional project and the item's own `In` and `Out` timeline times, plus `Enter`, the transition from the previous item:
  - `cut`: instant.
  - `crossfade`: the items overlap by `Duration`, limited to half of either item.
  - `fade`: out to `Color` over the first half, then in from it, with no overlap.
- **Timing:** `Layout(lengths)` places the items on the sequence timeline. `Sample(items, spans, time)` gives the primary item, the secondary item during a crossfade, both item times, the crossfade weight, and the fade colour and amount.
  - Effect transitions are centred on the cut, half of `Duration` before it and half after, with no overlap: `whip_pan` (motion blur at `Angle`, `Strength` pixels at 1080p, default 160), `zoom_blur` (radial, `Strength` 0..1, default 0.4) and `flash` (a quick rise into the cut and a longer decay, `Color`, default white). `dip` is another name for `fade`.
- **Audio clips:** `Audio` holds `AudioClip`s on the sequence timeline. File second `FileOffset` plays at sequence second `Start`, for `Length` seconds (below 0: to the end of the file), at `Gain`, with smooth `FadeIn` and `FadeOut`, unless `Muted`.
- **Effect tracks:** `Effects` keys screen effects by channel with eases: `blur`, `motion_blur`, `motion_angle`, `zoom_blur`, `zoom_x`, `zoom_y`, `exposure`, `flash`, `flash_color`, `fade`, `fade_color`, `vignette`, `letterbox`, `letterbox_aspect` and `chromatic`. `Evaluate(time)` gives an `EffectState`. `TransitionEffects` adds the effect transitions, and `CombineEffects` sums the two.
- **Colour grade:** grade channels on the same effect tracks: `lift`, `gamma`, `gain` (RGB) with `lift_master`, `gamma_master`, `gain_master`; `temperature` and `tint` (-100..100); `saturation` and `vibrance`; `contrast` around `pivot`; `shadow_tint`, `mid_tint`, `highlight_tint` (linear RGB added to each range); `shoulder` (highlight roll-off 0..1); `lut_blend` (mixes in the sequence's `Lut`, a `.cube` file relative to the sequence); `grain` and `sharpen` (0..1, subtle). `EffectState::Grade` is the evaluated `GradeState`, neutral when no grade key exists; the grain seed changes 24 times a sequence second, the same on every seek.
- **Screen-space FX:** `Fx` holds `FxEvent`s placed at sequence times (`ReplayFx.h`), each with a unique `Id`, at a world position (projected through each frame's camera) or a screen position (centre when neither), with a `Strength` and a `Duration`:
  - `shockwave`: a refraction ring growing to `Radius` (frame heights) with `Thickness`; strength falls by (1 - age)^`Falloff`.
  - `sparks`: additive streaks (`Count`, `Speed`, `Gravity`, `Direction`, `Spread`, `Width`, `ColorStart` to `ColorEnd`, each living up to `Duration`).
  - `impact`: a `Flash`, a chromatic pop (`Chromatic`), a field-of-view punch (`FovPunch` degrees, an under-damped spring at `FovFrequency` back to zero) and camera shake (damped two-octave noise, `Shake` degrees and `ShakePosition` metres at `ShakeFrequency` Hz).
  - **Clock:** `scene` (the default) ages the effect on the recording time of the item playing at its spawn, through that item's time remap (continued past the item's span), so a hit in slow motion plays out slowly; `edit` ages it in sequence seconds. Everything follows from the event and its age (sparks and shake are seeded), so a frame is the same however it is reached.
  - Presets (`FxPreset`): `impact_small` (a light hit and a few sparks), `impact_big` (hit, shockwave, sparks) and `kill` (the strongest).
- **Saving:** sequences save as JSON (`ToJson`, `Save`, `Load`), including audio clips, effect and grade tracks, the LUT path and the FX.
- **Undo and redo:** `Checkpoint()` before a change, then `Undo()` or `Redo()`; `Revert()` drops a change that failed half way. It keeps 256 snapshots.
- **Playback:** `SequencePlayer` owns one `ReplayPlayer` per item. Each opens on first use, through the root or an `Opener`, and keeps its player when items are reordered. With `SetBackgroundOpen(true)`, items open and seek to their in-point on worker threads: `Seek` and `Update` never wait, an item shows from the first `Update` after it is ready, and an item's `Out` stands in for its length until it is known. The `Opener` then runs on a worker thread with a copy of the item; `GetPlayer` still waits.
  - `Update(dt)` keeps the playing items at their item times. Small forward steps play through, so events fire, and anything else seeks.
  - `SequenceView` exposes the primary and secondary `ReplayPlayer` pointers, their indices, the weight and the fade. The host presents the primary player, presents the secondary one too during a crossfade, and blends or fades the output.
  - `SequenceView::Effects` is the evaluated `EffectState` (tracks, transitions and the fade). `Engine::ApplySequenceEffects(effects, settings, lut)` (`Runtime/SequenceEffects.h`) puts it into the frame's `RenderSettings`, where `RenderSettings::Effects`, `Grade` and the screen blur render it. `lut` comes from an `Engine::SequenceLut` (`Get(sequence.Lut)` loads the file once per path).
  - `SequenceView::Fx` is the live `FxState` (`SequencePlayer::SampleFx(time)` gives it at any time). `Engine::ApplySequenceFx(fx, settings)` puts the shockwaves and spark bursts into `RenderSettings::Fx` and adds the flash and chromatic pop to `Effects` (call it after `ApplySequenceEffects`). `Swim::Replay::ApplyCameraFx(fx, pose)` adds the shake and field-of-view punch to the replay camera pose before it is rendered.
  - **Preloading:** within `PreloadSeconds` (2 s) of the next cut, the next item's player is opened, paused and parked at its in point (`SequenceView::Next` and `NextIndex`), so the cut itself doesn't open a file. `Switches` counts primary changes, so the host can reset what it presented at a cut.
  - **Pre-roll:** `SetPreroll(seconds, fn)` calls `fn(next, item)` once as the parked next item comes within that many seconds (default 1) of its cut, and again after a seek. Warm its assets there (`ReplayAssetCache::Warm`, below), so the cut neither stalls nor pops in.
  - **Clock:** `GetClock()` gives the transport time, playing state, speed and discontinuities. `SetClock(fn)` makes the transport follow an external clock (the audio that is heard): while playing, an offset of at most `MaxClockOffset` (0.5 s) is pulled in at a rate of 10 per second.
- **Runtime audio:** `Runtime/TimelineAudio.h` plays the clips with `AudioSystem`. Call `Sync(sequencePlayer)` once a frame after `Update`.
  - Each clip starts at the exact file position for the timeline time, using the voice's start offset.
  - It follows play, pause, seeks and scrubbing (silent while paused; a seek restarts it at the new position) and applies gain and fades every frame.
  - A voice that drifts more than `ResyncSeconds` (0.08) from the timeline restarts at the right position. Drift is judged 0.3 s after a start, and at most once a second.
  - `GetClockTime()` is the timeline time being heard, from `AudioSystem::GetPlaybackSeconds` (the voice's position, published by the audio thread). Pass it to `SetClock` so picture and sound stay together for screen capture.
  - `GetStatus()` gives per-clip play state, file time, drift and restarts. `ProbeAudioDuration(path)` reads a file's length without decoding it.

## Edit projects

`EditProject.h` is a multi-track editor model on top of recordings: a project folder (`project.json`, `media/`, `assets/` for a `ReplayAssetStore`, `analysis/`) with a bin, sequences and one undo history.

- **Bin:** `BinItem`s (`rec-1`, `aud-2`, `lut-3`, `img-4`) with a path (copied into `media/` by `ImportMedia`) and a duration. A recording's cached assets go into the project's asset store.
- **Sequences:** tracks of four kinds: `video` (V1, V2...: later tracks sit higher), `audio` (A1...: volume, pan, mute, solo), `adjustment` (X1...: effects and grade over everything below) and `fx` (F1...: `FxEvent`s at sequence times). A sequence has a frame rate, a `TimelineGrid` (BPM, a bar line, beats per bar) and markers. A clip can be another sequence (`seq:<id>`, a nest).
- **Clips:** a stable `ClipId`, `Start`/`Duration` on the timeline, `SourceIn` and `Speed` (below 0 reverses, `Freeze` holds), a group, `Enter` (the transition from what shows before), its own `ReplayProject` (cameras, cuts, remap, node edits), `EffectTracks` and LUT, and gain and fades for audio. Keys inside a clip are in source seconds, so they stay on the content when the clip is cut, trimmed, slipped or moved.
- **Operations** (`EditOps.h`, each throws `EditError` and changes nothing on failure; `ApplyEdit` makes one undo step): insert, overwrite and ripple insert, razor (`SplitClip`, `SplitAt`), trim with or without ripple, move (with the group), copy and paste, duplicate, delete with ripple, slip, slide, speed, freeze, group, nest, tracks, markers, snapping (`SnapTime`: playhead, clip edges, markers, beats).
- **Audio analysis** (`EditAudio.h`): `AnalyzeWaveform` (multi-level peaks for drawing) and `AnalyzeRhythm` (tempo and a grid fitted to the kicks, beats, bars, band onsets low/mid/high/vocal, energy, and sections at bar resolution confirmed by onset returns, snapped to downbeats, each with a confidence). `AudioAnalyzer` runs it on a worker and publishes the waveform first. Results cache in `EditProject::Analyses` (saved under `analysis/`, outside undo). Only complete analyses are saved: a waveform-only one is dropped on reload, so it is requested again. Timeline helpers: `ActiveGrid`, `PromoteGrid`, `MarkersFromAnalysis`, `CutOnBeats`, `SnapCutsToBeats`, `RampsOnHits`, `FxOnHits`; `SetRhythm`, `SetDownbeat` and `TempoFromTaps` correct a grid by hand. `ClipPeaks` gives a clip bar's waveform over a visible timeline range at any zoom: min/max per bucket lined up on the clip's start, read through source in, speed and reverse from the coarsest level fine enough, scaled by the clip's gain and fades unless asked not to. `MeterLevels` gives mixer meters at a time from the same peaks (left/right per audio track through gain, fades, volume, pan, mute and solo, plus a Master sum), so they work paused and while scrubbing.
- **Thumbnails** (`EditThumbnails.h`): `Poster(source)` for bin recordings (a third of the way in by default) and `Strip(clip, from, to, cellSeconds)` for clip bars (cells on the clip's start, each the source frame under it, through the clip's own cameras and edits). Source times snap to `Step` (0.25 s) so zooming and scrolling reuse frames, and a clip without its own project shares the recording's frames. Misses queue newest first; `Update` loads saved ones (a few per call) and issues one render at a time through the host's `PreviewRenderer` (`ReplayOffscreenRenderer::MakePreviewRenderer` in the engine); requests nobody asked for again within `StaleUpdates` are dropped. Images are kept in memory up to `MemoryLimit` and saved under `thumbs/<source>/` with a stamp of the recording file, so a changed file starts over; `Invalidate` forgets a source.
- **Playback** (`EditPlayer.h`): `ResolveVideo` (headless: the top clip and its source time at a timeline time, nests resolved, adjustment clips layered) and `FlattenAudio` (audio tracks as `AudioClip`s for `TimelineAudio`). `EditPlayer` opens a player per recording clip when first needed, follows edits by the project's revision, plays crossfades, dips and effect transitions, preloads the next top clip at its in-point (`EditView::Next`) and samples FX through each clip's speed and remap. `SetPreroll(seconds, fn)` calls `fn(next, clip)` once as each next clip comes within that many seconds of its cut (warm its assets there). `EditPlayerDesc::BackgroundOpen` opens clips on worker threads the same way; an edit made while a clip opens is applied when it arrives.
- **Camera lint** (`EditCameraLint.h`): `LintCameras` samples every frame headless (`ResolveVideo` plus the clip's player `Peek`) and splits shots by clip and camera. Checks: `speed_floor` (below 30% of the shot's peak away from 2 frames at each end; travel or turn, whichever carries the move), `edge_speed` (the first or last frame below 45% of the peak: a shot never starts or ends from rest; into a whip, zoom blur or flash the last 3 frames may dip), `multi_move` (the acceleration changes sign more than once), `tracking` (look turn rate correlates above 0.7 with the subject's bearing over 1 s), `subject_invalid` (the subject node is missing, the host's `SubjectState` says it is out of play, or it moves more than 8 units in a frame), `empty_world` (the host's `WorldReady`), `cut_mismatch` (speed ratio over 2 or direction over 45 degrees at a cut no transition covers). The recorded camera gets only the subject and world checks unless `LintRecordedMotion`. Authoring helpers: `SingleMove` (one centripetal path through 3 to 6 points with one Bezier progress profile over the whole clip, slowest at the cuts at `minSpeed` of the peak) and `MatchCut` (the next clip's path leaves along the previous camera's end velocity, at its speed).
- **Validation** (`EditValidation.h`): `EditValidator::Validate` runs the camera lint and the sequence checks and returns `EditIssue`s coalesced into frame ranges, each with a severity and one line ("frames N-M (t a-b), clip X: check: text"). Sequence checks: `duplicate_events` (the same FX at the same time on a track, identical adjustment clips, doubled markers), `handles` (less than 0.5 s of source, or of the subject in play, beyond an in or out point), `fx_unreachable` (after the end, no clip under a scene-clock FX, a freeze frame, or a remap that holds still). Lint issues map to `pov_subject_gone` (the subject out of play) and `subject_invalid` (teleports). Results are kept per clip, its visible range and the clip before it, so after an edit only the touched clips are checked again.
- **Tools** (`EditTools.h`, `RegisterEditTools`): `project.*`, `bin.*`, `timeline.*` (`describe` gives a compact text dump, `validate` the issue list), `track.*`, `clip.*` (clips by `clip` id or by `track` and `time`), `marker.*`, `transition.set`, `remap.*`, `camera.*` (`key`, `cut`, `list`, `lint`, `single_move`, `match_cut`), `effect.*`, `grade.*`, `fx.*`, `audio.*` and `playback.*`. Every change is one undo step. When a change alters the issues, its result carries a one-line `validation` summary. Some names match the single-recording tools: give one set a `Prefix` when a host registers both.
- **Migration** (`EditMigration.h`): `ImportSequence` brings a `ReplaySequence` into an empty main sequence as one undo step: items on V1 back to back (crossfades start the next clip where the old layout overlapped it), audio on A1 (more tracks when clips overlap or pan differs), effects and the LUT as one adjustment clip on X1, FX on F1. Missing files are skipped with warnings, and sequence files still load as before.

## Music

`ReplayAudio.h` analyses mono samples:

- `ComputePeaks`: min/max per bucket for drawing a waveform.
- `DetectOnsets`: log-magnitude spectral flux (FFT 1024, hop 512) with adaptive peak picking.
- `EstimateBeats`: a constant-tempo grid. Autocorrelation of the onset envelope, weighted toward 120 BPM against octave errors, then the best phase and the downbeat phase.
- `DetectSections`: boundaries from checkerboard novelty on beat-synchronous band energies, at least `minSectionSeconds` apart.
- `Snap(time, targets, tolerance)`.

`Runtime/ReplayMusic.h` is the engine side:

- `DecodeAudioFile(path)` decodes wav, flac, mp3 and ogg to mono (nothing when the engine is built without audio). Test builds compile miniaudio for decoding only (`SWIM_AUDIO_DECODE_MINIAUDIO`, with no playback backend), and an mp3 fixture is decoded and beat-tracked in the tests.
- `ReplayMusic::Sync(player)`, once a frame after `Update`, plays the project's music at `timeline time - Offset` with the player's speed as pitch. Seeks, steps and jumps restart it at the new position. It is silent while paused, before the offset, past the end and at speeds outside (0, 4]. With the player at 1x the output is in sync for screen capture.
- `Load(path)` decodes once per path for analysis.

## Tool server (MCP)

`ToolServer` speaks MCP's JSON-RPC: `initialize` (versions 2025-06-18, 2025-03-26 and 2024-11-05, capabilities `{ tools: {} }`), `ping`, `tools/list` and `tools/call`.

- Tools are `{name, description, inputSchema, handler}`. The `Schema::` helpers build the JSON Schema.
- A handler error becomes a result with `isError`. An unknown tool is error -32602.
- A tool whose result is ready only later (for example a frame capture) sets `AsyncHandler` instead of `Handler`. It calls `reply(json)` or `fail(text)` exactly once, on the main thread, during the call or from a later frame. Transports wait up to their request timeout. `Call` and `Handle` cannot wait, so an asynchronous tool that has not replied yet gives an error there.
- Transports call `Enqueue` from any thread. The game calls `Pump()` once a frame, so handlers always run on the main thread.

`RegisterReplayTools(server, player, desc)` adds these tools, each with an optional name prefix:

| Group | Tools |
| --- | --- |
| Transport | `status`, `open`, `play`, `pause`, `seek`, `step`, `speed` |
| Nodes | `nodes.list` (kind, near and radius, paging), `nodes.get`, `nodes.path` |
| Edits | `edit.visible`, `edit.transform`, `edit.asset`, `edit.prop`, `edit.clear`, `edit.delete_key`, `node.add`, `node.remove` |
| Cameras | `camera.key`, `camera.delete_key`, `camera.remove`, `camera.list`, `camera.cut` |
| Environment | `env.set`, `env.get` |
| Markers | `marker.add` (with kind), `marker.remove` (by name, kind and range, or nearest), `marker.list` |
| Time | `time.remap`, `time.scale` (keys, then rebakes the remap; eased keys are speed ramps, for example `[[t, 0.25], [t + beat, 1]]` with `smooth`) |
| Paths | `path.set`, `path.get` (with a polyline), `path.list`, `path.remove`, `path.sample` |
| Camera moves | `camera.path` (path, progress keys, relative-to, follow rotation), `camera.aim` |
| Camera rigs | `camera.orbit` (node or centre; radius, height, angle and speed keys), `camera.follow` (node, offset, look-at, half-lives), `camera.damping` (half-lives on any rig), `camera.spline` (positions at times with per-key eases; builds the path and progress keys) |
| Shots | `shot.create` (static, orbit, dolly, follow and flythrough presets), `shot.set`, `shot.remove`, `shot.list` |
| Jumps | `jump.add` (times or marker names), `jump.remove`, `jump.list` |
| Music | `music.set`, `music.analyze` (writes beat, downbeat, section and optionally onset markers), `music.peaks`, `music.sync_region` (pairs or auto-matched markers; smooth or constant), `music.suggest_timescale` (calm or punchy; applies unless `apply` is false) |
| Sync | `sync.cuts_to_beats`, `snap` |
| Lighting | `light.add`, `light.preset`, `grade.key` |
| Project | `project.get`, `project.set`, `project.save`, `project.load` |
| History | `undo`, `redo` |
| Previews | `preview.render` (time; the camera there or an explicit pose; size; options), `preview.contact_sheet` (a shot, a range or a path; frames, columns and cell size). Both are asynchronous, write a PNG and return its path, with the image inline unless `inline` is false |
| Drawing data | `viz.path`, `viz.camera` (pose and frustum), `viz.shot` (trajectory samples with frusta), `viz.keys` (a rig's keys in world space) |
| Sequences | `sequence.add`, `sequence.remove`, `sequence.move`, `sequence.set_transition` (with `strength` and `angle`), `sequence.set_item`, `sequence.list`, `sequence.seek`, `sequence.play`, `sequence.pause`, `sequence.status`, `sequence.save`, `sequence.load`, `sequence.undo`, `sequence.redo`, `sequence.focus` (only with `ReplayToolsDesc::Sequence`) |
| Audio | `audio.add`, `audio.set` (path, start, fileOffset, length, gain or gainDb, fades, muted), `audio.remove`, `audio.list`, `audio.status` |
| Effects | `effect.key` (one key or a list), `effect.delete_key`, `effect.clear` (a channel or all, in a range), `effect.preset` (`whip_pan`, `zoom_blur`, `flash`, `dip`, `swell`, `fade_in`, `fade_out`, `letterbox_in`, `letterbox_out`), `effect.list`, `effect.sample` (tracks plus transitions at times) |
| Sequence grade | `grade.keyframe` (any grade channels at a time, with an ease), `grade.preset` (`neutral`, `teal_orange`, `warm`, `cool`, `punchy`, `bleach`, `noir`, `filmic`, `dream`, scaled by `amount`; keys every grade channel but `lut_blend`, so looks blend), `grade.list`, `grade.clear` (a channel or all, in a range), `grade.load_lut` (path, `blend`; checked with `ReplayToolsDesc::CheckLut` when set) |
| Sequence FX | `fx.spawn` (`shockwave`, `sparks` or `impact` at `world` or `screen`, `time`, `clock`, `strength`, `duration`, `seed` and the kind's fields), `fx.preset` (`impact_small`, `impact_big`, `kill`; one undo step), `fx.list`, `fx.remove` (id, ids, or a range), `fx.sample` (the live state at a time) |
| Camera sway | `camera.sway` (rotation or amplitude, position, frequency, react, seed; keyed at `time` with an ease, otherwise set; `clear`) |

Every edit tool takes an undo checkpoint and refreshes the view. Sequence, audio and effect changes are each one step of the sequence's own history (`sequence.undo`), and a change that fails leaves nothing behind. `sequence.focus` points the replay tools (cameras, nodes, time, project) at one item's player and project, so each clip gets its own rigs and speed ramps; `main: true` points them back. The music tools decode through `ReplayToolsDesc::LoadMusic`; set it to a wrapper around `Engine::DecodeAudioFile`.

Other `ReplayToolsDesc` fields:

- `RenderPreview` renders the preview tools' frames. Previews never move the transport.
- `PreviewDirectory` is where unnamed PNGs go. The default is `Root/previews`, or the temp directory when there is no root.
- `Sequence` and `SequencePath` enable the sequence tools.
- `ProbeAudio` gives a file's length for `audio.list` (`Engine::ProbeAudioDuration` fits). `AudioStatus` gives `audio.status` its data (from `TimelineAudio::GetStatus`).

### Transports

**`HttpToolTransport`** is MCP "Streamable HTTP" on `127.0.0.1`, with one endpoint (`POST /mcp`):
- **Messages:** a JSON-RPC message goes in and an `application/json` response comes back. A notification gets 202. GET returns 405, because there is no SSE stream. `DELETE` ends the session.
- **Sessions:** `initialize` returns an `Mcp-Session-Id`. Later requests must send it: a missing id gets 400 and an unknown one gets 404.
- **Security:**
  - The socket binds to loopback only, and peers outside 127/8 are refused.
  - The Host header must be localhost.
  - An Origin header, when present, must be localhost; anything else gets 403, which blocks DNS rebinding.
  - `Authorization: Bearer <token>` is compared in constant time; a wrong or missing token gets 401. The token is random per start unless one is given.
- **Connection file:** `WriteConnectionFile(path)` writes the url, the token and the header for an agent's MCP configuration.

**`StdioToolTransport`** reads line-delimited JSON-RPC on stdin and writes to stdout, for a process the agent launches itself.

## Limitations

- **Skinned meshes** are recorded with their bind pose. Animated characters need a game source, for example an annotation plus a kind presenter, or bones as nodes.
- **Terrain** and other custom renderers need a game source too.
- **Emitter texture indices** are bindless indices from the recording run. They are only right when the same textures load in the same order.
- **Materials** are looked up by description (`GetOrCreate`). Runtime changes to a material set's parameters show up as `material.*` properties on its nodes; a change to its identity (textures, blend, sampling, name) makes a new material asset.
- **Particles** replay by emitter desc and seed, not per particle.
- **Sounds** start at their recorded time. Seeking doesn't resume voices midway.
- **Beat tracking** assumes a constant tempo. Songs with tempo changes get the dominant tempo.
- **Previews** need the host's `RenderPreview`. The engine has no built-in offscreen replay renderer.
- **Sequence transitions** are data. The host blends the two players' output, or fades it to the colour. Effect transitions and effect tracks render through `RenderSettings::Effects` once the host applies `SequenceView::Effects`.
- **Scene switches** at a cut are the host's: the engine preloads the next player, and the host swaps what it presents on `SequenceView::Switches`.
- **Audio sync** is as fine as the device reports the voice position (a few milliseconds). Speeds above 4x and reverse play are silent.
- **Previews** after `sequence.focus` still render the main player.
- **Sequence grade** is display-referred: it runs after tone mapping, so it can't recover highlight detail the tone map has clipped (the project-level `grade.key` grades before tone mapping). The LUT expects display-encoded input and output, is uploaded every frame it is used, and is at most 65 cubed.
- **Sequence FX** draw at most 8 shockwaves and 512 sparks (128 per burst) a frame. A world-positioned effect behind the camera is not drawn. Shake and field-of-view punch need the host to call `ApplyCameraFx`.
- **Sway react** measures the rig's motion from the recording before damping, like camera smoothing, and ignores node edits and added nodes.
- **Camera smoothing** reads the recording, not node edits or added nodes, for its history. Rotation smoothing aims through the smoothed look point, so a rig keyed only by rotation keeps its roll track and loses the roll in its rotation keys.

## Resource lifetime

- **Shared replay assets:** `Runtime/ReplayAssetCache.h` resolves meshes, textures, materials and particle descriptions once per content hash for any number of `SceneReplayPresenter`s (`SceneReplayPresenterDesc::Cache`). Presenters only hold entries: destroying or clearing one releases nothing another presenter may use; the owner calls `Trim(idleUpdates)` or `Release()`.
  - `Warm(player)` queues every asset of a player's view without creating entities. Stored bytes decode on a worker, and `Update()` (once a frame) registers them on the main thread until `SetWarmBudget(ms)` is spent. `GetPending`/`IsWarm` report progress, and `GetStats` reports register counts, update times and `OverBudgetFrames`.
  - With an asynchronous cache, `OnAdd` never waits: an entity whose mesh or material is not resident is created without parts and drawn once `presenter.Update()` sees them ready. `GetStats().NotReadyAtAdd` counts those. A pre-rolled cut keeps it at 0.
  - `SceneReplayPresenterDesc::AddBudgetMs` spreads entity creation: `OnAdd` only queues a node, and `Update` creates the queued ones nearest the camera first until the budget is spent (at least one per call). A seek or a cold open into a big scene then takes a few frames instead of stalling one. `GetStats().QueuedAdds` is what still waits, and a queued node takes its latest state when it is created.
  - `Update()` checks late entities on every call, so one appears on the first `Update` after its assets are ready.
  - A drawn entity never drops to nothing. When a change (props, visibility, new assets) needs a mesh or material that is not ready, the entity keeps its current parts and only its flags change, until the new parts are ready. `KeptWhileLoading` counts those changes. `DroppedParts` counts renderers replaced with fewer parts while visible and stays 0. At debug level 2 both log the node and the reason.
  - Material parameters: a node with `material.*` properties draws through a material of its own, made once from its asset's material and then updated in place as the properties change. There is no new asset, no cache entry and no load, so no late frame. `MaterialVariants` counts those nodes now and `MaterialUpdatesInPlace` counts the changes. The material is released when the node goes. Recordings made before this have a material asset per change and play as before. A new material over textures that are already ready is made in the lookup, without waiting a frame (`MaterialsMadeAtOnce`).
  - Decodes a presenter is waiting for go ahead of warmed ones (`Promoted` counts warmed jobs moved forward). `DescribePending()` lists every entry not ready yet, with what it is waiting for: the decode worker (and how many jobs are ahead), main-thread budget, or a material's textures. At debug level 2, `Update` logs each entry still pending after `StuckUpdates` (30).
  - Without a cache, a presenter keeps a private synchronous one that `ReleaseAssets` empties, as before.
- **Offscreen frames:** `Runtime/ReplayOffscreenRenderer.h` renders one replay frame (a recording, a clip's project, a source time, the project's camera or a given pose, a size) into pixels without touching the main view: one job at a time, one step per `Update` (open and seek, present into a private scene through its own presenter on the shared cache, wait for late assets, draw into an offscreen scene viewport, read back with a later frame). Opening the recording and seeking run on a worker thread, so no frame waits for them. The host can register presenters for its own kinds on the private presenter (`Configure`). It can also draw a world that is not scene nodes (terrain it streams itself) through `HostWorld`, called once the presenter holds the frame with the player, the private scene, the camera pose and the size: it adds scene viewport items, or returns false to wait while it prepares them. Scene viewports gained `RequestReadback`/`TakeReadback`: the copy rides along with a frame and is collected at the start of the next one, through the executor of the frame slot that recorded it, so nothing waits for the GPU on its own.
  - Lifetime: holding or using a material holds and uses the textures it samples, `Trim` never releases a texture a remaining material samples, and a library name two entries resolve to (the same bytes under two keys) is released with its last entry.
  - A material record names textures by the recording's asset ids, so its key and library name include the textures behind those ids: equal material bytes in two recordings never share a material that samples the wrong texture.
  - A texture found only by key (no stored bytes) that the host has not loaded yet is retried every `Update`; the materials made without it are patched when it appears. `GetStats` counts `UnresolvedTextures`, `MaterialsWithUnresolvedTexture`, `PatchedMaterials` and `KeptForMaterials`, and debug level 2 logs each texture not found and each material made without one.

- **GPU pools:** the runtime geometry heap holds 65536 meshes and 262144 submesh rows, the material table 8192 rows, and the bindless texture table 16384 elements (clamped to half the device's bindless limit). A full pool is never silent. The residency service warns once per pool (geometry, textures, bindless elements) with its name and how full it is, and counts `CapacityWaits` (uploads waiting at the last update) and `CapacityStalls`. Uploads of the full kind wait in order, and the other kind still goes ahead, so a full geometry heap never stops textures.
- `MeshLibrary` keeps a redirect when a name is registered again: old handles resolve to the new asset (`Resolve`), so components, UI images and caches holding the old handle don't fall back to white. The material library, viewports and the scene bridge resolve through it. Until the new asset is resident, `Resolve` returns the replaced one, so the object keeps drawing and never vanishes for a frame. The replaced asset switches out at the first flush after the new one is resident (`GetMeshReplacements` is bumped) and is released at the flush after that.
- `UnregisterTexture` frees a texture's bindless slot. Retired assets are destroyed once the GPU is done with them; `FrameRenderer::BeginFrame` collects freed bindless slots every frame.
- The `resource_stats` console command prints bindless slots in use, residency, geometry heap use, MeshLibrary meshes, textures, pending releases and redirects, and the material count. Use it to check that repeated replay sessions return to the same numbers.
