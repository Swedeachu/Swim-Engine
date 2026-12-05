#pragma once

#include "Engine/Systems/Replay/ReplayAssetStore.h"
#include "Engine/Systems/Replay/ReplayFile.h"
#include "Engine/Systems/Replay/ReplayProject.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>

namespace Swim::Replay
{

	// The evaluated scene at one timeline time: recorded nodes interpolated between
	// frames with the project's edits applied, plus added nodes, the camera and the
	// environment overrides.
	struct ReplayView
	{
		double Time = 0.0;				 // Timeline seconds.
		double RecordingTime = 0.0;		 // After the time remap.
		std::vector<NodeState> Nodes;	 // Sorted by id; hidden nodes keep Visible = false.
		std::vector<ReplayEvent> Events; // Crossed since the previous update while playing forward.
		CameraPose Camera;
		std::map<std::string, Value> Environment;
	};

	// Receives scene changes from ReplayPlayer::Present. The engine's scene presenter
	// builds entities through a resolver; a game may implement its own for its kinds.
	class IReplayPresenter
	{

	  public:
		virtual ~IReplayPresenter() = default;

		virtual void OnAdd(const NodeState& node) = 0;

		virtual void OnUpdate(const NodeState& node, const NodeState& before) = 0;

		virtual void OnRemove(const NodeState& node) = 0;

		virtual void OnEvent(const ReplayEvent&) {}

		virtual void OnCamera(const CameraPose&) {}

		virtual void OnEnvironment(const std::map<std::string, Value>&) {}
	};

	// Turns an asset of the recording (or a project's added asset) into whatever the
	// game loads: a key-only record by its key, a cached one from its bytes.
	class IReplayAssetResolver
	{

	  public:
		virtual ~IReplayAssetResolver() = default;

		// Returns an opaque handle the presenter understands (0: unresolved). data is
		// empty for key-only assets.
		virtual std::uint64_t Resolve(const AssetRecord& asset, std::span<const std::uint8_t> data) = 0;
	};

	class ReplayPlayer
	{

	  public:
		bool Open(const std::filesystem::path& path, std::string* error = nullptr);

		void Close();

		bool IsOpen() const { return reader.IsOpen(); }

		ReplayReader& GetReader() { return reader; }

		// The recording's markers with Time in recording seconds from its start (the time
		// ReplayProject::ToRecordingTime gives), sorted by time.
		std::vector<RecordedMarker> GetMarkers() const;

		ReplayProject& GetProject() { return project; }

		const ReplayProject& GetProject() const { return project; }

		// The recording's names plus names the project introduced.
		NameTable& GetNames() { return names; }

		const NameTable& GetNames() const { return names; }

		// Transport (timeline seconds).
		void Play() { playing = true; }

		void Pause() { playing = false; }

		bool IsPlaying() const { return playing; }

		void SetSpeed(double speed);

		double GetSpeed() const { return speed; }

		void Seek(double time);

		// Moves by whole recording frames (negative: back) and pauses.
		void Step(int frames);

		double GetTime() const { return time; }

		// Counts seeks, steps and jumps: anything following the timeline (music) resyncs
		// when it changes.
		std::uint64_t GetDiscontinuities() const { return discontinuities; }

		// Timeline length: the project's, or the recording's duration through the remap.
		double GetLength() const;

		// Advances while playing (dt in real seconds times speed) and evaluates.
		const ReplayView& Update(double dt);

		// Re-evaluates at the current time (after edits) without advancing or firing events.
		const ReplayView& Refresh();

		const ReplayView& GetView() const { return view; }

		// The view at another timeline time (camera, nodes, environment; no events) without
		// moving the transport or the presented view (previews, contact sheets, trajectories).
		ReplayView Peek(double timelineTime);

		// Sends the difference between the last presented view and the current one.
		void Present(IReplayPresenter& presenter);

		// Forgets what was presented (the next Present re-adds everything).
		void ResetPresented() { presented.clear(); }

		// Asset records by id: the recording's, then the project's (swaps, added nodes). With an
		// asset store, a key-only record the store holds bytes for reads as cached (HasData, the
		// stored hash), so presenters draw it from the bytes.
		const AssetRecord* GetAsset(AssetId id) const;

		// An asset's bytes: from the asset store first, then the recording.
		std::vector<std::uint8_t> LoadAssetData(AssetId id);

