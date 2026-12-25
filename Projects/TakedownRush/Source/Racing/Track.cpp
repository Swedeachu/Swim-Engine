#include "Racing/Track.h"
#include "Racing/CourseFile.h"
#include "Engine/Math/Easing.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace TakedownRush
{

	namespace
	{

		constexpr float Spacing = 2.0f;
		constexpr float TwoPi = glm::two_pi<float>();

		float Cross2(const glm::vec2& a, const glm::vec2& b)
		{
			return a.x * b.y - a.y * b.x;
		}

		// A polyline with its corners rounded, each to its own radius (as far as the straights
		// beside it have room).
		std::vector<glm::vec2> Fillet(const std::vector<glm::vec2>& points, const std::vector<float>& radii, bool closed, float step)
		{
			const int n = static_cast<int>(points.size());
			const auto at = [&](int i) { return points[static_cast<std::size_t>((i % n + n) % n)]; };
			std::vector<float> cut(points.size(), 0.0f);
			std::vector<float> half(points.size(), 0.0f); // Half the angle inside the corner.

			for (int i = closed ? 0 : 1; i < (closed ? n : n - 1); ++i)
			{
				const glm::vec2 a = glm::normalize(at(i - 1) - at(i));
				const glm::vec2 b = glm::normalize(at(i + 1) - at(i));
				const float angle = std::acos(std::clamp(glm::dot(a, b), -1.0f, 1.0f));
				half[static_cast<std::size_t>(i)] = angle * 0.5f;
				cut[static_cast<std::size_t>(i)] = angle > glm::pi<float>() - 0.02f ? 0.0f : radii[static_cast<std::size_t>(i)] / std::tan(std::max(angle * 0.5f, 0.1f));
			}

			const std::vector<float> wanted = cut;

			for (int i = 0; i < (closed ? n : n - 1); ++i)
			{
				const auto j = static_cast<std::size_t>((i + 1) % n);
				const float room = glm::length(at(i + 1) - at(i)) * 0.97f;
				const float both = wanted[static_cast<std::size_t>(i)] + wanted[j];

				if (both > room)
				{
					cut[static_cast<std::size_t>(i)] = std::min(cut[static_cast<std::size_t>(i)], wanted[static_cast<std::size_t>(i)] * room / both);
					cut[j] = std::min(cut[j], wanted[j] * room / both);
				}
			}

			std::vector<glm::vec2> out;

			for (int i = 0; i < n; ++i)
			{
				const float c = cut[static_cast<std::size_t>(i)];

				if (c < 0.5f)
				{
					out.push_back(at(i));
					continue;
				}

				const glm::vec2 a = glm::normalize(at(i - 1) - at(i));
				const glm::vec2 b = glm::normalize(at(i + 1) - at(i));
				const float h = half[static_cast<std::size_t>(i)];
				const float r = c * std::tan(h);
				const glm::vec2 centre = at(i) + glm::normalize(a + b) * (r / std::sin(h));
				const glm::vec2 from = at(i) + a * c - centre;
				const glm::vec2 to = at(i) + b * c - centre;
				const float sweep = std::atan2(Cross2(from, to), glm::dot(from, to));
				const int steps = std::max(2, static_cast<int>(std::abs(sweep) * r / step));

				for (int k = 0; k <= steps; ++k)
				{
					const float t = sweep * static_cast<float>(k) / static_cast<float>(steps);
					out.push_back(centre + glm::vec2(from.x * std::cos(t) - from.y * std::sin(t), from.x * std::sin(t) + from.y * std::cos(t)));
				}
			}

			return out;
		}

		// Eases straights into arcs: the wheel is turned, not switched.
		void Soften(std::vector<glm::vec2>& points, bool closed, int passes)
		{
			const int n = static_cast<int>(points.size());

			for (int pass = 0; pass < passes; ++pass)
			{
				std::vector<glm::vec2> next = points;

				for (int i = closed ? 0 : 1; i < (closed ? n : n - 1); ++i)
				{
					next[static_cast<std::size_t>(i)] =
						points[static_cast<std::size_t>(i)] * 0.5f + (points[static_cast<std::size_t>((i + n - 1) % n)] + points[static_cast<std::size_t>((i + 1) % n)]) * 0.25f;
				}

				points = std::move(next);
			}
		}

		// Even spacing along a closed or open polyline.
		std::vector<glm::vec2> Resample(const std::vector<glm::vec2>& points, float spacing, bool closed)
		{
			std::vector<glm::vec2> out;

			if (points.size() < 2)
			{
				return points;
			}

			std::vector<float> cumulative(points.size() + 1, 0.0f);
			const std::size_t segments = closed ? points.size() : points.size() - 1;

			for (std::size_t i = 0; i < segments; ++i)
			{
				cumulative[i + 1] = cumulative[i] + glm::length(points[(i + 1) % points.size()] - points[i]);
			}

			const float total = cumulative[segments];
			const int count = std::max(4, static_cast<int>(std::round(total / spacing)));
			const float step = total / static_cast<float>(closed ? count : count - 1);
			std::size_t segment = 0;

			for (int k = 0; k < count; ++k)
			{
				const float d = std::min(step * static_cast<float>(k), total);

				while (segment + 1 < segments && cumulative[segment + 1] < d)
				{
					++segment;
				}

				const float length = std::max(cumulative[segment + 1] - cumulative[segment], 1e-4f);
				const float t = std::clamp((d - cumulative[segment]) / length, 0.0f, 1.0f);
				out.push_back(glm::mix(points[segment], points[(segment + 1) % points.size()], t));
			}

			return out;
		}

		// Signed curvature of a 2D closed (or open) polyline at each point, 1/m, positive right
		// (with +x right and -z forward: the y of a vec2 is the world z).
		std::vector<float> Curvatures(const std::vector<glm::vec2>& p, bool closed, int reach)
		{
			const int n = static_cast<int>(p.size());
			std::vector<float> k(static_cast<std::size_t>(n), 0.0f);

			for (int i = 0; i < n; ++i)
			{
				int a = i - reach;
				int c = i + reach;

				if (closed)
				{
					a = (a % n + n) % n;
					c = c % n;
				}
				else
				{
					a = std::max(a, 0);
					c = std::min(c, n - 1);
				}

				if (a == i || c == i)
				{
					continue;
				}

				const glm::vec2 ab = p[static_cast<std::size_t>(i)] - p[static_cast<std::size_t>(a)];
				const glm::vec2 bc = p[static_cast<std::size_t>(c)] - p[static_cast<std::size_t>(i)];
				const glm::vec2 ac = p[static_cast<std::size_t>(c)] - p[static_cast<std::size_t>(a)];
				const float denominator = glm::length(ab) * glm::length(bc) * glm::length(ac);

				if (denominator < 1e-5f)
				{
					continue;
				}

				// In x/z (y = z): from -z travel, turning toward +x (the right) gives a positive cross.
				k[static_cast<std::size_t>(i)] = 2.0f * Cross2(ab, bc) / denominator;
			}

			return k;
		}

		// Pulls points of too tight bends outward until every radius is at least minRadius.
		void EnforceRadius(std::vector<glm::vec2>& points, float minRadius, bool closed, float spacing = Spacing)
		{
			for (int pass = 0; pass < 160; ++pass)
			{
				const auto k = Curvatures(points, closed, 3);
				bool changed = false;
				const int n = static_cast<int>(points.size());
				std::vector<glm::vec2> next = points;

				for (int i = 0; i < n; ++i)
				{
					if (!closed && (i < 4 || i > n - 5))
					{
						continue;
					}

					if (std::abs(k[static_cast<std::size_t>(i)]) * minRadius > 1.0f)
					{
						for (int j = -3; j <= 3; ++j)
						{
							const int index = closed ? ((i + j) % n + n) % n : std::clamp(i + j, 1, n - 2);
							const glm::vec2 prev = points[static_cast<std::size_t>(closed ? (index + n - 1) % n : index - 1)];
							const glm::vec2 following = points[static_cast<std::size_t>(closed ? (index + 1) % n : index + 1)];
							next[static_cast<std::size_t>(index)] = glm::mix(points[static_cast<std::size_t>(index)], (prev + following) * 0.5f, 0.6f);
						}

						changed = true;
					}
				}

				points = std::move(next);

				if (!changed)
				{
					break;
				}

				if (pass % 6 == 5)
				{
					points = Resample(points, spacing, closed);
				}
			}
		}

		std::uint64_t CellKey(int x, int z)
		{
			return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(x)) << 32) | static_cast<std::uint32_t>(z);
		}

	} // namespace

	float Track::LaneOffset(int lane) const
	{
		if (lane >= 0)
		{
			return (static_cast<float>(lane) + 0.5f) * laneWidth;
		}

		return (static_cast<float>(lane) + 0.5f) * laneWidth;
	}

	void Track::Generate(const CourseDesign& course)
	{
		design = &course;
		theme = &course.Theme;
		lanesPerSide = std::max(1, theme->LanesPerSide);
		laneWidth = theme->LaneWidth;
		seed = theme->Seed;
		paths.clear();
		paths.reserve(16); // BuildBranches keeps a reference to the main loop while it adds.
		grid.clear();
		const float halfWidth = GetUsualHalfWidth();
		std::vector<glm::vec2> corners;
		std::vector<float> radii;

		for (const CourseCorner& corner : course.Corners)
		{
			corners.push_back(corner.At);
			radii.push_back(corner.Radius);
		}

		std::vector<glm::vec2> outline = Resample(Fillet(corners, radii, true, 1.0f), Spacing, true);
		Soften(outline, true, 30);
		EnforceRadius(outline, 38.0f, true);
		outline = Resample(outline, Spacing, true);
		const int n = static_cast<int>(outline.size());

		// Where each corner came to lie. In order: a loop that comes near itself must not send a
		// corner to the other side.
		const auto findCorners = [&]
		{
			cornerSamples.assign(corners.size(), 0);

			for (std::size_t c = 0; c < corners.size(); ++c)
			{
				float best = 1e9f;

				for (int i = 0; i < n; ++i)
				{
					const float d = glm::length(outline[static_cast<std::size_t>(i)] - corners[c]);

					if (d < best)
					{
						best = d;
						cornerSamples[c] = i;
					}
				}
			}
		};
		findCorners();
		std::rotate(outline.begin(), outline.begin() + SampleOf(course.Start, n), outline.end());
		findCorners();

		TrackPath main;
		main.Closed = true;
		main.Samples.resize(static_cast<std::size_t>(n));
		main.Length = static_cast<float>(n) * Spacing;
		main.Spacing = Spacing;

		// The corners' heights, joined without overshooting (a climb never dips first).
		{
			const int m = static_cast<int>(corners.size());
			const auto height = [&](int c) { return course.Corners[static_cast<std::size_t>((c % m + m) % m)].Height; };
			const auto gap = [&](int c)
			{
				const int a = cornerSamples[static_cast<std::size_t>((c % m + m) % m)];
				const int b = cornerSamples[static_cast<std::size_t>(((c + 1) % m + m) % m)];
				return static_cast<float>(std::max(((b - a) % n + n) % n, 1)) * Spacing;
			};
			const auto slope = [&](int c)
			{
				const float before = (height(c) - height(c - 1)) / gap(c - 1);
				const float after = (height(c + 1) - height(c)) / gap(c);
				return before * after <= 0.0f ? 0.0f : 2.0f * before * after / (before + after);
			};

			for (int c = 0; c < m; ++c)
			{
				const float length = gap(c);
				const int count = static_cast<int>(length / Spacing);

				for (int k = 0; k < count; ++k)
				{
					const float t = static_cast<float>(k) / static_cast<float>(count);
					const float t2 = t * t;
					const float t3 = t2 * t;
					main.Samples[static_cast<std::size_t>((cornerSamples[static_cast<std::size_t>(c)] + k) % n)].Position.y = (2.0f * t3 - 3.0f * t2 + 1.0f) * height(c) +
						(t3 - 2.0f * t2 + t) * length * slope(c) + (-2.0f * t3 + 3.0f * t2) * height(c + 1) + (t3 - t2) * length * slope(c + 1);
				}
			}
		}

		ShapeMain(n, halfWidth);

		for (int i = 0; i < n; ++i)
		{
			auto& sample = main.Samples[static_cast<std::size_t>(i)];
			sample.Position.x = outline[static_cast<std::size_t>(i)].x;
			sample.Position.z = outline[static_cast<std::size_t>(i)].y;
			sample.Distance = static_cast<float>(i) * Spacing;
			sample.HalfWidth = mainWidths.empty() ? halfWidth : mainWidths[static_cast<std::size_t>(i)];
		}

		// Flat start straight.
		for (int i = -60; i <= 60; ++i)
		{
			auto& sample = main.Samples[static_cast<std::size_t>((i + n) % n)];
			const float flat = Engine::SmoothStep(60.0f, 30.0f, static_cast<float>(std::abs(i)));
			sample.Position.y = glm::mix(sample.Position.y, main.Samples[0].Position.y, flat);
		}

		main.Samples[0].Flags |= TrackStart;
		paths.push_back(std::move(main));
		BuildBranches();
		auto& mainPath = paths[0];

		for (const CourseJump& jump : course.Jumps)
		{
			if (jump.Gap > 0.0f)
			{
				// A stunt: the ramp climbs to its lip, the road is gone for the length of the gap, and
				// the far side catches the cars lower down and lets them roll out.
				const int start = SampleOf(jump.At, n) - 24;
				const int gap = static_cast<int>(jump.Gap / Spacing);

				for (int i = 0; i < 24 + gap + 40; ++i)
				{
					auto& sample = mainPath.Samples[static_cast<std::size_t>(((start + i) % n + n) % n)];
					const float t = static_cast<float>(i) / 23.0f;
					const float landing = 0.5f * (1.0f - Engine::SmoothStep(0.0f, 40.0f, static_cast<float>(i - 24 - gap)));
					sample.Position.y += jump.Height * (i < 24 ? std::pow(t, 1.7f) : i < 24 + gap ? glm::mix(1.0f, 0.5f, static_cast<float>(i - 23) / static_cast<float>(gap + 1)) : landing);

					if (i == 22 || i == 23)
					{
						sample.Flags |= TrackJump;
					}
					else if (i > 23 && i < 24 + gap)
					{
						sample.Flags |= TrackGap;
					}
				}

				continue;
			}

			// Ramp up 44 m, lip, then a steep drop of 14 m.
			const int start = SampleOf(jump.At, n) - 22;

			for (int i = 0; i < 52; ++i)
			{
				const float d = static_cast<float>(i) * Spacing;
				const float bump = d < 44.0f ? Engine::SmoothStep(0.0f, 44.0f, d) : 1.0f - Engine::SmoothStep(44.0f, 58.0f, d);
				auto& sample = mainPath.Samples[static_cast<std::size_t>(((start + i) % n + n) % n)];
				sample.Position.y += jump.Height * bump;

				if (i == 21 || i == 22)
				{
					sample.Flags |= TrackJump;
				}
			}
		}

		for (const CourseTunnel& tunnel : course.Tunnels)
		{
			const int from = SampleOf(tunnel.From, n);
			const int count = ((SampleOf(tunnel.To, n) - from) % n + n) % n;

			for (int i = 0; i < count; ++i)
			{
				mainPath.Samples[static_cast<std::size_t>((from + i) % n)].Flags |= TrackTunnel;
			}
		}

		FinishPath(paths[0], halfWidth);
		BuildGrid();

		for (std::size_t b = 1; b < paths.size(); ++b)
		{
			JoinBranch(static_cast<int>(b));
		}

		BuildGrid();

		// Walls give way where a branch meets the main loop, on both roads.
		const auto insideRoad = [&](int path, const glm::vec3& point, float margin)
		{
			const auto location = LocateNear(path, point);
			return location.Valid &&
				std::abs(location.Lateral) < paths[static_cast<std::size_t>(path)].Samples[static_cast<std::size_t>(location.Index)].HalfWidth + margin;
		};

		for (std::size_t b = 1; b < paths.size(); ++b)
		{
			auto& branch = paths[b];
			const float branchHalfWidth = branch.Samples.front().HalfWidth;

			for (auto& sample : branch.Samples)
			{
				const auto near = LocateNear(0, sample.Position);

				// No barrier anywhere its collider (0.4 .. 2 m past the edge) or the strip just behind
				// it reaches the other road: a barrier's outer half or blunt end left in the other
				// road's lanes stopped cars dead at the junctions.
				if (near.Valid && std::abs(near.Lateral) < paths[0].Samples[static_cast<std::size_t>(near.Index)].HalfWidth + branchHalfWidth + 10.0f)
				{
					for (const float out : { 0.6f, 2.0f, 4.0f })
					{
						if (insideRoad(0, sample.Position - sample.Right * (sample.HalfWidth + out), 2.0f))
						{
							sample.Flags |= TrackNoWallLeft;
						}

						if (insideRoad(0, sample.Position + sample.Right * (sample.HalfWidth + out), 2.0f))
						{
							sample.Flags |= TrackNoWallRight;
						}
					}
				}

				// No roof (or the hill over it) while the branch still runs beside the main road.
				if (near.Valid && std::abs(near.Lateral) < paths[0].Samples[static_cast<std::size_t>(near.Index)].HalfWidth + branchHalfWidth + 16.0f)
				{
					sample.Flags &= static_cast<std::uint16_t>(~TrackTunnel);
				}
			}

			// A shut road's mouth is closed: the barrier stays, and shows as arrows.
			const std::uint16_t leftFlag = branch.Shut ? TrackArrowsLeft : TrackNoWallLeft;
			const std::uint16_t rightFlag = branch.Shut ? TrackArrowsRight : TrackNoWallRight;
			const auto window = [&](int centre)
			{
				for (int i = centre - 80; i <= centre + 80; ++i)
				{
					auto& sample = mainPath.Samples[static_cast<std::size_t>((i % n + n) % n)];
					const auto inBranch = [&](const glm::vec3& point)
					{
						const auto location = LocateNear(static_cast<int>(b), point);
						return location.Valid && location.Along > 0.5f && location.Along < branch.Length - 0.5f &&
							std::abs(location.Lateral) < branch.Samples[static_cast<std::size_t>(location.Index)].HalfWidth + 2.0f;
					};

					for (const float out : { 0.6f, 2.0f, 4.0f })
					{
						if (inBranch(sample.Position - sample.Right * (sample.HalfWidth + out)))
						{
							sample.Flags |= leftFlag;
						}

						if (inBranch(sample.Position + sample.Right * (sample.HalfWidth + out)))
						{
							sample.Flags |= rightFlag;
						}
					}
				}
			};
			window(branch.EntryIndex);

			if (branch.Joins)
			{
				window(branch.ExitIndex);
			}
		}

		// The gaps above reach up to ~6 m past the other road's edge, so between two roads that
		// split or rejoin there were open edges with no barrier and no road: cars drove off into
		// the void. A gap stays only where the ground just past the edge is another road.
		restoredWalls = 0;

		for (std::size_t p = 0; p < paths.size(); ++p)
		{
			auto& path = paths[p];

			for (std::size_t i = 0; i < path.Samples.size(); ++i)
			{
				for (const float side : { -1.0f, 1.0f })
				{
					const std::uint16_t flag = side > 0.0f ? TrackNoWallRight : TrackNoWallLeft;

					if ((path.Samples[i].Flags & flag) && OpenEdge(static_cast<int>(p), static_cast<int>(i), side))
					{
						path.Samples[i].Flags &= static_cast<std::uint16_t>(~flag);
						++restoredWalls;
					}
				}
			}
		}

		// And no barrier whose own line runs inside another road, wherever along the course.
		for (int p = 0; p < static_cast<int>(paths.size()); ++p)
		{
			for (TrackSample& sample : paths[static_cast<std::size_t>(p)].Samples)
			{
				for (const float side : { -1.0f, 1.0f })
				{
					const glm::vec3 point = sample.Position + sample.Right * side * (sample.HalfWidth + 0.5f);

					for (int q = 0; q < static_cast<int>(paths.size()); ++q)
					{
						// (The main road's barrier is what closes a shut one.)
						if (q == p || (p == 0 && paths[static_cast<std::size_t>(q)].Shut))
						{
							continue;
						}

						const TrackPath& other = paths[static_cast<std::size_t>(q)];
						const TrackLocation on = LocateNear(q, point);

						if (on.Valid && std::abs(on.Height) < 3.0f && std::abs(on.Lateral) < other.Samples[static_cast<std::size_t>(on.Index)].HalfWidth - 0.3f &&
							(other.Closed || (on.Along > 0.5f && on.Along < other.Length - 0.5f)))
						{
							sample.Flags |= side > 0.0f ? TrackNoWallRight : TrackNoWallLeft;
						}
					}
				}
			}
		}

		for (auto& path : paths)
		{
			ComputeRacingLine(path);
			ComputeSpeeds(path);
		}

		// Over water the road stands on a bridge.
		for (auto& path : paths)
		{
			for (auto& sample : path.Samples)
			{
				float level = 0.0f;

				int which = -1;
				const float off = WaterDistance(course, sample.Position.x, sample.Position.z, &level, &which);
				// And over the banks, while the ground is still well below.
				const float bank = which >= 0 ? course.Waters[static_cast<std::size_t>(which)].Bank : 1.0f;
				const float ground = glm::mix(level, sample.Position.y, glm::smoothstep(0.0f, 1.0f, off / (std::max(bank, 1.0f) + 8.0f)));

				if (sample.Position.y > level + 1.5f && (off < 3.0f || sample.Position.y - ground > 3.5f))
				{
					sample.Flags |= TrackBridge;
				}
			}
		}

		FindSplits();
		FindStunts();
		FindFlights();
	}

	void Track::FindStunts()
	{
		stunts.clear();
		const TrackPath& road = paths[0];
		const int n = static_cast<int>(road.Samples.size());

		for (const CourseJump& jump : design->Jumps)
		{
			if (jump.Gap <= 0.0f)
			{
				continue;
			}

			TrackStunt stunt;
			stunt.Lip = static_cast<float>((SampleOf(jump.At, n) - 1 + n) % n) * road.Spacing;
			stunt.Gap = jump.Gap;
			const TrackFrame middle = Sample(0, std::fmod(stunt.Lip + jump.Gap * 0.5f, road.Length));
			stunt.HalfWidth = middle.HalfWidth;
			stunt.Centre = middle.Position;
			stunt.Forward = glm::normalize(glm::vec3(middle.Forward.x, 0.0f, middle.Forward.z));
			stunt.Right = glm::normalize(glm::vec3(middle.Right.x, 0.0f, middle.Right.z));
			stunt.Piece = jump.Piece;
			stunt.Name = jump.Name;
			stunt.Camera = jump.Camera;
			stunt.Film = jump.Film;
			stunts.push_back(std::move(stunt));
		}
	}

	void Track::FindSplits()
	{
		splits.clear();

		for (int p = 1; p < open; ++p)
		{
			const TrackPath& branch = paths[static_cast<std::size_t>(p)];
			const float side = static_cast<float>(branch.Side);

			for (const TrackSample& s : branch.Samples)
			{
				const glm::vec3 inner = s.Position - s.Right * side * s.HalfWidth;
				const TrackLocation on = LocateNear(0, inner);

				if (!on.Valid)
				{
					break;
				}

				const TrackFrame main = Sample(0, on.Along);
				const float gap = on.Lateral * side - main.HalfWidth;

				if (gap >= 2.4f)
				{
					TrackSplit split;
					split.Path = p;
					split.Side = branch.Side;
					split.MainDistance = on.MainDistance;
					split.Position = (inner + main.Position + main.Right * side * main.HalfWidth) * 0.5f;
					const glm::vec3 way = main.Forward + s.Forward;
					split.Forward = glm::normalize(glm::vec3(way.x, 0.0f, way.z));
					split.HalfGap = gap * 0.5f;
					splits.push_back(split);
					break;
				}
			}
		}
	}

	bool Track::NearFork(const TrackLocation& on) const
	{
		if (!on.Valid)
		{
			return false;
		}

		constexpr float Before = 130.0f; // Two seconds and more to make up one's mind.
		constexpr float After = 70.0f;

		if (on.Path > 0)
		{
			const float length = paths[static_cast<std::size_t>(on.Path)].Length;
			return on.Along < After + 40.0f || length - on.Along < After;
		}

		const float length = GetLength();

		for (int p = 1; p < open; ++p)
		{
			const TrackPath& branch = paths[static_cast<std::size_t>(p)];

			for (const int index : { branch.EntryIndex, branch.ExitIndex })
			{
				float ahead = static_cast<float>(index) * paths[0].Spacing - on.Along;
				ahead -= length * std::round(ahead / length);

				if (ahead < Before && ahead > -After - 40.0f)
				{
					return true;
				}
			}
		}

		return false;
	}

	int Track::SampleOf(float corner, int count) const
	{
		const int m = static_cast<int>(cornerSamples.size());

		if (m == 0 || count <= 0)
		{
			return 0;
		}

		const float whole = std::floor(corner);
		const int c = (static_cast<int>(whole) % m + m) % m;
		const int a = cornerSamples[static_cast<std::size_t>(c)];
		const int span = ((cornerSamples[static_cast<std::size_t>((c + 1) % m)] - a) % count + count) % count;
		return (a + static_cast<int>(std::lround((corner - whole) * static_cast<float>(span)))) % count;
	}

	float Track::CornerAt(float mainDistance) const
	{
		const int m = static_cast<int>(cornerSamples.size());
		const int n = static_cast<int>(paths[0].Samples.size());
		const float at = mainDistance / Spacing;

		for (int c = 0; c < m; ++c)
		{
			const int a = cornerSamples[static_cast<std::size_t>(c)];
			const int span = ((cornerSamples[static_cast<std::size_t>((c + 1) % m)] - a) % n + n) % n;
			const float past = std::fmod(at - static_cast<float>(a) + static_cast<float>(n) * 2.0f, static_cast<float>(n));

			if (past < static_cast<float>(span))
			{
				return static_cast<float>(c) + past / static_cast<float>(span);
			}
		}

		return 0.0f;
	}

	void Track::BuildBranches()
	{
		const int n = static_cast<int>(paths[0].Samples.size());
		branchDesigns.clear();

		for (std::size_t c = 0; c < design->Shortcuts.size(); ++c)
		{
			const CourseShortcut& cut = design->Shortcuts[c];
			const int entry = SampleOf(cut.From, n);
			const int exit = SampleOf(cut.To, n);

			if (exit <= entry || cut.Via.empty())
			{
				continue; // Across the start line, or going nowhere: the checks report it.
			}

			branchDesigns.push_back(static_cast<int>(c));
			AddBranch(entry, exit, cut.Via, 110.0f, laneWidth * 1.45f + 2.0f, cut.Covered, false); // Wide enough to take at speed.
			paths.back().Style = cut.Style;
		}

		open = static_cast<int>(paths.size());

		for (std::size_t r = 0; r < design->Roads.size(); ++r)
		{
			const CourseRoad& road = design->Roads[r];

			if (!road.Via.empty())
			{
				branchDesigns.push_back(static_cast<int>(r));
				AddBranch(SampleOf(road.From, n), road.To >= 0.0f ? SampleOf(road.To, n) : -1, road.Via, road.Radius, paths[0].Samples.front().HalfWidth, false, true);
			}
		}
	}

	void Track::AddBranch(int entry, int exit, const std::vector<glm::vec2>& via, float radius, float halfWidth, bool covered, bool shut)
	{
		const auto& main = paths[0];
		const int n = static_cast<int>(main.Samples.size());
		const auto place = [&](int index)
		{
			const auto& p = main.Samples[static_cast<std::size_t>((index % n + n) % n)].Position;
			return glm::vec2(p.x, p.z);
		};
		const auto forward = [&](int index) { return glm::normalize(place(index + 2) - place(index - 2)); };
		const bool joins = exit >= 0;
		const glm::vec2 p0 = place(entry);
		const glm::vec2 out = via.front() - p0;
		std::vector<glm::vec2> points{ p0 };

		// A shortcut leaves beside the road itself, bends and all, a metre across for every
		// five along: a mouth long enough to be taken at speed. (Aimed at where it goes, some opened
		// for 25 metres only: half a second.) A shut road is a crossing: it goes straight where it goes.
		const auto beside = [&](int at, const glm::vec2& point)
		{
			const glm::vec2 toward = point - place(at);
			const float side = Cross2(forward(at), toward) > 0.0f ? 1.0f : -1.0f;

			// As far as the road still runs that way and the shortcut is still on the same side of it.
			for (float lead = std::clamp(glm::length(toward) * 0.5f, 30.0f, 85.0f); lead >= 30.0f; lead -= 5.0f)
			{
				const int index = at + static_cast<int>(std::lround(lead / Spacing));
				const glm::vec2 on = forward(index);
				const glm::vec2 lies = place(index) + glm::vec2(-on.y, on.x) * (side * lead * 0.2f);

				if (glm::dot(on, forward(at)) > 0.94f && Cross2(on, point - lies) * side > 0.0f)
				{
					return lies;
				}
			}

			return place(at) + glm::normalize(glm::mix(forward(at), glm::normalize(toward), 0.3f)) * std::min(55.0f, glm::length(toward) * 0.4f);
		};

		if (!shut)
		{
			points.push_back(beside(entry, via.front()));
		}

		points.insert(points.end(), via.begin(), via.end());

		if (joins)
		{
			const glm::vec2 p3 = place(exit);

			if (!shut)
			{
				const glm::vec2 in = p3 - via.back();
				points.push_back(p3 - glm::normalize(glm::mix(forward(exit), glm::normalize(in), 0.4f)) * std::min(55.0f, glm::length(in) * 0.4f));
			}

			points.push_back(p3);
		}

		std::vector<glm::vec2> curve = Resample(Fillet(points, std::vector<float>(points.size(), radius), false, 1.0f), Spacing, false);
		Soften(curve, false, 40);
		EnforceRadius(curve, 36.0f, false);
		curve = Resample(curve, Spacing, false);
		const int m = static_cast<int>(curve.size());

		TrackPath branch;
		branch.Closed = false;
		branch.Spacing = Spacing;
		branch.Length = static_cast<float>(m - 1) * Spacing;
		branch.EntryIndex = entry;
		branch.ExitIndex = joins ? exit : entry;
		branch.MainSpan = static_cast<float>(((branch.ExitIndex - entry) % n + n) % n) * Spacing;
		branch.Side = Cross2(forward(entry), glm::normalize(out)) > 0.0f ? 1 : -1;
		branch.Covered = covered;
		branch.Shut = shut;
		branch.Joins = joins;
		branch.Samples.resize(static_cast<std::size_t>(m));

		for (int k = 0; k < m; ++k)
		{
			const float t = static_cast<float>(k) / static_cast<float>(m - 1);
			auto& sample = branch.Samples[static_cast<std::size_t>(k)];
			sample.Position = { curve[static_cast<std::size_t>(k)].x, 0.0f, curve[static_cast<std::size_t>(k)].y }; // JoinBranch gives it its height.
			sample.Distance = static_cast<float>(k) * Spacing;
			sample.HalfWidth = halfWidth;

			if (covered && t > 0.3f && t < 0.7f)
			{
				sample.Flags |= TrackTunnel;
			}
		}

		paths.push_back(std::move(branch));
	}

	// Where a branch leaves or joins it lies in the main road's own (banked, climbing) surface, as
	// far as the two share any ground: both its edges are put on that surface, carried on past the
	// road's edge. Only once it is clear does it go its own way, starting off in the direction it had.
	// (Easing it out by distance from its end instead left it up to two metres above or below the
	// lanes it still shared.)
	void Track::JoinBranch(int index)
	{
		TrackPath& branch = paths[static_cast<std::size_t>(index)];
		const auto& main = paths[0].Samples;
		auto& samples = branch.Samples;
		const int n = static_cast<int>(main.size());
		const int m = static_cast<int>(samples.size());
		const float halfWidth = samples.front().HalfWidth;
		const auto at = [&](int k) -> TrackSample& { return samples[static_cast<std::size_t>(std::clamp(k, 0, m - 1))]; };
		const auto across = [&](int k)
		{
			const glm::vec3 along = at(k + 1).Position - at(k - 1).Position;
			return glm::normalize(glm::vec3(-along.z, 0.0f, along.x));
		};
		// The main road's surface under a point, near sample `around`.
		const auto surface = [&](glm::vec3 point, int around, TrackLocation* found = nullptr)
		{
			point.y = main[static_cast<std::size_t>((around % n + n) % n)].Position.y;
			const TrackLocation on = LocateOnPath(0, point, around - 24, 49);
			const TrackSample& a = main[static_cast<std::size_t>(on.Index)];
			const TrackSample& b = main[static_cast<std::size_t>((on.Index + 1) % n)];
			const glm::vec3 centre = glm::mix(a.Position, b.Position, on.T);
			const glm::vec3 right = glm::normalize(glm::mix(a.Right, b.Right, on.T));
			const float level = std::max(glm::length(glm::vec2(right.x, right.z)), 0.5f);
			const float side = std::clamp(glm::dot(glm::vec2(point.x - centre.x, point.z - centre.z), glm::vec2(right.x, right.z) / level), -40.0f, 40.0f);

			if (found)
			{
				*found = on;
				found->Lateral = side;
			}

			return centre.y + right.y / level * side;
		};
		std::vector<float> weight(static_cast<std::size_t>(m), 0.0f);
		std::vector<float> slope(static_cast<std::size_t>(m), 0.0f); // Across.
		int leaves = 0;
		int joins = m - 1;

		for (const bool end : { false, true })
		{
			if (end && !branch.Joins)
			{
				break;
			}

			int around = end ? branch.ExitIndex : branch.EntryIndex;
			float clear = 0.0f;

			for (int j = 0; j < m * 48 / 100; ++j)
			{
				const int k = end ? m - 1 - j : j;
				TrackSample& s = at(k);
				const glm::vec3 right = across(k);
				TrackLocation on;
				surface(s.Position, around, &on);
				around = on.Index;
				const float left = surface(s.Position - right * halfWidth, around);
				const float other = surface(s.Position + right * halfWidth, around);
				clear = clear > 0.0f || std::abs(on.Lateral) > main[static_cast<std::size_t>(around)].HalfWidth + halfWidth + 1.5f ? clear + Spacing : 0.0f;
				const float w = 1.0f - Engine::SmoothStep(0.0f, 44.0f, clear);

				if (w <= 0.0f)
				{
					break;
				}

				weight[static_cast<std::size_t>(k)] = w;
				slope[static_cast<std::size_t>(k)] = (other - left) / (2.0f * halfWidth);

				if (clear <= 0.0f)
				{
					s.Position.y = (left + other) * 0.5f;
					(end ? joins : leaves) = k;
				}
			}
		}

		// The part of its own, from the slope it leaves with to the one it joins with.
		{
			const auto grade = [&](int a, int b) { return a == b ? 0.0f : (at(b).Position.y - at(a).Position.y) / (static_cast<float>(b - a) * Spacing); };
			const float own = static_cast<float>(std::max(joins - leaves, 1)) * Spacing;
			// A shut road can be a kilometre long: the slope of its mouth all that way would be a hill.
			const float length = branch.Shut ? std::min(own, 150.0f) : own;
			const float y0 = at(leaves).Position.y;
			const float y1 = branch.Joins ? at(joins).Position.y : y0;
			const float g0 = std::clamp(grade(std::max(leaves - 5, 0), leaves), -0.1f, 0.1f) * length;
			const float g1 = branch.Joins ? std::clamp(grade(joins, std::min(joins + 5, m - 1)), -0.1f, 0.1f) * length : 0.0f;

			for (int k = leaves + 1; k < (branch.Joins ? joins : m); ++k)
			{
				const float t = static_cast<float>(k - leaves) / static_cast<float>(std::max(joins - leaves, 1));
				const float t2 = t * t;
				const float t3 = t2 * t;
				at(k).Position.y = (2.0f * t3 - 3.0f * t2 + 1.0f) * y0 + (t3 - 2.0f * t2 + t) * g0 + (-2.0f * t3 + 3.0f * t2) * y1 + (t3 - t2) * g1;
			}
		}

		if (branch.Shut && branch.Joins)
		{
			// Another route's way: the same hills as when it is raced (Divert in CourseFile.cpp), or
			// the land they share fits only one of them.
			const CourseRoad& road = design->Roads[static_cast<std::size_t>(branchDesigns[static_cast<std::size_t>(index - 1)])];
			std::vector<float> heights = road.Heights;

			for (std::size_t v = heights.size(); v < road.Via.size(); ++v)
			{
				heights.push_back(glm::mix(at(leaves).Position.y, at(joins).Position.y, static_cast<float>(v + 1) / static_cast<float>(road.Via.size() + 1)));
			}

			std::vector<std::pair<int, float>> knots{ { leaves, 0.0f } }; // How far off it is there.

			for (std::size_t v = 0; v < heights.size(); ++v)
			{
				const auto away = [&](const TrackSample& s) { return glm::length(glm::vec2(s.Position.x, s.Position.z) - road.Via[v]); };
				const int k = static_cast<int>(std::min_element(samples.begin(), samples.end(), [&](const TrackSample& a, const TrackSample& b) { return away(a) < away(b); }) - samples.begin());

				if (k > knots.back().first && k < joins)
				{
					knots.emplace_back(k, heights[v] - at(k).Position.y);
				}
			}

			knots.emplace_back(joins, 0.0f);

			for (std::size_t v = 0; v + 1 < knots.size(); ++v)
			{
				for (int k = knots[v].first + 1; k <= knots[v + 1].first; ++k)
				{
					const float t = static_cast<float>(k - knots[v].first) / static_cast<float>(knots[v + 1].first - knots[v].first);
					at(k).Position.y += glm::mix(knots[v].second, knots[v + 1].second, Engine::SmoothStep(0.0f, 1.0f, t));
				}
			}
		}

		if (!branch.Shut)
		{
			if (const float jump = design->Shortcuts[static_cast<std::size_t>(branchDesigns[static_cast<std::size_t>(index - 1)])].Jump; jump >= 0.0f)
			{
				// The same ramp as on the main road, a little smaller.
				const int start = static_cast<int>(jump * static_cast<float>(m)) - 22;

				for (int i = 0; i < 29; ++i)
				{
					const float d = static_cast<float>(i) * Spacing;
					auto& sample = at(start + i);
					sample.Position.y += 2.8f * (d < 44.0f ? Engine::SmoothStep(0.0f, 44.0f, d) : 1.0f - Engine::SmoothStep(44.0f, 58.0f, d));

					if (i == 21 || i == 22)
					{
						sample.Flags |= TrackJump;
					}
				}
			}
		}

		if (branch.Style == WayStyle::Stairs)
		{
			// Up the steps, along the square at the top and down the others.
			constexpr int Flight = 24; // Samples.
			constexpr float Rise = 3.8f;
			const int from = leaves + 10;
			const int to = (branch.Joins ? joins : m - 1) - 10;

			if (to - from >= Flight * 2 + 6)
			{
				for (int k = from; k <= to; ++k)
				{
					const float up = std::clamp(static_cast<float>(k - from) / static_cast<float>(Flight), 0.0f, 1.0f);
					const float down = std::clamp(static_cast<float>(to - k) / static_cast<float>(Flight), 0.0f, 1.0f);
					at(k).Position.y += Rise * Engine::SmoothStep(0.0f, 1.0f, std::min(up, down));
				}
			}
		}

		std::vector<float> shared(static_cast<std::size_t>(m));

		for (int k = 0; k < m; ++k)
		{
			shared[static_cast<std::size_t>(k)] = at(k).Position.y;
		}

		FinishPath(branch, halfWidth);

		for (int k = 0; k < m; ++k)
		{
			TrackSample& s = at(k);
			const float w = weight[static_cast<std::size_t>(k)];

			if (k <= leaves || (branch.Joins && k >= joins))
			{
				s.Position.y = shared[static_cast<std::size_t>(k)]; // Not smoothed: it is the main road.
			}

			if (w > 0.0f)
			{
				const float own = s.Right.y / std::max(glm::length(glm::vec2(s.Right.x, s.Right.z)), 0.5f);
				const glm::vec3 flat = across(k);
				s.Right = glm::normalize(flat + glm::vec3(0.0f, glm::mix(own, slope[static_cast<std::size_t>(k)], w), 0.0f));
				s.Up = glm::normalize(glm::cross(s.Right, s.Forward));
			}

			// What of it is not in the main road.
			s.OpenLeft = -halfWidth;
			s.OpenRight = halfWidth;

			if (w < 1.0f)
			{
				continue;
			}

			const int around = LocateNear(0, s.Position).Index;
			const auto covered = [&](float side)
			{
				TrackLocation on;
				surface(s.Position + s.Right * side, around, &on);
				return std::abs(on.Lateral) < main[static_cast<std::size_t>(on.Index)].HalfWidth;
			};
			const bool left = covered(-halfWidth);
			const bool right = covered(halfWidth);

			if (left && right)
			{
				s.OpenLeft = s.OpenRight = static_cast<float>(branch.Side) * halfWidth;
			}
			else if (left || right)
			{
				float in = left ? -halfWidth : halfWidth;
				float out = -in;

				for (int step = 0; step < 12; ++step)
				{
					const float middle = (in + out) * 0.5f;
					(covered(middle) ? in : out) = middle;
				}

				(left ? s.OpenLeft : s.OpenRight) = out;
			}
		}
	}

	void Track::ShapeMain(int n, float halfWidth)
	{
		mainWidths.clear();
		mainBanks.clear();
		const auto& corners = design->Corners;

		if (std::none_of(corners.begin(), corners.end(), [](const CourseCorner& corner) { return corner.Width > 0.0f || corner.Bank != 0.0f; }))
		{
			return;
		}

		mainWidths.assign(static_cast<std::size_t>(n), halfWidth);
		mainBanks.assign(static_cast<std::size_t>(n), 0.0f);
		// Never narrower than the lanes the traffic drives in.
		const float least = static_cast<float>(lanesPerSide) * laneWidth + 0.6f;
		const auto width = [&](const CourseCorner& corner) { return corner.Width > 0.0f ? std::max(corner.Width * 0.5f, least) : halfWidth; };

		for (std::size_t c = 0; c < corners.size(); ++c)
		{
			const std::size_t next = (c + 1) % corners.size();
			const int from = cornerSamples[c];
			const int count = ((cornerSamples[next] - from) % n + n) % n;

			for (int k = 0; k < count; ++k)
			{
				const float t = Engine::SmoothStep(0.0f, 1.0f, static_cast<float>(k) / static_cast<float>(count));
				const auto at = static_cast<std::size_t>((from + k) % n);
				mainWidths[at] = glm::mix(width(corners[c]), width(corners[next]), t);
				mainBanks[at] = glm::radians(glm::mix(corners[c].Bank, corners[next].Bank, t));
			}
		}
	}

	void Track::FinishPath(TrackPath& path, float halfWidth)
	{
		const bool shaped = !mainWidths.empty() && &path == &paths[0];
		auto& samples = path.Samples;
		const int n = static_cast<int>(samples.size());
		const bool closed = path.Closed;
		const auto at = [&](int i) -> TrackSample&
		{
			if (closed)
			{
				return samples[static_cast<std::size_t>((i % n + n) % n)];
			}

			return samples[static_cast<std::size_t>(std::clamp(i, 0, n - 1))];
		};

		// Smooth the heights a little (the hills and the jump ramps meet softly).
		for (int pass = 0; pass < 3; ++pass)
		{
			std::vector<float> heights(static_cast<std::size_t>(n));

			for (int i = 0; i < n; ++i)
			{
				const bool lip = (at(i).Flags & TrackJump) || (at(i - 1).Flags & TrackJump) || (at(i + 1).Flags & TrackJump);
				heights[static_cast<std::size_t>(i)] =
					lip || (!closed && (i == 0 || i == n - 1)) ? at(i).Position.y : (at(i - 1).Position.y + 2.0f * at(i).Position.y + at(i + 1).Position.y) * 0.25f;
			}

			for (int i = 0; i < n; ++i)
			{
				samples[static_cast<std::size_t>(i)].Position.y = heights[static_cast<std::size_t>(i)];
			}
		}

		std::vector<glm::vec2> flat(static_cast<std::size_t>(n));

		for (int i = 0; i < n; ++i)
		{
			flat[static_cast<std::size_t>(i)] = { samples[static_cast<std::size_t>(i)].Position.x, samples[static_cast<std::size_t>(i)].Position.z };
		}

		const auto curvature = Curvatures(flat, closed, 3);
		std::vector<float> bank(static_cast<std::size_t>(n));

		for (int i = 0; i < n; ++i)
		{
			bank[static_cast<std::size_t>(i)] = std::clamp(curvature[static_cast<std::size_t>(i)] * 5.5f, -0.13f, 0.13f);
		}

		for (int pass = 0; pass < 8; ++pass)
		{
			std::vector<float> next = bank;

			for (int i = 0; i < n; ++i)
			{
				float sum = 0.0f;

				for (int j = -4; j <= 4; ++j)
				{
					const int index = closed ? ((i + j) % n + n) % n : std::clamp(i + j, 0, n - 1);
					sum += bank[static_cast<std::size_t>(index)];
				}

				next[static_cast<std::size_t>(i)] = sum / 9.0f;
			}

			bank = std::move(next);
		}

		for (int i = 0; i < n; ++i)
		{
			auto& sample = samples[static_cast<std::size_t>(i)];
			const glm::vec3 ahead = at(i + 1).Position;
			const glm::vec3 behind = at(i - 1).Position;
			glm::vec3 forward = ahead - behind;

			if (!closed && i == 0)
			{
				forward = at(1).Position - sample.Position;
			}
			else if (!closed && i == n - 1)
			{
				forward = sample.Position - at(n - 2).Position;
			}

			forward = glm::normalize(forward);
			const glm::vec3 flatRight = glm::normalize(glm::cross(forward, glm::vec3(0.0f, 1.0f, 0.0f)));
			const glm::vec3 flatUp = glm::cross(flatRight, forward);
			// Turning right leans the road into the bend (its right edge lower). An open path's
			// ends (a shortcut's junctions) are eased in over 40 m: switching the bank on in one
			// step put a 1 m twist across a shortcut's width (Red Rock Canyon's exit ramp).
			const float fromEnd = static_cast<float>(std::min(i, n - 1 - i)) * Spacing;
			const float b = closed ? bank[static_cast<std::size_t>(i)] + (shaped ? mainBanks[static_cast<std::size_t>(i)] : 0.0f) : bank[static_cast<std::size_t>(i)] * Engine::SmoothStep(10.0f, 50.0f, fromEnd);
			const float width = shaped ? mainWidths[static_cast<std::size_t>(i)] : halfWidth;
			sample.Forward = forward;
			sample.Right = glm::normalize(flatRight * std::cos(b) - flatUp * std::sin(b));
			sample.Up = glm::normalize(glm::cross(sample.Right, forward));
			sample.Curvature = curvature[static_cast<std::size_t>(i)];
			sample.HalfWidth = width;
			sample.OpenLeft = -width;
			sample.OpenRight = width;
			sample.Distance = static_cast<float>(i) * Spacing;
		}

		path.Length = closed ? static_cast<float>(n) * Spacing : static_cast<float>(n - 1) * Spacing;
		path.Spacing = Spacing;
	}

	void Track::ComputeRacingLine(TrackPath& path) const
	{
		auto& samples = path.Samples;
		const int n = static_cast<int>(samples.size());
		const bool closed = path.Closed;
		std::vector<float> offset(static_cast<std::size_t>(n), 0.0f);
		const int reach = 6;

		for (int pass = 0; pass < 320; ++pass)
		{
			for (int i = 0; i < n; ++i)
			{
				if (!closed && (i < 6 || i > n - 7))
				{
					continue;
				}

				const int a = closed ? ((i - reach) % n + n) % n : std::max(i - reach, 0);
				const int c = closed ? (i + reach) % n : std::min(i + reach, n - 1);
				const auto& sa = samples[static_cast<std::size_t>(a)];
				const auto& sc = samples[static_cast<std::size_t>(c)];
				const auto& s = samples[static_cast<std::size_t>(i)];
				const glm::vec3 pa = sa.Position + sa.Right * offset[static_cast<std::size_t>(a)];
				const glm::vec3 pc = sc.Position + sc.Right * offset[static_cast<std::size_t>(c)];
				const glm::vec3 target = (pa + pc) * 0.5f;
				const float limit = s.HalfWidth - (closed ? 2.4f : 1.6f);
				const float wanted = glm::dot(target - s.Position, s.Right);
				float& o = offset[static_cast<std::size_t>(i)];
				o = std::clamp(o + (wanted - o) * 0.5f, -limit, limit);
			}
		}

		// A last smoothing of the offsets themselves (clamping can leave kinks).
		for (int pass = 0; pass < 12; ++pass)
		{
			std::vector<float> next = offset;

			for (int i = 0; i < n; ++i)
			{
				if (!closed && (i < 2 || i > n - 3))
				{
					continue;
				}

				float sum = 0.0f;

				for (int j = -2; j <= 2; ++j)
				{
					sum += offset[static_cast<std::size_t>(closed ? ((i + j) % n + n) % n : i + j)];
				}

				next[static_cast<std::size_t>(i)] = sum / 5.0f;
			}

			offset = std::move(next);
		}

		for (int i = 0; i < n; ++i)
		{
			samples[static_cast<std::size_t>(i)].RacingOffset = offset[static_cast<std::size_t>(i)];
		}
	}

	void Track::ComputeSpeeds(TrackPath& path) const
	{
		auto& samples = path.Samples;
		const int n = static_cast<int>(samples.size());
		const bool closed = path.Closed;
		std::vector<glm::vec2> line(static_cast<std::size_t>(n));

		for (int i = 0; i < n; ++i)
		{
			const auto& s = samples[static_cast<std::size_t>(i)];
			const glm::vec3 p = s.Position + s.Right * s.RacingOffset;
			line[static_cast<std::size_t>(i)] = { p.x, p.z };
		}

		const auto curvature = Curvatures(line, closed, 7);
		constexpr float LateralGrip = 24.0f;
		constexpr float Braking = 19.0f;
		std::vector<float> speed(static_cast<std::size_t>(n));

		for (int i = 0; i < n; ++i)
		{
			const float k = std::abs(curvature[static_cast<std::size_t>(i)]);
			speed[static_cast<std::size_t>(i)] = k > 1e-5f ? std::min(std::sqrt(LateralGrip / k), 95.0f) : 95.0f;
		}

		// Braking zones before slow parts.
		for (int loop = 0; loop < (closed ? 2 : 1); ++loop)
		{
			for (int i = n - 1; i >= 0; --i)
			{
				const int next = closed ? (i + 1) % n : std::min(i + 1, n - 1);

				if (next == i)
				{
					continue;
				}

				const float limit = std::sqrt(speed[static_cast<std::size_t>(next)] * speed[static_cast<std::size_t>(next)] + 2.0f * Braking * Spacing);
				speed[static_cast<std::size_t>(i)] = std::min(speed[static_cast<std::size_t>(i)], limit);
			}
		}

		for (int i = 0; i < n; ++i)
		{
			samples[static_cast<std::size_t>(i)].MaxSpeed = speed[static_cast<std::size_t>(i)];
		}
	}

	void Track::BuildGrid()
	{
		grid.clear();

		for (std::size_t p = 0; p < paths.size(); ++p)
		{
			const auto& samples = paths[p].Samples;

			for (std::size_t i = 0; i < samples.size(); ++i)
			{
				const auto& position = samples[i].Position;
				const int cx = static_cast<int>(std::floor(position.x / cellSize));
				const int cz = static_cast<int>(std::floor(position.z / cellSize));
				grid[CellKey(cx, cz)].push_back(static_cast<std::uint32_t>(p << 20u | i));
			}
		}
	}

	TrackFrame Track::Sample(int pathIndex, float distance) const
	{
		const auto& path = paths[static_cast<std::size_t>(std::clamp(pathIndex, 0, GetRoadCount() - 1))];
		const int n = static_cast<int>(path.Samples.size());
		TrackFrame frame;

		if (n == 0)
		{
			return frame;
		}

		float d = distance;

		if (path.Closed)
		{
			d = std::fmod(d, path.Length);

			if (d < 0.0f)
			{
				d += path.Length;
			}
		}
		else
		{
			d = std::clamp(d, 0.0f, path.Length);
		}

		const float f = d / path.Spacing;
		int i = static_cast<int>(std::floor(f));
		const float t = f - static_cast<float>(i);
		i = path.Closed ? i % n : std::clamp(i, 0, n - 1);
		const int j = path.Closed ? (i + 1) % n : std::min(i + 1, n - 1);
		const auto& a = path.Samples[static_cast<std::size_t>(i)];
		const auto& b = path.Samples[static_cast<std::size_t>(j)];
		frame.Position = glm::mix(a.Position, b.Position, t);
		frame.Forward = glm::normalize(glm::mix(a.Forward, b.Forward, t));
		frame.Right = glm::normalize(glm::mix(a.Right, b.Right, t));
		frame.Up = glm::normalize(glm::mix(a.Up, b.Up, t));
		frame.HalfWidth = glm::mix(a.HalfWidth, b.HalfWidth, t);
		frame.RacingOffset = glm::mix(a.RacingOffset, b.RacingOffset, t);
		frame.MaxSpeed = glm::mix(a.MaxSpeed, b.MaxSpeed, t);
		frame.Curvature = glm::mix(a.Curvature, b.Curvature, t);
		frame.Flags = t < 0.5f ? a.Flags : b.Flags;
		return frame;
	}

	TrackLocation Track::LocateOnPath(int pathIndex, const glm::vec3& position, int from, int count) const
	{
		const auto& path = paths[static_cast<std::size_t>(pathIndex)];
		const int n = static_cast<int>(path.Samples.size());
		TrackLocation best;
		float bestDistance = std::numeric_limits<float>::max();
		const int segments = path.Closed ? n : n - 1;

		for (int k = 0; k < count; ++k)
		{
			int i = from + k;

			if (path.Closed)
			{
				i = (i % n + n) % n;
			}
			else if (i < 0 || i >= segments)
			{
				continue;
			}

			const int j = path.Closed ? (i + 1) % n : i + 1;
			const auto& a = path.Samples[static_cast<std::size_t>(i)];
			const auto& b = path.Samples[static_cast<std::size_t>(j)];
			const glm::vec3 ab = b.Position - a.Position;
			const float t = std::clamp(glm::dot(position - a.Position, ab) / std::max(glm::dot(ab, ab), 1e-4f), 0.0f, 1.0f);
			const glm::vec3 point = a.Position + ab * t;
			const glm::vec3 delta = position - point;
			// Horizontal distance first: a car in the air above its road is still on it.
			const float distance = glm::length(glm::vec2(delta.x, delta.z)) + std::abs(delta.y) * 0.25f;

			if (distance < bestDistance)
			{
				bestDistance = distance;
				const glm::vec3 right = glm::normalize(glm::mix(a.Right, b.Right, t));
				const glm::vec3 up = glm::normalize(glm::mix(a.Up, b.Up, t));
				best.Path = pathIndex;
				best.Index = i;
				best.T = t;
				best.Along = (static_cast<float>(i) + t) * path.Spacing;
				best.Lateral = glm::dot(delta, right);
				best.Height = glm::dot(delta, up);
				best.Valid = true;
			}
		}

		if (best.Valid)
		{
			best.MainDistance = ToMainDistance(pathIndex, best.Along);
		}

		return best;
	}

	TrackLocation Track::Locate(const glm::vec3& position, const TrackLocation* hint) const
	{
		const int cx = static_cast<int>(std::floor(position.x / cellSize));
		const int cz = static_cast<int>(std::floor(position.z / cellSize));
		// The nearest sample index per path among the cells around.
		std::vector<std::pair<int, int>> candidates;

		for (int dx = -1; dx <= 1; ++dx)
		{
			for (int dz = -1; dz <= 1; ++dz)
			{
				const auto found = grid.find(CellKey(cx + dx, cz + dz));

				if (found == grid.end())
				{
					continue;
				}

				for (const std::uint32_t entry : found->second)
				{
					if (static_cast<int>(entry >> 20u) >= open)
					{
						continue; // Nobody drives on a shut road.
					}

					candidates.emplace_back(static_cast<int>(entry >> 20u), static_cast<int>(entry & 0xfffffu));
				}
			}
		}

		TrackLocation best;
		float bestScore = std::numeric_limits<float>::max();

		const auto consider = [&](const TrackLocation& location)
		{
			if (!location.Valid)
			{
				return;
			}

			const auto& sample = paths[static_cast<std::size_t>(location.Path)].Samples[static_cast<std::size_t>(location.Index)];
			float score = std::max(0.0f, std::abs(location.Lateral) - sample.HalfWidth) + std::abs(location.Height) * 0.3f +
				std::abs(location.Lateral) * 0.02f;

			if (hint && hint->Valid && hint->Path == location.Path)
			{
				score -= 0.6f;
			}

			if (score < bestScore)
			{
				bestScore = score;
				best = location;
			}
		};

		if (hint && hint->Valid && hint->Path < GetPathCount())
		{
			consider(LocateOnPath(hint->Path, position, hint->Index - 12, 26));
		}

		// One search per path around its nearest candidate.
		std::vector<std::pair<int, float>> nearest(paths.size(), { -1, std::numeric_limits<float>::max() });

		for (const auto& [path, index] : candidates)
		{
			const float d = glm::length(paths[static_cast<std::size_t>(path)].Samples[static_cast<std::size_t>(index)].Position - position);

			if (d < nearest[static_cast<std::size_t>(path)].second)
			{
				nearest[static_cast<std::size_t>(path)] = { index, d };
			}
		}

		for (std::size_t p = 0; p < nearest.size(); ++p)
		{
			if (nearest[p].first >= 0)
			{
				consider(LocateOnPath(static_cast<int>(p), position, nearest[p].first - 3, 7));
			}
		}

		if (!best.Valid)
		{
			// Far from everything: the whole main loop.
			consider(LocateOnPath(0, position, 0, static_cast<int>(paths[0].Samples.size())));
		}

		return best;
	}

	float Track::ToMainDistance(int path, float along) const
	{
		if (path <= 0)
		{
			return along;
		}

		const auto& branch = paths[static_cast<std::size_t>(path)];
		const auto& main = paths[0];
		const float start = main.Samples[static_cast<std::size_t>(branch.EntryIndex)].Distance;
		// Metre for metre where the two run together at both ends (so that changing from one road to
		// the other is no step in the race), and the saving spread over the rest.
		const float both = std::min(100.0f, std::min(branch.Length, branch.MainSpan) * 0.3f);
		const float d = std::clamp(along, 0.0f, branch.Length);
		float on = d;

		if (d > branch.Length - both)
		{
			on = branch.MainSpan - (branch.Length - d);
		}
		else if (d > both)
		{
			on = both + (d - both) * (branch.MainSpan - 2.0f * both) / std::max(branch.Length - 2.0f * both, 1.0f);
		}

		return std::fmod(start + on, main.Length);
	}

	TrackLocation Track::LocateNear(int path, const glm::vec3& position) const
	{
		const int cx = static_cast<int>(std::floor(position.x / cellSize));
		const int cz = static_cast<int>(std::floor(position.z / cellSize));
		const auto& samples = paths[static_cast<std::size_t>(path)].Samples;
		float best = std::numeric_limits<float>::max();
		int nearest = -1;

		for (int dx = -1; dx <= 1; ++dx)
		{
			for (int dz = -1; dz <= 1; ++dz)
			{
				const auto found = grid.find(CellKey(cx + dx, cz + dz));

				if (found == grid.end())
				{
					continue;
				}

				for (const std::uint32_t entry : found->second)
				{
					if (static_cast<int>(entry >> 20u) != path)
					{
						continue;
					}

					const glm::vec3 delta = samples[entry & 0xfffffu].Position - position;
					const float d = glm::length(glm::vec2(delta.x, delta.z)) + std::abs(delta.y) * 0.25f;

					if (d < best)
					{
						best = d;
						nearest = static_cast<int>(entry & 0xfffffu);
					}
				}
			}
		}

		return nearest < 0 ? TrackLocation{} : LocateOnPath(path, position, nearest - 3, 7);
	}

	TrackLocation Track::OtherRoad(const TrackLocation& on, const glm::vec3& position) const
	{
		const int n = static_cast<int>(paths[0].Samples.size());
		TrackLocation best;

		for (int b = 1; b < open; ++b)
		{
			const TrackPath& branch = paths[static_cast<std::size_t>(b)];
			TrackLocation other;

			if (on.Path == 0)
			{
				const auto apart = [&](int index) { return std::abs((on.Index - index + n + n / 2) % n - n / 2); };

				if (apart(branch.EntryIndex) > 90 && apart(branch.ExitIndex) > 90)
				{
					continue;
				}

				other = LocateNear(b, position);
				// Past either end there is no such road.
				other.Valid = other.Valid && other.Along > 0.5f && other.Along < branch.Length - 0.5f;
			}
			else if (on.Path == b)
			{
				if (std::min(on.Along, branch.Length - on.Along) > 180.0f)
				{
					return {};
				}

				other = LocateNear(0, position);
			}

			if (other.Valid && std::abs(other.Height) < 4.0f && (!best.Valid || std::abs(other.Lateral) < std::abs(best.Lateral)))
			{
				best = other;
			}
		}

		return best;
	}

	float Track::DistanceToRoad(const glm::vec3& position, float* halfWidth, float* roadHeight) const
	{
		const int cx = static_cast<int>(std::floor(position.x / cellSize));
		const int cz = static_cast<int>(std::floor(position.z / cellSize));
		float best = std::numeric_limits<float>::max();
		const TrackSample* nearest = nullptr;

		for (int radius = 1; radius <= 4 && !nearest; ++radius)
		{
			for (int dx = -radius; dx <= radius; ++dx)
			{
				for (int dz = -radius; dz <= radius; ++dz)
				{
					const auto found = grid.find(CellKey(cx + dx, cz + dz));

					if (found == grid.end())
					{
						continue;
					}

					for (const std::uint32_t entry : found->second)
					{
						const auto& sample = paths[entry >> 20u].Samples[entry & 0xfffffu];
						const glm::vec2 delta(sample.Position.x - position.x, sample.Position.z - position.z);
						// The nearest edge, not centre: beside a shortcut's end a point can be nearer its
						// middle and still stand in the wider main road.
						const float d = glm::length(delta) - sample.HalfWidth;

						if (d < best)
						{
							best = d;
							nearest = &sample;
						}
					}
				}
			}
		}

		if (!nearest)
		{
			if (halfWidth)
			{
				*halfWidth = 0.0f;
			}

			if (roadHeight)
			{
				*roadHeight = 0.0f;
			}

			return 1e6f;
		}

		// Perpendicular distance to the sample's cross line is closer to the truth than the
		// distance to its centre.
		const glm::vec3 delta = position - nearest->Position;
		const float lateral = std::abs(glm::dot(delta, nearest->Right));
		const float along = std::abs(glm::dot(delta, nearest->Forward));

		if (halfWidth)
		{
			*halfWidth = nearest->HalfWidth;
		}

		if (roadHeight)
		{
			*roadHeight = nearest->Position.y + glm::dot(nearest->Right, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::dot(delta, nearest->Right);
		}

		return along < Spacing * 1.5f ? lateral : best + nearest->HalfWidth;
	}

	int Track::FindBranchAhead(float mainDistance, float lookAhead) const
	{
		const float length = GetLength();

		for (int p = 1; p < GetPathCount(); ++p)
		{
			const float entry = paths[0].Samples[static_cast<std::size_t>(paths[static_cast<std::size_t>(p)].EntryIndex)].Distance;
			float ahead = entry - mainDistance;

			if (ahead < 0.0f)
			{
				ahead += length;
			}

			if (ahead <= lookAhead)
			{
				return p;
			}
		}

		return 0;
	}

	float Track::GapAhead(int path, float along, float range) const
	{
		const TrackPath& road = paths[static_cast<std::size_t>(path)];
		const int n = static_cast<int>(road.Samples.size());
		const int from = static_cast<int>(along / road.Spacing);

		for (int k = 0; k <= static_cast<int>(range / road.Spacing); ++k)
		{
			const int i = road.Closed ? (from + k) % n : std::min(from + k, n - 1);

			if (road.Samples[static_cast<std::size_t>(i)].Flags & TrackGap)
			{
				return static_cast<float>(k) * road.Spacing;
			}
		}

		return -1.0f;
	}

	float Track::LimitRise(int path, float along, float speed, float rise) const
	{
		const TrackPath& road = paths[static_cast<std::size_t>(path)];
		const auto at = [&](float d) { return road.Closed ? std::fmod(d + road.Length, road.Length) : std::clamp(d, 0.0f, road.Length); };
		const float ahead = GapAhead(path, along, 8.0f);
		float gap = 0.0f;

		if (ahead >= 0.0f)
		{
			for (gap = 0.0f; gap < 90.0f && (Sample(path, at(along + ahead + gap)).Flags & TrackGap); gap += road.Spacing)
			{
			}
		}

		const float reach = FlightReach(gap);
		const float time = reach / std::max(speed, 20.0f);
		const float drop = Sample(path, along).Position.y - Sample(path, at(along + reach)).Position.y;
		return std::min(rise, 0.5f * 9.81f * time - drop / time);
	}

	void Track::FindFlights()
	{
		flights.clear();

		for (int p = 0; p < GetPathCount(); ++p)
		{
			const TrackPath& road = paths[static_cast<std::size_t>(p)];
			const int n = static_cast<int>(road.Samples.size());

			for (int i = 1; i < n; ++i)
			{
				// The last sample of the ramp is the lip.
				if (!(road.Samples[static_cast<std::size_t>(i)].Flags & TrackJump) || (road.Samples[static_cast<std::size_t>((i + 1) % n)].Flags & TrackJump))
				{
					continue;
				}

				FlightZone zone;
				zone.Path = p;
				zone.Lip = static_cast<float>(i) * road.Spacing;
				zone.Height.assign(80, 0.0f);
				const TrackFrame lip = Sample(p, zone.Lip);
				const float slope = (lip.Position.y - Sample(p, std::max(zone.Lip - 4.0f, 0.0f)).Position.y) / 4.0f;

				for (float speed = 30.0f; speed <= 110.0f; speed += 5.0f)
				{
					const float rise = LimitRise(p, zone.Lip, speed, speed * std::max(slope, 0.0f));

					for (std::size_t k = 0; k < zone.Height.size(); ++k)
					{
						const float d = static_cast<float>(k) * 2.0f;
						const float t = d / speed;
						const float where = road.Closed ? std::fmod(zone.Lip + d, road.Length) : std::min(zone.Lip + d, road.Length);
						zone.Height[k] = std::max(zone.Height[k], lip.Position.y + rise * t - 0.5f * 9.81f * t * t - Sample(p, where).Position.y);
					}
				}

				flights.push_back(std::move(zone));
			}
		}
	}

	float Track::FlightHeight(int path, float along) const
	{
		float most = 0.0f;

		for (const FlightZone& zone : flights)
		{
			const TrackPath& road = paths[static_cast<std::size_t>(zone.Path)];
			const float d = road.Closed ? std::fmod(along - zone.Lip + road.Length * 2.0f, road.Length) : along - zone.Lip;

			if (zone.Path == path && d >= 0.0f && d < static_cast<float>(zone.Height.size()) * 2.0f)
			{
				most = std::max(most, zone.Height[static_cast<std::size_t>(d * 0.5f)]);
			}
		}

		return most;
	}

	bool Track::InStunt(float mainDistance) const
	{
		const float length = GetLength();
		return GapAhead(0, std::fmod(mainDistance - 150.0f + length, length), 310.0f) >= 0.0f;
	}

	bool Track::OpenEdge(int path, int index, float side) const
	{
		const TrackSample& sample = paths[static_cast<std::size_t>(path)].Samples[static_cast<std::size_t>(index)];
		glm::vec3 right(sample.Right.x, 0.0f, sample.Right.z);

		if (glm::length(right) < 1e-4f)
		{
			return false;
		}

		right = glm::normalize(right) * side;

		// Both 1 m and 2.5 m out (a barrier's collider reaches about 2 m): open when neither is
		// on any other road's surface at about this height.
		for (const float out : { 1.0f, 2.5f })
		{
			const glm::vec3 point = sample.Position + right * (sample.HalfWidth + out);

			for (int q = 0; q < static_cast<int>(paths.size()); ++q)
			{
				if (q == path)
				{
					continue;
				}

				const TrackPath& other = paths[static_cast<std::size_t>(q)];
				const auto on = LocateNear(q, point);

				if (on.Valid && std::abs(on.Height) < 3.0f && std::abs(on.Lateral) < other.Samples[static_cast<std::size_t>(on.Index)].HalfWidth + 0.3f)
				{
					if (other.Closed || (on.Along > 0.5f && on.Along < other.Length - 0.5f))
					{
						return false;
					}
				}
			}
		}

		return true;
	}

} // namespace TakedownRush
