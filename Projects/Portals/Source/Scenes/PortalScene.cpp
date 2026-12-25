#include "Scenes/PortalScene.h"

#include "Scenes/PortalSceneShared.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Components/Light.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/SkinnedMeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Input/InputSystem.h"
#include "Engine/Math/VectorMath.h"
#include "Engine/Runtime/Spawning.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Runtime/Volumes.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/RenderExtraction/Runtime/SceneRenderBridge.h"
#include "Engine/Systems/SceneFile/SceneContent.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <iterator>

namespace Portals
{

	using namespace PortalSceneDetail;

	namespace
	{

		constexpr const char* FigureMesh = "PortalLabFigure";
		constexpr float MouseSensitivity = 0.085f; // Degrees per pixel.
		constexpr float OpenSeconds = 0.45f;
		constexpr float FieldOfView = 72.0f;
		constexpr float FlingSpeeds[] = { 24.0f, 31.0f, 38.0f };
		constexpr float FlingLeads[] = { 0.45f, 0.8f, 1.1f }; // How long each phrase builds up: it starts that much before.
		constexpr float FlingLasts = 0.3f;					  // Seconds a flight goes on at that speed, or it is no fling.
		constexpr float FlingGap = 1.2f;					  // Between two phrases.
		constexpr const char* FlingSounds[] = { "fling_1", "fling_2", "fling_3" };
		constexpr auto BodyGroup = Swim::Render::RenderObjectFlags::ViewGroup0;
		constexpr auto CopyGroup = Swim::Render::RenderObjectFlags::ViewGroup1;





		constexpr Engine::SceneAudio::Group Groups[] = {
			{ "cast_a", "cast_a?.wav", 0.5f, 0.025f, 3 },
			{ "cast_b", "cast_b?.wav", 0.5f, 0.025f, 3 },
			{ "rift_open_a", "rift_open_a.wav", 0.7f, 0.02f, 2, 0.0f, 4.0f, 70.0f },
			{ "rift_open_b", "rift_open_b.wav", 0.7f, 0.02f, 2, 0.0f, 4.0f, 70.0f },
			{ "rift_close", "rift_close.wav", 0.8f, 0.03f, 2, 0.0f, 4.0f, 60.0f },
			{ "fizzle", "fizzle_?.wav", 0.8f, 0.06f, 3, 0.0f, 4.0f, 60.0f },
			{ "passage", "passage_?.wav", 0.85f, 0.05f, 2, 0.08f },
			{ "grab", "grab.wav", 0.8f, 0.02f, 1 },
			{ "drop", "drop.wav", 0.75f, 0.03f, 1 },
			{ "deny", "deny.wav", 0.45f, 0.02f, 1, 0.1f },
			{ "step_ceramic", "step_ceramic_?.wav", 0.55f, 0.05f, 3 },
			{ "step_stone", "step_stone_?.wav", 0.55f, 0.05f, 3 },
			{ "step_metal", "step_metal_?.wav", 0.5f, 0.05f, 3 },
			{ "step_light", "step_light_?.wav", 0.55f, 0.04f, 3 },
			{ "jump", "jump_?.wav", 0.5f, 0.05f, 1 },
			{ "land", "land_?.wav", 0.85f, 0.05f, 2, 0.1f },
			{ "bump", "bump_?.wav", 0.7f, 0.08f, 2, 0.25f },
			{ "respawn", "respawn.wav", 0.7f, 0.0f, 1 },
			{ "block", "block_?.wav", 0.9f, 0.08f, 6, 0.02f },
			{ "ball", "ball_?.wav", 0.85f, 0.08f, 5, 0.02f },
			{ "door_open", "door_open.wav", 0.9f, 0.03f, 2 },
			{ "door_close", "door_close.wav", 0.9f, 0.03f, 2 },
			{ "plate_down", "plate_down.wav", 0.8f, 0.0f, 2, 0.1f },
			{ "plate_up", "plate_up.wav", 0.8f, 0.0f, 2, 0.1f },
			{ "button", "button.wav", 0.8f, 0.03f, 2 },
			{ "hatch_open", "hatch_open.wav", 0.8f, 0.03f, 2 },
			{ "cube_drop", "cube_drop.wav", 0.8f, 0.04f, 3 },
			{ "feed", "feed.wav", 0.6f, 0.03f, 2 },
			{ "hatch_close", "hatch_close.wav", 0.7f, 0.03f, 2 },
			{ "dissolve", "dissolve_?.wav", 0.85f, 0.05f, 4, 0.03f, 4.0f, 60.0f },
			{ "field_pass", "field_pass.wav", 0.6f, 0.04f, 1 },
			{ "ray_hit", "ray_hit.wav", 0.6f, 0.06f, 2 },
			{ "receiver_on", "receiver_on.wav", 0.8f, 0.0f, 2, 0.0f, 4.0f, 60.0f },
			{ "receiver_off", "receiver_off.wav", 0.7f, 0.0f, 2, 0.0f, 4.0f, 60.0f },
			{ "solved", "solved.wav", 0.8f, 0.0f, 1 },
			{ "fling_1", "fling_1.wav", 0.6f, 0.0f, 1 },
			{ "fling_2", "fling_2.wav", 0.65f, 0.0f, 1 },
			{ "fling_3", "fling_3.wav", 0.7f, 0.0f, 1 },
			{ "launch", "launch.wav", 0.95f, 0.04f, 3 },
			{ "gel_bounce", "gel_bounce_?.wav", 0.8f, 0.04f, 4, 0.05f },
			{ "gel_splat", "gel_splat_?.wav", 0.4f, 0.09f, 5, 0.06f, 3.0f, 30.0f },
			{ "step_gel", "step_gel_?.wav", 0.55f, 0.06f, 3 },
			{ "walk_out", "walk_out.wav", 0.8f, 0.03f, 2, 0.1f, 4.0f, 60.0f },
			{ "walk_in", "walk_in.wav", 0.7f, 0.03f, 2, 0.1f, 4.0f, 60.0f },
			{ "sentry_spot", "sentry_spot.wav", 0.6f, 0.03f, 3, 0.1f },
			{ "sentry_lost", "sentry_lost.wav", 0.5f, 0.03f, 3, 0.1f },
			{ "sentry_down", "sentry_down.wav", 0.7f, 0.04f, 2 },
			{ "sentry_off", "sentry_off.wav", 0.6f, 0.04f, 2 },
			{ "sentry_burn", "sentry_burn.wav", 0.75f, 0.04f, 4, 0.1f, 4.0f, 60.0f },
			{ "sentry_blast", "sentry_blast_?.wav", 1.0f, 0.06f, 5, 0.02f, 9.0f, 160.0f },
			{ "sentry_fire", "sentry_fire_?.wav", 0.4f, 0.05f, 6, 0.03f },
			{ "sentry_hit", "sentry_hit_?.wav", 0.45f, 0.06f, 3, 0.08f },
			{ "beacon", "beacon.wav", 0.9f, 0.0f, 1 },
			{ "splash", "splash_?.wav", 0.8f, 0.06f, 4, 0.04f, 3.0f, 50.0f },
			{ "vent_gulp", "vent_gulp_?.wav", 0.75f, 0.05f, 3, 0.05f, 3.0f, 45.0f },
		};

