#include "Engine/Components/Light.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/ParticleEmitter.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Utility/RandomUtils.h"
#include "Game/SandboxContent.h"
#include "Game/Scenes/PortalScene.h"
#include "Game/Scenes/PortalSceneShared.h"

#include <algorithm>
#include <cmath>

// What is seen and felt around the rifts: the caster in the hand and how it moves, the
// bolts it fires, and the particles of bolts, impacts and rims.
namespace Game
{

	using namespace PortalSceneDetail;
	using namespace Swim::Render;

	namespace
	{

		constexpr float ShotDistance = 120.0f;
		constexpr float BoltSpeed = 85.0f;
		constexpr float MaxFlight = 0.32f; // Seconds, however far it goes.
		constexpr float DissolveSeconds = 1.5f;
		constexpr glm::vec3 DissolveColor(1.0f, 0.5f, 0.16f);
		constexpr glm::vec3 CasterRest(0.27f, -0.24f, -0.52f);

		// From white-hot through the rift's colour to its accent, fading out.
		ParticleGradient Glow(std::size_t rift, float brightness)
		{
			const glm::vec3 color = RiftColors[rift] * brightness;
			const glm::vec3 hot = glm::mix(color, glm::vec3(brightness), 0.5f);
			const glm::vec3 accent = RiftAccents[rift] * brightness * 0.5f;
			ParticleGradient gradient;
			gradient.KeyCount = 4;
			gradient.Times = { 0.0f, 0.2f, 0.65f, 1.0f };
			gradient.Colors = { { { hot.r, hot.g, hot.b, 1.0f }, { color.r, color.g, color.b, 1.0f },
				{ accent.r, accent.g, accent.b, 0.6f }, { accent.r, accent.g, accent.b, 0.0f } } };
			return gradient;
		}

		// Fires its particles once, each time it is set off.
		ParticleEmitterDesc Burst(std::uint32_t count)
		{
			ParticleEmitterDesc desc;
			desc.Capacity = count;
			desc.Rate = 0.0f;
			desc.Duration = 1.0f;
			desc.Looping = false;
			desc.Bursts = { { 0.0f, count } };
			desc.Gravity = { 0.0f, 0.0f, 0.0f };
			return desc;
		}

		// Angles around an ellipse a same distance apart along it (even angles would crowd
		// the ends of a tall one).
		template <std::size_t Count> std::array<float, Count> EvenAngles(const glm::vec2& size)
		{
			constexpr int Steps = 720;
			std::array<float, Steps + 1> along{};

			for (int i = 1; i <= Steps; ++i)
			{
				const float angle = (float(i) - 0.5f) * 6.2831853f / Steps;
				along[i] = along[i - 1] + glm::length(glm::vec2(std::sin(angle) * size.x, std::cos(angle) * size.y));
			}

			std::array<float, Count> angles{};

			for (std::size_t k = 0; k < Count; ++k)
			{
				const float distance = along[Steps] * float(k) / float(Count);
				const auto next = std::lower_bound(along.begin(), along.end(), distance) - along.begin();
				angles[k] = float(next) * 6.2831853f / Steps;
			}

			return angles;
		}

		// The emitter's Y along a portal's normal, its XZ plane on the portal's.
		glm::quat DiscRotation(const glm::quat& portal)
		{
			return glm::normalize(portal * glm::angleAxis(glm::radians(90.0f), glm::vec3(1, 0, 0)));
		}

	} // namespace

	entt::entity PortalScene::AddEmitter(const std::string& name, const ParticleEmitterDesc& desc, bool emitting)
	{
		const entt::entity entity = CreateEntity(name);
		AddComponent<Engine::Transform>(entity, Engine::Transform(Parked, glm::vec3(1.0f)));
		Engine::ParticleEmitter emitter;
		emitter.Desc = desc;
		emitter.Desc.Seed = ++emitterSeed;
		emitter.Emitting = emitting;
		AddComponent<Engine::ParticleEmitter>(entity, emitter);
		return entity;
	}

	void PortalScene::SetOff(entt::entity entity, std::size_t rift, float brightness, const glm::vec3& position,
		const glm::quat& rotation, const glm::vec3& scale)
	{
		auto& registry = GetRegistry();

		if (entity == entt::null)
		{
			return;
		}

		auto& transform = registry.get<Engine::Transform>(entity);
		transform.SetPosition(position);
		transform.SetRotation(rotation);
		transform.SetScale(scale);
		auto& emitter = registry.get<Engine::ParticleEmitter>(entity);
		emitter.Desc.ColorOverLife = Glow(rift, brightness);
		emitter.Emitting = true;
		++emitter.Revision; // Made anew, so its burst fires again.
	}

	void PortalScene::Splash(const glm::vec3& position, float size)
	{
		const auto height = FindWater(position);

		if (!height)
		{
			return;
		}

		const glm::vec3 at(position.x, *height + 0.05f, position.z);
		sounds.PlayAt("splash", at, std::clamp(0.5f + 0.5f * size, 0.0f, 1.0f), 1.15f - 0.2f * std::min(size, 1.0f));
		SplashEffect& splash = splashes[nextSplash];
		nextSplash = (nextSplash + 1) % splashes.size();

		for (const entt::entity entity : { splash.Drops, splash.Ring })
		{
			if (entity == entt::null)
			{
				continue;
			}

			auto& transform = GetRegistry().get<Engine::Transform>(entity);
			transform.SetPosition(at + glm::vec3(0.0f, entity == splash.Ring ? 0.2f : 0.0f, 0.0f));
			transform.SetScale(glm::vec3(std::max(size, 0.4f)));
			auto& emitter = GetRegistry().get<Engine::ParticleEmitter>(entity);
			emitter.Emitting = true;
			++emitter.Revision;
		}
	}

