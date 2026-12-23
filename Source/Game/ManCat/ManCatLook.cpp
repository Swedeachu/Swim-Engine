#include "Game/ManCat/ManCatLook.h"
#include "Game/GameGraphics.h"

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
#include <array>
#include <cmath>
#include <cstddef>
#include <span>
#include <thread>
#include <vector>

namespace Game::ManCat
{

	namespace
	{

		// The night's grade: slate and teal, near-black shadows, only the lamps and signs warm.
		constexpr float BaseExposure = 1.15f;
		constexpr glm::vec3 ShadowTint{ -0.006f, 0.002f, 0.008f };
		constexpr glm::vec3 MidTint{ -0.012f, 0.004f, 0.01f };
		constexpr glm::vec3 HighlightTint{ 0.01f, 0.016f, 0.012f };

		// Where the moon hangs: low and huge over the skyline. Its light comes from higher up, so it
		// still reaches into the streets.
		const glm::vec3 MoonDisc = glm::normalize(glm::vec3(-0.97f, 0.25f, -0.06f));
		const glm::vec3 MoonLight = glm::normalize(glm::vec3(-0.76f, 0.6f, -0.24f));

		float SkyHash(int x, int y)
		{
			std::uint32_t h = std::uint32_t(x) * 374761393u + std::uint32_t(y) * 668265263u;
			h = (h ^ (h >> 13)) * 1274126177u;
			return float((h ^ (h >> 16)) & 0xFFFFFFu) / 16777216.0f;
		}

		float SkyNoise(glm::vec2 p)
		{
			const glm::vec2 i = glm::floor(p);
			glm::vec2 f = p - i;
			f = f * f * (3.0f - 2.0f * f);
			const int x = int(i.x);
			const int y = int(i.y);
			return glm::mix(glm::mix(SkyHash(x, y), SkyHash(x + 1, y), f.x), glm::mix(SkyHash(x, y + 1), SkyHash(x + 1, y + 1), f.x), f.y);
		}

		float SkyFbm(glm::vec2 p, int octaves)
		{
			float sum = 0.0f;
			float amplitude = 0.5f;

			for (int o = 0; o < octaves; ++o)
			{
				sum += amplitude * SkyNoise(p);
				p = glm::vec2(p.x * 1.62f - p.y * 1.18f, p.x * 1.18f + p.y * 1.62f) + 13.7f;
				amplitude *= 0.52f;
			}

			return sum;
		}

		// The storm: torn cloud decks streaming over a huge moon, their edges silver where it
		// shines through, their bellies lit faintly from below by the city. Linear radiance.
		glm::vec3 StormColor(const glm::vec3& d)
		{
			const float up = std::max(d.y, 0.0f);
			const glm::vec2 deck = glm::vec2(d.x, d.z) / (up + 0.16f);
			const glm::vec2 warp(SkyFbm(deck * 0.8f + 3.1f, 4), SkyFbm(deck * 0.8f + 9.7f, 4));
			const float high = SkyFbm(glm::vec2(deck.x * 0.7f, deck.y * 1.5f) + warp * 1.7f, 7);
			const float low = SkyFbm(deck * 1.5f + warp * 1.3f + 31.0f, 7);
			const float cover = glm::smoothstep(0.36f, 0.66f, high * 0.6f + low * 0.42f);
			const float thick = glm::smoothstep(0.42f, 0.8f, low);
			const float angle = std::acos(std::clamp(glm::dot(d, MoonDisc), -1.0f, 1.0f));
			constexpr float Radius = 0.078f;
			const float disc = glm::smoothstep(Radius, Radius - 0.0022f, angle);
			const float glow = std::exp(-angle * 4.2f);
			const float near = std::exp(-angle * 13.0f);

			// The moon's face: grey seas, bright highlands, a little limb darkening.
			const glm::vec3 right = glm::normalize(glm::cross(glm::vec3(0, 1, 0), MoonDisc));
			const glm::vec3 top = glm::cross(MoonDisc, right);
			const glm::vec2 face(glm::dot(d, right) / Radius, glm::dot(d, top) / Radius);
			const float seas = glm::smoothstep(0.42f, 0.62f, SkyFbm(face * 1.5f + 5.0f, 6));
			const float craters = SkyFbm(face * 9.0f + 40.0f, 4);
			const float limb = std::sqrt(std::max(1.0f - glm::dot(face, face), 0.0f));
			const glm::vec3 moon = glm::vec3(0.3f, 0.315f, 0.31f) * (0.45f + 0.55f * seas) * (0.75f + 0.4f * craters) * (0.55f + 0.45f * limb);

			const glm::vec3 night = glm::mix(glm::vec3(0.03f, 0.045f, 0.056f), glm::vec3(0.006f, 0.011f, 0.018f), glm::smoothstep(0.0f, 0.5f, up)) + glm::vec3(0.1f, 0.14f, 0.15f) * glow * 0.32f;
			const glm::vec3 belly = glm::mix(glm::vec3(0.044f, 0.055f, 0.062f), glm::vec3(0.012f, 0.018f, 0.025f), glm::smoothstep(0.0f, 0.6f, up));
			const glm::vec3 silver = glm::vec3(0.4f, 0.5f, 0.52f) * (glow * 0.2f + near * 0.4f);
			const float rim = cover * (1.0f - cover) * 4.0f; // The torn edges catch the most.
			const glm::vec3 cloud = belly * (0.65f + 0.8f * low) + silver * (0.25f + 0.85f * rim) * (1.0f - 0.7f * thick);
			glm::vec3 color = glm::mix(night + moon * disc, cloud, cover * (disc > 0.0f ? 0.78f : 0.94f));
			// The haze over the city takes the last few degrees.
			return glm::mix(color, glm::vec3(0.045f, 0.06f, 0.068f) * (1.0f + glow), glm::smoothstep(0.12f, -0.02f, d.y));
		}

