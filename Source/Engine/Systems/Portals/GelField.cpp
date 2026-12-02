#include "Engine/Systems/Portals/GelField.h"

#include "Engine/Math/VectorMath.h"
#include "Engine/Utility/RandomUtils.h"

#include <algorithm>
#include <cmath>

namespace Engine
{

	namespace
	{

		using Surfaces = GelSurfaces;

		constexpr std::size_t MaxBlobs = 270;
		constexpr std::size_t MaxDroplets = 80;
		constexpr float Gravity = 9.81f;
		constexpr float MaxSpeed = 32.0f;
		constexpr float MinExitSpeed = 4.3f; // Out of a portal.
		constexpr float CarryResponse = 14.0f; // It catches what falls through a stream at any speed.
		constexpr float CarryAging = 0.12f;	   // They last longer in one.
		constexpr float MaxAge = 9.0f;
		constexpr float DropletAge = 0.55f;
		constexpr float SplatRadius = 1.15f; // Of a blob of the usual size.
		constexpr float UsualRadius = 0.17f;
		constexpr float SplatAmount = 0.7f;
		constexpr int MaxCells = 512; // Along each side of a face.
		constexpr float CoveredShare = 0.92f;

		// How blobs wobble.
		constexpr float SwingRate = 14.0f; // Radians per second, at the usual size.
		constexpr float SwingDamping = 0.13f;
		constexpr float MostStretch = 0.55f;
		constexpr float PullStrength = 26.0f; // Per second squared.
		constexpr float PullDrag = 2.0f;

		// Longer along `direction` (a unit vector) and thinner across it.
		glm::mat3 StretchAlong(const glm::vec3& direction)
		{
			return glm::outerProduct(direction, direction) - glm::mat3(1.0f / 3.0f);
		}

		float SizeOf(const glm::mat3& m)
		{
			return std::sqrt(glm::dot(m[0], m[0]) + glm::dot(m[1], m[1]) + glm::dot(m[2], m[2]));
		}

	} // namespace

	void GelField::Clear()
	{
		sheets.clear();
		blobs.clear();
		droplets.clear();
	}

	// --- The coat ---

	std::uint32_t GelField::FaceOf(const PortalSystem::SurfaceDesc& desc, const glm::vec3& normal)
	{
		const glm::vec3 local = glm::conjugate(desc.Rotation) * normal;
		const glm::vec3 size = glm::abs(local);
		const std::uint32_t axis = size.x > size.y ? (size.x > size.z ? 0u : 2u) : (size.y > size.z ? 1u : 2u);
		return axis * 2u + (local[static_cast<int>(axis)] < 0.0f ? 1u : 0u);
	}

	GelField::Sheet GelField::MakeSheet(const PortalSystem::SurfaceDesc& desc, std::uint32_t face)
	{
		const int axis = static_cast<int>(face / 2u);
		const int right = (axis + 1) % 3;
		const int up = (axis + 2) % 3;
		const auto turned = [&](int which)
		{
			glm::vec3 direction(0.0f);
			direction[which] = 1.0f;
			return desc.Rotation * direction;
		};
		Sheet sheet;
		sheet.SurfaceCenter = desc.Center;
		sheet.SurfaceHalf = desc.HalfExtents;
		sheet.Normal = turned(axis) * (face % 2u == 0u ? 1.0f : -1.0f);
		sheet.Right = turned(right);
		sheet.Up = turned(up);
		sheet.Size = glm::vec2(desc.HalfExtents[right], desc.HalfExtents[up]) * 2.0f;
		sheet.Origin = desc.Center + sheet.Normal * desc.HalfExtents[axis] - sheet.Right * desc.HalfExtents[right] -
			sheet.Up * desc.HalfExtents[up];
		sheet.Cells = glm::clamp(glm::ivec2(glm::ceil(sheet.Size / Surfaces::CellSize)), glm::ivec2(1), glm::ivec2(MaxCells));
		sheet.First = sheet.Cells;
		sheet.Values.assign(std::size_t(sheet.Cells.x) * std::size_t(sheet.Cells.y), 0u);
		return sheet;
	}

	bool GelField::Matches(const Sheet& sheet, const PortalSystem::SurfaceDesc* desc)
	{
		return desc && desc->Center == sheet.SurfaceCenter && desc->HalfExtents == sheet.SurfaceHalf;
	}