	void PortalScene::BuildCaster()
	{
		caster = heldCaster = heldCasterCopy = entt::null;
		casterMove = casterTurn = viewKick = {};
		lookLag = glm::vec2(0.0f);
		recoilShake = muzzleGlow = bobPhase = bobAmount = fovBoost = strafe = surge = lift = walked = 0.0f;

		if (!HasRenderer())
		{
			return;
		}

		auto* render = GetRenderServices();
		namespace Shapes = Engine::ProceduralMeshes;
		const auto registerMesh = [&](const char* name, const Shapes::MeshData& data)
		{
			auto mesh = render->Meshes->Find(name);
			return mesh.IsValid() ? mesh : render->Meshes->Register(name, data);
		};

		// A tuning fork: a pale shell on a bronze spine with a grip, a core that glows between
		// two prongs, and lit coils on each prong for its rift.
		const glm::mat3 ahead(glm::mat3_cast(glm::angleAxis(glm::radians(-90.0f), glm::vec3(1, 0, 0))));
		Shapes::MeshData frame;
		AppendMesh(frame, Shapes::MakeBox({ 0.022f, 0.014f, 0.13f }), { 0.0f, -0.034f, 0.04f });
		AppendMesh(frame, Shapes::MakeCapsule(0.019f, 0.09f, 18, 6), CasterGrip + glm::vec3(0.0f, -0.015f, 0.01f),
			glm::mat3_cast(glm::angleAxis(0.25f, glm::vec3(1, 0, 0))));
		AppendMesh(frame, Shapes::MakeTorus(0.06f, 0.009f, 36, 12), { 0.0f, 0.0f, -0.055f }, ahead);
		AppendMesh(frame, Shapes::MakeTorus(0.05f, 0.007f, 36, 12), { 0.0f, 0.0f, 0.13f }, ahead);
		AppendMesh(frame, Shapes::MakeBox({ 0.085f, 0.014f, 0.018f }), { 0.0f, 0.0f, -0.07f });

		for (const float side : { -1.0f, 1.0f })
		{
			AppendMesh(frame, Shapes::MakeCapsule(0.013f, 0.26f, 18, 6), { side * 0.075f, 0.0f, -0.19f }, ahead);
			AppendMesh(frame, Shapes::MakeSphere(0.02f, 20, 12), { side * 0.075f, 0.0f, -0.07f });
			AppendMesh(frame, Shapes::MakeCone(0.016f, 0.05f, 18), { side * 0.075f, 0.0f, -0.35f }, ahead);
		}

		Shapes::MeshData shell;
		AppendMesh(shell, Shapes::MakeCapsule(0.052f, 0.12f, 32, 12), { 0.0f, 0.004f, 0.045f }, ahead);
		AppendMesh(shell, Shapes::MakeBox({ 0.007f, 0.012f, 0.075f }), { 0.0f, 0.06f, 0.045f });

		Shapes::MeshData core;
		AppendMesh(core, Shapes::MakeSphere(0.028f, 24, 14), { 0.0f, 0.0f, -0.085f });

		Engine::MeshRenderer renderer;
		renderer.Flags = RenderObjectFlags::Visible | RenderObjectFlags::Overlay;
		renderer.Parts.push_back({ registerMesh("Portals/CasterFrame", frame),
			Material(*render->Materials, "Lab caster", glm::vec3(0.5f, 0.34f, 0.2f), 1.0f, 0.3f) });
		renderer.Parts.push_back({ registerMesh("Portals/CasterShell", shell),
			Material(*render->Materials, "Lab caster shell", glm::vec3(0.74f, 0.73f, 0.7f), 0.0f, 0.22f) });
		renderer.Parts.push_back({ registerMesh("Portals/CasterCore", core),
			Material(*render->Materials, "Lab caster core", glm::vec3(0.02f), 0.0f, 0.4f,
				(RiftColors[0] + RiftColors[1]) * 2.4f) });

		for (std::size_t i = 0; i < RiftCount; ++i)
		{
			Shapes::MeshData coils;

			for (int ring = 0; ring < 3; ++ring)
			{
				AppendMesh(coils, Shapes::MakeTorus(0.024f, 0.006f, 24, 10),
					{ i == 0 ? -0.075f : 0.075f, 0.0f, -0.16f - 0.05f * float(ring) }, ahead);
			}

			renderer.Parts.push_back({ registerMesh(i == 0 ? "Portals/CasterCoilA" : "Portals/CasterCoilB", coils),
				Material(*render->Materials, i == 0 ? "Lab coil A" : "Lab coil B", glm::vec3(0.02f), 0.0f, 0.4f, RiftColors[i] * 5.0f) });
		}

		const auto add = [&](const char* name, RenderObjectFlags flags, float scale)
		{
			const entt::entity entity = CreateEntity(name);
			renderer.Flags = flags;
			AddComponent<Engine::Transform>(entity, Engine::Transform(Parked, glm::vec3(scale)));
			AddComponent<Engine::MeshRenderer>(entity, renderer);
			return entity;
		};
		caster = add("Rift caster", RenderObjectFlags::Visible | RenderObjectFlags::Overlay, 1.0f);
		heldCaster = add("Held caster", RenderObjectFlags::Default | RenderObjectFlags::ViewGroup0, HeldCasterScale);
		heldCasterCopy =
			add("Held caster (through a rift)", RenderObjectFlags::Default | RenderObjectFlags::ViewGroup1, HeldCasterScale);
	}

