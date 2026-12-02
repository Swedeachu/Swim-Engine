#include "Engine/Components/Light.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/ParticleEmitter.h"
#include "Engine/Components/Transform.h"
#include "Engine/Math/VectorMath.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Utility/RandomUtils.h"
#include "Game/SandboxContent.h"
#include "Game/Scenes/PortalEndless.h"
#include "Game/Scenes/PortalEndlessShared.h"
#include "Game/Scenes/PortalSceneShared.h"

#include <algorithm>
#include <cmath>
#include <utility>

// Platforms, walkways, sentries, suction tubes, what gel comes from, and jobs.
namespace Game
{

	using namespace PortalEndlessDetail;
	using namespace PortalSceneDetail;
	using namespace Swim::Render;

	namespace
	{

		constexpr float PlatformSpeed = 3.6f;
		constexpr float PlatformWait = 1.5f;

		constexpr float SlabLength = 2.0f;
		constexpr float SlabHalfHeight = 0.1f;
		constexpr float SlabsPerSecond = 7.0f;
		constexpr float SlabsMoving = 2.5f; // At a time.

		constexpr float SentryRange = 28.0f;
		constexpr float SentryCone = 0.5736f; // The cosine of 55 degrees.
		constexpr float SentryNotices = 0.9613f;	// Within 16 degrees of its ray.
		constexpr float SentryOnTarget = 0.9925f;	// 7 degrees.
		constexpr float SentryLocks = 0.9f;			// Seconds on target, and at its range
		constexpr float SentryLocksFar = 2.0f;		// this much more: it goes by the square.
		constexpr float SentryGivesUp = 4.0f;
		constexpr float SentryTurns = 1.2f;	 // Radians per second: as it sweeps and locks on,
		constexpr float SentryTracks = 0.9f; // and as it fires.
		constexpr float SentryFalls = 1.2f;
		constexpr float SentryTipped = 0.6f;
		constexpr float SentryIgnites = 0.35f; // Seconds in a ray,
		constexpr float SentryCools = 0.8f;	   // and out of it again.
		constexpr float SentryBurns = 3.2f;
		constexpr float BlastReach = 7.0f;
		constexpr float BlastIgnites = 3.5f;
		constexpr float BlastThrows = 15.0f;
		constexpr float BlastShoves = 8.0f;
		constexpr float BoltEvery = 0.11f;
		constexpr float BoltLength = 30.0f;
		constexpr float BoltSpread = 0.035f;
		constexpr float PushGrounded = 1.8f;
		constexpr float PushAirborne = 0.7f;
		constexpr glm::vec3 EyeAt{ 0.0f, 0.51f, 0.33f };
		constexpr std::uint32_t Solid = PortalLayers::World | PortalLayers::Props | PortalLayers::Bridges;

		constexpr float GelPerSecond = 17.0f;
		constexpr float GelNear = 45.0f;

		constexpr float VentReach = 22.5f;
		constexpr float VentRiftFinds = 12.0f; // A rift farther from its mouth than this does not draw.
		constexpr float VentRiftCone = 0.7f;   // Nor one this far off its axis (a cosine).
		constexpr float VentRiftReach = 9.0f;  // From the far rift, when the near one is right at its mouth,
		constexpr float VentRiftLeast = 4.0f;  // and when it is as far as it can be.
		constexpr float VentRiftSpread = 0.5f; // In front of the far rift (a cosine).
		constexpr float VentHolds = 5.0f;	   // So near that one is lifted off the ground.
		constexpr float VentGulps = 1.0f;
		constexpr float VentBlows = 7.0f;
		constexpr float VentBlowSpeed = 11.0f; // What is slower than this out of its outlet is pushed.
		constexpr float VentRide = 17.0f;  // m/s through the tube,
		constexpr float VentStart = 7.0f;  // and at least that at first.
		constexpr float VentWaits = 3.0f;  // Before it pulls again at what it threw. It would catch it in the air.
		constexpr float VentFlung = 8.0f;  // Through the air it lets go of who is faster.
		constexpr float WarpNear = 45.0f;
		constexpr float VentCone = 0.2f; // The cosine of how wide it reaches.

		constexpr float CubeLeast = 20.0f; // Lighter things are no cubes.

		// Fills a unit cube: a foot, a column and a broad head with a fin.
		Engine::MeshLibrary::MeshHandle SentryMesh(Engine::RenderServices& render)
		{
			namespace Shapes = Engine::ProceduralMeshes;

			if (const auto found = render.Meshes->Find("Portals/Sentry"); found.IsValid())
			{
				return found;
			}

			Shapes::MeshData data;
			AppendMesh(data, Shapes::MakeBox({ 0.5f, 0.05f, 0.5f }), { 0.0f, -0.45f, 0.0f });
			AppendMesh(data, Shapes::MakeBox({ 0.36f, 0.04f, 0.36f }), { 0.0f, -0.36f, 0.0f });
			AppendMesh(data, Shapes::MakeBox({ 0.26f, 0.25f, 0.3f }), { 0.0f, -0.07f, 0.0f });
			AppendMesh(data, Shapes::MakeBox({ 0.46f, 0.15f, 0.46f }), { 0.0f, 0.32f, 0.0f });
			AppendMesh(data, Shapes::MakeBox({ 0.3f, 0.09f, 0.04f }), { 0.0f, 0.33f, 0.46f });
			AppendMesh(data, Shapes::MakeBox({ 0.06f, 0.03f, 0.4f }), { 0.0f, 0.47f, -0.05f });
			return render.Meshes->Register("Portals/Sentry", data);
		}

		using Engine::ToArray;

		// What a vent pulls toward: its mouth, and in front of the other rift the one it sees.
		struct VentSource
		{
			glm::vec3 Position{ 0.0f };
			glm::vec3 Normal{ 0.0f };
			float Reach = VentReach;
			bool IsRift = false;
		};

		// Which way, and how strongly (0..1).
		struct VentPull
		{
			glm::vec3 Along{ 0.0f };
			float Strength = 0.0f;
			float Distance = 0.0f;
			bool IsRift = false;
		};

	} // namespace

	// --- Platforms and walkways ---

	void PortalEndless::AddPlatform(Chamber& chamber, const glm::vec3& from, const glm::vec3& to, std::uint32_t needs)
	{
		const auto cube = GetMesh(Engine::BuiltinMesh::Cube);
		Platform platform;
		platform.From = At(chamber, from);
		platform.To = At(chamber, to);
		platform.Needs = needs;
		platform.Entity = Place(chamber, "Platform", cube, Steel(), from, PlatformHalf * 2.0f);
		AddBoxBody(*this, platform.Entity, Engine::RigidbodyType::Kinematic, glm::vec3(0.5f));

		// What shows around a pane on it, and a light below.
		platform.Pane = Place(chamber, "Platform pane", cube, GetMaterial("Platform pane", glm::vec3(0.8f, 0.82f, 0.85f), 0.0f, 0.3f), from,
			{ PlatformHalf.x * 1.8f, PlatformHalf.y * 2.0f + 0.016f, PlatformHalf.z * 1.8f });
		platform.Light = Place(chamber, "Platform light", cube, Glow({ 0.5f, 0.8f, 1.0f }, 3.0f), from,
			{ PlatformHalf.x * 2.02f, 0.06f, PlatformHalf.z * 2.02f });
		chamber.Platforms.push_back(platform);
	}