	void GelField::Splat(const glm::vec3& position, GelKind kind, float radius, float amount)
	{
		if (kind == GelKind::None)
		{
			return;
		}

		const std::uint32_t count = portals.GetSurfaceCount();

		for (std::uint32_t surface = 0; surface < count; ++surface)
		{
			const auto* desc = portals.GetSurface(surface);

			if (!desc || !desc->Paintable)
			{
				continue;
			}

			const glm::vec3 local = glm::conjugate(desc->Rotation) * (position - desc->Center);
			const glm::vec3 outside = glm::abs(local) - desc->HalfExtents;

			if (glm::length(glm::max(outside, glm::vec3(0.0f))) > radius)
			{
				continue;
			}

			for (std::uint32_t face = 0; face < 6u; ++face)
			{
				const int axis = static_cast<int>(face / 2u);
				const float height = (face % 2u == 0u ? local[axis] : -local[axis]) - desc->HalfExtents[axis];

				// Only faces it is in front of.
				if (height < -0.03f || height >= radius)
				{
					continue;
				}

				const std::uint64_t key = (std::uint64_t(surface) << 3u) | face;
				auto found = sheets.find(key);

				if (found == sheets.end() || !Matches(found->second, desc))
				{
					found = sheets.insert_or_assign(key, MakeSheet(*desc, face)).first;
				}

				Sheet& sheet = found->second;
				const glm::vec3 offset = position - sheet.Origin;
				const glm::vec2 middle(glm::dot(offset, sheet.Right), glm::dot(offset, sheet.Up));
				const float reach = std::sqrt(radius * radius - height * height);
				const glm::ivec2 first =
					glm::max(glm::ivec2(glm::floor((middle - reach) / Surfaces::CellSize)), glm::ivec2(0));
				const glm::ivec2 last =
					glm::min(glm::ivec2(glm::floor((middle + reach) / Surfaces::CellSize)), sheet.Cells - 1);

				for (int y = first.y; y <= last.y; ++y)
				{
					for (int x = first.x; x <= last.x; ++x)
					{
						const glm::vec2 cell = (glm::vec2(x, y) + 0.5f) * Surfaces::CellSize;
						const float away = std::sqrt(glm::dot(cell - middle, cell - middle) + height * height) / radius;
						const int add = static_cast<int>(
							std::lround(amount * float(Surfaces::MaxAmount) * (1.0f - glm::smoothstep(0.45f, 1.0f, away))));

						if (add <= 0)
						{
							continue;
						}

						std::uint8_t& value = sheet.Values[std::size_t(y) * std::size_t(sheet.Cells.x) + std::size_t(x)];
						int has = value >> 2u;
						GelKind is = static_cast<GelKind>(value & 3u);

						if (is == kind || has == 0)
						{
							is = kind;
							has = std::min(has + add, int(Surfaces::MaxAmount));
						}
						else if (add * 2 >= has)
						{
							// What is left over, once the old one is worn off.
							has = std::max(add - has / 2, 1);
							is = kind;
						}
						else
						{
							has -= add * 2;
						}

						value = static_cast<std::uint8_t>((has << 2) | static_cast<int>(is));
						sheet.First = glm::min(sheet.First, glm::ivec2(x, y));
						sheet.Last = glm::max(sheet.Last, glm::ivec2(x, y));
					}
				}
			}
		}
	}

	const GelField::Sheet* GelField::FindSheet(std::uint32_t surface, const glm::vec3& normal) const
	{
		const auto* desc = portals.GetSurface(surface);

		if (!desc || sheets.empty())
		{
			return nullptr;
		}

		const auto found = sheets.find((std::uint64_t(surface) << 3u) | FaceOf(*desc, normal));
		return found != sheets.end() && Matches(found->second, desc) ? &found->second : nullptr;
	}

	GelKind GelField::ValueAt(const Sheet& sheet, const glm::vec3& point)
	{
		const glm::vec3 offset = point - sheet.Origin;
		const glm::ivec2 cell(glm::floor(glm::vec2(glm::dot(offset, sheet.Right), glm::dot(offset, sheet.Up)) / Surfaces::CellSize));

		if (cell.x < 0 || cell.y < 0 || cell.x >= sheet.Cells.x || cell.y >= sheet.Cells.y)
		{
			return GelKind::None;
		}

		const std::uint8_t value = sheet.Values[std::size_t(cell.y) * std::size_t(sheet.Cells.x) + std::size_t(cell.x)];
		return (value >> 2u) >= Surfaces::CoatAmount ? static_cast<GelKind>(value & 3u) : GelKind::None;
	}

