#include "Game/Racing/TrackScenery.h"

#include "Engine/Components/Light.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Platform/FileSystem.h"
#include "Engine/Systems/Physics/PhysicsWorld.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Game/Racing/RacingContent.h"
#include "Game/Racing/RacingTextures.h"
#include "Game/Racing/SceneryProps.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <map>

namespace Game::Racing
{

	namespace
	{

		constexpr float ChunkSize = 192.0f;
		constexpr float RoadRepeat = 24.0f; // Metres of road per texture repeat.
		constexpr float TunnelHeight = 7.0f;
		constexpr int NightLightBudget = 120;
		constexpr int DayLightBudget = 40;

		std::int64_t ChunkKey(const glm::vec3& p)
		{
			const auto cx = static_cast<std::int64_t>(std::floor(p.x / ChunkSize));
			const auto cz = static_cast<std::int64_t>(std::floor(p.z / ChunkSize));
			return (cx + 100000) * 1000003 + (cz + 100000);
		}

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

		glm::quat FrameRotation(const glm::vec3& forward, const glm::vec3& upHint)
		{
			const glm::vec3 f = glm::normalize(forward);
			const glm::vec3 r = glm::normalize(glm::cross(f, upHint));
			const glm::vec3 u = glm::cross(r, f);
			return glm::quat_cast(glm::mat3(r, u, -f));
		}

		struct ThemeGround
		{
			GroundKind Primary;
			GroundKind Secondary;
			GroundKind Steep;
			glm::vec3 Tint{ 1.0f };
			float Tile = 8.0f;
		};

		ThemeGround GroundFor(const TrackTheme& theme)
		{
			switch (theme.Kind)
			{
			case Scenery::City:
				return { GroundKind::Pavement, GroundKind::Grass, GroundKind::Rock, { 1.0f, 1.0f, 1.0f }, 6.0f };
			case Scenery::Harbor:
				return { GroundKind::Pavement, GroundKind::Gravel, GroundKind::Rock, { 0.7f, 0.72f, 0.74f }, 6.0f };
			case Scenery::Canyon:
				return { GroundKind::Sand, GroundKind::Dirt, GroundKind::RedRock, { 1.0f, 0.88f, 0.75f }, 10.0f };
			case Scenery::Alpine:
				return { GroundKind::Grass, GroundKind::Snow, GroundKind::Rock, { 0.85f, 0.95f, 0.9f }, 8.0f };
			case Scenery::Eastern:
				return { GroundKind::Pavement, GroundKind::Grass, GroundKind::Rock, { 0.78f, 0.74f, 0.72f }, 5.0f };
			case Scenery::Tropical:
				return { GroundKind::Grass, GroundKind::Sand, GroundKind::Rock, { 1.05f, 1.1f, 0.9f }, 8.0f };
			case Scenery::Refinery:
				return { GroundKind::Dirt, GroundKind::Gravel, GroundKind::Rock, { 1.0f, 0.88f, 0.75f }, 8.0f };
			case Scenery::Forest:
				return { GroundKind::Grass, GroundKind::Dirt, GroundKind::Rock, { 0.85f, 1.0f, 0.85f }, 8.0f };
			case Scenery::Italian:
				return { GroundKind::Grass, GroundKind::DryGrass, GroundKind::Rock, { 1.05f, 1.0f, 0.82f }, 8.0f };
			case Scenery::Freeway:
				return { GroundKind::DryGrass, GroundKind::Gravel, GroundKind::Rock, { 0.7f, 0.75f, 0.7f }, 8.0f };
			}

			return {};
		}

		// Barrier look by environment.
		enum class BarrierKind
		{
			Jersey,
			Guardrail,
			Stone,
		};

		BarrierKind BarrierFor(Scenery kind)
		{
			switch (kind)
			{
			case Scenery::City:
			case Scenery::Harbor:
			case Scenery::Refinery:
			case Scenery::Freeway:
				return BarrierKind::Jersey;
			case Scenery::Italian:
			case Scenery::Eastern:
				return BarrierKind::Stone;
			default:
				return BarrierKind::Guardrail;
			}
		}

		struct ChunkGeometry
		{
			FlatMesh Flat;
			UvMesh Facade;
			UvMesh Rock;
			glm::vec3 Anchor{ 0.0f };
		};

	} // namespace

	const TrackScenery::Cell& TrackScenery::CellAt(float x, float z) const
	{
		const int ix = std::clamp(static_cast<int>(std::round((x - fieldOrigin.x) / fieldCell)), 0, fieldW - 1);
		const int iz = std::clamp(static_cast<int>(std::round((z - fieldOrigin.y) / fieldCell)), 0, fieldH - 1);
		return field[static_cast<std::size_t>(iz * fieldW + ix)];
	}

	void TrackScenery::BuildField(const Track& t)
	{
		glm::vec2 lo(1e9f);
		glm::vec2 hi(-1e9f);

		for (int p = 0; p < t.GetPathCount(); ++p)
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
		field.assign(static_cast<std::size_t>(fieldW * fieldH), Cell{});

		// Tunnel depth per sample: positive metres inside a tunnel (to the nearer portal),
		// negative outside (to the nearest portal, capped).
		std::vector<std::vector<float>> depth(static_cast<std::size_t>(t.GetPathCount()));

		for (int p = 0; p < t.GetPathCount(); ++p)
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

		for (int p = 0; p < t.GetPathCount(); ++p)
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

		// Sea level for coastal environments: below the lowest road.
		float lowest = 1e9f;

		for (int p = 0; p < t.GetPathCount(); ++p)
		{
			for (const auto& s : t.GetPath(p).Samples)
			{
				lowest = std::min(lowest, s.Position.y);
			}
		}

		hasSea = kind == Scenery::Harbor || kind == Scenery::Tropical;
		seaLevel = hasSea ? lowest - 3.0f : -1e9f;
		heights.assign(field.size(), 0.0f);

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

		for (int iz = 0; iz < fieldH; ++iz)
		{
			for (int ix = 0; ix < fieldW; ++ix)
			{
				const std::size_t i = static_cast<std::size_t>(iz * fieldW + ix);
				const Cell& cell = field[i];
				const float x = fieldOrigin.x + static_cast<float>(ix) * fieldCell;
				const float z = fieldOrigin.y + static_cast<float>(iz) * fieldCell;
				const float off = cell.Distance - cell.HalfWidth;
				float base = glm::mix(cell.RoadHeight, nearBlur[i], glm::smoothstep(6.0f, 50.0f, off));
				base = glm::mix(base, farBlur[i], glm::smoothstep(60.0f, 220.0f, off));
				heights[i] = NaturalHeight(x, z, cell, base);
			}
		}

		// Hills over tunnels in the open environments: a ridge shaped around the tunnel itself
		// (by distance to the covered road, never to whichever road is nearest), peaking a little
		// way off the bore and settling back into the land within ~150 m. It used to climb with
		// distance across every cell nearest the tunnel, which raised a 200 m wedge of mountain
		// with sheer sides out to the edge of the map.
		const bool hills = kind == Scenery::Alpine || kind == Scenery::Canyon || kind == Scenery::Forest || kind == Scenery::Italian ||
			kind == Scenery::Tropical || kind == Scenery::Freeway;

		if (hills)
		{
			std::vector<float> tunnelDistance(field.size(), 1e9f);
			std::vector<float> tunnelRoad(field.size(), 0.0f);
			std::vector<float> tunnelWidth(field.size(), 9.0f);
			std::vector<float> tunnelCover(field.size(), 0.0f);
			const float reachMetres = 170.0f;

			for (int p = 0; p < t.GetPathCount(); ++p)
			{
				const auto& samples = t.GetPath(p).Samples;

				for (std::size_t k = 0; k < samples.size(); ++k)
				{
					const float cover = glm::smoothstep(-12.0f, 10.0f, depth[static_cast<std::size_t>(p)][k]);

					if (cover <= 0.001f)
					{
						continue;
					}

					const auto& s = samples[k];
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

							const std::size_t i = static_cast<std::size_t>(iz * fieldW + ix);
							const glm::vec2 c = fieldOrigin + glm::vec2(static_cast<float>(ix), static_cast<float>(iz)) * fieldCell;
							const float d = glm::length(c - glm::vec2(s.Position.x, s.Position.z));

							if (d < tunnelDistance[i])
							{
								tunnelDistance[i] = d;
								tunnelRoad[i] = s.Position.y;
								tunnelWidth[i] = s.HalfWidth;
								tunnelCover[i] = cover;
							}
						}
					}
				}
			}

