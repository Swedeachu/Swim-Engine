#include "Engine/Systems/Replay/ReplayAssetStore.h"
#include "Engine/Systems/Replay/ReplayPlayer.h"
#include "Engine/Systems/Replay/ReplayRecorder.h"
#include "Tests/Framework/Test.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>

using namespace Swim::Replay;

namespace
{

	struct TempFile
	{
		explicit TempFile(const char* name) : Path(std::filesystem::temp_directory_path() / name) { std::filesystem::remove(Path); }

		~TempFile()
		{
			std::error_code ignored;
			std::filesystem::remove(Path, ignored);
		}

		std::filesystem::path Path;
	};

	// A scripted scene: a mover that slides along +X at 1 m/s, a static prop, a light
	// that exists only between t = 1 and t = 2, a camera, and a sound every second.
	class ScriptedSource : public IReplayCaptureSource
	{

	  public:
		std::vector<std::uint8_t> RuntimeMesh{ 1, 2, 3, 4, 5, 6, 7, 8, 9 };

		void Capture(ReplayCapture& capture) override
		{
			const double t = capture.GetTime();
			NodeState& mover = capture.Node(10);
			mover.Kind = capture.Name("mesh");
			mover.Pose.Position = { static_cast<float>(t), 0.0f, 0.0f };
			mover.Assets = { capture.Asset(AssetKind::Mesh, "pack/mover"), capture.Asset(AssetKind::Mesh, "runtime/chunk", RuntimeMesh) };
			mover.Set(capture.Name("tint"), Vec3{ static_cast<float>(t), 0.0f, 0.0f });

			if (first)
			{
				NodeState& prop = capture.Node(20);
				prop.Kind = capture.Name("mesh");
				prop.Pose.Position = { 5.0f, 0.0f, 5.0f };
				// The same bytes under another key are stored once.
				prop.Assets = { capture.Asset(AssetKind::Mesh, "runtime/copy", RuntimeMesh) };
				first = false;
			}
			else
			{
				capture.Keep(20);
			}

			if (t >= 1.0 && t < 2.0)
			{
				NodeState& light = capture.Node(30);
				light.Kind = capture.Name("light");
				light.Set(capture.Name("intensity"), 4.0f);
			}

			NodeState& camera = capture.Node(1);
			camera.Kind = capture.Name("camera");
			camera.Pose.Position = { 0.0f, 2.0f, 10.0f };
			camera.Set(capture.Name("fov"), 70.0f);
			camera.Set(capture.Name("active"), true);

			if (std::abs(t - std::round(t)) < 1.0e-6 && t > 0.0)
			{
				ReplayEvent sound;
				sound.Kind = capture.Name("sound");
				sound.Node = 10;
				sound.Asset = capture.Asset(AssetKind::Sound, "sounds/step");
				capture.Event(std::move(sound));
			}
		}

	  private:
		bool first = true;
	};

	// Records 0..3 s at 10 frames per second.
	ReplayRecorder::Stats Record(const std::filesystem::path& path, double keyframeInterval = 1.0)
	{
		ScriptedSource source;
		ReplayRecorder recorder;
		ReplayRecorderDesc desc;
		desc.KeyframeInterval = keyframeInterval;
		desc.Metadata = "{\"title\":\"test\"}";
		desc.IsResolvable = [](const AssetRecord& asset)
		{
			return asset.Key.starts_with("pack/") || asset.Kind == AssetKind::Sound;
		};
		SWIM_REQUIRE(recorder.Start(path, desc));
		recorder.AddSource(source);

		for (int frame = 0; frame <= 30; ++frame)
		{
			recorder.Capture(frame * 0.1);
		}

		SWIM_REQUIRE(recorder.Stop());
		return recorder.GetStats();
	}

	bool Near(const Vec3& a, const Vec3& b, float tolerance = 1.0e-4f)
	{
		return std::abs(a[0] - b[0]) <= tolerance && std::abs(a[1] - b[1]) <= tolerance && std::abs(a[2] - b[2]) <= tolerance;
	}

	const NodeState* Find(const std::vector<NodeState>& nodes, NodeId id)
	{
		for (const auto& node : nodes)
		{
			if (node.Id == id)
			{
				return &node;
			}
		}

		return nullptr;
	}

	// A scene that keeps making new content: a mover (x = t) wearing a material whose texture
	// it names in its bytes, and every second a new burst node with its own 1 KB mesh that
	// lives one second, a sound and a marker. Asset ids are re-checked when the recorder evicts.
	class ChurningSource : public IReplayCaptureSource
	{

	  public:
		ReplayRecorder* Recorder = nullptr;
		AssetId Texture = NoAsset;
		AssetId Material = NoAsset;
		std::uint64_t Evictions = 0;

		void Capture(ReplayCapture& capture) override
		{
			const double t = capture.GetTime();

			if (Evictions != capture.GetEvictions())
			{
				Evictions = capture.GetEvictions();
				Texture = capture.HasAsset(Texture) ? Texture : NoAsset;
				Material = capture.HasAsset(Material) ? Material : NoAsset;
			}

			if (Material == NoAsset)
			{
				const std::vector<std::uint8_t> texture(256, 7);
				Texture = capture.Asset(AssetKind::Texture, "Procedural/skin", texture);
				const std::vector<std::uint8_t> material{ 1, static_cast<std::uint8_t>(Texture) };
				Material = capture.Asset(AssetKind::Material, "material:skin", material);
				const AssetId uses[] = { Texture };
				capture.Depends(Material, uses);
			}

			NodeState& mover = capture.Node(10);
			mover.Kind = capture.Name("mesh");
			mover.Pose.Position = { static_cast<float>(t), 0.0f, 0.0f };
			mover.Set(capture.Name("material"), Material);

			const auto second = static_cast<std::uint32_t>(std::floor(t + 1.0e-9));
			std::vector<std::uint8_t> mesh(1024, static_cast<std::uint8_t>(second));
			std::memcpy(mesh.data(), &second, sizeof(second));
			NodeState& burst = capture.Node(1000 + second);
			burst.Kind = capture.Name("mesh");
			burst.Assets = { capture.Asset(AssetKind::Mesh, "Procedural/burst" + std::to_string(second), mesh) };

			if (second != lastSecond)
			{
				lastSecond = second;
				ReplayEvent sound;
				sound.Kind = capture.Name("sound");
				sound.Asset = capture.Asset(AssetKind::Sound, "sounds/pop");
				capture.Event(std::move(sound));
				RecordedMarker marker;
				marker.Time = t;
				marker.Kind = "pop";
				Recorder->RecordMarker(marker);
			}
		}

	  private:
		std::uint32_t lastSecond = ~0u;
	};

} // namespace

