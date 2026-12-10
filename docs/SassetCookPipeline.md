# Swim Engine — `.sasset`, Import, Cooking, and Runtime Asset Pipeline

> **Purpose:** define exactly what `.sasset` is for, how loose authoring assets become runtime assets, what happens in development, and what the release/shipping path is supposed to look like.

## 1. What `.sasset` is

`.sasset` is Swim Engine's **compiled runtime asset format**.

Its job is to move expensive, flexible, source-format-specific work out of runtime startup and into an importer/cooker step.

The runtime should not normally have to do this:

```text
open GLB
parse JSON/glTF structure
interpret accessors/extensions
run Draco decode
run WebP decode
rebuild mesh streams
optimize geometry
resolve source image files
construct material graph
then finally create runtime assets
```

Instead, development/build tooling should do that once and write a stable binary representation:

```text
source asset
    |
    v
import / decode / optimize / compile
    |
    v
.sasset files
    |
    v
runtime parse + dependency load + residency
```

The intended shipping runtime consumes `.sasset` or the future packaged `.spack` form, not loose glTF/GLB authoring data.

---

# 2. The current end-to-end pipeline

The current model pipeline is:

```text
.gltf / .glb
    |
    v
fastgltf
    |  parses glTF/GLB structure and extension metadata
    |
    +---- KHR_draco_mesh_compression
    |         |
    |         v
    |       Draco decoder
    |         |
    |         v
    |    ordinary Swim vertex/index data
    |
    +---- EXT_texture_webp
    |         |
    |         v
    |       libwebp
    |
    +---- PNG / JPEG
    |         |
    |         v
    |       stb_image
    |
    +---- KTX2 / Basis
              |
              v
        KTX2/Basis texture compiler path

                |
                v
       Swim IntermediateModel
                |
                v
          meshoptimizer
                |
                v
       StaticModelCompiler
                |
                v
   Mesh / Texture / Sampler /
 MaterialTemplate / MaterialInstance /
              Model
                |
                v
            .sasset
                |
        ==================
            RUNTIME
        ==================
                |
                v
          SwimAssets
          AssetSystem
                |
                v
      renderer/runtime residency
```

The critical architectural point is that **fastgltf is the glTF parser, not the implementation of every codec named by glTF extensions**.

- fastgltf discovers and parses `KHR_draco_mesh_compression`; Draco performs the actual geometry decode.
- fastgltf discovers WebP-backed glTF images; libwebp performs the source decode.
- fastgltf identifies KTX2/Basis-backed images; the texture compiler/runtime-transcoder path handles the payload.
- after import, those third-party types disappear. The intermediate representation and `.sasset` schemas are Swim-owned.

---

# 3. Source-format support versus runtime dependencies

Supporting a source format does **not** mean the shipping executable should carry that source decoder.

## Compiler/import-only formats

### Draco

```text
KHR_draco_mesh_compression
    -> fastgltf extension metadata
    -> compiler-side Draco 1.5.7 decoder
    -> normal Swim SourcePrimitive
    -> meshoptimizer
    -> MeshAsset
    -> .sasset
```

Draco should not be needed when loading an already-cooked mesh at runtime.

### WebP

```text
EXT_texture_webp / WebP source image
    -> libwebp decode in SwimAssetCompiler
    -> compiler image/mips
    -> TextureAsset
    -> .sasset
```

The runtime should not need libwebp to consume that cooked texture.

### PNG/JPEG

