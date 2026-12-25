#pragma once

#include "Engine/Assets/AssetSystem.h"
#include "Engine/Commands/CommandRegistry.h"
#include "Engine/EngineConfig.h"
#include "Engine/EngineState.h"
#include "Engine/IO/AsyncIoService.h"
#include "Engine/Input/ActionMap.h"
#include "Engine/Input/InputSystem.h"
#include "Engine/Jobs/JobSystem.h"
#include "Engine/Machine.h"
#include "Engine/Memory/FrameArena.h"
#include "Engine/Platform/PlatformSystem.h"
#include "Engine/Components/Tags.h"
#include "Engine/Runtime/FrameProfiler.h"
#include "Engine/Runtime/RenderToggles.h"
#include "Engine/Runtime/EngineStateMachine.h"
#include "Engine/Runtime/SimulationClock.h"
#include "Engine/Systems/Physics/PhysicsSystem.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Text/GlyphAtlas.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <thread>
#include <string>
#include <string_view>
#include <vector>

namespace Engine
{

	class RuntimeConsole;
	class LoadingScreen;
	class RuntimeConsoleOverlay;
	class CameraSystem;
	class FrameRenderer;
	class RenderDevice;
	class Scene;
	class SceneRenderBridge;
	class SceneSystem;
	class UiLibrary;
	class UiRuntime;
	class WindowSettings;
	class FramePacing;
	class StartupFilm;
	class AudioSystem;
	class RenderQuality;
	class ShaderHotReload;
	class ShaderTweaks;

	// The engine runtime (Phase 22/23). Owns the platform window, the core services
	// (jobs, async IO, assets, frame memory, input, commands), the engine state machine
	// (Playing / Paused / Stopped) and the simulation clock (pause, time scale, single
	// steps, a fixed physics rate), physics, the main camera, the modern renderer
	// (RenderDevice + FrameRenderer + the scene render bridge), the UI runtime and the
	// scene system.
	//
	// One frame: pump platform events -> advance input -> advance the clock -> scene
	// BeginFrame (deferred scene switch / Stop reset) -> renderer BeginFrame (previous GPU
	// frame retired) -> UI canvases + input routing -> fixed steps (behaviours, then the
	// physics step with collision callbacks) -> physics interpolation -> Update ->
	// camera components -> render bridge -> UI draw list -> render + present.
	//
	// The renderer is Vulkan through the RHI; there is no OpenGL path and no editor.
	class SwimEngine : public Machine
	{

	  public:

		explicit SwimEngine(EngineConfig config = {});

		~SwimEngine() override;

		SwimEngine(const SwimEngine&) = delete;

		SwimEngine& operator=(const SwimEngine&) = delete;

		// Awake + Init; non-zero (after cleaning up) on failure.
		int Start();

		// Runs frames until the window closes, Quit is called or MaxFrames elapse; then Exit.
		int Run();

		// Runs exactly one frame (tests and tools). False once the engine should stop.
		bool Tick();

		void Quit() { running = false; }

		// Asked when the window's close button is pressed; false keeps running (an application
		// with unsaved work asks first, and calls Quit itself). Empty: closing quits.
		void SetCloseRequest(std::function<bool()> request) { closeRequest = std::move(request); }

		// Off: the main camera is the application's, whatever CameraComponents the scene has (an
		// editor looking around in a scene that is not running).
		void SetCameraComponentsEnabled(bool enabled) { cameraComponents = enabled; }

		// Shows this in the window's title bar instead of the engine's own line.
		void SetWindowTitle(std::string title);

		// Runs once a frame, in every engine state, after the input was read and before any
		// gameplay (fixed steps, behaviours): where a tool built around the engine does its work.
		void SetBeforeGameplay(std::function<void(double realDelta)> work) { beforeGameplay = std::move(work); }

		// Runs once a frame after the scene's update and its cameras, before sound and picture.
		void SetAfterGameplay(std::function<void()> work) { afterGameplay = std::move(work); }

		// What the game's interface and actions hear instead of the window's input (null: that
		// one). `feed` runs once a frame, right after the window's input was read, and moves it on.
		void SetGameInput(Swim::Input::InputSystem* input, std::function<void()> feed = {})
		{
			gameInput = input;
			feedGameInput = std::move(feed);
		}

		// Holds the game completely: no scene runs, no matter whether it counts real or simulated
		// time, and its interface, effects and sound stand still. The picture is still drawn.
		// Not the same as EngineState::Paused, which a game takes part in (its pause menu moves).
		void SetFrozen(bool value);

