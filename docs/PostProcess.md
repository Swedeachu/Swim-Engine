# Post-processing: exposure, tone mapping, bloom and grading

This covers critical-path items **73** (HDR scene color, exposure and tone mapping) and **74** (bloom and color grading), the first Phase 17 post-stack checkpoint.

`Renderer/PostProcess` turns HDR scene color into display output with graph-scheduled compute passes. Forward+ already renders to an RGBA16Float target. Every effect can be turned off cleanly:

- manual exposure skips the histogram;
- disabled bloom records no bloom passes;
- default grading values skip grading entirely.

```text
Renderer/PostProcess
  PostProcessSettings         exposure, bloom, grading, tone mapping and output settings + validation
  PostProcessRecords          GpuExposureState (16 B, persistent), GpuPostParams (128 B), push constants
  PostProcessBindings         descriptor contract of the six programs
  PostProcessReference        CPU definition of every pass (Post::)
  PostProcessor               Record: histogram, exposure, bloom chains, composite
  PostProcessGraphResources   what one Record scheduled
Shaders/Slang/PostProcess
  PostProcessRecords.slang    mirrors the records and every Post:: helper
  PostHistogram.slang         SwimPostHistogram
  PostExposure.slang          SwimPostExposure
  PostBloomDownsample.slang   SwimPostBloomDownsample
  PostBloomUpsample.slang     SwimPostBloomUpsample
  PostComposite.slang         SwimPostComposite (rgba8) and SwimPostCompositeHdr (POST_OUTPUT_HDR=1, rgba16f)
```

`Renderer/PostProcess` depends only on RenderGraph and the RHI contract. No other renderer module includes it. `scripts/verify-build-layout.py` enforces this.

## A frame

```text
HDR scene color (RGBA16Float, e.g. ForwardPlusTargets::Color)
      |
PostProcessor::Record(graph, { Source, Output, Settings, DeltaTime })
  1. histogram clear + histogram     (automatic exposure only)
  2. exposure                        one thread, persistent GpuExposureState
  3. bloom down 0..n-1               level 0: exposure, Karis average, threshold
     bloom up n-2..0                 up[i] = down[i] + tent(up[i + 1])
  4. composite                       exposure + bloom -> grading -> tone map -> encoding
      |
Output: RGBA8Unorm (sRGB) or RGBA16Float (HDR10 PQ / scRGB), Storage
```

## Exposure (item 73)

- **Histogram:** 256 bins of log2 Rec.709 luminance between `MinLog2Luminance` and `MaxLog2Luminance` (default −12..12).
  - Bin 0 collects black, NaN and anything darker than the range; the average ignores it.
  - Each 16×16 group bins into group-shared counters, then adds its non-zero bins to the global histogram with atomics, so the counts are deterministic.
- **Average:** the pass averages the bin centers between `LowPercentile` and `HighPercentile` of the non-black pixels (default 50–95 %), so dark shadows and bright highlights don't swing the exposure.
- **EV100:** reflected-light metering (K = 12.5, ISO 100): `EV100 = log2(L) + 3`, minus `Compensation`, clamped to `[MinEv100, MaxEv100]`.
- **Adaptation:** `EV += (target − EV) × (1 − e^(−dt × speed))`, with `SpeedUp` toward brighter scenes and the slower `SpeedDown` toward darker ones.
  - The first frame, `ResetExposureHistory()` (camera cuts) and an invalid state snap to the target.
  - With no measurement, the previous average is kept (18 % grey on a snap).
- **Exposure:** `1 / (1.2 × 2^EV100)`, saturation-based: the largest unclipped luminance maps to 1.
- **Manual mode:** uses `ManualEv100 − Compensation`, without a histogram or adaptation.
- **Determinism:** the exposure pass runs in one thread, so its reduction order is exactly `Post::UpdateExposure`'s.

The state lives in a persistent 16-byte buffer (`GetExposureStateBuffer`). It is imported into every graph, read and written by the exposure pass, and read by the bloom and composite passes.

