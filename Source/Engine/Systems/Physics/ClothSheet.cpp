#include "Engine/Systems/Physics/ClothSheet.h"

#include <algorithm>
#include <cmath>
#include <queue>
#include <stdexcept>
#include <utility>

namespace Engine
{

	namespace
	{

		constexpr std::uint32_t None = UINT32_MAX;

		bool Finite(const glm::vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

		glm::vec3 Unit(const glm::vec3& v, const glm::vec3& otherwise)
		{
			const float length = glm::length(v);
			return length > 1.0e-7f ? v / length : otherwise;
		}

		// Of the segment a..b, the point nearest p, as a share of the way.
		float Nearest(const glm::vec3& a, const glm::vec3& b, const glm::vec3& p)
		{
			const glm::vec3 along = b - a;
			const float square = glm::dot(along, along);
			return square > 1.0e-12f ? std::clamp(glm::dot(p - a, along) / square, 0.0f, 1.0f) : 0.0f;
		}

	} // namespace

	ClothSheetDesc ClothSheet::MakeGrid(
		int columns, int rows, const std::function<glm::vec3(int column, int row)>& point, bool diagonals, float particleMass)
	{
		if (columns < 2 || rows < 2 || !point)
		{
			throw std::invalid_argument("A cloth grid needs two columns and two rows");
		}

		ClothSheetDesc desc;
		desc.ParticleMass = particleMass;

		for (int row = 0; row < rows; ++row)
		{
			for (int column = 0; column < columns; ++column)
			{
				desc.Points.push_back(point(column, row));
			}
		}

		const auto link = [&](int c0, int r0, int c1, int r1, float stiffness)
		{
			const auto a = static_cast<std::uint32_t>(r0 * columns + c0);
			const auto b = static_cast<std::uint32_t>(r1 * columns + c1);
			desc.Links.push_back({ a, b, glm::length(desc.Points[a] - desc.Points[b]), stiffness, diagonals ? stiffness : 0.0f });
		};

		for (int row = 0; row < rows; ++row)
		{
			for (int column = 0; column < columns; ++column)
			{
				if (column + 1 < columns)
				{
					link(column, row, column + 1, row, 1.0f);
				}

				if (row + 1 < rows)
				{
					link(column, row, column, row + 1, 1.0f);
				}

				if (diagonals && column + 1 < columns && row + 1 < rows)
				{
					link(column, row, column + 1, row + 1, 0.4f);
					link(column + 1, row, column, row + 1, 0.4f);
				}
			}
		}

		return desc;
	}

	ClothSheet::ClothSheet(ClothSheetDesc desc) : positions(std::move(desc.Points)), inverseMasses(std::move(desc.InverseMasses)), links(std::move(desc.Links))
	{
		const auto count = positions.size();

		if (!(desc.ParticleMass > 0.0f) || !std::isfinite(desc.ParticleMass))
		{
			throw std::invalid_argument("A cloth particle needs a mass");
		}

		if (inverseMasses.empty())
		{
			inverseMasses.assign(count, 1.0f / desc.ParticleMass);
		}

		if (inverseMasses.size() != count || std::any_of(inverseMasses.begin(), inverseMasses.end(), [](float w) { return !std::isfinite(w) || w < 0.0f; }) ||
			!std::all_of(positions.begin(), positions.end(), Finite))
		{
			throw std::invalid_argument("A cloth needs a finite point and an inverse mass per particle");
		}

		for (const auto& link : links)
		{
			if (link.A >= count || link.B >= count || link.A == link.B || !std::isfinite(link.Length) || link.Length < 0.0f)
			{
				throw std::invalid_argument("A cloth link names a missing particle or has no length");
			}
		}

		rest = before = checkpoint = positions;
		velocities.assign(count, glm::vec3(0.0f));
		air.assign(count, glm::vec3(0.0f));
		touching.assign(count, 0);
		freeMasses = inverseMasses;

		for (auto& mass : freeMasses)
		{
			mass = mass > 0.0f ? mass : 1.0f / desc.ParticleMass;
		}

		FindReach();
		FindBounds();
	}