	void PortalEndless::AddWalkway(Chamber& chamber, const glm::vec3& from, const glm::vec3& to, std::uint32_t needs)
	{
		const float length = glm::distance(from, to);
		const int count = std::max(static_cast<int>(std::round(length / SlabLength)), 1);
		const float each = length / float(count);
		const glm::vec3 along = glm::normalize(glm::vec3(to.x - from.x, 0.0f, to.z - from.z));
		const glm::vec3 across(std::abs(along.z), 0.0f, std::abs(along.x));
		Walkway walkway;
		walkway.Needs = needs;
		walkway.Across = Along(chamber, across);
		walkway.Drop = from.y - float(chamber.Plan.Water) + 1.0f;

		for (int i = 0; i < count; ++i)
		{
			const glm::vec3 place = glm::mix(from, to, (float(i) + 0.5f) / float(count)) - glm::vec3(0.0f, SlabHalfHeight, 0.0f);
			const entt::entity slab = Place(chamber, "Walkway", GetMesh(Engine::BuiltinMesh::Cube),
				GetMaterial("Walkway", glm::vec3(0.72f, 0.75f, 0.79f), 0.6f, 0.35f), place - glm::vec3(0.0f, walkway.Drop, 0.0f),
				glm::abs(along) * (each - 0.05f) + across * (WalkHalf * 2.0f) + glm::vec3(0.0f, SlabHalfHeight * 2.0f, 0.0f));
			AddBoxBody(*this, slab, Engine::RigidbodyType::Kinematic, glm::vec3(0.5f));
			walkway.Slabs.push_back(slab);
			walkway.Places.push_back(At(chamber, place));
		}

		chamber.Walkways.push_back(std::move(walkway));
	}

	void PortalEndless::UpdatePlatforms(Chamber& chamber, float dt)
	{
		auto& registry = GetRegistry();

		for (Platform& platform : chamber.Platforms)
		{
			const float distance = std::max(glm::distance(platform.From, platform.To), 0.01f);
			const bool on = chamber.IsOn(platform.Needs);

			if (!on)
			{
				platform.Way = platform.At > 0.5f ? 1.0f : -1.0f;
				platform.Wait = 0.0f;
			}

			platform.Wait = std::max(platform.Wait - dt, 0.0f);
			const float left = platform.Way > 0.0f ? 1.0f - platform.At : platform.At;

			if (platform.Wait <= 0.0f && left > 0.0f)
			{
				// Gently off one end and onto the other.
				const float ease = std::min(0.2f + std::min(platform.At, 1.0f - platform.At) * distance * 0.8f, 1.0f);
				platform.At = std::clamp(platform.At + platform.Way * PlatformSpeed * ease * dt / distance, 0.0f, 1.0f);
			}
			else if (on && left <= 0.0f)
			{
				platform.Way = -platform.Way;
				platform.Wait = PlatformWait;
			}

			auto& transform = registry.get<Engine::Transform>(platform.Entity);
			const glm::vec3 next = glm::mix(platform.From, platform.To, platform.At);
			platform.Velocity = dt > 0.0f ? (next - transform.GetPosition()) / dt : glm::vec3(0.0f);
			platform.Moving = glm::length(platform.Velocity) > 0.05f;

			if (platform.Moving)
			{
				transform.SetPosition(next);
			}
		}
	}

	glm::vec3 PortalEndless::GetGroundVelocity(Engine::BodyHandle ground) const
	{
		for (const auto& [index, chamber] : chambers)
		{
			for (const Platform& platform : chamber.Platforms)
			{
				const auto* rigidbody = GetRegistry().try_get<Engine::Rigidbody>(platform.Entity);

				if (rigidbody && rigidbody->body == ground)
				{
					return platform.Velocity;
				}
			}
		}

		return glm::vec3(0.0f);
	}

	void PortalEndless::UpdateWalkways(Chamber& chamber, float dt)
	{
		auto& registry = GetRegistry();

		for (Walkway& walkway : chamber.Walkways)
		{
			const bool on = chamber.Ready && chamber.IsOn(walkway.Needs);
			const float all = float(walkway.Slabs.size()) + SlabsMoving;

			if (on != walkway.On)
			{
				walkway.On = on;
				sounds.PlayAt(on ? "walk_out" : "walk_in", walkway.Places[on ? 0 : walkway.Places.size() / 2]);
			}

			const float before = walkway.Out;
			walkway.Out = std::clamp(walkway.Out + (on ? SlabsPerSecond : -SlabsPerSecond) * dt, 0.0f, all);

			if (walkway.Out == before)
			{
				continue;
			}

			for (std::size_t i = 0; i < walkway.Slabs.size(); ++i)
			{
				// Up out of the water, turning over once.
				const float out = glm::smoothstep(0.0f, 1.0f, std::clamp((walkway.Out - float(i)) / SlabsMoving, 0.0f, 1.0f));
				auto& transform = registry.get<Engine::Transform>(walkway.Slabs[i]);
				transform.SetPosition(walkway.Places[i] - glm::vec3(0.0f, walkway.Drop * (1.0f - out), 0.0f));
				transform.SetRotation(glm::angleAxis(glm::pi<float>() * (1.0f - out), walkway.Across));
			}
		}
	}

	// --- Sentries ---

