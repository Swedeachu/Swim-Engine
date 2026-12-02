#include "Game/Scenes/PortalEndless.h"
#include "Game/Scenes/PortalEndlessShared.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <set>

// Where the chambers go, and their shells. PortalEndlessRooms.cpp fills them.
namespace Game
{

	using namespace PortalEndlessDetail;

	namespace
	{

		constexpr float CellSize = Arena::CellSize;
		constexpr float Row = Arena::SlabHeight; // Walls are made of pieces this tall. A slab is as thick.

		// What a piece of a wall is, and how its ends meet what is beside it.
		constexpr int Nothing = 0;
		constexpr int Dark = 1;
		constexpr int White = 2;
		constexpr int KindMask = 3;
		constexpr int TrimFirst = 4;
		constexpr int TrimLast = 8;
		constexpr int GrowFirst = 16;
		constexpr int GrowLast = 32;

		PartKind ToKind(int code) { return (code & KindMask) == White ? PartKind::Ceramic : PartKind::Stone; }

		// Where what is solid below a cell starts.
		int BottomOf(const Arena& arena, const glm::ivec2& c)
		{
			return arena.At(c).Floor - (arena.At(c).Water ? Arena::WaterDepth : 0);
		}

		bool IsSolid(const Arena& arena, const glm::ivec2& c, float y)
		{
			return !arena.IsOpen(c) || y < float(BottomOf(arena, c)) || y > float(arena.At(c).Ceiling);
		}

	} // namespace

	// --- Space ---

	glm::vec3 PortalEndless::Turned(const Chamber& chamber, glm::vec3 v)
	{
		v.x *= chamber.Turn & 1u ? -1.0f : 1.0f;
		v.z *= chamber.Turn & 2u ? -1.0f : 1.0f;
		return chamber.Turn & 4u ? glm::vec3(v.z, v.y, v.x) : v;
	}

	glm::vec3 PortalEndless::ToLocal(const Chamber& chamber, const glm::vec3& position)
	{
		glm::vec3 v = position - chamber.Origin;

		if (chamber.Turn & 4u)
		{
			std::swap(v.x, v.z);
		}

		v.x *= chamber.Turn & 1u ? -1.0f : 1.0f;
		v.z *= chamber.Turn & 2u ? -1.0f : 1.0f;
		return { v.x, v.y, -v.z };
	}

	PortalEndless::Box PortalEndless::ToWorld(const Chamber& chamber, const glm::vec3& min, const glm::vec3& max)
	{
		const glm::vec3 a = At(chamber, min);
		const glm::vec3 b = At(chamber, max);
		return { glm::min(a, b), glm::max(a, b) };
	}

	float PortalEndless::Roll(Chamber& chamber, float low, float high)
	{
		return low + (high - low) * float(chamber.Random() & 0xffffu) / 65536.0f;
	}

