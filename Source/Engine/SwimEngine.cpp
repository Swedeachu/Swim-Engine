#include "Engine/SwimEngine.h"
#include "Engine/Commands/OlderSettings.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Platform/DevelopmentPaths.h"
#include "Engine/Runtime/RuntimeConsole.h"
#include "Engine/Runtime/LoadingCard.h"
#include "Engine/Runtime/LoadingScreen.h"
#include "Engine/Runtime/RuntimeConsoleOverlay.h"

#include "Engine/Components/CameraComponent.h"
#include "Engine/Input/InputNames.h"
#include "Engine/IO/Pack.h"
#include "Engine/Logging/Log.h"
#include "Engine/Runtime/GpuDriverProfile.h"
#include "Engine/Runtime/ProcessPriority.h"
#include "Engine/Math/VectorMath.h"
#include "Engine/Components/Transform.h"
#include "Engine/Runtime/UiLibrary.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Runtime/FramePacing.h"
#include "Engine/Systems/Audio/AudioSystem.h"
#include "Engine/Runtime/RenderQuality.h"
#include "Engine/Runtime/ShaderCompile.h"
#include "Engine/Runtime/ShaderHotReload.h"
#include "Engine/Runtime/ShaderTweaks.h"
#include "Engine/Runtime/StartupFilm.h"
#include "Engine/Runtime/WindowSettings.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Geometry/GeometryHeap.h"
#include "Engine/Systems/Renderer/Residency/AssetResidencyService.h"
#include "Engine/Systems/Renderer/Resources/BindlessResourceTable.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/PipelineCheck.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderDevice.h"
#include "Engine/Runtime/PipelineCacheFile.h"
#include "Engine/Systems/Renderer/Runtime/ShaderLibrary.h"
#include "Engine/Systems/Scene/RenderExtraction/Runtime/SceneRenderBridge.h"
#include "Engine/Systems/Scene/SceneSystem.h"

#if SWIM_ENABLE_PHYSX_BACKEND
#include "Engine/Systems/Physics/Backends/PhysX/PhysXBackendFactory.h"
#endif

#if SWIM_ENABLE_JOLT_BACKEND
#include "Engine/Systems/Physics/Backends/Jolt/JoltBackendFactory.h"
#endif

#if SWIM_ENABLE_DEV_ASSET_AUTOCOOK
#include "Tools/AssetCompiler/DevelopmentAssetPipeline.h"
#endif

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <optional>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace
{

	// Development builds read loose assets (and cook into Assets/Cooked) straight from the
	// repository, so there is one cooked cache and nothing to copy or sync: an explicit
	// --assets wins, then the repository's Assets/ folder (SWIM_DEVELOPMENT_ASSET_ROOT),
	// then <exe dir>/Assets (empty path) for packaged builds.
	std::filesystem::path ResolveAssetRoot(const std::string& requested)
	{
		if (!requested.empty())
		{
			return std::filesystem::path(requested);
		}

		std::error_code error;
		// UTF-8 (/utf-8 on MSVC): keep non-ASCII repository paths intact.
		const std::string_view literal = Swim::Platform::GetDevelopmentAssetRoot();
		const std::filesystem::path development(std::u8string(literal.begin(), literal.end()));

		if (!literal.empty() && std::filesystem::is_directory(development, error))
		{
			return development;
		}

		return {};
	}

} // namespace

namespace Engine
{

	namespace
	{

		// What the backend recorded about a lost device: the failing operation, its native
		// result and any fault report (unfinished work, faulting address).
		void LogDeviceLoss(const Swim::Rhi::Device& device)
		{
			const auto diagnostics = device.GetDeviceDiagnostics();

			if (!diagnostics)
			{
				return;
			}

			const auto loss = diagnostics->Snapshot();
			char result[16];
			std::snprintf(result, sizeof(result), "0x%08x", static_cast<unsigned>(loss.NativeResult));
			char reason[16];
			std::snprintf(reason, sizeof(reason), "0x%08x", static_cast<unsigned>(loss.Fault.NativeResult));
			std::cerr << "[Render] Device lost in " << loss.Operation << " (" << result << "), " << loss.Fault.Description << " (" << reason
					  << ")\n";

			for (const auto& entry : loss.Fault.Entries)
			{
				std::cerr << "[Render]   " << entry << '\n';
			}
		}

		int ReportLifecycleFailure(std::string_view phase, std::string_view systemName, int result)
		{
			if (result != 0)
			{
				std::cerr << "[Engine] " << phase << " failed for " << systemName << " with code " << result << ".\n";
			}

			return result;
		}

		// Where the time of a start goes (SWIM_DEBUG_LOG_LEVEL=2).
		void LogStart(std::string_view what)
		{
			if (Logging::GetDebugLevel() >= 2)
			{
				Logging::WriteDeferred(Logging::Level::Debug, "[Engine] Start: " + std::string(what));
			}
		}

		constexpr double LoadingBudget = 0.006; // Seconds of each frame for what a scene has to load.

		constexpr bool PhysXCompiled =
#if SWIM_ENABLE_PHYSX_BACKEND
			true;
#else
			false;
#endif

		constexpr bool JoltCompiled =
#if SWIM_ENABLE_JOLT_BACKEND
			true;
#else
			false;
#endif

#if SWIM_ENABLE_DEV_ASSET_AUTOCOOK
		const char* DevelopmentAssetErrorStageName(Swim::AssetCompiler::DevelopmentAssetErrorStage stage)
		{
			switch (stage)
			{
			case Swim::AssetCompiler::DevelopmentAssetErrorStage::Inspect:
				return "inspect";
			case Swim::AssetCompiler::DevelopmentAssetErrorStage::Import:
				return "import";
			case Swim::AssetCompiler::DevelopmentAssetErrorStage::Optimize:
				return "optimize";
			case Swim::AssetCompiler::DevelopmentAssetErrorStage::Compile:
				return "compile";
			case Swim::AssetCompiler::DevelopmentAssetErrorStage::Publish:
				return "publish";
			case Swim::AssetCompiler::DevelopmentAssetErrorStage::Load:
				return "load";
			}

			return "unknown";
		}
#endif

	} // namespace

	SwimEngine::SwimEngine(EngineConfig configValue) : config(std::move(configValue)), stateMachine(EngineState::Playing)
	{
		if (const char* wait = std::getenv("SWIM_PIPELINED_GPU_WAIT"); wait && *wait)
		{
			const std::string_view value(wait);
			config.PipelinedWait = value == "launch" ? PipelinedGpuWait::BeforeLaunch
				: value == "join"					 ? PipelinedGpuWait::AtJoin
													 : PipelinedGpuWait::RenderJob;
		}

		graphicsBackend = ResolveGraphicsBackend(config.Graphics);
		physicsBackend = ResolvePhysicsBackend(config.Physics, PhysXCompiled, JoltCompiled);
		platformSystem = std::make_unique<Swim::Platform::PlatformSystem>();

		// Scene and behaviour types are registered by the application before Start(); the
		// SceneSystem lives for the engine's lifetime so those registrations are kept.
		sceneSystem = std::make_unique<SceneSystem>();
		cameraSystem = std::make_unique<CameraSystem>();
		uiLibrary = std::make_unique<UiLibrary>();
		uiLibrary->SetRender(&renderServices);
		uiLibrary->SetRunner(
			[this](const std::string& line)
			{
				if (commandRegistry)
				{
					commandRegistry->ParseAndDispatch(line);
				}
			});

		surfaceWidth = config.Window.Width;
		surfaceHeight = config.Window.Height;
		ownsWindow = !config.Window.ExternalWindow.IsValid();

		clock.SetFixedRate(config.FixedRate);
		clock.SetTimeScale(config.TimeScale);
	}

	SwimEngine::~SwimEngine()
	{
		if (driverProfile.joinable())
		{
			driverProfile.join();
		}

		if (started)
		{
			Exit();
		}
	}

	EngineConfigParseResult SwimEngine::ParseStartingEngineArgs(int argc, char** argv)
	{
		return ParseEngineConfigArgs(argc, argv);
	}

	bool SwimEngine::ValidateBackendConfiguration()
	{
		if (graphicsBackend != GraphicsBackend::Vulkan && graphicsBackend != GraphicsBackend::D3D12)
		{
			std::cerr << "[Engine] Graphics backend '" << ToString(graphicsBackend)
					  << "' has no RHI implementation; use vulkan or d3d12.\n";
			return false;
		}

		if (physicsBackend == PhysicsBackend::Auto)
		{
			std::cerr << "[Engine] Physics backend '" << ToString(config.Physics) << "' is not compiled into this build.\n";
			return false;
		}

		if (!IsSingleEngineState(config.InitialState))
		{
			std::cerr << "[Engine] The initial state must be playing, paused or stopped.\n";
			return false;
		}

		return true;
	}

	int SwimEngine::Start()
	{
		if (!ValidateBackendConfiguration())
		{
			return -1;
		}

		started = true;
		LogStart("opening the film");
		OpenStartupFilm(); // Before everything else, so that it plays as soon as there is a window.
		const int awakeResult = Awake();

		if (awakeResult != 0)
		{
			Exit();
			return awakeResult;
		}

		const int initResult = Init();

		if (initResult != 0)
		{
			Exit();
			return initResult;
		}

		running = true;
		return 0;
	}

	int SwimEngine::Awake()
	{
		return MakeWindow() ? 0 : -1;
	}

	void SwimEngine::SetWindowTitle(std::string title)
	{
		windowTitle = std::move(title);

		if (ownsWindow && engineWindow)
		{
			engineWindow->SetTitle(windowTitle.empty() ? GetWindowTitle() : windowTitle);
		}
	}

	std::string SwimEngine::GetWindowTitle() const
	{
		std::string title = config.Window.Title.empty() ? "Swim Engine" : config.Window.Title;
		title += " [";
		title += ToString(graphicsBackend);
		title += " | ";
		title += ToString(physicsBackend);
		title += "]";
#if defined(_SWIM_DEBUG)
		title += " (Debug)";
#else
		title += " (Release)";
#endif
		return title;
	}