	GelKind GelField::Find(std::uint32_t surface, const glm::vec3& point, const glm::vec3& normal) const
	{
		const Sheet* sheet = FindSheet(surface, normal);
		return sheet ? ValueAt(*sheet, point) : GelKind::None;
	}

	bool GelField::Covers(GelKind kind, std::uint32_t surface, const glm::vec3& position, const glm::quat& rotation,
		const glm::vec2& halfExtents) const
	{
		const Sheet* sheet = FindSheet(surface, rotation * glm::vec3(0.0f, 0.0f, 1.0f));

		if (!sheet)
		{
			return false;
		}

		constexpr int Across = 6;
		int all = 0;
		int covered = 0;

		for (int y = -Across; y <= Across; ++y)
		{
			for (int x = -Across; x <= Across; ++x)
			{
				const glm::vec2 p = glm::vec2(x, y) / float(Across);

				if (glm::dot(p, p) <= 1.0f)
				{
					++all;
					const glm::vec3 point = position + rotation * glm::vec3(p * halfExtents, 0.0f);
					covered += ValueAt(*sheet, point) == kind ? 1 : 0;
				}
			}
		}

		return float(covered) >= CoveredShare * float(all);
	}

	// --- In flight ---

	void GelField::Spray(const glm::vec3& position, const glm::vec3& velocity, GelKind kind, float radius)
	{
		if (blobs.size() >= MaxBlobs)
		{
			return;
		}

		Blob blob;
		blob.Position = blob.Last = position;
		blob.Velocity = velocity;
		blob.Kind = kind;
		blob.Radius = radius;
		blob.Phase = RandFloat(0.0f, 6.28f);
		blob.Stretch = RandomStretch() * 0.2f;
		blob.StretchSpeed = RandomStretch() * 4.0f;
		blobs.push_back(blob);
	}

	void GelField::Burst(const Blob& blob, const glm::vec3& position, const glm::vec3& normal)
	{
		// The larger, the further it spreads.
		Splat(position + normal * 0.05f, blob.Kind, std::clamp(SplatRadius * blob.Radius / UsualRadius, 0.6f, 1.7f), SplatAmount);

		if (OnSplat)
		{
			OnSplat(position, blob.Kind);
		}

		const std::size_t flying = static_cast<std::size_t>(std::count_if(blobs.begin(), blobs.end(),
			[](const Blob& one)
			{
				return one.Droplet;
			}));

		const int count = 2 + static_cast<int>(blob.Radius * 20.0f);

		for (int i = 0; i < count && flying + droplets.size() < MaxDroplets; ++i)
		{
			Blob droplet;
			droplet.Position = droplet.Last = position + normal * 0.08f;
			const glm::vec3 away = RandVec3(-1.0f, 1.0f);
			droplet.Velocity = normal * RandFloat(1.5f, 3.2f + blob.Radius * 3.0f) + away * (1.2f + blob.Radius * 3.0f);
			droplet.Kind = blob.Kind;
			const float size = RandFloat(0.0f, 1.0f);
			droplet.Radius = std::clamp(blob.Radius * (0.12f + 0.4f * size * size), 0.02f, 0.14f);
			droplet.Phase = RandFloat(0.0f, 6.28f);
			droplet.StretchSpeed = StretchAlong(glm::normalize(droplet.Velocity + glm::vec3(0.0f, 1.0e-3f, 0.0f))) * 9.0f;
			droplet.Droplet = true;
			droplets.push_back(droplet);
		}
	}

	glm::mat3 GelField::RandomStretch()
	{
		const glm::vec3 a = RandVec3(-1.0f, 1.0f);
		const glm::vec3 b = RandVec3(-1.0f, 1.0f);
		const float trace = (a.x + a.y + a.z) / 3.0f;
		return glm::mat3(a.x - trace, b.x, b.y, b.x, a.y - trace, b.z, b.y, b.z, a.z - trace);
	}

