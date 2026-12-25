#include "Tools/Bake/Kit.h"

#include "Sim/Teams.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <memory>

namespace SuperStrikers::Grounds
{

	void Surround(Ground& g, const std::string& key, float x0, float x1, float z0, float z1, float tile)
	{
		const float x = g.X();
		const float z = g.Z();
		Floor(g.Uv(key + ":far"), x0, x1, z0, -z, 0.0f, tile, 16.0f);
		Floor(g.Uv(key + ":near"), x0, x1, z, z1, 0.0f, tile, 16.0f);
		Floor(g.Uv(key + ":left"), x0, -x, -z, z, 0.0f, tile, 16.0f);
		Floor(g.Uv(key + ":right"), x, x1, -z, z, 0.0f, tile, 16.0f);
	}

	void Steps(Ground& g, const std::string& key, const glm::vec3& a, const glm::vec3& b, const glm::vec2& facing, int rows, float depth, float rise, float tile, float fill)
	{
		UvMesh& mesh = g.Uv(key);
		const glm::vec3 front(facing.x, 0.0f, facing.y);
		const glm::vec3 right = glm::normalize(glm::cross(glm::vec3(0, 1, 0), front));
		const glm::vec3 middle = (a + b) * 0.5f;
		const float half = glm::length(b - a) * 0.5f;
		constexpr float Cut = 8.0f;
		const int pieces = std::max(static_cast<int>(std::ceil(2.0f * half / Cut)), 1);

		for (int r = 0; r < rows; ++r)
		{
			const glm::vec3 row = middle - front * (depth * static_cast<float>(r));
			const float top = rise * static_cast<float>(r + 1);

			for (int k = 0; k < pieces; ++k)
			{
				const float piece = half / static_cast<float>(pieces);
				const glm::vec3 at = row + right * (-half + piece * static_cast<float>(2 * k + 1));
				Sheet(mesh, at + glm::vec3(0, top - rise * 0.5f, 0), right, { 0, -1, 0 }, piece, rise * 0.5f, tile);
				Sheet(mesh, at - front * (depth * 0.5f) + glm::vec3(0, top, 0), right, front, piece, depth * 0.5f, tile);
			}

			const glm::vec3 feet = row - front * (depth * 0.55f) + glm::vec3(0, top, 0);
			g.Row(feet - right * (half - 0.3f), feet + right * (half - 0.3f), facing, fill);
		}

		// The two ends and the back, down to what it all stands on.
		for (int r = 0; r < rows; ++r)
		{
			const float top = rise * static_cast<float>(r + 1);
			const glm::vec3 row = middle - front * (depth * (static_cast<float>(r) + 0.5f)) + glm::vec3(0, top * 0.5f, 0);
			Sheet(mesh, row + right * half, -front, { 0, -1, 0 }, depth * 0.5f, top * 0.5f, tile);
			Sheet(mesh, row - right * half, front, { 0, -1, 0 }, depth * 0.5f, top * 0.5f, tile);
		}

		const float top = rise * static_cast<float>(rows);
		Sheet(mesh, middle - front * (depth * static_cast<float>(rows)) + glm::vec3(0, top * 0.5f, 0), -right, { 0, -1, 0 }, half, top * 0.5f, tile);
	}

