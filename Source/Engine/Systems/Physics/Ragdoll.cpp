#include "Ragdoll.h"

#include "PhysicsWorld.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

namespace Engine
{

	namespace
	{
		// A bone from a to b (local to the figure) with its radius.
		struct Bone
		{
			glm::vec3 A{ 0.0f };
			glm::vec3 B{ 0.0f };
			float Radius = 0.1f;
		};

		// The shortest rotation taking +Y onto `direction`.
		glm::quat FromUp(const glm::vec3& direction)
		{
			const glm::vec3 up(0.0f, 1.0f, 0.0f);
			const glm::vec3 d = glm::normalize(direction);
			const float cosine = glm::dot(up, d);

			if (cosine > 0.9999f)
			{
				return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
			}

			if (cosine < -0.9999f)
			{
				return glm::angleAxis(glm::pi<float>(), glm::vec3(1.0f, 0.0f, 0.0f));
			}

			return glm::normalize(glm::quat(1.0f + cosine, glm::cross(up, d)));
		}

		// `v` turned about +X by `angle` radians (bending a limb forward or back).
		glm::vec3 AboutX(const glm::vec3& v, float angle)
		{
			const float c = std::cos(angle);
			const float s = std::sin(angle);
			return { v.x, v.y * c - v.z * s, v.y * s + v.z * c };
		}

		struct JointSpec
		{
			RagdollPart Parent = RagdollPart::Pelvis;
			ConstraintType Type = ConstraintType::SwingTwist;
			glm::vec3 Anchor{ 0.0f };
			glm::vec3 Twist{ 0.0f, 1.0f, 0.0f };
			glm::vec3 Plane{ 1.0f, 0.0f, 0.0f };
			float Swing = 0.5f;
			float PlaneSwing = 0.5f;
			float Twist0 = 0.3f; // Symmetric twist (or hinge) range, ± radians.
		};
	} // namespace