		using Engine::ToArray;

		// Fast at first, settling at the end.
		float OpenAmount(float age)
		{
			const float left = 1.0f - std::clamp(age / OpenSeconds, 0.0f, 1.0f);
			return 1.0f - left * left * left;
		}

	} // namespace

	bool PortalScene::HasRenderer() const
	{
		const auto* render = GetRenderServices();
		return render && render->HasRenderer();
	}

	void PortalScene::RegisterCommands()
	{
		auto* commands = GetServices().Commands;

		if (!commands)
		{
			return;
		}

		// For scripted runs: lab.view <x> <y> <z> [yaw] [pitch] (feet), lab.fire <0|1>,
		// lab.use. lab.view alone says where the player and all that is loose are.
		const auto number = [](const std::vector<std::string>& arguments, std::size_t index)
		{
			return index < arguments.size() ? std::strtof(arguments[index].c_str(), nullptr) : 0.0f;
		};
		commands->Register("lab.view",
			[this, number](const std::vector<std::string>& arguments)
			{
				if (player && arguments.size() >= 3)
				{
					player->Spawn({ number(arguments, 0), number(arguments, 1), number(arguments, 2) }, number(arguments, 3));
					player->Look(0.0f, number(arguments, 4));

					if (auto* cameras = GetCameraSystem())
					{
						cameras->RequestCameraCut();
					}
				}
				else if (player)
				{
					const glm::vec3 center = player->GetCenter();
					std::cout << "[Portals] player " << center.x << ' ' << center.y << ' ' << center.z << ", props";

					for (const Prop& prop : props)
					{
						if (const auto* transform = GetRegistry().try_get<Engine::Transform>(prop.Entity))
						{
							const glm::vec3& at = transform->GetPosition();
							std::cout << " (" << at.x << ' ' << at.y << ' ' << at.z << ')';
						}
					}

					std::cout << std::endl;
				}
			});
		commands->Register("lab.fire",
			[this, number](const std::vector<std::string>& arguments)
			{
				if (player)
				{
					Fire(number(arguments, 0) > 0.5f ? 1u : 0u);
				}
			});
		commands->Register("lab.use",
			[this](const std::vector<std::string>&)
			{
				if (player)
				{
					Interact();
				}
			});
	}

	entt::entity PortalScene::AddPart(const Part& part, std::uint32_t* surface, const std::uint32_t* material)
	{
		const glm::vec3 centre = (part.Min + part.Max) * 0.5f;

		if (part.Kind != PartKind::Glow)
		{
			// The portal system owns the colliders, so it can cut them.
			Engine::PortalSystem::SurfaceDesc desc;
			desc.Center = centre;
			desc.HalfExtents = (part.Max - part.Min) * 0.5f;
			desc.Rotation = part.Rotation;
			desc.AcceptsPortals = part.Kind == PartKind::Ceramic;
			desc.Paintable = part.Kind != PartKind::Hazard;
			const std::uint32_t index = portals->AddSurface(desc);
			stepSounds.resize(std::max<std::size_t>(stepSounds.size(), index + 1u), "step_metal");
			stepSounds[index] = part.Kind == PartKind::Ceramic ? "step_ceramic"
				: part.Kind == PartKind::Stone				   ? "step_stone"
															   : "step_metal";

			if (surface)
			{
				*surface = index;
			}
		}

		if (!HasRenderer())
		{
			return entt::null;
		}

		return Engine::SpawnMesh(*this,
			{ "Part", GetPartMesh(*GetRenderServices(), part), material ? *material : partMaterials[std::size_t(part.Kind)], centre,
				glm::vec3(1.0f), part.Rotation,
				Swim::Render::RenderObjectFlags::Default | Swim::Render::RenderObjectFlags::Static,
				{ Engine::Tags::World, Engine::Tags::Static } });
	}

	entt::entity PortalScene::AddLight(Engine::LightKind kind, const glm::vec3& position, const glm::vec3& direction,
		const glm::vec3& color, float intensity, float range, bool shadows)
	{
		const entt::entity entity = CreateEntity("Light");
		// A light shines along its -Z.
		AddComponent<Engine::Transform>(entity, Engine::Transform(position, glm::vec3(1.0f), RotationFromZ(-direction)));
		Engine::Light light;
		light.Kind = kind;
		light.Color = color;
		light.Intensity = intensity;
		light.Range = range;
		light.InnerCone = 0.55f;
		light.OuterCone = 1.1f;
		light.CastShadows = shadows;
		AddComponent<Engine::Light>(entity, light);
		return entity;
	}

	std::size_t PortalScene::AddProp(
		const std::string& name, bool ball, const glm::vec3& position, const glm::vec3& scale, float mass, const std::uint32_t* material)
	{
		Engine::MeshSpawn spawn;
		spawn.Name = name;
		spawn.Position = position;
		spawn.Scale = scale;
		spawn.Mesh = GetMesh(ball ? Engine::BuiltinMesh::Sphere : Engine::BuiltinMesh::Cube);
		spawn.Material = material ? *material
			: ball ? GetMaterial("Ball")
							  : GetMaterial("Block");
		Prop prop;
		prop.Home = position;
		prop.Scale = scale;
		prop.Ball = ball;
		prop.Mass = mass;
		prop.Color = ball ? glm::vec3(0.5f, 0.52f, 0.55f) : glm::vec3(0.1f, 0.32f, 0.62f);
		prop.Entity = Engine::SpawnMesh(*this, spawn);
		Engine::Rigidbody rigidbody;
		rigidbody.mass = mass;
		rigidbody.collider.type = ball ? Engine::ColliderType::Sphere : Engine::ColliderType::Box;
		rigidbody.collision.Layer = PortalLayers::Props;
		AddComponent<Engine::Rigidbody>(prop.Entity, rigidbody);
		spawn.Name += " (through a rift)";
		spawn.Position = Parked;
		prop.Copy = Engine::SpawnMesh(*this, spawn);
		props.push_back(prop);
		return props.size() - 1;
	}

	std::size_t PortalScene::AdoptProp(entt::entity entity, const glm::vec3& color)
	{
		auto& registry = GetRegistry();
		const auto& transform = registry.get<Engine::Transform>(entity);
		Prop prop;
		prop.Entity = entity;
		prop.Home = transform.GetWorldPosition(registry);
		prop.Scale = transform.GetWorldScale(registry);
		prop.Color = color;
		registry.patch<Engine::Rigidbody>(entity,
			[&prop](Engine::Rigidbody& rigidbody)
			{
				rigidbody.collision.Layer = PortalLayers::Props;
				rigidbody.dirty = true;
				prop.Ball = rigidbody.collider.type == Engine::ColliderType::Sphere;
				prop.Mass = rigidbody.mass;
			});
		Engine::MeshSpawn spawn;
		spawn.Name = "Prop (through a rift)";
		spawn.Position = Parked;
		spawn.Scale = prop.Scale;

		if (const auto* renderer = registry.try_get<Engine::MeshRenderer>(entity); renderer && !renderer->Parts.empty())
		{
			spawn.Mesh = renderer->Parts[0].Mesh;
			spawn.Material = renderer->Parts[0].MaterialSet;
		}

		prop.Copy = Engine::SpawnMesh(*this, spawn);
		props.push_back(prop);
		return props.size() - 1;
	}

