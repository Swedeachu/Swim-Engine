#include "Game/Scenes/PortalEndless.h"
#include "Game/Scenes/PortalEndlessShared.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <functional>
#include <queue>
#include <utility>

// The trails from what turns signals on to what they work: the cheapest way from each job to
// all that needs it, over floors and along walls, drawn as a tree. They rather stay beside
// walls, and go around water on them. Where there is no way around, they dip under it and
// come up again. Each signal has a lane of its own, so trails run next to each other.
namespace Game
{

	using namespace PortalEndlessDetail;

	namespace
	{

		constexpr float FillSeconds = 0.35f; // However long it is.
		constexpr float DrainSeconds = 0.2f;
		constexpr float LeastSpeed = 60.0f;
		constexpr float ShowDistance = 70.0f;
		constexpr float Lifted = 0.005f;
		constexpr float UnderWater = -0.4f;
		constexpr float LaneFrom = -1.75f; // From the middle of a cell, both ways.
		constexpr float WallFrom = 1.0f;   // Along walls, above the foot of each band of them,
		constexpr float WallBelow = 0.35f; // with this much of the wall below that,
		constexpr float WallAbove = 1.2f;  // and above.
		constexpr float OverDoor = 7.0f;   // There are frames and lamps there.
		constexpr float TurnHeight = FrameHeight + 0.15f; // Where trails turn over the exit,
		constexpr float TurnGap = 0.17f;				  // each this much over the next.
		constexpr int Levels = 20;
		constexpr glm::vec3 Up{ 0.0f, 1.0f, 0.0f };

		// A floor (Way is none), or a wall of a cell at one of its levels.
		struct Node
		{
			glm::ivec2 Cell{ 0 };
			int Way = Arena::None;
			int Level = 0;

			bool IsFloor() const { return Way == Arena::None; }
		};

		struct Path
		{
			struct Piece
			{
				glm::vec3 From{ 0.0f };
				glm::vec3 To{ 0.0f };
				glm::vec3 Normal{ 0.0f, 1.0f, 0.0f };
				bool Hidden = false;
			};
			std::vector<Piece> Pieces;
			glm::vec3 At{ 0.0f };

			void To(const glm::vec3& next, const glm::vec3& normal, bool hidden = false)
			{
				while (glm::distance(At, next) > 0.01f)
				{
					const glm::vec3 way = glm::normalize(next - At);

					if (!Pieces.empty() && glm::dot(Pieces.back().Normal, normal) > 0.99f && Pieces.back().Hidden == hidden)
					{
						Piece& last = Pieces.back();
						const glm::vec3 before = glm::normalize(last.To - last.From);

						// Straight on is still the same piece.
						if (glm::dot(before, way) > 0.999f)
						{
							last.To = At = next;
							return;
						}

						// Straight back takes away from it.
						if (glm::dot(before, way) < -0.999f)
						{
							if (glm::dot(next - last.From, before) > 0.01f)
							{
								last.To = At = next;
								return;
							}

							At = last.From;
							Pieces.pop_back();
							continue;
						}
					}

					Pieces.push_back({ At, next, normal, hidden });
					At = next;
				}
			}
		};

		// Where trails can go in an arena, and how they look going there.
		class Ways
		{

		  public:

			explicit Ways(const Arena& arena)
				: arena(arena), spans(Count(), -1)
			{
				for (std::size_t i = 0; i < spans.size(); ++i)
				{
					if (const Node node = NodeOf(i); !node.IsFloor())
					{
						spans[i] = static_cast<signed char>(FindSpan(node));
					}
				}
			}

			// Of the lane, from the first one.
			void SetOffset(float value) { offset = value; }

			std::size_t Count() const { return arena.Cells.size() * PerCell; }

			std::size_t IndexOf(const Node& node) const
			{
				const std::size_t cell = std::size_t(node.Cell.y * arena.Width + node.Cell.x);
				return cell * PerCell + (node.IsFloor() ? 0 : 1 + std::size_t(node.Way * Levels + node.Level));
			}

			Node NodeOf(std::size_t index) const
			{
				const int cell = int(index / PerCell);
				const int rest = int(index % PerCell);
				Node node;
				node.Cell = { cell % arena.Width, cell / arena.Width };

				if (rest > 0)
				{
					node.Way = (rest - 1) / Levels;
					node.Level = (rest - 1) % Levels;
				}

				return node;
			}

