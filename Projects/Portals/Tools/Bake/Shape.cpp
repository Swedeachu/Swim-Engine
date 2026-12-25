#include "Tools/Bake/Shape.h"

#include "Tools/Bake/Bake.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace Portals::Bake
{

	namespace Shapes = Engine::ProceduralMeshes;

	namespace
	{

		std::uint32_t Put(MeshData& data, const glm::vec3& p, const glm::vec3& n, const glm::vec2& uv)
		{
			return data.AddVertex({ p.x, p.y, p.z }, { n.x, n.y, n.z }, { uv.x, uv.y });
		}

		// Once per model, in its colours for other programs.
		std::uint32_t AddMaterialOf(Swim::AssetBaker::ModelBuilder& model, const std::string& material)
		{
			const std::string file = "Materials/" + material + ".swimmat";
			const auto& known = model.GetModel().Materials;

			for (std::size_t i = 0; i < known.size(); ++i)
			{
				if (known[i].Name == file)
				{
					return static_cast<std::uint32_t>(i);
				}
			}

			const Engine::MaterialAsset look = FindMaterial(material);
			return model.AddMaterial(file, look.BaseColor, look.Metallic, look.Roughness, glm::min(look.Emissive, glm::vec3(1.0f)));
		}

		// Whichever way around faces `out`.
		void Quad(MeshData& data, const std::array<std::uint32_t, 4>& i, const glm::vec3& out)
		{
			const auto at = [&](std::uint32_t index)
			{
				const auto& p = data.Vertices[index].Position;
				return glm::vec3(p[0], p[1], p[2]);
			};
			const glm::vec3 normal = glm::cross(at(i[2]) - at(i[0]), at(i[3]) - at(i[1]));

			if (glm::dot(normal, out) >= 0.0f)
			{
				data.AddQuad(i[0], i[1], i[2], i[3]);
			}
			else
			{
				data.AddQuad(i[3], i[2], i[1], i[0]);
			}
		}

	} // namespace

	MeshData MakeBevelBox(const glm::vec3& half, float bevel)
	{
		const float cut = std::min({ bevel, half.x * 0.49f, half.y * 0.49f, half.z * 0.49f });
		MeshData data;
		// Each corner three times, once for every face that it belongs to.
		std::array<std::array<std::uint32_t, 3>, 8> corners{};
		const auto signs = [](int corner)
		{
			return glm::vec3(corner & 1 ? 1.0f : -1.0f, corner & 2 ? 1.0f : -1.0f, corner & 4 ? 1.0f : -1.0f);
		};

		for (int corner = 0; corner < 8; ++corner)
		{
			const glm::vec3 sign = signs(corner);

			for (int axis = 0; axis < 3; ++axis)
			{
				glm::vec3 inset(cut);
				inset[axis] = 0.0f;
				glm::vec3 normal(0.0f);
				normal[axis] = sign[axis];
				const glm::vec3 p = sign * (half - inset);
				const int u = axis == 0 ? 2 : 0;
				const int v = axis == 1 ? 2 : 1;
				corners[std::size_t(corner)][std::size_t(axis)] = Put(data, p, normal, { p[u], -p[v] });
			}
		}

		for (int axis = 0; axis < 3; ++axis)
		{
			const int a = 1 << (axis + 1) % 3;
			const int b = 1 << (axis + 2) % 3;
			const std::size_t face = std::size_t(axis);

			for (const int side : { 0, 1 << axis })
			{
				glm::vec3 out(0.0f);
				out[axis] = side ? 1.0f : -1.0f;
				Quad(data, { corners[side][face], corners[side | a][face], corners[side | a | b][face], corners[side | b][face] }, out);
			}

			// The four edges along this axis.
			for (const int edge : { 0, a, b, a | b })
			{
				glm::vec3 out = signs(edge);
				out[axis] = 0.0f;
				const std::size_t one = std::size_t((axis + 1) % 3);
				const std::size_t two = std::size_t((axis + 2) % 3);
				const int far = edge | 1 << axis;
				Quad(data, { corners[edge][one], corners[far][one], corners[far][two], corners[edge][two] }, out);
			}
		}

		for (int corner = 0; corner < 8; ++corner)
		{
			const glm::vec3 sign = signs(corner);
			const auto& i = corners[std::size_t(corner)];
			const bool turned = sign.x * sign.y * sign.z < 0.0f;
			data.AddTriangle(i[0], i[turned ? 2 : 1], i[turned ? 1 : 2]);
		}

		Shapes::GenerateTangents(data);
		return data;
	}

	MeshData MakeLathe(const std::vector<glm::vec2>& outline, float bevel, int sides)
	{
		struct Point
		{
			glm::vec2 At{ 0.0f };
			glm::vec2 Normal{ 0.0f };
		};
		std::vector<Point> points;
		const auto normalOf = [&](std::size_t segment)
		{
			const glm::vec2 along = glm::normalize(outline[segment + 1] - outline[segment]);
			return glm::vec2(along.y, -along.x);
		};
		const std::size_t last = outline.size() - 1;

		for (std::size_t i = 0; i <= last; ++i)
		{
			if (i == 0 || i == last)
			{
				points.push_back({ outline[i], normalOf(i == 0 ? 0 : last - 1) });
				continue;
			}

			const glm::vec2 back = outline[i - 1] - outline[i];
			const glm::vec2 on = outline[i + 1] - outline[i];
			const float cut = std::min({ bevel, glm::length(back) * 0.45f, glm::length(on) * 0.45f });
			points.push_back({ outline[i] + glm::normalize(back) * cut, normalOf(i - 1) });
			points.push_back({ outline[i] + glm::normalize(on) * cut, normalOf(i) });
		}

		MeshData data;
		float length = 0.0f;

		for (std::size_t i = 0; i < points.size(); ++i)
		{
			length += i > 0 ? glm::distance(points[i].At, points[i - 1].At) : 0.0f;

			for (int k = 0; k <= sides; ++k)
			{
				const float angle = glm::two_pi<float>() * float(k % sides) / float(sides);
				const float x = std::cos(angle);
				const float z = std::sin(angle);
				const Point& point = points[i];
				const std::uint32_t here = Put(data, { x * point.At.x, point.At.y, z * point.At.x },
					{ x * point.Normal.x, point.Normal.y, z * point.Normal.x }, { float(k) / float(sides), -length });

				if (i == 0 || k == 0)
				{
					continue;
				}

				const std::uint32_t below = here - std::uint32_t(sides + 1);

				if (point.At.x > 1.0e-5f)
				{
					data.AddTriangle(below - 1u, here - 1u, here);
				}

				if (points[i - 1].At.x > 1.0e-5f)
				{
					data.AddTriangle(below - 1u, here, below);
				}
			}
		}

		Shapes::GenerateTangents(data);
		return data;
	}

	void Shape::Add(const std::string& material, const MeshData& mesh, const glm::vec3& offset, const Turn& turn)
	{
		auto found = std::ranges::find(parts, material, &std::pair<std::string, MeshData>::first);

		if (found == parts.end())
		{
			found = parts.insert(parts.end(), { material, {} });
		}

		Shapes::AppendMesh(found->second, mesh, offset, turn);
	}

	void Shape::Box(const std::string& material, const glm::vec3& min, const glm::vec3& max, float bevel)
	{
		Add(material, MakeBevelBox((max - min) * 0.5f, bevel), (min + max) * 0.5f);
	}

	void Shape::Box(const std::string& material, const glm::vec3& middle, const glm::vec3& size, float bevel, const Turn& turn)
	{
		Add(material, MakeBevelBox(size * 0.5f, bevel), middle, turn);
	}

	void Shape::Lathe(const std::string& material, const std::vector<glm::vec2>& outline, float bevel, int sides, const glm::vec3& offset, const Turn& turn)
	{
		Add(material, MakeLathe(outline, bevel, sides), offset, turn);
	}

	void Shape::Disc(const std::string& material, float radius, float low, float high, float bevel, const glm::vec3& offset, int sides)
	{
		Lathe(material, { { 0.0f, low }, { radius, low }, { radius, high }, { 0.0f, high } }, bevel, sides, offset);
	}

	void Shape::Hoop(const std::string& material, float inner, float outer, float low, float high, float bevel)
	{
		const float middle = (inner + outer) * 0.5f;
		Lathe(material, { { middle, low }, { outer, low }, { outer, high }, { inner, high }, { inner, low }, { middle, low } }, bevel, 80);
	}

	void Shape::Bolts(const std::string& material, int count, float circle, float height, float radius, float first)
	{
		for (int i = 0; i < count; ++i)
		{
			const float angle = glm::radians(first) + glm::two_pi<float>() * float(i) / float(count);
			Bolt(material, { std::cos(angle) * circle, height, std::sin(angle) * circle }, radius);
		}
	}

	void Shape::Bolt(const std::string& material, const glm::vec3& position, float radius, const Turn& turn)
	{
		Lathe(material, { { radius, -radius * 0.2f }, { radius, radius * 0.45f }, { 0.0f, radius * 0.45f } }, radius * 0.3f, 10, position, turn);
	}

	void Shape::Move(const glm::vec3& offset)
	{
		for (auto& [material, data] : parts)
		{
			MeshData moved;
			Shapes::AppendMesh(moved, data, offset);
			data = std::move(moved);
		}
	}

	void Shape::AddTo(Swim::AssetBaker::ModelBuilder& model, const std::string& name) const
	{
		std::uint32_t mesh = Swim::AssetBaker::None;

		for (const auto& [material, data] : parts)
		{
			const std::uint32_t file = AddMaterialOf(model, material);

			if (mesh == Swim::AssetBaker::None)
			{
				mesh = model.AddMesh(name, data, file);
			}
			else
			{
				model.AddPart(mesh, data, file);
			}
		}

		model.AddNode(name, mesh);
	}

	namespace
	{

		glm::mat3 Turned(float degrees, const glm::vec3& axis) { return glm::mat3_cast(glm::angleAxis(glm::radians(degrees), axis)); }

	} // namespace

	glm::mat3 TurnX(float degrees) { return Turned(degrees, { 1.0f, 0.0f, 0.0f }); }

	glm::mat3 TurnY(float degrees) { return Turned(degrees, { 0.0f, 1.0f, 0.0f }); }

	glm::mat3 TurnZ(float degrees) { return Turned(degrees, { 0.0f, 0.0f, 1.0f }); }

} // namespace Portals::Bake
