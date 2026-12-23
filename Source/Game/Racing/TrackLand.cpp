#include "Game/Racing/CourseFile.h"
#include "Game/Racing/TrackScenery.h"
#include "Game/Racing/UvMesh.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

// The land a course lies in: the height field round the roads (hills, cliffs, rivers and shores
// from the course file), the mesh of it, and the country beyond it out to the horizon.
namespace Game::Racing
{

	namespace
	{
		constexpr int RimStep = 4;
		constexpr float FarLand = 3200.0f;

		float Hash2(int x, int y, std::uint32_t seed)
		{
			std::uint32_t h = static_cast<std::uint32_t>(x) * 73856093u ^ static_cast<std::uint32_t>(y) * 19349663u ^ seed * 83492791u;
			h ^= h >> 16;
			h *= 0x7feb352du;
			h ^= h >> 15;
			h *= 0x846ca68bu;
			h ^= h >> 16;
			return static_cast<float>(h & 0xffffffu) / 16777215.0f;
		}

		float ValueNoise(float x, float z, std::uint32_t seed)
		{
			const int x0 = static_cast<int>(std::floor(x));
			const int z0 = static_cast<int>(std::floor(z));
			const float fx = x - static_cast<float>(x0);
			const float fz = z - static_cast<float>(z0);
			const float sx = fx * fx * (3.0f - 2.0f * fx);
			const float sz = fz * fz * (3.0f - 2.0f * fz);
			const float a = Hash2(x0, z0, seed);
			const float b = Hash2(x0 + 1, z0, seed);
			const float c = Hash2(x0, z0 + 1, seed);
			const float d = Hash2(x0 + 1, z0 + 1, seed);
			return glm::mix(glm::mix(a, b, sx), glm::mix(c, d, sx), sz) * 2.0f - 1.0f;
		}

		float Fbm(float x, float z, float scale, int octaves, std::uint32_t seed)
		{
			float value = 0.0f;
			float amplitude = 0.5f;
			float frequency = 1.0f / scale;

			for (int o = 0; o < octaves; ++o)
			{
				value += amplitude * ValueNoise(x * frequency, z * frequency, seed + static_cast<std::uint32_t>(o) * 31u);
				amplitude *= 0.5f;
				frequency *= 2.0f;
			}

			return value;
		}

		// Mountain ranges, 0 to 1: sharp crests that branch into spurs, with the small detail on the
		// high ground and smooth valleys between (each octave counts where the last one stood high).
		float Ridges(float x, float z, float scale, int octaves, std::uint32_t seed)
		{
			// Bent a little, so that no crest runs along the grid of the noise.
			const float bx = x + scale * 0.35f * Fbm(x, z, scale * 0.9f, 2, seed + 301u);
			const float bz = z + scale * 0.35f * Fbm(x + 911.0f, z - 377.0f, scale * 0.9f, 2, seed + 302u);
			float value = 0.0f;
			float amplitude = 0.55f;
			float frequency = 1.0f / scale;
			float weight = 1.0f;

			for (int o = 0; o < octaves; ++o)
			{
				float crest = 1.0f - std::abs(ValueNoise(bx * frequency, bz * frequency, seed + static_cast<std::uint32_t>(o) * 57u));
				crest = crest * crest * weight;
				value += amplitude * crest;
				weight = std::clamp(crest * 1.7f, 0.0f, 1.0f);
				amplitude *= 0.5f;
				frequency *= 2.03f;
			}

			return value;
		}

	} // namespace

