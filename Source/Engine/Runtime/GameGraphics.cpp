#include "Engine/Runtime/GameGraphics.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Commands/ConsoleVariable.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Scene/Scene.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <deque>
#include <stdexcept>
#include <utility>

namespace Engine::GameGraphics
{

	namespace
	{

		using Swim::Commands::ConsoleVariable;
		using Swim::Commands::VariableFlags;

		constexpr const char* Category = "Games/Graphics";

		enum Item : int
		{
			Profile,
			PictureStyle,
			Tracing,
			Upscaling,
			AntiAliasing,
			Msaa,
			Shadows,
			Reflections,
			Occlusion,
			WetSurfaces,
			Effects,
			Bloom,
			Blur,
			Shape,
			ItemCount,
		};

		struct ItemInfo
		{
			const char* Variable;
			const char* Label;
			const char* Detail;
			std::vector<std::string> Values; // As saved.
			std::vector<std::string> Names;	 // As shown.
			std::uint32_t Default;
		};

		const std::array<ItemInfo, ItemCount>& Infos()
		{
			static const std::array<ItemInfo, ItemCount> infos{ {
				{ "graphics_profile", "Profile",
					"Sets everything below. Low is the classic renderer: few modern effects, as many frames as possible. SWIM is Extreme with full path tracing.",
					{ "low", "medium", "high", "extreme", "swim", "custom" }, { "LOW", "MEDIUM", "HIGH", "EXTREME", "SWIM PATH TRACING", "CUSTOM" }, 2 },
				{ "picture", "Picture", "Modern is crystal clear. Cinematic adds film grain, a lens and haze. 2000s Arcade is a big cabinet's tube: a sharp, bright picture on curved glass with fine lines. Retro is an older, coarser one. 2000s TV is a console through a composite cable. PS2 is its raw pixels, jagged and dithered.",
					{ "modern", "cinematic", "arcade", "retro", "tv", "pixels" }, { "MODERN", "CINEMATIC", "2000S ARCADE", "RETRO", "2000S TV", "PS2" }, 0 },
				{ "path_tracing", "Path tracing",
					"Every light, shadow and reflection is traced. Needs a ray tracing graphics card; without one the game renders the normal way. Turning it on can restart the scene once.",
					{ "off", "on" }, { "OFF", "ON" }, 0 },
				{ "upscaling", "Upscaling", "Renders fewer pixels and rebuilds the rest (DLSS where the card has it). Path tracing always upscales. Turning it on can restart the scene once.",
					{ "off", "auto", "native", "quality", "balanced", "performance" }, { "OFF", "AUTO", "NATIVE", "QUALITY", "BALANCED", "PERFORMANCE" }, 0 },
				{ "aa", "Anti-aliasing", "TAA is the smoothest in motion; SMAA and FXAA are cheap and add no blur over time.", { "off", "fxaa", "smaa", "taa" },
					{ "OFF", "FXAA", "SMAA", "TAA" }, 3 },
				{ "msaa", "MSAA", "Smooths the edges of shapes by drawing them with several samples. Heavy together with ambient occlusion and reflections.",
					{ "off", "2x", "4x", "8x" }, { "OFF", "2X", "4X", "8X" }, 0 },
				{ "shadows", "Shadows", "The sharpness of shadows and how many lamps cast them.", { "off", "low", "high", "max" }, { "OFF", "LOW", "HIGH", "MAX" }, 2 },
				{ "reflections", "Reflections", "Wet roads, glass and paint mirror the scene. Low keeps the car's own reflections only; Max follows them further and sees more of the street.",
					{ "off", "low", "high", "max" }, { "OFF", "LOW", "HIGH", "MAX" }, 2 },
				{ "ao", "Ambient occlusion", "Soft contact shadows in corners and under things.", { "off", "on" }, { "OFF", "ON" }, 1 },
				{ "wet_surfaces", "Wet surfaces", "In the rain: puddles that ring under the drops, soaked stone, water running down the walls.", { "off", "on" }, { "OFF", "ON" }, 1 },
				{ "effects", "Weather and effects", "How many raindrops and splashes fall.", { "low", "high", "max" }, { "LOW", "HIGH", "MAX" }, 1 },
				{ "bloom", "Bloom", "Bright lights glow.", { "off", "on" }, { "OFF", "ON" }, 1 },
				{ "motion_blur", "Motion blur", "Fast things streak.", { "off", "on" }, { "OFF", "ON" }, 1 },
				{ "aspect", "Aspect ratio", "The shape of the picture. Stretched pulls a narrow picture out to the whole screen, the way old games were played on wide ones.",
					{ "screen", "16:9", "4:3", "5:4", "21:9", "4:3-stretched", "5:4-stretched" },
					{ "FILL THE SCREEN", "16:9", "4:3", "5:4", "21:9", "4:3 STRETCHED", "5:4 STRETCHED" }, 0 },
			} };
			return infos;
		}

