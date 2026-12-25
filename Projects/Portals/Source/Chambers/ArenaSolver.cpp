#include "Chambers/Arena.h"

#include "Engine/Math/Ray.h"

#include <algorithm>
#include <cmath>
#include <compare>
#include <iterator>
#include <map>
#include <utility>
#include <vector>

// What can be done in an arena, worked out from its cells with the player's own numbers.
// Only things with some room for error count.
namespace Portals
{

	namespace
	{

		constexpr float Gravity = 9.81f;
		constexpr float WalkSpeed = 5.2f;
		constexpr float JumpSpeed = 4.645f; // 1.1 m.
		constexpr float TopSpeed = 45.0f;
		constexpr float SlantExit = 4.5f; // The least out of a slanted rift.
		constexpr float Radius = 0.36f;
		constexpr float Height = 1.8f;
		constexpr float CubeHeight = 0.8f;
		constexpr float FeetBelow = 0.9f; // The middle of the body.
		constexpr float EyeHeight = 1.58f;
		constexpr float RiftHalfHeight = 1.28f; // With its margin.
		constexpr float SeeDistance = 95.0f;
		constexpr float LeastFacing = 0.2f; // Of a face, to aim at it: about 12 degrees.
		constexpr float LeastBounce = 12.5f;
		constexpr float MostBounce = 26.0f;
		constexpr float RunSpeed = 14.0f;
		constexpr float GelDrop = 12.5f; // How fast it is after it fell from its nozzle.
		constexpr float LeastDrop = 4.0f;
		constexpr float SafeShare = 0.07f;
		constexpr float RideReach = 2.4f; // How high over a floor a stream can be got into.

		bool IsInDuct(const Arena& arena, const Arena::Box& body)
		{
			return std::any_of(arena.Ducts.begin(), arena.Ducts.end(),
				[&](const Arena::Box& duct)
				{
					return duct.Meets(body);
				});
		}

		Arena::Flight FlyAs(const Arena& arena, glm::vec3 feet, glm::vec3 velocity, float tall)
		{
			constexpr float Dt = 1.0f / 40.0f;
			Arena::Flight flight;
			flight.End = feet;
			flight.Path.push_back(feet);

			const auto inDuct = [&](const glm::vec3& at)
			{
				return IsInDuct(arena, { at - glm::vec3(Radius, 0.0f, Radius), at + glm::vec3(Radius, tall, Radius) });
			};
			const auto blocked = [&](const glm::vec3& at)
			{
				if (inDuct(at))
				{
					return true;
				}

				for (const float x : { -Radius, Radius })
				{
					for (const float z : { -Radius, Radius })
					{
						const glm::vec3 corner = at + glm::vec3(x, 0.0f, z);
						const glm::ivec2 cell = Arena::CellOf(corner);

						if (!arena.IsOpen(cell) || arena.GroundAt(corner) > at.y + 0.02f
							|| float(arena.At(cell).Ceiling) < at.y + tall)
						{
							return true;
						}
					}
				}

				return false;
			};

			if (blocked(feet))
			{
				flight.Clean = false;
				return flight;
			}

			for (int step = 0; step < 400; ++step)
			{
				velocity.y -= Gravity * Dt;

				if (const float speed = glm::length(velocity); speed > TopSpeed)
				{
					velocity *= TopSpeed / speed;
				}

				for (const int axis : { 0, 2 })
				{
					glm::vec3 next = feet;
					next[axis] += velocity[axis] * Dt;

					if (blocked(next))
					{
						flight.Clean = flight.Clean && std::abs(velocity[axis]) < 0.5f;
						velocity[axis] = 0.0f;
					}
					else
					{
						feet = next;
					}
				}

				glm::vec3 next = feet;
				next.y += velocity.y * Dt;

				if (!blocked(next))
				{
					feet = next;
				}
				else if (velocity.y > 0.0f)
				{
					flight.Clean = false;
					velocity.y = 0.0f;
				}
				else if (inDuct(next))
				{
					// Nobody stays on top of a tube.
					flight.Clean = false;
					break;
				}
				else
				{
					// On the highest there is below it.
					float ground = -1.0e6f;

					for (const float x : { -Radius, 0.0f, Radius })
					{
						for (const float z : { -Radius, 0.0f, Radius })
						{
							const glm::vec3 corner = feet + glm::vec3(x, 0.0f, z);
							const glm::ivec2 cell = Arena::CellOf(corner);

							if (const float height = arena.GroundAt(corner); height > ground)
							{
								ground = height;
								flight.Region = arena.At(cell).Slant == Arena::None ? arena.RegionOf(cell) : Arena::None;
							}
						}
					}

					feet.y = ground;
					break;
				}

				if (step % 3 == 2)
				{
					flight.Path.push_back(feet);
				}
			}

			flight.End = feet;
			flight.Path.push_back(feet);
			return flight;
		}

		Arena::Flight FlySafelyAs(const Arena& arena, const glm::vec3& feet, const glm::vec3& velocity, float tall)
		{
			Arena::Flight flight = FlyAs(arena, feet, velocity, tall);

			for (const float share : { 1.0f - SafeShare, 1.0f + SafeShare })
			{
				if (flight.Region == Arena::None)
				{
					break;
				}

				const Arena::Flight other = FlyAs(arena, feet, velocity * share, tall);

				// Nobody steers a cube.
				if (other.Region != flight.Region || (tall < 1.0f && Arena::CellOf(other.End) != Arena::CellOf(flight.End)))
				{
					flight.Region = Arena::None;
				}
			}

			return flight;
		}

		float LengthOf(const std::vector<glm::vec3>& path)
		{
			return path.empty() ? 0.0f : glm::length(glm::vec2(path.back().x - path.front().x, path.back().z - path.front().z));
		}

		// Of each kind of move between two grounds only the longest flight, and how many spots do it.
		class EdgeList
		{

		  public:

			explicit EdgeList(std::vector<Arena::Edge>& edges)
				: edges(edges), first(edges.size())
			{
			}

