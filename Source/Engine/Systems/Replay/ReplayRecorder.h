#pragma once

#include "Engine/Systems/Replay/ReplayFile.h"

#include <atomic>
#include <deque>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <thread>
#include <tuple>
#include <unordered_map>

namespace Swim::Replay
{

	class ReplayCapture;
	class ReplayRecorder;

	// Something that contributes to the recorded scene each frame. The engine's scene
	// source covers entities (meshes, lights, emitters, cameras) and sounds; a game
	// adds a source only for what it draws outside the entity scene (for example a
	// custom render feature), as ordinary "mesh" nodes with mesh/texture assets.
	class IReplayCaptureSource
	{

	  public:
		virtual ~IReplayCaptureSource() = default;

		virtual void Capture(ReplayCapture& capture) = 0;

		// False while the source still owes part of the scene it saw when the recording started
		// (work on a worker thread): the recording's first frame waits for every source, up to
		// ReplayRecorderDesc::MaxStartWait, so time 0 already shows the whole scene.
		virtual bool IsReady() const { return true; }
	};

	// Decides whether an asset can be found again at playback from its key alone. The
	// game knows (pack files, registered names it recreates); unresolvable assets with
	// bytes are cached in the recording once per content hash.
	using ReplayAssetPolicy = std::function<bool(const AssetRecord& asset)>;

	// The engine's default policy, for a game policy to fall back on: sounds and named
	// meshes/textures (cooked paths) are found again by key; procedural ("Procedural/...")
	// meshes and textures, materials, effects and other data are cached.
	bool DefaultIsResolvable(const AssetRecord& asset);

	struct ReplayRecorderDesc
	{
		double KeyframeInterval = 5.0;	// Seconds between full keyframes (seek cost).
		std::string Metadata;			// Free text for the game (often JSON): title, map, version.
		ReplayAssetPolicy IsResolvable; // Empty: DefaultIsResolvable. Only asked for assets given with bytes.
		// Self-contained recordings: every asset given with bytes is cached (IsResolvable is
		// not asked), and sources are asked to supply bytes for assets they would otherwise
		// give by key alone (ReplayCapture::CachesAllBytes). The host's policy decides.
		bool CacheAllBytes = false;
		// Seconds the first frame may wait for sources that are not ready (IsReady); frames
		// captured meanwhile are not written, their events carry over to the first one.
		double MaxStartWait = 2.0;
		// Rolling recordings (StartRolling): the most bytes kept in memory (frames plus cached
		// asset bytes; 0: no cap). Past it the oldest frames go even inside the time window, a
		// keyframe interval at a time; the newest interval always stays.
		std::uint64_t RollingMaxBytes = 0;
	};

	// Rolling recordings take a keyframe at least this often (a saved clip starts on one).
	inline constexpr double RollingKeyframeInterval = 2.0;

	// What SaveRolling wrote.
	struct RollingSaveResult
	{
		bool Ok = false;
		std::string Error;
		std::filesystem::path Path;
		double Duration = 0.0; // Seconds of recording saved.
		std::size_t Frames = 0;
		std::uint64_t Bytes = 0; // File size.
	};

	// What a source writes into during Capture.
	class ReplayCapture
	{

	  public:
		NameId Name(std::string_view name);

		// The node with this id for this frame, created from the previous frame's state
		// (so a source may update only what changed) or blank. Nodes not touched this
		// frame are removed unless kept with Keep.
		NodeState& Node(NodeId id);

		// Keeps a node from the previous frame unchanged (a static object). Cheap: nothing is
		// copied or compared.
		void Keep(NodeId id);

		// A node that stays in every frame, unchanged, until Remove, with no Keep needed: a
		// streamed world's static sections. Created blank or from its current state, like Node;
		// call it again whenever it changes. Frames cost nothing for persistent nodes that did
		// not change (keyframes still write them all).
		NodeState& Persist(NodeId id);

		// Removes a node (persistent or not) from this frame on.
		void Remove(NodeId id);

		// Registers an asset; returns its id in this recording. data is copied only when
		// the policy says the key is not resolvable. Deduplicated by (kind, key, hash),
		// and data by content hash.
		AssetId Asset(AssetKind kind, std::string_view key, std::span<const std::uint8_t> data = {}, std::uint64_t hash = 0);

