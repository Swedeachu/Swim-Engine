#include "Chambers/PortalParts.h"

#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"

#include <format>
#include <string>

namespace Portals
{

	namespace
	{

		// A world-sized box around its own centre, textured by where it stands so neighbours
		// line up (one tile is 2 m).
		Engine::ProceduralMeshes::MeshData MakePartMesh(const Part& part)
		{
			const glm::vec3 half = (part.Max - part.Min) * 0.5f;
			const glm::vec3 centre = (part.Max + part.Min) * 0.5f;
			auto mesh = Engine::ProceduralMeshes::MakeBox({ half.x, half.y, half.z });

			for (auto& vertex : mesh.Vertices)
			{
				const glm::vec3 p = centre + glm::vec3(vertex.Position[0], vertex.Position[1], vertex.Position[2]);
				const glm::vec3 n = glm::abs(glm::vec3(vertex.Normal[0], vertex.Normal[1], vertex.Normal[2]));
				const glm::vec2 uv = n.y > 0.5f ? glm::vec2(p.x, p.z) : n.x > 0.5f ? glm::vec2(p.z, -p.y) : glm::vec2(p.x, -p.y);
				vertex.TexCoord0 = { uv.x * 0.5f, uv.y * 0.5f };
			}

			Engine::ProceduralMeshes::GenerateTangents(mesh);
			return mesh;
		}

		// The same place, moved by whole tiles. A turned part has its tiles from its own middle.
		Part MoveToOrigin(const Part& part)
		{
			if (part.IsTurned())
			{
				const glm::vec3 half = (part.Max - part.Min) * 0.5f;
				return { part.Kind, -half, half };
			}

			const glm::vec3 shift = glm::floor((part.Min + part.Max) * 0.25f) * 2.0f;
			return { part.Kind, part.Min - shift, part.Max - shift };
		}

	} // namespace

	std::string GetPartMeshName(const Part& part)
	{
		const Part moved = MoveToOrigin(part);
		const glm::vec3 centre = (moved.Min + moved.Max) * 0.5f;
		const glm::vec3 half = (moved.Max - moved.Min) * 0.5f;
		return std::format(
			"PortalPart/{:.3f},{:.3f},{:.3f}/{:.3f},{:.3f},{:.3f}", half.x, half.y, half.z, centre.x, centre.y, centre.z);
	}

	Engine::MeshLibrary::MeshHandle GetPartMesh(Engine::RenderServices& render, const Part& part)
	{
		const std::string name = GetPartMeshName(part);
		const auto mesh = render.Meshes->Find(name);
		return mesh.IsValid() ? mesh : render.Meshes->Register(name, MakePartMesh(MoveToOrigin(part)));
	}

	std::string RegisterUnitPart(Engine::RenderServices& render, const Part& part)
	{
		const std::string name = GetPartMeshName(part) + "/unit";

		if (!render.Meshes->Find(name).IsValid())
		{
			auto mesh = MakePartMesh(MoveToOrigin(part));
			const glm::vec3 size = glm::max(part.Max - part.Min, glm::vec3(1.0e-4f));

			for (auto& vertex : mesh.Vertices)
			{
				for (int i = 0; i < 3; ++i)
				{
					vertex.Position[static_cast<std::size_t>(i)] /= size[i];
				}
			}

			render.Meshes->Register(name, mesh);
		}

		return name;
	}

} // namespace Portals