			// `sure`: one spot is enough.
			void Add(int from, int to, Arena::Move kind, std::uint32_t needs = 0, std::vector<glm::vec3> path = {}, int spot = Arena::None,
				int device = Arena::None, bool sure = false)
			{
				if (from == Arena::None || to == Arena::None || from == to)
				{
					return;
				}

				const float length = LengthOf(path);
				const auto [found, added] = index.try_emplace(Key{ from, to, int(kind), device }, edges.size());

				if (added)
				{
					edges.push_back({ from, to, kind, needs, std::move(path), length, spot, device, sure ? ArenaLeastSpots : 1 });
					spots.push_back({ spot });
					return;
				}

				std::vector<int>& known = spots[found->second - first];

				if (int(known.size()) < ArenaLeastSpots && std::find(known.begin(), known.end(), spot) == known.end())
				{
					known.push_back(spot);
					edges[found->second].Ways = std::max(edges[found->second].Ways, int(known.size()));
				}

				if (sure)
				{
					edges[found->second].Ways = ArenaLeastSpots;
				}

				if (Arena::Edge& edge = edges[found->second]; length > edge.Length)
				{
					edge.Path = std::move(path);
					edge.Length = length;
					edge.Spot = spot;
				}
			}

		  private:

			struct Key
			{
				int From = 0;
				int To = 0;
				int Kind = 0;
				int Device = 0;

				auto operator<=>(const Key&) const = default;
			};

			std::vector<Arena::Edge>& edges;
			std::size_t first;
			std::map<Key, std::size_t> index;
			std::vector<std::vector<int>> spots; // By edge, from the first on.

		};

		// Still on a cell, on its way off it.
		glm::vec3 EdgeOf(const Arena& arena, const glm::ivec2& cell, int way)
		{
			return arena.Middle(cell) + Arena::Along(way) * (Arena::CellSize * 0.5f - Radius - 0.02f) + glm::vec3(0.0f, 0.03f, 0.0f);
		}

		// Off red gel, at this speed up.
		void Bounce(const Arena& arena, EdgeList& list, int from, const glm::vec3& feet, float up, Arena::Move kind, std::uint32_t needs,
			int spot, int device, int onlyWay = Arena::None)
		{
			for (int way = 0; way < 4; ++way)
			{
				if (onlyWay != Arena::None && way != onlyWay)
				{
					continue;
				}

				for (const float along : { 2.4f, 4.6f })
				{
					Arena::Flight flight = arena.FlySafely(feet, Arena::Along(way) * along + glm::vec3(0.0f, up, 0.0f));
					list.Add(from, flight.Region, kind, needs, std::move(flight.Path), spot, device);
				}
			}
		}

		// Where those a stream takes along can get off: `rider`, or whoever can get in on the
		// way if there is none. Returns where it ends.
		glm::vec3 Ride(const Arena& arena, EdgeList& list, int rider, const glm::vec3& start, const glm::vec3& along, Arena::Move kind,
			std::uint32_t needs, int spot, int device)
		{
			glm::vec3 at = start;
			std::vector<glm::vec3> path{ start };
			std::vector<int> riders;

			if (rider != Arena::None)
			{
				riders.push_back(rider);
			}

			for (int step = 0; step < 240; ++step)
			{
				const glm::vec3 next = at + along * 0.5f;

				// Those who ride it do not get through a tube.
				const glm::vec3 body(Radius, FeetBelow, Radius);

				if (!arena.IsAir(next) || IsInDuct(arena, { next - body, next + body }))
				{
					break;
				}

				at = next;
				path.push_back(at);

				if (step % 4 != 1)
				{
					continue;
				}

				const glm::ivec2 cell = Arena::CellOf(at);

				for (int side = -1; side < 4; ++side)
				{
					const glm::ivec2 beside = side < 0 ? cell : cell + Arena::Ways[std::size_t(side)];
					const int region = arena.RegionOf(beside);

					if (region == Arena::None)
					{
						continue;
					}

					const float above = at.y - float(arena.At(beside).Floor);

					if (above > 0.5f && above < 5.0f && float(arena.At(beside).Ceiling) > at.y + 1.0f)
					{
						for (const int from : riders)
						{
							list.Add(from, region, kind, needs, path, spot, device);
						}
					}

					if (rider == Arena::None && side < 0 && above > 0.0f && above < RideReach
						&& std::find(riders.begin(), riders.end(), region) == riders.end())
					{
						riders.push_back(region);
					}
				}
			}

			return at;
		}

		std::uint32_t Bit(Arena::Move move) { return 1u << std::uint32_t(move); }

	} // namespace

	float Arena::GroundAt(const glm::vec3& p) const
	{
		const glm::ivec2 c = CellOf(p);
		const Cell& cell = At(c);

		if (cell.Slant == None)
		{
			return float(cell.Floor);
		}

		const float along = glm::dot(p - Middle(c), Along(cell.Slant)) / CellSize + 0.5f;
		return float(cell.Floor) + SlantHeight * std::clamp(along, 0.0f, 1.0f);
	}

	std::array<glm::ivec2, 2> Arena::WallOf(const glm::ivec2& c, int way) const
	{
		const Cell& cell = At(c);
		const glm::ivec2 other = c + Ways[std::size_t(way)];

		if (!IsOpen(other))
		{
			return { glm::ivec2(cell.Floor, cell.Ceiling), glm::ivec2(cell.Ceiling, cell.Ceiling) };
		}

		const Cell& beside = At(other);
		return { glm::ivec2(cell.Floor, std::min(beside.Floor, cell.Ceiling)),
			glm::ivec2(std::max(beside.Ceiling, cell.Floor), cell.Ceiling) };
	}

