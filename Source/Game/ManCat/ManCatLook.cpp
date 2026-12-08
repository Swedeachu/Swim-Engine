#include "Game/ManCat/ManCatLook.h"

#include "Engine/Components/Light.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Renderer/Features/ElectricArcs.h"
#include "Engine/Systems/Renderer/Features/Lightning.h"
#include "Engine/Systems/Renderer/Features/Ocean.h"
#include "Engine/Systems/Renderer/Features/Outline.h"
#include "Engine/Systems/Renderer/Features/ScanVision.h"
#include "Engine/Systems/Renderer/Features/Weather.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"
#include "Engine/Systems/Scene/Scene.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

namespace Game::ManCat
{

	void NightCity::ApplySettings(Engine::RenderSettings& settings)
	{
		// A moonless storm: a low, bruised sky lit orange from below by the city.
		const glm::vec3 towardMoon = glm::normalize(glm::vec3(-0.35f, 0.62f, -0.7f));
		auto& sky = settings.Sky;
		sky.ZenithColor = { 0.006f, 0.008f, 0.014f };
		sky.HorizonColor = { 0.07f, 0.052f, 0.045f }; // The city's sodium glow on the clouds.
		sky.GroundColor = { 0.006f, 0.006f, 0.008f };
		sky.SunDirection = { towardMoon.x, towardMoon.y, towardMoon.z };
		sky.SunColor = { 0.02f, 0.025f, 0.035f };
		sky.SunSharpness = 900.0f;
		sky.GroundFalloff = 10.0f;
		sky.Intensity = 1.0f;
		settings.SkyBackground = true;
		settings.SkyBackgroundGround = std::array<float, 3>{ 0.01f, 0.01f, 0.012f };
		// Gloomy, not black: enough bounce off the clouds that every surface still reads.
		settings.EnvironmentIntensity = 1.15f;
		settings.Ambient = { 0.07f, 0.078f, 0.1f };

		auto& fog = settings.ScreenSpace.Fog;
		fog.Enabled = true;
		fog.Density = 0.005f;
		fog.HeightFalloff = 0.02f;
		fog.BaseHeight = 0.0f;
		fog.Color = { 0.045f, 0.05f, 0.064f }; // A lit haze: buildings stand out as layered silhouettes.
		fog.SunColor = { 0.0f, 0.0f, 0.0f };
		fog.SunDirection = { -towardMoon.x, -towardMoon.y, -towardMoon.z };
		fog.StartDistance = 12.0f;
		fog.MaxDistance = 4000.0f;

		// Wet streets: every puddle mirrors the neon.
		auto& ssr = settings.ScreenSpace.Reflections;
		ssr.Enabled = true;
		ssr.HalfResolution = true;
		ssr.MaxSteps = 48;
		ssr.Stride = 2.0f;
		ssr.RefineSteps = 4;
		ssr.MaxDistance = 70.0f;
		ssr.MaxRoughness = 0.6f;
		auto& ao = settings.ScreenSpace.AmbientOcclusion;
		ao.HalfResolution = true;

		auto& post = settings.Post;
		post.ToneMap.Operator = Swim::Render::ToneMapper::Aces;
		post.Exposure.Mode = Swim::Render::ExposureMode::Automatic;
		post.Exposure.Compensation = 1.45f;
		post.Exposure.MinEv100 = -4.0f;
		post.Exposure.MaxEv100 = 12.0f;
		post.Grading.Temperature = -6.0f;
		post.Grading.Tint = 2.0f;
		post.Grading.Contrast = 1.15f;
		post.Grading.Saturation = 0.92f;
		post.Bloom.Enabled = true;
		post.Bloom.Intensity = 0.38f;
		post.Bloom.Threshold = 0.55f;

		auto& grade = settings.Grade;
		grade.Contrast = 1.32f;
		grade.Pivot = 0.18f;
		grade.Lift = { 0.0f, 0.004f, 0.012f };
		grade.ShadowTint = { -0.012f, 0.0f, 0.03f };
		grade.MidTint = { 0.012f, 0.006f, -0.006f };
		grade.HighlightTint = { 0.07f, 0.035f, -0.03f };
		grade.Shoulder = 0.5f;
		grade.Sharpen = 0.15f;
		grade.Grain = 0.12f;
		grade.Vibrance = 0.2f;
		grade.Saturation = 0.95f;
		settings.Effects.Vignette = 0.5f;
		settings.Effects.ChromaticAberration = 0.0012f;
		settings.Sharpening = 0.25f;
		settings.ClusterFar = 260.0f;
	}

