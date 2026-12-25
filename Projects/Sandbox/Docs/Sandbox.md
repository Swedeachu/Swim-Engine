# Sandbox

A playground for the renderer, the lighting, the physics and the interface, with a panel that reaches most of the engine's switches. `Scenes/Sandbox.swimscene` has everything that stands there: move it, or change its materials and lights, in the editor. `Scenes/ProfileTerrain.swimscene` is a plain field of blocks for measuring (`scripts/profiling/Invoke-EngineProfile.ps1` of the engine), made by `Source/Scenes/ProfileTerrain.cpp`.

The entity Director has the behaviour of the same name (`Source/Director.*`): it holds links to the sun, the camera, the ball shooter, the black hole and the views, and has the panel, the renderer's features and the commands. A command given before the scene is there waits for it.

## Commands

| Command | Effect |
| --- | --- |
| `sandbox.drop <n>` | Drop balls on the physics playground |
| `sandbox.rain 0\|1` | Start or stop ball rain |
| `sandbox.fire` | Fire a ball from the camera |
| `sandbox.view <0-9>` | Jump to a camera bookmark |
| `sandbox.sun <elevation> <azimuth>` | Move the sun |
| `sandbox.tab <0-2>` | Select a panel tab |
| `sandbox.clouds <coverage>` | Volumetric cloud coverage 0..1 (0 turns the feature off) |
| `sandbox.sunfx 0\|1` | Sun shafts and lens flare off or on |
| `sandbox.hud 0\|1` | Hide or show all sandbox UI: the HUD and every world panel and label (what C toggles) |

## What is there

- **Camera:** a rig with the fly controller (all states) and a separate ball shooter (Playing only). There are ten bookmarks: Overview, PBR gallery, Instance hall, Physics, Fountain, Sponza atrium, Sponza from above, Reflection lab, Chrome spheres and Black hole (keys 1–7 for the first seven, a panel dropdown, or `sandbox.view 0..9`).
- **Lighting:** a 130 m checker-textured ground with a collider covering all of it; a shadowed sun, spot and lantern; twelve orbiting coloured point lights in the instance hall.
- **Rendering playground:**
  - a 7×4 PBR gallery (metallic by roughness);
  - a 24×24 instance hall (576 objects);
  - glass panes (transparent);
  - emissive tori (bloom);
  - three GPU particle emitters (fountain, smoke, sparks);
  - six GPU-skinned tentacles.
