#pragma once

#include "Engine/Assets/MeshAsset.h"
#include "Engine/Jobs/BackgroundTask.h"
#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"
#include "Racing/RacingContent.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// A racer's own copy of its body mesh that takes the hits: dents pushed in where it is struck
// and windows that crack and blow out on hard knocks, so a smashed car looks smashed. The
// dented mesh is published under its own name and swapped in for the shared body.
namespace TakedownRush
{

	// A bit of glass thrown off a broken window (world space), for the particles.
	struct GlassBit
	{
		glm::vec3 Position{ 0.0f };
		glm::vec3 Velocity{ 0.0f };
		float Size = 0.05f;
	};

	// A body mesh being dented. Used on one thread at a time.
	struct DentedBody
	{
		Engine::ProceduralMeshes::MeshData Mesh;
		glm::vec3 Lo{ 0.0f };
		glm::vec3 Hi{ 0.0f };
		bool Changed = false;

		void Hit(const glm::vec3& point, const glm::vec3& push, bool breakGlass, std::uint32_t seed, std::vector<GlassBit>& bits);
		void Wreck(const glm::vec3& direction, float strength, std::uint32_t seed, std::vector<GlassBit>& bits);
		void BreakGlass(const glm::vec3& towards, float spread, const glm::vec3& point, std::uint32_t seed, std::vector<GlassBit>& bits);
	};

	// The undamaged body of a style, one copy for all its cars: the triangles of its model file.
	std::shared_ptr<const DentedBody> WholeBody(Engine::Scene& scene, BodyStyle style);

	// Denting and shattering a body takes 5 to 20 ms: long enough to drop frames at the very
	// moment of a crash. Knocks are only noted here; a helper thread works them into the mesh, and
	// Update hands over the new body and its flying glass a frame or two later.
	class CarDamage
	{

	  public:

		// Takes a fresh copy of the style's body. `key` names the published mesh.
		void Begin(Engine::Scene& scene, BodyStyle style, const std::string& key);

		// A knock in body space: `point` on the body, `push` the dent (direction and metres).
		// Glass on that side breaks when `breakGlass`.
		void Hit(const glm::vec3& point, const glm::vec3& push, bool breakGlass, std::uint32_t seed);

		// A wreck: a big crumple where it hit (`direction` is the way the car was shoved, body
		// space), lesser ones round the body, every window gone.
		void Wreck(const glm::vec3& direction, float strength, std::uint32_t seed);

		// Back to the undamaged body.
		void Reset();

		// Once a frame. True when a newly dented body is there to draw; the glass it lost goes into
		// `bits` (body space).
		bool Update(Engine::RenderServices* render, std::vector<GlassBit>& bits);

		// The dented body to draw; empty while the car is whole, or its first dents are being worked in.
		const CarParts& Body() const { return shown; }

		// Knocked since the last Reset, whether or not it shows yet.
		bool Knocked() const { return knocked; }

		const glm::vec3& Min() const { return lo; }
		const glm::vec3& Max() const { return hi; }

	  private:

		struct Knock
		{
			glm::vec3 Point{ 0.0f };
			glm::vec3 Push{ 0.0f };
			float Strength = 0.0f; // Above zero: a wreck, shoved along Push.
			std::uint32_t Seed = 0;
			bool Glass = false;
		};

		struct Dented
		{
			DentedBody Body;
			std::vector<std::pair<int, Swim::Assets::MeshAsset>> Parts; // By CarPart::Swatch.
			std::vector<GlassBit> Bits;
			std::uint32_t Life = 0;
		};

		std::shared_ptr<const DentedBody> whole;
		DentedBody current; // Empty: still whole. With the helper while it works.
		std::vector<Knock> knocks;
		std::unique_ptr<Swim::Jobs::BackgroundTask<Dented>> work;
		std::string name;
		CarParts shown;
		glm::vec3 lo{ 0.0f };
		glm::vec3 hi{ 0.0f };
		std::uint32_t life = 0; // Counts Resets: work begun before one is thrown away.
		bool knocked = false;
	};

} // namespace TakedownRush