		bool IsFrozen() const { return frozen; }

		// Lets a frozen game run for one frame of the fixed step's length.
		void StepFrozen();

		// A change to the renderer (meshes, materials, features, settings) from gameplay: runs
		// at once, or with EngineConfig::PipelinedRendering while a frame renders on its job,
		// once that frame is done (before the next frame is extracted). Main thread.
		void DeferRender(std::function<void()> change);

		// A pipelined frame is rendering on its job (the simulation runs beside it).
		bool IsRenderInFlight() const { return renderInFlight; }

		// Per-frame CPU zones, renderer phases and GPU passes (the `profile` command).
		FrameProfiler& GetProfiler() { return profiler; }

		// True once a "camera" command placed the main camera.
		bool IsCameraPlacedByCommand() const { return cameraLocked; }

		int Awake() override;

		int Init() override;

		void Update(double dt) override;

		void FixedUpdate(unsigned int tickThisSecond) override;

		int Exit() override;

		static EngineConfigParseResult ParseStartingEngineArgs(int argc, char** argv);

		const EngineConfig& GetConfig() const { return config; }

		GraphicsBackend GetGraphicsBackend() const { return graphicsBackend; }

		PhysicsBackend GetPhysicsBackend() const { return physicsBackend; }

		int GetFPS() const { return fps; }

		std::uint64_t GetFrameCount() const { return totalFrames; }

		// Engine state (Playing / Paused / Stopped) and time.
		EngineStateMachine& GetStateMachine() { return stateMachine; }

		EngineState GetEngineState() const { return stateMachine.Get(); }

		SimulationClock& GetClock() { return clock; }

		const SimulationFrame& GetTime() const { return currentFrame; }

		Swim::Platform::PlatformSystem& GetPlatformSystem() { return *platformSystem; }

		Swim::Platform::Window* GetWindow() { return engineWindow.get(); }

		Swim::Input::InputSystem* GetInputSystem() { return inputSystem.get(); }

		// Rebindable actions (bind/unbind/bind_list/bind_reset; saved in the user config).
		Swim::Input::ActionMap* GetActions() { return actionMap.get(); }

		Swim::Commands::CommandRegistry* GetCommandRegistry() { return commandRegistry.get(); }

		// Before Start: registers the game's own commands and variables once the registry
		// exists, before the user config and the startup commands (--exec) run, so saved
		// game variables load and startup commands can use them.
		void SetGameCommands(std::function<void(Swim::Commands::CommandRegistry&)> setup) { gameCommands = std::move(setup); }

		// The compiled shaders of a game (cmake/SwimGame.cmake, swim_add_game_shader): a folder with
		// Shaders/ and Shaders.txt, the list of them. Asked again after a build it takes the new ones; an
		// empty path: none. An exported game has them in its pack and needs no call.
		void SetGameShaders(const std::filesystem::path& folder);

		// While the engine ends: the last scene was left, and sound, commands and the renderer are
		// still there. For what a game keeps beside its scenes.
		void SetGameEnd(std::function<void()> end) { gameEnd = std::move(end); }

		RuntimeConsole* GetConsole() { return console.get(); }

		UiLibrary& GetUiLibrary() { return *uiLibrary; }

		// window_mode / window_display / window_resolution and fullscreen_toggle.
		WindowSettings* GetWindowSettings() { return windowSettings.get(); }

		// video_present_mode / video_fps_max / video_low_latency and the pacing statistics.
		FramePacing* GetFramePacing() { return framePacing.get(); }

		// Null with --audio=off.
		AudioSystem* GetAudio() { return audioSystem.get(); }

		RuntimeConsoleOverlay* GetConsoleOverlay() { return consoleOverlay.get(); }

		// Null without a UI runtime.
		LoadingScreen* GetLoadingScreen() { return loadingScreen.get(); }

		// Off for programs with a console of their own (the editor): its key then opens nothing.
		void SetConsoleOverlayEnabled(bool enabled) { consoleOverlayEnabled = enabled; }

		PhysicsSystem* GetPhysicsSystem() { return physicsSystem.get(); }

		SceneSystem* GetSceneSystem() { return sceneSystem.get(); }

		CameraSystem* GetCameraSystem() { return cameraSystem.get(); }