	void PortalEndless::AddSentry(Chamber& chamber, const glm::vec3& position, const glm::vec3& facing, std::size_t source)
	{
		const glm::vec3 home = At(chamber, position + glm::vec3(0.0f, SentrySize.y * 0.5f + 0.02f, 0.0f));
		const glm::quat rotation = RotationFromZ(Along(chamber, facing));
		Sentry sentry;
		const auto add = [&](const char* name, Engine::BuiltinMesh mesh, std::uint32_t material)
		{
			const entt::entity entity = Place(chamber, name, GetMesh(mesh), material, position, glm::vec3(0.1f));
			GetRegistry().get<Engine::Transform>(entity).SetPosition(Parked);
			return entity;
		};
		sentry.Eye = add("Sentry eye", Engine::BuiltinMesh::Sphere, Glow(SentryColor, 8.0f));

		ParticleEmitterDesc flames;
		flames.Capacity = 160;
		flames.Rate = 150.0f;
		flames.Shape = ParticleShape::Box;
		flames.ShapeExtent = { SentrySize.x * 0.5f, SentrySize.y * 0.48f, SentrySize.z * 0.5f };
		flames.ConeAngle = 0.25f;
		flames.SpeedMin = 0.3f;
		flames.SpeedMax = 1.1f;
		flames.Gravity = { 0.0f, 2.6f, 0.0f };
		flames.LifetimeMin = 0.3f;
		flames.LifetimeMax = 0.75f;
		flames.SizeMin = 0.35f;
		flames.SizeMax = 0.7f;
		flames.Material = ParticleMaterial::Fire;
		flames.Facing = ParticleFacing::UprightY;
		flames.AspectMin = 1.2f;
		flames.AspectMax = 1.9f;
		flames.SizeOverLife = Curve(0.7f, 1.0f, 0.15f);
		flames.ColorOverLife.KeyCount = 4;
		flames.ColorOverLife.Times = { 0.0f, 0.15f, 0.55f, 1.0f };
		flames.ColorOverLife.Colors = { { { 4.0f, 1.9f, 0.45f, 0.0f }, { 4.0f, 1.7f, 0.35f, 1.0f }, { 2.2f, 0.6f, 0.06f, 0.8f },
			{ 0.7f, 0.1f, 0.0f, 0.0f } } };
		sentry.Flames = PlaceEmitter(chamber, "Sentry flames", flames, position, false);
		ParticleEmitterDesc smoke = flames;
		smoke.Capacity = 90;
		smoke.Material = ParticleMaterial::Smoke;
		smoke.Facing = ParticleFacing::Camera;
		smoke.RotationMax = glm::two_pi<float>();
		smoke.AspectMin = smoke.AspectMax = 1.0f;
		smoke.Rate = 26.0f;
		smoke.Blend = ParticleBlendMode::AlphaBlend;
		smoke.ShapeExtent = { 0.15f, 0.1f, 0.15f };
		smoke.Gravity = { 0.0f, 0.7f, 0.0f };
		smoke.LifetimeMin = 1.4f;
		smoke.LifetimeMax = 2.6f;
		smoke.SizeMin = 0.6f;
		smoke.SizeMax = 1.0f;
		smoke.SizeOverLife = Curve(0.35f, 0.8f, 1.3f);
		smoke.ColorOverLife.Colors = { { { 0.02f, 0.02f, 0.022f, 0.0f }, { 0.02f, 0.02f, 0.022f, 0.4f }, { 0.035f, 0.035f, 0.04f, 0.22f },
			{ 0.05f, 0.05f, 0.055f, 0.0f } } };
		sentry.Smoke = PlaceEmitter(chamber, "Sentry smoke", smoke, position, false);
		ParticleEmitterDesc blast = flames;
		blast.Capacity = 70;
		blast.Rate = 0.0f;
		blast.Duration = 1.0f;
		blast.Looping = false;
		blast.Bursts = { { 0.0f, 70 } };
		blast.Facing = ParticleFacing::Camera;
		blast.Shape = ParticleShape::Sphere;
		blast.ShapeExtent = { 0.5f, 0.0f, 0.0f };
		blast.ConeAngle = 1.9f;
		blast.SpeedMin = 1.0f;
		blast.SpeedMax = 8.0f;
		blast.Drag = 4.5f;
		blast.LifetimeMin = 0.35f;
		blast.LifetimeMax = 0.85f;
		blast.SizeMin = 0.9f;
		blast.SizeMax = 1.9f;
		blast.RotationMax = glm::two_pi<float>();
		blast.AspectMin = blast.AspectMax = 1.0f;
		blast.SizeOverLife = Curve(0.5f, 1.0f, 0.8f);
		sentry.Blast = PlaceEmitter(chamber, "Sentry blast", blast, position, false);
		sentry.FireLight = AddLight(Engine::LightKind::Point, At(chamber, position), { 0.0f, -1.0f, 0.0f }, { 1.0f, 0.45f, 0.12f }, 9.0f, 7.0f, false);
		GetRegistry().get<Engine::Light>(sentry.FireLight).Enabled = false;
		chamber.Entities.push_back(sentry.FireLight);
		sentry.Dot = add("Sentry dot", Engine::BuiltinMesh::Sphere, Glow(SentryColor, 14.0f));
		GetRegistry().get<Engine::Transform>(sentry.Dot).SetScale(glm::vec3(0.045f));
		AddMark(chamber, position, 1.5f, SignalColor(source), 0.5f);
		sentry.Done = AddMark(chamber, position, 1.2f, SignalColor(source), 6.0f);
		sentry.Mark = At(chamber, position + glm::vec3(0.0f, 0.02f, 0.0f));
		sentry.Look = sentry.Shown = sentry.Seen = rotation * glm::vec3(0.0f, 0.0f, 1.0f);
		sentry.Sweep = Roll(chamber, 0.0f, 20.0f);

		for (entt::entity& arm : sentry.Arms)
		{
			arm = add("Sentry arm", Engine::BuiltinMesh::Cube, Steel());
		}

		const std::size_t index = chamber.Sentries.size();
		chamber.Sentries.push_back(sentry);

		// Once there is a floor.
		chamber.Finishing.push_back(
			[this, &chamber, index, home, rotation]()
			{
				const glm::vec3 color(0.13f, 0.14f, 0.16f);
				const std::uint32_t material = GetMaterial("Sentry", color, 0.5f, 0.4f);
				Prop& prop = props[AddProp("Sentry", false, home, SentrySize, SentryMass, &material)];
				prop.Color = color;
				chamber.Sentries[index].Entity = prop.Entity;
				GetRegistry().get<Engine::Transform>(prop.Entity).SetRotation(rotation);

				if (HasRenderer())
				{
					for (const entt::entity entity : { prop.Entity, prop.Copy })
					{
						GetRegistry().patch<Engine::MeshRenderer>(entity,
							[this](Engine::MeshRenderer& renderer)
							{
								if (!renderer.Parts.empty())
								{
									renderer.Parts.front().Mesh = SentryMesh(*GetRenderServices());
								}
							});
					}
				}
			});
	}

