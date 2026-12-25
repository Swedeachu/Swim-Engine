#pragma once

#include "Sim/Rules.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <vector>

namespace Engine
{
	class Lightning;
	class OceanSurface;
	class Scene;
	class Weather;
} // namespace Engine

// The light over a ground at any hour and in any weather: sky, sun and moon, haze, clouds, rain,
// snow, lightning, the floodlights' beams, exposure and grade. Every one of them follows Set at
// once and without a hitch, so sliders can hold on to it. The grounds under a roof (the foundry,
// the bowl) get the weather through what is open of it.
namespace SuperStrikers
{

	class MatchLook
	{

	  public:

		// While loading: makes the lights and the weather. The scene's Graphics::Look is entered first.
		void Apply(Engine::Scene& scene, int stadium, const Pitch& pitch, const Weather& weather);

		// Another hour, another sky.
		void Set(Engine::Scene& scene, const Weather& weather);

		// camera and focus: where the picture is taken from and what of (shadows go to what is near).
		void Update(Engine::Scene& scene, float dt, const glm::vec3& camera, const glm::vec3& focus);

		// 0 dry .. 1 soaked: footsteps, sliding, spray.
		float Wetness() const;

		// 0..1 of the lightning in this moment.
		float Flash() const { return flash; }

		// The thunder that has just arrived, 0..1 loud; 0 none. Once.
		float TakeThunder();

		// 0 night .. 1 day.
		float Daylight() const { return day; }

		void Remove(Engine::Scene& scene);

	  private:

		void Paint(Engine::Scene& scene);
		void AddWeather(Engine::Scene& scene);
		void ShowSea(Engine::Scene& scene, bool waves);

		int stadium = 0;
		Pitch pitch;
		Weather now;
		bool applied = false;
		entt::entity sun = entt::null;
		entt::entity bolt = entt::null;
		std::vector<entt::entity> floods;
		std::shared_ptr<Engine::Weather> drops;
		std::shared_ptr<Engine::Lightning> lightning;
		std::shared_ptr<Engine::OceanSurface> sea;
		bool dropsShown = false;
		bool lightningShown = false;
		bool seaShown = false;
		float day = 1.0f;
		float skyLevel = 1.0f;
		float snow = 0.0f; // Lying.
		float flash = 0.0f;
		float nextStrike = 4.0f;
		float thunderIn = -1.0f;
		float thunderLoud = 0.0f;
		float thunder = 0.0f;
		float time = 0.0f;
		std::uint32_t random = 7u;
	};

} // namespace SuperStrikers
