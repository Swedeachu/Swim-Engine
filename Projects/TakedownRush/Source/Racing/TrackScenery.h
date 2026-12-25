#pragma once

#include "Engine/Components/MeshRenderer.h"
#include "Engine/Systems/Physics/PhysicsHandles.h"
#include "Racing/Byways.h"
#include "Racing/CourseData.h"
#include "Racing/Track.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Engine
{
	class Scene;
	class SceneContent;
} // namespace Engine

// A course to race on, from the files that TakedownRushBaker made of it (CourseData.h): the road, the
// land and the shows of its jumps as models, everything that moves, the lamps, and what cars drive on
// and into. The houses, trees and landmarks are entities of the course's own scene (CourseProps.h).
namespace TakedownRush
{

	// Collision layers of the racing scene.
	namespace RaceLayers
	{
		inline constexpr std::uint32_t Road = 1u << 1;
		inline constexpr std::uint32_t Wall = 1u << 2;
		inline constexpr std::uint32_t Car = 1u << 3;
		inline constexpr std::uint32_t Traffic = 1u << 4;
		inline constexpr std::uint32_t Debris = 1u << 5;
		inline constexpr std::uint32_t Floor = 1u << 6;
		inline constexpr std::uint32_t Solid = Road | Wall | Floor;
	} // namespace RaceLayers

	// Physics user data tags (upper bits; the low bits carry an index).
	namespace RaceTags
	{
		inline constexpr std::uint64_t Road = 1ull << 40;
		inline constexpr std::uint64_t Wall = 2ull << 40;
		inline constexpr std::uint64_t Car = 3ull << 40;
		inline constexpr std::uint64_t Traffic = 4ull << 40;
		inline constexpr std::uint64_t Debris = 5ull << 40;
		inline constexpr std::uint64_t Floor = 6ull << 40;
		inline constexpr std::uint64_t Mask = 0xffull << 40;
	} // namespace RaceTags

	class TrackScenery
	{

	  public:

		TrackScenery();
		~TrackScenery();
		TrackScenery(TrackScenery&&) noexcept;
		TrackScenery& operator=(TrackScenery&&) noexcept;

		// Reads what was made of the course. Any thread. Throws when there is nothing, or when the
		// road has been moved since: nobody can race on that. `raced`: false to look at it anyway.
		void Load(const Track& track, int route, bool raced = true);

		// Asks for its models, and for `models` besides. True once all of them can be drawn, and
		// without a renderer. Main thread, as everything below.
		bool Prepare(Engine::Scene& scene, const std::vector<std::string>& models = {});

		// Its entities and colliders, for at most about `seconds` a call (true once all of it is
		// there). A course may go into one scene after another (Destroy in between).
		bool Spawn(Engine::Scene& scene, double seconds = 1.0e9);

		void Destroy(Engine::Scene& scene);

		// Leaving the place for good.
		void Release(Engine::SceneContent& content);

		// Once a frame while it is spawned: the screens, signs and everything else that moves.
		void Animate(Engine::Scene& scene, float dt);

		// A stunt's show: `seconds` since the player's take-off (negative while they are on their
		// way). It is over, and out of sight, when nobody has asked for it since the last Animate.
		void Show(int stunt, float seconds);

		// When the first of a stunt's show starts to move: seconds, 0 being the take-off.
		float ShowStart(int stunt) const;

		// What the shows threw up since the last call.
		std::vector<SceneryBurst> TakeBursts();

		// The things to smash and the takedown spots. A thing's number is its index.
		const CourseExtras& Extras() const { return extras; }

		void SetBroken(Engine::Scene& scene, int thing, bool broken);

		// What they break into (none without a renderer).
		std::vector<Engine::MeshRendererPart> GetPiece(int piece) const;

		// All that is known of it besides.
		const CourseData& Data() const { return data; }

		// The course has been changed since its files were made.
		bool IsStale() const { return stale; }

		// Terrain height (the ground off the road) at a point.
		float GroundHeight(float x, float z) const { return data.Land.At(x, z); }

		// The flat sheet: what shows of a sea with waves where the ocean is not drawn (path tracing).
		entt::entity SeaSheet() const { return seaSheet; }

	  private:

		struct Runtime;

		void FindPictures(Engine::Scene& scene);

		CourseData data;
		CourseExtras extras;
		bool stale = false;
		std::unique_ptr<Runtime> runtime;
		std::vector<entt::entity> entities;
		std::vector<Engine::BodyHandle> bodies;
		std::vector<Engine::ShapeHandle> shapes;
		Engine::PhysicsMaterialHandle physicsMaterial{};
		Engine::PhysicsMaterialHandle wallMaterial{};
		entt::entity seaSheet = entt::null;
	};

} // namespace TakedownRush