			bool IsThere(const Node& node) const
			{
				if (!arena.IsOpen(node.Cell) || arena.At(node.Cell).Slant != Arena::None)
				{
					return false;
				}

				return node.IsFloor() || SpanOf(node) >= 0;
			}

			// The level of a wall closest to a height, if it has any.
			std::optional<Node> Closest(const glm::ivec2& cell, int way, float height) const
			{
				std::optional<Node> best;

				for (int level = 0; level < Levels; ++level)
				{
					const Node node{ cell, way, level };

					if (IsThere(node) && (!best || std::abs(LevelAt(level) - height) < std::abs(LevelAt(best->Level) - height)))
					{
						best = node;
					}
				}

				return best;
			}

			void FindNext(const Node& node, std::vector<std::pair<Node, float>>& next) const
			{
				next.clear();
				const auto add = [&](const Node& to, float cost)
				{
					if (IsThere(to))
					{
						next.push_back({ to, cost });
					}
				};
				const glm::ivec2 c = node.Cell;

				if (node.IsFloor())
				{
					for (int way = 0; way < 4; ++way)
					{
						const glm::ivec2 other = c + Arena::Ways[std::size_t(way)];

						if (arena.IsOpen(other)
							&& std::max(HeightOf(c), HeightOf(other)) < float(std::min(arena.At(c).Ceiling, arena.At(other).Ceiling)) - 0.5f)
						{
							add({ other }, 1.0f + 0.3f * std::abs(HeightOf(other) - HeightOf(c)) + (arena.At(other).Water ? 60.0f : 0.0f)
									+ (arena.At(other).Taken ? 3.0f : 0.0f) + (IsBesideWall(other) ? 0.0f : 0.4f));
						}

						if (const auto wall = arena.At(c).Water ? std::nullopt : OffFloor(c, way))
						{
							add(*wall, 1.0f + 0.3f * (LevelAt(wall->Level) - HeightOf(c)));
						}

						// Over the edge, and down.
						for (int level = 0; level < Levels && !arena.At(c).Water && arena.IsOpen(other); ++level)
						{
							if (const Node wall{ other, Arena::Opposite(way), level }; IsBelowTop(wall))
							{
								add(wall, 1.0f + 0.3f * (HeightOf(c) - LevelAt(level)));
							}
						}
					}

					return;
				}

				const int way = node.Way;
				const glm::ivec2 behind = c + Arena::Ways[std::size_t(way)];

				for (const int by : { -1, 1 })
				{
					const Node other{ c, way, node.Level + by };

					if (other.Level >= 0 && other.Level < Levels && SpanOf(other) == SpanOf(node))
					{
						add(other, 1.2f);
					}
				}

				if (const auto up = OffFloor(c, way); !arena.At(c).Water && up && up->Level == node.Level)
				{
					add({ c }, 1.0f + 0.3f * (LevelAt(node.Level) - HeightOf(c)));
				}

				if (IsBelowTop(node))
				{
					add({ behind }, 1.0f + 0.3f * (HeightOf(behind) - LevelAt(node.Level)));
				}

				for (int side = 0; side < 4; ++side)
				{
					if (side / 2 == way / 2)
					{
						continue;
					}

					const glm::ivec2 beside = c + Arena::Ways[std::size_t(side)];
					add({ c, side, node.Level }, 1.3f);

					if (!IsAirAt(beside, node.Level))
					{
						continue;
					}

					add({ beside, way, node.Level }, 1.1f);

					if (const glm::ivec2 around = beside + Arena::Ways[std::size_t(way)]; IsAirAt(around, node.Level))
					{
						add({ around, Arena::Opposite(side), node.Level }, 1.3f);
					}
				}
			}