	std::optional<PortalEndless::Aim> PortalEndless::FindAim(const glm::vec3& eye, const glm::vec3& forward) const
	{
		const glm::vec3 target = player->GetCenter() + glm::vec3(0.0f, 0.15f, 0.0f);
		const auto look = [&](const glm::vec3& at, std::optional<std::uint32_t> through) -> std::optional<Aim>
		{
			const glm::vec3 offset = at - eye;
			const float distance = glm::length(offset);

			if (distance > SentryRange || distance < 0.1f)
			{
				return std::nullopt;
			}

			const glm::vec3 direction = offset / distance;

			if (glm::dot(direction, forward) < SentryCone || portals->FindCrossing(eye, at) != through ||
				portals->Raycast(eye, direction, distance - 0.05f, { PortalLayers::World, Solid }))
			{
				return std::nullopt;
			}

			return Aim{ direction, distance };
		};

		if (const auto direct = look(target, std::nullopt))
		{
			return direct;
		}

		// Where the player seems to be, seen through each rift.
		for (std::uint32_t i = 0; i < portals->GetPortals().size(); ++i)
		{
			if (portals->IsOpen(i))
			{
				if (const auto seen = look(portals->GetWarp(portals->GetPortals()[i].Link).Point(target), i))
				{
					return seen;
				}
			}
		}

		return std::nullopt;
	}

	PortalEndless::Shot PortalEndless::TraceShot(const glm::vec3& start, const glm::vec3& direction, float left) const
	{
		glm::vec3 from = start;
		glm::vec3 along = direction;
		Shot shot;

		for (int i = 0; i < 4 && left > 0.1f; ++i)
		{
			const auto [length, hit, crossing] = portals->TraceRay(from, along, left, { PortalLayers::World, Solid });
			const auto [closest, distance] =
				FindClosest(from, along, length, player->GetCenter(), player->GetFootOffset() - Engine::PortalCharacter::Radius);

			if (distance < Engine::PortalCharacter::Radius)
			{
				shot.Runs.emplace_back(from, from + along * closest);
				shot.HitsPlayer = true;
				return shot;
			}

			shot.Runs.emplace_back(from, from + along * length);

			if (!crossing)
			{
				return shot;
			}

			const auto warp = portals->GetWarp(*crossing);
			from = warp.Point(from + along * length);
			along = glm::normalize(warp.Vector(along));
			from += along * 0.02f;
			left -= length;
		}

		return shot;
	}

	void PortalEndless::FireBolt(Sentry& sentry, const glm::vec3& muzzle, const glm::vec3& direction)
	{
		const glm::vec3 along = glm::normalize(direction + Engine::RandVec3(-1, 1) * BoltSpread);
		const Shot shot = TraceShot(muzzle, along, BoltLength);
		sentry.Flash = 1.0f;
		sounds.PlayAt("sentry_fire", muzzle);

		for (const auto& [from, to] : shot.Runs)
		{
			bolts.push_back({ from, to, 0.0f });
		}

		if (shot.HitsPlayer)
		{
			// A push, and nothing worse.
			const auto& [from, to] = shot.Runs.back();
			const glm::vec3 flat(to.x - from.x, 0.0f, to.z - from.z);
			const float size = glm::length(flat);
			player->Shove(size > 0.01f ? flat / size * (player->IsGrounded() ? PushGrounded : PushAirborne) : glm::vec3(0.0f));
			ShakeView(0.5f);
			sounds.Play("sentry_hit");
		}
	}

	void PortalEndless::UpdateSentry(Sentry& sentry, float dt)
	{
		if (sentry.State == SentryState::Dead || sentry.Entity == entt::null)
		{
			return;
		}

		const auto* world = GetPhysicsWorld();
		const auto* rigidbody = IsValid(sentry.Entity) ? GetRegistry().try_get<Engine::Rigidbody>(sentry.Entity) : nullptr;

		if (!rigidbody)
		{
			// Dissolved.
			sentry.State = SentryState::Dead;
			sentry.Entity = entt::null;
			return;
		}

		Engine::PhysicsPose pose;

		if (!world || !world->GetBodyPose(rigidbody->body, pose))
		{
			return;
		}

		const auto enter = [&](SentryState state, const char* sound)
		{
			sentry.State = state;
			sentry.Clock = 0.0f;
			sentry.NextBolt = 0.0f;

			if (sound)
			{
				sounds.PlayAt(sound, pose.Position);
			}
		};
		const bool held = player->GetHeld() == sentry.Entity;
		const glm::vec3 up = pose.Rotation * glm::vec3(0.0f, 1.0f, 0.0f);
		const glm::vec3 forward = pose.Rotation * glm::vec3(0.0f, 0.0f, 1.0f);
		sentry.Clock += dt;

		if (held)
		{
			if (sentry.State != SentryState::Watching)
			{
				enter(SentryState::Watching, nullptr);
			}

			sentry.Lock = 0.0f;
			sentry.Look = forward;
			return;
		}

		if (sentry.State != SentryState::Falling && up.y < SentryTipped)
		{
			enter(SentryState::Falling, "sentry_down");
		}

		const auto fire = [&](const glm::vec3& direction)
		{
			for (sentry.NextBolt -= dt; sentry.NextBolt <= 0.0f; sentry.NextBolt += BoltEvery)
			{
				const float side = Engine::RandFloat(0.0f, 1.0f) < 0.5f ? -1.0f : 1.0f;
				FireBolt(sentry, pose.Position + pose.Rotation * glm::vec3(side * 0.36f, 0.2f, 0.34f), direction);
			}
		};

		if (sentry.State == SentryState::Falling)
		{
			if (sentry.Clock < SentryFalls)
			{
				const glm::vec3 wild = Engine::RandVec3(-0.6f, 0.6f);
				sentry.Look = glm::normalize(forward + wild * 0.7f);
				fire(glm::normalize(forward + wild));
			}
			else
			{
				enter(SentryState::Dead, "sentry_off");
			}

			return;
		}

		const auto aim = sentry.Burns() ? std::nullopt : FindAim(pose.Position + pose.Rotation * EyeAt, forward);

		const auto turnTo = [&](const glm::vec3& wanted, float rate)
		{
			const float angle = std::acos(std::clamp(glm::dot(sentry.Look, wanted), -1.0f, 1.0f));
			const glm::vec3 axis = glm::cross(sentry.Look, wanted);

			if (angle > 1.0e-3f && glm::dot(axis, axis) > 1.0e-8f)
			{
				sentry.Look = glm::normalize(glm::angleAxis(std::min(rate * dt, angle), glm::normalize(axis)) * sentry.Look);
			}
		};

		// Around that direction: aside and up at paces of their own.
		const auto sweep = [&](const glm::vec3& middle, float aside, float high, float pace)
		{
			const glm::vec3 across = glm::cross(middle, up);
			const glm::vec3 right = glm::dot(across, across) > 1.0e-4f ? glm::normalize(across) : pose.Rotation * glm::vec3(1.0f, 0.0f, 0.0f);
			sentry.Sweep += dt * pace;
			turnTo(glm::normalize(glm::angleAxis(aside * std::sin(sentry.Sweep * 1.5f), up)
					   * glm::angleAxis(high * std::sin(sentry.Sweep * 2.5f), right) * middle),
				SentryTurns);
		};

		// It has other worries.
		if (sentry.Burns())
		{
			sentry.State = SentryState::Searching;
			sentry.Clock = sentry.Lock = 0.0f;
			sweep(forward, 0.8f, 0.5f, 7.0f);
			return;
		}

		const bool notices = aim && glm::dot(aim->Direction, sentry.Look) > SentryNotices;
		sentry.Seen = aim ? aim->Direction : sentry.Seen;

		switch (sentry.State)
		{
		case SentryState::Watching:
			sentry.Lock = 0.0f;
			sweep(forward, 0.6f, 0.16f, 0.6f);

			if (notices)
			{
				enter(SentryState::Locking, "sentry_spot");
			}

			break;
		case SentryState::Locking:
			if (!aim)
			{
				enter(SentryState::Searching, nullptr);
				break;
			}

			turnTo(aim->Direction, SentryTurns);

			if (glm::dot(aim->Direction, sentry.Look) > SentryOnTarget)
			{
				const float far = aim->Distance / SentryRange;
				sentry.Lock += dt / (SentryLocks + SentryLocksFar * far * far);
			}
			else
			{
				sentry.Lock = std::max(sentry.Lock - dt * 0.6f, 0.0f);
			}

			if (sentry.Lock >= 1.0f)
			{
				enter(SentryState::Firing, nullptr);
				sounds.PlayAt("sentry_spot", pose.Position, 0.7f, 1.5f);
			}

			break;
		case SentryState::Firing:
			if (!aim)
			{
				enter(SentryState::Searching, nullptr);
				break;
			}

			turnTo(aim->Direction, SentryTracks);
			fire(sentry.Look);
			break;
		case SentryState::Searching:
			sentry.Lock = 0.0f;
			sweep(sentry.Seen, 0.35f, 0.2f, 1.4f);

			if (notices)
			{
				enter(SentryState::Locking, "sentry_spot");
			}
			else if (sentry.Clock > SentryGivesUp)
			{
				enter(SentryState::Watching, "sentry_lost");
			}

			break;
		default:
			break;
		}
	}