	void GelField::PullTogether(float dt)
	{
		for (std::size_t i = 0; i < blobs.size(); ++i)
		{
			Blob& a = blobs[i];

			for (std::size_t j = i + 1; j < blobs.size(); ++j)
			{
				Blob& b = blobs[j];

				if (a.Kind != b.Kind || a.Droplet || b.Droplet)
				{
					continue;
				}

				const glm::vec3 offset = b.Position - a.Position;
				const float sizes = a.Radius + b.Radius;
				const float distance = glm::length(offset);

				if (distance > sizes * 1.7f || distance < 1.0e-3f)
				{
					continue;
				}

				// What each gives and gets is the same, so together they go on as before.
				const glm::vec3 along = offset / distance;
				const glm::vec3 apart = b.Velocity - a.Velocity;
				const glm::vec3 push =
					(along * (PullStrength * (distance - sizes * 0.8f)) + apart * (PullDrag * (1.0f - distance / (sizes * 1.7f)))) * dt;
				const float massA = a.Radius * a.Radius * a.Radius;
				const float massB = b.Radius * b.Radius * b.Radius;
				const float share = massB / (massA + massB);
				a.Velocity += push * share;
				b.Velocity -= push * (1.0f - share);

				// Each is drawn out toward the other, or flattened between them.
				const float near = 1.0f - distance / (sizes * 1.7f);
				const glm::mat3 drawn = StretchAlong(along) * ((14.0f + 2.0f * glm::dot(apart, along)) * near * dt * 4.0f);
				a.StretchSpeed += drawn * share;
				b.StretchSpeed += drawn * (1.0f - share);
			}
		}
	}

	void GelField::Wobble(Blob& blob, const glm::vec3& jolt, float dt)
	{
		const float speed = glm::length(blob.Velocity);
		const float rate = std::min(SwingRate * std::pow(UsualRadius / std::max(blob.Radius, 0.02f), 0.75f), 34.0f);
		const float share = rate / SwingRate;

		// Drawn out a little along its way, as far as it goes back to.
		glm::mat3 rest(0.0f);

		if (speed > 0.5f)
		{
			rest = StretchAlong(blob.Velocity / speed) * std::min(speed * 0.016f, 0.28f);
		}

		if (const float hit = glm::length(jolt); hit > 0.01f)
		{
			blob.StretchSpeed += StretchAlong(jolt / hit) * std::min(hit * 2.2f, 9.0f);
		}

		// Air that tears at it.
		blob.StretchSpeed += RandomStretch() * ((0.35f + 0.055f * speed) * share * std::sqrt(dt * 60.0f));
		blob.StretchSpeed += (rest - blob.Stretch) * (rate * rate * dt);
		blob.StretchSpeed *= std::exp(-2.0f * SwingDamping * rate * dt);
		blob.Stretch += blob.StretchSpeed * dt;
		blob.Phase += (2.5f + 4.0f * share) * dt;

		if (const float size = SizeOf(blob.Stretch); size > MostStretch)
		{
			blob.Stretch *= MostStretch / size;
			blob.StretchSpeed *= 0.6f;
		}
	}

	void GelField::Move(Blob& blob, float dt)
	{
		const auto carried = CarryAt ? CarryAt(blob.Position) : std::nullopt;
		blob.Age += carried && !blob.Droplet ? dt * CarryAging : dt;
		blob.Last = blob.Position;
		glm::vec3 jolt(0.0f);

		if (blob.Age > (blob.Droplet ? DropletAge : MaxAge))
		{
			blob.Gone = true;
			return;
		}

		if (carried)
		{
			jolt = (*carried - blob.Velocity) * (1.0f - std::exp(-CarryResponse * dt));
			blob.Velocity += jolt;
		}
		else
		{
			blob.Velocity.y -= Gravity * dt;
		}

		if (const float speed = glm::length(blob.Velocity); speed > MaxSpeed)
		{
			blob.Velocity *= MaxSpeed / speed;
		}

		Wobble(blob, jolt, dt);
		float left = dt;

		for (int pass = 0; pass < 4 && left > 1.0e-5f; ++pass)
		{
			const glm::vec3 from = blob.Position;
			const glm::vec3 to = from + blob.Velocity * left;
			const float length = glm::distance(from, to);

			if (length < 1.0e-5f)
			{
				return;
			}

			float t = 1.0f;
			const auto crossing = portals.FindCrossing(from, to, &t);
			const glm::vec3 end = crossing ? glm::mix(from, to, t) : to;

			if (Destroys && Destroys(from, end))
			{
				blob.Gone = true;
				return;
			}

			const auto hit = portals.Raycast(from, to - from, length * t, Collision);

			if (hit && hit->Crossings == 0)
			{
				if (!blob.Droplet)
				{
					Burst(blob, hit->Hit.Position, hit->Hit.Normal);

					if (OnBody && hit->Surface == PortalSystem::None)
					{
						const float size = blob.Radius / UsualRadius;
						OnBody({ hit->Hit.Body, blob.Kind, hit->Hit.Position, hit->Hit.Normal, blob.Velocity, size * size * size });
					}
				}

				blob.Gone = true;
				return;
			}

			if (!crossing)
			{
				blob.Position = to;
				return;
			}

			const auto warp = portals.GetWarp(*crossing);
			const glm::vec3 out = portals.GetPortals()[portals.GetPortals()[*crossing].Link].Normal();
			blob.Velocity = warp.Vector(blob.Velocity);
			const glm::mat3 turned = glm::mat3_cast(warp.Rotation);
			blob.Stretch = turned * blob.Stretch * glm::transpose(turned);
			blob.StretchSpeed = turned * blob.StretchSpeed * glm::transpose(turned);

			if (const float speed = glm::dot(blob.Velocity, out); speed < MinExitSpeed)
			{
				blob.Velocity += out * (MinExitSpeed - speed);
				blob.StretchSpeed += StretchAlong(out) * 3.0f;
			}

			blob.Position = blob.Last = warp.Point(end) + out * 0.02f;
			blob.Shown.reset();
			portals.Ripple(*crossing);
			left *= 1.0f - t;
		}
	}