	void TrackScenery::BuildField(const Track& t)
	{
		const CourseDesign& design = t.GetDesign();
		const TrackTheme& theme = design.Theme;
		glm::vec2 lo(1e9f);
		glm::vec2 hi(-1e9f);

		for (int p = 0; p < t.GetRoadCount(); ++p)
		{
			for (const auto& s : t.GetPath(p).Samples)
			{
				lo = glm::min(lo, glm::vec2(s.Position.x, s.Position.z));
				hi = glm::max(hi, glm::vec2(s.Position.x, s.Position.z));
			}
		}

		const float margin = 520.0f;
		fieldOrigin = lo - glm::vec2(margin);
		fieldW = static_cast<int>(std::ceil((hi.x - lo.x + 2.0f * margin) / fieldCell)) + 1;
		fieldH = static_cast<int>(std::ceil((hi.y - lo.y + 2.0f * margin) / fieldCell)) + 1;
		fieldW = (fieldW + RimStep - 2) / RimStep * RimStep + 1;
		fieldH = (fieldH + RimStep - 2) / RimStep * RimStep + 1;
		hasSea = false;
		seaWaves = 0.0f;
		seaLevel = -1e9f;

		for (const CourseWater& water : design.Waters)
		{
			if (water.Area && water.Wet && !water.Points.empty())
			{
				hasSea = true;
				seaLevel = water.Points.front().y;
				seaWaves = std::max(seaWaves, water.Waves);
			}
		}

		field.assign(static_cast<std::size_t>(fieldW * fieldH), Cell{});

		// Tunnel depth per sample: positive metres inside a tunnel (to the nearer portal),
		// negative outside (to the nearest portal, capped).
		std::vector<std::vector<float>> depth(static_cast<std::size_t>(t.GetRoadCount()));

		for (int p = 0; p < t.GetRoadCount(); ++p)
		{
			const auto& path = t.GetPath(p);
			const int n = static_cast<int>(path.Samples.size());
			auto& d = depth[static_cast<std::size_t>(p)];
			d.assign(static_cast<std::size_t>(n), -1e9f);
			const auto inside = [&](int i)
			{
				// Only the flagged middle: a covered branch's ends overlap the main road, and counting
				// them raised the tunnel's hill (rock) across the junction.
				return (path.Samples[static_cast<std::size_t>(i)].Flags & TrackTunnel) != 0;
			};
			// Distance to the last change of state, forward and backward.
			std::vector<float> fwd(static_cast<std::size_t>(n), 1e9f);
			std::vector<float> bwd(static_cast<std::size_t>(n), 1e9f);

			for (int i = 1; i < n; ++i)
			{
				fwd[static_cast<std::size_t>(i)] = inside(i) != inside(i - 1) ? 0.0f : fwd[static_cast<std::size_t>(i - 1)] + path.Spacing;
			}

			for (int i = n - 2; i >= 0; --i)
			{
				bwd[static_cast<std::size_t>(i)] = inside(i) != inside(i + 1) ? 0.0f : bwd[static_cast<std::size_t>(i + 1)] + path.Spacing;
			}

			for (int i = 0; i < n; ++i)
			{
				const float edge = std::min(fwd[static_cast<std::size_t>(i)], bwd[static_cast<std::size_t>(i)]);
				d[static_cast<std::size_t>(i)] = inside(i) ? std::min(edge, 200.0f) : -std::min(edge, 200.0f);
			}
		}

		// Seed the cells near every sample with their exact distance.
		const auto consider = [&](Cell& cell, int ix, int iz, int path, int index)
		{
			const auto& s = t.GetPath(path).Samples[static_cast<std::size_t>(index)];
			const glm::vec2 c = fieldOrigin + glm::vec2(static_cast<float>(ix), static_cast<float>(iz)) * fieldCell;
			const float d = glm::length(c - glm::vec2(s.Position.x, s.Position.z));

			if (d < cell.Distance)
			{
				cell.Distance = d;
				cell.RoadHeight = s.Position.y;
				cell.HalfWidth = s.HalfWidth;
				cell.Sample = (path << 20) | index;
				const float inside = depth[static_cast<std::size_t>(path)][static_cast<std::size_t>(index)];
				cell.Cover = glm::smoothstep(-12.0f, 10.0f, inside);
			}
		};

		for (int p = 0; p < t.GetRoadCount(); ++p)
		{
			const auto& samples = t.GetPath(p).Samples;

			for (int i = 0; i < static_cast<int>(samples.size()); ++i)
			{
				const auto& s = samples[static_cast<std::size_t>(i)];
				const int reach = static_cast<int>(std::ceil((s.HalfWidth + 12.0f) / fieldCell));
				const int cx = static_cast<int>(std::round((s.Position.x - fieldOrigin.x) / fieldCell));
				const int cz = static_cast<int>(std::round((s.Position.z - fieldOrigin.y) / fieldCell));

				for (int dz = -reach; dz <= reach; ++dz)
				{
					for (int dx = -reach; dx <= reach; ++dx)
					{
						const int ix = cx + dx;
						const int iz = cz + dz;

						if (ix >= 0 && iz >= 0 && ix < fieldW && iz < fieldH)
						{
							consider(field[static_cast<std::size_t>(iz * fieldW + ix)], ix, iz, p, i);
						}
					}
				}
			}
		}

		// Spread the nearest sample over the rest (two chamfer passes).
		const auto relax = [&](int ix, int iz, int nx, int nz)
		{
			if (nx < 0 || nz < 0 || nx >= fieldW || nz >= fieldH)
			{
				return;
			}

			const Cell& other = field[static_cast<std::size_t>(nz * fieldW + nx)];

			if (other.Sample >= 0)
			{
				consider(field[static_cast<std::size_t>(iz * fieldW + ix)], ix, iz, other.Sample >> 20, other.Sample & 0xfffff);
			}
		};

		for (int pass = 0; pass < 2; ++pass)
		{
			for (int iz = 0; iz < fieldH; ++iz)
			{
				for (int ix = 0; ix < fieldW; ++ix)
				{
					relax(ix, iz, ix - 1, iz);
					relax(ix, iz, ix, iz - 1);
					relax(ix, iz, ix - 1, iz - 1);
					relax(ix, iz, ix + 1, iz - 1);
				}
			}

			for (int iz = fieldH - 1; iz >= 0; --iz)
			{
				for (int ix = fieldW - 1; ix >= 0; --ix)
				{
					relax(ix, iz, ix + 1, iz);
					relax(ix, iz, ix, iz + 1);
					relax(ix, iz, ix + 1, iz + 1);
					relax(ix, iz, ix - 1, iz + 1);
				}
			}
		}

		// The height the ground builds up from. Each cell only knows its nearest road, so where the
		// nearest road switches (between two stretches at different heights) the ground stepped
		// into a long crease or cliff. Near a road it follows that road exactly; further out it
		// follows a blurred version of the field, so those seams become gentle slopes.
		const auto blur = [&](std::vector<float> values, int radius, int passes)
		{
			std::vector<float> tmp(values.size());

			for (int pass = 0; pass < passes; ++pass)
			{
				for (int iz = 0; iz < fieldH; ++iz)
				{
					float sum = 0.0f;
					int count = 0;

					for (int ix = -radius; ix <= radius; ++ix)
					{
						if (ix >= 0 && ix < fieldW)
						{
							sum += values[static_cast<std::size_t>(iz * fieldW + ix)];
							++count;
						}
					}

					for (int ix = 0; ix < fieldW; ++ix)
					{
						tmp[static_cast<std::size_t>(iz * fieldW + ix)] = sum / static_cast<float>(std::max(count, 1));
						const int out = ix - radius;
						const int in = ix + radius + 1;

						if (out >= 0)
						{
							sum -= values[static_cast<std::size_t>(iz * fieldW + out)];
							--count;
						}

						if (in < fieldW)
						{
							sum += values[static_cast<std::size_t>(iz * fieldW + in)];
							++count;
						}
					}
				}

				for (int ix = 0; ix < fieldW; ++ix)
				{
					float sum = 0.0f;
					int count = 0;

					for (int iz = -radius; iz <= radius; ++iz)
					{
						if (iz >= 0 && iz < fieldH)
						{
							sum += tmp[static_cast<std::size_t>(iz * fieldW + ix)];
							++count;
						}
					}

					for (int iz = 0; iz < fieldH; ++iz)
					{
						values[static_cast<std::size_t>(iz * fieldW + ix)] = sum / static_cast<float>(std::max(count, 1));
						const int out = iz - radius;
						const int in = iz + radius + 1;

						if (out >= 0)
						{
							sum -= tmp[static_cast<std::size_t>(out * fieldW + ix)];
							--count;
						}

						if (in < fieldH)
						{
							sum += tmp[static_cast<std::size_t>(in * fieldW + ix)];
							++count;
						}
					}
				}
			}

			return values;
		};
		std::vector<float> roadHeights(field.size());

		for (std::size_t i = 0; i < field.size(); ++i)
		{
			roadHeights[i] = field[i].RoadHeight;
		}

		const std::vector<float> nearBlur = blur(roadHeights, 4, 2);
		const std::vector<float> farBlur = blur(roadHeights, 12, 3);
		heights.assign(field.size(), 0.0f);

		// How much of a cliff, or of an open view, each side of the main road has along the way.
		const TrackPath& main = t.Main();
		const int n = static_cast<int>(main.Samples.size());
		std::vector<float> cliff[2];
		std::vector<float> open[2];

		for (int side = 0; side < 2; ++side)
		{
			cliff[side].resize(static_cast<std::size_t>(n));
			open[side].resize(static_cast<std::size_t>(n));

			for (int i = 0; i < n; ++i)
			{
				const ZoneKind zone = ZoneAt(design, t.CornerAt(static_cast<float>(i) * main.Spacing), side ? 1.0f : -1.0f);
				cliff[side][static_cast<std::size_t>(i)] = zone == ZoneKind::Cliff ? 1.0f : 0.0f;
				open[side][static_cast<std::size_t>(i)] = zone == ZoneKind::Open ? 1.0f : 0.0f;
			}

			for (auto* values : { &cliff[side], &open[side] })
			{
				for (int pass = 0; pass < 2; ++pass)
				{
					std::vector<float> eased(values->size());

					for (int i = 0; i < n; ++i)
					{
						float sum = 0.0f;

						for (int k = -14; k <= 14; ++k)
						{
							sum += (*values)[static_cast<std::size_t>(((i + k) % n + n) % n)];
						}

						eased[static_cast<std::size_t>(i)] = sum / 29.0f;
					}

					*values = std::move(eased);
				}
			}
		}

		const CourseRelief& relief = design.Relief;
		const bool town = kind == Scenery::City || kind == Scenery::Harbor || kind == Scenery::Eastern || kind == Scenery::Refinery;
		const float cliffHeight = kind == Scenery::Alpine ? 30.0f : kind == Scenery::Canyon ? 26.0f : kind == Scenery::Tropical ? 20.0f : 13.0f;
		std::vector<float> walls(field.size(), 0.0f);
		std::vector<float> views(field.size(), 0.0f);
		const auto place = [&](int ix, int iz) { return fieldOrigin + glm::vec2(static_cast<float>(ix), static_cast<float>(iz)) * fieldCell; };

		for (int iz = 0; iz < fieldH; ++iz)
		{
			for (int ix = 0; ix < fieldW; ++ix)
			{
				const std::size_t i = static_cast<std::size_t>(iz * fieldW + ix);
				const Cell& cell = field[i];

				if (cell.Sample < 0 || cell.Sample >> 20 != 0)
				{
					continue;
				}

				const std::size_t at = static_cast<std::size_t>(cell.Sample & 0xfffff);
				const TrackSample& s = main.Samples[at];
				const glm::vec2 p = place(ix, iz);
				const int side = (p.x - s.Position.x) * s.Right.x + (p.y - s.Position.z) * s.Right.z > 0.0f ? 1 : 0;
				const float off = cell.Distance - cell.HalfWidth;
				walls[i] = cliff[side][at] * (1.0f - glm::smoothstep(70.0f, 190.0f, off));
				views[i] = open[side][at];
			}
		}

		walls = blur(walls, 1, 2);
		views = blur(views, 2, 2);

		for (int iz = 0; iz < fieldH; ++iz)
		{
			for (int ix = 0; ix < fieldW; ++ix)
			{
				const std::size_t i = static_cast<std::size_t>(iz * fieldW + ix);
				const Cell& cell = field[i];
				const glm::vec2 p = place(ix, iz);
				const float off = cell.Distance - cell.HalfWidth;
				float base = glm::mix(cell.RoadHeight, nearBlur[i], glm::smoothstep(6.0f, 50.0f, off));
				base = glm::mix(base, farBlur[i], glm::smoothstep(60.0f, 220.0f, off));
				const float broad = Fbm(p.x, p.y, 260.0f, 3, theme.Seed + 3u);
				const float fine = Fbm(p.x, p.y, 45.0f, 3, theme.Seed + 5u);
				float h = base - 0.45f;
				h += glm::smoothstep(3.0f, 45.0f, off) * relief.Rough * (1.4f * Fbm(p.x, p.y, 90.0f, 4, theme.Seed));
				h += relief.Rise * std::pow(glm::smoothstep(relief.From, relief.To, off), 1.25f) * (0.8f + 0.7f * broad);
				const float craggy = kind == Scenery::Canyon ? 0.0f : relief.Sharp;
				const float crest = craggy > 0.0f ? Ridges(p.x, p.y, 380.0f, 4, theme.Seed + 47u) : 0.5f;
				h += craggy * relief.Rise * 0.9f * (crest - 0.42f) * glm::smoothstep(70.0f, 320.0f, off);

				if (!town)
				{
					h -= views[i] * 7.0f * glm::smoothstep(4.0f, 60.0f, off) * (1.0f - 0.7f * glm::smoothstep(120.0f, 300.0f, off));
				}

				// A rock face: sheer, its foot wandering, and running back into the land.
				if (walls[i] > 0.001f)
				{
					const float foot = 9.0f + 5.0f * std::max(fine + 0.3f, 0.0f);
					const float face = 0.72f * glm::smoothstep(foot, foot + 9.0f, off) + 0.28f * glm::smoothstep(foot + 20.0f, foot + 32.0f, off);
					h += walls[i] * face * cliffHeight * (1.0f + 0.45f * broad + 0.3f * fine);
				}

				for (const CourseHill& hill : design.Hills)
				{
					const float r = glm::length(p - hill.At) / std::max(hill.Radius, 1.0f);

					if (r > 1.6f)
					{
						continue;
					}

					const float rounded = (1.0f - glm::smoothstep(0.0f, 1.0f, r)) * (1.0f + 0.35f * broad + 0.12f * fine) * glm::smoothstep(14.0f, 80.0f, off);
					const float w = r + 0.22f * broad + 0.14f * fine;
					const float table = (0.6f * (1.0f - glm::smoothstep(0.86f, 0.97f, w)) + 0.4f * (1.0f - glm::smoothstep(0.58f, 0.7f, w)) +
										   0.14f * (1.0f - glm::smoothstep(0.9f, 1.4f, w))) *
						glm::smoothstep(12.0f, 30.0f, off);
					// Where the land is sharp a hill is a mountain: spurs and gullies, not a dome.
					const float peak = std::pow(std::max(1.0f - r / 1.25f, 0.0f), 1.25f) * (0.5f + 1.05f * crest) * glm::smoothstep(14.0f, 90.0f, off);
					h += hill.Height * glm::mix(glm::mix(rounded, peak, craggy), table, hill.Steep);
				}

				heights[i] = h;
			}
		}

		// Rivers, basins and the sea cut in. Beside a road that is not a bridge the ground holds.
		for (int iz = 0; iz < fieldH && !design.Waters.empty(); ++iz)
		{
			for (int ix = 0; ix < fieldW; ++ix)
			{
				const std::size_t i = static_cast<std::size_t>(iz * fieldW + ix);
				const Cell& cell = field[i];
				const glm::vec2 p = place(ix, iz);
				float level = 0.0f;
				int which = 0;
				const float wander = 3.0f * Fbm(p.x, p.y, 50.0f, 2, theme.Seed + 21u);
				const float d = WaterDistance(design, p.x, p.y, &level, &which);
				const CourseWater& water = design.Waters[static_cast<std::size_t>(which)];
				const float shore = town ? d : d + wander;

				if (shore > water.Bank + 40.0f)
				{
					continue;
				}

				float& h = heights[i];
				const float bed = water.Area ? water.Bank : std::min(water.Width * 0.35f, 14.0f);
				const float shaped = shore <= 0.0f ? level - 0.6f - water.Depth * glm::smoothstep(0.0f, std::max(bed, 1.0f), -shore)
												   : std::max(glm::mix(level + 0.5f, h, glm::smoothstep(0.0f, water.Bank, shore)), std::min(level + 0.5f + shore * 0.1f, level + 2.0f));
				const bool bridge = cell.Sample >= 0 &&
					(t.GetPath(cell.Sample >> 20).Samples[static_cast<std::size_t>(cell.Sample & 0xfffff)].Flags & TrackBridge) != 0;
				const float hold = bridge ? 1.0f : glm::smoothstep(1.0f, 12.0f, cell.Distance - cell.HalfWidth);
				h = glm::mix(h, shaped, hold);
			}
		}

		// No ground ever pokes up through a road: every grid point within a cell of any road's
		// edge (main loop or shortcut, whichever is nearest or not) is pushed below that road's
		// surface. Each cell only knew its nearest road, so where two roads met at different
		// heights the hill of one spilled over the other.
		for (int p = 0; p < t.GetRoadCount(); ++p)
		{
			for (const auto& s : t.GetPath(p).Samples)
			{
				const float reachMetres = s.HalfWidth + fieldCell + 2.5f;
				const int reach = static_cast<int>(std::ceil(reachMetres / fieldCell));
				const int cx = static_cast<int>(std::round((s.Position.x - fieldOrigin.x) / fieldCell));
				const int cz = static_cast<int>(std::round((s.Position.z - fieldOrigin.y) / fieldCell));

				for (int dz = -reach; dz <= reach; ++dz)
				{
					for (int dx = -reach; dx <= reach; ++dx)
					{
						const int ix = cx + dx;
						const int iz = cz + dz;

						if (ix < 0 || iz < 0 || ix >= fieldW || iz >= fieldH)
						{
							continue;
						}

						const glm::vec2 c = place(ix, iz);

						if (glm::length(c - glm::vec2(s.Position.x, s.Position.z)) > reachMetres)
						{
							continue;
						}

						// Under the road's surface right there: on a banked bend the low edge sits well
						// below the centre, and ground held under the centre still poked over it.
						const glm::vec2 flatRight = glm::normalize(glm::vec2(s.Right.x, s.Right.z) + glm::vec2(1.0e-6f));
						const float across = std::clamp(glm::dot(c - glm::vec2(s.Position.x, s.Position.z), flatRight), -s.HalfWidth - 2.0f, s.HalfWidth + 2.0f);
						const float surface = s.Position.y + s.Right.y * across;
						float& h = heights[static_cast<std::size_t>(iz * fieldW + ix)];
						h = std::min(h, std::min(surface, s.Position.y) - 0.6f);
					}
				}
			}
		}

		// The rim is straight between every fourth point: the land beyond is made of longer pieces
		// and has to meet it without a gap.
		const auto straighten = [&](auto&& at, int count)
		{
			for (int k = 0; k < count - 1; ++k)
			{
				if (k % RimStep != 0)
				{
					const int a = k / RimStep * RimStep;
					at(k) = glm::mix(at(a), at(a + RimStep), static_cast<float>(k - a) / static_cast<float>(RimStep));
				}
			}
		};
		straighten([&](int k) -> float& { return heights[static_cast<std::size_t>(k)]; }, fieldW);
		straighten([&](int k) -> float& { return heights[static_cast<std::size_t>((fieldH - 1) * fieldW + k)]; }, fieldW);
		straighten([&](int k) -> float& { return heights[static_cast<std::size_t>(k * fieldW)]; }, fieldH);
		straighten([&](int k) -> float& { return heights[static_cast<std::size_t>(k * fieldW + fieldW - 1)]; }, fieldH);
	}

