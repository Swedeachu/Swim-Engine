#pragma once

#include "Tools/AssetCompiler/GltfImporter.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

// The triangles of a model that the baker has written, for tests to measure.
namespace SuperStrikers::Tests
{

	struct BakedNode
	{
		std::string Name;
		std::vector<glm::vec3> Positions; // Three to a triangle, in the model's space.
		std::vector<glm::vec3> Normals;
	};

	// `path` is inside Assets. Read with the engine's own reader: large meshes are compressed.
	inline std::vector<BakedNode> ReadBakedModel(const std::string& path)
	{
		const auto read = Swim::AssetCompiler::GltfImporter().Import(std::filesystem::path(SWIM_PROJECT_FOLDER) / "Assets" / path);

		if (!read)
		{
			throw std::runtime_error(path + ": " + read.Error.Message + " (run Make Assets)");
		}

		std::vector<BakedNode> nodes;

		for (const auto& node : read.Model.Nodes)
		{
			if (!node.MeshIndex)
			{
				continue;
			}

			const auto& [at, turn, size] = node.LocalTransform;
			glm::mat4 where = glm::translate(glm::mat4(1.0f), { at[0], at[1], at[2] });
			where *= glm::mat4_cast(glm::quat(turn[3], turn[0], turn[1], turn[2]));
			where = glm::scale(where, { size[0], size[1], size[2] });
			BakedNode& out = nodes.emplace_back();
			out.Name = node.Name;

			for (const auto& primitive : read.Model.Meshes.at(*node.MeshIndex).Primitives)
			{
				for (const std::uint32_t index : primitive.Indices)
				{
					const auto& corner = primitive.Vertices.at(index);
					out.Positions.push_back(glm::vec3(where * glm::vec4(corner.Position[0], corner.Position[1], corner.Position[2], 1.0f)));
					out.Normals.push_back({ corner.Normal[0], corner.Normal[1], corner.Normal[2] });
				}
			}
		}

		return nodes;
	}

} // namespace SuperStrikers::Tests