		FrameRenderer* GetRenderer() { return frameRenderer.get(); }
		// Upscaler features the render settings use that the device was not made with
		// (Rhi::UpscalerFeature bits) are loaded by rebuilding the device, which recreates the
		// scenes; while this is false the rebuild waits (an application turns it off while a
		// scene holds state it cannot rebuild).
		void SetRenderDeviceRebuildAllowed(bool allowed) { rebuildAllowed = allowed; }

		SceneRenderBridge* GetRenderBridge() { return renderBridge.get(); }

		UiRuntime* GetUiRuntime() { return uiRuntime.get(); }

		const RenderServices& GetRenderServices() const { return renderServices; }

		TagRegistry& GetTagRegistry() { return tagRegistry; }

		Swim::Jobs::JobSystem* GetJobSystem() { return jobSystem.get(); }

		Swim::IO::AsyncIoService* GetIoSystem() { return ioSystem.get(); }

		Swim::Assets::AssetSystem* GetAssetSystem() { return assetSystem.get(); }

		Swim::Memory::FrameArena& GetFrameArena() { return frameArena; }

		std::uint32_t GetSurfaceWidth() const { return surfaceWidth; }

		std::uint32_t GetSurfaceHeight() const { return surfaceHeight; }

		bool IsMinimized() const { return minimized; }

		// The user config file (EngineConfig::UserConfigFile under the user-data root);
		// empty when disabled.
		std::filesystem::path GetUserConfigPath() const;

		void SaveUserConfig();

		// Saves the next rendered frame (binary PPM), or only the scene at its own size without
		// the screen UI (RenderFrameInput::CaptureScene). False without a renderer.
		bool RequestCapture(std::filesystem::path path, bool sceneOnly = false);

	  private:

		bool ValidateBackendConfiguration();

		bool MakeWindow();

		// The film over the window while loading (StartupFilm): opened before anything else, playing as
		// the window shows. The first frames run behind it, without input or sound, until the first scene
		// is there; then the game stands still until the film's end or a click, and the black clears
		// once frames are drawn behind it.
		bool WantsStartupFilm() const;

		void OpenStartupFilm();

		// What the start needs of the saved settings, before there are commands.
		void ReadStartupSettings();

		void ShowStartupFilm();

		// Each tick while there is a film. False: this tick has nothing to do.
		bool GuideStartupFilm();

		// The upscaler features the settings use (Rhi::UpscalerFeature bits).
		std::uint32_t GetWantedUpscalerFeatures() const;

		// Init, in order: each phase uses the services the ones before it created.
		int InitCoreServices();
		int InitPhysics();
		int InitPresentation();
		int InitScenes();
		void ApplySettings();

		int InitRenderer();

		void RegisterEngineCommands();
		void RegisterSessionCommands();
		void RegisterCaptureCommands();
		void RegisterProfilingCommands();
		void RegisterBenchCommands();
		void RegisterConsoleCommands();

		void RegisterInputCommands();

		void CreateConsole();

		void PrintRenderStats() const;

		void RecordFrameProfile(double wallMs);

		void HandleWindowEvent(const Swim::Platform::WindowEvent& event);

		void UpdateSurfaceSize();

		void ApplyCameraComponents();

		void UpdateTextInput();
		// Update's UI step (camera aspect, UI sync, input routing) and its render step.
		void SyncUi(Scene* scene, double realDelta);
		void RenderFrame(double realDelta);
		// RenderFrame's halves: the frame's input taken on the main thread, and the render
		// itself (on the render job when pipelined; true when it succeeded, with its CPU time).
		struct PreparedFrame;
		std::unique_ptr<PreparedFrame> PrepareRender(double realDelta);
		void SubmitRender(PreparedFrame& frame);
		void FinishRender(const PreparedFrame& frame);
		// Pipelined rendering: the extracted frame starts on its job; Join waits for it and
		// runs the changes deferred meanwhile.
		void StartPipelinedRender(double realDelta);
		void JoinPipelinedRender();
		Swim::Text::GlyphAtlas::ParallelFor GlyphWork(); // Draws new glyphs on every core.
		// Pipelined: paints this frame's UI documents while its render runs (the main thread
		// waits there anyway); the next frame draws these paints, one frame behind.
		void PaintUiAhead();
		// Tick's steps.
		void RunDeferredCommands();
		void PumpPlatformEvents();
		double MeasureRealDelta();
		void DispatchInputActions();
		void UpdateFpsCounter(double realDelta);

