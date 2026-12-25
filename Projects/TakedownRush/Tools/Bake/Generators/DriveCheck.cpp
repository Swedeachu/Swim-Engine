#include "Tools/Bake/Generators/DriveCheck.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <unordered_map>

namespace TakedownRush
{

	namespace
	{

		constexpr float CellSize = 16.0f;

		// A quad seen from above, with the height of its surface.
		struct Patch
		{
			std::array<glm::vec3, 4> Corner; // Round the edge.
			float Low = 0.0f;				 // Walls: from here...
			float High = 0.0f;				 // ...to here.
			int Road = 0;
			bool Wall = false;
		};

		bool InTriangle(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, float x, float z, float* y)
		{
			const float d = (b.z - c.z) * (a.x - c.x) + (c.x - b.x) * (a.z - c.z);

			if (std::abs(d) < 1e-6f)
			{
				return false;
			}

			const float u = ((b.z - c.z) * (x - c.x) + (c.x - b.x) * (z - c.z)) / d;
			const float v = ((c.z - a.z) * (x - c.x) + (a.x - c.x) * (z - c.z)) / d;
			const float w = 1.0f - u - v;

			if (u < -1e-3f || v < -1e-3f || w < -1e-3f)
			{
				return false;
			}

			*y = u * a.y + v * b.y + w * c.y;
			return true;
		}

		bool Over(const Patch& patch, float x, float z, float* y)
		{
			return InTriangle(patch.Corner[0], patch.Corner[1], patch.Corner[2], x, z, y) || InTriangle(patch.Corner[0], patch.Corner[2], patch.Corner[3], x, z, y);
		}

	} // namespace