SWIM_TEST("Replay.Recording", "RollingKeepsMemoryBoundedAndSavesAPlayableClip")
{
	ReplayRecorder recorder;
	ChurningSource source;
	source.Recorder = &recorder;
	SWIM_CHECK(!recorder.StartRolling(0.0));
	SWIM_REQUIRE(recorder.StartRolling(10.0));
	SWIM_CHECK(recorder.IsRecording() && recorder.IsRolling());
	recorder.AddSource(source);

	// Ten simulated minutes at 30 frames per second: memory levels off once the window is full.
	constexpr double Step = 1.0 / 30.0;
	std::uint64_t at100 = 0;
	std::uint64_t most = 0;
	int frame = 0;

	for (; frame <= 600 * 30; ++frame)
	{
		recorder.Capture(frame * Step);

		if (frame == 100 * 30)
		{
			at100 = recorder.GetRollingBytes();
		}
		else if (frame > 100 * 30)
		{
			most = std::max(most, recorder.GetRollingBytes());
		}
	}

	SWIM_CHECK(at100 > 0 && most <= at100 + at100 / 4);
	SWIM_CHECK(recorder.GetRollingSeconds() >= 10.0 && recorder.GetRollingSeconds() <= 10.0 + RollingKeyframeInterval + Step);
	SWIM_CHECK(recorder.GetStats().Assets > 600); // A mesh a second, most of them evicted since.
	SWIM_CHECK(source.Evictions > 0);

	// A clip of the last 5 s, while recording goes on.
	TempFile file("swim-replay-rolling.swrp");
	auto saving = recorder.SaveRolling(file.Path, 5.0, "{\"title\":\"clip\"}");

	for (int more = 0; more < 30; ++more)
	{
		recorder.Capture((frame + more) * Step);
	}

	const RollingSaveResult saved = saving.get();
	SWIM_REQUIRE(saved.Ok);
	SWIM_CHECK(saved.Duration >= 5.0 && saved.Duration <= 5.0 + RollingKeyframeInterval + Step);
	SWIM_CHECK(recorder.GetPendingSaves() == 0);

	ReplayReader reader;
	SWIM_REQUIRE(reader.Open(file.Path));
	SWIM_CHECK(!reader.WasRecovered() && reader.GetMetadata() == "{\"title\":\"clip\"}");
	SWIM_CHECK(reader.GetStartTime() == 0.0 && reader.IsKeyframe(0) && reader.GetFrameCount() == saved.Frames);
	SWIM_CHECK(std::abs(reader.GetDuration() - saved.Duration) < 1.0e-9);

	// Only the assets the clip uses, numbered from 0; the material brought its texture along.
	SWIM_CHECK(reader.GetAssetCount() <= 12);
	bool texture = false;

	for (AssetId id = 0; id < reader.GetAssetCount(); ++id)
	{
		const AssetRecord* asset = reader.GetAsset(id);
		SWIM_REQUIRE(asset != nullptr);
		SWIM_CHECK(!asset->Key.empty());
		texture = texture || asset->Key == "Procedural/skin";
	}

	SWIM_CHECK(texture);
	SWIM_REQUIRE(!reader.GetMarkers().empty());
	SWIM_CHECK(reader.GetMarkers().front().Time >= 0.0 && reader.GetMarkers().back().Time <= saved.Duration);

	// It plays like any recording: the mover is where it was, a burst's mesh bytes load.
	const double start = 600.0 - saved.Duration; // Where the clip began in the rolling recording.
	ReplayPlayer player;
	SWIM_REQUIRE(player.Open(file.Path));
	player.Seek(1.0);
	const NodeState* mover = player.FindNode(10);
	SWIM_REQUIRE(mover != nullptr);
	SWIM_CHECK(std::abs(mover->Pose.Position[0] - static_cast<float>(start + 1.0)) < 1.0e-3f);
	const auto second = static_cast<std::uint32_t>(std::floor(start + 1.0 + 1.0e-6));
	const NodeState* burst = player.FindNode(1000 + second);
	SWIM_REQUIRE(burst != nullptr && burst->Assets.size() == 1);
	const std::vector<std::uint8_t> bytes = player.LoadAssetData(burst->Assets[0]);
	SWIM_REQUIRE(bytes.size() == 1024);
	std::uint32_t stamped = 0;
	std::memcpy(&stamped, bytes.data(), sizeof(stamped));
	SWIM_CHECK(stamped == second);

	// A byte cap keeps less than the time asks for; Stop frees it all.
	ReplayRecorder capped;
	ChurningSource other;
	other.Recorder = &capped;
	ReplayRecorderDesc desc;
	desc.RollingMaxBytes = at100 / 4;
	SWIM_REQUIRE(capped.StartRolling(10.0, desc));
	capped.AddSource(other);

	for (int f = 0; f <= 60 * 30; ++f)
	{
		capped.Capture(f * Step);
	}

	SWIM_CHECK(capped.GetRollingSeconds() < 10.0);
	SWIM_CHECK(capped.GetRollingBytes() <= desc.RollingMaxBytes + at100 / 4);
	capped.Stop();
	SWIM_CHECK(capped.GetRollingBytes() == 0 && !capped.IsRecording());
	SWIM_CHECK(!capped.SaveRolling(file.Path).get().Ok);
}

namespace
{
	// Count static nodes (a streamed world's sections) made on the first frame and kept after,
	// a few moving ones, a section swapped every 30 frames and one static node changed once.
	class StaticWorldSource : public IReplayCaptureSource
	{
	  public:
		explicit StaticWorldSource(std::uint32_t count, bool persist = false) : Count(count), UsePersist(persist) {}

		void Capture(ReplayCapture& capture) override
		{
			const int f = Frame++;
			const double t = capture.GetTime();

			if (assets.empty())
			{
				for (std::uint32_t k = 0; k <= Count / 1000; ++k)
				{
					const std::vector<std::uint8_t> bytes(16, static_cast<std::uint8_t>(k));
					assets.push_back(capture.Asset(AssetKind::Mesh, "Procedural/section" + std::to_string(k), bytes));
				}
			}

			for (std::uint32_t i = 0; i < Count; ++i)
			{
				const NodeId id = 100000 + i;
				const bool gone = f > 0 && i >= 1 && i <= static_cast<std::uint32_t>(f / 30); // Swapped out by now.

				if (gone)
				{
					if (UsePersist && f % 30 == 0 && i == static_cast<std::uint32_t>(f / 30))
					{
						Remove(capture, id);
					}

					continue;
				}

				if (f == 0)
				{
					Make(capture, id, i);
				}
				else if (f == 45 && i == 5)
				{
					Write(capture, id).Pose.Position[1] = 5.0f;
				}
				else if (!UsePersist)
				{
					capture.Keep(id);
				}
			}

			// A new section every 30 frames, kept from then on.
			for (int k = 1; k <= f / 30; ++k)
			{
				const NodeId id = 200000 + k;

				if (f == k * 30)
				{
					Make(capture, id, Count + k);
				}
				else if (!UsePersist)
				{
					capture.Keep(id);
				}
			}

			for (NodeId m = 1; m <= 8; ++m)
			{
				NodeState& mover = capture.Node(m);
				mover.Kind = capture.Name("mover");
				mover.Pose.Position = { static_cast<float>(t * m), 1.0f, 0.0f };
			}
		}

