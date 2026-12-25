#include "Chambers/Arena.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <functional>
#include <iterator>
#include <numeric>
#include <thread>
#include <tuple>
#include <utility>

namespace Portals
{

	namespace
	{

		using Move = Arena::Move;
		using Kind = Arena::DeviceKind;
		using JobKind = Arena::JobKind;

		constexpr std::uint32_t Bit(Move move) { return 1u << std::uint32_t(move); }

		constexpr std::uint32_t RiftMoves =
			Bit(Move::Hop) | Bit(Move::Fling) | Bit(Move::SlantFling) | Bit(Move::Paint) | Bit(Move::TurnedStream);
		constexpr std::uint32_t FlingMoves = Bit(Move::Fling) | Bit(Move::SlantFling);
		constexpr std::uint32_t PhysicsMoves = FlingMoves | Bit(Move::Pad) | Bit(Move::Bounce) | Bit(Move::Run) | Bit(Move::Leap)
			| Bit(Move::Paint) | Bit(Move::TurnedStream) | Bit(Move::Vent);
		constexpr std::uint32_t GelMoves = Bit(Move::Bounce) | Bit(Move::Run) | Bit(Move::Leap) | Bit(Move::Paint);
		constexpr float StreamHeight = 1.35f;
		constexpr std::size_t MostRegions = 30;
		constexpr std::size_t MostDispensers = 3;
		constexpr int LeastGround = 7; // Cells for each thing.

		// More than this many of one kind is clutter.
		int MostOf(Kind kind)
		{
			switch (kind)
			{
			case Kind::Pad:
				return 3;
			case Kind::RedPool:
			case Kind::GelSource:
			case Kind::Platform:
				return 2;
			default:
				return 1;
			}
		}

		// What a candidate fails at (ArenaStats::Rejected).
		enum Failure : std::size_t
		{
			BadShape,
			NoExit,
			NotLinked,
			NoJobs,
			NotSolvable,
			NoRifts,
			NoPhysics,
			TooTame,
			Crowded,
		};

		// What chambers can be about, and the move that takes.
		struct Theme
		{
			Kind Device;
			Move Use;
		};

		constexpr std::array Themes{ Theme{ Kind::RedPool, Move::Bounce }, Theme{ Kind::GreenRun, Move::Run },
			Theme{ Kind::LeapRun, Move::Leap }, Theme{ Kind::GelSource, Move::Paint }, Theme{ Kind::Stream, Move::TurnedStream },
			Theme{ Kind::Vent, Move::Vent }, Theme{ Kind::Pad, Move::Pad }, Theme{ Kind::Slant, Move::SlantFling } };

		class Maker
		{

		  public:

			Maker(Arena& arena, std::uint32_t seed, std::uint32_t difficulty, const Theme& theme)
				: arena(arena), random(seed), theme(theme), difficulty(static_cast<int>(std::min(difficulty, 6u)))
			{
			}

			// What went wrong, if anything did.
			std::optional<Failure> Make()
			{
				if (!CarveArena(arena, random, std::uint32_t(difficulty)))
				{
					return BadShape;
				}

				reserved.assign(arena.Cells.size(), 0);
				occupied.assign(arena.Cells.size(), 0);
				Place(arena.Entry.Cell, 2.0f, 4.0f);
				Reserve(arena.Entry.Cell + Arena::Ways[2]);
				RaisePerches();
				Paint();
				FindRegions(arena);

				if (arena.Regions.size() < 3 || arena.Regions.size() > MostRegions)
				{
					return BadShape;
				}

				if (!PlaceExit())
				{
					return NoExit;
				}

				AddSlants();
				AddWindows();
				FindRegions(arena);
				ChooseGoals();
				Guard();
				FindMoves(arena);

				if (!Connect())
				{
					return NotLinked;
				}

				AddPlay();

				if (!HasTheme())
				{
					return TooTame;
				}

				Refresh();

				if (!HasTheme())
				{
					return TooTame;
				}

				if (!AddJobs())
				{
					return NoJobs;
				}

				arena.ExitNeeds = (1u << arena.Jobs.size()) - 1u;
				AddNeeds();
				Refresh();
				return Judge();
			}

		  private:

			int Pick(int low, int high) { return low + static_cast<int>(random() % static_cast<std::uint32_t>(std::max(high - low + 1, 1))); }

			float Unit() { return float(random() & 0xffffu) / 65536.0f; }

			bool Chance(float share) { return Unit() < share; }

			template <typename T>
			const T& Any(const std::vector<T>& values)
			{
				return values[random() % values.size()];
			}

			char& Reserved(const glm::ivec2& c) { return reserved[std::size_t(c.y * arena.Width + c.x)]; }

			void Reserve(const glm::ivec2& c)
			{
				if (arena.Inside(c))
				{
					Reserved(c) = 1;
				}
			}

			// Something stands there from now on.
			void Take(const glm::ivec2& c)
			{
				Reserve(c);
				arena.At(c).Taken = true;
			}

			// Around the middle of a cell, from just over its floor up.
			Arena::Box BoxOf(const glm::ivec2& c, float half, float high) const
			{
				const glm::vec3 middle = arena.Middle(c);
				return { middle + glm::vec3(-half, 0.1f, -half), middle + glm::vec3(half, high, half) };
			}

			static Arena::Box BoxAround(const glm::vec3& from, const glm::vec3& to, float reach)
			{
				return { glm::min(from, to) - reach, glm::max(from, to) + reach };
			}

			bool Clashes(const Arena::Box& box) const
			{
				return std::any_of(volumes.begin(), volumes.end(),
					[&](const Arena::Box& other)
					{
						return other.Meets(box);
					});
			}

			// Something this wide and high stands in the middle of a cell. Nothing else comes
			// into the cells around it.
			void Place(const glm::ivec2& c, float half, float high)
			{
				Reserve(c);
				occupied[std::size_t(c.y * arena.Width + c.x)] = 1;
				volumes.push_back(BoxOf(c, half, high));
			}

			// Room for something this high, with nothing next to it.
			bool IsFree(const glm::ivec2& c, float high = 3.0f)
			{
				if (!arena.IsGround(c) || arena.At(c).Slant != Arena::None || Reserved(c) != 0 || Clashes(BoxOf(c, 1.6f, high)))
				{
					return false;
				}

				for (int z = -1; z <= 1; ++z)
				{
					for (int x = -1; x <= 1; ++x)
					{
						if (const glm::ivec2 near = c + glm::ivec2(x, z); arena.IsOpen(near)
							&& occupied[std::size_t(near.y * arena.Width + near.x)] != 0
							&& std::abs(arena.At(near).Floor - arena.At(c).Floor) < 5)
						{
							return false;
						}
					}
				}

				return true;
			}

			// One can still walk everywhere on that ground without this cell.
			bool KeepsWhole(const glm::ivec2& without) const
			{
				const int region = arena.RegionOf(without);
				const auto walks = [&](const glm::ivec2& c)
				{
					return arena.RegionOf(c) == region && c != without && !arena.At(c).Taken;
				};
				std::vector<glm::ivec2> found;
				std::size_t all = 0;

				for (const glm::ivec2& c : arena.Regions[std::size_t(region)].Cells)
				{
					all += walks(c) ? 1 : 0;

					if (found.empty() && walks(c))
					{
						found.push_back(c);
					}
				}

				for (std::size_t i = 0; i < found.size(); ++i)
				{
					for (const glm::ivec2& way : Arena::Ways)
					{
						const glm::ivec2 next = found[i] + way;

						if (walks(next) && std::abs(arena.At(next).Floor - arena.At(found[i]).Floor) <= 1
							&& std::find(found.begin(), found.end(), next) == found.end())
						{
							found.push_back(next);
						}
					}
				}

				return found.size() == all;
			}

			std::optional<glm::ivec2> FreeCell(int region, float high = 3.0f)
			{
				const auto& cells = arena.Regions[std::size_t(region)].Cells;
				const std::size_t first = random() % cells.size();

				for (std::size_t i = 0; i < cells.size(); ++i)
				{
					if (const glm::ivec2 c = cells[(first + i) % cells.size()]; IsFree(c, high))
					{
						return c;
					}
				}

				return std::nullopt;
			}

