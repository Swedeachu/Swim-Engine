#include "Game/ManCat/ManCatGame.h"

#include "Engine/Components/SkinnedMeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Physics/PhysicsWorld.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"

#include <glm/gtc/matrix_transform.hpp>


#include <algorithm>
#include <cmath>

namespace Game::ManCat
{

	namespace
	{

		using Engine::RagdollPart;

		glm::vec3 Forward(float yaw)
		{
			return { -std::sin(yaw), 0.0f, -std::cos(yaw) };
		}

		glm::vec3 Right(float yaw)
		{
			return { std::cos(yaw), 0.0f, -std::sin(yaw) };
		}

		// Which ragdoll part carries each joint (-1: rides on its parent).
		constexpr std::array<int, JointCount> JointPart = {
			int(RagdollPart::Pelvis),		 // Pelvis
			int(RagdollPart::Torso),		 // Spine
			int(RagdollPart::Torso),		 // Chest
			int(RagdollPart::Torso),		 // Neck
			int(RagdollPart::Head),			 // Head
			int(RagdollPart::Torso),		 // ShoulderL
			int(RagdollPart::UpperArmLeft),	 // ArmL
			int(RagdollPart::LowerArmLeft),	 // ForearmL
			-1,								 // HandL
			int(RagdollPart::Torso),		 // ShoulderR
			int(RagdollPart::UpperArmRight), // ArmR
			int(RagdollPart::LowerArmRight), // ForearmR
			-1,								 // HandR
			int(RagdollPart::UpperLegLeft),	 // ThighL
			int(RagdollPart::LowerLegLeft),	 // ShinL
			-1,								 // FootL
			int(RagdollPart::UpperLegRight), // ThighR
			int(RagdollPart::LowerLegRight), // ShinR
			-1,								 // FootR
			-1,								 // Tail1
			-1,								 // Tail2
			-1,								 // Tail3
			-1,								 // Tail4
			-1,								 // EarL
			-1,								 // EarR
		};

		glm::mat4 PoseMatrix(const Engine::PhysicsPose& pose)
		{
			return glm::translate(glm::mat4(1.0f), pose.Position) * glm::mat4_cast(pose.Rotation);
		}

		void SetSkin(Engine::Scene& scene, entt::entity entity, const glm::mat4& world, const Palette& palette, std::uint64_t revision)
		{
			auto& registry = scene.GetRegistry();

			if (!registry.valid(entity))
			{
				return;
			}

			if (auto* transform = registry.try_get<Engine::Transform>(entity))
			{
				transform->SetPosition(glm::vec3(world[3]));
				transform->SetRotation(glm::quat_cast(glm::mat3(world)));
			}

			if (auto* skin = registry.try_get<Engine::SkinnedMeshRenderer>(entity))
			{
				skin->Palette = palette;
				skin->PoseRevision = revision;
			}
		}

	} // namespace

	glm::mat4 ManCatGame::ActorWorld(const Actor& actor) const
	{
		const float yaw = actor.ShownReady ? actor.ShownYaw : actor.Yaw;
		const glm::vec3 at = actor.Position + (actor.ShownReady ? actor.ShownOffset : glm::vec3(0.0f));
		glm::mat4 world = glm::translate(glm::mat4(1.0f), at) * glm::mat4_cast(glm::angleAxis(yaw, glm::vec3(0, 1, 0)));

		if (actor.Pitch != 0.0f || actor.Roll != 0.0f)
		{
			// Tilted about the middle of the body (a glide's dive, the lean into a grapnel pull).
			const glm::vec3 pivot(0.0f, 1.0f, 0.0f);
			world = world * glm::translate(glm::mat4(1.0f), pivot) * glm::mat4_cast(glm::angleAxis(actor.Pitch, glm::vec3(1, 0, 0))) *
				glm::mat4_cast(glm::angleAxis(actor.Roll, glm::vec3(0, 0, 1))) * glm::translate(glm::mat4(1.0f), -pivot);
		}

		return world;
	}

	glm::vec3 ManCatGame::JointWorld(const Actor& actor, Joint joint) const
	{
		return glm::vec3(ActorWorld(actor) * actor.Joints[joint][3]);
	}