## Bloom (item 74)

- **Levels:** level i is `(w >> (i + 1)) × (h >> (i + 1))` (`MipCount` 1–8; fewer on small images). Every level is an RGBA16Float storage texture.
- **Downsample:** Jimenez's 13-tap filter. Every tap sits on a texel corner, so each tap is an exact 2×2 box average made of `Load`s, not bilinear samples. That makes the CPU definition bit-reproducible.
  - Weights: 0.5 for the centre square, 0.125 for each of the four outer squares.
- **Level 0** additionally:
  - multiplies by the exposure, so the threshold is in display-relative units;
  - uses the Karis average, weighting each group by `1 / (1 + luma)`, which stops single fireflies from flickering;
  - applies a soft-knee threshold (`Threshold`, `Knee`).
- **Upsample:** `up[i] = down[i] + tent(up[i + 1])`. The tent is a 3×3 `[1 2 1]` filter over bilinear taps at the texel's position, folded into 4×4 exact `Load` weights.
- **Composite:** adds `Intensity / levels × tent(up[0])` to the exposed color at full resolution.

## Grading (item 74)

Grading runs in linear Rec.709 after exposure and bloom, before tone mapping, in this order:

1. **White balance** (`Temperature`, `Tint` in −100..100): von Kries scaling in LMS toward the CIE daylight locus. The 3×3 matrix is built on the CPU, and zero is exactly the identity.
2. **Contrast** around 18 % grey: `0.18 × (c / 0.18)^contrast`.
3. **ASC CDL:** `(c × slope + offset)^power`.
4. **Saturation** around Rec.709 luminance.

Default values set `GradingEnabled = 0`, and the shader skips grading entirely.

## Tone mapping and output (item 73)

| `ToneMapper` | Definition |
| --- | --- |
| `Clamp` | saturate (debugging) |
| `Reinhard` | per channel `x (1 + x / W²) / (1 + x)`, `WhitePoint` W maps to 1 |
| `Aces` | ACES RRT + ODT, Stephen Hill's fit with its input/output matrices |
| `PbrNeutral` (default) | Khronos PBR Neutral: hue preserving, linear (minus 0.04) below 0.76, then compressed toward white |

| `OutputEncoding` | Target | Encoding |
| --- | --- | --- |
| `Srgb` | RGBA8Unorm | tone map → sRGB OETF → optional ±½ LSB interleaved-gradient-noise dither |
| `Hdr10` | RGBA16Float | tone map relative to `PeakNits / PaperWhiteNits`, × paper white in nits → BT.709→BT.2020 → SMPTE ST 2084 (PQ) |
| `ScRgb` | RGBA16Float | the same nits in linear BT.709, 1.0 = 80 nits |

In HDR, the tone mapper's white is the display peak (default 1,000 nits), and SDR white is `PaperWhiteNits` (default 200). Compute shaders can't store to sRGB formats, so the sRGB curve is applied in the shader and stored to an RGBA8Unorm image.

## Record contract

- **Source:** a sampled, single-sample 2D RGBA16Float texture.
- **Output:** a source-sized Storage texture: RGBA8Unorm for `Srgb`, RGBA16Float for HDR10 or scRGB.
- **`DeltaTime`:** finite and ≥ 0.
- **Settings:** checked by `ValidatePostProcessSettings`.
- **Errors:** an invalid frame throws `std::invalid_argument`.
- **Resources:** `PostProcessGraphResources` names the histogram, the imported exposure state, the params, both bloom chains and the exposure and composite passes, so callers can read any stage back.

## Screen blur

`RenderSettings::Blur` blurs the finished frame (after post-processing, screen anti-aliasing and the `AfterPostProcess` features, before the UI), for backdrops behind menus and other UI:

```cpp
settings.Blur.Strength = slider;           // 0 = off (no passes, no cost) .. 1 = strongest
settings.Blur.RegionCount = 1;             // 0 = the whole frame
settings.Blur.Regions[0] = { x0, y0, x1, y1 }; // frame pixels, x1/y1 exclusive (up to 4)
```

- **Chain:** a dual-filter (Kawase) blur, `ScreenBlur.slang`: `ScreenBlurDown` halves the frame 1 to 6 times (the centre and four diagonal bilinear taps; the first level decodes sRGB, every level is RGBA16Float, so the blur is in linear light), `ScreenBlurUp` doubles it back to half size (eight taps), and `ScreenBlurComposite` mixes the result over the frame into a new RGBA8 target, which the UI is then drawn over.
- **Strength:** the radius is about `Strength x 48` pixels at 1080p, scaled with the frame height. The level count follows the radius and the tap offset grows within a level, so a slider moves smoothly; strengths under 0.05 also fade the mix in. Cost at 1080p is a few small compute passes (the largest at half size) plus one full-size composite.
- **Regions:** with `RegionCount > 0` only pixels inside one of the rectangles are blurred (behind UI panels); the chain still runs over the whole frame, so region edges sample their real surroundings. Outside the regions the frame is copied through.
- **Between UI layers:** `UiDrawItem::Layer` orders the UI (lower first, list order within a layer). Inside one document, `UiStyle::Layer` puts a subtree in another layer (nearest ancestor-or-self with a nonzero value; popups and tooltips follow their anchor, tooltip target or the node focused when they opened); a quad draws in layer `item.Layer + node layer`, so one document's HUD and menus can sit on either side of the blur. With `Blur.AfterUiLayer = L` the blur runs after the layers `<= L` instead of before all UI, so e.g. a HUD at layer 0 is blurred with the scene and a menu at layer 1 stays sharp on top (`AfterUiLayer = 0`). Unset (the default) blurs before any UI. Strength 0 still records nothing.
- **Both back ends** (the passes are ordinary runtime compute programs). `RenderStats::BlurLevels` reports the levels a frame used (0 = off).

## Screen looks

`RenderSettings::Looks` (`ScreenLookSettings.h`) holds editing looks for montage work, recorded by `ScreenLooks` after tone mapping, before the display-referred render features, the screen blur and the screen effects pass (so the grade, fades and bars come after them). They work on the display-referred frame: thresholds compare its 0..1 brightness, and lighting math runs in linear light. With everything off (`ScreenLooks::Active` false) nothing is recorded. In order, each only when it is on:

- **Render mask** (`RenderMask.h`), only when an effect selects layers: one pass hashes the GPU scene's tagged rows (`RenderObjectFlags` bits 12-14, `WithRenderMask`), one pass maps the object id target to an R32Uint layer per pixel (`SceneMask.slang`). Untagged geometry is World, pixels with no geometry are Sky, and untagged overlay objects are Viewmodel.
- **Glow** (`Glow`): `Deep` sums eight scales (half size to 1/256) with the weight moving to the wide scales as `Radius` grows, normalized so the glow adds light without blowing out the frame (`GlowWeights`); simple uses one to five fine scales of equal weight (S_Glow-style). `Threshold` and `Knee`, `Exposure` (stops), `Tint`, `Saturation`, and `Mask` (only those layers glow). `RenderSettings::Effects.Glow` (the `montage_deep_glow` effect) maps onto a deep glow.
- **Halation** (red-orange bleed around highlights) and **film bloom** (a wide, soft haze screened over the frame), each its own blur chain.
- **God rays:** a 40-step radial blur toward the sun (or `Center`) from the bright pixels of the `Mask` layers (sky by default); depth decides what blocks.
- **Composite:** the chains and rays are added in one pass, with the **trails** (world-space polylines projected on the CPU, `ProjectTrails`, at most 1024 segments, depth tested, core plus halo).
- **Pixel sort:** runs of pixels inside [`Lower`, `Upper`] brightness along `Angle` become a gradient through the run's darkest, average and brightest colours (an approximation; up to about 112 taps per pixel inside a run, the one deliberately heavy look).
- **Datamosh:** the previous output is pushed along this frame's velocity in blocks, with `Refresh` of the new frame leaking in (a persistent RGBA8 history, valid only on consecutive frames).
- **Finish:** lens distortion (barrel or pincushion, with optics compensation that scales so no edge is uncovered), edge warp, edge-weighted chromatic aberration, then contrast curves (levels, S curve around a pivot, per-channel bends, matte).

