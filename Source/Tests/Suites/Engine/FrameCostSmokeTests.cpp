#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/VulkanRhiBackend.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/EngineConfig.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/Scene/SceneSystem.h"
#include "Engine/SwimEngine.h"
#include "Tests/Framework/Test.h"

#include <algorithm>
#include <optional>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// The fixed cost of a frame: a trivial scene (one cube) rendered headless at 1920 x 1080 with
// minimal settings, then with the defaults, reporting the engine tick, the renderer's CPU
// phases and every GPU pass, averaged over the measured frames. A pass that runs with its
// feature off, or costs more than about 0.1 ms with nothing to do, is a bug.
namespace
{

	class TrivialScene : public Engine::Scene
	{

	  public:
		using Scene::Scene;
	};

	struct ShaderDirectoryOverride
	{
		ShaderDirectoryOverride() { _putenv_s("SWIM_SHADER_DIR", SWIM_RUNTIME_SHADER_DIR); }

		~ShaderDirectoryOverride() { _putenv_s("SWIM_SHADER_DIR", ""); }
	};

	// Everything optional off: no sky, environment, shadows, local lights, screen-space
	// effects, bloom, automatic exposure, anti-aliasing, sharpening or reflections.
	void Minimal(Engine::RenderSettings& settings)
	{
		settings.Environment = false;
		settings.SkyBackground = false;
		settings.Shadows = false;
		settings.LocalLights = false;
		settings.Occlusion = false;
		settings.TemporalAntiAliasing = false;
		settings.AntiAliasing = Engine::AntiAliasingMode::Off;
		settings.MsaaSamples = 1;
		settings.Sharpening = 0.0f;
		settings.CinematicEffects = false;
		settings.ReflectionProbes.Enabled = false;
		settings.PlanarReflections.Enabled = false;
		settings.ScreenSpace.AmbientOcclusion.Enabled = false;
		settings.ScreenSpace.Fog.Enabled = false;
		settings.ScreenSpace.Reflections.Enabled = false;
		settings.Post.Bloom.Enabled = false;
		settings.Post.Exposure.Mode = Swim::Render::ExposureMode::Manual;
	}

	struct Averages
	{
		std::map<std::string, double> Values;
		std::vector<std::string> Order;

		void Add(const std::string& name, double value)
		{
			if (!Values.contains(name))
			{
				Order.push_back(name);
			}

			Values[name] += value;
		}

		void Print(const char* title, int frames) const
		{
			double total = 0.0;

			for (const auto& name : Order)
			{
				total += Values.at(name) / frames;
			}

			std::printf("  %s (%.3f ms in all)\n", title, total);

			for (const auto& name : Order)
			{
				std::printf("    %8.3f  %s\n", Values.at(name) / frames, name.c_str());
			}
		}
	};

	struct Grab
	{
		std::uint32_t Width = 0;
		std::uint32_t Height = 0;
		std::vector<std::uint8_t> Rgb;
	};

	Grab ReadPpm(const std::filesystem::path& path)
	{
		std::ifstream file(path, std::ios::binary);
		std::string magic;
		std::uint32_t maximum = 0;
		Grab grab;
		file >> magic >> grab.Width >> grab.Height >> maximum;
		file.get();
		grab.Rgb.resize(std::size_t(grab.Width) * grab.Height * 3);
		file.read(reinterpret_cast<char*>(grab.Rgb.data()), std::streamsize(grab.Rgb.size()));
		return magic == "P6" && file ? grab : Grab{};
	}

	// Pixels of the frame strictly between the background (black) and the cube's flat colour:
	// along the cube's diagonal silhouette, an anti-aliased frame has many, an aliased one none.
	std::size_t EdgeBlendPixels(const Grab& grab)
	{
		int flat = 0; // The cube's colour: the brightest green in the frame.

		for (std::size_t i = 1; i < grab.Rgb.size(); i += 3)
		{
			flat = std::max<int>(flat, grab.Rgb[i]);
		}

		std::size_t blended = 0;

		for (std::size_t i = 1; i < grab.Rgb.size(); i += 3)
		{
			const int g = grab.Rgb[i];

			if (g > flat / 8 && g < flat - flat / 8)
			{
				++blended;
			}
		}

		std::printf("[edge] cube colour %d of %ux%u\n", flat, grab.Width, grab.Height);
		return blended;
	}

