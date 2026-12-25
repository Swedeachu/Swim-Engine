#include "Racing/Byways.h"

#include "Racing/CourseFile.h"
#include "Engine/Math/Dice.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace TakedownRush
{

	namespace
	{

		const glm::vec3 Up(0.0f, 1.0f, 0.0f);

		glm::mat3 Turned(float yaw)
		{
			const float c = std::cos(yaw);
			const float s = std::sin(yaw);
			return { { c, 0.0f, -s }, { 0.0f, 1.0f, 0.0f }, { s, 0.0f, c } };
		}

		float YawTo(const glm::vec3& front) { return std::atan2(front.x, front.z); }

		struct Spot
		{
			int Path = -1;
			int Index = 0;
			float Lateral = 0.0f;
			float Distance = 1e9f;
		};

		// Where on this race's roads a point of the map is.
		Spot Nearest(const Track& track, const glm::vec2& at)
		{
			Spot best;

			for (int p = 0; p < track.GetPathCount(); ++p)
			{
				const auto& samples = track.GetPath(p).Samples;

				for (std::size_t i = 0; i < samples.size(); ++i)
				{
					const TrackSample& s = samples[i];
					const glm::vec2 off = at - glm::vec2(s.Position.x, s.Position.z);
					const float d = glm::length(off);

					if (d < best.Distance)
					{
						best = { p, static_cast<int>(i), glm::dot(off, glm::normalize(glm::vec2(s.Right.x, s.Right.z))), d };
					}
				}
			}

			return best;
		}

		struct Shape
		{
			glm::vec2 Half;
			float Tall;
		};

		Shape ShapeOf(LooseKind kind)
		{
			switch (kind)
			{
			case LooseKind::Board: return { { 2.2f, 0.4f }, 2.9f };
			case LooseKind::HotDogCart: return { { 1.2f, 0.7f }, 2.3f };
			case LooseKind::Stall: return { { 1.4f, 0.9f }, 2.4f };
			case LooseKind::Crates: return { { 1.0f, 0.7f }, 1.5f };
			case LooseKind::Workbench: return { { 1.3f, 0.5f }, 1.6f };
			case LooseKind::Barrels: return { { 0.9f, 0.7f }, 1.0f };
			case LooseKind::Cafe: return { { 1.1f, 1.1f }, 2.4f };
			case LooseKind::Sawhorse: return { { 1.2f, 0.35f }, 1.1f };
			case LooseKind::Hay: return { { 1.1f, 0.6f }, 1.5f };
			case LooseKind::Boxes: return { { 0.9f, 0.6f }, 1.2f };
			case LooseKind::ToolCart: return { { 0.6f, 0.45f }, 1.1f };
			case LooseKind::Count: break;
			}

			return { { 0.8f, 0.8f }, 1.0f };
		}

		const std::vector<LooseKind>& ThingsOf(WayStyle style)
		{
			using K = LooseKind;
			static const std::vector<K> none;
			static const std::vector<K> market{ K::HotDogCart, K::Stall, K::Crates, K::Cafe, K::Stall, K::Boxes };
			static const std::vector<K> stairs{ K::Cafe, K::HotDogCart, K::Cafe, K::Stall };
			static const std::vector<K> dirt{ K::Hay, K::Crates, K::Barrels, K::Sawhorse, K::Hay };
			static const std::vector<K> workshop{ K::Workbench, K::ToolCart, K::Barrels, K::Boxes, K::Workbench, K::Sawhorse };
			static const std::vector<K> boards{ K::Cafe, K::HotDogCart, K::Boxes, K::Cafe, K::Barrels };
			static const std::vector<K> yard{ K::Barrels, K::Crates, K::Sawhorse, K::Boxes, K::ToolCart };

			switch (style)
			{
			case WayStyle::Market: return market;
			case WayStyle::Stairs: return stairs;
			case WayStyle::Dirt: return dirt;
			case WayStyle::Workshop: return workshop;
			case WayStyle::Boardwalk: return boards;
			case WayStyle::Yard: return yard;
			case WayStyle::Street: break;
			}

			return none;
		}

		// Nothing stands on a slope, by a ramp's lip or where it would block a landing.
		bool Level(const TrackPath& path, int index)
		{
			const int n = static_cast<int>(path.Samples.size());

			for (int k = std::max(index - 22, 0); k <= std::min(index + 10, n - 1); ++k)
			{
				if (path.Samples[static_cast<std::size_t>(k)].Flags & (TrackJump | TrackGap))
				{
					return false;
				}
			}

			return std::abs(path.Samples[static_cast<std::size_t>(index)].Forward.y) < 0.05f;
		}

	} // namespace

	const char* WayName(WayStyle style)
	{
		constexpr const char* names[] = { "street", "market", "stairs", "dirt", "workshop", "boardwalk", "yard" };
		return names[static_cast<int>(style)];
	}

	CourseExtras PlaceExtras(const Track& track)
	{
		CourseExtras out;
		const CourseDesign& design = track.GetDesign();
		const auto stand = [](const TrackSample& s, float lateral) { return s.Position + s.Right * lateral; };

		for (std::size_t k = 0; k < design.Boards.size(); ++k)
		{
			const Spot spot = Nearest(track, design.Boards[k]);

			if (spot.Path < 0 || spot.Distance > 40.0f)
			{
				continue; // On a road that is shut in this race.
			}

			const TrackSample& s = track.GetPath(spot.Path).Samples[static_cast<std::size_t>(spot.Index)];

			if (std::abs(spot.Lateral) > s.HalfWidth)
			{
				continue;
			}

			LooseThing thing;
			thing.Kind = LooseKind::Board;
			thing.Board = static_cast<int>(k);
			thing.Half = ShapeOf(thing.Kind).Half;
			thing.Tall = ShapeOf(thing.Kind).Tall;
			thing.At = stand(s, std::clamp(spot.Lateral, thing.Half.x + 0.2f - s.HalfWidth, s.HalfWidth - thing.Half.x - 0.2f));
			thing.Yaw = YawTo(-s.Forward);
			out.Things.push_back(thing);

			if (s.Flags & (TrackGap | TrackJump))
			{
				out.Faults.push_back("billboard " + std::to_string(k) + " stands on a ramp or over a gap");
			}
		}

		const auto& road = track.Main().Samples;
		const int count = static_cast<int>(road.size());

		for (std::size_t k = 0; k < design.Targets.size(); ++k)
		{
			int nearest = -1;
			float distance = 40.0f;

			for (int i = 0; i < count; ++i)
			{
				const glm::vec3& at = road[static_cast<std::size_t>(i)].Position;
				const float d = std::hypot(at.x - design.Targets[k].At.x, at.z - design.Targets[k].At.y);

				if (d < distance)
				{
					distance = d;
					nearest = i;
				}
			}

			if (nearest < 0)
			{
				continue; // On a road that is shut in this race.
			}

			const TrackSample& meant = road[static_cast<std::size_t>(nearest)];
			const float wanted = glm::dot(glm::vec3(design.Targets[k].At.x, 0.0f, design.Targets[k].At.y) - glm::vec3(meant.Position.x, 0.0f, meant.Position.z), meant.Right) > 0.0f ? 1.0f : -1.0f;
			bool placed = false;

			// Where a road leaves on this route the sign moves along to the next stretch of barrier,
			// and across only if there is none for a long way.
			for (int step = 0; step < 240 && !placed; ++step)
			{
				const int off = (step % 120 + 1) / 2 * (step % 2 ? 1 : -1);
				const float side = step < 120 ? wanted : -wanted;
				const TrackSample& s = road[static_cast<std::size_t>((nearest + off + count) % count)];

				if (s.Flags & (TrackGap | TrackJump | (side > 0.0f ? TrackNoWallRight | TrackArrowsRight : TrackNoWallLeft | TrackArrowsLeft)))
				{
					continue;
				}

				TargetSpot target;
				target.Id = static_cast<int>(k);
				target.Name = design.Targets[k].Name;
				target.At = stand(s, side * s.HalfWidth);
				target.In = -s.Right * side;
				target.Along = s.Distance;
				out.Targets.push_back(target);
				placed = true;
			}

			if (!placed)
			{
				out.Faults.push_back("takedown spot " + design.Targets[k].Name + " has no barrier to stand on");
			}
		}

		for (int p = 1; p < track.GetPathCount(); ++p)
		{
			const TrackPath& path = track.GetPath(p);
			const auto& kinds = ThingsOf(path.Style);

			if (kinds.empty())
			{
				continue;
			}

			Engine::Dice dice{ track.GetSeed() * 31u + static_cast<std::uint32_t>(p) * 7919u + 5u };
			float side = 1.0f;
			int number = 0;

			for (float along = 58.0f; along < path.Length - 58.0f; along += dice.Range(5.0f, 9.5f), side = -side, ++number)
			{
				const int index = static_cast<int>(along / path.Spacing);
				const TrackSample& s = path.Samples[static_cast<std::size_t>(index)];

				if (!Level(path, index) || s.OpenRight - s.OpenLeft < s.HalfWidth * 1.9f)
				{
					continue;
				}

				LooseThing thing;
				thing.Kind = kinds[static_cast<std::size_t>(dice.Pick(static_cast<int>(kinds.size())))];
				thing.Half = ShapeOf(thing.Kind).Half;
				thing.Tall = ShapeOf(thing.Kind).Tall;
				// Along the edges, every fourth one out in the middle.
				const float lateral = number % 4 == 2 ? dice.Range(-1.6f, 1.6f) : side * (s.HalfWidth - thing.Half.x - dice.Range(0.2f, 1.3f));
				thing.At = stand(s, lateral);
				thing.Yaw = YawTo(number % 4 == 2 ? -s.Forward : -s.Right * side) + dice.Range(-0.35f, 0.35f);
				const bool crowded = std::any_of(out.Things.begin(), out.Things.end(), [&](const LooseThing& other) { return glm::distance(other.At, thing.At) < 4.6f; });

				if (!crowded)
				{
					out.Things.push_back(thing);
				}
			}
		}

		return out;
	}

	std::string SuggestExtras(const Track& track)
	{
		std::string out = "\t\"boards\": [";
		char text[96];
		int count = 0;
		const auto board = [&](const TrackSample& s, float lateral)
		{
			const glm::vec3 at = s.Position + s.Right * lateral;
			std::snprintf(text, sizeof(text), "%s[%.0f, %.0f]", count++ ? ", " : "", at.x, at.z);
			out += text;
		};

		// One on every shortcut and two along each other way round...
		for (int p = 1; p < track.GetRoadCount(); ++p)
		{
			const TrackPath& path = track.GetPath(p);

			if (path.Shut && !path.Joins)
			{
				continue;
			}

			for (const float share : path.Shut ? std::vector<float>{ 0.32f, 0.7f } : std::vector<float>{ 0.56f })
			{
				int index = static_cast<int>(share * static_cast<float>(path.Samples.size()));

				for (int step = 0; step < 40 && !Level(path, index); ++step)
				{
					index = std::min(index + 1, static_cast<int>(path.Samples.size()) - 30);
				}

				const TrackSample& s = path.Samples[static_cast<std::size_t>(index)];
				board(s, (share < 0.5f ? 1.0f : -1.0f) * (s.HalfWidth - 2.6f));
			}
		}

		// ...and five on the shoulder of the main road, clear of forks and ramps.
		const auto& main = track.Main().Samples;
		const int n = static_cast<int>(main.size());
		const auto quiet = [&](int i, float room)
		{
			const glm::vec3 at = main[static_cast<std::size_t>(i)].Position;
			const float along = main[static_cast<std::size_t>(i)].Distance;

			if (track.InStunt(along) || !Level(track.Main(), i) || along < 200.0f || along > track.GetLength() - 120.0f)
			{
				return false;
			}

			for (int p = 1; p < track.GetRoadCount(); ++p)
			{
				const TrackPath& path = track.GetPath(p);

				if (glm::distance(path.Samples.front().Position, at) < room || (path.Joins && glm::distance(path.Samples.back().Position, at) < room))
				{
					return false;
				}
			}

			return true;
		};

		for (int k = 0; k < 5; ++k)
		{
			for (int step = 0; step < n / 6; ++step)
			{
				const int i = (static_cast<int>((static_cast<float>(k) + 0.35f) / 5.0f * static_cast<float>(n)) + step) % n;

				if (quiet(i, 95.0f) && std::abs(main[static_cast<std::size_t>(i)].Curvature) < 0.004f)
				{
					board(main[static_cast<std::size_t>(i)], (k % 2 == 0 ? 1.0f : -1.0f) * (main[static_cast<std::size_t>(i)].HalfWidth - 2.5f));
					break;
				}
			}
		}

		out += "],\n\t\"targets\": [";
		// Takedown spots: outside the tightest bends, well apart.
		std::vector<int> order;

		for (int i = 0; i < n; ++i)
		{
			order.push_back(i);
		}

		std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return std::abs(main[static_cast<std::size_t>(a)].Curvature) > std::abs(main[static_cast<std::size_t>(b)].Curvature); });
		std::vector<int> chosen;

		for (const int i : order)
		{
			const float along = main[static_cast<std::size_t>(i)].Distance;
			const bool near = std::any_of(chosen.begin(), chosen.end(),
				[&](int c)
				{
					const float d = std::abs(along - main[static_cast<std::size_t>(c)].Distance);
					return std::min(d, track.GetLength() - d) < track.GetLength() * 0.18f;
				});

			if (!near && quiet(i, 60.0f) && !(main[static_cast<std::size_t>(i)].Flags & TrackTunnel))
			{
				const TrackSample& s = main[static_cast<std::size_t>(i)];
				const glm::vec3 at = s.Position - s.Right * (s.Curvature > 0.0f ? 1.0f : -1.0f) * (s.HalfWidth - 0.5f);
				std::snprintf(text, sizeof(text), "%s{\"at\": [%.0f, %.0f], \"name\": \"\"}", chosen.empty() ? "" : ", ", at.x, at.z);
				out += text;
				chosen.push_back(i);

				if (chosen.size() == 3)
				{
					break;
				}
			}
		}

		return out + "],\n";
	}

	const char* LooseName(LooseKind kind)
	{
		static constexpr const char* names[] = { "Board", "Hot Dog Cart", "Stall", "Crates", "Workbench", "Barrels", "Cafe", "Sawhorse", "Hay", "Boxes", "Tool Cart" };
		static_assert(std::size(names) == static_cast<std::size_t>(LooseKind::Count));
		return names[static_cast<std::size_t>(kind)];
	}

	const std::vector<int>& PiecesOf(LooseKind kind)
	{
		static const std::array<std::vector<int>, static_cast<std::size_t>(LooseKind::Count)> pieces{ {
			{ 1, 2, 1, 2, 1, 2, 0, 0, 0 },	   // Board
			{ 3, 4, 5, 6, 6, 6, 4, 1, 5 },	   // Hot dog cart
			{ 7, 0, 0, 8, 8, 0, 8, 0 },		   // Stall
			{ 0, 0, 0, 0, 0, 0, 0 },		   // Crates
			{ 0, 9, 9, 0, 5, 9 },			   // Workbench
			{ 10, 10, 10 },					   // Barrels
			{ 3, 0, 0, 0, 5 },				   // Cafe
			{ 2, 0, 0, 2 },					   // Sawhorse
			{ 11, 11, 11, 11 },				   // Hay
			{ 8, 8, 8, 8 },					   // Boxes
			{ 1, 9, 9, 4, 9 },				   // Tool cart
		} };
		return pieces[static_cast<std::size_t>(kind)];
	}

} // namespace TakedownRush