			// Nothing white, and no window, there any more.
			void ClearFace(const glm::ivec2& c, int way, float low, float high)
			{
				for (int band = std::max(arena.BandOf(low + 0.01f), 0); band <= std::min(arena.BandOf(high - 0.01f), 31); ++band)
				{
					arena.At(c).White[std::size_t(way)] &= ~(1u << band);
				}
			}

			bool HasWindow(const glm::ivec2& c, int way, float low, float high) const
			{
				for (int band = std::max(arena.BandOf(low), 0); band <= std::min(arena.BandOf(high), 31); ++band)
				{
					if ((arena.At(c).Window[std::size_t(way)] >> band & 1u) != 0)
					{
						return true;
					}
				}

				return false;
			}

			void Refresh()
			{
				FindSpots(arena);
				FindMoves(arena);
			}

			// High columns to fall from, with white floor beside them.
			void RaisePerches()
			{
				for (int tries = 0, left = Pick(0, 1); tries < 60 && left > 0; ++tries)
				{
					const glm::ivec2 c(Pick(0, arena.Width - 1), Pick(2, arena.Depth - 1));

					if (!IsFree(c))
					{
						continue;
					}

					Arena::Cell& cell = arena.At(c);
					const int height = std::min(Pick(6, 18), cell.Ceiling - cell.Floor - 6);
					std::vector<glm::ivec2> beside;

					for (const glm::ivec2& way : Arena::Ways)
					{
						if (IsFree(c + way) && arena.At(c + way).Floor == cell.Floor)
						{
							beside.push_back(c + way);
						}
					}

					if (height < 6 || beside.size() < 2)
					{
						continue;
					}

					cell.Floor += height;
					perches.push_back(c);
					landings.push_back(Any(beside));
					--left;
				}
			}

			void Paint()
			{
				const int style = Pick(0, 4);
				const std::uint32_t salt = random();
				const float share = 0.62f + 0.2f * Unit();
				const int favoured = Pick(0, 1) * 2;
				const float a = 0.3f + 0.5f * Unit();
				const float b = 0.3f + 0.5f * Unit();
				const auto noise = [salt](int x, int y, int z, int w)
				{
					std::uint32_t h = salt ^ std::uint32_t(x) * 0x9E3779B1u ^ std::uint32_t(y) * 0x85EBCA77u
						^ std::uint32_t(z) * 0xC2B2AE3Du ^ std::uint32_t(w) * 0x27D4EB2Fu;
					h = (h ^ h >> 15) * 0x2C1B3C6Du;
					h = (h ^ h >> 12) * 0x297A2D39u;
					return float((h ^ h >> 15) & 0xffffu) / 65536.0f;
				};

				for (int z = 0; z < arena.Depth; ++z)
				{
					for (int x = 0; x < arena.Width; ++x)
					{
						Arena::Cell& cell = arena.At({ x, z });
						cell.WhiteFloor = noise(x / 2, 40, z / 2, 9) < 0.45f;
						cell.WhiteCeiling = noise(x / 2, 41, z / 2, 10) < 0.06f;

						for (int way = 0; way < 4; ++way)
						{
							for (int band = 0; band < 32; ++band)
							{
								bool white = false;

								switch (style)
								{
								case 0:
									white = noise(x / 2, band / 2, z / 2, way) < share;
									break;
								case 1: // Bands.
									white = (band + int(salt % 3u)) % 3 != 0 && noise(x / 3, band, z / 3, way) < 0.9f;
									break;
								case 2: // Patches.
									white = std::sin(float(x) * a + float(band)) + std::cos(float(z) * b - float(band) * 0.7f) > -0.6f;
									break;
								case 3: // Along one direction more.
									white = noise(x / 2, band / 2, z / 2, way) < (way / 2 * 2 == favoured ? 0.92f : 0.45f);
									break;
								default: // Columns.
									white = noise(x, 0, z, way) < share;
									break;
								}

								if (white)
								{
									cell.White[std::size_t(way)] |= 1u << band;
								}
							}
						}
					}
				}

				for (const glm::ivec2& landing : landings)
				{
					arena.At(landing).WhiteFloor = true;
				}

				ClearFace(arena.Entry.Cell, 3, 0.0f, 5.0f);
			}

			// Straight out of the chamber, through and past nothing that is open: the passage's
			// walls are in the cells beside it, and would stick out of theirs.
			bool PlaceExit()
			{
				struct Choice
				{
					Arena::Door Door;
					float Score = 0.0f;
				};
				std::vector<Choice> choices;
				const int start = arena.RegionOf(arena.Entry.Cell);
				const glm::vec3 from = arena.Middle(arena.Entry.Cell);

				for (std::size_t r = 0; r < arena.Regions.size(); ++r)
				{
					for (const glm::ivec2& c : arena.Regions[r].Cells)
					{
						if (int(r) == start || Reserved(c) != 0)
						{
							continue;
						}

						for (int way = 0; way < 3; ++way)
						{
							const glm::ivec2 step = Arena::Ways[std::size_t(way)];
							const glm::ivec2 aside(step.y, step.x);
							glm::ivec2 out = c + step;

							while (arena.Inside(out) && !arena.IsOpen(out) && !arena.IsOpen(out + aside) && !arena.IsOpen(out - aside))
							{
								out += step;
							}

							if (!arena.Inside(out))
							{
								const glm::vec3 to = arena.Middle(c);
								choices.push_back({ { c, way },
									glm::distance(glm::vec2(from.x, from.z), glm::vec2(to.x, to.z)) + 1.5f * std::abs(to.y) + 25.0f * Unit() });
							}
						}
					}
				}

				if (choices.empty())
				{
					return false;
				}

				arena.Exit = std::max_element(choices.begin(), choices.end(),
					[](const Choice& a, const Choice& b)
					{
						return a.Score < b.Score;
					})->Door;
				Place(arena.Exit.Cell, 2.0f, 4.0f);
				const float floor = float(arena.At(arena.Exit.Cell).Floor);
				ClearFace(arena.Exit.Cell, arena.Exit.Way, floor, floor + 5.0f);
				return true;
			}

			void AddSlants()
			{
				for (int tries = 0, left = Pick(1, 2); tries < 160 && left > 0; ++tries)
				{
					const glm::ivec2 c(Pick(0, arena.Width - 1), Pick(1, arena.Depth - 1));
					const int way = Pick(0, 3);

					if (!arena.IsOpen(c) || Reserved(c) != 0)
					{
						continue;
					}

					Arena::Cell& cell = arena.At(c);
					const glm::ivec2 front = c - Arena::Ways[std::size_t(way)];
					const glm::ivec2 wall = arena.WallOf(c, way)[0];

					if (cell.Slant != Arena::None || wall.y - wall.x < 6 || cell.Ceiling - cell.Floor < 10 || !arena.IsOpen(front)
						|| Reserved(front) != 0 || arena.At(front).Floor > cell.Floor || arena.At(front).Slant != Arena::None)
					{
						continue;
					}

					// It has to be good for something.
					const int own = cell.Region;
					cell.Slant = way;
					const Arena::Spot spot{ c, Arena::None, 0, way, arena.Middle(c) + glm::vec3(0.0f, Arena::SlantHeight * 0.5f, 0.0f),
						Arena::SlantNormal(way) };
					bool useful = false;

					for (float speed = 10.0f; speed <= 22.0f && !useful; speed += 2.0f)
					{
						const Arena::Flight flight = LeaveSpot(arena, spot, speed);
						useful = flight.Region != Arena::None && flight.Region != own && glm::distance(flight.End, spot.Position) > 14.0f;
					}

					if (!useful)
					{
						cell.Slant = Arena::None;
						continue;
					}

					Place(c, 2.0f, Arena::SlantHeight + 1.0f);
					Reserve(front);
					--left;
				}
			}