	void Measure(Engine::GraphicsBackend backend, const char* label, const std::function<void(Engine::RenderSettings&)>& configure,
		const std::filesystem::path& grab = {}, bool edgeScene = false, float cameraDistance = 5.0f,
		const std::function<bool(Engine::RenderSettings&, int)>& perFrame = {}, const Engine::RenderSettings* prewarm = nullptr)
	{
		const ShaderDirectoryOverride shaders;
		Engine::EngineConfig config;
		config.Graphics = backend;
		config.Present = Engine::PresentMode::Headless;
		config.Render = true;
		config.Validation = false;
		config.Audio = Engine::AudioOutput::Off;
		config.PlatformInput = false;
		config.UserConfigFile.clear();
		config.Window.Width = 1920;
		config.Window.Height = 1080;
		auto engine = std::make_unique<Engine::SwimEngine>(config);
		engine->GetSceneSystem()->RegisterSceneType<TrivialScene>("Trivial");
		engine->GetSceneSystem()->SetStartupScene("Trivial");
		SWIM_REQUIRE(engine->Start() == 0);
		auto& scene = *engine->GetSceneSystem()->GetActiveScene();
		const Engine::RenderServices& render = *scene.GetRenderServices();
		SWIM_REQUIRE(render.HasRenderer());
		auto& renderer = *engine->GetRenderer();
		configure(renderer.GetSettings());

		if (backend == Engine::GraphicsBackend::Vulkan && perFrame)
		{
			std::printf("[queue priority] Vulkan graphics queue: %s\n", Swim::RhiVulkan::GetGrantedQueuePriority().c_str());
		}
		engine->GetCameraSystem()->GetCamera().SetPosition({ 0.0f, 0.0f, cameraDistance });

		Engine::MaterialDesc material;
		material.Name = "Frame cost grey";

		if (edgeScene)
		{
			// Flat and unlit-looking: a black base colour with a constant emission, so every
			// covered pixel has the same colour and only coverage makes in-between values.
			material.BaseColor = { 0, 0, 0, 1 };
			material.Emissive = { 1.0f, 1.0f, 1.0f };
		}

		const std::uint32_t set = render.Materials->Create(material);
		const auto mesh = render.Meshes->Register("Probe/frame cost", Engine::ProceduralMeshes::MakeBox());
		const entt::entity cube = scene.CreateEntity();
		// The edge scene turns the cube 30 degrees about the view axis: diagonal silhouettes.
		const glm::quat rotation = edgeScene ? glm::quat(0.9659258f, 0.0f, 0.0f, 0.2588190f) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		scene.AddComponent(cube, Engine::Transform(glm::vec3(0.0f), glm::vec3(1.0f), rotation));
		Engine::MeshRenderer meshRenderer;
		meshRenderer.Parts.push_back({ mesh, set });
		scene.AddComponent(cube, meshRenderer);

		for (int i = 0; i < 120; ++i)
		{
			SWIM_REQUIRE(engine->Tick());
		}

		if (prewarm)
		{
			const auto start = std::chrono::steady_clock::now();
			const auto created = renderer.Prewarm(*prewarm);
			SWIM_REQUIRE(created.has_value());
			std::printf("[switch] prewarm: %zu transients created ahead in %.2f ms\n", *created,
				std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());

			for (int i = 0; i < 8; ++i)
			{
				SWIM_REQUIRE(engine->Tick());
			}
		}

		const int frames = 240;
		Averages cpu, gpu, recordPhases, recordPasses;
		double tick = 0.0, renderCpu = 0.0, gpuTotal = 0.0;
		// With perFrame (it returns true on frames where it changed the settings): the tick of
		// each switching frame and the frame after it, against the steady frames.
		std::vector<double> steadyTicks, switchTicks;
		std::vector<std::uint32_t> passCounts;
		bool switched = false;
		double worstSwitch = 0.0;
		std::string firstPhases, worstPhases;

		for (int i = 0; i < frames; ++i)
		{
			const bool switching = perFrame && perFrame(renderer.GetSettings(), i);
			const auto start = std::chrono::steady_clock::now();
			SWIM_REQUIRE(engine->Tick());
			const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
			tick += ms;
			(switching || switched ? switchTicks : steadyTicks).push_back(ms);

			// The CPU phases of the first switch and of the worst later one: where a switch spends.
			if (perFrame && (switching || switched) && (switchTicks.size() == 1 || (switchTicks.size() > 2 && ms >= worstSwitch)))
			{
				if (switchTicks.size() > 2)
				{
					worstSwitch = ms;
				}

				std::string phases;
				char line[160];

				for (const auto* list : { &renderer.GetStats().CpuPhases, &renderer.GetStats().RecordPhases })
				{
					for (const auto& phase : *list)
					{
						if (phase.Milliseconds >= 0.25)
						{
							std::snprintf(line, sizeof(line), " %s %.2f;", phase.Name.c_str(), phase.Milliseconds);
							phases += line;
						}
					}
				}

				(switchTicks.size() == 1 ? firstPhases : worstPhases) = phases;
			}
			switched = switching;
			passCounts.push_back(renderer.GetStats().Passes);
			const auto& stats = renderer.GetStats();
			renderCpu += stats.CpuMilliseconds;
			gpuTotal += stats.GpuMilliseconds;

			for (const auto& phase : stats.CpuPhases)
			{
				cpu.Add(phase.Name, phase.Milliseconds);
			}

			for (const auto& pass : stats.GpuPasses)
			{
				gpu.Add(pass.Name, pass.Milliseconds);
			}

			for (const auto& phase : stats.RecordPhases)
			{
				recordPhases.Add(phase.Name, phase.Milliseconds);
			}

			for (const auto& pass : stats.RecordPasses)
			{
				recordPasses.Add(pass.Name, pass.Milliseconds);
			}
		}

		const auto& stats = renderer.GetStats();
		std::printf("[frame cost] %s, %s, %ux%u, MSAA %u, %u forward targets: tick %.3f ms, render CPU %.3f ms, GPU %.3f ms, %u passes\n", label,
			backend == Engine::GraphicsBackend::Vulkan ? "Vulkan" : "D3D12", stats.Width, stats.Height, stats.MsaaSamples, stats.ForwardTargets, tick / frames,
			renderCpu / frames, gpuTotal / frames, stats.Passes);
		if (perFrame && !switchTicks.empty() && !steadyTicks.empty())
		{
			std::sort(steadyTicks.begin(), steadyTicks.end());
			const auto [fewest, most] = std::minmax_element(passCounts.begin(), passCounts.end());
			std::printf("[switch] %s: steady tick median %.3f ms, p99 %.3f ms; switching frames (and the one after): first %.3f ms, worst later %.3f ms; passes %u .. %u\n",
				label, steadyTicks[steadyTicks.size() / 2], steadyTicks[steadyTicks.size() * 99 / 100], switchTicks.front(),
				switchTicks.size() > 2 ? *std::max_element(switchTicks.begin() + 2, switchTicks.end()) : 0.0, *fewest, *most);
			std::printf("[switch]   first switch phases (>= 0.25 ms):%s\n[switch]   worst later switch phases:%s\n", firstPhases.c_str(), worstPhases.c_str());
		}

		cpu.Print("Render CPU phases", frames);
		gpu.Print("GPU passes", frames);
		recordPhases.Print("Record and submit steps", frames);
		recordPasses.Print("Pass callbacks (CPU)", frames);
		SWIM_CHECK(stats.GpuTimingsAvailable);

		if (!grab.empty())
		{
			std::filesystem::remove(grab);
			SWIM_REQUIRE(engine->RequestCapture(grab));

			for (int i = 0; i < 16 && !std::filesystem::exists(grab); ++i)
			{
				SWIM_REQUIRE(engine->Tick());
			}

			SWIM_REQUIRE(std::filesystem::exists(grab));
		}
	}

