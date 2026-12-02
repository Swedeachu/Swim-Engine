#include "Game/Scenes/WaterPlayground.h"

#include "Game/DemoMenu.h"
#include "Engine/Components/Light.h"
#include "Engine/Components/Transform.h"
#include "Engine/Components/UiCanvas.h"
#include "Engine/Input/InputSystem.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Camera/FlyCameraController.h"
#include "Engine/Systems/Physics/PhysicsWorld.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/UI/UiWidgets.h"
#include "Game/SandboxContent.h"
#include "Game/Scenes/Sandbox.h"

#include <algorithm>
#include <cmath>

namespace Game
{

	namespace
	{

		constexpr std::size_t MaxFloaters = 60;
		constexpr float BlastRadius = 14.0f;

		constexpr Engine::SceneAudio::Group Groups[] = {
			{ "explosion", "explosion_?.wav", 1.0f, 0.06f, 6, 0.02f, 14.0f, 400.0f },
			{ "plume", "plume_?.wav", 0.8f, 0.06f, 5, 0.02f, 10.0f, 220.0f },
			{ "splash", "splash_?.wav", 0.75f, 0.1f, 8, 0.02f, 5.0f, 110.0f },
		};

	} // namespace

	int WaterPlayground::Init()
	{
		const bool first = look.Enter(*this);
		auto* render = GetRenderServices();
		auto* cameras = GetCameraSystem();

		if (first && render && render->Settings)
		{
			Sandbox::ApplyTropicalLook(*render->Settings);
		}

		if (first && cameras)
		{
			cameras->GetCamera().LookAt({ 0.0f, 9.0f, 26.0f }, { 0.0f, 0.0f, 0.0f });
			cameras->RequestCameraCut();
		}

		if (!ocean)
		{
			ocean = std::make_shared<Engine::OceanSurface>();
			pyro = std::make_shared<Engine::PyroVolumes>();
		}

		if (render && render->HasRenderer())
		{
			render->Renderer->AddFeature(ocean);
			render->Renderer->AddFeature(pyro);
			Engine::VfxDirector::Targets targets;
			targets.Particles = &render->Renderer->GetParticles();
			targets.Lights = &render->Renderer->GetLights();
			targets.Pyro = pyro;
			effects = std::make_unique<Engine::VfxDirector>(std::move(targets));
		}

		const entt::entity sun = CreateEntity("Sun");
		AddComponent<Engine::Transform>(sun,
			Engine::Transform({ 0.0f, 20.0f, 0.0f }, glm::vec3(1.0f), glm::quat(glm::radians(glm::vec3(-42.0f, 35.0f, 0.0f)))));
		Engine::Light light;
		light.Kind = Engine::LightKind::Directional;
		light.Color = { 1.0f, 0.95f, 0.86f };
		light.Intensity = 8.0f;
		light.CastShadows = true;
		AddComponent<Engine::Light>(sun, light);

		const entt::entity rig = CreateEntity("Camera rig");
		AddComponent<Engine::Transform>(rig, Engine::Transform());
		EmplaceBehavior<Engine::FlyCameraController>(rig)->SetInputGate(
			[this]
			{
				const auto* services = GetRenderServices();
				return services && services->Ui && services->Ui->IsCapturingInput();
			});

		for (int i = 0; i < 12; ++i)
		{
			const float angle = float(i) * 0.5236f;
			SpawnFloater({ std::cos(angle) * 6.0f, 3.0f + 0.3f * float(i), std::sin(angle) * 6.0f });
		}

		sounds.Start(GetAudio(), "Ocean", Groups);
		calmLoop = sounds.AddLoop("sea_calm_loop", Engine::AudioBus::Ambient, 0.0f);
		stormLoop = sounds.AddLoop("sea_storm_loop", Engine::AudioBus::Ambient, 0.0f);
		windLoop = sounds.AddLoop("wind_loop", Engine::AudioBus::Ambient, 0.0f);
		BuildHelp();
		BuildPauseMenu(pause, *this, "Ocean & Explosions");
		return 0;
	}

	void WaterPlayground::BuildHelp()
	{
		auto* render = GetRenderServices();

		if (!render || !render->Ui)
		{
			return;
		}

		using namespace Swim::UI;
		const auto document = render->Ui->CreateDocument();
		UiStyle panel;
		panel.Absolute = true;
		panel.Offset = { 20, 20 };
		panel.Padding = { 16, 12, 16, 12 };
		panel.Gap = 4.0f;
		panel.Background = UiSrgbHex(0x07111d, 0.72f);
		panel.CornerRadius = 10.0f;
		const auto root = CreateStyledNode(*document, document->GetRoot(), panel);
		CreateLabel(*document, root, render->Ui->GetBoldFonts(), "Ocean & Explosions", 22.0f);

		for (const char* line : { "Left click: explosion", "F: drop a floating object", "1 / 2 / 3: calm / windy / storm",
				 "Right mouse + WASD: fly", "Escape: pause" })
		{
			CreateLabel(*document, root, render->Ui->GetFonts(), line, 16.0f);
		}

		Engine::UiCanvas canvas;
		canvas.Document = document;
		canvas.Interactive = false;
		AddComponent<Engine::UiCanvas>(CreateEntity("Help"), canvas);
	}

