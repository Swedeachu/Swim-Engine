#include "JoltWorldBackend.h"

#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Body/BodyLockMulti.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>

#include <algorithm>
#include <cmath>
#include <vector>

// Joints on Jolt: fixed, hinge and swing-twist constraints set up in world space from where
// the bodies are when the joint is made.
namespace Engine
{

	namespace
	{
		bool Finite(const glm::vec3& v)
		{
			return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
		}

		// A unit axis and a unit axis perpendicular to it (the plane axis is made square to
		// the twist axis, which Jolt requires).
		bool SquareAxes(const glm::vec3& twistIn, const glm::vec3& planeIn, glm::vec3& twist, glm::vec3& plane)
		{
			if (!Finite(twistIn) || !Finite(planeIn) || glm::dot(twistIn, twistIn) < 1.0e-8f)
			{
				return false;
			}

			twist = glm::normalize(twistIn);
			plane = planeIn - twist * glm::dot(planeIn, twist);

			if (glm::dot(plane, plane) < 1.0e-8f)
			{
				// Any perpendicular will do.
				plane = std::abs(twist.y) < 0.9f ? glm::cross(twist, glm::vec3(0.0f, 1.0f, 0.0f)) : glm::cross(twist, glm::vec3(1.0f, 0.0f, 0.0f));
			}

			plane = glm::normalize(plane);
			return true;
		}
	} // namespace

	ConstraintHandle JoltWorldBackend::CreateConstraint(const ConstraintDesc& desc)
	{
		if (!initialized || simulating || !Finite(desc.Anchor))
		{
			return {};
		}

		const BodyRecord* a = bodies.Get(desc.BodyA);
		const BodyRecord* b = desc.BodyB.IsValid() ? bodies.Get(desc.BodyB) : nullptr;

		if (!a || a->NativeBody.IsInvalid() || (desc.BodyB.IsValid() && (!b || b->NativeBody.IsInvalid())) || desc.BodyA == desc.BodyB)
		{
			return {};
		}

		glm::vec3 twist{};
		glm::vec3 plane{};

		if (!SquareAxes(desc.TwistAxis, desc.PlaneAxis, twist, plane))
		{
			return {};
		}

		JPH::Ref<JPH::TwoBodyConstraintSettings> settings;
		const JPH::RVec3 anchor = ToJoltPosition(desc.Anchor);

		switch (desc.Type)
		{
		case ConstraintType::Fixed:
		{
			auto* fixed = new JPH::FixedConstraintSettings();
			fixed->mSpace = JPH::EConstraintSpace::WorldSpace;
			fixed->mAutoDetectPoint = true;
			settings = fixed;
			break;
		}
		case ConstraintType::Hinge:
		{
			auto* hinge = new JPH::HingeConstraintSettings();
			hinge->mSpace = JPH::EConstraintSpace::WorldSpace;
			hinge->mPoint1 = hinge->mPoint2 = anchor;
			hinge->mHingeAxis1 = hinge->mHingeAxis2 = ToJolt(twist);
			hinge->mNormalAxis1 = hinge->mNormalAxis2 = ToJolt(plane);
			hinge->mLimitsMin = std::min(desc.TwistMin, 0.0f);
			hinge->mLimitsMax = std::max(desc.TwistMax, 0.0f);
			hinge->mMaxFrictionTorque = std::max(desc.Friction, 0.0f);
			settings = hinge;
			break;
		}
		case ConstraintType::SwingTwist:
		default:
		{
			auto* swing = new JPH::SwingTwistConstraintSettings();
			swing->mSpace = JPH::EConstraintSpace::WorldSpace;
			swing->mPosition1 = swing->mPosition2 = anchor;
			swing->mTwistAxis1 = swing->mTwistAxis2 = ToJolt(twist);
			swing->mPlaneAxis1 = swing->mPlaneAxis2 = ToJolt(plane);
			// Jolt's "normal" half cone turns the twist axis toward the plane axis.
			swing->mNormalHalfConeAngle = std::clamp(desc.SwingLimit, 0.0f, 3.1f);
			swing->mPlaneHalfConeAngle = std::clamp(desc.PlaneSwingLimit, 0.0f, 3.1f);
			swing->mTwistMinAngle = std::clamp(std::min(desc.TwistMin, 0.0f), -3.1f, 0.0f);
			swing->mTwistMaxAngle = std::clamp(std::max(desc.TwistMax, 0.0f), 0.0f, 3.1f);
			swing->mMaxFrictionTorque = std::max(desc.Friction, 0.0f);
			settings = swing;
			break;
		}
		}

		JPH::Ref<JPH::Constraint> native;

		if (b)
		{
			const JPH::BodyID ids[2] = { a->NativeBody, b->NativeBody };
			JPH::BodyLockMultiWrite lock(physicsSystem.GetBodyLockInterface(), ids, 2);
			JPH::Body* bodyA = lock.GetBody(0);
			JPH::Body* bodyB = lock.GetBody(1);

			if (!bodyA || !bodyB)
			{
				return {};
			}

			native = settings->Create(*bodyA, *bodyB);
		}
		else
		{
			JPH::BodyLockWrite lock(physicsSystem.GetBodyLockInterface(), a->NativeBody);

			if (!lock.Succeeded())
			{
				return {};
			}

			native = settings->Create(lock.GetBody(), JPH::Body::sFixedToWorld);
		}

		if (!native)
		{
			return {};
		}

		physicsSystem.AddConstraint(native);
		physicsSystem.GetBodyInterface().ActivateBody(a->NativeBody);

		if (b)
		{
			physicsSystem.GetBodyInterface().ActivateBody(b->NativeBody);
		}

		return constraints.Insert(ConstraintRecord{ native, desc.BodyA, desc.BodyB });
	}

	void JoltWorldBackend::DestroyConstraint(ConstraintHandle constraint)
	{
		ConstraintRecord record{};

		if (!constraints.Remove(constraint, record) || !record.NativeConstraint)
		{
			return;
		}

		if (simulating)
		{
			pendingConstraintRemove.push_back(record.NativeConstraint);
			return;
		}

		physicsSystem.RemoveConstraint(record.NativeConstraint);
	}

	bool JoltWorldBackend::IsConstraintValid(ConstraintHandle constraint) const
	{
		return constraints.IsValid(constraint);
	}

	void JoltWorldBackend::DestroyConstraintsOf(BodyHandle body)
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