		constexpr int ProfileCount = 5;
		constexpr int CustomProfile = 5;

		// Low, Medium, High, Extreme, SWIM; -1 leaves a choice alone (the picture, upscaling).
		constexpr std::array<std::array<int, ProfileCount>, ItemCount> Presets{ {
			{ 0, 1, 2, 3, 4 },		// Profile.
			{ -1, -1, -1, -1, -1 }, // Picture.
			{ 0, 0, 0, 0, 1 },		// Path tracing.
			{ -1, -1, -1, -1, -1 }, // Upscaling.
			{ 1, 2, 3, 3, 3 },		// Anti-aliasing.
			{ 0, 0, 0, 0, 0 },		// MSAA.
			{ 0, 1, 2, 3, 3 },		// Shadows.
			{ 0, 1, 2, 3, 3 },		// Reflections.
			{ 0, 0, 1, 1, 1 },		// Ambient occlusion.
			{ 0, 1, 1, 1, 1 },		// Wet surfaces.
			{ 0, 1, 1, 2, 2 },		// Effects.
			{ 0, 0, 1, 1, 1 },		// Bloom.
			{ 0, 0, 1, 1, 1 },		// Motion blur.
			{ -1, -1, -1, -1, -1 }, // Aspect ratio.
		} };

	} // namespace

	class Game
	{

	  public:

		std::string Prefix;
		std::string Title;
		std::array<ConsoleVariable*, ItemCount> Variables{};
		ConsoleVariable* Custom = nullptr; // The last custom choices, one digit each.
		bool Applying = false;

		int Value(int item) const
		{
			const auto* variable = Variables[static_cast<std::size_t>(item)];
			return static_cast<int>(variable ? variable->GetEnum() : Infos()[static_cast<std::size_t>(item)].Default);
		}

		void Set(int item, int choice)
		{
			if (auto* variable = Variables[static_cast<std::size_t>(item)])
			{
				const int count = static_cast<int>(Infos()[static_cast<std::size_t>(item)].Values.size());
				variable->SetEnum(static_cast<std::uint32_t>(std::clamp(choice, 0, count - 1)));
			}
		}

		static int Preset(int item, int profile) { return Presets[static_cast<std::size_t>(item)][static_cast<std::size_t>(profile)]; }

		void ApplyProfile()
		{
			if (Applying)
			{
				return;
			}

			Applying = true;
			const int profile = Value(Profile);
			const std::string custom = profile == CustomProfile && Custom ? Custom->GetString() : std::string();

			for (int i = Profile + 1; i < ItemCount; ++i)
			{
				if (Preset(i, 0) < 0)
				{
					continue; // Not the profile's business.
				}

				if (profile < ProfileCount)
				{
					Set(i, Preset(i, profile));
				}
				else if (custom.size() > static_cast<std::size_t>(i)) // One saved before there were as many options is as good.
				{
					Set(i, custom[static_cast<std::size_t>(i)] - '0');
				}
			}

			Applying = false;
		}

		// One option changed: the profile it now matches, or Custom.
		void Rename()
		{
			if (Applying)
			{
				return;
			}

			int match = CustomProfile;

			for (int p = 0; p < ProfileCount && match == CustomProfile; ++p)
			{
				bool same = true;

				for (int i = Profile + 1; i < ItemCount; ++i)
				{
					same = same && (Preset(i, p) < 0 || Preset(i, p) == Value(i));
				}

				match = same ? p : match;
			}

			Applying = true;
			Set(Profile, match);

			if (match == CustomProfile && Custom)
			{
				std::string choices;

				for (int i = 0; i < ItemCount; ++i)
				{
					choices += static_cast<char>('0' + Value(i));
				}

				Custom->SetString(choices);
			}

			Applying = false;
		}
		std::vector<Option> Options;

	};

	namespace
	{