	void PortalScene::RemoveProp(std::size_t index)
	{
		const Prop prop = props[index];

		if (player->GetHeld() == prop.Entity)
		{
			player->Release();
		}

		props.erase(props.begin() + static_cast<std::ptrdiff_t>(index));
		DestroyEntity(prop.Entity);
		DestroyEntity(prop.Copy);
	}

	Engine::MeshLibrary::MeshHandle PortalScene::GetMesh(Engine::BuiltinMesh mesh) const
	{
		return HasRenderer() ? GetRenderServices()->Meshes->Get(mesh) : Engine::MeshLibrary::MeshHandle{};
	}

	Engine::MeshLibrary::MeshHandle PortalScene::GetShape(std::string_view name) const { return Portals::GetShape(*this, name); }

	void PortalScene::Dress(entt::entity entity, std::string_view fitting, std::optional<std::uint32_t> signal)
	{
		if (!HasRenderer())
		{
			return;
		}

		const Engine::ModelPiece* piece = GetFitting(*this, fitting);
		const std::uint32_t replaced = GetMaterial("Signal");
		GetRegistry().patch<Engine::MeshRenderer>(entity,
			[&](Engine::MeshRenderer& renderer)
			{
				renderer.Parts = piece ? piece->Parts : decltype(renderer.Parts){};

				for (auto& part : renderer.Parts)
				{
					part.MaterialSet = signal && part.MaterialSet == replaced ? *signal : part.MaterialSet;
				}
			});
	}

	std::uint32_t PortalScene::GetMaterial(std::string_view name) const { return GetMaterialFile(*this, name); }

	std::uint32_t PortalScene::GetColored(
		const std::string& name, const glm::vec3& color, float metallic, float roughness, const glm::vec3& emissive) const
	{
		return HasRenderer() ? Engine::NamedMaterial(*GetRenderServices()->Materials, name, color, metallic, roughness, emissive) : 0u;
	}

	int PortalScene::Init()
	{
		if (look.Enter(*this))
		{
			ApplyLook();
		}

		input = {};
		figure = {};
		time = 0.0f;
		rush = 0.0f;
		flingStep = 0;
		flingTime = -10.0f;
		wasHeld = entt::null;
		canUse = false;
		props.clear();
		stepSounds.clear();
		remains.clear();
		portals = std::make_unique<Engine::PortalSystem>(*this);
		gel = std::make_unique<Engine::GelField>(*portals);
		gel->Colors = Gel::Colors;
		gel->Collision = { PortalLayers::Props,
			PortalLayers::World | PortalLayers::Props | PortalLayers::Bridges | Engine::PortalSystem::EchoLayer };
		gel->OnSplat = [this](const glm::vec3& position, Engine::GelKind)
		{
			sounds.PlayAt("gel_splat", position);
		};
		gel->OnBody = [this](const Engine::GelField::BodyHit& hit)
		{
			const entt::entity owner = portals->FindEchoOwner(hit.Body);

			for (Prop& prop : props)
			{
				if (const auto* rigidbody = GetRegistry().try_get<Engine::Rigidbody>(prop.Entity);
					rigidbody && (rigidbody->body == hit.Body || prop.Entity == owner))
				{
					HitProp(prop, hit, rigidbody->body != hit.Body);
					return;
				}
			}
		};
		portals->AcceptsAt = [this](std::uint32_t surface, const glm::vec3& position, const glm::quat& rotation, const glm::vec2& half)
		{
			return gel->Covers(Gel::White, surface, position, rotation, half);
		};
		player = std::make_unique<Engine::PortalCharacter>(*this, *portals);
		player->Layers = { PortalLayers::World, PortalLayers::Props, PortalLayers::Bridges };
		player->FindFeel = [this](std::uint32_t surface, const glm::vec3& point, const glm::vec3& normal)
		{
			return Gel::FeelOf(gel->Find(surface, point, normal));
		};
		portals->OnLeave = [this](const Engine::Portal& rift, bool closed)
		{
			player->Leave(rift, closed);
		};
		portals->IsCarried = [this](entt::entity entity)
		{
			return entity == player->GetHeld();
		};
		player->FindBodyFeel = [this](Engine::BodyHandle body)
		{
			return Gel::FeelOf(FindCoat(body));
		};
		player->GroundVelocity = [this](Engine::BodyHandle ground)
		{
			return GetGroundVelocity(ground);
		};
		partMaterials = {};
		StartSounds();

		for (std::size_t i = 0; i < RiftCount; ++i)
		{
			portals->AddPortal({ 0.9f, 1.25f });
		}

		portals->Link(0, 1);

		if (HasRenderer())
		{
			if (!energy)
			{
				energy = std::make_shared<Engine::EnergySurfaces>();
			}

			GetRenderServices()->Renderer->AddFeature(energy);

			if (!gelSurfaces)
			{
				gelSurfaces = std::make_shared<Engine::GelSurfaces>();
			}

			GetRenderServices()->Renderer->AddFeature(gelSurfaces);

			if (!murk)
			{
				murk = std::make_shared<Engine::MurkSurfaces>();
			}

			GetRenderServices()->Renderer->AddFeature(murk);

			if (!warps)
			{
				warps = std::make_shared<Engine::AirWarps>();
			}

			GetRenderServices()->Renderer->AddFeature(warps);
		}

		BuildFigure();
		BuildCaster();
		BuildEffects();
		BuildHud();
		Engine::ApplyVolume(*this);
		Engine::PauseMenu::Desc screen;
		screen.Title = GetTitle();
		screen.Lines = { "WASD move, Space jump, Shift crouch", "Left / right mouse: place a rift", "E: pick up, drop or use",
				"P: close rifts", "H: fly (Space up, Shift down)", GetExtraControl() ? GetExtraControl() : "" };
		screen.MenuScene = "Scenes/Menu.swimscene";
		screen.Volume = Engine::FindMasterVolume(*this);
		pause.Build(*this, std::move(screen));
		RegisterCommands();

		StartArt(*this);
		GetLoader().AddStep("Loading the chamber",
			[this]
			{
				return UpdateArt(*this);
			});
		GetLoader().AddCall(
			{},
			[this]
			{
				partMaterials = GetPartMaterials(*this);
				FillCaster();
				FillShots();
			},
			0.1f);
		LoadWorld();
		GetLoader().AddCall(
			"Stepping in",
			[this]
			{
				StepIn();
			},
			0.1f);
		return 0;
	}

