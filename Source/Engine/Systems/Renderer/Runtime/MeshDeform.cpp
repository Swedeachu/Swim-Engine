#include "Engine/Systems/Renderer/Runtime/MeshDeform.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace Engine::MeshDeform
{

	namespace
	{
		std::uint32_t Hash(std::uint32_t x)
		{
			x ^= x >> 16;
			x *= 0x7feb352du;
			x ^= x >> 15;
			x *= 0x846ca68bu;
			x ^= x >> 16;
			return x;
		}

		// -1..1, the same for the same (millimetre-rounded) position.
		float PositionNoise(const glm::vec3& p, std::uint32_t seed)
		{
			const auto q = [](float v) { return static_cast<std::uint32_t>(static_cast<std::int32_t>(std::lround(v * 1000.0f))); };
			const std::uint32_t h = Hash(q(p.x) * 73856093u ^ q(p.y) * 19349663u ^ q(p.z) * 83492791u ^ seed * 2654435761u);
			return static_cast<float>(h >> 8) / 8388608.0f - 1.0f;
		}

		float Random(std::uint32_t& state)
		{
			state = Hash(state + 0x9e3779b9u);
			return static_cast<float>(state >> 8) / 16777216.0f;
		}

		glm::vec3 ToGlm(const std::array<float, 3>& v)
		{
			return { v[0], v[1], v[2] };
		}

		float Cross2(const glm::vec2& a, const glm::vec2& b)
		{
			return a.x * b.y - a.y * b.x;
		}

		float Area2(const std::vector<glm::vec2>& poly)
		{
			float sum = 0.0f;

			for (std::size_t i = 0; i < poly.size(); ++i)
			{
				sum += Cross2(poly[i], poly[(i + 1) % poly.size()]);
			}

			return sum * 0.5f;
		}

		// Clips `subject` to the inside of the convex, counter-clockwise `clip`.
		std::vector<glm::vec2> ClipConvex(std::vector<glm::vec2> subject, const std::vector<glm::vec2>& clip)
		{
			for (std::size_t e = 0; e < clip.size() && !subject.empty(); ++e)
			{
				const glm::vec2 a = clip[e];
				const glm::vec2 b = clip[(e + 1) % clip.size()];
				const auto inside = [&](const glm::vec2& p) { return Cross2(b - a, p - a) >= -1e-7f; };
				std::vector<glm::vec2> out;
				out.reserve(subject.size() + 2);

				for (std::size_t i = 0; i < subject.size(); ++i)
				{
					const glm::vec2 p = subject[i];
					const glm::vec2 q = subject[(i + 1) % subject.size()];
					const bool pin = inside(p);
					const bool qin = inside(q);

					if (pin)
					{
						out.push_back(p);
					}

					if (pin != qin)
					{
						const float dp = Cross2(b - a, p - a);
						const float dq = Cross2(b - a, q - a);
						const float t = dp / (dp - dq);
						out.push_back(p + (q - p) * t);
					}
				}

				subject = std::move(out);
			}

			return subject;
		}
	} // namespace

	std::size_t Dent(ProceduralMeshes::MeshData& mesh, const DentDesc& desc)
	{
		if (!(desc.Radius > 1e-4f) || mesh.Vertices.empty())
		{
			return 0;
		}

		glm::vec3 lo(std::numeric_limits<float>::max());
		glm::vec3 hi(-std::numeric_limits<float>::max());

		for (const auto& v : mesh.Vertices)
		{
			lo = glm::min(lo, ToGlm(v.Position));
			hi = glm::max(hi, ToGlm(v.Position));
		}

		const glm::vec3 keepLo = lo + glm::vec3(std::max(desc.Keep, 0.0f));
		const glm::vec3 keepHi = hi - glm::vec3(std::max(desc.Keep, 0.0f));
		const float depth = glm::length(desc.Push);
		std::size_t moved = 0;

		for (auto& v : mesh.Vertices)
		{
			const glm::vec3 p = ToGlm(v.Position);
			const float d = glm::length(p - desc.Point);

			if (d >= desc.Radius)
			{
				continue;
			}

			const float t = 1.0f - d / desc.Radius;
			const float w = t * t * (3.0f - 2.0f * t);
			const float buckle = 1.0f + std::clamp(desc.Crumple, 0.0f, 1.0f) * PositionNoise(p, desc.Seed);
			glm::vec3 moved3 = p + desc.Push * (w * buckle);

			// A sideways ripple too, so the dent creases instead of pressing in like a thumb.
			if (depth > 1e-5f)
			{
				const glm::vec3 axis = desc.Push / depth;
				const glm::vec3 across = glm::normalize(glm::cross(axis, std::abs(axis.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0)));
				moved3 += across * (depth * 0.25f * desc.Crumple * w * PositionNoise(p * 1.7f, desc.Seed + 17u));
			}

			if (desc.Keep >= 0.0f)
			{
				// Never past the far side's bounds; a vertex already outside them may stay there.
				moved3 = glm::clamp(moved3, glm::min(p, glm::min(keepLo, keepHi)), glm::max(p, glm::max(keepLo, keepHi)));
			}

			v.Position = { moved3.x, moved3.y, moved3.z };
			++moved;
		}

		return moved;
	}

	void RecomputeFlatNormals(ProceduralMeshes::MeshData& mesh)
	{
		for (std::size_t i = 0; i + 2 < mesh.Indices.size(); i += 3)
		{
			auto& a = mesh.Vertices[mesh.Indices[i]];
			auto& b = mesh.Vertices[mesh.Indices[i + 1]];
			auto& c = mesh.Vertices[mesh.Indices[i + 2]];
			glm::vec3 n = glm::cross(ToGlm(b.Position) - ToGlm(a.Position), ToGlm(c.Position) - ToGlm(a.Position));
			const float l = glm::length(n);

			if (l < 1e-12f)
			{
				continue; // Crushed flat: keep the old normal.
			}

			n /= l;
			a.Normal = b.Normal = c.Normal = { n.x, n.y, n.z };
		}
	}

	std::vector<glm::vec3> CreaseNormals(const std::vector<glm::vec3>& corners, float creaseDegrees)
	{
		const std::size_t count = corners.size() / 3 * 3;
		std::vector<glm::vec3> faces(count / 3, glm::vec3(0.0f));
		std::vector<float> weights(count, 0.0f);

		for (std::size_t i = 0; i < count; i += 3)
		{
			const glm::vec3 e0 = corners[i + 1] - corners[i];
			const glm::vec3 e1 = corners[i + 2] - corners[i];
			const glm::vec3 n = glm::cross(e0, e1);
			const float area = glm::length(n);

			if (area < 1e-12f)
			{
				continue;
			}

			faces[i / 3] = n / area;

			for (std::size_t k = 0; k < 3; ++k)
			{
				const glm::vec3 a = corners[i + (k + 1) % 3] - corners[i + k];
				const glm::vec3 b = corners[i + (k + 2) % 3] - corners[i + k];
				const float lengths = glm::length(a) * glm::length(b);
				// By the corner's angle, and a little by size: slivers do not steer the shading.
				weights[i + k] = lengths > 1e-12f ? std::acos(std::clamp(glm::dot(a, b) / lengths, -1.0f, 1.0f)) * std::sqrt(area) : 0.0f;
			}
		}

		// Corners at one point are chained through an open-addressed table.
		std::size_t slots = 16;

		while (slots < count * 2)
		{
			slots *= 2;
		}

		constexpr std::uint32_t None = 0xffffffffu;
		std::vector<std::uint32_t> table(slots, None);
		std::vector<std::uint32_t> next(count, None);
		std::vector<std::uint32_t> head(count, None);
		const auto cell = [](const glm::vec3& p)
		{
			return glm::ivec3(glm::round(p * 5000.0f));
		};

		for (std::size_t i = 0; i < count; ++i)
		{
			const glm::ivec3 q = cell(corners[i]);
			std::size_t slot = (static_cast<std::uint32_t>(q.x) * 73856093u ^ static_cast<std::uint32_t>(q.y) * 19349663u ^ static_cast<std::uint32_t>(q.z) * 83492791u) * 2654435761u;
			slot = (slot ^ (slot >> 15)) & (slots - 1);

			while (table[slot] != None && cell(corners[table[slot]]) != q)
			{
				slot = (slot + 1) & (slots - 1);
			}

			if (table[slot] == None)
			{
				table[slot] = static_cast<std::uint32_t>(i);
			}
			else
			{
				next[i] = next[table[slot]];
				next[table[slot]] = static_cast<std::uint32_t>(i);
			}

			head[i] = table[slot];
		}

		const float limit = std::cos(glm::radians(creaseDegrees));
		std::vector<glm::vec3> normals(count, glm::vec3(0.0f, 1.0f, 0.0f));

		for (std::size_t i = 0; i < count; ++i)
		{
			const glm::vec3 own = faces[i / 3];
			glm::vec3 sum(0.0f);

			for (std::uint32_t k = head[i]; k != None; k = next[k])
			{
				if (glm::dot(faces[k / 3], own) > limit)
				{
					sum += faces[k / 3] * weights[k];
				}
			}

			const float length = glm::length(sum);
			normals[i] = length > 1e-9f ? sum / length : (glm::dot(own, own) > 0.5f ? own : glm::vec3(0.0f, 1.0f, 0.0f));
		}

		return normals;
	}

	void RecomputeCreaseNormals(ProceduralMeshes::MeshData& mesh, float creaseDegrees)
	{
		std::vector<glm::vec3> corners;
		corners.reserve(mesh.Indices.size());

		for (const std::uint32_t index : mesh.Indices)
		{
			corners.push_back(ToGlm(mesh.Vertices[index].Position));
		}

		const std::vector<glm::vec3> normals = CreaseNormals(corners, creaseDegrees);

		for (std::size_t i = 0; i < normals.size(); ++i)
		{
			mesh.Vertices[mesh.Indices[i]].Normal = { normals[i].x, normals[i].y, normals[i].z };
		}
	}

	std::size_t RemoveTriangles(ProceduralMeshes::MeshData& mesh,
		const std::function<bool(const Swim::Render::StandardVertex&, const Swim::Render::StandardVertex&, const Swim::Render::StandardVertex&)>& remove)
	{
		std::vector<std::uint32_t> kept;
		kept.reserve(mesh.Indices.size());
		std::size_t removed = 0;

		for (std::size_t i = 0; i + 2 < mesh.Indices.size(); i += 3)
		{
			const auto& a = mesh.Vertices[mesh.Indices[i]];
			const auto& b = mesh.Vertices[mesh.Indices[i + 1]];
			const auto& c = mesh.Vertices[mesh.Indices[i + 2]];

			if (remove(a, b, c))
			{
				++removed;
				continue;
			}

			kept.insert(kept.end(), { mesh.Indices[i], mesh.Indices[i + 1], mesh.Indices[i + 2] });
		}

		if (removed == 0)
		{
			return 0;
		}

		// Compact the vertices the kept triangles still use.
		std::vector<std::uint32_t> remap(mesh.Vertices.size(), std::numeric_limits<std::uint32_t>::max());
		std::vector<Swim::Render::StandardVertex> vertices;
		vertices.reserve(mesh.Vertices.size());

		for (std::uint32_t& index : kept)
		{
			if (remap[index] == std::numeric_limits<std::uint32_t>::max())
			{
				remap[index] = static_cast<std::uint32_t>(vertices.size());
				vertices.push_back(mesh.Vertices[index]);
			}

			index = remap[index];
		}

		mesh.Vertices = std::move(vertices);
		mesh.Indices = std::move(kept);
		return removed;
	}

	std::vector<GlassShard> ShatterPane(std::span<const glm::vec3> pane, const ShatterDesc& desc)
	{
		std::vector<GlassShard> shards;

		if (pane.size() < 3)
		{
			return shards;
		}

		// The pane's plane and a 2D frame in it.
		glm::vec3 centre(0.0f);

		for (const glm::vec3& p : pane)
		{
			centre += p;
		}

		centre /= static_cast<float>(pane.size());
		glm::vec3 normal(0.0f);

		for (std::size_t i = 0; i < pane.size(); ++i)
		{
			normal += glm::cross(pane[i] - centre, pane[(i + 1) % pane.size()] - centre);
		}

		if (glm::length(normal) < 1e-10f)
		{
			return shards;
		}

		normal = glm::normalize(normal);
		const glm::vec3 u = glm::normalize(pane[0] - centre + (glm::length(pane[0] - centre) < 1e-6f ? glm::vec3(1e-3f, 0, 0) : glm::vec3(0.0f)));
		const glm::vec3 v = glm::cross(normal, u);
		const auto to2 = [&](const glm::vec3& p) { return glm::vec2(glm::dot(p - centre, u), glm::dot(p - centre, v)); };
		const auto to3 = [&](const glm::vec2& p) { return centre + u * p.x + v * p.y; };

		std::vector<glm::vec2> outline;
		outline.reserve(pane.size());

		for (const glm::vec3& p : pane)
		{
			outline.push_back(to2(p));
		}

		if (Area2(outline) < 0.0f)
		{
			std::reverse(outline.begin(), outline.end());
		}

		// The impact, kept inside the pane.
		glm::vec2 hit = to2(desc.Impact);

		if (ClipConvex({ hit }, outline).empty())
		{
			hit *= 0.0f; // Outside: break from the middle.
		}

		float reach = 0.0f;

		for (const glm::vec2& p : outline)
		{
			reach = std::max(reach, glm::length(p - hit));
		}

		const int spokes = std::clamp(desc.Spokes, 3, 64);
		const int rings = std::clamp(desc.Rings, 1, 16);
		const float jitter = std::clamp(desc.Jitter, 0.0f, 0.9f);
		std::uint32_t state = desc.Seed * 0x9e3779b9u + 1u;
		const float turn = Random(state) * glm::two_pi<float>();
		std::vector<float> angles(static_cast<std::size_t>(spokes));

		for (int k = 0; k < spokes; ++k)
		{
			angles[static_cast<std::size_t>(k)] = turn + glm::two_pi<float>() * (static_cast<float>(k) + jitter * (Random(state) - 0.5f)) / static_cast<float>(spokes);
		}

		float widest = 0.0f;

		for (int k = 0; k < spokes; ++k)
		{
			const float next = k + 1 < spokes ? angles[static_cast<std::size_t>(k + 1)] : angles[0] + glm::two_pi<float>();
			widest = std::max(widest, next - angles[static_cast<std::size_t>(k)]);
		}

		// The outer ring's chords must still clear the far corner of the pane.
		const float outer = reach / std::max(std::cos(std::min(widest, 3.0f) * 0.5f), 0.05f) * 1.02f + 1e-4f;
		std::vector<float> radii(static_cast<std::size_t>(rings));

		for (int j = 0; j < rings; ++j)
		{
			const float f = std::pow(static_cast<float>(j + 1) / static_cast<float>(rings), 1.25f);
			radii[static_cast<std::size_t>(j)] = j + 1 == rings ? outer : reach * f * (1.0f + jitter * 0.4f * (Random(state) - 0.5f));
		}

		// Each spoke's crack point at each ring (shared by both neighbouring cells, so the
		// shards meet edge to edge).
		std::vector<glm::vec2> points(static_cast<std::size_t>(spokes * rings));

		for (int k = 0; k < spokes; ++k)
		{
			const glm::vec2 dir(std::cos(angles[static_cast<std::size_t>(k)]), std::sin(angles[static_cast<std::size_t>(k)]));

			for (int j = 0; j < rings; ++j)
			{
				points[static_cast<std::size_t>(k * rings + j)] = hit + dir * radii[static_cast<std::size_t>(j)];
			}
		}

		for (int j = 0; j < rings; ++j)
		{
			for (int k = 0; k < spokes; ++k)
			{
				const int k1 = (k + 1) % spokes;
				std::vector<glm::vec2> cell;

				if (j == 0)
				{
					cell = { hit, points[static_cast<std::size_t>(k * rings)], points[static_cast<std::size_t>(k1 * rings)] };
				}
				else
				{
					cell = { points[static_cast<std::size_t>(k * rings + j - 1)], points[static_cast<std::size_t>(k * rings + j)],
						points[static_cast<std::size_t>(k1 * rings + j)], points[static_cast<std::size_t>(k1 * rings + j - 1)] };
				}

				if (Area2(cell) < 0.0f)
				{
					std::reverse(cell.begin(), cell.end());
				}

				const std::vector<glm::vec2> clipped = ClipConvex(cell, outline);
				const float area = std::abs(Area2(clipped));

				if (clipped.size() < 3 || area < 1e-8f)
				{
					continue;
				}

				GlassShard shard;
				shard.Ring = j;
				shard.Area = area;
				glm::vec2 c(0.0f);

				for (const glm::vec2& p : clipped)
				{
					shard.Points.push_back(to3(p));
					c += p;
				}

				shard.Centroid = to3(c / static_cast<float>(clipped.size()));
				shards.push_back(std::move(shard));
			}
		}

		return shards;
	}

	void AppendShard(ProceduralMeshes::MeshData& mesh, const GlassShard& shard, const glm::vec3& normal, const glm::vec2& uv, float lift)
	{
		if (shard.Points.size() < 3)
		{
			return;
		}

		const glm::vec3 n = glm::length(normal) > 1e-6f ? glm::normalize(normal) : glm::vec3(0, 1, 0);
		glm::vec3 winding(0.0f);

		for (std::size_t i = 1; i + 1 < shard.Points.size(); ++i)
		{
			winding += glm::cross(shard.Points[i] - shard.Points[0], shard.Points[i + 1] - shard.Points[0]);
		}

		const bool flip = glm::dot(winding, n) < 0.0f;
		const std::uint32_t base = static_cast<std::uint32_t>(mesh.Vertices.size());

		for (const glm::vec3& p : shard.Points)
		{
			const glm::vec3 q = p + n * lift;
			mesh.AddVertex({ q.x, q.y, q.z }, { n.x, n.y, n.z }, { uv.x, uv.y });
		}

		for (std::uint32_t i = 1; i + 1 < static_cast<std::uint32_t>(shard.Points.size()); ++i)
		{
			if (flip)
			{
				mesh.AddTriangle(base, base + i + 1, base + i);
			}
			else
			{
				mesh.AddTriangle(base, base + i, base + i + 1);
			}
		}
	}

} // namespace Engine::MeshDeform
