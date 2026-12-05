#pragma once

#include "Engine/Systems/Replay/EditProject.h"
#include "Engine/Systems/Replay/EditTransitions.h"
#include "Engine/Systems/Replay/ReplayAssetStore.h"
#include "Engine/Systems/Replay/ReplayPlayer.h"
#include "Engine/Systems/Replay/ReplaySequence.h"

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

	// What an edit shows at one time: the top-most active video clip (Primary), a clip
	// blended over it by Weight during a crossfade (Secondary), a fade colour, the screen
	// effects and grade of the clip plus the adjustment clips above it, and the FX. Shaped like
	// SequenceView so hosts present both the same way.
	// A picture clip showing: its image and where it sits on screen (TransformState: centre
	// offsets as fractions of the frame, scale 1 = the image fit inside the frame, opacity).
	struct EditPictureView
	{
		ClipId Clip = NoClip;
		std::string Track;
		std::string Image; // Bin item id.
		std::filesystem::path Path;
		double Source = 0.0; // The clip's source seconds (seconds since its start, at speed 1).
		TransformState Transform;
		PictureBlend Blend = PictureBlend::Normal;
		// Its track is below the video clip showing (the picture shows only where the video,
		// placed by EditView::Transform, does not cover the frame).
		bool Below = false;
	};

	struct EditView
	{
		double Time = 0.0;
		ReplayPlayer* Primary = nullptr;
		ClipId PrimaryClip = NoClip;
		ReplayPlayer* Secondary = nullptr;
		ClipId SecondaryClip = NoClip;
		float Weight = 0.0f; // Secondary over Primary.
		Vec3 FadeColor{ 0.0f, 0.0f, 0.0f };
		float FadeAmount = 0.0f;
		EffectState Effects; // Fades and transition effects included.
		// Recording seconds per sequence second of Primary (RecordingRate): what the motion blur's
		// speed override and Engine::ApplyMotionBlur read.
		double Speed = 1.0;
		// Where the Primary and Secondary frames sit on screen (the clips' Transform).
		TransformState Transform;
		TransformState SecondaryTransform;
		// A shader transition showing now (Active): Primary is the side the timeline shows
		// (From before the cut, To after), Secondary the other side at its own time, and
		// Weight stays 0. Drive Engine::ScreenTransition with it (docs/Replay.md).
		EditTransitionView Transition;
		// Text clips showing (titles and 3D text), bottom to top.
		std::vector<EditTextView> Texts;
		// Shader clips showing, bottom track first.
		std::vector<EditShaderView> Shaders;
		// Picture clips showing (images over what is below), bottom track first.
		std::vector<EditPictureView> Pictures;
		// Scene objects (imported models) of the Primary and Secondary clips, evaluated.
		std::vector<EditObjectView> Objects;
		std::vector<EditObjectView> SecondaryObjects;
		// The grade's LUT (resolved file; empty: none) from the top-most clip that names one.
		std::filesystem::path Lut;
		FxState Fx;
		// The camera-path layers driving the Primary and Secondary cameras (NoClip: the clip's own
		// camera), and the Primary layer's source seconds (its key times) now.
		ClipId CameraLayer = NoClip;
		double CameraLayerSource = 0.0;
		ClipId SecondaryCameraLayer = NoClip;
		// The next clip to come on top, positioned at its start ahead of the cut, with the camera it
		// will show there (its camera-path layer installed), so preloading can look around it.
		ReplayPlayer* Next = nullptr;
		ClipId NextClip = NoClip;
		// Counts primary clip changes and rebuilds: the host re-presents when it moves.
		std::uint64_t Switches = 0;
	};

	// The clip showing at a time and its own (source) time: what EditPlayer resolves.
	struct EditHit
	{
		const EditClip* Clip = nullptr;
		const EditSequence* Sequence = nullptr; // Where the clip sits (nested sequences resolve inside).
		int Track = -1;							// Index in Sequence->Tracks.
		double Time = 0.0;						// Time in Sequence.
		double Source = 0.0;					// Clip source seconds (the recording player's timeline).
		EffectState Effects;					// The clip's effects and every adjustment above it, outer levels included.
		TransformState Transform;				// The clip's (a nesting clip's when it has one).
		std::string Lut;						// Bin item id or path.
	};

	// The top-most enabled video clip at a time below track index belowTrack (-1: all),
	// resolving nested sequences. Headless: no players are needed.
	EditHit ResolveVideo(const EditProject& project, const EditSequence& sequence, double time, int belowTrack = -1);

	// The camera-path layer driving the camera of a clip on track index aboveTrack (-1: any
	// track) at a time: the top-most unmuted camera track above it whose enabled clip covers the
	// time and places a camera. Null: the clip's own camera. Headless.
	const EditClip* ResolveCameraLayer(const EditSequence& sequence, double time, int aboveTrack = -1);

	// A hit clip's scene objects at its source time (ModelPath resolved), headless.
	std::vector<EditObjectView> ResolveObjects(const EditProject& project, const EditHit& hit);

	// The text clips showing at a time, bottom track first (top-level sequence), headless.
	std::vector<EditTextView> ResolveTexts(const EditProject& project, const EditSequence& sequence, double time);

	// The picture clips showing at a time, bottom track first, headless.
	std::vector<EditPictureView> ResolvePictures(const EditProject& project, const EditSequence& sequence, double time);

	// The shader clips showing at a time (video and adjustment tracks), bottom track first.
	std::vector<EditShaderView> ResolveShaders(const EditProject& project, const EditSequence& sequence, double time);

	// The shader transition showing at a time (Active false: none), headless.
	EditTransitionView ResolveTransition(const EditProject& project, const EditSequence& sequence, double time);

	// The audio tracks as clips for Engine::TimelineAudio::Sync: solo, mute, track volume and
	// pan applied, crossfades at clip starts extend the clip before; each clip's audio effect
	// chain, and Bus = its track's id (SequenceAudioBuses gives the tracks' chains).
	std::vector<AudioClip> FlattenAudio(const EditProject& project, const EditSequence& sequence);

	struct EditPlayerDesc
	{
		// Opens a recording clip into a player. Default: Open the bin item's file (resolved
		// against the project folder) and use the clip's project.
		std::function<bool(ReplayPlayer& player, const EditProject& project, const EditClip& clip, std::string& error)> Opener;
		// Given to every player (stored asset bytes first).
		std::shared_ptr<const ReplayAssetStore> Store;
		// How far ahead of a cut the next clip is positioned (seconds).
		double PreloadSeconds = 2.0;
		// With BackgroundOpen: how far ahead of its cut the next clip starts opening, so a big
		// recording is open (and pre-rolled) by the time PreloadSeconds comes.
		double OpenAheadSeconds = 10.0;
		// Players kept open for clips that are not showing.
		std::size_t SparePlayers = 6;
		// Clips open (and seek to their in-point) on worker threads: Seek and Update never wait
		// for one, and a clip shows (View.Primary...) from the first Update after its player is
		// ready. The Opener then runs on a worker thread with a copy of the clip and must not
		// rely on the project staying unchanged meanwhile. GetPlayer still waits.
		bool BackgroundOpen = false;
	};

	// Plays an edit: opens a player per recording clip when first needed, keeps the showing
	// clips at their source times (stepped while playing so events fire), and follows edits
	// (the project's revision) without being reopened.
	class EditPlayer
	{

	  public:
		explicit EditPlayer(EditPlayerDesc desc = {});

		~EditPlayer(); // Waits for clips still opening in the background.

		EditPlayer(const EditPlayer&) = delete;

		EditPlayer& operator=(const EditPlayer&) = delete;

		// Clips opening in the background.
		std::size_t GetOpening() const;

		// True while one of the clips' slots owns this player. Edits, Trim and Close destroy
		// players: a host that keeps a player pointer across frames checks this first.
		bool Holds(const ReplayPlayer* player) const;

		// Plays a sequence of the project (empty: the main one). The project must outlive the
		// player or the next Open.
		void Open(EditProject& project, std::string_view sequence = {});

		void Close();

		void Play() { playing = true; }

		void Pause() { playing = false; }

		bool IsPlaying() const { return playing; }

		// Timeline seconds per second (below 0: backwards).
		void SetSpeed(double speed);

		double GetSpeed() const { return speed; }

		void Seek(double time);

		double GetTime() const { return time; }

		double GetLength() const;

		std::uint64_t GetDiscontinuities() const { return discontinuities; }

		TimelineClock GetClock() const { return { time, playing, speed, discontinuities }; }

		// A master clock (the audio as heard, Engine::TimelineAudio::GetClockTime): while
		// playing forward at 1x the timeline is pulled toward it.
		void SetClock(std::function<std::optional<double>()> clock) { this->clock = std::move(clock); }

		static constexpr double MaxClockOffset = 0.5;

		// Advances while playing and positions the players; rebuilds after edits.
		const EditView& Update(double dt);

		const EditView& GetView() const { return view; }

		// The audio tracks for Engine::TimelineAudio::Sync (rebuilt after edits).
		std::span<const AudioClip> GetAudioClips();

		// A recording clip's player, opening it if needed (nullptr when it cannot be opened;
		// the error is kept in GetError).
		ReplayPlayer* GetPlayer(ClipId clip);

		std::string GetError(ClipId clip) const;

		// The FX at a time; scene-clock effects age through the recording of the clip under
		// their spawn (its speed and time remap).
		FxState SampleFx(double time) const;

		const EditSequence* GetSequence() const;

		// Called once as each next top clip, already positioned at its in-point, comes within
		// seconds of its cut (at most PreloadSeconds; again after a seek or an edit): the host
		// warms its assets there (ReplayAssetCache::Warm). Empty fn: off.
		using Preroll = std::function<void(ReplayPlayer& next, const EditClip& clip)>;

		void SetPreroll(double seconds, Preroll fn)
		{
			prerollSeconds = seconds;
			preroll = std::move(fn);
			prerolled = NoClip;
		}

	  private:
		struct Opened
		{
			std::unique_ptr<ReplayPlayer> Player;
			std::string Error;
		};

		struct Slot
		{
			std::string Source;
			std::unique_ptr<ReplayPlayer> Player;
			std::string Error;
			std::uint64_t LastUsed = 0;
			std::future<Opened> Opening; // Background open in flight.
			std::uint64_t Revision = 0;	 // The project revision the open started from.
			// The camera-path layer installed on Player (SetCameraOverride) and its timing.
			ClipId Layer = NoClip;
			std::uint64_t LayerRevision = 0;
			double LayerScale = 0.0;
			double LayerOffset = 0.0;
		};

		// Starts opening a clip (in the background, or now); false when it is not a recording.
		bool Request(ClipId clip, bool wait);

		// Takes a finished background open into its slot (wait: block until it is).
		void Adopt(ClipId clip, Slot& slot, bool wait);

		// A slot about to go: an open in flight finishes on its own.
		void Abandon(Slot& slot);

		// A clip's player without waiting (background), else GetPlayer.
		ReplayPlayer* TryPlayer(ClipId clip);

		void Rebuild();

		void Place(const EditHit& hit, double dt);

		// Installs (or clears) the camera-path layer over a hit on its player; returns the layer.
		const EditClip* DriveCamera(const EditHit& hit);

		// The same for a clip on a track of a sequence at a sequence time and source time.
		const EditClip* DriveCamera(const EditSequence& sequence, int track, const EditClip& clip, double time, double source);

		ReplayPlayer* PlayerFor(const EditHit& hit);

		void Preload(const EditSequence& sequence);

		void Trim();

		EditPlayerDesc desc;
		EditProject* project = nullptr;
		std::string sequenceId;
		std::map<ClipId, Slot> slots;
		std::vector<std::future<Opened>> abandoned;
		std::uint64_t revision = ~std::uint64_t{ 0 };
		std::uint64_t frame = 0;
		std::vector<AudioClip> audio;
		bool audioDirty = true;
		double time = 0.0;
		double speed = 1.0;
		bool playing = false;
		double prerollSeconds = 1.0;
		Preroll preroll;
		ClipId prerolled = NoClip; // The clip last pre-rolled, at prerolledAt (discontinuities + revision).
		std::uint64_t prerolledAt = 0;
		std::uint64_t discontinuities = 0;
		std::function<std::optional<double>()> clock;
		EditView view;
	};

} // namespace Swim::Replay