			void Follow(Path& path, const Node& from, const Node& to) const
			{
				if (from.IsFloor() && to.IsFloor())
				{
					const glm::vec3 next = PointOf(to);
					const glm::vec3 along(float(to.Cell.x - from.Cell.x), 0.0f, float(to.Cell.y - from.Cell.y));
					const glm::vec3 border = arena.Middle(from.Cell) + along * (Arena::CellSize * 0.5f);
					const glm::vec3 edge(along.x != 0.0f ? border.x : next.x, path.At.y, along.x != 0.0f ? next.z : border.z);
					path.To(edge, Up, arena.At(from.Cell).Water);
					path.To({ edge.x, next.y, edge.z }, next.y > edge.y ? -along : along);
					path.To(next, Up, arena.At(to.Cell).Water);
					return;
				}

				if (from.IsFloor() || to.IsFloor())
				{
					// Up a wall from its foot, or onto what it ends at the top of.
					const Node& wall = from.IsFloor() ? to : from;
					const glm::ivec2 floor = from.IsFloor() ? from.Cell : to.Cell;
					const glm::vec3 normal = -Arena::Along(wall.Way);
					const bool hidden = arena.At(floor).Water;
					glm::vec3 foot = PointOf(wall);
					foot.y = HeightOf(floor);
					path.To(foot, from.IsFloor() ? Up : normal, from.IsFloor() && hidden);
					path.To(PointOf(to), from.IsFloor() ? normal : Up, to.IsFloor() && hidden);
					return;
				}

				const glm::vec3 normal = -Arena::Along(from.Way);

				if (from.Way != to.Way)
				{
					// Around a corner: one of the cell's own, or one that juts out between two.
					const bool isInner = from.Cell == to.Cell;
					const glm::vec3 side = isInner ? Arena::Along(to.Way) : -Arena::Along(to.Way);
					glm::vec3 corner = arena.Middle(from.Cell) + (Arena::Along(from.Way) + side) * (Arena::CellSize * 0.5f);
					corner.y = path.At.y;
					path.To(corner, normal);
				}

				path.To(PointOf(to), -Arena::Along(to.Way));
			}

			// Where it goes through.
			glm::vec3 PointOf(const Node& node) const
			{
				const glm::vec3 middle = arena.Middle(node.Cell);
				const float lane = LaneFrom + offset;

				if (node.IsFloor())
				{
					return { middle.x + lane, HeightOf(node.Cell), middle.z + lane };
				}

				const glm::vec3 along = Arena::Along(node.Way);
				const glm::vec3 across = glm::abs(glm::vec3(along.z, 0.0f, along.x));
				glm::vec3 point = middle + along * (Arena::CellSize * 0.5f) + across * lane;
				point.y = LevelAt(node.Level) + offset;
				return point;
			}

			float HeightOf(const glm::ivec2& c) const
			{
				return float(arena.At(c).Floor) + (arena.At(c).Water ? UnderWater : 0.0f);
			}

		  private:

			static constexpr std::size_t PerCell = 1 + 4 * std::size_t(Levels);

			float LevelAt(int level) const { return float(arena.Base + level * Arena::BandHeight) + WallFrom; }

			bool HasWindow(const glm::ivec2& c, int way, int level) const
			{
				return level < 32 && (arena.At(c).Window[std::size_t(way)] >> level & 1u) != 0;
			}

			// Which solid part of its wall it is on (negative: none).
			int SpanOf(const Node& node) const { return arena.Inside(node.Cell) ? spans[IndexOf(node)] : -1; }

			int FindSpan(const Node& node) const
			{
				if (!arena.IsOpen(node.Cell) || HasWindow(node.Cell, node.Way, node.Level))
				{
					return -1;
				}

				const float height = LevelAt(node.Level);

				for (const Arena::Door& door : { arena.Entry, arena.Exit })
				{
					if (door.Cell == node.Cell && door.Way == node.Way && height < float(arena.At(node.Cell).Floor) + OverDoor)
					{
						return -1;
					}
				}

				const auto spans = arena.WallOf(node.Cell, node.Way);

				for (std::size_t i = 0; i < spans.size(); ++i)
				{
					if (height - WallBelow >= float(spans[i].x) && height + WallAbove <= float(spans[i].y))
					{
						return int(i);
					}
				}

				return -1;
			}

			// Out of the floor of a cell to the lowest level of its wall.
			std::optional<Node> OffFloor(const glm::ivec2& c, int way) const
			{
				for (int level = std::max(arena.BandOf(float(arena.At(c).Floor)), 0); level < Levels; ++level)
				{
					if (HasWindow(c, way, level))
					{
						return std::nullopt;
					}

					if (SpanOf({ c, way, level }) == 0)
					{
						return Node{ c, way, level };
					}

					if (LevelAt(level) > float(arena.At(c).Floor) + 6.0f)
					{
						return std::nullopt;
					}
				}

				return std::nullopt;
			}

			// Nothing but wall from there up to the floor behind it.
			bool IsBelowTop(const Node& node) const
			{
				const glm::ivec2 behind = node.Cell + Arena::Ways[std::size_t(node.Way)];
				return arena.IsGround(behind) && SpanOf(node) == 0 && SpanOf({ node.Cell, node.Way, std::min(node.Level + 1, Levels - 1) }) != 0
					&& arena.At(behind).Floor < arena.At(node.Cell).Ceiling - 1;
			}