			// Rooms behind the walls.
			void AddWindows()
			{
				std::vector<glm::ivec2> used;

				for (int tries = 0, left = Pick(4, 8); tries < 400 && left > 0; ++tries)
				{
					const glm::ivec2 c(Pick(0, arena.Width - 1), Pick(0, arena.Depth - 1));
					const int way = Pick(0, 3);
					const glm::ivec2 behind = c + Arena::Ways[std::size_t(way)];

					if (!arena.IsOpen(c) || arena.IsOpen(behind) || arena.At(c).Slant == way
						|| std::find(used.begin(), used.end(), behind) != used.end() || IsInCorridor(behind)
						|| std::count_if(Arena::Ways.begin(), Arena::Ways.end(),
							   [&](const glm::ivec2& to)
							   {
								   return arena.IsOpen(behind + to);
							   }) > 1)
					{
						continue;
					}

					Arena::Cell& cell = arena.At(c);
					const int low = arena.BandOf(float(cell.Floor) + (cell.Water ? 3.0f : 4.9f)) + 1;
					const int high = std::min(arena.BandOf(float(cell.Ceiling)) - 1, 31);

					if (low > high || low < 0)
					{
						continue;
					}

					const int band = Pick(low, std::min(low + 2, high));
					cell.Window[std::size_t(way)] |= 1u << band;
					cell.White[std::size_t(way)] &= ~(1u << band);
					glm::vec3 middle = arena.Middle(c) + Arena::Along(way) * Arena::CellSize;
					middle.y = float(arena.Base + band * Arena::BandHeight) + float(Arena::BandHeight) * 0.5f;
					arena.Windows.push_back(middle);
					arena.WindowWays.push_back(way);
					used.push_back(behind);
					--left;
				}
			}

			bool IsInCorridor(const glm::ivec2& c) const
			{
				const auto isOut = [&](const Arena::Door& door)
				{
					const glm::ivec2 offset = c - door.Cell;
					const glm::ivec2 way = Arena::Ways[std::size_t(door.Way)];
					const int along = offset.x * way.x + offset.y * way.y;
					const int across = std::abs(offset.x * way.y) + std::abs(offset.y * way.x);
					return along > 0 && across <= 1;
				};
				return isOut(arena.Entry) || isOut(arena.Exit);
			}

			// Where the exit is, and some more that it should take something to get to.
			void ChooseGoals()
			{
				goals.push_back(arena.RegionOf(arena.Exit.Cell));
				const int start = arena.RegionOf(arena.Entry.Cell);
				std::vector<int> order(arena.Regions.size());
				std::iota(order.begin(), order.end(), 0);
				std::shuffle(order.begin(), order.end(), random);

				for (const int region : order)
				{
					if (int(goals.size()) >= 3 + difficulty / 3)
					{
						break;
					}

					const bool perch = std::any_of(perches.begin(), perches.end(),
						[&](const glm::ivec2& c)
						{
							return arena.RegionOf(c) == region;
						});

					if (region != start && region != goals.front() && !perch)
					{
						goals.push_back(region);
					}
				}
			}

			// Where a rift would put one straight there, and can be shot at from elsewhere, is dark.
			void Guard()
			{
				const auto isGoal = [&](int region)
				{
					return std::find(goals.begin(), goals.end(), region) != goals.end();
				};

				for (int pass = 0; pass < 3; ++pass)
				{
					FindSpots(arena);
					std::vector<char> seen(arena.Spots.size(), 0);

					for (int region = 0; region < int(arena.Regions.size()); ++region)
					{
						if (!isGoal(region))
						{
							const std::vector<char> from = FindSeen(arena, region);

							for (std::size_t s = 0; s < seen.size(); ++s)
							{
								seen[s] = char(seen[s] | from[s]);
							}
						}
					}

					bool changed = false;

					for (std::size_t s = 0; s < seen.size(); ++s)
					{
						const Arena::Spot& spot = arena.Spots[s];
						Arena::Cell& cell = arena.At(spot.Cell);

						if (seen[s] == 0 || spot.Slant != Arena::None)
						{
							continue;
						}

						const bool floor = spot.Normal.y > 0.9f;
						const bool lands = floor ? isGoal(cell.Region)
												 : isGoal(LeaveSpot(arena, spot, 2.5f).Region) || isGoal(LeaveSpot(arena, spot, 5.2f).Region);

						if (!lands)
						{
							continue;
						}

						changed = true;

						if (floor)
						{
							cell.WhiteFloor = false;
						}
						else if (spot.Normal.y < -0.9f)
						{
							cell.WhiteCeiling = false;
						}
						else
						{
							ClearFace(spot.Cell, spot.Way, spot.Position.y - 1.25f, spot.Position.y + 1.25f);
						}
					}

					if (!changed)
					{
						break;
					}
				}

				FindSpots(arena);
			}

			// --- Devices ---

			int CountOf(Kind kind) const
			{
				return static_cast<int>(std::count_if(arena.Devices.begin(), arena.Devices.end(),
					[kind](const Arena::Device& device)
					{
						return device.Kind == kind;
					}));
			}

			// The less there are of a kind, the more likely it is.
			Kind AnyKind()
			{
				constexpr std::array kinds{ Kind::Pad, Kind::RedPool, Kind::GreenRun, Kind::LeapRun, Kind::GelSource, Kind::Stream,
					Kind::Bridge, Kind::Platform, Kind::Walkway, Kind::Updraft, Kind::Vent };
				constexpr std::array weights{ 0.6f, 1.6f, 1.4f, 2.0f, 1.6f, 0.45f, 0.35f, 0.45f, 0.25f, 0.5f, 2.2f };
				std::array<float, kinds.size()> sums{};
				float sum = 0.0f;

				for (std::size_t i = 0; i < kinds.size(); ++i)
				{
					const int count = CountOf(kinds[i]);
					const float featured = kinds[i] == theme.Device ? 9.0f : kinds[i] == Kind::Stream ? 0.25f : 1.0f;
					sum += count >= MostOf(kinds[i]) ? 0.0f : featured * weights[i] / float(1 + 4 * count * count);
					sums[i] = sum;
				}

				const float at = Unit() * sum;
				std::size_t i = 0;

				while (i + 1 < kinds.size() && sums[i] < at)
				{
					++i;
				}

				return kinds[i];
			}

			// Straight on over a gap, from a cell of one ground to one of another.
			struct Gap
			{
				glm::ivec2 From{ 0 };
				glm::ivec2 To{ 0 };
				int Way = 0;
				int Length = 0; // In cells.
			};

			std::optional<Gap> FindGap(int from, int to, int most, int rise)
			{
				const auto& cells = arena.Regions[std::size_t(from)].Cells;
				const std::size_t first = random() % cells.size();
				const int firstWay = Pick(0, 3);

				for (std::size_t i = 0; i < cells.size(); ++i)
				{
					const glm::ivec2 c = cells[(first + i) % cells.size()];

					for (int k = 0; k < 4; ++k)
					{
						const int way = (firstWay + k) % 4;
						const glm::ivec2 step = Arena::Ways[std::size_t(way)];
						glm::ivec2 at = c + step;
						int length = 0;
						int highest = -1000;
						int lowest = 1000;

						while (length <= most && arena.IsOpen(at) && arena.RegionOf(at) != to && arena.RegionOf(at) != from
							&& arena.At(at).Slant == Arena::None && Reserved(at) == 0)
						{
							highest = std::max(highest, arena.At(at).Floor);
							lowest = std::min(lowest, arena.At(at).Ceiling);
							at += step;
							++length;
						}

						if (length < 1 || length > most || arena.RegionOf(at) != to || !IsFree(c) || !IsFree(at))
						{
							continue;
						}

						const int a = arena.At(c).Floor;
						const int b = arena.At(at).Floor;

						if (std::abs(a - b) <= rise && highest < std::min(a, b) && lowest > std::max(a, b) + 2)
						{
							return Gap{ c, at, way, length };
						}
					}
				}

				return std::nullopt;
			}

