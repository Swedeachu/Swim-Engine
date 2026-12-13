#include "Engine/EngineConfig.h"
#include "Engine/Logging/Log.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Scene/SceneSystem.h"
#include "Engine/SwimEngine.h"
#include "Game/Game.h"
#include "Tests/Framework/Test.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// The demo games rendered headless at 1280 x 720 with their own looks: each scene's GPU passes,
// render CPU and tick are averaged over a stretch of frames and a grab is taken, so a renderer
// change can be checked for speed and for the same picture. Grabs go to SWIM_DEMO_GRAB_DIR (or
// the temp folder) as <scene>.ppm.
namespace
{

	struct ShaderDirectoryOverride
	{
		ShaderDirectoryOverride() { _putenv_s("SWIM_SHADER_DIR", SWIM_RUNTIME_SHADER_DIR); }

		~ShaderDirectoryOverride() { _putenv_s("SWIM_SHADER_DIR", ""); }
	};

	std::filesystem::path GrabFolder()
	{
		if (const char* folder = std::getenv("SWIM_DEMO_GRAB_DIR"); folder && *folder)
		{
			return folder;
		}

		return std::filesystem::temp_directory_path() / "SwimDemoGrabs";
	}

	// Starts at startup, waits (up to 600 frames) until scene is active, then measures.
	void MeasureDemo(Engine::GraphicsBackend backend, const char* startup, const char* scene, const char* grab)
	{
		const ShaderDirectoryOverride shaders;
		Engine::EngineConfig config;
		config.Graphics = backend;
		config.Present = Engine::PresentMode::Headless;
		config.Render = true;
		// SWIM_DEMO_VALIDATION=1: core and synchronization validation over the demos (slow; the
		// timings are then meaningless, the error count is what matters).
		config.Validation = std::getenv("SWIM_DEMO_VALIDATION") != nullptr;
		config.SyncValidation = config.Validation;
		config.Audio = Engine::AudioOutput::Off;
		config.PlatformInput = false;
		config.UserConfigFile.clear();
		config.FixedFrameDelta = 1.0 / 60.0;
		config.Window.Width = 1280;
		config.Window.Height = 720;
		auto engine = std::make_unique<Engine::SwimEngine>(config);
		Game::Register(*engine->GetSceneSystem());
		engine->GetSceneSystem()->SetStartupScene(startup);
		SWIM_REQUIRE(engine->Start() == 0);

		// SWIM_DEMO_COMMANDS: config lines separated by ';' (A/B toggles such as render_sky_after_opaque 0).
		if (const char* lines = std::getenv("SWIM_DEMO_COMMANDS"); lines && *lines)
		{
			std::string_view rest(lines);

			while (!rest.empty())
			{
				const auto end = rest.find(';');
				engine->GetCommandRegistry()->ExecuteConfigLine(rest.substr(0, end));
				rest = end == std::string_view::npos ? std::string_view{} : rest.substr(end + 1);
			}
		}

		for (int i = 0; i < 600 && engine->GetSceneSystem()->GetActiveSceneName() != scene; ++i)
		{
			SWIM_REQUIRE(engine->Tick());
		}

		SWIM_REQUIRE(engine->GetSceneSystem()->GetActiveSceneName() == std::string(scene));

		for (int i = 0; i < 180; ++i)
		{
			SWIM_REQUIRE(engine->Tick());
		}

		// SWIM_DEMO_DEBUG=2: the measured frames log at debug level 2 (why graphs compile again).
		const char* debugLevel = std::getenv("SWIM_DEMO_DEBUG");
		const int previousDebug = Engine::Logging::GetDebugLevel();

		if (debugLevel && *debugLevel)
		{
			Engine::Logging::SetDebugLevel(std::atoi(debugLevel));
		}

		auto& renderer = *engine->GetRenderer();
		const int frames = 180;
		int reusedGraphs = 0;
		std::uint64_t asyncPasses = 0, asyncRuns = 0, asyncOverlapped = 0;
		std::map<std::string, double> passes;
		std::map<std::string, int> passCounts;
		std::map<std::string, double> phases;
		double tick = 0.0, cpu = 0.0, gpu = 0.0, worst = 0.0;
		// SWIM_DEMO_ASYNC_AB=1: async compute on and off in alternating blocks of 10 frames (the
		// first 2 of each block settle), so a busy machine loads both alike.
		const bool asyncAb = std::getenv("SWIM_DEMO_ASYNC_AB") != nullptr;
		std::array<double, 2> abTick{};
		std::array<int, 2> abFrames{};

		for (int i = 0; i < frames; ++i)
		{
			const int abMode = (i / 10) % 2; // 0: on, 1: off.

			if (asyncAb)
			{
				_putenv_s("SWIM_ASYNC_COMPUTE", abMode ? "off" : "");
			}

			const auto start = std::chrono::steady_clock::now();
			SWIM_REQUIRE(engine->Tick());
			const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
			tick += ms;
			worst = std::max(worst, ms);

			if (asyncAb && i % 10 >= 2)
			{
				abTick[std::size_t(abMode)] += ms;
				++abFrames[std::size_t(abMode)];
			}
			const auto& stats = renderer.GetStats();
			cpu += stats.CpuMilliseconds;
			reusedGraphs += stats.GraphCompileReused ? 1 : 0;
			asyncPasses += stats.AsyncPasses;
			asyncRuns += stats.AsyncRuns;
			asyncOverlapped += stats.AsyncOverlapped;
			gpu += stats.GpuMilliseconds;

			for (const auto& pass : stats.GpuPasses)
			{
				passes[pass.Name] += pass.Milliseconds;
				++passCounts[pass.Name];
			}

			for (const auto& phase : stats.CpuPhases)
			{
				phases[phase.Name] += phase.Milliseconds;
			}

			for (const auto& phase : stats.RecordPhases)
			{
				phases["record: " + phase.Name] += phase.Milliseconds;
			}

			for (const auto& pass : stats.RecordPasses)
			{
				phases["pass: " + pass.Name] += pass.Milliseconds;
			}

			for (const auto& phase : stats.FeaturePhases)
			{
				phases["feature: " + phase.Name] += phase.Milliseconds;
			}
		}

		Engine::Logging::SetDebugLevel(previousDebug);
		std::error_code ignored;
		std::filesystem::create_directories(GrabFolder(), ignored);
		const auto path = GrabFolder() / (std::string(grab) + (backend == Engine::GraphicsBackend::Vulkan ? "-vulkan" : "-d3d12") + ".ppm");
		SWIM_REQUIRE(engine->RequestCapture(path));

		for (int i = 0; i < 3; ++i)
		{
			SWIM_REQUIRE(engine->Tick());
		}

		const auto& stats = renderer.GetStats();
		std::printf("[demo cost] %s: tick %.3f ms (worst %.3f), render CPU %.3f ms, GPU %.3f ms, MSAA %u, %u passes, %u barriers at %u points, grab %s\n",
			scene, tick / frames, worst, cpu / frames, gpu / frames, stats.MsaaSamples, stats.Passes, stats.Barriers, stats.BarrierPoints,
			path.string().c_str());
		std::printf("    scene: %u objects, %u resident meshes, %.1f MB vertices, %.2f M indices\n", stats.RenderObjects,
			stats.ResidentMeshes, double(stats.GeometryVertexBytes) / (1024.0 * 1024.0), double(stats.GeometryIndexBytes) / 4.0e6);
		// Every feature pipeline has landed by now: none may stay pending (their draws would never show).
		SWIM_CHECK_EQUAL(stats.PendingFeaturePipelines, 0u);
		std::vector<std::pair<double, std::string>> sorted;

		for (const auto& [name, total] : passes)
		{
			sorted.emplace_back(total / frames, name);
		}

		std::sort(sorted.rbegin(), sorted.rend());

		for (std::size_t i = 0; i < sorted.size() && i < (std::getenv("SWIM_DEMO_CPU_PHASES") ? 30u : 12u); ++i)
		{
			std::printf("    %8.3f  %s (x%.1f)\n", sorted[i].first, sorted[i].second.c_str(), double(passCounts[sorted[i].second]) / frames);
		}

		// SWIM_DEMO_CPU_PHASES=1: the renderer's CPU phases too, largest first.
		if (const char* cpuPhases = std::getenv("SWIM_DEMO_CPU_PHASES"); cpuPhases && *cpuPhases == '1')
		{
			std::printf("    graph compiles reused %d of %d frames\n", reusedGraphs, frames);
			if (asyncAb)
			{
				std::printf("    async A/B: on %.3f ms, off %.3f ms per tick\n", abTick[0] / std::max(abFrames[0], 1),
					abTick[1] / std::max(abFrames[1], 1));
				_putenv_s("SWIM_ASYNC_COMPUTE", "");
			}

			std::printf("    async compute: %.1f passes in %.1f runs beside %.1f graphics passes per frame\n", double(asyncPasses) / frames,
				double(asyncRuns) / frames, double(asyncOverlapped) / frames);
			std::vector<std::pair<double, std::string>> cpuSorted;

			for (const auto& [name, total] : phases)
			{
				cpuSorted.emplace_back(total / frames, name);
			}

			std::sort(cpuSorted.rbegin(), cpuSorted.rend());

			for (std::size_t i = 0; i < cpuSorted.size() && i < 40; ++i)
			{
				std::printf("    cpu %8.3f  %s\n", cpuSorted[i].first, cpuSorted[i].second.c_str());
			}
		}
	}

