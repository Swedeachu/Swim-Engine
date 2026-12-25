#include "Engine/Systems/Renderer/Runtime/MeshDetail.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <numeric>
#include <unordered_map>
#include <vector>

namespace Engine
{

	namespace
	{

		// Metres: a piece narrower than this is missing from the level.
		constexpr float LevelWidths[] = { 0.1f, 0.25f, 0.6f, 1.4f };

		struct CornerKey
		{
			std::int32_t X, Y, Z;
			bool operator==(const CornerKey&) const = default;
		};

		struct CornerHash
		{
			std::size_t operator()(const CornerKey& k) const
			{
				return static_cast<std::size_t>(k.X) * 73856093u ^ static_cast<std::size_t>(k.Y) * 19349663u ^ static_cast<std::size_t>(k.Z) * 83492791u;
			}
		};

	} // namespace

	void AddDetailLevels(Swim::Assets::MeshAsset& mesh)
	{
		using namespace Swim::Assets;

		if (mesh.Primitives.size() != 1 || mesh.Lods.size() != 1 || mesh.IndexFormat != IndexElementFormat::UInt32 || mesh.VertexStreams.empty())
		{
			return;
		}

		const std::size_t stride = mesh.VertexStreams[0].StrideBytes;
		const std::size_t vertexCount = mesh.VertexBytes.size() / stride;
		const std::size_t indexCount = mesh.IndexBytes.size() / sizeof(std::uint32_t);
		std::vector<std::uint32_t> indices(indexCount);
		std::memcpy(indices.data(), mesh.IndexBytes.data(), indexCount * sizeof(std::uint32_t));
		const auto position = [&](std::size_t v)
		{
			glm::vec3 p;
			std::memcpy(&p, mesh.VertexBytes.data() + v * stride, sizeof(p)); // The position comes first.
			return p;
		};

		// Pieces: triangles joined through corners in the same place (flat shading gives every face
		// its own vertices).
		std::vector<std::uint32_t> parent(vertexCount);
		std::iota(parent.begin(), parent.end(), 0u);
		const auto root = [&](std::uint32_t v)
		{
			while (parent[v] != v)
			{
				parent[v] = parent[parent[v]];
				v = parent[v];
			}

			return v;
		};
		const auto join = [&](std::uint32_t a, std::uint32_t b)
		{
			a = root(a);
			b = root(b);
			parent[std::max(a, b)] = std::min(a, b);
		};
		std::unordered_map<CornerKey, std::uint32_t, CornerHash> corners;
		corners.reserve(vertexCount);

		for (std::size_t v = 0; v < vertexCount; ++v)
		{
			const glm::ivec3 at = glm::ivec3(glm::round(position(v) * 500.0f));
			const auto [found, added] = corners.try_emplace({ at.x, at.y, at.z }, static_cast<std::uint32_t>(v));

			if (!added)
			{
				join(found->second, static_cast<std::uint32_t>(v));
			}
		}

		for (std::size_t i = 0; i + 2 < indexCount; i += 3)
		{
			join(indices[i], indices[i + 1]);
			join(indices[i], indices[i + 2]);
		}

		// How wide each piece is across its long axis, whichever way it is turned: the axis runs
		// from its first corner's farthest corner to the corner farthest from that.
		std::vector<std::uint32_t> pieceOf(vertexCount);

		for (std::size_t v = 0; v < vertexCount; ++v)
		{
			pieceOf[v] = root(static_cast<std::uint32_t>(v));
		}

		std::vector<glm::vec3> from(vertexCount);
		std::vector<glm::vec3> to(vertexCount);
		std::vector<float> width(vertexCount, 0.0f);

		for (std::size_t v = 0; v < vertexCount; ++v)
		{
			from[v] = to[v] = position(pieceOf[v]);
		}

		const auto farthest = [&](const std::vector<glm::vec3>& start, std::vector<glm::vec3>& end)
		{
			for (std::size_t v = 0; v < vertexCount; ++v)
			{
				const std::uint32_t p = pieceOf[v];
				const glm::vec3 at = position(v);

				if (glm::distance(at, start[p]) > glm::distance(end[p], start[p]))
				{
					end[p] = at;
				}
			}
		};
		farthest(from, to);
		std::vector<glm::vec3> back = to;
		farthest(to, back);

		for (std::size_t v = 0; v < vertexCount; ++v)
		{
			const std::uint32_t p = pieceOf[v];
			const glm::vec3 axis = back[p] - to[p];
			const float length = glm::length(axis);
			const float across = length > 1.0e-4f ? glm::length(glm::cross(position(v) - to[p], axis / length)) : 0.0f;
			width[p] = std::max(width[p], across);
		}

		std::size_t previous = indexCount;

		for (const float level : LevelWidths)
		{
			std::vector<std::uint32_t> kept;
			kept.reserve(previous);

			for (std::size_t i = 0; i + 2 < indexCount; i += 3)
			{
				if (width[pieceOf[indices[i]]] >= level)
				{
					kept.insert(kept.end(), { indices[i], indices[i + 1], indices[i + 2] });
				}
			}

			// Worth a level only when it saves something; never an empty one.
			if (kept.empty())
			{
				break;
			}

			if (kept.size() > previous * 9 / 10)
			{
				continue;
			}

			previous = kept.size();
			MeshPrimitive primitive = mesh.Primitives[0];
			primitive.FirstIndex = static_cast<std::uint32_t>(mesh.IndexBytes.size() / sizeof(std::uint32_t));
			primitive.IndexCount = static_cast<std::uint32_t>(kept.size());
			const std::size_t at = mesh.IndexBytes.size();
			mesh.IndexBytes.resize(at + kept.size() * sizeof(std::uint32_t));
			std::memcpy(mesh.IndexBytes.data() + at, kept.data(), kept.size() * sizeof(std::uint32_t));
			mesh.Primitives.push_back(primitive);
			mesh.Lods.push_back({ static_cast<std::uint32_t>(mesh.Primitives.size() - 1), 1, level }); // The metric: metres of error.
		}
	}

} // namespace Engine
