# Swim Engine

Swim Engine is built on **EnTT**, a custom **Scene System**, a first-party cross-platform **Platform/Input foundation**, and a modern GPU-driven **Vulkan** renderer behind an explicit RHI: RenderGraph, GPU scene and visibility, clustered Forward+, shadows, image-based lighting, post, TAA, screen-space effects, GPU particles, GPU skinning and retained UI. The runtime is described in [Engine runtime](docs/EngineRuntime.md), the editor in [Swim Editor](docs/Editor.md).
The project is my life's work, nearly all knowledge in engineering I have goes into this in one way or another.
<br>
<br>
<img width="1260" height="583" alt="image" src="https://github.com/user-attachments/assets/b4a0f02d-65f6-4f38-b40c-8fc865500420" />

---

## Building

Clone, run `scripts\build-windows-clean` (or `./scripts/build-linux-clean.sh`), done. Every dependency is pinned and fetched by CMake: the libraries, the Slang compiler, DXC for Direct3D 12 shaders, and FFmpeg for video export. Nothing else has to be installed beyond Visual Studio 2022 (Desktop development with C++) and Git.

The first build on a machine also compiles FFmpeg once (static, LGPL, about 10-20 minutes on Windows inside a private pinned MSYS2). It is kept in a per-user cache (`%USERPROFILE%\.swim-engine\deps`, or `~/.cache/swim-engine/deps`) that clean builds do not remove, so later builds reuse it. See `docs/ThirdParty-FFmpeg.md`; `-DSWIM_FFMPEG_AUTO_BUILD=OFF` skips it (video export then uses Media Foundation and PNG sequences).

Optional engine modules are CMake options, on in the engine's own build and off for an application that embeds the engine unless it turns them on before `add_subdirectory`: `SWIM_WITH_REPLAY_EDITOR`, `SWIM_WITH_VIDEO_EXPORT` (FFmpeg), `SWIM_WITH_SHADER_LAB`, `SWIM_WITH_TOOL_TRANSPORT` (sockets), and the physics backends `SWIM_ENABLE_JOLT_BACKEND` / `SWIM_ENABLE_PHYSX_BACKEND`. `SWIM_SHIPPING` builds for players: no development paths, assets beside the executable, runtime shaders (SPIR-V and DXIL) embedded in the engine, and the pinned compiler in `ShaderCompiler/` for the shader lab.

CMake is the only build-system source of truth. The repository does not commit generated Visual Studio projects or third-party source/binary trees. Dependencies are pinned and resolved with CPM.cmake. Downloaded dependency sources are shared across presets in `.cache/cpm`, while per-configuration build state remains under `build/<preset>`.

### Prerequisites

- CMake 3.25 or newer.
- Visual Studio 2022 with the Desktop development with C++ workload for the full Windows runtime.
- Git and Python 3. Python is used by PhysX's upstream project bootstrap and the repository scripts.
- Ninja is optional on Windows: the build scripts discover Ninja from PATH or the Visual Studio CMake tools install and fall back to the Visual Studio generator when necessary.
- A Vulkan 1.3 driver with bindless descriptor support. The Vulkan SDK is only needed for its validation layers; without them Debug builds warn and run without validation. First-party shaders are Slang; CMake downloads a pinned `slangc` SDK automatically, and the RHI pins its own Vulkan headers.
- On Linux, a C++20 compiler plus Ninja builds the full runtime, the tools and the tests. Configure with `-DSWIM_BUILD_ENGINE=OFF` for a foundation-only build without the executable.

SDL3 is fetched and built by CMake as a pinned CPM dependency; no system-installed SDL3 is required. `Source/Engine/Platform` owns SDL3 usage; consuming executables link SDL3 privately, and public engine headers remain SDL-free.

### Visual Studio solution

Generate a normal Visual Studio 2022 solution with:

```powershell
cmake --preset windows-vs
```

Then open `build/windows-vs/SwimEngine.sln`. The solution is generated from the same `CMakeLists.txt` used by every other workflow. Solution Explorer mirrors the physical `Source/...` tree inside each project, and adding/removing/renaming C/C++ or shader files under `Source/Engine`, `Source/Editor`, or `Source/Shaders` is picked up by the explicit CMake configure performed at the start of every supported clean/soft build.

**The IDE never regenerates the project itself.** `CMAKE_SUPPRESS_REGENERATION` is forced on for the Visual Studio generator as well as Ninja. Without it CMake attaches a stamp-check custom build to *every* project, and because MSBuild builds projects in parallel, a stale stamp starts one concurrent CMake configure per project against the same build tree — which corrupts generated files and races on the shared dependency caches (typically surfacing as `could not lock config file .git/config`, then a cascade of `MSB8066` and a `LNK1181` for a library that was never produced).

So after editing any `CMakeLists.txt` or `cmake/*.cmake`, re-run a build script or `cmake --preset windows-vs` before building in the IDE. Both build scripts refresh the solution on every run, so the normal loop already does this for you.

The generated solution is intentionally organized instead of exposing every CMake target at the root:

```text
SwimEditor                 # the editor: the program to start
SwimPlayer                 # what an exported game without C++ runs
Engine/
  SwimEngineRuntime        # the engine, a static library
Tests/
  SwimTests                # the entire runnable test corpus, one program
  Header Boundary/         # per-module public-header compile gates
Tools/
  SwimAssetCompiler        # asset compiler module library
  SwimAssetCooker          # the same module's command-line front end
Examples/
  SwimHelloWindow
  SwimHeadlessPlatform
Third Party/
  SDL3/
  Draco/
  WebP/
  PhysX/
CMake/
  ALL_BUILD, ZERO_CHECK, INSTALL, ...
```

Engine sources compile into the library `SwimEngineRuntime`, which the editor, the player and the tools link. Games are projects with a build and a solution of their own ([Editor](docs/Editor.md)); source filters mirror the directories on disk. Tests and examples compile the source lists they need and link their private SDK dependencies. Each final binary gets each source once, including the asset-compiler ownership case documented in [Visual Studio project structure](docs/VisualStudioProjectStructure.md). All runnable tests live in `SwimTests`. Tools, examples, public-header compile gates, and third-party dependencies remain separate targets grouped by purpose.

Build either configuration from the terminal with:

```powershell
cmake --build --preset windows-vs
# or, for the legacy Debug + PhysX Checked configuration:
cmake --build --preset windows-vs-debug
```

The program to start is `Swim Editor.exe`: its launcher opens the projects in `Projects/`.

### Clean and soft terminal builds

