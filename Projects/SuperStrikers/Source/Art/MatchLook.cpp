#include "Art/MatchLook.h"

#include "Engine/Components/Light.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Renderer/Features/Lightning.h"
#include "Engine/Systems/Renderer/Features/Ocean.h"
#include "Engine/Systems/Renderer/Features/Weather.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Runtime/GameGraphics.h"
#include "Art/StadiumShape.h"
#include "GameFiles.h"
#include "Sim/Teams.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace SuperStrikers
{

	namespace
	{

		std::array<float, 3> Rgb(const glm::vec3& c) { return { c.r, c.g, c.b }; }

		// Degrees over the horizon. Up at six, down at eight in the evening, and never so high that
		// a player has no shadow to stand on.
		float SunHeight(float hour)
		{
			const float t = (hour - 6.0f) / 14.0f;
			return t >= 0.0f && t <= 1.0f ? 44.0f * std::sin(t * Pi) : -34.0f * std::sin((hour < 6.0f ? (hour + 4.0f) : (hour - 20.0f)) / 10.0f * Pi);
		}

		// Toward the sun, or the moon at night. Always from the camera's side of the ground: what is
		// watched is lit from the front, with the shadows falling away.
		glm::vec3 TowardLight(float hour, float height)
		{
			const float t = hour >= 6.0f && hour <= 20.0f ? (hour - 6.0f) / 14.0f : (hour < 6.0f ? hour + 4.0f : hour - 20.0f) / 10.0f;
			const float across = std::cos(t * Pi) * 0.92f;
			const float el = glm::radians(std::max(height, 9.0f));
			const glm::vec2 flat = glm::normalize(glm::vec2(across, 0.42f + 0.3f * std::sin(t * Pi)));
			return { flat.x * std::cos(el), std::sin(el), flat.y * std::cos(el) };
		}

		constexpr float SeaLevel = -2.7f; // StadiumDocks.

	} // namespace

	void MatchLook::Apply(Engine::Scene& scene, int ground, const Pitch& field, const Weather& weather)
	{
		stadium = ground;
		pitch = field;
		now = weather;
		snow = weather.Snow;
		time = 0.0f;
		flash = thunder = 0.0f;
		thunderIn = -1.0f;
		nextStrike = 3.0f;
		applied = true;

		if (auto* render = scene.GetRenderServices(); render && render->Settings)
		{
			render->Settings->ResetEnvironment();
		}

		sun = scene.CreateEntity("Sun");
		scene.AddComponent<Engine::Transform>(sun, Engine::Transform({ 0.0f, 100.0f, 0.0f }, glm::vec3(1.0f)));
		Engine::Light light;
		light.Kind = Engine::LightKind::Directional;
		light.CastShadows = true;
		scene.AddComponent<Engine::Light>(sun, light);
		// The lightning's: over the far side, no shadows, dark until it strikes.
		bolt = scene.CreateEntity("Lightning light");
		scene.AddComponent<Engine::Transform>(bolt, Engine::Transform({ 0.0f, 100.0f, 0.0f }, glm::vec3(1.0f), glm::quatLookAt(glm::normalize(glm::vec3(0.25f, -0.8f, 0.5f)), glm::vec3(0, 1, 0))));
		light.CastShadows = false;
		light.Color = { 0.72f, 0.82f, 1.0f };
		light.Intensity = 0.0f;
		light.Enabled = false;
		scene.AddComponent<Engine::Light>(bolt, light);

		for (const Flood& flood : StadiumFloods(stadium, pitch))
		{
			const glm::vec3 way = flood.Target - flood.Position;
			const float distance = glm::length(way);
			const entt::entity e = scene.CreateEntity("Floodlight");
			// In front of its glass, so that the bank does not stand in its own beam.
			scene.AddComponent<Engine::Transform>(e, Engine::Transform(flood.Position + way / distance * 0.35f, glm::vec3(1.0f), glm::quatLookAt(way / distance, glm::vec3(0, 1, 0))));
			Engine::Light spot;
			spot.Kind = Engine::LightKind::Spot;
			spot.Color = flood.Color;
			spot.Intensity = 0.0f;
			spot.Range = distance * 2.6f;
			spot.OuterCone = flood.Cone;
			spot.InnerCone = flood.Cone * 0.5f;
			spot.CastShadows = flood.Shadows;
			spot.ShadowPriority = 10.0f;
			scene.AddComponent<Engine::Light>(e, spot);
			floods.push_back(e);
		}

		AddWeather(scene);
		Paint(scene);
	}

	void MatchLook::Set(Engine::Scene& scene, const Weather& weather)
	{
		if (!applied || weather == now)
		{
			return;
		}

		// A slider moved: what lies on the ground goes with it.
		snow = weather.Snow != now.Snow ? weather.Snow : snow;
		now = weather;
		Paint(scene);
	}

	void MatchLook::AddWeather(Engine::Scene& scene)
	{
		auto* render = scene.GetRenderServices();

		if (!render || !render->HasRenderer())
		{
			return;
		}

		// All of it is there from the start, falling or not: turning rain up must not stop a frame.
		// Kept across visits, for the GPU may still be using it when the scene exits.
		if (!drops)
		{
			drops = std::make_shared<Engine::Weather>();
			lightning = std::make_shared<Engine::Lightning>();
		}

		auto& w = drops->Settings;
		w.Radius = 26.0f;
		w.Height = 30.0f;
		w.ClearDrops = true;
		w.LensFade = true;
		w.DropWidth = 0.004f;
		w.DropLength = 0.5f;
		w.RainSpeed = 16.0f;
		w.WetnessRise = 0.5f;
		w.WetnessDry = 0.06f;
		w.FlakeSize = 0.022f;
		w.SplashRadius = 22.0f;
		constexpr int Cells = 96;
		constexpr float Cell = 1.5f;
		std::vector<float> roof(static_cast<std::size_t>(Cells * Cells));

		for (int z = 0; z < Cells; ++z)
		{
			for (int x = 0; x < Cells; ++x)
			{
				const float height = StadiumRoof(stadium, pitch, (static_cast<float>(x) + 0.5f - Cells * 0.5f) * Cell, (static_cast<float>(z) + 0.5f - Cells * 0.5f) * Cell);
				roof[static_cast<std::size_t>(z * Cells + x)] = std::max(height, 0.0f);
			}
		}

		drops->SetOcclusion(-Cells * 0.5f * Cell, -Cells * 0.5f * Cell, Cell, Cells, roof);
		render->Renderer->AddFeature(drops);
		dropsShown = true;
		lightning->Settings.Intensity = 320.0f;
		render->Renderer->AddFeature(lightning);
		lightningShown = true;

		if (static_cast<StadiumId>(stadium) == StadiumId::Docks)
		{
			if (!sea)
			{
				sea = std::make_shared<Engine::OceanSurface>();
			}

			auto& surface = sea->Settings;
			surface.Height = SeaLevel;
			surface.Extent = 1600.0f;
			surface.DeepColor = { 0.005f, 0.016f, 0.021f };
			surface.ScatterColor = { 0.02f, 0.075f, 0.08f };
			surface.FoamColor = { 0.5f, 0.54f, 0.56f };
			surface.Lod.FarFieldExtent = 6000.0f;
			auto& waves = sea->Simulation->Settings;
			waves.WindSpeed = 7.5f;
			waves.Amplitude = 0.45f; // Under the quay's edge whatever blows.
			waves.WindDirectionDegrees = 70.0f;
			waves.Choppiness = 1.1f;
			waves.FoamThreshold = 0.42f;
		}
	}

	void MatchLook::ShowSea(Engine::Scene& scene, bool waves)
	{
		auto* render = scene.GetRenderServices();
		auto& registry = scene.GetRegistry();

		if (!sea || !render || !render->Renderer)
		{
			return;
		}

		if (waves != seaShown)
		{
			seaShown = waves;
			waves ? static_cast<void>(render->Renderer->AddFeature(sea)) : static_cast<void>(render->Renderer->RemoveFeature(sea.get()));
		}

		using Flags = Swim::Render::RenderObjectFlags;
		const Flags flags = waves ? Flags::None : Flags::Visible | Flags::Static;

		for (const entt::entity sheet : GroundDressing().Sea)
		{
			if (registry.valid(sheet) && registry.all_of<Engine::MeshRenderer>(sheet) && registry.get<Engine::MeshRenderer>(sheet).Flags != flags)
			{
				registry.patch<Engine::MeshRenderer>(sheet, [&](Engine::MeshRenderer& renderer) { renderer.Flags = flags; });
			}
		}
	}

	void MatchLook::Paint(Engine::Scene& scene)
	{
		auto& registry = scene.GetRegistry();
		auto* render = scene.GetRenderServices();
		const GroundMood& mood = GetGroundMood(stadium);
		const bool inside = StadiumIndoors(stadium);
		const float height = SunHeight(now.Hour);
		const glm::vec3 toward = TowardLight(now.Hour, std::abs(height));
		day = glm::smoothstep(-5.0f, 14.0f, height);
		const float dusk = std::exp(-std::pow((height - 2.0f) / 8.5f, 2.0f)); // Dawn too.
		const float wet = std::max(now.Rain, now.Snow * 0.8f);
		const float cover = std::clamp(std::max(now.Clouds, wet * 0.95f + 0.25f * now.Storm), 0.0f, 1.0f);
		const float grey = glm::smoothstep(0.45f, 1.0f, cover);

		// The sun until it is down, the moon after.
		const bool sunUp = height > -3.0f;
		const float strength = sunUp ? glm::smoothstep(-3.0f, 24.0f, height) : 0.0f;
		const glm::vec3 warm = glm::mix(glm::vec3(1.0f, 0.42f, 0.15f), glm::vec3(1.0f, 0.95f, 0.86f), glm::smoothstep(0.0f, 26.0f, height));
		const float sunLux = sunUp ? glm::mix(2.8f, 15.0f, strength) * (1.0f - 0.86f * grey) * glm::smoothstep(-3.0f, 1.5f, height) : 0.55f * (1.0f - 0.7f * grey) * glm::smoothstep(3.0f, 12.0f, -height);

		if (auto* light = registry.valid(sun) ? registry.try_get<Engine::Light>(sun) : nullptr)
		{
			light->Color = sunUp ? warm : glm::vec3(0.55f, 0.68f, 1.0f);
			light->Intensity = sunLux;
			// Indoors nothing keeps the moon out once the roof has stopped casting.
			light->Enabled = sunLux > 0.01f && (sunUp || !inside);
			registry.get<Engine::Transform>(sun).SetRotation(glm::quatLookAt(-toward, std::abs(toward.y) > 0.99f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0)));
		}

		// The floodlights: from sundown, and whenever the weather makes it dark.
		const float dark = std::max(1.0f - glm::smoothstep(3.0f, 17.0f, height), glm::smoothstep(0.55f, 0.95f, grey) * 0.7f);
		const float level = inside ? std::max(dark, 0.72f) : dark;
		const auto lamps = StadiumFloods(stadium, pitch);

		for (std::size_t k = 0; k < floods.size() && k < lamps.size(); ++k)
		{
			if (auto* light = registry.valid(floods[k]) ? registry.try_get<Engine::Light>(floods[k]) : nullptr)
			{
				const float distance = glm::length(lamps[k].Target - lamps[k].Position);
				light->Intensity = lamps[k].Lux * distance * distance * level;
				light->Enabled = level > 0.01f;
				// A spot's shadow map is drawn whole every frame: not while the sun's are the ones seen.
				light->CastShadows = lamps[k].Shadows && (inside || height < 8.0f || grey > 0.6f);
			}
		}

		Dressing& dressing = GroundDressing();
		dressing.Floods = level;
		dressing.Sun = sunUp && (height > 2.0f || inside);
		dressing.Night = inside ? 1.0f : std::max(1.0f - day, grey * 0.5f);
		// As bright as the day asks for: a screen that cannot be read is a black hole in the stand.
		dressing.Screens = inside ? 2.3f : glm::mix(2.0f, 3.8f, day * (1.0f - 0.5f * grey));

		if (!render || !render->Settings)
		{
			return;
		}

		auto& settings = *render->Settings;
		glm::vec3 zenith = glm::mix(glm::vec3(0.0055f, 0.0085f, 0.021f), glm::vec3(0.1f, 0.25f, 0.58f), day);
		glm::vec3 horizon = glm::mix(glm::vec3(0.014f, 0.019f, 0.034f) + mood.City, glm::mix(glm::vec3(0.52f, 0.64f, 0.78f), mood.Haze, 0.35f), day);
		zenith = glm::mix(zenith, glm::vec3(0.055f, 0.085f, 0.2f), 0.62f * dusk);
		// The fire is low on the sky; what is over it is still blue.
		horizon = glm::mix(horizon, glm::mix(glm::vec3(0.5f, 0.2f, 0.11f), glm::vec3(0.98f, 0.5f, 0.24f), glm::smoothstep(-6.0f, 5.0f, height)), 0.72f * dusk);
		const glm::vec3 overcast = glm::vec3(0.36f, 0.39f, 0.43f) * glm::mix(0.045f, 1.0f, day) + mood.City * 0.5f * (1.0f - day);
		zenith = glm::mix(zenith, overcast * 0.8f, 0.9f * grey);
		horizon = glm::mix(horizon, overcast * 1.15f, 0.86f * grey);
		skyLevel = glm::mix(1.0f, 1.65f, day) * (1.0f - 0.3f * now.Storm);
		const glm::vec3 floor = glm::mix(glm::vec3(0.018f, 0.017f, 0.019f), mood.Haze * 0.34f, day);
		auto& sky = settings.Sky;
		sky.ZenithColor = Rgb(zenith);
		sky.HorizonColor = Rgb(horizon);
		sky.GroundColor = Rgb(floor);
		sky.SunDirection = Rgb(toward);
		sky.SunColor = Rgb((sunUp ? warm * glm::mix(6.0f, 11.0f, strength) : glm::vec3(0.75f, 0.82f, 1.0f) * 1.8f) * (1.0f - 0.97f * grey));
		sky.SunSharpness = sunUp ? 420.0f : 2200.0f;
		sky.GroundFalloff = 9.0f;
		sky.Intensity = skyLevel;
		settings.SkyClouds.Cover = cover;
		settings.SkyClouds.Seed = static_cast<float>(mood.Seed);
		settings.SkyBackground = true;
		settings.SkyBackgroundGround = Rgb(horizon * 0.6f);
		// Without traced light the sky would shine through a roof.
		const bool traced = Engine::GameGraphics::PathTracing();
		settings.EnvironmentIntensity = inside && !traced ? 0.16f : 0.85f;
		const glm::vec3 fill = inside ? mood.Inside : glm::mix(glm::vec3(0.032f, 0.036f, 0.05f) + mood.City * 0.35f, glm::mix(glm::vec3(0.17f, 0.168f, 0.165f), zenith, 0.3f), day);
		settings.Ambient = Rgb(fill);

		auto& fog = settings.ScreenSpace.Fog;
		fog.Enabled = true;
		fog.Density = 0.0007f * mood.Dust + 0.0035f * wet + 0.034f * now.Fog * now.Fog + 0.004f * now.Fog;
		fog.HeightFalloff = glm::mix(0.012f, 0.045f, now.Fog);
		fog.BaseHeight = 0.0f;
		// What the haze is lit by: the sky, and at night the lamps in it.
		const glm::vec3 haze = inside ? mood.Inside * 1.5f : glm::mix(horizon * 0.62f * skyLevel, glm::vec3(0.075f, 0.08f, 0.092f), (1.0f - day) * 0.55f * (1.0f - dusk));
		fog.Color = Rgb(haze);
		fog.SunColor = Rgb(warm * 0.32f * strength * (1.0f - grey) * (inside ? 0.0f : 1.0f));
		fog.SunDirection = Rgb(-toward);
		fog.StartDistance = glm::mix(45.0f, 6.0f, now.Fog);
		fog.MaxDistance = 900.0f;

		// Half-size screen passes, as the racer's: they are most of a frame at full size.
		auto& ssr = settings.ScreenSpace.Reflections;
		ssr.Enabled = true;
		ssr.HalfResolution = true;
		ssr.MaxSteps = 40;
		ssr.Stride = 3.0f;
		ssr.RefineSteps = 3;
		ssr.MaxDistance = 45.0f;
		ssr.BackFaces = false;
		ssr.MaxRoughness = 0.5f;
		auto& ao = settings.ScreenSpace.AmbientOcclusion;
		ao.HalfResolution = true;
		ao.SliceCount = 1;
		ao.StepCount = 3;

		auto& post = settings.Post;
		const float bright = inside ? 0.12f : day;
		post.ToneMap.Operator = Swim::Render::ToneMapper::Aces;
		post.Exposure.Mode = Swim::Render::ExposureMode::Automatic;
		post.Exposure.Compensation = glm::mix(0.95f, 1.2f, bright) + 0.75f * now.Snow + 0.25f * now.Rain; // Snow fills the meter: the people on it must not go black.
		// A floodlit pitch under a black sky is the subject: the eye may not open up for the sky.
		post.Exposure.MinEv100 = glm::mix(-1.6f, -1.2f, bright);
		post.Exposure.MaxEv100 = glm::mix(2.6f, 5.0f, bright) - 0.6f * now.Snow;
		post.Exposure.HighPercentile = glm::mix(0.94f, 0.86f, bright);
		post.Exposure.SpeedUp = 1.4f;
		post.Grading.Temperature = mood.Temperature + 0.05f * dusk - 0.05f * grey;
		post.Grading.Tint = 0.0f;
		post.Grading.Contrast = 1.07f;
		post.Grading.Saturation = mood.Saturation * (1.0f - 0.1f * grey);
		post.Bloom.Enabled = true;
		post.Bloom.Intensity = glm::mix(0.17f, 0.09f, bright);
		post.Bloom.Threshold = glm::mix(1.1f, 1.2f, bright);
		auto& grade = settings.Grade;
		grade.Contrast = 1.14f;
		grade.Pivot = 0.2f;
		grade.Lift = { 0.0f, 0.0f, 0.0f };
		grade.ShadowTint = Rgb(mood.Shadow);
		grade.MidTint = { 0.0f, 0.0f, 0.0f };
		grade.HighlightTint = Rgb(mood.Highlight);
		grade.Shoulder = 0.5f;
		grade.Sharpen = 0.1f;
		grade.Grain = 0.05f;
		grade.Vibrance = 0.14f;
		grade.Saturation = 1.0f;
		settings.Effects.Vignette = 0.22f;
		settings.Effects.ChromaticAberration = 0.0004f;
		settings.Sharpening = 0.22f;
		settings.ClusterFar = 260.0f;

		if (drops)
		{
			auto& w = drops->Settings;
			w.Intensity = std::max(now.Rain, now.Snow);
			w.Snow = now.Rain + now.Snow > 0.001f ? now.Snow / (now.Rain + now.Snow) : 0.0f;
			w.Opacity = glm::mix(0.78f, 0.72f, w.Snow);
			w.Brightness = glm::mix(2.4f, 1.05f, w.Snow);
			// From where the wind comes; the drops lean the way it blows.
			drops->Wind.Direction = { std::cos(now.WindFrom), std::sin(now.WindFrom) };
			drops->Wind.Speed = now.Wind;
		}

		if (sea)
		{
			const glm::vec3 above = glm::mix(horizon, zenith, 0.5f) * skyLevel;
			sea->Settings.AmbientColor = Rgb(above);
			sea->Settings.SunScatter = 2.4f * strength * (1.0f - grey);
		}
	}

	void MatchLook::Update(Engine::Scene& scene, float dt, const glm::vec3& camera, const glm::vec3& focus)
	{
		if (!applied)
		{
			return;
		}

		time += dt;
		auto* render = scene.GetRenderServices();
		auto& registry = scene.GetRegistry();
		const auto roll = [this]
		{
			random = random * 1664525u + 1013904223u;
			return static_cast<float>((random >> 8u) & 0xffffu) / 65535.0f;
		};

		if (sea)
		{
			ShowSea(scene, !Engine::GameGraphics::PathTracing());
		}

		if (render && render->Settings)
		{
			render->Settings->SkyClouds.Drift += dt * (0.4f + 0.12f * now.Wind);
			render->Settings->EnvironmentIntensity = StadiumIndoors(stadium) && !Engine::GameGraphics::PathTracing() ? 0.16f : 0.85f;
		}

		if (render && render->Settings)
		{
			// The sun's shadow maps end where the pitch does, seen from here, and most of them go to
			// where the players are: spread over the whole city they would blur a man away.
			auto& cascades = render->Settings->Shadow.Cascades;
			cascades.Count = 3;
			cascades.MaxDistance = std::clamp(glm::distance(camera, focus) + pitch.HalfWidth + 10.0f, 45.0f, 130.0f);
			cascades.SplitLambda = 0.3f;
			cascades.CasterExtension = 90.0f;
			render->Settings->Shadow.PcfRadius = 1; // A wider one blurs a man at broadcast distance away.
		}

		if (drops && dropsShown)
		{
			constexpr std::uint32_t Most[] = { 8192, 24576, 49152 };
			drops->Settings.MaxParticles = Most[Engine::GameGraphics::EffectsLevel()];
			drops->Settings.MaxSplashes = Most[Engine::GameGraphics::EffectsLevel()] / 12;
			drops->Settings.WetnessRise = 0.5f;
			drops->Advance(dt);

			if (render && render->Settings)
			{
				// Snow wets the ground too, a little.
				const float soaked = std::max(drops->GetWetness() * (now.Rain > now.Snow ? 1.0f : 0.35f), 0.0f);
				render->Settings->Rain.Wetness = soaked;
				render->Settings->Rain.Rate = StadiumIndoors(stadium) ? now.Rain * 0.35f : now.Rain;
				render->Settings->Rain.Puddles = 0.16f + 0.14f * now.Rain; // Few: each is a mirror for the lamps.
			}
		}

		// Snow settles while it falls and goes when it has stopped.
		const float lying = now.Snow;
		snow += std::clamp(lying - snow, -dt * 0.02f, dt * 0.05f);
		GroundDressing().Snow = snow;

		// Lightning, now here, now there, behind the far side.
		if (now.Storm > 0.02f && time > nextStrike)
		{
			nextStrike = time + glm::mix(19.0f, 4.5f, now.Storm) * (0.45f + 1.1f * roll());
			const float away = glm::mix(520.0f, 170.0f, roll() * now.Storm);
			const float side = (roll() * 2.0f - 1.0f) * away * 0.7f;

			if (lightning)
			{
				Engine::Lightning::StrikeDesc strike;
				strike.Start = { side + 60.0f * (roll() - 0.5f), 260.0f, -away };
				strike.End = { side, static_cast<StadiumId>(stadium) == StadiumId::Rooftop ? -60.0f : 0.0f, -away };
				strike.Width = 0.7f;
				strike.Seed = random;
				strike.Intensity = 0.7f + 0.5f * roll();
				lightning->Strike(strike);
			}

			thunderIn = away / 340.0f;
			thunderLoud = glm::mix(0.35f, 1.0f, 1.0f - (away - 170.0f) / 350.0f);
		}

		if (thunderIn >= 0.0f)
		{
			thunderIn -= dt;

			if (thunderIn < 0.0f)
			{
				thunder = thunderLoud;
			}
		}

		const float struck = lightning ? std::min(lightning->GetFlash(), 1.5f) : 0.0f;

		if (struck > 0.001f || flash > 0.0f)
		{
			flash = struck > 0.001f ? std::min(struck, 1.0f) : 0.0f;
			GroundDressing().Flash = flash;

			if (auto* light = registry.valid(bolt) ? registry.try_get<Engine::Light>(bolt) : nullptr)
			{
				light->Intensity = StadiumIndoors(stadium) ? 0.0f : struck * glm::mix(3.0f, 6.0f, day);
				light->Enabled = light->Intensity > 0.01f;
			}

			if (render && render->Settings)
			{
				render->Settings->Sky.Intensity = skyLevel * (1.0f + struck * glm::mix(5.0f, 0.6f, day));
			}
		}
	}

	float MatchLook::Wetness() const { return drops && dropsShown ? drops->GetWetness() * (now.Rain >= now.Snow ? 1.0f : 0.35f) : 0.0f; }

	float MatchLook::TakeThunder()
	{
		const float loud = thunder;
		thunder = 0.0f;
		return loud;
	}

	void MatchLook::Remove(Engine::Scene& scene)
	{
		auto* render = scene.GetRenderServices();

		if (render && render->Renderer)
		{
			if (dropsShown)
			{
				render->Renderer->RemoveFeature(drops.get());
			}

			if (lightningShown)
			{
				render->Renderer->RemoveFeature(lightning.get());
			}

			if (seaShown)
			{
				render->Renderer->RemoveFeature(sea.get());
			}
		}

		dropsShown = lightningShown = seaShown = false;
		sea.reset();

		for (const entt::entity e : { sun, bolt })
		{
			if (scene.GetRegistry().valid(e))
			{
				scene.DestroyEntity(e);
			}
		}

		for (const entt::entity e : floods)
		{
			if (scene.GetRegistry().valid(e))
			{
				scene.DestroyEntity(e);
			}
		}

		floods.clear();
		sun = bolt = entt::null;
		applied = false;
	}

} // namespace SuperStrikers
