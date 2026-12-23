#pragma once

#include "Game/ManCat/ManCatCity.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <memory>
#include <random>
#include <vector>

namespace Engine
{
	class Scene;
	class Weather;
	class Lightning;
	class OceanSurface;
	class Outline;
	class ElectricArcs;
	class ScanVision;
	struct RenderSettings;
} // namespace Engine

namespace Game::ManCat
{

	// Paints the storm's sky ahead of time (any thread, once per process; NightCity::Enter waits for it).
	void PrepareSky();

	// The storm over Port Feline, shared by the title screen and the game: night sky, rain and
	// wet streets, lightning over the sea and its thunder, the sea round the island, and the
	// grade (cold blue shadows, sodium-orange highlights, a heavy vignette).
	class NightCity
	{

	  public:

		void Enter(Engine::Scene& scene, const CityData& city, bool firstLook);

		// Returns the seconds until thunder (> 0) when a bolt struck this frame, with its loudness.
		struct Thunder
		{
			float Delay = -1.0f;
			float Loudness = 0.0f;
		};

		Thunder Update(Engine::Scene& scene, float dt, const glm::vec3& eye);

		void Leave(Engine::Scene& scene);

		float Wetness() const;

		float Flash() const { return flash; }

		// A short electric arc (the zapper): a thin, forking channel of current between two
		// points that crawls (re-forms many times a second) for `life` seconds.
		void Arc(const glm::vec3& from, const glm::vec3& to, float width, std::uint32_t seed, float life = 0.14f, float intensity = 1.0f);

		// Current drawn this frame only (anchored to something moving; call every frame).
		void Current(const glm::vec3& from, const glm::vec3& to, float width, std::uint32_t seed, float intensity = 1.0f);

		// Cat Vision: 0..1 blend into the cold detective grade.
		void SetVision(Engine::Scene& scene, float amount);

		// Cat Vision's sonar pulse: its front `radius` m out from `origin` (< 0: none).
		void SetScanPulse(const glm::vec3& origin, float radius, float strength);

		std::shared_ptr<Engine::Outline> GetOutline() const { return outline; }

		static void ApplySettings(Engine::RenderSettings& settings);

	  private:

		// Kept between visits: the GPU may still be using them when the scene exits.
		std::shared_ptr<Engine::Weather> weather;
		std::shared_ptr<Engine::Lightning> lightning;
		std::shared_ptr<Engine::OceanSurface> ocean;
		std::shared_ptr<Engine::Outline> outline;
		std::shared_ptr<Engine::ElectricArcs> arcs;
		std::shared_ptr<Engine::ScanVision> scan;
		struct LiveArc
		{
			glm::vec3 From;
			glm::vec3 To;
			float Width;
			std::uint32_t Seed;
			float Life;
			float Intensity;
		};
		std::vector<LiveArc> live;
		entt::entity moon = entt::null;
		float nextStrike = 4.0f;
		float flash = 0.0f;
		float vision = 0.0f;
		std::array<float, 3> baseAmbient{};
		float baseEnvironment = 1.0f;
		std::mt19937 random{ 4242u };
		bool active = false;

	};

} // namespace Game::ManCat