	void PortalScene::BuildEffects()
	{
		const auto addLight = [&](float range)
		{
			const entt::entity entity = CreateEntity("Effect light");
			AddComponent<Engine::Transform>(entity, Engine::Transform(Parked, glm::vec3(1.0f)));
			Engine::Light light;
			light.Intensity = 0.0f;
			light.Range = range;
			AddComponent<Engine::Light>(entity, light);
			return entity;
		};
		emitterSeed = 0;
		nextShot = nextImpact = 0;
		muzzleLight = addLight(5.0f);
		muzzle = AddEmitter("Muzzle",
			[]
			{
				auto desc = Burst(36);
				desc.Direction = { 0, 0, -1 };
				desc.ConeAngle = 0.5f;
				desc.SpeedMin = 1.0f;
				desc.SpeedMax = 6.0f;
				desc.Drag = 7.0f;
				desc.LifetimeMin = 0.08f;
				desc.LifetimeMax = 0.3f;
				desc.SizeMin = 0.006f;
				desc.SizeMax = 0.016f;
				desc.Facing = ParticleFacing::Velocity;
				desc.Material = ParticleMaterial::Spark;
				desc.Stretch = 0.5f;
				return desc;
			}(),
			false);

		for (std::size_t i = 0; i < shots.size(); ++i)
		{
			const std::size_t rift = i % RiftCount;
			Shot& shot = shots[i];
			shot = {};
			shot.Light = addLight(7.0f);

			if (HasRenderer())
			{
				auto* render = GetRenderServices();
				shot.Core = SpawnMesh(*this,
					{ "Bolt", render->Meshes->Get(Engine::BuiltinMesh::Sphere),
						Material(*render->Materials, rift == 0 ? "Lab bolt A" : "Lab bolt B", glm::vec3(0.02f), 0.0f, 0.5f,
							glm::mix(RiftColors[rift], glm::vec3(1.0f), 0.35f) * 16.0f),
						Parked, glm::vec3(0.01f), glm::quat(1, 0, 0, 0), RenderObjectFlags::Visible });
			}

			// Spawned all along the path of each frame (the box is stretched over it), so the
			// trail has no gaps however fast the bolt is.
			ParticleEmitterDesc trail;
			trail.Capacity = 3000;
			trail.Rate = 5000.0f;
			trail.Shape = ParticleShape::Box;
			trail.ShapeExtent = { 0.045f, 0.045f, 0.5f };
			trail.DirectionMode = ParticleDirection::Cone;
			trail.Direction = { 0, 1, 0 };
			trail.ConeAngle = 3.1415f;
			trail.SpeedMin = 0.05f;
			trail.SpeedMax = 0.7f;
			trail.Drag = 2.5f;
			trail.Gravity = { 0.0f, 0.0f, 0.0f };
			trail.LifetimeMin = 0.12f;
			trail.LifetimeMax = 0.55f;
			trail.SizeMin = 0.02f;
			trail.SizeMax = 0.09f;
			trail.SizeOverLife = Curve(1.0f, 0.75f, 0.0f);
			trail.Material = ParticleMaterial::Glow;
			trail.ColorOverLife = Glow(rift, 3.0f);
			shot.Trail = AddEmitter("Bolt trail", trail, false);
		}

		for (Impact& impact : impacts)
		{
			impact = {};
			auto sparks = Burst(150);
			sparks.Shape = ParticleShape::Disc;
			sparks.ShapeExtent = { 0.5f, 0.0f, 0.0f };
			sparks.Direction = { 0, 1, 0 };
			sparks.ConeAngle = 1.35f;
			sparks.SpeedMin = 0.8f;
			sparks.SpeedMax = 5.5f;
			sparks.Drag = 2.4f;
			sparks.Gravity = { 0.0f, -4.0f, 0.0f };
			sparks.LifetimeMin = 0.2f;
			sparks.LifetimeMax = 0.85f;
			sparks.SizeMin = 0.01f;
			sparks.SizeMax = 0.028f;
			sparks.SizeOverLife = Curve(1.0f, 0.9f, 0.0f);
			sparks.Facing = ParticleFacing::Velocity;
			sparks.Material = ParticleMaterial::Spark;
			sparks.Stretch = 0.4f;
			impact.Sparks = AddEmitter("Impact sparks", sparks, false);

			auto ring = Burst(2);
			ring.Facing = ParticleFacing::Emitter;
			ring.Material = ParticleMaterial::Ring;
			ring.SpeedMin = ring.SpeedMax = 0.0f;
			ring.LifetimeMin = 0.3f;
			ring.LifetimeMax = 0.5f;
			ring.SizeMin = 2.2f;
			ring.SizeMax = 3.2f;
			ring.SizeOverLife = Curve(0.1f, 0.75f, 1.0f);
			impact.Ring = AddEmitter("Impact ring", ring, false);
		}

		// Muddy drops, and a ring that spreads over the water.
		nextSplash = 0;

		for (SplashEffect& splash : splashes)
		{
			auto drops = Burst(170);
			drops.Shape = ParticleShape::Disc;
			drops.ShapeExtent = { 0.45f, 0.0f, 0.0f };
			drops.Direction = { 0, 1, 0 };
			drops.ConeAngle = 0.55f;
			drops.SpeedMin = 1.5f;
			drops.SpeedMax = 6.5f;
			drops.Drag = 0.4f;
			drops.Gravity = { 0.0f, -9.81f, 0.0f };
			drops.LifetimeMin = 0.5f;
			drops.LifetimeMax = 1.2f;
			drops.SizeMin = 0.03f;
			drops.SizeMax = 0.14f;
			drops.SizeOverLife = Curve(1.0f, 0.9f, 0.2f);
			drops.Facing = ParticleFacing::Camera;
			drops.Material = ParticleMaterial::Soft;
			drops.ColorOverLife.Colors[0] = { 0.2f, 0.14f, 0.07f, 0.85f };
			splash.Drops = AddEmitter("Splash", drops, false);

			auto ring = Burst(3);
			ring.Facing = ParticleFacing::Horizontal;
			ring.Material = ParticleMaterial::Ring;
			ring.SpeedMin = ring.SpeedMax = 0.0f;
			ring.LifetimeMin = 0.6f;
			ring.LifetimeMax = 1.3f;
			ring.SizeMin = 1.4f;
			ring.SizeMax = 2.6f;
			ring.SizeOverLife = Curve(0.15f, 0.8f, 1.0f);
			ring.ColorOverLife.Colors[0] = { 0.28f, 0.2f, 0.11f, 0.5f };
			splash.Ring = AddEmitter("Splash ring", ring, false);
		}

		BuildRims();

		// Embers of what dissolves.
		for (entt::entity& entity : ashes)
		{
			auto embers = Burst(260);
			embers.Duration = 1.6f;
			embers.Bursts = { { 0.1f, 70 }, { 0.5f, 110 }, { 0.9f, 80 } };
			embers.Shape = ParticleShape::Box;
			embers.ShapeExtent = { 0.5f, 0.5f, 0.5f };
			embers.DirectionMode = ParticleDirection::Outward;
			embers.SpeedMin = 0.1f;
			embers.SpeedMax = 1.1f;
			embers.Drag = 1.2f;
			embers.Gravity = { 0.0f, 1.1f, 0.0f };
			embers.LifetimeMin = 0.5f;
			embers.LifetimeMax = 1.7f;
			embers.SizeMin = 0.01f;
			embers.SizeMax = 0.034f;
			embers.SizeOverLife = Curve(0.6f, 1.0f, 0.0f);
			embers.Material = ParticleMaterial::Glow;
			const glm::vec3 hot = glm::mix(DissolveColor, glm::vec3(1.0f), 0.4f) * 7.0f;
			const glm::vec3 warm = DissolveColor * 4.0f;
			embers.ColorOverLife.KeyCount = 3;
			embers.ColorOverLife.Times = { 0.0f, 0.4f, 1.0f, 1.0f };
			embers.ColorOverLife.Colors = { { { hot.r, hot.g, hot.b, 1.0f }, { warm.r, warm.g, warm.b, 1.0f },
				{ warm.r * 0.2f, 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 0.0f } } };
			entity = AddEmitter("Embers", embers, false);
		}

		nextAshes = 0;

		// What is picked up flashes, and a thread of motes ties it to the caster.
		auto flash = Burst(90);
		flash.Shape = ParticleShape::Sphere;
		flash.ShapeExtent = { 0.55f, 0.0f, 0.0f };
		flash.SurfaceOnly = true;
		flash.DirectionMode = ParticleDirection::Outward;
		flash.SpeedMin = 0.3f;
		flash.SpeedMax = 2.2f;
		flash.Drag = 4.0f;
		flash.LifetimeMin = 0.2f;
		flash.LifetimeMax = 0.6f;
		flash.SizeMin = 0.012f;
		flash.SizeMax = 0.035f;
		flash.SizeOverLife = Curve(1.0f, 0.8f, 0.0f);
		flash.Material = ParticleMaterial::Glow;
		catchBurst = AddEmitter("Catch", flash, false);

		ParticleEmitterDesc thread;
		thread.Capacity = 500;
		thread.Rate = 260.0f;
		thread.Shape = ParticleShape::Box;
		thread.ShapeExtent = { 0.012f, 0.012f, 0.5f };
		thread.ConeAngle = 3.1415f;
		thread.SpeedMin = 0.01f;
		thread.SpeedMax = 0.12f;
		thread.Gravity = { 0.0f, 0.0f, 0.0f };
		thread.LifetimeMin = 0.15f;
		thread.LifetimeMax = 0.5f;
		thread.SizeMin = 0.008f;
		thread.SizeMax = 0.024f;
		thread.SizeOverLife = Curve(0.4f, 1.0f, 0.0f);
		thread.Material = ParticleMaterial::Glow;
		thread.ColorOverLife = Glow(0, 1.2f);
		beam = AddEmitter("Hold thread", thread, false);

		// Dust hanging in the air around the player.
		ParticleEmitterDesc motes;
		motes.Capacity = 900;
		motes.Rate = 70.0f;
		motes.Shape = ParticleShape::Box;
		motes.ShapeExtent = { 16.0f, 6.0f, 16.0f };
		motes.ConeAngle = 3.1415f;
		motes.SpeedMin = 0.01f;
		motes.SpeedMax = 0.07f;
		motes.Gravity = { 0.0f, -0.003f, 0.0f };
		motes.LifetimeMin = 7.0f;
		motes.LifetimeMax = 12.0f;
		motes.SizeMin = 0.008f;
		motes.SizeMax = 0.022f;
		motes.SizeOverLife = Curve(0.0f, 1.0f, 0.0f);
		motes.Material = ParticleMaterial::Soft;
		motes.ColorOverLife.Colors[0] = { 0.5f, 0.48f, 0.42f, 0.35f };
		dust = AddEmitter("Dust", motes, true);
	}