		// An asset whose bytes name other assets (a material's textures): they are kept, and
		// saved, for as long as it is.
		void Depends(AssetId asset, std::span<const AssetId> on);

		void Event(ReplayEvent event);

		double GetTime() const { return time; }

		// True when the recording wants every asset's bytes (ReplayRecorderDesc::CacheAllBytes):
		// a source should give bytes even for assets it could name by key.
		bool CachesAllBytes() const;

		// Changes with every ReplayRecorder::Start, unique in the process across recorders
		// (asset ids are per recording, so sources that cache them reset when it changes).
		std::uint64_t GetSession() const { return session; }

		// Rolling recordings forget assets nothing kept uses any more: false for an id evicted
		// (or never given). A source that caches asset ids drops the ones that fail this
		// whenever GetEvictions changes, and registers them again when next needed.
		bool HasAsset(AssetId id) const;

		// Counts asset evictions in this session (always 0 outside rolling recordings).
		std::uint64_t GetEvictions() const;

	  private:
		friend class ReplayRecorder;

		ReplayRecorder* recorder = nullptr;
		double time = 0.0;
		std::uint64_t session = 0;
	};

	// Frame-by-frame scene recorder. Call Capture once per rendered frame with the
	// frame's time; it gathers every source, diffs against the previous frame and
	// streams a keyframe or a delta to disk.
	class ReplayRecorder
	{

	  public:
		ReplayRecorder() = default;

		~ReplayRecorder();

		ReplayRecorder(const ReplayRecorder&) = delete;

		ReplayRecorder& operator=(const ReplayRecorder&) = delete;

		bool Start(const std::filesystem::path& path, ReplayRecorderDesc desc = {});

		// Records into memory only, keeping the last `seconds` (a keyframe interval more at most;
		// desc.RollingMaxBytes caps it): frames older than that go, a keyframe interval at a time,
		// and with them the assets nothing kept uses. Save any part with SaveRolling. Stop ends
		// it and frees the memory.
		bool StartRolling(double seconds, ReplayRecorderDesc desc = {});

		bool IsRolling() const { return rolling; }

		// Bytes held by a rolling recording (encoded frames and cached asset bytes).
		std::uint64_t GetRollingBytes() const { return rollingBytes; }

		// Seconds a rolling recording holds now (first kept frame to the last).
		double GetRollingSeconds() const;

		// Writes the last `seconds` of a rolling recording (0 or less: all of it) to a standalone,
		// closed recording file: it starts on a keyframe at time 0 with its names, the assets
		// it uses and the markers in range; metadata empty: the desc's. The frames are taken
		// now and written on a worker thread, so recording goes on meanwhile. The result is
		// ready when the file is (a failed start is ready at once).
		std::future<RollingSaveResult> SaveRolling(const std::filesystem::path& path, double seconds = 0.0, std::string metadata = {});

		// Saves still being written.
		std::size_t GetPendingSaves() const;

		// Finishes the file (index and footer), or ends a rolling recording (saves already started
		// finish on their own). Returns false if any write failed.
		bool Stop();

		bool IsRecording() const { return writer.IsOpen() || rolling; }

		void AddSource(IReplayCaptureSource& source);

		void RemoveSource(IReplayCaptureSource& source);

		// Events from code that is not a source (sounds, bursts). Recorded with the next frame.
		void RecordEvent(ReplayEvent event);

		// A typed marker for editing tools (a hit, a kill...), written at once. A non-finite
		// Time means the last captured frame's time.
		void RecordMarker(RecordedMarker marker);

		NameId Name(std::string_view name) { return names.Intern(name); }

		AssetId Asset(AssetKind kind, std::string_view key, std::span<const std::uint8_t> data = {}, std::uint64_t hash = 0);

		void Capture(double time);

		struct Stats
		{
			std::size_t Frames = 0;
			std::size_t Keyframes = 0;
			std::size_t Nodes = 0;
			std::size_t Assets = 0;
			std::size_t CachedAssets = 0;
			std::uint64_t CachedBytes = 0;
			std::uint64_t FileBytes = 0;
		};