		// Resolves assets from a project's store before the recording (and before any host
		// source). Null: the recording only.
		void SetAssetStore(std::shared_ptr<const ReplayAssetStore> store);

		const std::shared_ptr<const ReplayAssetStore>& GetAssetStore() const { return assetStore; }

		// The store file holding an asset's bytes (for players that open files, such as audio).
		std::optional<std::filesystem::path> GetAssetFile(AssetId id) const;

		// Where an asset's bytes are, as LoadAssetData finds them (the store's file, else the
		// range in the recording), so another thread can read them with a stream of its own.
		std::optional<AssetBytesAt> FindAssetData(AssetId id) const;

		// Key-only assets nothing here can draw from bytes (the recording has none and the store
		// lacks them): the host may offer a one-time repair (ReplayAssetStore::Repair).
		std::vector<AssetRecord> GetKeyOnlyAssets() const;

		// The id for a project asset reference (created on first use).
		AssetId ProjectAsset(const AssetRef& ref);

		// A node in the current view (nullptr if absent).
		const NodeState* FindNode(NodeId id) const;

		// World pose of a node in the current view, following parents.
		Transform WorldPose(NodeId id) const;

		// Recorded world pose of a node at any timeline time (for camera targets in tools).
		std::optional<Transform> SampleNode(NodeId id, double timelineTime);

		// Shows a camera layer in place of the project's own camera (its cuts and shots) until
		// cleared (nullptr). Its key times map to timeline time as scale * key + offset (scale
		// above 0, else 1). The camera is re-evaluated now; the layer is copied.
		void SetCameraOverride(const CameraLayer* layer, double scale = 1.0, double offset = 0.0);

		bool HasCameraOverride() const { return cameraOverride.has_value(); }

	  private:
		void Evaluate(double recordingTime, bool collectEvents);

		void LoadFrames(std::size_t frame, bool collectEvents);

		void ApplyEdits();

		void EvaluateCamera();

		// A smoothed rig's position and look point at timeline time from the spring run over the
		// recent history (CameraRig::PositionHalfLife / RotationHalfLife).
		void SmoothRig(const ReplayProject& rigs, const CameraRig& rig, const Shot* shot, const CameraPath* shotPath, float recordedFov,
			Vec3& position, Vec3& aim);

		double RecordingTimeAt(double timelineTime) const;

		double TimelineTimeAt(double recordingTime) const;

		ReplayReader reader;
		ReplayProject project;
		NameTable names;
		std::vector<AssetRecord> projectAssets;
		std::map<AssetRef, AssetId> projectAssetIds;
		std::shared_ptr<const ReplayAssetStore> assetStore;
		mutable std::map<AssetId, AssetRecord> storedRecords; // Key-only records the store resolves.

		double time = 0.0;
		std::uint64_t discontinuities = 0;
		double speed = 1.0;
		bool playing = false;

		// Decoded frames around the current time: frameA <= time < frameB.
		std::size_t frameA = SIZE_MAX;
		std::vector<NodeState> stateA;
		std::vector<NodeState> stateB; // frameA + 1 when haveB.
		std::vector<ReplayEvent> eventsB;
		bool haveB = false;

		// The frames on either side of A and B (frameA - 1 and frameA + 2): positions follow a
		// C1 curve through them, so slow motion has no corner at every recorded frame.
		struct Around
		{
			std::vector<NodeState> Prev;
			std::vector<NodeState> Next;
			std::vector<ReplayEvent> NextEvents;
			bool HavePrev = false;
			bool HaveNext = false;
		};

		Around around;
		std::vector<ReplayEvent> pendingEvents;
		std::map<std::string, Value> presentedEnvironment;

		ReplayView view;
		std::unordered_map<NodeId, NodeState> presented;

		// The unsmoothed position and look point of the smoothed rig on a 1/60 s grid (cleared
		// by Refresh), and the recording state it was read from.
		struct RigHistory
		{
			std::string Rig;
			std::map<std::int64_t, std::pair<Vec3, Vec3>> Samples;
			std::size_t Frame = SIZE_MAX;
			std::vector<NodeState> State;
			std::vector<NodeState> Next; // Frame + 1 when HaveNext.
			bool HaveNext = false;
		};

		RigHistory rigHistory;

		// SetCameraOverride's layer, retimed: one rig (OverrideRig) and its paths.
		std::optional<ReplayProject> cameraOverride;
	};

} // namespace Swim::Replay