	void PortalEndless::UpdateFires(float dt)
	{
		std::vector<Sentry*> done;

		for (auto& [index, chamber] : chambers)
		{
			for (Sentry& sentry : chamber.Sentries)
			{
				const bool lit = std::exchange(sentry.Lit, false);

				if (sentry.Entity == entt::null || !IsValid(sentry.Entity))
				{
					sentry.Burn = -1.0f;
					continue;
				}

				if (!sentry.Burns())
				{
					sentry.Heat = std::clamp(sentry.Heat + (lit ? dt / SentryIgnites : -dt / SentryCools), 0.0f, 1.0f);

					if (sentry.Heat >= 1.0f)
					{
						sentry.Burn = 0.0f;
						sounds.PlayAt("sentry_burn", GetRegistry().get<Engine::Transform>(sentry.Entity).GetPosition());
					}
				}
				else if ((sentry.Burn += dt) > SentryBurns)
				{
					done.push_back(&sentry);
				}
			}
		}

		for (Sentry* sentry : done)
		{
			Explode(*sentry);
		}
	}

	void PortalEndless::Explode(Sentry& sentry)
	{
		auto* world = GetPhysicsWorld();
		auto& registry = GetRegistry();
		const glm::vec3 center = registry.get<Engine::Transform>(sentry.Entity).GetPosition();

		if (player->GetHeld() == sentry.Entity)
		{
			player->Release();
		}

		RemovePropOf(sentry.Entity, false);
		sentry.Entity = entt::null;
		sentry.State = SentryState::Dead;
		sentry.Burn = -1.0f;
		sounds.PlayAt("sentry_blast", center);
		const float far = glm::distance(center, player->GetCenter());
		ShakeView(std::clamp(1.6f - far / 12.0f, 0.0f, 1.2f));

		auto& fireball = registry.get<Engine::ParticleEmitter>(sentry.Blast);
		registry.get<Engine::Transform>(sentry.Blast).SetPosition(center);
		fireball.Emitting = true;
		++fireball.Revision;

		if (effects)
		{
			Engine::VfxDirector::ExplosionDesc blast;
			blast.Position = ToArray(center);
			blast.Size = 2.0f;
			blast.Intensity = 0.8f;
			blast.GroundHeight = center.y - SentrySize.y * 0.5f;
			effects->SpawnExplosion(blast);
		}

		// Away from a little below it, so things fly up. 0 where it does not reach.
		const auto reach = [&](const glm::vec3& position) -> glm::vec3
		{
			const glm::vec3 offset = position - center;
			const float distance = glm::length(offset);

			if (distance > BlastReach
				|| (distance > 0.3f
					&& portals->Raycast(center, offset / distance, distance - 0.2f, { PortalLayers::World, PortalLayers::World })))
			{
				return glm::vec3(0.0f);
			}

			return glm::normalize(offset + glm::vec3(0.0f, 1.2f, 0.0f)) * (1.0f - 0.8f * distance / BlastReach);
		};

		for (const Prop& prop : props)
		{
			const auto* rigidbody = registry.try_get<Engine::Rigidbody>(prop.Entity);
			Engine::PhysicsPose pose;

			if (!world || !rigidbody || prop.Entity == player->GetHeld() || !world->GetBodyPose(rigidbody->body, pose))
			{
				continue;
			}

			if (const glm::vec3 push = reach(pose.Position); push != glm::vec3(0.0f))
			{
				world->AddForce(rigidbody->body, push * BlastThrows, Engine::ForceMode::VelocityChange);
				world->SetAngularVelocity(rigidbody->body, Engine::RandVec3(-9.0f, 9.0f));
			}
		}

		if (!player->IsFlying())
		{
			player->Shove(reach(player->GetCenter()) * BlastShoves);
		}

		for (auto& [index, chamber] : chambers)
		{
			for (Sentry& other : chamber.Sentries)
			{
				if (other.Entity == entt::null || !IsValid(other.Entity) || other.Burns())
				{
					continue;
				}

				const glm::vec3 position = registry.get<Engine::Transform>(other.Entity).GetPosition();

				if (glm::distance(position, center) < BlastIgnites && reach(position) != glm::vec3(0.0f))
				{
					other.Heat = 1.0f;
				}
			}
		}
	}

	// --- Gel ---

	void PortalEndless::UpdateGelSource(GelSource& source, bool hasRift, float dt)
	{
		if (!hasRift && glm::distance(player->GetCenter(), source.Position) > GelNear)
		{
			return;
		}

		for (source.Next -= dt; source.Next <= 0.0f; source.Next += 1.0f / GelPerSecond)
		{
			// Mostly small ones, and now and then a large one.
			const float size = Engine::RandFloat(0.0f, 1.0f);
			const glm::vec3 scatter(Engine::RandFloat(-0.35f, 0.35f), -1.0f, Engine::RandFloat(-0.35f, 0.35f));
			gel->Spray(source.Position + glm::vec3(scatter.x, 0.0f, scatter.z) * 0.2f, scatter, source.Kind, 0.08f + 0.26f * size * size);
		}
	}