	void ManCatGame::SpawnActor(Actor& actor, Look look, const glm::vec3& at, float yaw)
	{
		actor.Kind = look;
		actor.Position = at;
		actor.Yaw = yaw;
		actor.Seed = std::uniform_real_distribution<float>(0.0f, 100.0f)(random);
		actor.SwayReady = false;
		actor.ShownReady = false;
		actor.Base = IdlePose(0.0f, false);
		actor.Joints = ComputeJoints(actor.Base);
		ComputePalette(actor.Joints, actor.Skin);
		const bool drawn = GetRenderServices() && GetRenderServices()->HasRenderer() && GetRenderServices()->Bridge;
		const glm::mat4 world = ActorWorld(actor);
		const auto make = [&](const std::string& mesh, std::uint32_t material, std::size_t joints) -> entt::entity
		{
			const entt::entity e = CreateEntity(mesh);
			AddComponent<Engine::Transform>(e, Engine::Transform(glm::vec3(world[3]), glm::vec3(1.0f), glm::quat_cast(glm::mat3(world))));

			if (drawn)
			{
				Engine::SkinnedMeshRenderer skin;
				skin.Mesh = mesh;
				skin.MaterialSet = material;
				skin.Palette = joints == actor.Skin.size() ? actor.Skin : Palette(joints, { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 });
				skin.PoseRevision = 1;
				AddComponent<Engine::SkinnedMeshRenderer>(e, std::move(skin));
			}

			return e;
		};

		actor.Body = make(MeshName(look), look == Look::Hero ? materials.Hero : materials.Thug, JointCount);

		if (look == Look::Hero)
		{
			actor.Fur = make(std::string(MeshName(look)) + ".Fur", materials.Fur, JointCount);
			actor.Eyes = make(std::string(MeshName(look)) + ".Eyes", materials.Eyes, JointCount);
			actor.CapeEntity = make("ManCat.Cape", materials.Cape, Cape::Count);
		}
	}

	void ManCatGame::DestroyActor(Actor& actor)
	{
		if (actor.Body2 && actor.Body2->IsValid())
		{
			if (auto* world = GetPhysicsWorld())
			{
				actor.Body2->Destroy(*world);
			}
		}

		actor.Body2.reset();

		for (entt::entity& star : actor.Stars)
		{
			if (star != entt::null && GetRegistry().valid(star))
			{
				DestroyEntity(star);
			}

			star = entt::null;
		}

		for (entt::entity* e : { &actor.Body, &actor.Fur, &actor.Eyes, &actor.CapeEntity })
		{
			if (*e != entt::null && GetRegistry().valid(*e))
			{
				DestroyEntity(*e);
			}

			*e = entt::null;
		}
	}

	void ManCatGame::PlayClip(Actor& actor, ClipId clip, float speed, float hold)
	{
		// Out of whatever shows now (a strike into a strike, a strike out of a run) rather than
		// snapping to the clip's first key.
		if (actor.HasLastPose)
		{
			actor.ActionFrom = actor.LastPose;
			actor.ActionIn = 0.0f;
			actor.ActionInLength = std::clamp(0.05f / std::max(speed, 0.2f), 0.035f, 0.1f);
			actor.Weight = 1.0f;
		}

		actor.Action = clip;
		actor.ActionTime = 0.0f;
		actor.ActionSpeed = speed;
		actor.ActionHold = hold;
		actor.ActionMirror = false;
		actor.ActionStyle = Pose();
	}

