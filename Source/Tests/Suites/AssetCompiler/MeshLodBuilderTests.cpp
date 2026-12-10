#include "Tests/Framework/Test.h"
#include "Tools/AssetCompiler/MeshLodBuilder.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace
{
	using namespace Swim::Assets;

	struct Vertex
	{
		std::array<float, 3> Position{};
		std::array<float, 3> Normal{ 0.0f, 1.0f, 0.0f };
	};

	void Append(std::vector<std::byte>& bytes, const void* data, std::size_t size)
	{
		const auto at = bytes.size();
		bytes.resize(at + size);
		std::memcpy(bytes.data() + at, data, size);
	}

	// A rolling height field of cells x cells quads with shared vertices, split into two
	// primitives (left and right half) the way two materials would be. With shared == false
	// every triangle has its own vertices (flat shading), which simplification cannot reduce.
	MeshAsset MakeGrid(std::uint32_t cells, bool shared = true)
	{
		MeshAsset mesh;
		mesh.IndexFormat = IndexElementFormat::UInt32;
		mesh.VertexAttributes = { { VertexSemantic::Position, VertexElementFormat::Float32x3, 0, 0 },
			{ VertexSemantic::Normal, VertexElementFormat::Float32x3, 0, 12 } };
		const auto height = [](float x, float z)
		{
			return 0.3f * std::sin(x * 0.4f) * std::cos(z * 0.3f);
		};

		for (std::uint32_t half = 0; half < 2; ++half)
		{
			MeshPrimitive primitive;
			primitive.FirstIndex = static_cast<std::uint32_t>(mesh.IndexBytes.size() / 4);
			primitive.VertexOffset = static_cast<std::int32_t>(mesh.VertexBytes.size() / sizeof(Vertex));
			primitive.MaterialSlot = half;
			const std::uint32_t x0 = half * cells / 2;
			const std::uint32_t columns = cells / 2;
			std::vector<std::uint32_t> indices;

			if (shared)
			{
				for (std::uint32_t z = 0; z <= cells; ++z)
				{
					for (std::uint32_t x = 0; x <= columns; ++x)
					{
						const float fx = float(x0 + x);
						const float fz = float(z);
						Vertex v{ { fx, height(fx, fz), fz } };
						Append(mesh.VertexBytes, &v, sizeof(v));
					}
				}

				for (std::uint32_t z = 0; z < cells; ++z)
				{
					for (std::uint32_t x = 0; x < columns; ++x)
					{
						const std::uint32_t a = z * (columns + 1) + x;
						const std::uint32_t b = a + 1;
						const std::uint32_t c = a + columns + 1;
						const std::uint32_t d = c + 1;
						indices.insert(indices.end(), { a, c, b, b, c, d });
					}
				}
			}
			else
			{
				for (std::uint32_t z = 0; z < cells; ++z)
				{
					for (std::uint32_t x = 0; x < columns; ++x)
					{
						const std::array<std::array<float, 2>, 6> corners{ { { 0, 0 }, { 0, 1 }, { 1, 0 }, { 1, 0 }, { 0, 1 }, { 1, 1 } } };

						for (const auto& corner : corners)
						{
							const float fx = float(x0 + x) + corner[0];
							const float fz = float(z) + corner[1];
							Vertex v{ { fx, height(fx, fz), fz } };
							indices.push_back(static_cast<std::uint32_t>(mesh.VertexBytes.size() / sizeof(Vertex)) - std::uint32_t(primitive.VertexOffset));
							Append(mesh.VertexBytes, &v, sizeof(v));
						}
					}
				}
			}

			primitive.IndexCount = static_cast<std::uint32_t>(indices.size());
			Append(mesh.IndexBytes, indices.data(), indices.size() * 4);
			mesh.Primitives.push_back(primitive);
		}

		mesh.VertexStreams.push_back({ static_cast<std::uint32_t>(sizeof(Vertex)), 0, mesh.VertexBytes.size() });
		mesh.Lods.push_back({ 0, static_cast<std::uint32_t>(mesh.Primitives.size()), 0.0f });
		return mesh;
	}

	std::size_t LevelTriangles(const MeshAsset& mesh, const MeshLod& lod)
	{
		std::size_t triangles = 0;

		for (std::uint32_t p = lod.FirstPrimitive; p < lod.FirstPrimitive + lod.PrimitiveCount; ++p)
		{
			triangles += mesh.Primitives[p].IndexCount / 3;
		}

		return triangles;
	}
} // namespace