	void CheckDriving(const Track& track, const std::vector<DriveShape>& shapes, std::vector<std::string>& faults)
	{
		std::vector<Patch> patches;
		std::unordered_map<std::int64_t, std::vector<std::uint32_t>> cells;
		const auto cellOf = [](int x, int z) { return static_cast<std::int64_t>(x + 100000) * 1000003 + (z + 100000); };

		for (const DriveShape& shape : shapes)
		{
			if (shape.Points.size() != 8)
			{
				continue;
			}

			const auto& p = shape.Points;
			Patch patch;
			patch.Road = shape.Road;
			patch.Wall = shape.Wall;
			patch.Corner = shape.Wall ? std::array<glm::vec3, 4>{ p[0], p[2], p[6], p[4] } : std::array<glm::vec3, 4>{ p[0], p[2], p[6], p[4] };
			patch.Low = std::min(p[0].y, p[4].y);
			patch.High = shape.Wall ? std::max(p[1].y, p[5].y) : 0.0f;
			glm::vec2 low(1e9f);
			glm::vec2 high(-1e9f);

			for (const glm::vec3& c : patch.Corner)
			{
				low = glm::min(low, glm::vec2(c.x, c.z));
				high = glm::max(high, glm::vec2(c.x, c.z));
			}

			for (int x = static_cast<int>(std::floor(low.x / CellSize)); x <= static_cast<int>(std::floor(high.x / CellSize)); ++x)
			{
				for (int z = static_cast<int>(std::floor(low.y / CellSize)); z <= static_cast<int>(std::floor(high.y / CellSize)); ++z)
				{
					cells[cellOf(x, z)].push_back(static_cast<std::uint32_t>(patches.size()));
				}
			}

			patches.push_back(patch);
		}

		enum Fault
		{
			Hole,
			Step,
			Barrier,
			Low,
			FaultCount,
		};
		static constexpr const char* names[] = { "nothing solid under the lanes", "a step in the surface", "a barrier across the lanes", "another road too low overhead" };

		for (int p = 0; p < track.GetPathCount(); ++p)
		{
			const TrackPath& path = track.GetPath(p);
			// Where each kind of fault began, and the last place it was seen: one line for a stretch.
			std::array<float, FaultCount> from;
			std::array<float, FaultCount> to;
			std::array<float, FaultCount> worst{};
			std::array<float, FaultCount> across{};
			from.fill(-1.0f);
			to.fill(-1.0f);
			const auto tell = [&](int kind)
			{
				if (from[kind] < 0.0f)
				{
					return;
				}

				const glm::vec3 at = track.Sample(p, from[kind]).Position;
				char text[256];
				char where[64];

				if (p == 0)
				{
					std::snprintf(where, sizeof(where), "at corner %.2f", track.CornerAt(from[kind]));
				}
				else
				{
					std::snprintf(where, sizeof(where), "on shortcut %d, %.0f m in", p, from[kind]);
				}

				std::snprintf(text, sizeof(text), "%s %s for %.0f m (%.1f m across, %.2f m) at %.0f, %.0f", names[kind], where, to[kind] - from[kind] + 1.0f, across[kind], worst[kind], at.x, at.z);
				faults.push_back(text);
				from[kind] = -1.0f;
			};
			const auto fault = [&](int kind, float along, float lateral, float size)
			{
				if (from[kind] >= 0.0f && along - to[kind] > 6.0f)
				{
					tell(kind);
				}

				if (from[kind] < 0.0f)
				{
					from[kind] = along;
					worst[kind] = 0.0f;
				}

				to[kind] = along;

				if (std::abs(size) >= worst[kind])
				{
					worst[kind] = std::abs(size);
					across[kind] = lateral;
				}
			};
			std::vector<float> before;

			for (float along = p == 0 ? 0.0f : 1.0f; along < path.Length - 1.0f; along += 1.0f)
			{
				const TrackFrame frame = track.Sample(p, along);
				const int lanes = static_cast<int>(frame.HalfWidth - 1.0f);
				std::vector<float> now(static_cast<std::size_t>(lanes * 2 + 1), 1e9f);
				// (And its last sample: the road starts again somewhere in it.)
				const bool gap = ((frame.Flags | track.Sample(p, std::max(along - 3.0f, 0.0f)).Flags) & TrackGap) != 0;

				for (int lane = -lanes; lane <= lanes; ++lane)
				{
					const glm::vec3 at = frame.Position + frame.Right * static_cast<float>(lane);
					const auto found = cells.find(cellOf(static_cast<int>(std::floor(at.x / CellSize)), static_cast<int>(std::floor(at.z / CellSize))));
					float surface = -1e9f;
					float above = 1e9f;

					if (found != cells.end())
					{
						for (const std::uint32_t index : found->second)
						{
							const Patch& patch = patches[index];
							float y = 0.0f;

							if (!Over(patch, at.x, at.z, &y))
							{
								continue;
							}

							if (patch.Wall)
							{
								if (at.y + 1.0f > patch.Low && at.y + 0.3f < patch.High)
								{
									fault(Barrier, along, static_cast<float>(lane), 0.0f);
								}
							}
							else if (y < at.y + 0.6f)
							{
								surface = std::max(surface, y);
							}
							else
							{
								above = std::min(above, y);
							}
						}
					}

					if (above < at.y + 5.6f)
					{
						fault(Low, along, static_cast<float>(lane), above - at.y);
					}

					if (gap)
					{
						continue;
					}

					if (surface < at.y - 0.6f)
					{
						fault(Hole, along, static_cast<float>(lane), 0.0f);
						continue;
					}

					const auto slot = static_cast<std::size_t>(lane + lanes);
					now[slot] = surface;

					// Along the lane, and from the lane beside it: more than the slope of the road itself.
					if (before.size() == now.size() && before[slot] < 1e8f)
					{
						const float step = surface - before[slot] - (at.y - track.Sample(p, along - 1.0f).Position.y - track.Sample(p, along - 1.0f).Right.y * static_cast<float>(lane));

						if (std::abs(step) > 0.16f)
						{
							fault(Step, along, static_cast<float>(lane), step);
						}
					}

					if (slot > 0 && now[slot - 1] < 1e8f && std::abs(surface - now[slot - 1] - frame.Right.y) > 0.16f)
					{
						fault(Step, along, static_cast<float>(lane), surface - now[slot - 1] - frame.Right.y);
					}
				}

				before = std::move(now);
			}

			for (int kind = 0; kind < FaultCount; ++kind)
			{
				tell(kind);
			}
		}
	}

} // namespace TakedownRush