	void ClothSheet::FindReach()
	{
		// Dijkstra from every pin at once.
		const auto count = positions.size();
		std::vector<std::vector<std::pair<std::uint32_t, float>>> next(count);

		for (const auto& link : links)
		{
			next[link.A].push_back({ link.B, link.Length });
			next[link.B].push_back({ link.A, link.Length });
		}

		reachPins.assign(count, None);
		reachLengths.assign(count, 0.0f);
		using Entry = std::pair<float, std::uint32_t>;
		std::priority_queue<Entry, std::vector<Entry>, std::greater<>> open;
		std::vector<float> best(count, INFINITY);

		for (std::uint32_t i = 0; i < count; ++i)
		{
			if (inverseMasses[i] == 0.0f)
			{
				best[i] = 0.0f;
				reachPins[i] = i;
				open.push({ 0.0f, i });
			}
		}

		while (!open.empty())
		{
			const auto [length, particle] = open.top();
			open.pop();

			if (length > best[particle])
			{
				continue;
			}

			for (const auto& [other, step] : next[particle])
			{
				if (length + step < best[other])
				{
					best[other] = length + step;
					reachPins[other] = reachPins[particle];
					open.push({ best[other], other });
				}
			}
		}

		for (std::uint32_t i = 0; i < count; ++i)
		{
			reachLengths[i] = reachPins[i] == None ? 0.0f : best[i];
		}

		reachDirty = false;
	}

	void ClothSheet::FindBounds()
	{
		low = glm::vec3(INFINITY);
		high = glm::vec3(-INFINITY);

		for (const auto& p : positions)
		{
			low = glm::min(low, p);
			high = glm::max(high, p);
		}
	}

	bool ClothSheet::Touched(const ClothColliders& colliders, float dt) const
	{
		constexpr float Still = 0.02f; // m/s: what lies in the net does not keep it awake.
		const auto meets = [&](const glm::vec3& a, const glm::vec3& b, float radius)
		{
			const glm::vec3 from = glm::min(a, b) - radius;
			const glm::vec3 to = glm::max(a, b) + radius;
			return glm::all(glm::lessThanEqual(from, high)) && glm::all(glm::greaterThanEqual(to, low));
		};

		for (const auto& sphere : colliders.Spheres)
		{
			if (glm::length(sphere.Velocity) > Still && meets(sphere.Position, sphere.Position + sphere.Velocity * dt, sphere.Radius + 0.02f))
			{
				return true;
			}
		}

		for (const auto& capsule : colliders.Capsules)
		{
			if (std::max(glm::length(capsule.VelocityA), glm::length(capsule.VelocityB)) > Still &&
				(meets(capsule.A, capsule.B, capsule.Radius + 0.02f) ||
					meets(capsule.A + capsule.VelocityA * dt, capsule.B + capsule.VelocityB * dt, capsule.Radius + 0.02f)))
			{
				return true;
			}
		}

		return false;
	}