	void PortalScene::StepIn()
	{
		const glm::vec3 spawn = GetSpawn();
		player->Spawn(spawn, GetSpawnYaw());

		if (auto* cameras = GetCameraSystem())
		{
			auto& camera = cameras->GetCamera();
			camera.SetFieldOfView(FieldOfView);
			camera.SetClipPlanes(0.02f, 400.0f);
			camera.SetPosition(spawn + glm::vec3(0.0f, Engine::PortalCharacter::StandFootOffset + Engine::PortalCharacter::StandEyeHeight, 0.0f));
			camera.SetRotation(glm::angleAxis(glm::radians(GetSpawnYaw()), glm::vec3(0.0f, 1.0f, 0.0f)));
			cameras->RequestCameraCut();
		}
	}

	void PortalScene::ApplyLook()
	{
		auto* render = GetRenderServices();

		if (!render || !render->Settings)
		{
			return;
		}

		auto& settings = *render->Settings;
		settings.SkyBackground = false;
		settings.ClearColor = { 0.0f, 0.0f, 0.0f };
		// Indoors: the sky only stands in for light bounced around the room.
		settings.EnvironmentIntensity = 0.4f;
		settings.Ambient = { 0.22f, 0.23f, 0.245f };
		settings.ClusterFar = 200.0f;
		settings.Shadow.SpotResolution = 1024;
		settings.ScreenSpace.Reflections.Enabled = true;
		settings.ScreenSpace.Reflections.MaxDistance = 25.0f;
		settings.Post.Bloom.Intensity = 0.07f;
		// Fixed: adapting to the pale floor or the dark ceiling would change the brightness of
		// the whole room with every look up or down.
		settings.Post.Exposure.Mode = Swim::Render::ExposureMode::Manual;
		settings.Post.Exposure.ManualEv100 = 0.8f;
	}

	void PortalScene::BuildFigure()
	{
		auto* render = GetRenderServices();
		body = CreateEntity("Player figure");
		bodyCopy = CreateEntity("Player figure (through a rift)");
		std::uint32_t material = 0;

		if (HasRenderer() && render->Bridge)
		{
			if (!render->Bridge->HasSkinnedMesh(FigureMesh))
			{
				render->Bridge->RegisterSkinnedMesh(FigureMesh, Engine::PrimitiveFigure::BuildMesh());
			}

			material = GetMaterial("Figure");
		}

		for (const entt::entity entity : { body, bodyCopy })
		{
			AddComponent<Engine::Transform>(entity, Engine::Transform(Parked, glm::vec3(1.0f)));
			Engine::SkinnedMeshRenderer skin;
			skin.Mesh = FigureMesh;
			skin.MaterialSet = material;
			skin.Palette = figure.ComputePalette();
			skin.PoseRevision = 1;
			skin.Flags = skin.Flags | (entity == body ? BodyGroup : CopyGroup);
			AddComponent<Engine::SkinnedMeshRenderer>(entity, std::move(skin));
		}
	}

	void PortalScene::BuildHud()
	{
		hud = std::make_unique<Engine::UiPage>(*this, "Assets/Ui/Sight.swimprefab");
		sightAt = 0.0f;

		for (std::size_t i = 0; i < RiftCount; ++i)
		{
			ShowSight(i, false, false);
		}
	}

	// The bar of a rift, longer where it would fit, and the dot below it while it is open.
	void PortalScene::ShowSight(std::size_t rift, bool fits, bool open)
	{
		const std::string name = rift == 0 ? "Mint" : "Pink";
		sightFits[rift] = fits;
		sightOpen[rift] = open;
		(*hud)->SetVisible(name, !fits);
		(*hud)->SetVisible(name + " Fits", fits);
		(*hud)->SetVisible(name + " Open", open);
	}

	void PortalScene::SetMouseCaptured(bool value)
	{
		if (captured != value)
		{
			captured = value;

			if (const auto& capture = GetServices().SetMouseCapture)
			{
				capture(value);
			}
		}
	}

	void PortalScene::HandleInput(bool paused)
	{
		using Swim::Platform::KeyCode;
		using Swim::Platform::MouseButton;
		input = {};
		const auto* device = GetInputSystem();
		const auto* render = GetRenderServices();
		const bool typing = render && render->Ui && render->Ui->GetInputFrame().KeyboardCaptured;
		const bool playing = !paused && device && device->HasFocus() && !typing && GetExecutionState() == Engine::EngineState::Playing;
		const bool wasCaptured = captured;
		SetMouseCaptured(playing);

		if (!playing)
		{
			return;
		}

		const auto axis = [&](KeyCode positive, KeyCode negative)
		{
			return float(device->IsKeyDown(positive)) - float(device->IsKeyDown(negative));
		};
		input.Move = { axis(KeyCode::D, KeyCode::A), axis(KeyCode::W, KeyCode::S) };
		input.JumpHeld = device->IsKeyDown(KeyCode::Space);
		input.Crouch = device->IsKeyDown(KeyCode::LeftShift) || device->IsKeyDown(KeyCode::RightShift);

		if (device->IsKeyTriggered(KeyCode::Space))
		{
			player->Jump();
		}

		// The frame that captures the mouse still reports where the pointer came from.
		if (wasCaptured)
		{
			const auto mouse = device->GetMousePositionDelta();
			player->Look(-mouse.X * MouseSensitivity, -mouse.Y * MouseSensitivity);
			// The caster lags behind turns.
			lookLag = glm::clamp(lookLag + glm::vec2(mouse.X, -mouse.Y) * (glm::radians(MouseSensitivity) * 0.25f), -0.09f, 0.09f);

			if (device->IsMouseButtonTriggered(MouseButton::Left))
			{
				Fire(0);
			}

			if (device->IsMouseButtonTriggered(MouseButton::Right))
			{
				Fire(1);
			}
		}

		if (device->IsKeyTriggered(KeyCode::E))
		{
			Interact();
		}

		if (device->IsKeyTriggered(KeyCode::H))
		{
			player->ToggleFlight();
		}

		if (device->IsKeyTriggered(KeyCode::P))
		{
			CloseRifts();
		}

		HandleWorldInput(*device);
	}

	void PortalScene::Interact()
	{
		if (player->GetHeld() == entt::null)
		{
			const auto target = player->FindTarget();

			if (target && !target->Movable && IsUsable(target->Entity))
			{
				casterMove.Velocity.z -= 0.5f;
				Use(target->Entity);
				return;
			}

			player->ToggleHold();

			if (player->GetHeld() == entt::null)
			{
				sounds.Play("deny");
			}

			return;
		}

		player->ToggleHold();
	}

	void PortalScene::CloseRifts()
	{
		for (std::uint32_t i = 0; i < RiftCount; ++i)
		{
			if (portals->GetPortals()[i].Placed)
			{
				sounds.PlayAt("rift_close", portals->GetPortals()[i].Position);
				portals->Close(i);
			}
		}
	}