A **clean build** is a full repository-local generated-state reset. It removes both Windows (or both Linux) configuration trees, the shared `build/.px` PhysX worktree/legacy junction, and the complete `.cache` dependency cache (not the per-user FFmpeg cache) before configuring with dependency fetching enabled. The scripts verify those paths are actually gone before the first dependency is pulled. On Windows a clean build also regenerates `build/windows-vs/SwimEngine.sln` every time, even when Ninja is used for the actual compile, and verifies that the expected organized solution folders were emitted. Use a clean build when bootstrapping a checkout, intentionally refreshing every pinned dependency, or recovering from dependency/build corruption; ordinary C++/CMake iteration should use the soft build.

```powershell
# Windows Release / Debug
scripts\build-windows-clean.ps1
scripts\build-windows-clean.ps1 -Debug
```

```bash
# Linux Release / Debug builds
./scripts/build-linux-clean.sh
./scripts/build-linux-clean.sh --debug
```

A **soft build** reconfigures with `FETCHCONTENT_FULLY_DISCONNECTED=ON` and reuses the existing `.cache/cpm` dependency sources. On Windows it also refreshes and validates the organized `build/windows-vs/SwimEngine.sln` from the same disconnected cache before running the fast Ninja/MSVC build, so Visual Studio stays synchronized with source files, target membership, and solution-folder changes during normal iteration. It will fail rather than downloading a missing dependency, which keeps normal iteration deterministic and fast.

```powershell
# Windows Release / Debug
scripts\build-windows-soft.ps1
scripts\build-windows-soft.ps1 -Debug
```

```bash
# Linux Release / Debug builds
./scripts/build-linux-soft.sh
./scripts/build-linux-soft.sh --debug
```

For one-click use from Windows Explorer, matching `.bat` launchers are provided for all four workflows:

```text
scripts\build-windows-clean.bat
scripts\build-windows-soft.bat
scripts\build-linux-clean.bat
scripts\build-linux-soft.bat
```

The Windows launchers invoke the PowerShell scripts directly. The Linux launchers invoke the Bash scripts through WSL. All four preserve the underlying build exit code and always pause before closing so success or failure output remains visible. Any normal script arguments can still be appended when launching from a terminal, such as `build-windows-clean.bat -Debug` or `build-linux-clean.bat --debug`.

`build-windows.ps1` remains as a compatibility alias for the Windows soft-build path. The Windows scripts do not require a Developer Command Prompt: they discover standalone or Visual Studio-bundled CMake, locate Visual Studio 2022/Build Tools, import the x64 MSVC environment when using Ninja, discover Visual Studio's bundled Ninja even when it is not on `PATH`, and fall back to the Visual Studio generator if Ninja is unavailable. The helper intentionally uses `DebugBuild` internally rather than PowerShell's reserved/common `Debug` parameter name, while the public scripts retain the convenient `-Debug` switch. A normal Explorer double-click is therefore sufficient once Visual Studio 2022/Build Tools with Desktop development with C++ is installed. Both Windows clean and soft launchers leave `build/windows-vs/SwimEngine.sln` synchronized with the current CMake project. Clean recreates it after a full dependency reset; soft refreshes it offline from the existing validated cache before completing the requested Debug/Release Ninja build.

`scripts\count-lines-of-code.bat` (or `count-lines-of-code.ps1`) reports Swim Engine's size. It prints files, code, comment and blank lines by area, by engine module, by file type, and the largest files. It skips build outputs, dependency caches and `Deprecated/`; pass `-IncludeDeprecated` to count that tree, or `-Top 25` to list more files.

### Testing

Every runnable test in the engine is compiled into a single program, `SwimTests`, and both the Windows and Linux clean/soft build scripts build and run the whole suite. There are no per-module test binaries to remember.

```powershell
build\windows-release\SwimTests.exe                  # run everything
build\windows-release\SwimTests.exe --list           # list case identifiers
build\windows-release\SwimTests.exe --filter=Physics # run one area
build\windows-release\SwimTests.exe --help           # every option
```

Cases are identified as `<suite>.<name>`, for example `Assets.AssetSystem.UnloadFailAndForgetTransitions`. Filters accept `*`/`?` globs, and a filter without wildcards also matches by dotted prefix, so `--filter=AssetCompiler` selects every case under every `AssetCompiler.*` suite. Other options include `--exclude`, `--list-suites`, `--repeat`, `--shuffle[=seed]`, `--stop-on-failure`, `--verbose`, and `--report=<path>` for JUnit XML. The process exits non-zero if any selected case fails, or if the filter selected nothing.

Adding coverage does not touch the build system. Test cases self-register, so a new `.cpp` under `Source/Tests/Suites/<group>/` is picked up by the next configure:

```cpp
#include "Engine/Assets/AssetSystem.h"
#include "Tests/Framework/Test.h"

SWIM_TEST("Assets.AssetSystem", "UnloadKeepsIdentity")
{
    Swim::Assets::AssetSystem assets;
    SWIM_REQUIRE(assets.Initialize());
    // SWIM_CHECK / SWIM_CHECK_EQUAL / SWIM_CHECK_NEAR / SWIM_CHECK_THROWS ...
    assets.Shutdown();
}
```

The group directory decides which configurations compile the suite: `Core`, `Memory`, `Jobs`, `IO`, `Input`, `Assets`, `Physics/Generic`, and `Scene/Headless` build everywhere, while `AssetCompiler`, `Scene/Ecs`, and `Physics/PhysX` build only where those dependency targets exist. A Linux foundation build therefore runs the portable suites and omits the renderer/PhysX ones.

Note that Swim defines `NDEBUG` in every configuration, including Debug, so `assert()` is a no-op throughout the project. Test code must use the `SWIM_CHECK*`/`SWIM_REQUIRE*` macros, which always evaluate and always report.

A handful of small `OBJECT` libraries under the `Tests/Header Boundary` solution folder stay separate from `SwimTests` on purpose: each compiles a public-header surface with only its declared include paths/dependencies, proving those headers are self-contained. The broad dependency environment of `SwimTests` cannot prove that isolation.

### C++ formatting

The root `.clang-format` uses Allman braces, tabs, and explicit braces around every `if`/`else` and loop body. Use clang-format **22 or newer**. The repository formatter also adds one blank line around control-flow blocks and just inside namespace, class, and union braces; struct braces stay tight. It adds a blank line after access labels and member function declarations in classes and structs, without spacing out fields.

For a repository-wide blank-line refresh that retains existing hand-laid-out expressions, run `python scripts/format-source.py --all --spacing-only`. Add `--check` to verify that spacing without editing files.

When Python and clang-format are available at configure time, CMake exposes `SwimFormat` and `SwimFormatCheck` under Tools. They operate on changed/new first-party C/C++ files relative to `HEAD`, including staged changes, and never run as part of a normal build:

```powershell
cmake --build build/windows-debug --target SwimFormat
cmake --build build/windows-debug --target SwimFormatCheck
```

