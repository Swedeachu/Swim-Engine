#pragma once

#include "Engine/Systems/Replay/ReplayFx.h"
#include "Engine/Systems/Replay/ReplayLooks.h"
#include "Engine/Systems/Replay/ReplayPlayer.h"

#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Swim::Replay
{

	enum class TransitionKind : std::uint8_t
	{
		Cut,	   // Instant.
		Crossfade, // The items overlap by Duration and blend.
		Fade,	   // Out to Color over the first half of Duration, then in from it (no overlap; "dip").
		// Effect transitions: a hard cut at the item's start dressed by a screen effect over
		// Duration, centred on the cut (half before, half after; no overlap).
		WhipPan,  // Directional motion blur at Angle, Strength pixels at 1080p (default 160).
		ZoomBlur, // Radial zoom blur toward the centre, Strength 0..1 (default 0.4).
		Flash,	  // A flash of Color (default white) peaking on the cut, Strength 0..1 (default 1).
	};

	const char* ToString(TransitionKind kind);

	bool ParseTransitionKind(std::string_view text, TransitionKind& kind);

	// Where a shader transition sits on its cut: centred on it, starting at it (all after the
	// cut) or ending on it (all before).
	enum class TransitionAlign : std::uint8_t
	{
		Center,
		Start,
		End,
	};

	const char* ToString(TransitionAlign align);

	bool ParseTransitionAlign(std::string_view text, TransitionAlign& align);

	struct Transition
	{
		TransitionKind Kind = TransitionKind::Cut;
		double Duration = 0.0;
		Vec3 Color{ 0.0f, 0.0f, 0.0f };
		float Strength = 0.0f; // Effect transitions; 0 = the kind's default.
		float Angle = 0.0f;	   // WhipPan streak direction in degrees (0 = horizontal).
		// A shader transition from the registry (TransitionLibrary, EditTransitions.h) when
		// set: Kind stays Cut and the screen compositor draws it from both pictures over
		// Duration, placed by Align, its progress shaped by Easing. Unset parameters keep the
		// transition's defaults.
		std::string Name;
		TransitionAlign Align = TransitionAlign::Center;
		EaseSpec Easing = Ease::Linear;
		std::map<std::string, float> Numbers;
		std::map<std::string, Vec3> Colors;
	};

	// A colour grade at one sequence time (neutral by default); see the renderer's
	// RenderSettings::ColorGradeSettings for what each control does.
	struct GradeState
	{
		Vec3 Lift{ 0.0f, 0.0f, 0.0f };
		float LiftMaster = 0.0f;
		Vec3 Gamma{ 1.0f, 1.0f, 1.0f };
		float GammaMaster = 1.0f;
		Vec3 Gain{ 1.0f, 1.0f, 1.0f };
		float GainMaster = 1.0f;
		float Temperature = 0.0f; // -100..100.
		float Tint = 0.0f;		  // -100..100.
		float Saturation = 1.0f;
		float Vibrance = 0.0f;
		float Contrast = 1.0f;
		float Pivot = 0.18f;
		Vec3 ShadowTint{ 0.0f, 0.0f, 0.0f }; // Linear RGB added to the shadows.
		Vec3 MidTint{ 0.0f, 0.0f, 0.0f };
		Vec3 HighlightTint{ 0.0f, 0.0f, 0.0f };
		float Shoulder = 0.0f; // Highlight roll-off 0..1.
		float LutBlend = 0.0f; // The sequence's Lut mixed in 0..1.
		float Grain = 0.0f;
		float Sharpen = 0.0f;
		std::uint32_t GrainSeed = 0; // Changes 24 times a sequence second (moving grain, same on every seek).

		bool IsNeutral() const;

		bool operator==(const GradeState&) const = default;
	};

	// Per-pixel motion blur from the renderer's velocity buffer (the "Motion Blur" clip effect;
	// Engine::ApplyMotionBlur turns it into RenderSettings::MotionBlur). The streaks follow the
	// scene's motion through the time remap, so slow motion is crisp and fast ramps streak.
	struct VelocityBlurState
	{
		float Amount = 0.0f;		 // 0 = off, 1 = the shutter's true blur (up to 4).
		float ShutterAngle = 180.0f; // Degrees (360 = the whole frame interval; up to 720).
		float MaxBlur = 64.0f;		 // Longest streak, pixels at 1080p.
		float Samples = 12.0f;		 // Taps per pixel, 4..32.
		bool CameraOnly = false;	 // Only the camera's motion (objects blur as if they stood still).
		float SpeedOverride = 0.0f;	 // Above 0: streak as if the clip played at this speed, not its remap.

		bool operator==(const VelocityBlurState&) const = default;
	};

	// The screen effects at one sequence time (everything off by default). The engine
	// runtime applies them to the renderer (Runtime/SequenceEffects.h).
	struct EffectState
	{
		float Blur = 0.0f;			   // Screen blur strength 0..1.
		float MotionBlur = 0.0f;	   // Directional streak length, pixels at 1080p.
		float MotionBlurAngle = 0.0f;  // Degrees (0 = horizontal, 90 = vertical).
		float ZoomBlur = 0.0f;		   // Radial blur 0..1 (fraction of the way to ZoomCenter).
		Vec2 ZoomCenter{ 0.5f, 0.5f }; // Normalized screen point, (0, 0) top left.
		float Exposure = 0.0f;		   // Stops on the finished image.
		float Flash = 0.0f;			   // 0..1 toward FlashColor (added light).
		Vec3 FlashColor{ 1.0f, 1.0f, 1.0f };
		float Fade = 0.0f; // 0..1 toward FadeColor (covering).
		Vec3 FadeColor{ 0.0f, 0.0f, 0.0f };
		float Vignette = 0.0f;			  // 0..1.
		float Letterbox = 0.0f;			  // 0..1 of the bars that give LetterboxAspect.
		float LetterboxAspect = 2.39f;	  // Width / height inside the bars.
		float ChromaticAberration = 0.0f; // Colour split at the corners, fraction of the width.
		float Glow = 0.0f;				  // 0..1: extra bloom of the bright parts (a deep glow).
		float GlowRadius = 0.5f;		  // 0..1: how far it spreads.
		float GlowThreshold = 1.0f;		  // Brightness where it starts (lower: more of the frame glows).
		float Flare = 0.0f;				  // 0..2: a lens flare's brightness.
		Vec2 FlareCenter{ 0.5f, 0.3f };	  // Its light source, normalized screen point.
		float FlareSize = 0.1f;			  // Core radius, fraction of the frame height.
		float FlareStreak = 1.0f;		  // 0..2: the horizontal streak's length.
		Vec3 FlareColor{ 1.0f, 0.8f, 0.6f };
		VelocityBlurState VelocityBlur;

		GradeState Grade; // From the effect tracks' grade channels.
		LookState Look;	  // Editing looks from clip effects (glow, halation, pixel sort, lens...).

		bool operator==(const EffectState&) const = default;
	};

	// Effect channels keyed on the sequence timeline, by name: blur, motion_blur,
	// motion_angle, zoom_blur, zoom_x, zoom_y, exposure, flash, fade, vignette, letterbox,
	// letterbox_aspect, chromatic (floats) and flash_color, fade_color (linear RGB).
	struct EffectTracks
	{
		std::map<std::string, Track<float>> Floats;
		std::map<std::string, Track<Vec3>> Colors;

		static bool IsFloatChannel(std::string_view name);

		static bool IsColorChannel(std::string_view name);

		static const std::vector<std::string>& FloatChannels();

		static const std::vector<std::string>& ColorChannels();

		// The colour grade's channels (among the two lists above).
		static const std::vector<std::string>& GradeChannels();

		EffectState Evaluate(double time) const;

		bool Empty() const { return Floats.empty() && Colors.empty(); }
	};

	// An audio effect (Engine::AudioEffectLibrary id) with keyed parameters (unkeyed ones keep
	// their defaults). Clip effects are keyed in file seconds, bus effects in sequence seconds.
	struct AudioEffectKeys
	{
		std::string Effect;
		bool Enabled = true;
		std::map<std::string, Track<float>> Params;
	};

	// An audio file on the sequence timeline: file second FileOffset is heard at Start
	// (sequence seconds) and the clip lasts Length seconds (below 0: to the end of the
	// file), at Gain with fades in and out over FadeIn / FadeOut seconds.
	struct AudioClip
	{
		std::string Name;
		std::string Path;
		double Start = 0.0;
		double FileOffset = 0.0;
		double Length = -1.0;
		float Gain = 1.0f;
		double FadeIn = 0.0;
		double FadeOut = 0.0;
		bool Muted = false;
		float Pan = 0.0f; // -1..1 (left to right).
		std::vector<AudioEffectKeys> Effects; // The clip's own chain, in order.
		std::string Bus;					  // The bus it mixes into (an edit track's id): its bus effects apply.

		// Sequence time where it ends (fileDuration: the file's length, 0 when unknown).
		double End(double fileDuration = 0.0) const;

		// Gain at a sequence time, fades applied (0 outside the clip or when muted).
		float GainAt(double time, double fileDuration = 0.0) const;

		// File seconds heard at a sequence time.
		double FileTime(double time) const { return FileOffset + (time - Start); }
	};

	// One recording in a sequence, played from In to Out of its own timeline (its
	// project's edits applied). Enter is the transition from the previous item.
	struct SequenceItem
	{
		std::string Name;
		std::string Recording;
		std::string Project; // Optional project file for the recording.
		double In = 0.0;
		double Out = -1.0; // Below In: the end of the item's timeline.
		Transition Enter;
		// Item timeline seconds per sequence second: 0 holds In (a freeze), below 0 plays from
		// Out back toward In.
		double Speed = 1.0;
		// Sequence seconds the item occupies; below 0: |Out - In| / |Speed| (Out - In when
		// frozen). Set, the item takes exactly this long whatever its recording's length turns
		// out to be, holding its last frame past Out: a host laying out its own timeline sets
		// it so every later item starts where that timeline says.
		double Length = -1.0;
	};

	// Where an item sits on the sequence timeline.
	struct SequenceSpan
	{
		double Start = 0.0; // Sequence seconds.
		double End = 0.0;
		double In = 0.0;	// Item timeline seconds at Start (Out when playing backwards).
		double Speed = 1.0; // Item timeline seconds per sequence second.
		double Low = 0.0;	// The item timeline range it plays within (In..Out, clamped to its length).
		double High = 0.0;

		// Item timeline seconds at a sequence time (held at the ends).
		double ItemTime(double time) const;
	};

	// What plays at one sequence time: Primary fully, Secondary blended over it by
	// Weight (crossfades), and FadeAmount of FadeColor over both (fades).
	struct SequenceSample
	{
		int Primary = -1;
		int Secondary = -1;
		double PrimaryTime = 0.0; // Item timeline seconds.
		double SecondaryTime = 0.0;
		float Weight = 0.0f;
		Vec3 FadeColor{ 0.0f, 0.0f, 0.0f };
		float FadeAmount = 0.0f;
	};

	// The effect contribution of the transitions around a sequence time (effect kinds only).
	EffectState TransitionEffects(const std::vector<SequenceItem>& items, std::span<const SequenceSpan> spans, double time);

	// Effect tracks plus transitions: amounts add (clamped), the stronger side's colour wins.
	EffectState CombineEffects(const EffectState& tracks, const EffectState& transitions);

	// Several recordings played back to back with transitions, plus audio clips and effect
	// tracks on the sequence (edit) timeline, kept as readable JSON.
	class ReplaySequence
	{

	  public:
		std::vector<SequenceItem> Items;
		std::vector<AudioClip> Audio;
		EffectTracks Effects;
		// A 3D LUT file (.cube, relative to the sequence) the grade mixes in by lut_blend.
		std::string Lut;
		// Screen-space effects placed on the timeline (ReplayFx.h), in no particular order.
		std::vector<FxEvent> Fx;

		// An id no effect in Fx uses.
		std::uint32_t NextFxId() const;

		// Spans from item lengths (the timeline length of each item's recording and
		// project; Out clamps to it). A crossfade overlaps the previous item and is
		// limited to half of either item.
		std::vector<SequenceSpan> Layout(std::span<const double> itemLengths) const;

		static SequenceSample Sample(const std::vector<SequenceItem>& items, std::span<const SequenceSpan> spans, double time);

		Tooling::Json ToJson() const;

		static ReplaySequence FromJson(const Tooling::Json& json); // Throws std::runtime_error.

		bool Save(const std::filesystem::path& path) const;

		bool Load(const std::filesystem::path& path, std::string* error = nullptr);

		// Undo history (items, audio and effects): call Checkpoint before each change.
		void Checkpoint();

		bool Undo();

		bool Redo();

		// Restores the last checkpoint and forgets it (a change that failed half way).
		bool Revert();

		bool CanUndo() const { return !undo.empty(); }

		bool CanRedo() const { return !redo.empty(); }

		static constexpr std::size_t MaxHistory = 256;

		// Takes another sequence's items, audio and effects (the history stays).
		void CopyContent(const ReplaySequence& other);

	  private:
		std::vector<std::string> undo;
		std::vector<std::string> redo;
	};

	// The players of the items playing now (Secondary only during a crossfade).
	struct SequenceView
	{
		double Time = 0.0;
		ReplayPlayer* Primary = nullptr;
		ReplayPlayer* Secondary = nullptr;
		int PrimaryIndex = -1;
		int SecondaryIndex = -1;
		float Weight = 0.0f; // Secondary over Primary.
		Vec3 FadeColor{ 0.0f, 0.0f, 0.0f };
		float FadeAmount = 0.0f;
		// Effect tracks and transitions at Time (fade transitions included in Fade).
		EffectState Effects;
		// The screen-space effects live at Time (SequencePlayer::SampleFx).
		FxState Fx;
		// The next item, positioned at its start ahead of the cut (PreloadSeconds) so the
		// host can bring its scene in early; -1 when none.
		ReplayPlayer* Next = nullptr;
		int NextIndex = -1;
		// Counts primary item changes; the host re-presents when it changes.
		std::uint64_t Switches = 0;
	};

	// What a timeline-following consumer (audio) needs from a transport.
	struct TimelineClock
	{
		double Time = 0.0;
		bool Playing = false;
		double Speed = 1.0;
		std::uint64_t Discontinuities = 0; // Changes on seeks and jumps: resync.
	};

	// Plays a sequence: opens each item's player when first needed and keeps the playing
	// items at their item times (stepped forward while playing so events fire).
	class SequencePlayer
	{

	  public:
		SequencePlayer() = default;

		~SequencePlayer(); // Waits for items still opening in the background.

		SequencePlayer(const SequencePlayer&) = delete;

		SequencePlayer& operator=(const SequencePlayer&) = delete;

		ReplaySequence& GetSequence() { return sequence; }

		const ReplaySequence& GetSequence() const { return sequence; }

		// Root that relative item paths resolve against.
		void SetRoot(std::filesystem::path root) { this->root = std::move(root); }

		// Opens an item's recording into a player (default: Open, then the project).
		using Opener = std::function<bool(ReplayPlayer& player, const SequenceItem& item, std::string& error)>;

		void SetOpener(Opener opener) { this->opener = std::move(opener); }

		// Background opening: items open (and seek to their in-point) on worker threads, and Seek
		// and Update never wait for one; an item shows (View.Primary...) from the first Update
		// after its player is ready. Until an item's length is known, the layout takes its Out
		// (0 without one) and lays out again once it is. The opener then runs on a worker
		// thread with a copy of the item: it must not touch state the main thread changes.
		// GetPlayer still waits for the item it is asked for.
		void SetBackgroundOpen(bool on) { background = on; }

		bool IsBackgroundOpen() const { return background; }

		// Items opening in the background.
		std::size_t GetOpening() const;

		// True while one of the items' slots owns this player. Changed() (and closing) destroys
		// the players of edited items: a host that keeps a player pointer across frames (to
		// present it) checks this first and lets go of one that is no longer held.
		bool Holds(const ReplayPlayer* player) const;

		// Call after editing the items (players of changed items reopen).
		void Changed();

		// Call after an item's project changed (its length may differ): lays out again.
		void Invalidate() { layoutDirty = true; }

		void Play() { playing = true; }

		void Pause() { playing = false; }

		bool IsPlaying() const { return playing; }

		void Seek(double time);

		double GetTime() const { return time; }

		// Counts seeks (and items changing): anything following the timeline resyncs.
		std::uint64_t GetDiscontinuities() const { return discontinuities; }

		TimelineClock GetClock() const { return { time, playing, 1.0, discontinuities }; }

		// A master clock (the audio's heard position in sequence seconds, see
		// Engine::TimelineAudio::GetClockTime). While playing, the timeline is pulled toward it
		// (about 0.1 s to settle) so video stays on the music; offsets over MaxClockOffset are
		// ignored. Unset: the timeline follows Update's dt only.
		void SetClock(std::function<std::optional<double>()> clock) { this->clock = std::move(clock); }

		static constexpr double MaxClockOffset = 0.5;

		// How far ahead of a cut the next item is positioned at its start (seconds).
		double PreloadSeconds = 2.0;

		// With background opening: how far ahead of its cut the next item starts opening, so a
		// big recording is open (and pre-rolled) by the time PreloadSeconds comes.
		double OpenAheadSeconds = 10.0;

		// Called once as each next item, already positioned at its start, comes within seconds
		// of its cut (at most PreloadSeconds; again after a seek): the host warms its assets
		// there (ReplayAssetCache::Warm) so the cut neither stalls nor pops. Empty fn: off.
		using Preroll = std::function<void(ReplayPlayer& next, const SequenceItem& item)>;

		void SetPreroll(double seconds, Preroll fn)
		{
			prerollSeconds = seconds;
			preroll = std::move(fn);
			prerolled = -1;
		}

		double GetLength();

		const std::vector<SequenceSpan>& GetSpans();

		// Advances while playing and positions the players.
		const SequenceView& Update(double dt);

		const SequenceView& GetView() const { return view; }

		// The item's player, opening it if needed (nullptr when it cannot be opened; the
		// error is kept in GetError).
		ReplayPlayer* GetPlayer(std::size_t index);

		const std::string& GetError(std::size_t index) const;

		// The sequence's effects at a sequence time. Scene-clock effects age through the
		// recording time of the item playing at their spawn (its time remap, continued past
		// the item's span); when that item cannot be opened they age in sequence seconds.
		FxState SampleFx(double time);

	  private:
		struct Opened
		{
			std::unique_ptr<ReplayPlayer> Player;
			std::string Error;
		};

		struct Slot
		{
			std::string Recording;
			std::string Project;
			std::unique_ptr<ReplayPlayer> Player;
			std::string Error;
			bool Tried = false;
			std::future<Opened> Opening; // Background open in flight.
		};

		static Opened OpenItem(const SequenceItem& item, const std::filesystem::path& root, const Opener& opener);

		// Starts a background open of an item not tried yet.
		void Request(std::size_t index);

		// Takes a finished background open into its slot (wait: block until it is).
		void Adopt(Slot& slot, bool wait);

		// The item's player without waiting (background), else GetPlayer.
		ReplayPlayer* TryPlayer(std::size_t index);

		void Place(int index, double itemTime, double dt);

		void Preload(const SequenceSample& sample);

		ReplaySequence sequence;
		std::filesystem::path root;
		Opener opener;
		std::vector<Slot> slots;
		std::vector<std::future<Opened>> abandoned; // Opens of items edited away, dropped when done.
		bool background = false;
		std::vector<SequenceSpan> spans;
		bool layoutDirty = true;
		double time = 0.0;
		bool playing = false;
		std::uint64_t discontinuities = 0;
		std::function<std::optional<double>()> clock;
		SequenceView view;
		double prerollSeconds = 1.0;
		Preroll preroll;
		std::ptrdiff_t prerolled = -1; // The item last pre-rolled, at prerolledAt discontinuities.
		std::uint64_t prerolledAt = 0;
	};

} // namespace Swim::Replay