	void NightCity::Enter(Engine::Scene& scene, const CityData& city, bool firstLook)
	{
		auto* render = scene.GetRenderServices();

		if (render && render->Settings && firstLook)
		{
			ApplySettings(*render->Settings);
		}

		if (render && render->Settings)
		{
			baseAmbient = render->Settings->Ambient;
			baseEnvironment = render->Settings->EnvironmentIntensity;
		}

		// A cold moon behind the clouds: the one shadowing light.
		moon = scene.CreateEntity("Moon");
		const glm::vec3 travel = -glm::normalize(glm::vec3(-0.35f, 0.62f, -0.7f));
		scene.AddComponent<Engine::Transform>(moon, Engine::Transform(glm::vec3(0.0f, 100.0f, 0.0f), glm::vec3(1.0f), glm::quatLookAt(travel, glm::vec3(0, 1, 0))));
		Engine::Light light;
		light.Kind = Engine::LightKind::Directional;
		light.Color = { 0.55f, 0.68f, 1.0f };
		light.Intensity = 1.8f; // A cold key from behind the clouds: rims every silhouette.
		light.CastShadows = true;
		scene.AddComponent<Engine::Light>(moon, light);

		if (!render || !render->HasRenderer())
		{
			return;
		}

		if (!weather)
		{
			weather = std::make_shared<Engine::Weather>();
			lightning = std::make_shared<Engine::Lightning>();
			ocean = std::make_shared<Engine::OceanSurface>();
			outline = std::make_shared<Engine::Outline>();
			arcs = std::make_shared<Engine::ElectricArcs>();
			scan = std::make_shared<Engine::ScanVision>();
		}

		auto& rain = weather->Settings;
		rain.Intensity = 0.85f;
		rain.Snow = 0.0f;
		rain.MaxParticles = 24576;
		rain.Radius = 30.0f;
		rain.Height = 34.0f;
		rain.RainSpeed = 16.0f;
		rain.DropLength = 0.7f;
		rain.Opacity = 0.42f;
		rain.Brightness = 1.3f;
		rain.Tint = { 0.8f, 0.85f, 1.0f };
		rain.WetnessRise = 3.0f; // Already soaked when we arrive.
		rain.SplashRadius = 14.0f;
		rain.MaxSplashes = 2048;
		weather->Wind.Direction = { 0.6f, 0.8f };
		weather->Wind.Speed = 6.0f;
		weather->SetOcclusion(city.OcclusionOrigin.x, city.OcclusionOrigin.y, city.OcclusionCell, city.OcclusionSize, city.Occlusion);

		auto& sea = ocean->Settings;
		sea.Height = SeaLevel;
		sea.DeepColor = { 0.002f, 0.006f, 0.01f };
		sea.ScatterColor = { 0.01f, 0.04f, 0.045f };
		sea.AmbientColor = { 0.04f, 0.05f, 0.07f };
		sea.FoamColor = { 0.3f, 0.32f, 0.35f };
		sea.FogColor = { 0.022f, 0.024f, 0.03f };
		sea.SunScatter = 0.3f;
		// The street stands 2.6 m over the mean sea: at 11 m/s the biggest crests (significant
		// height ~0.21 U^2 / g, about 2.6 m) came up through it. A rough harbour, not open ocean.
		ocean->Simulation->Settings.WindSpeed = 8.5f;
		ocean->Simulation->Settings.Amplitude = 0.8f;
		ocean->Simulation->Settings.WindDirectionDegrees = 50.0f;

		lightning->Settings.Intensity = 700.0f;
		render->Renderer->AddFeature(ocean);
		render->Renderer->AddFeature(weather);
		render->Renderer->AddFeature(lightning);
		render->Renderer->AddFeature(arcs);
		render->Renderer->AddFeature(scan); // Before the outline: the skeletons draw over the scan.
		render->Renderer->AddFeature(outline);
		scan->Settings.Amount = 0.0f;
		outline->Clear();
		// Cat Vision skeletons: every body in sight, so the mask at half resolution.
		outline->SetMaskScale(2);
		live.clear();
		active = true;
		nextStrike = 3.0f;
	}

	NightCity::Thunder NightCity::Update(Engine::Scene& scene, float dt, const glm::vec3& eye)
	{
		Thunder thunder;

		if (!active)
		{
			return thunder;
		}

		// The arcs still alive crawl on (they fade over their last moments).
		for (std::size_t i = 0; i < live.size();)
		{
			LiveArc& arc = live[i];
			arc.Life -= dt;

			if (arc.Life <= 0.0f)
			{
				live[i] = live.back();
				live.pop_back();
				continue;
			}

			Current(arc.From, arc.To, arc.Width, arc.Seed, arc.Intensity * std::min(1.0f, arc.Life / 0.06f));
			++i;
		}

		weather->Advance(dt);
		nextStrike -= dt;

		if (nextStrike <= 0.0f)
		{
			std::uniform_real_distribution<float> unit(0.0f, 1.0f);
			const float angle = unit(random) * 6.2831f;
			const float distance = 500.0f + 1500.0f * unit(random);
			const glm::vec3 end(eye.x + std::cos(angle) * distance, SeaLevel, eye.z + std::sin(angle) * distance);
			Engine::Lightning::StrikeDesc strike;
			strike.Start = { end.x + (unit(random) - 0.5f) * 200.0f, 520.0f, end.z + (unit(random) - 0.5f) * 200.0f };
			strike.End = { end.x, end.y, end.z };
			strike.Width = 1.4f + unit(random) * 1.2f;
			strike.Branching = 0.6f;
			strike.ReturnStrokes = 2 + std::uint32_t(unit(random) * 3.0f);
			strike.Seed = std::uint32_t(unit(random) * 100000.0f);
			strike.Intensity = 0.8f + 0.6f * unit(random);
			lightning->Strike(strike);
			nextStrike = 6.0f + 12.0f * unit(random);
			thunder.Delay = std::min(distance / 340.0f, 4.0f);
			thunder.Loudness = std::clamp(1.4f - distance / 2000.0f, 0.3f, 1.0f);
		}

		// The flash lights the whole city for an instant.
		const float target = std::clamp(lightning->GetFlash(), 0.0f, 4.0f);
		flash = std::max(target, flash - dt * 6.0f);

		if (auto* render = scene.GetRenderServices(); render && render->Settings)
		{
			auto& settings = *render->Settings;
			const float boost = 1.0f + flash * 5.0f;
			const float visionDim = 1.0f - 0.55f * vision;
			settings.Ambient = { baseAmbient[0] * boost * visionDim, baseAmbient[1] * boost * visionDim, baseAmbient[2] * boost * visionDim * (1.0f + 0.6f * vision) };
			settings.EnvironmentIntensity = baseEnvironment * (1.0f + flash * 2.0f) * visionDim;
		}

		return thunder;
	}