For a commit-range review, configure `-DSWIM_FORMAT_BASE_REF=<base-revision>` or run `python scripts/format-source.py --base-ref HEAD~5 --check` directly. Omit `--check` to apply fixes. `--all` explicitly selects all maintained C/C++ source; dependencies and `Deprecated/` remain excluded. Review inserted braces, especially near macros/preprocessor branches. The formatter does not replace compilation or tests.

### RenderGraph

The modern `Swim::Render` graph compiles declared passes into a deterministic dependency DAG, validates initialization, culls unused work, tracks mip/layer states, synthesizes barriers and pools compatible transient resources. `RenderGraphExecutor` runs graphics/compute/transfer work on one graphics queue, retains resources through timeline completion, and records per-pass labels/timestamps. Graph-declared upload/readback buffers are suballocated from executor-owned staging arenas, and `RenderGraphTransfers.h` adds whole/partial buffer and texture upload/readback passes. Dedicated queue ownership transfers and async scheduling remain later work.

Above the graph, `Renderer/Resources` provides generational GPU handles and a timeline-retiring `GpuResourceRegistry`, `Renderer/Geometry` provides the paged `GeometryHeap` (variable ranges in large device-local pages, stable per-mesh metadata and submesh rows, graph-recorded uploads, explicit residency and deferred frees), and `Renderer/Residency` streams cooked `.sasset` meshes and textures into it and into `TextureResidency` through async IO, job-side decoding and a per-frame upload budget (`AssetResidencyService`). `BindlessResourceTable` keeps one shared bindless texture/sampler table with fallback elements and timeline-retired index reuse, and `GpuSamplerCache` deduplicates samplers; resident textures become bindless explicitly through the residency service. See [GPU resource residency](docs/GpuResidency.md).

`Renderer/GpuScene` is the persistent render-object database: stable `RenderObjectHandle` rows in std430 instance/transform buffers (shared with Slang through `Shaders/Slang/GpuScene/GpuSceneRecords.slang`), dirty-only batched uploads, previous transforms for motion vectors and timeline-retired row reuse. It does not depend on EnTT; `Scene/RenderExtraction/RenderExtractor` is the EnTT producer, turning `MeshRenderer` components and the scene's transform dirty list into render-object updates. Both are exercised at 100k objects. See [GPU Scene and render extraction](docs/GpuScene.md).

`Renderer/Visibility` turns GPU Scene rows into draws without a CPU round trip: one compute pass per view frustum-culls world bounding spheres, selects mesh LODs from projected error with per-row hysteresis, compacts visible submeshes into bounded (material bin × index page) bins and writes `DrawIndexedIndirectCommand`s plus per-bin counts for the new RHI `DrawIndexedIndirectCount`. Statistics are read back asynchronously, and `RunVisibilityReference` is the CPU definition the GPU is tested against. The modern renderer's depth is reverse-Z (`D32Float`, clear 0, `GreaterEqual`); `HzbBuilder` reduces it to a hierarchical-Z pyramid, and two-phase occlusion culling draws last frame's visible set early, then draws whatever the current frame's HZB reveals, so newly visible objects are never hidden. See [GPU visibility](docs/GpuVisibility.md).

`Renderer/Materials` holds material data: immutable `MaterialTemplate` parameter layouts, usually derived from a Slang struct's reflection, and mutable `MaterialInstance` records with typed setters and change versions. `Renderer/GpuMaterials/GpuMaterialTable` keeps those records on the GPU (row = a GPU Scene object's material index, dirty-only uploads, row 0 the default-material fallback), and `StandardPbr` / `StandardPbr.slang` shade the built-in glTF metallic-roughness material. See [Materials](docs/Materials.md). `Renderer/Environment` builds image-based lighting on the GPU (procedural sky or any source cube, GGX-prefiltered specular cube, SH irradiance, split-sum BRDF LUT) with CPU definitions of every pass, and a PBR image-regression gallery checks the result per pixel. See [Environment](docs/Environment.md). `Renderer/Lights` keeps punctual lights (directional, point, spot) in a persistent GPU buffer with dense per-type ranges and dirty-row uploads, plus the CPU light model that clustered lighting will be checked against. See [GPU lights](docs/Lights.md). `Renderer/ClusteredLighting` bins local lights into compact per-cluster lists on the GPU (screen tiles × logarithmic depth slices, deterministic count/scan/write passes, bounded overflow with counters and a debug heatmap), each pass mirrored by a CPU definition. See [Clustered lighting](docs/ClusteredLighting.md). `Renderer/ForwardPlus` draws GPU Scene objects GPU-driven from the visibility bins and shades them with the standard material, directional plus clustered lights and image-based lighting; alpha-blended materials are sorted back to front on the GPU and blended afterwards. See [Clustered Forward+](docs/ForwardPlus.md). `Renderer/Shadows` gives directional (stable, texel-snapped cascades), spot and point lights (six cube faces under a budget) shadows in one depth atlas: a stable, priority-ordered tile allocator with downgrade and eviction, GPU caster culling per shadow view, an alpha-tested caster variant, and PCF with normal-offset bias sampled by Forward+. See [Shadows](docs/Shadows.md). `Renderer/PostProcess` turns HDR scene color into display output on the GPU: a luminance histogram drives adaptive auto exposure (or manual EV100), a Karis-averaged bloom chain, color grading (white balance, contrast, ASC CDL, saturation), four tone mappers and sRGB, HDR10 (PQ) or scRGB output. See [Post-processing](docs/PostProcess.md). `Renderer/Temporal` adds temporal anti-aliasing: Forward+ renders with a Halton sub-pixel jitter and writes motion vectors, and a compute resolve reprojects the previous frame through them, clips it against the current neighborhood in YCoCg and blends. See [Temporal anti-aliasing](docs/TemporalAntiAliasing.md). `Renderer/ScreenSpace` adds ground-truth-based ambient occlusion, which darkens only the indirect light Forward+ writes to its own target, screen-space reflections that replace the specular image-based light where a mirror ray finds the scene on screen, and analytic exponential height fog with a sun lobe. See [Screen-space effects](docs/ScreenSpace.md). `Renderer/Particles` simulates, sorts and draws particles entirely on the GPU: a persistent pool with per-emitter free and draw lists, compute emission and simulation (gravity, drag, ground bounces), back-to-front sorting for alpha-blended emitters, and indirect billboard draws with size and color curves and bindless flipbooks. See [GPU particles](docs/Particles.md).

