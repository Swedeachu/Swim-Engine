#include "Game/Scenes/PathTracingLab.h"

#include "Engine/Components/Light.h"
#include "Engine/Components/Transform.h"
#include "Engine/Components/UiCanvas.h"
#include "Engine/Input/InputSystem.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Camera/FlyCameraController.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/UI/UiWidgets.h"
#include "Game/Behaviors/Motion.h"
#include "Game/DemoMenu.h"
#include "Game/SandboxContent.h"

#include <array>
#include <cstdio>

namespace Game
{

	namespace
	{

		using Swim::Render::LightingTier;
		using Swim::Render::PathTracingDebugView;

		constexpr std::array<std::uint32_t, 4> Bounces{ 0, 1, 3, 6 };
		constexpr std::array<Engine::UpscalingMode, 4> Upscales{ Engine::UpscalingMode::Auto, Engine::UpscalingMode::Native,
			Engine::UpscalingMode::Performance, Engine::UpscalingMode::Off };

		const char* UpscaleName(Engine::UpscalingMode mode)
		{
			switch (mode)
			{
			case Engine::UpscalingMode::Auto:
				return "auto";
			case Engine::UpscalingMode::Native:
				return "native";
			case Engine::UpscalingMode::Quality:
				return "quality";
			case Engine::UpscalingMode::Balanced:
				return "balanced";
			case Engine::UpscalingMode::Performance:
				return "performance";
			case Engine::UpscalingMode::UltraPerformance:
				return "ultra performance";
			default:
				return "off";
			}
		}

		const char* DebugName(PathTracingDebugView view)
		{
			switch (view)
			{
			case PathTracingDebugView::Albedo:
				return "albedo";
			case PathTracingDebugView::Normal:
				return "normal";
			case PathTracingDebugView::Coverage:
				return "coverage";
			case PathTracingDebugView::Direct:
				return "direct light";
			case PathTracingDebugView::Indirect:
				return "indirect light";
			case PathTracingDebugView::HistoryLength:
				return "history length";
			default:
				return "final";
			}
		}

	} // namespace

	int PathTracingLab::Init()
	{
		const bool first = look.Enter(*this);
		auto* render = GetRenderServices();
		auto* cameras = GetCameraSystem();

		if (render && render->Settings)
		{
			if (!saved)
			{
				saved = *render->Settings;
			}

			auto& settings = *render->Settings;
			settings.Lighting = LightingTier::PathTraced;
			settings.PathTracing.Debug = PathTracingDebugView::None;
			// DLSS ray reconstruction (where available) denoises as it upscales.
			settings.Upscaling = Engine::UpscalingMode::Auto;
			settings.Ambient = { 0.0f, 0.0f, 0.0f };
			settings.MinimumLight = 0.0f;
		}

		if (first && cameras)
		{
			cameras->GetCamera().LookAt({ 0.0f, 3.2f, 11.5f }, { 0.0f, 2.2f, 0.0f });
			cameras->RequestCameraCut();
		}

		const entt::entity sun = CreateEntity("Sun");
		AddComponent<Engine::Transform>(sun,
			Engine::Transform({ 0.0f, 20.0f, 0.0f }, glm::vec3(1.0f), glm::quat(glm::radians(glm::vec3(-72.0f, 20.0f, 0.0f)))));
		Engine::Light light;
		light.Kind = Engine::LightKind::Directional;
		light.Color = { 1.0f, 0.93f, 0.82f };
		light.Intensity = 10.0f;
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

		BuildRoom();
		BuildHelp();
		BuildPauseMenu(pause, *this, "Path Tracing Lab");
		return 0;
	}