	void PortalScene::StartSounds()
	{
		using namespace Engine;
		sounds.Start(GetAudio(), "PortalLab", Groups);
		sounds.AddLoop(GetMusic(), AudioBus::Music, 0.35f);
		sounds.AddLoop("room_loop", AudioBus::Ambient, 0.45f);
		loops.Wind = sounds.AddLoop("wind_loop", AudioBus::World, 0.0f);
		loops.Hold = sounds.AddLoop("hold_loop", AudioBus::World, 0.0f);
		loops.Roll = sounds.AddLoop("ball_roll", AudioBus::World, 0.0f, Parked);

		for (std::size_t i = 0; i < RiftCount; ++i)
		{
			loops.Hums[i] = sounds.AddLoop(i == 0 ? "rift_hum_a" : "rift_hum_b", AudioBus::World, 0.0f, Parked, 16.0f);
		}

		collisions = GetEvents().Subscribe<SceneCollisionEvent>(
			[this](const SceneCollisionEvent& event)
			{
				HandleCollision(event);
			});
		portals->OnTravel = [this](entt::entity, std::uint32_t entered)
		{
			const auto& rift = portals->GetPortals()[entered];
			sounds.PlayAt("passage", rift.Position, 0.6f, 1.15f);
		};
	}

	Engine::GelKind PortalScene::FindCoat(Engine::BodyHandle body) const
	{
		for (const Prop& prop : props)
		{
			if (const auto* rigidbody = GetRegistry().try_get<Engine::Rigidbody>(prop.Entity); rigidbody && rigidbody->body == body)
			{
				return prop.Coat;
			}
		}

		return Gel::None;
	}

	const char* PortalScene::StepSound() const
	{
		const std::uint32_t surface = player->GetGroundSurface();
		const auto coat = surface == Engine::PortalSystem::None ? FindCoat(player->GetGroundBody())
																: gel->Find(surface, player->GetFeet(), { 0.0f, 1.0f, 0.0f });

		if (coat != Gel::None)
		{
			return "step_gel";
		}

		return surface < stepSounds.size() ? stepSounds[surface] : GetBodyStepSound(player->GetGroundBody());
	}

	void PortalScene::HandleCollision(const Engine::SceneCollisionEvent& event)
	{
		constexpr float SettleSeconds = 0.7f; // Everything finds its place in silence.
		constexpr float Gap = 0.09f;		  // Between two sounds of one thing.

		if (event.Type != Engine::CollisionEventType::Started || time < SettleSeconds)
		{
			return;
		}

		for (Prop& prop : props)
		{
			const float speed = event.Impulse / prop.Mass; // How much it changed its speed, m/s.

			if ((prop.Entity != event.A && prop.Entity != event.B) || speed < 0.35f || time - prop.LastHit < Gap)
			{
				continue;
			}

			prop.LastHit = time;
			const float force = std::clamp(speed / 9.0f, 0.0f, 1.0f);
			// Heavier things sound lower, harder hits a little brighter.
			const float size = std::pow((prop.Ball ? 8.0f : 12.0f) / prop.Mass, 0.18f);
			sounds.PlayAt(
				prop.Ball ? "ball" : "block", event.Position, 0.12f + 0.88f * std::sqrt(force), size * (0.95f + 0.1f * force));
		}
	}

	void PortalScene::UpdateFling()
	{
		constexpr std::size_t Count = std::size(FlingSpeeds);

		// Only landing starts them over, so a loop through floor rifts does not repeat them.
		if (player->IsGrounded())
		{
			flingStep = 0;
			return;
		}

		// Nothing to look ahead for while even the longest phrase could not be about anything.
		constexpr float Most = FlingLeads[Count - 1] + FlingGap;

		if (flingStep >= Count || player->IsFlying() || time - flingTime < FlingGap
			|| glm::length(player->GetVelocity()) + 9.81f * Most < FlingSpeeds[flingStep])
		{
			return;
		}

		const int steps = static_cast<int>((Most + FlingLasts) / Engine::PortalCharacter::AheadStep);
		const Engine::PortalCharacter::Forecast ahead = player->LookAhead(steps);

		// The biggest that will be reached. One that is a little away is waited for instead of
		// playing a smaller one over it.
		for (std::size_t i = Count; i-- > flingStep;)
		{
			const auto reached = std::find_if(ahead.Speeds.begin(), ahead.Speeds.end(),
				[i](float speed)
				{
					return speed >= FlingSpeeds[i];
				});
			const float until = float(reached - ahead.Speeds.begin()) * Engine::PortalCharacter::AheadStep;
			const float end = float(ahead.Speeds.size()) * Engine::PortalCharacter::AheadStep;

			if (reached == ahead.Speeds.end() || (ahead.Lands && end - until < FlingLasts))
			{
				continue;
			}

			if (until <= FlingLeads[i])
			{
				sounds.Play(FlingSounds[i]);
				flingStep = i + 1;
				flingTime = time;
			}

			if (until <= FlingLeads[i] + FlingGap)
			{
				return;
			}
		}
	}

	void PortalScene::UpdateSounds(float dt)
	{
		// Air past the ears: nothing until it is fast, and it takes a moment to build up.
		const float speed = glm::length(player->GetVelocity());
		const float target = glm::smoothstep(11.0f, 38.0f, speed);
		rush += (target - rush) * (1.0f - std::exp(-dt * (target > rush ? 2.2f : 4.5f)));
		sounds.SetLoop(loops.Wind, rush * 0.55f, 0.85f + 0.3f * rush);

		UpdateFling();

		for (std::size_t i = 0; i < RiftCount; ++i)
		{
			const auto& rift = portals->GetPortals()[i];
			sounds.SetLoop(loops.Hums[i], rift.Placed ? 0.4f + 0.35f * rift.Ripple : 0.0f, 1.0f + 0.12f * rift.Ripple);

			if (rift.Placed)
			{
				sounds.MoveLoop(loops.Hums[i], rift.Position);
			}
		}

		// One voice for all the balls: the one rolling fastest.
		float fastest = 0.0f;
		glm::vec3 where(0.0f);

		if (const auto* world = GetPhysicsWorld())
		{
			for (const Prop& prop : props)
			{
				const auto* rigidbody = GetRegistry().try_get<Engine::Rigidbody>(prop.Entity);
				Engine::PhysicsPose pose;
				glm::vec3 linear(0.0f);
				glm::vec3 angular(0.0f);

				if (!prop.Ball || prop.Entity == player->GetHeld() || !rigidbody || !world->GetBodyPose(rigidbody->body, pose) ||
					!world->GetLinearVelocity(rigidbody->body, linear) || !world->GetAngularVelocity(rigidbody->body, angular))
				{
					continue;
				}

				const float speed = glm::length(glm::vec2(linear.x, linear.z));

				if (std::abs(linear.y) < 0.6f && glm::length(angular) > 0.5f && speed > fastest)
				{
					fastest = speed;
					where = pose.Position;
				}
			}
		}

		const float roll = glm::smoothstep(0.15f, 5.0f, fastest);
		sounds.SetLoop(loops.Roll, roll * 0.8f, 0.8f + 0.5f * roll);

		if (fastest > 0.0f)
		{
			sounds.MoveLoop(loops.Roll, where);
		}

		UpdateWorldSounds();
	}

