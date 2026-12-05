#pragma once

#include "Engine/Systems/Replay/EditCameraLint.h"
#include "Engine/Systems/Replay/EditProject.h"
#include "Engine/Systems/Replay/ReplayAssetStore.h"

#include <functional>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace Swim::Replay
{

	// Edit operations on an EditProject, shared by editor UIs and the tool server. Each works
	// on one sequence and throws EditError (changing nothing it can't finish) when it cannot
	// be done; wrap calls in ApplyEdit so each is one undo step. Times are timeline seconds.

	struct EditError : std::runtime_error
	{
		using std::runtime_error::runtime_error;
	};

	// One undo step: Checkpoint, run, Revert when it throws.
	void ApplyEdit(EditProject& project, const std::function<void(EditProject&)>& change, std::string_view label = {});

	// A text clip (a title, or 3D text with Extrude > 0) on a video track over [start, start +
	// duration), overwriting what was there (like AddAdjustmentClip). Returns its id.
	// Places a model bin item in a recording clip's scene. Returns the object's new id (the
	// object's own Id is ignored).
	std::string AddObject(EditProject& project, EditClip& clip, SceneObject object);

	SceneObject* FindObject(EditClip& clip, std::string_view id);

	ClipId AddTextClip(EditProject& project, EditSequence& sequence, std::string_view track, double start, double duration, TextLayer text);

	// A picture clip (an image bin item over what is below, placed by its Transform) on a
	// video track; overwrites what was there.
	ClipId AddPictureClip(
		EditProject& project, EditSequence& sequence, std::string_view track, std::string_view image, double start, double duration);

	// A file's content hash as BinItem::Hash stores it (empty when it cannot be read).
	std::string HashMediaFile(const std::filesystem::path& file);

	struct MissingMedia
	{
		std::string Id;
		BinKind Kind = BinKind::Recording;
		std::string Path;			 // Where the project expects it.
		std::string Original;		 // Where it was imported from.
		bool OriginalExists = false; // Relinking to Original would work.
	};

	// Bin items whose file is gone.
	std::vector<MissingMedia> FindMissingMedia(const EditProject& project);

	struct RelinkReport
	{
		std::string Path;		 // The item's new path.
		bool HashMatches = true; // The new file has the content it was imported with (false: a different file).
	};

	// Points a bin item at another file (imported like ImportMedia: copied into media/ with
	// copy, OBJ converted); clips keep using it. Throws when the file cannot be read.
	RelinkReport RelinkMedia(EditProject& project, std::string_view id, const std::filesystem::path& file, bool copy = true);

	// A shader clip (ShaderClip) on a video or adjustment track; overwrites what was there.
	ClipId AddShaderClip(
		EditProject& project, EditSequence& sequence, std::string_view track, double start, double duration, ShaderClip shader);

	// How long a clip's source is in source seconds (0: unbounded). Recordings: the bin
	// item's duration through the clip's time remap; audio: the file's duration; adjustment
	// clips and nested sequences: their length or unbounded.
	double SourceLength(const EditProject& project, const EditClip& clip);

	struct ImportReport
	{
		std::string Id; // The new bin item.
		ReplayAssetStore::ImportResult Assets;
	};

	// Adds a file to the bin. copy puts it in the project's media folder (portable); a
	// recording's cached assets go into store (when given). duration 0: read from a recording,
	// otherwise as given (audio: the host probes it).
	ImportReport ImportMedia(EditProject& project, const std::filesystem::path& file, BinKind kind, ReplayAssetStore* store = nullptr,
		double duration = 0.0, bool copy = true);

	// Places a source range on a track at a time: insert pushes later clips on that track
	// (every unlocked track with allTracks) right by its length; otherwise it overwrites what
	// is there. sourceOut below sourceIn: to the end of the source. Returns the clip id.
	ClipId InsertClip(EditProject& project, EditSequence& sequence, std::string_view track, const std::string& source, double sourceIn,
		double sourceOut, double at, bool insert = false, bool allTracks = false);

	// An adjustment clip (effects and grade over everything below) on an adjustment track.
	ClipId AddAdjustmentClip(EditProject& project, EditSequence& sequence, std::string_view track, double at, double duration);

	// An empty camera-path layer (EditClip::Camera; key it with KeyCameraLayer) on a camera
	// track, overwriting what was there; empty track: the top-most camera track, made on top of
	// every track when there is none. It drives the camera of the recording clips below it.
	ClipId AddCameraLayerClip(EditProject& project, EditSequence& sequence, std::string_view track, double at, double duration);

	// Razor: cuts a clip in two at a time; returns the right part's id.
	ClipId SplitClip(EditProject& project, EditSequence& sequence, ClipId clip, double time);

	// Razor across every unlocked track at a time; returns the new right parts.
	std::vector<ClipId> SplitAt(EditProject& project, EditSequence& sequence, double time);

	enum class ClipEdge : std::uint8_t
	{
		In,
		Out,
	};

	// Moves a clip edge to a time, clamped to the source and (without ripple) the neighbours.
	// Ripple keeps the clip's start and shifts later clips on the track by the change.
	void TrimClip(EditProject& project, EditSequence& sequence, ClipId clip, ClipEdge edge, double time, bool ripple);

	// Moves a clip to a start time and optionally another track of the same kind, overwriting
	// what is there. Clips in its group move by the same time on their own tracks.
	void MoveClip(EditProject& project, EditSequence& sequence, ClipId clip, double start, std::string_view track = {});

	// The nearest snapping target within tolerance (time itself when none): the playhead,
	// clip edges (except ignore's), markers and beat lines of the grid.
	// extra: more targets (recorded markers' sequence times, say).
	double SnapTime(const EditSequence& sequence, double time, double tolerance, std::optional<double> playhead = std::nullopt,
		ClipId ignore = NoClip, std::span<const double> extra = {});

	// Magnet for a moved clip: the start that puts its start or its end edge (whichever lands
	// nearer) on a snapping target within tolerance (start itself when none). Ignores the
	// clip's own edges.
	double SnapClipStart(const EditSequence& sequence, ClipId clip, double start, double tolerance,
		std::optional<double> playhead = std::nullopt, std::span<const double> extra = {});

	// A clipboard: clips with all their cameras, keys and effects, and the tracks they came from.
	struct ClipboardClip
	{
		std::string Track;
		EditClip Clip;
	};

	std::vector<ClipboardClip> CopyClips(const EditSequence& sequence, const std::vector<ClipId>& clips);

	// Pastes at a time (the earliest clip lands there, the rest keep their offsets), on their own
	// tracks or all on track; overwrites. New ids; groups are renamed so the copy is its own.
	std::vector<ClipId> PasteClips(
		EditProject& project, EditSequence& sequence, const std::vector<ClipboardClip>& clips, double at, std::string_view track = {});

	// Copies right after the selection's end.
	std::vector<ClipId> DuplicateClips(EditProject& project, EditSequence& sequence, const std::vector<ClipId>& clips);

	// Removes clips; ripple closes each gap on its track (every unlocked track with allTracks).
	void DeleteClips(EditProject& project, EditSequence& sequence, const std::vector<ClipId>& clips, bool ripple, bool allTracks = false);

	// Slip: shifts the source window by delta source seconds without moving the clip.
	void SlipClip(EditProject& project, EditSequence& sequence, ClipId clip, double delta);

	// Slide: moves the clip by delta while its neighbours' edges follow, so nothing else moves.
	void SlideClip(EditProject& project, EditSequence& sequence, ClipId clip, double delta);

	// Constant speed (below 0 reverses; audio clips can't change speed). The source range stays,
	// so the duration changes; ripple shifts later clips on the track by the change.
	void SetClipSpeed(EditProject& project, EditSequence& sequence, ClipId clip, double speed, bool ripple);

	// Freeze frame: holds the source at a timeline time for duration (0: the clip's length).
	void FreezeClip(EditProject& project, EditSequence& sequence, ClipId clip, double at, double duration = 0.0);

	// Time remap inside a recording clip: speed keys (eased ramps) baked into the clip's remap.
	void SetClipTimeScale(EditProject& project, EditSequence& sequence, ClipId clip, const Track<float>& scale);

	// The transition at a clip's start.
	void SetClipTransition(EditSequence& sequence, ClipId clip, const Transition& transition);

	// Turns clips into a nested sequence placed as one clip (on the top-most of their video
	// tracks) over their time range. Returns the new sequence's id. It adds to
	// project.Sequences, so look sequence up again afterwards.
	std::string NestClips(EditProject& project, EditSequence& sequence, const std::vector<ClipId>& clips, std::string name = {});

	void AddMarker(EditSequence& sequence, EditMarker marker);

	// Removes markers (of a kind, when given) within tolerance of time; returns how many.
	std::size_t RemoveMarkers(EditSequence& sequence, double time, double tolerance = 1.0e-3, std::string_view kind = {});

	// Beat (or bar) markers from the grid over [from, to]; replaces earlier ones of that kind there.
	std::size_t AddBeatMarkers(EditSequence& sequence, double from, double to, bool barsOnly);

	// Links clips so they move together; returns the group name. Ungroup clears it.
	std::string GroupClips(EditProject& project, EditSequence& sequence, const std::vector<ClipId>& clips);

	void UngroupClips(EditSequence& sequence, const std::vector<ClipId>& clips);

	// Adds a track of a kind (video tracks go on top of the video tracks, others on top of
	// every track); returns its id.
	std::string AddTrack(EditSequence& sequence, TrackKind kind, std::string name = {});

	void RemoveTrack(EditSequence& sequence, std::string_view track);

	// Overwrite helper: frees [from, to) on a track (trims, splits or removes clips there).
	void ClearRange(EditProject& project, EditTrack& track, double from, double to);

	// Checks a sequence's invariants (sorted, non-overlapping, positive durations); the
	// first problem, or empty.
	std::string ValidateSequence(const EditSequence& sequence);

} // namespace Swim::Replay
