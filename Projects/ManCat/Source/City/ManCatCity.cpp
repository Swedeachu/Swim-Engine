#include "City/ManCatCity.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace ManCat
{

	void FindRoofs(CityData& city)
	{
		city.OcclusionCell = 2.0f;
		city.OcclusionSize = 210;
		city.OcclusionOrigin = glm::vec2(-210.0f);
		city.Occlusion.assign(std::size_t(city.OcclusionSize) * city.OcclusionSize, -1.0e9f);

		for (const Box& box : city.Solids)
		{
			const int x0 = std::max(0, int((box.Min.x - city.OcclusionOrigin.x) / city.OcclusionCell));
			const int x1 = std::min(int(city.OcclusionSize) - 1, int((box.Max.x - city.OcclusionOrigin.x) / city.OcclusionCell));
			const int z0 = std::max(0, int((box.Min.z - city.OcclusionOrigin.y) / city.OcclusionCell));
			const int z1 = std::min(int(city.OcclusionSize) - 1, int((box.Max.z - city.OcclusionOrigin.y) / city.OcclusionCell));

			for (int z = z0; z <= z1; ++z)
			{
				for (int x = x0; x <= x1; ++x)
				{
					float& h = city.Occlusion[std::size_t(z) * city.OcclusionSize + std::size_t(x)];
					h = std::max(h, box.Max.y);
				}
			}
		}
	}

	float GroundAt(const CityData& city, float x, float z, float fromY, float step)
	{
		float best = -1000.0f;

		for (const Box& box : city.Solids)
		{
			if (x >= box.Min.x && x <= box.Max.x && z >= box.Min.z && z <= box.Max.z && box.Max.y <= fromY + step && box.Max.y > best)
			{
				best = box.Max.y;
			}
		}

		return best;
	}

	bool PushOut(const CityData& city, glm::vec3& feet, float radius, float height, glm::vec3* wallNormal)
	{
		bool touched = false;

		for (const Box& box : city.Solids)
		{
			// Only what stands in the way: not the floor under the feet (or a step up), not overhead.
			if (box.Max.y <= feet.y + 0.45f || box.Min.y >= feet.y + height)
			{
				continue;
			}

			const float cx = std::clamp(feet.x, box.Min.x, box.Max.x);
			const float cz = std::clamp(feet.z, box.Min.z, box.Max.z);
			glm::vec2 d(feet.x - cx, feet.z - cz);
			const float dist2 = glm::dot(d, d);

			if (dist2 >= radius * radius)
			{
				continue;
			}

			glm::vec2 normal;
			float push;

			if (dist2 > 1e-8f)
			{
				const float dist = std::sqrt(dist2);
				normal = d / dist;
				push = radius - dist;
			}
			else
			{
				// Inside: out through the nearest side.
				const float left = feet.x - box.Min.x;
				const float right = box.Max.x - feet.x;
				const float back = feet.z - box.Min.z;
				const float front = box.Max.z - feet.z;
				const float m = std::min({ left, right, back, front });
				normal = m == left ? glm::vec2(-1, 0) : m == right ? glm::vec2(1, 0) : m == back ? glm::vec2(0, -1) : glm::vec2(0, 1);
				push = m + radius;
			}

			feet.x += normal.x * push;
			feet.z += normal.y * push;
			touched = true;

			if (wallNormal)
			{
				*wallNormal = glm::vec3(normal.x, 0.0f, normal.y);
			}
		}

		return touched;
	}

	std::optional<LedgeHit> FindLedge(const CityData& city, const glm::vec3& eye, const glm::vec3& aim, const glm::vec3& from, float maxAngle, float maxDistance)
	{
		std::optional<LedgeHit> best;
		float bestScore = 1e9f;
		const float cosMax = std::cos(maxAngle);
		const glm::vec3 feet = from - glm::vec3(0.0f, 1.2f, 0.0f);

		// What the crosshair is actually on: the first building along the aim. Its own edge wins
		// over one behind it that only peeks out nearby.
		const Box* aimed = nullptr;
		float aimedAt = maxDistance + 40.0f;

		for (const Box& box : city.Solids)
		{
			if (box.Max.x - box.Min.x > 300.0f)
			{
				continue;
			}

			float tmin = 0.0f;
			float tmax = aimedAt;
			bool hit = true;

			for (int axis = 0; axis < 3 && hit; ++axis)
			{
				if (std::abs(aim[axis]) < 1e-6f)
				{
					hit = eye[axis] >= box.Min[axis] && eye[axis] <= box.Max[axis];
				}
				else
				{
					float t1 = (box.Min[axis] - eye[axis]) / aim[axis];
					float t2 = (box.Max[axis] - eye[axis]) / aim[axis];

					if (t1 > t2)
					{
						std::swap(t1, t2);
					}

					tmin = std::max(tmin, t1);
					tmax = std::min(tmax, t2);
					hit = tmin <= tmax;
				}
			}

			if (hit && tmin > 0.5f && tmin < aimedAt)
			{
				aimedAt = tmin;
				aimed = &box;
			}
		}

		for (const Box& box : city.Solids)
		{
			const glm::vec3 size = box.Max - box.Min;

			// Skip the ground and tiny props; anything worth standing on counts.
			if (size.x > 300.0f || box.Max.y < from.y - 1.0f || (size.x < 0.8f && size.z < 0.8f))
			{
				continue;
			}

			const glm::vec3 c = box.Centre();

			if (glm::length(glm::vec2(c.x - from.x, c.z - from.z)) > maxDistance + std::max(size.x, size.z))
			{
				continue;
			}

			// Where the aim crosses the top's plane, clamped onto the rim.
			const float y = box.Max.y;
			glm::vec3 onPlane;

			if (std::abs(aim.y) > 1e-3f && (y - eye.y) / aim.y > 0.0f)
			{
				onPlane = eye + aim * ((y - eye.y) / aim.y);
			}
			else
			{
				onPlane = eye + aim * glm::length(c - eye);
				onPlane.y = y;
			}

			glm::vec3 p(std::clamp(onPlane.x, box.Min.x, box.Max.x), y, std::clamp(onPlane.z, box.Min.z, box.Max.z));
			// Onto the nearest edge.
			const float dl = p.x - box.Min.x;
			const float dr = box.Max.x - p.x;
			const float db = p.z - box.Min.z;
			const float df = box.Max.z - p.z;
			const float m = std::min({ dl, dr, db, df });
			glm::vec3 outward;

			if (m == dl)
			{
				p.x = box.Min.x;
				outward = { -1, 0, 0 };
			}
			else if (m == dr)
			{
				p.x = box.Max.x;
				outward = { 1, 0, 0 };
			}
			else if (m == db)
			{
				p.z = box.Min.z;
				outward = { 0, 0, -1 };
			}
			else
			{
				p.z = box.Max.z;
				outward = { 0, 0, 1 };
			}

			const glm::vec3 to = p - eye;
			const float distance = glm::length(to);

			if (distance < 2.0f || glm::length(p - from) > maxDistance || glm::length(p - from) < 3.0f)
			{
				continue;
			}

			const float c0 = glm::dot(to / distance, aim);

			if (c0 < cosMax)
			{
				continue;
			}

			// Something standing on this top (a higher box over the same spot) hides it.
			bool covered = false;

			for (const Box& other : city.Solids)
			{
				if (&other != &box && other.Min.y <= y + 0.05f && other.Max.y > y + 0.3f && p.x > other.Min.x - 0.05f && p.x < other.Max.x + 0.05f &&
					p.z > other.Min.z - 0.05f && p.z < other.Max.z + 0.05f)
				{
					covered = true;
					break;
				}
			}

			if (covered)
			{
				continue;
			}

			const float angle = std::acos(std::clamp(c0, -1.0f, 1.0f));
			// Prefer what is near the crosshair, then what is higher; the building the crosshair
			// is on beats anything behind it, and an edge further away than that building is
			// only taken if nothing on it is offered.
			float score = angle - 0.002f * (y - from.y);

			if (aimed)
			{
				if (&box == aimed)
				{
					score -= 0.3f;
				}
				else if (distance > aimedAt + 1.5f)
				{
					score += 0.15f;
				}
			}

			if (!best || score < bestScore)
			{
				const glm::vec3 lip = p + outward * 0.3f + glm::vec3(0.0f, 0.3f, 0.0f);

				// Seen from the camera, seen from the hero, and a clear line for the pull itself
				// (low, middle and high on the body, to where he hangs under the lip): never a
				// ledge round the far side of a building, and never a pull through one.
				if (!LineOfSight(city, eye, lip) || !LineOfSight(city, from + glm::vec3(0.0f, 1.4f, 0.0f), lip))
				{
					continue;
				}

				const glm::vec3 arrive = p + outward * 0.45f - glm::vec3(0.0f, 1.25f, 0.0f);
				bool clear = true;

				for (const float h : { 0.35f, 0.95f, 1.6f })
				{
					if (!LineOfSight(city, feet + glm::vec3(0.0f, h, 0.0f), arrive + glm::vec3(0.0f, h, 0.0f)))
					{
						clear = false;
						break;
					}
				}

				if (!clear)
				{
					continue;
				}

				best = LedgeHit{ p, outward, angle, glm::length(p - from) };
				bestScore = score;
			}
		}

		return best;
	}

	bool LineOfSight(const CityData& city, const glm::vec3& from, const glm::vec3& to)
	{
		const glm::vec3 d = to - from;
		const float length = glm::length(d);

		if (length < 1e-4f)
		{
			return true;
		}

		const glm::vec3 dir = d / length;
		const float limit = std::max(length - 0.4f, 0.0f);

		for (const Box& box : city.Solids)
		{
			// Slab test.
			float tmin = 0.0f;
			float tmax = limit;
			bool hit = true;

			for (int axis = 0; axis < 3 && hit; ++axis)
			{
				if (std::abs(dir[axis]) < 1e-6f)
				{
					if (from[axis] < box.Min[axis] || from[axis] > box.Max[axis])
					{
						hit = false;
					}
				}
				else
				{
					float t1 = (box.Min[axis] - from[axis]) / dir[axis];
					float t2 = (box.Max[axis] - from[axis]) / dir[axis];

					if (t1 > t2)
					{
						std::swap(t1, t2);
					}

					tmin = std::max(tmin, t1);
					tmax = std::min(tmax, t2);
					hit = tmin <= tmax;
				}
			}

			if (hit)
			{
				return false;
			}
		}

		return true;
	}

} // namespace ManCat