			std::optional<Arena::Device> Try(Kind kind, int from, int to)
			{
				Arena::Device device;
				device.Kind = kind;
				const auto cell = FreeCell(from);

				if (!cell || CountOf(kind) >= MostOf(kind))
				{
					return std::nullopt;
				}

				device.Cell = *cell;
				device.EndCell = *cell;
				device.From = arena.Middle(*cell);
				const int way = Pick(0, 3);
				const glm::vec3 along = Arena::Along(way);

				switch (kind)
				{
				case Kind::Pad:
				{
					const auto end = FreeCell(to);

					if (!end || !KeepsWhole(*cell))
					{
						return std::nullopt;
					}

					device.EndCell = *end;
					device.To = arena.Middle(*end);
					const float distance = glm::length(glm::vec2(device.To.x - device.From.x, device.To.z - device.From.z));

					if (distance < 7.0f || distance > 55.0f || glm::length(ArenaArc(device.From, device.To)) > 40.0f
						|| !arena.FlySafely(device.From + glm::vec3(0.0f, 0.05f, 0.0f), ArenaArc(device.From, device.To)).Clean)
					{
						return std::nullopt;
					}

					return device;
				}
				case Kind::RedPool:
				{
					// Rather below somewhere to jump onto it from.
					for (int k = 0; k < 4 && Chance(0.75f); ++k)
					{
						const glm::ivec2 above = Any(arena.Regions[std::size_t(from)].Cells);
						const glm::ivec2 below = above + Arena::Ways[std::size_t(k)];

						if (IsFree(below) && arena.At(below).Floor < arena.At(above).Floor - 4 && KeepsWhole(below))
						{
							device.Cell = below;
							device.EndCell = below;
							device.From = arena.Middle(below);
							return device;
						}
					}

					return KeepsWhole(*cell) ? std::optional(device) : std::nullopt;
				}
				case Kind::GreenRun:
				case Kind::LeapRun:
				{
					const int length = kind == Kind::LeapRun ? 4 : 3;
					const glm::ivec2 step = Arena::Ways[std::size_t(way)];
					glm::ivec2 last = *cell;

					while (arena.RegionOf(last + step) == from)
					{
						last += step;
					}

					for (int i = 0; i < length; ++i)
					{
						const glm::ivec2 c = last - step * i;

						if (arena.RegionOf(c) != from || !IsFree(c) || arena.At(c).Floor != arena.At(last).Floor)
						{
							return std::nullopt;
						}
					}

					device.Way = way;
					device.Cell = last - step * (length - 1);
					device.EndCell = last;
					device.From = arena.Middle(device.Cell) - along * 1.9f;
					device.To = arena.Middle(last) + along * 1.95f;
					return device;
				}
				case Kind::GelSource:
					if (arena.At(*cell).Ceiling < arena.At(*cell).Floor + 9 || !arena.At(*cell).WhiteFloor)
					{
						return std::nullopt;
					}

					return device;
				case Kind::Stream:
				{
					// From the wall behind.
					glm::vec3 at = device.From + glm::vec3(0.0f, StreamHeight, 0.0f);

					while (arena.IsAir(at - along * Arena::CellSize))
					{
						at -= along * Arena::CellSize;
					}

					const glm::ivec2 first = Arena::CellOf(at);
					const int back = Arena::Opposite(way);
					const glm::ivec2 wall = arena.WallOf(first, back)[0];

					if (arena.At(first).Slant != Arena::None || float(wall.y) < at.y + 1.5f
						|| HasWindow(first, back, at.y - 1.5f, at.y + 1.5f) || IsDoor(first, back))
					{
						return std::nullopt;
					}

					device.Way = way;
					device.From = at - along * (Arena::CellSize * 0.5f);
					device.EndCell = first;
					return glm::distance(device.From, EndOf(device)) > 14.0f ? std::optional(device) : std::nullopt;
				}
				case Kind::Bridge:
				case Kind::Walkway:
				case Kind::Platform:
				{
					const bool platform = kind == Kind::Platform;
					const auto gap = FindGap(from, to, platform ? 8 : kind == Kind::Bridge ? 12 : 6, platform ? 9 : 0);

					if (!gap)
					{
						return std::nullopt;
					}

					const glm::vec3 a = arena.Middle(gap->From);
					const glm::vec3 b = arena.Middle(gap->To);
					const glm::vec3 step = Arena::Along(gap->Way) * Arena::CellSize;

					if (platform && gap->Length < 2 && std::abs(a.y - b.y) < 2.0f)
					{
						return std::nullopt;
					}

					device.Way = gap->Way;
					device.Cell = gap->From;
					device.EndCell = gap->To;
					device.From = a + step * (platform ? 1.0f : 0.5f);
					device.To = b - step * (platform ? 1.0f : 0.5f);
					return device;
				}
				case Kind::Updraft:
				{
					for (int k = 0; k < 4; ++k)
					{
						const glm::ivec2 beside = *cell + Arena::Ways[std::size_t(k)];

						if (arena.RegionOf(beside) == to && arena.At(beside).Floor > arena.At(*cell).Floor + 2
							&& arena.At(*cell).Ceiling > arena.At(beside).Floor + 3)
						{
							device.EndCell = beside;
							device.To = device.From;
							device.To.y = float(arena.At(beside).Floor) + 1.8f;
							return device;
						}
					}

					return std::nullopt;
				}
				case Kind::Vent:
				{
					if (IsDoor(*cell, way) || !KeepsWhole(*cell))
					{
						return std::nullopt;
					}

					device.Way = Arena::Opposite(way);
					device.From += along * (Arena::CellSize * 0.5f - Arena::MouthFromWall) + glm::vec3(0.0f, 1.4f, 0.0f);

					for (int tries = 0; tries < 60; ++tries)
					{
						const glm::ivec2 c(Pick(0, arena.Width - 1), Pick(0, arena.Depth - 1));
						const int side = Pick(0, 3);

						if (!arena.IsOpen(c) || arena.At(c).Slant != Arena::None || c == *cell || IsDoor(c, side))
						{
							continue;
						}

						const glm::ivec2 out = arena.WallOf(c, side)[0];

						if (out.y - out.x < 8)
						{
							continue;
						}

						const float y = float(out.x) + 2.0f + Unit() * float(std::min(out.y - out.x - 7, 14));
						device.EndCell = c;
						device.OutWay = Arena::Opposite(side);
						device.To = arena.Middle(c) + Arena::Along(side) * (Arena::CellSize * 0.5f - Arena::MouthFromWall);
						device.To.y = y;
						const float angle = 0.35f + 0.5f * Unit();
						const float speed = 13.0f + 13.0f * Unit();
						device.Velocity = -Arena::Along(side) * (speed * std::cos(angle)) + glm::vec3(0.0f, speed * std::sin(angle), 0.0f);
						const glm::vec3 feet = device.Outlet() - glm::vec3(0.0f, 0.9f, 0.0f);

						if (arena.Fly(feet, device.Velocity).Region == to && LayArenaTube(arena, device, [this](const Arena::Box& box) { return Clashes(box); }))
						{
							return device;
						}
					}

					return std::nullopt;
				}
				default:
					return std::nullopt;
				}
			}

			// Where a stream gets to.
			glm::vec3 EndOf(const Arena::Device& stream) const
			{
				const glm::vec3 along = Arena::Along(stream.Way);
				glm::vec3 at = stream.From + along * 0.5f;

				while (arena.IsAir(at + along * 0.5f))
				{
					at += along * 0.5f;
				}

				return at;
			}

			// All that a device reaches into.
			std::vector<Arena::Box> VolumesOf(const Arena::Device& device) const
			{
				std::vector<Arena::Box> boxes;

				switch (device.Kind)
				{
				case Kind::Pad:
					boxes = { BoxOf(device.Cell, 1.7f, 4.0f), BoxOf(device.EndCell, 1.7f, 4.0f) };
					break;
				case Kind::RedPool:
					boxes = { BoxOf(device.Cell, 1.9f, 5.0f) };
					break;
				case Kind::Updraft:
					boxes = { BoxOf(device.Cell, 1.9f, device.To.y - device.From.y + 2.5f) };
					break;
				case Kind::GreenRun:
				case Kind::LeapRun:
					for (glm::ivec2 c = device.Cell;; c += Arena::Ways[std::size_t(device.Way)])
					{
						boxes.push_back(BoxOf(c, 1.9f, 4.0f));

						if (c == device.EndCell)
						{
							break;
						}
					}
					break;
				case Kind::GelSource:
					boxes = { BoxOf(device.Cell, 1.5f, float(arena.At(device.Cell).Ceiling - arena.At(device.Cell).Floor)) };
					break;
				case Kind::Stream:
					boxes = { BoxAround(device.From, EndOf(device), 1.2f) };
					break;
				case Kind::Bridge:
				case Kind::Walkway:
				case Kind::Platform:
				{
					Arena::Box box = BoxAround(arena.Middle(device.Cell), arena.Middle(device.EndCell), 1.6f);
					box.Min.y += 1.1f;
					box.Max.y += 1.4f;
					boxes = { box };
					break;
				}
				case Kind::Vent:
				{
					const glm::vec3 in = device.From + Arena::Along(device.Way) * 3.0f;
					const glm::vec3 out = device.Outlet() + Arena::Along(device.OutWay) * 3.0f;
					boxes = { BoxAround(device.From, in, 1.2f), BoxAround(device.To, out, 1.2f) };

					const std::vector<Arena::Box> tube = ArenaTube(device.Path);
					boxes.insert(boxes.end(), tube.begin(), tube.end());
					break;
				}
				default:
					break;
				}

				return boxes;
			}

