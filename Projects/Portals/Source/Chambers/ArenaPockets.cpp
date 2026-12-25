#include "Chambers/Arena.h"

#include <algorithm>
#include <cmath>
#include <utility>

// The small rooms between the large ones. Each is one idea, laid out by hand with some
// freedom, plus sentries to take out, and cubes and gel to do it with. The solver checks them
// like the others, and that they take the move they are about. More is white than that
// needs, but nothing that gets around it.
namespace Portals
{

	namespace
	{

		using Kind = Arena::DeviceKind;
		using JobKind = Arena::JobKind;
		using Move = Arena::Move;
		using Puzzle = Arena::Puzzle;

		constexpr std::uint32_t Bit(Move move) { return 1u << std::uint32_t(move); }

		constexpr int Right = 0;
		constexpr int Left = 1;
		constexpr int Ahead = 2;
		constexpr int Back = 3;

		class PocketMaker
		{

		  public:

			PocketMaker(Arena& arena, std::uint32_t seed)
				: arena(arena), random(seed)
			{
			}

			bool Make()
			{
				mirrored = Pick(0, 1) == 1;
				std::uint32_t about = 0; // It must not work without any of these.

				switch (arena.Idea)
				{
				case Puzzle::Crossing:
					about = Crossing();
					break;
				case Puzzle::LongJump:
					about = LongJump();
					break;
				case Puzzle::Ramp:
					about = Ramp();
					break;
				case Puzzle::Ray:
					about = Ray();
					break;
				case Puzzle::Current:
					about = Current();
					break;
				case Puzzle::Bridge:
					about = Bridge();
					break;
				case Puzzle::Climb:
					about = Climb();
					break;
				case Puzzle::Plunge:
					about = Plunge();
					break;
				case Puzzle::Suction:
					about = Suction();
					break;
				case Puzzle::Runway:
					about = Runway();
					break;
				default:
					about = Relay();
					break;
				}

				if (failed)
				{
					return false;
				}

				AddWindow();
				arena.ExitNeeds = (1u << arena.Jobs.size()) - 1u;

				if (!Works(about) || !AddSentries(about))
				{
					return false;
				}

				AddDispenser(about);
				AddGel(about);
				AddWhite(about);
				return Works(about);
			}

		  private:

			bool Works(std::uint32_t about)
			{
				arena.Required = 0;
				arena.LongestFlight = 0.0f;

				for (const Arena::Device& device : arena.Devices)
				{
					if (device.Kind == Kind::Vent)
					{
						DarkenBeside(arena, ArenaTube(device.Path));
					}
				}

				FindSpots(arena);
				FindMoves(arena);
				const ArenaResult result = SolveArena(arena);

				if (!result.Solvable || !result.NeverStuck)
				{
					return false;
				}

				for (std::uint32_t move = 0; move < std::uint32_t(Move::Count); ++move)
				{
					if ((result.Used >> move & 1u) != 0 && !SolveArena(arena, 1u << move).Solvable)
					{
						arena.Required |= 1u << move;
					}
				}

				for (const Arena::Edge& edge : arena.Edges)
				{
					arena.LongestFlight = std::max(arena.LongestFlight, edge.Length);
				}

				// A ray is no way to get anywhere, so it is not among the moves.
				constexpr std::uint32_t Rifts =
					Bit(Move::Hop) | Bit(Move::Fling) | Bit(Move::SlantFling) | Bit(Move::Paint) | Bit(Move::TurnedStream);
				arena.Steps = result.Steps;
				return (arena.Required & about) == about && !SolveArena(arena, Rifts).Solvable;
			}