	bool ClothSheet::Update(float dt, const ClothColliders& colliders)
	{
		for (auto& sphere : colliders.Spheres)
		{
			sphere.Impulse = glm::vec3(0.0f);
			sphere.Contacts = 0;
		}

		if (!(dt > 0.0f) || !std::isfinite(dt) || positions.empty())
		{
			return false;
		}

		if (Wind)
		{
			for (std::size_t i = 0; i < positions.size(); ++i)
			{
				const glm::vec3 now = inverseMasses[i] > 0.0f ? Wind(positions[i]) : glm::vec3(0.0f);
				// A sleeper wakes for a change in the wind it would feel, not for its presence.
				awake = awake || glm::length(now - air[i]) * Settings.AirDrag > 0.35f;

				if (awake)
				{
					air[i] = now;
				}
			}
		}

		if (!awake && !Touched(colliders, dt))
		{
			for (auto& sphere : colliders.Spheres)
			{
				sphere.Position += sphere.Velocity * dt;
			}

			return false;
		}

		if (!awake)
		{
			Wake();
		}

		if (reachDirty)
		{
			FindReach();
		}

		moving.resize(colliders.Spheres.size());

		for (std::size_t i = 0; i < moving.size(); ++i)
		{
			moving[i] = { colliders.Spheres[i].Position, colliders.Spheres[i].Position,
				colliders.Spheres[i].Mass > 0.0f ? 1.0f / colliders.Spheres[i].Mass : 0.0f };
		}

		float wanted = dt / std::max(Settings.Step, 1.0e-4f);

		for (const auto& sphere : colliders.Spheres)
		{
			if (Touched({ colliders.Spheres.subspan(std::size_t(&sphere - colliders.Spheres.data()), 1), {}, {}, {} }, dt))
			{
				// It goes less than its radius at a time, so the cloth keeps up with it.
				wanted = std::max(wanted, glm::length(sphere.Velocity) * dt / (0.75f * std::max(sphere.Radius, 0.01f)));
			}
		}

		const int steps = std::clamp(static_cast<int>(std::ceil(wanted - 1.0e-3f)), 1, std::max(Settings.MaxSteps, 1));
		const float h = dt / float(steps);

		for (int step = 0; step < steps; ++step)
		{
			Substep(h, colliders, h * float(step));
		}

		for (std::size_t i = 0; i < moving.size(); ++i)
		{
			colliders.Spheres[i].Position = moving[i].To;
		}

		FindBounds();
		++revision;
		checkpointAge += dt;

		if (checkpointAge >= Settings.SleepTime)
		{
			float farthest = 0.0f;

			for (std::size_t i = 0; i < positions.size(); ++i)
			{
				farthest = std::max(farthest, glm::length(positions[i] - checkpoint[i]));
			}

			checkpoint = positions;
			checkpointAge = 0.0f;

			if (farthest < Settings.SleepDistance && !Touched(colliders, dt))
			{
				awake = false;
				std::fill(velocities.begin(), velocities.end(), glm::vec3(0.0f));
			}
		}

		return true;
	}

	void ClothSheet::Substep(float h, const ClothColliders& colliders, float startTime)
	{
		const float drag = 1.0f - std::exp(-Settings.AirDrag * h);
		const auto count = positions.size();

		for (std::size_t i = 0; i < count; ++i)
		{
			before[i] = positions[i];
			touching[i] = 0;

			if (inverseMasses[i] == 0.0f)
			{
				continue;
			}

			velocities[i] += Settings.Gravity * h;
			velocities[i] += (air[i] - velocities[i]) * drag;
			positions[i] += velocities[i] * h;
		}

		for (std::size_t i = 0; i < moving.size(); ++i)
		{
			moving[i].From = moving[i].To;
			moving[i].To += colliders.Spheres[i].Velocity * h;
		}

		FindSphereContacts(colliders.Spheres);

		for (int iteration = 0; iteration < Settings.Iterations; ++iteration)
		{
			SolveLinks((iteration & 1) != 0);
			SolveReach();
			SolveSolids(colliders, startTime + h);
			SolveSpheres(colliders.Spheres, h, iteration + 1 == Settings.Iterations);
		}

		const float keep = std::exp(-Settings.Damping * h);
		const float grip = 1.0f - Settings.Friction;

		for (std::size_t i = 0; i < count; ++i)
		{
			if (inverseMasses[i] == 0.0f)
			{
				velocities[i] = glm::vec3(0.0f);
				continue;
			}

			glm::vec3 velocity = (positions[i] - before[i]) / h * keep;

			if (touching[i])
			{
				velocity *= grip;
			}

			const float speed = glm::length(velocity);

			if (!(speed <= Settings.MaxSpeed))
			{
				velocity = std::isfinite(speed) ? velocity * (Settings.MaxSpeed / speed) : glm::vec3(0.0f);
			}

			velocities[i] = velocity;
		}
	}

