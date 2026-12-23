#pragma once

#include "Game/Racing/Track.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <memory>

namespace Engine
{
	class OceanSurface;
	class Scene;
	class Weather;
} // namespace Engine

// A track's sky, sun, haze, weather and colour grade. The grade is the PS2/PS3 racer look:
// slightly crushed blacks, a hot bloom, film grain, a vignette, and each environment's own
// cast (sodium orange at night, grey-green rain, bleached desert, cold blue snow).
namespace Game::Racing
{

	class TrackScenery;

	class RaceLook
	{

	  public:

		void Apply(Engine::Scene& scene, const TrackTheme& theme, const TrackScenery& scenery);

		void Update(Engine::Scene& scene, float dt);

		void Remove(Engine::Scene& scene);

		// Wet road shine from the rain (0..1).
		float Wetness() const;

		bool Raining() const { return rain > 0.01f; }

	  private:

		// Sky, light, haze and grade for the theme and the picture chosen (Graphics::Picture).
		void ApplyPicture(Engine::Scene& scene);

		void AddWeather(Engine::Scene& scene, const TrackScenery& scenery);

		// The open sea of a course that has one: the engine's ocean, in the place of the flat sheet.
		// The path tracer does not see it, so there the sheet stays.
		void AddSea(Engine::Scene& scene, const TrackScenery& scenery);
		void ShowSea(Engine::Scene& scene, bool waves);

		TrackTheme shownTheme{};
		bool clear = false; // Dressed for the Modern picture.
		std::shared_ptr<Engine::Weather> weather;
		std::shared_ptr<Engine::OceanSurface> sea;
		entt::entity seaSheet = entt::null;
		bool hasSea = false;
		bool seaShown = false;
		entt::entity sun = entt::null;
		bool active = false;
		float rain = 0.0f;
		float snow = 0.0f;
	};

} // namespace Game::Racing