		// What frame f holds.
		static std::map<NodeId, Vec3> Expected(std::uint32_t count, int f, double t)
		{
			std::map<NodeId, Vec3> nodes;

			for (std::uint32_t i = 0; i < count; ++i)
			{
				if (!(f > 0 && i >= 1 && i <= static_cast<std::uint32_t>(f / 30)))
				{
					nodes[100000 + i] = { static_cast<float>(i % 200), i == 5 && f >= 45 ? 5.0f : 0.0f, static_cast<float>(i / 200) };
				}
			}

			for (int k = 1; k <= f / 30; ++k)
			{
				const std::uint32_t i = count + k;
				nodes[200000 + k] = { static_cast<float>(i % 200), 0.0f, static_cast<float>(i / 200) };
			}

			for (NodeId m = 1; m <= 8; ++m)
			{
				nodes[m] = { static_cast<float>(t * m), 1.0f, 0.0f };
			}

			return nodes;
		}

		std::uint32_t Count;
		bool UsePersist;
		int Frame = 0;

	  private:
		NodeState& Write(ReplayCapture& capture, NodeId id);

		void Remove(ReplayCapture& capture, NodeId id);

		void Make(ReplayCapture& capture, NodeId id, std::uint32_t i)
		{
			NodeState& node = Write(capture, id);
			node.Kind = capture.Name("section");
			node.Pose.Position = { static_cast<float>(i % 200), 0.0f, static_cast<float>(i / 200) };
			node.Assets = { assets[std::min<std::size_t>(i / 1000, assets.size() - 1)] };
		}

		std::vector<AssetId> assets;
	};

	NodeState& StaticWorldSource::Write(ReplayCapture& capture, NodeId id)
	{
		return UsePersist ? capture.Persist(id) : capture.Node(id);
	}

	void StaticWorldSource::Remove(ReplayCapture& capture, NodeId id)
	{
		capture.Remove(id);
	}

	// Every frame of the file holds what the source made, and seeking lands on it.
	void CheckStaticWorld(const std::filesystem::path& path, std::uint32_t count, int frames, double step)
	{
		ReplayReader reader;
		SWIM_REQUIRE(reader.Open(path));
		SWIM_REQUIRE(reader.GetFrameCount() == static_cast<std::size_t>(frames));
		int keyframes = 0;
		int mismatched = 0;
		std::vector<NodeState> state;

		for (int f = 0; f < frames; ++f)
		{
			keyframes += reader.IsKeyframe(f) ? 1 : 0;
			SWIM_REQUIRE(reader.ReadState(f, state));
			const auto expected = StaticWorldSource::Expected(count, f, f * step);
			bool same = state.size() == expected.size();

			for (std::size_t n = 0; same && n < state.size(); ++n)
			{
				const auto found = expected.find(state[n].Id);
				same = found != expected.end() && state[n].Pose.Position == found->second && (n == 0 || state[n - 1].Id < state[n].Id);
			}

			mismatched += same ? 0 : 1;
		}

		SWIM_CHECK_EQUAL(mismatched, 0);
		SWIM_CHECK(keyframes >= 3);

		// Seeking back and forth across keyframes.
		ReplayPlayer player;
		SWIM_REQUIRE(player.Open(path));

		for (const int f : { frames - 1, 3, 46, 44, 91, 0, 120, 61 })
		{
			if (f >= frames)
			{
				continue;
			}

			player.Seek(f * step);
			const auto expected = StaticWorldSource::Expected(count, f, f * step);
			SWIM_CHECK_EQUAL(player.GetView().Nodes.size(), expected.size());

			for (const NodeId id : { NodeId{ 100005 }, NodeId{ 100001 }, NodeId{ 200001 }, NodeId{ 3 } })
			{
				const NodeState* node = player.FindNode(id);
				const auto want = expected.find(id);
				SWIM_CHECK((node != nullptr) == (want != expected.end()));

				if (node && want != expected.end())
				{
					SWIM_CHECK(node->Pose.Position == want->second);
				}
			}
		}
	}
} // namespace

SWIM_TEST("Replay.Recording", "ManyStaticNodesAndAFewMovingOnesPlayBackIdentically")
{
	constexpr std::uint32_t Count = 2000;
	constexpr int Frames = 150;
	constexpr double Step = 1.0 / 60.0;
	ReplayRecorderDesc desc;
	desc.KeyframeInterval = 0.5;

	for (const bool persist : { false, true })
	{
		// Written to a file.
		TempFile file(persist ? "swim-replay-static-persist.swrp" : "swim-replay-static.swrp");
		{
			ReplayRecorder recorder;
			StaticWorldSource source(Count, persist);
			SWIM_REQUIRE(recorder.Start(file.Path, desc));
			recorder.AddSource(source);

			for (int f = 0; f < Frames; ++f)
			{
				recorder.Capture(f * Step);
			}

			SWIM_REQUIRE(recorder.Stop());
		}

		CheckStaticWorld(file.Path, Count, Frames, Step);

		// Rolling, saved as a clip.
		TempFile clip(persist ? "swim-replay-static-persist-clip.swrp" : "swim-replay-static-clip.swrp");
		{
			ReplayRecorder recorder;
			StaticWorldSource source(Count, persist);
			SWIM_REQUIRE(recorder.StartRolling(60.0, desc));
			recorder.AddSource(source);

			for (int f = 0; f < Frames; ++f)
			{
				recorder.Capture(f * Step);
			}

			SWIM_REQUIRE(recorder.SaveRolling(clip.Path).get().Ok);
		}

		CheckStaticWorld(clip.Path, Count, Frames, Step);
	}
}

SWIM_TEST("Replay.Recording", "KeepingFortyThousandStaticNodesCostsLittlePerFrame")
{
	constexpr std::uint32_t Count = 43000;
	using Clock = std::chrono::steady_clock;

	for (const bool persist : { false, true })
	{
		ReplayRecorder recorder;
		StaticWorldSource source(Count, persist);
		SWIM_REQUIRE(recorder.StartRolling(60.0));
		recorder.AddSource(source);
		recorder.Capture(0.0); // Makes them all (a keyframe).
		double total = 0.0;
		double worst = 0.0;
		constexpr int Frames = 30;

		for (int f = 1; f <= Frames; ++f)
		{
			const auto start = Clock::now();
			recorder.Capture(f / 60.0); // No keyframe within the first 2 s.
			const double ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
			total += ms;
			worst = std::max(worst, ms);
		}

		const auto start = Clock::now();
		recorder.Capture(2.5); // A keyframe: every node written.
		const double keyframeMs = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
		std::printf("[recorder] %u static nodes (%s): %.3f ms a frame (worst %.3f), keyframe %.2f ms\n", Count, persist ? "persist" : "keep",
			total / Frames, worst, keyframeMs);
		SWIM_CHECK(recorder.GetStats().Nodes > Count);

		if (persist)
		{
			SWIM_CHECK(total / Frames < 2.0); // Loose: the point is that unchanged persistent nodes cost nothing.
		}
	}
}