	void PortalScene::BuildRims()
	{
		for (std::size_t i = 0; i < RiftCount; ++i)
		{
			Rim& rim = rims[i];
			rim = {};

			// Its light spills over the surface around it, in both its hues: enough lights,
			// far enough off it, that they read as one ring.
			for (std::size_t k = 0; k < RimLightCount; ++k)
			{
				const glm::vec3 color = glm::mix(RiftColors[i], RiftAccents[i], k % 2 == 0 ? 0.1f : 0.35f);
				rim.Lights[k] = AddLight(Engine::LightKind::Point, Parked, { 0, -1, 0 }, color, 0.0f, 7.5f, false);
			}

			// Sparks thrown off the rim. The discs are scaled to the oval.
			ParticleEmitterDesc embers;
			embers.Capacity = 900;
			embers.Rate = 430.0f;
			embers.Shape = ParticleShape::Disc;
			embers.ShapeExtent = { 1.02f, 0.0f, 0.0f };
			embers.SurfaceOnly = true;
			embers.Direction = { 0, 1, 0 };
			embers.ConeAngle = 1.45f;
			embers.SpeedMin = 0.05f;
			embers.SpeedMax = 0.95f;
			embers.Drag = 1.3f;
			embers.Gravity = { 0.0f, 0.4f, 0.0f };
			embers.LifetimeMin = 0.4f;
			embers.LifetimeMax = 1.9f;
			embers.SizeMin = 0.014f;
			embers.SizeMax = 0.04f;
			embers.SizeOverLife = Curve(0.6f, 1.0f, 0.0f);
			embers.Facing = ParticleFacing::Velocity;
			embers.Material = ParticleMaterial::Spark;
			embers.Stretch = 0.9f;
			embers.ColorOverLife = Glow(i, 6.0f);
			rim.Embers = AddEmitter("Rift embers", embers, false);

			// Motes drawn in from around it, from a little in front of the surface.
			ParticleEmitterDesc motes;
			motes.Capacity = 320;
			motes.Rate = 110.0f;
			motes.Space = ParticleSpace::Local;
			motes.Shape = ParticleShape::Disc;
			motes.ShapeExtent = { 1.6f, 0.0f, 0.0f };
			motes.SurfaceOnly = true;
			motes.DirectionMode = ParticleDirection::Inward;
			motes.SpeedMin = 0.25f;
			motes.SpeedMax = 0.5f;
			motes.Gravity = { 0.0f, 0.0f, 0.0f };
			motes.LifetimeMin = 0.8f;
			motes.LifetimeMax = 1.6f;
			motes.SizeMin = 0.014f;
			motes.SizeMax = 0.05f;
			motes.SizeOverLife = Curve(0.1f, 1.0f, 0.2f);
			motes.Material = ParticleMaterial::Glow;
			motes.ColorOverLife = Glow(i, 2.0f);
			rim.Motes = AddEmitter("Rift motes", motes, false);

			// A soft coloured mist that clings to the rim.
			ParticleEmitterDesc haze;
			haze.Capacity = 80;
			haze.Rate = 26.0f;
			haze.Space = ParticleSpace::Local;
			haze.Shape = ParticleShape::Disc;
			haze.ShapeExtent = { 1.08f, 0.0f, 0.0f };
			haze.SurfaceOnly = true;
			haze.DirectionMode = ParticleDirection::Outward;
			haze.SpeedMin = 0.02f;
			haze.SpeedMax = 0.12f;
			haze.Gravity = { 0.0f, 0.0f, 0.0f };
			haze.LifetimeMin = 1.2f;
			haze.LifetimeMax = 2.4f;
			haze.SizeMin = 0.35f;
			haze.SizeMax = 0.75f;
			haze.SizeOverLife = Curve(0.5f, 1.0f, 1.3f);
			haze.RotationMax = 6.2831853f;
			haze.Material = ParticleMaterial::Soft;
			haze.ColorOverLife = Glow(i, 0.16f);
			haze.ColorOverLife.Colors[0][3] = 0.0f;
			rim.Haze = AddEmitter("Rift haze", haze, false);

			for (entt::entity& comet : rim.Comets)
			{
				ParticleEmitterDesc tail;
				tail.Capacity = 260;
				tail.Rate = 260.0f;
				tail.Shape = ParticleShape::Sphere;
				tail.ShapeExtent = { 0.02f, 0.0f, 0.0f };
				tail.ConeAngle = 3.1415f;
				tail.SpeedMin = 0.02f;
				tail.SpeedMax = 0.3f;
				tail.Drag = 2.0f;
				tail.Gravity = { 0.0f, 0.0f, 0.0f };
				tail.LifetimeMin = 0.2f;
				tail.LifetimeMax = 0.85f;
				tail.SizeMin = 0.025f;
				tail.SizeMax = 0.075f;
				tail.SizeOverLife = Curve(1.0f, 0.7f, 0.0f);
				tail.Material = ParticleMaterial::Glow;
				tail.ColorOverLife = Glow(i, 3.2f);
				comet = AddEmitter("Rift comet", tail, false);
			}
		}
	}