			bool IsDoor(const glm::ivec2& c, int way) const
			{
				return (c == arena.Entry.Cell && way == arena.Entry.Way) || (c == arena.Exit.Cell && way == arena.Exit.Way);
			}

			// Adds what gets one from any of these to there. False when nothing would.
			bool Link(const std::vector<int>& from, int to)
			{
				// Some kinds rarely fit, so each gets a few tries.
				Kind kind = Kind::Pad;

				for (int tries = 0; tries < 320; ++tries)
				{
					if (tries % 32 == 0)
					{
						kind = AnyKind();
					}
					else if (kind == Kind::GelSource && tries % 32 >= 5)
					{
						continue;
					}

					if (Add(kind, Any(from), to))
					{
						return true;
					}
				}

				return false;
			}

			// One device, if it gets from the one to the other.
			bool Add(Kind kind, int start, int to)
			{
				if (start == to)
				{
					return false;
				}

				const auto device = Try(kind, start, to);

				if (!device)
				{
					return false;
				}

				const std::vector<Arena::Box> boxes = VolumesOf(*device);

				if (std::any_of(boxes.begin(), boxes.end(),
						[this](const Arena::Box& box)
						{
							return Clashes(box);
						}))
				{
					return false;
				}

				const std::size_t ducts = arena.Ducts.size();

				const std::vector<Arena::Box> tube = ArenaTube(device->Path);
				arena.Ducts.insert(arena.Ducts.end(), tube.begin(), tube.end());

				if (kind == Kind::Bridge || kind == Kind::Platform || kind == Kind::Walkway)
				{
					// Just below the floors they join.
					const glm::vec3 along = glm::normalize(glm::vec3(device->To.x - device->From.x, 0.0f, device->To.z - device->From.z) + 1.0e-5f);
					const float half = kind == Kind::Bridge ? 0.9f : kind == Kind::Platform ? 1.9f : 1.5f;
					const glm::vec3 across(std::abs(along.z) * half, 0.0f, std::abs(along.x) * half);
					arena.Ducts.push_back({ glm::min(device->From, device->To) - across - glm::vec3(0.0f, 0.35f, 0.0f),
						glm::max(device->From, device->To) + across - glm::vec3(0.0f, 0.02f, 0.0f) });
				}

				arena.Devices.push_back(*device);
				std::vector<Arena::Edge> edges;
				FindDeviceMoves(arena, int(arena.Devices.size()) - 1, edges);

				if (std::none_of(edges.begin(), edges.end(),
						[&](const Arena::Edge& edge)
						{
							return edge.From == start && edge.To == to;
						}))
				{
					arena.Devices.pop_back();
					arena.Ducts.resize(ducts);
					return false;
				}

				arena.Edges.insert(arena.Edges.end(), edges.begin(), edges.end());
				Settle(*device);
				return true;
			}

			// What a device takes up.
			void Settle(const Arena::Device& device)
			{
				const std::vector<Arena::Box> boxes = VolumesOf(device);
				volumes.insert(volumes.end(), boxes.begin(), boxes.end());
				const auto stand = [this](const glm::ivec2& c)
				{
					Take(c);
					occupied[std::size_t(c.y * arena.Width + c.x)] = 1;
				};

				switch (device.Kind)
				{
				case Kind::Pad:
				case Kind::RedPool:
				case Kind::Updraft:
					stand(device.Cell);
					Reserve(device.EndCell);
					break;
				case Kind::GreenRun:
				case Kind::LeapRun:
					for (glm::ivec2 c = device.Cell;; c += Arena::Ways[std::size_t(device.Way)])
					{
						stand(c);

						if (c == device.EndCell)
						{
							break;
						}
					}
					break;
				case Kind::GelSource:
					Reserve(device.Cell);
					occupied[std::size_t(device.Cell.y * arena.Width + device.Cell.x)] = 1;
					break;
				case Kind::Stream:
					ClearFace(device.EndCell, Arena::Opposite(device.Way), device.From.y - 1.6f, device.From.y + 1.6f);
					break;
				case Kind::Bridge:
				case Kind::Walkway:
				case Kind::Platform:
					// Nothing else goes there.
					for (glm::ivec2 c = device.Cell;; c += Arena::Ways[std::size_t(device.Way)])
					{
						Reserve(c);

						if (c == device.EndCell)
						{
							break;
						}
					}
					break;
				case Kind::Vent:
				{
					stand(device.Cell);
					Reserve(device.Cell + Arena::Ways[std::size_t(device.Way)]);
					float top = device.To.y;

					for (const glm::vec3& at : device.Path)
					{
						top = std::max(top, at.y + 1.2f);
					}

					ClearFace(device.Cell, Arena::Opposite(device.Way), device.From.y - 1.4f, top);
					ClearFace(device.EndCell, Arena::Opposite(device.OutWay), device.To.y - 1.6f, top);
					DarkenBeside(arena, ArenaTube(device.Path));
					break;
				}
				default:
					break;
				}
			}

			// Until all goals can be got to, and nobody gets stuck.
			bool Connect()
			{
				for (int tries = 0; tries < 24; ++tries)
				{
					const ArenaResult result = SolveArena(arena);
					const auto isReached = [&](int region)
					{
						return std::find(result.Reached.begin(), result.Reached.end(), region) != result.Reached.end();
					};
					std::vector<int> missing;
					std::copy_if(goals.begin(), goals.end(), std::back_inserter(missing),
						[&](int region)
						{
							return !isReached(region);
						});

					if (missing.empty() && result.NeverStuck)
					{
						return true;
					}

					if (!missing.empty())
					{
						// Sometimes by way of somewhere else.
						std::vector<int> others;

						for (int region = 0; region < int(arena.Regions.size()); ++region)
						{
							if (!isReached(region))
							{
								others.push_back(region);
							}
						}

						Link(result.Reached, Chance(0.55f) ? Any(missing) : Any(others));
						continue;
					}

					std::vector<int> safe;
					std::copy_if(result.Reached.begin(), result.Reached.end(), std::back_inserter(safe),
						[&](int region)
						{
							return std::find(result.Stuck.begin(), result.Stuck.end(), region) == result.Stuck.end();
						});
					Link({ Any(result.Stuck) }, Any(safe));
				}

				return false;
			}

			// Cubes, gel to coat them in and to carry through rifts, and maybe a vent or a bridge,
			// where there is plenty of room.
			void AddPlay()
			{
				const ArenaResult result = SolveArena(arena);

				if (result.Reached.size() < 2)
				{
					return;
				}

				for (int tries = 0, most = Chance(0.6f) ? 100 : 0; tries < most && CountOf(Kind::Vent) == 0; ++tries)
				{
					Add(Kind::Vent, Any(result.Reached), Any(result.Reached));
				}

				// Something to feed it.
				for (const Arena::Device& device : arena.Devices)
				{
					if (device.Kind == Kind::Vent)
					{
						EnsureDispenser(arena.RegionOf(device.Cell));
					}
				}

				for (int tries = 0; tries < 12 && arena.Dispensers.empty(); ++tries)
				{
					EnsureDispenser(Any(result.Reached));
				}

				for (int tries = 0, most = Chance(0.35f) ? 120 : 0; tries < most && CountOf(Kind::Bridge) == 0; ++tries)
				{
					Add(Kind::Bridge, Any(result.Reached), Any(result.Reached));
				}

				const bool greenFirst = Chance(0.5f);

				for (int which = 0; which < (Chance(0.65f) ? 2 : 1) && CountOf(Kind::GelSource) < MostOf(Kind::GelSource); ++which)
				{
					const bool green = greenFirst == (which == 0);

					for (int tries = 0; tries < 24; ++tries)
					{
						const int region = Any(result.Reached);
						const auto cell = FreeCell(region);

						if (!cell || arena.Regions[std::size_t(region)].Cells.size() < 9 || arena.At(*cell).Ceiling < arena.At(*cell).Floor + 9
							|| !IsFree(*cell, float(arena.At(*cell).Ceiling - arena.At(*cell).Floor)))
						{
							continue;
						}

						// On white, so a rift can take it elsewhere.
						arena.At(*cell).WhiteFloor = true;
						Arena::Device device;
						device.Kind = Kind::GelSource;
						device.Green = green;
						device.Cell = device.EndCell = *cell;
						device.From = arena.Middle(*cell);
						arena.Devices.push_back(device);
						Settle(device);
						EnsureDispenser(region);
						break;
					}
				}
			}