	void ManCatGame::AnimateActor(Actor& actor, float dt, const Pose& base, float alert, int key, float blend)
	{
		actor.Time += dt;
		Pose pose = base;

		// The drawn facing and place chase the simulated ones.
		if (!actor.ShownReady || dt <= 0.0f)
		{
			actor.ShownReady = dt > 0.0f;
			actor.ShownYaw = actor.Yaw;
			actor.ShownOffset = glm::vec3(0.0f);
			actor.LastLogical = actor.Position;
		}
		else
		{
			float gap = actor.Yaw - actor.ShownYaw;
			gap = std::atan2(std::sin(gap), std::cos(gap));
			// Quick for small corrections, never slower than ~0.12 s for a half turn.
			actor.ShownYaw += gap * std::min(1.0f, dt * (16.0f + 10.0f * std::abs(gap)));
			actor.ShownYaw = std::atan2(std::sin(actor.ShownYaw), std::cos(actor.ShownYaw));

			const glm::vec3 step = actor.Position - actor.LastLogical;
			const float length = glm::length(step);
			const float plausible = 55.0f * dt + 0.01f; // Faster than any run, lunge or dive.

			if (length > 6.0f)
			{
				actor.ShownOffset = glm::vec3(0.0f); // A respawn or a teleport: cut.
			}
			else if (length > plausible)
			{
				actor.ShownOffset -= step * (1.0f - plausible / length);
			}

			actor.ShownOffset *= std::exp(-15.0f * dt);
			actor.LastLogical = actor.Position;
		}

		// A new movement state: crossfade from the last pose shown.
		if (key >= 0 && key != actor.BaseKey)
		{
			if (actor.HasLastPose && actor.BaseKey >= 0 && blend > 0.0f)
			{
				actor.BlendFrom = actor.LastPose;
				actor.BlendT = 0.0f;
				actor.BlendLength = blend;
			}

			actor.BaseKey = key;
		}

		if (actor.BlendT < 1.0f)
		{
			actor.BlendT = std::min(1.0f, actor.BlendT + dt / std::max(actor.BlendLength, 0.01f));
			const float s = actor.BlendT * actor.BlendT * (3.0f - 2.0f * actor.BlendT);
			pose = Lerp(actor.BlendFrom, base, s);
		}

		if (actor.Action != ClipId::Count)
		{
			const Clip& clip = GetClip(actor.Action);
			actor.ActionTime += dt * actor.ActionSpeed;
			Pose sampled = Sample(clip, std::min(actor.ActionTime, clip.Duration));

			if (actor.ActionMirror)
			{
				sampled = Mirror(sampled);
			}

			sampled = Add(sampled, actor.ActionStyle, 1.0f);

			if (actor.ActionIn < 1.0f)
			{
				actor.ActionIn = std::min(1.0f, actor.ActionIn + dt / std::max(actor.ActionInLength, 0.01f));
				const float s = actor.ActionIn * actor.ActionIn * (3.0f - 2.0f * actor.ActionIn);
				sampled = Lerp(actor.ActionFrom, sampled, s);
			}

			actor.ActionPose = sampled;
			actor.Weight = std::min(1.0f, actor.Weight + dt / 0.06f);

			if (actor.ActionTime >= clip.Duration + actor.ActionHold * actor.ActionSpeed)
			{
				actor.Action = ClipId::Count;
			}
		}
		else
		{
			// The last frame eases back into the movement.
			actor.Weight = std::max(0.0f, actor.Weight - dt / 0.2f);
		}

		if (actor.Weight > 0.0f)
		{
			const float w = actor.Weight * actor.Weight * (3.0f - 2.0f * actor.Weight);
			pose = Lerp(pose, actor.ActionPose, w);
		}

		// The hit reaction: an underdamped spring, so a blow bends him and he wobbles back.
		if (dt > 0.0f)
		{
			constexpr float Stiffness = 170.0f;
			constexpr float Damping = 11.0f;
			actor.ReactRate += (-actor.React * Stiffness - actor.ReactRate * Damping) * dt;
			actor.React += actor.ReactRate * dt;
			actor.ReactTwistRate += (-actor.ReactTwist * Stiffness - actor.ReactTwistRate * Damping) * dt;
			actor.ReactTwist += actor.ReactTwistRate * dt;
		}

		if (glm::length(actor.React) + std::abs(actor.ReactTwist) > 1e-3f)
		{
			// Pushed back: the spine arches back and the head whips; pushed sideways: the body
			// bends away, the head lags; the hips step with it.
			const float back = std::clamp(actor.React.y, -1.5f, 1.5f);
			const float right = std::clamp(actor.React.x, -1.5f, 1.5f);
			const float twist = std::clamp(actor.ReactTwist, -1.5f, 1.5f);
			Pose jolt; // Offsets from identity, added on top.
			jolt.Rotation[Spine] = Euler(14.0f * back, 10.0f * twist, -10.0f * right);
			jolt.Rotation[Chest] = Euler(12.0f * back, 14.0f * twist, -8.0f * right);
			jolt.Rotation[Neck] = Euler(10.0f * back, 8.0f * twist, -6.0f * right);
			jolt.Rotation[Head] = Euler(16.0f * back, 18.0f * twist, -12.0f * right);
			jolt.Rotation[ArmL] = Euler(-18.0f * back, 0.0f, -14.0f * std::abs(back) - 10.0f * right);
			jolt.Rotation[ArmR] = Euler(-18.0f * back, 0.0f, 14.0f * std::abs(back) - 10.0f * right);
			jolt.Rotation[ThighL] = Euler(-8.0f * back, 0.0f, 0.0f);
			jolt.Rotation[ThighR] = Euler(6.0f * back, 0.0f, 0.0f);
			jolt.Offset = glm::vec3(0.07f * right, -0.03f * std::abs(back), 0.08f * back);
			pose = Add(pose, jolt, 1.0f);
		}

		// Follow-through: the body's acceleration (in its own frame) knocks an underdamped spring,
		// and the loose parts ride it: the head nods and the arms swing on starts and stops, lean
		// out of turns, and the knees give on a landing, then all of it wobbles back.
		// (Skipped for the tiny steps of a hit stop: a position over a near-zero step is no velocity.)
		if (dt > 2e-3f)
		{
			const glm::vec3 at = actor.Position;
			glm::vec3 velocity = actor.SwayVelocity;

			if (!actor.SwayReady || glm::length(at - actor.SwayLast) > 2.5f)
			{
				actor.SwayReady = true;
				velocity = glm::vec3(0.0f);
				actor.SwayVelocity = velocity;
			}
			else
			{
				velocity = (at - actor.SwayLast) / dt;
			}

			glm::vec3 accel = (velocity - actor.SwayVelocity) / dt;
			const float most = 70.0f;

			if (glm::length(accel) > most)
			{
				accel *= most / glm::length(accel);
			}

			actor.SwayVelocity += (velocity - actor.SwayVelocity) * std::min(1.0f, dt * 30.0f);
			actor.SwayLast = at;
			const float yaw = actor.ShownReady ? actor.ShownYaw : actor.Yaw;
			const glm::vec3 local(glm::dot(accel, Right(yaw)), accel.y * actor.FootIk, glm::dot(accel, Forward(yaw)));
			constexpr float K = 95.0f;
			constexpr float C = 11.0f;
			actor.SwayRate += (-K * actor.Sway - C * actor.SwayRate - local) * dt;
			actor.Sway += actor.SwayRate * dt;
			actor.Sway = glm::clamp(actor.Sway, glm::vec3(-0.5f), glm::vec3(0.5f));
			actor.SwayRate = glm::clamp(actor.SwayRate, glm::vec3(-20.0f), glm::vec3(20.0f));

			if (!std::isfinite(actor.Sway.x + actor.Sway.y + actor.Sway.z + actor.SwayRate.x + actor.SwayRate.y + actor.SwayRate.z +
					actor.SwayVelocity.x + actor.SwayVelocity.y + actor.SwayVelocity.z))
			{
				actor.Sway = actor.SwayRate = actor.SwayVelocity = glm::vec3(0.0f);
				actor.SwayReady = false;
			}
		}

		{
			const float side = actor.Sway.x;	// + : thrown to his right.
			const float down = actor.Sway.y;	// - : pressed down (a landing).
			const float ahead = actor.Sway.z; // - : thrown back (speeding up), + : thrown forward (braking).
			Pose lag;
			lag.Rotation[Chest] = Euler(-8.0f * ahead, 0.0f, -8.0f * side);
			lag.Rotation[Neck] = Euler(-12.0f * ahead + 10.0f * down, 0.0f, -10.0f * side);
			lag.Rotation[Head] = Euler(-18.0f * ahead + 16.0f * down, 0.0f, -14.0f * side);
			lag.Rotation[ArmL] = Euler(45.0f * ahead, 0.0f, 30.0f * side - 18.0f * down);
			lag.Rotation[ArmR] = Euler(45.0f * ahead, 0.0f, 30.0f * side + 18.0f * down);
			lag.Rotation[ForearmL] = Euler(-20.0f * down, 0.0f, 0.0f);
			lag.Rotation[ForearmR] = Euler(-20.0f * down, 0.0f, 0.0f);
			lag.Rotation[ThighL] = Euler(-40.0f * down, 0.0f, 0.0f);
			lag.Rotation[ThighR] = Euler(-40.0f * down, 0.0f, 0.0f);
			lag.Rotation[ShinL] = Euler(70.0f * down, 0.0f, 0.0f);
			lag.Rotation[ShinR] = Euler(70.0f * down, 0.0f, 0.0f);
			lag.Rotation[FootL] = Euler(-30.0f * down, 0.0f, 0.0f);
			lag.Rotation[FootR] = Euler(-30.0f * down, 0.0f, 0.0f);
			lag.Offset = glm::vec3(0.0f, 0.22f * down, 0.0f);
			pose = Add(pose, lag, 1.0f);
		}

		// Nobody stands like a statue: a slow drift through the spine, head and hands.
		pose = Add(pose, LifeLayer(actor.Time, actor.Seed, 1.0f - 0.6f * actor.Weight), 1.0f);

		// The head turns to what he is watching (within what a neck can do).
		if (actor.LookWeight > 0.01f)
		{
			const glm::vec3 to = actor.LookAt - (actor.Position + glm::vec3(0.0f, 1.6f, 0.0f));
			const float yawTo = std::atan2(-to.x, -to.z);
			float turn = yawTo - actor.Yaw;
			turn = std::atan2(std::sin(turn), std::cos(turn));
			const float pitch = std::atan2(to.y, std::max(glm::length(glm::vec2(to.x, to.z)), 0.1f));
			const float yawDegrees = glm::degrees(std::clamp(turn, -1.2f, 1.2f)) * actor.LookWeight;
			const float pitchDegrees = glm::degrees(std::clamp(pitch, -0.5f, 0.4f)) * actor.LookWeight;
			pose.Rotation[Neck] = pose.Rotation[Neck] * Euler(-pitchDegrees * 0.3f, yawDegrees * 0.4f, 0.0f);
			pose.Rotation[Head] = pose.Rotation[Head] * Euler(-pitchDegrees * 0.6f, yawDegrees * 0.5f, 0.0f);
			pose.Rotation[Chest] = pose.Rotation[Chest] * Euler(0.0f, yawDegrees * 0.15f, 0.0f);
		}

		// The feet on the ground under them (kerbs, steps, slopes).
		if (actor.FootIk > 0.001f)
		{
			PlantFeet(pose, actor.FootGround[0], actor.FootGround[1], actor.FootIk);
		}

		// A hand on what it holds.
		if (actor.HandIk > 0.001f)
		{
			const glm::vec3 local(glm::inverse(ActorWorld(actor)) * glm::vec4(actor.HandTarget, 1.0f));
			ReachHand(pose, actor.HandLeft, local, actor.HandIk);
		}

		const float speed = glm::length(glm::vec2(actor.Velocity.x, actor.Velocity.z));
		AnimateTail(pose, actor.Time, speed, alert);
		actor.LastPose = pose;
		actor.HasLastPose = true;
		ApplyPose(actor, pose);
	}

