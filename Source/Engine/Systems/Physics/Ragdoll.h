#pragma once

#include "PhysicsHandles.h"
#include "PhysicsTypes.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace Engine
{

	class PhysicsWorld;

	// A humanoid ragdoll on the generic physics API, so it behaves the same on Jolt and PhysX:
	// eleven capsules joined by swing-twist joints (hinges at the knees and elbows).
	//
	// Kept cheap on purpose: the parts sit on one collision layer whose mask skips itself, so
	// the limbs (and other ragdolls) cost no contacts among themselves; spin is damped so a body
	// settles and goes to sleep within a few seconds instead of jittering on the ground.
	enum class RagdollPart : std::uint8_t
	{
		Pelvis = 0,
		Torso,
		Head,
		UpperArmLeft,
		LowerArmLeft,
		UpperArmRight,
		LowerArmRight,
		UpperLegLeft,
		LowerLegLeft,
		UpperLegRight,
		LowerLegRight,
		Count
	};

	struct RagdollDesc
	{
		// Where the figure stands: Position is the pelvis, +Y up, -Z the way it faces.
		PhysicsPose Pose{};
		float Height = 1.8f; // Metres, head to toe; every part scales with it.
		float Mass = 75.0f;	 // Kilograms, shared out by part volume.
		bool Seated = false; // Thighs forward and knees bent (a driver in a seat).
		// The parts' layer. Leave Layer out of Mask so the limbs never touch each other.
		CollisionLayer Collision{ 1u << 30, ~(1u << 30) };
		PhysicsMaterialHandle Material{}; // Left empty, the ragdoll makes (and owns) a cloth-on-tarmac one.
		glm::vec3 Velocity{ 0.0f };
		glm::vec3 AngularVelocity{ 0.0f };
		std::uint64_t UserData = 0;
	};

	// A part's capsule, along its local Y.
	struct RagdollPartShape
	{
		float Radius = 0.1f;
		float HalfHeight = 0.1f; // Of the straight middle (the caps add Radius each end).
	};

	class Ragdoll
	{

	public:

		static constexpr std::size_t PartCount = static_cast<std::size_t>(RagdollPart::Count);

		// Builds the bodies and joints. False (and nothing left behind) if any part fails.
		bool Create(PhysicsWorld& world, const RagdollDesc& desc);

		void Destroy(PhysicsWorld& world);

		bool IsValid() const { return created; }

		// A part's body pose (the capsule's centre, its Y along the bone).
		bool GetPartPose(const PhysicsWorld& world, RagdollPart part, PhysicsPose& pose) const;

		const RagdollPartShape& GetPartShape(RagdollPart part) const { return partShapes[static_cast<std::size_t>(part)]; }

		BodyHandle GetPartBody(RagdollPart part) const { return bodies[static_cast<std::size_t>(part)]; }

		// An impulse (N s) at a part's centre.
		bool AddImpulse(PhysicsWorld& world, const glm::vec3& impulse, RagdollPart part = RagdollPart::Torso);

		// The same velocity for every part (a body thrown as one).
		void SetVelocity(PhysicsWorld& world, const glm::vec3& velocity, const glm::vec3& angular = glm::vec3(0.0f));

		// The pelvis speed, m/s (zero once it has settled).
		float Speed(const PhysicsWorld& world) const;

	private:

		std::array<BodyHandle, PartCount> bodies{};
		std::array<ShapeHandle, PartCount> shapes{};
		std::array<RagdollPartShape, PartCount> partShapes{};
		std::array<ConstraintHandle, PartCount> joints{}; // joints[i] ties part i to its parent (none for the pelvis).
		PhysicsMaterialHandle ownMaterial{};
		bool created = false;

	};

} // namespace Engine