SWIM_TEST("AssetCompiler.MeshLods", "BuildsAChainOfCoarserLevelsOverTheSameVertices")
{
	auto mesh = MakeGrid(64);
	const auto vertexBytes = mesh.VertexBytes;
	Swim::AssetCompiler::MeshLodStats stats;
	SWIM_REQUIRE(Swim::AssetCompiler::BuildMeshLods(mesh, {}, &stats));
	SWIM_REQUIRE(mesh.Lods.size() >= 3);
	SWIM_CHECK_EQUAL(stats.MeshesWithLods, std::size_t{ 1 });
	SWIM_CHECK_EQUAL(stats.Levels, mesh.Lods.size() - 1);
	SWIM_CHECK(mesh.VertexBytes == vertexBytes); // Levels add indices only.
	SWIM_CHECK_EQUAL(mesh.Lods[0].ScreenCoverage, 0.0f);

	for (std::size_t level = 1; level < mesh.Lods.size(); ++level)
	{
		const auto& lod = mesh.Lods[level];
		const auto& finer = mesh.Lods[level - 1];
		SWIM_CHECK_EQUAL(lod.PrimitiveCount, 2u);
		// Fewer triangles, more error, every index inside its primitive's vertex range.
		SWIM_CHECK(LevelTriangles(mesh, lod) <= LevelTriangles(mesh, finer) * 8 / 10);
		SWIM_CHECK(lod.ScreenCoverage >= finer.ScreenCoverage);
		SWIM_CHECK(lod.ScreenCoverage < 0.25f * 64.0f);

		for (std::uint32_t p = 0; p < lod.PrimitiveCount; ++p)
		{
			const auto& primitive = mesh.Primitives[lod.FirstPrimitive + p];
			const auto& source = mesh.Primitives[p];
			SWIM_CHECK_EQUAL(primitive.MaterialSlot, source.MaterialSlot);
			SWIM_CHECK_EQUAL(primitive.VertexOffset, source.VertexOffset);
			SWIM_CHECK(primitive.IndexCount % 3 == 0);
			const auto* indices = reinterpret_cast<const std::uint32_t*>(mesh.IndexBytes.data()) + primitive.FirstIndex;

			for (std::uint32_t i = 0; i < primitive.IndexCount; ++i)
			{
				SWIM_CHECK(indices[i] <= 33u * 65u);
			}
		}
	}

	// Built once: a mesh that already has a chain is left alone.
	const auto lods = mesh.Lods.size();
	SWIM_CHECK(!Swim::AssetCompiler::BuildMeshLods(mesh));
	SWIM_CHECK_EQUAL(mesh.Lods.size(), lods);
}

SWIM_TEST("AssetCompiler.MeshLods", "SkipsMeshesWhereLevelsDoNotPay")
{
	// Too small to be worth a chain.
	auto small = MakeGrid(8);
	SWIM_CHECK(!Swim::AssetCompiler::BuildMeshLods(small));
	SWIM_CHECK_EQUAL(small.Lods.size(), std::size_t{ 1 });
	SWIM_CHECK_EQUAL(small.Primitives.size(), std::size_t{ 2 });

	// Flat shaded (no shared vertices): simplification cannot remove triangles.
	auto flat = MakeGrid(64, false);
	const auto indexBytes = flat.IndexBytes.size();
	SWIM_CHECK(!Swim::AssetCompiler::BuildMeshLods(flat));
	SWIM_CHECK_EQUAL(flat.Lods.size(), std::size_t{ 1 });
	SWIM_CHECK_EQUAL(flat.IndexBytes.size(), indexBytes);
}