			// --- Jobs ---

			bool HasTheme() const
			{
				return std::any_of(arena.Edges.begin(), arena.Edges.end(),
					[this](const Arena::Edge& edge)
					{
						return edge.Kind == theme.Use;
					});
			}

			void EnsureDispenser(int region)
			{
				if (std::any_of(arena.Dispensers.begin(), arena.Dispensers.end(),
						[&](const glm::ivec2& c)
						{
							return arena.RegionOf(c) == region;
						}))
				{
					return;
				}

				const auto& cells = arena.Regions[std::size_t(region)].Cells;
				const std::size_t first = random() % cells.size();

				for (std::size_t i = 0; i < cells.size() && arena.Dispensers.size() < MostDispensers; ++i)
				{
					const glm::ivec2 c = cells[(first + i) % cells.size()];
					const int high = arena.IsGround(c) ? arena.At(c).Ceiling - arena.At(c).Floor : 0;

					// It hangs from the ceiling.
					if (high >= 7 && IsFree(c, float(high)))
					{
						arena.Dispensers.push_back(c);
						Take(c);
						Place(c, 1.9f, float(high));
						return;
					}
				}
			}

			// Where something that goes straight on from a wall gets to.
			struct Hit
			{
				glm::ivec2 Cell{ 0 };
				int Way = 0;
				glm::vec3 Position{ 0.0f };
				float Distance = 0.0f;
			};

			std::optional<Hit> Across(const Arena::Spot& spot)
			{
				const int way = Arena::Opposite(spot.Way);
				const glm::vec3 along = Arena::Along(way);
				glm::ivec2 cell = spot.Cell;

				while (true)
				{
					if (arena.At(cell).Slant != Arena::None)
					{
						return std::nullopt;
					}

					const glm::ivec2 next = cell + Arena::Ways[std::size_t(way)];
					glm::vec3 position = arena.Middle(cell) + along * (Arena::CellSize * 0.5f);
					position.y = spot.Position.y;

					if (!arena.IsOpen(next) || !arena.IsAir(position + along * 0.1f))
					{
						const bool whole = !arena.IsOpen(next) || !arena.IsAir(position + along * 0.1f + glm::vec3(0.0f, 0.8f, 0.0f));
						const bool usable = whole && !HasWindow(cell, way, position.y - 1.0f, position.y + 1.0f) && !IsDoor(cell, way);
						return usable ? std::optional(Hit{ cell, way, position, glm::distance(position, spot.Position) }) : std::nullopt;
					}

					cell = next;
				}
			}

			bool MakeRay(Arena::Job& job, const std::vector<int>& reached)
			{
				const int region = Any(reached);
				const std::vector<char> seen = FindSeen(arena, region);
				std::vector<std::size_t> walls;

				for (std::size_t s = 0; s < seen.size(); ++s)
				{
					if (seen[s] != 0 && arena.Spots[s].Way != Arena::None)
					{
						walls.push_back(s);
					}
				}

				if (walls.size() < 4)
				{
					return false;
				}

				for (int tries = 0; tries < 60; ++tries)
				{
					const Arena::Spot& in = arena.Spots[Any(walls)];
					const Arena::Spot& out = arena.Spots[Any(walls)];

					if (in.Way == out.Way || in.Cell == out.Cell)
					{
						continue;
					}

					const auto source = Across(in);
					const auto target = Across(out);

					if (!source || !target || source->Distance < 8.0f || target->Distance < 8.0f || source->Cell == target->Cell
						|| (target->Cell == in.Cell && target->Way == in.Way) || (source->Cell == out.Cell && source->Way == out.Way))
					{
						continue;
					}

					const std::array legs{ BoxAround(source->Position, in.Position, 0.35f), BoxAround(target->Position, out.Position, 0.35f) };

					if (Clashes(legs[0]) || Clashes(legs[1]))
					{
						continue;
					}

					volumes.insert(volumes.end(), legs.begin(), legs.end());
					job.Turns = { in.Position, out.Position };
					job.Region = region;
					job.Regions = { region };
					job.Cell = target->Cell;
					job.Position = target->Position;
					job.Normal = out.Normal * -1.0f;
					job.Source = source->Position;
					job.SourceNormal = in.Normal * -1.0f;
					ClearFace(target->Cell, target->Way, job.Position.y - 0.7f, job.Position.y + 0.7f);
					ClearFace(source->Cell, source->Way, job.Source.y - 0.7f, job.Source.y + 0.7f);
					return true;
				}

				return false;
			}

			bool MakeBasket(Arena::Job& job, const std::vector<int>& reached)
			{
				for (int tries = 0; tries < 8; ++tries)
				{
					const int region = Any(reached);
					const std::vector<ArenaDrop> drops = FindDrops(arena, region);

					if (drops.empty())
					{
						continue;
					}

					const float speed = std::sqrt(2.0f * 9.81f * (Any(drops).Height + ArenaFallsOn));
					const std::vector<char> seen = FindSeen(arena, region);
					const std::size_t first = random() % std::max<std::size_t>(seen.size(), 1);

					for (std::size_t i = 0; i < seen.size(); ++i)
					{
						const std::size_t s = (first + i) % seen.size();

						if (seen[s] == 0 || std::abs(arena.Spots[s].Normal.y) > 0.9f)
						{
							continue;
						}

						const Arena::Flight flight = LeaveSpot(arena, arena.Spots[s], speed, true);
						const glm::ivec2 cell = Arena::CellOf(flight.End);

						if (flight.Region != Arena::None && flight.Region != region && flight.Clean && IsFree(cell)
								&& KeepsWhole(cell))
						{
							job.Region = flight.Region;
							job.Cell = cell;
							job.Position = arena.Middle(cell);
							job.ThrowFrom = { region };
							Take(cell);
							Place(cell, 1.7f, 6.0f);

							// What comes out of a rift beside it could not get past.
							for (int way = 0; way < 4; ++way)
							{
								ClearFace(cell, way, job.Position.y, job.Position.y + 1.0f);
							}

							EnsureDispenser(region);
							return true;
						}
					}
				}

				return false;
			}

			bool MakeJob(Arena::Job& job, const ArenaResult& result)
			{
				// Rather somewhere that takes something to get to, and where there is nothing yet.
				std::vector<int> places;

				for (const int region : result.Reached)
				{
					const bool goal = std::find(goals.begin(), goals.end(), region) != goals.end();
					const bool used = std::any_of(arena.Jobs.begin(), arena.Jobs.end(),
						[&](const Arena::Job& other)
						{
							return other.Region == region;
						});
					places.insert(places.end(), std::size_t((goal ? 6 : 1) * (used ? 1 : 3)), region);
				}

				switch (job.Kind)
				{
				case JobKind::Button:
				case JobKind::Plate:
				{
					job.Region = Any(places);
					const auto cell = FreeCell(job.Region);

					if (!cell || job.Region == result.Reached.front())
					{
						return false;
					}

					job.Cell = *cell;
					job.Position = arena.Middle(*cell);
					Take(*cell);
					Place(*cell, 1.5f, 3.0f);

					if (job.Kind == JobKind::Plate)
					{
						EnsureDispenser(Any(result.Reached));
					}

					return true;
				}
				case JobKind::Sentries:
					for (int left = Pick(2, 3 + arena.Size), tries = 0; left > 0 && tries < 30; ++tries)
					{
						const int region = Any(places);
						const auto cell = FreeCell(region);

						if (!cell || region == result.Reached.front())
						{
							continue;
						}

						const glm::vec3 position = arena.Middle(*cell);
						glm::vec3 to = arena.Middle(arena.Entry.Cell) - position;
						to = std::abs(to.x) > std::abs(to.z) ? glm::vec3(to.x > 0.0f ? 1.0f : -1.0f, 0.0f, 0.0f)
															 : glm::vec3(0.0f, 0.0f, to.z > 0.0f ? 1.0f : -1.0f);
						Place(*cell, 1.0f, 2.5f);
						job.Points.push_back(position);
						job.Facings.push_back(to);
						job.Regions.push_back(region);
						--left;
					}

					if (job.Points.size() < 2)
					{
						return false;
					}

					job.Region = job.Regions.front();
					job.Position = job.Points.front();
					return true;
				case JobKind::Ray:
					return MakeRay(job, places);
				default:
					return MakeBasket(job, result.Reached);
				}
			}