See [RenderGraph contracts and usage](docs/RenderGraph.md). Run the CPU tests with `SwimTests --filter=RenderGraph` and `SwimTests --filter=Render.`; opt-in Vulkan tests exercise offscreen → post → present, swapchain replacement, dependent compute and exact readback. These reference consumers use graph-generated synchronization. The engine runtime assembles all of these systems in `FrameRenderer` (see [Engine runtime](docs/EngineRuntime.md)).

### Vulkan RHI desktop validation

Build Debug `SwimTests` with `SWIM_ENABLE_VULKAN_RHI=ON` and `SWIM_BUILD_SHADER_COMPILER=ON` (both defaults). On a desktop with the required Vulkan feature baseline and validation layers, opt in to the forty-one native tests covering clear/transfer/presentation, triangle and texture readback, window/HDR lifecycle, timestamps, memory budgets, pipeline caches, upload/readback arenas, vertex/index/instance buffer drawing, push-constant updates, compute/storage-buffer readback, typed storage-image readback, entry-point descriptor readback, fixed descriptor-array readback, sampled integer/dimension readback, depth/comparison readback, RenderGraph rendering/compute/readback, graph-staged buffer/texture transfers, paged GeometryHeap uploads, TextureResidency mip-chain uploads, bindless texture/sampler indexing with timeline-safe element reuse, 100k-object GPU Scene dirty uploads probed by a compute shader, GPU visibility culling/LOD/binning drawn with `DrawIndexedIndirectCount`, two-phase reverse-Z HZB occlusion culling, metallic-roughness materials shaded from the GPU material table with bindless textures, GPU-built image-based lighting (procedural sky, prefiltered specular cube, SH irradiance, BRDF LUT) checked against its CPU definitions, the PBR image-regression gallery compared per pixel with its CPU reference, brute-force PBR shading over a 2,000-light GPU light buffer, GPU clustered light assignment (cluster bounds, compact lists, overflow statistics, heatmap and clustered shading) checked against its CPU reference, Clustered Forward+ (opaque and sorted transparent draws, object ids, motion vectors under jitter, normal, indirect-light, specular-reflectance and specular-IBL targets and a heatmap view) compared pixel by pixel with an exact CPU ray cast, clustered-lighting GPU timings at up to 32k lights, cascaded/spot/point shadows (the read-back depth atlas against CPU shadow maps, the shadowed image against the CPU reference, and atlas eviction), the post stack (histogram, adaptive exposure, bloom levels and sRGB/HDR10/scRGB output compared stage by stage with the CPU reference), temporal anti-aliasing (every resolved texel of jittered, moving HDR frames against the CPU reference over the GPU's own history), screen-space GTAO, reflections and height fog (raw and blurred occlusion, the reflection march and the composite, stage by stage against the CPU reference), GPU particles (every particle, counter, draw list and indirect argument over 30 frames against the CPU simulation, and the drawn billboards pixel by pixel), and GPU skinning with morph targets (every skinned vertex and its previous-frame position of animated characters against the CPU reference, settling and pose bounds):

```powershell
$env:SWIM_RUN_RHI_SMOKE = "1"
.\build\windows-debug\SwimTests.exe --filter=RHI.Vulkan.Smoke
Remove-Item Env:SWIM_RUN_RHI_SMOKE
```

```bash
SWIM_RUN_RHI_SMOKE=1 ./build/linux-debug/SwimTests --filter=RHI.Vulkan.Smoke
```

Without a GPU or window system (a container, CI), Mesa's lavapipe and SDL's offscreen video driver run every native case except the two window minimize/restore smokes. The synchronization and GPU-assisted profiles additionally need a Khronos validation layer 1.4.335 or newer on `VK_LAYER_PATH` (older distribution layers lack `VK_EXT_layer_settings`):

```bash
SDL_VIDEO_DRIVER=offscreen VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json \
SWIM_RUN_RHI_SMOKE=1 SWIM_RHI_VALIDATION=core ./build/linux-debug/SwimTests --filter=RHI.Vulkan.Smoke
```

The lifecycle test needs a window manager that supports minimize/restore. The timestamp test requires at least one timestamp-capable graphics/compute family, exercises eight reset/write/readback cycles on each supported queue role, and reports unsupported roles. Dedicated transfer-only families currently cannot provide the GPU query-reset lifecycle. Missing video/GPU support fails the opted-in cases; default tests include dispatch-capture and frame-lifecycle coverage without a GPU. Each smoke explicitly requires active validation and fails on unexpected warnings, errors, or dropped diagnostics, including resource/device/instance teardown. The only accepted warning is the exact reviewed GPU-AV startup advisory clamping `VkPhysicalDeviceDescriptorIndexingProperties::maxUpdateAfterBindDescriptorsInAllPools` to 4,194,304; its original warning severity/text and a separate advisory count remain in the report. Disabled instrumentation, feature adjustments, different limits, and all other warnings still fail. Debug regions and native object names are available to GPU tools when debug utils is supported. See [the architecture plan](docs/SwimEngineArchitectureImplementationPlan.md) for desktop evidence.

To request synchronization or GPU-assisted checks, use the existing smoke runner with a validation profile:

```powershell
$env:SWIM_RUN_RHI_SMOKE = "1"
$env:SWIM_RHI_VALIDATION = "sync" # core, sync, gpu, or all
.\build\windows-debug\SwimTests.exe --filter=RHI.Vulkan.Smoke
Remove-Item Env:SWIM_RHI_VALIDATION
Remove-Item Env:SWIM_RUN_RHI_SMOKE
```

```bash
SWIM_RUN_RHI_SMOKE=1 SWIM_RHI_VALIDATION=sync ./build/linux-debug/SwimTests --filter=RHI.Vulkan.Smoke
```

`core` is the default. `sync` adds synchronization and submit-time checks to core validation. `gpu` runs GPU-assisted validation as a separate pass with core checks off, as recommended by Khronos; `all` combines GPU-assisted and synchronization checks, also with core off. Always run `core` separately before `gpu`/`all`. Explicit checks require `VK_EXT_layer_settings` and a Khronos validation layer reporting API 1.4.335 or newer for synchronization; GPU-assisted validation requires 1.4.350 or newer so unsupported mesh/ray checks can be configured independently. GPU-assisted selection explicitly requires shader stores/atomics, shader integer widths, storage-buffer 8/16-bit access, scalar block layout, and the Vulkan memory model with device scope. Mesh/ray checks are disabled because those APIs are not enabled by Swim; normal core runs retain the existing device requirements. Missing support or an invalid profile fails the opted-in run.

On Windows, the wrapper builds the default suite, selects the newest available SDK layer from `VULKAN_SDK`, `C:\VulkanSDK`, or `.cache/vulkan-sdk/<version>/Bin`, and restores the caller's environment afterwards:

```powershell
scripts\run-debug-tests.bat -Validation core -VerboseCases -Report build\rhi-core.xml
scripts\run-debug-tests.bat -SkipBuild -Validation sync -VerboseCases -Report build\rhi-sync.xml
scripts\run-debug-tests.bat -SkipBuild -Validation gpu -VerboseCases -Report build\rhi-gpu.xml
scripts\run-debug-tests.bat -SkipBuild -Validation all -VerboseCases -Report build\rhi-all.xml
```

An existing `VK_LAYER_PATH` is respected. Pass `-VulkanSdkPath <SDK-root-or-x64-Bin>` to select a particular layer instead. The wrapper reports its version/path and rejects a discovered old SDK before launching advanced profiles. It performs no downloads, installation, or persistent environment changes. Install a current [LunarG Vulkan SDK](https://vulkan.lunarg.com/sdk/home) if needed; updating GPU drivers does not update the SDK's validation layer. The runtime also reports the detected layer version and settings support on setup failure.

Runtime callers set `GraphicsSystemDesc::Checks.Synchronization` and/or `GpuAssisted`. Explicit checks require validation/capture even with Default or IfAvailable mode; combining them with Disabled is invalid. `GetValidationConfiguration()` reports the backend's submitted configuration. External Vulkan Configurator/environment/file settings can override it, so keep acceptance runs free of conflicting overrides and inspect the diagnostics through teardown. The [architecture plan](docs/SwimEngineArchitectureImplementationPlan.md) records the remaining native validation gate. `SWIM_REQUIRE_HDR_SMOKE=1` separately requires HDR support in the HDR lifecycle test.

### Vulkan RHI vertex input

Set `GraphicsPipelineDesc::VertexBindings` and `VertexAttributes` to declare buffer slots, strides, vertex/instance rates and shader locations. Pipeline creation copies these spans. Bind `BufferUsage::Vertex` buffers with `BindVertexBuffer(slot, buffer, offset)` before drawing; empty layouts continue to support procedural shaders. The device reports layout limits through `GraphicsCapabilities::VertexInput`.

Attribute offsets, strides and bound offsets must satisfy component alignment, and attributes must fit a nonzero stride. Zero stride repeats one record. Direct draws validate vertex and instance byte ranges; indexed draws validate index bytes and instance ranges, while effective vertex indices remain the caller's responsibility. Keep buffers alive through GPU completion and issue explicit barriers. Shader locations and numeric types must match the declared attributes. See the explicit vertex-input checkpoint in [the architecture plan](docs/SwimEngineArchitectureImplementationPlan.md) for the complete contract and pending desktop validation.

### Vulkan RHI push constants

Global Slang `[[vk::push_constant]] ConstantBuffer<T>` blocks now convert through `BuildRhiShaderInterface` into reflected pipeline-layout ranges. After binding a graphics pipeline, call `CommandList::PushConstants(stages, offset, bytes)` using the reflected stage mask. Data is copied during recording; full or partial writes can occur inside or outside rendering. Writes need four-byte alignment and complete reflected stage coverage.

Initialize every reflected range byte before drawing, including padding. Values survive rendering-scope changes and pipeline switches with identical push-constant ranges. Binding an incompatible pipeline alone preserves them; a push under an incompatible layout requires full initialization of that layout before drawing. Pool reuse resets initialization. The current consumer supports vertex/fragment graphics stages and one global reflected block. See the push-constant checkpoint in [the architecture plan](docs/SwimEngineArchitectureImplementationPlan.md) for layout, lifetime and desktop-validation details.

### Development asset cooking

The Phase 4 development asset path treats loose `.gltf`/`.glb` files as authoring inputs and `.sasset` files as the runtime representation. With `SWIM_ENABLE_DEV_ASSET_AUTOCOOK=ON` (the development default), engine startup scans the platform asset root, skips current cooked roots, and recooks missing/stale/corrupt models through fastgltf -> source codecs (Draco/WebP/KTX2 as required) -> meshoptimizer -> the static-model `.sasset` compiler before loading the cooked dependency graph into `AssetSystem`.

Cooked files mirror the source tree under `Assets/Cooked`; dependency objects are content-validated files under `Assets/Cooked/.objects`. `Assets/Cooked/` is generated build output rather than authoring content, so it is Git-ignored: only the source tree under `Assets/` is committed, and any checkout regenerates the cooked graph on first run or with `SwimAssetCooker`. Local external glTF dependencies such as `.bin` files are part of the source fingerprint, so editing one invalidates the matching model even when the `.gltf` file itself did not change. PNG/JPEG/WebP are decoded and mip-generated on the compiler side; already-KTX2/Basis payloads are preserved through the current compiler boundary. Final platform-native/KTX2 compression policy is still in progress.

The asset compiler and the cooker are one module with two build outputs: `SwimAssetCompiler` is the library, and `SwimAssetCooker` is its command-line front end at `Source/Tools/AssetCompiler/Cli/AssetCookerMain.cpp`. The separate CMake target exists only because a static library cannot own a `main()`; there is one cook implementation, shared by the tool and by engine-start auto-cook.

The same path can be run without launching the engine:

```powershell
# After configuring/building the asset-compiler targets
build\windows-release\SwimAssetCooker.exe Assets
```

The asset compiler owns pinned simdjson/fastgltf/meshoptimizer/Draco/libwebp/Basis Universal (transcoder only) dependencies through `Swim::AssetCompilerDependencies`. KHR_texture_basisu KTX2 images are transcoded to RGBA8 mip chains at cook time. Draco 1.5.7 is wrapped by `Swim::AssetCompilerDraco`, which supplies both its `<source>/src` headers and generated `draco/draco_features.h` include root to compiler/test consumers while keeping that package-layout quirk out of first-party source. The first Windows build after adding or changing this checkpoint should use the clean build once to populate `.cache/cpm`; subsequent normal iteration can use the soft build again.

Runtime text uses FreeType 2.14.3, HarfBuzz 14.5.0 and msdfgen 1.13 (core), pinned in `cmake/TextDependencies.cmake` and bundled privately as `Swim::TextDependencies` (Phase 20, item 79). The `Text.Dependencies` cases prove all three build and link. A dependency cache made before these libraries existed needs one configure with downloads enabled (`cmake --preset windows-release -DFETCHCONTENT_FULLY_DISCONNECTED=OFF`) or one clean build. Soft builds cannot fetch them.

For a shipping/runtime-only configuration, set `SWIM_ENABLE_DEV_ASSET_AUTOCOOK=OFF`; the runtime `.sasset` reader remains in `Swim::Assets`, while fastgltf, Draco, libwebp, and meshoptimizer stay on the compiler side.

### Dependency policy

The previous `Source/Library` copies are replaced by pinned/verified CMake dependencies. Runtime ownership is SDL3, mimalloc, enkiTS, spdlog, GLM, EnTT, FreeType/HarfBuzz/msdfgen (text), Vulkan (through the RHI), and PhysX/Jolt. The legacy renderer's GLAD/OpenGL, nlohmann/json, stb, zstd and Basis dependencies were retired with it (Phase 22/23; archived in `Deprecated/cmake/LegacyDependencies.cmake`). Asset-compiler-only ownership is simdjson/fastgltf, meshoptimizer, Draco, libwebp, and compiler-side stb. tinygltf is retired. Nothing downloaded by CMake should be committed, and codec support does not imply that codec belongs in the shipping runtime.

PhysX is kept deliberately isolated because its configuration model does not match the application's Debug/Release model. The pinned PhysX 5.6.1 checkout in CPM is treated as immutable. At build time Swim creates a short detached Git worktree at `build/.px`; NVIDIA's generated `compiler/` and `bin/` trees live there, keeping both MSBuild paths short and the CPM source cache clean for later soft builds. Swim Engine Debug links the **Checked** static PhysX libraries, while Swim Engine Release links **Release** PhysX. Both are built with the static non-debug MSVC runtime, matching the previous x64 project configuration (`/MT`, `PX_PHYSX_STATIC_LIB`, Debug `_ITERATOR_DEBUG_LEVEL=0`). The CPU-only VS2022 preset is used, so CUDA is not required. CMake audits every Git-backed cached dependency at configure time and fails immediately if a dependency source checkout is dirty instead of allowing that state to surface as a later compile failure.

### Shaders

All first-party shaders are **Slang**. There is no handwritten HLSL or GLSL left in the build; the retired sources are archived under `Deprecated/Shaders/` and are not compiled, copied, or referenced.

CMake downloads a pinned, SHA-256-verified `slangc` SDK and compiles every shader deterministically, emitting reflection JSON beside each artifact. The runtime set (38 programs: Forward+, shadows, visibility, lighting, environment, post, TAA, screen-space, particles, skinning, UI, sky and present) is staged once and deployed next to the executable:

```text
Source/Shaders/Slang/<Module>/*.slang  ->  <exe>/Shaders/Runtime/<Program>.spv  + .reflection.json
```

Artifacts are produced as real CMake `OUTPUT`s with depfiles (not `PRE_BUILD` side effects), so incremental builds and dependency tracking work, and they are copied beside the executable after the build. The UI fonts are assets (`Assets/Fonts`) and are found through the asset root (development builds read the repository's `Assets/`; `SWIM_DEPLOY_ASSETS` copies `Assets/` beside the executable). `SWIM_SHADER_DIR` overrides the runtime shader folder. Reflection is read from the JSON sidecar rather than from decorations embedded in the SPIR-V, which keeps the emitted modules free of `SPV_GOOGLE_*` extensions that would otherwise require matching device extensions.

---

## Running

`Swim Editor` opens the projects under `Projects/`; each also builds into a program of its own. The Sandbox is a physics and rendering playground with a UI control panel, world-space UI, lighting and shadows, play/pause/step/stop and a fly camera. Behind it stands the Crytek Sponza with 256 coloured lights roaming its atrium (`Projects/Sandbox/Assets/Models/Sponza/sponza-ktx-draco.glb`, Draco meshes and KTX2/Basis textures, cooked on first use). Hold the right mouse button and use WASD to fly, 1–7 jump between views (6 and 7 are Sponza), P pauses, N steps, F fires balls from the camera, C toggles all UI, V the control panel and X the diagnostics.

```bash
"build/windows-release/Swim Editor.exe"                     # the launcher
"build/windows-release/Swim Editor.exe" Projects/Sandbox    # one project
SWIM_SHADER_DIR=build/windows-release/Shaders/Runtime Projects/Sandbox/.swim/Binaries/Sandbox.exe \
    --project Projects/Sandbox --assets Assets --headless --size=1280x720 --frames=400 \
    --fixed-delta=0.033 --exec="sandbox.view 3" --capture=physics.ppm
Projects/Sandbox/.swim/Binaries/Sandbox.exe --help          # every option
```

See [Engine runtime](docs/EngineRuntime.md) and [Performance analysis](docs/PerformanceAnalysis.md) for the frame, the engine state machine and simulation clock, the components scenes use, commands, tests and the current findings.

---

## Features

- **Runtime:** explicit engine ownership; an engine state machine (Playing / Paused / Stopped); a simulation clock with time scale, pause, single steps and per-domain participation; behaviours with state masks and a deterministic lifecycle; hashed multi-tags with a scene index; a scene command buffer.
- **Renderer:** Vulkan RHI with RenderGraph; paged geometry heap and asynchronous residency; a persistent GPU scene; GPU frustum/LOD culling with indirect draws; bindless materials (metallic-roughness PBR); clustered Forward+ with sorted transparents; cascaded, spot and point shadows; image-based lighting; auto exposure, bloom, grading and tone mapping; TAA; GTAO, SSR and height fog; GPU particles; GPU skinning; clustered lights as per-cluster bitmasks (thousands of lights, never truncated); render features added from gameplay code (volumetric clouds, sun shafts, lens flare — see [Render features](docs/RenderFeatures.md)).
- **UI:** shaped text (FreeType/HarfBuzz, MSDF atlas), retained flex/anchor layout, themed controls, popups, menus, lists and modals, screen overlays, world panels and billboards with ray-cast input.
- **Physics:** backend-neutral handles, bodies, queries and collision callbacks, with PhysX and Jolt backends.
- **Assets:** cooked `.sasset` models and textures with development auto-cook from glTF.
- **Input and platform:** SDL3-backed windows and events; keyboard, mouse, text/IME and gamepad with action maps.

---

## Current Development Goals

The ordered plan is in the [architecture implementation plan](docs/SwimEngineArchitectureImplementationPlan.md):

- Desktop validation of the assembled runtime (four validation profiles, RTX 4070, 1080p pass budgets) and the open [findings](docs/EngineRuntime.md#findings).
- Phase 24: `.spack` packages, asset streaming and hot reload, level streaming, mesh and texture LODs.
- Phase 21: audio (miniaudio) with physics and gameplay callbacks.
- Phase 25: a gameplay API pass.

---

### Vulkan device-loss reports

Retain `Device::GetDeviceDiagnostics()` before starting GPU work. A Vulkan device-loss result raises `Rhi::DeviceLostError` from fallible work and preserves the first operation, native result and optional fault details in the retained snapshot. Stop/join GPU workers before releasing frames, resources and the device. Lost-device teardown makes one serialized idle attempt and retains its outcome; it does not automatically recreate the device.

`GraphicsSystemDesc::DeviceFaultDiagnostics` optionally enables supported `VK_EXT_device_fault` textual/address reports, with bounded data and no vendor binary dumps. Missing support is allowed. See the [architecture implementation plan](docs/SwimEngineArchitectureImplementationPlan.md) for the caller contract, validation evidence and remaining desktop checks.

### Vulkan memory telemetry

`Device::GetMemoryBudgetSnapshot()` returns owned per-heap allocator counters and memory-budget estimates without a GPU wait. Check `IsAvailable()` and each heap's `Source`: driver estimates describe process usage/budget; allocator fallback uses reserved block bytes and an 80%-of-capacity heuristic. `GetHeadroomBytes()` saturates at zero when usage exceeds budget. Host-visible and device-local heaps can overlap on UMA hardware.

The opt-in `RHI.Vulkan.Smoke.MemoryBudgetAllocationAndRelease` case checks real buffer/texture allocation and release with required validation. The [architecture implementation plan](docs/SwimEngineArchitectureImplementationPlan.md) documents counter semantics, sampling limits and the remaining desktop validation gate.

### Vulkan pipeline caches

Graphics and compute pipelines automatically share a native cache per device. Call `Device::LoadPipelineCache(bytes)` before the first pipeline build to seed it, then persist the complete `Bytes` from a `Ready` `Device::GetPipelineCacheData()` result at a caller-chosen checkpoint. Cache data is bounded, versioned and checked against the device/driver; invalid files permit normal cold compilation. The RHI performs no automatic filesystem writes.

The strict opt-in `RHI.Vulkan.Smoke.PipelineCachePersistenceAndReuse` case checks export, file round trip and recreation on a second device. See the [architecture implementation plan](docs/SwimEngineArchitectureImplementationPlan.md) for result handling, synchronization and persistence requirements.


### Persistent upload arenas

`Swim::Rhi::UploadArena` provides bounded staging storage backed by a persistently
mapped `CpuToGpu` buffer. Enable per-frame storage with
`FrameContextDesc::Upload.Capacity`, then use `FrameContextRing::AllocateUpload`
or `WriteUpload` between `BeginFrame` and `SubmitCurrent`. Slices contain the
buffer, byte offset and writable byte span. Submission flushes the used bytes;
frame-slot reuse waits for the timeline before reclaiming them.

Capacity exhaustion returns an empty optional. Finish CPU writes before
submission and keep slices within their owning frame. Standalone arenas require
explicit flushing and completion before reset/destruction. See the architecture
plan's upload-arena checkpoint for alignment, failure and lifetime contracts, and
`VulkanUploadArenaSmokeTests.cpp` for buffer/texture copies across reused slots.
The native test joins `SWIM_RUN_RHI_SMOKE=1 SwimTests --filter=RHI.Vulkan.Smoke`.


### Readback arenas

`Swim::Rhi::ReadbackArena` provides bounded, persistently mapped transfer destinations.
Allocate slices, record GPU copies and a final `HostRead` transition, then pass the
arenas to `FrameContextRing::SubmitCurrent`. The frame signal gates CPU reads and
retains buffers until completion. `TryRead` copies ready bytes; `TryGetData` returns
a const mapped view. Neither waits for the GPU.

Results survive frame-slot reuse and `Drain`. Call `TryReset` after consuming or
explicitly discarding them; it refuses to reclaim in-flight storage and invalidates
old slices on success. See the architecture guide's readback checkpoint and
`VulkanReadbackArenaSmokeTests.cpp` for the complete lifetime and transfer example.
The native test joins the existing `SWIM_RUN_RHI_SMOKE=1` smoke suite.

### Vulkan RHI compute

Compile a fixed-local-size compute entry with the pinned Slang compiler and convert its sidecar with `BuildRhiShaderInterface`. Pass all three owned interface members into `ShaderProgramDesc::Interface`: `DescriptorSchemas`, `PushConstants` and `ComputeThreadGroupSize`. Create its layout and compute pipeline, bind initialized descriptor tables and push constants, then call `Dispatch(x, y, z)` outside rendering on a compute-capable queue. Counts are workgroups; the device exposes limits through `GraphicsCapabilities::Compute`.

`RWStructuredBuffer` and `RWByteAddressBuffer` use `DescriptorType::StorageBuffer`. Dependent read/write passes require explicit `ShaderRead | ShaderWrite` barriers, including same-state barriers. Transition output for copies and readback for host access, then wait for completion. Keep each buffer on one queue family and retain all referenced resources until completion. Binding graphics or compute selects the active pipeline and requires rebinding tables. Push-constant range compatibility follows the same rules as graphics.

`VulkanComputeSmokeTests.cpp` demonstrates two dependent 3D dispatches, a partial constant update, guarded output elements and CPU verification across four frames. It joins `SWIM_RUN_RHI_SMOKE=1 SwimTests --filter=RHI.Vulkan.Smoke`. Typed 2D storage images are implemented below. Graphics-stage writes, indirect dispatch and queue ownership transfers remain separate work. See the architecture plan for scope and the open desktop validation gate.

### Typed storage textures

Compute programs can use explicitly formatted `RWTexture2D` resources, for example `[[vk::image_format("rgba32f")]] RWTexture2D<float4> Output;`. Reflection supplies `DescriptorBindingDesc::StorageTextureFormat`; create a matching image with `TextureUsage::Storage` and a 2D view covering one mip and one layer. Bind the view with `DescriptorWrite::TextureResource`. Float, unsigned and signed formats are supported as listed in the architecture plan; formatless, multisampled and other image shapes remain outside this contract.

Use `ShaderRead | ShaderWrite` for storage-image access in General layout. Add an explicit same-state barrier between dependent dispatches. Plain texture `ShaderRead` selects sampled-image access. Graphics and compute-capable families support color-image transfers and barriers, so upload, compute and readback can all stay on one family. Keep resources alive and wait for completion before CPU access; queue ownership transfers remain unsupported.

`VulkanStorageTextureSmokeTests.cpp` demonstrates typed float/uint/int images, nonzero mip/layer views, guarded writes, dependent passes and readback across reused frame slots. It joins the existing native smoke suite and requires desktop Vulkan validation support.

### Entry-point resource descriptors

Slang entry functions can declare directly bound `uniform` resources, for example `[[vk::binding(5, 1)]] uniform RWStructuredBuffer<uint> Output`. `BuildRhiShaderInterface` combines these with globals, preserves their absolute binding coordinates and gives entry descriptors only their declaring stage's visibility. Shared globals keep all program stages. Every duplicate `(space, binding)` rejects; independent declarations are not implicit aliases.

Use the returned descriptor schemas, push ranges and compute local size together when creating the RHI program. The existing descriptor-table and synchronization APIs apply. Writable buffers and typed storage images remain compute-only. The new `ScopedCompute.slang` smoke exercises a global input/push block with entry-local output and uniform buffers across two descriptor spaces; `ScopedGraphics.slang` verifies shared, vertex-only and fragment-only reflection.

Nested parameter blocks, implicit entry uniform containers, runtime-sized arrays other than samplers/sampled textures, and entry-local push-constant blocks still reject. For entry uniform data, use an explicitly bound `ConstantBuffer<Settings>`; plain `uniform uint` parameters introduce an unsupported container. Keep push constants in the supported global block. See the architecture plan's entry-point descriptor checkpoint for the exact scope and validation status.

### Fixed descriptor arrays

Slang global and direct entry resources can use one-dimensional fixed arrays, such as `[[vk::binding(2, 0)]] StructuredBuffer<uint> Inputs[2];`. Reflection produces one binding with `Count == 2`. Populate every element using `DescriptorWrite::ArrayIndex`; an incomplete table cannot be bound, and a recorded table is immutable. Arrays support the same six descriptor classes and image-format/stage restrictions as scalar bindings.

The `DescriptorArrays.slang` smoke uses both elements of all six classes and verifies buffer/image readback after dependent compute passes. Its descriptor indices are compile-time constants. Fixed array allocation does not enable dynamic/non-uniform indexing for all resource classes; that requires the corresponding device features. Nested descriptor arrays remain separate work. See the architecture plan's fixed descriptor-array checkpoint for validation and scope.

### Bindless sampler/texture arrays

Unbounded `SamplerState Samplers[]` and `Texture2D<float4> Textures[]` declarations reflect as runtime-sized (`Count == 0`) bindings. The pipeline layout sizes them through `PipelineLayoutDesc::DescriptorSpaces`, an explicit space whose bindings set `PartiallyBound` and `UpdateAfterBind` (this requires `GraphicsCapabilities::BindlessDescriptors`). Such elements may be written after binding and while other elements are in flight, and a table binds to every pipeline that defines the space identically. Index them with `NonUniformResourceIndex`. `Render::BindlessResourceTable` manages the elements; the `Bindless.slang` smoke exercises the whole path. See [GPU resource residency](docs/GpuResidency.md#bindless-textures-and-samplers-item-45).

### Typed sampled 2D textures

Slang `Texture2D<float/uint/int>` declarations now preserve their numeric class in
`DescriptorBindingDesc::SampledClass`, including fixed descriptor arrays and direct
entry-point resources. Descriptor writes reject a view with the wrong signedness or
numeric class. Uint/Sint refer to shader results, not the texture's channel count or
bit width: a `Texture2D<uint>` can read R8Uint or R32Uint. Float covers normalized,
sRGB and floating-point color formats. Depth/comparison sampling and view shapes are described below.

Use integer `Load` operations for exact texel reads without a sampler. Integer views
require native sampled-image support; they do not require linear-filter support.
Float views retain the existing filtering requirement. The RHI does not inspect
shader/sampler pairings, and enabling integer descriptors does not enable arbitrary
filtering or dynamic/non-uniform descriptor indexing features.

The opt-in `RHI.Vulkan.Smoke.SampledIntegerTexturesAndReadback` checks four frames of
unsigned/signed/narrow-integer/normalized inputs, fixed arrays, nonzero mip/layer
views, output guards and CPU readback. Run it through the desktop smoke command above.
Launching `Swim Engine` does not run this RHI validation suite; the smokes remain the
per-feature native checks.

### Sampled image dimensions

Reflected `Texture1D`, `Texture1DArray`, `Texture2D`, `Texture2DArray`, `Texture3D`,
`TextureCube` and `TextureCubeArray` declarations carry `DescriptorBindingDesc::SampledDimension`.
The view must match that shape and the shader's Float/Uint/Sint numeric class. A
one-layer `Texture2DArray` view still requires an array shader type. Image layers
are independent of descriptor-array `Count` and `DescriptorWrite::ArrayIndex`.

Cube-array views and layouts require `AdapterInfo::Capabilities.SampledCubeArray`;
Vulkan enables this optional feature when supported. Plain cube views do not need
it. Cube views select six layers, cube arrays select a multiple of six, and volume
views select a single image layer with depth supplied by the 3D extent. Mip and
array-layer indices are relative to the view. Mutable-format views, multisample
sampling remains outside this contract; depth/comparison uses the explicit aspect rules below.
Storage images retain their separate typed 2D contract.

`RHI.Vulkan.Smoke.SampledDimensionsAndReadback` selects a compiled base or cube-array
variant and validates mip-1 inputs, nonzero base layers, array layers, volume slices,
all six cube faces and untouched output guards across four frames. The base variant
still runs on devices without cube-array support. Use the desktop smoke command
above; the default test run uses reflection and native-dispatch captures.

Pinned Slang 2026.16.1 currently omits the `SampledCubeArray` SPIR-V capability for
cube-array declarations. The optional smoke shader demonstrates an explicit
`spirv_asm { OpCapability SampledCubeArray; };` declaration, checked in the compiled
artifact tests. Use the same declaration for cube-array shader consumers with this
compiler version.

### Depth and comparison sampling

Create single-sampled depth images with `TextureUsage::Sampled` (plus
`DepthStencilAttachment` when rendering depth). Use `TextureViewDesc::Aspect =
TextureAspect::Depth` for sampling combined depth/stencil formats. Automatic views
retain every format aspect for attachment use. Depth-only formats also work with
Automatic. Stencil sampling is not supported.

Bind the depth view to a reflected Float texture binding with matching dimensions.
The backend checks native sampled and depth-comparison format support before depth
image allocation and descriptor publication. Use nearest filters for the supported
depth sampling path; broader filtering/PCF policy remains separate work.

For Slang `SamplerComparisonState` and `SampleCmpLevelZero`, set
`SamplerDesc::EnableComparison = true` and choose `Comparison` explicitly. For
ordinary `SampleLevel`, use a non-comparison sampler; `Load` needs no sampler.
Pinned Slang JSON represents both sampler declarations as `samplerState`, so the
application must select the matching sampler behavior. Shader/sampler pairing is
not inferred from the reflection sidecar.

Transition depth attachments from `DepthStencilWrite` to `ShaderRead` before sampling.
The descriptor and barrier use the same read layout. Combined depth/stencil barriers
transition both aspects together; use a separate full-aspect view when attaching
that image again. `RHI.Vulkan.Smoke.DepthSamplingAndComparisonReadback` clears D32
and a supported packed depth/stencil image, samples nonzero mip/layer views, checks
raw reads and opposite comparison operators, and verifies output guards over three
frames/two slots. It requires a graphics family capable of compute; it does not
render through the runtime or change the renderer's depth convention.