			bool IsAirAt(const glm::ivec2& c, int level) const
			{
				const float height = LevelAt(level);
				return arena.IsOpen(c) && height - WallBelow > float(arena.At(c).Floor) && height + WallAbove < float(arena.At(c).Ceiling);
			}

			bool IsBesideWall(const glm::ivec2& c) const
			{
				return std::any_of(Arena::Ways.begin(), Arena::Ways.end(),
					[&](const glm::ivec2& way)
					{
						return !arena.IsOpen(c + way) || arena.At(c + way).Floor > arena.At(c).Floor + 1;
					});
			}

			const Arena& arena;
			float offset = 0.0f;
			std::vector<signed char> spans; // By node.

		};

		int WayOf(const glm::vec3& direction)
		{
			int best = 0;

			for (int way = 1; way < 4; ++way)
			{
				best = glm::dot(Arena::Along(way), direction) > glm::dot(Arena::Along(best), direction) ? way : best;
			}

			return best;
		}

	} // namespace

	void PortalEndless::BuildTrails(Chamber& chamber)
	{
		using Kind = Arena::DeviceKind;
		const Arena& arena = chamber.Plan;
		Ways ways(arena);

		for (std::size_t source = 0; source < arena.Jobs.size(); ++source)
		{
			const Arena::Job& job = arena.Jobs[source];
			const float offset = TrailGap * float(source);
			ways.SetOffset(offset);
			const glm::vec3 position = job.Points.empty() ? job.Position : job.Points.front();
			const bool isRay = job.Kind == Arena::JobKind::Ray;
			const glm::ivec2 cell = Arena::CellOf(isRay ? position + job.Normal * 0.5f : position);

			if (!arena.IsOpen(cell))
			{
				continue;
			}

			// From under what does the job, to where the ways start.
			Path first;
			first.At = position;
			Node start{ cell };

			if (const auto wall = isRay ? ways.Closest(cell, WayOf(-job.Normal), position.y) : std::nullopt)
			{
				start = *wall;
				const glm::vec3 point = ways.PointOf(start);
				first.To({ position.x, point.y, position.z }, job.Normal);
				first.To(point, job.Normal);
			}
			else
			{
				const glm::vec3 point = ways.PointOf(start);
				const bool hidden = arena.At(cell).Water;

				if (isRay)
				{
					first.To({ position.x, point.y, position.z }, job.Normal);
				}

				first.At.y = point.y;
				first.To({ point.x, point.y, first.At.z }, Up, hidden);
				first.To(point, Up, hidden);
			}

			// The cheapest way from there to everywhere.
			std::vector<float> costs(ways.Count(), 1.0e9f);
			std::vector<std::size_t> before(ways.Count(), None);
			std::vector<std::pair<Node, float>> next;
			using Step = std::pair<float, std::size_t>;
			std::priority_queue<Step, std::vector<Step>, std::greater<>> open;
			costs[ways.IndexOf(start)] = 0.0f;
			open.push({ 0.0f, ways.IndexOf(start) });

			while (!open.empty())
			{
				const auto [cost, index] = open.top();
				open.pop();

				if (cost > costs[index])
				{
					continue;
				}

				ways.FindNext(ways.NodeOf(index), next);

				for (const auto& [node, more] : next)
				{
					if (const std::size_t other = ways.IndexOf(node); cost + more < costs[other])
					{
						costs[other] = cost + more;
						before[other] = index;
						open.push({ cost + more, other });
					}
				}
			}

			// Everything it works, and how it gets there from the last of the ways.
			struct End
			{
				Node Last;
				std::function<void(Path&)> Arrive;
			};
			std::vector<End> ends;

			// The others that belong to it, too.
			for (std::size_t other = 1; other < job.Points.size(); ++other)
			{
				const glm::vec3 at = job.Points[other];
				ends.push_back({ { Arena::CellOf(at) }, [at](Path& path)
					{
						path.To({ path.At.x, path.At.y, at.z }, Up);
						path.To({ at.x, path.At.y, at.z }, Up);
					} });
			}

			if (arena.ExitNeeds >> source & 1u)
			{
				// Up the door's frame in its own lane, across above the door, and up to its lamp.
				// The lanes are in the lamps' order: the first one's turns last, so none cross.
				const int lamp = std::popcount(arena.ExitNeeds & ((1u << source) - 1u));
				const int lamps = std::popcount(arena.ExitNeeds);
				ends.push_back({ { arena.Exit.Cell }, [&arena, lamp, lamps](Path& path)
					{
						const glm::vec3 out = Arena::Along(arena.Exit.Way);
						const glm::vec3 across = glm::abs(glm::vec3(out.z, 0.0f, out.x));
						const glm::vec3 middle = arena.Middle(arena.Exit.Cell);
						const float left = Arena::CellSize * 0.5f - FrameOut + glm::dot(middle - path.At, out);
						path.To(path.At + out * left, Up);
						path.To(path.At + Up * (middle.y + TurnHeight + TurnGap * float(lamps - 1 - lamp) - path.At.y), -out);
						const float at = SignStep * (float(lamp) - 0.5f * float(lamps - 1));
						path.To(path.At + across * (glm::dot(middle - path.At, across) + at), -out);
						path.To(path.At + Up * (middle.y + SignHeight - path.At.y), -out);
					} });
			}

			for (const Arena::Device& device : arena.Devices)
			{
				if ((device.Needs >> source & 1u) == 0)
				{
					continue;
				}

				const bool isStream = device.Kind == Kind::Stream;
				const bool isOnWall = isStream || device.Kind == Kind::Vent;
				const glm::ivec2 at = isStream ? device.EndCell : device.Cell;
				const int back = Arena::Opposite(device.Way);

				if (const auto wall = isOnWall ? ways.Closest(at, back, device.From.y) : std::nullopt)
				{
					// Behind it.
					glm::vec3 middle = arena.Middle(at) + Arena::Along(back) * (Arena::CellSize * 0.5f);
					middle.y = device.From.y;
					ends.push_back({ *wall, [middle, normal = Arena::Along(device.Way)](Path& path)
						{
							path.To({ middle.x, path.At.y, middle.z }, normal);
							path.To(middle, normal);
						} });
					continue;
				}

				// To the middle of one side of it, or the edge it starts from.
				const bool isOver = device.Kind == Kind::Bridge || device.Kind == Kind::Walkway || device.Kind == Kind::Platform;
				const glm::vec3 along = Arena::Along(device.Way);
				const float reach = isOver ? Arena::CellSize * 0.5f : -(device.Kind == Kind::Updraft ? 1.5f : 0.7f);
				const glm::vec3 middle = arena.Middle(at);
				const float aside = offset - 0.3f;
				ends.push_back({ { at }, [=](Path& path)
					{
						const glm::vec3 way = isOver ? along : glm::vec3(0.0f, 0.0f, 1.0f);
						const glm::vec3 across = glm::abs(glm::vec3(way.z, 0.0f, way.x));
						path.To(path.At + across * (glm::dot(middle - path.At, across) + aside), Up);
						path.To(path.At + way * (glm::dot(middle - path.At, way) + reach), Up);
					} });
			}

			std::erase_if(ends,
				[&](const End& end)
				{
					return !arena.IsOpen(end.Last.Cell) || costs[ways.IndexOf(end.Last)] > 1.0e8f;
				});
			std::sort(ends.begin(), ends.end(),
				[&](const End& a, const End& b)
				{
					return costs[ways.IndexOf(a.Last)] < costs[ways.IndexOf(b.Last)];
				});

			std::vector<std::vector<TrailPiece>> drawn; // From where they start, all the way.

			for (const End& end : ends)
			{
				std::vector<Node> nodes{ end.Last };

				for (std::size_t at = before[ways.IndexOf(end.Last)]; at != None; at = before[at])
				{
					nodes.push_back(ways.NodeOf(at));
				}

				std::reverse(nodes.begin(), nodes.end());
				Path path = first;

				for (std::size_t i = 1; i < nodes.size(); ++i)
				{
					ways.Follow(path, nodes[i - 1], nodes[i]);
				}

				end.Arrive(path);
				Trail trail;
				trail.Source = source;
				std::vector<TrailPiece> whole;

				for (const Path::Piece& piece : path.Pieces)
				{
					whole.push_back({ At(chamber, FromArena(chamber, piece.From)), At(chamber, FromArena(chamber, piece.To)),
						Along(chamber, piece.Normal), piece.Hidden });
					trail.Length += glm::distance(piece.From, piece.To);
				}

				// What others have in common with it is drawn already.
				std::size_t same = 0;
				float within = 0.0f;

				for (const auto& other : drawn)
				{
					std::size_t i = 0;
					float shared = 0.0f;

					for (; i < std::min(whole.size(), other.size()); ++i)
					{
						const glm::vec3 a = whole[i].To - whole[i].From;
						const glm::vec3 b = other[i].To - other[i].From;

						if (glm::distance(whole[i].From, other[i].From) > 0.01f || glm::dot(glm::normalize(a), glm::normalize(b)) < 0.999f
							|| glm::dot(whole[i].Normal, other[i].Normal) < 0.99f || whole[i].Hidden != other[i].Hidden)
						{
							break;
						}

						if (glm::distance(whole[i].To, other[i].To) > 0.01f)
						{
							shared = std::min(glm::length(a), glm::length(b));
							break;
						}
					}

					if (i > same || (i == same && shared > within))
					{
						same = i;
						within = shared;
					}
				}

				for (std::size_t i = 0; i < whole.size(); ++i)
				{
					TrailPiece piece = whole[i];
					const float length = glm::distance(piece.From, piece.To);

					if (i < same)
					{
						trail.Before += length;
						continue;
					}

					if (i == same && within > 0.0f)
					{
						trail.Before += within;

						if (length - within < 0.01f)
						{
							continue;
						}

						piece.From = glm::mix(piece.From, piece.To, within / length);
					}

					trail.Pieces.push_back(piece);
				}

				// A branch either goes on the way the other one came, or turns off from it.
				if (!trail.Pieces.empty())
				{
					const std::size_t last = within > 0.0f ? same : same - 1;
					trail.Turns = !drawn.empty() && last < whole.size()
						&& glm::dot(whole[last].Normal, trail.Pieces.front().Normal) > 0.9f;
					chamber.Trails.push_back(std::move(trail));
				}

				drawn.push_back(std::move(whole));
			}
		}
	}