- **Physics playground:** a box pyramid, a ramp with capsules, and spheres and cubes. You can drop balls, make them rain, fire them from the camera, or spawn shapes. Impacts are counted from collision callbacks.
- **World UI:** an interactive info panel in the world, and billboard labels (constant screen size) for each zone.
- **Control panel** (a screen canvas with tabs):
  - *Simulation:* play/pause/step/stop, time scale, camera bookmarks, physics actions, reset with a confirmation modal.
  - *Rendering:* every renderer switch; reflections (planar, SSR, SSR history, back-face thickness, probes and faces per frame, the reflection debug view, the lab floor); atmosphere (clouds, clouds in reflections and in the ambient, shafts, flare); sun, environment, debug view.
  - *Camera/Post:* the camera preset, field of view, depth of field, lens, sensor/film, exposure and bloom, white balance, contrast, saturation and tone mapper (the engine's Camera.md).
  - *Scene:* a filtered, virtualised entity list with details, focus and delete, and a spawn menu.

  The controls are bound both ways (`SandboxHud::SyncControls`): a console command or a preset that changes a value moves its control. The panel uses every widget kind: buttons, toggles, checkboxes, sliders with editable values, a radio group, dropdowns, a text field, a list view, a virtual list, a scroll area, a menu, tooltips and a modal.
- **Diagnostics overlay** (X): frame and GPU times, the costliest passes, scene counts (objects, lights, shadow views, emitters, skinned instances, entities) and residency.
- **Sponza and the light swarm:** behind the playgrounds (centered at z = −52, scaled to 30 m long) stands the Crytek Sponza, imported from the cooked model by `Engine::SpawnCookedModel` (`Source/Engine/Systems/Scene/ModelImporter/ModelImport.*`). The GPU scene draws one material per object, so the importer regroups the model's 103 primitives by material (25 meshes, node transforms baked in, vertices compacted, tangents generated when missing) and builds the materials from the cooked material instances (factors, alpha mask, double-sidedness, all five texture slots). The sandbox uses `Engine::FindCookedModel` to pick `Assets/Models/Sponza/sponza-ktx-draco.glb` (Draco-compressed meshes, KTX2/Basis ETC1S textures, about 9 MB), then `sponza-ktx.glb`, then a glTF Sponza. The cooker decodes the Draco meshes and transcodes the Basis textures into BC7 mip chains on first start (`CompileKtx2Texture`), so the runtime needs neither codec and the textures stay block-compressed on the GPU. Inside the atrium, 256 coloured point lights with glowing orbs roam randomly: one `LightSwarm` behaviour steers each toward a random target inside the atrium box at its own speed (simulation time, so they freeze while paused). Without a cooked Sponza (or without a renderer) the swarm still runs in the same box.
- **Shortcuts** (when the UI does not own the keyboard): C all UI on/off (panel, diagnostics, help bar, world panels and labels), V the control panel only, X the diagnostics only, P pause/resume, N step, 1–7 views, F fire (hold to repeat) along the camera's view direction. The mouse wheel zooms the view in and out (eased, 0.6× to 8×) and the middle button eases back to the default zoom; with the right button held the wheel sets the fly speed instead. The mouse never fires: the left button belongs to the UI and, outside it, drags the black hole (`Game::MouseDrag` over `Engine::ScenePicking`); the right one belongs to the fly camera. The grave/tilde key opens the runtime console (the engine's Camera.md).
- **Look:** clear midday (the scene's Sky and Look): a deep blue zenith, a lighter blue horizon and a blue void below it (`RenderSettings::SkyBackgroundGround`), a high (62°) soft white sun, the hue-preserving PBR Neutral tone mapper (automatic exposure +2.9 EV, saturation 1.39, bloom 0.056, no tint; sun azimuth 35°, environment intensity 1.1) and a light horizon-blue haze. The sky is kept moderately bright because the tone curve desaturates whatever sits far above the exposure the floor sets. Reflections are a hierarchy (planar captures for the mirror cube and chrome spheres, SSR, then local probes, then the environment with clouds, the engine's Reflections.md); the old floor-coloured environment ground is gone. Screen-space reflections are on by default as a checkerboard (every pixel traced every second frame; 70 m rays, 10 cm thickness, reflections of reflections through TAA history at reflective hits only), and the sun's cascades are 4096 texels in an 8192 atlas (4 cm texels out to 70 m instead of 8 cm). `sandbox.ssr 0|1`, `sandbox.ssrhalf 0|1`, `sandbox.ssrhistory 0|1`, `sandbox.ssrbackfaces 0|1`, `sandbox.probes 0|1`, `sandbox.planar 0|1`, `sandbox.reflectdebug 0|1|2`, `sandbox.labfloor 0..3`, `sandbox.cloudenv 0|1`, `sandbox.cloudambient 0|1`, `sandbox.fog 0|1`, `sandbox.exposure 0|1` (manual / automatic), `sandbox.camera 0..5` and `sandbox.dof <f-number> [focus m]` set them from the command line or the console.
- **Atmosphere** (`Director::AddAtmosphereFeatures`, render features): volumetric trade-wind cumulus (coverage 0.5, 420–1250 m, drifting with a 10.4 × 4.0 m/s wind), sun shafts and a lens flare. The Rendering tab toggles each and sets cloud coverage and shaft/flare intensity; `sandbox.clouds` and `sandbox.sunfx` do the same from the command line.
- **Reflection lab** (bookmark 8, the entities under Reflection lab): the reflection regression cases side by side on a floor pad whose look `sandbox.labfloor` switches (checker, green, animated rainbow, removed): two chrome spheres 1 cm apart, a chrome sphere 5 mm above the floor, a mirror cube with coloured balls beside it (a planar reflector), two more polished chrome spheres (every chrome sphere also has a planar sphere cap), a chrome sphere and a block orbiting in opposite directions, a striped column behind the lab camera and an area probe.
- **Black hole** (bookmark 9, the entity Black hole): a black sphere (R_s = 0.6 m) whose `BlackHole` behaviour feeds the `GravitationalLensing` render feature, a spinning, tilted accretion disk (a procedural annulus from 3 R_s with a procedural black-body emissive texture) and a `MouseDrag`: press the left mouse button on its shadow and drag it on a camera-facing plane.
- **Colliders** are sized in the entity's local space and follow its Transform scale, like the mesh (`AddSphereBody` radius 0.5 and `AddBoxBody` half extents 0.5 for the unit builtin meshes).