			// Whole panels of walls, one after another, where it still takes what it should.
			void AddWhite(std::uint32_t about)
			{
				struct Face
				{
					glm::ivec2 Cell{ 0 };
					int Way = 0;
				};
				std::vector<Face> faces;
				const auto isUsed = [&](const glm::ivec2& c, int way)
				{
					glm::vec3 middle = arena.Middle(c) + Arena::Along(way) * (Arena::CellSize * 0.5f);
					const auto isOn = [&](const glm::vec3& p)
					{
						return glm::distance(glm::vec2(p.x, p.z), glm::vec2(middle.x, middle.z)) < 1.0f;
					};
					return isOn(arena.Middle(arena.Entry.Cell) + Arena::Along(arena.Entry.Way) * (Arena::CellSize * 0.5f))
						|| isOn(arena.Middle(arena.Exit.Cell) + Arena::Along(arena.Exit.Way) * (Arena::CellSize * 0.5f))
						|| std::any_of(arena.Jobs.begin(), arena.Jobs.end(),
							[&](const Arena::Job& job)
							{
								return job.Kind == JobKind::Ray && (isOn(job.Position) || isOn(job.Source));
							})
						|| std::any_of(arena.Devices.begin(), arena.Devices.end(),
							[&](const Arena::Device& device)
							{
								return (device.Kind == Kind::Stream && isOn(device.From))
									|| (device.Kind == Kind::Vent
										&& ((c == device.Cell && way == Arena::Opposite(device.Way))
											|| (c == device.EndCell && way == Arena::Opposite(device.OutWay))));
							});
				};

				for (int z = 0; z < arena.Depth; ++z)
				{
					for (int x = 0; x < arena.Width; ++x)
					{
						for (int way = 0; way < 4; ++way)
						{
							if (const glm::ivec2 c(x, z); arena.IsOpen(c) && arena.At(c).Slant == Arena::None
								&& !arena.IsOpen(c + Arena::Ways[std::size_t(way)]) && !isUsed(c, way))
							{
								faces.push_back({ c, way });
							}
						}
					}
				}

				std::shuffle(faces.begin(), faces.end(), random);
				int left = static_cast<int>(faces.size()) / 2;

				for (std::size_t i = 0; i < faces.size() && left > 0; ++i)
				{
					Arena::Cell& cell = arena.At(faces[i].Cell);
					const std::size_t way = std::size_t(faces[i].Way);
					const std::uint32_t before = cell.White[way];
					const int low = arena.BandOf(float(cell.Floor) + 0.01f);
					const int high = arena.BandOf(float(cell.Ceiling) - 0.01f);

					// All of it, or else only the lower or the upper half.
					for (const auto& [from, to] : { std::pair(low, high), std::pair(low, (low + high) / 2), std::pair((low + high) / 2 + 1, high) })
					{
						for (int band = from; band <= to; ++band)
						{
							cell.White[way] |= 1u << band & ~cell.Window[way];
						}

						if (cell.White[way] == before || Works(about))
						{
							break;
						}

						cell.White[way] = before;
					}

					left -= cell.White[way] != before ? 1 : 0;
				}
			}

			// Nothing is there, or goes through it, or stands right next to it.
			bool IsBare(const glm::ivec2& c) const
			{
				const auto isNear = [&](const glm::ivec2& other)
				{
					return std::abs(c.x - other.x) + std::abs(c.y - other.y) < 2;
				};

				if (!arena.IsGround(c) || arena.At(c).Slant != Arena::None || arena.At(c).WhiteFloor || arena.At(c).Taken
					|| arena.At(c).Floor < arena.At(arena.Entry.Cell).Floor - 3 || std::any_of(used.begin(), used.end(), isNear))
				{
					return false;
				}

				const glm::vec3 middle = arena.Middle(c);
				const Arena::Box box{ middle + glm::vec3(-1.6f, 0.1f, -1.6f),
					{ middle.x + 1.6f, float(arena.At(c).Ceiling), middle.z + 1.6f } };
				const auto meets = [&](const glm::vec3& from, const glm::vec3& to)
				{
					return box.Meets({ glm::min(from, to) - 0.5f, glm::max(from, to) + 0.5f });
				};
				return std::none_of(arena.Ducts.begin(), arena.Ducts.end(),
						   [&](const Arena::Box& duct)
						   {
							   return box.Meets(duct);
						   })
					&& std::none_of(arena.Devices.begin(), arena.Devices.end(),
						[&](const Arena::Device& device)
						{
							return isNear(device.Cell) || isNear(device.EndCell)
								|| (device.Kind == Kind::Stream
									&& meets(device.From, device.From + Arena::Along(device.Way) * (float(arena.Width) * Arena::CellSize)));
						})
					&& std::none_of(arena.Jobs.begin(), arena.Jobs.end(),
						[&](const Arena::Job& job)
						{
							return job.Kind == JobKind::Ray && (meets(job.Source, job.Turns[0]) || meets(job.Turns[1], job.Position));
						});
			}