	void PortalScene::Respawn()
	{
		player->Spawn(GetSpawn(), GetSpawnYaw());
		sounds.Play("respawn");

		if (auto* cameras = GetCameraSystem())
		{
			cameras->RequestCameraCut();
		}
	}

	void PortalScene::RespawnFallen()
	{
		if (!player->IsFlying() && IsLost(player->GetCenter(), player->GetFootOffset()))
		{
			if (FindWater(player->GetCenter()))
			{
				sounds.Play("splash");
			}

			Respawn();
		}

		auto* world = GetPhysicsWorld();

		if (!world)
		{
			return;
		}

		for (Prop& prop : props)
		{
			const auto* rigidbody = GetRegistry().try_get<Engine::Rigidbody>(prop.Entity);
			Engine::PhysicsPose pose;

			if (rigidbody && world->GetBodyPose(rigidbody->body, pose) && IsLost(pose.Position, 0.4f))
			{
				if (player->GetHeld() == prop.Entity)
				{
					player->Release();
				}

				Splash(pose.Position, prop.Scale.y);
				CoatProp(prop, Gel::None);
				world->SetBodyPose(rigidbody->body, { prop.Home + glm::vec3(0.0f, 0.5f, 0.0f), glm::quat(1, 0, 0, 0) });
				world->SetLinearVelocity(rigidbody->body, glm::vec3(0.0f));
				world->SetAngularVelocity(rigidbody->body, glm::vec3(0.0f));
			}
		}
	}

	void PortalScene::BounceProps(float dt)
	{
		constexpr float LeastInto = 2.5f;
		constexpr float LeastBack = 6.0f;
		auto* world = GetPhysicsWorld();

		if (!world)
		{
			return;
		}

		for (const Prop& prop : props)
		{
			const auto* rigidbody = GetRegistry().try_get<Engine::Rigidbody>(prop.Entity);
			Engine::PhysicsPose pose;
			glm::vec3 velocity(0.0f);

			if (!rigidbody || prop.Entity == player->GetHeld() || !world->GetBodyPose(rigidbody->body, pose) ||
				!world->GetLinearVelocity(rigidbody->body, velocity) || glm::length(velocity) < LeastInto)
			{
				continue;
			}

			// About to hit it.
			const float reach = prop.Scale.y * (prop.Ball ? 0.5f : 0.62f) + glm::length(velocity) * dt;
			const auto hit = portals->Raycast(
				pose.Position, velocity, reach, Engine::CollisionLayer{ PortalLayers::Props, PortalLayers::World });

			if (!hit || hit->Crossings > 0 || gel->Find(hit->Surface, hit->Hit.Position, hit->Hit.Normal) != Gel::Bounce)
			{
				continue;
			}

			if (const float into = -glm::dot(velocity, hit->Hit.Normal); into > LeastInto)
			{
				world->SetLinearVelocity(rigidbody->body, velocity + hit->Hit.Normal * (into + std::max(into, LeastBack)));
				sounds.PlayAt("gel_bounce", hit->Hit.Position, 0.6f, 1.15f);
			}
		}
	}

	// --- Coated props ---

	void PortalScene::CoatProp(Prop& prop, Engine::GelKind kind)
	{
		// White washes the others off.
		const Engine::GelKind coat = kind == Gel::White ? Gel::None : kind;

		if (coat == prop.Coat)
		{
			return;
		}

		const bool wasCoated = prop.Coat != Gel::None;
		const bool shows = coat != Gel::None;
		prop.Coat = coat;

		if (!HasRenderer())
		{
			return;
		}

		auto& registry = GetRegistry();
		const glm::vec3 color = Gel::ColorOf(coat);
		const std::uint32_t coated = shows
			? GetMaterial(coat == Gel::Bounce ? "Coated Bounce" : "Coated Speed") : 0u;

		for (const entt::entity entity : { prop.Entity, prop.Copy })
		{
			const auto* renderer = registry.try_get<Engine::MeshRenderer>(entity);

			if (!renderer)
			{
				continue;
			}

			if (!wasCoated && entity == prop.Entity)
			{
				prop.Materials.clear();

				for (const auto& part : renderer->Parts)
				{
					prop.Materials.push_back(part.MaterialSet);
				}
			}

			registry.patch<Engine::MeshRenderer>(entity,
				[&](Engine::MeshRenderer& one)
				{
					for (std::size_t i = 0; i < one.Parts.size(); ++i)
					{
						if (shows)
						{
							one.Parts[i].MaterialSet = coated;
						}
						else if (i < prop.Materials.size())
						{
							one.Parts[i].MaterialSet = prop.Materials[i];
						}
					}
				});
		}
	}

	void PortalScene::HitProp(Prop& prop, const Engine::GelField::BodyHit& hit, bool isEcho)
	{
		constexpr float Knock = 0.9f;	   // m/s from a usual blob, for something of UsualMass.
		constexpr float UsualMass = 30.0f;
		constexpr float Spin = 3.5f;
		constexpr float Hop = 4.2f;		   // Up, from bounce gel,
		constexpr float HopAway = 2.6f;	   // and away from where it was hit.
		constexpr float HopsEvery = 0.35f; // A stream of it would throw it about.
		CoatProp(prop, hit.Kind);
		auto* world = GetPhysicsWorld();
		const auto* rigidbody = GetRegistry().try_get<Engine::Rigidbody>(prop.Entity);
		Engine::PhysicsPose pose;
		glm::vec3 velocity(0.0f);
		glm::vec3 spin(0.0f);
		const float speed = glm::length(hit.Velocity);

		// Through a rift, where it was hit is on the other side.
		if (isEcho || !world || !rigidbody || prop.Entity == player->GetHeld() || speed < 0.5f || !world->GetBodyPose(rigidbody->body, pose)
			|| !world->GetLinearVelocity(rigidbody->body, velocity) || !world->GetAngularVelocity(rigidbody->body, spin))
		{
			return;
		}

		// Lighter things fly farther, but not without end.
		const float scale = std::min(hit.Size, 3.0f) * std::clamp(UsualMass / std::max(prop.Mass, 1.0f), 0.35f, 2.0f);
		const glm::vec3 along = hit.Velocity / speed;
		const float size = std::max(std::max(prop.Scale.x, prop.Scale.y), prop.Scale.z);
		velocity += along * (Knock * scale * std::min(speed / 8.0f, 2.0f));
		spin += glm::cross(hit.Position - pose.Position, along) * (Spin * scale / std::max(size * size, 0.1f));

		if (hit.Kind == Gel::Bounce && time - prop.LastBounce > HopsEvery)
		{
			glm::vec3 away = -hit.Normal;
			away.y = 0.0f;
			const float sideways = glm::length(away);
			velocity.y = std::max(velocity.y, 0.0f) + Hop * std::clamp(scale, 0.6f, 1.4f);
			velocity += sideways > 0.1f ? away / sideways * HopAway : glm::vec3(0.0f);
			prop.LastBounce = time;
			sounds.PlayAt("gel_bounce", hit.Position, 0.5f, 1.2f);
		}

		world->SetLinearVelocity(rigidbody->body, velocity);
		world->SetAngularVelocity(rigidbody->body, spin);
	}

