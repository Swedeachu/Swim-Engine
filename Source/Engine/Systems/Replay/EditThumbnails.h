#pragma once

#include "Engine/Systems/Replay/EditProject.h"
#include "Engine/Systems/Replay/ReplayPreview.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Swim::Replay
{

	// Poster frames for bin recordings and frame strips for clip bars, rendered offscreen by
	// the host one at a time and cached in memory and in the project folder (thumbs/), so a
	// reopened project draws its bin and timeline without rendering again.
	struct EditThumbnailsDesc
	{
		EditProject* Project = nullptr;

		// Renders one thumbnail. Time is the clip's (or recording's) source seconds and Camera
		// the camera there: for a clip, the camera-path layer covering the cell when there is one
		// (ResolveCameraLayer, retimed as EditPlayer shows it), else the clip's own cameras.
		// Options: "source" (the bin item), "file" (its absolute path), "recordingTime" (after
		// the clip's time remap), for a clip "clip" (its id) and, seen through a layer,
		// "cameraLayer" (the layer clip's id). A clip with a project of its own passes a
		// snapshot of it as Project (Time is then that project's time).
		PreviewRenderer Render;

		std::uint32_t Width = 160;
		std::uint32_t Height = 90;
		double Step = 0.25;				  // Source times snap to this, so zooming and scrolling reuse frames.
		std::size_t MemoryLimit = 512;	  // Images kept in memory (the least recently used go first).
		std::uint32_t StaleUpdates = 120; // Queued requests nobody asked for again in this many Updates are dropped.
		bool SaveToDisk = true;

		// Opens recordings and finds each frame's camera on a worker thread, so Update never
		// waits on a file; the render is issued by a later Update. Off: inline in Update.
		bool OpenInBackground = true;
	};

	struct Thumbnail
	{
		std::string Source;
		double Time = 0.0; // Source seconds (snapped).
		double At = 0.0;   // Strips: the timeline time the cell starts at.
		ClipId CameraLayer = NoClip; // The camera-path layer clip it is seen through.
		// nullptr until rendered or loaded; valid until the next Update.
		const Tooling::Image* Image = nullptr;
		bool Failed = false; // The host could not render it (not asked again until Invalidate).
	};

	struct EditThumbnailsStats
	{
		std::uint64_t Rendered = 0; // Images the host rendered.
		std::uint64_t Loaded = 0;	// ...read back from the project folder.
		std::uint64_t Dropped = 0;	// Stale requests dropped before rendering.
		std::uint64_t Failed = 0;
		double LastUpdateMs = 0.0; // Main-thread time of the last Update.
		double MaxUpdateMs = 0.0;
		double LastAskMs = 0.0; // ...in Poster and Strip between the last two Updates.
	};

	// Main thread only. Asking is cheap: what is not resident yet is queued (newest first),
	// and Update loads saved images or issues the next render.
	class EditThumbnails
	{

	  public:
		explicit EditThumbnails(EditThumbnailsDesc desc);

		~EditThumbnails();

		EditThumbnails(const EditThumbnails&) = delete;

		EditThumbnails& operator=(const EditThumbnails&) = delete;

		// A bin recording's poster frame (time below 0: a third of the way in).
		Thumbnail Poster(const std::string& source, double time = -1.0);

		// A clip's frame at a timeline time (below 0: a third of the way in), as the timeline shows
		// it: through the clip's cameras, or the camera-path layer over it then.
		Thumbnail Poster(const EditClip& clip, double time = -1.0);

		// A clip bar over timeline [from, to) (clamped to the clip): one cell per cellSeconds
		// from the clip's start, each the source frame at the cell's start, seen through the
		// camera-path layer over that time when there is one. Cells are cached by source time,
		// the clip's project and, under a layer, the layer's camera and the key time it is seen
		// at, in memory and in thumbs/: editing a camera path re-renders only the cells it
		// covers. Empty for a clip that is not a recording (nests, adjustment clips).
		std::vector<Thumbnail> Strip(const EditClip& clip, double from, double to, double cellSeconds);

		// Once a frame: loads saved images (a few per call) and, when no render is in flight,
		// starts the newest queued one (its recording opened off this thread, then rendered by
		// the host); evicts what goes over MemoryLimit.
		void Update();

		// Queued, loading, opening or rendering.
		std::size_t GetPending() const;

		// Moves whenever an image arrives (redraw then).
		std::uint64_t GetGeneration() const;

		// Forgets a source's images, in memory and in the project folder (after re-importing).
		void Invalidate(const std::string& source);

		std::size_t GetCount() const;

		const EditThumbnailsStats& GetStats() const;

		// Where a source's thumbnails are saved.
		std::filesystem::path GetFolder(const std::string& source) const;

	  private:
		struct State;

		std::shared_ptr<State> state;
	};

} // namespace Swim::Replay
