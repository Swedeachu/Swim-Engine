#include "Engine/Systems/Portals/PortalCharacter.h"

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

		constexpr float Gravity = 9.81f;
		constexpr float WalkSpeed = 5.2f;
		constexpr float CrouchSpeed = 2.4f;
		constexpr float CrouchRate = 2.4f; // How fast the half height changes, m/s.
		constexpr float CarryResponse = 7.0f;
		constexpr float CarrySteer = 4.4f;	   // Across a carrying stream.
		constexpr float CarryPull = 6.0f;	   // Toward its middle, m/s, from CarryNear on.
		constexpr float CarryNear = 0.6f;
		constexpr float CarryAhead = 0.09f;	   // Seconds: it is drawn in by where it will be then.
		constexpr float CarryHighest = 0.45f;  // Above the middle, for going up.
		constexpr float FlySpeed = WalkSpeed * 3.0f;
		constexpr float FastSpeed = 15.0f;
		constexpr float FastAcceleration = 13.0f;
		constexpr float FastTurning = 26.0f; // Against the way it goes, or across it.
		constexpr float FastGlide = 0.35f;
		constexpr float GlideResponse = 1.2f;
		constexpr float BounceSpeed = 12.5f; // At least: about 8 m up.
		constexpr float MaxBounce = 26.0f;
		constexpr float BounceContact = 2.5f;
		constexpr float WallBounceUp = 5.2f;
		constexpr float WallBounceOut = 5.5f;
		constexpr float GroundResponse = 11.0f; // 1/s toward the wanted velocity.
		constexpr float AirSpeed = 2.6f;		// Steering adds no more than this along the stick.
		constexpr float AirAcceleration = 14.0f;
		constexpr float JumpHeight = 1.1f;
		constexpr float MaxSpeed = 45.0f;
		constexpr float CoyoteTime = 0.1f;
		constexpr float Skin = 0.01f;
		constexpr float SnapDistance = 0.22f;
		constexpr float WalkableNormal = 0.7f;
		constexpr float HoldDistance = 1.75f;
		constexpr float HoldDrop = 0.28f;	   // Below the aim, so it can be seen past.
		constexpr float HoldDownReach = 0.35f; // Further out when looking down, clear of the feet.
		constexpr float HoldHop = 0.38f;
		constexpr float HoldBreakDistance = 2.6f;
		constexpr float PushMass = 40.0f;

		constexpr float GuideSeconds = 0.55f;	// How far ahead an opening is noticed.
		constexpr float GuideReach = 1.25f;		// How much wider than it is it may be aimed at.
		constexpr float GuideSpeed = 2.8f;		// Sideways, m/s.
		constexpr float GuideFallSpeed = 7.0f;	// The same when falling fast into a floor.
		// Dropping into a floor, or flung up under a ceiling, without steering.
		constexpr float DiveSpeed = 4.5f;
		constexpr float DiveSeconds = 1.7f;
		constexpr float DiveReach = 1.6f; // Of the opening up close, more from further away.
		constexpr float DiveWiden = 0.9f; // Per second.
		constexpr float DiveLook = 0.6f;  // How far down the view has to point.
		constexpr float EyeClearance = 0.06f;

		constexpr float LeavePush = 2.0f;  // m/s, out of a portal that changed.
		constexpr float FloorExit = 6.1f;  // At least, out of a floor,
		constexpr float SlantExit = 4.5f;  // and out of a slanted panel (the solver has this too).
		constexpr float AheadReach = 1.4f; // How much wider than it is a portal counts when looking ahead: it draws one in.

		float AngleOf(const glm::quat& rotation)
		{
			return 2.0f * std::acos(std::clamp(std::abs(rotation.w), 0.0f, 1.0f));
		}

		glm::quat YawPitch(float yaw, float pitch)
		{
			return glm::angleAxis(glm::radians(yaw), glm::vec3(0, 1, 0)) * glm::angleAxis(glm::radians(pitch), glm::vec3(1, 0, 0));
		}

		bool IsHorizontal(const Portal& portal)
		{
			return std::abs(portal.Normal().y) > 0.7f;
		}

	} // namespace

	ShapeDesc PortalCharacter::Capsule(float halfHeight, float shrink)
	{
		ShapeDesc shape;
		shape.Type = ShapeType::Capsule;
		shape.Capsule.Radius = Radius - shrink;
		shape.Capsule.HalfHeight = halfHeight;
		return shape;
	}

	void PortalCharacter::Spawn(const glm::vec3& feet, float yawDegrees)
	{
		halfHeight = previousHalfHeight = viewHalfHeight = StandHalfHeight;
		carry.reset();
		ride.reset();
		center = previousCenter = viewCenter = freeCenter = feet + glm::vec3(0.0f, StandFootOffset + Skin, 0.0f);
		velocity = shift = glm::vec3(0.0f);
		tilt = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		StartEase();
		events = {};
		groundSurface = PortalSystem::None;
		groundBody = {};
		launched = bounced = false;
		groundFeel = SurfaceFeel::Plain;
		glide = 0.0f;
		bodyToEye = bodyWarp = glm::mat4(1.0f);
		eyeWarp.reset();
		eyePortal.reset();
		yaw = yawDegrees;
		pitch = 0.0f;
		grounded = false;
		held = entt::null;
	}

	void PortalCharacter::Look(float yawDegrees, float pitchDegrees)
	{
		yaw = std::remainder(yaw + yawDegrees, 360.0f);
		pitch = std::clamp(pitch + pitchDegrees, -89.0f, 89.0f);
	}

	glm::quat PortalCharacter::ViewRotation() const
	{
		return glm::normalize(tilt * YawPitch(yaw, pitch));
	}

	PortalCharacter::Events PortalCharacter::TakeEvents()
	{
		return std::exchange(events, {});
	}

	void PortalCharacter::StartEase()
	{
		tiltFrom = tilt;
		shiftFrom = shift;
		easeTime = 0.0f;
		// A bigger turn takes longer, so none of them is a snap.
		easeDuration = 0.24f + 0.42f * AngleOf(tilt) / 3.1415927f;
	}

	std::optional<PortalCharacter::Contact> PortalCharacter::Sweep(const glm::vec3& direction, float distance, std::uint32_t layers) const
	{
		const auto* world = scene.GetPhysicsWorld();
		std::optional<Contact> nearest;

		if (!world)
		{
			return nearest;
		}

		const CollisionLayer filter{ Layers.World, layers };
		SweepHit hit;
		const auto surfaceOf = [](const SweepHit& found)
		{
			return found.UserData > 0 ? static_cast<std::uint32_t>(found.UserData - 1) : PortalSystem::None;
		};

		// Already touching, a sweep reports no useful normal: a slimmer capsule still does.
		for (const float shrink : { 0.0f, 0.03f })
		{
			nearest.reset();

			if (world->Sweep(Capsule(halfHeight, shrink), { center, glm::quat(1, 0, 0, 0) }, direction, distance, hit, filter))
			{
				nearest = Contact{ std::max(hit.Distance - shrink, 0.0f), hit.Normal, hit.Body, glm::quat(1, 0, 0, 0),
					surfaceOf(hit) };
			}

			if (!nearest || hit.Distance > 0.0f)
			{
				break;
			}
		}

		const auto touching = portals.FindTouching(center, GetFootOffset());

		if (!touching)
		{
			return nearest;
		}

		// Past the opening the capsule is stood in for by the largest balls that fit in the
		// part of it beyond the plane. They never reach back to the wall around the exit,
		// which the rest of the capsule, still on this side, must not collide with.
		const auto& portal = portals.GetPortals()[*touching];
		const auto warp = portals.GetWarp(*touching);
		const glm::vec3 farDirection = warp.Vector(direction);

		for (const float offset : { -halfHeight, 0.0f, halfHeight })
		{
			const glm::vec3 local = portal.ToLocal(center + glm::vec3(0.0f, offset, 0.0f));
			const float depth = std::min(Radius - local.z, 2.0f * Radius);

			if (depth < 0.04f || !PortalSystem::InsideHole(glm::vec2(local), portal.HalfExtents))
			{
				continue;
			}

			const bool whole = depth >= 2.0f * Radius;
			ShapeDesc ball;
			ball.Type = ShapeType::Sphere;
			ball.Sphere.Radius = depth * 0.5f * 0.97f;
			const glm::vec3 point = portal.ToWorld({ local.x, local.y, whole ? local.z : -depth * 0.5f });

			if (world->Sweep(ball, { warp.Point(point), glm::quat(1, 0, 0, 0) }, farDirection, distance, hit, filter) &&
				(!nearest || hit.Distance < nearest->Distance))
			{
				nearest = Contact{ hit.Distance, glm::conjugate(warp.Rotation) * hit.Normal, hit.Body, warp.Rotation,
					surfaceOf(hit) };
			}
		}

		return nearest;
	}

	glm::vec3 PortalCharacter::FitInside(const Portal& portal, const glm::vec3& point) const
	{
		// The standing capsule's outline on the portal's plane: a circle in a floor or
		// ceiling, a tall rounded box in a wall.
		std::array<glm::vec3, 8> outline;

		for (std::size_t i = 0; i < outline.size(); ++i)
		{
			const float angle = (float(i) + 0.5f) * 0.7853982f;
			const float c = std::cos(angle) * (Radius + 0.03f);
			const float s = std::sin(angle);
			outline[i] = glm::conjugate(portal.Rotation) *
				(IsHorizontal(portal)
						? glm::vec3(c, 0.0f, s * (Radius + 0.03f))
						: portal.Rotation * glm::vec3(c, 0.0f, 0.0f) + glm::vec3(0.0f, s * (GetFootOffset() + 0.02f), 0.0f));
		}

		// Each axis on its own, so being off to one side is not answered with a lift.
		constexpr int Steps = 16;
		glm::vec3 local = portal.ToLocal(point);
		const glm::vec2 start(local);
		glm::vec2 best(0.0f);
		float bestMove = glm::dot(start, start);

		for (int y = 0; y <= Steps; ++y)
		{
			for (int x = 0; x <= Steps; ++x)
			{
				const glm::vec2 candidate = start * glm::vec2(1.0f - float(x) / Steps, 1.0f - float(y) / Steps);
				const glm::vec2 move = candidate - start;

				if (glm::dot(move, move) < bestMove &&
					std::all_of(outline.begin(), outline.end(),
						[&](const glm::vec3& edge)
						{
							return PortalSystem::InsideHole(candidate + glm::vec2(edge), portal.HalfExtents);
						}))
				{
					best = candidate;
					bestMove = glm::dot(move, move);
				}
			}
		}

		return portal.ToWorld({ best.x, best.y, local.z });
	}

	void PortalCharacter::Nudge(const glm::vec3& step)
	{
		const float length = glm::length(step);

		if (length < 1.0e-5f)
		{
			return;
		}

		const glm::vec3 direction = step / length;
		const auto contact = Sweep(direction, length + Skin, mask);
		const glm::vec3 move = direction * (contact ? std::clamp(contact->Distance - Skin, 0.0f, length) : length);

		if (!portals.FindCrossing(center, center + move))
		{
			center += move;
		}
	}

	bool PortalCharacter::IsOverFloorOpening() const
	{
		for (std::uint32_t i = 0; i < portals.GetPortals().size(); ++i)
		{
			const auto& portal = portals.GetPortals()[i];

			if (portals.IsOpen(i) && portal.Normal().y > 0.7f)
			{
				const glm::vec3 local = portal.ToLocal(center);

				if (local.z > 0.0f && local.z < GetFootOffset() + 0.06f &&
					PortalSystem::InsideHole(glm::vec2(local), portal.HalfExtents))
				{
					return true;
				}
			}
		}

		return false;
	}

	bool PortalCharacter::SlipIn(const glm::vec3& direction)
	{
		for (std::uint32_t i = 0; i < portals.GetPortals().size(); ++i)
		{
			if (!portals.IsOpen(i))
			{
				continue;
			}

			const auto& portal = portals.GetPortals()[i];
			const glm::vec3 local = portal.ToLocal(center);
			const float reach = IsHorizontal(portal) ? GetFootOffset() : Radius;

			// On the way in or out, not past it.
			if (std::abs(local.z) > reach + 0.1f || std::abs(glm::dot(direction, portal.Normal())) < 0.2f ||
				!PortalSystem::InsideHole(glm::vec2(local), portal.HalfExtents * 1.1f))
			{
				continue;
			}

			const glm::vec3 offset = FitInside(portal, center) - center;
			const float length = glm::length(offset);

			if (length < 0.002f || length > 0.5f)
			{
				continue;
			}

			const glm::vec3 before = center;
			Nudge(offset * std::min(1.0f, 0.06f / length));
			return glm::distance(before, center) > 1.0e-3f;
		}

		return false;
	}

	void PortalCharacter::Guide(float dt, const glm::vec3& wish)
	{
		glm::vec3 offset(0.0f);
		const bool steering = glm::dot(wish, wish) > 0.04f;
		const float lookY = (ViewRotation() * glm::vec3(0, 0, -1)).y;
		float soonest = DiveSeconds;
		bool found = false;
		float limit = GuideSpeed;

		for (std::uint32_t i = 0; i < portals.GetPortals().size(); ++i)
		{
			if (!portals.IsOpen(i))
			{
				continue;
			}

			const auto& portal = portals.GetPortals()[i];
			const bool horizontal = IsHorizontal(portal);
			const float reach = horizontal ? GetFootOffset() : Radius;
			const glm::quat toLocal = glm::conjugate(portal.Rotation);
			const glm::vec3 speed = toLocal * velocity;
			const glm::vec3 pull = grounded ? glm::vec3(0.0f) : toLocal * glm::vec3(0.0f, -Gravity, 0.0f);
			glm::vec3 arrival = portal.ToLocal(center);
			const float gap = arrival.z - reach;
			const bool dive = horizontal && !grounded && !steering && speed.z < -DiveSpeed &&
				(portal.Normal().y < 0.0f || lookY < -DiveLook);
			float time = 0.0f;

			if (gap > 0.02f)
			{
				// When its near side gets there: gap + speed t + pull t^2 / 2 = 0.
				const float a = 0.5f * pull.z;

				if (std::abs(a) < 0.5f)
				{
					if (speed.z > -0.8f)
					{
						continue;
					}

					time = gap / -speed.z;
				}
				else
				{
					const float root = speed.z * speed.z - 4.0f * a * gap;

					if (root < 0.0f)
					{
						continue;
					}

					time = (-speed.z - std::sqrt(root)) / (2.0f * a);
				}

				if (time < 0.0f || time > std::min(soonest, dive ? DiveSeconds : GuideSeconds))
				{
					continue;
				}

				arrival += glm::vec3(speed.x, speed.y, 0.0f) * time + glm::vec3(pull.x, pull.y, 0.0f) * (0.5f * time * time);

				if (!PortalSystem::InsideHole(
						glm::vec2(arrival), portal.HalfExtents * (dive ? DiveReach + DiveWiden * time : GuideReach)))
				{
					continue;
				}
			}
			else if (arrival.z < 0.0f || !PortalSystem::InsideHole(glm::vec2(arrival), portal.HalfExtents) ||
				(horizontal && speed.z > 0.5f))
			{
				continue;
			}

			const glm::vec3 point = portal.ToWorld(arrival);
			offset = FitInside(portal, point) - point;
			soonest = time;
			limit = horizontal && !grounded ? std::clamp(-speed.z * 0.5f, GuideSpeed, GuideFallSpeed) : GuideSpeed;
			found = true;
		}

		const float length = glm::length(offset);

		if (!found || length < 0.002f || glm::dot(wish, offset) < -0.35f * length)
		{
			return;
		}

		const float speed = std::min(length / std::max(soonest, dt), limit);
		Nudge(offset * std::min(speed * dt / length, 1.0f));
	}

	void PortalCharacter::Teleport(std::uint32_t index)
	{
		const auto warp = portals.GetWarp(index);
		const std::uint32_t exitIndex = portals.GetPortals()[index].Link;
		const auto& exit = portals.GetPortals()[exitIndex];
		const glm::vec3 up(0.0f, GetEyeHeight(), 0.0f);
		const glm::vec3 eyeBefore = warp.Point(center + up + shift);
		const glm::quat viewBefore = glm::normalize(warp.Rotation * ViewRotation());
		const glm::vec3 mapped = warp.Point(center);

		center = FitInside(exit, mapped);
		previousCenter = warp.Point(previousCenter) + (center - mapped);
		velocity = warp.Vector(velocity);

		// Enough to clear the rim instead of falling straight back in.
		if (exit.Normal().y > 0.7f)
		{
			velocity.y = std::max(velocity.y, FloorExit);
		}
		else if (exit.Normal().y > 0.5f)
		{
			velocity += exit.Normal() * std::max(SlantExit - glm::dot(velocity, exit.Normal()), 0.0f);
		}

		freeCenter = center;

		// The same view, as upright yaw and pitch plus a tilt that eases out. Two ways to be
		// upright again: keep the aim and roll, or keep the way the head points and pitch over
		// the top. Out of a floor the view can be upside down: looking steeply up, the pitch is
		// a small move where the roll would spin the whole room.
		const glm::vec3 forward = viewBefore * glm::vec3(0, 0, -1);
		const float steep = forward.y > 0.0f ? 1.0f : -1.0f;
		const glm::vec3 over = viewBefore * glm::vec3(0, 1, 0) * -steep;
		const auto upright = [&](const glm::vec3& heading, float newPitch)
		{
			yaw = glm::degrees(std::atan2(-heading.x, -heading.z));
			pitch = std::clamp(newPitch, -89.0f, 89.0f);
			tilt = glm::normalize(viewBefore * glm::conjugate(YawPitch(yaw, pitch)));
		};
		const bool canRoll = glm::dot(glm::vec2(forward.x, forward.z), glm::vec2(forward.x, forward.z)) > 1.0e-3f;
		const bool canPitch = glm::dot(glm::vec2(over.x, over.z), glm::vec2(over.x, over.z)) > 1.0e-3f;

		if (canPitch)
		{
			upright(over, 89.0f * steep);
		}

		if (const float pitched = canPitch ? AngleOf(tilt) : 1.0e6f; canRoll)
		{
			upright(forward, glm::degrees(std::asin(std::clamp(forward.y, -1.0f, 1.0f))));

			if (canPitch && pitched < AngleOf(tilt) * 0.5f)
			{
				upright(over, 89.0f * steep);
			}
		}

		shift = eyeBefore - (center + up);
		StartEase();
		bodyWarp = warp.Matrix * bodyWarp;
		grounded = false;
		coyote = 0.0f;
		events.Entered = index;
		portals.Ripple(index);
		portals.Ripple(exitIndex);
	}

	bool PortalCharacter::Translate(const glm::vec3& step, glm::vec3* rest)
	{
		float t = 1.0f;
		const auto crossing = portals.FindCrossing(center, center + step, &t);

		if (!crossing)
		{
			center += step;
			return false;
		}

		const auto warp = portals.GetWarp(*crossing);
		// Just past the plane, so it comes out in front of the exit. What is left of the
		// step is swept on that side.
		center += step * t - portals.GetPortals()[*crossing].Normal() * 0.002f;
		Teleport(*crossing);

		if (rest)
		{
			*rest = warp.Vector(*rest + step * (1.0f - t));
		}

		return true;
	}

	void PortalCharacter::Push(const Contact& contact, float speed)
	{
		auto* world = scene.GetPhysicsWorld();
		float mass = 0.0f;

		// Static bodies have no mass to push.
		if (world && speed > 0.0f && world->GetMass(contact.Body, mass) && mass > 0.0f)
		{
			world->AddForce(
				contact.Body, contact.ToHit * -contact.Normal * (std::min(mass, PushMass) * speed * 0.35f), ForceMode::Impulse);
		}
	}

	void PortalCharacter::Slide(glm::vec3 delta)
	{
		std::optional<glm::vec3> firstPlane;
		int slips = 0;

		for (int i = 0; i < 9; ++i)
		{
			const float length = glm::length(delta);

			if (length < 1.0e-5f)
			{
				return;
			}

			const glm::vec3 direction = delta / length;
			const auto contact = Sweep(direction, length + Skin, mask);

			if (!contact)
			{
				glm::vec3 rest(0.0f);

				if (Translate(delta, &rest))
				{
					delta = rest;
					firstPlane.reset();
					continue;
				}

				return;
			}

			const float travel = std::clamp(contact->Distance - Skin, 0.0f, length);
			glm::vec3 rest = delta - direction * travel;

			if (Translate(direction * travel, &rest))
			{
				delta = rest;
				firstPlane.reset();
				continue;
			}

			if (slips < 3 && SlipIn(direction))
			{
				++slips;
				delta = rest;
				continue;
			}

			const glm::vec3 normal = contact->Normal;
			const float into = -glm::dot(velocity, normal);

			if (!grounded && !bounced && into > BounceContact && std::abs(normal.y) < 0.6f && FindFeel &&
				contact->Surface != PortalSystem::None && halfHeight > StandHalfHeight - 0.05f &&
				AngleOf(contact->ToHit) < 0.01f && FindFeel(contact->Surface, center - normal * (Radius + Skin), normal) == SurfaceFeel::Bouncy)
			{
				velocity += normal * (into + std::max(into, WallBounceOut));
				velocity.y = std::max(velocity.y, WallBounceUp);
				events.Bounced = std::max(into, WallBounceOut);
				bounced = launched = true;
				return;
			}

			Push(*contact, into);

			if (std::abs(normal.y) < 0.6f)
			{
				events.Bumped = std::max(events.Bumped, into);
			}

			velocity += normal * std::max(into, 0.0f);
			rest -= normal * std::min(glm::dot(rest, normal), 0.0f);

			if (firstPlane && glm::dot(rest, *firstPlane) < 0.0f)
			{
				// Along the crease between the two.
				const glm::vec3 crease = glm::cross(*firstPlane, normal);
				const float size = glm::dot(crease, crease);
				rest = size > 1.0e-6f ? crease * (glm::dot(rest, crease) / size) : glm::vec3(0.0f);
			}

			firstPlane = normal;
			delta = rest;
		}
	}

	void PortalCharacter::Unstick()
	{
		const auto* world = scene.GetPhysicsWorld();
		std::array<OverlapHit, 1> hits;
		const CollisionLayer filter{ Layers.World, SolidLayers() };
		const auto blocked = [&](const glm::vec3& at)
		{
			return world->Overlap(Capsule(halfHeight, 0.02f), { at, glm::quat(1, 0, 0, 0) }, hits, filter) > 0;
		};

		if (!blocked(center))
		{
			freeCenter = center;
			return;
		}

		// Rifts count as walls here. What moves does not.
		const auto isReachable = [&](const glm::vec3& at)
		{
			const glm::vec3 way = at - freeCenter;
			const float length = glm::length(way);
			const auto hit = length > 1.0e-3f
				? portals.Raycast(freeCenter, way / length, length, { Layers.World, Layers.World }, false)
				: std::nullopt;
			return !hit || hit->Surface == PortalSystem::None;
		};
		const auto moveTo = [&](const glm::vec3& at)
		{
			shift += center - at;
			StartEase();
			previousCenter += at - center;
			center = freeCenter = at;
		};

		// A platform, a door or a wall that closed around the body: the nearest free spot, out
		// of the portal it is in rather than anywhere else.
		std::vector<glm::vec3> directions{ { 0, 1, 0 }, { 1, 0, 0 }, { -1, 0, 0 }, { 0, 0, 1 }, { 0, 0, -1 }, { 0, -1, 0 } };

		if (const auto touching = portals.FindTouching(center, GetFootOffset()))
		{
			directions.insert(directions.begin(), portals.GetPortals()[*touching].Normal());
		}

		for (const float distance : { 0.03f, 0.08f, 0.18f, 0.35f, 0.6f, 1.0f, 1.6f, 2.4f })
		{
			for (const glm::vec3& direction : directions)
			{
				if (const glm::vec3 candidate = center + direction * distance; !blocked(candidate) && isReachable(candidate))
				{
					moveTo(candidate);
					return;
				}
			}
		}

		// Back where it came from.
		if (!blocked(freeCenter))
		{
			moveTo(freeCenter);
		}
	}

	void PortalCharacter::Leave(const Portal& rift, bool closed)
	{
		const auto* world = scene.GetPhysicsWorld();
		const glm::vec3 normal = rift.Normal();
		const glm::vec3 local = rift.ToLocal(center);
		const float reach = Radius + halfHeight * std::abs(normal.y);

		// The rim can be stood on with the middle outside of it.
		if (!world || flying || ride || local.z < -0.05f || local.z > reach
			|| !PortalSystem::InsideHole(glm::vec2(local), rift.HalfExtents * 1.15f))
		{
			return;
		}

		// Not up out of floors: shooting at one's feet would be a way to climb.
		if (normal.y < 0.7f)
		{
			velocity += normal * std::max(LeavePush - glm::dot(velocity, normal), 0.0f);
		}
		else if (closed)
		{
			velocity.y = std::max(velocity.y, 0.0f);
		}

		if (!closed)
		{
			return;
		}

		// As far as there is room. The hole is still there: a thin ball does not meet its rim.
		ShapeDesc ball;
		ball.Type = ShapeType::Sphere;
		ball.Sphere.Radius = 0.15f;
		float distance = reach + Skin - local.z;
		SweepHit hit;

		if (world->Sweep(ball, { center, glm::quat(1, 0, 0, 0) }, normal, distance + reach, hit, { Layers.World, SolidLayers() }))
		{
			distance = std::clamp(hit.Distance + ball.Sphere.Radius - reach, 0.0f, distance);
		}

		const glm::vec3 step = normal * distance;
		freeCenter = rift.ToWorld({ local.x, local.y, std::max(local.z, 0.02f) });
		shift -= step;
		StartEase();
		previousCenter += step;
		center += step;
	}

	PortalCharacter::Forecast PortalCharacter::LookAhead(int steps) const
	{
		Forecast forecast;
		glm::vec3 at = center;
		glm::vec3 moving = velocity;

		for (int i = 0; i < steps; ++i)
		{
			moving.y -= Gravity * AheadStep;

			if (const float speed = glm::length(moving); speed > MaxSpeed)
			{
				moving *= MaxSpeed / speed;
			}

			const glm::vec3 step = moving * AheadStep;
			const glm::vec3 next = at + step;
			std::optional<std::uint32_t> entered;

			for (std::uint32_t k = 0; k < portals.GetPortals().size() && !entered; ++k)
			{
				const auto& rift = portals.GetPortals()[k];
				const glm::vec3 a = rift.ToLocal(at);
				const glm::vec3 b = rift.ToLocal(next);

				if (portals.IsOpen(k) && a.z >= 0.0f && b.z < 0.0f
					&& PortalSystem::InsideHole(
						glm::vec2(glm::mix(a, b, a.z / (a.z - b.z))), rift.HalfExtents * AheadReach))
				{
					entered = k;
				}
			}

			if (entered)
			{
				// Guided to its middle by then.
				const auto& exit = portals.GetPortals()[portals.GetPortals()[*entered].Link];
				moving = portals.GetWarp(*entered).Vector(moving);
				at = exit.Position + exit.Normal() * 0.05f;
			}
			else
			{
				const float length = glm::length(step);

				if (length > 1.0e-4f && portals.Raycast(at, step / length, length, { Layers.World, SolidLayers() }, false))
				{
					forecast.Lands = true;
					break;
				}

				at = next;
			}

			forecast.Speeds.push_back(glm::length(moving));
		}

		return forecast;
	}

	void PortalCharacter::UpdateHeight(float dt, bool crouch)
	{
		const auto* world = scene.GetPhysicsWorld();
		previousHalfHeight = halfHeight;
		const float target = crouch ? CrouchHalfHeight : StandHalfHeight;

		if (std::abs(target - halfHeight) < 1.0e-4f)
		{
			return;
		}

		// Where the centre goes: away from the feet (they stay), or toward them.
		const auto centerFor = [&](float height, bool feetStay)
		{
			return center + glm::vec3(0.0f, (height - halfHeight) * (feetStay ? 1.0f : -1.0f), 0.0f);
		};
		const auto fits = [&](float height, bool feetStay)
		{
			std::array<OverlapHit, 1> hits;
			const glm::vec3 at = centerFor(height, feetStay);
			return !portals.FindCrossing(center, at) &&
				world->Overlap(Capsule(height, 0.02f), { at, glm::quat(1, 0, 0, 0) }, hits, { Layers.World, mask }) == 0;
		};
		bool feetStay = grounded;

		if (!crouch)
		{
			// Room for all of it, or it stays down.
			if (!fits(StandHalfHeight, feetStay))
			{
				feetStay = !feetStay;

				if (grounded || !fits(StandHalfHeight, feetStay))
				{
					return;
				}
			}
		}

		const float change = std::clamp(target - halfHeight, -CrouchRate * dt, CrouchRate * dt);
		const glm::vec3 at = centerFor(halfHeight + change, feetStay);

		if (!portals.FindCrossing(center, at))
		{
			center = at;
			halfHeight += change;
		}
	}

	void PortalCharacter::FixedUpdate(float dt, const Input& input)
	{
		auto* world = scene.GetPhysicsWorld();

		if (!world || dt <= 0.0f)
		{
			return;
		}

		previousCenter = center;

		if (flying || ride)
		{
			glm::vec3 wish = YawPitch(yaw, pitch) * glm::vec3(input.Move.x, 0.0f, -input.Move.y);
			wish.y += float(input.JumpHeld) - float(input.Crouch);
			const float amount = glm::length(wish);
			velocity = !flying ? (*ride - center) / dt : amount > 1.0f ? wish * (FlySpeed / amount) : wish * FlySpeed;
			center += velocity * dt;
			freeCenter = center;
			carry.reset();
			ride.reset();
			grounded = launched = false;
			groundSurface = PortalSystem::None;
			groundBody = {};
			groundFeel = SurfaceFeel::Plain;
			jumpBuffer = coyote = 0.0f;
			MoveHeld(dt);
			return;
		}

		Unstick();

		// A prop inside the capsule would stop every sweep at zero: while one is, or while
		// carrying something, props do not block.
		std::array<OverlapHit, 4> props;
		const CollisionLayer propFilter{ Layers.World, Layers.Props };
		const bool insideProp = world->Overlap(Capsule(halfHeight, 0.005f), { center, glm::quat(1, 0, 0, 0) }, props, propFilter) > 0;
		mask = insideProp || held != entt::null ? SolidLayers() : SolidLayers() | Layers.Props;

		UpdateHeight(dt, input.Crouch);
		const bool carriedByBeam = carry.has_value();
		grounded = grounded && !carriedByBeam;

		jumpBuffer = std::max(jumpBuffer - dt, 0.0f);
		coyote = grounded ? CoyoteTime : std::max(coyote - dt, 0.0f);

		const glm::quat heading = glm::angleAxis(glm::radians(yaw), glm::vec3(0, 1, 0));
		glm::vec3 wish = heading * glm::vec3(input.Move.x, 0.0f, -input.Move.y);

		if (glm::dot(wish, wish) > 1.0f)
		{
			wish = glm::normalize(wish);
		}

		glm::vec3 carried(0.0f);

		if (carriedByBeam)
		{
			const auto isAcross = [&](const glm::vec3& v)
			{
				return v - carry->Axis * glm::dot(v, carry->Axis);
			};

			// From where it is going to be, so it settles in the middle instead of swinging
			// around it.
			const glm::vec3 inward = carry->ToMiddle - isAcross(velocity) * CarryAhead;
			const float away = glm::length(inward);
			const glm::vec3 drawn = away > 1.0e-3f ? inward / away * (CarryPull * std::min(away / CarryNear, 1.0f)) : glm::vec3(0.0f);

			const glm::vec3 view = YawPitch(yaw, pitch) * glm::vec3(0, 0, -1);
			glm::vec3 steer = isAcross(YawPitch(yaw, pitch) * glm::vec3(input.Move.x, 0.0f, -input.Move.y));

			if (steer.y > 0.0f && std::abs(carry->Axis.y) < 0.7f && carry->ToMiddle.y < -CarryHighest)
			{
				steer.y = 0.0f;
			}

			// Looking along the stream is riding it, not leaving it.
			const float along = std::abs(glm::dot(view, carry->Axis));
			const float control = 1.0f - 0.75f * glm::smoothstep(0.86f, 1.0f, along);
			const float amount = std::min(glm::length(steer), 1.0f);
			// Full steering takes the place of the pull.
			const glm::vec3 wanted = amount > 0.05f
				? glm::normalize(steer) * (amount * CarrySteer * control) + drawn * (1.0f - amount * control)
				: drawn;
			velocity += (carry->Velocity + wanted - velocity) * (1.0f - std::exp(-CarryResponse * dt));
			launched = false;
			jumpBuffer = coyote = 0.0f;
		}
		else if (grounded)
		{
			if (const auto ground = Sweep({ 0, -1, 0 }, SnapDistance, mask); ground && GroundVelocity)
			{
				carried = glm::conjugate(ground->ToHit) * GroundVelocity(ground->Body);
			}

			const float blend = 1.0f - std::exp(-GroundResponse * dt);
			const float speed = glm::mix(CrouchSpeed, WalkSpeed, (halfHeight - CrouchHalfHeight) / (StandHalfHeight - CrouchHalfHeight));
			const glm::vec3 level(velocity.x, 0.0f, velocity.z);
			const bool steering = glm::dot(wish, wish) > 0.01f;

			if (groundFeel == SurfaceFeel::Fast && halfHeight > StandHalfHeight - 0.05f)
			{
				// Faster and faster, and quick to turn; without steering it coasts.
				const glm::vec3 change = wish * FastSpeed - level;
				const float size = glm::length(change);
				const bool ahead = glm::dot(change, level) > 0.8f * size * glm::length(level);
				const float rate = !steering ? FastAcceleration * 0.35f : ahead || glm::length(level) < WalkSpeed ? FastAcceleration : FastTurning;
				velocity += change * (size > 1.0e-4f ? std::min(rate * dt / size, 1.0f) : 0.0f);
				glide = FastGlide;
			}
			else
			{
				// What is left of that speed fades.
				glide = std::max(glide - dt, 0.0f);
				const bool fast = glide > 0.0f && steering && glm::length(level) > speed;
				const float amount = fast ? 1.0f - std::exp(-GlideResponse * dt) : blend;
				velocity.x += (wish.x * speed - velocity.x) * amount;
				velocity.z += (wish.z * speed - velocity.z) * amount;
			}
		}
		else if (const float amount = glm::length(wish); amount > 0.01f)
		{
			// Steers without limiting how fast a fling goes.
			const glm::vec3 direction = wish / amount;
			const float missing = AirSpeed * amount - glm::dot(velocity, direction);
			velocity += direction * std::clamp(missing, 0.0f, AirAcceleration * dt);
		}

		bool jumped = false;

		if (jumpBuffer > 0.0f && coyote > 0.0f)
		{
			velocity += glm::vec3(carried.x, 0.0f, carried.z);
			const bool springs = groundFeel == SurfaceFeel::Bouncy && !input.Crouch;
			velocity.y = (springs ? BounceSpeed : std::sqrt(2.0f * Gravity * JumpHeight)) + std::max(carried.y, 0.0f);
			launched = springs;
			events.Bounced = springs ? BounceSpeed : events.Bounced;
			carried = glm::vec3(0.0f);
			jumpBuffer = coyote = 0.0f;
			grounded = false;
			jumped = true;
			events.Jumped = true;
		}

		const bool wasGrounded = grounded;
		// Letting go early makes a lower jump.
		const float pull = velocity.y > 0.0f && !input.JumpHeld && !grounded && !launched && velocity.y < 4.7f ? 1.35f : 1.0f;

		if (!carriedByBeam)
		{
			velocity.y -= Gravity * pull * dt;
		}

		carry.reset();

		if (const float speed = glm::length(velocity); speed > MaxSpeed)
		{
			velocity *= MaxSpeed / speed;
		}

		if (glm::dot(carried, carried) > 0.0f)
		{
			Slide(carried * dt);
		}

		const glm::mat4 before = bodyWarp;
		const float fall = -velocity.y;
		bounced = false;
		Slide(velocity * dt);
		const bool crossed = bodyWarp != before;
		grounded = false;
		groundSurface = PortalSystem::None;
		groundBody = {};
		groundFeel = SurfaceFeel::Plain;

		if (!jumped && !crossed && !bounced && !carriedByBeam && velocity.y < 1.0f && !IsOverFloorOpening())
		{
			const float probe = wasGrounded ? SnapDistance : Skin * 3.0f;

			if (const auto ground = Sweep({ 0, -1, 0 }, probe, mask); ground && ground->Normal.y > WalkableNormal)
			{
				const glm::vec3 drop(0.0f, -std::max(ground->Distance - Skin, 0.0f), 0.0f);

				// Never down through a floor opening by snapping.
				if (!portals.FindCrossing(center, center + drop))
				{
					center += drop;
					velocity.y = std::max(velocity.y, 0.0f);
					grounded = true;
					groundSurface = ground->Surface;
					groundBody = ground->Body;
					launched = false;

					if (FindFeel && groundSurface != PortalSystem::None && AngleOf(ground->ToHit) < 0.01f)
					{
						groundFeel = FindFeel(groundSurface, center - glm::vec3(0.0f, GetFootOffset() + Skin, 0.0f), ground->Normal);
					}
					else if (FindBodyFeel && groundSurface == PortalSystem::None)
					{
						groundFeel = FindBodyFeel(groundBody);
					}

					if (!wasGrounded && groundFeel == SurfaceFeel::Bouncy && fall > BounceContact && !input.Crouch)
					{
						velocity.y = std::clamp(fall, BounceSpeed, MaxBounce);
						events.Bounced = velocity.y;
						grounded = false;
						launched = true;
					}
					else if (!wasGrounded)
					{
						events.Landed = std::max(events.Landed, fall);
					}

					events.Walked += glm::length(glm::vec2(velocity.x, velocity.z)) * dt;
				}
			}
		}

		if (!crossed && !carriedByBeam)
		{
			Guide(dt, wish);
		}

		MoveHeld(dt);
	}

	void PortalCharacter::UpdateView(float dt, float alpha)
	{
		// Starts and ends at rest.
		easeTime += dt;
		const float left = 1.0f - glm::smoothstep(0.0f, 1.0f, easeTime / easeDuration);
		shift = shiftFrom * left;
		tilt = glm::normalize(glm::slerp(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), tiltFrom, left));
		viewCenter = glm::mix(previousCenter, center, std::clamp(alpha, 0.0f, 1.0f));
		viewHalfHeight = glm::mix(previousHalfHeight, halfHeight, std::clamp(alpha, 0.0f, 1.0f));

		// Between steps, or while the shift eases out, the eye can be on the other side of
		// an opening from the body.
		glm::vec3 wanted = viewCenter + glm::vec3(0.0f, viewHalfHeight + EyeAboveCap, 0.0f) + shift;
		PortalWarp warp;
		eyePortal = portals.FindCrossing(center, wanted);

		if (eyePortal)
		{
			warp = portals.GetWarp(*eyePortal);
		}
		else if (const auto* world = scene.GetPhysicsWorld(); world && glm::dot(shift, shift) > 1.0e-4f)
		{
			// The shift may point into the wall beside the opening once the body has moved on.
			ShapeDesc ball;
			ball.Type = ShapeType::Sphere;
			ball.Sphere.Radius = EyeClearance;
			const glm::vec3 offset = wanted - viewCenter;
			const float length = glm::length(offset);
			SweepHit hit;

			if (length > 1.0e-3f &&
				world->Sweep(ball, { viewCenter, glm::quat(1, 0, 0, 0) }, offset / length, length, hit,
					{ Layers.World, Layers.World }))
			{
				wanted = viewCenter + offset * (hit.Distance / length);
			}
		}

		eye = warp.Point(wanted);
		eyeRotation = glm::normalize(warp.Rotation * ViewRotation());

		// Eye space now from eye space at the last view.
		const glm::mat4 moved = warp.Matrix * bodyWarp * glm::inverse(bodyToEye);
		float difference = 0.0f;

		for (int c = 0; c < 4; ++c)
		{
			for (int r = 0; r < 4; ++r)
			{
				difference = std::max(difference, std::abs(moved[c][r] - (c == r ? 1.0f : 0.0f)));
			}
		}

		if (difference > 1.0e-3f)
		{
			eyeWarp = moved * eyeWarp.value_or(glm::mat4(1.0f));
		}

		bodyToEye = warp.Matrix;
		bodyWarp = glm::mat4(1.0f);
	}

	std::optional<glm::mat4> PortalCharacter::TakeEyeWarp()
	{
		return std::exchange(eyeWarp, std::nullopt);
	}

	void PortalCharacter::ToggleFlight()
	{
		flying = !flying;
		velocity = glm::vec3(0.0f);
		halfHeight = previousHalfHeight = StandHalfHeight;
		grounded = launched = false;
		glide = 0.0f;
	}

	void PortalCharacter::Launch(const glm::vec3& value)
	{
		if (flying)
		{
			return;
		}

		velocity = value;
		grounded = false;
		coyote = jumpBuffer = 0.0f;
		launched = true;
	}

	void PortalCharacter::Lift(float speed, float dt)
	{
		velocity.y += (speed - velocity.y) * (1.0f - std::exp(-4.0f * dt)) + Gravity * dt;

		if (grounded && speed > 0.0f)
		{
			velocity.y = std::max(velocity.y, 1.6f); // Off the floor, or it would be snapped back.
			grounded = false;
		}
	}

	std::optional<PortalCharacter::Target> PortalCharacter::FindTarget() const
	{
		const auto hit = portals.Raycast(eye, eyeRotation * glm::vec3(0, 0, -1), Reach,
			{ Layers.World, Layers.World | Layers.Props });

		if (!hit)
		{
			return std::nullopt;
		}

		for (const auto [entity, body] : scene.GetRegistry().view<Rigidbody>().each())
		{
			if (body.body == hit->Hit.Body)
			{
				return Target{ entity, body.type == RigidbodyType::Dynamic, hit->Crossings > 0 };
			}
		}

		return std::nullopt;
	}

	void PortalCharacter::ToggleHold()
	{
		if (held != entt::null)
		{
			Release();
			return;
		}

		const auto* world = scene.GetPhysicsWorld();
		const auto target = FindTarget();
		PhysicsPose pose;

		if (!world || !target || !target->Movable ||
			!world->GetBodyPose(scene.GetRegistry().get<Rigidbody>(target->Entity).body, pose))
		{
			return;
		}

		held = target->Entity;
		holdTime = 0.0f;

		// Squared to the view: the nearest of the 24 ways a box can sit straight. Each
		// column goes to its nearest axis, the second away from the one the first took.
		const glm::quat heading = glm::angleAxis(glm::radians(yaw), glm::vec3(0, 1, 0));
		const glm::mat3 turned = glm::mat3_cast(glm::conjugate(heading) * pose.Rotation);
		glm::mat3 straight(0.0f);
		int taken = -1;

		for (int column = 0; column < 2; ++column)
		{
			int axis = -1;

			for (int i = 0; i < 3; ++i)
			{
				if (i != taken && (axis < 0 || std::abs(turned[column][i]) > std::abs(turned[column][axis])))
				{
					axis = i;
				}
			}

			straight[column][axis] = turned[column][axis] < 0.0f ? -1.0f : 1.0f;
			taken = axis;
		}

		straight[2] = glm::cross(straight[0], straight[1]);
		holdRotation = glm::normalize(glm::quat_cast(straight));
	}

	void PortalCharacter::MoveHeld(float dt)
	{
		auto* world = scene.GetPhysicsWorld();
		auto& registry = scene.GetRegistry();

		if (held == entt::null)
		{
			return;
		}

		const auto* body = registry.valid(held) ? registry.try_get<Rigidbody>(held) : nullptr;
		PhysicsPose pose;

		if (!body || !world->GetBodyPose(body->body, pose))
		{
			Release();
			return;
		}

		// It hops up as it is caught, then settles below the aim.
		holdTime += dt;
		const float hop = std::sin(3.1415927f * std::min(holdTime / LiftSeconds, 1.0f)) * HoldHop;
		const glm::quat view = ViewRotation();
		const float down = std::max(-(view * glm::vec3(0, 0, -1)).y, 0.0f);
		const glm::vec3 wanted = center + glm::vec3(0.0f, GetEyeHeight() + hop, 0.0f) +
			view * glm::vec3(0.0f, -HoldDrop, -(HoldDistance + HoldDownReach * down));
		glm::quat wantedRotation = glm::angleAxis(glm::radians(yaw), glm::vec3(0, 1, 0)) * holdRotation;
		const glm::quat straightRotation = wantedRotation;

		// The same spot as seen through each opening: the one nearest the object is on its
		// side, so it is pulled through an opening and never across the room.
		glm::vec3 target = wanted;

		for (std::uint32_t i = 0; i < portals.GetPortals().size(); ++i)
		{
			if (portals.IsOpen(i))
			{
				const glm::vec3 seen = portals.GetWarp(i).Point(wanted);

				if (glm::distance(seen, pose.Position) < glm::distance(target, pose.Position))
				{
					target = seen;
					wantedRotation = portals.GetWarp(i).Rotation * straightRotation;
				}
			}
		}

		const glm::vec3 offset = target - pose.Position;

		if (glm::length(offset) > HoldBreakDistance)
		{
			Release();
			return;
		}

		glm::vec3 pull = offset * 14.0f;

		if (const float speed = glm::length(pull); speed > 16.0f)
		{
			pull *= 16.0f / speed;
		}

		glm::quat turn = glm::normalize(wantedRotation * glm::conjugate(pose.Rotation));

		if (turn.w < 0.0f)
		{
			turn = -turn; // The short way round.
		}

		const glm::vec3 axis(turn.x, turn.y, turn.z);
		const float sine = glm::length(axis);
		const glm::vec3 spin = sine > 1.0e-4f ? axis * (2.0f * std::atan2(sine, turn.w) / sine * 11.0f) : glm::vec3(0.0f);
		world->SetLinearVelocity(body->body, pull);
		world->SetAngularVelocity(body->body, spin);
	}

} // namespace Engine
