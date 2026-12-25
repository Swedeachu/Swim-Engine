#pragma once

#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

// Textured triangles with flat normals: roads, terrain, facades and barriers, where the UVs
// tile a texture instead of picking a palette swatch (FlatMesh). Counter-clockwise from
// outside, like MeshData.
namespace Engine::Procedural
{

	class UvMesh
	{

	  public:
		struct Vertex
		{
			glm::vec3 Position;
			glm::vec3 Normal;
			glm::vec2 Uv;
		};

		void Tri(const Vertex& a, const Vertex& b, const Vertex& c)
		{
			vertices.push_back(a);
			vertices.push_back(b);
			vertices.push_back(c);
		}

		// a b c d counter-clockwise seen from where the face should show; flat normal.
		void Quad(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d, const glm::vec2& ua, const glm::vec2& ub,
			const glm::vec2& uc, const glm::vec2& ud)
		{
			glm::vec3 n = glm::cross(b - a, c - a);
			const float l = glm::length(n);

			if (l < 1e-9f)
			{
				n = glm::cross(c - a, d - a);
			}

			n = glm::length(n) > 1e-9f ? glm::normalize(n) : glm::vec3(0, 1, 0);
			Tri({ a, n, ua }, { b, n, ub }, { c, n, uc });
			Tri({ a, n, ua }, { c, n, uc }, { d, n, ud });
		}

		// The same quad turned (if needed) to face `outward`.
		void Quad(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d, const glm::vec2& ua, const glm::vec2& ub,
			const glm::vec2& uc, const glm::vec2& ud, const glm::vec3& outward)
		{
			if (glm::dot(glm::cross(b - a, c - a), outward) < 0.0f)
			{
				Quad(a, d, c, b, ua, ud, uc, ub);
			}
			else
			{
				Quad(a, b, c, d, ua, ub, uc, ud);
			}
		}

		// Smooth version: the caller gives the normals (terrain).
		void QuadSmooth(const Vertex& a, const Vertex& b, const Vertex& c, const Vertex& d)
		{
			Tri(a, b, c);
			Tri(a, c, d);
		}

		// An axis-aligned-ish box whose faces tile the texture `tile` metres per repeat;
		// rotation turns it. `uvOrigin`/`uvScale` pick a region of an atlas.
		void Box(const glm::vec3& centre, const glm::vec3& half, const glm::mat3& rotation, float tile, const glm::vec2& uvOrigin = glm::vec2(0.0f),
			const glm::vec2& uvScale = glm::vec2(1.0f), bool caps = true)
		{
			const glm::vec3 c[8] = {
				centre + rotation * glm::vec3(-half.x, -half.y, -half.z),
				centre + rotation * glm::vec3(half.x, -half.y, -half.z),
				centre + rotation * glm::vec3(half.x, half.y, -half.z),
				centre + rotation * glm::vec3(-half.x, half.y, -half.z),
				centre + rotation * glm::vec3(-half.x, -half.y, half.z),
				centre + rotation * glm::vec3(half.x, -half.y, half.z),
				centre + rotation * glm::vec3(half.x, half.y, half.z),
				centre + rotation * glm::vec3(-half.x, half.y, half.z),
			};
			const auto uv = [&](float u, float v)
			{
				return uvOrigin + glm::vec2(u, v) * uvScale;
			};
			const float w = 2.0f * half.x / tile;
			const float d = 2.0f * half.z / tile;
			const float h = 2.0f * half.y / tile;
			// -Z, +X, +Z, -X sides (v grows down: top of a wall is v = 0).
			Quad(c[0], c[3], c[2], c[1], uv(w, h), uv(w, 0), uv(0, 0), uv(0, h));
			Quad(c[1], c[2], c[6], c[5], uv(d, h), uv(d, 0), uv(0, 0), uv(0, h));
			Quad(c[5], c[6], c[7], c[4], uv(w, h), uv(w, 0), uv(0, 0), uv(0, h));
			Quad(c[4], c[7], c[3], c[0], uv(d, h), uv(d, 0), uv(0, 0), uv(0, h));

			if (caps)
			{
				Quad(c[3], c[7], c[6], c[2], uv(0, 0), uv(0, d), uv(w, d), uv(w, 0));
				Quad(c[0], c[1], c[5], c[4], uv(0, 0), uv(w, 0), uv(w, d), uv(0, d));
			}
		}

		void Append(const UvMesh& other)
		{
			vertices.insert(vertices.end(), other.vertices.begin(), other.vertices.end());
		}

		bool Empty() const { return vertices.empty(); }

		std::size_t TriangleCount() const { return vertices.size() / 3; }

		std::vector<Vertex>& Vertices() { return vertices; }

		const std::vector<Vertex>& Vertices() const { return vertices; }

		Engine::ProceduralMeshes::MeshData ToMeshData() const
		{
			Engine::ProceduralMeshes::MeshData mesh;
			mesh.Vertices.reserve(vertices.size());
			mesh.Indices.reserve(vertices.size());

			for (const auto& v : vertices)
			{
				mesh.Indices.push_back(mesh.AddVertex({ v.Position.x, v.Position.y, v.Position.z }, { v.Normal.x, v.Normal.y, v.Normal.z },
					{ v.Uv.x, v.Uv.y }));
			}

			Engine::ProceduralMeshes::GenerateTangents(mesh);
			return mesh;
		}

	  private:
		std::vector<Vertex> vertices;
	};

} // namespace Engine::Procedural
