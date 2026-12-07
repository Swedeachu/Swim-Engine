#include "PhysXWorldBackend.h"

#include "extensions/PxD6Joint.h"
#include "extensions/PxFixedJoint.h"
#include "extensions/PxRevoluteJoint.h"

#include <algorithm>
#include <cmath>
#include <vector>

// Joints on PhysX: a D6 joint for swing-twist (X twists, Y and Z swing), a revolute joint for
// hinges and a fixed joint, each framed in world space from where the actors are when the
// joint is made. PhysX joints have no friction: Friction is a Jolt-only extra (ragdolls damp
// their limbs' spin instead, the same on both backends).
namespace Engine
{

	namespace
	{
		bool Finite(const glm::vec3& v)
		{
			return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
		}

		// The joint frame: X along the twist axis, Y along the (squared) plane axis.
		bool JointFrame(const ConstraintDesc& desc, physx::PxTransform& frame)
		{
			if (!Finite(desc.Anchor) || !Finite(desc.TwistAxis) || !Finite(desc.PlaneAxis) || glm::dot(desc.TwistAxis, desc.TwistAxis) < 1.0e-8f)
			{
				return false;
			}

			const glm::vec3 x = glm::normalize(desc.TwistAxis);
			glm::vec3 y = desc.PlaneAxis - x * glm::dot(desc.PlaneAxis, x);

			if (glm::dot(y, y) < 1.0e-8f)
			{
				y = std::abs(x.y) < 0.9f ? glm::cross(x, glm::vec3(0.0f, 1.0f, 0.0f)) : glm::cross(x, glm::vec3(1.0f, 0.0f, 0.0f));
			}

			y = glm::normalize(y);
			const glm::vec3 z = glm::cross(x, y);
			const glm::quat rotation = glm::quat_cast(glm::mat3(x, y, z));
			frame = physx::PxTransform(physx::PxVec3(desc.Anchor.x, desc.Anchor.y, desc.Anchor.z),
				physx::PxQuat(rotation.x, rotation.y, rotation.z, rotation.w).getNormalized());
			return frame.isValid();
		}
	} // namespace

	ConstraintHandle PhysXWorldBackend::CreateConstraint(const ConstraintDesc& desc)
	{
		if (!scene || simulating)
		{
			return {};
		}

		const BodyRecord* a = bodies.Get(desc.BodyA);
		const BodyRecord* b = desc.BodyB.IsValid() ? bodies.Get(desc.BodyB) : nullptr;

		if (!a || !a->Actor || (desc.BodyB.IsValid() && (!b || !b->Actor)) || desc.BodyA == desc.BodyB)
		{
			return {};
		}

		physx::PxTransform world;

		if (!JointFrame(desc, world))
		{
			return {};
		}

		physx::PxRigidActor* actorA = a->Actor;
		physx::PxRigidActor* actorB = b ? b->Actor : nullptr;
		const physx::PxTransform localA = actorA->getGlobalPose().getInverse() * world;
		const physx::PxTransform localB = actorB ? actorB->getGlobalPose().getInverse() * world : world;
		physx::PxJoint* joint = nullptr;

		switch (desc.Type)
		{
		case ConstraintType::Fixed:
			joint = physx::PxFixedJointCreate(physics, actorA, localA, actorB, localB);
			break;

		case ConstraintType::Hinge:
		{
			physx::PxRevoluteJoint* hinge = physx::PxRevoluteJointCreate(physics, actorA, localA, actorB, localB);

			if (hinge)
			{
				hinge->setLimit(physx::PxJointAngularLimitPair(std::min(desc.TwistMin, 0.0f), std::max(desc.TwistMax, 0.0f)));
				hinge->setRevoluteJointFlag(physx::PxRevoluteJointFlag::eLIMIT_ENABLED, true);
			}

			joint = hinge;
			break;
		}

		case ConstraintType::SwingTwist:
		default:
		{
			physx::PxD6Joint* d6 = physx::PxD6JointCreate(physics, actorA, localA, actorB, localB);

			if (d6)
			{
				d6->setMotion(physx::PxD6Axis::eX, physx::PxD6Motion::eLOCKED);
				d6->setMotion(physx::PxD6Axis::eY, physx::PxD6Motion::eLOCKED);
				d6->setMotion(physx::PxD6Axis::eZ, physx::PxD6Motion::eLOCKED);
				d6->setMotion(physx::PxD6Axis::eTWIST, physx::PxD6Motion::eLIMITED);
				d6->setMotion(physx::PxD6Axis::eSWING1, physx::PxD6Motion::eLIMITED);
				d6->setMotion(physx::PxD6Axis::eSWING2, physx::PxD6Motion::eLIMITED);
				const float twistMin = std::clamp(std::min(desc.TwistMin, 0.0f), -3.1f, 0.0f);
				const float twistMax = std::clamp(std::max(desc.TwistMax, 0.0f), 0.0f, 3.1f);
				d6->setTwistLimit(physx::PxJointAngularLimitPair(twistMin, std::max(twistMax, twistMin + 0.01f)));
				// Swing about Z turns X toward Y (the plane axis); swing about Y turns it toward Z.
				const float towardPlane = std::clamp(desc.SwingLimit, 0.01f, 3.1f);
				const float towardNormal = std::clamp(desc.PlaneSwingLimit, 0.01f, 3.1f);
				d6->setSwingLimit(physx::PxJointLimitCone(towardNormal, towardPlane));
			}

			joint = d6;
			break;
		}
		}

		if (!joint)
		{
			return {};
		}

		if (auto* dynamicA = actorA->is<physx::PxRigidDynamic>())
		{
			dynamicA->wakeUp();
		}

		if (actorB)
		{
			if (auto* dynamicB = actorB->is<physx::PxRigidDynamic>())
			{
				dynamicB->wakeUp();
			}
		}

		return constraints.Insert(ConstraintRecord{ joint, desc.BodyA, desc.BodyB });
	}

	void PhysXWorldBackend::DestroyConstraint(ConstraintHandle constraint)
	{
		ConstraintRecord record{};

		if (!constraints.Remove(constraint, record) || !record.Joint)
		{
			return;
		}

		if (simulating)
		{
			pendingJointRelease.push_back(record.Joint);
			return;
		}

		record.Joint->release();
	}

	bool PhysXWorldBackend::IsConstraintValid(ConstraintHandle constraint) const
	{
		return constraints.IsValid(constraint);
	}

	void PhysXWorldBackend::DestroyConstraintsOf(BodyHandle body)
	{
		std::vector<ConstraintHandle> doomed;
		constraints.ForEach(
			[&](ConstraintHandle handle, ConstraintRecord& record)
			{
				if (record.BodyA == body || record.BodyB == body)
				{
					doomed.push_back(handle);
				}
			});

		for (const ConstraintHandle handle : doomed)
		{
			DestroyConstraint(handle);
		}
	}

} // namespace Engine