	void ManCatGame::SenseFeet(Actor& actor, bool planted, float dt)
	{
		actor.FootIk += ((planted ? 1.0f : 0.0f) - actor.FootIk) * std::min(1.0f, dt * (planted ? 10.0f : 20.0f));

		if (!city || actor.FootIk <= 0.001f)
		{
			return;
		}

		const Joint feet[2] = { FootL, FootR };

		for (int side = 0; side < 2; ++side)
		{
			const glm::vec3 at = JointWorld(actor, feet[side]);
			const float floor = GroundAt(*city, at.x, at.z, actor.Position.y + 0.5f);
			const float wanted = std::clamp(floor - actor.Position.y, -0.45f, 0.45f);
			// Eased a little, so stepping onto a kerb is a step and not a snap.
			actor.FootGround[std::size_t(side)] += (wanted - actor.FootGround[std::size_t(side)]) * std::min(1.0f, dt * 18.0f);
		}
	}

	void ManCatGame::Jolt(Actor& actor, const glm::vec3& push, float strength)
	{
		const glm::vec3 flat(push.x, 0.0f, push.z);
		const float l = glm::length(flat);

		if (l < 1e-4f)
		{
			return;
		}

		const glm::vec3 d = flat / l;
		const float right = glm::dot(d, Right(actor.Yaw));
		const float back = -glm::dot(d, Forward(actor.Yaw));
		actor.ReactRate += glm::vec2(right, back) * 9.0f * strength;
		// A blow from the side turns him; which way depends on where it lands.
		actor.ReactTwistRate += right * 5.0f * strength * (back >= 0.0f ? 1.0f : -1.0f);
	}