	bool Ragdoll::Create(PhysicsWorld& world, const RagdollDesc& desc)
	{
		if (created || !(desc.Height > 0.2f) || !(desc.Mass > 0.0f))
		{
			return false;
		}

		const float s = desc.Height / 1.8f;
		// Elbows and knees start half bent, with symmetric limits round that: a hinge's angle
		// sign differs between backends, a range centred on the start pose does not care.
		constexpr float ElbowBend = 1.2f;
		constexpr float KneeBend = 1.1f;

		std::array<Bone, PartCount> bones{};
		std::array<JointSpec, PartCount> specs{};
		const auto at = [](RagdollPart part) { return static_cast<std::size_t>(part); };

		bones[at(RagdollPart::Pelvis)] = { { -0.11f * s, 0.0f, 0.0f }, { 0.11f * s, 0.0f, 0.0f }, 0.11f * s };
		bones[at(RagdollPart::Torso)] = { { 0.0f, 0.1f * s, 0.0f }, { 0.0f, 0.5f * s, 0.0f }, 0.13f * s };
		bones[at(RagdollPart::Head)] = { { 0.0f, 0.63f * s, 0.0f }, { 0.0f, 0.73f * s, 0.0f }, 0.1f * s };
		specs[at(RagdollPart::Torso)] = { RagdollPart::Pelvis, ConstraintType::SwingTwist, { 0.0f, 0.08f * s, 0.0f }, { 0, 1, 0 }, { 1, 0, 0 }, 0.45f, 0.35f, 0.35f };
		specs[at(RagdollPart::Head)] = { RagdollPart::Torso, ConstraintType::SwingTwist, { 0.0f, 0.57f * s, 0.0f }, { 0, 1, 0 }, { 1, 0, 0 }, 0.5f, 0.5f, 0.6f };

		for (const float side : { -1.0f, 1.0f })
		{
			const bool left = side < 0.0f;
			const glm::vec3 shoulder(0.19f * s * side, 0.46f * s, 0.0f);
			const glm::vec3 upperArm = glm::normalize(desc.Seated ? glm::vec3(0.1f * side, -0.55f, -0.83f) : glm::vec3(0.15f * side, -1.0f, 0.0f));
			const glm::vec3 elbow = shoulder + upperArm * 0.28f * s;
			const glm::vec3 foreArm = glm::normalize(AboutX(upperArm, ElbowBend));
			const glm::vec3 hand = elbow + foreArm * 0.26f * s;

			const glm::vec3 hip(0.1f * s * side, -0.06f * s, 0.0f);
			const glm::vec3 thigh = glm::normalize(desc.Seated ? glm::vec3(0.04f * side, -0.25f, -0.97f) : glm::vec3(0.03f * side, -1.0f, -0.25f));
			const glm::vec3 knee = hip + thigh * 0.42f * s;
			const glm::vec3 shin = glm::normalize(AboutX(thigh, -KneeBend));
			const glm::vec3 foot = knee + shin * 0.42f * s;

			const RagdollPart upperArmPart = left ? RagdollPart::UpperArmLeft : RagdollPart::UpperArmRight;
			const RagdollPart lowerArmPart = left ? RagdollPart::LowerArmLeft : RagdollPart::LowerArmRight;
			const RagdollPart upperLegPart = left ? RagdollPart::UpperLegLeft : RagdollPart::UpperLegRight;
			const RagdollPart lowerLegPart = left ? RagdollPart::LowerLegLeft : RagdollPart::LowerLegRight;

			bones[at(upperArmPart)] = { shoulder, elbow, 0.05f * s };
			bones[at(lowerArmPart)] = { elbow, hand, 0.045f * s };
			bones[at(upperLegPart)] = { hip, knee, 0.07f * s };
			bones[at(lowerLegPart)] = { knee, foot, 0.06f * s };

			specs[at(upperArmPart)] = { RagdollPart::Torso, ConstraintType::SwingTwist, shoulder, upperArm, { 0, 0, -1 }, 1.2f, 1.2f, 0.5f };
			specs[at(lowerArmPart)] = { upperArmPart, ConstraintType::Hinge, elbow, { 1, 0, 0 }, foreArm, 0.0f, 0.0f, 1.1f };
			specs[at(upperLegPart)] = { RagdollPart::Pelvis, ConstraintType::SwingTwist, hip, thigh, { 0, 0, -1 }, 0.9f, 0.6f, 0.3f };
			specs[at(lowerLegPart)] = { upperLegPart, ConstraintType::Hinge, knee, { 1, 0, 0 }, shin, 0.0f, 0.0f, 0.95f };
		}

		// Mass by volume.
		std::array<float, PartCount> volume{};
		float totalVolume = 0.0f;

		for (std::size_t i = 0; i < PartCount; ++i)
		{
			const Bone& bone = bones[i];
			const float length = glm::length(bone.B - bone.A);
			const float r = bone.Radius;
			volume[i] = glm::pi<float>() * r * r * (length + 4.0f / 3.0f * r);
			totalVolume += volume[i];
		}

		PhysicsMaterialHandle material = desc.Material;

		if (!world.IsMaterialValid(material))
		{
			PhysicsMaterialDesc cloth;
			cloth.StaticFriction = 0.8f;
			cloth.DynamicFriction = 0.7f;
			cloth.Restitution = 0.05f;
			ownMaterial = world.CreateMaterial(cloth);
			material = ownMaterial;
		}

		const PhysicsPose& root = desc.Pose;
		const auto toWorld = [&](const glm::vec3& local) { return root.Position + root.Rotation * local; };

		for (std::size_t i = 0; i < PartCount; ++i)
		{
			const Bone& bone = bones[i];
			const glm::vec3 along = bone.B - bone.A;
			const float length = glm::length(along);
			RagdollPartShape& part = partShapes[i];
			part.Radius = bone.Radius;
			part.HalfHeight = std::max(length * 0.5f - bone.Radius, 0.01f);

			ShapeDesc shape;
			shape.Type = ShapeType::Capsule;
			shape.Capsule.Radius = part.Radius;
			shape.Capsule.HalfHeight = part.HalfHeight;
			shapes[i] = world.CreateShape(shape, material);

			BodyDesc body;
			body.Motion = MotionType::Dynamic;
			body.Shape = shapes[i];
			body.Pose.Position = toWorld((bone.A + bone.B) * 0.5f);
			body.Pose.Rotation = glm::normalize(root.Rotation * FromUp(along));
			body.Collision = desc.Collision;
			body.Mass = desc.Mass * volume[i] / totalVolume;
			body.LinearDamping = 0.05f;
			body.AngularDamping = 0.8f; // Flops, then settles: no endless twitching on the ground.
			body.InitialLinearVelocity = desc.Velocity;
			body.InitialAngularVelocity = desc.AngularVelocity;
			body.HasInitialLinearVelocity = true;
			body.HasInitialAngularVelocity = true;
			body.UserData = desc.UserData;
			bodies[i] = shapes[i].IsValid() ? world.CreateBody(body) : BodyHandle{};

			if (!bodies[i].IsValid())
			{
				created = true; // So Destroy cleans up what was made.
				Destroy(world);
				return false;
			}
		}

		for (std::size_t i = 1; i < PartCount; ++i)
		{
			const JointSpec& spec = specs[i];
			ConstraintDesc joint;
			joint.Type = spec.Type;
			joint.BodyA = bodies[at(spec.Parent)];
			joint.BodyB = bodies[i];
			joint.Anchor = toWorld(spec.Anchor);
			joint.TwistAxis = root.Rotation * spec.Twist;
			joint.PlaneAxis = root.Rotation * spec.Plane;
			joint.SwingLimit = spec.Swing;
			joint.PlaneSwingLimit = spec.PlaneSwing;
			joint.TwistMin = -spec.Twist0;
			joint.TwistMax = spec.Twist0;
			joint.Friction = 2.0f * s;
			joints[i] = world.CreateConstraint(joint);

			if (!joints[i].IsValid())
			{
				created = true;
				Destroy(world);
				return false;
			}
		}

		created = true;
		return true;
	}

