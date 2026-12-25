#pragma once

#include "Tools/AssetBaker/AssetBaker.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// Shapes with bevelled edges that catch the light, gathered by material into one model.
namespace Portals::Bake
{

	using MeshData = Engine::ProceduralMeshes::MeshData;

	// A box whose edges are cut off by `bevel`; the normals run on over the cut, so it looks round.
	MeshData MakeBevelBox(const glm::vec3& half, float bevel);

	// Turns an outline of (radius, height) around Y. It runs so that its outside is on the right:
	// up along an outer wall, then inward over the top. Corners are cut as those of a box.
	MeshData MakeLathe(const std::vector<glm::vec2>& outline, float bevel, int sides = 64);

	// A model under construction: metres, +Y up or out of the wall it is on.
	class Shape
	{

	  public:

		using Turn = glm::mat3;

		// `material`: "Steel" for Materials/Steel.swimmat.
		void Add(const std::string& material, const MeshData& mesh, const glm::vec3& offset = glm::vec3(0.0f), const Turn& turn = Turn(1.0f));

		void Box(const std::string& material, const glm::vec3& min, const glm::vec3& max, float bevel = 0.01f);

		// Around `middle`, turned.
		void Box(const std::string& material, const glm::vec3& middle, const glm::vec3& size, float bevel, const Turn& turn);

		void Lathe(const std::string& material, const std::vector<glm::vec2>& outline, float bevel = 0.01f, int sides = 64,
			const glm::vec3& offset = glm::vec3(0.0f), const Turn& turn = Turn(1.0f));

		// A round slab.
		void Disc(const std::string& material, float radius, float low, float high, float bevel = 0.01f, const glm::vec3& offset = glm::vec3(0.0f),
			int sides = 64);

		// A flat ring with a square section.
		void Hoop(const std::string& material, float inner, float outer, float low, float high, float bevel = 0.01f);

		// Bolt heads in a circle.
		void Bolts(const std::string& material, int count, float circle, float height, float radius = 0.018f, float first = 0.0f);

		void Bolt(const std::string& material, const glm::vec3& position, float radius = 0.018f, const Turn& turn = Turn(1.0f));

		// All that is there so far.
		void Move(const glm::vec3& offset);

		void AddTo(Swim::AssetBaker::ModelBuilder& model, const std::string& name) const;

	  private:

		std::vector<std::pair<std::string, MeshData>> parts; // By material, in the order they came.

	};

	glm::mat3 TurnX(float degrees);
	glm::mat3 TurnY(float degrees);
	glm::mat3 TurnZ(float degrees);

} // namespace Portals::Bake