	bool Arena::Sees(const glm::vec3& from, const glm::vec3& to) const
	{
		const glm::vec3 whole = to - from;
		const glm::ivec2 last = CellOf(to);
		glm::ivec2 cell = CellOf(from);
		float t = 0.0f;

		for (int step = 0; step < 4 * MaxSide; ++step)
		{
			if (!IsOpen(cell))
			{
				return false;
			}

			// Where it leaves the cell.
			float next = 1.0f;
			int axis = -1;

			for (int i = 0; i < 2; ++i)
			{
				const float speed = i == 0 ? whole.x : whole.z;

				if (std::abs(speed) > 1.0e-5f)
				{
					const float border = float(cell[i] + (speed > 0.0f ? 1 : 0)) * CellSize;

					if (const float at = (border - (i == 0 ? from.x : from.z)) / speed; at < next)
					{
						next = at;
						axis = i;
					}
				}
			}

			const Cell& here = At(cell);
			const float first = from.y + whole.y * t;
			const float second = from.y + whole.y * next;

			if (std::min(first, second) < float(here.Floor) || std::max(first, second) > float(here.Ceiling))
			{
				return false;
			}

			if (here.Slant != None)
			{
				for (const float share : { 0.02f, 0.35f, 0.65f, 0.98f })
				{
					const glm::vec3 p = from + whole * glm::mix(t, next, share);

					if (CellOf(p) == cell && p.y < GroundAt(p))
					{
						return false;
					}
				}
			}

			if (cell == last || axis < 0)
			{
				return true;
			}

			cell[axis] += (axis == 0 ? whole.x : whole.z) > 0.0f ? 1 : -1;
			t = next;
		}

		return false;
	}

	Arena::Flight Arena::Fly(glm::vec3 feet, glm::vec3 velocity) const { return FlyAs(*this, feet, velocity, Height); }

	Arena::Flight Arena::FlySafely(const glm::vec3& feet, const glm::vec3& velocity) const
	{
		return FlySafelyAs(*this, feet, velocity, Height);
	}

	glm::vec3 ArenaArc(const glm::vec3& from, const glm::vec3& to)
	{
		const float height = 2.0f + 0.12f * glm::length(glm::vec2(to.x - from.x, to.z - from.z));
		const float apex = std::max(from.y, to.y) + height;
		const float up = std::sqrt(2.0f * Gravity * (apex - from.y));
		const float time = up / Gravity + std::sqrt(2.0f * (apex - to.y) / Gravity);
		return { (to.x - from.x) / time, up, (to.z - from.z) / time };
	}

	Arena::Box ArenaDuct(const glm::vec3& from, const glm::vec3& to)
	{
		const glm::vec3 across = (glm::vec3(1.0f) - glm::abs(glm::normalize(to - from))) * (Arena::DuctRadius + Arena::DuctWall);
		return { glm::min(from, to) - across, glm::max(from, to) + across };
	}

	std::vector<Arena::Box> ArenaTube(const std::vector<glm::vec3>& path)
	{
		std::vector<Arena::Box> boxes;

		for (std::size_t i = 0; i + 1 < path.size(); ++i)
		{
			boxes.push_back(ArenaDuct(path[i], path[i + 1]));

			if (i > 0)
			{
				boxes.push_back({ path[i] - (Arena::DuctRadius + Arena::DuctWall), path[i] + (Arena::DuctRadius + Arena::DuctWall) });
			}
		}

		return boxes;
	}

	void DarkenBeside(Arena& arena, const std::vector<Arena::Box>& tube)
	{
		constexpr float Room = 1.5f;

		for (const Arena::Box& box : tube)
		{
			const glm::ivec2 first = Arena::CellOf(box.Min);
			const glm::ivec2 last = Arena::CellOf(box.Max);

			for (int z = first.y; z <= last.y; ++z)
			{
				for (int x = first.x; x <= last.x; ++x)
				{
					const glm::ivec2 c(x, z);

					if (!arena.IsOpen(c))
					{
						continue;
					}

					Arena::Cell& cell = arena.At(c);
					const glm::vec3 low = arena.Middle(c) - Arena::CellSize * 0.5f;
					const glm::vec3 high = arena.Middle(c) + Arena::CellSize * 0.5f;
					cell.WhiteFloor = cell.WhiteFloor && box.Min.y - float(cell.Floor) > Room;
					cell.WhiteCeiling = cell.WhiteCeiling && float(cell.Ceiling) - box.Max.y > Room;
					const std::array<float, 4> gaps{ high.x - box.Max.x, box.Min.x - low.x, high.z - box.Max.z, box.Min.z - low.z };

					for (std::size_t way = 0; way < gaps.size(); ++way)
					{
						const int top = std::min(arena.BandOf(box.Max.y - 0.01f), 31);

						for (int band = std::max(arena.BandOf(box.Min.y + 0.01f), 0); band <= top && gaps[way] < Room; ++band)
						{
							cell.White[way] &= ~(1u << band);
						}
					}
				}
			}
		}
	}

	void FindRegions(Arena& arena)
	{
		arena.Regions.clear();

		for (Arena::Cell& cell : arena.Cells)
		{
			cell.Region = Arena::None;
		}

		const auto isFree = [&](const glm::ivec2& c)
		{
			return arena.IsGround(c) && arena.At(c).Slant == Arena::None && arena.At(c).Region == Arena::None;
		};

		for (int z = 0; z < arena.Depth; ++z)
		{
			for (int x = 0; x < arena.Width; ++x)
			{
				const glm::ivec2 first(x, z);

				if (!isFree(first))
				{
					continue;
				}

				const int index = static_cast<int>(arena.Regions.size());
				Arena::Region region;
				region.Floor = arena.At(first).Floor;
				region.Cells.push_back(first);
				arena.At(first).Region = index;

				for (std::size_t i = 0; i < region.Cells.size(); ++i)
				{
					const glm::ivec2 at = region.Cells[i];
					region.Middle += arena.Middle(at);

					for (const glm::ivec2& way : Arena::Ways)
					{
						const glm::ivec2 next = at + way;

						if (!isFree(next))
						{
							continue;
						}

						// A metre can be jumped up.
						const Arena::Cell& a = arena.At(at);
						const Arena::Cell& b = arena.At(next);

						if (std::abs(a.Floor - b.Floor) <= 1 && std::min(a.Ceiling, b.Ceiling) > std::max(a.Floor, b.Floor) + 2)
						{
							arena.At(next).Region = index;
							region.Cells.push_back(next);
						}
					}
				}

				region.Middle /= float(region.Cells.size());
				arena.Regions.push_back(std::move(region));
			}
		}
	}