	glm::vec3 PortalScene::CasterTip(std::size_t rift) const
	{
		const glm::vec3 tip(rift == 0 ? -0.075f : 0.075f, 0.0f, -0.33f);
		return player->GetEye() + player->GetEyeRotation() * (CasterRest + casterMove.Value + tip);
	}

	PortalScene::Aim PortalScene::GetAim() const
	{
		Aim aim;
		aim.Eye = player->GetEye();
		const glm::vec3 direction = player->GetEyeRotation() * glm::vec3(0, 0, -1);
		// Open rifts stop it, so aiming one at another puts them side by side.
		const auto hit = portals->Raycast(aim.Eye, direction, ShotDistance, { PortalLayers::World, PortalLayers::World }, false);
		aim.Hit = hit.has_value();
		aim.To = hit ? hit->Hit.Position : aim.Eye + direction * ShotDistance;
		aim.Normal = hit ? hit->Hit.Normal : -direction;
		aim.Surface = hit ? hit->Surface : Engine::PortalSystem::None;

		if (const auto blocked = BlockShot(aim.Eye, direction, hit ? hit->Hit.Distance : ShotDistance))
		{
			aim.To = aim.Eye + direction * *blocked;
			aim.Normal = -direction;
			aim.Surface = Engine::PortalSystem::None;
			aim.Hit = true;
		}

		// On floors and ceilings the rift's top points away from whoever shot it, also when
		// that is straight down. Anything that leans has an up of its own.
		const glm::vec3 heading = glm::angleAxis(glm::radians(player->GetYaw()), glm::vec3(0, 1, 0)) * glm::vec3(0, 0, -1);
		const glm::vec3 flat(direction.x, 0.0f, direction.z);
		aim.Up = std::abs(aim.Normal.y) < 0.95f ? glm::vec3(0, 1, 0) : glm::length(flat) > 0.15f ? flat : heading;
		return aim;
	}

	void PortalScene::Fire(std::uint32_t rift)
	{
		const Aim aim = GetAim();
		Shot& shot = shots[(nextShot * RiftCount + rift) % shots.size()];
		nextShot = (nextShot + 1) % (shots.size() / RiftCount);
		static_cast<Aim&>(shot) = aim;
		shot.Active = true;
		shot.Rift = rift;
		shot.From = shot.Last = CasterTip(rift);
		shot.Age = 0.0f;
		shot.Flight = std::clamp(glm::distance(shot.From, shot.To) / BoltSpeed, 0.02f, MaxFlight);

		// Back and up, with a twist that is never quite the same.
		casterMove.Velocity += glm::vec3(Engine::RandFloat(-0.18f, 0.18f), 0.3f, 2.3f);
		casterTurn.Velocity += glm::vec3(4.2f, Engine::RandFloat(-1.2f, 1.2f), (rift == 0 ? 1.0f : -1.0f) * Engine::RandFloat(1.6f, 3.0f));
		viewKick.Velocity += glm::vec3(0.26f, Engine::RandFloat(-0.07f, 0.07f), (rift == 0 ? 0.1f : -0.1f));
		recoilShake = 1.0f;
		muzzleGlow = 1.0f;
		muzzleRift = rift;
		SetOff(muzzle, rift, 7.0f, shot.From, player->GetEyeRotation(), glm::vec3(1.0f));
		sounds.Play(rift == 0 ? "cast_a" : "cast_b");
	}

	void PortalScene::Land(Shot& shot)
	{
		auto& registry = GetRegistry();
		shot.Active = false;
		registry.get<Engine::ParticleEmitter>(shot.Trail).Emitting = false;
		registry.get<Engine::Light>(shot.Light).Intensity = 0.0f;

		if (shot.Core != entt::null)
		{
			registry.get<Engine::Transform>(shot.Core).SetPosition(Parked);
		}

		if (!shot.Hit)
		{
			return;
		}

		const auto spot = shot.Surface != Engine::PortalSystem::None
			? portals->FindSpotNear(shot.Rift, shot.Surface, shot.To, shot.Normal, shot.Up, shot.Eye)
			: std::nullopt;
		const bool placed = spot.has_value();

		if (spot)
		{
			portals->PlaceAt(shot.Rift, *spot);
		}

		const auto& rift = portals->GetPortals()[shot.Rift];
		Impact& impact = impacts[nextImpact];
		nextImpact = (nextImpact + 1) % impacts.size();

		if (placed)
		{
			const glm::vec3 position = rift.Position + rift.Normal() * 0.03f;
			const glm::vec3 oval(rift.HalfExtents.x * 1.4f, 1.0f, rift.HalfExtents.y * 1.4f);
			SetOff(impact.Sparks, shot.Rift, 8.0f, position, DiscRotation(rift.Rotation), oval);
			SetOff(impact.Ring, shot.Rift, 2.5f, position, rift.Rotation, glm::vec3(1.0f));
			sounds.PlayAt(shot.Rift == 0 ? "rift_open_a" : "rift_open_b", position);
			rims[shot.Rift].Placed = false; // Its particles start over where it is now.
			return;
		}

		const glm::quat facing = RotationFromZ(shot.Normal);
		SetOff(impact.Sparks, shot.Rift, 4.0f, shot.To + shot.Normal * 0.03f, DiscRotation(facing), { 0.4f, 0.6f, 0.4f });
		sounds.PlayAt("fizzle", shot.To);
		casterTurn.Velocity.z += Engine::RandFloat(-3.0f, 3.0f); // A stutter: that did not take.
		recoilShake = std::max(recoilShake, 0.8f);
	}

	void PortalScene::UpdateShots(float dt)
	{
		auto& registry = GetRegistry();

		for (Shot& shot : shots)
		{
			if (!shot.Active || dt <= 0.0f)
			{
				continue;
			}

			shot.Age += dt;

			if (shot.Age >= shot.Flight)
			{
				Land(shot);
				continue;
			}

			const glm::vec3 position = glm::mix(shot.From, shot.To, shot.Age / shot.Flight);
			const glm::vec3 path = position - shot.Last;
			const float length = std::max(glm::length(path), 0.01f);
			const glm::vec3 whole = shot.To - shot.From;
			const glm::quat along = RotationFromZ(glm::dot(whole, whole) > 1.0e-6f ? whole : -shot.Normal);
			auto& trail = registry.get<Engine::Transform>(shot.Trail);
			trail.SetPosition((position + shot.Last) * 0.5f);
			trail.SetRotation(along);
			trail.SetScale({ 1.0f, 1.0f, length });
			registry.get<Engine::ParticleEmitter>(shot.Trail).Emitting = true;

			if (shot.Core != entt::null)
			{
				auto& core = registry.get<Engine::Transform>(shot.Core);
				core.SetPosition(position);
				core.SetRotation(along);
				const float pulse = 1.0f + 0.25f * std::sin(shot.Age * 190.0f);
				core.SetScale({ 0.075f * pulse, 0.075f / pulse, 0.42f });
			}

			auto& light = registry.get<Engine::Light>(shot.Light);
			light.Color = RiftColors[shot.Rift];
			light.Intensity = 22.0f;
			registry.get<Engine::Transform>(shot.Light).SetPosition(position);
			shot.Last = position;
		}
	}