SWIM_TEST("Replay.Recording", "KeyframesDeltasAndAssetsRoundTrip")
{
	TempFile file("swim-replay-roundtrip.swrp");
	const auto stats = Record(file.Path);
	SWIM_CHECK(stats.Frames == 31);
	SWIM_CHECK(stats.Keyframes == 4);	 // t = 0, 1, 2, 3.
	SWIM_CHECK(stats.CachedAssets == 1); // One runtime mesh, though registered under two keys.

	ReplayReader reader;
	SWIM_REQUIRE(reader.Open(file.Path));
	SWIM_CHECK(!reader.WasRecovered());
	SWIM_CHECK(reader.GetMetadata() == "{\"title\":\"test\"}");
	SWIM_REQUIRE(reader.GetFrameCount() == 31);
	SWIM_CHECK(reader.IsKeyframe(0) && reader.IsKeyframe(10) && !reader.IsKeyframe(5));
	SWIM_CHECK(reader.FindFrame(1.25) == 12 && reader.FindKeyframe(12) == 10);

	std::vector<NodeState> state;
	SWIM_REQUIRE(reader.ReadState(15, state));
	const auto& names = reader.GetNames();
	const NodeState* mover = Find(state, 10);
	SWIM_REQUIRE(mover != nullptr);
	SWIM_CHECK(Near(mover->Pose.Position, { 1.5f, 0.0f, 0.0f }));
	SWIM_CHECK(names.Get(mover->Kind) == "mesh");
	SWIM_CHECK(Find(state, 20) != nullptr && Find(state, 30) != nullptr && Find(state, 1) != nullptr);

	// The light is removed by a delta after t = 2.
	SWIM_REQUIRE(reader.ReadState(25, state));
	SWIM_CHECK(Find(state, 30) == nullptr && Find(state, 20) != nullptr);

	// Key-only assets keep only their key; runtime data is cached once and loads back.
	const AssetRecord* pack = reader.GetAsset(Find(state, 10)->Assets[0]);
	const AssetRecord* chunk = reader.GetAsset(Find(state, 10)->Assets[1]);
	SWIM_REQUIRE(pack && chunk);
	SWIM_CHECK(pack->Key == "pack/mover" && !pack->HasData);
	SWIM_CHECK(chunk->HasData && chunk->Hash != 0);
	SWIM_CHECK(Find(state, 20)->Assets[0] == Find(state, 10)->Assets[1]);
	SWIM_CHECK(reader.LoadAssetData(Find(state, 10)->Assets[1]) == ScriptedSource().RuntimeMesh);

	// Events ride on their frame.
	std::vector<NodeState> rolling;
	std::vector<ReplayEvent> events;

	for (std::size_t frame = 0; frame < reader.GetFrameCount(); ++frame)
	{
		SWIM_REQUIRE(reader.ApplyFrame(frame, rolling, &events));
	}

	SWIM_CHECK(events.size() == 3);
	SWIM_CHECK(names.Get(events[0].Kind) == "sound" && std::abs(events[0].Time - 1.0) < 1.0e-9);
}

SWIM_TEST("Replay.Assets", "StoreDeduplicatesRepairsAndRoundTrips")
{
	TempFile one("swim-replay-store-one.swrp");
	TempFile two("swim-replay-store-two.swrp");
	Record(one.Path);
	Record(two.Path);
	const std::filesystem::path folder = std::filesystem::temp_directory_path() / "swim-replay-store";
	std::error_code ignored;
	std::filesystem::remove_all(folder, ignored);
	const std::vector<std::uint8_t> runtimeMesh = ScriptedSource().RuntimeMesh;

	{
		ReplayAssetStore store;
		SWIM_REQUIRE(store.Open(folder));

		// The runtime mesh (under two keys) is stored once, shared by both recordings.
		const auto first = store.ImportRecording(one.Path);
		SWIM_CHECK(first.Assets == 3 && first.Added == 1 && first.Deduplicated == 0 && first.AddedBytes == runtimeMesh.size());
		SWIM_CHECK(first.KeyOnly.size() == 2); // The pack mesh and the sound.
		const auto second = store.ImportRecording(two.Path);
		SWIM_CHECK(second.Added == 0 && second.Deduplicated == 1 && second.KeyOnly.size() == 2);
		SWIM_CHECK(store.GetCount() == 1 && store.GetBytes() == runtimeMesh.size());

		// One-time repair of the key-only assets; afterwards nothing is missing.
		const std::size_t stored = store.Repair(first.KeyOnly,
			[](const AssetRecord& record)
			{
				return std::optional<std::vector<std::uint8_t>>(std::vector<std::uint8_t>(record.Key.begin(), record.Key.end()));
			});
		SWIM_CHECK(stored == 2 && store.GetCount() == 3);
		SWIM_CHECK(store.MissingAssets(two.Path).empty());
		SWIM_CHECK(store.Repair(first.KeyOnly, {}) == 0);
		const std::uint64_t meshHash = store.FindKey(AssetKind::Mesh, "runtime/chunk")->Hash;
		SWIM_CHECK(store.Put(AssetKind::Mesh, runtimeMesh, "runtime/again") == meshHash && store.GetCount() == 3);
		SWIM_REQUIRE(store.Save());
		SWIM_CHECK(!store.IsDirty());
	}

	ReplayAssetStore reopened;
	SWIM_REQUIRE(reopened.Open(folder));
	SWIM_CHECK(reopened.GetCount() == 3);
	const ReplayAssetStore::Entry* copy = reopened.FindKey(AssetKind::Mesh, "runtime/chunk");
	SWIM_REQUIRE(copy != nullptr);
	SWIM_CHECK(reopened.Load(copy->Hash) == runtimeMesh && reopened.FindKey(AssetKind::Mesh, "runtime/again") == copy);
	SWIM_CHECK(AssetFileExtension("sounds/hit.OGG") == ".ogg" && AssetFileExtension("dir.v2/name").empty());

	// A recording opened with the store resolves every asset from bytes: no host source
	// (pack, live game content) is needed to draw it.
	ReplayPlayer player;
	SWIM_REQUIRE(player.Open(one.Path));
	SWIM_CHECK(player.GetKeyOnlyAssets().size() == 2);
	player.SetAssetStore(std::make_shared<ReplayAssetStore>(reopened));
	SWIM_CHECK(player.GetKeyOnlyAssets().empty());
	player.Seek(1.5);
	bool resolved = true;
	std::size_t checked = 0;

	for (const NodeState& node : player.GetView().Nodes)
	{
		for (const AssetId id : node.Assets)
		{
			const AssetRecord* record = player.GetAsset(id);
			resolved = resolved && record && record->HasData && !player.LoadAssetData(id).empty();
			++checked;
		}
	}

	SWIM_CHECK(resolved && checked >= 3);
	const NodeState* mover = player.FindNode(10);
	SWIM_REQUIRE(mover && mover->Assets.size() == 2);
	const std::vector<std::uint8_t> pack = player.LoadAssetData(mover->Assets[0]);
	SWIM_CHECK(std::string(pack.begin(), pack.end()) == "pack/mover");
	SWIM_CHECK(player.LoadAssetData(mover->Assets[1]) == runtimeMesh);

	for (AssetId id = 0; const AssetRecord* record = player.GetAsset(id); ++id)
	{
		if (record->Kind == AssetKind::Sound)
		{
			const auto file = player.GetAssetFile(id);
			SWIM_CHECK(file && std::filesystem::is_regular_file(*file));
		}
	}

	player.Close();
	std::filesystem::remove_all(folder, ignored);
}

