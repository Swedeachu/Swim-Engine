#include "Tools/Bake/Kit.h"

#include <cmath>

namespace SuperStrikers::Grounds
{

	// The level tops of what lies under the open sky, lifted a little: snow, once it falls.
	UvMesh SnowTops(const Ground& plan)
	{
		UvMesh snow;
		const auto lay = [&](const auto& vertices, float lift)
		{
			for (std::size_t i = 0; i + 2 < vertices.size(); i += 3)
			{
				const glm::vec3 a = vertices[i].Position;
				const glm::vec3 b = vertices[i + 1].Position;
				const glm::vec3 c = vertices[i + 2].Position;
				const glm::vec3 n = glm::cross(b - a, c - a);
				const float size = glm::length(n);

				if (size < 0.02f || n.y / size < 0.9f || StadiumRoof(plan.Stadium, plan.P, a.x, a.z) > -1e8f || a.y < -0.5f)
				{
					continue;
				}

				const auto out = [&](const glm::vec3& p) { return UvMesh::Vertex{ p + glm::vec3(0, lift, 0), { 0, 1, 0 }, glm::vec2(p.x, p.z) / 5.0f }; };
				snow.Tri(out(a), out(b), out(c));
			}
		};

		for (const std::string& key : plan.Snowy)
		{
			for (const auto& [name, mesh] : plan.Flats)
			{
				if (MaterialOf(name) == key)
				{
					lay(mesh.Vertices(), 0.02f);
				}
			}

			for (const auto& [name, mesh] : plan.Uvs)
			{
				if (MaterialOf(name) == key)
				{
					lay(mesh.Vertices(), 0.025f);
				}
			}
		}

		return snow;
	}

	PreparedMaterial PaintSnow(const std::string& name)
	{
		constexpr int S = 1024;
		TextureImage color(S, S);

		for (int y = 0; y < S; ++y)
		{
			for (int x = 0; x < S; ++x)
			{
				const float u = static_cast<float>(x) / S;
				const float v = static_cast<float>(y) / S;
				const float n = TileFbm(u, v, 5, 5, 3u);
				const float lies = glm::clamp(0.5f + 1.5f * (n - 0.42f) + 0.4f * (TileFbm(u, v, 40, 3, 5u) - 0.5f), 0.0f, 1.0f);
				color.Set(x, y, glm::vec3(0.93f, 0.95f, 1.0f) * (0.78f + 0.13f * TileFbm(u, v, 14, 4, 7u)), lies);
			}
		}

		const TextureImage normal = Engine::Procedural::MakeNormalFromColor(color, 1.8f);
		MaterialSpec spec;
		spec.Name = name;
		spec.Color = &color;
		spec.Normal = &normal;
		spec.Masked = true;
		spec.Cutoff = 0.99f;
		spec.Roughness = 0.82f;
		return Engine::Procedural::PrepareMaterial(spec);
	}

} // namespace SuperStrikers::Grounds
