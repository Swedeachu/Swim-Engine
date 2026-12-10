#include "Tools/AssetCompiler/MeshLodBuilder.h"

#include <meshoptimizer.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <vector>

namespace Swim::AssetCompiler
{

	namespace
	{
		std::vector<std::uint32_t> ReadIndices(const Swim::Assets::MeshAsset& mesh, const Swim::Assets::MeshPrimitive& primitive)
		{
			std::vector<std::uint32_t> indices(primitive.IndexCount);
			std::memcpy(indices.data(), mesh.IndexBytes.data() + std::size_t(primitive.FirstIndex) * sizeof(std::uint32_t),
				indices.size() * sizeof(std::uint32_t));
			return indices;
		}
	} // namespace

	bool BuildMeshLods(Swim::Assets::MeshAsset& mesh, const MeshLodOptions& options, MeshLodStats* stats)
	{
		using namespace Swim::Assets;

		const auto primitiveCount = static_cast<std::uint32_t>(mesh.Primitives.size());

		if (mesh.IndexFormat != IndexElementFormat::UInt32 || primitiveCount == 0 || options.MaxLevels < 2 ||
			(mesh.Lods.size() > 1) || (mesh.Lods.size() == 1 && (mesh.Lods[0].FirstPrimitive != 0 || mesh.Lods[0].PrimitiveCount != primitiveCount)))
		{
			return false;
		}

		const auto position = std::find_if(mesh.VertexAttributes.begin(), mesh.VertexAttributes.end(),
			[](const VertexAttributeDesc& attribute)
			{
				return attribute.Semantic == VertexSemantic::Position;
			});

		if (position == mesh.VertexAttributes.end() || position->Format != VertexElementFormat::Float32x3 ||
			position->StreamIndex >= mesh.VertexStreams.size())
		{
			return false;
		}

		const auto& stream = mesh.VertexStreams[position->StreamIndex];
		const std::size_t stride = stream.StrideBytes;

		if (stride < 12 || stream.DataOffsetBytes + stream.DataSizeBytes > mesh.VertexBytes.size())
		{
			return false;
		}

		const std::size_t streamVertices = stream.DataSizeBytes / stride;
		const auto* base = reinterpret_cast<const float*>(mesh.VertexBytes.data() + stream.DataOffsetBytes + position->OffsetBytes);
		std::size_t triangles = 0;

		for (const auto& primitive : mesh.Primitives)
		{
			if (primitive.IndexCount % 3 != 0 || primitive.VertexOffset < 0 ||
				(std::size_t(primitive.FirstIndex) + primitive.IndexCount) * sizeof(std::uint32_t) > mesh.IndexBytes.size())
			{
				return false;
			}

			triangles += primitive.IndexCount / 3;
		}

		if (triangles < options.MinTriangles)
		{
			return false;
		}

		// The simplifier's errors are relative to the mesh's extent: one scale for every primitive.
		const float scale = meshopt_simplifyScale(base, streamVertices, stride);
		std::vector<std::vector<std::uint32_t>> previous(primitiveCount);
		std::vector<std::uint32_t> previousVertexCount(primitiveCount);

		for (std::uint32_t p = 0; p < primitiveCount; ++p)
		{
			previous[p] = ReadIndices(mesh, mesh.Primitives[p]);
			std::uint32_t highest = 0;

			for (const auto index : previous[p])
			{
				highest = std::max(highest, index);
			}

			previousVertexCount[p] = previous[p].empty() ? 0u : highest + 1u;

			if (std::size_t(mesh.Primitives[p].VertexOffset) + previousVertexCount[p] > streamVertices)
			{
				return false;
			}
		}

		// Every level is simplified from the finest one, so its error is against the original.
		const auto finest = previous;
		std::vector<MeshLod> lods{ { 0, primitiveCount, 0.0f } };
		float keep = 1.0f;
		std::size_t previousTriangles = triangles;
		std::size_t added = 0;

		while (lods.size() < options.MaxLevels)
		{
			keep *= options.TargetRatio;
			std::vector<std::vector<std::uint32_t>> level(primitiveCount);
			float error = 0.0f;
			std::size_t levelTriangles = 0;

			for (std::uint32_t p = 0; p < primitiveCount; ++p)
			{
				const auto& source = finest[p];
				const auto& primitive = mesh.Primitives[p];
				const auto target = std::size_t(float(source.size() / 3) * keep) * 3;
				std::vector<std::uint32_t> out(source.size());
				float relative = 0.0f;
				// Each primitive keeps its border: neighbouring primitives (other materials) share
				// those edges, and moving them would open cracks between them.
				const auto count = source.empty()
					? 0
					: meshopt_simplify(out.data(), source.data(), source.size(), base + std::size_t(primitive.VertexOffset) * (stride / sizeof(float)),
						  previousVertexCount[p], stride, target, options.MaxRelativeError, meshopt_SimplifyLockBorder, &relative);
				out.resize(count);
				error = std::max(error, relative);
				levelTriangles += count / 3;
				level[p] = std::move(out);
			}

			if (levelTriangles == 0 || float(levelTriangles) > options.MaxKeptFraction * float(previousTriangles) ||
				error > options.MaxRelativeError)
			{
				break;
			}

			// Coarser levels go after every existing primitive, one per finest-level primitive.
			const auto first = static_cast<std::uint32_t>(mesh.Primitives.size());

			for (std::uint32_t p = 0; p < primitiveCount; ++p)
			{
				auto primitive = mesh.Primitives[p];
				primitive.FirstIndex = static_cast<std::uint32_t>(mesh.IndexBytes.size() / sizeof(std::uint32_t));
				primitive.IndexCount = static_cast<std::uint32_t>(level[p].size());
				const auto bytes = level[p].size() * sizeof(std::uint32_t);
				const auto at = mesh.IndexBytes.size();
				mesh.IndexBytes.resize(at + bytes);

				if (bytes)
				{
					std::memcpy(mesh.IndexBytes.data() + at, level[p].data(), bytes);
				}

				added += level[p].size();
				mesh.Primitives.push_back(primitive);
			}

			lods.push_back({ first, primitiveCount, error * scale });
			previousTriangles = levelTriangles;
		}

		if (lods.size() < 2)
		{
			return false;
		}

		mesh.Lods = std::move(lods);

		if (stats)
		{
			++stats->MeshesWithLods;
			stats->Levels += mesh.Lods.size() - 1;
			stats->AddedIndices += added;
		}

		return true;
	}

} // namespace Swim::AssetCompiler