	void PortalScene::UpdateRims()
	{
		auto& registry = GetRegistry();
		registry.get<Engine::Transform>(dust).SetPosition(player->GetEye());

		for (std::size_t i = 0; i < RiftCount; ++i)
		{
			const auto& rift = portals->GetPortals()[i];
			Rim& rim = rims[i];
			const bool fresh = rift.Placed && !rim.Placed;

			for (const entt::entity entity : { rim.Embers, rim.Motes, rim.Haze })
			{
				auto& emitter = registry.get<Engine::ParticleEmitter>(entity);
				emitter.Emitting = rift.Placed;

				if (fresh)
				{
					auto& transform = registry.get<Engine::Transform>(entity);
					transform.SetPosition(rift.Position + rift.Normal() * (entity == rim.Embers ? 0.02f : 0.07f));
					transform.SetRotation(DiscRotation(rift.Rotation));
					transform.SetScale({ rift.HalfExtents.x, 1.0f, rift.HalfExtents.y });
					++emitter.Revision;
				}
				else if (!rift.Placed && rim.Placed && entity != rim.Embers)
				{
					registry.get<Engine::Transform>(entity).SetPosition(Parked); // They live in its space.
				}
			}

			const auto onRim = [&](float angle, float size, float out)
			{
				return rift.ToWorld({ std::cos(angle) * rift.HalfExtents.x * size, std::sin(angle) * rift.HalfExtents.y * size, out });
			};

			for (std::size_t k = 0; k < CometCount; ++k)
			{
				// Faster as something goes through. They start a third of the way round apart.
				auto& emitter = registry.get<Engine::ParticleEmitter>(rim.Comets[k]);
				emitter.Emitting = rift.Placed;

				if (rift.Placed)
				{
					const float angle = (i == 0 ? 1.0f : -1.0f) * (rift.Age * 2.1f + float(k) * 2.0943951f);
					const float wobble = 1.03f + 0.035f * std::sin(rift.Age * 5.0f + float(k) * 1.7f);
					registry.get<Engine::Transform>(rim.Comets[k])
						.SetPosition(onRim(angle, wobble + 0.12f * rift.Ripple, 0.05f + 0.15f * rift.Ripple));

					if (fresh)
					{
						++emitter.Revision;
					}
				}
			}

			const float open = rift.Placed ? std::min(rift.Age / 0.35f, 1.0f) : 0.0f;
			// A flare as it opens, then a slow, uneven glow.
			const float flare = rift.Placed ? 1.0f + 2.2f * std::exp(-rift.Age * 4.0f) : 0.0f;

			const auto angles = EvenAngles<RimLightCount>(rift.HalfExtents);
			const float breath = 1.0f + 0.12f * std::sin(time * 2.3f + float(i) * 2.0f);

			for (std::size_t k = 0; k < RimLightCount; ++k)
			{
				auto& light = registry.get<Engine::Light>(rim.Lights[k]);
				light.Enabled = rift.Placed;

				if (rift.Placed)
				{
					light.Intensity = open * flare * breath * (22.0f + 36.0f * rift.Ripple) / float(RimLightCount);
					registry.get<Engine::Transform>(rim.Lights[k]).SetPosition(onRim(angles[k], 1.1f, 0.55f));
				}
			}

			rim.Placed = rift.Placed;
		}
	}

	void PortalScene::Dissolve(std::size_t index)
	{
		const Prop& prop = props[index];
		auto& registry = GetRegistry();
		const auto* rigidbody = registry.try_get<Engine::Rigidbody>(prop.Entity);
		const auto* world = GetPhysicsWorld();
		const auto& transform = registry.get<Engine::Transform>(prop.Entity);
		Remains one;
		one.Position = transform.GetPosition();
		one.Rotation = transform.GetRotation();
		one.Scale = prop.Scale;
		one.Ball = prop.Ball;
		one.Color = prop.Color;
		one.Seed = Engine::RandFloat(0.0f, 50.0f);

		if (Engine::PhysicsPose pose; world && rigidbody && world->GetBodyPose(rigidbody->body, pose))
		{
			one.Position = pose.Position;
			one.Rotation = pose.Rotation;
			world->GetLinearVelocity(rigidbody->body, one.Velocity);
			world->GetAngularVelocity(rigidbody->body, one.Spin);
		}

		// It keeps going the way it went, slowly, turning over.
		const float speed = glm::length(one.Velocity);
		one.Velocity *= speed > 1.0f ? 1.0f / speed : 1.0f;
		one.Spin = one.Spin * 0.15f + Engine::RandVec3(-0.8f, 0.8f);
		sounds.PlayAt("dissolve", one.Position);

		if (HasRenderer())
		{
			remains.push_back(one);
			const entt::entity embers = ashes[nextAshes];
			nextAshes = (nextAshes + 1) % ashes.size();
			auto& place = registry.get<Engine::Transform>(embers);
			place.SetPosition(one.Position);
			place.SetRotation(one.Rotation);
			place.SetScale(one.Scale);
			auto& emitter = registry.get<Engine::ParticleEmitter>(embers);
			emitter.Emitting = true;
			++emitter.Revision;
		}

		RemoveProp(index);
	}

