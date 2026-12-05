#pragma once

#include "Engine/Systems/Replay/ReplayAudio.h"
#include "Engine/Systems/Replay/ReplayFx.h"
#include "Engine/Systems/Replay/ReplayTrack.h"
#include "Engine/Systems/Tooling/Json.h"

#include <array>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace Swim::Replay
{

	class EditProject;
	struct EditClip;
	struct EditSequence;
	struct TimelineGrid;

	using ClipId = std::uint64_t;

	// Analysis of an audio source for editing to it: waveform peaks at several zoom levels,
	// tempo, beats and bars, onsets split by band, an energy curve and named sections. Times
	// are source (file) seconds. Computed in the background (AudioAnalyzer), cached in the
	// project (EditProject::Analyses, saved under analysis/) and re-run with new settings.

	struct AudioAnalysisSettings
	{
		float Sensitivity = 1.0f; // Onsets: higher finds more (weaker) ones.
		double MinBpm = 70.0;
		double MaxBpm = 180.0;
		std::uint32_t BeatsPerBar = 4;
		double MinSectionSeconds = 8.0;
		double PeakRate = 200.0; // Finest waveform level, buckets per second.
		double EnergyRate = 4.0; // Energy values per second.

		Tooling::Json ToJson() const;

		static AudioAnalysisSettings FromJson(const Tooling::Json& json);

		bool operator==(const AudioAnalysisSettings&) const = default;
	};

	// Onset bands: low (kick), mid (snare and clap), high (hats), vocal (an estimate from the
	// voice band with mid hits removed).
	enum class OnsetBand : std::uint8_t
	{
		Low,
		Mid,
		High,
		Vocal,
	};

	inline constexpr std::size_t OnsetBandCount = 4;

	const char* ToString(OnsetBand band);

	// Also accepts kick/kicks, snare/snares/clap, hat/hats, vocals.
	bool ParseOnsetBand(std::string_view text, OnsetBand& band);

	struct AudioSection
	{
		double Time = 0.0;
		std::string Name;		 // intro, verse, breakdown, build, drop, outro.
		float Confidence = 1.0f; // 0..1: how clear the change into it is.

		bool operator==(const AudioSection&) const = default;
	};

	struct AudioAnalysis
	{
		std::string Source; // The bin item.
		double Duration = 0.0;
		double SampleRate = 0.0;
		AudioAnalysisSettings Settings;

		// Waveform: Peaks[0] at Settings.PeakRate, each next level four times coarser.
		std::vector<AudioPeaks> Peaks;

		// Rhythm (HasRhythm once the full analysis ran; Edited after a tap or nudge).
		bool HasRhythm = false;
		bool Edited = false;
		double Bpm = 0.0;
		double Phase = 0.0; // The first beat.
		std::uint32_t BeatsPerBar = 4;
		float Confidence = 0.0f;
		std::vector<double> Beats;
		std::vector<double> Bars; // Downbeats.
		std::array<std::vector<double>, OnsetBandCount> Onsets;
		double EnergyRate = 0.0;
		std::vector<float> Energy; // RMS per 1 / EnergyRate seconds (0..1 at full scale).
		std::vector<AudioSection> Sections;

		// The coarsest level with at least bucketsPerSecond (the finest when none is).
		const AudioPeaks* PeakLevel(double bucketsPerSecond) const;

		// Min/max per bucket over [from, to) at exactly bucketsPerSecond, merged from the levels.
		AudioPeaks PeakRange(double from, double to, double bucketsPerSecond) const;

		const std::vector<double>& OnsetsOf(OnsetBand band) const { return Onsets[static_cast<std::size_t>(band)]; }

		// Times of a kind within [from, to]: beat, bar, a band (low, kick...), section or onset
		// (every band). Empty for an unknown kind.
		std::vector<double> TimesOf(std::string_view kind, double from = 0.0, double to = 1.0e300) const;

		// Rebuilds the beat grid from a tempo and the time of a downbeat (marks it Edited).
		void SetRhythm(double bpm, double downbeat, std::uint32_t beatsPerBar);

		// Makes the beat nearest time a downbeat (bar phase).
		void SetDownbeat(double time);

		Tooling::Json ToJson() const;

		static AudioAnalysis FromJson(const Tooling::Json& json); // Throws std::runtime_error.

		// A compact view of [from, to) for drawing (times relative to from): length, offset
		// (= from), bpm, phase, peaks (0..1, peaksPerSecond), energy, beats, bars, kicks, snares,
		// hats, vocals and sections [{t, name}].
		Tooling::Json Summary(double from = 0.0, double to = -1.0, double peaksPerSecond = 25.0) const;
	};

	// Waveform levels only (fast: drawing can start before the rest is done).
	AudioAnalysis AnalyzeWaveform(std::span<const float> mono, double sampleRate, const AudioAnalysisSettings& settings = {});

	// Fills tempo, beats, bars, band onsets, energy and sections into an analysis made by
	// AnalyzeWaveform from the same samples.
	void AnalyzeRhythm(AudioAnalysis& analysis, std::span<const float> mono);

	// Tempo and phase fitted to tapped beat times (at least two, about one beat apart).
	bool TempoFromTaps(std::span<const double> taps, double& bpm, double& phase);

	// Analyses audio sources on a worker thread. Each request publishes the waveform first,
	// then the full analysis; Collect moves finished results into the project's cache.
	class AudioAnalyzer
	{

	  public:
		using Decoder =
			std::function<bool(const std::filesystem::path& path, std::vector<float>& mono, double& sampleRate, std::string& error)>;

		explicit AudioAnalyzer(Decoder decoder);

		~AudioAnalyzer();

		AudioAnalyzer(const AudioAnalyzer&) = delete;
		AudioAnalyzer& operator=(const AudioAnalyzer&) = delete;

		// Queues a source (a newer request for the same source replaces a queued one).
		void Request(std::string source, std::filesystem::path file, AudioAnalysisSettings settings = {});

		// Queued or running.
		bool IsBusy(std::string_view source = {}) const;

		// Moves results into project.Analyses; returns how many changed.
		std::size_t Collect(EditProject& project);

		// The last failure for a source (empty when none).
		std::string GetError(std::string_view source) const;

		// Blocks until idle or seconds pass; true when idle.
		bool Wait(double seconds) const;

	  private:
		struct Job
		{
			std::string Source;
			std::filesystem::path File;
			AudioAnalysisSettings Settings;
		};

		void Run();

		Decoder decoder;
		mutable std::mutex mutex;
		mutable std::condition_variable changed;
		std::deque<Job> queue;
		std::string running;
		std::map<std::string, AudioAnalysis> done;
		std::map<std::string, std::string> errors;
		bool stopping = false;
		std::thread worker;
	};

	// Audio analysis on the timeline. An audio clip maps source seconds to timeline seconds
	// (Start + (source - SourceIn)); these find the analysis of a clip's source.

	const AudioAnalysis* FindAnalysis(const EditProject& project, const EditClip& clip);

	// Timeline times of a kind (see AudioAnalysis::TimesOf) inside an audio clip.
	std::vector<double> ClipAnalysisTimes(const EditProject& project, const EditClip& clip, std::string_view kind);

	// The grid of an audio clip's analysis in timeline seconds (Bpm 0 when it has none).
	TimelineGrid ClipGrid(const EditProject& project, const EditClip& clip);

	// An audio clip's waveform for drawing its bar: min/max per bucket over timeline [from, to)
	// (clamped to the clip), at bucketsPerSecond of timeline time, read through the clip's
	// source in and speed (reversed below 0) from the coarsest level fine enough. Buckets line
	// up on the clip's start, so scrolling does not shimmer. With envelope, values are scaled
	// by the clip's gain and fades as played (track volume and mutes are left to the caller).
	// A frozen clip or one without an analysis yet gives no buckets.
	struct ClipWaveform
	{
		double From = 0.0; // Timeline seconds where the first bucket starts.
		AudioPeaks Peaks;  // BucketsPerSecond: the requested rate.
	};

	ClipWaveform ClipPeaks(
		const EditProject& project, const EditClip& clip, double from, double to, double bucketsPerSecond, bool envelope = true);

	// Mixer meters from the analyses (no audio tap, so they work paused and scrubbing): per
	// audio track the peak over [time - window, time] of its clips through their gain and
	// fades, times the track volume and split by pan (linear), 0 when muted or another track is
	// soloed; Master sums the tracks (clamped to 1, Clipped when the sum went over).
	struct TrackLevel
	{
		std::string Track; // "Master" for the sum.
		float Left = 0.0f; // 0..1.
		float Right = 0.0f;
		bool Audible = true;
		bool Clipped = false;
	};

	std::vector<TrackLevel> MeterLevels(const EditProject& project, const EditSequence& sequence, double time, double window = 0.05);

	// The ruler's grid at a time: the analysed audio clip under it (top-most unmuted audio
	// track first), else the sequence's own grid.
	TimelineGrid ActiveGrid(const EditProject& project, const EditSequence& sequence, double time);

	// Promotes an audio clip's grid to the sequence grid (an edit: wrap in ApplyEdit).
	void PromoteGrid(EditProject& project, EditSequence& sequence, ClipId clip);

	enum class RhythmSnap : std::uint8_t
	{
		Beat,
		Bar,
		Section,
	};

	const char* ToString(RhythmSnap kind);

	bool ParseRhythmSnap(std::string_view text, RhythmSnap& kind);

	// The nearest beat, bar or section start to a timeline time, within maxDistance seconds.
	// Beats and bars come from ActiveGrid at that time; sections from the analysed audio clips
	// (unmuted tracks) and the sequence's "section" markers. Nullopt when there is none.
	std::optional<double> SnapToRhythm(
		const EditProject& project, const EditSequence& sequence, double time, RhythmSnap kind, double maxDistance = 1.0e300);

	// Analysis times of kinds inside an audio clip as timeline markers (sections get their
	// names); replaces earlier markers of those kinds in the clip's range. Returns how many.
	std::size_t MarkersFromAnalysis(EditProject& project, EditSequence& sequence, ClipId clip, const std::vector<std::string>& kinds);

	// Beat-synced tools (edits: wrap in ApplyEdit). Grid beats come from ActiveGrid.

	// Razors a clip at every everyBeats-th beat inside it; returns the new right parts.
	std::vector<ClipId> CutOnBeats(EditProject& project, EditSequence& sequence, ClipId clip, std::uint32_t everyBeats = 1);

	// Moves each clip's start to the nearest beat within tolerance: a cut against the clip
	// before it rolls (both edges move), a free start moves the clip. Returns how many moved.
	std::size_t SnapCutsToBeats(EditProject& project, EditSequence& sequence, const std::vector<ClipId>& clips, double tolerance = 0.25);

	// Speed ramps on a recording clip at timeline times (from ClipAnalysisTimes, say low
	// onsets): the speed eases to slow at each time and back to 1 over length seconds either
	// side. Returns how many ramps.
	std::size_t RampsOnHits(EditProject& project, EditSequence& sequence, ClipId clip, std::span<const double> times, float slow = 0.35f,
		double length = 0.25, EaseSpec ease = Ease::SineInOut);

	// Where ApplyBeatHits lands bursts.
	enum class BeatHitAnchor : std::uint8_t
	{
		Beat,	// Every beat of the active grid (the analysed song under the range, else the sequence grid).
		Bar,	// Every downbeat.
		Marker, // Every sequence marker (of MarkerKind when set): marked anchors.
	};

	const char* ToString(BeatHitAnchor anchor);

	bool ParseBeatHitAnchor(std::string_view text, BeatHitAnchor& anchor);

	struct BeatHitDesc
	{
		std::string Effect; // A Beat Hits preset (BeatHitPresets).
		double From = 0.0;	// Timeline range; To <= From: the whole clip.
		double To = 0.0;
		BeatHitAnchor Anchor = BeatHitAnchor::Beat;
		std::string MarkerKind;	 // Marker anchors: only this kind (empty: any).
		std::uint32_t Every = 1; // Every n-th anchor.
		float Intensity = 1.0f;	 // 0..2.
		double Attack = -1.0;	 // Seconds; below 0: the preset's.
		double Decay = -1.0;
	};

	struct BeatHitResult
	{
		std::string Instance; // The new effect on the clip's stack.
		std::size_t Hits = 0;
	};

	// One burst of a beat hit preset on every anchor in the range (inside the clip): adds the
	// preset to the clip's effect stack and keys its hit envelope (up over Attack to 1 on the
	// anchor, down over Decay, shortened where bursts would overlap). An edit: wrap in ApplyEdit.
	BeatHitResult ApplyBeatHits(EditProject& project, EditSequence& sequence, ClipId clip, const BeatHitDesc& desc);

	// Copies of FX events (a preset, times relative to 0) at each timeline time on an FX
	// track. Returns how many events.
	std::size_t FxOnHits(EditSequence& sequence, std::string_view track, std::span<const double> times, const std::vector<FxEvent>& events);

} // namespace Swim::Replay