	void ManCatGame::ApplyPose(Actor& actor, const Pose& pose)
	{
		actor.Joints = ComputeJoints(pose);

		if (actor.GetUpBlend > 0.0f)
		{
			// Out of the ragdoll's last pose into the animation.
			const float t = 1.0f - actor.GetUpBlend;
			const float s = t * t * (3.0f - 2.0f * t);

			for (std::size_t i = 0; i < JointCount; ++i)
			{
				const glm::vec3 pa = glm::vec3(actor.GetUpFrom[i][3]);
				const glm::vec3 pb = glm::vec3(actor.Joints[i][3]);
				const glm::quat qa = glm::quat_cast(glm::mat3(actor.GetUpFrom[i]));
				const glm::quat qb = glm::quat_cast(glm::mat3(actor.Joints[i]));
				glm::mat4 m = glm::mat4_cast(glm::slerp(qa, qb, s));
				m[3] = glm::vec4(glm::mix(pa, pb, s), 1.0f);
				actor.Joints[i] = m;
			}
		}

		ComputePalette(actor.Joints, actor.Skin);
		UploadSkin(actor);
	}

	void ManCatGame::UploadSkin(Actor& actor)
	{
		++actor.Revision;
		const glm::mat4 world = ActorWorld(actor);
		SetSkin(*this, actor.Body, world, actor.Skin, actor.Revision);
		SetSkin(*this, actor.Fur, world, actor.Skin, actor.Revision);
		SetSkin(*this, actor.Eyes, world, actor.Skin, actor.Revision);
	}