SWIM_TEST("Replay.Assets", "CacheAllBytesKeepsEveryPayload")
{
	struct Source : IReplayCaptureSource
	{
		bool AskedForBytes = false;

		void Capture(ReplayCapture& capture) override
		{
			AskedForBytes = capture.CachesAllBytes();
			NodeState& node = capture.Node(5);
			node.Kind = capture.Name("mesh");
			const std::uint8_t bytes[] = { 7, 7, 7 };
			node.Assets = { capture.Asset(AssetKind::Mesh, "pack/named", bytes), capture.Asset(AssetKind::Sound, "sounds/a", bytes) };
		}
	};

	for (const bool all : { false, true })
	{
		TempFile file("swim-replay-cache-all.swrp");
		Source source;
		ReplayRecorder recorder;
		ReplayRecorderDesc desc;
		desc.CacheAllBytes = all;
		SWIM_REQUIRE(recorder.Start(file.Path, desc));
		recorder.AddSource(source);
		recorder.Capture(0.0);
		SWIM_REQUIRE(recorder.Stop());
		SWIM_CHECK(source.AskedForBytes == all);

		// The default policy keeps named meshes and sounds as keys; caching everything keeps
		// the bytes too.
		ReplayReader reader;
		SWIM_REQUIRE(reader.Open(file.Path));
		SWIM_REQUIRE(reader.GetAssetCount() == 2);
		SWIM_CHECK(reader.GetAsset(0)->HasData == all && reader.GetAsset(1)->HasData == all);
		SWIM_CHECK(recorder.GetStats().CachedAssets == (all ? 2u : 0u));
	}
}

SWIM_TEST("Replay.Recording", "SeparateRecordersWriteTheirOwnAssets")
{
	// A source that outlives its recorders and writes each asset once per session, as scene
	// sources do: a new recorder must not look like the session it already wrote for.
	class CachingSource : public IReplayCaptureSource
	{
	  public:
		std::vector<std::uint8_t> Mesh{ 9, 8, 7, 6, 5 };

		void Capture(ReplayCapture& capture) override
		{
			if (session != capture.GetSession())
			{
				session = capture.GetSession();
				mesh.reset();
			}

			if (!mesh)
			{
				mesh = capture.Asset(AssetKind::Mesh, "Procedural/shared", Mesh);
			}

			NodeState& node = capture.Node(10);
			node.Kind = capture.Name("mesh");
			node.Assets = { *mesh };
		}

	  private:
		std::uint64_t session = 0;
		std::optional<AssetId> mesh;
	};

	CachingSource source;
	TempFile first("swim-replay-session-a.swrp");
	TempFile second("swim-replay-session-b.swrp");

	for (const auto* path : { &first.Path, &second.Path })
	{
		ReplayRecorder recorder;
		SWIM_REQUIRE(recorder.Start(*path, {}));
		recorder.AddSource(source);
		recorder.Capture(0.0);
		recorder.Capture(0.1);
		SWIM_REQUIRE(recorder.Stop());
	}

	for (const auto* path : { &first.Path, &second.Path })
	{
		ReplayReader reader;
		SWIM_REQUIRE(reader.Open(*path));
		SWIM_REQUIRE(reader.GetAssetCount() == 1);
		std::vector<NodeState> state;
		SWIM_REQUIRE(reader.ReadState(1, state));
		const NodeState* node = Find(state, 10);
		SWIM_REQUIRE(node != nullptr && node->Assets.size() == 1);
		const AssetRecord* asset = reader.GetAsset(node->Assets[0]);
		SWIM_REQUIRE(asset != nullptr);
		SWIM_CHECK(asset->Key == "Procedural/shared" && asset->HasData);
		SWIM_CHECK(reader.LoadAssetData(node->Assets[0]) == source.Mesh);
	}
}

SWIM_TEST("Replay.Recording", "DeltasStayCompactAndAnUnfinishedFileIsRecovered")
{
	TempFile full("swim-replay-full.swrp");
	TempFile sparse("swim-replay-sparse.swrp");
	Record(full.Path, 0.0);	   // Every frame a keyframe.
	Record(sparse.Path, 10.0); // One keyframe, then deltas.
	// The index is the same size in both; frame data shrinks to the changed fields.
	SWIM_CHECK(std::filesystem::file_size(sparse.Path) * 10 < std::filesystem::file_size(full.Path) * 7);

	// Drop the index and footer and a torn tail, as after a crash.
	TempFile torn("swim-replay-torn.swrp");
	{
		std::ifstream in(sparse.Path, std::ios::binary);
		std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		ReplayReader indexed;
		SWIM_REQUIRE(indexed.Open(sparse.Path));
		SWIM_REQUIRE(indexed.GetFrameCount() == 31);
		indexed.Close();
		bytes.resize(bytes.size() / 2 + 3);
		std::ofstream out(torn.Path, std::ios::binary);
		out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
	}

	ReplayReader reader;
	SWIM_REQUIRE(reader.Open(torn.Path));
	SWIM_CHECK(reader.WasRecovered());
	SWIM_CHECK(reader.GetFrameCount() > 5 && reader.GetFrameCount() < 31);
	std::vector<NodeState> state;
	SWIM_CHECK(reader.ReadState(reader.GetFrameCount() - 1, state));
	SWIM_CHECK(Find(state, 10) != nullptr);
}