	void PortalEndless::UpdateTrails(Chamber& chamber, float dt)
	{
		const glm::vec3& eye = player->GetEye();
		const auto toArray = [](const glm::vec3& v)
		{
			return Engine::EnergySurfaces::Float3{ v.x, v.y, v.z };
		};

		for (Trail& trail : chamber.Trails)
		{
			const bool on = chamber.IsOn(1u << trail.Source);
			const float speed = std::max(trail.Length / (on ? FillSeconds : DrainSeconds), LeastSpeed);
			trail.Front = std::clamp(trail.Front + (on ? speed : -speed) * dt, 0.0f, trail.Length);

			if (!energy || !chamber.Ready)
			{
				continue;
			}

			const glm::vec3 color = SignalColor(trail.Source);
			float start = trail.Before;

			for (std::size_t i = 0; i < trail.Pieces.size(); ++i)
			{
				const TrailPiece& piece = trail.Pieces[i];
				const float length = glm::distance(piece.From, piece.To);
				const glm::vec3 along = (piece.To - piece.From) / length;
				const auto isFlat = [&](std::size_t other)
				{
					return glm::dot(trail.Pieces[other].Normal, piece.Normal) > 0.9f;
				};

				// Each corner belongs to the piece that gets there. Where the face changes both
				// go on to where they meet, off their faces.
				const bool late = i > 0 ? isFlat(i - 1) : trail.Turns;
				const bool last = i + 1 == trail.Pieces.size();
				const float before = late ? TrailHalf : i > 0 ? -Lifted : 0.0f;
				const float after = last ? 0.0f : isFlat(i + 1) ? TrailHalf : Lifted;
				const glm::vec3 from = piece.From + along * before;
				const glm::vec3 to = piece.To + along * after;
				const glm::vec3 half = (to - from) * 0.5f;

				if (!piece.Hidden && glm::dot(half, along) > 0.005f && glm::distance(eye, from + half) - length < ShowDistance)
				{
					Engine::EnergySurfaces::Surface surface;
					surface.Type = Engine::EnergySurfaces::Kind::Trail;
					surface.Center = toArray(from + half + piece.Normal * Lifted);
					surface.Right = toArray(glm::cross(along, piece.Normal) * TrailHalf);
					surface.Forward = toArray(half);
					surface.Color = toArray(color);
					surface.Accent = toArray(color);
					surface.Flow = 3.0f;
					surface.Start = start + before;
					surface.Front = trail.Front >= trail.Length ? 1.0e6f : trail.Front;
					energy->Surfaces.push_back(surface);
				}

				start += length;
			}
		}
	}

} // namespace Game
