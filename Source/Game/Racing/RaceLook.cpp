#include "Game/Racing/RaceLook.h"
#include "Game/Racing/RaceCommands.h"

#include "Engine/Components/Light.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Renderer/Features/Weather.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Game/Racing/TrackScenery.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

namespace Game::Racing
{

	void RaceLook::Apply(Engine::Scene& scene, const TrackTheme& theme, const TrackScenery& scenery)
	{
		const float el = glm::radians(theme.SunElevation);
		const float az = glm::radians(theme.SunAzimuth);
		const glm::vec3 towardSun{ std::cos(el) * std::sin(az), std::sin(el), std::cos(el) * std::cos(az) };
		const float lightEl = glm::radians(std::max(theme.SunElevation, 8.0f));
		const glm::vec3 towardLight = glm::normalize(glm::vec3(std::cos(lightEl) * std::sin(az), std::sin(lightEl), std::cos(lightEl) * std::cos(az)));
		rain = theme.Rain;
		snow = theme.Snow;

		// The sun (or the moon on night tracks).
		sun = scene.CreateEntity("Sun");
		const glm::vec3 travel = -towardLight;
		const glm::vec3 up = std::abs(travel.y) > 0.99f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
		scene.AddComponent<Engine::Transform>(sun, Engine::Transform(glm::vec3(0.0f, 100.0f, 0.0f), glm::vec3(1.0f), glm::quatLookAt(travel, up)));
		Engine::Light light;
		light.Kind = Engine::LightKind::Directional;
		const glm::vec3 sunColor = theme.Night ? glm::vec3(0.55f, 0.65f, 1.0f) : glm::normalize(theme.SunColor + glm::vec3(1e-3f)) * 1.7f;
		light.Color = { sunColor.r, sunColor.g, sunColor.b };
		light.Intensity = theme.Night ? 1.4f : (rain > 0.3f ? 4.5f : 8.5f);
		light.CastShadows = true;
		scene.AddComponent<Engine::Light>(sun, light);

		auto* render = scene.GetRenderServices();

		if (!render || !render->Settings)
		{
			return;
		}

		auto& settings = *render->Settings;
		auto& sky = settings.Sky;
		sky.ZenithColor = { theme.SkyZenith.r, theme.SkyZenith.g, theme.SkyZenith.b };
		sky.HorizonColor = { theme.SkyHorizon.r, theme.SkyHorizon.g, theme.SkyHorizon.b };
		sky.GroundColor = { theme.Ground.r * 0.5f, theme.Ground.g * 0.5f, theme.Ground.b * 0.5f };
		sky.SunDirection = { towardSun.x, towardSun.y, towardSun.z };
		sky.SunColor = { theme.SunColor.r, theme.SunColor.g, theme.SunColor.b };
		sky.SunSharpness = theme.Night ? 900.0f : 300.0f;
		sky.GroundFalloff = 10.0f;
		sky.Intensity = 1.0f;
		settings.SkyBackground = true;
		settings.SkyBackgroundGround = std::array<float, 3>{ theme.SkyHorizon.r * 0.7f, theme.SkyHorizon.g * 0.7f, theme.SkyHorizon.b * 0.7f };
		settings.EnvironmentIntensity = theme.Night ? 0.9f : 1.35f;
		// Generous fill light: PS2/PS3-era racers never let the shadows go black.
		settings.Ambient = theme.Night ? std::array<float, 3>{ 0.07f, 0.075f, 0.1f } : std::array<float, 3>{ 0.16f, 0.16f, 0.17f };

		// Haze in the environment's colour.
		auto& fog = settings.ScreenSpace.Fog;
		fog.Enabled = true;
		fog.Density = theme.FogDensity * (theme.Night ? 1.0f : 0.7f); // Haze, not soup: Revenge keeps its skylines readable.
		fog.HeightFalloff = 0.012f;
		fog.BaseHeight = 0.0f;
		// The haze leans orange (Revenge's dusty heat), whatever the theme's own fog colour.
		fog.Color = theme.Night ? std::array<float, 3>{ theme.Fog.r, theme.Fog.g, theme.Fog.b }
								: std::array<float, 3>{ theme.Fog.r * 0.5f + 0.32f, theme.Fog.g * 0.5f + 0.15f, theme.Fog.b * 0.5f + 0.02f };
		fog.SunColor = theme.Night ? std::array<float, 3>{ 0.0f, 0.0f, 0.0f } : std::array<float, 3>{ theme.SunColor.r * 0.04f, theme.SunColor.g * 0.04f, theme.SunColor.b * 0.04f };
		fog.SunDirection = { -towardSun.x, -towardSun.y, -towardSun.z };
		fog.StartDistance = 20.0f;
		fog.MaxDistance = 1400.0f;
		settings.ScreenSpace.Reflections.Enabled = true;

		// Frame budget (240 fps at 1080p on a laptop RTX 4070 means ~4 ms of GPU): the
		// screen-space passes ran at full resolution and took most of the frame. Reflections
		// and AO trace a quarter/half of the pixels and resolve, with shorter marches; the
		// back-face depth pass (one more opaque draw) goes.
		auto& ssr = settings.ScreenSpace.Reflections;
		ssr.HalfResolution = true;
		ssr.MaxSteps = 32;
		ssr.Stride = 3.0f;
		ssr.RefineSteps = 3;
		ssr.MaxDistance = 40.0f;
		ssr.BackFaces = false;
		ssr.MaxRoughness = 0.45f;
		auto& ao = settings.ScreenSpace.AmbientOcclusion;
		ao.HalfResolution = true;
		ao.SliceCount = 1;
		ao.StepCount = 3;

		// Car reflections: each race car carries a small object probe (64 px faces, like the
		// era's env maps), refreshed a few faces a frame, so the paint shows the street, the
		// buildings and the sky sliding past instead of a flat sky sheen.
		auto& probes = settings.ReflectionProbes;
		probes.Enabled = true;
		probes.Resolution = 64;
		probes.MaxProbes = 2; // The player car's own (RaceCar), and a spare.
		probes.FacesPerFrame = 4;
		probes.FiltersPerFrame = 2;
		probes.PrefilterSamples = 16;
		probes.CullDistance = 160.0f;
		probes.MoveThreshold = 0.5f;
		probes.MoverRange = 12.0f;
		probes.IdleRefreshFrames = 0;

		// The grade.
		auto& post = settings.Post;
		post.ToneMap.Operator = Swim::Render::ToneMapper::Aces; // A punchier, filmic shoulder than neutral.
		post.Exposure.Mode = Swim::Render::ExposureMode::Automatic;
		post.Exposure.Compensation = theme.Exposure + (theme.Night ? 0.6f : -0.4f); // Day scenes blew out to pale yellow.
		post.Exposure.MinEv100 = theme.Night ? -4.0f : -2.0f; // Let auto exposure lift dim scenes.
		post.Exposure.MaxEv100 = 15.0f;
		post.Grading.Temperature = theme.Temperature + (theme.Night ? 6.0f : 18.0f); // Warm, always.
		post.Grading.Tint = 0.0f;
		post.Grading.Contrast = 1.12f;
		post.Grading.Saturation = theme.Saturation * 0.95f;
		post.Grading.Slope = { 1.0f, 1.0f, 1.0f };
		post.Grading.Offset = { 0.0f, 0.0f, 0.0f };
		post.Grading.Power = { 1.04f, 1.04f, 1.0f };
		post.Bloom.Enabled = true;
		post.Bloom.Intensity = theme.Night ? 0.24f : 0.16f; // The hazy PS2 glow round every light and sky.
		post.Bloom.Threshold = theme.Night ? 0.65f : 0.95f;
		// The PS2/PS3 arcade-racer look: punchy contrast, warm amber highlights over slightly
		// cool, never-black shadows, a dusty glow and film grain (Burnout-era grading).
		auto& grade = settings.Grade;
		// Grungier (Burnout Revenge): hard contrast, smoky warm-grey blacks instead of clean
		// ones, dirty olive-amber mids, hot amber highlights, colour pulled back a little
		// except where it is already strong, heavy grain and dark corners.
		// Burnout Revenge's look: everything soaked in a hot orange haze, deep teal-blue
		// shadows against it (the "tropical" split), crunchy contrast with dark, dirty blacks,
		// strong colour, a heavy glow and coarse grain. Night tracks keep the split, cooler.
		grade.Contrast = 1.45f;
		grade.Pivot = 0.2f;
		grade.Lift = { 0.0f, 0.004f, 0.012f }; // Deep blacks with a teal tinge, not a grey wash.
		// The "piss filter": a yellow-brown cast through the mids and highlights (closer to
		// ochre than orange), the sky keeping a little blue through the cool shadows.
		grade.HighlightTint = theme.Night ? std::array<float, 3>{ 0.06f, 0.04f, -0.02f } : std::array<float, 3>{ 0.11f, 0.06f, -0.08f };
		grade.MidTint = theme.Night ? std::array<float, 3>{ 0.02f, 0.014f, 0.0f } : std::array<float, 3>{ 0.05f, 0.03f, -0.045f };
		grade.ShadowTint = { -0.012f, 0.004f, 0.022f };
		grade.Shoulder = 0.45f; // Sun-lit paint rolls off instead of blowing out white.
		grade.Sharpen = 0.0f; // Soft like a console picture; the grit comes from grain and dirt.
		grade.Grain = 0.3f;
		grade.Vibrance = 0.32f;
		grade.Saturation = 1.06f;
		settings.Effects.Vignette = 0.42f;
		settings.Effects.ChromaticAberration = 0.002f;
		settings.Sharpening = 0.12f;

		// The PS2/PS3 console picture (racing_look 0): sharp at full resolution, with a big soft
		// glow round the sky, lights and chrome, glossy colour and only a whisper of grain. The
		// soft-TV and pixel looks keep the grittier settings above.
		if (RaceLookStyle() == 0)
		{
			post.Bloom.Intensity = theme.Night ? 0.42f : 0.3f;
			post.Bloom.Threshold = theme.Night ? 0.55f : 0.82f;
			grade.Contrast = 1.3f;
			grade.Lift = { 0.004f, 0.008f, 0.016f };
			grade.Vibrance = 0.3f;
			grade.Saturation = 1.08f;
			grade.Grain = 0.08f;
			grade.Sharpen = 0.22f;
			grade.Shoulder = 0.5f;
			settings.Effects.ChromaticAberration = 0.0008f;
			settings.Effects.Vignette = 0.32f;
			settings.Sharpening = 0.3f;
		}
		settings.ClusterFar = 400.0f;

		// Weather.
		if (render->HasRenderer() && (rain > 0.01f || snow > 0.01f))
		{
			// Kept across visits: the GPU may still be using it when the scene exits.
			if (!weather)
			{
				weather = std::make_shared<Engine::Weather>();
			}

			weather->Settings.Intensity = std::max(rain, snow);
			weather->Settings.Snow = snow > rain ? 1.0f : 0.0f;
			weather->Settings.Radius = 28.0f;
			weather->Settings.Height = 30.0f;
			weather->Settings.Opacity = 0.45f;
			weather->Settings.RainSpeed = 14.0f;
			weather->Settings.WetnessRise = 0.5f;

			if (scenery.OcclusionSize() > 0)
			{
				weather->SetOcclusion(scenery.OcclusionOrigin().x, scenery.OcclusionOrigin().y, scenery.OcclusionCell(),
					static_cast<std::uint32_t>(scenery.OcclusionSize()), scenery.Occlusion());
			}

			render->Renderer->AddFeature(weather);
			active = true; // So Remove() takes it out again (the rain used to follow us into the menu).
		}
	}

	void RaceLook::Update(Engine::Scene& scene, float dt)
	{
		(void)scene;

		if (weather && active)
		{
			weather->Advance(dt);
		}
	}

	float RaceLook::Wetness() const
	{
		return weather && active ? weather->GetWetness() : 0.0f;
	}

	void RaceLook::Remove(Engine::Scene& scene)
	{
		if (auto* render = scene.GetRenderServices(); render && render->Renderer && weather && active)
		{
			render->Renderer->RemoveFeature(weather.get());
		}

		active = false;

		if (scene.GetRegistry().valid(sun))
		{
			scene.DestroyEntity(sun);
		}

		sun = entt::null;
	}

} // namespace Game::Racing