	bool PortalEndless::PutInPlace(Chamber& chamber, bool force)
	{
		const Arena& arena = chamber.Plan;
		const glm::vec3 size(float(arena.Width) * CellSize, 0.0f, float(arena.Depth) * CellSize);
		chamber.Shift = { -arena.Middle(arena.Entry.Cell).x, 0.0f, Margin };
		chamber.ExitWay = arena.Exit.Way;

		// On through the margin.
		const glm::vec3 foot = arena.Middle(arena.Exit.Cell);
		const glm::vec3 out = Arena::Along(arena.Exit.Way);
		const float toEdge = glm::dot(out, glm::vec3(1.0f)) > 0.0f ? glm::dot(size - foot, out) : -glm::dot(foot, out);
		chamber.Exit = FromArena(chamber, foot + out * (toEdge + Margin));

		float low = float(arena.Water - Arena::WaterDepth);
		float high = 8.0f;

		for (const Arena::Cell& cell : arena.Cells)
		{
			if (cell.Open)
			{
				low = std::min(low, float(cell.Floor));
				high = std::max(high, float(cell.Ceiling));
			}
		}

		const auto updateBounds = [&]
		{
			chamber.Water = chamber.Origin.y + float(arena.Water);
			chamber.Bounds = ToWorld(chamber, FromArena(chamber, { -Margin, low - 1.0f, -Margin }),
				FromArena(chamber, { size.x + Margin, high + 2.0f, size.z + Margin }));
		};
		const auto last = chambers.find(chamber.Index - 1);

		if (last == chambers.end())
		{
			chamber.Turn = chamber.Random() & 1u;
			chamber.Origin = glm::vec3(0.0f);
			updateBounds();
			return true;
		}

		const glm::vec3 mouth = At(last->second, last->second.Exit);
		const glm::vec3 heading = Along(last->second, Arena::Along(last->second.ExitWay));
		std::vector<std::uint32_t> turns; // One of them is mirrored.

		for (std::uint32_t turn = 0; turn < 8; ++turn)
		{
			chamber.Turn = turn;

			if (glm::dot(Along(chamber, { 0.0f, 0.0f, 1.0f }), heading) > 0.9f)
			{
				turns.push_back(turn);
			}
		}

		std::shuffle(turns.begin(), turns.end(), chamber.Random);
		std::vector<int> inTheWay;
		std::uint32_t best = turns.front();
		int bestRifts = INT_MAX;
		const auto turnTo = [&](std::uint32_t turn)
		{
			chamber.Turn = turn;
			chamber.Origin = mouth - Along(chamber, glm::vec3(0.0f));
			updateBounds();
			inTheWay.clear();

			for (const auto& [index, other] : chambers)
			{
				constexpr float Slack = 0.05f;

				if (index < chamber.Index - 1 && glm::all(glm::greaterThan(other.Bounds.Max - Slack, chamber.Bounds.Min))
					&& glm::all(glm::lessThan(other.Bounds.Min + Slack, chamber.Bounds.Max)))
				{
					inTheWay.push_back(index);
				}
			}
		};

		// Best where nothing is, and where none of what goes has a rift in it.
		for (const std::uint32_t turn : turns)
		{
			turnTo(turn);
			int rifts = inTheWay.empty() ? -1 : 0;

			for (const int index : inTheWay)
			{
				rifts += HasRift(chambers.at(index)) ? 1 : 0;
			}

			if (rifts < bestRifts)
			{
				best = turn;
				bestRifts = rifts;
			}
		}

		if (bestRifts > 0 && !force)
		{
			return false;
		}

		turnTo(best);

		for (const int index : inTheWay)
		{
			RemoveChamber(index);
		}

		return true;
	}

	// --- Parts ---

	void PortalEndless::Block(
		Chamber& chamber, PartKind kind, const glm::vec3& min, const glm::vec3& max, std::optional<std::uint32_t> material)
	{
		if (glm::any(glm::lessThan(max - min, glm::vec3(0.005f))))
		{
			return;
		}

		const Box box = ToWorld(chamber, min, max);
		chamber.Waiting.push_back({ kind, box.Min, box.Max });
		chamber.WaitingMaterials.push_back(material ? material : PaneMaterial(chamber, kind));
	}

	void PortalEndless::TurnedBlock(Chamber& chamber, PartKind kind, const glm::vec3& center, const glm::vec3& half,
		const glm::vec3& first, const glm::vec3& second)
	{
		// A box looks the same from both sides, so a mirrored chamber only needs its axes.
		const glm::vec3 x = glm::normalize(Along(chamber, first));
		const glm::vec3 y = glm::normalize(Along(chamber, second));
		const glm::vec3 middle = At(chamber, center);
		chamber.Waiting.push_back({ kind, middle - half, middle + half, glm::normalize(glm::quat_cast(glm::mat3(x, y, glm::cross(x, y)))) });
		chamber.WaitingMaterials.push_back(PaneMaterial(chamber, kind));
	}

	void PortalEndless::WayBlock(Chamber& chamber, PartKind kind, const glm::vec3& from, int way, const glm::vec3& min,
		const glm::vec3& max, std::optional<std::uint32_t> material)
	{
		const glm::vec3 along = Arena::Along(way);
		const glm::vec3 across = glm::abs(glm::vec3(along.z, 0.0f, along.x));
		const auto at = [&](const glm::vec3& v)
		{
			return from + along * v.x + glm::vec3(0.0f, v.y, 0.0f) + across * v.z;
		};
		const glm::vec3 a = at(min);
		const glm::vec3 b = at(max);
		Block(chamber, kind, glm::min(a, b), glm::max(a, b), material);
	}

