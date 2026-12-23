#include "Game/Racing/Byways.h"

#include "Game/Racing/CourseFile.h"
#include "Game/Racing/SceneryProps.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace Game::Racing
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

		// Repeats, whatever the order things are asked in.
		struct Dice
		{
			std::uint32_t State;

			float Next()
			{
				State ^= State << 13;
				State ^= State >> 17;
				State ^= State << 5;
				return static_cast<float>(State & 0xffffffu) / 16777216.0f;
			}

			float Range(float lo, float hi) { return lo + (hi - lo) * Next(); }
			int Pick(int count) { return std::min(static_cast<int>(Next() * static_cast<float>(count)), count - 1); }
		};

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

			Dice dice{ track.GetSeed() * 31u + static_cast<std::uint32_t>(p) * 7919u + 5u };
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

	FlatMesh BuildLoose(LooseKind kind)
	{
		FlatMesh m;
		const glm::mat3 r(1.0f);
		const auto box = [&](glm::vec3 at, glm::vec3 half, int swatch) { m.Box(at, half, r, swatch); };
		const auto post = [&](float x, float z, float y0, float y1, float radius, int swatch) { m.Cylinder({ x, (y0 + y1) * 0.5f, z }, Up, radius, (y1 - y0) * 0.5f, 8, swatch, swatch); };
		const auto wheel = [&](float x, float y, float z, float radius, int swatch) { m.Cylinder({ x, y, z }, { 1, 0, 0 }, radius, 0.05f, 14, EnvTire, swatch); };
		// Stripes of cloth, sloping down to the front.
		const auto awning = [&](float half, float depth, float y, float drop, int one, int two)
		{
			constexpr int Stripes = 8;

			for (int k = 0; k < Stripes; ++k)
			{
				const float x0 = glm::mix(-half, half, static_cast<float>(k) / Stripes);
				const float x1 = glm::mix(-half, half, static_cast<float>(k + 1) / Stripes);
				const int swatch = k % 2 ? one : two;
				m.Quad({ x0, y, -depth }, { x1, y, -depth }, { x1, y - drop, depth }, { x0, y - drop, depth }, swatch, &Up);
				const glm::vec3 down(0, -1, 0);
				m.Quad({ x0, y - 0.03f, -depth }, { x1, y - 0.03f, -depth }, { x1, y - drop - 0.03f, depth }, { x0, y - drop - 0.03f, depth }, swatch, &down);
				const glm::vec3 front(0, 0, 1);
				m.Quad({ x0, y - drop, depth }, { x1, y - drop, depth }, { x1, y - drop - 0.2f, depth + 0.01f }, { x0, y - drop - 0.2f, depth + 0.01f }, swatch, &front);
			}
		};
		const auto crate = [&](glm::vec3 at, float half)
		{
			box(at, glm::vec3(half - 0.03f), EnvWoodDark);

			for (const float y : { -1.0f, 0.0f, 1.0f })
			{
				box(at + glm::vec3(0, y * (half - 0.07f), 0), { half, 0.06f, half }, EnvWood);
			}

			for (const float x : { -1.0f, 1.0f })
			{
				for (const float z : { -1.0f, 1.0f })
				{
					box(at + glm::vec3(x * (half - 0.03f), 0, z * (half - 0.03f)), { 0.045f, half + 0.005f, 0.045f }, EnvWood);
				}
			}
		};

		switch (kind)
		{
		case LooseKind::Board:
			// A timber frame on two A-shaped legs, sandbags on the feet; the print goes on later.
			for (const float x : { -1.5f, 1.5f })
			{
				box({ x, 1.4f, -0.08f }, { 0.07f, 1.4f, 0.07f }, EnvWood);
				m.Box({ x, 0.75f, -0.4f }, { 0.05f, 0.86f, 0.05f }, glm::mat3(glm::vec3(1, 0, 0), glm::vec3(0, 0.92f, 0.38f), glm::vec3(0, -0.38f, 0.92f)), EnvWoodDark);
				box({ x, 0.1f, -0.45f }, { 0.3f, 0.1f, 0.3f }, EnvSand);
			}

			box({ 0, BoardFace.x, 0.0f }, { BoardFace.y + 0.08f, BoardFace.z + 0.08f, 0.05f }, EnvWoodDark);
			box({ 0, BoardFace.x + BoardFace.z + 0.13f, 0.02f }, { BoardFace.y + 0.12f, 0.06f, 0.09f }, EnvBlackPaint);

			for (int k = -4; k <= 4; ++k)
			{
				// Bulbs along the top.
				box({ static_cast<float>(k) * 0.5f, BoardFace.x + BoardFace.z + 0.24f, 0.05f }, glm::vec3(0.055f), k % 2 ? EnvNeonYellow : EnvLampHead);
			}

			break;
		case LooseKind::HotDogCart:
			box({ 0, 0.72f, 0 }, { 1.0f, 0.34f, 0.5f }, EnvRedPaint);
			box({ 0, 1.09f, 0 }, { 1.06f, 0.04f, 0.56f }, EnvMetal);
			box({ 0, 0.72f, 0.51f }, { 0.94f, 0.09f, 0.01f }, EnvChevronYellow);
			box({ -0.45f, 1.24f, -0.1f }, { 0.35f, 0.12f, 0.3f }, EnvMetalDark);
			box({ 0.5f, 1.22f, -0.1f }, { 0.3f, 0.1f, 0.25f }, EnvGlassDark);
			wheel(-1.02f, 0.38f, 0.0f, 0.38f, EnvMetal);
			wheel(1.02f, 0.38f, 0.0f, 0.38f, EnvMetal);
			box({ 0, 0.2f, 0.42f }, { 0.05f, 0.2f, 0.05f }, EnvMetalDark);
			post(0.0f, 0.0f, 1.1f, 2.25f, 0.03f, EnvMetal);

			for (int k = 0; k < 8; ++k)
			{
				// The parasol, two colours round.
				const float a = static_cast<float>(k) * glm::quarter_pi<float>();
				const float b = a + glm::quarter_pi<float>();
				m.Tri({ 0, 2.4f, 0 }, { std::cos(a) * 1.15f, 2.02f, std::sin(a) * 1.15f }, { std::cos(b) * 1.15f, 2.02f, std::sin(b) * 1.15f }, k % 2 ? EnvRedPaint : EnvWhitePaint, &Up);
				const glm::vec3 down(0, -1, 0);
				m.Tri({ 0, 2.37f, 0 }, { std::cos(a) * 1.15f, 1.99f, std::sin(a) * 1.15f }, { std::cos(b) * 1.15f, 1.99f, std::sin(b) * 1.15f }, k % 2 ? EnvRedPaint : EnvWhitePaint, &down);
			}

			// The sausage on the roof of the grill, for everybody to see.
			m.Cylinder({ 0.0f, 1.56f, 0.3f }, { 1, 0, 0 }, 0.13f, 0.5f, 10, EnvRust, EnvRust, true);
			m.Cylinder({ 0.0f, 1.5f, 0.3f }, { 1, 0, 0 }, 0.19f, 0.42f, 10, EnvSand, EnvSand, true);
			break;
		case LooseKind::Stall:
			for (const float x : { -1.3f, 1.3f })
			{
				post(x, -0.75f, 0.0f, 2.35f, 0.04f, EnvWood);
				post(x, 0.7f, 0.0f, 1.95f, 0.04f, EnvWood);
			}

			awning(1.42f, 0.9f, 2.4f, 0.45f, EnvBillboard1, EnvWhitePaint);
			box({ 0, 0.82f, 0.1f }, { 1.3f, 0.05f, 0.6f }, EnvWood);
			box({ 0, 0.42f, 0.62f }, { 1.3f, 0.4f, 0.03f }, EnvWoodDark);

			for (int k = 0; k < 12; ++k)
			{
				// Fruit in trays.
				const int colors[] = { EnvRedPaint, EnvChevronYellow, EnvLeafLight, EnvBillboard2 };
				m.Cylinder({ -1.05f + 0.7f * static_cast<float>(k % 4), 0.97f, -0.25f + 0.32f * static_cast<float>(k / 4) }, Up, 0.24f, 0.1f, 8, colors[k % 4], colors[k % 4]);
			}

			break;
		case LooseKind::Crates:
			crate({ -0.5f, 0.42f, 0 }, 0.42f);
			crate({ 0.42f, 0.42f, 0.1f }, 0.42f);
			crate({ -0.08f, 1.16f, 0.02f }, 0.32f);
			break;
		case LooseKind::Workbench:
			box({ 0, 0.88f, 0 }, { 1.25f, 0.05f, 0.42f }, EnvWood);

			for (const float x : { -1.15f, 1.15f })
			{
				for (const float z : { -0.34f, 0.34f })
				{
					box({ x, 0.43f, z }, { 0.05f, 0.43f, 0.05f }, EnvMetalDark);
				}
			}

			box({ 0, 0.3f, 0 }, { 1.15f, 0.03f, 0.36f }, EnvMetalDark);
			box({ 0, 1.28f, -0.4f }, { 1.2f, 0.36f, 0.03f }, EnvWoodDark);
			box({ -0.75f, 1.05f, 0.05f }, { 0.22f, 0.13f, 0.18f }, EnvRedPaint);
			box({ 0.1f, 1.0f, 0.1f }, { 0.3f, 0.07f, 0.1f }, EnvMetal);
			m.Cylinder({ 0.75f, 1.06f, 0.0f }, { 1, 0, 0 }, 0.13f, 0.2f, 10, EnvContainer1, EnvMetal);

			for (int k = 0; k < 6; ++k)
			{
				box({ -0.95f + 0.36f * static_cast<float>(k), 1.32f, -0.35f }, { 0.03f, 0.16f + 0.03f * static_cast<float>(k % 3), 0.02f }, k % 2 ? EnvMetal : EnvCraneYellow);
			}

			box({ -0.4f, 0.45f, 0.0f }, { 0.35f, 0.13f, 0.25f }, EnvContainer2);
			break;
		case LooseKind::Barrels:
			for (int k = 0; k < 3; ++k)
			{
				const glm::vec3 at(-0.55f + 0.6f * static_cast<float>(k), 0.45f, k == 1 ? 0.32f : -0.2f);
				const int swatch = k == 0 ? EnvContainer0 : k == 1 ? EnvCraneYellow : EnvRust;
				m.Cylinder(at, Up, 0.29f, 0.45f, 14, swatch, EnvMetalDark, true);

				for (const float y : { -0.42f, -0.14f, 0.14f, 0.42f })
				{
					m.Cylinder(at + glm::vec3(0, y, 0), Up, 0.31f, 0.02f, 14, EnvMetalDark, EnvMetalDark, true);
				}
			}

			break;
		case LooseKind::Cafe:
			post(0, 0, 0.0f, 2.35f, 0.035f, EnvWhitePaint);
			m.Cylinder({ 0, 0.74f, 0 }, Up, 0.5f, 0.025f, 16, EnvWhitePaint, EnvWhitePaint);

			for (int k = 0; k < 8; ++k)
			{
				const float a = static_cast<float>(k) * glm::quarter_pi<float>();
				const float b = a + glm::quarter_pi<float>();
				const int swatch = k % 2 ? EnvAccent : EnvWhitePaint;
				m.Tri({ 0, 2.5f, 0 }, { std::cos(a) * 1.3f, 2.08f, std::sin(a) * 1.3f }, { std::cos(b) * 1.3f, 2.08f, std::sin(b) * 1.3f }, swatch, &Up);
				const glm::vec3 down(0, -1, 0);
				m.Tri({ 0, 2.47f, 0 }, { std::cos(a) * 1.3f, 2.05f, std::sin(a) * 1.3f }, { std::cos(b) * 1.3f, 2.05f, std::sin(b) * 1.3f }, swatch, &down);
			}

			for (int k = 0; k < 3; ++k)
			{
				const float a = 0.4f + static_cast<float>(k) * 2.094f;
				const glm::mat3 way = Turned(a);
				const glm::vec3 at = way * glm::vec3(0, 0, 0.86f);
				m.Box(at + glm::vec3(0, 0.45f, 0), { 0.21f, 0.025f, 0.21f }, way, EnvWood);
				m.Box(at + way * glm::vec3(0, 0.72f, 0.2f), { 0.21f, 0.2f, 0.02f }, way, EnvWood);

				for (const float x : { -0.17f, 0.17f })
				{
					for (const float z : { -0.17f, 0.17f })
					{
						m.Box(at + way * glm::vec3(x, 0.22f, z), { 0.018f, 0.22f, 0.018f }, way, EnvMetalDark);
					}
				}
			}

			break;
		case LooseKind::Sawhorse:
			for (const float y : { 0.55f, 0.92f })
			{
				for (int k = 0; k < 8; ++k)
				{
					box({ -1.05f + 0.3f * static_cast<float>(k), y, 0 }, { 0.15f, 0.12f, 0.025f }, k % 2 ? EnvBlackPaint : EnvChevronYellow);
				}
			}

			for (const float x : { -1.0f, 1.0f })
			{
				for (const float z : { -1.0f, 1.0f })
				{
					m.Box({ x, 0.5f, z * 0.16f }, { 0.04f, 0.54f, 0.03f }, glm::mat3(glm::vec3(1, 0, 0), glm::normalize(glm::vec3(0, 1, -z * 0.3f)), glm::normalize(glm::vec3(0, z * 0.3f, 1))), EnvWood);
				}

				box({ x, 1.12f, 0 }, { 0.09f, 0.07f, 0.07f }, EnvSodium);
			}

			break;
		case LooseKind::Hay:
			for (const glm::vec3& at : { glm::vec3(-0.55f, 0.36f, 0), glm::vec3(0.56f, 0.36f, 0.05f), glm::vec3(0.0f, 1.08f, 0.02f) })
			{
				box(at, { 0.53f, 0.35f, 0.42f }, EnvThatch);

				for (const float x : { -0.25f, 0.25f })
				{
					box(at + glm::vec3(x, 0, 0), { 0.015f, 0.36f, 0.43f }, EnvWoodDark);
				}
			}

			break;
		case LooseKind::Boxes:
			box({ -0.45f, 0.33f, 0 }, { 0.38f, 0.33f, 0.36f }, EnvSand);
			box({ 0.42f, 0.28f, 0.08f }, { 0.4f, 0.28f, 0.34f }, EnvStucco);
			box({ -0.1f, 0.9f, 0.04f }, { 0.34f, 0.26f, 0.3f }, EnvSand);
			box({ -0.45f, 0.665f, 0 }, { 0.38f, 0.004f, 0.05f }, EnvWood);
			box({ -0.1f, 1.164f, 0.04f }, { 0.34f, 0.004f, 0.05f }, EnvWood);
			break;
		case LooseKind::ToolCart:
			box({ 0, 0.58f, 0 }, { 0.5f, 0.42f, 0.32f }, EnvRedPaint);

			for (int k = 0; k < 4; ++k)
			{
				box({ 0, 0.26f + 0.2f * static_cast<float>(k), 0.33f }, { 0.44f, 0.08f, 0.012f }, EnvMetalDark);
				box({ 0, 0.3f + 0.2f * static_cast<float>(k), 0.35f }, { 0.3f, 0.012f, 0.015f }, EnvMetal);
			}

			box({ 0, 1.02f, 0 }, { 0.53f, 0.03f, 0.35f }, EnvBlackPaint);

			for (const float x : { -0.4f, 0.4f })
			{
				wheel(x, 0.09f, 0.22f, 0.09f, EnvMetal);
				wheel(x, 0.09f, -0.22f, 0.09f, EnvMetal);
			}

			break;
		case LooseKind::Count:
			break;
		}

		return m;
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

	FlatMesh BuildLoosePiece(int piece)
	{
		FlatMesh m;
		const glm::mat3 r(1.0f);
		const glm::vec3 none(0.0f);

		switch (piece)
		{
		case 0: m.Box(none, { 0.55f, 0.035f, 0.09f }, r, EnvWood); break;
		case 1: m.Box(none, { 0.5f, 0.38f, 0.03f }, r, EnvRedPaint); break;
		case 2: m.Box(none, { 0.42f, 0.3f, 0.03f }, r, EnvChevronYellow); break;
		case 3: m.Cone({ 0, -0.2f, 0 }, Up, 1.05f, 0.05f, 0.4f, 8, EnvWhitePaint); break;
		case 4: m.Cylinder(none, { 1, 0, 0 }, 0.34f, 0.05f, 12, EnvTire, EnvMetal); break;
		case 5: m.Box(none, { 0.4f, 0.03f, 0.28f }, r, EnvMetal); break;
		case 6: // A hot dog.
			m.Cylinder({ 0, 0.03f, 0 }, { 1, 0, 0 }, 0.1f, 0.3f, 8, EnvRust, EnvRust, true);
			m.Cylinder({ 0, -0.03f, 0 }, { 1, 0, 0 }, 0.14f, 0.24f, 8, EnvSand, EnvSand, true);
			break;
		case 7: // Awning.
			for (int k = 0; k < 6; ++k)
			{
				m.Box({ -0.75f + 0.3f * static_cast<float>(k), 0, 0 }, { 0.15f, 0.02f, 0.7f }, r, k % 2 ? EnvBillboard1 : EnvWhitePaint);
			}

			break;
		case 8: m.Box(none, { 0.3f, 0.22f, 0.26f }, r, EnvSand); break;
		case 9: m.Box(none, { 0.26f, 0.04f, 0.05f }, r, EnvMetal); break;
		case 10: m.Cylinder(none, Up, 0.29f, 0.45f, 12, EnvContainer0, EnvMetalDark, true); break;
		default: m.Box(none, { 0.4f, 0.26f, 0.32f }, r, EnvThatch); break;
		}

		return m;
	}

	namespace
	{

		// The bullseye: a disc on two posts behind the barrier, a name in lamps under it.
		void Bullseye(PropSink& sink, const TargetSpot& spot)
		{
			const glm::vec3 in = glm::normalize(glm::vec3(spot.In.x, 0.0f, spot.In.z));
			const glm::vec3 right = glm::normalize(glm::cross(Up, in)); // Of somebody looking at it.
			const glm::vec3 foot = spot.At - in * 2.0f;
			const float ground = std::min(sink.Ground(foot.x, foot.z), foot.y);
			FlatMesh& m = sink.Flat(foot);
			const glm::vec3 centre = foot + Up * 6.6f;

			for (const float x : { -1.6f, 1.6f })
			{
				const float top = foot.y + 5.2f;
				m.Cylinder({ foot.x + right.x * x - in.x * 0.3f, (ground - 0.5f + top) * 0.5f, foot.z + right.z * x - in.z * 0.3f }, Up, 0.13f, (top - ground + 0.5f) * 0.5f, 8, EnvMetalDark, EnvMetalDark);
			}

			constexpr int rings[] = { EnvBlackPaint, EnvRedPaint, EnvWhitePaint, EnvRedPaint, EnvWhitePaint, EnvRedPaint };

			for (int k = 0; k < 6; ++k)
			{
				m.Cylinder(centre + in * (0.05f * static_cast<float>(k)), in, 3.1f - 0.53f * static_cast<float>(k), 0.06f, 32, rings[k], rings[k]);
			}

			for (int k = 0; k < 20; ++k)
			{
				const float a = static_cast<float>(k) * glm::two_pi<float>() / 20.0f;
				m.Box(centre + in * 0.1f + (right * std::cos(a) + Up * std::sin(a)) * 3.0f, glm::vec3(0.1f), glm::mat3(1.0f), k % 2 ? EnvNeonYellow : EnvBeacon);
			}

			const glm::vec3 plate = foot + Up * 2.55f + in * 0.05f;
			m.Box(plate, { 4.4f, 0.75f, 0.07f }, Basis(right, Up), EnvBlackPaint);
			LampText(m, spot.Name.empty() ? "TAKEDOWN" : spot.Name, plate + in * 0.1f, right, Up, 8.3f, 1.05f, EnvNeonYellow);
			sink.Light(centre + in * 3.0f, { 1.0f, 0.5f, 0.3f }, 260.0f, 16.0f);
		}

	} // namespace

	int DressByways(const Track& track, PropSink& sink)
	{
		int props = 0;

		for (const TargetSpot& spot : PlaceExtras(track).Targets)
		{
			Bullseye(sink, spot);
			++props;
		}

		for (int p = 1; p < track.GetPathCount(); ++p)
		{
			const TrackPath& path = track.GetPath(p);

			if (path.Style == WayStyle::Street)
			{
				continue;
			}

			Dice dice{ track.GetSeed() * 17u + static_cast<std::uint32_t>(p) * 104729u + 3u };
			const int n = static_cast<int>(path.Samples.size());
			const auto at = [&](int i) -> const TrackSample& { return path.Samples[static_cast<std::size_t>(std::clamp(i, 0, n - 1))]; };
			const auto beside = [&](const TrackSample& s, float side, float out)
			{
				glm::vec3 point = s.Position + s.Right * side * (s.HalfWidth + out);
				return point;
			};
			// Clear of every other road, whatever its width.
			const auto alone = [&](const TrackSample& s, float side, float out)
			{
				if (s.OpenRight - s.OpenLeft < s.HalfWidth * 1.95f)
				{
					return false;
				}

				const glm::vec3 point = beside(s, side, out);

				for (int q = 0; q < track.GetRoadCount(); ++q)
				{
					if (q == p)
					{
						continue;
					}

					for (const TrackSample& other : track.GetPath(q).Samples)
					{
						const float dx = other.Position.x - point.x;
						const float dz = other.Position.z - point.z;
						const float room = other.HalfWidth + 3.2f;

						if (dx * dx + dz * dz < room * room)
						{
							return false;
						}
					}
				}

				return true;
			};
			const auto roofed = [&](int i) { return (at(i).Flags & TrackTunnel) != 0; };

			// The shed of a workshop: the middle of the way, unless that is a tunnel already.
			if (path.Style == WayStyle::Workshop && !path.Covered)
			{
				const int from = n * 34 / 100;
				const int to = n * 66 / 100;

				for (int i = from; i + 4 <= to; i += 4)
				{
					const TrackSample& a = at(i);
					const TrackSample& b = at(i + 4);

					if (!alone(a, 1.0f, 1.4f) || !alone(a, -1.0f, 1.4f) || !alone(b, 1.0f, 1.4f) || !alone(b, -1.0f, 1.4f))
					{
						continue;
					}

					FlatMesh& m = sink.Flat(a.Position);
					constexpr float Eaves = 5.2f;
					constexpr float Ridge = 7.2f;
					const glm::vec3 flat = glm::normalize(glm::vec3(a.Right.x, 0, a.Right.z));

					for (const float side : { -1.0f, 1.0f })
					{
						const glm::vec3 wa = beside(a, side, 1.3f);
						const glm::vec3 wb = beside(b, side, 1.3f);
						const glm::vec3 in = -flat * side;
						const glm::vec3 out = flat * side;
						m.Box(wa + Up * (Eaves * 0.5f - 1.0f), { 0.14f, Eaves * 0.5f + 1.0f, 0.16f }, Basis(flat, Up), EnvCraneYellow);
						// Corrugated sheet, every third bay open to the outside.
						if ((i / 4) % 3 != 1)
						{
							for (int k = 0; k < 8; ++k)
							{
								const glm::vec3 p0 = glm::mix(wa, wb, static_cast<float>(k) / 8.0f) + out * (k % 2 ? 0.24f : 0.14f);
								const glm::vec3 p1 = glm::mix(wa, wb, static_cast<float>(k + 1) / 8.0f) + out * (k % 2 ? 0.14f : 0.24f);
								const int swatch = (i / 4 + k / 4) % 4 == 0 ? EnvRust : EnvMetal;
								m.Quad(p0 - Up, p1 - Up, p1 + Up * Eaves, p0 + Up * Eaves, swatch, &in);
								m.Quad(p0 + out * 0.03f - Up, p1 + out * 0.03f - Up, p1 + out * 0.03f + Up * Eaves, p0 + out * 0.03f + Up * Eaves, swatch, &out);
							}
						}
						else
						{
							m.Box((wa + wb) * 0.5f + Up * 1.0f, { 0.05f, 0.05f, glm::distance(wa, wb) * 0.5f }, Basis(flat, Up), EnvCraneYellow);
						}

						// The roof's half, and the truss under it.
						const glm::vec3 ra = a.Position + Up * Ridge;
						const glm::vec3 rb = b.Position + Up * Ridge;
						const glm::vec3 down = -Up;
						m.Quad(wa + out * 0.6f + Up * Eaves, wb + out * 0.6f + Up * Eaves, rb, ra, (i / 4) % 4 == 3 ? EnvWindowWarm : EnvMetalDark, &down);
						m.Quad(wa + out * 0.6f + Up * (Eaves + 0.06f), wb + out * 0.6f + Up * (Eaves + 0.06f), rb + Up * 0.06f, ra + Up * 0.06f, EnvRust, &Up);
						const glm::vec3 slope = ra - (wa + Up * Eaves);
						m.Cylinder(wa + Up * (Eaves - 0.12f) + slope * 0.5f, glm::normalize(slope), 0.09f, glm::length(slope) * 0.5f, 6, EnvCraneYellow, EnvCraneYellow);
					}

					const glm::vec3 tie = a.Position + Up * (Eaves - 0.1f);
					m.Box(tie, { a.HalfWidth + 1.3f, 0.07f, 0.07f }, Basis(flat, Up), EnvCraneYellow);

					if ((i / 4) % 2 == 0)
					{
						m.Box(tie - Up * 0.45f, { 0.7f, 0.08f, 0.16f }, Basis(flat, Up), EnvLampHead);
						sink.Light(tie - Up * 0.8f, { 1.0f, 0.86f, 0.62f }, 420.0f, 17.0f);
					}

					if (i == from)
					{
						m.Box(a.Position + Up * 6.0f - a.Forward * 0.3f, { 4.2f, 0.75f, 0.08f }, Basis(flat, Up), EnvBlackPaint);
						LampText(m, "WORKSHOP", a.Position + Up * 6.0f - a.Forward * 0.42f, flat, Up, 7.6f, 1.0f, EnvNeonYellow);
					}

					++props;
				}
			}

			for (int i = 26; i < n - 26; i += 5)
			{
				const TrackSample& s = at(i);

				if (roofed(i))
				{
					continue;
				}

				const glm::vec3 flat = glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z));
				FlatMesh& m = sink.Flat(s.Position);

				// Strings of lamps from side to side, but not where cars fly.
				if (track.FlightHeight(p, s.Distance) <= 0.0f && (path.Style == WayStyle::Market || path.Style == WayStyle::Stairs || path.Style == WayStyle::Boardwalk) && i % 10 < 5 && alone(s, 1.0f, 1.0f) && alone(s, -1.0f, 1.0f))
				{
					const glm::vec3 a = beside(s, -1.0f, 0.9f);
					const glm::vec3 b = beside(s, 1.0f, 0.9f);
					constexpr float High = 6.2f;

					for (const glm::vec3& foot : { a, b })
					{
						m.Cylinder(foot + Up * (High * 0.5f - 0.5f), Up, 0.07f, High * 0.5f + 0.5f, 6, EnvWoodDark, EnvWoodDark);
					}

					for (int k = 0; k <= 10; ++k)
					{
						const float t = static_cast<float>(k) / 10.0f;
						const glm::vec3 bulb = glm::mix(a, b, t) + Up * (High - 1.0f * (1.0f - (2.0f * t - 1.0f) * (2.0f * t - 1.0f)));

						if (k > 0)
						{
							const float q = static_cast<float>(k - 1) / 10.0f;
							const glm::vec3 before = glm::mix(a, b, q) + Up * (High - 1.0f * (1.0f - (2.0f * q - 1.0f) * (2.0f * q - 1.0f)));
							m.Cylinder((bulb + before) * 0.5f, glm::normalize(bulb - before), 0.015f, glm::distance(bulb, before) * 0.5f, 4, EnvBlackPaint, EnvBlackPaint);
						}

						constexpr int colors[] = { EnvLantern, EnvNeonYellow, EnvNeonPink, EnvNeonCyan };
						m.Box(bulb - Up * 0.12f, glm::vec3(0.09f), glm::mat3(1.0f), track.GetTheme().Kind == Scenery::City || path.Style == WayStyle::Boardwalk ? colors[k % 4] : EnvLantern);
					}

					if (i % 20 < 5)
					{
						sink.Light(s.Position + Up * 4.8f, { 1.0f, 0.75f, 0.45f }, track.GetTheme().Night ? 300.0f : 90.0f, 15.0f);
					}

					++props;
				}

				for (const float side : { -1.0f, 1.0f })
				{
					if (!alone(s, side, 2.6f))
					{
						continue;
					}

					const glm::vec3 spot = beside(s, side, 2.5f);
					const glm::vec3 ground(spot.x, std::max(sink.Ground(spot.x, spot.z), spot.y - 0.6f), spot.z);
					const glm::mat3 r = Turned(YawTo(-flat * side));
					const auto put = [&](LooseKind kind, float yaw = 0.0f)
					{
						glm::mat4 to = glm::mat4(r * Turned(yaw));
						to[3] = glm::vec4(ground, 1.0f);
						m.Append(BuildLoose(kind), to);
						++props;
					};
					const float draw = dice.Next();

					switch (path.Style)
					{
					case WayStyle::Market:
						draw < 0.55f ? put(LooseKind::Stall) : draw < 0.8f ? put(LooseKind::Crates, 0.3f) : put(LooseKind::Cafe);
						break;
					case WayStyle::Stairs:
						if (draw < 0.45f)
						{
							// A planter with a clipped bush.
							m.Cone(ground, Up, 0.5f, 0.75f, 0.8f, 12, EnvConcrete);
							m.Lathe({ { 0.0f, 0.75f }, { 0.75f, 0.95f }, { 0.95f, 1.5f }, { 0.7f, 2.1f }, { 0.0f, 2.4f } }, 12, EnvLeaf, ground);
							++props;
						}
						else if (draw < 0.7f)
						{
							put(LooseKind::Cafe);
						}

						break;
					case WayStyle::Dirt:
						if (draw < 0.3f)
						{
							put(LooseKind::Hay, dice.Range(-0.6f, 0.6f));
						}
						else if (draw < 0.5f)
						{
							for (int k = 0; k < 6; ++k)
							{
								// Logs.
								const int row = k < 3 ? 0 : k < 5 ? 1 : 2;
								const float x = (static_cast<float>(k < 3 ? k : k < 5 ? k - 3 : 0) - 1.0f + 0.5f * static_cast<float>(row)) * 0.62f;
								m.Cylinder(ground + r * glm::vec3(0, 0.3f + 0.53f * static_cast<float>(row), x - 0.5f), r * glm::vec3(1, 0, 0), 0.3f, 2.1f, 9, EnvTrunk, EnvWood);
							}

							++props;
						}
						else if (draw < 0.62f)
						{
							put(LooseKind::Barrels);
						}

						break;
					case WayStyle::Workshop:
					case WayStyle::Yard:
						if (draw < 0.25f)
						{
							for (int k = 0; k < 5; ++k)
							{
								// Tyres.
								m.Cylinder(ground + glm::vec3(0.05f * static_cast<float>(k % 2), 0.16f + 0.31f * static_cast<float>(k), 0), Up, 0.5f, 0.15f, 14, EnvTire, EnvBlackPaint);
							}

							++props;
						}
						else
						{
							draw < 0.45f ? put(LooseKind::Crates, 0.4f) : draw < 0.65f ? put(LooseKind::Barrels) : draw < 0.8f ? put(LooseKind::Workbench) : void();
						}

						break;
					case WayStyle::Boardwalk:
						if (draw < 0.35f)
						{
							// A bathing hut.
							constexpr int colors[] = { EnvBillboard1, EnvNeonCyan, EnvAccent, EnvChevronYellow };
							const int paint = colors[dice.Pick(4) % 4 == 1 ? 0 : dice.Pick(2) * 2 + dice.Pick(2)];
							const int body = paint == EnvNeonCyan ? EnvSignBlue : paint;
							m.Box(ground + r * glm::vec3(0, 1.1f, -0.6f), { 1.1f, 1.1f, 0.9f }, r, body);
							m.Box(ground + r * glm::vec3(0, 0.95f, 0.31f), { 0.42f, 0.9f, 0.02f }, r, EnvWhitePaint);

							for (const float x : { -1.0f, 1.0f })
							{
								const glm::vec3 edge = ground + r * glm::vec3(x * 1.35f, 2.05f, 0.45f);
								const glm::vec3 back = ground + r * glm::vec3(x * 1.35f, 2.05f, -1.65f);
								const glm::vec3 ridge0 = ground + r * glm::vec3(0, 2.95f, 0.45f);
								const glm::vec3 ridge1 = ground + r * glm::vec3(0, 2.95f, -1.65f);
								m.Quad(edge, back, ridge1, ridge0, EnvWhitePaint, &Up);
							}

							const glm::vec3 front = r * glm::vec3(0, 0, 1);
							m.Tri(ground + r * glm::vec3(-1.1f, 2.2f, 0.3f), ground + r * glm::vec3(1.1f, 2.2f, 0.3f), ground + r * glm::vec3(0, 2.9f, 0.3f), body, &front);
							++props;
						}
						else if (draw < 0.6f)
						{
							put(LooseKind::Cafe);
						}

						break;
					case WayStyle::Street:
						break;
					}
				}
			}
		}

		return props;
	}

} // namespace Game::Racing
