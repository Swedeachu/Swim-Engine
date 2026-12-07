#include "Game/Racing/FlatMesh.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace Game::Racing
{

	glm::vec2 SwatchUv(int swatch)
	{
		const int s = std::clamp(swatch, 0, PaletteGrid * PaletteGrid - 1);
		return { (static_cast<float>(s % PaletteGrid) + 0.5f) / static_cast<float>(PaletteGrid),
			(static_cast<float>(s / PaletteGrid) + 0.5f) / static_cast<float>(PaletteGrid) };
	}

	glm::mat3 Basis(const glm::vec3& x, const glm::vec3& y)
	{
		const glm::vec3 nx = glm::normalize(x);
		glm::vec3 nz = glm::cross(nx, y);

		if (glm::dot(nz, nz) < 1e-8f)
		{
			nz = glm::cross(nx, std::abs(nx.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0));
		}

		nz = glm::normalize(nz);
		const glm::vec3 ny = glm::cross(nz, nx);
		return glm::mat3(nx, ny, nz);
	}

	void FlatMesh::Tri(glm::vec3 a, glm::vec3 b, glm::vec3 c, int swatch, const glm::vec3* outward)
	{
		glm::vec3 n = glm::cross(b - a, c - a);
		const float area = glm::length(n);

		if (area < 1e-9f)
		{
			return;
		}

		n /= area;

		if (outward && glm::dot(n, *outward) < 0.0f)
		{
			std::swap(b, c);
			n = -n;
		}

		vertices.push_back({ a, n, swatch });
		vertices.push_back({ b, n, swatch });
		vertices.push_back({ c, n, swatch });
		smooth.push_back(false);
	}

	void FlatMesh::Quad(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d, int swatch, const glm::vec3* outward)
	{
		// Both triangles turn the same way.
		glm::vec3 facing = glm::cross(c - a, d - b);

		if (outward && glm::dot(facing, *outward) < 0.0f)
		{
			facing = -facing;
		}

		const glm::vec3 hint = facing;
		Tri(a, b, c, swatch, &hint);
		Tri(a, c, d, swatch, &hint);
	}

	void FlatMesh::InsetQuad(
		const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d, int swatch, float inset, float lift, const glm::vec3& outward)
	{
		const glm::vec3 centre = (a + b + c + d) * 0.25f;
		glm::vec3 n = glm::cross(c - a, d - b);

		if (glm::dot(n, n) < 1e-10f)
		{
			return;
		}

		n = glm::normalize(n);

		if (glm::dot(n, outward) < 0.0f)
		{
			n = -n;
		}

		const auto pull = [&](const glm::vec3& p)
		{
			return glm::mix(p, centre, inset) + n * lift;
		};
		Quad(pull(a), pull(b), pull(c), pull(d), swatch, &n);
	}

	void FlatMesh::BoxFaces(const glm::vec3& centre, const glm::vec3& half, const glm::mat3& rotation, const int (&swatches)[6])
	{
		const auto corner = [&](float sx, float sy, float sz)
		{
			return centre + rotation * glm::vec3(sx * half.x, sy * half.y, sz * half.z);
		};
		const glm::vec3 ax = rotation[0];
		const glm::vec3 ay = rotation[1];
		const glm::vec3 az = rotation[2];
		const glm::vec3 nx = -ax;
		const glm::vec3 ny = -ay;
		const glm::vec3 nz = -az;
		Quad(corner(1, -1, -1), corner(1, 1, -1), corner(1, 1, 1), corner(1, -1, 1), swatches[0], &ax);
		Quad(corner(-1, -1, -1), corner(-1, -1, 1), corner(-1, 1, 1), corner(-1, 1, -1), swatches[1], &nx);
		Quad(corner(-1, 1, -1), corner(-1, 1, 1), corner(1, 1, 1), corner(1, 1, -1), swatches[2], &ay);
		Quad(corner(-1, -1, -1), corner(1, -1, -1), corner(1, -1, 1), corner(-1, -1, 1), swatches[3], &ny);
		Quad(corner(-1, -1, 1), corner(1, -1, 1), corner(1, 1, 1), corner(-1, 1, 1), swatches[4], &az);
		Quad(corner(-1, -1, -1), corner(-1, 1, -1), corner(1, 1, -1), corner(1, -1, -1), swatches[5], &nz);
	}

	void FlatMesh::Box(const glm::vec3& centre, const glm::vec3& half, const glm::mat3& rotation, int swatch)
	{
		const int all[6] = { swatch, swatch, swatch, swatch, swatch, swatch };
		BoxFaces(centre, half, rotation, all);
	}

	void FlatMesh::Cylinder(const glm::vec3& centre, const glm::vec3& axis, float radius, float halfLength, int segments, int sideSwatch,
		int capSwatch, bool smoothSides)
	{
		const glm::mat3 basis = Basis(axis, std::abs(axis.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0));
		const glm::vec3 u = basis[1];
		const glm::vec3 v = basis[2];
		const glm::vec3 a = glm::normalize(axis);
		const glm::vec3 top = centre + a * halfLength;
		const glm::vec3 bottom = centre - a * halfLength;
		const glm::vec3 na = -a;

		for (int i = 0; i < segments; ++i)
		{
			const float t0 = glm::two_pi<float>() * static_cast<float>(i) / static_cast<float>(segments);
			const float t1 = glm::two_pi<float>() * static_cast<float>(i + 1) / static_cast<float>(segments);
			const glm::vec3 d0 = u * std::cos(t0) + v * std::sin(t0);
			const glm::vec3 d1 = u * std::cos(t1) + v * std::sin(t1);
			const glm::vec3 out = d0 + d1;

			if (smoothSides)
			{
				const glm::vec3 p[4] = { bottom + d0 * radius, bottom + d1 * radius, top + d1 * radius, top + d0 * radius };
				glm::vec3 facing = glm::cross(p[2] - p[0], p[3] - p[1]);
				const bool flip = glm::dot(facing, out) < 0.0f;
				const auto add = [&](int i0, int i1, int i2)
				{
					const int order[3] = { i0, flip ? i2 : i1, flip ? i1 : i2 };

					for (int k : order)
					{
						const glm::vec3 n = (k == 0 || k == 3) ? d0 : d1;
						vertices.push_back({ p[k], n, sideSwatch });
					}

					smooth.push_back(true);
				};
				add(0, 1, 2);
				add(0, 2, 3);
			}
			else
			{
				Quad(bottom + d0 * radius, bottom + d1 * radius, top + d1 * radius, top + d0 * radius, sideSwatch, &out);
			}

			Tri(top, top + d0 * radius, top + d1 * radius, capSwatch, &a);
			Tri(bottom, bottom + d0 * radius, bottom + d1 * radius, capSwatch, &na);
		}
	}

	void FlatMesh::Cone(const glm::vec3& base, const glm::vec3& axis, float baseRadius, float topRadius, float height, int segments, int swatch)
	{
		const glm::mat3 basis = Basis(axis, std::abs(axis.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0));
		const glm::vec3 u = basis[1];
		const glm::vec3 v = basis[2];
		const glm::vec3 a = glm::normalize(axis);
		const glm::vec3 tip = base + a * height;
		const glm::vec3 na = -a;

		for (int i = 0; i < segments; ++i)
		{
			const float t0 = glm::two_pi<float>() * static_cast<float>(i) / static_cast<float>(segments);
			const float t1 = glm::two_pi<float>() * static_cast<float>(i + 1) / static_cast<float>(segments);
			const glm::vec3 d0 = u * std::cos(t0) + v * std::sin(t0);
			const glm::vec3 d1 = u * std::cos(t1) + v * std::sin(t1);
			const glm::vec3 out = d0 + d1 + a * 0.3f;

			if (topRadius > 0.0f)
			{
				Quad(base + d0 * baseRadius, base + d1 * baseRadius, tip + d1 * topRadius, tip + d0 * topRadius, swatch, &out);
				Tri(tip, tip + d0 * topRadius, tip + d1 * topRadius, swatch, &a);
			}
			else
			{
				Tri(base + d0 * baseRadius, base + d1 * baseRadius, tip, swatch, &out);
			}

			Tri(base, base + d0 * baseRadius, base + d1 * baseRadius, swatch, &na);
		}
	}

	void FlatMesh::Lathe(const std::vector<glm::vec2>& profile, int segments, int swatch, const glm::vec3& centre)
	{
		for (std::size_t k = 0; k + 1 < profile.size(); ++k)
		{
			for (int i = 0; i < segments; ++i)
			{
				const float t0 = glm::two_pi<float>() * static_cast<float>(i) / static_cast<float>(segments);
				const float t1 = glm::two_pi<float>() * static_cast<float>(i + 1) / static_cast<float>(segments);
				const glm::vec3 d0(std::cos(t0), 0.0f, std::sin(t0));
				const glm::vec3 d1(std::cos(t1), 0.0f, std::sin(t1));
				const glm::vec2 p0 = profile[k];
				const glm::vec2 p1 = profile[k + 1];
				const glm::vec3 a = centre + d0 * p0.x + glm::vec3(0, p0.y, 0);
				const glm::vec3 b = centre + d1 * p0.x + glm::vec3(0, p0.y, 0);
				const glm::vec3 c = centre + d1 * p1.x + glm::vec3(0, p1.y, 0);
				const glm::vec3 d = centre + d0 * p1.x + glm::vec3(0, p1.y, 0);
				// Outward: away from the axis, or up/down where the profile runs flat.
				const glm::vec2 along = p1 - p0;
				const glm::vec2 normal2 = glm::vec2(along.y, -along.x);
				const glm::vec3 out = (d0 + d1) * 0.5f * normal2.x + glm::vec3(0, normal2.y, 0);
				Quad(a, b, c, d, swatch, &out);
			}
		}
	}

	void FlatMesh::Loft(const std::vector<std::vector<glm::vec3>>& sections, int swatch, bool capStart, bool capEnd)
	{
		if (sections.size() < 2)
		{
			return;
		}

		const std::size_t count = sections[0].size();
		std::vector<glm::vec3> centres;

		for (const auto& section : sections)
		{
			glm::vec3 c(0.0f);

			for (const auto& p : section)
			{
				c += p;
			}

			centres.push_back(c / static_cast<float>(section.size()));
		}

		for (std::size_t s = 0; s + 1 < sections.size(); ++s)
		{
			for (std::size_t i = 0; i < count; ++i)
			{
				const std::size_t j = (i + 1) % count;
				const glm::vec3& a = sections[s][i];
				const glm::vec3& b = sections[s][j];
				const glm::vec3& c = sections[s + 1][j];
				const glm::vec3& d = sections[s + 1][i];
				const glm::vec3 out = (a + b + c + d) * 0.25f - (centres[s] + centres[s + 1]) * 0.5f;
				Quad(a, b, c, d, swatch, &out);
			}
		}

		const auto cap = [&](std::size_t s, const glm::vec3& outward)
		{
			for (std::size_t i = 0; i < count; ++i)
			{
				Tri(centres[s], sections[s][i], sections[s][(i + 1) % count], swatch, &outward);
			}
		};

		if (capStart)
		{
			cap(0, centres[0] - centres[1]);
		}

		if (capEnd)
		{
			cap(sections.size() - 1, centres.back() - centres[sections.size() - 2]);
		}
	}

	void FlatMesh::Append(const FlatMesh& other, const glm::mat4& transform)
	{
		const glm::mat3 normalMatrix = glm::transpose(glm::inverse(glm::mat3(transform)));
		const bool mirrored = glm::determinant(glm::mat3(transform)) < 0.0f;

		for (std::size_t t = 0; t < other.vertices.size(); t += 3)
		{
			Vertex v[3];

			for (int k = 0; k < 3; ++k)
			{
				const auto& src = other.vertices[t + static_cast<std::size_t>(k)];
				v[k] = { glm::vec3(transform * glm::vec4(src.Position, 1.0f)), glm::normalize(normalMatrix * src.Normal), src.Swatch };
			}

			if (mirrored)
			{
				std::swap(v[1], v[2]);
			}

			vertices.insert(vertices.end(), { v[0], v[1], v[2] });
			smooth.push_back(other.smooth[t / 3]);
		}
	}

	void FlatMesh::Transform(const glm::mat4& transform)
	{
		FlatMesh copy;
		copy.Append(*this, transform);
		*this = std::move(copy);
	}

	void FlatMesh::MirrorX()
	{
		const glm::mat4 mirror = glm::scale(glm::mat4(1.0f), glm::vec3(-1.0f, 1.0f, 1.0f));
		FlatMesh copy;
		copy.Append(*this, mirror);
		Append(copy);
	}

	void FlatMesh::RecomputeNormals()
	{
		for (std::size_t t = 0; t < vertices.size(); t += 3)
		{
			if (smooth[t / 3])
			{
				continue;
			}

			glm::vec3 n = glm::cross(vertices[t + 1].Position - vertices[t].Position, vertices[t + 2].Position - vertices[t].Position);
			const float length = glm::length(n);
			n = length > 1e-9f ? n / length : vertices[t].Normal;

			for (int k = 0; k < 3; ++k)
			{
				vertices[t + static_cast<std::size_t>(k)].Normal = n;
			}
		}
	}

	glm::vec3 FlatMesh::BoundsMin() const
	{
		glm::vec3 lo(std::numeric_limits<float>::max());

		for (const auto& v : vertices)
		{
			lo = glm::min(lo, v.Position);
		}

		return lo;
	}

	glm::vec3 FlatMesh::BoundsMax() const
	{
		glm::vec3 hi(-std::numeric_limits<float>::max());

		for (const auto& v : vertices)
		{
			hi = glm::max(hi, v.Position);
		}

		return hi;
	}

	Engine::ProceduralMeshes::MeshData FlatMesh::ToMeshData(float tileMetres) const
	{
		Engine::ProceduralMeshes::MeshData mesh;
		mesh.Vertices.reserve(vertices.size());
		mesh.Indices.reserve(vertices.size());
		const float cell = 1.0f / static_cast<float>(PaletteGrid);
		const float inset = cell * 0.07f;

		// Each triangle samples a patch of its swatch's grimy texture: planar coordinates on
		// the face (vertical faces keep v pointing down the world), in tiles of `tileMetres`,
		// shifted into the cell and shrunk to fit when the face is bigger than one tile.
		for (std::size_t i = 0; i + 2 < vertices.size(); i += 3)
		{
			const Vertex* tri[3] = { &vertices[i], &vertices[i + 1], &vertices[i + 2] };
			glm::vec3 n = glm::cross(tri[1]->Position - tri[0]->Position, tri[2]->Position - tri[0]->Position);
			n = glm::length(n) > 1e-12f ? glm::normalize(n) : glm::vec3(0, 1, 0);
			glm::vec3 axisU;
			glm::vec3 axisV;

			if (std::abs(n.y) > 0.7f)
			{
				axisU = glm::vec3(1, 0, 0);
				axisV = glm::vec3(0, 0, 1);
			}
			else
			{
				axisU = glm::normalize(glm::cross(glm::vec3(0, 1, 0), n));
				axisV = glm::vec3(0, -1, 0);
			}

			glm::vec2 coords[3];
			glm::vec2 lo(1e30f);
			glm::vec2 hi(-1e30f);

			for (int k = 0; k < 3; ++k)
			{
				coords[k] = glm::vec2(glm::dot(tri[k]->Position, axisU), glm::dot(tri[k]->Position, axisV)) / tileMetres;
				lo = glm::min(lo, coords[k]);
				hi = glm::max(hi, coords[k]);
			}

			// Inside one tile once shifted: keep the scale; otherwise squeeze the face into the cell.
			glm::vec2 origin = glm::floor(lo);
			float fit = 1.0f;

			if (hi.x - origin.x > 1.0f || hi.y - origin.y > 1.0f)
			{
				origin = lo;
				fit = 1.0f / std::max({ hi.x - lo.x, hi.y - lo.y, 1.0f });
			}

			const int s = std::clamp(tri[0]->Swatch, 0, PaletteGrid * PaletteGrid - 1);
			const glm::vec2 cellOrigin(static_cast<float>(s % PaletteGrid) * cell, static_cast<float>(s / PaletteGrid) * cell);

			for (int k = 0; k < 3; ++k)
			{
				const glm::vec2 local = glm::clamp((coords[k] - origin) * fit, glm::vec2(0.0f), glm::vec2(1.0f));
				const glm::vec2 uv = cellOrigin + glm::vec2(inset) + local * (cell - 2.0f * inset);
				const auto& v = *tri[k];
				mesh.Indices.push_back(mesh.AddVertex({ v.Position.x, v.Position.y, v.Position.z }, { v.Normal.x, v.Normal.y, v.Normal.z }, { uv.x, uv.y }));
			}
		}

		Engine::ProceduralMeshes::GenerateTangents(mesh);
		return mesh;
	}

} // namespace Game::Racing
