#include "Racing/RaceLook.h"
#include "Engine/Runtime/GameGraphics.h"
#include "Racing/RaceCommands.h"

#include "Engine/Components/Light.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Renderer/Features/Ocean.h"
#include "Engine/Systems/Renderer/Features/Weather.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Racing/TrackScenery.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

namespace TakedownRush
{

	void RaceLook::Apply(Engine::Scene& scene, const TrackTheme& theme, const TrackScenery& scenery)
	{
		const float el = glm::radians(theme.SunElevation);
		const float az = glm::radians(theme.SunAzimuth);
		const glm::vec3 towardSun{ std::cos(el) * std::sin(az), std::sin(el), std::cos(el) * std::cos(az) };
		const float lightEl = glm::radians(std::max(theme.SunElevation, theme.Night ? 8.0f : 27.0f));
		const glm::vec3 towardLight = glm::normalize(glm::vec3(std::cos(lightEl) * std::sin(az), std::sin(lightEl), std::cos(lightEl) * std::cos(az)));
		rain = theme.Rain;
		snow = theme.Snow;

		// The scene kept its look from the last course: none of that weather, light or grade here.
		if (auto* render = scene.GetRenderServices(); render && render->Settings)
		{
			render->Settings->ResetEnvironment();
		}

		// The sun (or the moon on night tracks).
		sun = scene.CreateEntity("Sun");
		const glm::vec3 travel = -towardLight;
		const glm::vec3 up = std::abs(travel.y) > 0.99f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
		scene.AddComponent<Engine::Transform>(sun, Engine::Transform(glm::vec3(0.0f, 100.0f, 0.0f), glm::vec3(1.0f), glm::quatLookAt(travel, up)));
		Engine::Light light;
		light.Kind = Engine::LightKind::Directional;
		light.Intensity = theme.Night ? 2.2f : (rain > 0.3f ? 4.5f : 8.5f);
		light.CastShadows = true;
		scene.AddComponent<Engine::Light>(sun, light);

		shownTheme = theme;
		ApplyPicture(scene);
		AddWeather(scene, scenery);
		AddSea(scene, scenery);
	}