	// --- Shells ---

	void PortalEndless::BuildChamber(Chamber& chamber)
	{
		const Arena& arena = chamber.Plan;
		const glm::vec3 entry = FromArena(chamber, arena.Middle(arena.Entry.Cell) + Arena::Along(arena.Entry.Way) * (CellSize * 0.5f));
		const glm::vec3 exit = FromArena(chamber, arena.Middle(arena.Exit.Cell) + Arena::Along(arena.Exit.Way) * (CellSize * 0.5f));

		BuildCells(chamber);
		BuildPassage(chamber, entry, arena.Entry.Way, Margin);
		BuildPassage(chamber, exit, arena.Exit.Way, glm::distance(exit, chamber.Exit));

		if (!chambers.contains(chamber.Index - 1))
		{
			WayBlock(chamber, PartKind::Stone, entry, arena.Entry.Way, { Margin, -1.0f, -DoorHalf - CorridorWall },
				{ Margin + CorridorWall, DoorHeight + CorridorWall, DoorHalf + CorridorWall });
		}

		const bool exitAcross = arena.Exit.Way >= 2;
		AddDoor(chamber, DoorKind::Entry, entry + Arena::Along(arena.Entry.Way) * (Row * 0.5f), true, 0u);
		AddDoor(chamber, DoorKind::Exit, exit + Arena::Along(arena.Exit.Way) * (Row * 0.5f), exitAcross, arena.ExitNeeds);
		const glm::vec3 across = Arena::Along(exitAcross ? 0 : 2);
		AddField(chamber, exit + Arena::Along(arena.Exit.Way) * FieldDepth, across, DoorHalf, DoorHeight);
		AddSign(chamber, exit - Arena::Along(arena.Exit.Way) * FrameOut + glm::vec3(0.0f, SignHeight, 0.0f), across,
			-Arena::Along(arena.Exit.Way), arena.ExitNeeds);

		for (std::size_t i = 0; i < arena.Windows.size(); ++i)
		{
			BuildRoom(chamber, FromArena(chamber, arena.Windows[i]), arena.WindowWays[i]);
		}

		BuildDevices(chamber);
		BuildJobs(chamber);
		BuildLights(chamber);
		BuildScenery(chamber);
		BuildTrails(chamber);

		// They are taken off the back.
		std::reverse(chamber.Waiting.begin(), chamber.Waiting.end());
		std::reverse(chamber.WaitingMaterials.begin(), chamber.WaitingMaterials.end());
	}

	void PortalEndless::BuildPassage(Chamber& chamber, const glm::vec3& foot, int way, float length)
	{
		constexpr float Outer = DoorHalf + CorridorWall;
		constexpr float Sill = 0.02f;
		const auto add = [&](PartKind kind, const glm::vec3& min, const glm::vec3& max, std::optional<std::uint32_t> material = std::nullopt)
		{
			WayBlock(chamber, kind, foot, way, min, max, material);
		};

		// A frame that covers where the wall ends, then the passage.
		for (const float side : { -1.0f, 1.0f })
		{
			const float a = side * FrameInside;
			const float b = side * FrameOutside;
			add(PartKind::Metal, { -FrameOut, 0.0f, std::min(a, b) }, { Row + 0.02f, FrameHeight, std::max(a, b) });
			const float c = side * DoorHalf;
			const float d = side * Outer;
			add(PartKind::Stone, { Row, 0.0f, std::min(c, d) }, { length, DoorHeight, std::max(c, d) });
			const float e = side * (DoorHalf - 0.03f);
			add(PartKind::Glow, { Row + 0.05f, 0.3f, std::min(c, e) }, { length, 0.36f, std::max(c, e) },
				Glow(LookOf(chamber.Plan.Style).Accent));
		}

		// Where the exit's lamps are.
		add(PartKind::Metal, { -FrameOut, FrameHeight, -FrameOutside }, { Row + 0.02f, FrameTop, FrameOutside });

		// The passage's floor is wider than the door, so it starts behind the walls. Between them
		// is a sill, a little higher than what it lies next to.
		add(PartKind::Metal, { -Sill, -1.0f, -DoorHalf }, { Row, Sill, DoorHalf });
		add(PartKind::Metal, { Row, -1.0f, -Outer }, { length, 0.0f, Outer });
		add(PartKind::Stone, { Row, DoorHeight, -Outer }, { length, DoorHeight + CorridorWall, Outer });
		add(PartKind::Glow, { Row + 0.1f, DoorHeight - 0.04f, -0.1f }, { length, DoorHeight, 0.1f });

		for (float at = 3.0f; at < length; at += 9.0f)
		{
			PlaceLight(chamber, Engine::LightKind::Point, foot + Arena::Along(way) * at + glm::vec3(0.0f, 3.2f, 0.0f), LampColor, 14.0f,
				8.0f, false);
		}
	}

