#pragma once

#include "Engine/Systems/Replay/EditExport.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Engine
{

	class FrameRenderer;

	// One render of an export, as VideoExportDesc::Prepare sees it.
	struct VideoExportFrame
	{
		double Time = 0.0;		   // Sequence seconds to show.
		double Delta = 0.0;		   // Sequence seconds since the previous render (simulation step).
		std::int64_t Frame = 0;	   // Output frame (negative: preroll, rendered and dropped).
		std::uint32_t Sample = 0;  // Sub-frame sample of this frame...
		std::uint32_t Samples = 1; // ...of this many, averaged over the shutter.
		std::uint32_t Width = 0;   // The scene size the renderer draws at.
		std::uint32_t Height = 0;
		bool First = false; // The first render of the export (a camera cut).
	};

	struct VideoExportDesc
	{
		FrameRenderer* Renderer = nullptr; // Required.
		// Shows the edit at frame.Time for the next render (seek the players, present the scene,
		// set the camera and the frame's render settings). Return true once all of it is ready
		// (assets resident, streamed world loaded); false renders nothing this frame and asks
		// again the next (the whole export waits: frames are deterministic). Main thread.
		std::function<bool(const VideoExportFrame& frame, const Swim::Replay::ExportRequest& request)> Prepare;
		// The timeline audio of the request's range: interleaved stereo at Preset.SampleRate
		// (MixTimelineAudio over the sequence's clips). Runs on the export's worker thread.
		// Unset or empty: no audio track.
		std::function<std::vector<float>(const Swim::Replay::ExportRequest& request, std::string& error)> MixAudio;
		// The size for presets without one (0 x 0): the host's view.
		std::function<std::array<std::uint32_t, 2>()> ViewSize;
		// Extra *.json presets (Swim::Replay::LoadExportPresets).
		std::filesystem::path PresetFolder;
		// Called once on the main thread when an export ends (done, failed or cancelled).
		std::function<void(const Swim::Replay::ExportStatus& status)> Finished;
		std::uint32_t TimeoutFrames = 1800; // Prepare returning false this many times in a row fails the export.
		std::uint32_t QueueFrames = 8;		// Frames read back and waiting for the encoder (memory: 8 x 12 MB at 4K NV12).
	};

	// Renders an edit offline, frame by frame at the export size, and encodes it (VideoEncoder:
	// Media Foundation, FFmpeg when built, PNG sequences). Deterministic: every output frame
	// renders at its own time whatever the wall clock does, waiting for Prepare. Each frame:
	//   - Preroll: PrerollFrames renders before the range (temporal history, exposure, particles), dropped;
	//   - Samples renders spread over Shutter degrees of the frame interval, averaged on the GPU
	//     (RenderSettings::Subframes; 360 degrees blends the whole interval: frame blending);
	//   - the finished frame (after the display-referred features: pictures, titles; before the
	//     UI) is converted on the GPU to the encoder's NV12 / P010 / RGBA and read back
	//     GetFramesInFlight() frames later, so the CPU never waits for the GPU's latest frame;
	//   - a worker thread mixes the audio, encodes the frames as they arrive and writes the file.
	// While it runs the renderer draws at the export size (FrameRenderer::SetSceneSize) with the
	// sub-frame settings and particle steps it sets; they are restored at the end.
	// Update once a frame on the main thread before the engine renders. Cancel deletes the output.
	class VideoExport final : public Swim::Replay::ExportHost
	{

	  public:
		explicit VideoExport(VideoExportDesc desc);

		~VideoExport() override;

		VideoExport(const VideoExport&) = delete;

		VideoExport& operator=(const VideoExport&) = delete;

		std::vector<Swim::Replay::ExportPreset> GetPresets() const override;

		std::vector<std::string> GetEncoders() const override;

		std::string Start(const Swim::Replay::ExportRequest& request) override;

		Swim::Replay::ExportStatus GetStatus() const override;

		void Cancel() override;

		void Update();

		bool IsRunning() const;

	  private:
		struct State;

		std::shared_ptr<State> state;
	};

} // namespace Engine