	std::filesystem::path GrabPath(Engine::GraphicsBackend backend, const char* name)
	{
		const char* folder = std::getenv("SWIM_DEMO_GRAB_DIR");
		const auto directory = folder && *folder ? std::filesystem::path(folder) : std::filesystem::temp_directory_path() / "SwimDemoGrabs";
		std::filesystem::create_directories(directory);
		return directory / (std::string(name) + (backend == Engine::GraphicsBackend::Vulkan ? "-vulkan" : "-d3d12") + ".ppm");
	}

	// MSAA reaches the final frame: the same flat cube with one sample has (almost) no pixels
	// between its colour and the background, and with 4x MSAA a blended band along every edge.
	// Sharpening (the default 0.25) runs in both, so this also shows it does not undo the blend.
	void RunEdgeTest(Engine::GraphicsBackend backend)
	{
		const auto edgeSettings = [](std::uint32_t samples, Engine::AntiAliasingMode mode)
		{
			return [samples, mode](Engine::RenderSettings& settings)
			{
				Minimal(settings);
				settings.MsaaSamples = samples;
				settings.AntiAliasing = mode;
				settings.Sharpening = 0.25f;
			};
		};
		const auto aliased = GrabPath(backend, "edge-msaa1");
		const auto msaa = GrabPath(backend, "edge-msaa4");
		const auto msaaSmaa = GrabPath(backend, "edge-msaa4-smaa");
		Measure(backend, "edge, MSAA 1", edgeSettings(1, Engine::AntiAliasingMode::Off), aliased, true);
		Measure(backend, "edge, MSAA 4x", edgeSettings(4, Engine::AntiAliasingMode::Off), msaa, true);
		Measure(backend, "edge, MSAA 4x + SMAA", edgeSettings(4, Engine::AntiAliasingMode::Smaa1x), msaaSmaa, true);
		const auto one = EdgeBlendPixels(ReadPpm(aliased));
		const auto four = EdgeBlendPixels(ReadPpm(msaa));
		const auto both = EdgeBlendPixels(ReadPpm(msaaSmaa));
		std::printf("[edge] blended edge pixels: MSAA 1 %zu, MSAA 4x %zu, MSAA 4x + SMAA %zu\n", one, four, both);
		SWIM_CHECK(four > 8 * (one + 50));
		SWIM_CHECK(both >= four / 2);
	}