			for (std::size_t i = 0; i < field.size(); ++i)
			{
				const float d = tunnelDistance[i];

				if (d > reachMetres)
				{
					continue;
				}

				const float hw = tunnelWidth[i];
				const float crown = tunnelRoad[i] + TunnelHeight + 4.0f + 9.0f * glm::smoothstep(hw + 8.0f, hw + 45.0f, d);
				const float weight = tunnelCover[i] * glm::smoothstep(hw + 2.0f, hw + 9.0f, d) * (1.0f - glm::smoothstep(hw + 55.0f, reachMetres - 10.0f, d));
				float& h = heights[i];
				h = std::max(h, glm::mix(h, crown, weight));
			}
		}

		// No ground ever pokes up through a road: every grid point within a cell of any road's
		// edge (main loop, shortcut or ramp, whichever is nearest or not) is pushed below that
		// road's surface. Each cell only knew its nearest road, so where two roads met at
		// different heights the hill of one spilled over the other. Tunnels keep their hill.
		for (int p = 0; p < t.GetPathCount(); ++p)
		{
			for (const auto& s : t.GetPath(p).Samples)
			{
				if (s.Flags & TrackTunnel)
				{
					continue;
				}

				const float reachMetres = s.HalfWidth + fieldCell + 2.0f;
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

						const glm::vec2 c = fieldOrigin + glm::vec2(static_cast<float>(ix), static_cast<float>(iz)) * fieldCell;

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
	}

	float TrackScenery::NaturalHeight(float x, float z, const Cell& cell, float base) const
	{
		const float d = cell.Distance;
		const float hw = cell.HalfWidth;
		const std::uint32_t seed = track->GetTheme().Seed;
		const float n = Fbm(x, z, 90.0f, 4, seed);
		const float t = glm::smoothstep(hw + 3.0f, hw + 45.0f, d);
		float rel = 0.0f;

		switch (kind)
		{
		case Scenery::Canyon:
			rel = n * 5.0f + 34.0f * glm::smoothstep(60.0f, 120.0f, d) * (0.7f + 0.3f * Fbm(x, z, 200.0f, 2, seed + 9u)) +
				20.0f * glm::smoothstep(200.0f, 420.0f, d);
			break;
		case Scenery::Alpine:
			rel = n * 9.0f + 150.0f * std::pow(glm::smoothstep(50.0f, 480.0f, d), 1.3f) * (0.75f + 0.5f * Fbm(x, z, 260.0f, 3, seed + 3u));
			break;
		case Scenery::Forest:
			rel = n * 8.0f + 45.0f * glm::smoothstep(60.0f, 380.0f, d);
			break;
		case Scenery::Italian:
			rel = n * 11.0f + 14.0f * glm::smoothstep(60.0f, 320.0f, d) * (0.5f + Fbm(x, z, 240.0f, 2, seed + 5u));
			break;
		case Scenery::Tropical:
			// The land falls to the sea away from the road; low noise makes coves.
			rel = n * 6.0f + 3.0f - 22.0f * glm::smoothstep(40.0f, 200.0f, d + n * 60.0f);
			break;
		case Scenery::Harbor:
			// Flat quays, then a seawall drop.
			rel = n * 0.6f - 12.0f * glm::smoothstep(62.0f, 70.0f, d + n * 30.0f);
			break;
		case Scenery::Freeway:
			rel = n * 4.0f + 12.0f * glm::smoothstep(80.0f, 400.0f, d);
			break;
		default:
			rel = n * 1.2f;
			break;
		}

		const float h = base - 0.45f + t * rel;

		return h;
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
		return glm::mix(glm::mix(h(ix, iz), h(ix + 1, iz), tx), glm::mix(h(ix, iz + 1), h(ix + 1, iz + 1), tx), tz);
	}

	void TrackScenery::BuildTerrain(const Track& t)
	{
		track = &t;
		kind = t.GetTheme().Kind;
		BuildField(t);
	}

	void TrackScenery::Build(Engine::Scene& scene, const Track& t, int trackIndex)
	{
		track = &t;
		kind = t.GetTheme().Kind;
		stats = {};
		const TrackTheme& theme = t.GetTheme();
		auto* render = scene.GetRenderServices();
		auto* world = scene.GetPhysicsWorld();
		const bool visuals = render && render->HasRenderer();
		const std::string prefix = "Racing/T" + std::to_string(trackIndex) + "/";
		const std::uint32_t seed = theme.Seed;
		BuildField(t);

		// --- Materials -----------------------------------------------------------------------
		std::uint32_t roadMaterial = 0;
		std::uint32_t branchMaterial = 0;
		std::uint32_t groundMaterials[3] = {};
		std::uint32_t concreteMaterial = 0;
		std::uint32_t tunnelMaterial = 0;
		std::uint32_t facadeMaterial = 0;
		std::uint32_t rockMaterial = 0;
		std::uint32_t waterMaterial = 0;
		const ThemeGround ground = GroundFor(theme);
		const float wet = std::clamp(theme.Rain, 0.0f, 1.0f);

		if (visuals)
		{
			// The gritty detail tiles (Tools/RacingTextures); without them the procedural grain stays.
			LoadTextureDetail(scene.GetFileSystem().ResolveAssetPath("Textures/Racing"));

			const auto lanes = t.GetLanesPerSide();
			const float laneWidth = t.GetLaneWidth();
			const float hw = t.Main().Samples.front().HalfWidth;
			const auto lineSet = [&](float halfWidth, int lanesPerSide, bool centreDouble)
			{
				std::vector<RoadLine> lines;
				const float width = 2.0f * halfWidth;
				const float edge = std::min(static_cast<float>(lanesPerSide) * laneWidth + 0.3f, halfWidth - 0.4f);
				const glm::vec3 white(0.92f, 0.92f, 0.88f);
				const glm::vec3 yellow(0.95f, 0.72f, 0.1f);
				lines.push_back({ 0.5f - edge / width, 0.18f / width, white, false, false });
				lines.push_back({ 0.5f + edge / width, 0.18f / width, white, false, false });

				for (int k = 1; k < lanesPerSide; ++k)
				{
					const float off = static_cast<float>(k) * laneWidth / width;
					lines.push_back({ 0.5f - off, 0.14f / width, white, true, false });
					lines.push_back({ 0.5f + off, 0.14f / width, white, true, false });
				}

				lines.push_back({ 0.5f, centreDouble ? 0.32f / width : 0.15f / width, centreDouble ? yellow : white, !centreDouble, centreDouble });
				return lines;
			};
			const glm::vec3 asphalt = theme.Night ? glm::vec3(0.17f, 0.17f, 0.18f) : glm::vec3(0.25f, 0.25f, 0.255f);
			const TextureImage roadSurface = MakeRoadSurface(wet, seed + 3u);
			{
				const TextureImage road = MakeRoadTexture(lineSet(hw, lanes, true), asphalt * (1.0f - 0.25f * wet), 0.6f, seed, 2.0f * hw, RoadRepeat);
				MaterialSpec spec;
				spec.Name = prefix + "road";
				spec.Color = &road;
				spec.Surface = &roadSurface;
				spec.Roughness = 1.0f;
				roadMaterial = MakeMaterial(*render, spec);
			}
			{
				const float bhw = t.GetPathCount() > 1 ? t.GetPath(1).Samples.front().HalfWidth : hw;
				const TextureImage road = MakeRoadTexture(lineSet(bhw, 1, false), asphalt * 1.08f * (1.0f - 0.25f * wet), 0.9f, seed + 1u, 2.0f * bhw, RoadRepeat);
				MaterialSpec spec;
				spec.Name = prefix + "branch";
				spec.Color = &road;
				spec.Surface = &roadSurface;
				spec.Roughness = 1.0f;
				branchMaterial = MakeMaterial(*render, spec);
			}
			const GroundKind kinds[3] = { ground.Primary, ground.Secondary, ground.Steep };

			for (int i = 0; i < 3; ++i)
			{
				const TextureImage image = MakeGroundTexture(kinds[i], ground.Tint, seed + 10u + static_cast<std::uint32_t>(i));
				MaterialSpec spec;
				spec.Name = prefix + "ground" + std::to_string(i);
				spec.Color = &image;
				const TextureImage surface = MakeSurfaceFromColor(image,
					kinds[i] == GroundKind::Pavement && wet > 0.3f ? 0.35f : (kinds[i] == GroundKind::Snow ? 0.55f : 0.88f), 0.25f, false, seed + 60u + static_cast<std::uint32_t>(i));
				spec.Surface = &surface;
				spec.Roughness = 1.0f;
				groundMaterials[i] = MakeMaterial(*render, spec);
			}
			{
				const bool tags = kind == Scenery::City || kind == Scenery::Harbor || kind == Scenery::Freeway || kind == Scenery::Refinery || kind == Scenery::Eastern;
				const TextureImage concrete = MakeConcreteTexture(glm::vec3(1.0f), theme.Accent, seed + 20u, tags);
				MaterialSpec spec;
				spec.Name = prefix + "concrete";
				spec.Color = &concrete;
				const TextureImage concreteSurface = MakeSurfaceFromColor(concrete, wet > 0.3f ? 0.4f : 0.72f, 0.35f, false, seed + 64u);
				spec.Surface = &concreteSurface;
				spec.Roughness = 1.0f;
				concreteMaterial = MakeMaterial(*render, spec);
				const TextureImage tunnel = MakeConcreteTexture(glm::vec3(0.6f, 0.58f, 0.55f), glm::vec3(0.95f, 0.6f, 0.1f), seed + 21u);
				spec.Name = prefix + "tunnel";
				spec.Color = &tunnel;
				const TextureImage tunnelSurface = MakeSurfaceFromColor(tunnel, 0.5f, 0.35f, false, seed + 65u);
				spec.Surface = &tunnelSurface;
				spec.Roughness = 1.0f;
				tunnelMaterial = MakeMaterial(*render, spec);
			}
			{
				glm::vec3 stucco(0.92f, 0.85f, 0.7f);

				if (kind == Scenery::Tropical)
				{
					stucco = glm::vec3(0.98f, 0.7f, 0.62f);
				}
				else if (kind == Scenery::Italian)
				{
					stucco = glm::vec3(0.92f, 0.72f, 0.45f);
				}
				else if (kind == Scenery::City || kind == Scenery::Freeway)
				{
					stucco = glm::vec3(0.75f, 0.74f, 0.72f);
				}

				const TextureImage atlas = MakeFacadeAtlas(stucco, seed + 30u);
				const TextureImage lit = MakeFacadeEmissive(theme.Night ? 0.55f : 0.0f, seed + 31u);
				MaterialSpec spec;
				spec.Name = prefix + "facade";
				spec.Color = &atlas;
				spec.Emissive = &lit;
				spec.EmissiveFactor = glm::vec3(theme.Night ? 3.0f : 0.0f);
				// Glass panes in the facades pick up the sky and the street, the rest is weathered.
				const TextureImage facadeSurface = MakeSurfaceFromColor(atlas, wet > 0.3f ? 0.35f : 0.68f, 0.3f, true, seed + 66u);
				spec.Surface = &facadeSurface;
				spec.Roughness = 1.0f;
				spec.Metallic = 1.0f;
				facadeMaterial = MakeMaterial(*render, spec);
			}
			{
				const TextureImage rock = MakeGroundTexture(kind == Scenery::Canyon ? GroundKind::RedRock : GroundKind::Rock, glm::vec3(1.0f), seed + 40u);
				MaterialSpec spec;
				spec.Name = prefix + "rock";
				spec.Color = &rock;
				const TextureImage rockSurface = MakeSurfaceFromColor(rock, 0.85f, 0.3f, false, seed + 67u);
				spec.Surface = &rockSurface;
				spec.Roughness = 1.0f;
				rockMaterial = MakeMaterial(*render, spec);
			}
			{
				const PaletteImages palette = MakeEnvPalette(theme);
				MaterialSpec spec;
				spec.Name = prefix + "props";
				spec.Color = &palette.Color;
				spec.Surface = &palette.Surface;
				spec.Emissive = &palette.Emissive;
				spec.EmissiveFactor = glm::vec3(theme.Night ? 6.0f : 3.0f);
				spec.Metallic = 1.0f;
				spec.Roughness = 1.0f;
				propMaterial = MakeMaterial(*render, spec);
			}
			waterMaterial = MakeColorMaterial(*render, prefix + "water", kind == Scenery::Tropical ? glm::vec3(0.02f, 0.25f, 0.32f) : glm::vec3(0.03f, 0.08f, 0.1f),
				0.0f, wet > 0.3f ? 0.12f : 0.04f);
		}

		const auto spawn = [&](const std::string& name, const std::vector<Engine::MeshRendererPart>& parts, bool shadows)
		{
			const entt::entity entity = scene.CreateEntity(name);
			scene.AddComponent<Engine::Transform>(entity, Engine::Transform());
			Engine::MeshRenderer renderer;
			renderer.Parts = parts;
			auto flags = Swim::Render::RenderObjectFlags::Visible | Swim::Render::RenderObjectFlags::Static;

			if (shadows)
			{
				flags = flags | Swim::Render::RenderObjectFlags::CastShadows;
			}

			renderer.Flags = flags;
			scene.AddComponent<Engine::MeshRenderer>(entity, std::move(renderer));
			entities.push_back(entity);
			++stats.Meshes;
		};

		int meshCounter = 0;
		const auto addUv = [&](const std::string& name, const UvMesh& mesh, std::uint32_t material, bool shadows)
		{
			if (!visuals || mesh.Empty())
			{
				return;
			}

			const std::string meshName = prefix + name + std::to_string(meshCounter++);
			const auto handle = render->Meshes->Register(meshName, mesh.ToMeshData());
			stats.Triangles += static_cast<int>(mesh.TriangleCount());
			spawn(meshName, { { handle, material } }, shadows);
		};
		const auto addFlat = [&](const std::string& name, const FlatMesh& mesh, bool shadows)
		{
			if (!visuals || mesh.TriangleCount() == 0)
			{
				return;
			}

			const std::string meshName = prefix + name + std::to_string(meshCounter++);
			const auto handle = RegisterMesh(*render, meshName, mesh, 2.4f);
			stats.Triangles += static_cast<int>(mesh.TriangleCount());
			spawn(meshName, { { handle, propMaterial } }, shadows);
		};

		// --- Physics -------------------------------------------------------------------------
		if (world)
		{
			physicsMaterial = world->CreateMaterial({ 0.9f, 0.8f, 0.05f });
			wallMaterial = world->CreateMaterial({ 0.15f, 0.1f, 0.1f });
		}

		const auto staticBox = [&](const glm::vec3& centre, const glm::vec3& half, const glm::quat& rotation, std::uint32_t layer, std::uint64_t tag,
								   Engine::PhysicsMaterialHandle material)
		{
			if (!world)
			{
				return;
			}

			Engine::ShapeDesc shape;
			shape.Type = Engine::ShapeType::Box;
			shape.Box.HalfExtents = half;
			const auto shapeHandle = world->CreateShape(shape, material);
			Engine::BodyDesc body;
			body.Motion = Engine::MotionType::Static;
			body.Shape = shapeHandle;
			body.Pose.Position = centre;
			body.Pose.Rotation = rotation;
			body.Collision.Layer = layer;
			body.UserData = tag;
			const auto bodyHandle = world->CreateBody(body);
			shapes.push_back(shapeHandle);
			bodies.push_back(bodyHandle);
			++stats.Bodies;
		};

		const auto staticHull = [&](const glm::vec3& centre, const std::vector<glm::vec3>& points, std::uint32_t layer, std::uint64_t tag,
									Engine::PhysicsMaterialHandle material)
		{
			if (!world)
			{
				return;
			}

			Engine::ShapeDesc shape;
			shape.Type = Engine::ShapeType::ConvexMesh;
			shape.Mesh.ConvexPoints = points;
			const auto shapeHandle = world->CreateShape(shape, material);

			if (!shapeHandle)
			{
				return;
			}

			Engine::BodyDesc body;
			body.Motion = Engine::MotionType::Static;
			body.Shape = shapeHandle;
			body.Pose.Position = centre;
			body.Collision.Layer = layer;
			body.UserData = tag;
			const auto bodyHandle = world->CreateBody(body);
			shapes.push_back(shapeHandle);
			bodies.push_back(bodyHandle);
			++stats.Bodies;
		};

		// --- Road, barriers and tunnels per path -----------------------------------------------
		const BarrierKind barrier = BarrierFor(kind);
		std::map<std::int64_t, ChunkGeometry> chunks;
		const auto chunk = [&](const glm::vec3& p) -> ChunkGeometry&
		{
			auto& c = chunks[ChunkKey(p)];
			c.Anchor = p;
			return c;
		};
		int lights = 0;
		const int lightBudget = theme.Night ? NightLightBudget : DayLightBudget;
		const auto addLight = [&](const glm::vec3& position, const glm::vec3& color, float intensity, float range)
		{
			if (lights >= lightBudget)
			{
				return false;
			}

			const entt::entity entity = scene.CreateEntity("Racing light");
			scene.AddComponent<Engine::Transform>(entity, Engine::Transform(position, glm::vec3(1.0f)));
			Engine::Light light;
			light.Kind = Engine::LightKind::Point;
			light.Color = color;
			light.Intensity = intensity;
			light.Range = range;
			scene.AddComponent<Engine::Light>(entity, light);
			entities.push_back(entity);
			++lights;
			return true;
		};

		for (int pi = 0; pi < t.GetPathCount(); ++pi)
		{
			const TrackPath& path = t.GetPath(pi);
			const auto& samples = path.Samples;
			const int n = static_cast<int>(samples.size());
			const int last = path.Closed ? n : n - 1;
			const float lift = pi == 0 ? 0.0f : 0.035f; // Branches sit a hair above the main road where they overlap.
			const std::uint32_t material = pi == 0 ? roadMaterial : branchMaterial;
			const auto at = [&](int i) -> const TrackSample&
			{
				return samples[static_cast<std::size_t>(((i % n) + n) % n)];
			};
			const auto isTunnel = [&](int i)
			{
				return (at(i).Flags & TrackTunnel) != 0;
			};

			// Road surface (chunks of 40 samples), the kerb verge and a skirt down to the ground.
			UvMesh road;
			UvMesh verge;
			int inChunk = 0;

			for (int i = 0; i < last; ++i)
			{
				const TrackSample& a = at(i);
				const TrackSample& b = at(i + 1);
				const float va = a.Distance / RoadRepeat;
				float vb = b.Distance / RoadRepeat;

				if (vb < va)
				{
					vb = va + path.Spacing / RoadRepeat; // Across the loop's seam.
				}

				const glm::vec3 la = a.Position - a.Right * a.HalfWidth + a.Up * lift;
				const glm::vec3 ra = a.Position + a.Right * a.HalfWidth + a.Up * lift;
				const glm::vec3 lb = b.Position - b.Right * b.HalfWidth + b.Up * lift;
				const glm::vec3 rb = b.Position + b.Right * b.HalfWidth + b.Up * lift;
				// Counter-clockwise from above: left-a, right-a... forward is -Z-ish; order la, lb, rb, ra.
				road.Quad(la, lb, rb, ra, { 0.0f, -va }, { 0.0f, -vb }, { 1.0f, -vb }, { 1.0f, -va }, a.Up);

				for (const float side : { -1.0f, 1.0f })
				{
					const TrackSample& s0 = a;
					const TrackSample& s1 = b;
					const glm::vec3 e0 = s0.Position + s0.Right * side * s0.HalfWidth + s0.Up * lift;
					const glm::vec3 e1 = s1.Position + s1.Right * side * s1.HalfWidth + s1.Up * lift;
					const glm::vec3 o0 = e0 + glm::normalize(glm::vec3(s0.Right.x, 0, s0.Right.z)) * side * 2.2f - glm::vec3(0, 0.25f, 0);
					const glm::vec3 o1 = e1 + glm::normalize(glm::vec3(s1.Right.x, 0, s1.Right.z)) * side * 2.2f - glm::vec3(0, 0.25f, 0);
					const glm::vec3 d0 = o0 - glm::vec3(0, 3.0f, 0);
					const glm::vec3 d1 = o1 - glm::vec3(0, 3.0f, 0);
					const float u0 = s0.Distance / 4.0f;
					const float u1 = u0 + glm::length(e1 - e0) / 4.0f;

					if (side > 0.0f)
					{
						verge.Quad(e0, e1, o1, o0, { u0, 0.0f }, { u1, 0.0f }, { u1, 0.1f }, { u0, 0.1f }, s0.Up);
						verge.Quad(o0, o1, d1, d0, { u0, 0.1f }, { u1, 0.1f }, { u1, 0.8f }, { u0, 0.8f }, s0.Right * side);
					}
					else
					{
						verge.Quad(e1, e0, o0, o1, { u1, 0.0f }, { u0, 0.0f }, { u0, 0.1f }, { u1, 0.1f }, s0.Up);
						verge.Quad(o1, o0, d0, d1, { u1, 0.1f }, { u0, 0.1f }, { u0, 0.8f }, { u1, 0.8f }, s0.Right * side);
					}
				}

				if (++inChunk >= 40 || i == last - 1)
				{
					addUv(pi == 0 ? "road" : "branch", road, material, false);
					addUv("verge", verge, concreteMaterial, false);
					road = UvMesh();
					verge = UvMesh();
					inChunk = 0;
				}

				// Collider: a slab under the road every two samples.
				if (i % 2 == 0)
				{
					const TrackSample& c = at(std::min(i + 2, path.Closed ? i + 2 : n - 1));
					const glm::vec3 p0 = a.Position;
					const glm::vec3 p1 = c.Position;
					const glm::vec3 along = p1 - p0;
					const float len = glm::length(along);

					// A shortcut or ramp still merging into the main road: the main road's slab holds the
					// car there; a second slab a few centimetres off it left a lip across the lanes.
					bool merged = false;

					if (pi > 0)
					{
						const auto& mainSamples = t.GetPath(0).Samples;
						merged = true;

						for (const glm::vec3& p : { p0, p1 })
						{
							const TrackLocation on = t.LocateOnPath(0, p, 0, static_cast<int>(mainSamples.size()));
							const bool inside = on.Valid && std::abs(on.Lateral) < mainSamples[static_cast<std::size_t>(on.Index)].HalfWidth + 1.0f &&
								std::abs(on.Height) < 1.5f;
							merged = merged && inside;
						}
					}

					if (len > 0.1f && !merged)
					{
						// A hull through the road's own corners at both ends: neighbouring slabs share
						// their edges exactly, so there is no lip where the road banks or crests
						// (tilted boxes left centimetre steps that caught the cars and threw them up).
						const glm::vec3 centre = (p0 + p1) * 0.5f;
						std::vector<glm::vec3> points;
						points.reserve(8);

						for (const TrackSample* s : { &a, &c })
						{
							const float hw = s->HalfWidth + 2.0f;
							const glm::vec3 top = s->Position + s->Up * lift - centre;

							for (const float side : { -1.0f, 1.0f })
							{
								glm::vec3 corner = top + s->Right * side * hw;

								// A shortcut's slab reaching over the main road or its shoulder sits level
								// with the main surface there: standing proud it was a wall across the lanes
								// (Sunset Boulevard), sitting low it left the main slab's edge as a kerb
								// where the shortcut rejoined (Red Rock Canyon).
								if (pi > 0)
								{
									const glm::vec3 world = corner + centre;
									const auto& mainSamples = t.GetPath(0).Samples;
									const TrackLocation on = t.LocateOnPath(0, world, 0, static_cast<int>(mainSamples.size()));

									if (on.Valid && std::abs(on.Lateral) < mainSamples[static_cast<std::size_t>(on.Index)].HalfWidth + 4.0f && on.Height > -0.8f && on.Height < 2.5f)
									{
										corner.y -= on.Height + 0.03f; // Level with the main road (its slab has no lift), a hair under: no lip either way.
									}
								}

								points.push_back(corner);
								// Chamfered sides and ends: the bottom reaches 2.5 m past the top, so where two
								// slabs overlap (a shortcut meeting the main road) any leftover lip is an 18
								// degree ramp the car rides over, not a vertical face that stops it dead.
								const glm::vec3 outward = s->Right * side * 2.5f + along / len * (s == &a ? -2.5f : 2.5f);
								points.push_back(corner + outward - s->Up * 0.8f);
							}
						}

						staticHull(centre, points, RaceLayers::Road, RaceTags::Road | static_cast<std::uint64_t>(pi), physicsMaterial);
					}
				}
			}

			// Barriers: visual runs and tall invisible colliders.
			for (const float side : { -1.0f, 1.0f })
			{
				const std::uint8_t noWall = side > 0.0f ? TrackNoWallRight : TrackNoWallLeft;
				UvMesh concrete;
				int run = 0;

				for (int i = 0; i < last; ++i)
				{
					const TrackSample& a = at(i);
					const TrackSample& b = at(i + 1);

					if ((a.Flags & noWall) || (b.Flags & noWall))
					{
						continue;
					}

					const glm::vec3 ra = glm::normalize(glm::vec3(a.Right.x, 0, a.Right.z)) * side;
					const glm::vec3 rb = glm::normalize(glm::vec3(b.Right.x, 0, b.Right.z)) * side;
					const glm::vec3 ea = a.Position + a.Right * side * a.HalfWidth + a.Up * lift;
					const glm::vec3 eb = b.Position + b.Right * side * b.HalfWidth + b.Up * lift;
					const float u0 = a.Distance / 4.0f;
					const float u1 = u0 + glm::length(eb - ea) / 4.0f;
					const bool tunnelHere = isTunnel(i);

					if (tunnelHere)
					{
						// Tunnel wall: from the road edge up to the roof, facing in.
						const glm::vec3 wa = ea + ra * 0.6f;
						const glm::vec3 wb = eb + rb * 0.6f;
						const glm::vec3 ta = wa + glm::vec3(0, TunnelHeight, 0);
						const glm::vec3 tb = wb + glm::vec3(0, TunnelHeight, 0);
						UvMesh wall;

						if (side > 0.0f)
						{
							wall.Quad(wb, wa, ta, tb, { u1, 1.0f }, { u0, 1.0f }, { u0, 0.0f }, { u1, 0.0f }, -ra);
						}
						else
						{
							wall.Quad(wa, wb, tb, ta, { u0, 1.0f }, { u1, 1.0f }, { u1, 0.0f }, { u0, 0.0f }, -ra);
						}

						concrete.Append(wall);

						if (side > 0.0f)
						{
							// The roof, facing down, and its top, facing up.
							const glm::vec3 la = a.Position - glm::normalize(glm::vec3(a.Right.x, 0, a.Right.z)) * (a.HalfWidth + 0.6f) + glm::vec3(0, TunnelHeight, 0);
							const glm::vec3 lb = b.Position - glm::normalize(glm::vec3(b.Right.x, 0, b.Right.z)) * (b.HalfWidth + 0.6f) + glm::vec3(0, TunnelHeight, 0);
							const glm::vec3 la2 = glm::vec3(la.x, (a.Position - a.Right * a.HalfWidth).y + TunnelHeight, la.z);
							const glm::vec3 lb2 = glm::vec3(lb.x, (b.Position - b.Right * b.HalfWidth).y + TunnelHeight, lb.z);
							concrete.Quad(la2, ta, tb, lb2, { 0, u0 }, { 1, u0 }, { 1, u1 }, { 0, u1 }, glm::vec3(0, -1, 0));
							concrete.Quad(lb2 + glm::vec3(0, 0.6f, 0), tb + glm::vec3(0, 0.6f, 0), ta + glm::vec3(0, 0.6f, 0), la2 + glm::vec3(0, 0.6f, 0), { 0, u1 },
								{ 1, u1 }, { 1, u0 }, { 0, u0 }, glm::vec3(0, 1, 0));

							// Strip lights along the ceiling.
							if (i % 5 == 0)
							{
								const glm::vec3 mid = (a.Position + b.Position) * 0.5f + glm::vec3(0, TunnelHeight - 0.15f, 0);
								const glm::vec3 fwd = glm::normalize(b.Position - a.Position);
								chunk(mid).Flat.Box(mid, { 0.25f, 0.08f, 1.2f }, Basis(glm::cross(fwd, glm::vec3(0, 1, 0)), glm::vec3(0, 1, 0)), EnvSodium);

								if (i % 15 == 0)
								{
									addLight(mid - glm::vec3(0, 0.6f, 0), { 1.0f, 0.62f, 0.3f }, 600.0f, 20.0f);
								}
							}
						}
					}
					else if (barrier == BarrierKind::Jersey || barrier == BarrierKind::Stone)
					{
						// A sloped concrete (or stone) barrier: inner face, top, outer face.
						const float height = barrier == BarrierKind::Stone ? 0.9f : 1.05f;
						const glm::vec3 i0 = ea + ra * 0.15f;
						const glm::vec3 i1 = eb + rb * 0.15f;
						const glm::vec3 t0 = ea + ra * 0.45f + glm::vec3(0, height, 0);
						const glm::vec3 t1 = eb + rb * 0.45f + glm::vec3(0, height, 0);
						const glm::vec3 t0o = ea + ra * 0.75f + glm::vec3(0, height, 0);
						const glm::vec3 t1o = eb + rb * 0.75f + glm::vec3(0, height, 0);
						const glm::vec3 o0 = ea + ra * 1.05f - glm::vec3(0, 0.6f, 0);
						const glm::vec3 o1 = eb + rb * 1.05f - glm::vec3(0, 0.6f, 0);

						if (side > 0.0f)
						{
							concrete.Quad(i1, i0, t0, t1, { u1, 1.0f }, { u0, 1.0f }, { u0, 0.0f }, { u1, 0.0f }, -ra);
							concrete.Quad(t1, t0, t0o, t1o, { u1, 0.0f }, { u0, 0.0f }, { u0, 0.08f }, { u1, 0.08f }, glm::vec3(0, 1, 0));
							concrete.Quad(t1o, t0o, o0, o1, { u1, 0.1f }, { u0, 0.1f }, { u0, 1.0f }, { u1, 1.0f }, ra);
						}
						else
						{
							concrete.Quad(i0, i1, t1, t0, { u0, 1.0f }, { u1, 1.0f }, { u1, 0.0f }, { u0, 0.0f }, -ra);
							concrete.Quad(t0, t1, t1o, t0o, { u0, 0.0f }, { u1, 0.0f }, { u1, 0.08f }, { u0, 0.08f }, glm::vec3(0, 1, 0));
							concrete.Quad(t0o, t1o, o1, o0, { u0, 0.1f }, { u1, 0.1f }, { u1, 1.0f }, { u0, 1.0f }, ra);
						}
					}
					else
					{
						// Guardrail: a steel band on posts.
						FlatMesh& m = chunk(ea).Flat;
						const glm::vec3 r0 = ea + ra * 0.35f + glm::vec3(0, 0.55f, 0);
						const glm::vec3 r1 = eb + rb * 0.35f + glm::vec3(0, 0.55f, 0);
						const glm::vec3 band(0, 0.2f, 0);
						const glm::vec3 inward = -ra;
						const glm::vec3 outward = ra;
						m.Quad(r0 - band, r1 - band, r1 + band, r0 + band, EnvMetal, &inward);
						m.Quad(r0 - band, r1 - band, r1 + band, r0 + band, EnvMetalDark, &outward);
						m.Quad(r0 + band, r1 + band, r1 + band + ra * 0.08f, r0 + band + ra * 0.08f, EnvMetal, nullptr);

						if (i % 2 == 0)
						{
							m.Box(ea + ra * 0.45f + glm::vec3(0, 0.2f, 0), { 0.06f, 0.65f, 0.06f }, glm::mat3(1.0f), EnvMetalDark);
						}
					}

					if (++run >= 40)
					{
						addUv("barrier", concrete, tunnelHere ? tunnelMaterial : concreteMaterial, false);
						concrete = UvMesh();
						run = 0;
					}

					// Wall collider every two samples (a wide, tall slab beyond the edge).
					if (i % 2 == 0)
					{
						const TrackSample& c = at(std::min(i + 2, path.Closed ? i + 2 : n - 1));

						if ((c.Flags & noWall) == 0)
						{
							// A hull through the barrier line at both ends: neighbouring pieces meet edge
							// to edge, so the inside of a bend has no box corners poking into the lane
							// (those stopped cars dead and counted as head-on wall crashes).
							const glm::vec3 p0 = a.Position + a.Right * side * (a.HalfWidth + 0.4f);
							const glm::vec3 p1 = c.Position + c.Right * side * (c.HalfWidth + 0.4f);

							if (glm::length(p1 - p0) > 0.1f)
							{
								const glm::vec3 centre = (p0 + p1) * 0.5f;
								std::vector<glm::vec3> points;
								points.reserve(8);

								for (const TrackSample* s : { &a, &c })
								{
									const glm::vec3 out = glm::normalize(glm::vec3(s->Right.x, 0.0f, s->Right.z)) * side;
									const glm::vec3 inner = s->Position + s->Right * side * (s->HalfWidth + 0.4f) - centre;
									const glm::vec3 outer = inner + out * 1.6f;
									points.push_back(inner + glm::vec3(0, -2.5f, 0));
									points.push_back(inner + glm::vec3(0, 6.5f, 0));
									points.push_back(outer + glm::vec3(0, -2.5f, 0));
									points.push_back(outer + glm::vec3(0, 6.5f, 0));
								}

								staticHull(centre, points, RaceLayers::Wall, RaceTags::Wall | static_cast<std::uint64_t>(pi), wallMaterial);
							}
						}
					}
				}

				addUv("barrier", concrete, concreteMaterial, false);
			}

			// Tunnel portals: a façade around each entrance.
			for (int i = 1; i < n; ++i)
			{
				const bool here = isTunnel(i);
				const bool before = isTunnel(i - 1);

				if (here == before)
				{
					continue;
				}

				const TrackSample& s = here ? at(i) : at(i - 1);
				const glm::vec3 right = glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z));
				const glm::vec3 fwd = glm::normalize(glm::vec3(s.Forward.x, 0, s.Forward.z));
				const glm::mat3 r = Basis(right, glm::vec3(0, 1, 0));
				const float hw = s.HalfWidth;
				const float base = s.Position.y - 2.0f;
				UvMesh portal;
				const glm::vec3 c = glm::vec3(s.Position.x, base, s.Position.z) + fwd * (here ? -0.8f : 0.8f);

				for (const float sd : { -1.0f, 1.0f })
				{
					portal.Box(c + right * sd * (hw + 4.0f) + glm::vec3(0, 7.5f, 0), { 3.4f, 7.5f, 0.8f }, r, 4.0f);
				}

				portal.Box(c + glm::vec3(0, 2.0f + TunnelHeight + 3.0f, 0), { hw + 7.4f, 3.0f, 0.8f }, r, 4.0f);
				addUv("portal", portal, tunnelMaterial, true);
				addLight(s.Position + glm::vec3(0, TunnelHeight - 1.0f, 0) + fwd * (here ? 4.0f : -4.0f), { 1.0f, 0.7f, 0.4f }, 500.0f, 18.0f);
			}
		}

		// --- Terrain -------------------------------------------------------------------------
		if (visuals)
		{
			const int cellsPerChunk = static_cast<int>(ChunkSize / fieldCell);
			const auto heightAt = [&](int ix, int iz)
			{
				ix = std::clamp(ix, 0, fieldW - 1);
				iz = std::clamp(iz, 0, fieldH - 1);
				return heights[static_cast<std::size_t>(iz * fieldW + ix)];
			};
			const auto normalAt = [&](int ix, int iz)
			{
				const float dx = heightAt(ix + 1, iz) - heightAt(ix - 1, iz);
				const float dz = heightAt(ix, iz + 1) - heightAt(ix, iz - 1);
				return glm::normalize(glm::vec3(-dx, 2.0f * fieldCell, -dz));
			};
			const float snowLine = [&]
			{
				float lowest = 1e9f;

				for (const auto& s : t.Main().Samples)
				{
					lowest = std::min(lowest, s.Position.y);
				}

				return lowest + 45.0f;
			}();

			for (int cz = 0; cz < fieldH - 1; cz += cellsPerChunk)
			{
				for (int cx = 0; cx < fieldW - 1; cx += cellsPerChunk)
				{
					UvMesh parts[3];

					for (int iz = cz; iz < std::min(cz + cellsPerChunk, fieldH - 1); ++iz)
					{
						for (int ix = cx; ix < std::min(cx + cellsPerChunk, fieldW - 1); ++ix)
						{
							const float h00 = heightAt(ix, iz);
							const float h10 = heightAt(ix + 1, iz);
							const float h01 = heightAt(ix, iz + 1);
							const float h11 = heightAt(ix + 1, iz + 1);
							const float top = std::max({ h00, h10, h01, h11 });

							// Under the sea: skip.
							if (hasSea && top < seaLevel - 0.5f)
							{
								continue;
							}

							const Cell& cell = field[static_cast<std::size_t>(iz * fieldW + ix)];
							const float slope = (std::max({ h00, h10, h01, h11 }) - std::min({ h00, h10, h01, h11 })) / fieldCell;
							const float x0 = fieldOrigin.x + static_cast<float>(ix) * fieldCell;
							const float z0 = fieldOrigin.y + static_cast<float>(iz) * fieldCell;
							int part = 0;

							if (slope > 0.75f)
							{
								part = 2;
							}
							else
							{
								const float patch = Fbm(x0, z0, 70.0f, 2, seed + 77u);

								switch (kind)
								{
								case Scenery::Alpine:
									part = top > snowLine + patch * 12.0f ? 1 : 0;
									break;
								case Scenery::Tropical:
									part = top < seaLevel + 2.5f ? 1 : 0;
									break;
								case Scenery::Harbor:
									part = cell.Distance > 52.0f ? 1 : 0;
									break;
								case Scenery::City:
								case Scenery::Eastern:
									part = cell.Distance - cell.HalfWidth > 70.0f && patch > 0.0f ? 1 : 0;
									break;
								case Scenery::Freeway:
									part = cell.Distance - cell.HalfWidth < 9.0f ? 1 : 0;
									break;
								default:
									part = patch > 0.15f ? 1 : 0;
									break;
								}
							}

							const float tile = ground.Tile;
							const auto vertex = [&](int vx, int vz)
							{
								const float x = fieldOrigin.x + static_cast<float>(vx) * fieldCell;
								const float z = fieldOrigin.y + static_cast<float>(vz) * fieldCell;
								return UvMesh::Vertex{ { x, heightAt(vx, vz), z }, normalAt(vx, vz), { x / tile, z / tile } };
							};
							// Counter-clockwise seen from above (+Y): (x0,z0) -> (x0,z1) -> (x1,z1) -> (x1,z0).
							parts[part].QuadSmooth(vertex(ix, iz), vertex(ix, iz + 1), vertex(ix + 1, iz + 1), vertex(ix + 1, iz));
						}
					}

					for (int i = 0; i < 3; ++i)
					{
						addUv("terrain", parts[i], groundMaterials[i], false);
					}
				}
			}

			// The sea.
			if (hasSea)
			{
				UvMesh sea;
				const glm::vec2 lo = fieldOrigin - glm::vec2(1500.0f);
				const glm::vec2 hi = fieldOrigin + glm::vec2(static_cast<float>(fieldW), static_cast<float>(fieldH)) * fieldCell + glm::vec2(1500.0f);
				const int tiles = 8;

				for (int a = 0; a < tiles; ++a)
				{
					for (int b = 0; b < tiles; ++b)
					{
						const float x0 = glm::mix(lo.x, hi.x, static_cast<float>(a) / tiles);
						const float x1 = glm::mix(lo.x, hi.x, static_cast<float>(a + 1) / tiles);
						const float z0 = glm::mix(lo.y, hi.y, static_cast<float>(b) / tiles);
						const float z1 = glm::mix(lo.y, hi.y, static_cast<float>(b + 1) / tiles);
						sea.Quad({ x0, seaLevel, z0 }, { x0, seaLevel, z1 }, { x1, seaLevel, z1 }, { x1, seaLevel, z0 }, { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 0 });
					}
				}

				addUv("sea", sea, waterMaterial, false);
			}
		}

		// --- Props ---------------------------------------------------------------------------
		PropSink sink;
		sink.Flat = [&](const glm::vec3& p) -> FlatMesh& { return chunk(p).Flat; };
		sink.Facade = [&](const glm::vec3& p) -> UvMesh& { return chunk(p).Facade; };
		sink.Rock = [&](const glm::vec3& p) -> UvMesh& { return chunk(p).Rock; };
		sink.Light = addLight;
		sink.Ground = [this](float x, float z)
		{
			return GroundHeight(x, z);
		};
		sink.Clear = [&](const glm::vec3& p, float radius)
		{
			float hw = 0.0f;
			const float d = t.DistanceToRoad(p, &hw);

			if (d >= 1e5f)
			{
				const Cell& cell = CellAt(p.x, p.z);
				return cell.Distance - cell.HalfWidth > radius + 3.0f;
			}

			if (hasSea && GroundHeight(p.x, p.z) < seaLevel + 0.3f)
			{
				return false;
			}

			return d - hw > radius + 3.0f;
		};

		if (visuals)
		{
			const PropCounts counts = ScatterProps(t, sink, seed * 7u + 1u);
			stats.Props = counts.Props;
			const glm::vec2 centre = fieldOrigin + glm::vec2(static_cast<float>(fieldW), static_cast<float>(fieldH)) * fieldCell * 0.5f;
			BuildBackdrop(t, sink, centre, std::max(fieldW, fieldH) * fieldCell * 0.55f);

			for (auto& [key, geometry] : chunks)
			{
				addFlat("props", geometry.Flat, true);
				addUv("facade", geometry.Facade, facadeMaterial, true);
				addUv("rock", geometry.Rock, rockMaterial, true);
			}
		}

		stats.Lights = lights;

		// --- Safety floor and the weather field ------------------------------------------------
		{
			float lowest = 1e9f;

			for (const float h : heights)
			{
				lowest = std::min(lowest, h);
			}

			const glm::vec2 size = glm::vec2(static_cast<float>(fieldW), static_cast<float>(fieldH)) * fieldCell;
			staticBox(glm::vec3(fieldOrigin.x + size.x * 0.5f, lowest - 30.0f, fieldOrigin.y + size.y * 0.5f), { size.x * 0.5f + 500.0f, 2.0f, size.y * 0.5f + 500.0f },
				glm::quat(1, 0, 0, 0), RaceLayers::Floor, RaceTags::Floor, physicsMaterial);
		}

		occlusionSize = 256;
		occlusionCell = std::max(fieldW, fieldH) * fieldCell / static_cast<float>(occlusionSize);
		occlusionOrigin = fieldOrigin;
		occlusion.assign(static_cast<std::size_t>(occlusionSize * occlusionSize), -1e9f);

		for (int iz = 0; iz < occlusionSize; ++iz)
		{
			for (int ix = 0; ix < occlusionSize; ++ix)
			{
				const float x = occlusionOrigin.x + (static_cast<float>(ix) + 0.5f) * occlusionCell;
				const float z = occlusionOrigin.y + (static_cast<float>(iz) + 0.5f) * occlusionCell;
				const Cell& cell = CellAt(x, z);
				float h = GroundHeight(x, z);

				if (cell.Distance < cell.HalfWidth + 1.0f)
				{
					h = cell.RoadHeight + (cell.Cover > 0.5f ? TunnelHeight + 0.5f : 0.0f);
				}

				if (hasSea)
				{
					h = std::max(h, seaLevel);
				}

				occlusion[static_cast<std::size_t>(iz * occlusionSize + ix)] = h;
			}
		}
	}

	void TrackScenery::Destroy(Engine::Scene& scene)
	{
		auto& registry = scene.GetRegistry();

		for (const entt::entity entity : entities)
		{
			if (registry.valid(entity))
			{
				scene.DestroyEntity(entity);
			}
		}

		entities.clear();

		if (auto* world = scene.GetPhysicsWorld())
		{
			for (const auto body : bodies)
			{
				world->DestroyBody(body);
			}

			for (const auto shape : shapes)
			{
				world->DestroyShape(shape);
			}

			if (physicsMaterial)
			{
				world->DestroyMaterial(physicsMaterial);
			}

			if (wallMaterial)
			{
				world->DestroyMaterial(wallMaterial);
			}
		}

		bodies.clear();
		shapes.clear();
		physicsMaterial = {};
		wallMaterial = {};
		field.clear();
		heights.clear();
		track = nullptr;
	}

} // namespace Game::Racing