	// Which of its two sides a wall along X ends at or goes on past, at that height. The walls
	// along Z are whole there (PortalEndless::BuildWalls).
	static int CornersOf(const Arena& arena, const glm::ivec2& c, int way, float y)
	{
		if (way < 2)
		{
			return 0;
		}

		const auto isSolid = [&](const glm::ivec2& other)
		{
			return !arena.IsOpen(other) || y > float(arena.At(other).Ceiling)
				|| y < float(arena.At(other).Floor - (arena.At(other).Water ? Arena::WaterDepth : 0));
		};
		const glm::ivec2 behind = c + Arena::Ways[std::size_t(way)];
		int corners = 0;

		for (const int side : { -1, 1 })
		{
			const glm::ivec2 aside(side, 0);
			corners = corners * 3
				+ (!isSolid(behind + aside) ? 1 : isSolid(c + aside) && !arena.IsSlab(behind + aside, y) ? 2 : 0);
		}

		return corners;
	}

	void FindSpots(Arena& arena)
	{
		arena.Spots.clear();

		for (int z = 0; z < arena.Depth; ++z)
		{
			for (int x = 0; x < arena.Width; ++x)
			{
				const glm::ivec2 c(x, z);

				if (!arena.IsOpen(c))
				{
					continue;
				}

				const Arena::Cell& cell = arena.At(c);
				const glm::vec3 middle = arena.Middle(c);

				if (cell.Slant != Arena::None)
				{
					arena.Spots.push_back({ c, Arena::None, 0, cell.Slant, middle + glm::vec3(0.0f, Arena::SlantHeight * 0.5f, 0.0f),
						Arena::SlantNormal(cell.Slant) });
				}
				else if (cell.WhiteFloor && !cell.Water && !cell.Taken)
				{
					arena.Spots.push_back({ c, Arena::None, 0, Arena::None, middle, { 0.0f, 1.0f, 0.0f } });
				}

				if (cell.WhiteCeiling)
				{
					arena.Spots.push_back(
						{ c, Arena::None, 0, Arena::None, { middle.x, float(cell.Ceiling), middle.z }, { 0.0f, -1.0f, 0.0f } });
				}

				for (int way = 0; way < 4; ++way)
				{
					// A slanted panel is in front of this one.
					if (cell.Slant != Arena::None)
					{
						break;
					}

					const std::uint32_t white = cell.White[std::size_t(way)];

					const std::array<glm::ivec2, 2> spans = arena.WallOf(c, way);
					const bool hasSlabs = arena.IsOpen(c + Arena::Ways[std::size_t(way)]);

					for (std::size_t span = 0; span < spans.size(); ++span)
					{
						const float top = float(spans[span].y) - (hasSlabs && span == 0 ? Arena::SlabHeight : 0.0f);
						float low = float(spans[span].x) + (hasSlabs && span == 1 ? Arena::SlabHeight : 0.0f);

						while (low < top)
						{
							// As far up as it stays white.
							const int band = arena.BandOf(low + 0.01f);

							if (band < 0 || band >= 32 || (white >> band & 1u) == 0)
							{
								low = float(arena.Base + (band + 1) * Arena::BandHeight);
								continue;
							}

							int end = band;

							while (end < 31 && (white >> (end + 1) & 1u) != 0 && float(arena.Base + (end + 1) * Arena::BandHeight) < top)
							{
								++end;
							}

							const float high = std::min(float(arena.Base + (end + 1) * Arena::BandHeight), top);

							for (float from = low; from < high - 0.01f;)
							{
								// It is in pieces where its corners change.
								constexpr float Step = 0.5f;
								const int corners = CornersOf(arena, c, way, from + Step * 0.5f);
								float to = from + Step;

								while (to < high - 0.01f && CornersOf(arena, c, way, to + Step * 0.5f) == corners)
								{
									to += Step;
								}

								for (float y = from + RiftHalfHeight; y <= to - RiftHalfHeight + 0.01f; y += float(Arena::BandHeight))
								{
									glm::vec3 position = middle + Arena::Along(way) * (Arena::CellSize * 0.5f);
									position.y = y;
									arena.Spots.push_back({ c, way, arena.BandOf(y), Arena::None, position, -Arena::Along(way) });
								}

								from = to;
							}

							low = high;
						}
					}
				}
			}
		}
	}

	// Bridges, walkways, platforms and tubes: a rift shot may hit them, or there is no looking past.
	static bool IsHidden(const Arena& arena, const glm::vec3& from, const glm::vec3& to)
	{
		const Engine::Ray ray{ from, to - from };
		return std::any_of(arena.Ducts.begin(), arena.Ducts.end(),
			[&](const Arena::Box& box)
			{
				const auto hit = Engine::RayQueries::Aabb(ray, box.Min, box.Max);
				return hit && hit->T < 1.0f;
			});
	}

	std::vector<char> FindSeen(const Arena& arena, int region)
	{
		const Arena::Region& ground = arena.Regions[std::size_t(region)];
		const std::size_t stride = std::max<std::size_t>(ground.Cells.size() / 10, 1);
		std::vector<char> seen(arena.Spots.size(), 0);

		for (std::size_t i = 0; i < ground.Cells.size(); i += stride)
		{
			const glm::vec3 eye = arena.Middle(ground.Cells[i]) + glm::vec3(0.0f, EyeHeight, 0.0f);

			for (std::size_t s = 0; s < seen.size(); ++s)
			{
				const Arena::Spot& spot = arena.Spots[s];
				const glm::vec3 to = eye - spot.Position;
				const float facing = glm::dot(to, spot.Normal);

				if (seen[s] == 0 && facing > 0.4f && facing > LeastFacing * glm::length(to)
					&& glm::dot(to, to) < SeeDistance * SeeDistance && arena.Sees(eye, spot.Position + spot.Normal * 0.1f)
					&& !IsHidden(arena, eye, spot.Position + spot.Normal * 0.1f))
				{
					seen[s] = 1;
				}
			}
		}

		return seen;
	}