			bool AddJobs()
			{
				const std::size_t wanted = std::size_t(std::min(2 + difficulty / 4 + Pick(0, 1), 4));
				std::array<int, std::size_t(JobKind::Count)> counts{};
				const int sentriesFirst = Chance(0.75f) ? 6 : 0;

				for (int tries = 0; tries < 40 && arena.Jobs.size() < wanted; ++tries)
				{
					Arena::Job job;
					const bool sentries = tries < sentriesFirst && counts[std::size_t(JobKind::Sentries)] == 0;
					job.Kind = sentries ? JobKind::Sentries : JobKind(Pick(0, int(JobKind::Count) - 1));

					if (counts[std::size_t(job.Kind)] > 0 && Chance(0.85f))
					{
						continue;
					}

					const ArenaResult result = SolveArena(arena);
					const auto before = std::tuple(arena, reserved, occupied, volumes);

					if (MakeJob(job, result))
					{
						const std::size_t index = arena.Jobs.size();
						++counts[std::size_t(job.Kind)];
						arena.Jobs.push_back(std::move(job));

						if ((SolveArena(arena).Signals >> index & 1u) != 0)
						{
							continue;
						}

						--counts[std::size_t(arena.Jobs.back().Kind)];
					}

					std::tie(arena, reserved, occupied, volumes) = before;
				}

				return arena.Jobs.size() >= 2;
			}

			// Some of what is there only works once something else is done.
			void AddNeeds()
			{
				for (int tries = 0, left = 1 + difficulty / 4; tries < 16 && left > 0; ++tries)
				{
					if (arena.Devices.empty())
					{
						return;
					}

					const std::size_t index = random() % arena.Devices.size();
					Arena::Device& device = arena.Devices[index];
					const std::uint32_t signal = 1u << (random() % std::uint32_t(arena.Jobs.size()));

					// Gel that is there stays. Whoever needs a pad needs it always, and vents are there
					// to play with.
					const bool gel = device.Kind == Kind::RedPool || device.Kind == Kind::GreenRun || device.Kind == Kind::LeapRun
						|| device.Kind == Kind::Pad || device.Kind == Kind::Vent;

					if (gel || device.Needs != 0)
					{
						continue;
					}

					const auto set = [&](std::uint32_t needs)
					{
						device.Needs = needs;

						for (Arena::Edge& edge : arena.Edges)
						{
							if (edge.Device == int(index))
							{
								edge.Needs = needs;
							}
						}
					};
					set(signal);
					const ArenaResult result = SolveArena(arena);

					if (result.Solvable && result.NeverStuck)
					{
						--left;
					}
					else
					{
						set(0);
					}
				}
			}

			std::optional<Failure> Judge()
			{
				const ArenaResult result = SolveArena(arena);

				if (!result.Solvable || !result.NeverStuck)
				{
					return NotSolvable;
				}

				if (SolveArena(arena, RiftMoves).Solvable)
				{
					return NoRifts;
				}

				if (SolveArena(arena, PhysicsMoves).Solvable)
				{
					return NoPhysics;
				}

				for (std::uint32_t move = 0; move < std::uint32_t(Move::Count); ++move)
				{
					if ((result.Used >> move & 1u) != 0 && !SolveArena(arena, 1u << move).Solvable)
					{
						arena.Required |= 1u << move;
					}
				}

				std::uint32_t available = 0;

				for (const Arena::Edge& edge : arena.Edges)
				{
					available |= Bit(edge.Kind);

					if ((PhysicsMoves & ~Bit(Move::TurnedStream) & Bit(edge.Kind)) != 0
						&& std::find(result.Reached.begin(), result.Reached.end(), edge.From) != result.Reached.end())
					{
						arena.LongestFlight = std::max(arena.LongestFlight, edge.Length);
					}
				}

				std::size_t things = arena.Devices.size() + arena.Dispensers.size();
				const auto ground = std::count_if(arena.Cells.begin(), arena.Cells.end(),
					[](const Arena::Cell& cell)
					{
						return cell.Open && !cell.Water;
					});

				for (const Arena::Job& job : arena.Jobs)
				{
					things += std::max<std::size_t>(job.Points.size() / 2, 1); // Sentries are small.
				}

				if (int(things) * LeastGround > int(ground))
				{
					return Crowded;
				}

				arena.Steps = result.Steps;
				const int physics = std::popcount(result.Used & PhysicsMoves);
				const int required = std::popcount(arena.Required & PhysicsMoves);

				// It has to be about something: what it was made around, or flings.
				if ((result.Used & Bit(theme.Use)) == 0 && (arena.Required & FlingMoves) == 0)
				{
					return TooTame;
				}

				if (physics < 2 || required < 1 || arena.LongestFlight < (arena.Size == 0 ? 11.0f : 14.0f) || result.Steps < 4)
				{
					return TooTame;
				}

				std::uint32_t jobKinds = 0;

				for (const Arena::Job& job : arena.Jobs)
				{
					jobKinds |= 1u << std::uint32_t(job.Kind);
				}

				arena.Score = float(std::popcount(result.Used)) + 1.5f * float(required) + std::min(arena.LongestFlight / 12.0f, 4.0f)
					+ 0.8f * float(std::popcount(jobKinds)) + 0.2f * float(std::min(result.Steps, 14))
					+ 1.5f * float(std::popcount(result.Used & GelMoves)) + ((result.Used & FlingMoves) != 0 ? 3.0f : 0.0f)
					+ ((arena.Required & FlingMoves) != 0 ? 4.0f : 0.0f) - 0.35f * float(things);
				Describe(result, available);
				return std::nullopt;
			}

			void Describe(const ArenaResult& result, std::uint32_t available)
			{
				Arena::Traits& like = arena.Like;
				like.Form = arena.Form;
				like.Style = arena.Style;
				like.Size = arena.Size;
				int open = 0;
				int water = 0;
				int low = 1000;
				int high = -1000;
				int top = -1000;

				for (const Arena::Cell& cell : arena.Cells)
				{
					if (cell.Open)
					{
						++open;
						water += cell.Water ? 1 : 0;
						low = std::min(low, cell.Floor);
						high = std::max(high, cell.Floor);
						top = std::max(top, cell.Ceiling);
					}
				}

				for (int z = 0; z < 8; ++z)
				{
					for (int x = 0; x < 8; ++x)
					{
						const glm::ivec2 c(x * arena.Width / 8, z * arena.Depth / 8);
						like.Plan[std::size_t(z * 8 + x)] = !arena.IsOpen(c) ? -1.5f
							: arena.At(c).Water								 ? -0.7f
																			 : float(arena.At(c).Floor) / 12.0f;
					}
				}

				const float all = float(arena.Cells.size());
				like.Sizes = { float(arena.Width) / 10.0f, float(arena.Depth) / 10.0f, float(open) / all * 2.0f,
					float(water) / float(std::max(open, 1)) * 2.0f, float(high - low) / 15.0f, float(top) / 20.0f,
					float(arena.Regions.size()) / 12.0f, arena.LongestFlight / 25.0f };

				for (std::size_t i = 0; i < like.Moves.size(); ++i)
				{
					like.Moves[i] = (arena.Required >> i & 1u) != 0 ? 1.0f
						: (result.Used >> i & 1u) != 0				? 0.7f
						: (available >> i & 1u) != 0				? 0.2f
																	: 0.0f;
				}

				for (const Arena::Job& job : arena.Jobs)
				{
					like.Jobs[std::size_t(job.Kind)] += 0.6f;
				}
			}

			Arena& arena;
			std::mt19937 random;
			Theme theme;
			int difficulty;
			std::vector<char> reserved; // By cell: nothing else goes there,
			std::vector<char> occupied; // nor next to these.
			std::vector<Arena::Box> volumes; // Nothing else reaches into these.
			std::vector<glm::ivec2> perches;
			std::vector<glm::ivec2> landings;
			std::vector<int> goals;

		};

