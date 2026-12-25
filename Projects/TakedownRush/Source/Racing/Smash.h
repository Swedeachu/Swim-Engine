#pragma once

#include "Racing/Byways.h"
#include "Engine/Math/Dice.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace Engine
{
	class Scene;
}

// The carts, crates, workbenches and billboards that stand in the way: any car that touches one
// goes through it and it flies to bits. What is behind the player for a while is put back, so
// that every lap finds them again.
namespace TakedownRush
{

	class RaceDirector;
	class TrackScenery;

	struct SmashHit
	{
		int Thing = 0;
		int Car = 0;
		LooseKind Kind = LooseKind::Crates;
		int Board = -1;
		glm::vec3 At{ 0.0f };
		glm::vec3 Velocity{ 0.0f };
	};

	// A takedown by the player at one of the map's marked spots.
	struct TargetHit
	{
		int Spot = 0;
		std::string Name;
	};

	class Smash
	{

	  public:

		void Start(Engine::Scene& scene, TrackScenery& scenery);

		void Stop(Engine::Scene& scene);

		// Once a frame. What was hit since the last one.
		std::vector<SmashHit> Update(Engine::Scene& scene, TrackScenery& scenery, const RaceDirector& race, float dt);

		static constexpr int MostPieces = 56;

	  private:

		struct Piece
		{
			entt::entity Entity = entt::null;
			glm::vec3 Position{ 0.0f };
			glm::vec3 Velocity{ 0.0f };
			glm::quat Turn{ 1.0f, 0.0f, 0.0f, 0.0f };
			glm::vec3 Spin{ 0.0f };
			float Floor = 0.0f;
			float Age = 1e9f;
		};

		void Throw(Engine::Scene& scene, const TrackScenery& scenery, const SmashHit& hit, float yaw);

		std::vector<Piece> pieces;
		std::vector<float> brokenFor; // Seconds, below 0: whole.
		std::size_t next = 0;
		Engine::Dice dice{ 77u };
	};

	// Whether a car's box (at `position`, turned by `turn`, half its size) touches the thing.
	bool Touches(const LooseThing& thing, const glm::vec3& position, const glm::quat& turn, const glm::vec3& half);

} // namespace TakedownRush
