#include "Engine/Systems/Renderer/Runtime/PrimitiveFigure.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace Engine
{

	namespace
	{

		namespace Shapes = ProceduralMeshes;

		enum Joint : std::uint16_t
		{
			Pelvis,
			Spine,
			Chest,
			Head,
			UpperArmL,
			LowerArmL,
			HandL,
			UpperArmR,
			LowerArmR,
			HandR,
			ThighL,
			ShinL,
			FootL,
			ThighR,
			ShinR,
			FootR,
		};

		struct Bone
		{
			int Parent;
			glm::vec3 Bind; // Model space; bind rotations are identity.
		};

		// Parents come before their children. Left is -X (the figure faces -Z).
		const std::array<Bone, PrimitiveFigure::JointCount> Bones{ {
			{ -1, { 0.0f, 0.94f, 0.0f } },
			{ Pelvis, { 0.0f, 1.06f, 0.0f } },
			{ Spine, { 0.0f, 1.24f, 0.0f } },
			{ Chest, { 0.0f, 1.52f, 0.0f } },
			{ Chest, { -0.23f, 1.43f, 0.0f } },
			{ UpperArmL, { -0.25f, 1.14f, 0.0f } },
			{ LowerArmL, { -0.25f, 0.88f, 0.0f } },
			{ Chest, { 0.23f, 1.43f, 0.0f } },
			{ UpperArmR, { 0.25f, 1.14f, 0.0f } },
			{ LowerArmR, { 0.25f, 0.88f, 0.0f } },
			{ Pelvis, { -0.11f, 0.90f, 0.0f } },
			{ ThighL, { -0.11f, 0.49f, 0.0f } },
			{ ShinL, { -0.11f, 0.09f, 0.0f } },
			{ Pelvis, { 0.11f, 0.90f, 0.0f } },
			{ ThighR, { 0.11f, 0.49f, 0.0f } },
			{ ShinR, { 0.11f, 0.09f, 0.0f } },
		} };

	} // namespace

	ProceduralMeshes::SkinnedMeshData PrimitiveFigure::BuildMesh()
	{
		Shapes::SkinnedMeshData data;
		data.JointCount = JointCount;
		data.Height = 1.8f;

		const auto add = [&](Joint joint, const Shapes::MeshData& shape, const glm::vec3& centre)
		{
			AppendMesh(data.Mesh, shape, centre);
			Swim::Render::SkinInfluence influence;
			influence.Joints[0] = joint;
			data.Influences.resize(data.Mesh.Vertices.size(), influence);
		};
		// A capsule down the bone from one joint to the next, and a ball at the joint.
		const auto limb = [&](Joint joint, const glm::vec3& end, float radius)
		{
			const glm::vec3 start = Bones[joint].Bind;
			const float length = std::max(start.y - end.y - radius * 2.0f, 0.01f);
			add(joint, Shapes::MakeCapsule(radius * 0.82f, length, 14, 5), (start + end) * 0.5f);
			add(joint, Shapes::MakeSphere(radius, 16, 10), start);
		};

		add(Pelvis, Shapes::MakeBox({ 0.15f, 0.07f, 0.095f }), { 0.0f, 0.95f, 0.0f });
		add(Spine, Shapes::MakeCylinder(0.085f, 0.2f, 18), { 0.0f, 1.11f, 0.0f });
		add(Chest, Shapes::MakeBox({ 0.175f, 0.15f, 0.105f }), { 0.0f, 1.34f, 0.0f });
		add(Chest, Shapes::MakeCylinder(0.045f, 0.1f, 14), { 0.0f, 1.52f, 0.0f });
		add(Head, Shapes::MakeSphere(0.125f, 24, 14), { 0.0f, 1.67f, 0.0f });
		add(Head, Shapes::MakeBox({ 0.095f, 0.028f, 0.03f }), { 0.0f, 1.69f, -0.105f }); // The visor.

		for (const bool left : { true, false })
		{
			const Joint upperArm = left ? UpperArmL : UpperArmR;
			const Joint lowerArm = left ? LowerArmL : LowerArmR;
			const Joint hand = left ? HandL : HandR;
			const Joint thigh = left ? ThighL : ThighR;
			const Joint shin = left ? ShinL : ShinR;
			const Joint foot = left ? FootL : FootR;
			limb(upperArm, Bones[lowerArm].Bind, 0.06f);
			limb(lowerArm, Bones[hand].Bind, 0.05f);
			add(hand, Shapes::MakeBox({ 0.03f, 0.06f, 0.04f }), Bones[hand].Bind - glm::vec3(0.0f, 0.05f, 0.0f));
			limb(thigh, Bones[shin].Bind, 0.08f);
			limb(shin, Bones[foot].Bind, 0.065f);
			add(foot, Shapes::MakeBox({ 0.05f, 0.04f, 0.12f }), Bones[foot].Bind + glm::vec3(0.0f, -0.05f, -0.05f));
		}

		return data;
	}

	void PrimitiveFigure::Update(float dt, const Motion& motion)
	{
		const auto ease = [dt](float& value, float target, float rate)
		{
			value += (target - value) * (1.0f - std::exp(-dt * rate));
		};
		current = motion;
		time += dt;
		const float speed = glm::length(glm::vec2(motion.Velocity.x, motion.Velocity.z));
		stride = std::fmod(stride + dt * speed * 2.0f, 6.2831853f);
		ease(moving, motion.Grounded ? std::min(speed / 4.5f, 1.0f) : 0.0f, 10.0f);
		ease(airborne, motion.Grounded ? 0.0f : 1.0f, 9.0f);
		ease(armed, motion.Armed ? 1.0f : 0.0f, 10.0f);
	}

	std::array<glm::mat4, PrimitiveFigure::JointCount> PrimitiveFigure::ComputeJoints() const
	{
		// Rotations about X: positive swings a hanging limb forward (-Z is ahead, so a
		// limb that points down moves toward -Z for a positive angle).
		std::array<glm::vec3, JointCount> angles{};
		glm::vec3 hips(0.0f);
		const float breath = std::sin(time * 1.8f);
		const float direction = current.Velocity.z > 0.5f ? -1.0f : 1.0f; // Walking backward.
		const float swing = std::sin(stride) * moving * direction;
		const float tuck = airborne * (1.0f - current.Crouch);
		hips.y = -0.02f * moving + 0.025f * moving * std::abs(std::cos(stride)) - 0.004f * breath;
		// Crouched, the knees fold just enough to keep the feet under the lowered hips, and
		// the body leans over them. The head and the arms make up for the lean.
		constexpr float Drop = 0.5f;
		constexpr float LegLength = 0.81f;
		const float crouch = current.Crouch;
		const float fold = std::acos(std::clamp(1.0f - Drop * crouch / LegLength, -1.0f, 1.0f));
		const float lean = 0.42f * crouch;
		hips.y -= Drop * crouch;
		angles[Pelvis].y = 0.12f * swing;
		angles[Spine].x = -0.08f * moving * direction + 0.015f * breath - lean;
		angles[Chest].y = -0.22f * swing;
		angles[Head].x = std::clamp(current.LookPitch, -0.9f, 0.9f) * 0.75f + lean;
		angles[Head].y = 0.1f * swing;

		for (const bool left : { true, false })
		{
			const float side = left ? 1.0f : -1.0f;
			const float leg = swing * side;
			const float lift = std::max(0.0f, std::cos(stride) * side) * moving;
			const Joint thigh = left ? ThighL : ThighR;
			const Joint upperArm = left ? UpperArmL : UpperArmR;
			// One leg tucks more than the other in the air.
			angles[thigh].x = leg * glm::mix(0.62f, 0.35f, crouch) + tuck * (left ? 0.75f : 0.25f) + fold;
			angles[thigh + 1].x = -(0.12f + lift * glm::mix(0.95f, 0.5f, crouch)) * moving - tuck * (left ? 1.1f : 0.6f) - 2.0f * fold;
			angles[thigh + 2].x = 0.12f * lift + tuck * -0.3f + fold;
			const float out = (left ? -1.0f : 1.0f) * (0.07f + 0.015f * breath + tuck * 0.7f * (1.0f - armed));
			// Armed, upper and lower arm add up to a quarter turn and the pitch: the hand is
			// ahead of the shoulder, where the aim is. The left one reaches across to the
			// front of what the right one holds.
			const float aim = std::clamp(current.LookPitch, -1.2f, 1.2f);
			angles[upperArm].x = glm::mix(-leg * 0.5f + tuck * 0.35f, (left ? 0.95f : 0.5f) + aim * 0.8f + lean, armed);
			angles[upperArm].y = left ? -0.62f * armed : 0.1f * armed;
			angles[upperArm].z = out;
			angles[upperArm + 1].x = glm::mix(0.2f + 0.45f * moving + tuck * 0.5f, (left ? 0.62f : 1.07f) + aim * 0.2f, armed);
		}

		std::array<glm::mat4, JointCount> model;

		for (std::uint32_t j = 0; j < JointCount; ++j)
		{
			const Bone& bone = Bones[j];
			const glm::vec3 offset = bone.Parent < 0 ? bone.Bind + hips : bone.Bind - Bones[bone.Parent].Bind;
			const glm::mat4 local = glm::rotate(
				glm::rotate(glm::rotate(glm::translate(glm::mat4(1.0f), offset), angles[j].y, glm::vec3(0, 1, 0)), angles[j].z,
					glm::vec3(0, 0, 1)),
				angles[j].x, glm::vec3(1, 0, 0));
			model[j] = bone.Parent < 0 ? local : model[bone.Parent] * local;
		}

		return model;
	}

	glm::vec3 PrimitiveFigure::GetRightHand() const
	{
		return glm::vec3(ComputeJoints()[HandR] * glm::vec4(0.0f, -0.05f, 0.0f, 1.0f));
	}

	std::vector<std::array<float, 12>> PrimitiveFigure::ComputePalette() const
	{
		const auto model = ComputeJoints();
		std::vector<std::array<float, 12>> palette(JointCount);

		for (std::uint32_t j = 0; j < JointCount; ++j)
		{
			const glm::mat4 skin = model[j] * glm::translate(glm::mat4(1.0f), -Bones[j].Bind);

			for (int r = 0; r < 3; ++r)
			{
				for (int c = 0; c < 4; ++c)
				{
					palette[j][static_cast<std::size_t>(r * 4 + c)] = skin[c][r];
				}
			}
		}

		return palette;
	}

} // namespace Engine
