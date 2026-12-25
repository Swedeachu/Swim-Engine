# Live views

A live view is a camera of its own whose picture is a texture: a stadium's big screen, a security
monitor, a mirror-like display, a picture in the corner of the screen.
`Engine/Systems/Renderer/Runtime/LiveViews.h` is the whole interface.

```cpp
auto* views = Engine::GetLiveViews(scene.GetRenderServices()); // Null without a renderer: skip.

Engine::LiveViewDesc desc;
desc.Name = "Board";
desc.Width = 1280;
desc.Height = 720;
desc.Interval = 2;                      // A new picture every second frame at most.
const Engine::LiveViewHandle board = views->Create(desc);

Engine::MaterialDesc screen;            // On a mesh.
screen.BaseColor = { 0, 0, 0, 1 };
screen.Unlit = true;
screen.Emissive = { 4.0f, 4.0f, 4.0f }; // Brightness: against the frame's own exposure, 1 looks dim in daylight.
screen.EmissiveView = board;            // Or BaseColorView, for a lit picture.

Engine::LiveViewCamera camera;          // Every frame it moves; cut = true when the shot changes.
camera.Position = { 0, 3, 12 };
camera.LookAt({ 0, 1, 0 });
views->SetCamera(board, camera, cut);

if (const auto picture = views->GetImage(board); picture.Ready)
{
	image.Texture = picture.Texture;    // UiImage: picture in picture.
	image.Sampler = picture.Sampler;
}

views->Destroy(board);                  // When the scene exits.
```

Ask for `GetImage` again after `Resize`: a new size is a new texture. Release materials that name a
view before (or together with) the view; one that outlives it turns black.

## What a picture contains

The whole scene through the raster pipeline: opaque, masked and skinned surfaces, the sky, the sun
and local lights with shadow maps of the view's own, blended surfaces, exposure that adapts by
itself and the frame's tone mapping. It is drawn `Supersample` times larger and averaged down, with
mips, so a far-off screen does not shimmer. It has no screen-space effects, temporal
anti-aliasing, upscaling or motion blur.

When the frame is path traced the screens still show raster pictures; the path tracer samples them
as emission, so a screen lights its surroundings with what is on it.

## Cost

- At most one view is drawn a frame; several take turns, the longest waiting first. Ten views at
  60 frames a second get about six pictures a second each.
- `SetEnabled(false)` keeps the last picture and costs nothing. Turn views off while nobody can
  see their screens.
- With no view nothing is allocated or recorded.
- `Shadows`, `Transparent`, `ShadowResolution`, `Supersample` and `HiddenViewGroups` trade picture
  for time.

## Rules that hold

- A view is drawn at the end of a frame, after everything that shows it: a screen inside its own
  view shows the picture before.
- Every call is valid while a pipelined frame renders; it takes effect at the next extraction.
- A picture appears once it is complete. Until then a screen is black and `Ready` is false.
- A handle to a destroyed view is ignored everywhere.

`live.views` in the console lists the views, their sizes and how many pictures each drew. The scene
`StrikersNetLab` of `Projects/SuperStrikers` shows two screens and a corner picture.