These are likewise authoring inputs decoded by compiler-side stb image code (WebP by libwebp) and converted into runtime texture payloads: the mip chain is filtered in RGBA8 (sRGB-correct averaging, renormalized normals), then every level is encoded to BC7 (`EncodeRgba8ToBc7`: each 4 x 4 block through the Basis UASTC encoder at its "faster" level and the transcoder's UASTC -> BC7 step, block rows spread over the cores). The Basis encoder is compiler-only too (`Swim::AssetCompilerBasisEncoder`, plain C++ without SSE, OpenCL or Zstandard).

## Basis/KTX2 is transcoded at cook time

`CompileKtx2Texture` (Tools/AssetCompiler) transcodes Basis Universal KTX2 images (KHR_texture_basisu: ETC1S/BasisLZ and UASTC without Zstandard) with the Basis transcoder straight into a BC7 native mip chain (`cTFBC7_RGBA`; ETC1S and UASTC both map to BC7 with no visible loss), sRGB when the file's DFD transfer function is sRGB. The transcoder is a compiler-only dependency (`Swim::AssetCompilerBasisTranscoder`); the shipping runtime links no Basis code. Other KTX2 files keep their validated container bytes.

Cooked textures are BC7 (`BC7UNorm`/`BC7SRgb`): whole 4 x 4 blocks of 16 bytes per mip, mips in order at 16-byte offsets, so the runtime uploads them without repacking. Both texture compilers take a `CookedTextureEncoding` (`Bc7` by default, `Rgba8` for tools and tests that inspect texels). The compiler profile hash names the encoding (`texture=ktx2-or-bc7-mips-v5`), so changing it recooks every model on the next start. On the reference machine the sandbox's cooked objects went from 442 MB (RGBA8) to 123 MB; the full recook of the four sandbox models takes 9.4 s, warm starts 0.2 s.

---

# Windows validation gate

The supported Windows clean/soft build scripts validate the dependency-enabled asset compiler automatically after the main engine target builds. `Invoke-SwimWindowsTestSuite` builds and runs `SwimTests`, whose `AssetCompiler.*` suites cover glTF/Draco import, source-image/WebP compilation, KTX2 compilation, `.sasset` build/parse/load, static model compilation, and the development import/cook/load path.

`Invoke-SwimWindowsAssetCookValidation` then builds `SwimAssetCooker`. If the checkout has loose `.gltf` or `.glb` files below the repository `Assets/` directory, it runs `SwimAssetCooker` against that real asset root. If no loose repository model sources are present, the script says so explicitly and only the deterministic fixture suite is considered covered. This distinction matters: a successful fixture suite proves the compiler dependency path and `.sasset` cook/load mechanics, but it cannot prove compatibility with asset files that were not included in the checkout.

A failure in any of these validation executables fails the Windows clean/soft build. This keeps the Draco/WebP/source-import dependency boundary continuously exercised while development auto-cook remains enabled.

---

# 4. What the development asset bootstrap does

`RunDevelopmentAssetBootstrap(assetRoot, assets)` is currently the shared development/manual-cooker pipeline.

For an asset root such as:

```text
Assets/
```

it performs the following process.

## Step 1 — Discover source models

The pipeline recursively scans the asset root for:

```text
*.gltf
*.glb
```

Anything already under an `Assets/Cooked/...` directory is ignored during source discovery.

`Assets/Cooked/` is generated build output, not authoring content: it is reproducible from the sources beside it by either development auto-cook or `SwimAssetCooker`, so the repository `.gitignore` excludes it. Only the authoring tree under `Assets/` is committed.

## Step 2 — Check whether the existing cook is current

For each source model, the expected root cooked file is:

```text
Assets/Cooked/<same relative source path>.sasset
```

For example:

```text
Assets/Models/Sponza/sponza-ktx-draco.glb
```

maps to a root model file like:

```text
Assets/Cooked/Models/Sponza/sponza-ktx-draco.sasset
```

The existing cook is accepted as current only if all of the following are valid:

1. the root `.sasset` exists;
2. it parses and passes chunk-hash validation;
3. it is a `Model` asset;
4. its compiler-profile hash matches the current compiler policy/version;
5. the current source dependency graph hashes to the stored source hash;
6. every declared cooked dependency object exists;
7. every dependency `.sasset` parses and validates recursively.

If all of that is true, the source is counted as **current** and no import/optimization/compile is performed.

This is the main incremental-cook fast path.

## Step 3 — Import stale/missing source

If the cook is not current, `GltfImporter` parses the source through fastgltf and the required compiler-side codecs.

The result is a Swim-owned `IntermediateModel`, not a fastgltf object graph.

## Step 4 — Optimize geometry

The intermediate model is passed through the offline `MeshOptimizer` stage before runtime serialization.

This is where source geometry is normalized/optimized before it becomes a `MeshAsset`.

When the `MeshAsset` is assembled, `BuildMeshLods` (`MeshLodBuilder.h`) adds coarser levels of detail. Each level is every primitive again, with its index list simplified from the finest level (meshoptimizer, primitive borders locked so neighbouring materials do not crack apart). Levels share the finest level's vertices, so skinning and morph targets keep working and only index bytes are added. Each `MeshLod` stores the level's world-space error. The GPU picks a level per view and instance (see GpuVisibility.md, LOD), so a mesh costs only what it shows on screen.

Levels are only made where they pay. Meshes under 512 triangles get none. The chain stops at the first level that would keep more than 80% of the triangles of the level before it (flat-shaded or already coarse geometry), or whose error passes a quarter of the mesh's size. At most six levels, each aiming at half of the one before. The compiler profile hash includes the LOD policy, so changing it re-cooks. The cooker prints how many levels a run made. The repository's models get 81 levels from 4 sources.

## Step 5 — Build source provenance

The compiler records the root source plus external source dependencies and computes content hashes for them.

That provenance is serialized into the root `.sasset` and drives incremental invalidation later.

Changing a referenced `.bin`, image, or other tracked source input can therefore invalidate the old cook even when the root `.gltf` text itself has not changed.

## Step 6 — Compile the runtime asset graph

A single source model can produce several independent runtime assets:

```text
ModelAsset
  |
  +-- MeshAsset(s)
  +-- MaterialInstanceAsset(s)
  |     |
  |     +-- MaterialTemplateAsset
  |     +-- TextureAsset(s)
  |     `-- SamplerAsset(s)
  |
  `-- hierarchy / node transforms / material slots
```

This separation is intentional. A material does not own a mesh, and textures/materials/meshes have independent identities.

## Step 7 — Write `.sasset` files

The root model gets a human-path-addressable cooked file:

```text
Assets/Cooked/<source-relative-path>.sasset
```

Non-root dependency objects are stored by stable `AssetId`:

```text
Assets/Cooked/.objects/<16-hex-digit-asset-id>.sasset
```

The publisher uses a replace pattern involving temporary `.new` and `.old` paths so an existing valid cook is not casually destroyed by a partial replacement.

## Step 8 — Load the cooked graph

The development pipeline then loads the `.sasset` graph recursively:

```text
load dependency objects first
        |
        v
publish typed assets into AssetSystem
        |
        v
load/publish root ModelAsset
```

`AssetSystem` becomes the authoritative CPU runtime asset owner. The renderer should consume those typed assets/handles through residency adapters rather than re-opening the source GLB.

## Step 9 — Asynchronous GPU residency (modern renderer path)

The bootstrap above loads blocking and publishes everything. The modern renderer's `AssetResidencyService` instead streams individual cooked objects on demand: it resolves an `AssetId` to its cooked object, reads it with `AsyncIoService`, runs `Assets::DecodeSasset` (container parse, chunk/content hash validation and payload decode) on a job worker, publishes with `Assets::PublishSasset` on the `AssetSystem` owner thread, then stages the decoded mesh/texture into `GeometryHeap`/`TextureResidency` within a per-frame byte budget. The CPU asset is released once the GPU copy is staged unless the caller retains it. Material instances and models still use `LoadSasset` because decoding them resolves `AssetHandle`s. Textures need a native-mip payload variant for this path (uncompressed, or BC where the device samples it); the cooker writes BC7 for every source, and KTX2-container variants are rejected. See [GPU resource residency](GpuResidency.md).

---

# 5. `.sasset` v1 binary structure

The current format is deliberately small, versioned, hashed, and chunk-addressable.

## Header

Current constants:

```text
schema version:        1
payload version:       1
header size:           160 bytes
chunk table entry:      72 bytes
```

The file begins with an 8-byte Swim `.sasset` magic value and records metadata including:

- schema version;
- asset type;
- stable `AssetId`;
- content hash of the asset payload;
- compiler-profile hash;
- source-graph hash;
- dependency table location/count;
- chunk table location/count;
- total file size.

## Asset types currently represented

```text
Mesh
Texture
Sampler
MaterialTemplate
MaterialInstance
Model
```

The enum reserves room for the format to grow without making the runtime infer asset type from filenames.

## Dependency table

A `.sasset` can declare other `AssetId`s it depends on.

The loader uses those IDs to load child object files before publishing the parent. This is why the model root does not need to embed every texture/material/mesh blob into one monolithic file.

## Chunk table

Current chunk kinds are:

```text
LogicalPath
SourceProvenance
AssetPayload
```

Each chunk descriptor records:

- type;
- compression mode;
- file offset;
- stored size;
- uncompressed size;
- alignment;
- SHA-256 content hash.

Current alignment policy is approximately:

```text
LogicalPath       1-byte alignment
SourceProvenance  8-byte alignment
AssetPayload     16-byte alignment
```

The parser can validate chunk ranges and hashes before trusting the payload.

## Compression

The format enum already defines:

```text
None
Zstandard
```

but the current general `.sasset` writer writes its top-level chunks as **uncompressed** (`None`).

That is intentional to keep v1 simple while the runtime/package layout matures. Texture payloads can still contain their own KTX2/Basis/supercompression representation and metadata.

Future `.spack` packaging and/or chunk compression can add storage compression without changing the meaning of the asset schemas.

---

# 6. What is actually inside the runtime payloads

## MeshAsset

The current compiled mesh schema stores runtime-oriented data such as:

- index format;
- bounds;
- vertex-stream descriptors;
- vertex attribute layout;
- primitive ranges/material slots;
- LOD descriptors;
- meshlet metadata/storage fields;
- packed vertex bytes;
- packed index bytes;
- meshlet byte payloads when present.

The static-model compiler currently produces an interleaved static vertex stream with position, normal, tangent, and UV0 data and `uint32` indices.

The key property is that the runtime does not need to reinterpret glTF accessors to reconstruct this layout.

## TextureAsset

The texture schema stores:

- dimension;
- color space;
- semantic (color/data/normal etc.);
- dimensions/layers;
- one or more runtime payload descriptions;
- mip descriptors with offsets/sizes;
- container/native format metadata;
- payload bytes.

This is where KTX2/Basis or native mip data becomes a runtime texture payload rather than a source image file.

## MaterialTemplate / MaterialInstance

Material identity is separate from mesh identity.

Material instances reference texture/sampler handles and their template rather than owning geometry.

## ModelAsset

The model is the assembly object:

- root nodes;
- node hierarchy;
- local transforms;
- mesh handles;
- material-slot handles.

It references independently compiled mesh/material assets instead of becoming one giant source-import object graph.

---

# 7. Asset identity and filenames

The runtime identity is `AssetId`, not a raw source path or pointer.

Logical authoring paths are normalized through `AssetDatabase` and mapped to IDs. Typed `AssetHandle<T>` adds generation tracking so forgotten/replaced identities cannot silently resolve through stale handles.

The `.objects` store uses the numeric `AssetId` in the filename because dependency edges are expressed in IDs:

```text
Assets/Cooked/.objects/0123456789abcdef.sasset
```

The root source-relative `.sasset` exists mainly as the authoring/dev entry point for finding the compiled model graph.

Longer-term `.spack` can replace many individual filesystem opens with an indexed package while preserving these same asset identities.

---

# 8. Compiler profile and stale-cook invalidation

The static-model compiler has a compiler-profile hash that represents the rules used to produce the cooked data.

The current profile includes important policy/version inputs such as:

- `.sasset` version;
- fastgltf version;
- Draco version;
- meshoptimizer version;
- mesh layout policy;
- texture cook policy.

If those rules change, the profile hash changes and an existing root cook is considered stale even if its source files are unchanged.

This avoids accidentally loading an old `.sasset` whose binary schema/policy no longer matches what the runtime/compiler expects.

---

# 9. Development workflow

The development executable currently supports automatic source cooking.

CMake option:

```text
SWIM_ENABLE_DEV_ASSET_AUTOCOOK=ON
```

When it is enabled and `SwimAssetCompiler` is available:

1. `SwimEngine` links the asset compiler;
2. startup scans loose source models;
3. current cooked roots are reused immediately;
4. stale/missing roots are imported/cooked;
5. `.sasset` graphs are loaded into `AssetSystem`;
6. legacy renderer residency adapters consume the cooked CPU assets.

This is developer convenience. It lets an artist/programmer drop a GLB into `Assets` and run the engine without separately invoking a build tool every time.

The important rule is that **even development auto-cook should transition back onto the compiled `.sasset` path before rendering the model**. The source importer is not supposed to become the normal renderer loader again.

---

# 10. Standalone/CI cook workflow

The standalone tool runs the same bootstrap implementation. It is not a separate project: `SwimAssetCooker` is the command-line front end of the asset-compiler module, and its `main()` lives beside the library it drives at `Source/Tools/AssetCompiler/Cli/AssetCookerMain.cpp`.

```text
SwimAssetCooker.exe Assets
```

This is useful for:

- pre-cooking assets after source changes;
- CI validation;
- producing cooked output before packaging;
- testing asset compilation without starting graphics/physics/gameplay;
- eventually building release asset packages.

Because the standalone cooker and development startup share the same implementation, they should make the same decisions about current/stale assets and produce the same `.sasset` graph.

---

# 11. Intended release/shipping workflow

The final release model should be:

```text
BUILD / CONTENT PIPELINE

source .gltf/.glb/images
       |
       v
SwimAssetCooker
       |
       v
Cooked .sasset graph
       |
       v
future .spack packaging / platform variants
       |
       v
ship compiled data

-------------------------------------------

SHIPPING RUNTIME

compiled .sasset/.spack
       |
       v
SwimAssets / async IO
       |
       v
CPU asset residency
       |
       v
GPU/audio/physics residency
```

For that mode:

```text
SWIM_ENABLE_DEV_ASSET_AUTOCOOK=OFF
```

should be used so `SwimEngine` does not link source import merely for startup convenience.

A shipping-oriented configuration may also use:

```text
SWIM_BUILD_ASSET_COMPILER=OFF
```

for the runtime build after the assets have already been produced by a tooling/build stage.

The release runtime should not need:

- fastgltf;
- Draco source decode;
- libwebp source decode;
- loose PNG/JPEG model-texture decode;
- source glTF JSON/accessor interpretation;
- meshoptimizer source processing.

Basis transcoding may remain temporarily if the shipped texture payloads intentionally remain universal KTX2/Basis data.

### Current limitation

The repository is **not yet a final shipping packager**. The current legacy post-build path still copies the `Assets` tree beside the executable, development auto-cook defaults to on, and `.spack`/memory-mapped package streaming is later work.

So the architecture and switches for a cooked-only runtime exist, but a final release preset/content-packaging step still needs to make the shipping policy automatic and foolproof.

---

# 12. Why `.sasset` is faster than loading source GLB

The important speedup is not merely "binary instead of JSON".

Cooking removes entire classes of runtime work:

- no glTF document parsing;
- no source extension negotiation;
- no Draco geometry decode;
- no WebP/JPEG/PNG source decode;
- no source accessor/component conversion;
- no offline mesh optimization;
- no authoring-path dependency discovery;
- no model-to-runtime-schema translation;
- no repeated material/mesh identity reconstruction.

The runtime gets data already expressed in its own schemas.

That is the correct meaning of "optimized binary file to insta read."

However, the current v1 loader is **not yet the theoretical zero-copy final form**. It still:

- opens individual `.sasset` files;
- validates/parses headers/tables;
- recursively opens dependency object files;
- deserializes payload fields into runtime vectors/objects;
- may copy payload bytes into CPU asset structures;
- uses compatibility residency adapters for the current renderer.

Future work can make the path even cheaper with:

- `.spack` indexed packages;
- memory mapping;
- async/range IO;
- directly usable packed arrays/views;
- fewer runtime allocations/copies;
- platform-native texture variants;
- GPU-upload-friendly blob placement;
- streaming residency/budgets.

The current `.sasset` format is designed so those optimizations can be added **without going back to source-format parsing at runtime**.

---

# 13. Current renderer relationship

The new asset system is authoritative for identity and CPU data, but the old Vulkan/OpenGL renderer still has transitional residency compatibility layers such as `MeshPool`, `TexturePool`, `MaterialPool`, and `LegacyRenderBinding`.

The intended current path is:

```text
.sasset
   |
   v
AssetSystem typed CPU assets
   |
   v
legacy renderer residency adapter
   |
   v
current Vulkan/OpenGL resources
```

It is **not** intended to be:

```text
MaterialPool -> parse GLB directly -> decode source codecs -> render
```

The future RHI/GeometryHeap/texture-residency work will replace the compatibility pools while preserving the same cooked asset identities and schemas.

---

# 14. Current validation status

The source/cook architecture gate that previously blocked Scene/Physics work is no longer an open design checkpoint. The repository now contains the real authoring asset set used by development validation, including normal Sponza/barrel paths, Draco/KTX Sponza variants, and the WebP sofa/couch source set. `Swim::AssetCompilerDraco` remains the only first-party adapter responsible for Draco's source/generated include-root details.

Windows clean and soft builds make the validation mechanical:

1. `Invoke-SwimWindowsTestSuite` builds `SwimTests` plus the public-header boundary gates;
2. it runs the whole suite, which includes every `AssetCompiler.*` suite;
3. `Invoke-SwimWindowsAssetCookValidation` builds `SwimAssetCooker`;
4. when the repository `Assets` root contains loose `.gltf`/`.glb` authoring sources, it runs the cooker against that real asset root and fails the build on a cooking error.

To run only the asset-pipeline coverage during iteration:

```powershell
build\windows-release\SwimTests.exe --filter=AssetCompiler
```

This means the architecture guide no longer depends on a human remembering the old Draco/WebP checklist before moving to later phases. A dependency-enabled Windows build is the authoritative compiler/runtime-codec validation environment, while the dependency-stub Linux path remains useful for runtime-format/identity tests that do not require the Windows legacy renderer or source-codec dependencies.

The remaining asset work is later-phase optimization rather than reopening source parsing in runtime code: shipping `.spack` layout, platform-native texture variants, direct mapped views, streaming/budgets, GPU residency integration, and compiled collision payloads for physics backends.

---

# 15. Rules that should not regress

- Do not reintroduce tinygltf/source parsing into `MaterialPool` or renderer runtime code.
- Do not solve a Draco/WebP/KTX issue by linking every codec directly to `SwimEngine`.
- Do not treat a source filename as the durable runtime identity when an `AssetId` exists.
- Do not let material ownership collapse back into mesh ownership.
- Do not make `.sasset` depend on fastgltf/Draco/libwebp types.
- Do not silently accept a cooked graph if its compiler profile/source graph/dependency objects are stale or corrupt.
- Do not make development auto-cook the only way to create runtime assets; the standalone cooker must remain authoritative too.
- Do not require source `.gltf/.glb` files in the final shipping runtime.
- Do not confuse runtime Basis transcoding with loose-source importing.
- Keep `.sasset` as a runtime-oriented, versioned, hash-validated binary contract so future `.spack`/streaming work builds on it instead of replacing it with another source importer.