	float TrackScenery::GroundHeight(float x, float z) const
	{
		if (heights.empty())
		{
			return 0.0f;
		}

		const float fx = std::clamp((x - fieldOrigin.x) / fieldCell, 0.0f, static_cast<float>(fieldW - 1) - 0.001f);
		const float fz = std::clamp((z - fieldOrigin.y) / fieldCell, 0.0f, static_cast<float>(fieldH - 1) - 0.001f);
		const int ix = static_cast<int>(fx);
		const int iz = static_cast<int>(fz);
		const float tx = fx - static_cast<float>(ix);
		const float tz = fz - static_cast<float>(iz);
		const auto h = [&](int a, int b)
		{
			return heights[static_cast<std::size_t>(b * fieldW + a)];
		};
		// The same two triangles that are drawn (AddLand), so that nothing stands off the ground.
		const float h00 = h(ix, iz);
		const float h11 = h(ix + 1, iz + 1);
		return tz > tx ? h00 + (h(ix, iz + 1) - h00) * tz + (h11 - h(ix, iz + 1)) * tx : h00 + (h(ix + 1, iz) - h00) * tx + (h11 - h(ix + 1, iz)) * tz;
	}

	bool TrackScenery::InWater(float x, float z, float margin) const
	{
		return WaterDistance(track->GetDesign(), x, z) < margin;
	}