	void Ragdoll::Destroy(PhysicsWorld& world)
	{
		if (!created)
		{
			return;
		}

		for (ConstraintHandle& joint : joints)
		{
			if (joint.IsValid())
			{
				world.DestroyConstraint(joint);
			}

			joint = {};
		}

		for (BodyHandle& body : bodies)
		{
			if (body.IsValid())
			{
				world.DestroyBody(body);
			}

			body = {};
		}

		for (ShapeHandle& shape : shapes)
		{
			if (shape.IsValid())
			{
				world.DestroyShape(shape);
			}

			shape = {};
		}

		if (ownMaterial.IsValid())
		{
			world.DestroyMaterial(ownMaterial);
			ownMaterial = {};
		}

		created = false;
	}

	bool Ragdoll::GetPartPose(const PhysicsWorld& world, RagdollPart part, PhysicsPose& pose) const
	{
		const std::size_t i = static_cast<std::size_t>(part);
		return created && i < PartCount && world.GetBodyPose(bodies[i], pose);
	}

	bool Ragdoll::AddImpulse(PhysicsWorld& world, const glm::vec3& impulse, RagdollPart part)
	{
		const std::size_t i = static_cast<std::size_t>(part);
		return created && i < PartCount && world.AddForce(bodies[i], impulse, ForceMode::Impulse);
	}

	void Ragdoll::SetVelocity(PhysicsWorld& world, const glm::vec3& velocity, const glm::vec3& angular)
	{
		if (!created)
		{
			return;
		}

		for (const BodyHandle body : bodies)
		{
			world.SetLinearVelocity(body, velocity);
			world.SetAngularVelocity(body, angular);
		}
	}

	float Ragdoll::Speed(const PhysicsWorld& world) const
	{
		glm::vec3 velocity{ 0.0f };
		return created && world.GetLinearVelocity(bodies[0], velocity) ? glm::length(velocity) : 0.0f;
	}

} // namespace Engine