	std::vector<ArenaDrop> FindDrops(const Arena& arena, int region)
	{
		std::vector<ArenaDrop> drops;

		for (const glm::ivec2& cell : arena.Regions[std::size_t(region)].Cells)
		{
			for (const glm::ivec2& way : Arena::Ways)
			{
				const glm::ivec2 below = cell + way;

				if (!arena.IsGround(below))
				{
					continue;
				}

				const Arena::Cell& target = arena.At(below);
				const float height = float(arena.At(cell).Floor - target.Floor);

				if (target.WhiteFloor && !target.Taken && target.Slant == Arena::None && height >= LeastDrop
					&& target.Ceiling > arena.At(cell).Floor + 2
					&& std::none_of(drops.begin(), drops.end(),
						[&](const ArenaDrop& drop)
						{
							return drop.Height == height;
						}))
				{
					drops.push_back({ below, height });
				}
			}
		}

		return drops;
	}

	Arena::Flight LeaveSpot(const Arena& arena, const Arena::Spot& spot, float speed, bool cube)
	{
		const float tall = cube ? CubeHeight : Height;
		glm::vec3 feet = spot.Position + spot.Normal * (Radius + 0.1f);

		if (spot.Normal.y < -0.9f)
		{
			feet.y = spot.Position.y - tall - 0.1f;
		}
		else if (spot.Normal.y > 0.9f)
		{
			feet.y = spot.Position.y + 0.05f;
		}
		else if (spot.Slant != Arena::None)
		{
			feet = spot.Position + spot.Normal * 0.8f;
		}
		else
		{
			feet.y -= tall * 0.5f;
		}

		return FlySafelyAs(arena, feet, spot.Normal * speed, tall);
	}

	void FindDeviceMoves(const Arena& arena, int device, std::vector<Arena::Edge>& edges)
	{
		using Kind = Arena::DeviceKind;
		using Move = Arena::Move;
		const Arena::Device& thing = arena.Devices[std::size_t(device)];
		const int region = arena.RegionOf(thing.Cell);
		const std::uint32_t needs = thing.Needs;
		const glm::vec3 lifted(0.0f, 0.05f, 0.0f);
		EdgeList list(edges);

		switch (thing.Kind)
		{
		case Kind::Pad:
		{
			Arena::Flight flight = arena.FlySafely(thing.From + lifted, ArenaArc(thing.From, thing.To));
			list.Add(region, flight.Region, Move::Pad, needs, std::move(flight.Path), Arena::None, device);
			break;
		}
		case Kind::RedPool:
		{
			Bounce(arena, list, region, thing.From + lifted, LeastBounce, Move::Bounce, needs, Arena::None, device);

			// Onto it from above: as high again, and on.
			for (int way = 0; way < 4; ++way)
			{
				const glm::ivec2 above = Arena::CellOf(thing.From) - Arena::Ways[std::size_t(way)];

				if (!arena.IsGround(above))
				{
					continue;
				}

				const float fall = float(arena.At(above).Floor) - thing.From.y;

				if (fall >= LeastDrop && float(arena.At(thing.Cell).Ceiling) > thing.From.y + fall + 2.0f)
				{
					const float up = std::clamp(std::sqrt(2.0f * Gravity * fall), LeastBounce, MostBounce);
					Bounce(arena, list, arena.RegionOf(above), thing.From + lifted, up, Move::Bounce, needs, Arena::None, device, way);
				}
			}
			break;
		}
		case Kind::GreenRun:
		{
			const glm::vec3 along = glm::normalize(thing.To - thing.From);
			Arena::Flight flight =
				arena.FlySafely(thing.To - along * 0.4f + lifted, along * RunSpeed + glm::vec3(0.0f, JumpSpeed, 0.0f));
			list.Add(region, flight.Region, Move::Run, needs, std::move(flight.Path), Arena::None, device);
			break;
		}
		case Kind::LeapRun:
		{
			// A jump onto the red, with all of that speed.
			const glm::vec3 along = Arena::Along(thing.Way);
			Arena::Flight flight =
				arena.FlySafely(arena.Middle(thing.EndCell) + lifted, along * RunSpeed + glm::vec3(0.0f, LeastBounce, 0.0f));
			list.Add(region, flight.Region, Move::Leap, needs, std::move(flight.Path), Arena::None, device);
			break;
		}
		case Kind::GelSource:
		{
			// Through a rift under it, onto the same ground, and up from there.
			if (thing.Green || region == Arena::None || !arena.At(thing.Cell).WhiteFloor)
			{
				break;
			}

			const std::vector<char> seen = FindSeen(arena, region);
			std::vector<glm::ivec2> done;

			for (std::size_t s = 0; s < seen.size(); ++s)
			{
				const Arena::Spot& spot = arena.Spots[s];

				if (seen[s] == 0 || spot.Cell == thing.Cell || spot.Normal.y > 0.5f)
				{
					continue;
				}

				const Arena::Flight blob = LeaveSpot(arena, spot, GelDrop, true);
				const glm::ivec2 cell = Arena::CellOf(blob.End);

				if (blob.Region == region && cell != thing.Cell && std::find(done.begin(), done.end(), cell) == done.end())
				{
					done.push_back(cell);
					Bounce(arena, list, region, arena.Middle(cell) + lifted, LeastBounce, Move::Paint, needs, int(s), device);
				}
			}
			break;
		}
		case Kind::Stream:
		{
			const glm::vec3 along = Arena::Along(thing.Way);
			const glm::vec3 end = Ride(arena, list, Arena::None, thing.From, along, Move::Stream, needs, Arena::None, device);

			// On through rifts, where it ends on white.
			const glm::ivec2 last = Arena::CellOf(end);
			const auto isEnd = [&](const Arena::Spot& spot)
			{
				return spot.Cell == last && spot.Way == thing.Way && std::abs(spot.Position.y - end.y) < 2.2f;
			};

			if (std::none_of(arena.Spots.begin(), arena.Spots.end(), isEnd))
			{
				break;
			}

			std::vector<int> riders;

			for (float t = 1.0f; t < glm::distance(thing.From, end); t += 2.0f)
			{
				const glm::vec3 at = thing.From + along * t;
				const glm::ivec2 cell = Arena::CellOf(at);

				if (const int rider = arena.RegionOf(cell); rider != Arena::None && at.y - float(arena.At(cell).Floor) < RideReach
					&& std::find(riders.begin(), riders.end(), rider) == riders.end())
				{
					riders.push_back(rider);
				}
			}

			for (const int rider : riders)
			{
				const std::vector<char> seen = FindSeen(arena, rider);
				bool seesEnd = false;

				for (std::size_t s = 0; s < seen.size(); ++s)
				{
					seesEnd = seesEnd || (seen[s] != 0 && isEnd(arena.Spots[s]));
				}

				for (std::size_t s = 0; seesEnd && s < seen.size(); ++s)
				{
					if (const Arena::Spot& spot = arena.Spots[s]; seen[s] != 0 && !isEnd(spot))
					{
						Ride(arena, list, rider, spot.Position + spot.Normal * 0.6f, spot.Normal, Move::TurnedStream, needs, int(s), device);
					}
				}
			}
			break;
		}
		case Kind::Bridge:
		case Kind::Platform:
		case Kind::Walkway:
		{
			const int to = arena.RegionOf(thing.EndCell);
			const Move move = thing.Kind == Kind::Bridge ? Move::Bridge
				: thing.Kind == Kind::Platform			 ? Move::Platform
														 : Move::Walkway;
			list.Add(region, to, move, needs, {}, Arena::None, device);
			list.Add(to, region, move, needs, {}, Arena::None, device);
			break;
		}
		case Kind::Updraft:
			for (const glm::ivec2& way : Arena::Ways)
			{
				const glm::ivec2 cell = thing.Cell + way;

				if (const int to = arena.RegionOf(cell); to != Arena::None)
				{
					const int floor = arena.At(cell).Floor;

					if (float(floor) > thing.From.y + 1.0f && float(floor) < thing.To.y - 0.8f
						&& arena.At(thing.Cell).Ceiling > floor + 2 && arena.At(cell).Ceiling > floor + 2)
					{
						list.Add(region, to, Move::Updraft, needs, {}, Arena::None, device);
					}
				}
			}
			break;
		case Kind::Vent:
		{
			Arena::Flight flight = arena.FlySafely(thing.Outlet() - glm::vec3(0.0f, FeetBelow, 0.0f), thing.Velocity);
			list.Add(region, flight.Region, Move::Vent, needs, std::move(flight.Path), Arena::None, device);
			break;
		}
		case Kind::Slant:
			break;
		}

		std::erase_if(edges,
			[device](const Arena::Edge& edge)
			{
				return edge.Device == device && edge.Kind == Move::TurnedStream && edge.Ways < 2;
			});
	}