	// --- Suction tubes ---

	std::pair<glm::vec3, glm::vec3> PortalEndless::Vent::PointAt(float along) const
	{
		const auto found = std::upper_bound(Lengths.begin() + 1, Lengths.end() - 1, along);
		const auto i = static_cast<std::size_t>(found - Lengths.begin());
		const float t = std::clamp((along - Lengths[i - 1]) / std::max(Lengths[i] - Lengths[i - 1], 1.0e-4f), 0.0f, 1.0f);
		return { glm::mix(Route[i - 1], Route[i], t), glm::normalize(Route[i] - Route[i - 1]) };
	}

	void PortalEndless::UpdateRiders(Vent& vent, std::vector<Loose>& loose, float dt)
	{
		auto* world = GetPhysicsWorld();

		for (std::size_t r = vent.Riders.size(); r-- > 0;)
		{
			Vent::Rider& rider = vent.Riders[r];
			const bool isPlayer = rider.Entity == entt::null;
			const auto thing = std::find_if(loose.begin(), loose.end(),
				[&](const Loose& one)
				{
					return !isPlayer && one.Entity == rider.Entity;
				});

			// It was removed or picked up, or flies.
			if (isPlayer ? player->IsFlying() : thing == loose.end())
			{
				vent.Riders.erase(vent.Riders.begin() + std::ptrdiff_t(r));
				continue;
			}

			rider.Speed += (VentRide - rider.Speed) * (1.0f - std::exp(-4.0f * dt));
			rider.Along = std::min(rider.Along + rider.Speed * dt, vent.Lengths.back());
			rider.Offset *= std::exp(-9.0f * dt);
			const bool done = rider.Along >= vent.Lengths.back();
			const glm::vec3 to = vent.PointAt(rider.Along).first + rider.Offset;

			if (isPlayer)
			{
				if (done)
				{
					player->Launch(vent.Throw);
					vent.PlayerWaits = 2.0f;
					sounds.Play("vent_gulp");
				}
				else
				{
					player->Ride(to);
				}
			}
			else
			{
				// It gets there in this step, and gravity does not count.
				const glm::vec3 offset = to - thing->Position;

				if (!done && glm::length(offset) > 1.0f)
				{
					Engine::PhysicsPose pose;

					if (world->GetBodyPose(thing->Body, pose))
					{
						world->SetBodyPose(thing->Body, { to, pose.Rotation });
						thing->Position = to;
					}

					thing->Velocity = vent.PointAt(rider.Along).second * rider.Speed;
				}
				else
				{
					thing->Velocity = done ? vent.Throw : offset / dt;
				}

				if (done)
				{
					vent.Thrown.emplace_back(rider.Entity, VentWaits);
					sounds.PlayAt("vent_gulp", vent.Out, 0.8f, 1.15f);
				}

				world->SetLinearVelocity(thing->Body, thing->Velocity + glm::vec3(0.0f, done ? 0.0f : 9.81f * dt, 0.0f));
			}

			if (done)
			{
				vent.Gulp = 1.0f;
				vent.Riders.erase(vent.Riders.begin() + std::ptrdiff_t(r));
			}
		}
	}