			std::vector<glm::ivec2> FindBare()
			{
				std::vector<glm::ivec2> cells;

				for (int z = 0; z < arena.Depth; ++z)
				{
					for (int x = 0; x < arena.Width; ++x)
					{
						if (IsBare({ x, z }))
						{
							cells.emplace_back(x, z);
						}
					}
				}

				std::shuffle(cells.begin(), cells.end(), random);
				return cells;
			}

			// Those in the way of a ray, or rather some where it takes something to get to.
			bool AddSentries(std::uint32_t about)
			{
				const int start = arena.RegionOf(arena.Entry.Cell);
				std::vector<glm::ivec2> cells = FindBare();
				std::stable_partition(cells.begin(), cells.end(),
					[&](const glm::ivec2& c)
					{
						return arena.RegionOf(c) != start;
					});
				cells.insert(cells.begin(), inRay.begin(), inRay.end());
				const std::size_t most = std::max(inRay.size() + 1, std::size_t(Pick(2, 4)));
				Arena::Job job;
				job.Kind = JobKind::Sentries;

				for (std::size_t i = 0; i < cells.size() && job.Points.size() < most; ++i)
				{
					const glm::ivec2 c = cells[i];

					if (i >= inRay.size() && (!IsBare(c) || glm::length(glm::vec2(c - arena.Entry.Cell)) < 2.9f))
					{
						continue;
					}

					const glm::vec2 to = glm::vec2(arena.Entry.Cell - c);
					job.Points.push_back(arena.Middle(c));
					job.Facings.push_back(std::abs(to.x) > std::abs(to.y) ? glm::vec3(to.x > 0.0f ? 1.0f : -1.0f, 0.0f, 0.0f)
																		  : glm::vec3(0.0f, 0.0f, to.y > 0.0f ? 1.0f : -1.0f));
					job.Regions.push_back(arena.RegionOf(c));
					used.push_back(c);
				}

				if (job.Points.empty())
				{
					return false;
				}

				job.Region = job.Regions.front();
				job.Position = job.Points.front();
				job.Cell = Arena::CellOf(job.Position);
				arena.Jobs.push_back(std::move(job));
				arena.ExitNeeds = (1u << arena.Jobs.size()) - 1u;
				return Works(about);
			}

			// Cubes to throw at them.
			void AddDispenser(std::uint32_t about)
			{
				const int start = arena.RegionOf(arena.Entry.Cell);

				for (const glm::ivec2& c : arena.Dispensers.empty() ? FindBare() : std::vector<glm::ivec2>{})
				{
					if (arena.RegionOf(c) != start || arena.At(c).Ceiling < arena.At(c).Floor + 7)
					{
						continue;
					}

					arena.Dispensers.push_back(c);
					arena.At(c).Taken = true;

					if (Works(about))
					{
						used.push_back(c);
						return;
					}

					arena.Dispensers.pop_back();
					arena.At(c).Taken = false;
				}
			}

			// On white, so a rift can take it elsewhere, and where it does not get one around the idea.
			void AddGel(std::uint32_t about)
			{
				const bool green = Pick(0, 1) == 1;

				for (const glm::ivec2& c : FindBare())
				{
					if (arena.At(c).Ceiling < arena.At(c).Floor + 9)
					{
						continue;
					}

					for (const bool isGreen : { green, !green })
					{
						arena.At(c).WhiteFloor = true;
						Arena::Device source;
						source.Kind = Kind::GelSource;
						source.Green = isGreen;
						source.Cell = source.EndCell = c;
						source.From = arena.Middle(c);
						arena.Devices.push_back(source);

						if (Works(about))
						{
							used.push_back(c);
							return;
						}

						arena.Devices.pop_back();
						arena.At(c).WhiteFloor = false;
					}
				}
			}

			int Pick(int low, int high) { return low + static_cast<int>(random() % static_cast<std::uint32_t>(high - low + 1)); }