	void PortalScene::UpdateEnergy(float dt)
	{
		if (!energy)
		{
			return;
		}

		energy->Time = time;
		energy->Surfaces.clear();
		energy->Touches.clear();
		energy->Pieces.clear();
		energy->Openings.clear();
		murk->Time = warps->Time = time;
		murk->Pools.clear();
		warps->Warps.clear();

		// Trails stop at an open rift.
		for (const auto& rift : portals->GetPortals())
		{
			if (rift.Placed)
			{
				const auto axis = [&](const glm::vec3& v)
				{
					const glm::vec3 turned = rift.Rotation * v;
					return Engine::EnergySurfaces::Float3{ turned.x, turned.y, turned.z };
				};
				energy->Openings.push_back({ { rift.Position.x, rift.Position.y, rift.Position.z },
					axis({ rift.HalfExtents.x, 0.0f, 0.0f }), axis({ 0.0f, rift.HalfExtents.y, 0.0f }) });
			}
		}

		for (Remains& one : remains)
		{
			one.Age += dt;
			one.Velocity = one.Velocity * std::exp(-0.8f * dt) + glm::vec3(0.0f, 0.25f * dt, 0.0f);
			one.Position += one.Velocity * dt;

			if (const float turn = glm::length(one.Spin) * dt; turn > 1.0e-5f)
			{
				one.Rotation = glm::normalize(glm::angleAxis(turn, glm::normalize(one.Spin)) * one.Rotation);
			}

			Engine::EnergySurfaces::Piece piece;
			const glm::mat3 turned = glm::mat3_cast(one.Rotation);

			for (int r = 0; r < 3; ++r)
			{
				for (int c = 0; c < 3; ++c)
				{
					piece.Transform[std::size_t(r * 4 + c)] = turned[c][r] * one.Scale[c];
				}

				piece.Transform[std::size_t(r * 4 + 3)] = one.Position[r];
			}

			piece.Ball = one.Ball;
			piece.Color = { one.Color.r, one.Color.g, one.Color.b };
			piece.Glow = { DissolveColor.r, DissolveColor.g, DissolveColor.b };
			piece.Amount = one.Age / DissolveSeconds;
			piece.Seed = one.Seed;
			energy->Pieces.push_back(piece);
		}

		std::erase_if(remains,
			[](const Remains& one)
			{
				return one.Age >= DissolveSeconds;
			});

		const auto touch = [this](const glm::vec3& position, float radius)
		{
			if (energy->Touches.size() < Engine::EnergySurfaces::MaxTouches && glm::distance(position, player->GetEye()) < 30.0f)
			{
				energy->Touches.push_back({ { position.x, position.y, position.z }, radius });
			}
		};
		touch(player->GetViewFeet(), 0.9f);
		touch(player->GetViewFeet() + glm::vec3(0.0f, 1.1f, 0.0f), 0.9f);

		for (const Prop& prop : props)
		{
			touch(GetRegistry().get<Engine::Transform>(prop.Entity).GetPosition(), prop.Scale.y);
		}
	}

	void PortalScene::UpdateHold(float dt)
	{
		auto& registry = GetRegistry();
		const entt::entity held = player->GetHeld();
		const auto target = held == entt::null ? player->FindTarget() : std::nullopt;
		canUse = target && !target->Movable && IsUsable(target->Entity);
		const bool holding = held != entt::null;

		if (held != wasHeld)
		{
			const entt::entity changed = holding ? held : wasHeld;
			sounds.Play(holding ? "grab" : "drop");

			if (registry.valid(changed) && registry.all_of<Engine::Transform>(changed))
			{
				const auto& transform = registry.get<Engine::Transform>(changed);
				SetOff(catchBurst, 0, holding ? 5.0f : 2.0f, transform.GetWorldPosition(registry), glm::quat(1, 0, 0, 0),
					transform.GetScale() * (holding ? 1.4f : 1.1f));
			}

			casterMove.Velocity += holding ? glm::vec3(0.0f, 0.55f, 0.9f) : glm::vec3(0.0f, -0.35f, -0.5f);
			casterTurn.Velocity.x += holding ? 1.8f : -1.0f;
			wasHeld = held;
		}

		// Drawn over this side of the rifts only, so never on what is seen through one.
		entt::entity subject = entt::null;
		glm::vec3 where(0.0f);

		if (holding && registry.valid(held))
		{
			where = registry.get<Engine::Transform>(held).GetWorldPosition(registry);
			subject = portals->FindCrossing(player->GetEye(), where) || player->GetEyePortal() ? entt::null : held;
		}
		else if (target && (target->Movable || canUse) && !target->ThroughPortal)
		{
			subject = target->Entity;
		}

		const entt::entity before = outlined;
		outlined = holding ? held : target && (target->Movable || canUse) ? target->Entity : entt::null;
		sounds.SetLoop(loops.Hold, holding ? 0.5f : 0.0f, holding ? 1.0f + 0.12f * std::exp(-player->GetHoldTime() * 4.0f) : 1.0f);
		auto& thread = registry.get<Engine::ParticleEmitter>(beam);
		thread.Emitting = holding && subject != entt::null && dt > 0.0f;

		if (thread.Emitting)
		{
			const glm::vec3 tip = (CasterTip(0) + CasterTip(1)) * 0.5f;
			const glm::vec3 path = where - tip;

			if (const float length = glm::length(path); length > 0.05f)
			{
				auto& transform = registry.get<Engine::Transform>(beam);
				transform.SetPosition((tip + where) * 0.5f);
				transform.SetRotation(RotationFromZ(path));
				transform.SetScale({ 1.0f, 1.0f, length });
			}
		}

		auto* render = GetRenderServices();

		if (!render || !render->Renderer || !HasRenderer())
		{
			return;
		}

		if (!outline)
		{
			outline = std::make_shared<Engine::Outline>();
		}

		if (subject == entt::null)
		{
			if (outlineHandle != 0)
			{
				outline->Remove(outlineHandle);
				outlineHandle = 0;
			}

			return;
		}

		const auto matrix = Engine::ToRowMajor(registry.get<Engine::Transform>(subject).GetWorldMatrix(registry));
		std::array<float, 12> placed;
		std::copy_n(matrix.begin(), placed.size(), placed.begin());
		const bool catching = holding && player->GetHoldTime() < 0.5f;

		if (outlineHandle == 0 || before != outlined || outlineHeld != holding || catching)
		{
			namespace Shapes = Engine::ProceduralMeshes;
			Engine::Outline::Object object;
			const auto prop = std::find_if(props.begin(), props.end(),
				[&](const Prop& candidate)
				{
					return candidate.Entity == subject;
				});

			if (prop != props.end() && prop->Ball)
			{
				object.Spheres.push_back({ { 0.0f, 0.0f, 0.0f }, 0.5f });
			}
			else if (prop != props.end())
			{
				object.Boxes.push_back({ { -0.5f, -0.5f, -0.5f }, { 0.5f, 0.5f, 0.5f } });
			}
			else
			{
				// A button, with the sides of the builtin mesh it is drawn with.
				const auto mesh = Shapes::MakeCylinder(0.5f, 1.0f, 40);

				for (const std::uint32_t index : mesh.Indices)
				{
					object.Triangles.push_back(mesh.Vertices[index].Position);
				}
			}

			const float flash = catching ? std::exp(-player->GetHoldTime() * 7.0f) : 0.0f;
			object.Transform = placed;
			object.Color = holding ? std::array<float, 4>{ 0.55f + 0.45f * flash, 1.0f, 0.85f + 0.15f * flash, 1.0f }
								   : std::array<float, 4>{ 1.0f, 1.0f, 1.0f, 0.6f };
			object.Width = holding ? 2.5f + 3.5f * flash : 1.5f;
			object.Rim = { 0.45f, 1.0f, 0.8f, holding ? 0.3f + 1.2f * flash : 0.0f };
			outlineHandle = outline->Set(object, outlineHandle);
			outlineHeld = holding;
			render->Renderer->AddFeature(outline); // Once; RemoveFeature is in Exit.
		}
		else
		{
			outline->SetTransform(outlineHandle, placed);
		}
	}