	void PortalEndless::UpdateVents(Chamber& chamber, std::vector<Loose>& loose, float dt)
	{
		auto* world = GetPhysicsWorld();

		for (Vent& vent : chamber.Vents)
		{
			const bool on = chamber.IsOn(vent.Needs);
			vent.Power = std::clamp(vent.Power + (on ? 1.5f : -1.5f) * dt, 0.0f, 1.0f);
			vent.PlayerWaits = std::max(vent.PlayerWaits - dt, 0.0f);
			vent.Rifts.clear();
			std::erase_if(vent.Thrown,
				[dt](auto& thrown)
				{
					return (thrown.second -= dt) < 0.0f;
				});
			GetRegistry().get<Engine::ParticleEmitter>(vent.InDust).Emitting = on;
			GetRegistry().get<Engine::ParticleEmitter>(vent.OutDust).Emitting = on;

			if (!world)
			{
				continue;
			}

			UpdateRiders(vent, loose, dt);

			if (vent.Power < 0.5f)
			{
				continue;
			}

			const auto rides = [&](entt::entity entity)
			{
				return std::any_of(vent.Riders.begin(), vent.Riders.end(),
					[&](const Vent::Rider& rider)
					{
						return rider.Entity == entity;
					});
			};
			const auto swallow = [&](entt::entity entity, const glm::vec3& position, const glm::vec3& velocity)
			{
				vent.Riders.push_back({ entity, 0.0f, std::max(-glm::dot(velocity, vent.Normal), VentStart), position - vent.Route.front() });
				vent.Gulp = 1.0f;
			};

			// What holds something down, was just thrown, or is just coming out of a dispenser.
			const auto stays = [&](const Loose& thing)
			{
				return IsInUse(chamber, thing.Entity) ||
					std::any_of(vent.Thrown.begin(), vent.Thrown.end(),
						[&](const auto& thrown)
						{
							return thrown.first == thing.Entity;
						}) ||
					std::any_of(chamber.Dispensers.begin(), chamber.Dispensers.end(),
						[&](const Dispenser& dispenser)
						{
							return dispenser.Made == thing.Entity && dispenser.Clock >= 0.0f;
						});
			};

			const auto isClear = [&](const glm::vec3& from, const glm::vec3& to)
			{
				const glm::vec3 offset = to - from;
				const float distance = glm::length(offset);
				return distance < 0.2f || !portals->Raycast(from, offset / distance, distance - 0.1f, { PortalLayers::World, PortalLayers::World });
			};

			// How hard the outlet blows here (0..1): in a cone in front of it, and anywhere in its
			// flare, which is behind where it opens.
			const auto blows = [&](const glm::vec3& position)
			{
				const glm::vec3 offset = position - (vent.Out - vent.OutNormal * 0.6f);
				const float distance = std::max(glm::length(offset), 0.01f);

				if (distance > VentBlows || (distance > Arena::DuctRadius + 0.5f && glm::dot(offset / distance, vent.OutNormal) < 0.5f))
				{
					return 0.0f;
				}

				return 1.0f - distance / VentBlows;
			};

			const glm::vec3 mouth = vent.Mouth + vent.Normal * 0.3f;
			std::vector<VentSource> sources{ { mouth, vent.Normal, VentReach, false } };

			for (std::uint32_t i = 0; i < portals->GetPortals().size(); ++i)
			{
				const auto& rift = portals->GetPortals()[i];
				const glm::vec3 offset = rift.Position - mouth;
				const float distance = std::max(glm::length(offset), 0.01f);

				// Only a rift right in front of it, facing it: the flow it takes in comes out of the
				// other one, and reaches less far the more it lost on the way.
				if (portals->IsOpen(i) && distance < VentRiftFinds && glm::dot(offset / distance, vent.Normal) > VentRiftCone
					&& glm::dot(offset / distance, rift.Normal()) < -0.3f && isClear(mouth, rift.Position + rift.Normal() * 0.15f))
				{
					const auto& other = portals->GetPortals()[rift.Link];
					sources.push_back({ other.Position, other.Normal(), glm::mix(VentRiftReach, VentRiftLeast, distance / VentRiftFinds), true });
					vent.Rifts.push_back(other.Position + other.Normal() * 0.8f);
				}
			}

			const auto findPull = [&](const glm::vec3& position) -> std::optional<VentPull>
			{
				for (const VentSource& source : sources)
				{
					const glm::vec3 offset = position - source.Position;
					const float distance = glm::length(offset);

					if (distance < 0.05f || distance > source.Reach)
					{
						continue;
					}

					// Right at its mouth from the sides too, so nothing is stuck beside it.
					const float cone = source.IsRift ? VentRiftSpread : glm::mix(-0.3f, VentCone, glm::smoothstep(1.5f, 5.0f, distance));

					if ((distance > VentGulps && glm::dot(offset / distance, source.Normal) < cone)
						|| !isClear(source.Position + source.Normal * 0.1f, position))
					{
						continue;
					}

					// Into a rift it goes a little past it.
					const glm::vec3 target = source.IsRift ? source.Position - source.Normal * 1.0f : source.Position;
					return VentPull{ glm::normalize(target - position), 1.0f - distance / source.Reach, distance, source.IsRift };
				}

				return std::nullopt;
			};

			if (!player->IsFlying() && vent.PlayerWaits <= 0.0f && !rides(entt::null))
			{
				if (const auto pull = findPull(player->GetCenter()))
				{
					if (!pull->IsRift && pull->Distance < VentGulps + 0.3f)
					{
						// What is held comes along by itself.
						player->Release();
						swallow(entt::null, player->GetCenter(), player->GetVelocity());
						sounds.Play("vent_gulp");
					}
					else if (pull->Distance < VentHolds)
					{
						player->Carry({ pull->Along * (5.0f + 6.0f * pull->Strength), pull->Along, glm::vec3(0.0f) });
					}
					else if (player->IsGrounded())
					{
						// Gently: one can still walk away.
						player->Shove(glm::vec3(pull->Along.x, 0.0f, pull->Along.z) * (30.0f * pull->Strength * dt));
					}
					else if (glm::length(player->GetVelocity()) < VentFlung)
					{
						player->Shove(pull->Along * (14.0f * pull->Strength * dt));
					}
				}
			}

			for (Loose& thing : loose)
			{
				if (rides(thing.Entity) || stays(thing))
				{
					continue;
				}

				if (const auto pull = findPull(thing.Position))
				{
					if (!pull->IsRift && pull->Distance < VentGulps + thing.Size * 0.5f)
					{
						swallow(thing.Entity, thing.Position, thing.Velocity);
						sounds.PlayAt("vent_gulp", vent.Mouth, 0.8f);
					}
					else
					{
						const glm::vec3 wish = pull->Along * (4.0f + 10.0f * pull->Strength);
						thing.Velocity += (wish - thing.Velocity) * (1.0f - std::exp(-(1.0f + 5.0f * pull->Strength) * dt));
						thing.Velocity.y += 9.81f * dt * std::min(pull->Strength * 3.0f, 1.0f);
					}

					world->SetLinearVelocity(thing.Body, thing.Velocity);
					continue;
				}

				// What comes out is not slowed: it is already faster than this. Whatever else is in
				// front of the outlet, or in its flare, is blown away from it.
				if (const float blow = blows(thing.Position); blow > 0.0f && glm::dot(thing.Velocity, vent.OutNormal) < VentBlowSpeed)
				{
					thing.Velocity += vent.OutNormal * (55.0f * blow * dt);
					world->SetLinearVelocity(thing.Body, thing.Velocity);
				}
			}

			if (const float blow = blows(player->GetCenter());
				blow > 0.0f && !player->IsFlying() && !rides(entt::null) && glm::dot(player->GetVelocity(), vent.OutNormal) < VentBlowSpeed)
			{
				player->Shove(vent.OutNormal * ((player->IsGrounded() ? 45.0f : 30.0f) * blow * dt));
			}
		}
	}

	// --- Jobs ---

	void PortalEndless::FinishJob(Chamber& chamber, std::size_t source, const glm::vec3& position)
	{
		chamber.Pressed |= 1u << source;
		sounds.PlayAt("receiver_on", position);
	}

	void PortalEndless::UpdateJobs(Chamber& chamber, const std::vector<Loose>& loose)
	{
		const auto isDone = [&](std::size_t source)
		{
			return (chamber.Pressed >> source & 1u) != 0;
		};

		for (const Basket& basket : chamber.Baskets)
		{
			const bool isIn = std::any_of(loose.begin(), loose.end(),
				[&](const Loose& thing)
				{
					const glm::vec3 offset = thing.Position - basket.Position;
					return thing.Mass >= CubeLeast && std::max(std::abs(offset.x), std::abs(offset.z)) < BasketHalf && offset.y > 0.0f
						&& offset.y < BasketHeight + thing.Size;
				});

			if (isIn && !isDone(basket.Source))
			{
				FinishJob(chamber, basket.Source, basket.Position);
			}
		}

		for (const Squad& squad : chamber.Squads)
		{
			const bool isDown = std::all_of(squad.Sentries.begin(), squad.Sentries.end(),
				[&](std::size_t i)
				{
					const Sentry& sentry = chamber.Sentries[i];
					return sentry.State == SentryState::Falling || sentry.State == SentryState::Dead;
				});

			if (isDown && !isDone(squad.Source))
			{
				FinishJob(chamber, squad.Source, player->GetCenter());
			}
		}
	}

	// --- Every frame ---

