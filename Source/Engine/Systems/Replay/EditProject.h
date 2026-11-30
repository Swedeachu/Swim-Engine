#pragma once

#include "Engine/Systems/Replay/EditAudio.h"
#include "Engine/Systems/Replay/ReplayFx.h"
#include "Engine/Systems/Replay/ReplayProject.h"
#include "Engine/Systems/Replay/ReplaySequence.h"
#include "Engine/Systems/Tooling/Json.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Swim::Replay
{

	// A non-linear edit of many recordings: a media bin, sequences of video, audio,
	// adjustment and FX tracks, and an undo history, saved as one portable folder
	// (<name>/project.json, media/ with copied sources, assets/ with the content-addressed
	// ReplayAssetStore). Every clip of a recording is a 3D scene with its own cameras, node
	// edits, environment, time remap, effects and grade.

	using ClipId = std::uint64_t;
	inline constexpr ClipId NoClip = 0;

	enum class BinKind : std::uint8_t
	{
		Recording,
		Audio,
		Lut,
		Image,
	};

	const char* ToString(BinKind kind);

	bool ParseBinKind(std::string_view text, BinKind& kind);

	struct BinItem
	{
		std::string Id; // Stable, unique in the project ("rec-1", "aud-2"...).
		BinKind Kind = BinKind::Recording;
		std::string Name;
		std::string Path;	   // Relative to the project folder (or absolute when not copied).
		double Duration = 0.0; // Seconds (0: unknown).

		bool operator==(const BinItem&) const = default;
	};

	enum class TrackKind : std::uint8_t
	{
		Video,		// Clips of recordings (or nested sequences); the top track wins.
		Audio,		// Audio file clips, mixed.
		Adjustment, // Clips without a source whose effects and grade apply to everything below.
		Fx,			// Screen-space effect events (FxEvent, sequence times).
	};

	const char* ToString(TrackKind kind);

	bool ParseTrackKind(std::string_view text, TrackKind& kind);

	// One clip on a track. It occupies [Start, Start + Duration) on the timeline and shows its
	// source from SourceIn at Speed source seconds per timeline second (below 0: reversed;
	// Freeze holds SourceIn). Source seconds are the clip's own timeline: for a recording, the
	// time its Project's remap maps to recording seconds; for audio, file seconds; for an
	// adjustment clip, seconds since a free origin. Camera keys, node edits, environment and
	// clip effects (Effects, grade channels included) are keyed in source seconds, so they stay
	// on the content when the clip is cut, trimmed, slipped or moved.
	struct EditClip
	{
		ClipId Id = NoClip;
		std::string Name;
		std::string Source; // Bin item id, or "seq:<id>" for a nested sequence; empty for adjustment clips.
		double Start = 0.0;
		double Duration = 0.0;
		double SourceIn = 0.0;
		double Speed = 1.0;
		bool Freeze = false;
		bool Enabled = true;
		std::string Group; // Clips (and FX) sharing a group move together.

		ReplayProject Project; // Recording clips: cameras, cuts, shots, node edits, environment, time remap.
		EffectTracks Effects;  // Screen effects and grade, in source seconds.
		std::string Lut;	   // The grade's LUT (bin item id or path).
		Transition Enter;	   // From what shows before (the clip below, or the previous clip) at Start.

		float Gain = 1.0f; // Audio clips.
		double FadeIn = 0.0;
		double FadeOut = 0.0;
		bool Muted = false;

		double End() const { return Start + Duration; }

		// Source seconds at a timeline time (unclamped outside the clip).
		double SourceAt(double time) const;

		// The source range the clip shows, low to high.
		double SourceLow() const;

		double SourceHigh() const;
	};

	struct EditTrack
	{
		std::string Id; // "V1", "A2", "X1", "F1".
		TrackKind Kind = TrackKind::Video;
		std::string Name;
		std::vector<EditClip> Clips; // Sorted by Start, never overlapping.
		std::vector<FxEvent> Fx;	 // FX tracks: events at sequence times.
		bool Muted = false;
		bool Solo = false;
		bool Locked = false;
		float Volume = 1.0f; // Audio tracks.
		float Pan = 0.0f;	 // -1..1.

		const EditClip* Find(ClipId id) const;

		EditClip* Find(ClipId id);

		// The clip covering a time (nullptr in a gap).
		const EditClip* At(double time) const;

		void Sort();
	};

	struct EditMarker
	{
		std::string Name;
		double Time = 0.0;
		std::string Kind = "marker"; // marker, beat, bar, cue, section...
		std::string Color;

		bool operator==(const EditMarker&) const = default;
	};

	// The ruler: tempo grid for bars, beats and snapping.
	struct TimelineGrid
	{
		double Bpm = 0.0; // 0: no grid.
		double Offset = 0.0;
		std::uint32_t BeatsPerBar = 4;

		double BeatLength() const { return Bpm > 0.0 ? 60.0 / Bpm : 0.0; }

		// Beat times within [from, to] (bars only: every BeatsPerBar-th beat from Offset).
		std::vector<double> Beats(double from, double to, bool barsOnly = false) const;

		bool operator==(const TimelineGrid&) const = default;
	};

	struct EditSequence
	{
		std::string Id; // "main", "nest-1"...
		std::string Name;
		double Fps = 30.0;
		TimelineGrid Grid;
		std::vector<EditMarker> Markers; // Sorted by time.
		std::vector<EditTrack> Tracks;	 // Video tracks: later entries are higher (V2 over V1).

		double Length() const;

		EditTrack* FindTrack(std::string_view id);

		const EditTrack* FindTrack(std::string_view id) const;

		// The clip and its track (nullptr when absent).
		EditClip* FindClip(ClipId id, EditTrack** track = nullptr);

		const EditClip* FindClip(ClipId id, const EditTrack** track = nullptr) const;
	};

	// One clip as the project file stores it (for fingerprints and copies).
	Tooling::Json ClipToJson(const EditClip& clip, TrackKind kind);

	class EditProject
	{

	  public:
		std::string Name;
		std::vector<BinItem> Bin;
		std::vector<EditSequence> Sequences; // Sequences[0] is the main one unless Main names another.
		std::string Main = "main";
		// Audio analysis per bin item (AudioAnalyzer fills it). Derived data: saved with the
		// project under analysis/, kept across undo and redo.
		std::map<std::string, AudioAnalysis> Analyses;

		EditProject();

		EditSequence& GetMain();

		const EditSequence& GetMain() const;

		EditSequence* FindSequence(std::string_view id);

		const EditSequence* FindSequence(std::string_view id) const;

		const BinItem* FindBin(std::string_view id) const;

		// A fresh clip id / id string, never reused in this project.
		ClipId NewClipId();

		std::string NewId(std::string_view prefix);

		// Where a bin item's file is (relative paths resolve against the folder).
		std::filesystem::path Resolve(const std::string& path) const;

		Tooling::Json ToJson() const;

		static EditProject FromJson(const Tooling::Json& json); // Throws std::runtime_error.

		// The project folder: project.json, media/, assets/. Save writes atomically.
		bool Save(const std::filesystem::path& folder, std::string* error = nullptr);

		bool Load(const std::filesystem::path& folder, std::string* error = nullptr);

		const std::filesystem::path& GetFolder() const { return folder; }

		void SetFolder(std::filesystem::path path) { folder = std::move(path); }

		std::filesystem::path AssetFolder() const { return folder / "assets"; }

		std::filesystem::path MediaFolder() const { return folder / "media"; }

		// Undo history of the whole project: Checkpoint before each change.
		void Checkpoint();

		bool Undo();

		bool Redo();

		bool Revert(); // Restores the last checkpoint and forgets it (a change that failed).

		bool CanUndo() const { return !undo.empty(); }

		bool CanRedo() const { return !redo.empty(); }

		static constexpr std::size_t MaxHistory = 200;

		// Counts changes (undo and redo included): players re-read the edit when it moves.
		std::uint64_t GetRevision() const { return revision; }

		void Touch() { ++revision; }

		// Writes project.autosave.json when changed since the last save or autosave and at
		// least interval seconds (on the caller's clock) have passed. True when written.
		bool Autosave(double now, double interval = 60.0);

		static constexpr const char* ProjectFile = "project.json";
		static constexpr const char* AutosaveFile = "project.autosave.json";
		static constexpr const char* AnalysisFolder = "analysis";

	  private:
		void CopyContent(const EditProject& other);

		std::filesystem::path folder;
		std::uint64_t nextId = 1;
		std::vector<std::string> undo;
		std::vector<std::string> redo;
		std::uint64_t revision = 0;
		std::uint64_t savedRevision = 0;
		double lastAutosave = -1.0e30;
		std::uint64_t autosavedRevision = 0;
	};

} // namespace Swim::Replay