			// All of the rooms are laid out one way around.
			glm::ivec2 C(int x, int z) const { return { mirrored ? arena.Width - 1 - x : x, z }; }

			int W(int way) const { return mirrored && way < 2 ? Arena::Opposite(way) : way; }

			void Size(int width, int depth)
			{
				arena.Width = width;
				arena.Depth = depth;
				arena.Cells.assign(std::size_t(width * depth), {});
			}

			void Fill(int x0, int z0, int x1, int z1, int floor, bool water = false)
			{
				for (int z = z0; z <= z1; ++z)
				{
					for (int x = x0; x <= x1; ++x)
					{
						Arena::Cell& cell = arena.At(C(x, z));
						cell.Open = true;
						cell.Water = water;
						cell.Floor = floor;
						cell.Ceiling = ceiling;
					}
				}
			}

			// The water is below all ground. From then on there are grounds, and heights to paint.
			void Finish()
			{
				int lowest = 0;

				for (const Arena::Cell& cell : arena.Cells)
				{
					lowest = cell.Open && !cell.Water ? std::min(lowest, cell.Floor) : lowest;
				}

				arena.Water = lowest - 4;

				for (Arena::Cell& cell : arena.Cells)
				{
					cell.Floor = cell.Water ? arena.Water : cell.Floor;
				}

				arena.Base = arena.Water - Arena::WaterDepth;
				arena.Base -= ((arena.Base % Arena::BandHeight) + Arena::BandHeight) % Arena::BandHeight;
				FindRegions(arena);
			}

			void Whiten(int x, int z, int way, int low, int high)
			{
				for (int band = arena.BandOf(float(low) + 0.01f); band <= arena.BandOf(float(high) - 0.01f); ++band)
				{
					arena.At(C(x, z)).White[std::size_t(W(way))] |= 1u << band;
				}
			}

			void Enter(int x)
			{
				arena.Entry = { C(x, 0), Back };
				Take(arena.Entry.Cell);
				Darken(arena.Entry);
			}

			void Leave(int x, int z, int way)
			{
				arena.Exit = { C(x, z), W(way) };
				Take(arena.Exit.Cell);
				Darken(arena.Exit);
			}

			// Somewhere in the last row.
			void LeaveAhead()
			{
				const int x = Pick(0, arena.Width - 1);
				const int way = x == 0 && Pick(0, 1) == 1 ? Left : x == arena.Width - 1 && Pick(0, 1) == 1 ? Right : Ahead;
				Leave(x, arena.Depth - 1, way);
			}

			void Darken(const Arena::Door& door)
			{
				const int floor = arena.At(door.Cell).Floor;

				for (int band = arena.BandOf(float(floor)); band <= arena.BandOf(float(floor) + 4.99f); ++band)
				{
					arena.At(door.Cell).White[std::size_t(door.Way)] &= ~(1u << band);
				}
			}

			// Nothing else may stand there.
			void Take(const glm::ivec2& c)
			{
				failed = failed || std::find(used.begin(), used.end(), c) != used.end();
				used.push_back(c);
			}

			Arena::Job& AddJob(JobKind kind, int x, int z)
			{
				const glm::ivec2 c = C(x, z);
				Take(c);
				arena.At(c).Taken = true;
				Arena::Job job;
				job.Kind = kind;
				job.Cell = c;
				job.Region = arena.RegionOf(c);
				job.Position = arena.Middle(c);
				arena.Jobs.push_back(std::move(job));
				return arena.Jobs.back();
			}

			// Some ground, water, and more ground that something is needed to get to.
			void Shores(int width, int near, int gap, int far)
			{
				Size(width, near + gap + far);
				Fill(0, 0, width - 1, near - 1, 0);
				Fill(0, near, width - 1, near + gap - 1, 0, true);
				Fill(0, near + gap, width - 1, arena.Depth - 1, 0);
			}

			// The white wall behind the way in, over where it is dark, to be thrown out of.
			void WhitenBack(int from)
			{
				for (int x = from; x < arena.Width; ++x)
				{
					Whiten(x, 0, Back, 8, ceiling);
				}
			}

			// --- The ideas ---

