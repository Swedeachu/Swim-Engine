#include "Game/Racing/Track.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace Game::Racing
{

	namespace
	{

		constexpr float Spacing = 2.0f;
		constexpr float TwoPi = glm::two_pi<float>();

		// A small repeatable generator (the track must come out the same everywhere).
		struct Rng
		{
			std::uint32_t State;

			explicit Rng(std::uint32_t seed) : State(seed * 2654435761u + 0x9e3779b9u) {}

			std::uint32_t Next()
			{
				State = State * 747796405u + 2891336453u;
				const std::uint32_t word = ((State >> ((State >> 28u) + 4u)) ^ State) * 277803737u;
				return (word >> 22u) ^ word;
			}

			float Unit() { return static_cast<float>(Next() & 0xffffffu) / 16777215.0f; }

			float Range(float a, float b) { return a + (b - a) * Unit(); }

			float Signed() { return Unit() * 2.0f - 1.0f; }

			int Int(int n) { return n <= 0 ? 0 : static_cast<int>(Next() % static_cast<std::uint32_t>(n)); }
		};

		float Cross2(const glm::vec2& a, const glm::vec2& b)
		{
			return a.x * b.y - a.y * b.x;
		}

		// Centripetal Catmull-Rom through a closed list of points, densely.
		std::vector<glm::vec2> CatmullRomClosed(const std::vector<glm::vec2>& points, float step)
		{
			std::vector<glm::vec2> out;
			const std::size_t n = points.size();

			for (std::size_t i = 0; i < n; ++i)
			{
				const glm::vec2 p0 = points[(i + n - 1) % n];
				const glm::vec2 p1 = points[i];
				const glm::vec2 p2 = points[(i + 1) % n];
				const glm::vec2 p3 = points[(i + 2) % n];
				const auto knot = [](const glm::vec2& a, const glm::vec2& b, float t)
				{
					return t + std::sqrt(std::max(glm::length(b - a), 0.01f));
				};
				const float t0 = 0.0f;
				const float t1 = knot(p0, p1, t0);
				const float t2 = knot(p1, p2, t1);
				const float t3 = knot(p2, p3, t2);
				const int steps = std::max(2, static_cast<int>(glm::length(p2 - p1) / step));

				for (int s = 0; s < steps; ++s)
				{
					const float t = t1 + (t2 - t1) * static_cast<float>(s) / static_cast<float>(steps);
					const glm::vec2 a1 = (t1 - t) / (t1 - t0) * p0 + (t - t0) / (t1 - t0) * p1;
					const glm::vec2 a2 = (t2 - t) / (t2 - t1) * p1 + (t - t1) / (t2 - t1) * p2;
					const glm::vec2 a3 = (t3 - t) / (t3 - t2) * p2 + (t - t2) / (t3 - t2) * p3;
					const glm::vec2 b1 = (t2 - t) / (t2 - t0) * a1 + (t - t0) / (t2 - t0) * a2;
					const glm::vec2 b2 = (t3 - t) / (t3 - t1) * a2 + (t - t1) / (t3 - t1) * a3;
					out.push_back((t2 - t) / (t2 - t1) * b1 + (t - t1) / (t2 - t1) * b2);
				}
			}

			return out;
		}

		// A closed polygon with its corners rounded to arcs (city blocks).
		std::vector<glm::vec2> FilletClosed(const std::vector<glm::vec2>& points, float radius, float step)
		{
			std::vector<glm::vec2> out;
			const std::size_t n = points.size();

			for (std::size_t i = 0; i < n; ++i)
			{
				const glm::vec2 prev = points[(i + n - 1) % n];
				const glm::vec2 corner = points[i];
				const glm::vec2 next = points[(i + 1) % n];
				const glm::vec2 a = glm::normalize(prev - corner);
				const glm::vec2 b = glm::normalize(next - corner);
				const float angle = std::acos(std::clamp(glm::dot(a, b), -1.0f, 1.0f));

				if (angle < 0.08f || angle > glm::pi<float>() - 0.08f)
				{
					out.push_back(corner);
					continue;
				}

				const float maxRadius =
					std::min(glm::length(prev - corner), glm::length(next - corner)) * 0.45f * std::tan(angle * 0.5f);
				const float r = std::min(radius, maxRadius);
				const float cut = r / std::tan(angle * 0.5f);
				const glm::vec2 start = corner + a * cut;
				const glm::vec2 end = corner + b * cut;
				const glm::vec2 bisector = glm::normalize(a + b);
				const glm::vec2 centre = corner + bisector * (r / std::sin(angle * 0.5f));
				float a0 = std::atan2(start.y - centre.y, start.x - centre.x);
				float a1 = std::atan2(end.y - centre.y, end.x - centre.x);
				float sweep = a1 - a0;

				while (sweep > glm::pi<float>())
				{
					sweep -= TwoPi;
				}

				while (sweep < -glm::pi<float>())
				{
					sweep += TwoPi;
				}

				const int arcSteps = std::max(2, static_cast<int>(std::abs(sweep) * r / step));

				for (int s = 0; s <= arcSteps; ++s)
				{
					const float t = a0 + sweep * static_cast<float>(s) / static_cast<float>(arcSteps);
					out.push_back(centre + glm::vec2(std::cos(t), std::sin(t)) * r);
				}

				// The straight to the next corner.
				const glm::vec2 nextCorner = points[(i + 1) % n];
				const glm::vec2 following = points[(i + 2) % n];
				const glm::vec2 na = glm::normalize(corner - nextCorner);
				const glm::vec2 nb = glm::normalize(following - nextCorner);
				const float nextAngle = std::clamp(std::acos(std::clamp(glm::dot(na, nb), -1.0f, 1.0f)), 0.08f, glm::pi<float>() - 0.08f);
				const float nextMax =
					std::min(glm::length(corner - nextCorner), glm::length(following - nextCorner)) * 0.45f * std::tan(nextAngle * 0.5f);
				const float nextCut = std::min(radius, nextMax) / std::tan(nextAngle * 0.5f);
				const glm::vec2 lineEnd = nextCorner + na * nextCut;
				const float length = glm::length(lineEnd - end);
				const int lineSteps = std::max(1, static_cast<int>(length / step));

				for (int s = 1; s < lineSteps; ++s)
				{
					out.push_back(glm::mix(end, lineEnd, static_cast<float>(s) / static_cast<float>(lineSteps)));
				}
			}

			return out;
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

		float SmoothStep(float a, float b, float x)
		{
			const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
			return t * t * (3.0f - 2.0f * t);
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

	void Track::BuildMainCenterline(std::uint32_t attemptSeed, std::vector<glm::vec2>& outline) const
	{
		Rng rng(attemptSeed);
		const int count = std::max(6, theme->ControlPoints);
		const float radius = theme->Radius;
		std::vector<glm::vec2> control;
		std::vector<float> noise(static_cast<std::size_t>(count));

		for (auto& value : noise)
		{
			value = rng.Signed();
		}

		// Neighbouring points wander together: smoother outlines with a few bold features.
		std::vector<float> smooth(noise.size());

		for (int i = 0; i < count; ++i)
		{
			smooth[static_cast<std::size_t>(i)] = noise[static_cast<std::size_t>(i)] * 0.6f +
				0.2f * (noise[static_cast<std::size_t>((i + 1) % count)] + noise[static_cast<std::size_t>((i + count - 1) % count)]);
		}

		const float stretch = rng.Range(0.75f, 1.3f); // Not every loop is round.
		// Features: deep pokes inward make hairpins (and the shortcuts across their mouths),
		// bulges outward make long sweepers.
		std::vector<float> feature(static_cast<std::size_t>(count), 1.0f);

		if (theme->Shape == Layout::Flowing)
		{
			const int pokes = 1 + rng.Int(3);

			for (int k = 0; k < pokes; ++k)
			{
				feature[static_cast<std::size_t>(rng.Int(count))] = rng.Range(0.42f, 0.62f);
			}

			const int bulges = rng.Int(3);

			for (int k = 0; k < bulges; ++k)
			{
				auto& f = feature[static_cast<std::size_t>(rng.Int(count))];
				f = f < 1.0f ? f : rng.Range(1.18f, 1.32f);
			}
		}

		for (int i = 0; i < count; ++i)
		{
			const float angle = TwoPi * (static_cast<float>(i) + rng.Signed() * 0.3f) / static_cast<float>(count);
			float r = radius * (1.0f + theme->Roughness * (0.55f * smooth[static_cast<std::size_t>(i)] + 0.25f * rng.Signed()));
			r *= feature[static_cast<std::size_t>(i)];

			if (theme->Shape == Layout::Switchback)
			{
				// Most odd points dive in for a hairpin, by a different depth each time.
				r = (i % 2 == 0 || rng.Unit() < 0.25f) ? radius * rng.Range(0.92f, 1.22f) : radius * rng.Range(0.4f, 0.7f);
			}

			r = std::max(r, radius * 0.38f);
			control.emplace_back(std::cos(angle) * r * stretch, std::sin(angle) * r / stretch);
		}

		if (theme->Shape == Layout::Blocks)
		{
			// Snap to a street grid and join neighbours with right angles.
			const float grid = std::max(60.0f, radius / 3.5f);
			std::vector<glm::vec2> blocks;

			for (auto& point : control)
			{
				point = glm::round(point / grid) * grid;
			}

			for (int i = 0; i < count; ++i)
			{
				const glm::vec2 a = control[static_cast<std::size_t>(i)];
				const glm::vec2 b = control[static_cast<std::size_t>((i + 1) % count)];

				if (blocks.empty() || glm::length(blocks.back() - a) > 1.0f)
				{
					blocks.push_back(a);
				}

				if (std::abs(a.x - b.x) > 1.0f && std::abs(a.y - b.y) > 1.0f)
				{
					// The corner farther out keeps the loop from folding into itself.
					const glm::vec2 c1(b.x, a.y);
					const glm::vec2 c2(a.x, b.y);
					blocks.push_back(glm::length(c1) > glm::length(c2) ? c1 : c2);
				}
			}

			// Drop repeats and points in the middle of a straight.
			std::vector<glm::vec2> cleaned;

			for (std::size_t i = 0; i < blocks.size(); ++i)
			{
				const glm::vec2 prev = blocks[(i + blocks.size() - 1) % blocks.size()];
				const glm::vec2 point = blocks[i];
				const glm::vec2 next = blocks[(i + 1) % blocks.size()];

				if (glm::length(point - prev) < 1.0f)
				{
					continue;
				}

				if (std::abs(Cross2(glm::normalize(point - prev), glm::normalize(next - point))) < 0.05f &&
					glm::dot(point - prev, next - point) > 0.0f)
				{
					continue;
				}

				cleaned.push_back(point);
			}

			if (cleaned.size() < 4)
			{
				cleaned = control;
			}

			outline = FilletClosed(cleaned, 42.0f, 1.0f);
		}
		else
		{
			outline = CatmullRomClosed(control, 1.0f);
		}

		// Coarse first (smoothing spreads a bend over few points per pass), then fine.
		const float minRadius = theme->Shape == Layout::Switchback ? 38.0f : 46.0f;
		outline = Resample(outline, 8.0f, true);
		EnforceRadius(outline, minRadius * 1.1f, true, 8.0f);
		outline = Resample(outline, Spacing, true);
		EnforceRadius(outline, minRadius, true);
		// Gentle smoothing removes the small kinks the fillets and pulls left.
		for (int pass = 0; pass < 6; ++pass)
		{
			std::vector<glm::vec2> next = outline;
			const std::size_t n = outline.size();

			for (std::size_t i = 0; i < n; ++i)
			{
				next[i] = outline[i] * 0.5f + (outline[(i + n - 1) % n] + outline[(i + 1) % n]) * 0.25f;
			}

			outline = std::move(next);
		}

		outline = Resample(outline, Spacing, true);
	}

	void Track::Generate(const TrackTheme& value)
	{
		theme = &value;
		lanesPerSide = std::max(1, value.LanesPerSide);
		laneWidth = value.LaneWidth;
		attempts = 0;
		failures = {};

		for (std::uint32_t attempt = 0; attempt < 80; ++attempt)
		{
			++attempts;

			// Wide roads sometimes find no room for a shortcut: after a while, do without.
			requireShortcuts = attempt < 30;

			if (TryGenerate(value.Seed * 7919u + attempt * 104729u))
			{
				return;
			}
		}

		// Last resort: a plain oval always works.
		TrackTheme oval = value;
		oval.Roughness = 0.0f;
		oval.Shape = Layout::Flowing;
		oval.Shortcuts = 0;
		const TrackTheme* saved = theme;
		theme = &oval;
		TryGenerate(1u);
		theme = saved;
	}

	bool Track::TryGenerate(std::uint32_t attemptSeed)
	{
		seed = attemptSeed;
		paths.clear();
		paths.reserve(16); // BuildBranches keeps a reference to the main loop while it adds.
		grid.clear();
		std::vector<glm::vec2> outline;
		BuildMainCenterline(attemptSeed, outline);
		// Wide shoulders: room to swing out round traffic and keep clear of the barriers.
		const float halfWidth = static_cast<float>(lanesPerSide) * laneWidth + 3.6f;
		const int n = static_cast<int>(outline.size());

		if (n < 200)
		{
			++failures.TooShort;
			return false;
		}

		// The loop may not come near itself (two roads side by side need a wall between).
		{
			std::unordered_map<std::uint64_t, std::vector<int>> cells;
			const float cell = 40.0f;

			for (int i = 0; i < n; ++i)
			{
				const glm::vec2 p = outline[static_cast<std::size_t>(i)];
				cells[CellKey(static_cast<int>(std::floor(p.x / cell)), static_cast<int>(std::floor(p.y / cell)))].push_back(i);
			}

			const float minimum = halfWidth * 2.0f + 22.0f;
			const int skip = static_cast<int>((minimum * 2.2f) / Spacing);

			for (int i = 0; i < n; ++i)
			{
				const glm::vec2 p = outline[static_cast<std::size_t>(i)];
				const int cx = static_cast<int>(std::floor(p.x / cell));
				const int cz = static_cast<int>(std::floor(p.y / cell));

				for (int dx = -1; dx <= 1; ++dx)
				{
					for (int dz = -1; dz <= 1; ++dz)
					{
						const auto found = cells.find(CellKey(cx + dx, cz + dz));

						if (found == cells.end())
						{
							continue;
						}

						for (const int j : found->second)
						{
							const int gap = std::min(std::abs(i - j), n - std::abs(i - j));

							if (gap > skip && glm::length(outline[static_cast<std::size_t>(j)] - p) < minimum)
							{
								++failures.SelfClose;
								return false;
							}
						}
					}
				}
			}
		}

		// Start on the middle of the longest straight.
		{
			const auto k = Curvatures(outline, true, 4);
			int bestStart = 0;
			int bestLength = 0;
			int run = 0;

			for (int i = 0; i < n * 2; ++i)
			{
				if (std::abs(k[static_cast<std::size_t>(i % n)]) < 1.0f / 400.0f)
				{
					++run;

					if (run > bestLength && run < n)
					{
						bestLength = run;
						bestStart = i - run + 1;
					}
				}
				else
				{
					run = 0;
				}
			}

			const int start = ((bestStart + bestLength / 2) % n + n) % n;
			std::rotate(outline.begin(), outline.begin() + start, outline.end());
		}

		// Run clockwise or not, the start straight is driven toward -z or wherever it points;
		// nothing depends on the direction.
		TrackPath main;
		main.Closed = true;
		main.Samples.resize(static_cast<std::size_t>(n));
		const float length = static_cast<float>(n) * Spacing;
		main.Length = length;
		main.Spacing = Spacing;
		Rng rng(attemptSeed ^ 0xA5A5u);
		const float phase1 = rng.Range(0.0f, TwoPi);
		const float phase2 = rng.Range(0.0f, TwoPi);
		const float phase3 = rng.Range(0.0f, TwoPi);

		for (int i = 0; i < n; ++i)
		{
			auto& sample = main.Samples[static_cast<std::size_t>(i)];
			const float d = static_cast<float>(i) * Spacing;
			const float u = d / length * TwoPi;
			const float h = theme->HillHeight * (0.55f * std::sin(2.0f * u + phase1) + 0.3f * std::sin(3.0f * u + phase2) +
								0.15f * std::sin(5.0f * u + phase3));
			sample.Position = { outline[static_cast<std::size_t>(i)].x, h, outline[static_cast<std::size_t>(i)].y };
			sample.Distance = d;
			sample.HalfWidth = halfWidth;
		}

		// Flat start straight.
		for (int i = -60; i <= 60; ++i)
		{
			auto& sample = main.Samples[static_cast<std::size_t>((i + n) % n)];
			const float flat = SmoothStep(60.0f, 30.0f, static_cast<float>(std::abs(i)));
			sample.Position.y = glm::mix(sample.Position.y, main.Samples[0].Position.y, flat);
		}

		main.Samples[0].Flags |= TrackStart;
		paths.push_back(std::move(main));

		if (!BuildBranches(attemptSeed))
		{
			++failures.NoShortcut;
			return false;
		}

		// Jumps and tunnels on the main loop, away from the start and the junctions.
		auto& mainPath = paths[0];
		std::vector<std::uint8_t> busy(static_cast<std::size_t>(n), 0);

		const auto markBusy = [&](int from, int to, int margin)
		{
			for (int i = from - margin; i <= to + margin; ++i)
			{
				busy[static_cast<std::size_t>((i % n + n) % n)] = 1;
			}
		};
		markBusy(-50, 50, 0);

		for (std::size_t b = 1; b < paths.size(); ++b)
		{
			markBusy(paths[b].EntryIndex, paths[b].EntryIndex, 40);
			markBusy(paths[b].ExitIndex, paths[b].ExitIndex, 40);
		}

		const auto k = Curvatures(
			[&]
			{
				std::vector<glm::vec2> flat(static_cast<std::size_t>(n));

				for (int i = 0; i < n; ++i)
				{
					flat[static_cast<std::size_t>(i)] = { mainPath.Samples[static_cast<std::size_t>(i)].Position.x,
						mainPath.Samples[static_cast<std::size_t>(i)].Position.z };
				}

				return flat;
			}(),
			true, 4);

		const auto findStraight = [&](int span, float maxCurvature) -> int
		{
			for (int tries = 0; tries < 200; ++tries)
			{
				const int start = rng.Int(n);
				bool ok = true;

				for (int i = 0; i < span && ok; ++i)
				{
					const int index = (start + i) % n;
					ok = !busy[static_cast<std::size_t>(index)] && std::abs(k[static_cast<std::size_t>(index)]) < maxCurvature;
				}

				if (ok)
				{
					return start;
				}
			}

			return -1;
		};

		for (int j = 0; j < theme->Jumps; ++j)
		{
			// Ramp up 44 m, lip, then a steep drop of 14 m, then 40 m of landing.
			const int start = findStraight(52, 1.0f / 300.0f);

			if (start < 0)
			{
				break;
			}

			const float height = 3.4f;

			for (int i = 0; i < 52; ++i)
			{
				const float d = static_cast<float>(i) * Spacing;
				float bump = 0.0f;

				if (d < 44.0f)
				{
					bump = height * SmoothStep(0.0f, 44.0f, d);
				}
				else
				{
					bump = height * (1.0f - SmoothStep(44.0f, 58.0f, d));
				}

				auto& sample = mainPath.Samples[static_cast<std::size_t>((start + i) % n)];
				sample.Position.y += bump;

				if (i == 21 || i == 22)
				{
					sample.Flags |= TrackJump;
				}
			}

			markBusy(start, start + 52, 30);
		}

		for (int t = 0; t < theme->Tunnels; ++t)
		{
			const int span = 70 + rng.Int(60);
			const int start = findStraight(span, 1.0f / 60.0f);

			if (start < 0)
			{
				break;
			}

			for (int i = 0; i < span; ++i)
			{
				mainPath.Samples[static_cast<std::size_t>((start + i) % n)].Flags |= TrackTunnel;
			}

			markBusy(start, start + span, 20);
		}

		FinishPath(paths[0], halfWidth);
		const float branchHalfWidth = laneWidth * 1.45f + 2.0f; // Shortcuts wide enough to take at speed.

		// While a branch still overlaps the main road it keeps to the main road's (banked) surface,
		// and only climbs or drops once it is clear. A straight blend between its ends ignored the
		// main road's hills and banking, so a shortcut stood up to 1.6 m off the lanes it shared
		// (a wall across them on Sunset Boulevard) or dipped under the main road's edge where it
		// rejoined (a kerb on Red Rock Canyon).
		std::vector<std::vector<std::pair<float, int>>> surfaceWeights(paths.size());

		for (std::size_t b = 1; b < paths.size(); ++b)
		{
			auto& branch = paths[b];
			const auto& main = paths[0].Samples;
			const int n = static_cast<int>(main.size());
			const int m = static_cast<int>(branch.Samples.size());
			const float overlap = halfWidth + branchHalfWidth;

			for (int k = 0; k < m; ++k)
			{
				auto& sample = branch.Samples[static_cast<std::size_t>(k)];
				const glm::vec2 p(sample.Position.x, sample.Position.z);
				const int around = k < m / 2 ? branch.EntryIndex : branch.ExitIndex;
				float best = 1e9f;
				int nearest = around;

				for (int i = around - 40; i <= around + 40; ++i)
				{
					const int wrapped = (i % n + n) % n;
					const auto& q = main[static_cast<std::size_t>(wrapped)].Position;
					const float d = glm::length(glm::vec2(q.x, q.z) - p);

					if (d < best)
					{
						best = d;
						nearest = wrapped;
					}
				}

				const TrackSample& q = main[static_cast<std::size_t>(nearest)];
				// The main surface under this point: its banked plane, held level past the road's edge.
				glm::vec3 offset(p.x - q.Position.x, 0.0f, p.y - q.Position.z);
				const glm::vec3 flatRight = glm::normalize(glm::vec3(q.Right.x, 0.0f, q.Right.z));
				const float across = glm::dot(offset, flatRight);
				offset -= flatRight * (across - std::clamp(across, -q.HalfWidth, q.HalfWidth));
				const float surface = q.Position.y - (q.Up.x * offset.x + q.Up.z * offset.z) / std::max(q.Up.y, 0.2f) - 0.04f;
				// Only near its own junction (a hairpin's shortcut passes close to the road on the
				// far side of the bend too), and eased over a longer stretch than the 30 m that
				// kinked the hilly tracks' shortcuts 17% in grade.
				const float fromEnd = static_cast<float>(std::min(k, m - 1 - k)) * Spacing;
				const float w = SmoothStep(overlap + 40.0f, overlap, best) * SmoothStep(58.0f, 30.0f, fromEnd);
				sample.Position.y = glm::mix(sample.Position.y, surface, w);
				surfaceWeights[b].push_back({ w, nearest });
			}
		}

		for (std::size_t b = 1; b < paths.size(); ++b)
		{
			// Smooth the climb away from the main road's surface: the junction stays locked to
			// it (by its weight), the rest relaxes, so the grade bends instead of kinking.
			auto& heights = paths[b].Samples;
			const int count = static_cast<int>(heights.size());

			for (int pass = 0; pass < 40 && count > 4; ++pass)
			{
				std::vector<float> next(static_cast<std::size_t>(count));

				for (int k = 0; k < count; ++k)
				{
					const float y = heights[static_cast<std::size_t>(k)].Position.y;

					if (k == 0 || k == count - 1)
					{
						next[static_cast<std::size_t>(k)] = y;
						continue;
					}

					const float smoothed = (heights[static_cast<std::size_t>(k - 1)].Position.y + 2.0f * y + heights[static_cast<std::size_t>(k + 1)].Position.y) * 0.25f;
					const float lock = k < static_cast<int>(surfaceWeights[b].size()) ? surfaceWeights[b][static_cast<std::size_t>(k)].first : 0.0f;
					next[static_cast<std::size_t>(k)] = glm::mix(smoothed, y, lock);
				}

				for (int k = 0; k < count; ++k)
				{
					heights[static_cast<std::size_t>(k)].Position.y = next[static_cast<std::size_t>(k)];
				}
			}

			FinishPath(paths[b], branchHalfWidth);

			// Where it still overlaps the main road it takes on that road's cross-slope (its own
			// banking stood its edges up to a metre off the shared lanes).
			auto& branch = paths[b];

			for (std::size_t k = 0; k < branch.Samples.size() && k < surfaceWeights[b].size(); ++k)
			{
				const auto [w, nearest] = surfaceWeights[b][k];

				if (w <= 0.0f)
				{
					continue;
				}

				auto& sample = branch.Samples[k];
				const glm::vec3 mainUp = paths[0].Samples[static_cast<std::size_t>(nearest)].Up;
				glm::vec3 flatRight = glm::normalize(glm::cross(sample.Forward, glm::vec3(0.0f, 1.0f, 0.0f)));
				glm::vec3 onMain = flatRight - mainUp * glm::dot(flatRight, mainUp);
				onMain = glm::length(onMain) > 1e-4f ? glm::normalize(onMain) : sample.Right;
				sample.Right = glm::normalize(glm::mix(sample.Right, onMain, w));
				sample.Up = glm::normalize(glm::cross(sample.Right, sample.Forward));
			}
		}

		BuildGrid();

		// Walls give way where a branch meets the main loop, on both roads.
		const auto insideRoad = [&](int path, const glm::vec3& point, float margin)
		{
			const auto location = LocateOnPath(path, point, 0, static_cast<int>(paths[static_cast<std::size_t>(path)].Samples.size()));
			return location.Valid &&
				std::abs(location.Lateral) < paths[static_cast<std::size_t>(path)].Samples[static_cast<std::size_t>(location.Index)].HalfWidth + margin;
		};

		for (std::size_t b = 1; b < paths.size(); ++b)
		{
			auto& branch = paths[b];

			for (auto& sample : branch.Samples)
			{
				const auto near = LocateOnPath(0, sample.Position, 0, n);

				// No barrier anywhere its collider (0.4 .. 2 m past the edge) or the strip just behind
				// it reaches the other road: a barrier's outer half or blunt end left in the other
				// road's lanes stopped cars dead at the junctions.
				if (near.Valid && std::abs(near.Lateral) < halfWidth + branchHalfWidth + 10.0f)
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
				if (near.Valid && std::abs(near.Lateral) < halfWidth + branchHalfWidth + 16.0f)
				{
					sample.Flags &= static_cast<std::uint8_t>(~TrackTunnel);
				}
			}

			const auto window = [&](int centre)
			{
				for (int i = centre - 60; i <= centre + 60; ++i)
				{
					auto& sample = mainPath.Samples[static_cast<std::size_t>((i % n + n) % n)];
					const int count = static_cast<int>(branch.Samples.size());
					const auto inBranch = [&](const glm::vec3& point)
					{
						const auto location = LocateOnPath(static_cast<int>(b), point, 0, count);
						return location.Valid && location.Along > 0.5f && location.Along < branch.Length - 0.5f &&
							std::abs(location.Lateral) < branch.Samples[static_cast<std::size_t>(location.Index)].HalfWidth + 2.0f;
					};

					for (const float out : { 0.6f, 2.0f, 4.0f })
					{
						if (inBranch(sample.Position - sample.Right * (sample.HalfWidth + out)))
						{
							sample.Flags |= TrackNoWallLeft;
						}

						if (inBranch(sample.Position + sample.Right * (sample.HalfWidth + out)))
						{
							sample.Flags |= TrackNoWallRight;
						}
					}
				}
			};
			window(branch.EntryIndex);
			window(branch.ExitIndex);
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
					const std::uint8_t flag = side > 0.0f ? TrackNoWallRight : TrackNoWallLeft;

					if ((path.Samples[i].Flags & flag) && OpenEdge(static_cast<int>(p), static_cast<int>(i), side))
					{
						path.Samples[i].Flags &= static_cast<std::uint8_t>(~flag);
						++restoredWalls;
					}
				}
			}
		}

		for (auto& path : paths)
		{
			ComputeRacingLine(path);
			ComputeSpeeds(path);
		}

		return true;
	}

	bool Track::BuildBranches(std::uint32_t attemptSeed)
	{
		Rng rng(attemptSeed ^ 0x5bd1e995u);
		auto& main = paths[0];
		const int n = static_cast<int>(main.Samples.size());
		const float halfWidth = main.Samples[0].HalfWidth;
		const float branchHalfWidth = laneWidth * 1.45f + 2.0f;
		// The shoulders are already a margin: a barrier's width of gap between the roads is enough.
		const float clearance = halfWidth + branchHalfWidth + 3.0f;
		std::vector<std::pair<int, int>> used;

		for (int tries = 0; tries < 1400 && static_cast<int>(paths.size()) - 1 < WantedShortcuts(); ++tries)
		{
			// Strict first; smoother loops get gentler shortcuts later.
			const float maxRatio = tries < 250 ? 0.74f : (tries < 700 ? 0.84f : 0.9f);
			const int span = 110 + rng.Int(170);
			const int entry = 70 + rng.Int(std::max(1, n - 140 - span));
			const int exit = entry + span;

			if (exit >= n - 70)
			{
				continue;
			}

			bool overlaps = false;

			for (const auto& [from, to] : used)
			{
				overlaps = overlaps || !(exit + 50 < from || entry > to + 50);
			}

			if (overlaps)
			{
				continue;
			}

			const auto& a = main.Samples[static_cast<std::size_t>(entry)];
			const auto& b = main.Samples[static_cast<std::size_t>(exit)];
			const glm::vec2 p0(a.Position.x, a.Position.z);
			const glm::vec2 p3(b.Position.x, b.Position.z);
			const float chord = glm::length(p3 - p0);
			const float spanLength = static_cast<float>(span) * Spacing;

			if (chord > spanLength * maxRatio || chord < 110.0f)
			{
				continue;
			}

			// Forward directions at both ends.
			const auto forward = [&](int index)
			{
				const auto& p = main.Samples[static_cast<std::size_t>((index + 2) % n)].Position;
				const auto& q = main.Samples[static_cast<std::size_t>((index - 2 + n) % n)].Position;
				return glm::normalize(glm::vec2(p.x - q.x, p.z - q.z));
			};
			const glm::vec2 chordDir = (p3 - p0) / chord;
			const glm::vec2 t0 = glm::normalize(glm::mix(forward(entry), chordDir, 0.45f));
			const glm::vec2 t1 = glm::normalize(glm::mix(forward(exit), chordDir, 0.45f));
			const glm::vec2 p1 = p0 + t0 * chord * 0.36f;
			const glm::vec2 p2 = p3 - t1 * chord * 0.36f;
			std::vector<glm::vec2> curve;

			for (int s = 0; s <= 400; ++s)
			{
				const float t = static_cast<float>(s) / 400.0f;
				const float u = 1.0f - t;
				curve.push_back(u * u * u * p0 + 3.0f * u * u * t * p1 + 3.0f * u * t * t * p2 + t * t * t * p3);
			}

			curve = Resample(curve, 6.0f, false);
			EnforceRadius(curve, 40.0f, false, 6.0f);
			curve = Resample(curve, Spacing, false);
			EnforceRadius(curve, 36.0f, false);
			curve = Resample(curve, Spacing, false);
			const int m = static_cast<int>(curve.size());
			const float branchLength = static_cast<float>(m - 1) * Spacing;

			if (branchLength > spanLength * (maxRatio + 0.06f))
			{
				continue;
			}

			// Clear of the main loop except near its ends, and of other branches.
			bool clear = true;

			for (int k = 0; k < m && clear; ++k)
			{
				const float fromEnds = std::min(static_cast<float>(k), static_cast<float>(m - 1 - k)) * Spacing;
				const glm::vec2 p = curve[static_cast<std::size_t>(k)];

				for (int i = 0; i < n && clear; i += 2)
				{
					const auto& q = main.Samples[static_cast<std::size_t>(i)].Position;
					const float d = glm::length(glm::vec2(q.x, q.z) - p);
					const bool nearEntry = std::min(std::abs(i - entry), n - std::abs(i - entry)) * Spacing < 60.0f;
					const bool nearExit = std::min(std::abs(i - exit), n - std::abs(i - exit)) * Spacing < 60.0f;

					if (fromEnds > 36.0f && d < clearance)
					{
						clear = false;
					}
					else if (fromEnds <= 36.0f && !nearEntry && !nearExit && d < clearance)
					{
						clear = false;
					}
				}

				for (std::size_t other = 1; other < paths.size() && clear; ++other)
				{
					for (const auto& sample : paths[other].Samples)
					{
						if (glm::length(glm::vec2(sample.Position.x, sample.Position.z) - p) < branchHalfWidth * 2.0f + 6.0f)
						{
							clear = false;
							break;
						}
					}
				}
			}

			if (!clear)
			{
				continue;
			}

			TrackPath branch;
			branch.Closed = false;
			branch.Spacing = Spacing;
			branch.Length = branchLength;
			branch.EntryIndex = entry;
			branch.ExitIndex = exit;
			branch.MainSpan = spanLength;
			branch.Side = Cross2(forward(entry), chordDir) > 0.0f ? 1 : -1;
			const Scenery kind = theme->Kind;
			branch.Covered = (kind == Scenery::City || kind == Scenery::Eastern || kind == Scenery::Refinery || kind == Scenery::Alpine) &&
				rng.Unit() < 0.5f;
			branch.Samples.resize(static_cast<std::size_t>(m));
			const float h0 = a.Position.y - 0.04f;
			const float h1 = b.Position.y - 0.04f;
			const float hump = rng.Range(-1.0f, 3.0f);

			for (int k = 0; k < m; ++k)
			{
				const float t = static_cast<float>(k) / static_cast<float>(m - 1);
				auto& sample = branch.Samples[static_cast<std::size_t>(k)];
				const float s = SmoothStep(0.0f, 1.0f, t);
				sample.Position = { curve[static_cast<std::size_t>(k)].x, glm::mix(h0, h1, s) + hump * std::sin(t * glm::pi<float>()),
					curve[static_cast<std::size_t>(k)].y };
				sample.Distance = static_cast<float>(k) * Spacing;
				sample.HalfWidth = branchHalfWidth;

				if (branch.Covered && t > 0.12f && t < 0.88f)
				{
					sample.Flags |= TrackTunnel;
				}
			}

			used.emplace_back(entry, exit);
			paths.push_back(std::move(branch));
		}

		// A track asked to have shortcuts must get at least one.
		return WantedShortcuts() == 0 || paths.size() > 1 || !requireShortcuts;
	}

	void Track::FinishPath(TrackPath& path, float halfWidth)
	{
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
			const float b = closed ? bank[static_cast<std::size_t>(i)] : bank[static_cast<std::size_t>(i)] * SmoothStep(10.0f, 50.0f, fromEnd);
			sample.Forward = forward;
			sample.Right = glm::normalize(flatRight * std::cos(b) - flatUp * std::sin(b));
			sample.Up = glm::normalize(glm::cross(sample.Right, forward));
			sample.Curvature = curvature[static_cast<std::size_t>(i)];
			sample.HalfWidth = halfWidth;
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
		const auto& path = paths[static_cast<std::size_t>(std::clamp(pathIndex, 0, GetPathCount() - 1))];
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
		const float fraction = branch.Length > 0.0f ? std::clamp(along / branch.Length, 0.0f, 1.0f) : 0.0f;
		return std::fmod(start + fraction * branch.MainSpan, main.Length);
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
						const float d = glm::length(delta);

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

		return along < Spacing * 1.5f ? lateral : best;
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
				const auto on = LocateOnPath(q, point, 0, static_cast<int>(other.Samples.size()));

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

} // namespace Game::Racing