		// A piece of tube fits there, with room to walk under it where it is level.
		bool FitsTube(const Arena& arena, const glm::vec3& from, const glm::vec3& to, const std::function<bool(const Arena::Box&)>& clashes)
		{
			const Arena::Box box = ArenaDuct(from, to);
			const float under = std::abs(from.y - to.y) < 0.1f ? 3.5f : 0.1f;

			for (float x = box.Min.x; x < box.Max.x + 0.9f; x += 0.9f)
			{
				for (float z = box.Min.z; z < box.Max.z + 0.9f; z += 0.9f)
				{
					const glm::vec3 at(std::min(x, box.Max.x), box.Min.y, std::min(z, box.Max.z));
					const glm::ivec2 c = Arena::CellOf(at);

					if (!arena.IsOpen(c) || float(arena.At(c).Ceiling) < box.Max.y + 0.2f || arena.GroundAt(at) > box.Min.y - under)
					{
						return false;
					}
				}
			}

			return !clashes(box);
		}

	} // namespace

	bool LayArenaTube(const Arena& arena, Arena::Device& vent, const std::function<bool(const Arena::Box&)>& clashes)
	{
		const float back = Arena::MouthFromWall - Arena::DuctFromWall;
		const glm::vec3 a = vent.From - Arena::Along(vent.Way) * back;
		const glm::vec3 b = vent.To - Arena::Along(vent.OutWay) * back;
		const glm::ivec2 wallA = arena.WallOf(vent.Cell, Arena::Opposite(vent.Way))[0];
		const glm::ivec2 wallB = arena.WallOf(vent.EndCell, Arena::Opposite(vent.OutWay))[0];
		const float least = std::max(a.y, b.y) + 3.4f;
		const float most = std::min({ float(std::min(wallA.y, wallB.y)) - 1.2f, least + 16.0f });
		constexpr float Shortest = 2.8f;

		for (float y = least; y <= most; y += 2.0f)
		{
			for (const bool xFirst : { true, false })
			{
				const glm::vec3 corner(xFirst ? b.x : a.x, y, xFirst ? a.z : b.z);
				std::vector<glm::vec3> path{ vent.From, a, { a.x, y, a.z } };

				for (const glm::vec3& next : { corner, glm::vec3(b.x, y, b.z) })
				{
					if (glm::distance(next, path.back()) > 0.05f)
					{
						path.push_back(next);
					}
				}

				path.push_back(b);
				path.push_back(vent.To);
				bool fits = path.size() > 5;

				for (std::size_t i = 0; i + 1 < path.size() && fits; ++i)
				{
					const bool end = i == 0 || i + 2 == path.size();
					fits = (end || glm::distance(path[i], path[i + 1]) >= Shortest) && (end || FitsTube(arena, path[i], path[i + 1], clashes));
				}

				if (fits)
				{
					vent.Path = std::move(path);
					return true;
				}
			}
		}

		return false;
	}

	Arena MakeArena(std::uint32_t seed, std::uint32_t difficulty, const std::deque<Arena::Traits>& last, ArenaStats* stats,
		const std::atomic<bool>* cancel)
	{
		const int Wanted = last.empty() ? 1 : 3;
		const auto isCancelled = [cancel]
		{
			return cancel && *cancel;
		};
		constexpr int MostTries = 60;
		constexpr int Batch = 12;
		const auto start = std::chrono::steady_clock::now();
		std::mt19937 random(seed);
		std::vector<Arena::Shape> shapes;
		std::vector<Arena::Biome> biomes;
		const std::size_t from = last.size() - std::min<std::size_t>(last.size(), 5);
		const auto isNew = [&](auto member, auto value)
		{
			return std::none_of(last.begin() + std::ptrdiff_t(from), last.end(),
				[&](const Arena::Traits& other)
				{
					return other.*member == value;
				});
		};

		for (int i = 0; i < int(Arena::Shape::Count); ++i)
		{
			if (isNew(&Arena::Traits::Form, Arena::Shape(i)))
			{
				shapes.push_back(Arena::Shape(i));
			}
		}

		for (int i = 0; i < int(Arena::Biome::Count); ++i)
		{
			if (isNew(&Arena::Traits::Style, Arena::Biome(i)))
			{
				biomes.push_back(Arena::Biome(i));
			}
		}

		// Nothing that the last few were about, or used.
		std::vector<Theme> themes;
		std::copy_if(Themes.begin(), Themes.end(), std::back_inserter(themes),
			[&](const Theme& theme)
			{
				return std::none_of(last.end() - std::ptrdiff_t(std::min<std::size_t>(last.size(), 3)), last.end(),
					[&](const Arena::Traits& other)
					{
						return other.Moves[std::size_t(theme.Use)] > 0.5f;
					});
			});

		if (themes.empty())
		{
			themes.assign(Themes.begin(), Themes.end());
		}

		std::shuffle(themes.begin(), themes.end(), random);
		const Arena::Biome style = biomes[random() % biomes.size()];

		// Large ones are rare, and never come right after each other.
		const std::uint32_t roll = random() % 100u;
		int size = roll < 45u ? 0 : roll < 88u ? 1 : 2;

		if (!last.empty() && last.back().Size == 2)
		{
			size = std::min(size, 1);
		}

		std::shuffle(shapes.begin(), shapes.end(), random);
		Arena best;
		float bestScore = -1.0f;
		ArenaStats counts;

		// One shape after another, so the easy ones do not win all of the time. After enough
		// tries any will do.
		struct Candidate
		{
			Arena Made;
			std::optional<Failure> Failed;
		};
		const std::size_t threads = std::clamp<std::size_t>(std::thread::hardware_concurrency() / 2, 1, 6);

		// What comes of a seed does not depend on how many threads there are: they take whole
		// batches, and what is past the last one wanted is left out.
		for (int tries = 0; counts.Used < Wanted && (tries < MostTries || bestScore < 0.0f) && tries < 2000; tries += Batch)
		{
			std::vector<Candidate> batch(Batch);
			std::vector<std::uint32_t> seeds(Batch);
			std::generate(seeds.begin(), seeds.end(), std::ref(random));
			std::atomic<int> next = 0;
			const auto work = [&]
			{
				for (int i = next++; i < Batch && !isCancelled(); i = next++)
				{
					const int number = tries + i;
					Candidate& candidate = batch[std::size_t(i)];
					candidate.Made.Form = shapes[std::size_t(number) % shapes.size()];
					candidate.Made.Style = style;
					candidate.Made.Size = std::min(size + number / (MostTries * 2), Arena::SizeCount - 1);
					candidate.Failed = Maker(candidate.Made, seeds[std::size_t(i)], number < MostTries * 3 ? difficulty : 0u,
						themes[std::size_t(number / 3) % themes.size()])
										   .Make();
				}
			};

			{
				std::vector<std::jthread> workers;

				for (std::size_t i = 1; i < threads; ++i)
				{
					workers.emplace_back(work);
				}

				work();
			}

			if (isCancelled())
			{
				return {};
			}

			for (Candidate& candidate : batch)
			{
				if (counts.Used >= Wanted)
				{
					break;
				}

				++counts.Carved;

				if (candidate.Failed)
				{
					++counts.Rejected[*candidate.Failed];
					continue;
				}

				++counts.Used;
				float different = 2.0f;

				for (std::size_t i = from; i < last.size(); ++i)
				{
					different = std::min(different, HowDifferent(candidate.Made.Like, last[i]));
				}

				if (const float score = candidate.Made.Score + 3.0f * different; score > bestScore)
				{
					bestScore = score;
					best = std::move(candidate.Made);
				}
			}
		}

		counts.Seconds = std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count();

		if (stats)
		{
			*stats = counts;
		}

		return best;
	}

	const char* GetName(Arena::Shape shape)
	{
		constexpr std::array names{ "archipelago", "shaft", "ring", "canyon", "bowl", "warren", "hub", "split", "range", "cavern",
			"switchback", "pillars" };
		return names[std::size_t(shape)];
	}

	const char* GetName(Arena::Biome biome)
	{
		constexpr std::array names{ "clinic", "nightshift", "overgrown", "foundry", "reactor", "cryo", "archive", "dusk" };
		return names[std::size_t(biome)];
	}

	const char* GetName(Arena::Move move)
	{
		constexpr std::array names{ "walk", "hop", "fling", "slant-fling", "pad", "bounce", "run", "leap", "paint", "stream", "turned-stream",
			"bridge", "platform", "walkway", "updraft", "vent" };
		return names[std::size_t(move)];
	}

	const char* GetName(Arena::JobKind job)
	{
		constexpr std::array names{ "button", "plate", "basket", "ray", "sentries" };
		return names[std::size_t(job)];
	}

} // namespace Portals