	std::optional<glm::vec3> WaterPlayground::PointUnderMouse() const
	{
		const auto* input = GetInputSystem();
		const auto* cameras = GetCameraSystem();

		if (!input || !cameras)
		{
			return std::nullopt;
		}

		constexpr float MaxDistance = 250.0f;
		const auto mouse = input->GetMousePosition();
		const auto ray = cameras->ScreenPointToRay(mouse.X, mouse.Y);
		const auto hit = Raycast(ray.Origin, ray.Direction, MaxDistance);
		const float limit = hit ? hit->Distance : MaxDistance;

		// March to the first point under the waves.
		for (float distance = 0.5f; distance < limit; distance += 0.5f)
		{
			const glm::vec3 point = ray.At(distance);
			const float height = ocean->Simulation->SampleSurface(point.x, point.z).SurfaceHeight;

			if (point.y <= height)
			{
				return glm::vec3(point.x, height, point.z);
			}
		}

		return hit ? std::optional(hit->Position) : std::nullopt;
	}

	void WaterPlayground::UpdateSounds(float dt)
	{
		const bool playing = GetExecutionState() == Engine::EngineState::Playing;
		sounds.SetPaused(!playing);

		if (!playing)
		{
			return;
		}

		// Quieter from high up, where the wind takes over.
		const float target = glm::smoothstep(3.0f, 19.0f, ocean->Simulation->Settings.WindSpeed);
		storm += (target - storm) * (1.0f - std::exp(-dt * 0.8f));
		const float height = GetCameraSystem() ? std::max(GetCameraSystem()->GetCamera().GetPosition().y, 0.0f) : 0.0f;
		const float near = 1.0f / (1.0f + height * 0.02f);
		sounds.SetLoop(calmLoop, 0.85f * near * std::sqrt(1.0f - storm));
		sounds.SetLoop(stormLoop, 0.95f * near * std::sqrt(storm));
		sounds.SetLoop(windLoop, 0.08f + 0.5f * storm + 0.2f * (1.0f - near), 0.8f + 0.4f * storm);

		const auto* world = GetPhysicsWorld();

		if (!world)
		{
			return;
		}

		auto& registry = GetRegistry();
		std::erase_if(wet,
			[&](entt::entity entity)
			{
				return !registry.valid(entity);
			});

		for (const entt::entity entity : floaters)
		{
			const auto* body = registry.valid(entity) ? registry.try_get<Engine::Rigidbody>(entity) : nullptr;
			const auto* state = body && body->body ? world->GetBuoyancyState(body->body) : nullptr;
			glm::vec3 velocity(0.0f);

			if (!state || !world->GetLinearVelocity(body->body, velocity))
			{
				continue;
			}

			if (state->Submerged < 0.02f)
			{
				wet.erase(entity);
			}
			else if (state->Submerged > 0.1f && wet.insert(entity).second && velocity.y < -1.2f)
			{
				const float force = std::clamp(-velocity.y / 12.0f, 0.0f, 1.0f);
				sounds.PlayAt("splash", registry.get<Engine::Transform>(entity).GetWorldPosition(registry), 0.3f + 0.7f * force,
					1.15f - 0.3f * force);
			}
		}
	}

	void WaterPlayground::Explode(const glm::vec3& position)
	{
		sounds.PlayAt("explosion", position);
		sounds.PlayAt("plume", position);

		if (effects)
		{
			using Style = Engine::VfxDirector::ExplosionStyle;
			Engine::VfxDirector::ExplosionDesc explosion;
			explosion.Position = { position.x, position.y + 1.0f, position.z };
			explosion.Size = 5.0f;
			explosion.Intensity = 1.4f;
			explosion.GroundHeight = position.y;
			explosion.Style = explosions++ % 2 == 0 ? Style::Standard : Style::Fiery;
			effects->SpawnExplosion(explosion);
			Engine::VfxDirector::SplashDesc splash;
			splash.Position = { position.x, position.y, position.z };
			splash.Velocity = { 0.0f, -14.0f, 0.0f };
			splash.Size = 3.0f;
			effects->SpawnSplash(splash);
		}

		auto* world = GetPhysicsWorld();

		if (!world)
		{
			return;
		}

		auto& registry = GetRegistry();
		// From a little below, so things are thrown up.
		const glm::vec3 centre = position - glm::vec3(0.0f, 1.5f, 0.0f);

		for (const entt::entity entity : floaters)
		{
			const auto* body = registry.valid(entity) ? registry.try_get<Engine::Rigidbody>(entity) : nullptr;

			if (!body || !body->body)
			{
				continue;
			}

			const glm::vec3 offset = registry.get<Engine::Transform>(entity).GetWorldPosition(registry) - centre;
			const float distance = glm::length(offset);

			if (distance < BlastRadius && distance > 0.01f)
			{
				const float speed = 20.0f * (1.0f - distance / BlastRadius);
				world->AddForce(body->body, offset / distance * speed, Engine::ForceMode::VelocityChange);
			}
		}
	}