		std::deque<Game> games; // Never moved: variables hold on to theirs.
		Game* active = nullptr; // The one being played.

		int Value(int item) { return active ? active->Value(item) : static_cast<int>(Infos()[static_cast<std::size_t>(item)].Default); }

		// A setting of the scene's own that the options take away from. A scene may set it once or
		// every frame, so this remembers what the scene had (Full) and what was made of it.
		struct Reduced
		{
			float Full = 0.0f;
			float Written = 0.0f;
			bool Used = false;

			void Apply(float& value, float factor, float least = 0.0f)
			{
				if (!Used || value != Written)
				{
					Full = value;
				}

				Used = true;
				Written = value = std::max(Full * factor, least);
			}

			void Restore(float& value)
			{
				if (Used && value == Written)
				{
					value = Full;
				}

				Used = false;
			}
		};

		struct Overrides
		{
			std::array<Reduced, 3> Ambient;
			Reduced Grain, Fringing, Zoom, Sharpening, UpscaledSharpening, Vignette, Fog, Bloom, Blur, Wetness;

			template <typename Function>
			void Each(Engine::RenderSettings& settings, Function&& function)
			{
				for (std::size_t c = 0; c < 3; ++c)
				{
					function(Ambient[c], settings.Ambient[c]);
				}

				function(Grain, settings.Grade.Grain);
				function(Fringing, settings.Effects.ChromaticAberration);
				function(Zoom, settings.Effects.ZoomBlur);
				function(Sharpening, settings.Sharpening);
				function(UpscaledSharpening, settings.UpscaledSharpening);
				function(Vignette, settings.Effects.Vignette);
				function(Fog, settings.ScreenSpace.Fog.Density);
				function(Bloom, settings.Post.Bloom.Intensity);
				function(Blur, settings.MotionBlur.Strength);
				function(Wetness, settings.Rain.Wetness);
			}
		};

		Overrides overrides;

		// Width over height inside black bars; 0 for the whole window.
		float PictureShape()
		{
			constexpr std::array<float, 7> shapes{ 0.0f, 16.0f / 9.0f, 4.0f / 3.0f, 5.0f / 4.0f, 21.0f / 9.0f, 0.0f, 0.0f };
			return shapes[static_cast<std::size_t>(std::clamp(Value(Shape), 0, 6))];
		}

		// Also before a scene's update, so that what it places on the screen by the camera fits. The
		// engine sets the window's own aspect again at the start of every frame.
		void StretchCamera(Engine::Scene& scene)
		{
			const int shape = Value(Shape);

			if (auto* cameras = scene.GetCameraSystem(); cameras && shape >= 5)
			{
				cameras->GetCamera().SetAspect(shape == 5 ? 4.0f / 3.0f : 5.0f / 4.0f);
			}
		}