	void ManCatGame::StartRagdoll(Actor& actor, const glm::vec3& impulse, float spin)
	{
		auto* world = GetPhysicsWorld();

		if (!world)
		{
			return;
		}

		if (actor.Body2 && actor.Body2->IsValid())
		{
			actor.Body2->AddImpulse(*world, impulse, RagdollPart::Torso);
			return;
		}

		const glm::mat4 entity = ActorWorld(actor);
		JointMatrices current;

		for (std::size_t i = 0; i < JointCount; ++i)
		{
			current[i] = entity * actor.Joints[i];
		}

		Engine::RagdollDesc desc;
		desc.Pose.Position = glm::vec3(current[Pelvis][3]);
		desc.Pose.Rotation = glm::angleAxis(actor.ShownReady ? actor.ShownYaw : actor.Yaw, glm::vec3(0, 1, 0));
		desc.Height = 1.8f;
		desc.Mass = 75.0f;
		desc.Velocity = actor.Velocity;
		desc.AngularVelocity = glm::vec3(0.0f, spin, 0.0f);
		actor.Body2 = std::make_unique<Engine::Ragdoll>();

		if (!actor.Body2->Create(*world, desc))
		{
			actor.Body2.reset();
			return;
		}

		actor.Body2->AddImpulse(*world, impulse, RagdollPart::Torso);
		actor.Body2->AddImpulse(*world, impulse * 0.35f, RagdollPart::Head);
		const auto& parents = Parents();

		for (std::size_t i = 0; i < JointCount; ++i)
		{
			if (JointPart[i] >= 0)
			{
				Engine::PhysicsPose part;
				actor.Body2->GetPartPose(*world, static_cast<RagdollPart>(JointPart[i]), part);
				actor.RagdollOffset[i] = glm::inverse(PoseMatrix(part)) * current[i];
			}
			else
			{
				actor.RagdollOffset[i] = glm::inverse(current[std::size_t(parents[i])]) * current[i];
			}
		}

		actor.RagdollWorld = current;
		actor.RagdollTime = 0.0f;
		actor.PoseFrozen = false;
		actor.GetUpBlend = 0.0f;
		actor.Action = ClipId::Count;
		actor.Weight = 0.0f;
		actor.HasLastPose = false;
		actor.BaseKey = -1;
	}