	void TrackScenery::BuildTerrain(const Track& t)
	{
		track = &t;
		kind = t.GetTheme().Kind;
		BuildField(t);
	}

	namespace
	{
		// Terrain is sorted into three materials along smooth lines: every triangle is cut where
		// it turns steep and where the second ground begins.
		struct LandVertex
		{
			glm::vec3 Position;
			glm::vec3 Normal;
			float Steep = 0.0f;	 // Above 0: rock.
			float Second = 0.0f; // Above 0: the second ground.
		};

		struct LandCutter
		{
			UvMesh Parts[3];
			float Tile = 8.0f;
			float RockTile = 14.0f;

			static std::vector<LandVertex> Keep(const std::vector<LandVertex>& in, float LandVertex::* value, float sign)
			{
				std::vector<LandVertex> out;

				for (std::size_t i = 0; i < in.size(); ++i)
				{
					const LandVertex& a = in[i];
					const LandVertex& b = in[(i + 1) % in.size()];
					const float va = a.*value * sign;
					const float vb = b.*value * sign;

					if (va >= 0.0f)
					{
						out.push_back(a);
					}

					if ((va >= 0.0f) != (vb >= 0.0f))
					{
						const float k = va / (va - vb);
						out.push_back({ glm::mix(a.Position, b.Position, k), glm::normalize(glm::mix(a.Normal, b.Normal, k)), glm::mix(a.Steep, b.Steep, k), glm::mix(a.Second, b.Second, k) });
					}
				}

				return out;
			}