SWIM_TEST("Replay.Recording", "TheFirstFrameWaitsForSourcesStillCatchingUp")
{
	// A world that joins a few frames after the start (built on a worker): time 0 must show it.
	struct LateWorld : IReplayCaptureSource
	{
		int Frames = 0;
		int ReadyAfter = 4; // The world joins at the fifth capture (t = 0.4).

		void Capture(ReplayCapture& capture) override
		{
			NodeState& mover = capture.Node(1);
			mover.Kind = capture.Name("mesh");

			if (Frames++ >= ReadyAfter)
			{
				capture.Node(2).Kind = capture.Name("world");
			}
		}

		bool IsReady() const override { return Frames > ReadyAfter; }
	};

	TempFile file("swim-replay-late-world.swrp");
	LateWorld world;
	{
		ReplayRecorder recorder;
		SWIM_REQUIRE(recorder.Start(file.Path));
		recorder.AddSource(world);
		recorder.RecordEvent({}); // Before the first frame: kept for it.

		for (int i = 0; i < 10; ++i)
		{
			recorder.Capture(i * 0.1);
		}

		SWIM_CHECK_EQUAL(recorder.GetStats().Frames, std::size_t{ 6 });
		SWIM_REQUIRE(recorder.Stop());
	}

	ReplayPlayer player;
	SWIM_REQUIRE(player.Open(file.Path));
	player.Seek(0.0);
	SWIM_CHECK(player.FindNode(1) != nullptr);
	SWIM_CHECK(player.FindNode(2) != nullptr);
	SWIM_CHECK(std::abs(player.GetLength() - 0.5) < 1.0e-9);
	std::vector<NodeState> state;
	std::vector<ReplayEvent> events;
	SWIM_CHECK(player.GetReader().ApplyFrame(0, state, &events));
	SWIM_CHECK_EQUAL(events.size(), std::size_t{ 1 });

	// A source that never gets ready delays the start by MaxStartWait at most.
	TempFile stuck("swim-replay-stuck-world.swrp");
	LateWorld never;
	never.ReadyAfter = 1000;
	ReplayRecorder recorder;
	ReplayRecorderDesc desc;
	desc.MaxStartWait = 0.25;
	SWIM_REQUIRE(recorder.Start(stuck.Path, desc));
	recorder.AddSource(never);

	for (int i = 0; i < 10; ++i)
	{
		recorder.Capture(i * 0.1);
	}

	SWIM_CHECK_EQUAL(recorder.GetStats().Frames, std::size_t{ 7 }); // From t = 0.3.
	SWIM_REQUIRE(recorder.Stop());
}

SWIM_TEST("Replay.Player", "InterpolatesSeeksAndFiresEvents")
{
	TempFile file("swim-replay-player.swrp");
	Record(file.Path);
	ReplayPlayer player;
	SWIM_REQUIRE(player.Open(file.Path));
	SWIM_CHECK(std::abs(player.GetLength() - 3.0) < 1.0e-9);

	// Between frames 12 and 13: positions and float/vector properties blend.
	player.Seek(1.25);
	const NodeState* mover = player.FindNode(10);
	SWIM_REQUIRE(mover != nullptr);
	SWIM_CHECK(Near(mover->Pose.Position, { 1.25f, 0.0f, 0.0f }));
	const Value* tint = mover->Find(*player.GetNames().Find("tint"));
	SWIM_REQUIRE(tint != nullptr);
	SWIM_CHECK(Near(std::get<Vec3>(*tint), { 1.25f, 0.0f, 0.0f }));
	SWIM_CHECK(player.GetView().Camera.Valid && std::abs(player.GetView().Camera.Fov - 70.0f) < 1.0e-4f);

	// Seeking back is exact too.
	player.Seek(0.35);
	SWIM_CHECK(Near(player.FindNode(10)->Pose.Position, { 0.35f, 0.0f, 0.0f }));
	SWIM_CHECK(player.FindNode(30) == nullptr);

	// Playing forward over t = 1 and 2 fires those sounds once each; seeking fires none.
	player.Seek(0.5);
	player.Play();
	std::size_t sounds = 0;

	for (int i = 0; i < 40; ++i)
	{
		sounds += player.Update(1.0 / 20.0).Events.size();
	}

	SWIM_CHECK(sounds == 2);
	SWIM_CHECK(std::abs(player.GetTime() - 2.5) < 1.0e-6);
	player.Seek(0.5);
	SWIM_CHECK(player.GetView().Events.empty());

	player.Step(3);
	SWIM_CHECK(!player.IsPlaying());
	SWIM_CHECK(std::abs(player.GetView().RecordingTime - 0.8) < 1.0e-6);
}

namespace
{

	struct CountingPresenter : IReplayPresenter
	{
		int Added = 0;
		int Updated = 0;
		int Removed = 0;
		int Events = 0;
		std::map<std::string, Value> Environment;

		void OnAdd(const NodeState&) override { ++Added; }

		void OnUpdate(const NodeState&, const NodeState&) override { ++Updated; }

		void OnRemove(const NodeState&) override { ++Removed; }

		void OnEvent(const ReplayEvent&) override { ++Events; }

		void OnEnvironment(const std::map<std::string, Value>& environment) override { Environment = environment; }
	};

} // namespace

SWIM_TEST("Replay.Player", "PresentsOnlyChanges")
{
	TempFile file("swim-replay-present.swrp");
	Record(file.Path);
	ReplayPlayer player;
	SWIM_REQUIRE(player.Open(file.Path));
	CountingPresenter presenter;
	player.Seek(0.5);
	player.Present(presenter);
	SWIM_CHECK(presenter.Added == 3 && presenter.Updated == 0); // Mover, prop, camera.

	player.Seek(1.5); // The mover moved and the light appeared.
	player.Present(presenter);
	SWIM_CHECK(presenter.Added == 4 && presenter.Updated == 1 && presenter.Removed == 0);

	player.Present(presenter); // Nothing changed.
	SWIM_CHECK(presenter.Updated == 1);

	player.Seek(2.5);
	player.Present(presenter);
	SWIM_CHECK(presenter.Removed == 1);

	player.GetProject().Environment["fog.end"].Set(0.0, Value(400.0f));
	player.Refresh();
	player.Present(presenter);
	SWIM_CHECK(presenter.Environment.contains("fog.end"));
}