Cost at 1080p: each chain is about 17 small dispatches (the largest at half size), the composite and the finish are one full-size pass each. A recording error disables the looks for the renderer's lifetime with one log line.

## Screen effects

`RenderSettings::Effects` holds edit and transition effects on the finished frame. They run in one pass, `ScreenEffects.slang`, after the screen blur when that runs before the UI (otherwise before the UI). When every effect is off (`Effects.Active()` is false) the pass isn't recorded and costs nothing. In linear light, in this order:

- **Streaks:** `MotionBlur` (streak length in pixels at 1080p, scaled with the height, at `MotionBlurAngle` degrees) and `ZoomBlur` (0..1 of the way to `ZoomCenter`). Both use 16 taps with a per-pixel jitter.
- **Chromatic aberration:** `ChromaticAberration`, the red/blue split at the corners as a fraction of the width.
- **Exposure:** `Exposure`, in stops.
- **Vignette:** `Vignette`, 0..1.
- **Flash:** `Flash`, a screen blend toward `FlashColor`.
- **Fade:** `Fade`, a cover of `FadeColor`.
- **Bars:** `Letterbox` (0..1) toward `LetterboxAspect`. The bars are top and bottom when the frame is narrower than the aspect, and at the sides when it is wider.

**Colour grade** (`RenderSettings::Grade`, `ColorGradeSettings`): in the same pass, display-referred (after tone mapping) in linear light, in this order: white balance (`Temperature`, `Tint`), lift, gain and gamma (RGB times master), `Contrast` around `Pivot`, `Saturation` and `Vibrance`, split toning (`ShadowTint`, `MidTint`, `HighlightTint`), the optional 3D LUT (`Lut`, a parsed `.cube` applied to the display encoding with trilinear filtering, mixed by `LutBlend`), the `Shoulder` highlight roll-off (by the largest channel, so hues hold), then `Grain` (seeded by `GrainSeed`) and `Sharpen` (skipped on frames with streaks). A neutral grade (`IsNeutral()`) skips the colour work. `ScreenGrade.h` has the parser (`ParseCubeLut`, `LoadCubeLut`) and `ApplyColorGrade`, the CPU reference the tests check.

**Screen-space FX** (`RenderSettings::Fx`): `Shockwaves` (refraction rings: `Radius` and `Thickness` in frame heights, `Strength`) push the sampled image outward around the ring; `Sparks` (`ScreenSparkBurst`) are additive streaks built on the CPU from `Seed` and `Age`, so a frame is the same however it was reached. Each sits at a world point projected through the frame's view-projection, or a screen point. At most 8 shockwaves and 512 sparks are drawn.

The pass runs when effects, a grade or FX are active (`ScreenEffectsActive`). `RenderStats::ScreenEffects` reports whether it ran. Replay sequences drive these settings through `Engine::ApplySequenceEffects` and `Engine::ApplySequenceFx` (see Replay.md).

## Motion blur

`RenderSettings::MotionBlur` (`Temporal/MotionBlurSettings.h`) blurs the scene along its motion. It runs on the HDR colour after TAA and before the `BeforePostProcess` features and the post stack, so bloom and tone mapping see the streaks. The `MotionBlur` field in `RenderSettings::Effects` is something else: a fixed-direction screen streak.

