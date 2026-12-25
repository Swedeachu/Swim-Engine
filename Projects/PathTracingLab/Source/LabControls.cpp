#include "LabControls.h"

#include "Engine/Components/Light.h"
#include "Engine/Input/InputSystem.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Project/GameModule.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"

#include <array>
#include <cstdio>

namespace PathTracingLab
{

	namespace
	{

		using Swim::Render::LightingTier;
		using Swim::Render::PathTracingDebugView;

		constexpr std::array<std::uint32_t, 4> BounceSteps{ 0, 1, 3, 6 };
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

	int LabControls::Init()
	{
		if (auto* render = scene->GetRenderServices(); render && render->Settings)
		{
			auto& settings = *render->Settings;
			saved = settings;
			settings.Lighting = PathTraced ? LightingTier::PathTraced : LightingTier::Raster;
			settings.PathTracing.MaxBounces = static_cast<std::uint32_t>(Bounces);
			settings.PathTracing.Debug = PathTracingDebugView::None;
			// DLSS ray reconstruction (where available) denoises as it upscales.
			settings.Upscaling = Engine::UpscalingMode::Auto;
		}

		help = std::make_unique<Engine::UiPage>(*scene, "Assets/Ui/Help.swimprefab");
		return 0;
	}

	void LabControls::ShowStatus()
	{
		auto* render = scene->GetRenderServices();

		if (!render || !render->HasRenderer() || !help)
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

		(*help)->SetText("Status", text);
	}

	void LabControls::SwitchLights()
	{
		auto& registry = scene->GetRegistry();
		const entt::entity group = Engine::ResolveEntity(*scene, PointLights);

		for (const auto [entity, light] : registry.view<Engine::Light>().each())
		{
			if (group != entt::null && scene->GetParent(entity) == group)
			{
				light.Enabled = !light.Enabled;
			}
		}
	}

	void LabControls::Update(double dt)
	{
		auto* render = scene->GetRenderServices();

		if (input && render && render->Settings && !(render->Ui && render->Ui->IsCapturingInput()))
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

				for (std::size_t i = 0; i < BounceSteps.size(); ++i)
				{
					if (BounceSteps[i] == pt.MaxBounces)
					{
						next = (i + 1) % BounceSteps.size();
					}
				}

				pt.MaxBounces = BounceSteps[next];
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
				SwitchLights();
			}
		}

		help->Update(static_cast<float>(dt));
		statusTimer += static_cast<float>(dt);

		if (statusTimer > 0.25f)
		{
			statusTimer = 0.0f;
			ShowStatus();
		}
	}

	int LabControls::Exit()
	{
		if (auto* render = scene->GetRenderServices(); render && render->Settings && saved)
		{
			*render->Settings = *saved;
		}

		saved.reset();
		help.reset();
		return 0;
	}

} // namespace PathTracingLab

SWIM_GAME(PathTracingLab)
{
	using PathTracingLab::LabControls;
	types.Behavior<LabControls>("LabControls", { .Category = "Path Tracing Lab", .Tooltip = "Shows the scene path traced, with keys to change how." })
		.Field("PathTraced", &LabControls::PathTraced, { .Tooltip = "How it starts. P switches." })
		.Field("Bounces", &LabControls::Bounces, { .Tooltip = "How often light is followed on. B switches.", .Min = 0.0, .Max = 8.0 })
		.Field("PointLights", &LabControls::PointLights, { .Tooltip = "The lights under this entity are switched with L." });
}
