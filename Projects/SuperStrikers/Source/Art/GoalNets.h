#pragma once

#include "Engine/Systems/Physics/ClothSheet.h"
#include "Engine/Systems/Renderer/Runtime/ClothMesh.h"
#include "Sim/MatchTypes.h"
#include "Sim/Rules.h"

#include <entt/entt.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Engine
{

	class Scene;
	class TypeRegistry;

}

namespace SuperStrikers
{

	inline constexpr int GoalSizeCount = 4;

	// A .swimnet file: the knots of a net and the cords between them. SuperStrikersBaker ties one for
	// each size of goal (Tools/Bake/Nets.cpp).
	struct NetAsset
	{
		std::vector<glm::vec3> Points;	// As it is cut.
		std::vector<glm::vec3> Hanging; // The same knots when it hangs still.
		std::vector<int> Pinned;
		std::vector<int> From; // For each cord.
		std::vector<int> To;
		std::vector<float> Lengths;
		std::vector<float> Radii;

		bool IsWhole() const; // Its lists fit together.
	};

	void RegisterNetType(Engine::TypeRegistry& types);

	// The strings in both goals: a box net (roof, back and sides in one piece) hung with slack
	// behind the frame, real cords a mesh of twelve centimetres apart. The ball's way comes
	// from the snapshots and is never changed: it carries the net with it, which bulges, whips
	// and settles; whoever stumbles in presses it. Each net sleeps while nothing stirs it.
	//
	//   GoalNets::Prepare(pitch);           // Any thread, while loading (else Spawn does it).
	//   nets.Spawn(scene, pitch);
	//   nets.Update(scene, snapshot, dt, cut); // Every frame; dt in match seconds, 0 while paused.
	//   nets.Destroy(scene);
	class GoalNets
	{

	  public:

		// Where the net is tied, from the middle of a goal's line: x away from the pitch, y up. It
		// lies on the outside of the goal's frame (Tools/Bake/Pitch.cpp): the stays run
		// back from the bar to here, then down to the ground at GoalDepth.
		static constexpr float StayRadius = 0.024f;

		static constexpr float KnotMass = 0.004f;
		static constexpr float Floor = 0.012f; // Where the lowest knots lie.

		static constexpr const char* CordMaterial = "Materials/Goal Net.swimmat";

		static std::string FileOf(const Pitch& pitch); // For the size of its goals.

		static float RoofDepth(const Pitch& pitch) { return pitch.GoalDepth * 0.42f; }

		static void Prepare(const Pitch& pitch);

		void Spawn(Engine::Scene& scene, const Pitch& pitch);

		// cut: the snapshot does not follow from the last one (a replay starts, a restart).
		void Update(Engine::Scene& scene, const MatchSnapshot& snapshot, float dt, bool cut);

		void Destroy(Engine::Scene& scene);

		// How hard the ball last pulled at a net this frame, N s (sounds, camera shake). 0: not.
		float GetPull() const { return pull; }

	  private:

		struct Net
		{
			Engine::ClothSheet Sheet;
			entt::entity Entity = entt::null;
			glm::vec3 Line{ 0.0f }; // The middle of the goal line.
			float Side = 1.0f;		// x of the way out of the pitch.
			std::uint64_t Drawn = 0;
			float Width = 0.0f;
			bool Holds = false; // The ball went in through the mouth and is not out again.
		};

		glm::vec3 ToNet(const Net& net, const glm::vec3& world) const;

		// Which way the strings are from a ball inside.
		glm::vec3 Outward(const glm::vec3& ball) const;

		bool Inside(const glm::vec3& ball) const;

		void Draw(Engine::Scene& scene, Net& net);

		std::array<Net, 2> nets;
		Engine::ClothPose pose;
		Pitch field;
		glm::vec3 ballBefore{ 0.0f };
		std::array<glm::vec3, MaxPlayers> playersBefore{};
		std::array<bool, MaxPlayers> playersThere{};
		bool hasBefore = false;
		bool spawned = false;
		float time = 0.0f;
		float pull = 0.0f;

	};

} // namespace SuperStrikers