```cpp
auto& blur = settings.MotionBlur;
blur.Enabled = true;
blur.Mode = Swim::Render::MotionBlurMode::Object; // or Camera: the camera's own motion only
blur.Exposure = 0.5;   // shutter open time / time the velocity covers (180 degrees at a steady frame rate)
blur.Strength = 1;     // multiplies the streak length (0..4)
blur.MaxBlur = 64;     // longest streak, pixels at 1080p, scaled with the frame height (2..256)
blur.Samples = 12;     // taps per pixel, even, 4..32
```

**Method.** This is the reconstruction filter of McGuire et al. 2012, with the refinements of Jimenez 2014 and Guertin et al. 2014. Those are what Call of Duty: Advanced Warfare, Unreal, Unity HDRP and EEVEE-Next build on. The blur gathers from neighbours, so it streaks edges in both directions and is not limited to an object's own silhouette. Its cost depends only on resolution and sample count, not on scene complexity. `MotionBlur.slang` runs five compute passes:

1. **Prepare.**
   - Each pixel's motion is `ForwardPlusTargets::Velocity`, times the frame size, times `0.5 × Exposure × Strength`. That gives half the streak, and it is clamped to `MaxBlur / 2`.
   - Pixels with no velocity are reprojected from depth with the previous view-projection. That covers the sky, and in Camera mode every pixel except the first-person overlay layer.
   - The pass packs the motion with linear view depth.
