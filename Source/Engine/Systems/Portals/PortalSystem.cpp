#include "Engine/Systems/Portals/PortalSystem.h"

#include "Engine/Components/Transform.h"
#include "Engine/Systems/Physics/RigidBody.h"
#include "Engine/Systems/Scene/Scene.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace Engine
{

	namespace
	{

		constexpr float PlacementMargin = 0.02f;
		constexpr float PortalGap = 0.04f; // Side by side, what shows the viewer is the seam: keep it thin.
		constexpr float HoleMargin = 0.03f;	   // More than the placement margin, so next to a floor there is no sill.
		constexpr float CutFront = 0.05f;	   // The hole starts a little in front of the surface
		constexpr float CutDepth = 1.6f;	   // and is as deep as a body can reach in, not through a thick wall.
		constexpr float EchoInset = 0.012f;	   // Smaller, so it does not trip over the edge of a floor its body stands level with.
		constexpr float MaxEchoChange = 12.0f; // Velocity one step's contacts may add (m/s, rad/s).
		constexpr std::uint32_t MaxRayCrossings = 8;
		constexpr float SearchStep = 0.2f; // Where else a portal could go, in metres.
		constexpr int SearchSteps = 12;
		constexpr float NearReach = 2.2f;	 // To another face, from one with no room,
		constexpr float EdgeReach = 0.9f;	 // and from something that takes no portals.
		constexpr float SteepestWall = 0.95f; // A face that leans more than a floor does has an up.
		constexpr float Gravity = 9.81f;
		constexpr float LeaveDepth = 0.8f;	  // How far past the plane something can be that was not through it yet.
		constexpr float LeaveSpeed = 1.5f;	  // Out of an opening that closes.
		constexpr float FacesUp = 0.5f;		  // An opening this much faces up: what comes out can fall back in.
		constexpr float PushSpeed = 2.5f;	  // Out of any other one.
		constexpr float PushHeight = 1.0f;	  // How high above a floor opening something is thrown.
		constexpr float StuckSpeed = 1.2f;	  // This slow, halfway, for that long, it is stuck,
		constexpr float StuckSeconds = 0.4f;
		constexpr float CaughtSeconds = 1.4f; // or after that at any speed.
		constexpr float PushPause = 0.5f;
		constexpr float SteerLeast = 0.3f;	  // Something going in at this speed is kept clear of the rim,
		constexpr float SteerReach = 0.3f;	  // if it is off by no more than this,
		constexpr float SteerSpeed = 3.0f;	  // sideways at up to this.

		// The collider as the physics bridge scales it.
		ShapeDesc ScaledShape(const Rigidbody& body, const glm::vec3& scale)
		{
			ShapeDesc shape;
			shape.Type = body.collider.type;
			shape.Box.HalfExtents = body.collider.box.halfExtents * scale;
			shape.Sphere.Radius = body.collider.sphere.radius * std::max({ scale.x, scale.y, scale.z });
			shape.Capsule.Radius = body.collider.capsule.radius * std::max(scale.x, scale.z);
			shape.Capsule.HalfHeight = body.collider.capsule.halfHeight * scale.y;
			return shape;
		}

		ShapeDesc Inset(ShapeDesc shape, float by)
		{
			shape.Box.HalfExtents = glm::max(shape.Box.HalfExtents - by, shape.Box.HalfExtents * 0.5f);
			shape.Sphere.Radius = std::max(shape.Sphere.Radius - by, shape.Sphere.Radius * 0.5f);
			shape.Capsule.Radius = std::max(shape.Capsule.Radius - by, shape.Capsule.Radius * 0.5f);
			return shape;
		}

		float BoundingRadius(const ShapeDesc& shape)
		{
			switch (shape.Type)
			{
			case ShapeType::Sphere:
				return shape.Sphere.Radius;
			case ShapeType::Capsule:
				return shape.Capsule.Radius + shape.Capsule.HalfHeight;
			default:
				return glm::length(shape.Box.HalfExtents);
			}
		}

		// How far a shape reaches from its centre along a direction.
		float ReachOf(const ShapeDesc& shape, const glm::quat& rotation, const glm::vec3& direction)
		{
			const glm::vec3 local = glm::abs(glm::conjugate(rotation) * direction);

			switch (shape.Type)
			{
			case ShapeType::Box:
				return glm::dot(local, shape.Box.HalfExtents);
			case ShapeType::Capsule:
				return shape.Capsule.Radius + shape.Capsule.HalfHeight * local.y;
			default:
				return BoundingRadius(shape);
			}
		}

		// The velocity that takes something out of an opening. Out of one that faces up it goes
		// high enough, and aside, to come down next to it.
		glm::vec3 PushedOut(const Portal& portal, const glm::vec3& center, float reach, glm::vec3 velocity)
		{
			const glm::vec3 normal = portal.Normal();
			const float out = normal.y > FacesUp ? std::sqrt(2.0f * Gravity * (reach + PushHeight)) : PushSpeed;
			velocity += normal * std::max(out - glm::dot(velocity, normal), 0.0f);

			if (normal.y > SteepestWall)
			{
				// Across is the shortest way.
				const float at = portal.ToLocal(center).x;
				const glm::vec3 across = portal.Rotation * glm::vec3(at < 0.0f ? -1.0f : 1.0f, 0.0f, 0.0f);
				const float aside = (portal.HalfExtents.x + reach + 0.15f - std::abs(at)) * Gravity / (2.0f * out);
				velocity += across * std::max(aside - glm::dot(velocity, across), 0.0f);
			}

			return velocity;
		}

		// The velocity that takes something about to go in, or on its way through, past the rim.
		glm::vec3 Steered(const Portal& portal, const ShapeDesc& shape, const PhysicsPose& pose, glm::vec3 velocity)
		{
			const glm::vec3 normal = portal.Normal();
			const glm::vec3 local = portal.ToLocal(pose.Position);
			const float into = -glm::dot(velocity, normal);
			const float reach = ReachOf(shape, pose.Rotation, normal);

			if (into < SteerLeast || local.z < -reach)
			{
				return velocity;
			}

			const glm::vec2 hole = PortalSystem::HoleExtents(portal.HalfExtents);
			const float time = std::max((local.z - reach) / into, 0.03f);

			// Only sideways in a wall: nothing is lifted.
			for (int i = 0; i < (std::abs(normal.y) > FacesUp ? 2 : 1); ++i)
			{
				const glm::vec3 axis = portal.Rotation * glm::vec3(i == 0, i == 1, 0.0f);
				const float off = std::abs(local[i]) + ReachOf(shape, pose.Rotation, axis) + 0.01f - hole[i];

				if (off > 0.0f && off < SteerReach)
				{
					const glm::vec3 inward = axis * (local[i] > 0.0f ? -1.0f : 1.0f);
					velocity += inward * std::max(std::min(off / time, SteerSpeed) - glm::dot(velocity, inward), 0.0f);
				}
			}

			return velocity;
		}

		glm::vec3 ClampLength(const glm::vec3& v, float length)
		{
			const float current = glm::length(v);
			return current > length ? v * (length / current) : v;
		}

	} // namespace

	bool PortalSystem::InsideAperture(const glm::vec2& local, const glm::vec2& halfExtents)
	{
		const glm::vec2 p = local / halfExtents;
		return glm::dot(p, p) <= 1.0f;
	}

	glm::vec2 PortalSystem::HoleExtents(const glm::vec2& halfExtents)
	{
		return halfExtents + HoleMargin;
	}

	bool PortalSystem::InsideHole(const glm::vec2& local, const glm::vec2& halfExtents)
	{
		const glm::vec2 hole = HoleExtents(halfExtents);
		return std::abs(local.x) <= hole.x && std::abs(local.y) <= hole.y;
	}

	PhysicsWorld* PortalSystem::World() const
	{
		return scene.GetPhysicsWorld();
	}

	std::uint32_t PortalSystem::AddSurface(const SurfaceDesc& desc)
	{
		surfacesDirty = true;

		if (!freeSurfaces.empty())
		{
			const std::uint32_t index = freeSurfaces.back();
			freeSurfaces.pop_back();
			surfaces[index] = { desc, {}, false, true };
			return index;
		}

		surfaces.push_back({ desc, {}, false, true });
		return static_cast<std::uint32_t>(surfaces.size() - 1);
	}

	void PortalSystem::RemoveSurface(std::uint32_t index)
	{
		if (index >= surfaces.size() || !surfaces[index].Used)
		{
			return;
		}

		for (std::uint32_t i = 0; i < portals.size(); ++i)
		{
			if (portals[i].Surface == index)
			{
				Close(i);
				portals[i].Surface = None;
			}
		}

		for (auto& collider : surfaces[index].Colliders)
		{
			DestroyCollider(World(), collider);
		}

		surfaces[index].Colliders.clear();
		surfaces[index].Used = false;
		freeSurfaces.push_back(index);
	}

	std::uint32_t PortalSystem::AddKeepOut(const glm::vec3& center, const glm::vec3& halfExtents, const glm::quat& rotation)
	{
		const auto unused = std::find_if(keepOuts.begin(), keepOuts.end(),
			[](const KeepOut& keepOut)
			{
				return !keepOut.Used;
			});
		const auto index = static_cast<std::uint32_t>(unused - keepOuts.begin());

		if (unused == keepOuts.end())
		{
			keepOuts.emplace_back();
		}

		keepOuts[index] = { center, halfExtents, rotation, true };
		return index;
	}

	void PortalSystem::RemoveKeepOut(std::uint32_t index)
	{
		if (index < keepOuts.size())
		{
			keepOuts[index].Used = false;
		}
	}

	bool PortalSystem::IsKeptOut(const glm::vec3& position, const glm::quat& rotation, const glm::vec2& halfExtents) const
	{
		// Two boxes are apart when some axis separates them: a face's normal of either, or
		// across an edge of each.
		const glm::mat3 a = glm::mat3_cast(rotation);
		const glm::vec3 halfA(halfExtents, 0.05f);

		return std::any_of(keepOuts.begin(), keepOuts.end(),
			[&](const KeepOut& keepOut)
			{
				const glm::mat3 b = glm::mat3_cast(keepOut.Rotation);
				const glm::vec3 offset = keepOut.Center - position;
				const auto separates = [&](const glm::vec3& axis)
				{
					const glm::vec3 reachA = glm::abs(axis * a) * halfA;
					const glm::vec3 reachB = glm::abs(axis * b) * keepOut.HalfExtents;
					return glm::dot(axis, axis) > 1.0e-6f &&
						std::abs(glm::dot(axis, offset)) > reachA.x + reachA.y + reachA.z + reachB.x + reachB.y + reachB.z;
				};

				if (!keepOut.Used)
				{
					return false;
				}

				for (int i = 0; i < 3; ++i)
				{
					if (separates(a[i]) || separates(b[i]))
					{
						return false;
					}

					for (int k = 0; k < 3; ++k)
					{
						if (separates(glm::cross(a[i], b[k])))
						{
							return false;
						}
					}
				}

				return true;
			});
	}

	std::uint32_t PortalSystem::AddPortal(const glm::vec2& halfExtents)
	{
		Portal portal;
		portal.HalfExtents = halfExtents;
		portals.push_back(portal);
		return static_cast<std::uint32_t>(portals.size() - 1);
	}

	void PortalSystem::Link(std::uint32_t a, std::uint32_t b)
	{
		portals.at(a).Link = b;
		portals.at(b).Link = a;
		surfacesDirty = true;
	}

	bool PortalSystem::IsOpen(std::uint32_t index) const
	{
		return index < portals.size() && portals[index].Placed && portals[index].Link < portals.size() &&
			portals[portals[index].Link].Placed;
	}

	PortalWarp PortalSystem::GetWarp(std::uint32_t from) const
	{
		PortalWarp warp;

		if (!IsOpen(from))
		{
			return warp;
		}

		const Portal& entry = portals[from];
		const Portal& exit = portals[entry.Link];
		const glm::quat turn(0.0f, 0.0f, 1.0f, 0.0f); // Half a turn about the portal's up.
		warp.Rotation = glm::normalize(exit.Rotation * turn * glm::conjugate(entry.Rotation));
		warp.Matrix = glm::translate(glm::mat4(1.0f), exit.Position) * glm::mat4_cast(warp.Rotation) *
			glm::translate(glm::mat4(1.0f), -entry.Position);
		return warp;
	}

	bool PortalSystem::IsFaceClear(const glm::vec3& position, const glm::quat& rotation, const glm::vec2& halfExtents) const
	{
		const PhysicsWorld* world = World();

		if (!world)
		{
			return true;
		}

		// A thin slab just in front of the face. It meets what stands there, not the surface.
		ShapeDesc slab;
		slab.Box.HalfExtents = { halfExtents.x * 0.9f, halfExtents.y * 0.96f, 0.03f };
		std::array<OverlapHit, 1> hits;
		const glm::vec3 center = position + rotation * glm::vec3(0.0f, 0.0f, 0.06f);
		return world->Overlap(slab, { center, rotation }, hits, { 1u, 1u }) == 0;
	}

	std::optional<PortalSystem::Spot> PortalSystem::Search(std::uint32_t index, std::uint32_t surface, const glm::vec3& point,
		const glm::vec3& normal, const glm::vec3& upHint, bool besideItself) const
	{
		if (index >= portals.size() || surface >= surfaces.size() || !surfaces[surface].Used ||
			(!surfaces[surface].Desc.AcceptsPortals && !AcceptsAt))
		{
			return std::nullopt;
		}

		const auto& desc = surfaces[surface].Desc;
		const glm::quat toLocal = glm::conjugate(desc.Rotation);
		const glm::vec3 localNormal = toLocal * normal;
		int axis = 0;

		for (int i = 1; i < 3; ++i)
		{
			if (std::abs(localNormal[i]) > std::abs(localNormal[axis]))
			{
				axis = i;
			}
		}

		glm::vec3 faceNormal(0.0f);
		faceNormal[axis] = localNormal[axis] < 0.0f ? -1.0f : 1.0f;
		const glm::vec3 worldNormal = desc.Rotation * faceNormal;
		glm::vec3 up = upHint - worldNormal * glm::dot(upHint, worldNormal);

		if (glm::dot(up, up) < 1.0e-4f)
		{
			const glm::vec3 fallback = std::abs(worldNormal.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(0, 0, 1);
			up = fallback - worldNormal * glm::dot(fallback, worldNormal);
		}

		up = glm::normalize(up);
		const glm::vec3 right = glm::cross(up, worldNormal);
		const glm::vec2 half = portals[index].HalfExtents;
		const glm::vec3 reachRight = glm::abs(toLocal * right);
		const glm::vec3 reachUp = glm::abs(toLocal * up);
		glm::vec3 local = toLocal * (point - desc.Center);
		local[axis] = faceNormal[axis] * desc.HalfExtents[axis];

		const auto clampToFace = [&]()
		{
			for (int i = 0; i < 3; ++i)
			{
				if (i == axis)
				{
					continue;
				}

				const float room = desc.HalfExtents[i] - (reachRight[i] * half.x + reachUp[i] * half.y + PlacementMargin);

				if (room < 0.0f)
				{
					return false;
				}

				local[i] = std::clamp(local[i], -room, room);
			}

			return true;
		};

		if (!clampToFace())
		{
			return std::nullopt;
		}

		const glm::quat rotation = glm::normalize(glm::quat_cast(glm::mat3(right, up, worldNormal)));

		// The portal at `local` reaches into another one on the same plane.
		const auto overlaps = [&]()
		{
			for (std::uint32_t other = 0; other < portals.size(); ++other)
			{
				const Portal& portal = portals[other];
				const glm::vec3 offset = desc.Center + desc.Rotation * local - portal.Position;

				if ((other == index && !besideItself) || !portal.Placed || glm::dot(portal.Normal(), worldNormal) < 0.99f ||
					std::abs(glm::dot(offset, worldNormal)) > 0.1f)
				{
					continue;
				}

				const glm::vec3 otherRight = portal.Rotation * glm::vec3(1, 0, 0);
				const glm::vec3 otherUp = portal.Rotation * glm::vec3(0, 1, 0);
				const auto depth = [&](const glm::vec3& way, float reach)
				{
					return reach + std::abs(glm::dot(otherRight, way)) * portal.HalfExtents.x +
						std::abs(glm::dot(otherUp, way)) * portal.HalfExtents.y + PortalGap - std::abs(glm::dot(offset, way));
				};

				// The slack lets a portal that was just slid clear count as clear.
				if (depth(right, half.x) > 0.001f && depth(up, half.y) > 0.001f)
				{
					return true;
				}
			}

			return false;
		};

		const glm::vec3 start = local;
		const auto isFree = [&]()
		{
			const glm::vec3 where = desc.Center + desc.Rotation * local;
			return !overlaps() && !IsKeptOut(where, rotation, half) &&
				(desc.AcceptsPortals || AcceptsAt(surface, where, rotation, half)) && IsFaceClear(where, rotation, half);
		};

		if (!isFree())
		{
			// The nearest that is free.
			std::vector<glm::vec3> candidates;
			const auto consider = [&](const glm::vec2& move)
			{
				local = start + toLocal * (right * move.x + up * move.y);

				if (clampToFace())
				{
					candidates.push_back(local);
				}
			};

			// Exactly beside each portal on this plane, on every side of it: also past one
			// that is next to another.
			for (std::uint32_t other = 0; other < portals.size(); ++other)
			{
				const Portal& portal = portals[other];
				const glm::vec3 offset = portal.Position - (desc.Center + desc.Rotation * start);

				if ((other == index && !besideItself) || !portal.Placed || glm::dot(portal.Normal(), worldNormal) < 0.99f ||
					std::abs(glm::dot(offset, worldNormal)) > 0.1f)
				{
					continue;
				}

				const glm::vec3 otherRight = portal.Rotation * glm::vec3(1, 0, 0);
				const glm::vec3 otherUp = portal.Rotation * glm::vec3(0, 1, 0);

				for (int along = 0; along < 2; ++along)
				{
					const glm::vec3& way = along == 0 ? right : up;
					const float apart = half[along] + std::abs(glm::dot(otherRight, way)) * portal.HalfExtents.x +
						std::abs(glm::dot(otherUp, way)) * portal.HalfExtents.y + PortalGap;

					for (const float side : { -1.0f, 1.0f })
					{
						glm::vec2 move(0.0f);
						move[along] = glm::dot(offset, way) + side * apart;
						consider(move);
					}
				}
			}

			for (int y = -SearchSteps; y <= SearchSteps; ++y)
			{
				for (int x = -SearchSteps; x <= SearchSteps; ++x)
				{
					consider(glm::vec2(float(x), float(y)) * SearchStep);
				}
			}

			std::stable_sort(candidates.begin(), candidates.end(),
				[&](const glm::vec3& a, const glm::vec3& b)
				{
					return glm::distance(a, start) < glm::distance(b, start);
				});
			// Many are clamped to the same spot.
			candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());
			const bool found = std::any_of(candidates.begin(), candidates.end(),
				[&](const glm::vec3& candidate)
				{
					local = candidate;
					return isFree();
				});

			if (!found)
			{
				return std::nullopt;
			}
		}

		return Spot{ surface, desc.Center + desc.Rotation * local, rotation };
	}

	std::optional<PortalSystem::Spot> PortalSystem::FindSpot(
		std::uint32_t index, std::uint32_t surface, const glm::vec3& point, const glm::vec3& normal, const glm::vec3& upHint) const
	{
		if (index >= portals.size() || surface >= surfaces.size() || !surfaces[surface].Used)
		{
			return std::nullopt;
		}

		// On a wall it stands upright, whatever the hint says. On floors and ceilings: the way it
		// was meant to be turned, then along the face's own edges.
		const auto& desc = surfaces[surface].Desc;
		const bool isWall = std::abs(normal.y) < SteepestWall;
		std::vector<glm::vec3> ups{ isWall ? glm::vec3(0.0f, 1.0f, 0.0f) : upHint };

		for (int axis = 0; axis < 3 && !isWall; ++axis)
		{
			glm::vec3 edge(0.0f);
			edge[axis] = 1.0f;
			edge = desc.Rotation * edge;

			if (std::abs(glm::dot(edge, normal)) < 0.5f)
			{
				ups.push_back(glm::dot(edge, upHint) < 0.0f ? -edge : edge);
			}
		}

		std::stable_sort(ups.begin() + 1, ups.end(),
			[&](const glm::vec3& a, const glm::vec3& b)
			{
				return glm::dot(a, upHint) > glm::dot(b, upHint);
			});

		const Portal& itself = portals[index];
		const glm::vec3 offset = itself.ToLocal(point);
		const bool aimedAtItself = itself.Placed && glm::dot(itself.Normal(), normal) > 0.99f && std::abs(offset.z) < 0.1f &&
			InsideAperture(glm::vec2(offset), itself.HalfExtents);

		for (const bool besideItself : { true, false })
		{
			if (besideItself && !aimedAtItself)
			{
				continue;
			}

			for (const glm::vec3& up : ups)
			{
				if (const auto spot = Search(index, surface, point, normal, up, besideItself))
				{
					return spot;
				}
			}
		}

		return std::nullopt;
	}

	std::optional<PortalSystem::Spot> PortalSystem::FindSpotNear(std::uint32_t index, std::uint32_t surface, const glm::vec3& point,
		const glm::vec3& normal, const glm::vec3& upHint, const glm::vec3& viewer) const
	{
		if (const auto spot = FindSpot(index, surface, point, normal, upHint))
		{
			return spot;
		}

		const bool accepts = surface < surfaces.size() && surfaces[surface].Used && surfaces[surface].Desc.AcceptsPortals;
		const float reach = accepts ? NearReach : EdgeReach;
		std::optional<Spot> best;
		float bestCost = reach + NearReach;

		for (std::uint32_t other = 0; other < surfaces.size(); ++other)
		{
			const auto& desc = surfaces[other].Desc;

			if (!surfaces[other].Used || !desc.AcceptsPortals)
			{
				continue;
			}

			const glm::vec3 local = glm::conjugate(desc.Rotation) * (point - desc.Center);

			if (glm::length(glm::max(glm::abs(local) - desc.HalfExtents, glm::vec3(0.0f))) > reach)
			{
				continue;
			}

			for (int face = 0; face < 6; ++face)
			{
				const int axis = face / 2;
				const float side = face % 2 == 0 ? 1.0f : -1.0f;
				glm::vec3 out(0.0f);
				out[axis] = side;
				out = desc.Rotation * out;
				glm::vec3 nearest = glm::clamp(local, -desc.HalfExtents, desc.HalfExtents);
				nearest[axis] = side * desc.HalfExtents[axis];
				nearest = desc.Center + desc.Rotation * nearest;

				// Not around an outer corner, not one that looks away, and not the one that
				// had no room.
				if (glm::distance(nearest, point) > reach || glm::dot(out, normal) < -0.1f || glm::dot(out, viewer - nearest) < 0.05f ||
					(other == surface && glm::dot(out, normal) > 0.99f))
				{
					continue;
				}

				const auto spot = FindSpot(index, other, nearest, out, upHint);

				if (!spot)
				{
					continue;
				}

				const float cost = glm::distance(spot->Position, point) + 1.5f * (1.0f - glm::dot(out, normal));
				const glm::vec3 to = spot->Position + out * 0.05f - viewer;
				const float length = glm::length(to);

				if (cost < bestCost && length > 0.05f &&
					!Raycast(viewer, to / length, length - 0.02f, CollisionLayer{ 1u, 1u }, false))
				{
					best = spot;
					bestCost = cost;
				}
			}
		}

		return best;
	}

	void PortalSystem::NoteLeaving(std::uint32_t index)
	{
		if (!IsOpen(index))
		{
			return;
		}

		for (const std::uint32_t each : { index, portals[index].Link })
		{
			// The first time is when the hole was cut.
			if (std::none_of(leaving.begin(), leaving.end(),
					[each](const auto& entry)
					{
						return entry.first == each;
					}))
			{
				leaving.emplace_back(each, portals[each]);
			}
		}
	}

	void PortalSystem::LeaveOpenings(PhysicsWorld& world)
	{
		const auto changed = std::exchange(leaving, {});

		for (const auto& entry : changed)
		{
			const Portal& old = entry.second;
			const Portal& now = portals[entry.first];
			const bool closed = !IsOpen(entry.first) || glm::distance(now.Position, old.Position) > 1.0e-3f
				|| std::abs(glm::dot(now.Rotation, old.Rotation)) < 0.99999f;

			if (OnLeave)
			{
				OnLeave(old, closed);
			}

			if (!closed)
			{
				continue;
			}

			auto& registry = scene.GetRegistry();
			registry.view<Transform, Rigidbody>().each(
				[&](entt::entity entity, Transform& transform, Rigidbody& rigidbody)
				{
					PhysicsPose pose;

					if (rigidbody.type != MotionType::Dynamic || rigidbody.isTrigger || !rigidbody.body
						|| !world.GetBodyPose(rigidbody.body, pose))
					{
						return;
					}

					const glm::vec3 normal = old.Normal();
					const glm::vec3 local = old.ToLocal(pose.Position);
					const ShapeDesc shape = ScaledShape(rigidbody, glm::abs(transform.GetWorldScale(registry)));
					const float reach = ReachOf(shape, pose.Rotation, normal);

					if (local.z < -LeaveDepth || local.z > reach || !InsideHole(glm::vec2(local), old.HalfExtents))
					{
						return;
					}

					glm::vec3 velocity(0.0f);
					world.GetLinearVelocity(rigidbody.body, velocity);
					velocity += normal * std::max((normal.y > FacesUp ? 0.0f : LeaveSpeed) - glm::dot(velocity, normal), 0.0f);
					pose.Position += normal * (reach + 0.02f - local.z);
					world.SetBodyPose(rigidbody.body, pose);
					world.SetLinearVelocity(rigidbody.body, velocity, true);

					if (const auto found = travellers.find(entity); found != travellers.end())
					{
						found->second.LastCenter = pose.Position;
						found->second.Inside = 0.0f;
						DestroyCollider(&world, found->second.Echo);
					}
				});
		}
	}

	void PortalSystem::PlaceAt(std::uint32_t index, const Spot& spot)
	{
		Portal& portal = portals.at(index);
		NoteLeaving(index);
		portal.Placed = true;
		portal.Position = spot.Position;
		portal.Rotation = spot.Rotation;
		portal.Surface = spot.Surface;
		portal.Age = 0.0f;
		portal.Ripple = 0.0f;
		surfacesDirty = true;
	}

	bool PortalSystem::Place(
		std::uint32_t index, std::uint32_t surface, const glm::vec3& point, const glm::vec3& normal, const glm::vec3& upHint)
	{
		const auto spot = FindSpot(index, surface, point, normal, upHint);

		if (spot)
		{
			PlaceAt(index, *spot);
		}

		return spot.has_value();
	}

	void PortalSystem::Close(std::uint32_t index)
	{
		if (index < portals.size() && portals[index].Placed)
		{
			NoteLeaving(index);
			portals[index].Placed = false;
			surfacesDirty = true;
		}
	}

	void PortalSystem::Ripple(std::uint32_t index)
	{
		if (index < portals.size())
		{
			portals[index].Ripple = 1.0f;
		}
	}

	std::optional<std::uint32_t> PortalSystem::FindCrossing(const glm::vec3& from, const glm::vec3& to, float* t) const
	{
		std::optional<std::uint32_t> found;
		float best = 2.0f;

		for (std::uint32_t i = 0; i < portals.size(); ++i)
		{
			if (!IsOpen(i))
			{
				continue;
			}

			const glm::vec3 a = portals[i].ToLocal(from);
			const glm::vec3 b = portals[i].ToLocal(to);

			if (a.z < 0.0f || b.z >= 0.0f)
			{
				continue;
			}

			const float s = a.z / (a.z - b.z);

			if (s < best && InsideHole(glm::vec2(glm::mix(a, b, s)), portals[i].HalfExtents))
			{
				best = s;
				found = i;
			}
		}

		if (found && t)
		{
			*t = best;
		}

		return found;
	}

	std::optional<std::uint32_t> PortalSystem::FindTouching(const glm::vec3& center, float radius) const
	{
		std::optional<std::uint32_t> found;
		float nearest = radius;

		for (std::uint32_t i = 0; i < portals.size(); ++i)
		{
			if (!IsOpen(i))
			{
				continue;
			}

			const glm::vec3 local = portals[i].ToLocal(center);

			if (std::abs(local.z) < nearest && InsideHole(glm::vec2(local), portals[i].HalfExtents))
			{
				nearest = std::abs(local.z);
				found = i;
			}
		}

		return found;
	}

	PortalRayStep PortalSystem::TraceRay(
		const glm::vec3& origin, const glm::vec3& direction, float maxDistance, CollisionLayer filter) const
	{
		PortalRayStep step;
		step.Distance = maxDistance;
		const PhysicsWorld* world = World();
		RaycastHit hit;

		if (world && world->Raycast(origin, direction, maxDistance, hit, filter))
		{
			step.Distance = hit.Distance;
			step.Hit = hit;
		}

		float t = 0.0f;
		const auto crossing = FindCrossing(origin, origin + direction * step.Distance, &t);

		if (!crossing)
		{
			return step;
		}

		const Portal& portal = portals[*crossing];
		step.Distance *= t;
		const glm::vec3 point = origin + direction * step.Distance;

		if (InsideAperture(glm::vec2(portal.ToLocal(point)), portal.HalfExtents))
		{
			step.Hit.reset();
			step.Crossing = crossing;
			return step;
		}

		// In a corner of the hole, where the wall shows.
		step.Hit = RaycastHit{};
		step.Hit->Position = point;
		step.Hit->Normal = portal.Normal();
		step.Hit->Distance = step.Distance;

		if (GetSurface(portal.Surface))
		{
			step.Hit->UserData = portal.Surface + 1;

			if (!surfaces[portal.Surface].Colliders.empty())
			{
				step.Hit->Body = surfaces[portal.Surface].Colliders.front().Body;
			}
		}

		return step;
	}

	std::optional<PortalRaycastHit> PortalSystem::Raycast(
		const glm::vec3& origin, const glm::vec3& direction, float maxDistance, CollisionLayer filter, bool throughPortals) const
	{
		if (!World() || glm::dot(direction, direction) < 1.0e-8f)
		{
			return std::nullopt;
		}

		PortalRaycastHit result;
		glm::vec3 from = origin;
		glm::vec3 along = glm::normalize(direction);
		float remaining = maxDistance;

		while (remaining > 0.001f)
		{
			const PortalRayStep next = TraceRay(from, along, remaining, filter);

			if (next.Hit)
			{
				result.Hit = *next.Hit;
				result.Hit.Distance += maxDistance - remaining;
				result.Surface = next.Hit->UserData > 0 && next.Hit->UserData <= surfaces.size()
					? std::uint32_t(next.Hit->UserData - 1)
					: None;
				return result;
			}

			if (!next.Crossing || result.Crossings >= MaxRayCrossings)
			{
				return std::nullopt;
			}

			const float step = next.Distance;

			if (!throughPortals)
			{
				const Portal& portal = portals[*next.Crossing];
				result.Hit.Position = from + along * step;
				result.Hit.Normal = portal.Normal();
				result.Hit.Distance = step;
				result.Surface = portal.Surface;
				return result;
			}

			const PortalWarp warp = GetWarp(*next.Crossing);
			const glm::vec3 through = from + along * step;
			along = glm::normalize(warp.Vector(along));
			from = warp.Point(through) + along * 1.0e-3f; // Past the exit's plane.
			result.Warp = result.Warp.Then(warp);
			++result.Crossings;
			remaining -= step;
		}

		return std::nullopt;
	}

	std::vector<CutPlane> PortalSystem::HoleCutter(const Portal& portal, float front)
	{
		const auto plane = [&](const glm::vec3& localNormal, const glm::vec3& localPoint)
		{
			CutPlane cut;
			cut.Normal = portal.Rotation * glm::normalize(localNormal);
			cut.Offset = glm::dot(cut.Normal, portal.ToWorld(localPoint));
			return cut;
		};
		const glm::vec2 hole = HoleExtents(portal.HalfExtents);
		return {
			plane({ 0, 0, 1 }, { 0, 0, front }),
			plane({ 0, 0, -1 }, { 0, 0, -CutDepth }),
			plane({ 1, 0, 0 }, { hole.x, 0, 0 }),
			plane({ -1, 0, 0 }, { -hole.x, 0, 0 }),
			plane({ 0, 1, 0 }, { 0, hole.y, 0 }),
			plane({ 0, -1, 0 }, { 0, -hole.y, 0 }),
		};
	}

	void PortalSystem::DestroyCollider(PhysicsWorld* world, Collider& collider)
	{
		if (world)
		{
			world->DestroyBody(collider.Body);
			world->DestroyShape(collider.Shape);
		}

		collider = {};
	}

	void PortalSystem::BuildColliders(PhysicsWorld& world, std::uint32_t index)
	{
		Surface& surface = surfaces[index];
		const auto& desc = surface.Desc;
		// Cut in the surface's own space, where the numbers are small.
		std::vector<ConvexSolid> pieces{ MakeBoxSolid(glm::vec3(0.0f), desc.HalfExtents, glm::quat(1.0f, 0.0f, 0.0f, 0.0f)) };
		const glm::quat toLocal = glm::conjugate(desc.Rotation);
		bool cut = false;

		for (std::uint32_t i = 0; i < portals.size(); ++i)
		{
			if (!IsOpen(i))
			{
				continue;
			}

			Portal local = portals[i];
			local.Position = toLocal * (local.Position - desc.Center);
			local.Rotation = toLocal * local.Rotation;
			const glm::vec3 nearest = glm::clamp(local.Position, -desc.HalfExtents, desc.HalfExtents);

			if (glm::distance(nearest, local.Position) > CutDepth + std::max(local.HalfExtents.x, local.HalfExtents.y))
			{
				continue;
			}

			// Not into what goes on in front of it, like the floor below.
			const glm::vec3 normal = local.Normal();
			const float ahead = glm::dot(glm::abs(normal), desc.HalfExtents) - glm::dot(normal, local.Position);
			const auto cutter = HoleCutter(local, ahead > CutFront + 0.01f ? -0.001f : CutFront);
			std::vector<ConvexSolid> next;

			for (auto& piece : pieces)
			{
				if (SubtractConvex(piece, cutter, next))
				{
					cut = true;
				}
				else
				{
					next.push_back(std::move(piece));
				}
			}

			pieces = std::move(next);
		}

		if (!cut && !surface.Cut && !surface.Colliders.empty())
		{
			return; // Still the whole box.
		}

		for (auto& collider : surface.Colliders)
		{
			DestroyCollider(&world, collider);
		}

		surface.Colliders.clear();
		surface.Cut = cut;

		const auto add = [&](const ShapeDesc& shape)
		{
			Collider collider;
			collider.Shape = world.CreateShape(shape, material);

			if (!collider.Shape)
			{
				return;
			}

			BodyDesc body;
			body.Motion = MotionType::Static;
			body.Shape = collider.Shape;
			body.Pose = { desc.Center, desc.Rotation };
			body.UserData = index + 1;
			collider.Body = world.CreateBody(body);

			if (!collider.Body)
			{
				world.DestroyShape(collider.Shape);
				return;
			}

			surface.Colliders.push_back(collider);
		};

		if (!cut)
		{
			ShapeDesc shape;
			shape.Box.HalfExtents = desc.HalfExtents;
			add(shape);
			return;
		}

		for (const auto& piece : pieces)
		{
			ShapeDesc shape;
			shape.Type = ShapeType::ConvexMesh;
			shape.Mesh.ConvexPoints = piece.Corners();
			add(shape);
		}
	}

	void PortalSystem::RebuildSurfaces(PhysicsWorld& world)
	{
		if (!world.IsMaterialValid(material))
		{
			PhysicsMaterialDesc desc;
			desc.StaticFriction = desc.DynamicFriction = 0.6f;
			material = world.CreateMaterial(desc);
		}

		for (std::uint32_t i = 0; i < surfaces.size(); ++i)
		{
			if (surfaces[i].Used)
			{
				BuildColliders(world, i);
			}
		}

		surfacesDirty = false;

		// Bodies asleep on a surface that just opened or closed have to notice.
		for (auto& [entity, traveller] : travellers)
		{
			glm::vec3 velocity(0.0f);

			if (world.GetLinearVelocity(traveller.Body, velocity))
			{
				world.SetLinearVelocity(traveller.Body, velocity, true);
			}
		}
	}

	entt::entity PortalSystem::FindEchoOwner(BodyHandle body) const
	{
		for (const auto& [entity, traveller] : travellers)
		{
			if (traveller.Echo.Body == body)
			{
				return entity;
			}
		}

		return entt::null;
	}

	void PortalSystem::Update(float dt)
	{
		for (auto& portal : portals)
		{
			portal.Age += dt;
			portal.Ripple *= std::exp(-dt * 3.5f);
		}
	}

	void PortalSystem::FixedUpdate()
	{
		PhysicsWorld* world = World();
		straddlers.clear();

		if (!world || world->IsSimulationInFlight())
		{
			return;
		}

		// While the holes are still there.
		LeaveOpenings(*world);

		if (surfacesDirty)
		{
			RebuildSurfaces(*world);
		}

		const float dt = static_cast<float>(scene.GetTime().FixedDelta);

		for (auto& [entity, traveller] : travellers)
		{
			traveller.Seen = false;
		}

		auto& registry = scene.GetRegistry();
		registry.view<Transform, Rigidbody>().each(
			[&](entt::entity entity, Transform& transform, Rigidbody& rigidbody)
			{
				PhysicsPose pose;

				if (rigidbody.type != MotionType::Dynamic || rigidbody.isTrigger || !rigidbody.body ||
					!world->GetBodyPose(rigidbody.body, pose))
				{
					return;
				}

				Traveller& traveller = travellers[entity];
				traveller.Seen = true;

				if (traveller.Body != rigidbody.body)
				{
					traveller.Body = rigidbody.body;
					traveller.LastCenter = pose.Position;
					DestroyCollider(world, traveller.Echo); // It may have another shape now.
				}

				glm::vec3 linear(0.0f);
				glm::vec3 angular(0.0f);
				world->GetLinearVelocity(rigidbody.body, linear);
				world->GetAngularVelocity(rigidbody.body, angular);

				// What the far side did to the echo during the last step happens to the body now.
				glm::vec3 echoLinear(0.0f);
				glm::vec3 echoAngular(0.0f);

				if (world->GetLinearVelocity(traveller.Echo.Body, echoLinear) &&
					world->GetAngularVelocity(traveller.Echo.Body, echoAngular))
				{
					const glm::quat back = glm::conjugate(traveller.EchoWarp.Rotation);
					const glm::vec3 linearChange = ClampLength(back * (echoLinear - traveller.EchoLinear), MaxEchoChange);
					const glm::vec3 angularChange = ClampLength(back * (echoAngular - traveller.EchoAngular), MaxEchoChange);

					if (glm::dot(linearChange, linearChange) + glm::dot(angularChange, angularChange) > 1.0e-8f)
					{
						linear += linearChange;
						angular += angularChange;
						world->SetLinearVelocity(rigidbody.body, linear);
						world->SetAngularVelocity(rigidbody.body, angular);
					}
				}

				// What was put elsewhere went through nothing on the way.
				if (glm::distance(traveller.LastCenter, pose.Position) > 1.0f + glm::length(linear) * 0.05f)
				{
					traveller.LastCenter = pose.Position;
				}

				const ShapeDesc shape = ScaledShape(rigidbody, glm::abs(transform.GetWorldScale(registry)));
				const bool carried = IsCarried && IsCarried(entity);

				if (const auto crossing = FindCrossing(traveller.LastCenter, pose.Position))
				{
					const PortalWarp warp = GetWarp(*crossing);
					const Portal& exit = portals[portals[*crossing].Link];
					pose.Position = warp.Point(pose.Position);
					pose.Rotation = glm::normalize(warp.Rotation * pose.Rotation);
					linear = warp.Vector(linear);
					angular = warp.Vector(angular);

					// Fast enough to clear the rim, or it would be back in at once.
					const float reach = ReachOf(shape, pose.Rotation, exit.Normal());

					if (!carried && exit.Normal().y > FacesUp
						&& glm::dot(linear, exit.Normal()) < std::sqrt(2.0f * Gravity * (reach + 0.2f)))
					{
						linear = PushedOut(exit, pose.Position, reach, linear);
					}

					world->SetBodyPose(rigidbody.body, pose);
					world->SetLinearVelocity(rigidbody.body, linear);
					world->SetAngularVelocity(rigidbody.body, angular);
					transform.WarpPhysicsPoses(warp.Matrix, warp.Rotation);
					Ripple(*crossing);
					Ripple(portals[*crossing].Link);

					if (OnTravel)
					{
						OnTravel(entity, *crossing);
					}
				}

				traveller.LastCenter = pose.Position;

				const auto touching = FindTouching(pose.Position, BoundingRadius(shape) + 0.05f);

				if (!touching)
				{
					traveller.Inside = 0.0f;
					DestroyCollider(world, traveller.Echo);
					return;
				}

				const Portal& opening = portals[*touching];

				if (!carried)
				{
					if (const glm::vec3 steered = Steered(opening, shape, pose, linear); steered != linear)
					{
						linear = steered;
						world->SetLinearVelocity(rigidbody.body, linear);
					}
				}

				if (const float reach = ReachOf(shape, pose.Rotation, opening.Normal());
					carried || opening.ToLocal(pose.Position).z > reach - 0.03f)
				{
					traveller.Inside = 0.0f;
				}
				else
				{
					traveller.Inside += dt;

					if (traveller.Inside > CaughtSeconds || (traveller.Inside > StuckSeconds && glm::length(linear) < StuckSpeed))
					{
						linear = PushedOut(opening, pose.Position, reach, linear);
						world->SetLinearVelocity(rigidbody.body, linear, true);
						traveller.Inside = -PushPause;
					}
				}

				const PortalWarp warp = GetWarp(*touching);
				const PhysicsPose echoPose{ warp.Point(pose.Position), glm::normalize(warp.Rotation * pose.Rotation) };

				// With the two openings close together it would push against its own body.
				const bool besideItself = glm::distance(echoPose.Position, pose.Position) < 2.0f * BoundingRadius(shape);
				const std::uint32_t echoMask =
					rigidbody.collision.Mask & ~EchoLayer & ~(besideItself ? rigidbody.collision.Layer : 0u);

				if (!world->IsBodyValid(traveller.Echo.Body) || traveller.EchoMask != echoMask)
				{
					DestroyCollider(world, traveller.Echo);
					traveller.EchoMask = echoMask;
					traveller.Echo.Shape = world->CreateShape(Inset(shape, EchoInset), material);

					if (traveller.Echo.Shape)
					{
						BodyDesc body;
						body.Shape = traveller.Echo.Shape;
						body.Pose = echoPose;
						body.UseGravity = false;
						body.Mass = rigidbody.mass;
						body.LinearDamping = 0.0f;
						body.AngularDamping = 0.0f;
						body.Collision.Layer = EchoLayer;
						body.Collision.Mask = echoMask;
						traveller.Echo.Body = world->CreateBody(body);
					}
				}

				traveller.EchoWarp = warp;
				traveller.EchoLinear = warp.Vector(linear);
				traveller.EchoAngular = warp.Vector(angular);

				if (world->IsBodyValid(traveller.Echo.Body))
				{
					world->SetBodyPose(traveller.Echo.Body, echoPose);
					world->SetLinearVelocity(traveller.Echo.Body, traveller.EchoLinear);
					world->SetAngularVelocity(traveller.Echo.Body, traveller.EchoAngular);
				}

				straddlers.push_back({ entity, *touching, warp });
			});

		for (auto it = travellers.begin(); it != travellers.end();)
		{
			if (it->second.Seen)
			{
				++it;
				continue;
			}

			DestroyCollider(world, it->second.Echo);
			it = travellers.erase(it);
		}
	}

	void PortalSystem::Clear()
	{
		PhysicsWorld* world = World();

		for (auto& [entity, traveller] : travellers)
		{
			DestroyCollider(world, traveller.Echo);
		}

		for (auto& surface : surfaces)
		{
			for (auto& collider : surface.Colliders)
			{
				DestroyCollider(world, collider);
			}
		}

		if (world)
		{
			world->DestroyMaterial(material);
		}

		material = {};
		travellers.clear();
		surfaces.clear();
		keepOuts.clear();
		freeSurfaces.clear();
		portals.clear();
		straddlers.clear();
		leaving.clear();
		surfacesDirty = false;
	}

} // namespace Engine