	void WaterPlayground::SpawnFloater(const glm::vec3& position)
	{
		std::uniform_real_distribution<float> unit(-1.0f, 1.0f);
		auto* render = GetRenderServices();
		const bool ball = spawned++ % 2 == 1;
		MeshSpawn spawn;
		spawn.Name = "Floater";
		spawn.Position = position;
		spawn.Scale = glm::vec3(ball ? 1.1f : 1.3f);
		spawn.Rotation = glm::angleAxis(unit(random) * 3.1f, glm::normalize(glm::vec3(unit(random), 1.1f, unit(random))));

		if (render && render->HasRenderer())
		{
			spawn.Mesh = render->Meshes->Get(ball ? Engine::BuiltinMesh::Sphere : Engine::BuiltinMesh::Cube);
			spawn.Material = ball ? Material(*render->Materials, "Buoy", SrgbColor(240, 90, 40), 0.0f, 0.4f)
								  : Material(*render->Materials, "Crate", SrgbColor(220, 190, 120), 0.0f, 0.7f);
		}

		const entt::entity entity = SpawnMesh(*this, spawn);
		// Both float: a bit under half as dense as water.
		Engine::Rigidbody body;
		body.buoyant = true;
		body.collider.type = ball ? Engine::ColliderType::Sphere : Engine::ColliderType::Box;
		body.mass = ball ? 320.0f : 900.0f;
		AddComponent<Engine::Rigidbody>(entity, body);
		floaters.push_back(entity);

		if (floaters.size() > MaxFloaters)
		{
			DestroyEntity(floaters.front());
			floaters.pop_front();
		}
	}

	void WaterPlayground::Update(double dt)
	{
		const bool paused = pause.Update(*this);
		const auto* render = GetRenderServices();

		// The physics world is made after the first Init.
		if (auto* world = GetPhysicsWorld(); world && !fluid)
		{
			Engine::FluidVolumeDesc desc;
			desc.Surface = Engine::MakeOceanFluidSurface(ocean->Simulation, 0.0f);
			fluid = world->AddFluidVolume(std::move(desc));
		}

		const auto* input = GetInputSystem();

		if (input && !paused && !(render && render->Ui && render->Ui->IsCapturingInput()))
		{
			using Swim::Platform::KeyCode;
			float& wind = ocean->Simulation->Settings.WindSpeed;

			if (input->IsKeyTriggered(KeyCode::Num1))
			{
				wind = 4.0f;
			}
			else if (input->IsKeyTriggered(KeyCode::Num2))
			{
				wind = 10.0f;
			}
			else if (input->IsKeyTriggered(KeyCode::Num3))
			{
				wind = 19.0f;
			}

			const bool explode = input->IsMouseButtonTriggered(Swim::Platform::MouseButton::Left);

			if (explode || input->IsKeyTriggered(KeyCode::F))
			{
				if (const auto point = PointUnderMouse(); point && explode)
				{
					Explode(*point);
				}
				else if (point)
				{
					SpawnFloater(*point + glm::vec3(0.0f, 4.0f, 0.0f));
				}
			}
		}

		UpdateSounds(static_cast<float>(dt));

		if (effects)
		{
			const glm::vec3 eye = GetCameraSystem() ? GetCameraSystem()->GetCamera().GetPosition() : glm::vec3(0.0f);
			effects->Update(static_cast<float>(dt), { eye.x, eye.y, eye.z });
		}
	}

	int WaterPlayground::Exit()
	{
		if (auto* world = GetPhysicsWorld(); world && fluid)
		{
			world->RemoveFluidVolume(fluid);
		}

		sounds.Stop();
		pause.Reset();
		fluid = {};
		floaters.clear();
		wet.clear();
		effects.reset();

		if (auto* render = GetRenderServices(); render && render->Renderer && ocean)
		{
			render->Renderer->RemoveFeature(ocean.get());
			render->Renderer->RemoveFeature(pyro.get());
		}

		look.Leave(*this);
		return 0;
	}

} // namespace Game