	void FindMoves(Arena& arena)
	{
		using Move = Arena::Move;
		using JobKind = Arena::JobKind;
		arena.Edges.clear();

		for (Arena::Job& job : arena.Jobs)
		{
			job.ThrowFrom.clear();
		}

		EdgeList list(arena.Edges);
		std::map<std::pair<std::size_t, int>, Arena::Flight> flights; // By spot, and speed in tenths.
		const auto leave = [&](std::size_t spot, float speed) -> const Arena::Flight&
		{
			const auto [found, added] = flights.try_emplace({ spot, int(std::lround(speed * 10.0f)) });

			if (added)
			{
				const Arena::Spot& at = arena.Spots[spot];
				Arena::Flight& flight = found->second;
				flight = LeaveSpot(arena, at, speed);

				// Nobody places a rift right there. It stays above the floor all the same.
				const float lowest = std::min(float(arena.At(at.Cell).Floor) + RiftHalfHeight, at.Position.y);

				for (const float off : { -0.5f, 0.5f })
				{
					if (at.Way != Arena::None && flight.Region != Arena::None)
					{
						Arena::Spot moved = at;
						moved.Position += glm::vec3(at.Normal.z, 0.0f, -at.Normal.x) * off;
						moved.Position.y = std::max(moved.Position.y + off, lowest);

						if (LeaveSpot(arena, moved, speed).Region != flight.Region)
						{
							flight.Region = Arena::None;
						}
					}
				}
			}

			return found->second;
		};
		const bool throws = std::any_of(arena.Jobs.begin(), arena.Jobs.end(),
			[](const Arena::Job& job)
			{
				return job.Kind == JobKind::Basket;
			});

		for (int region = 0; region < int(arena.Regions.size()); ++region)
		{
			// Off its edges, and over gaps that a jump is enough for.
			for (const glm::ivec2& cell : arena.Regions[std::size_t(region)].Cells)
			{
				for (int way = 0; way < 4; ++way)
				{
					const glm::ivec2 next = cell + Arena::Ways[std::size_t(way)];

					if (!arena.IsOpen(next) || arena.RegionOf(next) == region || arena.At(next).Floor > arena.At(cell).Floor + 1)
					{
						continue;
					}

					const glm::vec3 edge = EdgeOf(arena, cell, way);
					list.Add(region, arena.Fly(edge, Arena::Along(way) * 3.0f).Region, Move::Walk);
					list.Add(region, arena.FlySafely(edge, Arena::Along(way) * WalkSpeed + glm::vec3(0.0f, JumpSpeed, 0.0f)).Region,
						Move::Walk);
				}
			}

			const std::vector<char> seen = FindSeen(arena, region);
			bool walksIn = false; // There is somewhere to walk into a rift.

			for (std::size_t s = 0; s < seen.size(); ++s)
			{
				const Arena::Spot& spot = arena.Spots[s];
				walksIn = walksIn
					|| (seen[s] != 0 && arena.RegionOf(spot.Cell) == region
						&& (spot.Normal.y > 0.9f
							|| (spot.Way != Arena::None
								&& spot.Position.y - float(arena.At(spot.Cell).Floor) < RiftHalfHeight + 0.1f)));
			}

			for (std::size_t s = 0; walksIn && s < seen.size(); ++s)
			{
				if (seen[s] == 0)
				{
					continue;
				}

				if (arena.Spots[s].Normal.y > 0.9f)
				{
					list.Add(region, arena.RegionOf(arena.Spots[s].Cell), Move::Hop, 0, {}, int(s), Arena::None, true);
					continue;
				}

				for (const float speed : { arena.Spots[s].Slant != Arena::None ? SlantExit : 2.5f, WalkSpeed })
				{
					list.Add(region, leave(s, speed).Region, Move::Hop, 0, {}, int(s));
				}
			}

			for (const ArenaDrop& drop : FindDrops(arena, region))
			{
				const float speed = std::min(std::sqrt(2.0f * Gravity * (drop.Height + ArenaFallsOn)), TopSpeed);
				std::vector<int> hits(arena.Jobs.size(), 0);

				for (std::size_t s = 0; s < seen.size(); ++s)
				{
					const Arena::Spot& spot = arena.Spots[s];

					if (seen[s] == 0 || spot.Cell == drop.Cell || spot.Normal.y < -0.9f)
					{
						continue;
					}

					if (spot.Normal.y > 0.9f)
					{
						for (int way = 0; way < 4; ++way)
						{
							Arena::Flight flight = arena.FlySafely(spot.Position + glm::vec3(0.0f, 0.05f, 0.0f),
								Arena::Along(way) * 2.2f + glm::vec3(0.0f, speed, 0.0f));
							list.Add(region, flight.Region, Move::Fling, 0, std::move(flight.Path), int(s));
						}

						continue;
					}

					const Arena::Flight& flight = leave(s, speed);
					list.Add(
						region, flight.Region, spot.Slant != Arena::None ? Move::SlantFling : Move::Fling, 0, flight.Path, int(s));

					if (!throws)
					{
						continue;
					}

					const Arena::Flight cube = LeaveSpot(arena, spot, speed, true);

					for (std::size_t j = 0; j < arena.Jobs.size(); ++j)
					{
						Arena::Job& job = arena.Jobs[j];

						if (job.Kind == JobKind::Basket && cube.Region != Arena::None && Arena::CellOf(cube.End) == job.Cell
							&& ++hits[j] >= 2 && (job.ThrowFrom.empty() || job.ThrowFrom.back() != region))
						{
							job.ThrowFrom.push_back(region);
						}
					}
				}
			}
		}

		std::erase_if(arena.Edges,
			[](const Arena::Edge& edge)
			{
				return (edge.Kind == Move::Fling && edge.Ways < ArenaLeastSpots)
					|| (edge.Kind == Move::Hop && edge.Ways < ArenaLeastHops);
			});

		for (std::size_t i = 0; i < arena.Devices.size(); ++i)
		{
			FindDeviceMoves(arena, int(i), arena.Edges);
		}

		CheckRays(arena);
	}

