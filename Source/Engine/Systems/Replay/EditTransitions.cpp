#include "Engine/Systems/Replay/EditTransitions.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace Swim::Replay
{

	using Tooling::Json;

	namespace
	{

		EffectParamSpec Number(std::string id, std::string name, float value, float low, float high, std::string unit = {})
		{
			EffectParamSpec p;
			p.Id = std::move(id);
			p.Name = std::move(name);
			p.Default = value;
			p.Min = low;
			p.Max = high;
			p.Unit = std::move(unit);
			return p;
		}

		EffectParamSpec Angle(std::string id, std::string name, float value, float low = -180.0f, float high = 180.0f)
		{
			EffectParamSpec p = Number(std::move(id), std::move(name), value, low, high, "deg");
			p.Kind = EffectParamKind::Angle;
			return p;
		}

		EffectParamSpec Toggle(std::string id, std::string name, bool value)
		{
			EffectParamSpec p = Number(std::move(id), std::move(name), value ? 1.0f : 0.0f, 0.0f, 1.0f);
			p.Kind = EffectParamKind::Toggle;
			return p;
		}

		EffectParamSpec Color(std::string id, std::string name, Vec3 value, float high = 1.0f)
		{
			EffectParamSpec p;
			p.Id = std::move(id);
			p.Name = std::move(name);
			p.Kind = EffectParamKind::Color;
			p.DefaultColor = value;
			p.Max = high;
			return p;
		}

		std::vector<TransitionSpec> MakeLibrary()
		{
			std::vector<TransitionSpec> library;
			const auto add = [&](std::string id, std::string name, std::string category, std::string description, std::string thumbnail,
								 std::string program, std::vector<EffectParamSpec> params, double duration)
			{
				TransitionSpec t;
				t.Id = std::move(id);
				t.Name = std::move(name);
				t.Category = std::move(category);
				t.Description = std::move(description);
				t.Thumbnail = std::move(thumbnail);
				t.Program = std::move(program);
				t.Params = std::move(params);
				t.DefaultDuration = duration;
				library.push_back(std::move(t));
			};

			add("cross_dissolve", "Cross Dissolve", "Dissolve", "The outgoing picture fades into the incoming one.", "dissolve",
				"TransitionCrossDissolve", { Toggle("film", "Film Dissolve (linear light)", false) }, 1.0);
			add("dip_to_black", "Dip to Black", "Dissolve", "Fades out to black, then in from it.", "dip_black", "TransitionDip",
				{ Color("color", "Color", { 0.0f, 0.0f, 0.0f }), Number("hold", "Hold", 0.1f, 0.0f, 0.9f) }, 1.0);
			add("dip_to_white", "Dip to White", "Dissolve", "Fades out to white, then in from it.", "dip_white", "TransitionDip",
				{ Color("color", "Color", { 1.0f, 1.0f, 1.0f }), Number("hold", "Hold", 0.1f, 0.0f, 0.9f) }, 1.0);
			add("whip_pan", "Whip Pan", "Motion", "A fast camera pan with motion blur from one shot onto the next.", "whip",
				"TransitionWhipPan",
				{ Angle("angle", "Direction", 0.0f), Number("blur", "Motion Blur", 1.0f, 0.0f, 3.0f),
					Number("bounce", "Bounce", 0.3f, 0.0f, 1.0f) },
				0.4);
			add("zoom_punch", "Zoom Blur Punch", "Zoom", "Rushes into the outgoing shot and lands on the next with a radial blur.", "zoom",
				"TransitionZoomPunch",
				{ Number("zoom", "Zoom", 1.5f, 0.0f, 4.0f), Number("blur", "Blur", 1.0f, 0.0f, 3.0f),
					Number("center_x", "Center X", 0.5f, 0.0f, 1.0f), Number("center_y", "Center Y", 0.5f, 0.0f, 1.0f),
					Number("flash", "Flash", 0.25f, 0.0f, 1.0f) },
				0.5);
			add("glitch", "Glitch", "Glitch", "Digital break-up: displaced slices, blocks and an RGB split.", "glitch", "TransitionGlitch",
				{ Number("amount", "Amount", 1.0f, 0.0f, 2.0f), Number("block", "Block Size", 0.06f, 0.01f, 0.3f),
					Number("rgb_split", "RGB Split", 0.015f, 0.0f, 0.08f) },
				0.5);
			add("light_leak", "Light Leak Flash", "Light", "A burst of warm light leaks across the frame and hides the change.", "leak",
				"TransitionLightLeak",
				{ Color("color", "Color", { 1.0f, 0.55f, 0.2f }, 4.0f), Number("intensity", "Intensity", 1.5f, 0.0f, 4.0f),
					Number("drift", "Drift", 1.0f, -1.0f, 1.0f) },
				0.8);
			add("luma_wipe", "Luma Wipe", "Wipe", "The next shot shows through the brightest parts first and spreads into the shadows.",
				"luma", "TransitionLumaWipe",
				{ Number("softness", "Softness", 0.1f, 0.01f, 0.5f), Toggle("invert", "Invert", false),
					Toggle("matte_incoming", "Matte From Incoming", false), Number("glow", "Edge Glow", 0.3f, 0.0f, 1.0f) },
				1.0);
			add("depth_wipe", "Depth Wipe", "Wipe",
				"The next shot appears from behind the nearest thing in this one (a wall the camera passes) and spreads back to the "
				"horizon, using this shot's depth.",
				"luma", "TransitionDepthWipe",
				{ Number("near", "Start Distance", 1.0f, 0.05f, 50.0f), Number("far", "End Distance", 80.0f, 1.0f, 2000.0f),
					Number("softness", "Softness", 0.6f, 0.02f, 4.0f), Toggle("reverse", "Far First", false),
					Number("glow", "Edge Glow", 0.4f, 0.0f, 2.0f), Color("glow_color", "Edge Color", { 1.0f, 0.8f, 0.5f }) },
				0.8);
			add("spin", "Spin Blur", "Motion", "The picture whips round with a rotational blur onto the next shot.", "spin",
				"TransitionSpin",
				{ Angle("turn", "Turn", 180.0f, 0.0f, 720.0f), Number("blur", "Blur", 1.0f, 0.0f, 3.0f),
					Number("zoom", "Zoom", 0.3f, 0.0f, 1.0f), Toggle("counter_clockwise", "Counter-clockwise", false) },
				0.5);
			// Dissolve.
			add("additive_dissolve", "Additive Dissolve", "Dissolve", "The two shots add together as light, brightest in the middle.",
				"additive", "TransitionAdditiveDissolve", { Number("overlap", "Overlap", 1.0f, 0.0f, 1.0f) }, 1.0);
			add("dither_dissolve", "Dither Dissolve", "Dissolve",
				"The next shot replaces the last cell by cell in a random or ordered pattern.", "dither", "TransitionDitherDissolve",
				{ Number("cell_size", "Cell Size", 4.0f, 1.0f, 32.0f, "px"), Toggle("ordered", "Ordered Pattern", false),
					Number("softness", "Softness", 0.15f, 0.02f, 1.0f) },
				1.0);
			add("chromatic_dissolve", "Chromatic Dissolve", "Dissolve",
				"Red, green and blue cross over at different moments with a prismatic fringe.", "chromatic", "TransitionChromaticDissolve",
				{ Number("spread", "Spread", 0.2f, 0.0f, 0.8f), Number("fringe", "Fringe", 0.015f, 0.0f, 0.08f),
					Toggle("reverse", "Blue Leads", false) },
				1.0);
			add("cloud_dissolve", "Cloud Dissolve", "Dissolve", "The next shot drifts in through soft clouds of smoke.", "clouds",
				"TransitionCloudDissolve",
				{ Number("scale", "Scale", 3.0f, 0.5f, 12.0f), Number("softness", "Softness", 0.25f, 0.02f, 1.0f),
					Number("drift", "Drift", 1.0f, 0.0f, 3.0f), Number("glow", "Edge Glow", 0.2f, 0.0f, 1.0f) },
				1.2);

			// Blur.
			add("defocus_dissolve", "Defocus Dissolve", "Blur", "The lens racks out of focus, the shots change, and it racks back in.",
				"defocus", "TransitionDefocusDissolve",
				{ Number("radius", "Blur Radius", 0.025f, 0.0f, 0.08f), Number("bokeh", "Bokeh", 1.0f, 0.0f, 3.0f),
					Number("breathing", "Breathing", 1.0f, 0.0f, 3.0f) },
				1.0);
			add("directional_blur", "Directional Blur", "Blur", "The picture smears along one direction and sharpens on the next shot.",
				"blur", "TransitionDirectionalBlur",
				{ Angle("angle", "Direction", 0.0f), Number("length", "Blur Length", 0.12f, 0.0f, 0.4f),
					Number("drift", "Drift", 1.0f, 0.0f, 3.0f) },
				0.6);

			// Motion.
			add("push", "Push", "Motion", "The next shot slides in and pushes the last one out, with motion blur.", "push",
				"TransitionPush",
				{ Angle("angle", "Direction", 0.0f), Number("blur", "Motion Blur", 1.0f, 0.0f, 3.0f),
					Number("shadow", "Edge Shadow", 0.5f, 0.0f, 1.0f) },
				0.6);
			add("stretch", "Stretch", "Motion", "The picture stretches out from its centre into a streak and snaps back on the next.",
				"stretch", "TransitionStretch",
				{ Angle("angle", "Axis", 0.0f), Number("amount", "Amount", 1.0f, 0.0f, 3.0f),
					Number("blur", "Motion Blur", 1.0f, 0.0f, 3.0f) },
				0.5);
			add("camera_shake", "Camera Shake", "Motion", "A hit shakes the camera, with motion blur, and the shots change on the peak.",
				"shake", "TransitionCameraShake",
				{ Number("amount", "Amount", 0.04f, 0.0f, 0.15f), Number("frequency", "Frequency", 12.0f, 1.0f, 30.0f, "Hz"),
					Angle("roll", "Roll", 2.0f, 0.0f, 15.0f), Number("blur", "Motion Blur", 1.0f, 0.0f, 3.0f) },
				0.6);

			// Zoom.
			add("zoom_out", "Zoom Out Blur", "Zoom", "Pulls away from the outgoing shot and lands on the next with a radial blur.",
				"zoom_out", "TransitionZoomOut",
				{ Number("zoom", "Zoom", 1.0f, 0.0f, 4.0f), Number("blur", "Blur", 1.0f, 0.0f, 3.0f),
					Number("center_x", "Center X", 0.5f, 0.0f, 1.0f), Number("center_y", "Center Y", 0.5f, 0.0f, 1.0f),
					Number("flash", "Flash", 0.15f, 0.0f, 1.0f) },
				0.5);
			add("cross_zoom", "Cross Zoom", "Zoom", "One continuous push in, the two shots dissolving at its fastest point.", "zoom",
				"TransitionCrossZoom",
				{ Number("zoom", "Zoom", 1.0f, 0.0f, 4.0f), Number("blur", "Blur", 1.0f, 0.0f, 3.0f),
					Number("center_x", "Center X", 0.5f, 0.0f, 1.0f), Number("center_y", "Center Y", 0.5f, 0.0f, 1.0f),
					Number("exposure", "Exposure Lift", 0.3f, 0.0f, 1.5f) },
				0.8);

			// Light.
			add("flash", "Flash", "Light", "A camera-flash burst of light with a soft bloom hides the cut.", "flash", "TransitionFlash",
				{ Color("color", "Color", { 1.0f, 1.0f, 1.0f }, 4.0f), Number("intensity", "Intensity", 1.5f, 0.0f, 4.0f),
					Number("rise", "Rise", 0.15f, 0.02f, 0.5f), Number("bloom", "Bloom", 0.5f, 0.0f, 2.0f) },
				0.6);
			add("flare_sweep", "Flare Sweep", "Light", "A lens flare with an anamorphic streak sweeps across and reveals the next shot.",
				"flare", "TransitionFlareSweep",
				{ Color("color", "Color", { 1.0f, 0.75f, 0.45f }, 4.0f), Number("intensity", "Intensity", 1.2f, 0.0f, 4.0f),
					Angle("angle", "Direction", 0.0f), Number("width", "Band Width", 0.08f, 0.01f, 0.4f) },
				0.9);
			add("glow_burn", "Glow Burn", "Light", "Highlights bloom and burn out towards white, then cool down on the next shot.", "glow",
				"TransitionGlowBurn",
				{ Color("color", "Glow Color", { 1.0f, 0.8f, 0.6f }, 4.0f), Number("intensity", "Intensity", 1.5f, 0.0f, 4.0f),
					Number("threshold", "Threshold", 0.4f, 0.0f, 0.95f), Number("radius", "Radius", 0.05f, 0.0f, 0.15f) },
				0.8);
			add("prism", "Prism", "Light", "Edges fan out into a spectrum around the cut and fold back together.", "prism",
				"TransitionPrism",
				{ Number("amount", "Spread", 0.08f, 0.0f, 0.25f), Angle("angle", "Direction", 0.0f), Toggle("radial", "Radial", true) },
				0.6);
			add("lens_dirt", "Lens Dirt Flash", "Light", "A bright light crosses the lens and lights up its dust and smudges.", "dirt",
				"TransitionLensDirt",
				{ Color("color", "Color", { 1.0f, 0.85f, 0.65f }, 4.0f), Number("intensity", "Intensity", 1.5f, 0.0f, 4.0f),
					Number("dirt", "Dirt", 0.6f, 0.0f, 1.0f), Number("path", "Light Path", 1.0f, -1.0f, 1.0f) },
				0.9);
			add("film_burn", "Film Burn", "Light", "The film overheats and burns through to the next shot with glowing edges.", "burn",
				"TransitionFilmBurn",
				{ Color("color", "Burn Color", { 1.0f, 0.45f, 0.12f }, 4.0f), Number("intensity", "Intensity", 1.2f, 0.0f, 4.0f),
					Number("scale", "Scale", 3.0f, 0.5f, 10.0f), Number("softness", "Softness", 0.1f, 0.02f, 0.5f) },
				1.2);

			// Distort.
			add("ripple", "Ripple", "Distort", "Rings of waves spread from a point and reveal the next shot inside them.", "ripple",
				"TransitionRipple",
				{ Number("amplitude", "Amplitude", 0.03f, 0.0f, 0.1f), Number("frequency", "Frequency", 10.0f, 2.0f, 40.0f),
					Number("center_x", "Center X", 0.5f, 0.0f, 1.0f), Number("center_y", "Center Y", 0.5f, 0.0f, 1.0f),
					Number("shine", "Shine", 1.0f, 0.0f, 3.0f) },
				1.0);
			add("swirl", "Swirl", "Distort", "The picture twists into a whirlpool and the next shot unwinds out of it.", "swirl",
				"TransitionSwirl",
				{ Angle("twist", "Twist", 360.0f, -1080.0f, 1080.0f), Number("radius", "Radius", 0.7f, 0.05f, 2.0f),
					Number("center_x", "Center X", 0.5f, 0.0f, 1.0f), Number("center_y", "Center Y", 0.5f, 0.0f, 1.0f),
					Number("blur", "Blur", 1.0f, 0.0f, 3.0f) },
				0.8);
			add("lens_warp", "Lens Warp", "Distort",
				"The picture bulges as through a fisheye, with colour fringes, and relaxes on the next.", "warp", "TransitionLensWarp",
				{ Number("strength", "Strength", 1.0f, 0.0f, 1.2f), Number("fringe", "Chromatic Fringe", 0.5f, 0.0f, 2.0f),
					Number("vignette", "Vignette", 0.5f, 0.0f, 1.0f) },
				0.6);
			add("liquid", "Liquid", "Distort", "The picture melts into flowing liquid that settles into the next shot.", "liquid",
				"TransitionLiquid",
				{ Number("amount", "Amount", 0.04f, 0.0f, 0.15f), Number("scale", "Scale", 1.5f, 0.3f, 6.0f),
					Number("softness", "Softness", 0.3f, 0.02f, 1.0f) },
				1.2);
			add("pixelate", "Pixelate", "Distort", "The picture breaks into growing blocks and resolves into the next shot.", "pixelate",
				"TransitionPixelate", { Number("size", "Largest Block", 0.06f, 0.005f, 0.2f), Number("steps", "Steps", 8.0f, 0.0f, 20.0f) },
				0.8);
			add("kaleidoscope", "Kaleidoscope", "Distort", "The picture folds into turning mirrored segments and unfolds as the next.",
				"kaleidoscope", "TransitionKaleidoscope",
				{ Number("segments", "Segments", 6.0f, 2.0f, 16.0f), Angle("turn", "Turn", 90.0f, -360.0f, 360.0f),
					Number("zoom", "Zoom", 0.5f, 0.0f, 3.0f) },
				1.0);

			// Wipe.
			add("soft_wipe", "Soft Wipe", "Wipe", "A feathered edge crosses the frame at any angle, with an optional glow.", "wipe",
				"TransitionSoftWipe",
				{ Angle("angle", "Direction", 0.0f), Number("softness", "Softness", 0.12f, 0.0f, 0.5f),
					Number("glow", "Edge Glow", 0.3f, 0.0f, 2.0f), Color("glow_color", "Glow Color", { 1.0f, 0.9f, 0.75f }, 4.0f) },
				0.8);
			add("clock_wipe", "Clock Wipe", "Wipe", "A hand sweeps round like a clock and the next shot fills in behind it.", "clock",
				"TransitionClockWipe",
				{ Number("softness", "Softness", 0.01f, 0.0f, 0.2f), Number("center_x", "Center X", 0.5f, 0.0f, 1.0f),
					Number("center_y", "Center Y", 0.5f, 0.0f, 1.0f), Toggle("counter_clockwise", "Counter-clockwise", false),
					Angle("start", "Start Angle", 0.0f) },
				1.0);
			add("blinds", "Blinds", "Wipe", "Slats open one after another like venetian blinds.", "blinds", "TransitionBlinds",
				{ Number("slats", "Slats", 10.0f, 2.0f, 40.0f), Angle("angle", "Direction", 0.0f),
					Number("stagger", "Stagger", 0.2f, 0.0f, 0.9f), Number("softness", "Softness", 0.1f, 0.0f, 1.0f),
					Number("shadow", "Shadow", 0.5f, 0.0f, 1.0f) },
				0.8);
			add("split", "Split", "Wipe", "The picture splits down the middle and its halves slide apart onto the next shot.", "split",
				"TransitionSplit",
				{ Angle("angle", "Direction", 0.0f, -90.0f, 90.0f), Number("blur", "Motion Blur", 0.6f, 0.0f, 3.0f),
					Number("depth", "Depth", 1.0f, 0.0f, 3.0f), Number("shadow", "Shadow", 0.6f, 0.0f, 1.0f) },
				0.7);

			// Shape.
			add("iris", "Iris", "Shape", "The next shot opens out from a point in a growing circle with a ring of light.", "iris",
				"TransitionIris",
				{ Number("center_x", "Center X", 0.5f, 0.0f, 1.0f), Number("center_y", "Center Y", 0.5f, 0.0f, 1.0f),
					Number("softness", "Softness", 0.01f, 0.0f, 0.2f), Number("glow", "Ring Glow", 0.3f, 0.0f, 2.0f),
					Color("glow_color", "Ring Color", { 1.0f, 0.9f, 0.75f }, 4.0f), Toggle("close", "Close", false) },
				0.8);
			add("shape_reveal", "Shape Reveal", "Shape", "The next shot opens inside a growing, turning polygon or star.", "shape",
				"TransitionShapeReveal",
				{ Number("sides", "Sides", 5.0f, 3.0f, 12.0f), Toggle("star", "Star", true), Angle("turn", "Turn", 90.0f, -360.0f, 360.0f),
					Number("softness", "Softness", 0.004f, 0.0f, 0.1f), Number("border", "Border", 0.008f, 0.0f, 0.05f),
					Color("border_color", "Border Color", { 1.0f, 1.0f, 1.0f }) },
				0.9);
			add("tiles", "Tiles", "Shape", "A wave of squares opens across the frame, turning as they grow.", "tiles", "TransitionTiles",
				{ Number("rows", "Rows", 8.0f, 2.0f, 24.0f), Number("stagger", "Stagger", 0.6f, 0.0f, 0.95f),
					Angle("angle", "Direction", 30.0f), Angle("turn", "Turn", 90.0f, -180.0f, 180.0f),
					Number("softness", "Softness", 0.05f, 0.0f, 0.5f) },
				1.0);

			// Glitch.
			add("rgb_shift", "RGB Shift", "Glitch", "The colour channels tear apart with jittering slices and snap back on the next shot.",
				"rgb", "TransitionRgbShift",
				{ Number("amount", "Amount", 0.05f, 0.0f, 0.2f), Angle("angle", "Direction", 0.0f),
					Number("smear", "Smear", 0.7f, 0.0f, 1.0f), Number("jitter", "Slice Jitter", 0.5f, 0.0f, 1.0f) },
				0.4);
			add("data_mosh", "Data Mosh", "Glitch",
				"The next shot's motion drags the last one's pixels around in blocks until it refreshes.", "mosh", "TransitionDataMosh",
				{ Number("amount", "Amount", 0.08f, 0.0f, 0.3f), Number("block", "Block Size", 24.0f, 8.0f, 64.0f, "px"),
					Number("residue", "Residue", 0.5f, 0.0f, 2.0f) },
				1.2);
			add("vhs", "VHS", "Glitch", "Tape tracking trouble: wobbling lines, a noise band, colour bleed and a vertical roll.", "vhs",
				"TransitionVhs",
				{ Number("amount", "Amount", 1.0f, 0.0f, 2.0f), Toggle("roll", "Vertical Roll", true),
					Number("noise", "Noise", 0.5f, 0.0f, 2.0f), Number("bleed", "Colour Bleed", 1.0f, 0.0f, 1.0f) },
				0.8);
			add("tv_power", "TV Power", "Glitch", "An old tube switches off to a glowing line and dot, and back on.", "tv",
				"TransitionTvPower", { Number("glow", "Glow", 1.0f, 0.0f, 3.0f), Number("hold", "Hold", 0.1f, 0.0f, 0.5f) }, 0.8);

			// 3D.
			add("flip", "Flip", "3D", "The picture is a card that flips over in perspective onto the next shot.", "flip", "TransitionFlip",
				{ Toggle("horizontal", "Horizontal Axis", false), Number("fov", "Field of View", 40.0f, 10.0f, 100.0f, "deg"),
					Number("depth", "Depth", 0.4f, 0.0f, 1.5f), Number("shading", "Shading", 0.6f, 0.0f, 1.0f),
					Color("background", "Background", { 0.0f, 0.0f, 0.0f }) },
				0.8);
			add("cube_spin", "Cube Spin", "3D", "The two shots are sides of a cube that turns in perspective.", "cube",
				"TransitionCubeSpin",
				{ Number("direction", "Direction (left, right, up, down)", 0.0f, 0.0f, 3.0f),
					Number("fov", "Field of View", 40.0f, 10.0f, 100.0f, "deg"), Number("depth", "Depth", 0.15f, 0.0f, 1.0f),
					Number("shading", "Shading", 0.6f, 0.0f, 1.0f), Number("blur", "Motion Blur", 0.5f, 0.0f, 3.0f),
					Color("background", "Background", { 0.0f, 0.0f, 0.0f }) },
				0.8);
			add("page_turn", "Page Turn", "3D", "The picture curls up and turns over like a page, revealing the next shot.", "page",
				"TransitionPageTurn",
				{ Angle("angle", "Direction", 20.0f), Number("radius", "Curl Radius", 0.08f, 0.02f, 0.3f),
					Number("print", "Underside Print", 0.4f, 0.0f, 1.0f), Number("shadow", "Shadow", 0.6f, 0.0f, 1.0f) },
				1.0);
			add("parallax_slide", "Parallax Slide", "3D",
				"The next shot slides in over the last as a nearer layer, with parallax and shadow.", "parallax", "TransitionParallaxSlide",
				{ Angle("angle", "Direction", 0.0f), Number("parallax", "Parallax", 0.3f, 0.0f, 1.0f),
					Number("shadow", "Shadow", 0.6f, 0.0f, 1.0f), Number("blur", "Motion Blur", 1.0f, 0.0f, 3.0f),
					Number("dim", "Dim", 0.5f, 0.0f, 1.0f) },
				0.7);
			add("doorway", "Doorway", "3D", "The picture opens like a pair of doors onto the next shot.", "doorway", "TransitionDoorway",
				{ Angle("open", "Opening", 100.0f, 10.0f, 170.0f), Number("fov", "Field of View", 50.0f, 10.0f, 100.0f, "deg"),
					Number("depth", "Depth", 1.0f, 0.0f, 3.0f), Number("shading", "Shading", 0.6f, 0.0f, 1.0f) },
				1.0);
			// Edit Pack: beat-cut camera moves. Each cuts at its midpoint, so centre it on the beat.
			const auto intensity = [](float value = 1.0f)
			{
				return Number("intensity", "Intensity", value, 0.0f, 3.0f);
			};
			const auto blur = [](float value = 1.0f)
			{
				return Number("blur", "Motion Blur", value, 0.0f, 3.0f);
			};
			add("beat_zoom_in_out", "Smooth Zoom In-Out", "Edit Pack",
				"Zooms into the outgoing shot, cuts at the peak and pulls out of the next with an overshoot.", "zoom",
				"TransitionBeatZoomInOut",
				{ intensity(), blur(), Number("overshoot", "Overshoot", 0.5f, 0.0f, 2.0f), Number("center_x", "Center X", 0.5f, 0.0f, 1.0f),
					Number("center_y", "Center Y", 0.5f, 0.0f, 1.0f) },
				0.6);
			add("beat_zoom_shake", "Zoom Shake", "Edit Pack",
				"A zoom punch into the cut, then a decaying shake and roll with an RGB split on the beat.", "shake",
				"TransitionBeatZoomShake",
				{ intensity(), blur(), Number("shake", "Shake", 1.0f, 0.0f, 3.0f), Number("rgb_split", "RGB Split", 1.0f, 0.0f, 3.0f) },
				0.6);
			add("beat_zoom_bounce", "Zoom Bounce", "Edit Pack", "The next shot lands zoomed in and springs back with an elastic bounce.",
				"zoom", "TransitionBeatZoomBounce",
				{ intensity(), blur(), Number("bounces", "Bounces", 3.0f, 0.5f, 6.0f),
					Number("springiness", "Springiness", 0.5f, 0.0f, 1.0f) },
				0.7);
			add("beat_rotation_zoom", "Rotation Zoom", "Edit Pack", "The camera rolls and pushes in through the cut in one move.", "spin",
				"TransitionBeatRotationZoom",
				{ intensity(), blur(), Angle("turn", "Turn", 90.0f, 0.0f, 720.0f),
					Toggle("counter_clockwise", "Counter-clockwise", false) },
				0.6);
			add("beat_earthquake", "3D Shake", "Edit Pack",
				"An earthquake hit: the camera jolts, rolls and tilts in perspective around the cut.", "shake", "TransitionBeatEarthquake",
				{ intensity(), blur(), Number("frequency", "Frequency", 14.0f, 1.0f, 40.0f), Angle("tilt", "Tilt", 6.0f, 0.0f, 20.0f) },
				0.7);
			add("beat_velocity_slide", "Velocity Slide", "Edit Pack",
				"A fast slide with a heavy streak that stops on the next shot with a bounce.", "push", "TransitionBeatVelocitySlide",
				{ intensity(), blur(), Angle("angle", "Direction", 0.0f), Number("bounce", "Bounce", 0.6f, 0.0f, 2.0f) }, 0.5);
			add("beat_warp_zoom", "Warp Zoom", "Edit Pack",
				"Pushes in as the lens bulges like a fisheye, cuts at the peak and relaxes on the next shot.", "warp",
				"TransitionBeatWarpZoom", { intensity(), blur(), Number("bulge", "Bulge", 0.6f, 0.0f, 1.0f) }, 0.6);
			add("beat_flash_zoom", "Flash Zoom", "Edit Pack",
				"A flash with a highlight bloom on the beat, and a zoom kick into the next shot.", "flash", "TransitionBeatFlashZoom",
				{ intensity(), blur(), Number("flash", "Flash", 1.0f, 0.0f, 3.0f),
					Color("color", "Flash Color", { 1.0f, 1.0f, 1.0f }, 4.0f) },
				0.5);
			add("beat_rgb_zoom", "RGB Split Zoom", "Edit Pack", "A zoom punch whose colour channels zoom apart, widest on the beat.", "rgb",
				"TransitionBeatRgbZoom", { intensity(), blur(), Number("rgb_split", "RGB Split", 1.0f, 0.0f, 3.0f) }, 0.5);
			add("beat_shake_blur", "Shake Blur", "Edit Pack", "A hard, jerky shake around the cut, each jolt streaked by its own blur.",
				"shake", "TransitionBeatShakeBlur",
				{ intensity(), blur(), Number("frequency", "Frequency", 20.0f, 1.0f, 60.0f), Angle("roll", "Roll", 3.0f, 0.0f, 20.0f) },
				0.5);
			add("beat_pulse", "Pulse", "Edit Pack", "A beat hit: a quick scale pump and exposure lift that springs back.", "zoom",
				"TransitionBeatPulse", { intensity(), blur(), Number("bounce", "Bounce", 0.5f, 0.0f, 2.0f) }, 0.4);
			add("beat_spin_360", "Spin 360", "Edit Pack", "A full camera roll through the cut with a rotational blur.", "spin",
				"TransitionBeatSpin360",
				{ Number("intensity", "Turns", 1.0f, 0.25f, 4.0f), blur(), Number("zoom", "Zoom", 0.3f, 0.0f, 1.0f),
					Toggle("counter_clockwise", "Counter-clockwise", false) },
				0.6);
			add("beat_glitch_zoom", "Glitch Zoom", "Edit Pack", "A zoom punch that tears into slices and slips its colours on the beat.",
				"glitch", "TransitionBeatGlitchZoom",
				{ intensity(), blur(), Number("tear", "Tear", 1.0f, 0.0f, 3.0f), Number("rgb_split", "RGB Split", 1.0f, 0.0f, 3.0f) }, 0.5);
			// Montage: game-montage moves (swipes, swings, shakes, twitches, light hits). Each cuts at its midpoint.
			const auto direction = [](float value = 0.0f)
			{
				return Number("direction", "Direction (0 right, clockwise in 45 degree steps)", value, 0.0f, 7.0f);
			};
			add("montage_swipe", "Smooth Swipe", "Montage",
				"A fast swipe with a heavy directional streak and a smooth settle, in 8 directions.", "push", "TransitionMontageSwipe",
				{ Number("intensity", "Distance", 1.0f, 0.0f, 3.0f), blur(1.2f), direction(),
					Number("sharpness", "Sharpness", 4.0f, 1.5f, 8.0f) },
				0.5);
			add("montage_perspective_swipe", "Perspective Swipe", "Montage", "A swipe where the camera turns slightly into the move.",
				"push", "TransitionMontagePerspectiveSwipe",
				{ Number("intensity", "Distance", 1.0f, 0.0f, 3.0f), blur(1.2f), direction(), Angle("turn", "Turn", 15.0f, 0.0f, 45.0f) },
				0.5);
			add("montage_shake_swipe", "Shake Swipe", "Montage", "A swipe that lands in a decaying shake.", "shake",
				"TransitionMontageShakeSwipe",
				{ Number("intensity", "Distance", 1.0f, 0.0f, 3.0f), blur(1.2f), direction(), Number("shake", "Shake", 1.0f, 0.0f, 3.0f) },
				0.6);
			add("montage_swing", "Camera Swing", "Montage", "The camera turns in perspective through the cut, like a swinging pan or tilt.",
				"swing", "TransitionMontageSwing",
				{ intensity(), blur(), Toggle("vertical", "Vertical (tilt)", false), Angle("angle", "Angle", 40.0f, 0.0f, 70.0f),
					Toggle("reverse", "Reverse", false) },
				0.6);
			add("montage_roll_swipe", "Roll Swipe", "Montage", "A swipe with a camera roll that levels out on the next shot.", "spin",
				"TransitionMontageRollSwipe",
				{ Number("intensity", "Distance", 1.0f, 0.0f, 3.0f), blur(1.2f), direction(), Angle("roll", "Roll", 25.0f, -90.0f, 90.0f) },
				0.5);
			add("montage_squash_swipe", "Squash Swipe", "Montage", "A swipe that stretches with speed and squashes as it lands.", "stretch",
				"TransitionMontageSquashSwipe",
				{ Number("intensity", "Distance", 1.0f, 0.0f, 3.0f), blur(1.2f), direction(),
					Number("squash", "Squash & Stretch", 1.0f, 0.0f, 3.0f) },
				0.5);
			add("montage_twitch", "Twitch", "Montage", "Quick random jolts of position, scale, light and colour around the cut.", "glitch",
				"TransitionMontageTwitch",
				{ intensity(), blur(), Number("jolts", "Jolts", 6.0f, 1.0f, 24.0f), Number("light", "Light", 1.0f, 0.0f, 3.0f),
					Number("colour", "Colour", 1.0f, 0.0f, 3.0f), Number("window", "Window", 0.5f, 0.05f, 1.0f) },
				0.8);
			add("montage_wiggle", "Wiggle Shake", "Montage",
				"A handheld wiggle that builds into a violent shake on the cut and calms down.", "shake", "TransitionMontageWiggle",
				{ intensity(), blur(), Number("frequency", "Frequency", 10.0f, 1.0f, 40.0f), Angle("roll", "Roll", 3.0f, 0.0f, 20.0f),
					Number("handheld", "Handheld", 0.15f, 0.0f, 1.0f) },
				1.0);
			add("montage_s_shake", "S-Shake", "Montage",
				"The camera snaps back and forth frame by frame with a slight roll, blurred per frame.", "shake", "TransitionMontageSShake",
				{ intensity(), blur(), Number("frames", "Frames", 12.0f, 2.0f, 48.0f), Angle("roll", "Roll", 2.0f, 0.0f, 15.0f) }, 0.8);
			add("montage_turbulent", "Turbulent Displace", "Montage",
				"The picture boils with turbulent displacement (or rolling waves) through the cut.", "liquid", "TransitionMontageTurbulent",
				{ intensity(), blur(), Number("scale", "Scale", 3.0f, 0.2f, 12.0f), Toggle("waves", "Waves", false) }, 0.8);
			add("montage_chromatic_swipe", "Chromatic Swipe", "Montage", "A swipe whose colour channels arrive a moment apart.", "rgb",
				"TransitionMontageChromaticSwipe",
				{ Number("intensity", "Distance", 1.0f, 0.0f, 3.0f), blur(), direction(),
					Number("delay", "Channel Delay", 0.4f, 0.0f, 2.0f) },
				0.6);
			add("montage_flare_hit", "Flare Hit", "Montage", "An optical flare sweeps across and bursts into a glow on the cut.", "flare",
				"TransitionMontageFlareHit",
				{ intensity(), blur(), Color("color", "Flare Color", { 1.0f, 0.8f, 0.55f }, 4.0f),
					Number("glow", "Glow Burst", 1.0f, 0.0f, 3.0f) },
				0.8);
			add("montage_deep_glow", "Deep Glow Flash", "Montage", "The highlights erupt into a deep, layered glow that peaks on the cut.",
				"glow", "TransitionMontageDeepGlow",
				{ intensity(), Number("blur", "Glow Size", 1.0f, 0.05f, 3.0f), Number("threshold", "Threshold", 0.5f, 0.0f, 1.0f),
					Color("tint", "Tint", { 1.0f, 0.7f, 0.45f }, 4.0f) },
				0.7);
			add("montage_blur_flicker", "Blur Flicker", "Montage", "A blur dissolve with the exposure flickering like a failing lens.",
				"defocus", "TransitionMontageBlurFlicker",
				{ Number("intensity", "Flicker", 1.0f, 0.0f, 3.0f), Number("blur", "Blur", 1.0f, 0.0f, 3.0f) }, 0.8);
			add("montage_strobe", "Strobe Cut", "Montage",
				"The shots flash back and forth a few times around the cut before the next one holds.", "flash", "TransitionMontageStrobe",
				{ Number("intensity", "Flash", 1.0f, 0.0f, 3.0f), Number("blur", "Softness", 0.3f, 0.0f, 1.0f),
					Number("alternations", "Alternations", 3.0f, 1.0f, 8.0f), Number("window", "Window", 0.3f, 0.05f, 1.0f) },
				0.6);
			add("montage_letterbox", "Letterbox Snap", "Montage",
				"Cinematic bars slam in on the beat with a camera jolt, or shut like a shutter.", "bars", "TransitionMontageLetterbox",
				{ Number("intensity", "Impact", 1.0f, 0.0f, 3.0f), blur(), Number("aspect", "Bar Aspect", 2.39f, 1.0f, 4.0f),
					Toggle("close", "Close Fully", false), Color("color", "Bar Color", { 0.0f, 0.0f, 0.0f }) },
				1.0);
			return library;
		}

		void SetParam(const TransitionSpec& spec, Transition& t, std::string_view id, const Json& value)
		{
			const EffectParamSpec* p = spec.FindParam(id);

			if (!p)
			{
				throw std::invalid_argument(spec.Id + " has no parameter " + std::string(id));
			}

			if (p->Kind == EffectParamKind::Color)
			{
				if (!value.IsArray() || value.Size() != 3)
				{
					throw std::invalid_argument(p->Id + " is a colour: give [r, g, b]");
				}

				Vec3 c = Vec3FromJson(value);

				for (float& channel : c)
				{
					channel = std::clamp(std::isfinite(channel) ? channel : 0.0f, 0.0f, p->Max);
				}

				t.Colors[p->Id] = c;
				return;
			}

			if (value.IsBool())
			{
				t.Numbers[p->Id] = value.AsBool() ? 1.0f : 0.0f;
				return;
			}

			if (!value.IsNumber() || !std::isfinite(value.AsNumber()))
			{
				throw std::invalid_argument(p->Id + " is a number");
			}

			t.Numbers[p->Id] = std::clamp(value.AsFloat(), p->Min, p->Max);
		}

	} // namespace

	const EffectParamSpec* TransitionSpec::FindParam(std::string_view id) const
	{
		const auto found = std::find_if(Params.begin(), Params.end(),
			[&](const EffectParamSpec& p)
			{
				return p.Id == id;
			});
		return found == Params.end() ? nullptr : &*found;
	}

	const std::vector<TransitionSpec>& TransitionLibrary()
	{
		static const std::vector<TransitionSpec> library = MakeLibrary();
		return library;
	}

	const TransitionSpec* FindTransition(std::string_view id)
	{
		for (const TransitionSpec& t : TransitionLibrary())
		{
			if (t.Id == id)
			{
				return &t;
			}
		}

		return nullptr;
	}

	Json ToJson(const TransitionSpec& transition)
	{
		Json j = Json::MakeObject();
		j["id"] = transition.Id;
		j["name"] = transition.Name;
		j["folder"] = "Transitions";
		j["category"] = transition.Category;
		j["description"] = transition.Description;
		j["thumbnail"] = transition.Thumbnail;
		j["program"] = transition.Program;
		j["duration"] = transition.DefaultDuration;
		j["align"] = ToString(transition.DefaultAlign);
		j["ease"] = ToString(transition.DefaultEase.Kind);
		Json params = Json::MakeArray();

		for (const EffectParamSpec& p : transition.Params)
		{
			params.Push(ToJson(p));
		}

		j["params"] = std::move(params);
		return j;
	}

	EffectParamValues TransitionValues(const TransitionSpec& spec, const Transition& transition)
	{
		EffectParamValues values;

		for (const EffectParamSpec& p : spec.Params)
		{
			if (p.Kind == EffectParamKind::Color)
			{
				const auto found = transition.Colors.find(p.Id);
				values.Colors[p.Id] = found == transition.Colors.end() ? p.DefaultColor : found->second;
			}
			else
			{
				const auto found = transition.Numbers.find(p.Id);
				values.Numbers[p.Id] = found == transition.Numbers.end() ? p.Default : found->second;
			}
		}

		return values;
	}

	std::array<float, TransitionParamSlots> PackTransitionParams(const TransitionSpec& spec, const Transition& transition)
	{
		std::array<float, TransitionParamSlots> slots{};
		const EffectParamValues values = TransitionValues(spec, transition);
		std::size_t at = 0;

		for (const EffectParamSpec& p : spec.Params)
		{
			if (p.Kind == EffectParamKind::Color)
			{
				const Vec3 c = values.Color(p.Id, p.DefaultColor);

				for (std::size_t i = 0; i < 3 && at < slots.size(); ++i)
				{
					slots[at++] = c[i];
				}
			}
			else if (at < slots.size())
			{
				slots[at++] = values.Get(p.Id, p.Default);
			}
		}

		return slots;
	}

	TransitionWindow TransitionWindowAt(const Transition& transition, double cut)
	{
		const double d = std::max(transition.Duration, 0.0);

		switch (transition.Align)
		{
		case TransitionAlign::Start:
			return { cut, cut + d };
		case TransitionAlign::End:
			return { cut - d, cut };
		default:
			return { cut - d * 0.5, cut + d * 0.5 };
		}
	}

	void ApplyTransition(EditSequence& sequence, ClipId id, std::string_view name, double duration, std::optional<TransitionAlign> align,
		const Json& params, std::optional<EaseSpec> ease)
	{
		const TransitionSpec* spec = FindTransition(name);

		if (!spec)
		{
			throw std::invalid_argument("no transition " + std::string(name) + " (see transition.library)");
		}

		EditTrack* track = nullptr;
		EditClip* clip = sequence.FindClip(id, &track);

		if (!clip || track->Kind != TrackKind::Video)
		{
			throw std::invalid_argument("transitions go on video clips");
		}

		if (!std::isfinite(duration))
		{
			throw std::invalid_argument("duration must be a number");
		}

		Transition t;
		t.Name = spec->Id;
		t.Duration = std::clamp(duration > 0.0 ? duration : spec->DefaultDuration, 1.0 / 60.0, 60.0);
		t.Align = align.value_or(spec->DefaultAlign);
		t.Easing = ease.value_or(spec->DefaultEase);

		if (params.IsObject())
		{
			for (const auto& [key, value] : params.GetObject())
			{
				SetParam(*spec, t, key, value);
			}
		}

		clip->Enter = std::move(t);
	}

	ClipId FindJoin(const EditSequence& sequence, std::string_view trackId, double time, double tolerance)
	{
		const EditTrack* track = sequence.FindTrack(trackId);
		ClipId best = NoClip;
		double distance = tolerance;

		for (const EditClip& clip : track ? track->Clips : std::vector<EditClip>{})
		{
			if (std::abs(clip.Start - time) <= distance)
			{
				distance = std::abs(clip.Start - time);
				best = clip.Id;
			}
		}

		return best;
	}

	void TransitionRegistryToJson(const Transition& t, Json& j)
	{
		if (t.Name.empty())
		{
			return;
		}

		j["name"] = t.Name;
		j["align"] = ToString(t.Align);

		if (t.Easing.Kind != Ease::Linear)
		{
			j["ease"] = ToString(t.Easing.Kind);
		}

		Json params = Json::MakeObject();

		for (const auto& [id, value] : t.Numbers)
		{
			params[id] = value;
		}

		for (const auto& [id, value] : t.Colors)
		{
			params[id] = ToJson(value);
		}

		if (params.Size() > 0)
		{
			j["params"] = std::move(params);
		}
	}

	void TransitionRegistryFromJson(const Json& j, Transition& t)
	{
		t.Name = j["name"].AsString();

		if (t.Name.empty())
		{
			return;
		}

		t.Kind = TransitionKind::Cut;
		ParseTransitionAlign(j["align"].AsString("center"), t.Align);
		Ease ease = Ease::Linear;

		if (ParseEase(j["ease"].AsString("linear"), ease))
		{
			t.Easing = ease;
		}

		const TransitionSpec* spec = FindTransition(t.Name);

		if (!j["params"].IsObject())
		{
			return;
		}

		// A transition this build does not know keeps its values by shape.
		for (const auto& [id, value] : j["params"].GetObject())
		{
			const EffectParamSpec* p = spec ? spec->FindParam(id) : nullptr;

			if (p ? p->Kind == EffectParamKind::Color : value.IsArray())
			{
				t.Colors[id] = Vec3FromJson(value);
			}
			else if (value.IsNumber() && std::isfinite(value.AsNumber()))
			{
				t.Numbers[id] = value.AsFloat();
			}
		}
	}

} // namespace Swim::Replay
