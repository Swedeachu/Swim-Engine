#include "Engine/Systems/Renderer/Runtime/ClothMesh.h"

#include "Engine/Systems/Physics/ClothSheet.h"

#include <cmath>
#include <numbers>
#include <stdexcept>

namespace Engine
{

	namespace
	{

		glm::vec3 Unit(const glm::vec3& v, const glm::vec3& otherwise)
		{
			const float length = glm::length(v);
			return length > 1.0e-6f ? v / length : otherwise;
		}

		glm::vec3 AnySide(const glm::vec3& along)
		{
			return glm::normalize(glm::cross(along, std::abs(along.y) < 0.8f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0)));
		}

		void BindTo(ProceduralMeshes::SkinnedMeshData& data, std::uint32_t joint)
		{
			Swim::Render::SkinInfluence influence;
			influence.Joints = { static_cast<std::uint16_t>(joint), 0, 0, 0 };
			influence.Weights = { 1.0f, 0.0f, 0.0f, 0.0f };
			data.Influences.push_back(influence);
		}

		void CheckCount(const ClothSheet& sheet)
		{
			if (sheet.GetCount() == 0 || sheet.GetCount() > 65535)
			{
				throw std::invalid_argument("A drawn cloth has 1 to 65535 particles");
			}
		}

	} // namespace

	ProceduralMeshes::SkinnedMeshData ClothMesh::MakeCords(const ClothSheet& sheet, std::span<const float> radii, int sides)
	{
		CheckCount(sheet);
		const auto links = sheet.GetLinks();

		if (sides < 3 || (radii.size() != 1 && radii.size() != links.size()))
		{
			throw std::invalid_argument("Cloth cords need three sides and one radius, or one per link");
		}

		const auto rest = sheet.GetRestPositions();
		ProceduralMeshes::SkinnedMeshData data;
		data.Mesh.Vertices.reserve(links.size() * std::size_t(sides + 1) * 2);
		data.Mesh.Indices.reserve(links.size() * std::size_t(sides) * 6);

		for (std::size_t i = 0; i < links.size(); ++i)
		{
			const auto& link = links[i];
			const float radius = radii.size() == 1 ? radii[0] : radii[i];
			const glm::vec3 along = Unit(rest[link.B] - rest[link.A], { 0.0f, 1.0f, 0.0f });
			const glm::vec3 x = AnySide(along);
			const glm::vec3 y = glm::cross(along, x);
			const auto first = static_cast<std::uint32_t>(data.Mesh.Vertices.size());

			for (int end = 0; end < 2; ++end)
			{
				const std::uint32_t joint = end == 0 ? link.A : link.B;

				for (int side = 0; side <= sides; ++side)
				{
					const float turn = float(side) / float(sides);
					const float angle = turn * 2.0f * std::numbers::pi_v<float>;
					const glm::vec3 normal = x * std::cos(angle) + y * std::sin(angle);
					const glm::vec3 p = rest[joint] + normal * radius;
					data.Mesh.AddVertex({ p.x, p.y, p.z }, { normal.x, normal.y, normal.z }, { turn, end == 0 ? 0.0f : link.Length });
					BindTo(data, joint);
				}
			}

			for (std::uint32_t side = 0; side < static_cast<std::uint32_t>(sides); ++side)
			{
				const std::uint32_t a = first + side;
				const std::uint32_t c = a + static_cast<std::uint32_t>(sides) + 1;
				data.Mesh.AddQuad(a, a + 1, c + 1, c);
			}
		}

		ProceduralMeshes::GenerateTangents(data.Mesh);
		data.JointCount = sheet.GetCount();
		return data;
	}

	ProceduralMeshes::SkinnedMeshData ClothMesh::MakeSurface(const ClothSheet& sheet, int columns, int rows)
	{
		CheckCount(sheet);

		if (columns < 2 || rows < 2 || std::uint32_t(columns) * std::uint32_t(rows) != sheet.GetCount())
		{
			throw std::invalid_argument("A cloth surface needs the grid its sheet was made from");
		}

		const auto rest = sheet.GetRestPositions();
		const auto at = [&](int column, int row) { return static_cast<std::uint32_t>(row * columns + column); };
		ProceduralMeshes::SkinnedMeshData data;

		for (int row = 0; row < rows; ++row)
		{
			for (int column = 0; column < columns; ++column)
			{
				const glm::vec3 across = rest[at(std::min(column + 1, columns - 1), row)] - rest[at(std::max(column - 1, 0), row)];
				const glm::vec3 down = rest[at(column, std::min(row + 1, rows - 1))] - rest[at(column, std::max(row - 1, 0))];
				const glm::vec3 normal = Unit(glm::cross(down, across), { 0.0f, 0.0f, 1.0f });
				const glm::vec3& p = rest[at(column, row)];
				data.Mesh.AddVertex(
					{ p.x, p.y, p.z }, { normal.x, normal.y, normal.z }, { float(column) / float(columns - 1), float(row) / float(rows - 1) });
				BindTo(data, at(column, row));
			}
		}

		for (int row = 0; row + 1 < rows; ++row)
		{
			for (int column = 0; column + 1 < columns; ++column)
			{
				data.Mesh.AddQuad(at(column, row), at(column, row + 1), at(column + 1, row + 1), at(column + 1, row));
			}
		}

		ProceduralMeshes::GenerateTangents(data.Mesh);
		data.JointCount = sheet.GetCount();
		return data;
	}

	ClothPose::ClothPose(const ClothSheet& sheet)
	{
		const auto rest = sheet.GetRestPositions();
		bind.assign(rest.begin(), rest.end());
		std::vector<std::vector<std::uint32_t>> next(sheet.GetCount());

		for (const auto& link : sheet.GetLinks())
		{
			next[link.A].push_back(link.B);
			next[link.B].push_back(link.A);
		}

		frames.resize(sheet.GetCount());

		for (std::uint32_t i = 0; i < sheet.GetCount(); ++i)
		{
			auto& frame = frames[i];
			frame.Along = frame.Across = { i, i };
			// The first link and the one most nearly opposite, then the most square to it with its own.
			const auto direction = [&](std::uint32_t other) { return Unit(rest[other] - rest[i], glm::vec3(0.0f)); };
			const auto opposite = [&](std::uint32_t to)
			{
				std::uint32_t best = i;
				float least = -0.6f;

				for (const auto other : next[i])
				{
					if (const float d = glm::dot(direction(other), direction(to)); d < least)
					{
						least = d;
						best = other;
					}
				}

				return best;
			};

			if (!next[i].empty())
			{
				frame.Along = { opposite(next[i][0]), next[i][0] };
				float squarest = 0.8f;

				for (const auto other : next[i])
				{
					if (const float d = std::abs(glm::dot(direction(other), direction(next[i][0]))); d < squarest)
					{
						squarest = d;
						frame.Across = { opposite(other), other };
					}
				}
			}

			frame.Unturn = glm::transpose(Turn(rest, frame));
		}
	}

	glm::mat3 ClothPose::Turn(std::span<const glm::vec3> positions, const Frame& frame)
	{
		const glm::vec3 x = Unit(positions[frame.Along[1]] - positions[frame.Along[0]], { 1.0f, 0.0f, 0.0f });
		const glm::vec3 side = positions[frame.Across[1]] - positions[frame.Across[0]];
		const glm::vec3 normal = Unit(glm::cross(x, side), AnySide(x));
		return { x, glm::cross(normal, x), normal };
	}

	void ClothPose::Compute(const ClothSheet& sheet, std::vector<std::array<float, 12>>& palette, float width) const
	{
		const auto positions = sheet.GetPositions();
		palette.resize(frames.size());

		if (positions.size() != frames.size())
		{
			throw std::invalid_argument("A cloth pose belongs to the sheet it was made from");
		}

		for (std::size_t i = 0; i < frames.size(); ++i)
		{
			const glm::mat3 turn = Turn(positions, frames[i]) * frames[i].Unturn * width;
			const glm::vec3 move = positions[i] - turn * bind[i];
			palette[i] = { turn[0][0], turn[1][0], turn[2][0], move.x, turn[0][1], turn[1][1], turn[2][1], move.y, turn[0][2], turn[1][2], turn[2][2],
				move.z };
		}
	}

} // namespace Engine