		void Apply(Engine::Scene& scene, bool showroom)
		{
			auto* render = scene.GetRenderServices();

			if (!render || !render->Settings)
			{
				return;
			}

			auto& settings = *render->Settings;
			const Picture picture = GetPicture();
			const bool retro = picture == Picture::Arcade || picture == Picture::Retro || picture == Picture::Television || picture == Picture::Pixels;
			// The shape of the picture: bars round it, or a narrow view pulled wide (the camera's own
			// aspect: see StretchCamera).
			settings.Effects.PictureAspect = PictureShape();
			StretchCamera(scene);

			const bool traced = Value(Tracing) != 0;
			settings.Lighting = traced ? Swim::Render::LightingTier::PathTraced : Swim::Render::LightingTier::Raster;

			if (traced)
			{
				settings.PathTracing.MaxBounces = 3;
				settings.PathTracing.SamplesPerPixel = 1;
				settings.PathTracing.LightCandidates = 16;
			}

			using Up = Engine::UpscalingMode;
			constexpr std::array<Up, 6> upscaling{ Up::Off, Up::Auto, Up::Native, Up::Quality, Up::Balanced, Up::Performance };
			const Up chosen = upscaling[static_cast<std::size_t>(std::clamp(Value(Upscaling), 0, 5))];
			settings.Upscaling = traced && chosen == Up::Off ? Up::Auto : chosen;

			// The traced light fills the shadows itself: the hand-set fill would wash them out.
			for (std::size_t c = 0; c < 3; ++c)
			{
				overrides.Ambient[c].Apply(settings.Ambient[c], traced ? 0.12f : 1.0f);
			}

			settings.AntiAliasing = static_cast<Engine::AntiAliasingMode>(std::clamp(Value(AntiAliasing), 0, 3));
			settings.TemporalAntiAliasing = true;
			constexpr std::array<std::uint32_t, 4> samples{ 1, 2, 4, 8 };
			settings.MsaaSamples = samples[static_cast<std::size_t>(std::clamp(Value(Msaa), 0, 3))];
			settings.CompactMultisampledColor = true;
			settings.CrispAntiAliasing = false; // Photographic textures, not pixel art.
			settings.CinematicEffects = true;

			const int shadows = Value(Shadows);
			settings.Shadows = shadows > 0;
			settings.Shadow.AtlasSize = shadows >= 3 ? 8192 : 4096;
			settings.Shadow.CascadeResolution = shadows >= 3 ? 4096 : shadows == 2 ? 2048 : 1024;
			settings.Shadow.PcfRadius = shadows >= 2 ? 2 : 1;
			settings.Shadow.MaxSpotShadows = shadows >= 3 ? 16 : shadows == 2 ? 8 : 0;
			settings.Shadow.MaxPointShadows = shadows >= 3 ? 4 : shadows == 2 ? 1 : 0;
			settings.Shadow.PointResolution = shadows >= 3 ? 1024 : 512;

			if (showroom)
			{
				// A few cars standing still, close up: cheap to draw well whatever the profile.
				settings.AntiAliasing = Engine::AntiAliasingMode::Taa;
				settings.Shadows = true;
				settings.Shadow.CascadeResolution = std::max(settings.Shadow.CascadeResolution, 2048u);
				settings.Shadow.PcfRadius = 2;
				settings.Shadow.MaxPointShadows = std::max(settings.Shadow.MaxPointShadows, 2u);
				settings.Shadow.PointResolution = 1024;
			}

			const int reflections = Value(Reflections);
			auto& ssr = settings.ScreenSpace.Reflections;
			ssr.Enabled = reflections >= 2;
			// Every other pixel each frame, the rest from the frames before: tracing them all looked the
			// same and cost three to five milliseconds on a wet street.
			ssr.HalfResolution = true;
			ssr.MaxSteps = reflections >= 3 ? 52 : 40;
			ssr.RefineSteps = reflections >= 3 ? 5 : 4;
			ssr.Stride = 3.0f;
			settings.ReflectionProbes.Enabled = reflections > 0; // Each captures cube faces every frame.
			settings.ReflectionProbes.MaxProbes = 2;
			// What a car's reflections cost is the city drawn once more for each cube face.
			settings.ReflectionProbes.FacesPerFrame = reflections >= 2 ? 2u : 1u;
			settings.ReflectionProbes.FiltersPerFrame = 1;
			settings.ReflectionProbes.CullDistance = reflections >= 3 ? 140.0f : reflections == 2 ? 110.0f : 80.0f;

			auto& ao = settings.ScreenSpace.AmbientOcclusion;
			ao.Enabled = Value(Occlusion) != 0;
			ao.HalfResolution = true; // Twice the rays instead at Max.
			ao.SliceCount = Value(Shadows) >= 3 ? 2 : 1;
			ao.StepCount = Value(Shadows) >= 3 ? 4 : 3;

			// Fog as a screen-space effect makes the scene pass write everything such an effect could
			// need: seven targets a pixel, most of what a bare profile costs. With no reflections and
			// no occlusion to share them, the surfaces take the same fog as they are drawn, into one.
			// (Only level haze: a surface's own fog does not hang low, as in the streets of a city.)
			auto& haze = settings.ScreenSpace.Fog;

			if ((haze.Enabled || settings.SurfaceFog.Enabled) && haze.HeightFalloff < 0.01f)
			{
				const bool bare = reflections == 0 && (Value(Occlusion) == 0 || retro) && !traced;
				haze.Enabled = !bare;
				settings.SurfaceFog.Enabled = bare;
				settings.SurfaceFog.Curve = Swim::Render::FogCurve::Exponential;
				settings.SurfaceFog.Color = haze.Color;
				settings.SurfaceFog.StartDistance = haze.StartDistance;
				settings.SurfaceFog.EndDistance = haze.MaxDistance;
				settings.SurfaceFog.Density = haze.Density * 0.9f; // Thinner higher up.
			}

			settings.Post.Bloom.Enabled = Value(Bloom) != 0 || retro;

			// Modern is crystal clear: nothing between the player and the picture. Speed still shows,
			// in the streaks of what flies past, only shorter.
			const bool clear = picture == Picture::Modern;
			const bool blur = Value(Blur) != 0;
			overrides.Blur.Apply(settings.MotionBlur.Strength, !blur ? 0.0f : clear ? 0.35f : 1.0f);
			// The rush at the edges belongs to the speed, not to the picture: every style has it, and
			// the middle of the screen stays sharp. Without motion blur a lighter share is left.
			overrides.Zoom.Apply(settings.Effects.ZoomBlur, blur ? 1.0f : 0.6f);
			overrides.Grain.Apply(settings.Grade.Grain, clear ? 0.0f : 1.0f);
			overrides.Fringing.Apply(settings.Effects.ChromaticAberration, clear ? 0.0f : 1.0f);
			overrides.Vignette.Apply(settings.Effects.Vignette, clear ? 0.4f : 1.0f);
			overrides.Fog.Apply(settings.ScreenSpace.Fog.Density, clear ? 0.6f : 1.0f);
			overrides.Bloom.Apply(settings.Post.Bloom.Intensity, clear ? 0.6f : 1.0f);
			overrides.Sharpening.Apply(settings.Sharpening, retro ? 0.0f : 1.0f, clear ? 0.45f : 0.0f);
			overrides.UpscaledSharpening.Apply(settings.UpscaledSharpening, retro ? 0.0f : 1.0f, clear ? 0.25f : 0.0f);
			overrides.Wetness.Apply(settings.Rain.Wetness, Value(WetSurfaces) != 0 ? 1.0f : 0.0f);

			// The picture. The 2000s styles rebuild the frame from the few hundred lines a cabinet or a
			// console put out, smooth, in the colours it had.
			auto& grade = settings.Grade;
			const auto* cameras = scene.GetCameraSystem();
			const float lines = cameras && cameras->GetSurfaceHeight() > 0 ? static_cast<float>(cameras->GetSurfaceHeight()) : 1080.0f;
			static bool styled = false;
			// Every screen has it, the garage and the podium as much as the race.
			struct Tube
			{
				float Lines = 0.0f; // Of the picture itself; 0 keeps all its detail.
				float ScanLines = 0.0f; // Laid over that.
				float Scan = 0.0f, Crisp = 0.0f, Phosphor = 0.0f, Curve = 0.0f, Sharpen = 0.0f, Composite = 0.0f, Crawl = 0.0f;
			};

			if (retro || styled)
			{
				const Tube tube = picture == Picture::Arcade ? Tube{ 0.0f, 360.0f, 0.34f, 0.0f, 0.26f, 0.7f, 0.3f }
					: picture == Picture::Retro				 ? Tube{ 360.0f, 0.0f, 0.8f, 1.0f, 0.5f, 1.0f, 0.35f }
					: picture == Picture::Television		 ? Tube{ 448.0f, 0.0f, 0.35f, 0.45f, 0.22f, 0.75f, 0.7f, 0.75f, 1.0f }
															 : Tube{};
				// A whole number of screen pixels to a line of the tube, or the lines beat against the screen's.
				grade.Downscale = tube.Lines > 0.0f ? std::max(2.0f, std::round(lines / tube.Lines)) : 1.0f;
				grade.ScanPitch = tube.ScanLines > 0.0f ? std::max(3.0f, std::round(lines / tube.ScanLines)) : 0.0f;
				grade.RetroPixel = picture == Picture::Pixels ? std::max(2.0f, std::round(lines / 448.0f)) : 1.0f;
				grade.ColorLevels = picture == Picture::Pixels ? 32u : 0u;
				grade.Scanlines = tube.Scan;
				grade.Crisp = tube.Crisp;
				grade.PhosphorMask = tube.Phosphor;
				grade.Curve = tube.Curve;
				grade.Sharpen = tube.Sharpen; // A set's own sharpness control.
				grade.Composite = tube.Composite;
				grade.DotCrawl = tube.Crawl;
				styled = retro;
			}

			if (retro)
			{
				ao.Enabled = ao.Enabled && picture == Picture::Arcade; // Nothing else of the era had it.

				if (picture == Picture::Pixels)
				{
					settings.AntiAliasing = Engine::AntiAliasingMode::Off; // Its edges crawled.
				}
			}
		}

	} // namespace