		void ReleaseRenderer();
		// Device-loss recovery: the frame that hit the loss only marks it; the next tick tears the
		// scenes and the renderer down, makes a new device and renderer, and rebuilds the scenes
		// (the active one is entered again from scratch).
		void RecoverRenderDevice();

		std::string GetWindowTitle() const;

		std::filesystem::path FindFontRoot() const; // The asset root holding Fonts/.

		EngineConfig config{};
		GraphicsBackend graphicsBackend{ GraphicsBackend::Vulkan };
		PhysicsBackend physicsBackend{ PhysicsBackend::Jolt };

		EngineStateMachine stateMachine;
		SimulationClock clock;
		SimulationFrame currentFrame{};
		TagRegistry tagRegistry;

		std::uint64_t totalFrames{ 0 };
		std::uint32_t statsInterval = 0; // render.stats <n>.
		FrameProfiler profiler;			  // The `profile` command.
		std::chrono::steady_clock::time_point lastTickStart{};
		bool haveLastTick = false;
		bool quitAfterProfile = false;
		// bench: a queue of commands and captures run one after another (see the command).
		struct BenchStep
		{
			std::string Command;   // Run before the capture (a view change, a toggle).
			std::string Label;	   // The capture's label ("" = no capture).
			std::string Restore;   // Run after the capture (turning a toggle back on).
		};
		std::vector<BenchStep> benchSteps;
		std::size_t benchNext = 0;
		std::filesystem::path benchCsv;
		std::uint32_t benchFrames = 120;
		std::uint32_t benchWarmup = 30;
		std::string benchRestore;
		bool benchQuit = false;
		void AdvanceBench();

		unsigned int tickCounter{ 1 };
		double fpsTimeAccumulator{ 0.0 };
		// Time since the user config became dirty; it is written once this passes a second.
		double configDirtySeconds{ 0.0 };
		int fpsFrameCounter{ 0 };
		int fps{ 0 };
		bool running{ false };
		static constexpr std::uint32_t MaxFailedFrames = 300; // Consecutive render failures before stopping.
		std::uint32_t failedFrames = 0;
		// EngineConfig::PipelinedRendering.
		std::unique_ptr<PreparedFrame> renderingFrame;
		// Pipelined: each document's last painted copy, reused while its paint revision holds.
		struct UiPaintCopy
		{
			const void* Document = nullptr;
			std::uint64_t Revision = 0;
			std::shared_ptr<const void> Quads;
		};
		std::vector<UiPaintCopy> uiPaintCopies;
		std::vector<UiPaintCopy> uiPaintAhead; // PaintUiAhead's paints, for the next PrepareRender.
		Swim::Jobs::JobHandle renderJob;
		std::vector<std::function<void()>> deferredRender;
		bool renderInFlight = false;
		std::uint32_t upscalerFeatures = 0; // Rhi::UpscalerFeature bits the device was made with (EngineConfig::UpscalerFeatures).
		bool deviceRebuild = false; // The pending recovery is a rebuild for upscaler features, not a loss.
		bool rebuildAllowed = true;
		std::unique_ptr<StartupFilm> startupFilm; // Over the window until the first frames are up.
		std::unique_ptr<StartupFilm> unusedFilm;  // Opened, but switched off in the settings.
		bool startupFilmWanted = true;			  // engine_startup_film.
		double startupFilmVolume = 0.5;
		bool startupFilmLoaded = false; // It was told so: the first scene is there.
		bool startupFilmOver = false;
		bool startupFilmHeld = false; // The game stands still behind it.
		int startupFilmFrames = 0;	  // Since there was nothing left to load; after its end, since then.
		std::chrono::steady_clock::time_point startupFilmTick;	// The last one behind it.
		std::chrono::steady_clock::time_point startupFilmBegin; // Of the first of them.
		std::thread driverProfile; // ApplyGpuDriverProfile, joined by InitRenderer.
		bool pipelineSimulated = false; // A simulated frame waits to be extracted and rendered.
		std::uint64_t pipelineScene = 0; // The scene it was simulated in (its activation, not its address).
		std::string lastFrameError;
		bool deviceLossPending = false;
		bool simulateDeviceLoss = false; // render_device_lost: the next frame throws a device loss.
		std::uint32_t deviceRecoveries = 0;
		static constexpr std::uint32_t MaxDeviceRecoveries = 5; // Per session; a device that keeps dying stops the engine.
		bool started{ false };
		bool minimized{ false };
		bool ownsWindow{ true };
		bool textInputActive{ false };
		std::function<bool()> closeRequest;
		std::function<void(double)> beforeGameplay;
		std::function<void()> afterGameplay;
		Swim::Input::InputSystem* gameInput = nullptr;
		const Swim::Commands::ConsoleVariable* rumbleStrength = nullptr;
		Swim::Platform::InputDeviceId rumbling = 0; // The gamepad that was told to shake last; 0: none does.
		void DriveRumble(float seconds);
		std::function<void()> feedGameInput;
		bool frozen{ false };
		bool frozenStep{ false }; // Asked for.
		bool gameHeld{ false };	  // This frame: frozen, and no step.
		std::string windowTitle; // Given by SetWindowTitle; empty: name, backends and frame rate.
		bool cameraComponents{ true };
		bool injectedInput{ false }; // The input.* commands were used: without a window the UI listens too.
		bool cameraLocked{ false }; // Placed by a "camera" command (scenes keep their hands off).
		bool havePreviousTime{ false };
		std::chrono::steady_clock::time_point previousTime{};
		std::uint32_t surfaceWidth{ 1280 };
		std::uint32_t surfaceHeight{ 720 };
		std::filesystem::path pendingCapture;
		bool pendingCaptureScene = false;
		// capture.sequence: consecutive frames written as <prefix>_<n>.ppm (frame-by-frame debugging).
		std::string captureSequencePrefix;
		std::uint64_t captureSequenceStart = 0; // The first frame (totalFrames) to capture.
		std::uint32_t captureSequenceCount = 0;
		std::uint32_t captureSequenceDone = 0;
		// after <frames> <command...>: console lines run at a later frame (totalFrames), in order.
		std::vector<std::pair<std::uint64_t, std::string>> deferredCommands;
		// `after.seconds`: lines due at a steady-clock time (seconds since the epoch of steady_clock).
		std::vector<std::pair<double, std::string>> timedCommands;