			void Fan(const std::vector<LandVertex>& polygon, int part)
			{
				if (polygon.size() < 3)
				{
					return;
				}

				// Rock is laid on from the side it faces, or it would smear down the slope.
				const glm::vec3 flat = glm::cross(polygon[1].Position - polygon[0].Position, polygon[2].Position - polygon[0].Position);
				const bool alongZ = std::abs(flat.x) > std::abs(flat.z);
				const auto vertex = [&](const LandVertex& v)
				{
					const glm::vec2 uv = part == 2 ? glm::vec2(alongZ ? v.Position.z : v.Position.x, -v.Position.y) / RockTile : glm::vec2(v.Position.x, v.Position.z) / Tile;
					return UvMesh::Vertex{ v.Position, v.Normal, uv };
				};

				for (std::size_t i = 1; i + 1 < polygon.size(); ++i)
				{
					Parts[part].Tri(vertex(polygon[0]), vertex(polygon[i]), vertex(polygon[i + 1]));
				}
			}

			void Tri(const LandVertex& a, const LandVertex& b, const LandVertex& c)
			{
				const std::vector<LandVertex> whole{ a, b, c };
				Fan(Keep(whole, &LandVertex::Steep, 1.0f), 2);
				const std::vector<LandVertex> gentle = Keep(whole, &LandVertex::Steep, -1.0f);

				if (gentle.size() >= 3)
				{
					Fan(Keep(gentle, &LandVertex::Second, 1.0f), 1);
					Fan(Keep(gentle, &LandVertex::Second, -1.0f), 0);
				}
			}
		};

	} // namespace