	void PortalScene::UpdateCaster(float dt)
	{
		auto& registry = GetRegistry();
		const glm::quat heading = glm::angleAxis(glm::radians(player->GetYaw()), glm::vec3(0, 1, 0));
		const glm::vec3 moving = glm::conjugate(heading) * player->GetVelocity();
		const float ground = glm::length(glm::vec2(moving.x, moving.z));
		const auto ease = [dt](float& value, float target, float rate)
		{
			value += (target - value) * (1.0f - std::exp(-rate * dt));
		};

		casterMove.Update(dt, 260.0f, 21.0f);
		casterTurn.Update(dt, 300.0f, 19.0f);
		viewKick.Update(dt, 240.0f, 24.0f);
		lookLag *= std::exp(-dt * 11.0f);
		recoilShake *= std::exp(-dt * 8.0f);
		muzzleGlow *= std::exp(-dt * 16.0f);
		ease(bobAmount, player->IsGrounded() ? std::min(ground / 5.2f, 1.0f) : 0.0f, 9.0f);
		ease(strafe, std::clamp(moving.x / 5.2f, -1.0f, 1.0f), 8.0f);
		ease(surge, std::clamp(-moving.z / 5.2f, -1.0f, 1.0f), 7.0f);
		ease(lift, player->IsGrounded() ? 0.0f : std::clamp(moving.y / 12.0f, -1.0f, 1.0f), 9.0f);
		ease(fovBoost, 10.0f * glm::smoothstep(7.0f, 28.0f, glm::length(player->GetVelocity())), 5.0f);

		auto& light = registry.get<Engine::Light>(muzzleLight);
		light.Color = RiftColors[muzzleRift];
		light.Intensity = muzzleGlow > 0.01f ? muzzleGlow * 12.0f : 0.0f;
		registry.get<Engine::Transform>(muzzleLight).SetPosition(CasterTip(muzzleRift));

		if (caster == entt::null)
		{
			return;
		}

		// Swings side to side once per two steps and dips on each, breathes at rest, trails
		// behind turns, leans into strafes and floats up in a fall.
		const float side = std::sin(bobPhase);
		const float dip = std::abs(std::cos(bobPhase));
		const float idle = 1.0f - bobAmount;
		const glm::vec3 shake = glm::vec3(std::sin(time * 151.0f), std::sin(time * 187.0f + 1.0f), std::sin(time * 133.0f + 2.0f)) *
			(recoilShake * recoilShake);
		const glm::vec3 offset = CasterRest + casterMove.Value + shake * 0.0045f +
			glm::vec3(side * 0.014f * bobAmount - lookLag.x * 0.35f - strafe * 0.012f,
				(0.5f - dip) * 0.016f * bobAmount + std::sin(time * 1.6f) * 0.004f * idle - lookLag.y * 0.3f - lift * 0.05f,
				surge * 0.018f);
		const glm::vec3 turn = casterTurn.Value + shake * 0.02f +
			glm::vec3(-lookLag.y * 1.1f + lift * 0.12f + (dip - 0.5f) * 0.02f * bobAmount,
				0.06f + lookLag.x * 1.3f + side * 0.012f * bobAmount,
				std::sin(time * 1.1f) * 0.02f * idle - strafe * 0.07f + lookLag.x * 0.8f + side * 0.025f * bobAmount);
		auto& transform = registry.get<Engine::Transform>(caster);
		transform.SetPosition(player->GetEye() + player->GetEyeRotation() * offset);
		transform.SetRotation(player->GetEyeRotation() * glm::quat(turn));
	}

	void PortalScene::ShakeView(float strength)
	{
		viewKick.Velocity += glm::vec3(Engine::RandFloat(-0.3f, 0.3f), Engine::RandFloat(-0.3f, 0.3f), Engine::RandFloat(-0.4f, 0.4f)) * strength;
		recoilShake = std::max(recoilShake, strength * 0.6f);
	}

	glm::quat PortalScene::ViewFeedback() const
	{
		// Turns only: the eye itself must stay where the portals say it is.
		const glm::vec3 bob(std::cos(bobPhase * 2.0f) * 0.0016f, 0.0f, std::sin(bobPhase) * 0.0022f);
		return glm::quat(viewKick.Value + bob * bobAmount + glm::vec3(0.0f, 0.0f, -strafe * 0.006f));
	}

	void PortalScene::HandleMovementFeedback(const Engine::PortalCharacter::Events& events)
	{
		constexpr float StepLength = 1.95f;
		walked += events.Walked;
		bobPhase += events.Walked * (3.1415927f / StepLength); // Half a swing a step, in time with the sound.

		if (walked >= StepLength)
		{
			walked = std::fmod(walked, StepLength);
			sounds.Play(StepSound(), 0.85f - 0.5f * player->GetCrouch());
		}

		if (events.Jumped)
		{
			casterMove.Velocity.y -= 0.45f;
			casterTurn.Velocity.x -= 0.8f;
			sounds.Play("jump");
			walked = 0.0f;
		}

		if (events.Bounced > 0.0f)
		{
			const float force = std::clamp(events.Bounced / 22.0f, 0.4f, 1.0f);
			casterMove.Velocity.y -= force * 1.2f;
			casterTurn.Velocity.x -= force * 1.6f;
			viewKick.Velocity.x += force * 0.35f;
			sounds.Play("gel_bounce", 0.4f + 0.6f * force, 1.1f - 0.2f * force);
			walked = 0.0f;
		}

		if (events.Landed > 2.0f)
		{
			const float force = std::clamp((events.Landed - 2.0f) / 12.0f, 0.0f, 1.0f);
			casterMove.Velocity.y -= 0.35f + force * 1.4f;
			casterTurn.Velocity.x -= 0.6f + force * 2.0f;
			viewKick.Velocity.x -= 0.08f + force * 0.75f;
			sounds.Play(StepSound(), 0.8f);
			sounds.Play("land", 0.25f + 0.75f * force, 1.08f - 0.16f * force);
			walked = 0.0f;
		}

		if (events.Bumped > 2.6f)
		{
			const float force = std::clamp(events.Bumped / 14.0f, 0.2f, 1.0f);
			casterMove.Velocity.z += force * 0.8f;
			viewKick.Velocity.x -= force * 0.2f;
			sounds.Play("bump", force);
		}

		if (events.Entered)
		{
			casterMove.Velocity += glm::vec3(0.0f, 0.2f, 0.7f);
			casterTurn.Velocity.z += *events.Entered == 0 ? 1.6f : -1.6f;
			sounds.Play("passage", 0.9f, 0.95f + std::min(glm::length(player->GetVelocity()), 25.0f) * 0.012f);
		}
	}

} // namespace Game