	bool SwimEngine::MakeWindow()
	{
		Swim::Platform::PlatformDesc platformDesc{};
		platformDesc.OrganizationName = config.OrganizationName;
		platformDesc.ApplicationName = config.ApplicationName;
		platformDesc.Headless = config.Present == PresentMode::Headless;
		platformDesc.AssetRoot = ResolveAssetRoot(config.AssetRoot);
		platformDesc.GamepadsLater = true;

		if (!config.UserDataRoot.empty())
		{
			std::error_code ignored;
			platformDesc.UserDataRoot = std::filesystem::absolute(std::filesystem::path(config.UserDataRoot), ignored);
		}

		if (!platformSystem->Initialize(platformDesc))
		{
			std::cerr << "[Engine] Platform initialization failed.\n";
			return false;
		}

		LogStart("platform");
		upscalerFeatures = config.UpscalerFeatures;
		ReadStartupSettings();

		// Packs shipped beside the executable (*.swpk, in name order; later names win).
		{
			std::error_code error;
			std::vector<std::filesystem::path> packs;

			for (const auto& entry : std::filesystem::directory_iterator(platformSystem->GetFileSystem().GetExecutableDirectory(), error))
			{
				if (entry.is_regular_file() && entry.path().extension() == ".swpk")
				{
					packs.push_back(entry.path());
				}
			}

			std::sort(packs.begin(), packs.end());

			for (const auto& path : packs)
			{
				std::string packError;

				if (auto pack = Swim::IO::PackReader::FromFile(path, &packError))
				{
					Swim::IO::MountPack(std::move(pack));
				}
				else
				{
					std::cerr << "[Engine] Skipping pack " << packError << '\n';
				}
			}
		}

		// Everything the run writes stays under --user-data, logs included.
		if (!config.UserDataRoot.empty())
		{
			Logging::SetDirectory(platformSystem->GetFileSystem().GetUserDataRoot() / "Logs");
		}

		if (config.Present == PresentMode::Headless)
		{
			surfaceWidth = config.Window.Width;
			surfaceHeight = config.Window.Height;
			cameraSystem->SetSurfaceSize(surfaceWidth, surfaceHeight);
			return true;
		}

		Swim::Platform::WindowDesc windowDesc = config.Window;

		if (windowDesc.ExternalParent.IsValid())
		{
			std::cout << "[Engine] Ignoring ExternalParent window embedding; the external editor transport is archived.\n";
			windowDesc.ExternalParent = {};
		}

		windowDesc.Title = GetWindowTitle();
		// Direct3D needs nothing of the window, and no Vulkan loader.
		windowDesc.GraphicsSupport =
			graphicsBackend == GraphicsBackend::Vulkan ? Swim::Platform::WindowGraphicsSupport::Vulkan : Swim::Platform::WindowGraphicsSupport::None;
		engineWindow = platformSystem->GetWindowSystem().Create(windowDesc);

		if (!engineWindow)
		{
			std::cerr << "[Engine] Window creation failed.\n";
			return false;
		}

		if (!config.Window.Hidden)
		{
			engineWindow->Show();
		}

		LogStart("window");
		ShowStartupFilm();
		UpdateSurfaceSize();
		minimized = engineWindow->IsMinimized();
		return true;
	}

	bool SwimEngine::WantsStartupFilm() const
	{
		const bool automated = config.MaxFrames != 0 || !config.PlatformInput || !config.Window.Activate;
		return !config.StartupFilm.empty() && (!automated || config.StartupFilmGiven) && config.Render && config.Present != PresentMode::Headless;
	}

	void SwimEngine::OpenStartupFilm()
	{
		if (!WantsStartupFilm())
		{
			return;
		}

		const std::filesystem::path named = Swim::Platform::PathFromUtf8(config.StartupFilm);
		const auto path = named.is_absolute() ? named : ResolveAssetRoot(config.AssetRoot) / named;

		// One in a pack is opened once the packs are.
		if (std::error_code ignored; std::filesystem::is_regular_file(path, ignored))
		{
			startupFilm = StartupFilm::Open(path);
		}
	}

	void SwimEngine::ReadStartupSettings()
	{
		std::ifstream file(GetUserConfigPath());

		for (std::string line; std::getline(file, line);)
		{
			std::istringstream words(line);
			std::string name;
			std::string value;
			words >> name >> value;
			std::erase(value, '"');

			if (name == "engine_startup_film")
			{
				startupFilmWanted = value != "0" && value != "false";
			}
			else if (name == config.StartupFilmVolume)
			{
				std::from_chars(value.data(), value.data() + value.size(), startupFilmVolume);
			}
			else if (name == "engine_upscaler_features")
			{
				std::uint32_t features = 0;
				std::from_chars(value.data(), value.data() + value.size(), features);
				upscalerFeatures |= features;
			}
		}
	}

	void SwimEngine::ShowStartupFilm()
	{
		if (!WantsStartupFilm() || (!startupFilmWanted && !config.StartupFilmGiven))
		{
			if (startupFilm)
			{
				startupFilm->Cancel();
				unusedFilm = std::move(startupFilm);
			}

			return;
		}

		if (!startupFilm)
		{
			// Where only the platform knows the assets folder, or in a pack.
			const auto path = platformSystem->GetFileSystem().ResolveAssetPath(Swim::Platform::PathFromUtf8(config.StartupFilm));

			if (std::error_code ignored; std::filesystem::is_regular_file(path, ignored))
			{
				startupFilm = StartupFilm::Open(path);
			}
			else if (auto packed = Swim::IO::ReadFromPacks(config.StartupFilm))
			{
				startupFilm = StartupFilm::Open({}, std::move(*packed));
			}
		}

		if (!startupFilm)
		{
			return;
		}

		StartupFilmDesc film;
		film.Window = engineWindow->GetNativeHandle();
		film.Volume = static_cast<float>(startupFilmVolume);
		film.Width = static_cast<int>(engineWindow->GetPixelSize().Width);
		film.Height = static_cast<int>(engineWindow->GetPixelSize().Height);
		film.LogicalWidth = static_cast<int>(engineWindow->GetLogicalSize().Width);
		film.LogicalHeight = static_cast<int>(engineWindow->GetLogicalSize().Height);
		film.Font = (FindFontRoot() / "Fonts" / "DejaVuSans.ttf").string();
		startupFilm->Show(std::move(film));
	}

	bool SwimEngine::GuideStartupFilm()
	{
		using Clock = std::chrono::steady_clock;
		constexpr int SettleFrames = 12; // Behind the film, with the game standing still: what it shows is compiled and uploaded.
		constexpr auto Patience = std::chrono::seconds(30);
		startupFilmHeld = false;

		if (startupFilmOver)
		{
			// A few frames for the picture behind it to be really there.
			if (++startupFilmFrames == 4)
			{
				startupFilm->Reveal();
			}

			if (startupFilm->IsGone())
			{
				startupFilm.reset();
			}

			return true;
		}

		if (startupFilm->IsOver())
		{
			LogStart("the film is over");
			startupFilmOver = true;
			startupFilmFrames = 0;
			havePreviousTime = false; // The game knows nothing of the wait.
			sceneSystem->SetLoadingBudget(LoadingBudget);

			if (audioSystem)
			{
				audioSystem->SetHeld(frozen);
			}

			return true;
		}

		const auto now = Clock::now();

		if (startupFilmBegin == Clock::time_point{})
		{
			startupFilmBegin = now;
			sceneSystem->SetLoadingBudget(0.03); // Nobody sees these frames.

			if (audioSystem)
			{
				audioSystem->SetHeld(true);
			}
		}

		// All of the first scene, and what it shows until it is ready.
		const bool loading = deviceLossPending || sceneSystem->IsLoading() || sceneSystem->GetPendingContentCount() > 0 ||
			LoadingCard::IsAnyUp() || (loadingScreen && loadingScreen->IsUp());
		startupFilmFrames = loading ? 0 : startupFilmFrames + 1;
		// The first of them runs: only then a scene asks for what it needs.
		startupFilmHeld = startupFilmFrames > 2;

		if (!startupFilmLoaded && (startupFilmFrames > SettleFrames || now - startupFilmBegin > Patience))
		{
			LogStart("the first scene is ready");
			startupFilmLoaded = true;
			startupFilm->SetLoaded();
		}

		if (startupFilmLoaded && startupFilmFrames > SettleFrames)
		{
			// The film has the machine to itself.
			PumpPlatformEvents();
			std::this_thread::sleep_for(std::chrono::milliseconds(4));
			return false;
		}

		if (!sceneSystem->IsLoading())
		{
			std::this_thread::sleep_until(startupFilmTick + std::chrono::milliseconds(15));
		}

		startupFilmTick = Clock::now();
		return true;
	}

	std::uint32_t SwimEngine::GetWantedUpscalerFeatures() const
	{
		if (!renderServices.Settings)
		{
			return 0;
		}

		const auto& settings = *renderServices.Settings;
		std::uint32_t wanted = 0;

		if (settings.Upscaling != UpscalingMode::Off)
		{
			wanted |= Swim::Rhi::UpscalerSuperResolution;
		}

		if (settings.Upscaling != UpscalingMode::Off && settings.Lighting == Swim::Render::LightingTier::PathTraced &&
			settings.PathTracing.RayReconstruction)
		{
			wanted |= Swim::Rhi::UpscalerRayReconstruction;
		}

		if (settings.FrameGeneration.Mode != FrameGenerationSetting::Off)
		{
			wanted |= Swim::Rhi::UpscalerFrameGeneration;
		}

		return wanted;
	}

	std::filesystem::path SwimEngine::FindFontRoot() const
	{
		// The UI fonts live in Assets/Fonts: the resolved asset root (--assets, the
		// repository's Assets/ in development builds, else <exe dir>/Assets) first.
		const auto& files = platformSystem->GetFileSystem();
		const std::array<std::filesystem::path, 3> candidates{ files.GetAssetRoot(), files.GetExecutableDirectory() / "Assets",
			std::filesystem::current_path() / "Assets" };

		for (const auto& candidate : candidates)
		{
			std::error_code error;

			if (std::filesystem::is_regular_file(candidate / "Fonts" / "DejaVuSans.ttf", error))
			{
				return candidate;
			}
		}

		return candidates.front();
	}

	int SwimEngine::Init()
	{
		platformSystem->OpenGamepads();
		LogStart("gamepads");

		if (const int result = InitCoreServices(); result != 0)
		{
			return result;
		}

		if (const int result = InitPhysics(); result != 0)
		{
			return result;
		}

		LogStart("core services and physics");

		if (startupFilm)
		{
			// The graphics drivers are next (StartupFilm::WaitUntilRunning).
			startupFilm->WaitUntilRunning();
			LogStart("the film runs");
		}

		if (const int result = InitPresentation(); result != 0)
		{
			return result;
		}

		LogStart("renderer");

		if (const int result = InitScenes(); result != 0)
		{
			return result;
		}

		ApplySettings();
		LogStart("scenes and settings");

		return 0;
	}