SWIM_TEST("Replay.Player", "EditsCamerasCutsAndTimeRemap")
{
	TempFile file("swim-replay-edits.swrp");
	Record(file.Path);
	ReplayPlayer player;
	SWIM_REQUIRE(player.Open(file.Path));
	ReplayProject& project = player.GetProject();

	// Hide the prop from t = 1, lift the mover by an offset, override the light's intensity.
	project.EditNode(20).Visible.Set(1.0, false, Ease::Step);
	project.EditNode(10).Position.Set(0.0, Vec3{ 0.0f, 2.0f, 0.0f });
	project.EditNode(30).Props["intensity"].Set(0.0, Value(9.0f));
	project.EditNode(10).AssetSwaps[0] = AssetRef{ AssetKind::Mesh, "pack/other" };
	player.Seek(1.5);
	SWIM_CHECK(!player.FindNode(20)->Visible);
	SWIM_CHECK(Near(player.FindNode(10)->Pose.Position, { 1.5f, 2.0f, 0.0f }));
	SWIM_CHECK(std::get<float>(*player.FindNode(30)->Find(*player.GetNames().Find("intensity"))) == 9.0f);
	const AssetRecord* swapped = player.GetAsset(player.FindNode(10)->Assets[0]);
	SWIM_REQUIRE(swapped != nullptr);
	SWIM_CHECK(swapped->Key == "pack/other" && !swapped->HasData);
	player.Seek(0.5);
	SWIM_CHECK(player.FindNode(20)->Visible);

	// An added object follows the mover.
	NodeEdit& added = project.AddNode("mesh");
	added.Assets = { AssetRef{ AssetKind::Mesh, "pack/flag" } };
	added.AttachTo = 10;
	added.Position.Set(0.0, Vec3{ 0.0f, 1.0f, 0.0f });
	player.Seek(2.0);
	SWIM_CHECK(Near(player.WorldPose(added.Node).Position, { 2.0f, 3.0f, 0.0f }));

	// A director camera: keyed path, looking at the mover, cut in at t = 1.
	CameraRig& rig = project.EditCamera("orbit");
	rig.Position.Set(0.0, Vec3{ 0.0f, 5.0f, 10.0f }, Ease::Smooth);
	rig.Position.Set(2.0, Vec3{ 10.0f, 5.0f, 10.0f });
	rig.LookAtNode = 10;
	rig.Fov.Set(0.0, 40.0f);
	rig.FocusNode = 10;
	project.SetCut(1.0, "orbit");
	project.SetCut(2.5, "");

	player.Seek(0.5);
	SWIM_CHECK(player.GetView().Camera.Camera.empty()); // Recorded camera before the first cut.
	SWIM_CHECK(Near(player.GetView().Camera.Position, { 0.0f, 2.0f, 10.0f }));

	player.Seek(1.0);
	const CameraPose& pose = player.GetView().Camera;
	SWIM_CHECK(pose.Camera == "orbit" && pose.Fov == 40.0f);
	SWIM_CHECK(Near(pose.Position, { 5.0f, 5.0f, 10.0f })); // Smooth ease at the midpoint.
	// Looking at the mover: camera -Z points at it.
	const Vec3 forward = Swim::Animation::Rotate(pose.Rotation, { 0.0f, 0.0f, -1.0f });
	const Vec3 toMover = Swim::Animation::Sub(player.WorldPose(10).Position, pose.Position);
	const float length = Swim::Animation::Length(toMover);
	SWIM_CHECK(Near(forward, Swim::Animation::Scale(toMover, 1.0f / length), 1.0e-3f));
	SWIM_CHECK(std::abs(pose.FocusDistance - length) < 1.0e-3f);

	player.Seek(2.75);
	SWIM_CHECK(player.GetView().Camera.Camera.empty());

	// Slow motion: the first two timeline seconds cover one recorded second.
	project.TimeRemap = { { 0.0, 0.0 }, { 2.0, 1.0 } };
	player.Seek(1.0);
	SWIM_CHECK(std::abs(player.GetView().RecordingTime - 0.5) < 1.0e-9);
	SWIM_CHECK(std::abs(player.GetLength() - 4.0) < 1.0e-9);
}

SWIM_TEST("Replay.Project", "JsonRoundTripAndUndo")
{
	ReplayProject project;
	project.Recording = "match.swrp";
	project.EditNode(42).Visible.Set(1.0, false, Ease::Step);
	project.EditNode(42).Props["color"].Set(0.5, Value(Vec3{ 1.0f, 0.5f, 0.0f }), Ease::Smooth);
	project.EditNode(0xFFFFFFFFFFFFull).Position.Set(0.0, Vec3{ 1.0f, 2.0f, 3.0f });
	project.AddNode("light").Assets = { AssetRef{ AssetKind::Effect, "glow" } };
	CameraRig& rig = project.EditCamera("a");
	rig.Position.Set(0.0, Vec3{ 1.0f, 2.0f, 3.0f }, Ease::Spline);
	rig.Rotation.Set(0.0, EulerRotation(90.0f, -10.0f));
	rig.RelativeTo = 42;
	project.SetCut(0.0, "a");
	project.AddMarker(1.5, "beat");
	project.Environment["sun.elevation"].Set(0.0, Value(30.0f));
	project.TimeRemap = { { 0.0, 0.0 }, { 4.0, 2.0 } };

	const auto json = project.ToJson();
	const ReplayProject copy = ReplayProject::FromJson(Swim::Tooling::Json::Parse(json.Dump(2)));
	SWIM_CHECK(copy.ToJson() == json);
	SWIM_CHECK(copy.Nodes.contains(0xFFFFFFFFFFFFull)); // 64-bit ids survive (written as strings).
	SWIM_CHECK(copy.Cameras.at("a").RelativeTo == 42 && copy.Cameras.at("a").Position.Keys[0].Interp == Ease::Spline);
	SWIM_CHECK(copy.Nodes.at(42).Visible.Evaluate(2.0) == std::optional<bool>(false));

	project.Checkpoint();
	project.Markers.clear();
	project.Checkpoint();
	project.Cameras.clear();
	SWIM_CHECK(project.Undo() && !project.Cameras.empty() && project.Markers.empty());
	SWIM_CHECK(project.Undo() && project.Markers.size() == 1);
	SWIM_CHECK(!project.Undo());
	SWIM_CHECK(project.Redo() && project.Markers.empty() && !project.Cameras.empty());
}