	void ManCatGame::UpdateRagdoll(Actor& actor, float dt)
	{
		auto* world = GetPhysicsWorld();

		if (!world || !actor.Body2 || !actor.Body2->IsValid())
		{
			return;
		}

		actor.RagdollTime += dt;
		const auto& parents = Parents();

		for (std::size_t i = 0; i < JointCount; ++i)
		{
			if (JointPart[i] >= 0)
			{
				Engine::PhysicsPose part;
				actor.Body2->GetPartPose(*world, static_cast<RagdollPart>(JointPart[i]), part);
				actor.RagdollWorld[i] = PoseMatrix(part) * actor.RagdollOffset[i];
			}
			else
			{
				actor.RagdollWorld[i] = actor.RagdollWorld[std::size_t(parents[i])] * actor.RagdollOffset[i];
			}
		}

		// The entity follows the pelvis (so culling and gameplay see where the body is).
		const glm::vec3 pelvis = glm::vec3(actor.RagdollWorld[Pelvis][3]);
		const float floor = city ? GroundAt(*city, pelvis.x, pelvis.z, pelvis.y + 0.5f) : 0.0f;
		actor.Position = glm::vec3(pelvis.x, std::max(floor, pelvis.y - 1.2f), pelvis.z);
		actor.Velocity = glm::vec3(0.0f);
		const glm::mat4 inverse = glm::inverse(ActorWorld(actor));

		for (std::size_t i = 0; i < JointCount; ++i)
		{
			actor.Joints[i] = inverse * actor.RagdollWorld[i];
		}

		ComputePalette(actor.Joints, actor.Skin);
		UploadSkin(actor);

		// Fell into the sea or through the world: let it rest where it is.
		if (pelvis.y < SeaLevel - 5.0f)
		{
			actor.Body2->Destroy(*world);
			actor.Body2.reset();
			actor.PoseFrozen = true;
		}
	}

	void ManCatGame::EndRagdoll(Actor& actor)
	{
		auto* world = GetPhysicsWorld();

		if (!actor.Body2)
		{
			return;
		}

		// Face the way the chest ended up pointing (flattened), standing where the pelvis lies.
		const glm::vec3 pelvis = glm::vec3(actor.RagdollWorld[Pelvis][3]);
		glm::vec3 forward = -glm::vec3(actor.RagdollWorld[Chest][2]);
		forward.y = 0.0f;

		if (glm::length(forward) > 0.1f)
		{
			forward = glm::normalize(forward);
			actor.Yaw = std::atan2(-forward.x, -forward.z);
		}

		const float floor = city ? GroundAt(*city, pelvis.x, pelvis.z, pelvis.y + 0.5f) : 0.0f;
		actor.Position = glm::vec3(pelvis.x, floor, pelvis.z);
		// Standing where the ragdoll lies: what is drawn starts from here, not from before.
		actor.ShownYaw = actor.Yaw;
		actor.ShownOffset = glm::vec3(0.0f);
		actor.LastLogical = actor.Position;
		const glm::mat4 inverse = glm::inverse(ActorWorld(actor));

		for (std::size_t i = 0; i < JointCount; ++i)
		{
			actor.GetUpFrom[i] = inverse * actor.RagdollWorld[i];
		}

		actor.GetUpBlend = 1.0f;

		if (world && actor.Body2->IsValid())
		{
			actor.Body2->Destroy(*world);
		}

		actor.Body2.reset();
		actor.PoseFrozen = false;
	}

} // namespace Game::ManCat
