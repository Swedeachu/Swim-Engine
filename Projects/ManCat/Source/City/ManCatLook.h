#pragma once

#include "Engine/Jobs/LoadTimer.h"
#include "Engine/Runtime/GameGraphics.h"
#include "City/ManCatCity.h"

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

namespace ManCat
{

	// This game's graphics settings (mancat_graphics_profile, ...).
	Engine::GameGraphics::Game& GraphicsSettings();

	// mancat_log (0 when the variable is missing).
	int LogLevel();

	void RegisterLog(Swim::Commands::CommandRegistry& commands);

	// With mancat_log 2: prints how long a part of a load held up the main thread.
	class LoadTimer : public Swim::Jobs::LoadTimer
	{

	  public:

		explicit LoadTimer(const char* name) : Swim::Jobs::LoadTimer("ManCat", name, LogLevel() >= 2) {}

	};

	// The storm all round, with the moon in it: what the sky shows while a night is on.
	inline constexpr const char* SkyPicture = "Textures/Sky/Storm.png";

	// Where the moon hangs in it: low and huge over the skyline.
	inline const glm::vec3 MoonDisc = glm::normalize(glm::vec3(-0.97f, 0.25f, -0.06f));

	// The weather and the light, as the city's scene says (CityScene.h).
	struct StormSettings
	{
		float Rain = 1.0f;
		float Puddles = 0.56f;
		float Wind = 3.6f;			   // Metres a second: the rain is driven at a slant.
		float WindFrom = 0.6435011f;   // The way it blows, radians.
		float Fog = 0.0095f;
		float Exposure = 1.15f;
		float Moon = 3.6f; // The one shadowing light: a cold key that rims every silhouette.
		float LightningFrom = 6.0f; // Seconds between two bolts, at least,
		float LightningTo = 18.0f;	// and at most.
		// The street stands 2.6 m over the mean sea: at 11 m/s the biggest crests come up through it.
		float SeaWind = 8.5f;

		bool operator==(const StormSettings&) const = default;
	};

	// The storm over Port Feline, shared by the title screen and the game: night sky, rain and
	// wet streets, lightning over the sea and its thunder, the sea round the island, and the
	// grade (cold blue shadows, sodium-orange highlights, a heavy vignette).
	class NightCity
	{

	  public:

		void Enter(Engine::Scene& scene, const CityData& city, const StormSettings& storm, bool firstLook);

		// Other weather over the same city.
		void SetStorm(Engine::Scene& scene, const StormSettings& storm);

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
		StormSettings storm;
		float nextStrike = 4.0f;
		float flash = 0.0f;
		float vision = 0.0f;
		std::array<float, 3> baseAmbient{};
		float baseEnvironment = 1.0f;
		std::mt19937 random{ 4242u };
		bool active = false;

	};

} // namespace ManCat
