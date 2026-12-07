#include "Engine/Systems/Renderer/Runtime/MeshDeform.h"
#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"
#include "Tests/Framework/Test.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace Meshes = Engine::ProceduralMeshes;
namespace Deform = Engine::MeshDeform;

namespace
{

	glm::vec3 ToVec(const std::array<float, 3>& value)
	{
		return { value[0], value[1], value[2] };
	}

} // namespace

SWIM_TEST("Engine.MeshDeform", "DentMovesOnlyWithinItsRadiusAndKeepsSharedCornersTogether")
{
	const Meshes::MeshData original = Meshes::MakeBox({ 1.0f, 0.5f, 2.0f });
	Meshes::MeshData mesh = original;
	Deform::DentDesc dent;
	dent.Point = { 1.0f, 0.5f, 2.0f };
	dent.Push = { -0.2f, -0.1f, -0.2f };
	dent.Radius = 0.9f;
	const std::size_t moved = Deform::Dent(mesh, dent);
	SWIM_CHECK(moved > 0);

	for (std::size_t i = 0; i < mesh.Vertices.size(); ++i)
	{
		const glm::vec3 before = ToVec(original.Vertices[i].Position);
		const glm::vec3 after = ToVec(mesh.Vertices[i].Position);

		if (glm::length(before - dent.Point) >= dent.Radius)
		{
			SWIM_CHECK(glm::length(after - before) < 1e-6f);
		}

		// Never pushed past the far side of the box shrunk by Keep.
		SWIM_CHECK(after.x >= std::min(before.x, -1.0f + dent.Keep) - 1e-5f);
		SWIM_CHECK(after.z >= std::min(before.z, -2.0f + dent.Keep) - 1e-5f);

		// Corners that were together stay together (the box has three vertices per corner).
		for (std::size_t j = i + 1; j < mesh.Vertices.size(); ++j)
		{
			if (glm::length(before - ToVec(original.Vertices[j].Position)) < 1e-6f)
			{
				SWIM_CHECK(glm::length(after - ToVec(mesh.Vertices[j].Position)) < 1e-6f);
			}
		}
	}
}

SWIM_TEST("Engine.MeshDeform", "RemoveTrianglesDropsPickedFacesAndUnusedVertices")
{
	Meshes::MeshData mesh = Meshes::MakeBox();
	const std::size_t triangles = mesh.Indices.size() / 3;
	const std::size_t removed = Deform::RemoveTriangles(mesh,
		[](const Swim::Render::StandardVertex& a, const Swim::Render::StandardVertex&, const Swim::Render::StandardVertex&) { return a.Normal[1] > 0.5f; });
	SWIM_CHECK_EQUAL(removed, static_cast<std::size_t>(2));
	SWIM_CHECK_EQUAL(mesh.Indices.size() / 3, triangles - 2);
	SWIM_CHECK_EQUAL(mesh.Vertices.size(), static_cast<std::size_t>(20));

	for (const std::uint32_t index : mesh.Indices)
	{
		SWIM_CHECK(index < mesh.Vertices.size());
	}
}

SWIM_TEST("Engine.MeshDeform", "ShardsTileThePaneExactly")
{
	const std::vector<glm::vec3> quad = { { -0.7f, 0.0f, -0.4f }, { 0.7f, 0.0f, -0.4f }, { 0.6f, 0.3f, 0.4f }, { -0.6f, 0.3f, 0.4f } };
	const std::vector<glm::vec3> triangle = { { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.2f, 0.0f }, { 0.3f, 0.9f, 0.1f } };

	for (const auto* pane : { &quad, &triangle })
	{
		glm::vec3 twice(0.0f);

		for (std::size_t i = 1; i + 1 < pane->size(); ++i)
		{
			twice += glm::cross((*pane)[i] - (*pane)[0], (*pane)[i + 1] - (*pane)[0]);
		}

		const float area = glm::length(twice) * 0.5f;
		const glm::vec3 normal = glm::normalize(twice);

		for (const std::uint32_t seed : { 1u, 7u, 42u })
		{
			Deform::ShatterDesc desc;
			desc.Impact = (*pane)[0] * 0.6f + (*pane)[1] * 0.3f + (*pane)[2] * 0.1f;
			desc.Seed = seed;
			const std::vector<Deform::GlassShard> shards = Deform::ShatterPane(*pane, desc);
			SWIM_CHECK(shards.size() >= static_cast<std::size_t>(desc.Spokes));
			float sum = 0.0f;
			bool rim = false;

			for (const Deform::GlassShard& shard : shards)
			{
				sum += shard.Area;
				rim = rim || shard.Ring == desc.Rings - 1;

				for (const glm::vec3& p : shard.Points)
				{
					SWIM_CHECK(std::abs(glm::dot(p - (*pane)[0], normal)) < 1e-4f); // In the pane's plane.
				}
			}

			SWIM_CHECK_NEAR(sum, area, area * 1e-3f);
			SWIM_CHECK(rim);

			Meshes::MeshData mesh;

			for (const Deform::GlassShard& shard : shards)
			{
				Deform::AppendShard(mesh, shard, normal, { 0.1f, 0.1f });
			}

			// Every appended triangle faces along the normal.
			for (std::size_t i = 0; i + 2 < mesh.Indices.size(); i += 3)
			{
				const glm::vec3 a = ToVec(mesh.Vertices[mesh.Indices[i]].Position);
				const glm::vec3 b = ToVec(mesh.Vertices[mesh.Indices[i + 1]].Position);
				const glm::vec3 c = ToVec(mesh.Vertices[mesh.Indices[i + 2]].Position);
				SWIM_CHECK(glm::dot(glm::cross(b - a, c - a), normal) >= -1e-9f);
			}
		}
	}
}