			// A cube has to get over the water, and so does who carries it.
			std::uint32_t Crossing()
			{
				const int width = Pick(5, 7);
				const int near = Pick(3, 4);
				ceiling = 4 * Pick(3, 4);
				Shores(width, near, Pick(2, 4), 3);
				Finish();
				Enter(Pick(1, width - 2));
				LeaveAhead();
				const glm::ivec2 dispenser = C(0, near - 1);
				Take(dispenser);
				arena.At(dispenser).Taken = true;
				arena.Dispensers.push_back(dispenser);
				AddJob(JobKind::Plate, Pick(0, width - 1), arena.Depth - 2);
				Whiten(width - 1, near - 1, Right, 0, 4);

				for (int x = 0; x < width; ++x)
				{
					Whiten(x, arena.Depth - 1, Ahead, 0, 4);
				}

				Darken(arena.Exit);
				return Bit(Move::Hop);
			}

			// Down into a pit, and out of the wall up behind.
			std::uint32_t LongJump()
			{
				const int width = Pick(5, 7);
				const int drop = 4 * Pick(2, 3);
				ceiling = 16;
				Size(width, 8);
				Fill(0, 0, width - 1, 1, 0);
				Fill(0, 2, width - 1, 2, -drop);
				Fill(0, 3, width - 1, drop > 8 ? 4 : 3, 0, true);
				Fill(0, drop > 8 ? 5 : 4, width - 1, 7, 2 * Pick(-1, 0));
				Finish();
				Enter(Pick(0, width - 1));
				LeaveAhead();
				AddJob(JobKind::Button, Pick(0, width - 1), 7);

				for (int x = 0; x < width; ++x)
				{
					arena.At(C(x, 2)).WhiteFloor = true;
				}

				WhitenBack(0);
				return Bit(Move::Fling);
			}

			// The same out of a slanted panel, which throws higher and further.
			std::uint32_t Ramp()
			{
				const int width = Pick(5, 7);
				const int slant = Pick(1, width - 2);
				ceiling = 16;
				Size(width, 8);
				Fill(0, 0, width - 1, 1, 0);
				Fill(0, 2, width - 1, 2, -4 * Pick(2, 3));
				Fill(0, 3, width - 1, 4, 0, true);
				Fill(0, 5, width - 1, 7, 2 * Pick(0, 2));
				arena.At(C(slant, 0)).Slant = Back;
				Finish();
				Enter(Pick(0, 1) == 0 ? 0 : width - 1);
				Take(C(slant, 0));
				LeaveAhead();
				AddJob(JobKind::Button, (slant + Pick(1, width - 1)) % width, 6); // Not where one comes down.
				arena.At(C(slant, 2)).WhiteFloor = true;
				return Bit(Move::SlantFling);
			}

			// A ray that comes in on one side, and what it is for around the corner.
			std::uint32_t Ray()
			{
				const int width = Pick(5, 7);
				const int near = Pick(3, 4);
				const int depth = near + Pick(3, 4);
				const int lane = Pick(1, 2);
				const int row = Pick(1, near - 1);
				ceiling = 4 * Pick(3, 4);
				Size(width, depth);
				Fill(0, 0, width - 1, near - 1, 0);
				Fill(0, near, 2, depth - 1, 0);
				Finish();
				Enter(width - 1);
				Leave(0, depth - 1, Left);
				Whiten(0, row, Left, 0, 4);
				Whiten(lane, 0, Back, 0, 4);
				FindSpots(arena);

				if (arena.Spots.size() != 2)
				{
					return 0;
				}

				const bool backFirst = arena.Spots[0].Way == Back;
				const Arena::Spot& in = arena.Spots[backFirst ? 1 : 0];
				const Arena::Spot& out = arena.Spots[backFirst ? 0 : 1];
				Arena::Job job;
				job.Kind = JobKind::Ray;
				job.Region = arena.RegionOf(arena.Entry.Cell);
				job.Regions = { job.Region };
				job.Turns = { in.Position, out.Position };
				job.Cell = C(lane, depth - 1);
				job.Position = { out.Position.x, out.Position.y, float(depth) * Arena::CellSize };
				job.Normal = -out.Normal;
				job.Source = in.Position + in.Normal * (float(width) * Arena::CellSize);
				job.SourceNormal = -in.Normal;
				arena.Jobs.push_back(std::move(job));

				// It burns its way through these.
				inRay.push_back(C(lane, near));

				if (Pick(0, 1) == 1)
				{
					inRay.push_back(C(lane, near + 2));
				}

				return 0;
			}