		const std::array<std::vector<std::byte>, 6>& StormSky(std::uint32_t& size)
		{
			static constexpr std::uint32_t Size = 1024;
			static const auto faces = []
			{
				std::array<std::vector<std::byte>, 6> out;
				std::vector<std::thread> workers;

				for (int face = 0; face < 6; ++face)
				{
					out[std::size_t(face)].resize(std::size_t(Size) * Size * 4);
					workers.emplace_back(
						[&out, face]
						{
							auto& pixels = out[std::size_t(face)];

							for (std::uint32_t y = 0; y < Size; ++y)
							{
								for (std::uint32_t x = 0; x < Size; ++x)
								{
									const float s = (float(x) + 0.5f) / float(Size) * 2.0f - 1.0f;
									const float t = 1.0f - (float(y) + 0.5f) / float(Size) * 2.0f;
									// The cube's axes (its +Z is the world's -Z).
									glm::vec3 c;

									switch (face)
									{
									case 0: c = { 1.0f, t, -s }; break;
									case 1: c = { -1.0f, t, s }; break;
									case 2: c = { s, 1.0f, -t }; break;
									case 3: c = { s, -1.0f, t }; break;
									case 4: c = { s, t, 1.0f }; break;
									default: c = { -s, t, -1.0f }; break;
									}

									const glm::vec3 color = StormColor(glm::normalize(glm::vec3(c.x, c.y, -c.z)));
									const std::size_t i = (std::size_t(y) * Size + x) * 4;
									// Half a step of noise: 8 bits would band in a sky this dark.
									const float dither = SkyHash(int(x) + face * 4099, int(y)) - 0.5f;

									for (int k = 0; k < 3; ++k)
									{
										const float l = std::clamp(color[k], 0.0f, 1.0f);
										const float srgb = l <= 0.0031308f ? l * 12.92f : 1.055f * std::pow(l, 1.0f / 2.4f) - 0.055f;
										pixels[i + std::size_t(k)] = std::byte(std::uint8_t(std::clamp(srgb * 255.0f + dither + 0.5f, 0.0f, 255.0f)));
									}

									pixels[i + 3] = std::byte(255);
								}
							}
						});
				}

				for (auto& worker : workers)
				{
					worker.join();
				}

				return out;
			}();
			size = Size;
			return faces;
		}

	} // namespace

	void PrepareSky()
	{
		std::uint32_t size = 0;
		StormSky(size);
	}