	void PortalScene::MoveCoated(float dt)
	{
		constexpr float LeastInto = 1.5f;
		constexpr float Restitution = 0.96f;
		constexpr float MostSpeed = 26.0f;
		constexpr float MostFriction = 0.6f; // Per step, m/s. More than that is a hit.
		constexpr float Gravity = 9.81f;
		const glm::vec3 up(0.0f, 1.0f, 0.0f);
		auto* world = GetPhysicsWorld();

		if (!world)
		{
			return;
		}

		for (Prop& prop : props)
		{
			const auto* rigidbody = GetRegistry().try_get<Engine::Rigidbody>(prop.Entity);
			Engine::PhysicsPose pose;
			glm::vec3 velocity(0.0f);

			if (!rigidbody || prop.Entity == player->GetHeld() || !world->GetBodyPose(rigidbody->body, pose) ||
				!world->GetLinearVelocity(rigidbody->body, velocity))
			{
				continue;
			}

			// What it lies on.
			const float reach = prop.Scale.y * 0.5f + 0.08f;
			const auto ground = portals->Raycast(
				pose.Position, -up, reach, Engine::CollisionLayer{ PortalLayers::Props, PortalLayers::World | PortalLayers::Bridges });
			const bool lies = ground && ground->Crossings == 0;

			if (lies && ground->Surface != Engine::PortalSystem::None)
			{
				if (const Engine::GelKind kind = gel->Find(ground->Surface, ground->Hit.Position, ground->Hit.Normal);
					kind != Gel::None)
				{
					CoatProp(prop, kind);
				}
			}

			const Engine::GelKind coat = prop.Coat;

			if (coat == Gel::None || !prop.LastVelocity)
			{
				continue;
			}

			const glm::vec3 expected = *prop.LastVelocity - up * (Gravity * dt);
			const glm::vec3 change = velocity - expected;
			const float strength = glm::length(change);

			if (strength < 1.0e-3f)
			{
				continue;
			}

			if (coat == Gel::Bounce)
			{
				const glm::vec3 normal = change / strength;

				if (const float into = -glm::dot(expected, normal); into > LeastInto && strength > LeastInto * 0.8f)
				{
					velocity += normal * std::max(into * Restitution - glm::dot(velocity, normal), 0.0f);

					if (const float speed = glm::length(velocity); speed > MostSpeed)
					{
						velocity *= MostSpeed / speed;
					}

					world->SetLinearVelocity(rigidbody->body, velocity);

					if (time - prop.LastBounce > 0.12f)
					{
						prop.LastBounce = time;
						sounds.PlayAt("gel_bounce", pose.Position, std::clamp(into / 12.0f, 0.15f, 0.8f), 1.2f);
					}
				}
			}
			else if (coat == Gel::Speed && lies)
			{
				const glm::vec3 friction = change - ground->Hit.Normal * glm::dot(change, ground->Hit.Normal);

				if (glm::length(friction) < MostFriction)
				{
					world->SetLinearVelocity(rigidbody->body, velocity - friction * 0.985f);

					// So it slides and does not tumble.
					if (glm::vec3 spin(0.0f); !prop.Ball && world->GetAngularVelocity(rigidbody->body, spin))
					{
						world->SetAngularVelocity(rigidbody->body, spin * std::exp(-9.0f * dt));
					}
				}
			}
		}
	}

	void PortalScene::NoteVelocities()
	{
		auto* world = GetPhysicsWorld();

		for (Prop& prop : props)
		{
			const auto* rigidbody = GetRegistry().try_get<Engine::Rigidbody>(prop.Entity);
			glm::vec3 velocity(0.0f);
			prop.LastVelocity.reset();

			if (world && rigidbody && prop.Entity != player->GetHeld() && world->GetLinearVelocity(rigidbody->body, velocity))
			{
				prop.LastVelocity = velocity;
			}
		}
	}

	void PortalScene::FixedUpdate(unsigned int tickThisSecond)
	{
		(void)tickThisSecond;

		if (!portals || !player || GetExecutionState() != Engine::EngineState::Playing)
		{
			return;
		}

		const float dt = static_cast<float>(GetTime().FixedDelta);
		MoveCoated(dt);
		portals->FixedUpdate();
		UpdateWorld(dt);
		gel->FixedUpdate(dt);
		BounceProps(dt);
		player->FixedUpdate(dt, input);
		RespawnFallen();
		NoteVelocities();
	}

	void PortalScene::UpdateFigure(float dt)
	{
		auto& registry = GetRegistry();
		const glm::quat heading = glm::angleAxis(glm::radians(player->GetYaw()), glm::vec3(0, 1, 0));
		Engine::PrimitiveFigure::Motion motion;
		motion.Velocity = glm::conjugate(heading) * player->GetVelocity();
		motion.Grounded = player->IsGrounded();
		motion.LookPitch = glm::radians(player->GetPitch());
		motion.Armed = true;
		motion.Crouch = player->GetCrouch();
		figure.Update(dt, motion);
		const auto palette = figure.ComputePalette();

		for (const entt::entity entity : { body, bodyCopy })
		{
			auto& skin = registry.get<Engine::SkinnedMeshRenderer>(entity);
			skin.Palette = palette;
			++skin.PoseRevision;
		}

		const auto touching = player->GetTouching();
		const auto place = [&](entt::entity entity, entt::entity copy, const glm::vec3& position, const glm::quat& rotation)
		{
			if (entity == entt::null)
			{
				return;
			}

			registry.get<Engine::Transform>(entity).SetPosition(position);
			registry.get<Engine::Transform>(entity).SetRotation(rotation);
			auto& other = registry.get<Engine::Transform>(copy);

			if (!touching)
			{
				other.SetPosition(Parked);
				return;
			}

			const auto warp = portals->GetWarp(*touching);
			other.SetPosition(warp.Point(position));
			other.SetRotation(glm::normalize(warp.Rotation * rotation));
		};
		place(body, bodyCopy, player->GetViewFeet(), heading);

		// The caster's grip is in the figure's right hand and it points along the aim.
		const glm::quat aim = heading * glm::angleAxis(std::clamp(motion.LookPitch, -1.2f, 1.2f), glm::vec3(1, 0, 0));
		const glm::vec3 hand = player->GetViewFeet() + heading * figure.GetRightHand();
		place(heldCaster, heldCasterCopy, hand - aim * (CasterGrip * HeldCasterScale), aim);
	}