	Game& GetGame(std::string_view prefix, std::string_view title)
	{
		for (Game& game : games)
		{
			if (game.Prefix == prefix)
			{
				return game;
			}
		}

		Game& game = games.emplace_back();
		game.Prefix = prefix;
		game.Title = std::string(title) + ": ";

		for (int i = 0; i < ItemCount; ++i)
		{
			const auto& info = Infos()[static_cast<std::size_t>(i)];
			Option option;
			option.Label = info.Label;
			option.Detail = info.Detail;
			option.Count = static_cast<int>(info.Names.size());
			option.Get = [&game, i] { return game.Value(i); };
			option.Set = [&game, i](int choice) { game.Set(i, choice); };
			option.Name = [&info](int choice) { return info.Names[static_cast<std::size_t>(choice)]; };
			game.Options.push_back(std::move(option));
		}

		return game;
	}

	void RegisterCommands(Swim::Commands::CommandRegistry& commands, Game& game)
	{
		for (int i = 0; i < ItemCount; ++i)
		{
			const auto& info = Infos()[static_cast<std::size_t>(i)];
			game.Variables[static_cast<std::size_t>(i)] =
				&commands.AddEnum(game.Prefix + info.Variable, info.Values, info.Default, game.Title + info.Detail, Category, VariableFlags::Saved);
		}

		game.Custom =
			&commands.AddString(game.Prefix + "graphics_custom", "", game.Title + "the choices the Custom profile brings back", Category, VariableFlags::Saved);
		game.Variables[Profile]->Subscribe([&game](const ConsoleVariable&) { game.ApplyProfile(); });

		for (int i = Profile + 1; i < ItemCount; ++i)
		{
			game.Variables[static_cast<std::size_t>(i)]->Subscribe([&game](const ConsoleVariable&) { game.Rename(); });
		}

		for (int i = 0; i < ItemCount; ++i)
		{
			const std::string name = Infos()[static_cast<std::size_t>(i)].Variable;

			if (commands.Contains("game_" + name))
			{
				continue; // For another game already.
			}

			commands.Register({ "game_" + name, "Sets " + name + " for every game of this program", Category, "<value>" },
				[registry = &commands, name](const std::vector<std::string>& args)
				{
					for (const Game& game : games)
					{
						auto* variable = registry->FindVariable(game.Prefix + name); // Not there: a game that is not open now.

						if (args.size() != 1 || (variable && !variable->SetEnum(std::string_view(args[0]))))
						{
							throw std::invalid_argument("game_" + name + ": one of the values of " + game.Prefix + name + " expected");
						}
					}
				});
		}
	}