	float TrackScenery::SecondGround(const glm::vec3& p, const glm::vec3& normal, float off) const
	{
		const std::uint32_t seed = track->GetTheme().Seed;
		const float patch = Fbm(p.x, p.z, 70.0f, 3, seed + 77u);

		switch (kind)
		{
		case Scenery::Alpine:
			return (p.y - 14.0f - patch * 60.0f) * 0.05f + (normal.y - 0.82f) * 2.0f; // Snow, thin in the valley.
		case Scenery::Tropical:
			return (seaLevel + 3.4f + patch * 2.0f - p.y) * 0.5f; // The beach.
		case Scenery::Harbor:
		case Scenery::Refinery:
			return patch - 0.3f;
		case Scenery::City:
		case Scenery::Eastern:
			return std::min((off - 160.0f) * 0.02f, patch - 0.05f); // Lots gone to grass, out of town.
		case Scenery::Freeway:
			return 9.0f + patch * 6.0f - off;
		default:
			return patch - 0.1f;
		}
	}

	void TrackScenery::AddLand(const std::function<void(const char* name, UvMesh& mesh, int ground)>& add, float tile, float chunkSize) const
	{
		const CourseDesign& design = track->GetDesign();
		const TrackTheme& theme = design.Theme;
		const auto heightAt = [&](int ix, int iz)
		{
			return heights[static_cast<std::size_t>(std::clamp(iz, 0, fieldH - 1) * fieldW + std::clamp(ix, 0, fieldW - 1))];
		};
		// lie: how level the land lies round there (its normal's y, over a wider stretch than the vertex).
		const auto finish = [&](glm::vec3 p, glm::vec3 normal, float off, float lie)
		{
			LandVertex v;
			v.Position = p;
			v.Normal = normal;
			const float grit = 0.12f * Fbm(p.x + p.y, p.z - p.y, 22.0f, 2, theme.Seed + 13u);
			v.Steep = (kind == Scenery::Alpine ? 0.76f : 0.84f) - lie + grit;
			v.Second = SecondGround(p, normal, off);
			return v;
		};
		const auto vertexAt = [&](int ix, int iz)
		{
			const glm::vec3 p(fieldOrigin.x + static_cast<float>(ix) * fieldCell, heightAt(ix, iz), fieldOrigin.y + static_cast<float>(iz) * fieldCell);
			const glm::vec3 normal = glm::normalize(glm::vec3(heightAt(ix - 1, iz) - heightAt(ix + 1, iz), 2.0f * fieldCell, heightAt(ix, iz - 1) - heightAt(ix, iz + 1)));
			const Cell& cell = field[static_cast<std::size_t>(iz * fieldW + ix)];
			// The edge of the rock follows the slope, not the teeth of the grid.
			const glm::vec3 wide(heightAt(ix - 2, iz) + heightAt(ix - 1, iz - 1) + heightAt(ix - 1, iz + 1) - heightAt(ix + 2, iz) - heightAt(ix + 1, iz - 1) - heightAt(ix + 1, iz + 1), 8.0f * fieldCell,
				heightAt(ix, iz - 2) + heightAt(ix - 1, iz - 1) + heightAt(ix + 1, iz - 1) - heightAt(ix, iz + 2) - heightAt(ix - 1, iz + 1) - heightAt(ix + 1, iz + 1));
			return finish(p, normal, cell.Distance - cell.HalfWidth, glm::normalize(wide).y);
		};
		const int cellsPerChunk = static_cast<int>(chunkSize / fieldCell);

		for (int cz = 0; cz < fieldH - 1; cz += cellsPerChunk)
		{
			for (int cx = 0; cx < fieldW - 1; cx += cellsPerChunk)
			{
				LandCutter cutter;
				cutter.Tile = tile;

				for (int iz = cz; iz < std::min(cz + cellsPerChunk, fieldH - 1); ++iz)
				{
					for (int ix = cx; ix < std::min(cx + cellsPerChunk, fieldW - 1); ++ix)
					{
						// Counter-clockwise from above, split along the diagonal GroundHeight uses.
						const LandVertex a = vertexAt(ix, iz);
						const LandVertex b = vertexAt(ix, iz + 1);
						const LandVertex c = vertexAt(ix + 1, iz + 1);
						const LandVertex d = vertexAt(ix + 1, iz);
						cutter.Tri(a, b, c);
						cutter.Tri(a, c, d);
					}
				}

				for (int i = 0; i < 3; ++i)
				{
					add("terrain", cutter.Parts[i], i);
				}
			}
		}

		// --- The land beyond, out to the horizon --------------------------------------------
		// Rings round the field that start on its very rim, so there is nowhere to see under it.
		std::vector<glm::ivec2> rim;

		for (int k = 0; k < fieldW - 1; k += RimStep)
		{
			rim.push_back({ k, 0 });
		}

		for (int k = 0; k < fieldH - 1; k += RimStep)
		{
			rim.push_back({ fieldW - 1, k });
		}

		for (int k = fieldW - 1; k > 0; k -= RimStep)
		{
			rim.push_back({ k, fieldH - 1 });
		}

		for (int k = fieldH - 1; k > 0; k -= RimStep)
		{
			rim.push_back({ 0, k });
		}

		const glm::vec2 half = FieldSize() * 0.5f;
		const glm::vec2 centre = fieldOrigin + half;
		const int around = static_cast<int>(rim.size());
		constexpr int rows = 44;
		float ground = 0.0f;

		for (const TrackSample& s : track->Main().Samples)
		{
			ground += s.Position.y / static_cast<float>(track->Main().Samples.size());
		}

		std::vector<glm::vec3> far(static_cast<std::size_t>(around * (rows + 1)));
		const auto farAt = [&](int k, int row) -> glm::vec3& { return far[static_cast<std::size_t>(std::clamp(row, 0, rows) * around + (k % around + around) % around)]; };

		for (int k = 0; k < around; ++k)
		{
			const glm::ivec2 r = rim[static_cast<std::size_t>(k)];
			const float start = heightAt(r.x, r.y);
			const glm::vec2 from = fieldOrigin + glm::vec2(r) * fieldCell;

			for (int row = 0; row <= rows; ++row)
			{
				const float e = static_cast<float>(row) / rows;
				const float out = FarLand * std::pow(e, 1.4f);
				const glm::vec2 p = centre + (from - centre) * (1.0f + out / std::min(half.x, half.y));
				const float hills = 0.5f + Fbm(p.x, p.y, 900.0f, 4, theme.Seed + 41u);
				// The ranges stand in groups, with ways through between them.
				const float group = glm::smoothstep(-0.35f, 0.3f, Fbm(p.x, p.y, 2300.0f, 2, theme.Seed + 45u));
				const float range = Ridges(p.x, p.y, 1250.0f, 6, theme.Seed + 43u);
				float shape = glm::mix(hills, std::pow(range, 1.2f) * (0.9f + 1.2f * group) + 0.15f * hills, design.Relief.Sharp);

				if (kind == Scenery::Canyon)
				{
					// Tables: flat tops and sheer sides, in two storeys.
					shape = 0.55f * glm::smoothstep(0.42f, 0.5f, hills) + 0.5f * glm::smoothstep(0.6f, 0.68f, hills) + 0.12f * hills;
				}

				float h = glm::mix(start, ground + design.Relief.Horizon * shape, glm::smoothstep(0.0f, 0.5f, e));
				float level = 0.0f;
				int which = 0;
				const float d = WaterDistance(design, p.x, p.y, &level, &which);

				if (!design.Waters.empty())
				{
					const bool area = design.Waters[static_cast<std::size_t>(which)].Area;
					h = d < 0.0f ? std::min(h, level - (row == 0 ? 0.6f : 5.0f)) : glm::mix(level + 0.8f, h, glm::smoothstep(0.0f, area ? 420.0f : 260.0f, d));
				}

				farAt(k, row) = { p.x, row == 0 ? start : (row == rows ? std::min(h, ground) - 60.0f : h), p.y };
			}
		}

		LandCutter cutter;
		cutter.Tile = tile * 3.0f;
		cutter.RockTile = 60.0f;

		for (int k = 0; k < around; ++k)
		{
			const auto vertex = [&](int c, int row)
			{
				const glm::vec3 p = farAt(c, row);
				glm::vec3 normal = glm::cross(farAt(c + 1, row) - farAt(c - 1, row), farAt(c, row + 1) - farAt(c, row - 1));
				normal = glm::length(normal) > 1e-4f ? glm::normalize(normal) : glm::vec3(0, 1, 0);
				return finish(p, normal.y < 0.0f ? -normal : normal, 400.0f, std::abs(normal.y));
			};

			for (int row = 0; row < rows; ++row)
			{
				const LandVertex a = vertex(k, row);
				const LandVertex b = vertex(k + 1, row);
				const LandVertex c = vertex(k + 1, row + 1);
				const LandVertex d = vertex(k, row + 1);
				const auto up = [&](const LandVertex& x, const LandVertex& y, const LandVertex& z)
				{
					if (glm::cross(y.Position - x.Position, z.Position - x.Position).y >= 0.0f)
					{
						cutter.Tri(x, y, z);
					}
					else
					{
						cutter.Tri(x, z, y);
					}
				};
				up(a, b, c);
				up(a, c, d);
			}

			if (k % 24 == 23 || k == around - 1)
			{
				for (int i = 0; i < 3; ++i)
				{
					add("horizon", cutter.Parts[i], i);
					cutter.Parts[i] = UvMesh();
				}
			}
		}
	}