	void ClothSheet::FindSphereContacts(std::span<const ClothSphere> spheres)
	{
		contacts.clear();

		for (std::uint32_t s = 0; s < spheres.size(); ++s)
		{
			const auto& path = moving[s];
			const float radius = spheres[s].Radius;
			// Around the path, with room for what the cloth itself moves in a substep.
			const glm::vec3 from = glm::min(path.From, path.To) - (radius + 0.3f);
			const glm::vec3 to = glm::max(path.From, path.To) + (radius + 0.3f);

			if (glm::any(glm::greaterThan(low, to)) || glm::any(glm::lessThan(high, from)))
			{
				continue;
			}


			const glm::vec3 side = spheres[s].Side;
			const glm::vec3 inside = side != glm::vec3(0.0f) ? side : -Unit(spheres[s].Velocity, { 0.0f, -1.0f, 0.0f });
			const auto test = [&](std::uint32_t first, std::uint32_t second)
			{
				const glm::vec3 now = 0.5f * (positions[first] + positions[second]);

				if (inverseMasses[first] + inverseMasses[second] == 0.0f || glm::any(glm::lessThan(now, from)) || glm::any(glm::greaterThan(now, to)))
				{
					return;
				}

				// The point's way as the sphere sees it.
				const glm::vec3 a = 0.5f * (before[first] + before[second]) - path.From;
				const glm::vec3 way = now - path.To - a;
				const float start = glm::length(a);

				// What lies on it or close by counts too: the links may pull it in after this look.
				if (start <= radius * 1.3f + 0.01f)
				{
					const glm::vec3 normal = Unit(a, inside);

					if (glm::dot(normal, side) >= 0.0f)
					{
						contacts.push_back({ first, second, s, normal, normal * radius });
					}

					return;
				}

				const float qa = glm::dot(way, way);
				const float qb = glm::dot(a, way);
				const float qc = start * start - radius * radius;
				const float root = qb * qb - qa * qc;

				if (qa < 1.0e-14f || qb >= 0.0f || root < 0.0f)
				{
					return; // Going away, or past it.
				}

				const float t = (-qb - std::sqrt(root)) / qa;

				if (t <= 1.0f)
				{
					const glm::vec3 met = a + way * std::max(t, 0.0f);

					if (glm::dot(met, side) >= 0.0f)
					{
						contacts.push_back({ first, second, s, Unit(met, { 0.0f, 1.0f, 0.0f }), met });
					}
				}
			};

			for (std::uint32_t i = 0; i < positions.size(); ++i)
			{
				test(i, i);
			}

			for (const auto& link : links)
			{
				test(link.A, link.B);
			}
		}
	}

	void ClothSheet::SolveLinks(bool backwards)
	{
		const auto solve = [&](const ClothLink& link)
		{
			const float wa = inverseMasses[link.A];
			const float wb = inverseMasses[link.B];
			const float w = wa + wb;

			if (w == 0.0f)
			{
				return;
			}

			const glm::vec3 way = positions[link.B] - positions[link.A];
			const float length = std::sqrt(glm::dot(way, way));
			const float over = length - link.Length;
			const float stiffness = over > 0.0f ? link.Stretch : link.Compress;

			if (stiffness == 0.0f || length < 1.0e-7f)
			{
				return;
			}

			const glm::vec3 fix = way * (over / length * stiffness / w);
			positions[link.A] += fix * wa;
			positions[link.B] -= fix * wb;
		};

		// Both ways in turn: a pull travels the whole sheet either way in one pass.
		if (backwards)
		{
			for (auto link = links.rbegin(); link != links.rend(); ++link)
			{
				solve(*link);
			}
		}
		else
		{
			for (const auto& link : links)
			{
				solve(link);
			}
		}
	}

