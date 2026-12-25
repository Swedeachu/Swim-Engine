#include "Art/PitchLayout.h"

#include "Art/GroundParts.h"
#include "Art/StadiumShape.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace SuperStrikers
{

	using Grounds::Margin;

	namespace
	{

		constexpr float HalfPi = glm::half_pi<float>();

		// Which board follows which: every ground has an order of its own, the same each time.
		class Draw
		{

		  public:

			explicit Draw(int stadium) : seed(4711u + static_cast<std::uint32_t>(stadium) * 977u) {}

			int Pick(int count)
			{
				seed = seed * 1664525u + 1013904223u;
				return std::min(static_cast<int>(static_cast<float>(count) * static_cast<float>((seed >> 8u) & 0xffffu) / 65535.0f), count - 1);
			}

		  private:

			std::uint32_t seed;

		};

		std::string FaceName(const char* kind, int board) { return std::string(kind) + (GetClubBoard(board) == ClubBoard::None ? std::to_string(board) : "Club"); }

		// Pieces in a row, left to right for somebody on the pitch.
		class Row
		{

		  public:

			Row(const glm::vec2& from, const glm::vec2& to) : start(from.x, 0.0f, from.y), length(glm::length(to - from))
			{
				const glm::vec2 along = (to - from) / length;
				turn = glm::angleAxis(std::atan2(-along.y, along.x), glm::vec3(0.0f, 1.0f, 0.0f));
			}

			int Count(float each) const { return std::max(static_cast<int>(std::round(length / each)), 1); }

			PitchPiece Piece(std::string name, int k, int count, float made, float gap = 0.0f) const
			{
				const float share = length / static_cast<float>(count);
				PitchPiece piece;
				piece.Name = std::move(name);
				piece.At = start + turn * glm::vec3(share * static_cast<float>(k) + gap, 0.0f, 0.0f);
				piece.Turn = turn;
				piece.Scale.x = (share - 2.0f * gap) / made;
				return piece;
			}

			const glm::quat& Turn() const { return turn; }

		  private:

			glm::vec3 start;
			float length;
			glm::quat turn;

		};

		std::string GoalName(const char* kind, const Pitch& p) { return kind + std::to_string(static_cast<int>(std::round(p.GoalHalfWidth * 100.0f))); }

		void LayWalls(std::vector<PitchPiece>& out, Draw& draw, const Pitch& p)
		{
			const float r = p.CornerRadius;
			const float x = p.HalfLength;
			const float z = p.HalfWidth;
			const float gap = p.GoalHalfWidth + p.PostRadius;
			int order = draw.Pick(BoardCount);
			const auto next = [&]
			{
				order += 1 + draw.Pick(4);
				return order % BoardCount;
			};
			const auto boards = [&](const Row& row, bool low)
			{
				const int count = row.Count(BoardLength);

				for (int k = 0; k < count; ++k)
				{
					PitchPiece piece = row.Piece(low ? "Low Board" : "Board", k, count, BoardLength);
					piece.Board = next();
					piece.Face = FaceName(low ? "Low Face " : "Face ", piece.Board);
					out.push_back(std::move(piece));
				}
			};
			const auto fence = [&](const Row& row, const char* name, int end)
			{
				const int count = row.Count(FenceLength);

				for (int k = 0; k < count; ++k)
				{
					out.push_back(row.Piece(name, k, count, FenceLength));
					out.back().End = end;
				}
			};
			const auto corner = [&](float side, float way)
			{
				const bool low = way > 0.0f;
				const float turns = way < 0.0f ? (side > 0.0f ? 0.0f : 1.0f) : (side > 0.0f ? 3.0f : 2.0f);
				PitchPiece piece;
				piece.Name = low ? "Low Corner" : "Corner";
				piece.Board = next();
				piece.Face = FaceName(low ? "Low Corner Face " : "Corner Face ", piece.Board);
				piece.At = { side * (x - r), 0.0f, way * (z - r) };
				piece.Turn = glm::angleAxis(turns * HalfPi, glm::vec3(0.0f, 1.0f, 0.0f));
				out.push_back(piece);
				piece.Name = low ? "Rails Corner" : "Fence Corner";
				piece.Face.clear();
				piece.Board = -1;
				piece.End = low ? -1 : side < 0.0f ? 0 : 1;
				out.push_back(std::move(piece));
			};
			const Row far({ -x + r, -z }, { x - r, -z });
			const Row near({ x - r, z }, { -x + r, z });
			boards(far, false);
			fence(far, "Fence", -1);
			boards(near, true);
			fence(near, "Rails", -1);

			for (const float side : { -1.0f, 1.0f })
			{
				const int end = side < 0.0f ? 0 : 1;

				for (const float way : { -1.0f, 1.0f })
				{
					const glm::vec2 mouth(side * x, way * gap);
					const glm::vec2 bend(side * x, way * (z - r));
					const Row row = side * way < 0.0f ? Row(bend, mouth) : Row(mouth, bend);
					boards(row, false);
					fence(row, way < 0.0f ? "Fence" : "Ledge", end);
					PitchPiece closed;
					closed.Name = "Board End";
					closed.At = { mouth.x, 0.0f, mouth.y };
					closed.Turn = row.Turn();
					out.push_back(std::move(closed));
					corner(side, way);
				}

				PitchPiece over;
				over.Name = GoalName(side < 0.0f ? "Mouth Left " : "Mouth Right ", p);
				over.At.x = side * x;
				over.End = end;
				out.push_back(std::move(over));
			}
		}

		// Open lines: boards on three sides, none on the camera's, and a flag on every corner.
		void LayOpen(std::vector<PitchPiece>& out, Draw& draw, const Pitch& p)
		{
			const float x = p.HalfLength + Margin + 0.35f;
			const float near = p.HalfWidth + Margin;
			const float far = -(near + 0.35f);
			const auto side = [&](const glm::vec2& from, const glm::vec2& to)
			{
				const Row row(from, to);
				const int count = row.Count(OpenBoardLength + 0.06f);

				for (int k = 0; k < count; ++k)
				{
					PitchPiece piece = row.Piece("Open Board", k, count, OpenBoardLength, 0.03f);
					piece.Board = draw.Pick(BoardCount);
					piece.Face = FaceName("Open Face ", piece.Board);
					out.push_back(std::move(piece));
				}
			};
			side({ -x + 0.5f, far }, { x - 0.5f, far });
			side({ x, far + 0.8f }, { x, near });
			side({ -x, near }, { -x, far + 0.8f });

			for (const float sx : { -1.0f, 1.0f })
			{
				for (const float sz : { -1.0f, 1.0f })
				{
					PitchPiece flag;
					flag.Name = sx < 0.0f ? "Flag Home" : "Flag Away";
					flag.At = { sx * p.HalfLength, 0.0f, sz * p.HalfWidth };
					flag.Flag = true;
					out.push_back(std::move(flag));
				}
			}
		}

		// --- Flat shapes ------------------------------------------------------------------------

		// Corners in x and z.
		void Quad(SheetMesh& mesh, const std::array<glm::vec2, 4>& at, const std::array<glm::vec2, 4>& uv)
		{
			std::array<std::uint32_t, 4> v;

			for (std::size_t k = 0; k < 4; ++k)
			{
				v[k] = mesh.AddVertex({ at[k].x, 0.0f, at[k].y }, { 0.0f, 1.0f, 0.0f }, { uv[k].x, uv[k].y });
			}

			// Its front is up, whichever way round the corners were given.
			const glm::vec2 a = at[1] - at[0];
			const glm::vec2 b = at[2] - at[0];
			const bool turned = a.y * b.x - a.x * b.y < 0.0f;
			turned ? mesh.AddTriangle(v[0], v[2], v[1]) : mesh.AddTriangle(v[0], v[1], v[2]);
			turned ? mesh.AddTriangle(v[0], v[3], v[2]) : mesh.AddTriangle(v[0], v[2], v[3]);
		}

		SheetMesh Finish(SheetMesh mesh)
		{
			Engine::ProceduralMeshes::GenerateTangents(mesh);
			return mesh;
		}

		class Lines
		{

		  public:

			// `room`: how many lines wide it is made.
			explicit Lines(float room) : room(room) {}

			// Half a line past either end, so that corners close.
			void Straight(const glm::vec2& a, const glm::vec2& b)
			{
				const glm::vec2 along = glm::normalize(b - a) * (LineWidth * 0.5f);
				const glm::vec2 across = glm::vec2(-along.y, along.x) * room;
				const float end = (glm::length(b - a) + LineWidth) / LineTile;
				Quad(mesh, { a - along - across, b + along - across, b + along + across, a - along + across }, { glm::vec2(0.0f), { end, 0.0f }, { end, 1.0f }, { 0.0f, 1.0f } });
			}

			void Arc(const glm::vec2& centre, float radius, float from, float to)
			{
				const int pieces = std::max(static_cast<int>(std::ceil(std::abs(to - from) * radius / 0.22f)), 6);
				const auto at = [&](int k, float out)
				{
					const float a = glm::mix(from, to, static_cast<float>(k) / static_cast<float>(pieces));
					return centre + glm::vec2(std::cos(a), std::sin(a)) * (radius + out);
				};

				const float half = LineWidth * room * 0.5f;
				const float step = std::abs(to - from) * radius / static_cast<float>(pieces) / LineTile;

				for (int k = 0; k < pieces; ++k)
				{
					const float u = step * static_cast<float>(k);
					Quad(mesh, { at(k, -half), at(k + 1, -half), at(k + 1, half), at(k, half) }, { glm::vec2(u, 0.0f), { u + step, 0.0f }, { u + step, 1.0f }, { u, 1.0f } });
				}
			}

			void Spot(const glm::vec2& centre, float radius)
			{
				constexpr int Pieces = 20;
				const auto at = [&](int k)
				{
					const float a = glm::two_pi<float>() * static_cast<float>(k) / Pieces;
					return centre + glm::vec2(std::cos(a), std::sin(a)) * (radius * room);
				};

				// Half a line, from its middle out to its edge.
				for (int k = 0; k < Pieces; k += 2)
				{
					Quad(mesh, { centre, at(k), at(k + 1), at(k + 2) }, { glm::vec2(0.0f, 0.5f), { 0.0f, 1.0f }, { 0.0f, 1.0f }, { 0.0f, 1.0f } });
				}
			}

			SheetMesh Take() { return Finish(std::move(mesh)); }

		  private:

			SheetMesh mesh;
			float room;

		};

	} // namespace

	ClubBoard GetClubBoard(int board)
	{
		switch (board)
		{
		case 7: return ClubBoard::HomeMotto;
		case 8: return ClubBoard::AwayMotto;
		case 12: return ClubBoard::HomeWall;
		case 15: return ClubBoard::AwayWall;
		default: return ClubBoard::None;
		}
	}

	std::vector<PitchPiece> LayPitch(int stadium, const Pitch& pitch)
	{
		std::vector<PitchPiece> out;
		Draw draw(stadium);
		pitch.Walls ? LayWalls(out, draw, pitch) : LayOpen(out, draw, pitch);

		for (const float side : { -1.0f, 1.0f })
		{
			PitchPiece goal;
			goal.Name = GoalName("Goal ", pitch);
			goal.At.x = side * pitch.HalfLength;
			goal.Turn = side < 0.0f ? glm::quat(0.0f, 0.0f, 1.0f, 0.0f) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
			out.push_back(std::move(goal));
		}

		return out;
	}

	namespace
	{

		SheetMesh LineSheet(const Pitch& p, float room)
		{
			constexpr float Half = LineWidth * 0.5f;
			Lines lines(room);
			lines.Straight({ 0.0f, -p.HalfWidth + Half }, { 0.0f, p.HalfWidth - Half });
			lines.Arc({ 0.0f, 0.0f }, p.CircleRadius, 0.0f, glm::two_pi<float>());
			lines.Spot({ 0.0f, 0.0f }, 0.14f + Half);

			for (const float s : { -1.0f, 1.0f })
			{
				const float goal = s * (p.HalfLength - Half);
				const auto box = [&](float deep, float wide)
				{
					const float front = s * (p.HalfLength - deep);
					lines.Straight({ front, -wide }, { front, wide });
					lines.Straight({ front, -wide }, { goal, -wide });
					lines.Straight({ front, wide }, { goal, wide });
				};
				box(p.BoxLength, p.BoxHalfWidth);

				// The small one, where there is room for it.
				if (p.BoxLength > 9.0f)
				{
					box(p.BoxLength * 0.34f, std::min(p.GoalHalfWidth + 3.6f, p.BoxHalfWidth - 2.0f));
				}

				const glm::vec2 spot(s * (p.HalfLength - p.SpotDistance), 0.0f);
				lines.Spot(spot, 0.09f + Half);

				// What of the circle round the spot is in front of the box.
				if (const float ahead = p.BoxLength - p.SpotDistance; std::abs(ahead) < p.CircleRadius)
				{
					const float open = std::acos(ahead / p.CircleRadius);
					const float way = s > 0.0f ? glm::pi<float>() : 0.0f;
					lines.Arc(spot, p.CircleRadius, way - open, way + open);
				}

				// The goal line; with boards all round only the goalmouth shows one.
				const float wide = p.Walls ? p.GoalHalfWidth : p.HalfWidth - Half;
				lines.Straight({ goal, -wide }, { goal, wide });

				if (!p.Walls)
				{
					lines.Straight({ -p.HalfLength + Half, s * (p.HalfWidth - Half) }, { p.HalfLength - Half, s * (p.HalfWidth - Half) });

					for (const float way : { -1.0f, 1.0f })
					{
						const float middle = std::atan2(-way, -s); // Towards the pitch.
						lines.Arc({ s * p.HalfLength, way * p.HalfWidth }, 0.9f, middle - 0.5f * HalfPi, middle + 0.5f * HalfPi);
					}
				}
			}

			return lines.Take();
		}

		std::vector<float> FloorEdges(float half)
		{
			constexpr int Cuts = 6; // Of the playing field, so that it is lit and culled well.
			std::vector<float> at{ -half - Margin };

			for (int k = 0; k <= Cuts; ++k)
			{
				at.push_back(half * (2.0f * static_cast<float>(k) / Cuts - 1.0f));
			}

			at.push_back(half + Margin);
			return at;
		}

		// Where on the picture of a floor something `at` metres from the middle is, 0..1.
		float OnFloor(float at, float half, float painted)
		{
			const float past = std::abs(at) - half;
			const float there = past > 0.0f ? painted + past : std::abs(at) * painted / half;
			return std::copysign(there / (painted + Margin), at) * 0.5f + 0.5f;
		}

	} // namespace

	SheetMesh LayFloor(const Pitch& pitch, const Pitch& painted)
	{
		const std::vector<float> x = FloorEdges(pitch.HalfLength);
		const std::vector<float> z = FloorEdges(pitch.HalfWidth);
		const auto uv = [&](std::size_t i, std::size_t k) { return glm::vec2(OnFloor(x[i], pitch.HalfLength, painted.HalfLength), OnFloor(z[k], pitch.HalfWidth, painted.HalfWidth)); };
		SheetMesh mesh;

		for (std::size_t i = 0; i + 1 < x.size(); ++i)
		{
			for (std::size_t k = 0; k + 1 < z.size(); ++k)
			{
				Quad(mesh, { glm::vec2(x[i], z[k + 1]), glm::vec2(x[i + 1], z[k + 1]), glm::vec2(x[i + 1], z[k]), glm::vec2(x[i], z[k]) }, { uv(i, k + 1), uv(i + 1, k + 1), uv(i + 1, k), uv(i, k) });
			}
		}

		return Finish(std::move(mesh));
	}

	SheetMesh LayLines(const Pitch& pitch) { return LineSheet(pitch, LineRoom); }

	SheetMesh LaySwept(const Pitch& pitch, const Pitch& painted)
	{
		constexpr float SweptRoom = 2.0f;
		SheetMesh mesh = LineSheet(pitch, SweptRoom);

		for (auto& corner : mesh.Vertices)
		{
			corner.TexCoord0 = { OnFloor(corner.Position[0], pitch.HalfLength, painted.HalfLength), OnFloor(corner.Position[2], pitch.HalfWidth, painted.HalfWidth) };
		}

		return Finish(std::move(mesh));
	}

	SheetMesh LayBoxes(const Pitch& p)
	{
		SheetMesh mesh;

		for (const float s : { -1.0f, 1.0f })
		{
			// The same picture at both ends, turned round.
			const auto uv = [&](const glm::vec2& at) { return glm::vec2((p.HalfLength - s * at.x) / BoxRoom.x, 0.5f - s * at.y / BoxRoom.y); };
			const float goal = s * p.HalfLength;
			const float front = s * (p.HalfLength - p.BoxLength);
			const std::array<glm::vec2, 4> at{ glm::vec2(front, -p.BoxHalfWidth), glm::vec2(goal, -p.BoxHalfWidth), glm::vec2(goal, p.BoxHalfWidth), glm::vec2(front, p.BoxHalfWidth) };
			Quad(mesh, at, { uv(at[0]), uv(at[1]), uv(at[2]), uv(at[3]) });
		}

		return Finish(std::move(mesh));
	}

	SheetMesh LayCircle(const Pitch& p)
	{
		constexpr int Pieces = 72;
		const auto at = [&](int k)
		{
			const float a = glm::two_pi<float>() * static_cast<float>(k) / Pieces;
			return glm::vec2(std::cos(a), std::sin(a)) * p.CircleRadius;
		};
		const auto uv = [](const glm::vec2& q) { return q / CircleRoom + 0.5f; };
		SheetMesh mesh;

		for (int k = 0; k < Pieces; k += 2)
		{
			Quad(mesh, { glm::vec2(0.0f), at(k), at(k + 1), at(k + 2) }, { uv(glm::vec2(0.0f)), uv(at(k)), uv(at(k + 1)), uv(at(k + 2)) });
		}

		return Finish(std::move(mesh));
	}

	WordPlace PlaceWord(const Pitch& p, int side, float wide)
	{
		if (side == 0)
		{
			return { 0.0f, p.CircleRadius * 0.62f };
		}

		// No longer than the space between the circle and the box.
		const float room = std::max(p.HalfLength - p.CircleRadius - p.BoxLength * 0.6f, 3.0f);
		return { static_cast<float>(side) * (p.HalfLength * 0.5f + p.CircleRadius * 0.25f), std::min(p.HalfWidth * 0.225f, room / wide) };
	}

	std::vector<PitchSheet> LaySheets(int stadium, const Pitch& pitch, const Pitch& painted)
	{
		std::vector<PitchSheet> sheets;
		sheets.push_back({ "Floor", LayFloor(pitch, painted) });
		sheets.push_back({ "Lines", LayLines(pitch) });
		sheets.push_back({ "Swept", LaySwept(pitch, painted) });

		if (HasCourt(stadium))
		{
			sheets.push_back({ "Boxes", LayBoxes(pitch) });
			sheets.push_back({ "Circle", LayCircle(pitch) });
		}

		return sheets;
	}

	std::string GetMeasures(const Pitch& p)
	{
		std::string out;

		for (const float metres : { p.HalfLength, p.HalfWidth, p.CornerRadius, p.GoalHalfWidth, p.BoxLength, p.BoxHalfWidth, p.SpotDistance, p.CircleRadius })
		{
			out += ' ' + std::to_string(std::lround(metres * 1000.0f));
		}

		return out + (p.Walls ? " walls" : "");
	}

} // namespace SuperStrikers