	void PortalEndless::ShowMovers(Chamber& chamber, float dt)
	{
		auto& registry = GetRegistry();
		const glm::vec3 up(0.0f, 1.0f, 0.0f);

		for (Vent& vent : chamber.Vents)
		{
			vent.Gulp *= std::exp(-dt * 3.0f);
			vent.Angle = std::fmod(vent.Angle + dt * (9.0f + 20.0f * vent.Gulp) * vent.Power, glm::two_pi<float>());

			if (warps && vent.Power > 0.01f)
			{
				const auto bend = [&](const glm::vec3& at, float radius, float strength)
				{
					if (glm::distance(at, player->GetEye()) < WarpNear)
					{
						warps->Warps.push_back({ ToArray(at), radius, strength * vent.Power, 1.0f + 1.5f * vent.Gulp });
					}
				};
				bend(vent.Mouth + vent.Normal * 1.3f, 3.6f, 0.6f + 0.6f * vent.Gulp);
				bend(vent.Out + vent.OutNormal * 0.6f, 2.6f, -0.65f - 0.5f * vent.Gulp);

				for (const glm::vec3& rift : vent.Rifts)
				{
					bend(rift, 2.6f, 0.75f + 0.5f * vent.Gulp);
				}
			}

			const float length = vent.Lengths[vent.Lengths.size() - 2];
			vent.Flow = std::fmod(vent.Flow + dt * VentRide * 0.6f * vent.Power, length);

			for (std::size_t i = 0; i < vent.Pulses.size(); ++i)
			{
				const auto [at, along] = vent.PointAt(std::fmod(vent.Flow + length * float(i) / float(vent.Pulses.size()), length));
				auto& pulse = registry.get<Engine::Transform>(vent.Pulses[i]);
				pulse.SetPosition(vent.Power > 0.01f ? at : Parked);
				pulse.SetRotation(RotationFromY(along));
			}

			if (vent.Fan != entt::null)
			{
				registry.get<Engine::Transform>(vent.Fan).SetRotation(RotationFromY(vent.Normal) * glm::angleAxis(vent.Angle, up));
				registry.get<Engine::Transform>(vent.OutFan).SetRotation(RotationFromY(vent.OutNormal) * glm::angleAxis(-vent.Angle, up));
			}
		}

		for (const Platform& platform : chamber.Platforms)
		{
			const glm::vec3 position = registry.get<Engine::Transform>(platform.Entity).GetPosition();
			registry.get<Engine::Transform>(platform.Pane).SetPosition(position);
			registry.get<Engine::Transform>(platform.Light).SetPosition(
				chamber.IsOn(platform.Needs) ? position - glm::vec3(0.0f, PlatformHalf.y * 0.4f, 0.0f) : Parked);
		}

		for (Sentry& sentry : chamber.Sentries)
		{
			const bool exists = sentry.Entity != entt::null && IsValid(sentry.Entity);

			if (sentry.Done != entt::null)
			{
				const bool down = sentry.State == SentryState::Falling || sentry.State == SentryState::Dead;
				registry.get<Engine::Transform>(sentry.Done).SetPosition(down ? sentry.Mark : Parked);
			}

			const bool awake = sentry.State != SentryState::Watching && sentry.State != SentryState::Dead;
			sentry.Open += ((awake ? 1.0f : 0.0f) - sentry.Open) * (1.0f - std::exp(-dt * 12.0f));
			sentry.Flash *= std::exp(-dt * 25.0f);
			auto& eye = registry.get<Engine::Transform>(sentry.Eye);

			registry.get<Engine::Transform>(sentry.Dot).SetPosition(Parked);

			const bool burns = exists && sentry.Burns();
			registry.get<Engine::ParticleEmitter>(sentry.Flames).Emitting = burns;
			registry.get<Engine::ParticleEmitter>(sentry.Smoke).Emitting = burns;
			auto& light = registry.get<Engine::Light>(sentry.FireLight);
			light.Enabled = burns;

			if (burns)
			{
				const auto& burning = registry.get<Engine::Transform>(sentry.Entity);
				const glm::vec3 head = burning.GetPosition() + burning.GetRotation() * glm::vec3(0.0f, SentrySize.y * 0.5f, 0.0f);

				for (const entt::entity flame : { sentry.Flames, sentry.FireLight })
				{
					registry.get<Engine::Transform>(flame).SetPosition(burning.GetPosition());
				}

				registry.get<Engine::Transform>(sentry.Flames).SetRotation(burning.GetRotation());
				registry.get<Engine::Transform>(sentry.Smoke).SetPosition(head);

				// It flickers, and is about to go off at the end.
				const float at = sentry.Burn * 23.0f;
				light.Intensity = std::min(sentry.Burn * 2.0f, 1.0f) * (9.0f + 14.0f * glm::smoothstep(SentryBurns - 0.8f, SentryBurns, sentry.Burn))
					* (0.8f + 0.12f * std::sin(at) + 0.08f * std::sin(at * 2.7f));
			}

			if (!exists)
			{
				eye.SetPosition(Parked);

				for (const entt::entity arm : sentry.Arms)
				{
					registry.get<Engine::Transform>(arm).SetPosition(Parked);
				}

				continue;
			}

			const auto& body = registry.get<Engine::Transform>(sentry.Entity);
			const glm::vec3 position = body.GetPosition();
			const glm::quat rotation = body.GetRotation();
			eye.SetPosition(sentry.State == SentryState::Dead ? Parked : position + rotation * glm::vec3(0.0f, 0.49f, 0.28f));
			eye.SetScale(glm::vec3(0.07f + 0.06f * sentry.Open + 0.05f * sentry.Flash));

			if (sentry.State != SentryState::Dead && chamber.Ready)
			{
				// It beats faster as it locks on.
				sentry.Beat = std::fmod(sentry.Beat + dt * (6.0f + 26.0f * sentry.Lock), glm::two_pi<float>());
				sentry.Shown = glm::normalize(sentry.Shown + (sentry.Look - sentry.Shown) * (1.0f - std::exp(-30.0f * dt)) + glm::vec3(0.0f, 1.0e-5f, 0.0f));
				const bool locking = sentry.State == SentryState::Locking;
				const float strength = sentry.State == SentryState::Firing ? 1.0f : locking ? 0.6f + 0.4f * std::sin(sentry.Beat) : 0.45f;
				const Shot shot = TraceShot(position + rotation * EyeAt, sentry.Shown, SentryRange);

				for (const auto& [from, to] : shot.Runs)
				{
					ShowRay(from, to, 0.0035f + 0.003f * sentry.Lock, glm::vec3(1.0f, 0.3f, 0.05f), strength, 1.5f);
				}

				if (!shot.Runs.empty() && !shot.HitsPlayer)
				{
					registry.get<Engine::Transform>(sentry.Dot).SetPosition(shot.Runs.back().second);
				}
			}

			for (std::size_t i = 0; i < sentry.Arms.size(); ++i)
			{
				const float side = i == 0 ? -1.0f : 1.0f;
				auto& arm = registry.get<Engine::Transform>(sentry.Arms[i]);
				arm.SetPosition(position + rotation * glm::vec3(side * (0.19f + 0.14f * sentry.Open), 0.35f, 0.1f - 0.05f * sentry.Flash));
				arm.SetRotation(rotation);
				arm.SetScale({ 0.08f, 0.08f, 0.42f });
			}
		}
	}

} // namespace Game