	void PortalScene::UpdateCopies()
	{
		auto& registry = GetRegistry();

		for (const Prop& prop : props)
		{
			const auto straddlers = portals->GetStraddlers();
			const auto through = std::find_if(straddlers.begin(), straddlers.end(),
				[&](const Engine::PortalStraddler& straddler)
				{
					return straddler.Entity == prop.Entity;
				});
			auto& copy = registry.get<Engine::Transform>(prop.Copy);

			if (through == straddlers.end())
			{
				copy.SetPosition(Parked);
				continue;
			}

			const auto& original = registry.get<Engine::Transform>(prop.Entity);
			copy.SetPosition(through->Warp.Point(original.GetWorldPosition(registry)));
			copy.SetRotation(glm::normalize(through->Warp.Rotation * original.GetWorldRotation(registry)));
		}
	}

	void PortalScene::UpdateRifts(float dt)
	{
		portals->Update(dt);
		auto& registry = GetRegistry();
		const auto rifts = portals->GetPortals();
		Engine::RenderPortalFrame frame;
		std::array<std::uint32_t, RiftCount> drawn;
		drawn.fill(UINT32_MAX);

		for (std::uint32_t i = 0; i < RiftCount; ++i)
		{
			const auto& rift = rifts[i];
			const float open = rift.Placed ? OpenAmount(rift.Age) : 0.0f;
			if (!rift.Placed)
			{
				continue;
			}

			drawn[i] = static_cast<std::uint32_t>(frame.Portals.size());
			Engine::RenderPortal portal;
			portal.Position = ToArray(rift.Position);
			portal.Right = ToArray(rift.Rotation * glm::vec3(1, 0, 0));
			portal.Up = ToArray(rift.Rotation * glm::vec3(0, 1, 0));
			portal.Normal = ToArray(rift.Normal());
			portal.HalfExtents = { rift.HalfExtents.x, rift.HalfExtents.y };
			portal.Open = open;
			portal.Ripple = rift.Ripple;
			portal.Color = ToArray(RiftColors[i]);
			portal.Accent = ToArray(RiftAccents[i]);
			frame.Portals.push_back(portal);
		}

		if (portals->IsOpen(0))
		{
			frame.Portals[drawn[0]].Link = drawn[1];
			frame.Portals[drawn[1]].Link = drawn[0];
		}

		// Never draw the figure around its own eye: here, or just past the opening it is in.
		// Every other view, through a rift or in a mirror, shows all of it.
		const auto touching = player->GetTouching();
		const auto eyePortal = player->GetEyePortal();

		if (auto* render = GetRenderServices(); render && render->Settings)
		{
			render->Settings->HiddenViewGroups = eyePortal ? CopyGroup : BodyGroup;
		}

		if (eyePortal)
		{
			// The eye is past the opening, with the copy; the figure is behind it.
			frame.Portals[drawn[rifts[*eyePortal].Link]].HiddenViewGroups = BodyGroup;
		}
		else if (touching)
		{
			frame.Portals[drawn[*touching]].HiddenViewGroups = CopyGroup;
		}

		if (const auto warp = player->TakeEyeWarp())
		{
			frame.CameraWarp = Engine::ToRowMajor(*warp);
		}

		if (auto* render = GetRenderServices(); render && render->Renderer)
		{
			render->Renderer->SetPortals(std::move(frame));
		}
	}

	void PortalScene::UpdateHud(float dt)
	{
		if (!hud)
		{
			return;
		}

		hud->Update(dt);

		// Where a rift fits takes a search, so not every frame.
		if (time >= sightAt)
		{
			sightAt = time + 0.06f;
			const Aim aim = GetAim();

			for (std::uint32_t i = 0; i < RiftCount; ++i)
			{
				const bool fits = aim.Surface != Engine::PortalSystem::None &&
					portals->FindSpotNear(i, aim.Surface, aim.To, aim.Normal, aim.Up, aim.Eye).has_value();

				if (fits != sightFits[i])
				{
					ShowSight(i, fits, sightOpen[i]);
				}
			}
		}

		for (std::size_t i = 0; i < RiftCount; ++i)
		{
			if (const bool open = portals->GetPortals()[i].Placed; open != sightOpen[i])
			{
				ShowSight(i, sightFits[i], open);
			}
		}
	}

	void PortalScene::Update(double dt)
	{
		if (!portals || !player)
		{
			return;
		}

		const bool paused = pause.Update(*this);
		sounds.SetPaused(GetExecutionState() != Engine::EngineState::Playing);
		const float seconds = static_cast<float>(dt);
		time += seconds;
		player->UpdateView(seconds, static_cast<float>(GetTime().Alpha));
		// Shots and grabs start from the view just worked out.
		HandleInput(paused);
		player->UpdateView(0.0f, static_cast<float>(GetTime().Alpha));

		HandleMovementFeedback(player->TakeEvents());
		UpdateCaster(seconds);

		if (auto* cameras = GetCameraSystem())
		{
			cameras->GetCamera().SetPosition(player->GetEye());
			cameras->GetCamera().SetRotation(glm::normalize(player->GetEyeRotation() * ViewFeedback()));
			cameras->GetCamera().SetFieldOfView(FieldOfView + fovBoost);
		}

		UpdateShots(seconds);
		UpdateFigure(seconds);
		UpdateCopies();
		UpdateRifts(seconds);
		UpdateRims();
		UpdateHold(seconds);
		UpdateEnergy(seconds);
		ShowWorld(seconds);

		if (gelSurfaces)
		{
			gel->Show(*gelSurfaces, static_cast<float>(GetTime().Alpha), time);
		}

		UpdateSounds(seconds);
		UpdateHud(static_cast<float>(dt));
	}

	int PortalScene::Exit()
	{
		SetMouseCaptured(false);
		collisions.Reset();
		sounds.Stop();
		pause.Reset();

		LeaveWorld();

		if (auto* commands = GetServices().Commands)
		{
			for (const char* name : { "lab.view", "lab.fire", "lab.use" })
			{
				commands->Unregister(name);
			}
		}

		if (auto* render = GetRenderServices(); render && render->Renderer)
		{
			render->Renderer->SetPortals({});

			if (outline)
			{
				outline->Clear();
				render->Renderer->RemoveFeature(outline.get());
			}

			if (energy)
			{
				energy->Surfaces.clear();
				energy->Touches.clear();
				energy->Pieces.clear();
				energy->Openings.clear();
				render->Renderer->RemoveFeature(energy.get());
			}

			if (gelSurfaces)
			{
				gelSurfaces->Blobs.clear();
				gelSurfaces->Sheets.clear();
				gelSurfaces->Cells.clear();
				gelSurfaces->Openings.clear();
				render->Renderer->RemoveFeature(gelSurfaces.get());
			}

			if (murk)
			{
				murk->Pools.clear();
				render->Renderer->RemoveFeature(murk.get());
			}

			if (warps)
			{
				warps->Warps.clear();
				render->Renderer->RemoveFeature(warps.get());
			}
		}

		outlineHandle = 0;
		outlined = entt::null;

		// Its colliders are in the physics world, which is destroyed after this.
		if (portals)
		{
			portals->Clear();
		}

		player.reset();
		gel.reset();
		portals.reset();
		props.clear();
		hud.reset();
		look.Leave(*this);
		return 0;
	}

} // namespace Portals