	void GelField::FixedUpdate(float dt)
	{
		std::erase_if(sheets,
			[&](const auto& entry)
			{
				return !Matches(entry.second, portals.GetSurface(static_cast<std::uint32_t>(entry.first >> 3u)));
			});

		PullTogether(dt);

		for (Blob& blob : blobs)
		{
			Move(blob, dt);
		}

		std::erase_if(blobs,
			[](const Blob& blob)
			{
				return blob.Gone;
			});
		blobs.insert(blobs.end(), droplets.begin(), droplets.end());
		droplets.clear();
	}

	void GelField::Show(GelSurfaces& surfaces, float alpha, float time)
	{
		surfaces.Time = time;
		surfaces.Colors = { ToArray(Colors[0]), ToArray(Colors[1]), ToArray(Colors[2]) };
		surfaces.Blobs.clear();
		surfaces.Sheets.clear();
		surfaces.Cells.clear();
		surfaces.Openings.clear();

		for (Blob& blob : blobs)
		{
			const glm::vec3 position = glm::mix(blob.Last, blob.Position, alpha);
			GelSurfaces::Blob shown;
			shown.Position = ToArray(position);
			shown.Previous = ToArray(blob.Shown.value_or(position));
			shown.Radius = blob.Radius * (blob.Droplet ? 1.0f - 0.7f * blob.Age / DropletAge : std::min(0.4f + blob.Age * 4.0f, 1.0f));
			shown.Kind = static_cast<std::uint32_t>(blob.Kind) - 1u;
			const glm::mat3& s = blob.Stretch;
			shown.Stretch = { s[0][0], s[1][1], s[2][2], s[1][0], s[2][0], s[2][1] };
			shown.Ripple = 0.05f + std::min(0.1f * SizeOf(s), 0.07f);
			shown.Phase = blob.Phase;
			surfaces.Blobs.push_back(shown);
			blob.Shown = position;
		}

		for (const auto& [key, sheet] : sheets)
		{
			if (sheet.Last.x < sheet.First.x)
			{
				continue;
			}

			// The filter reaches a cell further than what has anything in it.
			const glm::vec2 from = glm::vec2(glm::max(sheet.First - 1, glm::ivec2(0))) * Surfaces::CellSize;
			const glm::vec2 to = glm::min(glm::vec2(sheet.Last + 2) * Surfaces::CellSize, sheet.Size);
			GelSurfaces::Sheet shown;
			shown.Origin = ToArray(sheet.Origin);
			shown.Right = ToArray(sheet.Right);
			shown.Up = ToArray(sheet.Up);
			shown.Normal = ToArray(sheet.Normal);
			shown.Columns = static_cast<std::uint32_t>(sheet.Cells.x);
			shown.Rows = static_cast<std::uint32_t>(sheet.Cells.y);
			shown.FirstCell = static_cast<std::uint32_t>(surfaces.Cells.size());
			shown.Bounds = { from.x, from.y, to.x, to.y };
			surfaces.Cells.insert(surfaces.Cells.end(), sheet.Values.begin(), sheet.Values.end());
			surfaces.Sheets.push_back(shown);
		}

		for (const Portal& portal : portals.GetPortals())
		{
			if (portal.Placed)
			{
				surfaces.Openings.push_back({ ToArray(portal.Position),
					ToArray(portal.Rotation * glm::vec3(portal.HalfExtents.x, 0.0f, 0.0f)),
					ToArray(portal.Rotation * glm::vec3(0.0f, portal.HalfExtents.y, 0.0f)) });
			}
		}
	}

} // namespace Engine