		const Stats& GetStats() const { return stats; }

	  private:
		friend class ReplayCapture;

		// One node of the scene being recorded: its state now and, once a source changed it
		// this frame, the state the last frame held.
		struct Slot
		{
			NodeState State;
			std::uint32_t Before = 0;  // Its entry in `befores` while Dirty (unless Added).
			std::uint64_t Touched = 0; // The Capture it was last touched in.
			bool Persistent = false;
			bool Added = false;		 // New this frame.
			bool Dirty = false;		 // In `dirty` (Before is valid unless Added).
			bool Transient = false;	 // In `transient`.
			bool Doomed = false;	 // Removed at the end of this frame.
		};

		Slot& TouchNode(NodeId id, bool modify);

		void RemoveNode(NodeId id);

		// The frame's payload from what changed (a keyframe: every node); written gets the
		// nodes it stores. Clears the frame's bookkeeping.
		std::vector<std::uint8_t> EndFrame(double time, bool keyframe, bool encode, std::vector<const NodeState*>* written);

		void ClearNodes();

		// Stops what was recording and resets for a new session.
		void Begin(ReplayRecorderDesc desc);

		void UseAssets(const NodeState& node, double time);

		void UseAsset(AssetId id, double time);

		// Drops what a rolling recording no longer keeps (old frames, markers, unused assets).
		void TrimRolling(double now);

		void JoinSaves(bool all);

		// A rolling recording's encoded frame.
		struct RollingFrame
		{
			double Time = 0.0;
			bool Keyframe = false;
			std::shared_ptr<const std::vector<std::uint8_t>> Payload;
		};

		struct RollingAsset
		{
			std::shared_ptr<const AssetRecord> Record;
			double LastUsed = 0.0; // The last frame that used it (kept while frames from then on are).
			std::vector<std::tuple<AssetKind, std::string, std::uint64_t>> Keys; // Its assetLookup entries.
			std::optional<std::uint64_t> ContentKey;							  // Its cachedByHash entry.
			std::vector<AssetId> Uses;											  // ReplayCapture::Depends.
		};

		struct Save
		{
			std::thread Thread;
			std::shared_ptr<std::atomic<bool>> Done;
		};

		bool rolling = false;
		double rollingSeconds = 0.0;
		std::uint64_t rollingBytes = 0;
		std::uint64_t evictions = 0;
		std::deque<RollingFrame> rollingFrames;
		std::map<AssetId, RollingAsset> rollingAssets;
		std::deque<RecordedMarker> rollingMarkers;
		std::vector<const NodeState*> written; // Scratch for the frame's stored nodes.
		std::vector<Save> saves;

		ReplayRecorderDesc desc;
		ReplayWriter writer;
		NameTable names;
		std::size_t namesWritten = 0;
		std::vector<IReplayCaptureSource*> sources;
		// The scene as of the last Capture: every node once, with stable addresses; order lists
		// them by id (for keyframes), transient the ones a frame not touching them removes.
		std::unordered_map<NodeId, Slot> slots;
		std::vector<Slot*> order;
		std::vector<Slot*> transient;
		std::vector<Slot*> dirty;  // Touched by Node or Persist this frame (or added).
		// The last frame's state of the nodes changed this frame (kept apart so the slots stay
		// small: keeping a node touches as little memory as possible); buffers reused.
		std::vector<NodeState> befores;
		std::size_t beforesUsed = 0;
		std::vector<Slot*> doomed; // Removed this frame.
		std::uint64_t touchStamp = 0;
		std::vector<ReplayEvent> events;
		std::map<std::tuple<AssetKind, std::string, std::uint64_t>, AssetId> assetLookup;
		std::map<std::uint64_t, AssetId> cachedByHash;
		AssetId nextAsset = 0;
		double lastKeyframe = -1.0e30;
		double lastCapture = 0.0; // The last Capture's time (markers without one).
		bool first = true;
		std::optional<double> firstCapture; // Time of the first Capture (the start wait).
		std::uint64_t session = 0;
		Stats stats;
	};

} // namespace Swim::Replay