	void PortalEndless::BuildCells(Chamber& chamber)
	{
		BuildFloors(chamber, false);

		for (int way = 0; way < 4; ++way)
		{
			BuildWalls(chamber, way);
		}

		BuildFloors(chamber, true);
	}

	void PortalEndless::BuildWalls(Chamber& chamber, int way)
	{
		const Arena& arena = chamber.Plan;
		const bool facesX = way < 2;
		const int lines = facesX ? arena.Width : arena.Depth;
		const int columns = facesX ? arena.Depth : arena.Width;
		const glm::ivec2 step = Arena::Ways[std::size_t(way)];
		const glm::ivec2 side = facesX ? glm::ivec2(0, 1) : glm::ivec2(1, 0);
		float low = 1000.0f;
		float high = -1000.0f;

		for (int z = 0; z < arena.Depth; ++z)
		{
			for (int x = 0; x < arena.Width; ++x)
			{
				if (arena.IsOpen({ x, z }))
				{
					low = std::min(low, float(BottomOf(arena, { x, z })));
					high = std::max(high, float(arena.At({ x, z }).Ceiling));
				}
			}
		}

		const int rows = static_cast<int>((high - low) / Row);

		for (int line = 0; line < lines; ++line)
		{
			std::vector<int> pieces(std::size_t(columns * rows), Nothing);
			const auto piece = [&](int column, int row) -> int&
			{
				return pieces[std::size_t(row * columns + column)];
			};

			for (int column = 0; column < columns; ++column)
			{
				const glm::ivec2 c = facesX ? glm::ivec2(line, column) : glm::ivec2(column, line);

				if (!arena.IsOpen(c))
				{
					continue;
				}

				const Arena::Cell& cell = arena.At(c);
				const glm::ivec2 behind = c + step;
				const bool door = (c == arena.Entry.Cell && way == arena.Entry.Way) || (c == arena.Exit.Cell && way == arena.Exit.Way);

				for (int row = 0; row < rows; ++row)
				{
					const float y = low + (float(row) + 0.5f) * Row;

					if (IsSolid(arena, c, y) || !IsSolid(arena, behind, y)
						|| (door && y > float(cell.Floor) && y < float(cell.Floor) + DoorHeight))
					{
						continue;
					}

					// The slab of the floor or ceiling there shows its side.
					if (arena.IsSlab(behind, y))
					{
						continue;
					}

					const int band = arena.BandOf(y);

					if (band >= 0 && band < 32 && (cell.Window[std::size_t(way)] >> band & 1u) != 0)
					{
						continue;
					}

					const bool white = band >= 0 && band < 32 && (cell.White[std::size_t(way)] >> band & 1u) != 0
						&& cell.Slant == Arena::None && y > float(arena.Water);
					int code = white ? White : Dark;

					// Where walls meet, only one of them has the corner, and where there is a
					// slab that has it (FindSpots knows this too).
					if (!facesX)
					{
						const bool first = !IsSolid(arena, behind - side, y);
						const bool last = !IsSolid(arena, behind + side, y);
						code |= first ? TrimFirst : IsSolid(arena, c - side, y) && !arena.IsSlab(behind - side, y) ? GrowFirst : 0;
						code |= last ? TrimLast : IsSolid(arena, c + side, y) && !arena.IsSlab(behind + side, y) ? GrowLast : 0;
					}

					piece(column, row) = code;
				}
			}

			// As wide as they get, but as tall as each column is: a rift that fits its white part
			// has to fit a piece (FindSpots).
			for (int row = 0; row < rows; ++row)
			{
				for (int column = 0; column < columns; ++column)
				{
					const int code = piece(column, row);

					if (code == Nothing)
					{
						continue;
					}

					int top = row + 1;

					while (top < rows && piece(column, top) == code)
					{
						++top;
					}

					int end = column + 1;

					while (end < columns && (piece(end - 1, row) & (TrimLast | GrowLast)) == 0)
					{
						const int next = piece(end, row);
						bool whole = (next & KindMask) == (code & KindMask) && (next & (TrimFirst | GrowFirst)) == 0
							&& (top == rows || piece(end, top) != next);

						for (int at = row; at < top && whole; ++at)
						{
							whole = piece(end, at) == next;
						}

						if (!whole)
						{
							break;
						}

						++end;
					}

					const int lastCode = piece(end - 1, row);

					for (int at = row; at < top; ++at)
					{
						for (int i = column; i < end; ++i)
						{
							piece(i, at) = Nothing;
						}
					}

					const float border = float(line + (step.x + step.y > 0 ? 1 : 0)) * CellSize;
					const float from = float(column) * CellSize + ((code & TrimFirst) != 0 ? Row : (code & GrowFirst) != 0 ? -Row : 0.0f);
					const float to = float(end) * CellSize - ((lastCode & TrimLast) != 0 ? Row : (lastCode & GrowLast) != 0 ? -Row : 0.0f);
					const float back = border + float(step.x + step.y) * Row;
					glm::vec3 min(std::min(border, back), low + float(row) * Row, from);
					glm::vec3 max(std::max(border, back), low + float(top) * Row, to);

					if (!facesX)
					{
						std::swap(min.x, min.z);
						std::swap(max.x, max.z);
					}

					Block(chamber, ToKind(code), FromArena(chamber, min), FromArena(chamber, max));
				}
			}
		}
	}

