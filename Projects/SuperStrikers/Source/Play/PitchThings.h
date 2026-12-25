#pragma once

#include "Sim/Rules.h"

#include <entt/entt.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace Engine
{
	class Scene;
} // namespace Engine

// What lies, rolls, swings and grows on the pitch besides players and the ball: kegs, spray cans,
// grease, mud, ice, the wrecking ball, rings of force and lightning; and the marks for whoever is
// playing: a ring under their player, one under whoever a pass would reach, one where a high ball
// comes down. All of it comes from the snapshot, so replays show it too.
namespace SuperStrikers
{

	class PitchThings
	{

	  public:

		// What it is made of: Models/Pitch Things (a file for each), and Materials/ and Textures/ of the folder. The
		// clubs' colours are laid over them.
		static constexpr const char* KitFolder = "Models/Pitch Things";
		static constexpr const char* Folder = "Pitch Things/";
		static constexpr float KegRadius = 0.40f;
		static constexpr float KegHalf = 0.50f;
		static constexpr float IceHalf = 2.5f; // Half the wall's length as it is modelled.

		static std::string MaterialOf(const std::string& name);
		static std::string CanPicture(int team);

		// Asks for the files; true once they are there.
		static bool Prepare(Engine::Scene& scene, int home, int away);

		void Spawn(Engine::Scene& scene, int home, int away);

		// marks: somebody plays this and it is not a replay.
		void Update(Engine::Scene& scene, const MatchSnapshot& view, const Tuning& tuning, float dt, bool marks);

		void Destroy(Engine::Scene& scene);

	  private:

		enum Model : int
		{
			Keg,
			CanHome,
			CanAway,
			Grease,
			Mud,
			Ice,
			WreckingBall,
			WaveHome,
			WaveAway,
			BoltA,
			BoltB,
			BoltC,
			MarkHome,
			MarkAway,
			ReceiverMark,
			LandingMark,
			ModelCount,
		};

		struct Thing
		{
			entt::entity Entity = entt::null;
			bool Shown = false;
			bool Used = false;
		};

		// The next free one of a kind this frame, put there. Its entity.
		entt::entity Put(Engine::Scene& scene, Model model, const glm::vec3& at, const glm::mat3& turn, const glm::vec3& scale);

		void Lamp(Engine::Scene& scene, const glm::vec3& at, const glm::vec3& color, float strength);

		std::array<std::vector<Thing>, ModelCount> things;
		std::array<Thing, 6> lamps;
		std::size_t lampsUsed = 0;
		std::array<glm::vec3, 2> accents{};
		float clock = 0.0f;
		float markSize = 0.0f;
		int marked = -1;
		bool spawned = false;

	};

} // namespace SuperStrikers