			// A stream that goes the wrong way, until it comes out of the wall behind.
			std::uint32_t Current()
			{
				const int width = Pick(5, 7);
				ceiling = 4 * Pick(3, 4);
				Shores(width, 3, Pick(2, 4), 3);
				Finish();
				Enter(Pick(0, 1));
				LeaveAhead();
				AddJob(JobKind::Button, Pick(0, width - 1), arena.Depth - 2);
				Whiten(width - 1, 2, Right, 0, 4);

				for (int x = 2; x < width - 1; ++x)
				{
					Whiten(x, 0, Back, 0, 4);
				}

				Arena::Device stream;
				stream.Kind = Kind::Stream;
				stream.Way = W(Right);
				stream.Cell = stream.EndCell = C(0, 2);
				stream.From = arena.Middle(stream.Cell) - Arena::Along(stream.Way) * (Arena::CellSize * 0.5f)
					+ glm::vec3(0.0f, 1.35f, 0.0f);
				arena.Devices.push_back(stream);
				return Bit(Move::TurnedStream);
			}

			// What turns the bridge on is up on a ledge.
			std::uint32_t Bridge()
			{
				const int width = Pick(5, 7);
				const int high = 4 * Pick(1, 2);
				ceiling = high + 8;
				Shores(width, 3, Pick(2, 4), 3);
				Fill(0, 0, 0, 2, high);
				Finish();
				Enter(Pick(2, width - 1));
				LeaveAhead();
				AddJob(JobKind::Button, 0, 0);
				Whiten(0, 1, Left, high, ceiling);
				Whiten(0, 2, Left, high, ceiling);
				Whiten(width - 1, 1, Right, 0, 4);
				const int x = Pick(2, width - 2);
				const glm::vec3 half = Arena::Along(Ahead) * (Arena::CellSize * 0.5f);
				Arena::Device bridge;
				bridge.Kind = Kind::Bridge;
				bridge.Way = Ahead;
				bridge.Cell = C(x, 2);
				bridge.EndCell = C(x, arena.Depth - 2);
				bridge.From = arena.Middle(bridge.Cell) + half;
				bridge.To = arena.Middle(bridge.EndCell) - half;
				bridge.Needs = 1u;
				arena.Devices.push_back(bridge);
				return Bit(Move::Hop) | Bit(Move::Bridge);
			}

			// Two ledges, one for the button and one for the way out.
			std::uint32_t Climb()
			{
				const int width = Pick(5, 6);
				const int depth = Pick(7, 8);
				const int first = 4 * Pick(1, 2);
				const int second = 4 * Pick(1, 2);
				ceiling = std::max(first, second) + 8;
				Size(width, depth);
				Fill(0, 0, width - 1, depth - 1, 0);
				Fill(0, 1, 0, depth - 4, first);
				Fill(0, depth - 1, width - 1, depth - 1, second);
				Finish();
				Enter(Pick(1, width - 1));
				const bool right = Pick(0, 1) == 1;
				Leave(right ? width - 1 : 0, depth - 1, right ? Right : Left);
				AddJob(JobKind::Button, 0, 1);

				for (int z = 2; z <= depth - 4; ++z)
				{
					Whiten(0, z, Left, first, ceiling);
				}

				for (int x = 1; x < width - 1; ++x)
				{
					Whiten(x, depth - 1, Ahead, second, ceiling);
				}

				Whiten(width - 1, 2, Right, 0, 4);
				return Bit(Move::Hop);
			}