	void ClothSheet::SolveReach()
	{
		if (Settings.Reach <= 0.0f)
		{
			return;
		}

		for (std::size_t i = 0; i < positions.size(); ++i)
		{
			if (inverseMasses[i] == 0.0f || reachPins[i] == None)
			{
				continue;
			}

			const glm::vec3& pin = positions[reachPins[i]];
			const glm::vec3 way = positions[i] - pin;
			const float square = glm::dot(way, way);
			const float limit = reachLengths[i] * Settings.Reach;

			if (square > limit * limit)
			{
				positions[i] = pin + way * (limit / std::sqrt(square));
			}
		}
	}

	void ClothSheet::SolveSpheres(std::span<ClothSphere> spheres, float h, bool last)
	{
		const auto fix = [&](const Contact& contact)
		{
			// Where the point has to go to be out of the sphere, on the side it came from.
			const glm::vec3 d = 0.5f * (positions[contact.A] + positions[contact.B]) - moving[contact.Sphere].To;
			const float distance = glm::length(d);
			const float radius = spheres[contact.Sphere].Radius;

			if (glm::dot(d, contact.Normal) <= 0.0f)
			{
				return contact.Normal * radius - d;
			}

			return distance < radius ? d * (radius / std::max(distance, 1.0e-7f) - 1.0f) : glm::vec3(0.0f);
		};

		for (const auto& contact : contacts)
		{
			auto& sphere = spheres[contact.Sphere];
			auto& body = moving[contact.Sphere];
			glm::vec3 out = fix(contact);

			if (out == glm::vec3(0.0f))
			{
				continue;
			}

			// Pressed on: back to where it was held, as far as the grip goes, along the surface.
			const glm::vec3 now = 0.5f * (positions[contact.A] + positions[contact.B]) - body.To + out;
			const glm::vec3 slid = contact.Hold - now;
			out += (slid - contact.Normal * glm::dot(slid, contact.Normal)) * sphere.Grip;

			// The middle of a link moves by half of what each end does.
			const float wa = inverseMasses[contact.A];
			const float wb = inverseMasses[contact.B];
			const float w = contact.A == contact.B ? wa : 0.25f * (wa + wb);
			const float share = w / (w + body.InverseMass);

			if (contact.A == contact.B)
			{
				positions[contact.A] += out * share;
			}
			else
			{
				positions[contact.A] += out * (0.5f * share * wa / w);
				positions[contact.B] += out * (0.5f * share * wb / w);
			}

			touching[contact.A] = touching[contact.B] = 1;
			++sphere.Contacts;

			if (body.InverseMass > 0.0f)
			{
				const glm::vec3 back = out * (share - 1.0f);
				body.To += back;
				sphere.Velocity += back / h;
				sphere.Impulse += back / h * sphere.Mass;
			}
			else
			{
				sphere.Impulse -= out / (h * w);
			}
		}

		if (!last || std::none_of(moving.begin(), moving.end(), [](const Moving& body) { return body.InverseMass > 0.0f; }) || contacts.empty())
		{
			return;
		}

		// What the links and pins do not give way for, a sphere with a mass has to: they have
		// the last word (or the strings would part and let it through), then it backs off.
		SolveLinks(false);
		SolveLinks(true);
		SolveReach();

		for (const auto& contact : contacts)
		{
			auto& sphere = spheres[contact.Sphere];
			auto& body = moving[contact.Sphere];

			if (body.InverseMass == 0.0f)
			{
				continue;
			}

			const glm::vec3 back = -fix(contact);

			if (back != glm::vec3(0.0f))
			{
				body.To += back;
				sphere.Velocity += back / h;
				sphere.Impulse += back / h * sphere.Mass;
			}
		}
	}