	void PathTracingLab::BuildRoom()
	{
		auto* render = GetRenderServices();

		if (!render || !render->HasRenderer())
		{
			return;
		}

		auto& materials = *render->Materials;
		const auto cube = render->Meshes->Get(Engine::BuiltinMesh::Cube);
		const auto sphere = render->Meshes->Get(Engine::BuiltinMesh::Sphere);
		const auto torus = render->Meshes->Get(Engine::BuiltinMesh::Torus);
		const auto flags = Swim::Render::RenderObjectFlags::Default;
		const auto mat = [&](const std::string& name, const glm::vec3& color, float metallic, float roughness, const glm::vec3& emissive = {},
							 Engine::MaterialBlend blend = Engine::MaterialBlend::Opaque, float alpha = 1.0f)
		{
			return Material(materials, name, color, metallic, roughness, emissive, blend, alpha);
		};
		const auto box = [&](const std::string& name, std::uint32_t material, const glm::vec3& center, const glm::vec3& size,
							 const glm::quat& rotation = glm::quat(1, 0, 0, 0))
		{
			return SpawnMesh(*this, { name, cube, material, center, size, rotation, flags, {} });
		};

		// The room: 10 m wide, 6 m tall, 10 m deep, open to the camera, a skylight in the ceiling.
		const auto white = mat("PT lab white", SrgbColor(225, 225, 220), 0.0f, 0.85f);
		const auto red = mat("PT lab red", SrgbColor(200, 30, 28), 0.0f, 0.8f);
		const auto green = mat("PT lab green", SrgbColor(40, 170, 60), 0.0f, 0.8f);
		const auto floor = mat("PT lab floor", SrgbColor(150, 150, 155), 0.0f, 0.35f);
		box("PT lab floor", floor, { 0.0f, -0.1f, 0.0f }, { 14.0f, 0.2f, 14.0f });
		box("PT lab back wall", white, { 0.0f, 3.0f, -5.1f }, { 10.4f, 6.2f, 0.2f });
		box("PT lab left wall", red, { -5.1f, 3.0f, 0.0f }, { 0.2f, 6.2f, 10.4f });
		box("PT lab right wall", green, { 5.1f, 3.0f, 0.0f }, { 0.2f, 6.2f, 10.4f });
		// The ceiling in four pieces around a 3 x 3 m skylight.
		box("PT lab ceiling front", white, { 0.0f, 6.1f, 3.25f }, { 10.4f, 0.2f, 3.9f });
		box("PT lab ceiling back", white, { 0.0f, 6.1f, -3.25f }, { 10.4f, 0.2f, 3.9f });
		box("PT lab ceiling left", white, { -3.35f, 6.1f, 0.0f }, { 3.7f, 0.2f, 2.6f });
		box("PT lab ceiling right", white, { 3.35f, 6.1f, 0.0f }, { 3.7f, 0.2f, 2.6f });

		// Metal and plastic from mirror to rough, front row and back row.
		const glm::vec3 gold = SrgbColor(255, 200, 120);
		const glm::vec3 blue = SrgbColor(40, 90, 220);

		for (int i = 0; i < 5; ++i)
		{
			const float roughness = 0.02f + 0.245f * static_cast<float>(i);
			const float x = -3.2f + 1.6f * static_cast<float>(i);
			char name[64];
			std::snprintf(name, sizeof(name), "PT lab metal %d", i);
			SpawnMesh(*this, { name, sphere, mat(name, gold, 1.0f, roughness), { x, 0.6f, 1.6f }, glm::vec3(1.2f),
								 glm::quat(1, 0, 0, 0), flags, {} });
			std::snprintf(name, sizeof(name), "PT lab plastic %d", i);
			SpawnMesh(*this, { name, sphere, mat(name, blue, 0.0f, roughness), { x, 0.6f, -0.4f }, glm::vec3(1.2f),
								 glm::quat(1, 0, 0, 0), flags, {} });
		}

		// A tall mirror block, a spinning torus and glass.
		box("PT lab mirror", mat("PT lab chrome", SrgbColor(245, 245, 245), 1.0f, 0.02f), { -2.6f, 1.6f, -3.6f }, { 1.6f, 3.2f, 0.8f },
			glm::angleAxis(0.35f, glm::vec3(0, 1, 0)));
		const auto spinner = SpawnMesh(*this, { "PT lab torus", torus, mat("PT lab copper", SrgbColor(240, 140, 90), 1.0f, 0.25f),
												  { 2.4f, 2.2f, -2.8f }, glm::vec3(1.6f), glm::quat(1, 0, 0, 0), flags, {} });
		EmplaceBehavior<Spin>(spinner, glm::vec3(0.3f, 1.0f, 0.2f), 35.0f);
		SpawnMesh(*this, { "PT lab glass", sphere,
							 mat("PT lab glass", SrgbColor(220, 240, 255), 0.0f, 0.05f, {}, Engine::MaterialBlend::Transparent, 0.25f),
							 { 0.0f, 1.0f, 3.4f }, glm::vec3(1.0f), glm::quat(1, 0, 0, 0), flags, {} });

		// An emissive panel on the back wall: it lights the room only through the traced bounces.
		box("PT lab light panel", mat("PT lab emitter", SrgbColor(255, 240, 220), 0.0f, 1.0f, glm::vec3(12.0f, 10.5f, 8.5f)),
			{ 1.2f, 3.6f, -4.98f }, { 2.2f, 0.6f, 0.05f });

		// Coloured point lights along the floor (many-light sampling).
		const std::array<glm::vec3, 6> colors{ SrgbColor(255, 80, 40), SrgbColor(80, 255, 120), SrgbColor(60, 120, 255),
			SrgbColor(255, 220, 60), SrgbColor(255, 60, 200), SrgbColor(60, 240, 255) };

		for (std::size_t i = 0; i < colors.size(); ++i)
		{
			const entt::entity e = CreateEntity("PT lab point light");
			const float x = -4.2f + 1.68f * static_cast<float>(i);
			AddComponent<Engine::Transform>(e, Engine::Transform({ x, 0.35f, -4.4f }, glm::vec3(1.0f)));
			Engine::Light point;
			point.Kind = Engine::LightKind::Point;
			point.Color = colors[i];
			point.Intensity = 6.0f;
			point.Range = 7.0f;
			AddComponent<Engine::Light>(e, point);
			pointLights.push_back(e);
		}
	}