			// Up onto a tower first, and then down from it and over the water.
			std::uint32_t Plunge()
			{
				const int width = Pick(5, 7);
				const int high = 4 * Pick(3, 4);
				ceiling = high + 8;
				Shores(width, 3, 2, 3);
				Fill(0, 0, 0, 1, high); // Too far back to jump over from.
				Finish();
				Enter(Pick(2, width - 1));
				LeaveAhead();
				AddJob(JobKind::Button, 0, 0);

				Whiten(0, 0, Left, high, ceiling);
				Whiten(0, 1, Left, high, ceiling);
				arena.At(C(1, 1)).WhiteFloor = true;
				arena.At(C(0, 2)).WhiteFloor = true;
				WhitenBack(1);
				return Bit(Move::Hop) | Bit(Move::Fling);
			}

			// Some shores, with a button up on a ledge that only rifts lead to.
			void Ledge(int near, int gap, int high)
			{
				Shores(Pick(5, 7), near, gap, 3);
				Fill(0, 0, 0, 1, high);
				Finish();
				AddJob(JobKind::Button, 0, 0);
				Whiten(0, 1, Left, high, ceiling);
				Whiten(arena.Width - 1, 2, Right, 0, 4);
				LeaveAhead();
			}

			// A vent on this side that blows out over the water.
			std::uint32_t Suction()
			{
				ceiling = 16;
				Ledge(4, Pick(3, 4), 4);
				const int out = Pick(2, arena.Width - 3);
				Enter(out == 2 ? arena.Width - 1 : 1);
				Arena::Device vent;
				vent.Kind = Kind::Vent;
				vent.Cell = C(arena.Width - 1, 3);
				vent.Way = W(Left);
				vent.From = arena.Middle(vent.Cell) - Arena::Along(vent.Way) * (Arena::CellSize * 0.5f - Arena::MouthFromWall)
					+ glm::vec3(0.0f, 1.4f, 0.0f);
				vent.EndCell = C(out, 0);
				vent.OutWay = Ahead;
				vent.To = arena.Middle(vent.EndCell) - Arena::Along(Ahead) * (Arena::CellSize * 0.5f - Arena::MouthFromWall);
				vent.To.y = 5.5f + 0.5f * float(Pick(0, 4));
				const float angle = 0.1f * float(Pick(3, 7));
				const float speed = float(Pick(13, 22));
				vent.Velocity = Arena::Along(Ahead) * (speed * std::cos(angle)) + glm::vec3(0.0f, speed * std::sin(angle), 0.0f);
				Take(vent.Cell);
				Take(C(arena.Width - 2, 3));
				arena.At(vent.Cell).Taken = true;

				if (!LayArenaTube(arena, vent,
						[](const Arena::Box&)
						{
							return false;
						}))
				{
					failed = true;
					return 0;
				}

				const std::vector<Arena::Box> tube = ArenaTube(vent.Path);
				arena.Ducts.insert(arena.Ducts.end(), tube.begin(), tube.end());

				arena.Devices.push_back(std::move(vent));
				return Bit(Move::Hop) | Bit(Move::Vent);
			}

			// Green gel to run on, and red at its end to leap off.
			std::uint32_t Runway()
			{
				ceiling = 4 * Pick(4, 5);
				Ledge(5, Pick(3, 6), 4 * Pick(1, 2));
				const int x = Pick(2, arena.Width - 2);
				Enter(x == 2 ? arena.Width - 1 : 1);
				Arena::Device run;
				run.Kind = Kind::LeapRun;
				run.Way = Ahead;
				run.Cell = C(x, 1);
				run.EndCell = C(x, 4);
				run.From = arena.Middle(run.Cell) - Arena::Along(Ahead) * 1.9f;
				run.To = arena.Middle(run.EndCell) + Arena::Along(Ahead) * 1.95f;

				for (int z = 1; z <= 4; ++z)
				{
					Take(C(x, z));
					arena.At(C(x, z)).Taken = true;
				}

				arena.Devices.push_back(run);
				return Bit(Move::Hop) | Bit(Move::Leap);
			}

