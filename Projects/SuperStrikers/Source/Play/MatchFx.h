#pragma once

#include "Sim/Match.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace Engine
{
	struct RenderSettings;
	class Scene;
	class VfxDirector;
	class PyroVolumes;
	class AirWarps;
	struct SimpleParticle;
} // namespace Engine

// Everything that flies, burns, smokes and bursts in a match: dust and spray off the boots, the
// ball's trail as it heats up, hits, the boards, the captains' moves, power-ups, super strikes and
// goals. Events make the bursts, the snapshot the rest, so a replay looks the same again.
namespace SuperStrikers
{

	class MatchFx
	{

	  public:

		MatchFx();
		~MatchFx();
		MatchFx(const MatchFx&) = delete;
		MatchFx& operator=(const MatchFx&) = delete;

		void Start(Engine::Scene& scene, const MatchSetup& setup, const Pitch& pitch);

		void Stop(Engine::Scene& scene);

		void SetWeather(const Weather& weather) { sky = weather; }

		void OnEvent(const MatchEvent& event, const MatchSnapshot& view);

		// dt: the seconds of play that went by (little in slow motion, none while paused).
		void Update(const MatchSnapshot& view, float dt, float realDt, const glm::vec3& camera);

		// Whatever is in the air belongs to another moment.
		void Cut();

		// 0..1: a white flash wanted over the picture (the super strike leaving the boot, a goal by one).
		float Flash() const { return flash; }

	  private:

		void Send(Engine::SimpleParticle& particle, const glm::vec3& at);

		// Hot streaks thrown along `way`.
		void Sparks(const glm::vec3& at, const glm::vec3& way, float amount, const glm::vec3& color);

		// Dust, turf, spray or snow, whatever lies there.
		void Ground(const glm::vec3& at, const glm::vec3& way, float amount);

		// A star of streaks over the picture where something big connected.
		void Star(const glm::vec3& at, const glm::vec3& carry, float amount, const glm::vec3& color);

		void Glitter(const glm::vec3& at, const glm::vec3& way, float amount, const glm::vec3& color, float spread);

		void Ball(const MatchSnapshot& view, float dt);

		void Players(const MatchSnapshot& view, float dt);

		void Hazards(const MatchSnapshot& view, float dt);

		const glm::vec3& Accent(int team) const { return accents[static_cast<std::size_t>(team & 1)]; }

		struct Burst
		{
			glm::vec3 At{ 0.0f };
			glm::vec3 Carry{ 0.0f };
			glm::vec3 Color{ 1.0f };
			float Age = 0.0f;
			float Life = 0.4f;
			float Amount = 1.0f;
			std::uint32_t Seed = 1;
		};

		std::unique_ptr<Engine::VfxDirector> director;
		std::shared_ptr<Engine::PyroVolumes> pyro;
		std::shared_ptr<Engine::AirWarps> air;
		Engine::RenderSettings* settings = nullptr;
		std::vector<Burst> bursts;

		/// Light and heat thrown out where a super strike leaves or lands: gone before it could turn
		/// into smoke and hide the play.
		struct Blow
		{
			glm::vec3 At{ 0.0f };
			glm::vec3 Color{ 1.0f };
			float Radius = 1.0f;
			float Age = 0.0f;
		};

		std::vector<Blow> blows;
		std::array<glm::vec3, 2> accents{};
		std::array<glm::vec3, 2> kits{};
		int stadium = 0;
		Pitch field;
		Weather sky;
		glm::vec3 ballBefore{ 0.0f };
		bool ballSeen = false;
		float trail = 0.0f; // Owed, particles.
		std::array<float, MaxPlayers> stride{};
		std::array<glm::vec3, MaxPlayers> before{};
		bool playersSeen = false;
		std::array<float, MaxHazards> owed{};
		float flash = 0.0f;
		float clock = 0.0f;
		float fireworks = 0.0f; // Seconds of them left,
		float nextRocket = 0.0f;
		int party = 0; // for whom.
		std::uint32_t seed = 1;

	};

} // namespace SuperStrikers