	void ClothSheet::SolveSolids(const ClothColliders& colliders, float time)
	{
		for (const auto& capsule : colliders.Capsules)
		{
			const glm::vec3 a = capsule.A + capsule.VelocityA * time;
			const glm::vec3 b = capsule.B + capsule.VelocityB * time;
			const glm::vec3 from = glm::min(a, b) - capsule.Radius;
			const glm::vec3 to = glm::max(a, b) + capsule.Radius;

			for (std::size_t i = 0; i < positions.size(); ++i)
			{
				auto& p = positions[i];

				if (inverseMasses[i] == 0.0f || glm::any(glm::lessThan(p, from)) || glm::any(glm::greaterThan(p, to)))
				{
					continue;
				}

				const glm::vec3 d = p - glm::mix(a, b, Nearest(a, b, p));
				const float distance = glm::length(d);

				if (distance < capsule.Radius)
				{
					p += Unit(d, { 0.0f, 1.0f, 0.0f }) * (capsule.Radius - distance);
					touching[i] = 1;
				}
			}
		}

		for (const auto& plane : colliders.Planes)
		{
			for (std::size_t i = 0; i < positions.size(); ++i)
			{
				const float depth = plane.Distance - glm::dot(plane.Normal, positions[i]);

				if (depth > 0.0f && inverseMasses[i] > 0.0f)
				{
					positions[i] += plane.Normal * depth;
					touching[i] = 1;
				}
			}
		}

		for (const auto& box : colliders.Boxes)
		{
			const glm::quat inverse = glm::conjugate(box.Rotation);

			for (std::size_t i = 0; i < positions.size(); ++i)
			{
				if (inverseMasses[i] == 0.0f)
				{
					continue;
				}

				glm::vec3 local = inverse * (positions[i] - box.Center);
				const glm::vec3 room = box.HalfExtents - glm::abs(local);

				if (room.x <= 0.0f || room.y <= 0.0f || room.z <= 0.0f)
				{
					continue;
				}

				// Out by the nearest face.
				const int axis = room.x <= room.y && room.x <= room.z ? 0 : (room.y <= room.z ? 1 : 2);
				local[axis] = local[axis] < 0.0f ? -box.HalfExtents[axis] : box.HalfExtents[axis];
				positions[i] = box.Center + box.Rotation * local;
				touching[i] = 1;
			}
		}
	}

	void ClothSheet::SetPosition(std::uint32_t particle, const glm::vec3& position)
	{
		if (particle < positions.size() && Finite(position) && positions[particle] != position)
		{
			positions[particle] = before[particle] = position;
			velocities[particle] = glm::vec3(0.0f);
			Wake();
		}
	}

	void ClothSheet::SetPinned(std::uint32_t particle, bool pinned)
	{
		if (particle < positions.size() && IsPinned(particle) != pinned)
		{
			inverseMasses[particle] = pinned ? 0.0f : freeMasses[particle];
			reachDirty = true;
			Wake();
		}
	}

	void ClothSheet::Push(std::uint32_t particle, const glm::vec3& impulse)
	{
		if (particle < positions.size() && Finite(impulse))
		{
			velocities[particle] += impulse * inverseMasses[particle];
			Wake();
		}
	}

	void ClothSheet::Wake()
	{
		awake = true;
		checkpoint = positions;
		checkpointAge = 0.0f;
	}

	void ClothSheet::Reset()
	{
		positions = before = rest;
		std::fill(velocities.begin(), velocities.end(), glm::vec3(0.0f));
		FindBounds();
		++revision;
		Wake();
	}

	void ClothSheet::KeepAsRest()
	{
		rest = positions;
		std::fill(velocities.begin(), velocities.end(), glm::vec3(0.0f));
	}

	float ClothSheet::GetMaxStretch() const
	{
		float most = 0.0f;

		for (const auto& link : links)
		{
			if (link.Length > 0.0f)
			{
				most = std::max(most, glm::length(positions[link.A] - positions[link.B]) / link.Length);
			}
		}

		return most;
	}

} // namespace Engine