	int SwimEngine::InitCoreServices()
	{
		if (config.HighPriority && config.Render)
		{
			ApplyGameProcessPriority();

			// The driver profile is persistent, so only windowed runs write it (never headless
			// tests); SWIM_GPU_DRIVER_PROFILE=off skips it, =dry only reports what would change.
			const char* profileMode = std::getenv("SWIM_GPU_DRIVER_PROFILE");
			const std::string mode = profileMode ? profileMode : "";

			if (config.Present != PresentMode::Headless && mode != "off")
			{
				// The driver library takes a large part of a second to load: beside the rest of
				// startup, joined before the device is made (it reads the profile then).
				driverProfile = std::thread(
					[dry = mode == "dry", film = startupFilm.get()]
					{
						// After the film's own libraries. Joined by the renderer, which the film outlives.
						for (int i = 0; film && !film->IsRunning() && !film->IsGone() && i < 4000; ++i)
						{
							std::this_thread::sleep_for(std::chrono::milliseconds(1));
						}

						const auto profile = ApplyGpuDriverProfile(dry);

						if (Logging::GetDebugLevel() >= 2)
						{
							Logging::Write(Logging::Level::Debug, "[Engine] GPU driver profile: " + profile.Summary);
						}
					});
			}
		}

		jobSystem = std::make_unique<Swim::Jobs::JobSystem>();
		Swim::Jobs::JobSystemDesc jobDesc{};
		// One lane for the frame's render, the others read and unpack files.
		jobDesc.BlockingThreads = 1 + std::clamp<std::uint32_t>(std::thread::hardware_concurrency() / 3, 1, 6);
		jobDesc.WorkerThreads = config.JobWorkers;
		jobDesc.LowerWorkerPriority = config.LowerJobWorkerPriority;

		if (!jobSystem->Initialize(jobDesc))
		{
			std::cerr << "[Engine] Failed to initialize JobSystem.\n";
			return -1;
		}

		ioSystem = std::make_unique<Swim::IO::AsyncIoService>();

		if (!ioSystem->Initialize(platformSystem->GetFileSystem(), *jobSystem))
		{
			std::cerr << "[Engine] Failed to initialize AsyncIoService.\n";
			return -1;
		}

		assetSystem = std::make_unique<Swim::Assets::AssetSystem>();

		if (!assetSystem->Initialize())
		{
			std::cerr << "[Engine] Failed to initialize AssetSystem.\n";
			return -1;
		}

#if SWIM_ENABLE_DEV_ASSET_AUTOCOOK
		{
			const std::filesystem::path assetRoot = platformSystem->GetFileSystem().GetAssetRoot();
			std::error_code error;

			if (std::filesystem::is_directory(assetRoot, error))
			{
				std::cout << "[Assets] Development asset root: " << assetRoot.string() << '\n';
				const auto bootstrapStart = std::chrono::steady_clock::now();
				const auto bootstrap = Swim::AssetCompiler::RunDevelopmentAssetBootstrap(assetRoot, *assetSystem);
				const double bootstrapMs =
					std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - bootstrapStart).count();
				std::cout << "[Assets] Bootstrap took " << static_cast<int>(bootstrapMs) << " ms. Sources: " << bootstrap.Stats.SourcesDiscovered << ", current: " << bootstrap.Stats.SourcesCurrent
						  << ", cooked: " << bootstrap.Stats.SourcesCooked
						  << ", skipped unsupported: " << bootstrap.Stats.SourcesSkippedUnsupported
						  << ", root models loaded: " << bootstrap.Stats.RootModelsLoaded
						  << ", loaded .sasset files: " << bootstrap.Stats.SassetsLoaded << ".\n";

				for (const auto& failure : bootstrap.Errors)
				{
					std::cerr << "[Assets] [" << DevelopmentAssetErrorStageName(failure.Stage) << "] " << failure.SourcePath.string()
							  << ": " << failure.Message << '\n';
				}
			}
		}
#endif