	void TrackScenery::AddWater(const std::function<void(const char* name, UvMesh& mesh)>& add) const
	{
		const std::vector<CourseWater>& waters = track->GetDesign().Waters;
		// A basin or a river mouth as high as the sea is the sea: a second sheet in the same place
		// would flicker through the first.
		const auto level = [](const CourseWater& water) { return water.Points.front().y; };
		const auto flat = [](const CourseWater& water)
		{ return std::all_of(water.Points.begin(), water.Points.end(), [&](const glm::vec3& p) { return std::abs(p.y - water.Points.front().y) < 0.05f; }); };
		const auto sameSheet = [&](const CourseWater& a, const CourseWater& b) { return a.Wet && flat(a) && std::abs(level(a) - level(b)) < 0.05f; };

		for (std::size_t w = 0; w < waters.size(); ++w)
		{
			const CourseWater& water = waters[w];

			if (!water.Wet || water.Points.size() < 2)
			{
				continue;
			}

			const auto takesIn = [&](std::size_t other) { return other != w && waters[other].Area && waters[other].Wet && sameSheet(water, waters[other]) && (!water.Area || other < w); };
			bool drawn = false;

			for (std::size_t other = 0; other < waters.size(); ++other)
			{
				drawn = drawn || takesIn(other);
			}

			if (drawn)
			{
				continue;
			}

			UvMesh mesh;

			if (!water.Area)
			{
				// A ribbon under both banks.
				const std::size_t n = water.Points.size();
				std::vector<glm::vec3> left(n);
				std::vector<glm::vec3> right(n);

				for (std::size_t i = 0; i < n; ++i)
				{
					const auto way = [&](std::size_t a, std::size_t b) { return glm::normalize(glm::vec2(water.Points[b].x - water.Points[a].x, water.Points[b].z - water.Points[a].z)); };
					const glm::vec2 in = i > 0 ? way(i - 1, i) : way(i, i + 1);
					const glm::vec2 out = i + 1 < n ? way(i, i + 1) : in;
					const glm::vec2 mid = glm::normalize(in + out);
					const float reach = (water.Width * 0.5f + 7.0f) / std::max(glm::dot(mid, in), 0.5f);
					const glm::vec3 across(-mid.y * reach, 0.0f, mid.x * reach);
					left[i] = water.Points[i] - across;
					right[i] = water.Points[i] + across;
				}

				float stream = 0.0f; // Metres down it.

				for (std::size_t i = 0; i + 1 < n; ++i)
				{
					const int parts = std::max(1, static_cast<int>(glm::length(water.Points[i + 1] - water.Points[i]) / 60.0f));

					for (int k = 0; k < parts; ++k)
					{
						const float a = static_cast<float>(k) / static_cast<float>(parts);
						const float b = static_cast<float>(k + 1) / static_cast<float>(parts);
						const glm::vec3 la = glm::mix(left[i], left[i + 1], a);
						const glm::vec3 lb = glm::mix(left[i], left[i + 1], b);
						const glm::vec3 ra = glm::mix(right[i], right[i + 1], a);
						const glm::vec3 rb = glm::mix(right[i], right[i + 1], b);
						// Across, and down the stream: the waves run with it.
						const float half = water.Width * 0.5f + 7.0f;
						const auto at = [&](float side, float t) { return glm::vec2(side * half, stream + t * glm::length(water.Points[i + 1] - water.Points[i])) / 12.0f; };
						mesh.Quad(la, ra, rb, lb, at(-1.0f, a), at(1.0f, a), at(1.0f, b), at(-1.0f, b), glm::vec3(0, 1, 0));
					}

					stream += glm::length(water.Points[i + 1] - water.Points[i]);
				}

				add("river", mesh);
				continue;
			}

			// Tiles wherever the shape reaches, going under its shore: small inside the field, large
			// out at sea.
			const float height = level(water);
			const glm::vec2 lo = fieldOrigin;
			const glm::vec2 size = FieldSize();
			const auto fill = [&](const glm::vec2& from, const glm::vec2& to, float step, const auto& skip)
			{
				for (float z = from.y; z < to.y; z += step)
				{
					for (float x = from.x; x < to.x; x += step)
					{
						int which = 0;

						if (skip(x, z) || WaterDistance(track->GetDesign(), x + step * 0.5f, z + step * 0.5f, nullptr, &which) > step * 0.75f ||
							!sameSheet(waters[static_cast<std::size_t>(which)], water))
						{
							continue;
						}

						const glm::vec2 a(x, z);
						const glm::vec2 b = a + glm::vec2(step);
						mesh.Quad({ a.x, height, a.y }, { a.x, height, b.y }, { b.x, height, b.y }, { b.x, height, a.y }, a / 12.0f, glm::vec2(a.x, b.y) / 12.0f, b / 12.0f,
							glm::vec2(b.x, a.y) / 12.0f, glm::vec3(0, 1, 0));
					}
				}
			};
			// Whole big tiles, so that the two sizes meet edge to edge.
			constexpr float Big = 384.0f;
			const glm::vec2 inLo = glm::floor(lo / Big) * Big;
			const glm::vec2 inHi = glm::ceil((lo + size) / Big) * Big;
			fill(inLo, inHi, Big / 16.0f, [](float, float) { return false; });
			fill(inLo - glm::vec2(Big * 9.0f), inHi + glm::vec2(Big * 9.0f), Big, [&](float x, float z) { return x >= inLo.x && z >= inLo.y && x < inHi.x && z < inHi.y; });
			add("sea", mesh);
		}
	}

} // namespace Game::Racing