	void NightCity::ApplySettings(Engine::RenderSettings& settings)
	{
		// A moonless storm: a low, bruised sky lit orange from below by the city.
		const glm::vec3 towardMoon = MoonDisc;
		auto& sky = settings.Sky;
		sky.ZenithColor = { 0.008f, 0.013f, 0.02f };
		sky.HorizonColor = { 0.05f, 0.064f, 0.075f }; // The city's glow on the wet haze.
		sky.GroundColor = { 0.006f, 0.006f, 0.008f };
		sky.SunDirection = { towardMoon.x, towardMoon.y, towardMoon.z };
		sky.SunColor = { 0.02f, 0.025f, 0.035f };
		sky.SunSharpness = 900.0f;
		sky.GroundFalloff = 10.0f;
		sky.Intensity = 1.0f;
		settings.SkyBackground = true;
		settings.SkyCubemapIntensity = 1.5f; // The storm sky (StormSky).
		settings.SkyBackgroundGround = std::array<float, 3>{ 0.01f, 0.01f, 0.012f };
		// Gloomy, not black: enough bounce off the clouds that every surface still reads.
		settings.EnvironmentIntensity = 1.15f;
		settings.Ambient = { 0.034f, 0.045f, 0.058f };

		auto& fog = settings.ScreenSpace.Fog;
		fog.Enabled = true;
		fog.Density = 0.0095f;
		fog.HeightFalloff = 0.05f; // Shallow: the moon and the cloud decks stay clear above it.
		fog.BaseHeight = 0.0f;
		fog.Color = { 0.034f, 0.052f, 0.064f }; // A lit haze: buildings stand out as layered silhouettes.
		fog.SunColor = { 0.0f, 0.0f, 0.0f };
		fog.SunDirection = { -towardMoon.x, -towardMoon.y, -towardMoon.z };
		fog.StartDistance = 12.0f;
		fog.MaxDistance = 4000.0f;
		fog.MaxOpacity = 0.93f;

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
		post.Exposure.Compensation = BaseExposure;
		post.Exposure.MinEv100 = -4.0f;
		post.Exposure.MaxEv100 = 12.0f;
		post.Grading.Temperature = -12.0f;
		post.Grading.Tint = -2.0f;
		post.Grading.Contrast = 1.15f;
		post.Grading.Saturation = 0.95f;
		post.Bloom.Enabled = true;
		post.Bloom.Intensity = 0.24f;
		post.Bloom.Threshold = 0.8f;

		auto& grade = settings.Grade;
		grade.Contrast = 1.32f;
		grade.Pivot = 0.18f;
		grade.Lift = { 0.0f, 0.001f, 0.002f };
		grade.ShadowTint = { ShadowTint.r, ShadowTint.g, ShadowTint.b };
		grade.MidTint = { MidTint.r, MidTint.g, MidTint.b };
		grade.HighlightTint = { HighlightTint.r, HighlightTint.g, HighlightTint.b };
		grade.Shoulder = 0.5f;
		grade.Sharpen = 0.15f;
		grade.Grain = 0.07f;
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
		const glm::vec3 travel = -MoonLight;
		scene.AddComponent<Engine::Transform>(moon, Engine::Transform(glm::vec3(0.0f, 100.0f, 0.0f), glm::vec3(1.0f), glm::quatLookAt(travel, glm::vec3(0, 1, 0))));
		Engine::Light light;
		light.Kind = Engine::LightKind::Directional;
		light.Color = { 0.55f, 0.68f, 1.0f };
		light.Intensity = 3.6f; // A cold key from behind the clouds: rims every silhouette.
		light.CastShadows = true;
		scene.AddComponent<Engine::Light>(moon, light);

		if (!render || !render->HasRenderer())
		{
			return;
		}

		{
			std::uint32_t size = 0;
			const auto& faces = StormSky(size);
			std::array<std::span<const std::byte>, 6> views;
			std::copy(faces.begin(), faces.end(), views.begin());
			render->Renderer->SetSkyCubemap(size, views);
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
		rain.Intensity = 1.0f;
		rain.Snow = 0.0f;
		rain.MaxParticles = 65536;
		rain.Radius = 30.0f;
		rain.Height = 24.0f;
		rain.RainSpeed = 11.0f;
		rain.DropLength = 0.3f;
		rain.DropWidth = 0.0026f;
		rain.MistSheets = 225;
		rain.Opacity = 0.7f;
		rain.ClearDrops = true;
		rain.Brightness = 1.8f;
		rain.Tint = { 0.95f, 0.97f, 1.0f };
		rain.WetnessRise = 3.0f; // Already soaked when we arrive.
		rain.SplashRadius = 17.0f;
		rain.SplashSize = 0.07f;
		rain.MaxSplashes = 6144;
		weather->Wind.Direction = { 0.6f, 0.8f };
		weather->Wind.Speed = 3.6f; // Driven at a slant.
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

		constexpr std::uint32_t drops[] = { 16384, 40960, 65536 };
		weather->Settings.LensFade = true;
		weather->Settings.MaxParticles = drops[Graphics::EffectsLevel()];
		weather->Settings.MaxSplashes = drops[Graphics::EffectsLevel()] / 14;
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
			settings.Rain.Wetness = weather->GetWetness();
			settings.Rain.Rate = weather->Settings.Intensity;
			settings.Rain.Puddles = 0.56f;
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
		grade.ShadowTint = { glm::mix(ShadowTint.r, -0.02f, v), glm::mix(ShadowTint.g, 0.02f, v), glm::mix(ShadowTint.b, 0.06f, v) };
		grade.MidTint = { glm::mix(MidTint.r, -0.03f, v), glm::mix(MidTint.g, 0.02f, v), glm::mix(MidTint.b, 0.06f, v) };
		grade.HighlightTint = { glm::mix(HighlightTint.r, -0.02f, v), glm::mix(HighlightTint.g, 0.05f, v), glm::mix(HighlightTint.b, 0.1f, v) };
		grade.Grain = glm::mix(0.07f, 0.3f, v);
		settings.Effects.Vignette = glm::mix(0.5f, 0.85f, v);
		settings.Effects.ChromaticAberration = glm::mix(0.0012f, 0.004f, v);
		// Traced light has no fill of its own: the meter may open up further.
		const bool traced = Graphics::PathTracing();
		settings.Post.Exposure.MinEv100 = traced ? -7.0f : -4.0f;
		settings.Post.Exposure.Compensation = glm::mix(BaseExposure, 0.6f, v);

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
			render->Renderer->ClearSkyCubemap();
			render->Renderer->RemoveFeature(ocean.get());
			render->Renderer->RemoveFeature(weather.get());
			render->Renderer->RemoveFeature(lightning.get());
			render->Renderer->RemoveFeature(arcs.get());
			render->Renderer->RemoveFeature(scan.get());
			render->Renderer->RemoveFeature(outline.get());

			if (render->Settings)
			{
				render->Settings->Ambient = baseAmbient;
				render->Settings->Rain = {};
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
