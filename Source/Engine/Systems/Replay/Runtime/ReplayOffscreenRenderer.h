#pragma once

#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Renderer/Runtime/SceneViewports.h"
#include "Engine/Systems/Replay/ReplayPreview.h"
#include "Engine/Systems/Replay/ReplayProject.h"
#include "Engine/Systems/Replay/Runtime/ReplayAssetCache.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Swim::Replay
{
	class ReplayPlayer;
}

namespace Engine
{

	class Scene;
	class SceneReplayPresenter;

	// A job's frame as the host's world callback sees it (ReplayOffscreenDesc::HostWorld).
	struct ReplayOffscreenHostView
	{
		const Swim::Replay::ReplayPlayer& Player; // Seeked to the job's time, its project applied.
		Scene& Scene;							  // The private scene the presenter fills.
		Swim::Replay::CameraPose Camera;		  // The pose the frame is drawn from.
		std::uint32_t Width = 0;
		std::uint32_t Height = 0;
	};

	struct ReplayOffscreenDesc
	{
		RenderServices Render; // Renderer, Meshes and Materials are required.
		// Shared with the main view's presenters (required). Its owner Updates it every frame.
		std::shared_ptr<ReplayAssetCache> Cache;
		// Optional: registers the host's presenters for its own node kinds on the private
		// presenter (SceneReplayPresenter::RegisterKind), drawing into the private scene.
		std::function<void(SceneReplayPresenter& presenter, Scene& scene)> Configure;
		// Optional: the host's own world for a job, for what is not scene nodes (terrain the host
		// streams itself). Called each Update once the presenter holds the job's frame, until it
		// returns true; false waits (within TimeoutUpdates) while the host prepares meshes. Items
		// it adds are drawn with the presenter's (the draw waits for their residency too).
		std::function<bool(const ReplayOffscreenHostView& view, std::vector<SceneViewportItem>& items)> HostWorld;
		// Optional: cameras the host places itself (rigs the project cannot pose, such as one
		// riding a node). Called once per job after the player is seeked and its project applied,
		// before HostWorld and the draw, with the pose the frame would be drawn from (the job's
		// camera, else the player's; its Camera names the rig). It may replace the pose (the frame
		// is drawn from it and HostWorld gets it) and list nodes the frame leaves out, with their
		// descendants (a camera inside one).
		std::function<void(const Swim::Replay::ReplayPlayer& player, Swim::Replay::CameraPose& pose, std::vector<Swim::Replay::NodeId>& hidden)>
			HostCamera;
		std::uint32_t MaxSize = 2048;		// Larger requests are refused.
		std::uint32_t TimeoutUpdates = 600; // A job whose assets or pixels never arrive fails after this many Updates.
		// Milliseconds of entity creation per Update for the private presenter
		// (SceneReplayPresenterDesc::AddBudgetMs), so a big scene builds over several Updates
		// instead of stalling one. 0: all at once.
		double AddBudgetMs = 2.0;
		std::array<float, 4> ClearColor{ 0.05f, 0.06f, 0.08f, 1.0f }; // Linear.
	};

	// One frame of a recording: the scene at a time (through a clip's project: cameras, node
	// edits, time remap) from the project's camera there or a given pose.
	struct ReplayOffscreenJob
	{
		std::filesystem::path Recording;
		Swim::Replay::ReplayProject Project; // Empty: as recorded.
		double Time = 0.0;					 // Project (clip source) seconds.
		std::optional<Swim::Replay::CameraPose> Camera;
		std::uint32_t Width = 320;
		std::uint32_t Height = 180;
		// Called once on the main thread: RGBA8 (sRGB, top row first), or an empty image and why.
		std::function<void(Swim::Tooling::Image image, std::string error)> Done;
	};

	struct ReplayOffscreenStats
	{
		std::uint64_t Rendered = 0;
		std::uint64_t Failed = 0;
		std::uint32_t LastUpdates = 0; // Updates the last job took, queue wait excluded.
		double LastStepMs = 0.0;	   // Main-thread time of the last Update.
		double MaxStepMs = 0.0;		   // Opening and seeking a recording run on a worker.
	};

	// Renders replay frames offscreen, one job at a time and one step per Update: open and
	// seek (on a worker thread), present into a private scene through its own presenter (assets from the shared
	// cache, so nothing loads twice), wait for late assets, draw into an offscreen scene
	// viewport (meshes with their base colour texture and tint under one light), and read
	// the pixels back with a later frame. Nothing of the main view (its scene, camera,
	// console variables or audio) is touched. Main thread only.
	class ReplayOffscreenRenderer
	{

	  public:
		explicit ReplayOffscreenRenderer(ReplayOffscreenDesc desc);

		~ReplayOffscreenRenderer();

		ReplayOffscreenRenderer(const ReplayOffscreenRenderer&) = delete;

		ReplayOffscreenRenderer& operator=(const ReplayOffscreenRenderer&) = delete;

		void Submit(ReplayOffscreenJob job);

		// Once a frame, before the engine renders: one step of the current job.
		void Update();

		// Jobs waiting, the current one included.
		std::size_t GetQueued() const;

		bool IsBusy() const { return GetQueued() > 0; }

		// Fails every job ("cancelled"), the current one included.
		void Cancel();

		// A PreviewRenderer for EditThumbnails and the preview tools: Options["file"] is the
		// recording, Camera the pose when valid. With a Project the frame is rendered through a
		// copy of it at Time; otherwise as recorded at Options["recordingTime"] (else Time).
		Swim::Replay::PreviewRenderer MakePreviewRenderer();

		const ReplayOffscreenStats& GetStats() const;

	  private:
		struct State;

		std::shared_ptr<State> state;
	};

} // namespace Engine