	void Tower(Ground& g, const std::string& key, const glm::vec3& foot, const glm::vec2& half, float height, int style, float yaw)
	{
		UvMesh& mesh = g.Uv(key);
		const glm::mat3 turn = Yaw(yaw);
		const glm::vec2 origin = Engine::Procedural::FacadeOrigin(style);
		const glm::vec2 span = Engine::Procedural::FacadeSpan();
		const glm::vec2 inset = span * 0.004f;
		height = std::max(std::round(height / Engine::Procedural::FacadeFloor), 1.0f) * Engine::Procedural::FacadeFloor;

		// Cut at the module's edges: an atlas does not repeat.
		for (int side = 0; side < 4; ++side)
		{
			const float w = (side % 2 ? half.y : half.x) * 2.0f;
			const float d = side % 2 ? half.x : half.y;
			const glm::mat3 face = turn * Yaw(0.5f * Pi * static_cast<float>(side));
			const int windows = std::max(static_cast<int>(std::round(w / Engine::Procedural::FacadeWindow)), 1);
			const int floors = static_cast<int>(std::round(height / Engine::Procedural::FacadeFloor));
			const int shift = g.Pick(8);

			for (int x = 0; x < windows;)
			{
				const int from = (x + shift) % 8;
				const int wide = std::min(8 - from, windows - x);

				for (int y = 0; y < floors; y += 8)
				{
					const int tall = std::min(8, floors - y);
					const float x0 = -w * 0.5f + w * static_cast<float>(x) / static_cast<float>(windows);
					const float x1 = -w * 0.5f + w * static_cast<float>(x + wide) / static_cast<float>(windows);
					const float y0 = static_cast<float>(y) * Engine::Procedural::FacadeFloor;
					const float y1 = static_cast<float>(y + tall) * Engine::Procedural::FacadeFloor;
					const float u0 = origin.x + inset.x + (span.x - 2.0f * inset.x) * static_cast<float>(from) / 8.0f;
					const float u1 = origin.x + inset.x + (span.x - 2.0f * inset.x) * static_cast<float>(from + wide) / 8.0f;
					const float v1 = origin.y + span.y - inset.y;
					const float v0 = v1 - (span.y - 2.0f * inset.y) * static_cast<float>(tall) / 8.0f;
					mesh.Quad(foot + face * glm::vec3(x0, y0, d), foot + face * glm::vec3(x1, y0, d), foot + face * glm::vec3(x1, y1, d), foot + face * glm::vec3(x0, y1, d), { u0, v1 }, { u1, v1 },
						{ u1, v0 }, { u0, v0 });
				}

				x += wide;
			}
		}

		// The roof: a parapet, and what every roof carries.
		FlatMesh& props = g.Flat("Props:roofs");
		const glm::vec3 top = foot + glm::vec3(0, height, 0);
		props.Box(top + glm::vec3(0, 0.1f, 0), { half.x, 0.1f, half.y }, turn, ConcreteDark);

		for (int side = 0; side < 4; ++side)
		{
			const float w = side % 2 ? half.y : half.x;
			const float d = side % 2 ? half.x : half.y;
			const glm::mat3 face = turn * Yaw(0.5f * Pi * static_cast<float>(side));
			props.Box(top + face * glm::vec3(0.0f, 0.6f, d - 0.15f), { w, 0.6f, 0.18f }, face, Concrete);
		}

		const glm::vec3 hut(g.Random(-0.4f, 0.4f) * half.x, 1.6f, g.Random(-0.4f, 0.4f) * half.y);
		props.Box(top + turn * hut, { half.x * 0.24f, 1.6f, half.y * 0.24f }, turn, ConcreteDark);

		for (int k = 0; k < 3; ++k)
		{
			const glm::vec3 at(g.Random(-0.7f, 0.7f) * half.x, 0.9f, g.Random(-0.7f, 0.7f) * half.y);
			props.Box(top + turn * at, { 1.1f, 0.7f, 0.8f }, turn, Steel);
		}
	}

	void AddFacades(Ground& g, const glm::vec3& stucco, float lit, float glow)
	{
		g.Material("Facade",
			[stucco, lit, glow, seed = g.Seed](const std::string& name)
			{
				const Engine::Procedural::FacadeImages images = Engine::Procedural::MakeFacades(stucco, lit, seed, 768);
				MaterialSpec spec;
				spec.Name = name;
				spec.Color = &images.Color;
				spec.Normal = &images.Normal;
				spec.Surface = &images.Surface;
				spec.Emissive = &images.Emissive;
				spec.EmissiveFactor = glm::vec3(glow);
				spec.Metallic = 1.0f;
				spec.Roughness = 1.0f;
				spec.Cells = 8;
				return Engine::Procedural::PrepareMaterial(spec);
			});
	}

} // namespace SuperStrikers::Grounds