	void RunFrameCost(Engine::GraphicsBackend backend)
	{
		Measure(backend, "minimal", Minimal);
		Measure(backend, "minimal + MSAA 4x",
			[](Engine::RenderSettings& settings)
			{
				Minimal(settings);
				settings.MsaaSamples = 4;
			});
		Measure(backend, "minimal + MSAA 4x + SMAA",
			[](Engine::RenderSettings& settings)
			{
				Minimal(settings);
				settings.MsaaSamples = 4;
				settings.AntiAliasing = Engine::AntiAliasingMode::Smaa1x;
			});
		Measure(backend, "defaults", [](Engine::RenderSettings&) {});
		// Live switching: every 40 frames the whole default feature set (SSAO, SSR, TAA, bloom,
		// automatic exposure, shadows, sky...) turns on or off again. The frame pays only for
		// what is on, and the switch itself must not hitch beyond the first-use pipeline builds.
		Engine::RenderSettings full = {};
		bool switchedOn = false;
		Measure(backend, "switching minimal <-> defaults", Minimal, {}, false, 5.0f,
			[&full, &switchedOn, minimal = std::optional<Engine::RenderSettings>()](Engine::RenderSettings& settings, int frame) mutable
			{
				if (!minimal)
				{
					minimal = settings;
					full = Engine::RenderSettings{};
				}

				if (frame % 40 != 0)
				{
					return false;
				}

				switchedOn = !switchedOn;
				settings = switchedOn ? full : *minimal;
				return true;
			});
		const Engine::RenderSettings defaults{};
		switchedOn = false;
		Measure(backend, "switching minimal <-> defaults, prewarmed", Minimal, {}, false, 5.0f,
			[&full, &switchedOn, minimal = std::optional<Engine::RenderSettings>()](Engine::RenderSettings& settings, int frame) mutable
			{
				if (!minimal)
				{
					minimal = settings;
					full = Engine::RenderSettings{};
				}

				if (frame % 40 != 0)
				{
					return false;
				}

				switchedOn = !switchedOn;
				settings = switchedOn ? full : *minimal;
				return true;
			},
			&defaults);
		RunEdgeTest(backend);

		// How the opaque pass and the resolve scale with the sample count when geometry covers
		// the whole frame (the box fills the view): MSAA should shade once per pixel.
		for (const std::uint32_t samples : { 1u, 2u, 4u, 8u })
		{
			const std::string label = "full-frame cover, MSAA " + std::to_string(samples) + "x";
			Measure(
				backend, label.c_str(),
				[samples](Engine::RenderSettings& settings)
				{
					Minimal(settings);
					settings.MsaaSamples = samples;
				},
				{}, false, 0.9f);
		}
	}

	struct RegisterFrameCost
	{
		RegisterFrameCost()
		{
			// Benchmarks, minutes long: only with SWIM_RUN_FRAME_COST=1.
			const char* enabled = std::getenv("SWIM_RUN_FRAME_COST");

			if (!enabled || std::string_view(enabled) != "1")
			{
				return;
			}

			Swim::Testing::TestRegistry::Get().Add({ "RHI.Vulkan.Smoke", "FrameCostOfATrivialScene", SWIM_TEST_LOCATION,
				+[]
				{
					RunFrameCost(Engine::GraphicsBackend::Vulkan);
				} });
			Swim::Testing::TestRegistry::Get().Add({ "RHI.D3D12.Smoke", "FrameCostOfATrivialScene", SWIM_TEST_LOCATION,
				+[]
				{
					RunFrameCost(Engine::GraphicsBackend::D3D12);
				} });
		}
	};

	const RegisterFrameCost registerFrameCost;

} // namespace