		return 0;
	}

	int SwimEngine::InitPhysics()
	{
		inputSystem = std::make_unique<Swim::Input::InputSystem>();
		inputSystem->Reset();
		actionMap = std::make_unique<Swim::Input::ActionMap>();
		commandRegistry = std::make_unique<Swim::Commands::CommandRegistry>();

		switch (physicsBackend)
		{
		case PhysicsBackend::PhysX:
#if SWIM_ENABLE_PHYSX_BACKEND
			physicsSystem = std::make_unique<PhysicsSystem>(CreatePhysXBackend());
			break;
#else
			return -1;
#endif
		case PhysicsBackend::Jolt:
#if SWIM_ENABLE_JOLT_BACKEND
			physicsSystem = std::make_unique<PhysicsSystem>(CreateJoltBackend());
			break;
#else
			return -1;
#endif
		default:
			return -1;
		}

		physicsSystem->SetFixedDeltaSeconds(static_cast<float>(clock.GetFixedDelta()));

		if (const int result = physicsSystem->Awake(); result != 0)
		{
			return ReportLifecycleFailure("Awake", "PhysicsSystem", result);
		}

		if (const int result = physicsSystem->Init(); result != 0)
		{
			return ReportLifecycleFailure("Init", "PhysicsSystem", result);
		}

		return 0;
	}

	int SwimEngine::InitPresentation()
	{
		if (config.Render)
		{
			if (const int result = InitRenderer(); result != 0)
			{
				return result;
			}
		}
		else
		{
			// No GPU: the UI runtime still runs (documents, input, layout), nothing draws.
			try
			{
				uiRuntime = std::make_unique<UiRuntime>(FindFontRoot());
				renderServices.Ui = uiRuntime.get();
				uiRuntime->SetLibrary(uiLibrary.get());
				CreateConsole();
			}
			catch (const std::exception& error)
			{
				std::cerr << "[Engine] UI runtime unavailable: " << error.what() << '\n';
			}
		}

		// Profiling switches (render.toggle) over the renderer, its features and what scenes add.
		renderToggles = std::make_unique<RenderToggles>(frameRenderer.get());
		renderServices.Toggles = renderToggles.get();
		renderServices.Profiler = &profiler;

		if (config.Audio != AudioOutput::Off)
		{
			const auto& files = platformSystem->GetFileSystem();
			AudioSystemDesc audioDesc;
			audioDesc.Output = config.Present == PresentMode::Headless ? AudioOutput::Null : config.Audio;
			audioDesc.AssetRoot = files.GetAssetRoot();
			audioSystem = std::make_unique<AudioSystem>(audioDesc, commandRegistry.get());

			// Development sounds outside the repository (DevPaths.cfg DevAudioRoot).
			if (const auto devAudio = files.GetDevPath("DevAudioRoot"); !devAudio.empty())
			{
				audioSystem->MountRoot("devaudio", devAudio);
			}
		}

		return 0;
	}

	int SwimEngine::InitScenes()
	{
		// Scenes consume every service above, so they come last.
		SceneServices services;
		services.Files = &platformSystem->GetFileSystem();
		services.Jobs = jobSystem.get();
		services.IO = ioSystem.get();
		services.Assets = assetSystem.get();
		services.FrameMemory = &frameArena;
		services.State = &stateMachine;
		services.Time = &currentFrame;
		services.Clock = &clock;
		services.Tags = &tagRegistry;
		services.Physics = physicsSystem.get();
		services.Input = inputSystem.get();
		services.Actions = actionMap.get();
		services.Camera = cameraSystem.get();
		services.Render = &renderServices;
		services.Audio = audioSystem.get();
		services.Commands = commandRegistry.get();
		services.DispatchCommand = [commands = commandRegistry.get()](std::string_view command)
		{
			return commands && commands->ParseAndDispatch(command);
		};
		services.GetFPS = [this]()
		{
			return GetFPS();
		};
		services.SetMouseCapture = [this](bool captured)
		{
			if (engineWindow && (!captured || config.PlatformInput))
			{
				engineWindow->SetRelativeMouseMode(captured);
			}
		};
		services.Profiler = &profiler;
		sceneSystem->SetServices(std::move(services));

		if (!config.StartupScene.empty())
		{
			sceneSystem->SetStartupScene(config.StartupScene);
		}

		// The initial state is set before anyone listens: scenes start in it (no transition).
		stateMachine.Set(config.InitialState);
		clock.SetPaused(!stateMachine.IsPlaying());
		stateMachine.Subscribe(
			[this](EngineState previous, EngineState current)
			{
				clock.SetPaused(current != EngineState::Playing);

				if (current == EngineState::Stopped)
				{
					clock.ResetAccumulator();
				}

				sceneSystem->OnEngineStateChanged(previous, current);
				std::cout << "[Engine] State " << ToString(previous) << " -> " << ToString(current) << '\n';
			});

		if (const int result = sceneSystem->Awake(); result != 0)
		{
			return ReportLifecycleFailure("Awake", "SceneSystem", result);
		}

		if (const int result = sceneSystem->Init(); result != 0)
		{
			return ReportLifecycleFailure("Init", "SceneSystem", result);
		}

		if (engineWindow)
		{
			Swim::Platform::WindowEvent initialWindowEvent{};
			initialWindowEvent.Window = engineWindow->GetId();
			initialWindowEvent.LogicalSize = engineWindow->GetLogicalSize();
			initialWindowEvent.PixelSize = engineWindow->GetPixelSize();
			initialWindowEvent.DpiScale = engineWindow->GetDpiScale();
			initialWindowEvent.Type =
				engineWindow->IsFocused() ? Swim::Platform::WindowEventType::FocusGained : Swim::Platform::WindowEventType::FocusLost;
			inputSystem->ProcessWindowEvent(initialWindowEvent);
		}

		return 0;
	}

	void SwimEngine::ApplySettings()
	{
		RegisterEngineCommands();
		windowSettings = std::make_unique<WindowSettings>(*commandRegistry, platformSystem->GetWindowSystem(), engineWindow.get(), config.Window);
		framePacing = std::make_unique<FramePacing>(*commandRegistry);
		renderQuality = std::make_unique<RenderQuality>(*commandRegistry);

		if (renderDevice)
		{
			framePacing->SetDevice(renderDevice.get());
			renderServices.Pacing = &framePacing->GetStats();
		}

		if (renderServices.Settings)
		{
			renderQuality->SetSettings(renderServices.Settings);
		}

		// Window flags win over the saved settings for this run and are not written back.
		if (config.DisplayGiven)
		{
			commandRegistry->OverrideForSession("window_display", std::to_string(config.Window.DisplayIndex));
		}

		if (config.WindowModeGiven)
		{
			const char* modes[] = { "windowed", "borderless", "exclusive" };
			commandRegistry->OverrideForSession("window_mode", modes[static_cast<std::uint32_t>(config.Window.Mode) % 3]);
		}

		if (gameCommands)
		{
			gameCommands(*commandRegistry);
		}

		const auto userConfig = GetUserConfigPath();

		if (std::error_code error; !userConfig.empty() && !config.OlderSettingsFolder.empty() && !std::filesystem::exists(userConfig, error))
		{
			const auto older = Swim::Commands::FindOlderSettings(platformSystem->GetFileSystem().GetUserDataRoot(), config.OlderSettingsFolder);
			const std::size_t taken = Swim::Commands::ImportOlderSettings(*commandRegistry, older, config.OlderSettingsVariables);

			// Kept at once, so that it happens only this time.
			if (taken > 0 && commandRegistry->SaveConfig(userConfig))
			{
				std::cout << "[Config] Took " << taken << " settings over from " << config.OlderSettingsFolder << '\n';
			}
		}

		if (!userConfig.empty() && commandRegistry->ExecuteFile(userConfig))
		{
			std::cout << "[Config] Loaded " << userConfig.string() << '\n';
		}

		commandRegistry->MarkConfigSaved();

		for (const auto& command : config.StartupCommands)
		{
			try
			{
				if (!commandRegistry->ParseAndDispatch(command))
				{
					std::cerr << "[Engine] Unknown startup command: " << command << '\n';
				}
			}
			catch (const std::exception& error)
			{
				std::cerr << "[Engine] Startup command failed: " << error.what() << '\n';
			}
		}

		commandRegistry->SetStartupComplete();
	}

	int SwimEngine::InitRenderer()
	{
		if (driverProfile.joinable())
		{
			driverProfile.join();
		}

		try
		{
			RenderDeviceDesc deviceDesc;
			deviceDesc.Window = engineWindow.get();
			deviceDesc.Width = surfaceWidth;
			deviceDesc.Height = surfaceHeight;
			deviceDesc.Api = graphicsBackend == GraphicsBackend::D3D12 ? Swim::Rhi::GraphicsApi::D3D12 : Swim::Rhi::GraphicsApi::Vulkan;
			deviceDesc.VSync = config.VSync;
			deviceDesc.FramesInFlight = config.FramesInFlight;
			deviceDesc.Adapter = config.Adapter;
			deviceDesc.HighPriority = config.HighPriority;
			deviceDesc.AsyncPresent = config.PresentThread;
			deviceDesc.DeferPresent = config.DeferPresent;
			deviceDesc.SplitPresent = static_cast<RenderDeviceDesc::Split>(config.SplitPresent);
			deviceDesc.UpscalerFeatures = upscalerFeatures;
			deviceDesc.HeadlessUpscalers = config.HeadlessUpscalers;
			deviceDesc.Validation = config.Validation;
			deviceDesc.SyncValidation = config.SyncValidation;
			renderDevice = std::make_unique<RenderDevice>(deviceDesc);
			std::cout << "[Render] " << renderDevice->GetAdapterInfo().Name << " (" << renderDevice->GetAdapterInfo().DriverName << "), "
					  << (renderDevice->IsHeadless() ? "headless" : "swapchain")
					  << (renderDevice->GetPresentStats().CrossAdapter ? " (the display is on another adapter: presents cross adapters)" : "")
					  << ", validation "
					  << (renderDevice->IsValidationEnabled() ? "on" : "off") << '\n';

			if (config.Validation && !renderDevice->IsValidationEnabled())
			{
				std::cerr << "[Render] Validation was asked for but its layers are not installed (Vulkan: the Vulkan SDK's "
							 "VK_LAYER_KHRONOS_validation; D3D12: the Graphics Tools feature). Running without validation.\n";
			}
			LoadPipelineCacheFile(renderDevice->GetDevice(),
				platformSystem->GetFileSystem().GetCacheRoot() / PipelineCacheFileName(renderDevice->GetDevice()));

			FrameRendererDesc rendererDesc;
			const auto& files = platformSystem->GetFileSystem();
			const std::array<std::filesystem::path, 1> fallbacks{
#if defined(SWIM_RUNTIME_SHADER_DIR)
				std::filesystem::path(SWIM_RUNTIME_SHADER_DIR)
#else
				files.GetExecutableDirectory() / "Shaders" / "Runtime"
#endif
			};
			rendererDesc.ShaderRoot = ShaderLibrary::FindRoot(files.GetExecutableDirectory(), fallbacks);
			Internal::MountEngineShaderPack();

			if (rendererDesc.ShaderRoot.empty() && !Swim::IO::PacksContain("Shaders/Runtime/ForwardOpaque.reflection.json"))
			{
				std::cerr << "[Render] No runtime shaders: none embedded, in a pack next to the executable (*.swpk) or in "
							 "Shaders/Runtime. Build the engine with its shader pack, or set SWIM_SHADER_DIR.\n";
				return -1;
			}

			frameRenderer = std::make_unique<FrameRenderer>(*renderDevice, *assetSystem, *ioSystem, jobSystem.get(), rendererDesc);
			renderBridge = std::make_unique<SceneRenderBridge>(*frameRenderer);
			uiRuntime = std::make_unique<UiRuntime>(FindFontRoot());
		}
		catch (const std::exception& error)
		{
			std::cerr << "[Render] Renderer initialization failed: " << error.what() << '\n';
			return -1;
		}

		if (!shaderTweaks)
		{
			shaderTweaks = std::make_unique<ShaderTweaks>(*commandRegistry);
		}

		frameRenderer->SetConstantsOverride(
			[tweaks = shaderTweaks.get()](std::string_view program, const RuntimeComputeProgram& compiled, std::span<std::byte> constants)
			{
				tweaks->Apply(program, compiled, constants);
			});

		// Development: recompile changed runtime shaders (DevPaths.cfg names the sources).
		if (const auto& files = platformSystem->GetFileSystem(); !files.GetDevPath("ShaderSources").empty())
		{
			const auto compiler = FindShaderCompiler(files, graphicsBackend == GraphicsBackend::D3D12);
			ShaderHotReloadDesc reloadDesc;
			reloadDesc.Compiler = compiler.Compiler;
			reloadDesc.Sources = files.GetDevPath("ShaderSources");
			reloadDesc.CacheRoot = compiler.CacheRoot;
			reloadDesc.DxcDirectory = compiler.DxcDirectory;
			reloadDesc.DxilProfile = compiler.DxilProfile;
			shaderHotReload = std::make_unique<ShaderHotReload>(reloadDesc, *commandRegistry, *frameRenderer);
		}

		if (!gameShaders.empty())
		{
			SetGameShaders(gameShaders); // Another renderer than the one that had them.
		}

		renderServices.Renderer = frameRenderer.get();
		renderServices.Defer = [this](std::function<void()> change)
		{
			DeferRender(std::move(change));
		};
		renderServices.Meshes = &frameRenderer->GetMeshes();
		renderServices.Materials = &frameRenderer->GetMaterials();
		renderServices.Settings = &frameRenderer->GetSettings();

		if (const auto* budget = commandRegistry ? commandRegistry->FindVariable("render_upload_budget_mb") : nullptr)
		{
			renderServices.Settings->StreamingUploadBudget = std::uint64_t(budget->GetInt()) << 20;
		}

		if (const auto* interval = commandRegistry ? commandRegistry->FindVariable("render_gpu_timing_interval") : nullptr)
		{
			renderServices.Settings->GpuTimingInterval = static_cast<std::uint32_t>(interval->GetInt());
		}
		renderServices.Stats = &frameRenderer->GetStats();

		if (renderQuality)
		{
			renderQuality->SetSettings(renderServices.Settings);
		}

		if (framePacing)
		{
			framePacing->SetDevice(renderDevice.get());
			renderServices.Pacing = &framePacing->GetStats();
		}

		renderServices.Bridge = renderBridge.get();
		renderServices.Ui = uiRuntime.get();
		uiRuntime->SetLibrary(uiLibrary.get());
		CreateConsole();
		return 0;
	}

	void SwimEngine::PrintRenderStats() const
	{
		if (!frameRenderer)
		{
			std::cout << "[Render] no renderer\n";
			return;
		}

		const auto& s = frameRenderer->GetStats();
		std::cout << "[Render] frame " << s.Frame << ": " << s.Width << "x" << s.Height << ", CPU " << s.CpuMilliseconds << " ms, GPU "
				  << (s.GpuTimingsAvailable ? std::to_string(s.GpuMilliseconds) + " ms" : std::string("n/a")) << " (" << s.Passes
				  << " passes), probes " << s.ReflectionProbes << " active / " << s.ReflectionProbeFaces << " faces captured, shadow views "
				  << s.ShadowViewsRendered << " rendered / " << s.ShadowViews << ", casters " << s.ShadowCasters
				  << ", forward targets " << s.ForwardTargets << ", MSAA " << s.MsaaSamples << "\n";

		if (s.PathTraced)
		{
			std::cout << "[Render] path traced" << (s.PathTracingDenoised ? " (denoised)" : "") << ": " << s.RtInstances << " instances, "
					  << s.RtGeometries << " geometries, " << s.RtBuilds << " builds, BLAS " << (s.RtBlasBytes >> 20) << " MB, geometry pool "
					  << (s.RtPoolBytes >> 20) << " MB\n";
		}

		for (std::uint32_t i = 0; i < s.TopPassCount; ++i)
		{
			std::cout << "[Render]   " << s.TopPasses[i].Name << ": " << s.TopPasses[i].Milliseconds << " ms\n";
		}
	}

	void SwimEngine::CreateConsole()
	{
		if (!uiRuntime || !commandRegistry || consoleOverlay)
		{
			return;
		}

		console = std::make_unique<RuntimeConsole>(*commandRegistry);
		consoleOverlay = std::make_unique<RuntimeConsoleOverlay>(*uiRuntime, *console);

		if (frameRenderer)
		{
			loadingScreen = std::make_unique<LoadingScreen>(*uiRuntime, *sceneSystem);
			sceneSystem->SetLoadingBudget(LoadingBudget);
		}
	}

	std::filesystem::path SwimEngine::GetUserConfigPath() const
	{
		if (config.UserConfigFile.empty() || !platformSystem)
		{
			return {};
		}

		const std::filesystem::path file(config.UserConfigFile);

		if (file.is_absolute())
		{
			return file;
		}

		const auto& root = platformSystem->GetFileSystem().GetUserDataRoot();
		return root.empty() ? std::filesystem::path() : root / file;
	}

	bool SwimEngine::RequestCapture(std::filesystem::path path, bool sceneOnly)
	{
		if (!frameRenderer)
		{
			return false;
		}

		pendingCapture = std::move(path);
		pendingCaptureScene = sceneOnly;
		return true;
	}

	void SwimEngine::HandleWindowEvent(const Swim::Platform::WindowEvent& event)
	{
		if (engineWindow && event.Window != 0 && event.Window != engineWindow->GetId())
		{
			return;
		}

		if (inputSystem)
		{
			inputSystem->ProcessWindowEvent(event);
		}

		using Swim::Platform::WindowEventType;

		switch (event.Type)
		{
		case WindowEventType::CloseRequested:
			running = closeRequest && !closeRequest();
			break;
		case WindowEventType::Minimized:
			minimized = true;
			break;
		case WindowEventType::Restored:
		case WindowEventType::Maximized:
			minimized = false;
			UpdateSurfaceSize();
			break;
		case WindowEventType::Resized:
		case WindowEventType::PixelSizeChanged:
		case WindowEventType::DpiScaleChanged:
		case WindowEventType::ModeChanged:
			UpdateSurfaceSize();
			break;
		default:
			break;
		}
	}

	void SwimEngine::UpdateSurfaceSize()
	{
		if (!engineWindow)
		{
			return;
		}

		const Swim::Platform::Extent2D size = engineWindow->GetPixelSize();
		surfaceWidth = size.Width;
		surfaceHeight = size.Height;

		if (startupFilm)
		{
			const Swim::Platform::Extent2D logical = engineWindow->GetLogicalSize();
			startupFilm->SetSize(static_cast<int>(size.Width), static_cast<int>(size.Height), static_cast<int>(logical.Width), static_cast<int>(logical.Height));
		}

		if (cameraSystem && surfaceWidth && surfaceHeight)
		{
			cameraSystem->SetSurfaceSize(surfaceWidth, surfaceHeight);
		}

		if (renderDevice)
		{
			renderDevice->RequestResize(surfaceWidth, surfaceHeight);
		}
	}

	void SwimEngine::ApplyCameraComponents()
	{
		const auto& scene = sceneSystem->GetActiveScene();

		if (!scene || !cameraComponents)
		{
			return;
		}

		auto& registry = scene->GetRegistry();
		const CameraComponent* best = nullptr;
		entt::entity bestEntity = entt::null;

		for (const auto [entity, component, transform] : registry.view<CameraComponent, Transform>().each())
		{
			(void)transform;

			if (component.Active && (!best || component.Priority > best->Priority))
			{
				best = &component;
				bestEntity = entity;
			}
		}

		if (!best)
		{
			return;
		}

		auto& camera = cameraSystem->GetCamera();
		const auto& transform = registry.get<Transform>(bestEntity);
		camera.SetPosition(transform.GetWorldPosition(registry));
		camera.SetRotation(transform.GetWorldRotation(registry));

		try
		{
			camera.SetFieldOfView(best->FieldOfView);
			camera.SetClipPlanes(best->Near, best->Far);
		}
		catch (const std::invalid_argument&)
		{
		}
	}

	void SwimEngine::UpdateTextInput()
	{
		if (!engineWindow || !uiRuntime)
		{
			return;
		}

		const bool wants = uiRuntime->GetInputFrame().WantsTextInput;

		if (wants == textInputActive)
		{
			return;
		}

		auto& windows = platformSystem->GetWindowSystem();

		if (wants)
		{
			windows.StartTextInput(*engineWindow);
		}
		else
		{
			windows.StopTextInput(*engineWindow);
		}

		textInputActive = wants;
	}

	void SwimEngine::SetGameShaders(const std::filesystem::path& folder)
	{
		gameShaders = folder;

		if (!frameRenderer)
		{
			return;
		}

		JoinPipelinedRender();
		const auto list = folder.empty() ? std::nullopt : Swim::Platform::ReadWholeTextFile(folder / "Shaders.txt");
		const std::string extension(Swim::Rhi::ShaderBytecodeExtension(renderDevice->GetAdapterInfo().Api));

		for (std::size_t at = 0; list && at < list->size();)
		{
			const std::size_t end = std::min(list->find('\n', at), list->size());
			const std::string name = list->substr(at, std::min(list->find('\t', at), end) - at);
			at = end + 1;

			if (name.empty())
			{
				continue;
			}

			RuntimeShaderDesc program;
			program.Name = name;
			program.Bytecode = folder / "Shaders" / (name + extension);
			program.Reflection = folder / "Shaders" / (name + ".reflection.json");
			frameRenderer->ReplaceProgram(std::move(program),
				[name](std::string_view error)
				{
					if (!error.empty())
					{
						std::cerr << "[Shaders] " << name << " cannot be used: " << error << '\n';
					}
				});
		}

		if (shaderHotReload)
		{
			shaderHotReload->SetGameSources(folder.empty() ? folder : folder / "Shaders.txt");
		}
	}

	int SwimEngine::Run()
	{
		while (running && Tick())
		{
		}

		return Exit();
	}

	bool SwimEngine::Tick()
	{
		if (!running)
		{
			return false;
		}

		if (startupFilm && !GuideStartupFilm())
		{
			return running;
		}

		const auto tickStart = std::chrono::steady_clock::now();

		if (haveLastTick)
		{
			// The whole previous frame, start to start (what the frame rate is).
			profiler.Add(
				"frame", "Frame (wall, start to start)", std::chrono::duration<double, std::milli>(tickStart - lastTickStart).count());
		}

		lastTickStart = tickStart;
		haveLastTick = true;

		const bool profileCompleted = profiler.EndFrame();

		if (!profiler.GetHitch().empty() && Logging::GetDebugLevel() >= 2)
		{
			// Written off the frame thread: a synchronous dump would show up in the next frames.
			Logging::WriteDeferred(Logging::Level::Debug, profiler.GetHitch());
		}

		if (profileCompleted)
		{
			const auto& report = profiler.GetReport();
			std::cout << FrameProfiler::Summary(report, benchSteps.empty() ? 12 : 4);

			if (quitAfterProfile)
			{
				running = false;
				return false;
			}
		}

		RunDeferredCommands();

		// Upscaler features the settings now use but the device did not load: rebuilt with them, and
		// loaded from the start the next time.
		if (rebuildAllowed && !deviceLossPending && frameRenderer)
		{
			const auto capabilities = frameRenderer->GetUpscalerCapabilities();
			const std::uint32_t wanted = GetWantedUpscalerFeatures();
			auto* used = commandRegistry->FindVariable("engine_upscaler_features");

			// The vendor's library runs here at all.
			if (used && capabilities.LowLatency && static_cast<std::uint32_t>(used->GetInt()) != wanted)
			{
				used->SetInt(wanted);
			}

			if ((wanted & capabilities.OnDemand & ~upscalerFeatures) != 0u)
			{
				upscalerFeatures |= wanted;
				std::cout << "[Render] Loading upscaler features 0x" << std::hex << upscalerFeatures << std::dec << " (the device is rebuilt)\n";
				deviceRebuild = true;
				deviceLossPending = true;
			}
		}

		if (deviceLossPending)
		{
			RecoverRenderDevice();

			if (!running)
			{
				return false;
			}
		}

		if (!benchSteps.empty() && !profiler.IsCapturing())
		{
			AdvanceBench();

			if (!running)
			{
				return false;
			}
		}

		if (framePacing)
		{
			// Frame cap and GPU wait before input, so input is sampled as late as possible.
			FrameProfiler::Scope pacingScope(profiler, "Frame pacing");
			framePacing->BeginFrame();
		}

		if (frameRenderer)
		{
			FrameProfiler::Scope latencyScope(profiler, "Low-latency sleep");
			frameRenderer->BeginLatencyFrame();
		}

		PumpPlatformEvents();

		if (!running)
		{
			return false;
		}

		const double realDelta = MeasureRealDelta();

		DispatchInputActions();
		frameArena.BeginFrame(totalFrames + 1);
		gameHeld = (frozen && !std::exchange(frozenStep, false)) || startupFilmHeld;
		currentFrame = clock.Advance(realDelta);

		if (frozen || startupFilmHeld)
		{
			// Also for those who count real time.
			currentFrame.RealDelta = gameHeld ? 0.0 : clock.GetFixedDelta();
		}

		Update(realDelta);

		if (engineWindow && inputSystem)
		{
			DriveRumble(static_cast<float>(realDelta));

			// No OS call when unchanged; an image the window refuses falls back to the shape.
			const auto& image = inputSystem->GetCursorImage();

			if (!image || !engineWindow->SetCursorImage(*image))
			{
				engineWindow->SetCursorShape(inputSystem->GetCursorShape());
			}
		}

		{
			FrameProfiler::Scope scope(profiler, "Jobs and IO completions");

			if (jobSystem && jobSystem->IsRunning())
			{
				jobSystem->RunMainThreadJobs();
			}

			if (ioSystem && ioSystem->IsRunning())
			{
				ioSystem->PumpCompletions();
			}
		}
		profiler.Add("frame", "Tick (CPU, excluding the wait for the next frame)",
			std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tickStart).count());

		++totalFrames;

		if (statsInterval != 0 && totalFrames % statsInterval == 0)
		{
			PrintRenderStats();
		}

		UpdateFpsCounter(realDelta);

		if (config.MaxFrames != 0 && totalFrames >= config.MaxFrames)
		{
			running = false;
		}

		return running;
	}

	void SwimEngine::SaveUserConfig()
	{
		configDirtySeconds = 0.0;

		if (!commandRegistry || !commandRegistry->IsConfigDirty())
		{
			return;
		}

		if (const auto path = GetUserConfigPath(); !path.empty())
		{
			if (commandRegistry->SaveConfig(path))
			{
				commandRegistry->MarkConfigSaved();
			}
			else
			{
				std::cerr << "[Config] Could not write " << path.string() << '\n';
			}
		}
	}

	void SwimEngine::RunDeferredCommands()
	{
		// Timed lines (`after.seconds`): wall clock, so slow motion and load times do not stretch them.
		const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();

		for (std::size_t i = 0; i < timedCommands.size();)
		{
			if (timedCommands[i].first > now)
			{
				++i;
				continue;
			}

			const std::string line = timedCommands[i].second;
			timedCommands.erase(timedCommands.begin() + static_cast<std::ptrdiff_t>(i));

			try
			{
				commandRegistry->ParseAndDispatch(line);
			}
			catch (const std::exception& error)
			{
				std::cerr << "[Console] after.seconds: " << error.what() << '\n';
			}
		}

		// Deferred console lines (the `after` command) whose frame has come, in order.
		for (std::size_t i = 0; i < deferredCommands.size();)
		{
			if (deferredCommands[i].first > totalFrames)
			{
				++i;
				continue;
			}

			const std::string line = deferredCommands[i].second;
			deferredCommands.erase(deferredCommands.begin() + static_cast<std::ptrdiff_t>(i));

			try
			{
				commandRegistry->ParseAndDispatch(line);
			}
			catch (const std::exception& error)
			{
				std::cerr << "[Console] after: " << error.what() << '\n';
			}
		}
	}

	void SwimEngine::PumpPlatformEvents()
	{
		std::optional<FrameProfiler::Scope> eventsScope;
		eventsScope.emplace(profiler, "Platform events");
		platformSystem->PumpEvents(
			[this](const Swim::Platform::WindowEvent& event)
			{
				HandleWindowEvent(event);
			},
			[this](const Swim::Platform::InputEvent& event)
			{
				if (startupFilm && !startupFilmOver)
				{
					using Type = Swim::Platform::InputEventType;

					if (event.Type == Type::MouseButtonDown || event.Type == Type::KeyDown || event.Type == Type::GamepadButtonDown)
					{
						startupFilm->Skip(); // Once it is loaded.
					}

					return;
				}

				if (!inputSystem || !engineWindow || !config.PlatformInput || (event.Window != 0 && event.Window != engineWindow->GetId()))
				{
					return;
				}

				inputSystem->ProcessInputEvent(event);
			});
		eventsScope.reset();
	}

	double SwimEngine::MeasureRealDelta()
	{
		// Wall-clock delta (or a fixed one for deterministic runs).
		const auto now = std::chrono::steady_clock::now();
		double realDelta = config.FixedFrameDelta > 0.0 ? config.FixedFrameDelta : 0.0;

		if (config.FixedFrameDelta <= 0.0)
		{
			realDelta = havePreviousTime ? std::chrono::duration<double>(now - previousTime).count() : 1.0 / 60.0;
		}

		previousTime = now;
		havePreviousTime = true;
		return realDelta;
	}

	// What the game asked of the gamepad, to the one in the person's hands.
	void SwimEngine::DriveRumble(float seconds)
	{
		auto& input = gameInput ? *gameInput : *inputSystem;
		const auto level = input.AdvanceRumble(seconds);
		const float strength = rumbleStrength ? rumbleStrength->GetFloat() : 1.0f;
		const auto device = input.GetGamepadInUse();
		const bool still = gameHeld || stateMachine.Get() != EngineState::Playing || !inputSystem->HasFocus();
		const float low = still ? 0.0f : level.Low * strength;
		const float high = still ? 0.0f : level.High * strength;
		const bool felt = device != 0 && (low > 0.01f || high > 0.01f);
		auto& windows = platformSystem->GetWindowSystem();

		if (rumbling != 0 && (!felt || rumbling != device))
		{
			windows.SetGamepadRumble(rumbling, 0.0f, 0.0f, 0);
			rumbling = 0;
		}

		if (felt)
		{
			// Longer than a frame, so that it does not stutter; gone by itself should the frames stop.
			windows.SetGamepadRumble(device, low, high, 120);
			rumbling = device;
		}
	}

	void SwimEngine::DispatchInputActions()
	{
		inputSystem->AdvanceFrame();

		if (feedGameInput)
		{
			feedGameInput();
		}

		actionMap->SetContextActive(actionMap->GetTextContext(), textInputActive || (console && console->IsOpen()));
		actionMap->Update(gameInput ? *gameInput : *inputSystem,
			[this](std::string_view line)
			{
				try
				{
					commandRegistry->ParseAndDispatch(line);
				}
				catch (const std::exception& error)
				{
					std::cerr << "[Input] " << line << ": " << error.what() << '\n';
				}
			});
	}

	void SwimEngine::SetFrozen(bool value)
	{
		frozen = value;
		frozenStep = false;

		if (audioSystem)
		{
			audioSystem->SetHeld(value);
		}
	}

	void SwimEngine::StepFrozen()
	{
		frozenStep = frozen;
	}

	void SwimEngine::UpdateFpsCounter(double realDelta)
	{
		fpsTimeAccumulator += realDelta;
		++fpsFrameCounter;

		if (fpsTimeAccumulator >= 1.0)
		{
			fps = static_cast<int>(static_cast<double>(fpsFrameCounter) / fpsTimeAccumulator);

			if (ownsWindow && engineWindow && windowTitle.empty())
			{
				engineWindow->SetTitle(GetWindowTitle() + " | " + std::to_string(fps) + " FPS");
			}

			fpsTimeAccumulator = 0.0;
			fpsFrameCounter = 0;
		}
	}

	void SwimEngine::Update(double realDelta)
	{
		// Settings are written shortly after they change, so a crash keeps them.
		if (commandRegistry && commandRegistry->IsConfigDirty())
		{
			configDirtySeconds += realDelta;

			if (configDirtySeconds >= 1.0)
			{
				SaveUserConfig();
			}
		}

		// Deferred scene switches and Stop resets apply before anything reads the scene.
		std::optional<FrameProfiler::Scope> zone;
		zone.emplace(profiler, "Scene begin frame");

		if (loadingScreen && !gameHeld)
		{
			loadingScreen->Update(realDelta);
		}

		// With a renderer, the moved-transform list is restarted right after each extraction reads
		// it (pipelined at the start of the tick, otherwise at its end), so moves made anywhere
		// between two extractions, in or between ticks, reach the GPU scene.
		sceneSystem->BeginFrame(!frameRenderer);
		const auto& activeScene = sceneSystem->GetActiveScene();
		Scene* scene = activeScene.get();

		zone.emplace(profiler, "Renderer begin frame (collect)");

		if (frameRenderer)
		{
			frameRenderer->BeginFrame();
		}

		// Pipelined: the frame simulated last tick is extracted and starts rendering on its
		// job, and this tick's simulation runs beside it (scene switches above, and everything
		// else that touches the renderer, happen while no frame renders).
		const bool pipelined = config.PipelinedRendering && frameRenderer;

		// Not the first tick of another scene: what was simulated belongs to the one before (its
		// camera, its UI), and would show over this one's objects. The last picture stays instead.
		if (pipelined && pipelineSimulated && pipelineScene == sceneSystem->GetEnterCount())
		{
			if (renderBridge->GetAttached() != scene)
			{
				renderBridge->Attach(scene, sceneSystem->GetActiveSceneId().GetValue());
			}

			zone.emplace(profiler, "Render bridge (extraction, lights, probes)");
			renderBridge->Update();

			if (scene)
			{
				scene->BeginFrameTransformTracking();
			}

			if (shaderHotReload)
			{
				shaderHotReload->Update();
			}

			zone.reset();
			StartPipelinedRender(realDelta);
		}

		zone.emplace(profiler, "UI sync and input");

		SyncUi(scene, realDelta);

		if (beforeGameplay)
		{
			beforeGameplay(realDelta);
		}

		zone.reset();
		// Fixed steps: behaviours, then one physics step each (collision callbacks follow).
		for (std::uint32_t step = 0; step < (gameHeld ? 0u : currentFrame.FixedSteps); ++step)
		{
			FixedUpdate(tickCounter);
			tickCounter = tickCounter % 1000 + 1;
		}

		zone.emplace(profiler, "Physics interpolation");

		if (scene && physicsSystem && scene->GetPhysicsWorld())
		{
			scene->UpdatePhysics(*physicsSystem, static_cast<float>(currentFrame.Alpha));
		}

		zone.emplace(profiler, "Behaviours (update)");

		if (!gameHeld)
		{
			sceneSystem->Update(currentFrame.ScaledDelta);
		}

		zone.emplace(profiler, "Camera components");
		ApplyCameraComponents();

		if (afterGameplay)
		{
			afterGameplay();
		}

		auto& camera = cameraSystem->GetCamera();

		if (audioSystem)
		{
			zone.emplace(profiler, "Audio");
			AudioListener listener;
			listener.Position = camera.GetPosition();
			listener.Forward = camera.GetForward();
			listener.Up = camera.GetUp();
			audioSystem->Update(realDelta, listener);
		}

		if (shaderHotReload && !pipelined)
		{
			shaderHotReload->Update();
		}

		zone.reset();

		if (pipelined)
		{
			JoinPipelinedRender();
			pipelineSimulated = true;
			pipelineScene = sceneSystem->GetEnterCount();
			return;
		}

		if (!frameRenderer)
		{
			if (uiRuntime)
			{
				uiRuntime->Finish(static_cast<float>(gameHeld ? 0.0 : realDelta));
			}

			return;
		}

		if (renderBridge->GetAttached() != scene)
		{
			renderBridge->Attach(scene, sceneSystem->GetActiveSceneId().GetValue());
		}

		zone.emplace(profiler, "Render bridge (extraction, lights, probes)");
		renderBridge->Update();

		if (scene)
		{
			scene->BeginFrameTransformTracking();
		}

		zone.reset();
		RenderFrame(realDelta);
	}

	void SwimEngine::SyncUi(Scene* scene, double realDelta)
	{
		// Camera aspect and the UI view (canvases route this frame's input before gameplay
		// reads it, so behaviours can see whether the UI took the pointer).
		auto& camera = cameraSystem->GetCamera();

		if (const auto fixed = frameRenderer ? frameRenderer->GetSceneSize() : std::nullopt; fixed && (*fixed)[0] && (*fixed)[1])
		{
			camera.SetAspect(static_cast<float>((*fixed)[0]) / static_cast<float>((*fixed)[1])); // Video export.
		}
		else if (surfaceWidth && surfaceHeight)
		{
			// Of the part of the window the scene is drawn in.
			const PixelRect area = cameraSystem->GetMainViewportPixels();
			camera.SetAspect(area.Width && area.Height ? static_cast<float>(area.Width) / static_cast<float>(area.Height)
													   : static_cast<float>(surfaceWidth) / static_cast<float>(surfaceHeight));
		}

		UiRuntime::ViewDesc uiView;
		uiView.Camera.View = camera.GetViewRowMajor();
		uiView.Camera.Projection = camera.GetProjectionRowMajor();
		uiView.Camera.ViewportWidth = static_cast<float>(surfaceWidth);
		uiView.Camera.ViewportHeight = static_cast<float>(surfaceHeight);
		uiView.DpiScale = engineWindow ? engineWindow->GetDpiScale() : 1.0f;

		if (uiRuntime)
		{
			uiRuntime->Sync(scene, uiView);

			if (consoleOverlay && consoleOverlayEnabled)
			{
				consoleOverlay->BeforeInput(engineWindow || injectedInput ? inputSystem.get() : nullptr);
			}

			const auto* heard = gameInput ? gameInput : inputSystem.get();
			uiRuntime->ApplyInput((engineWindow || injectedInput || gameInput) && !gameHeld ? heard : nullptr, static_cast<float>(realDelta));

			if (consoleOverlay && consoleOverlayEnabled)
			{
				consoleOverlay->AfterInput();
			}

			UpdateTextInput();
		}
	}

	// What RenderFrame hands the renderer, owned for as long as the frame renders (a
	// pipelined frame renders on its job while the next one is simulated).
	struct SwimEngine::PreparedFrame
	{
		RenderFrameInput Input;
		std::vector<UiDrawItem> Ui; // Pipelined: the UI items, copied (the next frame rebuilds them).
		std::vector<std::shared_ptr<const std::vector<Swim::UI::UiPaintQuad>>> UiPaint; // Pipelined: each item's paint (UiDrawItem::Painted).
		std::optional<double> RenderMilliseconds; // Set when the render succeeded.
	};

	void SwimEngine::RenderFrame(double realDelta)
	{
		const auto frame = PrepareRender(realDelta);
		SubmitRender(*frame);
		FinishRender(*frame);
	}

	std::unique_ptr<SwimEngine::PreparedFrame> SwimEngine::PrepareRender(double realDelta)
	{
		std::optional<FrameProfiler::Scope> zone;
		cameraSystem->RunLateUpdate();
		auto& camera = cameraSystem->GetCamera();
		zone.emplace(profiler, "UI layout and paint");
		std::span<const UiDrawItem> ui;

		if (uiRuntime)
		{
			ui = uiRuntime->Finish(static_cast<float>(gameHeld ? 0.0 : realDelta));
			UpdateTextInput(); // A field focused during the update takes text from now on.
		}

		zone.emplace(profiler, "Render prepare (extraction)");

		auto prepared = std::make_unique<PreparedFrame>();
		RenderFrameInput& input = prepared->Input;
		auto& render = input.Camera;
		render.View = camera.GetViewRowMajor();
		render.Projection = camera.GetProjectionRowMajor();
		render.Position = ToArray(camera.GetPosition());
		render.Forward = ToArray(camera.GetForward());
		render.Right = ToArray(camera.GetRight());
		render.Up = ToArray(camera.GetUp());
		render.VerticalFov = glm::radians(camera.GetFieldOfView());
		render.Aspect = camera.GetAspect();
		render.Near = camera.GetNearPlane();
		render.Far = camera.GetFarPlane();
		render.Cut = cameraSystem->ConsumeCameraCut();
		input.Viewport = cameraSystem->GetMainViewport();
		input.DisplayRefreshRate = windowSettings ? windowSettings->GetRefreshRate() : 0.0f;
		input.DeltaTime = static_cast<float>(frozen ? currentFrame.RealDelta : realDelta);
		input.SimulationDeltaTime = static_cast<float>(clock.GetDelta(SimulationDomain::Particles, currentFrame));
		input.ShadowCasters = renderBridge->GetShadowCasters();
		input.ReflectionProbes = renderBridge->GetReflectionProbes();
		input.ReflectionMovers = renderBridge->GetReflectionMovers();
		input.PlanarReflectors = renderBridge->GetPlanarReflectors();
		input.Ui = ui;
		input.GlyphAtlas = uiRuntime ? &uiRuntime->GetAtlas() : nullptr;

		if (captureSequenceDone < captureSequenceCount && totalFrames >= captureSequenceStart && pendingCapture.empty())
		{
			char name[32];
			std::snprintf(name, sizeof(name), "_%03u.ppm", captureSequenceDone++);
			pendingCapture = captureSequencePrefix + name;
		}

		const bool finalFrame = config.MaxFrames != 0 && totalFrames + 1 >= config.MaxFrames;
		input.Capture = !pendingCapture.empty() || (finalFrame && !config.CapturePath.empty());
		input.CaptureScene = !pendingCapture.empty() && pendingCaptureScene;


		frameRenderer->ExtractFeatures();

		if (config.PipelinedRendering)
		{
			prepared->Ui.assign(input.Ui.begin(), input.Ui.end());
			input.Ui = prepared->Ui;

			// The documents are painted here, on this thread: the next tick's update changes them
			// (layout, text, nodes) while this frame renders on its job, so the job draws copies.
			if (input.GlyphAtlas)
			{
				zone.emplace(profiler, "UI paint (pipelined copy)");
				prepared->UiPaint.resize(prepared->Ui.size());
				std::vector<UiPaintCopy> copies;
				copies.reserve(prepared->Ui.size());

				for (std::size_t i = 0; i < prepared->Ui.size(); ++i)
				{
					auto& item = prepared->Ui[i];

					if (item.Document && item.Opacity > 0.0f)
					{
						const auto ahead = std::find_if(uiPaintAhead.begin(), uiPaintAhead.end(),
							[&](const UiPaintCopy& copy) { return copy.Document == item.Document; });

						if (ahead != uiPaintAhead.end())
						{
							auto copy = std::static_pointer_cast<const std::vector<Swim::UI::UiPaintQuad>>(ahead->Quads);
							copies.push_back(*ahead);
							item.Painted = std::span<const Swim::UI::UiPaintQuad>(*copy);
							item.PaintRevision = ahead->Revision;
							prepared->UiPaint[i] = std::move(copy);
							continue;
						}

						item.Document->EnsureLayout();
						const auto& quads = item.Document->Paint(*input.GlyphAtlas, GlyphWork());
						const auto revision = item.Document->GetPaintRevision();
						// Paint revisions are unique across documents, so a match is this paint.
						const auto kept = std::find_if(uiPaintCopies.begin(), uiPaintCopies.end(),
							[&](const UiPaintCopy& copy) { return copy.Document == item.Document && copy.Revision == revision; });
						auto copy = kept != uiPaintCopies.end()
							? std::static_pointer_cast<const std::vector<Swim::UI::UiPaintQuad>>(kept->Quads)
							: std::make_shared<const std::vector<Swim::UI::UiPaintQuad>>(quads);
						copies.push_back({ item.Document, revision, copy });
						item.Painted = std::span<const Swim::UI::UiPaintQuad>(*copy);
						item.PaintRevision = revision;
						prepared->UiPaint[i] = std::move(copy);
					}
				}

				uiPaintCopies = std::move(copies);
				uiPaintAhead.clear();

				zone.reset();
			}
		}

		return prepared;
	}

	void SwimEngine::SubmitRender(PreparedFrame& frame)
	{
		auto& input = frame.Input;

		try
		{
			const auto renderStart = std::chrono::steady_clock::now();

			if (simulateDeviceLoss)
			{
				simulateDeviceLoss = false;

				if (renderDevice)
				{
					renderDevice->GetDevice().SimulateLoss(); // For real, as far as the engine can tell.
				}

				throw Swim::Rhi::DeviceLostError();
			}

			const bool rendered = frameRenderer->Render(input);

			if (framePacing)
			{
				framePacing->EndFrame();
			}

			frame.RenderMilliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - renderStart).count();

			if (rendered && input.Capture)
			{
				const auto path = !pendingCapture.empty() ? pendingCapture : std::filesystem::path(config.CapturePath);

				if (frameRenderer->WriteCapture(path))
				{
					std::cout << "[Render] Captured " << frameRenderer->GetCaptureWidth() << "x" << frameRenderer->GetCaptureHeight()
							  << " to " << path.string() << '\n';
				}
				else
				{
					std::cerr << "[Render] Could not write the capture to " << path.string() << '\n';
				}

				pendingCapture.clear();
				pendingCaptureScene = false;
			}

			failedFrames = 0;
		}
		catch (const std::exception& error)
		{
			// A lost device is recreated at the start of the next tick (RecoverRenderDevice).
			if (dynamic_cast<const Swim::Rhi::DeviceLostError*>(&error) && renderDevice)
			{
				if (!deviceLossPending)
				{
					std::cerr << "[Render] Device lost: " << error.what() << '\n';
					LogDeviceLoss(renderDevice->GetDevice());
				}

				deviceLossPending = true;
				return;
			}

			// One bad frame (a broken camera, a bad edit) is skipped; only a renderer that keeps
			// failing stops the engine. Each new message is logged once.
			++failedFrames;

			if (error.what() != lastFrameError)
			{
				lastFrameError = error.what();
				std::cerr << "[Render] Frame failed (skipped): " << lastFrameError << '\n';

				if (dynamic_cast<const Swim::Rhi::DeviceLostError*>(&error) && renderDevice)
				{
					LogDeviceLoss(renderDevice->GetDevice());
				}
			}

			if (failedFrames >= MaxFailedFrames)
			{
				std::cerr << "[Render] " << failedFrames << " frames in a row failed; stopping\n";
				running = false;
			}
		}
	}

	void SwimEngine::FinishRender(const PreparedFrame& frame)
	{
		if (frame.RenderMilliseconds)
		{
			profiler.Add("cpu", "Render (renderer CPU total)", *frame.RenderMilliseconds);
			RecordFrameProfile(0.0);
		}
	}

	void SwimEngine::DeferRender(std::function<void()> change)
	{
		if (renderInFlight)
		{
			deferredRender.push_back(std::move(change));
		}
		else
		{
			change();
		}
	}

	void SwimEngine::StartPipelinedRender(double realDelta)
	{
		renderingFrame = PrepareRender(realDelta);

		if (config.PipelinedWait == PipelinedGpuWait::BeforeLaunch)
		{
			FrameProfiler::Scope scope(profiler, "Wait for the GPU (before the render)");
			frameRenderer->WaitForFrameSlot();
		}

		FrameProfiler::Scope launch(profiler, "Render launch");
		renderInFlight = true;
		frameRenderer->SetRenderInFlight(true); // The libraries stage their changes until the join.

		if (jobSystem && jobSystem->IsRunning())
		{
			renderJob = jobSystem->ScheduleBlocking(
				[this]
				{
					SubmitRender(*renderingFrame);
				},
				Swim::Jobs::JobPriority::High);
		}
		else
		{
			SubmitRender(*renderingFrame); // No job system: in order, as unpipelined.
		}

		PipelineCheck::SetSimulating(true);
	}

	Swim::Text::GlyphAtlas::ParallelFor SwimEngine::GlyphWork()
	{
		return !jobSystem || !jobSystem->IsRunning() ? Swim::Text::GlyphAtlas::ParallelFor{}
						  : [this](std::size_t count, const std::function<void(std::size_t)>& body)
		{
			jobSystem->ParallelFor(count, 1,
				[&](std::size_t begin, std::size_t end, std::uint32_t)
				{
					for (std::size_t i = begin; i < end; ++i)
					{
						body(i);
					}
				},
				Swim::Jobs::JobPriority::High);
		};
	}

	void SwimEngine::PaintUiAhead()
	{
		// SWIM_UI_PAINT_AHEAD=0 paints each frame's UI before its render instead.
		static const bool enabled = []
		{
			const char* value = std::getenv("SWIM_UI_PAINT_AHEAD");
			return !value || std::strcmp(value, "0") != 0;
		}();
		uiPaintAhead.clear();

		if (!enabled || !uiRuntime || !renderingFrame || renderingFrame->Ui.empty())
		{
			return;
		}

		FrameProfiler::Scope scope(profiler, "UI paint ahead (during the render)");
		auto& atlas = uiRuntime->GetAtlas();
		// The render reads the atlas while it uploads new glyphs; painting may add some.
		std::scoped_lock lock(frameRenderer->GetGlyphAtlasMutex());

		for (const auto& item : renderingFrame->Ui)
		{
			if (!item.Document || item.Opacity <= 0.0f)
			{
				continue;
			}

			item.Document->EnsureLayout();
			const auto& quads = item.Document->Paint(atlas, GlyphWork());
			const auto revision = item.Document->GetPaintRevision();
			const auto kept = std::find_if(uiPaintCopies.begin(), uiPaintCopies.end(),
				[&](const UiPaintCopy& copy) { return copy.Document == item.Document && copy.Revision == revision; });
			std::shared_ptr<const void> copy = kept != uiPaintCopies.end() ? kept->Quads
																			: std::make_shared<const std::vector<Swim::UI::UiPaintQuad>>(quads);
			uiPaintAhead.push_back({ item.Document, revision, std::move(copy) });
		}
	}

	void SwimEngine::JoinPipelinedRender()
	{
		if (!renderInFlight)
		{
			return;
		}

		PipelineCheck::SetSimulating(false);

		if (renderJob)
		{
			PaintUiAhead();
			FrameProfiler::Scope scope(profiler, "Wait for the pipelined render");
			jobSystem->Wait(renderJob);
			renderJob = {};
		}

		if (framePacing)
		{
			framePacing->NoteSubmitted();
		}

		std::optional<FrameProfiler::Scope> finish;
		finish.emplace(profiler, "Render finish (join)");
		renderInFlight = false;
		frameRenderer->SetRenderInFlight(false); // Applies the staged library changes, publishes the stats.
		FinishRender(*renderingFrame);
		renderingFrame.reset();
		auto changes = std::move(deferredRender);
		deferredRender.clear();

		for (auto& change : changes)
		{
			change();
		}

		finish.reset();

		if (config.PipelinedWait == PipelinedGpuWait::AtJoin)
		{
			FrameProfiler::Scope scope(profiler, "Wait for the GPU (at the join)");
			const auto before = std::chrono::steady_clock::now();
			frameRenderer->WaitForFrameSlot(); // For the next frame.

			if (framePacing)
			{
				if (const auto& stats = frameRenderer->GetStats(); stats.GpuTimingsAvailable)
				{
					framePacing->NoteGpuTime(stats.GpuMilliseconds);
				}

				framePacing->NoteFrameSlot(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - before).count());
			}
		}
	}

	void SwimEngine::FixedUpdate(unsigned int tickThisSecond)
	{
		{
			FrameProfiler::Scope scope(profiler, "Behaviours (fixed update)");
			sceneSystem->FixedUpdate(tickThisSecond);
		}
		FrameProfiler::Scope scope(profiler, "Physics step");
		const auto& scene = sceneSystem->GetActiveScene();

		if (scene && physicsSystem && !sceneSystem->IsLoading())
		{
			scene->FixedUpdatePhysics(*physicsSystem, static_cast<float>(currentFrame.FixedDelta));
		}
	}

	void SwimEngine::AdvanceBench()
	{
		const auto run = [this](const std::string& line)
		{
			if (line.empty())
			{
				return;
			}

			try
			{
				commandRegistry->ParseAndDispatch(line);
			}
			catch (const std::exception& error)
			{
				std::cerr << "[Bench] " << line << ": " << error.what() << '\n';
			}
		};
		run(benchRestore);
		benchRestore.clear();

		while (benchNext < benchSteps.size())
		{
			const auto step = benchSteps[benchNext++];
			run(step.Command);

			if (!step.Label.empty())
			{
				benchRestore = step.Restore;
				profiler.Begin(benchWarmup, benchFrames, benchCsv, step.Label);
				std::cout << "[Bench] " << benchNext << "/" << benchSteps.size() << ": " << step.Label << '\n';
				return;
			}
		}

		std::cout << "[Bench] done: " << benchCsv.string() << '\n';
		benchSteps.clear();
		benchNext = 0;

		if (benchQuit)
		{
			running = false;
		}
	}

	void SwimEngine::RecordFrameProfile(double)
	{
		if (!frameRenderer)
		{
			return;
		}

		const auto& stats = frameRenderer->GetStats();

		for (const auto& phase : stats.CpuPhases)
		{
			profiler.Add("render", phase.Name, phase.Milliseconds);
		}

		for (const auto& phase : stats.RecordPhases)
		{
			profiler.Add("render", phase.Name, phase.Milliseconds);
		}

		for (const auto& pass : stats.RecordPasses)
		{
			profiler.Add("record", pass.Name, pass.Milliseconds);
		}

		for (const auto& phase : stats.FeaturePhases)
		{
			profiler.Add("feature", phase.Name, phase.Milliseconds);
		}

		double gpu = 0.0;

		for (const auto& pass : stats.GpuPasses)
		{
			profiler.Add("gpu", pass.Name, pass.Milliseconds);
			gpu += pass.Milliseconds;
		}

		if (stats.GpuTimingsAvailable)
		{
			profiler.Add("frame", "GPU (first begin to last end)", gpu);
		}

		if (renderDevice && !renderDevice->IsHeadless())
		{
			const auto& present = renderDevice->GetPresentStats();
			profiler.Add("frame", present.Async ? "Present call (present thread)" : "Present call (main thread)", present.CallMilliseconds);
			profiler.Add("frame", "Waited for the previous present", present.WaitMilliseconds);
		}
	}

	void SwimEngine::RecoverRenderDevice()
	{
		deviceLossPending = false;
		const bool rebuild = std::exchange(deviceRebuild, false);

		if (!rebuild && ++deviceRecoveries > MaxDeviceRecoveries)
		{
			std::cerr << "[Render] The device was lost " << deviceRecoveries << " times; stopping\n";
			running = false;
			return;
		}

		if (rebuild)
		{
			std::cout << "[Render] Rebuilding the device\n";
		}
		else
		{
			std::cerr << "[Render] Recovering from device loss (" << deviceRecoveries << "/" << MaxDeviceRecoveries << ")\n";
		}

		const auto started = std::chrono::steady_clock::now();
		std::string sceneName;
		// The new renderer starts with the settings the game chose for the old one.
		std::optional<RenderSettings> settings;

		// As at exit: finish queued jobs, retire the GPU work once (a lost device still throws),
		// and detach the bridge before the scenes and their registries go.
		if (jobSystem && jobSystem->IsRunning())
		{
			jobSystem->RunMainThreadJobs();
			jobSystem->WaitForAll();
		}

		try
		{
			if (renderDevice)
			{
				renderDevice->WaitIdle();
			}
		}
		catch (const std::exception&)
		{
		}

		if (renderBridge)
		{
			renderBridge->Detach();
		}

		if (sceneSystem)
		{
			sceneName = sceneSystem->GetActiveSceneName();
			// Scenes own GPU handles (meshes, materials, features): they go before the renderer.
			sceneSystem->ReleaseScenes();
		}

		// After the scenes: each puts back the settings its own look replaced as it leaves, and
		// takes them again when it is rebuilt (taken before, a look would become the new default).
		if (frameRenderer)
		{
			settings = frameRenderer->GetSettings();
		}

		try
		{
			// Native children of a lost device are destroyed without throwing (the RHI contract);
			// the pipeline cache is not saved from a lost device.
			renderBridge.reset();
			renderToggles.reset();
			loadingScreen.reset();
			consoleOverlay.reset();
			console.reset();
			uiRuntime.reset();
			renderServices = {};

			if (framePacing)
			{
				framePacing->SetDevice(nullptr);
			}

			if (renderQuality)
			{
				renderQuality->SetSettings(nullptr);
			}

			shaderHotReload.reset();
			frameRenderer.reset();
			renderDevice.reset();
		}
		catch (const std::exception& error)
		{
			std::cerr << "[Render] Teardown after device loss: " << error.what() << '\n';
		}

		if (InitRenderer() != 0)
		{
			std::cerr << "[Render] Could not recreate the renderer after device loss; stopping\n";
			running = false;
			return;
		}

		if (settings)
		{
			frameRenderer->GetSettings() = *settings;
		}

		renderToggles = std::make_unique<RenderToggles>(frameRenderer.get());
		renderServices.Toggles = renderToggles.get();
		renderServices.Profiler = &profiler;
		UpdateSurfaceSize();

		if (sceneSystem)
		{
			sceneSystem->RebuildScenes(sceneName);
		}

		cameraSystem->RequestCameraCut();
		failedFrames = 0;
		lastFrameError.clear();
		(rebuild ? std::cout : std::cerr) << (rebuild ? "[Render] Rebuilt in " : "[Render] Recovered in ")
										  << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count() << " ms\n";
	}

	// Exit's renderer teardown, after the scenes: the bridge, the UI, the renderer, then the
	// device (its pipeline cache saved first).
	void SwimEngine::ReleaseRenderer()
	{
		renderBridge.reset();
		renderToggles.reset();
		loadingScreen.reset();
		consoleOverlay.reset();
		console.reset();
		uiRuntime.reset();
		renderServices = {};
		if (framePacing)
		{
			framePacing->SetDevice(nullptr);
		}

		if (renderQuality)
		{
			renderQuality->SetSettings(nullptr);
		}

		shaderHotReload.reset();
		frameRenderer.reset();

		if (renderDevice && platformSystem)
		{
			SavePipelineCacheFile(renderDevice->GetDevice(),
				platformSystem->GetFileSystem().GetCacheRoot() / PipelineCacheFileName(renderDevice->GetDevice()));
		}

		renderDevice.reset();
	}

	int SwimEngine::Exit()
	{
		if (!started)
		{
			return 0;
		}

		started = false;
		running = false;

		if (driverProfile.joinable())
		{
			driverProfile.join(); // It looks at the film.
		}

		startupFilm.reset();
		unusedFilm.reset();
		JoinPipelinedRender();
		pipelineSimulated = false;
		int firstError = 0;

		// Before scenes exit: their variables are still registered and get saved.
		SaveUserConfig();

		const auto record = [&firstError](std::string_view name, int result)
		{
			if (result != 0)
			{
				ReportLifecycleFailure("Exit", name, result);
				firstError = firstError ? firstError : result;
			}
		};

		// Drain IO first while every consumer and its completion callback target is alive.
		if (ioSystem && ioSystem->IsRunning())
		{
			ioSystem->Shutdown(Swim::IO::IoShutdownMode::Drain);
		}

		if (jobSystem && jobSystem->IsRunning())
		{
			jobSystem->RunMainThreadJobs();
			jobSystem->WaitForAll();
		}

		// Consumers before the services they reference: scenes, then the render bridge
		// (it releases the scenes' GPU objects), the UI, the renderer and the device.
		if (renderDevice)
		{
			renderDevice->WaitIdle();
		}

		if (renderBridge)
		{
			renderBridge->Detach(); // Before the scenes (and their registries) go.
		}

		if (sceneSystem)
		{
			record("SceneSystem", sceneSystem->Exit());
		}

		if (gameEnd)
		{
			gameEnd();
		}

		ReleaseRenderer();

		if (assetSystem && assetSystem->IsRunning())
		{
			assetSystem->Shutdown();
		}

		assetSystem.reset();

		if (physicsSystem)
		{
			record("PhysicsSystem", physicsSystem->Exit());
		}

		physicsSystem.reset();
		windowSettings.reset();
		framePacing.reset();
		renderQuality.reset();
		shaderTweaks.reset();
		audioSystem.reset();
		commandRegistry.reset();
		actionMap.reset();
		inputSystem.reset();
		ioSystem.reset();

		if (jobSystem)
		{
			jobSystem->Shutdown(Swim::Jobs::JobShutdownMode::Drain);
			jobSystem.reset();
		}

		engineWindow.reset();

		if (platformSystem)
		{
			platformSystem->Shutdown();
		}

		return firstError;
	}

} // namespace Engine
