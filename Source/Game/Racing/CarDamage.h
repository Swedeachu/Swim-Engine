#pragma once

#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"
#include "Game/Racing/CarModel.h"
#include "Game/Racing/RacingContent.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <vector>

// A racer's own copy of its body mesh that takes the hits: dents pushed in where it is struck
// and windows that crack and blow out on hard knocks, so a smashed car looks smashed. The
// dented mesh is published under its own name and swapped in for the shared body.
namespace Game::Racing
{

	// A bit of glass thrown off a broken window (world space), for the particles.
	struct GlassBit
	{
		glm::vec3 Position{ 0.0f };
		glm::vec3 Velocity{ 0.0f };
		float Size = 0.05f;
	};

	class CarDamage
	{

	  public:

		// Takes a fresh copy of the style's body. `key` names the published mesh.
		void Begin(BodyStyle style, const std::string& key);

		// A knock in body space: `point` on the body, `push` the dent (direction and metres).
		// Glass on that side breaks when `breakGlass`. Broken glass goes into `bits` (body space).
		void Hit(const glm::vec3& point, const glm::vec3& push, bool breakGlass, std::uint32_t seed, std::vector<GlassBit>& bits);

		// A wreck: a big crumple where it hit (`direction` is the way the car was shoved, body
		// space), lesser ones round the body, every window gone.
		void Wreck(const glm::vec3& direction, float strength, std::uint32_t seed, std::vector<GlassBit>& bits);

		// Back to the undamaged body.
		void Reset();

		bool Damaged() const { return damaged; }

		// Republishes the mesh if it changed; the handle to draw (empty while undamaged).
		MeshHandle Publish(Engine::RenderServices& render);

		const glm::vec3& Min() const { return lo; }
		const glm::vec3& Max() const { return hi; }

	  private:

		void BreakGlass(const glm::vec3& towards, float spread, const glm::vec3& point, std::uint32_t seed, std::vector<GlassBit>& bits);

		Engine::ProceduralMeshes::MeshData base;
		Engine::ProceduralMeshes::MeshData mesh;
		std::string name;
		MeshHandle handle{};
		glm::vec3 lo{ 0.0f };
		glm::vec3 hi{ 0.0f };
		bool damaged = false;
		bool dirty = false;
	};

} // namespace Game::Racing