	void NightCity::SetVision(Engine::Scene& scene, float amount)
	{
		vision = std::clamp(amount, 0.0f, 1.0f);
		auto* render = scene.GetRenderServices();

		if (!render || !render->Settings)
		{
			return;
		}

		// A cold, desaturated, darker world with a teal cast (the enemies glow through it).
		auto& settings = *render->Settings;
		auto& grade = settings.Grade;
		const float v = vision;
		grade.Saturation = glm::mix(0.95f, 0.25f, v);
		grade.ShadowTint = { glm::mix(-0.012f, -0.02f, v), glm::mix(0.0f, 0.02f, v), glm::mix(0.03f, 0.06f, v) };
		grade.MidTint = { glm::mix(0.012f, -0.03f, v), glm::mix(0.006f, 0.02f, v), glm::mix(-0.006f, 0.06f, v) };
		grade.HighlightTint = { glm::mix(0.07f, -0.02f, v), glm::mix(0.035f, 0.05f, v), glm::mix(-0.03f, 0.1f, v) };
		grade.Grain = glm::mix(0.12f, 0.3f, v);
		settings.Effects.Vignette = glm::mix(0.5f, 0.85f, v);
		settings.Effects.ChromaticAberration = glm::mix(0.0012f, 0.004f, v);
		settings.Post.Exposure.Compensation = glm::mix(1.45f, 0.6f, v);

		if (scan)
		{
			scan->Settings.Amount = v;
		}
	}

	void NightCity::SetScanPulse(const glm::vec3& origin, float radius, float strength)
	{
		if (scan)
		{
			scan->Settings.Origin = { origin.x, origin.y, origin.z };
			scan->Settings.PulseRadius = radius;
			scan->Settings.PulseStrength = strength;
		}
	}

	float NightCity::Wetness() const
	{
		return weather && active ? weather->GetWetness() : 0.0f;
	}

	void NightCity::Leave(Engine::Scene& scene)
	{
		if (auto* render = scene.GetRenderServices(); render && render->Renderer && active)
		{
			outline->Clear();
			render->Renderer->RemoveFeature(ocean.get());
			render->Renderer->RemoveFeature(weather.get());
			render->Renderer->RemoveFeature(lightning.get());
			render->Renderer->RemoveFeature(arcs.get());
			render->Renderer->RemoveFeature(scan.get());
			render->Renderer->RemoveFeature(outline.get());

			if (render->Settings)
			{
				render->Settings->Ambient = baseAmbient;
				render->Settings->EnvironmentIntensity = baseEnvironment;
			}
		}

		if (scene.GetRegistry().valid(moon))
		{
			scene.DestroyEntity(moon);
		}

		moon = entt::null;
		active = false;
		vision = 0.0f;
	}

	void NightCity::Arc(const glm::vec3& from, const glm::vec3& to, float width, std::uint32_t seed, float life, float intensity)
	{
		if (!arcs || !active || live.size() > 160)
		{
			return;
		}

		live.push_back({ from, to, width, seed, life, intensity });
	}

	void NightCity::Current(const glm::vec3& from, const glm::vec3& to, float width, std::uint32_t seed, float intensity)
	{
		if (!arcs || !active)
		{
			return;
		}

		// Cold blue-white current: thin, jagged, forking, re-forming about 28 times a second.
		Engine::ElectricArcs::Arc arc;
		arc.Start = { from.x, from.y, from.z };
		arc.End = { to.x, to.y, to.z };
		arc.Color = { 0.3f, 0.62f, 1.0f };
		arc.Width = std::max(width * 0.6f, 0.006f);
		arc.Intensity = intensity;
		arc.Jaggedness = 0.26f;
		arc.Branching = 0.6f;
		arc.Rate = 28.0f;
		arc.Seed = seed;
		arcs->Draw(arc);
	}

} // namespace Game::ManCat