	void CheckRays(Arena& arena)
	{
		for (Arena::Job& job : arena.Jobs)
		{
			if (job.Kind != Arena::JobKind::Ray)
			{
				continue;
			}

			const std::vector<char> seen = FindSeen(arena, job.Region);
			job.Works = std::all_of(job.Turns.begin(), job.Turns.end(),
				[&](const glm::vec3& turn)
				{
					for (std::size_t i = 0; i < seen.size(); ++i)
					{
						if (seen[i] != 0 && glm::distance(arena.Spots[i].Position, turn) < 0.1f)
						{
							return true;
						}
					}

					return false;
				});
		}
	}

	ArenaResult SolveArena(const Arena& arena, std::uint32_t without)
	{
		using Move = Arena::Move;
		using JobKind = Arena::JobKind;
		const std::uint32_t rifts =
			Bit(Move::Hop) | Bit(Move::Fling) | Bit(Move::SlantFling) | Bit(Move::Paint) | Bit(Move::TurnedStream);
		const std::uint32_t carries = Bit(Move::Walk) | Bit(Move::Hop) | Bit(Move::Stream) | Bit(Move::Bridge) | Bit(Move::Platform)
			| Bit(Move::Walkway) | Bit(Move::Updraft);
		const int start = arena.RegionOf(arena.Entry.Cell);
		const int goal = arena.RegionOf(arena.Exit.Cell);
		ArenaResult result;

		if (start == Arena::None || goal == Arena::None)
		{
			return result;
		}

		std::vector<int> cameBy(arena.Regions.size(), Arena::None);
		std::vector<char> reached(arena.Regions.size(), 0);
		std::vector<char> cubes(arena.Regions.size(), 0);
		std::uint32_t threw = 0;
		reached[std::size_t(start)] = 1;
		result.Reached.push_back(start);

		const auto usable = [&](const Arena::Edge& edge)
		{
			return (without & Bit(edge.Kind)) == 0 && (edge.Needs & ~result.Signals) == 0;
		};
		const auto isThere = [&](int region)
		{
			return region != Arena::None && reached[std::size_t(region)] != 0;
		};
		const auto hasCube = [&](int region)
		{
			return region != Arena::None && cubes[std::size_t(region)] != 0;
		};

		for (bool changed = true; changed;)
		{
			changed = false;

			for (std::size_t i = 0; i < result.Reached.size(); ++i)
			{
				for (std::size_t e = 0; e < arena.Edges.size(); ++e)
				{
					const Arena::Edge& edge = arena.Edges[e];

					if (edge.From == result.Reached[i] && reached[std::size_t(edge.To)] == 0 && usable(edge))
					{
						reached[std::size_t(edge.To)] = 1;
						cameBy[std::size_t(edge.To)] = int(e);
						result.Reached.push_back(edge.To);
						changed = true;
					}
				}
			}

			// Where cubes can be taken along.
			for (const glm::ivec2& dispenser : arena.Dispensers)
			{
				if (const int region = arena.RegionOf(dispenser); isThere(region))
				{
					cubes[std::size_t(region)] = 1;
				}
			}

			for (bool more = true; more;)
			{
				more = false;

				for (const Arena::Edge& edge : arena.Edges)
				{
					if (hasCube(edge.From) && !hasCube(edge.To) && isThere(edge.From) && (carries & Bit(edge.Kind)) != 0 && usable(edge))
					{
						cubes[std::size_t(edge.To)] = 1;
						more = true;
					}
				}
			}

			for (std::size_t j = 0; j < arena.Jobs.size(); ++j)
			{
				if ((result.Signals >> j & 1u) != 0)
				{
					continue;
				}

				const Arena::Job& job = arena.Jobs[j];
				bool done = false;

				switch (job.Kind)
				{
				case JobKind::Button:
					done = isThere(job.Region);
					break;
				case JobKind::Plate:
					done = isThere(job.Region) && hasCube(job.Region);
					break;
				case JobKind::Basket:
					done = isThere(job.Region) && hasCube(job.Region);

					if (!done && (without & Bit(Move::Fling)) == 0 && std::any_of(job.ThrowFrom.begin(), job.ThrowFrom.end(), hasCube))
					{
						done = true;
						threw |= 1u << j;
					}
					break;
				case JobKind::Ray:
					done = job.Works && (without & rifts) != rifts && std::any_of(job.Regions.begin(), job.Regions.end(), isThere);
					break;
				case JobKind::Sentries:
					done = !job.Regions.empty() && std::all_of(job.Regions.begin(), job.Regions.end(), isThere);
					break;
				default:
					break;
				}

				if (done)
				{
					result.Signals |= 1u << j;
					changed = true;
				}
			}
		}

		result.Solvable = reached[std::size_t(goal)] != 0 && (arena.ExitNeeds & ~result.Signals) == 0;

		// What one way of doing all of it takes.
		std::vector<char> counted(arena.Edges.size(), 0);
		const auto use = [&](int edge)
		{
			if (edge != Arena::None && counted[std::size_t(edge)] == 0)
			{
				counted[std::size_t(edge)] = 1;
				++result.Steps;
				result.Used |= Bit(arena.Edges[std::size_t(edge)].Kind);
			}
		};
		const auto trace = [&](int region)
		{
			while (region != Arena::None && cameBy[std::size_t(region)] != Arena::None)
			{
				const int edge = cameBy[std::size_t(region)];
				use(edge);
				region = arena.Edges[std::size_t(edge)].From;
			}
		};
		trace(goal);

		for (std::size_t j = 0; j < arena.Jobs.size(); ++j)
		{
			if ((result.Signals >> j & 1u) == 0)
			{
				continue;
			}

			const Arena::Job& job = arena.Jobs[j];
			++result.Steps;

			if ((threw >> j & 1u) != 0)
			{
				++result.Steps;
				result.Used |= Bit(Move::Fling);
			}
			else if (job.Kind == JobKind::Sentries)
			{
				for (const int region : job.Regions)
				{
					trace(region);
				}
			}
			else if (job.Kind != JobKind::Ray)
			{
				trace(job.Region);
			}
		}

		// Back to the start, or into the water, which leads there. Only by what always works.
		std::vector<char> back(arena.Regions.size(), 0);
		back[std::size_t(start)] = 1;

		for (std::size_t r = 0; r < arena.Regions.size(); ++r)
		{
			for (const glm::ivec2& cell : arena.Regions[r].Cells)
			{
				for (const glm::ivec2& way : Arena::Ways)
				{
					const glm::ivec2 next = cell + way;

					if (arena.IsOpen(next) && arena.At(next).Water && arena.At(next).Ceiling > arena.At(cell).Floor + 2)
					{
						back[r] = 1;
					}
				}
			}
		}

		for (bool changed = true; changed;)
		{
			changed = false;

			for (const Arena::Edge& edge : arena.Edges)
			{
				if (edge.Needs == 0 && back[std::size_t(edge.From)] == 0 && back[std::size_t(edge.To)] != 0)
				{
					back[std::size_t(edge.From)] = 1;
					changed = true;
				}
			}
		}

		std::copy_if(result.Reached.begin(), result.Reached.end(), std::back_inserter(result.Stuck),
			[&](int region)
			{
				return back[std::size_t(region)] == 0;
			});
		result.NeverStuck = result.Stuck.empty();
		return result;
	}

	float HowDifferent(const Arena::Traits& a, const Arena::Traits& b)
	{
		float plan = 0.0f;

		for (std::size_t i = 0; i < a.Plan.size(); ++i)
		{
			plan += std::min(std::abs(a.Plan[i] - b.Plan[i]), 1.0f);
		}

		const auto distance = [](const auto& one, const auto& other)
		{
			float sum = 0.0f;

			for (std::size_t i = 0; i < one.size(); ++i)
			{
				sum += std::abs(one[i] - other[i]);
			}

			return sum;
		};

		return 2.0f * plan / float(a.Plan.size()) + 0.35f * distance(a.Sizes, b.Sizes) + 0.5f * distance(a.Moves, b.Moves)
			+ 0.35f * distance(a.Jobs, b.Jobs) + (a.Form == b.Form ? 0.0f : 0.5f) + (a.Style == b.Style ? 0.0f : 0.25f);
	}

} // namespace Portals