			// A fling onto an island, and a pad from there.
			std::uint32_t Relay()
			{
				const int width = Pick(5, 6);
				const int island = 3 + Pick(1, 2);
				const int past = island + 3 + Pick(2, 3);
				ceiling = 16;
				Size(width, past + 2);
				Fill(0, 0, width - 1, 1, 0);
				Fill(0, 2, width - 1, 2, -4 * Pick(2, 3));
				Fill(0, 3, width - 1, past - 1, 0, true);
				Fill(0, island, width - 1, island + 2, 0);
				Fill(0, past, width - 1, past + 1, 2 * Pick(0, 2));
				Finish();
				Enter(Pick(0, width - 1));
				LeaveAhead();

				for (int x = 0; x < width; ++x)
				{
					arena.At(C(x, 2)).WhiteFloor = true;
				}

				WhitenBack(0);
				Arena::Device pad;
				pad.Kind = Kind::Pad;
				pad.Cell = C(Pick(0, 1) * (width - 1), island + 2);
				pad.EndCell = C(Pick(1, width - 2), past);
				pad.From = arena.Middle(pad.Cell);
				pad.To = arena.Middle(pad.EndCell);
				Take(pad.Cell);
				arena.At(pad.Cell).Taken = true;
				arena.Devices.push_back(pad);
				return Bit(Move::Fling) | Bit(Move::Pad);
			}

			// Somebody may be watching.
			void AddWindow()
			{
				for (int tries = 0; tries < 40; ++tries)
				{
					const glm::ivec2 c(Pick(0, arena.Width - 1), Pick(1, arena.Depth - 1));
					const int way = Pick(0, 2);
					const glm::ivec2 behind = c + Arena::Ways[std::size_t(way)];
					Arena::Cell& cell = arena.At(c);
					const int band = arena.BandOf(float(cell.Floor) + (cell.Water ? 3.0f : 4.9f)) + 1;

					// Out of the room, away from the way out, and where nothing is white.
					if (!cell.Open || arena.Inside(behind) || cell.Slant != Arena::None || band >= arena.BandOf(float(ceiling) - 0.01f)
						|| (cell.White[std::size_t(way)] >> band & 1u) != 0
						|| glm::length(glm::vec2(c - arena.Exit.Cell)) < 2.5f)
					{
						continue;
					}

					cell.Window[std::size_t(way)] |= 1u << band;
					glm::vec3 middle = arena.Middle(c) + Arena::Along(way) * Arena::CellSize;
					middle.y = float(arena.Base + band * Arena::BandHeight) + float(Arena::BandHeight) * 0.5f;
					arena.Windows.push_back(middle);
					arena.WindowWays.push_back(way);
					return;
				}
			}

			Arena& arena;
			std::mt19937 random;
			bool mirrored = false;
			bool failed = false;
			int ceiling = 8;
			std::vector<glm::ivec2> used;
			std::vector<glm::ivec2> inRay; // Where sentries block one.

		};

	} // namespace

	Arena MakePocket(std::uint32_t seed, const std::deque<Arena::Puzzle>& last, const std::deque<Arena::Traits>& lastLarge,
		const std::atomic<bool>* cancel)
	{
		std::mt19937 random(seed);
		std::vector<Puzzle> ideas;

		for (int i = int(Puzzle::None) + 1; i < int(Puzzle::Count); ++i)
		{
			if (std::find(last.begin(), last.end(), Puzzle(i)) == last.end())
			{
				ideas.push_back(Puzzle(i));
			}
		}

		std::shuffle(ideas.begin(), ideas.end(), random);
		auto style = Arena::Biome(random() % std::uint32_t(Arena::Biome::Count));

		if (!lastLarge.empty() && style == lastLarge.back().Style)
		{
			style = Arena::Biome((int(style) + 1) % int(Arena::Biome::Count));
		}

		// Another size or place for things, and then another idea.
		constexpr int TriesEach = 60;

		for (const Puzzle idea : ideas)
		{
			for (int tries = 0; tries < TriesEach && !(cancel && *cancel); ++tries)
			{
				Arena arena;
				arena.Idea = idea;
				arena.Style = style;

				if (PocketMaker(arena, random()).Make())
				{
					return arena;
				}
			}
		}

		return {};
	}

	const char* GetName(Arena::Puzzle puzzle)
	{
		constexpr std::array names{ "large", "crossing", "long-jump", "ramp", "ray", "current", "bridge", "climb", "plunge",
			"suction", "runway", "relay" };
		return names[std::size_t(puzzle)];
	}

} // namespace Portals