SWIM_TEST("Replay.Track", "EasesStepsAndSplines")
{
	Track<float> track;
	SWIM_CHECK(!track.Evaluate(0.0));
	track.Set(0.0, 0.0f);
	track.Set(1.0, 10.0f, Ease::Step);
	track.Set(2.0, 20.0f, Ease::Spline);
	track.Set(3.0, 30.0f);
	track.Set(4.0, 40.0f);
	SWIM_CHECK(*track.Evaluate(-1.0) == 0.0f && *track.Evaluate(9.0) == 40.0f);
	SWIM_CHECK(std::abs(*track.Evaluate(0.5) - 5.0f) < 1.0e-5f);
	SWIM_CHECK(*track.Evaluate(1.5) == 10.0f);					  // Step holds.
	SWIM_CHECK(std::abs(*track.Evaluate(2.5) - 25.0f) < 1.0e-4f); // Spline through evenly spaced keys is linear.
	track.Set(1.0, 12.0f);										  // Replaces the key at the same time.
	SWIM_CHECK(track.Keys.size() == 5 && track.Keys[1].Data == 12.0f);
	SWIM_CHECK(track.Remove(1.02, 0.05) && track.Keys.size() == 4);
	SWIM_CHECK(std::abs(ApplyEase(Ease::Smooth, 0.25f) - 0.15625f) < 1.0e-6f);
	SWIM_CHECK(ApplyEase(Ease::In, 0.5f) == 0.25f && ApplyEase(Ease::Out, 0.5f) == 0.75f);

	Track<Quat> spin;
	spin.Set(0.0, Swim::Animation::IdentityQuat);
	spin.Set(1.0, Swim::Animation::FromAxisAngle({ 0.0f, 1.0f, 0.0f }, 3.14159265f / 2.0f));
	const Quat half = *spin.Evaluate(0.5);
	const Quat expected = Swim::Animation::FromAxisAngle({ 0.0f, 1.0f, 0.0f }, 3.14159265f / 4.0f);
	SWIM_CHECK(std::abs(half[1] - expected[1]) < 1.0e-5f && std::abs(half[3] - expected[3]) < 1.0e-5f);
}

SWIM_TEST("Replay.Track", "StandardEaseFamiliesHitTheEndpointsAndNeverTurnBack")
{
	// Every family in, out and in_out: exactly 0 and 1 at the ends; all but back never go
	// backwards and stay within 0..1; back overshoots by its overshoot.
	for (const char* family : { "sine", "quad", "cubic", "quart", "quint", "expo", "circ", "back" })
	{
		for (const char* mode : { "_in", "_out", "_in_out" })
		{
			const std::string name = std::string(family) + mode;
			Ease ease = Ease::Linear;
			SWIM_REQUIRE(ParseEase(name, ease));
			SWIM_CHECK(name == ToString(ease));
			SWIM_CHECK(ApplyEase(ease, 0.0f) == 0.0f);
			SWIM_CHECK(std::abs(ApplyEase(ease, 1.0f) - 1.0f) < 1.0e-6f);
			SWIM_CHECK(std::abs(ApplyEase(ease, 0.5f) - 0.5f) < 1.0e-5f || std::string(mode) != "_in_out");
			bool monotonic = true;
			bool inside = true;
			float before = 0.0f;

			for (int i = 1; i <= 512; ++i)
			{
				const float v = ApplyEase(ease, i / 512.0f);
				monotonic = monotonic && v >= before - 1.0e-6f;
				inside = inside && v >= -1.0e-6f && v <= 1.0f + 1.0e-6f;
				before = v;
			}

			SWIM_CHECK(IsBackEase(ease) || (monotonic && inside));
			SWIM_CHECK(!IsBackEase(ease) || !inside);
		}
	}

	SWIM_CHECK(ApplyEase(Ease::BackOut, 0.6f, 3.0f) > ApplyEase(Ease::BackOut, 0.6f));
	SWIM_CHECK(std::abs(ApplyEase(Ease::BackIn, 0.5f, 0.0f) - 0.125f) < 1.0e-6f); // No overshoot: cubic.
	SWIM_CHECK(std::abs(ApplyEase(Ease::CubicIn, 0.5f) - 0.125f) < 1.0e-6f && std::abs(ApplyEase(Ease::QuadOut, 0.5f) - 0.75f) < 1.0e-6f);

	// The old names still parse, and a key keeps its overshoot through JSON.
	for (const char* old : { "step", "linear", "smooth", "in", "out", "spline", "bezier" })
	{
		Ease ease = Ease::CubicIn;
		SWIM_CHECK(ParseEase(old, ease) && std::string(old) == ToString(ease));
	}

	Track<float> track;
	track.Set(0.0, 0.0f, EaseSpec(Ease::BackOut, 2.5f));
	track.Set(1.0, 10.0f);
	const Track<float> copy = FloatTrackFromJson(ToJson(track));
	SWIM_REQUIRE(copy.Keys.size() == 2);
	SWIM_CHECK(copy.Keys[0].Interp == Ease::BackOut && copy.Keys[0].Overshoot == 2.5f);
	SWIM_CHECK(*copy.Evaluate(0.5) == *track.Evaluate(0.5) && *track.Evaluate(0.5) > 10.0f * ApplyEase(Ease::BackOut, 0.5f) - 1.0e-4f);
	SWIM_CHECK(*track.Evaluate(0.7) > 10.0f);
}

SWIM_TEST("Replay.Track", "SpatialTangentsBendVec3PathsAndRoundTrip")
{
	Track<Vec3> track;
	track.Set(0.0, Vec3{ 0.0f, 0.0f, 0.0f });
	track.Set(1.0, Vec3{ 10.0f, 0.0f, 0.0f });
	const Track<Vec3> plain = track;
	SWIM_CHECK(std::abs((*plain.Evaluate(0.5))[0] - 5.0f) < 1.0e-5f && (*plain.Evaluate(0.5))[2] == 0.0f);

	// Both handles lift the path into an arch; the middle of the segment is its apex.
	track.Keys[0].SpatialOut = Vec3{ 0.0f, 0.0f, 5.0f };
	track.Keys[1].SpatialIn = Vec3{ 0.0f, 0.0f, 5.0f };
	const Vec3 mid = *track.Evaluate(0.5);
	SWIM_CHECK(std::abs(mid[0] - 5.0f) < 1.0e-3f && std::abs(mid[2] - 3.75f) < 1.0e-3f);
	SWIM_CHECK(*track.Evaluate(0.0) == track.Keys[0].Data && *track.Evaluate(1.0) == track.Keys[1].Data);

	const std::vector<Vec3> path = SamplePath(track, 16);
	SWIM_REQUIRE(path.size() == 17);
	SWIM_CHECK(std::abs(path[8][2] - 3.75f) < 1.0e-3f && path.back() == track.Keys[1].Data);

	// Tangents survive JSON; a track without them loads without them.
	const Track<Vec3> copy = Vec3TrackFromJson(ToJson(track));
	SWIM_REQUIRE(copy.Keys.size() == 2);
	SWIM_CHECK(copy.Keys[0].SpatialOut == track.Keys[0].SpatialOut && !copy.Keys[0].SpatialIn &&
		copy.Keys[1].SpatialIn == track.Keys[1].SpatialIn);
	SWIM_CHECK(*copy.Evaluate(0.3) == *track.Evaluate(0.3));
	const Track<Vec3> old = Vec3TrackFromJson(ToJson(plain));
	SWIM_CHECK(!old.Keys[0].SpatialOut && !old.Keys[1].SpatialIn && *old.Evaluate(0.5) == *plain.Evaluate(0.5));
}