	void PortalEndless::BuildFloors(Chamber& chamber, bool ceilings)
	{
		const Arena& arena = chamber.Plan;
		std::set<int> levels;
		const auto levelOf = [&](const glm::ivec2& c)
		{
			return ceilings ? arena.At(c).Ceiling : BottomOf(arena, c);
		};

		for (int z = 0; z < arena.Depth; ++z)
		{
			for (int x = 0; x < arena.Width; ++x)
			{
				if (arena.IsOpen({ x, z }))
				{
					levels.insert(levelOf({ x, z }));
				}
			}
		}

		for (const int level : levels)
		{
			std::vector<int> cells(arena.Cells.size(), Nothing);
			const auto piece = [&](int x, int z) -> int&
			{
				return cells[std::size_t(z * arena.Width + x)];
			};

			for (int z = 0; z < arena.Depth; ++z)
			{
				for (int x = 0; x < arena.Width; ++x)
				{
					if (arena.IsOpen({ x, z }) && levelOf({ x, z }) == level)
					{
						const Arena::Cell& cell = arena.At({ x, z });
						const bool white = ceilings ? cell.WhiteCeiling
													: cell.WhiteFloor && !cell.Water && !cell.Taken && cell.Slant == Arena::None;
						piece(x, z) = white ? White : Dark;
					}
				}
			}

			for (int z = 0; z < arena.Depth; ++z)
			{
				for (int x = 0; x < arena.Width; ++x)
				{
					const int code = piece(x, z);

					if (code == Nothing)
					{
						continue;
					}

					int endX = x + 1;

					while (endX < arena.Width && piece(endX, z) == code)
					{
						++endX;
					}

					int endZ = z + 1;
					const auto isWhole = [&](int at)
					{
						for (int i = x; i < endX; ++i)
						{
							if (piece(i, at) != code)
							{
								return false;
							}
						}

						return true;
					};

					while (endZ < arena.Depth && isWhole(endZ))
					{
						++endZ;
					}

					for (int at = z; at < endZ; ++at)
					{
						for (int i = x; i < endX; ++i)
						{
							piece(i, at) = Nothing;
						}
					}

					const float bottom = float(level) - (ceilings ? 0.0f : Row);
					Block(chamber, ToKind(code), FromArena(chamber, { float(x) * CellSize, bottom, float(z) * CellSize }),
						FromArena(chamber, { float(endX) * CellSize, bottom + Row, float(endZ) * CellSize }));
				}
			}
		}
	}

} // namespace Game