	Picture GetPicture() { return static_cast<Picture>(std::clamp(Value(PictureStyle), 0, 5)); }

	int EffectsLevel() { return std::clamp(Value(Effects), 0, 2); }

	bool PathTracing() { return Value(Tracing) != 0; }

	glm::vec2 PictureInset(Engine::Scene& scene)
	{
		const auto* cameras = scene.GetCameraSystem();
		const float shape = PictureShape();

		const auto picture = cameras ? cameras->GetMainViewportPixels() : decltype(cameras->GetMainViewportPixels()){};

		if (shape <= 0.0f || picture.Height == 0)
		{
			return glm::vec2(0.0f);
		}

		const float window = static_cast<float>(picture.Width) / static_cast<float>(picture.Height);
		return window > shape ? glm::vec2(0.5f * (1.0f - shape / window), 0.0f) : glm::vec2(0.0f, 0.5f * (1.0f - window / shape));
	}

	bool Look::Enter(Engine::Scene& scene)
	{
		active = &game;
		overrides = {};
		return look.Enter(scene);
	}

	void Look::Leave(Engine::Scene& scene)
	{
		if (auto* render = scene.GetRenderServices(); render && render->Settings)
		{
			overrides.Each(*render->Settings, [](Reduced& reduced, float& value) { reduced.Restore(value); });
		}

		look.Leave(scene);
	}

	FrameScope::FrameScope(Engine::Scene& scene, bool showroom) : scene(scene), showroom(showroom) { StretchCamera(scene); }

	FrameScope::~FrameScope() { Apply(scene, showroom); }

	const std::vector<Option>& Options(Game& game) { return game.Options; }

} // namespace Engine::GameGraphics