	void RaceLook::ApplyPicture(Engine::Scene& scene)
	{
		const TrackTheme& theme = shownTheme;
		clear = Engine::GameGraphics::GetPicture() == Engine::GameGraphics::Picture::Modern;
		const float el = glm::radians(theme.SunElevation);
		const float az = glm::radians(theme.SunAzimuth);
		const glm::vec3 towardSun{ std::cos(el) * std::sin(az), std::sin(el), std::cos(el) * std::cos(az) };

		if (auto* light = scene.GetRegistry().valid(sun) ? scene.GetRegistry().try_get<Engine::Light>(sun) : nullptr)
		{
			const glm::vec3 sunColor = theme.Night ? glm::vec3(0.55f, 0.65f, 1.0f) : glm::normalize(theme.SunColor) * 1.7f;
			light->Color = { sunColor.r, sunColor.g, sunColor.b };
		}

		auto* render = scene.GetRenderServices();

		if (!render || !render->Settings)
		{
			return;
		}

		auto& settings = *render->Settings;
		auto& sky = settings.Sky;
		// The course's own colours (its file): the sky, the sun and the haze are what tells a
		// tropical coast from a refinery at dusk, so no picture washes them out.
		const glm::vec3 zenith = theme.SkyZenith;
		const glm::vec3 horizon = theme.SkyHorizon;
		sky.ZenithColor = { zenith.r, zenith.g, zenith.b };
		sky.HorizonColor = { horizon.r, horizon.g, horizon.b };
		sky.GroundColor = { theme.Ground.r * 0.5f, theme.Ground.g * 0.5f, theme.Ground.b * 0.5f };
		sky.SunDirection = { towardSun.x, towardSun.y, towardSun.z };
		sky.SunColor = { theme.SunColor.r, theme.SunColor.g, theme.SunColor.b };
		sky.SunSharpness = theme.Night ? 900.0f : 300.0f;
		sky.GroundFalloff = 10.0f;
		// By day the sky is as bright as the sunlit ground under it, not a dark backdrop to it.
		const float bright = theme.Night ? 1.0f : glm::mix(1.9f, 1.25f, std::clamp(theme.Rain, 0.0f, 1.0f));
		sky.Intensity = bright;
		settings.SkyClouds.Cover = theme.Clouds;
		settings.SkyClouds.Seed = static_cast<float>(theme.Seed % 89u);
		settings.SkyBackground = true;
		settings.SkyBackgroundGround = std::array<float, 3>{ horizon.r * 0.7f, horizon.g * 0.7f, horizon.b * 0.7f };
		settings.EnvironmentIntensity = theme.Night ? 0.9f : 0.75f;
		// Generous fill light: PS2/PS3-era racers never let the shadows go black.
		const glm::vec3 fill = (theme.Night ? glm::vec3(0.12f, 0.13f, 0.17f) : glm::mix(glm::vec3(0.15f), zenith, 0.3f) * 1.35f) * theme.Fill;
		settings.Ambient = { fill.r, fill.g, fill.b };

		// Haze in the environment's colour: it sets the far hills back, and that is all. It never
		// covers what is near, and the farthest things keep an outline.
		auto& fog = settings.ScreenSpace.Fog;
		fog.Enabled = true;
		fog.Density = theme.FogDensity;
		fog.HeightFalloff = 0.006f;
		fog.BaseHeight = 0.0f;
		const glm::vec3 haze = theme.Fog * (theme.Night ? 0.6f : 0.62f * bright);
		fog.Color = { haze.r, haze.g, haze.b };
		const glm::vec3 glow = theme.Night ? glm::vec3(0.0f) : glm::normalize(theme.SunColor) * 0.3f;
		fog.SunColor = { glow.r, glow.g, glow.b };
		fog.SunDirection = { -towardSun.x, -towardSun.y, -towardSun.z };
		fog.StartDistance = 60.0f;
		fog.MaxDistance = 1800.0f;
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
		post.Exposure.Compensation = theme.Exposure + (theme.Night ? -0.1f : 1.15f);
		post.Exposure.MinEv100 = theme.Night ? -4.0f : -2.0f; // Let auto exposure lift dim scenes.
		// An explosion filling the screen must not turn the rest of it black: the brightest fifth
		// does not count, and the eye closes slowly.
		post.Exposure.MaxEv100 = theme.Night ? 3.0f : 5.0f;
		post.Exposure.HighPercentile = theme.Night ? 0.93f : 0.8f;
		post.Exposure.SpeedUp = 1.2f;
		post.Grading.Temperature = theme.Temperature;
		post.Grading.Tint = 0.0f;
		post.Grading.Contrast = 1.12f;
		post.Grading.Saturation = theme.Saturation;
		post.Grading.Slope = { 1.0f, 1.0f, 1.0f };
		post.Grading.Offset = { 0.0f, 0.0f, 0.0f };
		post.Grading.Power = { 1.04f, 1.04f, 1.0f };
		post.Bloom.Enabled = true;
		post.Bloom.Intensity = theme.Night ? 0.24f : 0.16f; // The hazy PS2 glow round every light and sky.
		post.Bloom.Threshold = theme.Night ? 0.65f : 0.95f;
		// The PS2/PS3 arcade-racer look: punchy contrast, warm amber highlights over slightly
		// cool, never-black shadows, a dusty glow and film grain (Burnout-era grading).
		auto& grade = settings.Grade;
		// Crushed neutral blacks and highlights that burn out a little warm.
		grade.Contrast = 1.35f;
		grade.Pivot = 0.2f;
		grade.Lift = { 0.0f, 0.0f, 0.0f };
		grade.HighlightTint = theme.Night ? std::array<float, 3>{ 0.03f, 0.02f, -0.01f } : std::array<float, 3>{ 0.015f, 0.01f, -0.008f };
		grade.MidTint = theme.Night ? std::array<float, 3>{ 0.008f, 0.006f, 0.0f } : std::array<float, 3>{ 0.0f, 0.0f, 0.0f };
		grade.ShadowTint = theme.Night ? std::array<float, 3>{ -0.008f, 0.002f, 0.014f } : std::array<float, 3>{ 0.0f, 0.001f, -0.002f };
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
			post.Bloom.Intensity = theme.Night ? 0.36f : 0.24f;
			post.Bloom.Threshold = theme.Night ? 0.6f : 0.95f;
			grade.Contrast = 1.2f;
			grade.Vibrance = 0.12f;
			grade.Saturation = 1.0f;
			grade.Grain = 0.07f;
			grade.Sharpen = 0.15f;
			grade.Shoulder = 0.5f;
			settings.Effects.ChromaticAberration = 0.0008f;
			settings.Effects.Vignette = 0.26f;
			settings.Sharpening = 0.3f;
		}

		// The Modern picture is not graded for an era: true colours, open shadows, a real sky.
		if (clear)
		{
			settings.Ambient = { fill.r * 1.25f, fill.g * 1.25f, fill.b * 1.25f };
			post.Exposure.Compensation += 0.1f;
			post.Grading.Contrast = 1.04f;
			post.Grading.Power = { 1.0f, 1.0f, 1.0f };
			grade.Contrast = 1.12f;
			grade.HighlightTint = grade.MidTint = grade.ShadowTint = { 0.0f, 0.0f, 0.0f };
			grade.Vibrance = 0.18f;
		}