	void PathTracingLab::BuildHelp()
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
		CreateLabel(*document, root, render->Ui->GetBoldFonts(), "Path Tracing Lab", 22.0f);

		for (const char* line : { "P: raster / path traced", "B: bounces (0 / 1 / 3 / 6)", "V: debug view", "D: DLSS (auto / native / performance / off)", "R: reference accumulation",
				 "L: point lights", "Right mouse + WASD: fly", "Escape: pause" })
		{
			CreateLabel(*document, root, render->Ui->GetFonts(), line, 16.0f);
		}

		statusLabel = CreateLabel(*document, root, render->Ui->GetFonts(), "", 16.0f);
		statusDocument = document;
		Engine::UiCanvas canvas;
		canvas.Document = document;
		canvas.Interactive = false;
		statusEntity = CreateEntity("Help");
		AddComponent<Engine::UiCanvas>(statusEntity, canvas);
	}

	void PathTracingLab::ShowStatus()
	{
		auto* render = GetRenderServices();

		if (!render || !render->HasRenderer() || !statusDocument || !render->Ui)
		{
			return;
		}

		const auto& settings = *render->Settings;
		const auto& stats = render->Renderer->GetStats();
		char text[256];

		if (settings.Lighting != LightingTier::PathTraced)
		{
			std::snprintf(text, sizeof(text), "Raster (%.1f ms)", stats.GpuMilliseconds);
		}
		else if (!stats.PathTraced)
		{
			std::snprintf(text, sizeof(text), "Path tracing unavailable: %s",
				stats.PathTracingError.empty() ? "waiting for the scene" : stats.PathTracingError.c_str());
		}
		else
		{
			std::snprintf(text, sizeof(text), "Path traced, %u bounces, %s%s, %s (DLSS %s) - %u instances, %.1f MB BLAS - %.1f ms",
				settings.PathTracing.MaxBounces, DebugName(settings.PathTracing.Debug), settings.PathTracing.ReferenceMode ? ", reference" : "",
				stats.PathTracingDenoised ? "ray reconstruction" : "accumulated", UpscaleName(settings.Upscaling), stats.RtInstances,
				static_cast<double>(stats.RtBlasBytes) / (1024.0 * 1024.0), stats.GpuMilliseconds);
		}

		if (lastStatus != text)
		{
			lastStatus = text;
			statusDocument->SetText(statusLabel, render->Ui->GetFonts(), lastStatus, 16.0f);
		}
	}

	void PathTracingLab::Update(double dt)
	{
		Engine::Scene::Update(dt);
		const bool paused = pause.Update(*this);
		auto* render = GetRenderServices();
		const auto* input = GetInputSystem();

		if (input && render && render->Settings && !paused && !(render->Ui && render->Ui->IsCapturingInput()))
		{
			using Swim::Platform::KeyCode;
			auto& settings = *render->Settings;
			auto& pt = settings.PathTracing;

			if (input->IsKeyTriggered(KeyCode::P))
			{
				settings.Lighting = settings.Lighting == LightingTier::PathTraced ? LightingTier::Raster : LightingTier::PathTraced;
			}

			if (input->IsKeyTriggered(KeyCode::B))
			{
				std::size_t next = 0;

				for (std::size_t i = 0; i < Bounces.size(); ++i)
				{
					if (Bounces[i] == pt.MaxBounces)
					{
						next = (i + 1) % Bounces.size();
					}
				}

				pt.MaxBounces = Bounces[next];
			}

			if (input->IsKeyTriggered(KeyCode::V))
			{
				pt.Debug = static_cast<PathTracingDebugView>((static_cast<int>(pt.Debug) + 1) % 7);
			}

			if (input->IsKeyTriggered(KeyCode::D))
			{
				std::size_t next = 0;

				for (std::size_t i = 0; i < Upscales.size(); ++i)
				{
					if (Upscales[i] == settings.Upscaling)
					{
						next = (i + 1) % Upscales.size();
					}
				}

				settings.Upscaling = Upscales[next];
			}

			if (input->IsKeyTriggered(KeyCode::R))
			{
				pt.ReferenceMode = !pt.ReferenceMode;
			}

			if (input->IsKeyTriggered(KeyCode::L))
			{
				for (const auto e : pointLights)
				{
					if (auto* point = GetRegistry().try_get<Engine::Light>(e))
					{
						point->Enabled = !point->Enabled;
					}
				}
			}
		}

		statusTimer += static_cast<float>(dt);

		if (statusTimer > 0.25f)
		{
			statusTimer = 0.0f;
			ShowStatus();
		}
	}

	int PathTracingLab::Exit()
	{
		pause.Reset();
		pointLights.clear();
		statusDocument.reset();
		lastStatus.clear();

		if (auto* render = GetRenderServices(); render && render->Settings && saved)
		{
			*render->Settings = *saved;
		}

		saved.reset();
		look.Leave(*this);
		return 0;
	}

} // namespace Game
