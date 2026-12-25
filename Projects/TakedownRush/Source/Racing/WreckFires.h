#pragma once

#include "Engine/Components/MeshRenderer.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstdint>
#include <vector>

namespace Engine
{
	class Scene;
} // namespace Engine

// What becomes of a wrecked car: a moment after the hit the tank goes, the shell burns black, a
// wheel or two come off, and flames and black smoke go with it wherever it tumbles. When its
// driver starts again the burnt shell stays behind, burning down, until something hits it or it
// is forgotten.
namespace TakedownRush
{

	class RaceDirector;
	class RaceFx;

	class WreckFires
	{

	  public:

		// Once a frame, after the cars were put where they are drawn and before the effects update.
		void Update(Engine::Scene& scene, RaceDirector& race, RaceFx& fx, const glm::vec3& eye, float dt);

		void Clear(Engine::Scene& scene);

	  private:

		// Something drawn, as it was last seen.
		struct Piece
		{
			Engine::MeshRenderer Look;
			glm::vec3 Position{ 0.0f };
			glm::quat Rotation{ 1.0f, 0.0f, 0.0f, 0.0f };
		};

		struct LooseWheel
		{
			bool Off = false;
			glm::vec3 Position{ 0.0f };
			glm::vec3 Velocity{ 0.0f };
			glm::quat Rotation{ 1.0f, 0.0f, 0.0f, 0.0f };
			glm::vec3 Spin{ 0.0f };
		};

		struct Burning
		{
			bool On = false;
			bool Blown = false; // The tank has gone.
			float Age = 0.0f;
			float Trail = 0.0f; // Flames owed.
			glm::vec3 Half{ 1.0f };
			glm::vec3 Velocity{ 0.0f };
			std::array<Piece, 5> Pieces; // The body, then the wheels.
			std::array<LooseWheel, 4> Wheels;
		};

		struct Husk
		{
			std::array<entt::entity, 5> Parts{ entt::null, entt::null, entt::null, entt::null, entt::null };
			glm::vec3 Position{ 0.0f };
			glm::quat Rotation{ 1.0f, 0.0f, 0.0f, 0.0f };
			glm::vec3 Velocity{ 0.0f };
			glm::vec3 Half{ 1.0f };
			float Radius = 0.35f;
			std::array<LooseWheel, 4> Wheels;
			float Age = 0.0f;
			float Burnt = 0.0f; // How long it burned as a car.
			float Sunk = 0.0f;
			std::uint32_t Seed = 0;
		};

		void Leave(Engine::Scene& scene, const Burning& car, std::uint32_t seed);

		void Remove(Engine::Scene& scene, Husk& husk);

		void Flames(RaceFx& fx, const glm::vec3& position, const glm::quat& rotation, const glm::vec3& half, const glm::vec3& velocity, float age, float power,
			std::uint32_t seed, const glm::vec3& eye);

		void Lights(Engine::Scene& scene, const glm::vec3& eye);

		std::vector<Burning> cars;
		std::vector<Husk> husks;
		std::array<entt::entity, 4> lamps{ entt::null, entt::null, entt::null, entt::null };
		std::vector<glm::vec4> glows; // This frame's fires: where, how strong.
		float clock = 0.0f;
	};

} // namespace TakedownRush