		settings.ClusterFar = 400.0f;
	}

	void RaceLook::AddWeather(Engine::Scene& scene, const TrackScenery& scenery)
	{
		auto* render = scene.GetRenderServices();

		if (render && render->HasRenderer() && (rain > 0.01f || snow > 0.01f))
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
			weather->Settings.Opacity = snow > rain ? 0.45f : 0.6f;
			weather->Settings.ClearDrops = true;
			weather->Settings.DropWidth = 0.0038f;
			weather->Settings.DropLength = 0.5f;
			weather->Settings.Brightness = snow > rain ? 1.0f : 1.8f;
			weather->Settings.RainSpeed = 16.0f;
			weather->Settings.WetnessRise = 0.5f;

			if (const CourseData& course = scenery.Data(); course.RoofSize > 0)
			{
				weather->SetOcclusion(course.RoofOrigin.x, course.RoofOrigin.y, course.RoofCell, static_cast<std::uint32_t>(course.RoofSize), course.Roofs);
			}

			render->Renderer->AddFeature(weather);
			active = true; // So Remove() takes it out again (the rain used to follow us into the menu).
		}
	}

	void RaceLook::AddSea(Engine::Scene& scene, const TrackScenery& scenery)
	{
		const auto* render = scene.GetRenderServices();
		hasSea = render && render->HasRenderer() && scenery.Data().SeaWaves > 0.0f;
		seaSheet = scenery.SeaSheet();
		seaShown = false;

		if (!hasSea)
		{
			return;
		}

		// Kept across visits, as the weather is.
		if (!sea)
		{
			sea = std::make_shared<Engine::OceanSurface>();
		}

		const TrackTheme& theme = shownTheme;
		const bool tropical = theme.Kind == Scenery::Tropical;
		auto& surface = sea->Settings;
		surface.Height = scenery.Data().SeaLevel;
		surface.Extent = 2200.0f;
		surface.DeepColor = tropical ? std::array<float, 3>{ 0.004f, 0.075f, 0.105f } : std::array<float, 3>{ 0.006f, 0.017f, 0.022f };
		surface.ScatterColor = tropical ? std::array<float, 3>{ 0.02f, 0.34f, 0.32f } : std::array<float, 3>{ 0.03f, 0.10f, 0.10f };
		const glm::vec3 above = glm::mix(theme.SkyHorizon, theme.SkyZenith, 0.5f);
		surface.AmbientColor = { above.r, above.g, above.b };
		surface.SunScatter = theme.Rain > 0.3f ? 1.0f : 3.0f;
		surface.FoamColor = { 0.62f, 0.66f, 0.68f };
		surface.Lod.FarFieldExtent = 9000.0f;

		// The wind that raises waves of that height (0.21 U^2 / g from trough to crest at the least),
		// no matter what: they may not come up through the quays.
		auto& waves = sea->Simulation->Settings;
		waves.WindSpeed = theme.Rain > 0.3f ? 9.0f : 6.5f;
		waves.Amplitude = std::clamp(scenery.Data().SeaWaves / (0.0214f * waves.WindSpeed * waves.WindSpeed), 0.05f, 1.5f);
		waves.WindDirectionDegrees = 70.0f;
		waves.Choppiness = 1.1f;
		waves.FoamThreshold = theme.Rain > 0.3f ? 0.5f : 0.35f;
		ShowSea(scene, !Engine::GameGraphics::PathTracing());
	}

	void RaceLook::ShowSea(Engine::Scene& scene, bool waves)
	{
		auto* render = scene.GetRenderServices();

		if (!hasSea || !render || !render->Renderer)
		{
			return;
		}

		if (waves != seaShown)
		{
			seaShown = waves;
			waves ? static_cast<void>(render->Renderer->AddFeature(sea)) : static_cast<void>(render->Renderer->RemoveFeature(sea.get()));
		}

		if (auto& registry = scene.GetRegistry(); registry.valid(seaSheet) && registry.all_of<Engine::MeshRenderer>(seaSheet))
		{
			using Flags = Swim::Render::RenderObjectFlags;
			registry.patch<Engine::MeshRenderer>(seaSheet, [&](Engine::MeshRenderer& renderer) { renderer.Flags = waves ? Flags::None : Flags::Visible | Flags::Static; });
		}
	}

	void RaceLook::Update(Engine::Scene& scene, float dt)
	{
		if (hasSea && seaShown == Engine::GameGraphics::PathTracing())
		{
			ShowSea(scene, !Engine::GameGraphics::PathTracing());
		}

		// Another picture picked in the pause menu.
		if (shownTheme.Name && clear != (Engine::GameGraphics::GetPicture() == Engine::GameGraphics::Picture::Modern))
		{
			ApplyPicture(scene);
		}

		if (auto* render = scene.GetRenderServices(); render && render->Settings)
		{
			render->Settings->SkyClouds.Drift += dt;
		}

		if (weather && active)
		{
			constexpr std::uint32_t drops[] = { 8192, 24576, 49152 };
			weather->Settings.LensFade = true;
			weather->Settings.MaxParticles = drops[Engine::GameGraphics::EffectsLevel()];
			weather->Settings.MaxSplashes = drops[Engine::GameGraphics::EffectsLevel()] / 16;
			weather->Advance(dt);

			if (auto* render = scene.GetRenderServices(); render && render->Settings && rain > snow)
			{
				render->Settings->Rain.Wetness = weather->GetWetness();
				render->Settings->Rain.Rate = rain;
				render->Settings->Rain.Puddles = 0.45f;
			}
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

		if (seaShown)
		{
			ShowSea(scene, false);
		}

		hasSea = false;
		seaSheet = entt::null;
		active = false;

		if (scene.GetRegistry().valid(sun))
		{
			scene.DestroyEntity(sun);
		}

		sun = entt::null;
	}

} // namespace TakedownRush