		std::unique_ptr<Swim::Platform::PlatformSystem> platformSystem;
		std::unique_ptr<Swim::Platform::Window> engineWindow;
		std::unique_ptr<Swim::Jobs::JobSystem> jobSystem;
		std::unique_ptr<Swim::IO::AsyncIoService> ioSystem;
		std::unique_ptr<Swim::Assets::AssetSystem> assetSystem;
		Swim::Memory::FrameArena frameArena;

		// Destroyed in reverse dependency order by Exit (scenes before the renderer and
		// its services).
		std::unique_ptr<Swim::Input::InputSystem> inputSystem;
		std::unique_ptr<Swim::Input::ActionMap> actionMap;
		std::unique_ptr<Swim::Commands::CommandRegistry> commandRegistry;
		std::function<void(Swim::Commands::CommandRegistry&)> gameCommands;
		std::function<void()> gameEnd;
		std::filesystem::path gameShaders;
		std::unique_ptr<WindowSettings> windowSettings;
		std::unique_ptr<FramePacing> framePacing;
		std::unique_ptr<AudioSystem> audioSystem;
		std::unique_ptr<RenderQuality> renderQuality;
		std::unique_ptr<ShaderTweaks> shaderTweaks;
		std::unique_ptr<SceneSystem> sceneSystem;
		std::unique_ptr<CameraSystem> cameraSystem;
		std::unique_ptr<PhysicsSystem> physicsSystem;
		std::unique_ptr<RenderDevice> renderDevice;
		std::unique_ptr<FrameRenderer> frameRenderer;
		std::unique_ptr<ShaderHotReload> shaderHotReload; // Development builds with DevPaths.cfg.
		std::unique_ptr<RenderToggles> renderToggles;
		std::unique_ptr<SceneRenderBridge> renderBridge;
		std::unique_ptr<UiLibrary> uiLibrary; // Outlives the UI runtimes: a lost device makes a new one.
		std::unique_ptr<UiRuntime> uiRuntime;
		// The runtime console (with a UI runtime): ` toggles it; lines run through commandRegistry.
		std::unique_ptr<RuntimeConsole> console;
		std::unique_ptr<RuntimeConsoleOverlay> consoleOverlay;
		bool consoleOverlayEnabled = true;
		std::unique_ptr<LoadingScreen> loadingScreen;
		RenderServices renderServices{};

	};

} // namespace Engine