2. **Tiles.** Two passes of a separable reduction give each tile its longest motion vector and its shortest length. The tile size is `max(8, ⌈MaxRadius⌉)` pixels, so no streak reaches past the neighbouring tiles.
3. **Neighbour max.** The longest vector in each tile's 3×3 neighbourhood.
4. **Gather.**
   - Pixels whose neighbourhood moves less than half a pixel are copied straight through. On a still frame that is almost everything.
   - Other pixels take `Samples` taps in mirrored pairs along the neighbourhood's dominant direction. When the pixel's own motion points another way, alternate pairs follow that (Guertin).
   - Each tap is weighted by soft depth comparison and by whether its motion covers the centre (Jimenez's foreground and background weights). Both taps of a pair take the larger weight where the background meets a moving edge, which avoids holes.
   - The leftover weight is filled with the centre colour.
   - Interleaved gradient noise jitters the taps and the tile lookup (up to a quarter tile), so tile edges and banding turn into fine noise that TAA and grain hide.

On a camera cut (`RenderFeatureView::Cut`), or when the blur is off, nothing is recorded.

**Cost.** `MotionBlurStreaksAMovingObject` (an `RHI.*.Smoke` test) prints the per-pass timings. On a laptop RTX 4070 at 1920×1080 with 12 samples:

| Case | Cost |
| --- | --- |
| One moving object | 0.15 to 0.2 ms (prepare about 0.06, gather about 0.07) |
| A camera turn (every pixel takes the full gather) | about 0.4 to 0.5 ms |

The tile passes read 1/64 of the frame or less. Gather reads one RGBA16 tap per sample, and only where the neighbourhood moves.

**Sources:**
- McGuire, Hennessy, Bukowski, Osman, "A Reconstruction Filter for Plausible Motion Blur", I3D 2012.
- Guertin, McGuire, Nowrouzezahrai, "A Fast and Stable Feature-Aware Motion Blur Filter", HPG 2014.
- Jimenez, "Next Generation Post Processing in Call of Duty: Advanced Warfare", SIGGRAPH 2014 Advances.
- The Blender EEVEE-Next motion blur module.
- The NVIDIA GameWorks motion blur sample.

Hybrid ray-traced blur (arXiv 2210.06159) and sub-frame rendering are more exact. They cost a frame per sample, so the edit's final renders use sub-frames instead (below).

**What it does not blur.**
- Particles write no velocity: they streak only through sub-frames.
- Transparent surfaces blur with whatever is behind them.
- A paused frame has no velocity, so it shows no blur.

### Sub-frame accumulation

`RenderSettings::Subframes` averages `Count` renders into one, for final renders:

```cpp
for (std::uint32_t i = 0; i < count; ++i)
{
    settings.Subframes = { count, i };   // render i of count, at the sub-frame's time
    // set the scene to the sub-frame time, Tick
}
// the frame after the last render (Index = Count - 1) holds the average
```

The average is taken in linear HDR before post, in a persistent RGBA32Float sum. A render with `Index = 0` restarts the sum. Earlier renders show the running average.

With the per-pixel blur on, each render can blur over its own slice of the shutter, so the slices join into one streak with no gaps. `Swim::Replay::ShutterSamples` gives the times and exposures. Sub-frames also blur what the velocity buffer misses: particles, transparency, shading changes and occlusion.

## Not yet

- Depth of field. AO, reflections and fog ([Screen-space effects](ScreenSpace.md), item 76) and TAA (item 75) run before this stack: `TemporalAntiAliasing`'s output is a valid `PostProcessFrame::Source` (see [Temporal anti-aliasing](TemporalAntiAliasing.md)).
- A 3D grading LUT before tone mapping (the sequence grade's LUT runs on the finished frame).
- Local exposure.
- Physical camera (aperture, shutter, ISO) presets.
- Writing to the swapchain, and HDR mastering metadata (`VK_EXT_hdr_metadata`). The engine wiring (item 56) connects the output to presentation.

## Tests

| Suite | What it proves |
| --- | --- |
| `Render.PostProcess.Reference` (10) | Binary16 rounding. Each tone mapper is monotonic, bounded, grey-preserving and matches known values (ACES at 18 % grey, PBR Neutral's toe and linear section, Reinhard's white point). sRGB and PQ against their standards (100 nits → 0.5081), round trips and BT.2020 white. Grading is the identity by default, and white balance, contrast pivot, CDL and saturation each behave as defined. Histogram bins, the black bin and percentile averaging. Exposure snap, asymmetric adaptation, convergence, compensation, clamps, fallbacks and manual mode. Bloom filters preserve constants, the threshold is continuous, and Karis tames fireflies. Full frames in all three encodings, with and without bloom and dither. Settings validation |
| `Render.PostProcessor` (4) | On the mock device: 12 dispatches for the full chain with correct group counts, pipelines and push constants (reset on the first frame and after `ResetExposureHistory`), the composite's bindings and output view. Manual exposure without bloom records 2 dispatches plus the stand-in upload, and a single bloom level reads its downsample directly. HDR selects the HDR composite. Every rejected frame |
| `ShaderCompiler.PostProcessLayout` (1) | All six programs match `PostProcessBindings` (types, push-constant sizes, thread groups), and `ExposureState` and `PostParams` equal the C++ records |
| `ShaderCompiler.GpuAvBudget` | The post programs stay below GPU-AV's 75 instrumented buffer accesses (composite 19) |
| Native `PostProcessMatchesTheCpuReference` | See below |

### Native smoke

`PostProcessMatchesTheCpuReference` uploads a wide-range HDR image: a ten-stop gradient, a black strip and emissive disks up to 1,500. It reads back every stage:

- **Histogram:** equal in total, and at most 0.1 % of pixels in a different bin (log2 ulps at bin edges).
- **Exposure state:** equal to `Post::UpdateExposure` over the GPU's histogram and previous state.
- **Bloom levels:** each level is recomputed from the GPU's own input level. Mismatches beyond half-precision tolerance are allowed on at most 0.1 % of values.
- **Output:** every texel equals `Post::CompositeTexel` with the GPU's exposure and bloom: SDR within one 8-bit step, HDR within 4·10⁻³.

Frames:

1. automatic exposure, sRGB with dither;
2. a 16× brighter image after 0.1 s: the exposure must move toward it without reaching it;
3. manual EV 4 with full grading, ACES and 3 bloom levels;
4. HDR10 after a history reset;
5. scRGB with Reinhard and no bloom;
6. a 1080p frame that prints pass timings.