	void RunDemos(Engine::GraphicsBackend backend)
	{
		MeasureDemo(backend, "RacingLoading", "RacingRace", "racing");
		MeasureDemo(backend, "PortalLab", "PortalLab", "portal-lab");
		MeasureDemo(backend, "ManCat", "ManCat", "mancat");
		MeasureDemo(backend, "Sandbox", "Sandbox", "sandbox");
	}

	struct RegisterDemoCost
	{
		RegisterDemoCost()
		{
			// Benchmarks, minutes long: only with SWIM_RUN_FRAME_COST=1.
			const char* enabled = std::getenv("SWIM_RUN_FRAME_COST");

			if (!enabled || std::string_view(enabled) != "1")
			{
				return;
			}

			Swim::Testing::TestRegistry::Get().Add({ "RHI.Vulkan.Smoke", "DemoGamesFrameCostAndGrabs", SWIM_TEST_LOCATION,
				+[]
				{
					RunDemos(Engine::GraphicsBackend::Vulkan);
				} });
			Swim::Testing::TestRegistry::Get().Add({ "RHI.D3D12.Smoke", "DemoGamesFrameCostAndGrabs", SWIM_TEST_LOCATION,
				+[]
				{
					RunDemos(Engine::GraphicsBackend::D3D12);
				} });
		}
	};

	const RegisterDemoCost registerDemoCost;

} // namespace
