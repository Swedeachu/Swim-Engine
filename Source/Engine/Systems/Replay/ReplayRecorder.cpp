#include "Engine/Systems/Replay/ReplayRecorder.h"

#include "Engine/Systems/Replay/ReplayFileCodec.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <system_error>

namespace Swim::Replay
{

	bool DefaultIsResolvable(const AssetRecord& asset)
	{
		switch (asset.Kind)
		{
		case AssetKind::Sound:
			return true;
		case AssetKind::Mesh:
		case AssetKind::Texture:
			return !asset.Key.empty() && !asset.Key.starts_with("Procedural/");
		default:
			return false;
		}
	}

	NameId ReplayCapture::Name(std::string_view name)
	{
		return recorder->Name(name);
	}

	NodeState& ReplayCapture::Node(NodeId id)
	{
		return recorder->TouchNode(id, true).State;
	}

	void ReplayCapture::Keep(NodeId id)
	{
		recorder->TouchNode(id, false);
	}

	NodeState& ReplayCapture::Persist(NodeId id)
	{
		ReplayRecorder::Slot& slot = recorder->TouchNode(id, true);
		slot.Persistent = true;
		return slot.State;
	}

	void ReplayCapture::Remove(NodeId id)
	{
		recorder->RemoveNode(id);
	}

	AssetId ReplayCapture::Asset(AssetKind kind, std::string_view key, std::span<const std::uint8_t> data, std::uint64_t hash)
	{
		return recorder->Asset(kind, key, data, hash);
	}

	bool ReplayCapture::CachesAllBytes() const
	{
		return recorder && recorder->desc.CacheAllBytes;
	}

	void ReplayCapture::Depends(AssetId asset, std::span<const AssetId> on)
	{
		if (!recorder || !recorder->rolling)
		{
			return;
		}

		const auto found = recorder->rollingAssets.find(asset);

		if (found == recorder->rollingAssets.end())
		{
			return;
		}

		for (const AssetId id : on)
		{
			if (id != NoAsset && id != asset && std::find(found->second.Uses.begin(), found->second.Uses.end(), id) == found->second.Uses.end())
			{
				found->second.Uses.push_back(id);
				recorder->UseAsset(id, found->second.LastUsed);
			}
		}
	}

	bool ReplayCapture::HasAsset(AssetId id) const
	{
		return recorder && id < recorder->nextAsset && (!recorder->rolling || recorder->rollingAssets.contains(id));
	}

	std::uint64_t ReplayCapture::GetEvictions() const
	{
		return recorder ? recorder->evictions : 0;
	}

	void ReplayCapture::Event(ReplayEvent event)
	{
		event.Time = time;
		recorder->events.push_back(std::move(event));
	}

	ReplayRecorder::~ReplayRecorder()
	{
		Stop();
		JoinSaves(true);
	}

	bool ReplayRecorder::Start(const std::filesystem::path& path, ReplayRecorderDesc recorderDesc)
	{
		Begin(std::move(recorderDesc));
		return writer.Open(path, desc.Metadata);
	}

	void ReplayRecorder::Begin(ReplayRecorderDesc recorderDesc)
	{
		Stop();
		JoinSaves(false);
		desc = std::move(recorderDesc);
		names = {};
		namesWritten = 0;
		ClearNodes();
		events.clear();
		assetLookup.clear();
		cachedByHash.clear();
		nextAsset = 0;
		lastKeyframe = -1.0e30;
		lastCapture = 0.0;
		first = true;
		firstCapture.reset();
		stats = {};
		// Unique in the process, not per recorder: a source outliving one recorder must never
		// see a later recording's session as the one it already wrote assets for.
		static std::atomic<std::uint64_t> sessions{ 0 };
		session = sessions.fetch_add(1, std::memory_order_relaxed) + 1;
		evictions = 0;
	}

	bool ReplayRecorder::StartRolling(double seconds, ReplayRecorderDesc recorderDesc)
	{
		if (!std::isfinite(seconds) || seconds <= 0.0)
		{
			return false;
		}

		recorderDesc.KeyframeInterval = std::clamp(recorderDesc.KeyframeInterval, 0.0, RollingKeyframeInterval);
		Begin(std::move(recorderDesc));
		rolling = true;
		rollingSeconds = seconds;
		return true;
	}

	double ReplayRecorder::GetRollingSeconds() const
	{
		return rollingFrames.empty() ? 0.0 : rollingFrames.back().Time - rollingFrames.front().Time;
	}

	std::size_t ReplayRecorder::GetPendingSaves() const
	{
		return static_cast<std::size_t>(std::count_if(saves.begin(), saves.end(),
			[](const Save& save)
			{
				return !save.Done->load();
			}));
	}

	void ReplayRecorder::JoinSaves(bool all)
	{
		std::erase_if(saves,
			[&](Save& save)
			{
				if (!all && !save.Done->load())
				{
					return false;
				}

				if (save.Thread.joinable())
				{
					save.Thread.join();
				}

				return true;
			});
	}

	bool ReplayRecorder::Stop()
	{
		if (rolling)
		{
			rolling = false;
			rollingFrames.clear();
			rollingAssets.clear();
			rollingMarkers.clear();
			rollingBytes = 0;
			written.clear();
			written.shrink_to_fit();
			ClearNodes();
			return true;
		}

		if (!writer.IsOpen())
		{
			return true;
		}

		writer.WriteNames(names, namesWritten);
		namesWritten = names.Size();
		const bool ok = writer.Close();
		stats.FileBytes = writer.GetBytesWritten();
		return ok;
	}

	void ReplayRecorder::AddSource(IReplayCaptureSource& source)
	{
		if (std::find(sources.begin(), sources.end(), &source) == sources.end())
		{
			sources.push_back(&source);
		}
	}

	void ReplayRecorder::RemoveSource(IReplayCaptureSource& source)
	{
		std::erase(sources, &source);
	}

	void ReplayRecorder::RecordEvent(ReplayEvent event)
	{
		if (IsRecording())
		{
			events.push_back(std::move(event));
		}
	}

	void ReplayRecorder::RecordMarker(RecordedMarker marker)
	{
		if (!IsRecording())
		{
			return;
		}

		if (!std::isfinite(marker.Time))
		{
			marker.Time = lastCapture;
		}

		if (rolling)
		{
			// Kept in time order (a marker may name an earlier time).
			const auto at = std::upper_bound(rollingMarkers.begin(), rollingMarkers.end(), marker.Time,
				[](double t, const RecordedMarker& m)
				{
					return t < m.Time;
				});
			rollingMarkers.insert(at, std::move(marker));
			return;
		}

		writer.WriteMarker(marker);
	}

	void ReplayRecorder::ClearNodes()
	{
		slots.clear();
		order.clear();
		transient.clear();
		dirty.clear();
		doomed.clear();
		befores.clear();
		beforesUsed = 0;
	}

	ReplayRecorder::Slot& ReplayRecorder::TouchNode(NodeId id, bool modify)
	{
		auto [it, added] = slots.try_emplace(id);
		Slot& slot = it->second;

		if (added)
		{
			slot.State.Id = id;
			slot.Added = true;
			slot.Dirty = true;
			dirty.push_back(&slot);
		}
		else if (modify && !slot.Dirty)
		{
			if (beforesUsed == befores.size())
			{
				befores.emplace_back();
			}

			slot.Before = static_cast<std::uint32_t>(beforesUsed);
			befores[beforesUsed++] = slot.State; // Reuses its buffers: one copy per changed node.
			slot.Dirty = true;
			dirty.push_back(&slot);
		}

		slot.Touched = touchStamp;

		if (slot.Doomed) // Removed earlier this frame, then made again.
		{
			slot.Doomed = false;
			std::erase(doomed, &slot);
		}

		if (!slot.Transient)
		{
			slot.Transient = true; // Checked at the end of the frame (persistent ones leave then).
			transient.push_back(&slot);
		}

		return slot;
	}

	void ReplayRecorder::RemoveNode(NodeId id)
	{
		const auto found = slots.find(id);

		if (found == slots.end() || found->second.Doomed)
		{
			return;
		}

		Slot& slot = found->second;
		slot.Persistent = false;
		slot.Doomed = true;
		doomed.push_back(&slot);
	}

	std::vector<std::uint8_t> ReplayRecorder::EndFrame(double time, bool keyframe, bool encode, std::vector<const NodeState*>* written)
	{
		// Untouched transient nodes go; persistent ones leave the transient list.
		std::erase_if(transient,
			[&](Slot* slot)
			{
				if (slot->Doomed)
				{
					return true;
				}

				if (slot->Persistent)
				{
					slot->Transient = false;
					return true;
				}

				if (slot->Touched != touchStamp)
				{
					slot->Doomed = true;
					slot->Transient = false;
					doomed.push_back(slot);
					return true;
				}

				return false;
			});

		for (Slot* slot : doomed)
		{
			slot->Transient = false;
		}

		std::erase_if(transient,
			[](const Slot* slot)
			{
				return slot->Doomed;
			});

		const auto byId = [](const Slot* a, const Slot* b)
		{
			return a->State.Id < b->State.Id;
		};

		// The id order follows the frame's additions and removals (only when there are any).
		std::vector<Slot*> born;

		for (Slot* slot : dirty)
		{
			if (slot->Added && !slot->Doomed)
			{
				born.push_back(slot);
			}
		}

		if (!doomed.empty())
		{
			std::erase_if(order,
				[](const Slot* slot)
				{
					return slot->Doomed;
				});
		}

		if (!born.empty())
		{
			std::sort(born.begin(), born.end(), byId);
			const auto middle = static_cast<std::ptrdiff_t>(order.size());
			order.insert(order.end(), born.begin(), born.end());
			std::inplace_merge(order.begin(), order.begin() + middle, order.end(), byId);
		}

		std::vector<std::uint8_t> payload;

		if (encode)
		{
			// The same bytes ReplayWriter::EncodeFrame makes from the whole frame.
			ReplayCodec::Writer w;
			w.Raw(time);
			const NodeState empty;

			if (keyframe)
			{
				w.Varint(order.size());

				for (const Slot* slot : order)
				{
					ReplayCodec::WriteNodeDelta(w, empty, slot->State);

					if (written)
					{
						written->push_back(&slot->State);
					}
				}
			}
			else
			{
				std::vector<NodeId> removed;

				for (const Slot* slot : doomed)
				{
					if (!slot->Added)
					{
						removed.push_back(slot->State.Id);
					}
				}

				std::sort(removed.begin(), removed.end());
				std::vector<const Slot*> changed;

				for (const Slot* slot : dirty)
				{
					if (!slot->Doomed && (slot->Added || !(befores[slot->Before] == slot->State)))
					{
						changed.push_back(slot);
					}
				}

				std::sort(changed.begin(), changed.end(), byId);
				w.Varint(removed.size());

				for (const NodeId id : removed)
				{
					w.Varint(id);
				}

				w.Varint(changed.size());

				for (const Slot* slot : changed)
				{
					ReplayCodec::WriteNodeDelta(w, slot->Added ? empty : befores[slot->Before], slot->State);

					if (written)
					{
						written->push_back(&slot->State);
					}
				}
			}

			ReplayCodec::WriteEvents(w, events);
			payload = std::move(w.Bytes);
		}

		for (Slot* slot : dirty)
		{
			slot->Added = false;
			slot->Dirty = false;
		}

		dirty.clear();
		beforesUsed = 0;

		for (const Slot* slot : doomed)
		{
			slots.erase(slot->State.Id);
		}

		doomed.clear();
		return payload;
	}

	AssetId ReplayRecorder::Asset(AssetKind kind, std::string_view key, std::span<const std::uint8_t> data, std::uint64_t hash)
	{
		if (!data.empty() && hash == 0)
		{
			hash = HashBytes(data);
		}

		auto lookupKey = std::make_tuple(kind, std::string(key), hash);
		const auto found = assetLookup.find(lookupKey);

		if (found != assetLookup.end())
		{
			if (rolling)
			{
				UseAsset(found->second, lastCapture);
			}

			return found->second;
		}

		AssetRecord record;
		record.Kind = kind;
		record.Key = std::string(key);
		record.Hash = hash;
		const bool resolvable =
			data.empty() || (!desc.CacheAllBytes && (desc.IsResolvable ? desc.IsResolvable(record) : DefaultIsResolvable(record)));

		if (!resolvable && !data.empty())
		{
			// The same bytes under another key are the same asset.
			const std::uint64_t contentKey = hash ^ (static_cast<std::uint64_t>(kind) << 56);
			const auto cached = cachedByHash.find(contentKey);

			if (cached != cachedByHash.end())
			{
				if (rolling)
				{
					RollingAsset& kept = rollingAssets[cached->second];
					kept.Keys.push_back(lookupKey);
					kept.LastUsed = std::max(kept.LastUsed, lastCapture);
				}

				assetLookup.emplace(std::move(lookupKey), cached->second);
				return cached->second;
			}

			record.Data.assign(data.begin(), data.end());
			record.HasData = true;
			cachedByHash.emplace(contentKey, nextAsset);
			++stats.CachedAssets;
			stats.CachedBytes += data.size();
		}

		const AssetId id = nextAsset++;
		++stats.Assets;

		if (rolling)
		{
			RollingAsset& kept = rollingAssets[id];
			kept.LastUsed = lastCapture;
			kept.Keys.push_back(lookupKey);

			if (record.HasData)
			{
				kept.ContentKey = hash ^ (static_cast<std::uint64_t>(kind) << 56);
				rollingBytes += record.Data.size();
			}

			kept.Record = std::make_shared<const AssetRecord>(std::move(record));
		}
		else if (writer.IsOpen())
		{
			writer.WriteAsset(id, record);
		}

		assetLookup.emplace(std::move(lookupKey), id);
		return id;
	}

	void ReplayRecorder::Capture(double time)
	{
		JoinSaves(false);

		if (!IsRecording())
		{
			return;
		}

		++touchStamp;
		lastCapture = time;
		ReplayCapture capture;
		capture.recorder = this;
		capture.time = time;
		capture.session = session;

		for (IReplayCaptureSource* source : sources)
		{
			source->Capture(capture);
		}

		if (first)
		{
			// The first frame waits for sources still catching up with the start (bounded).
			const double since = time - firstCapture.value_or(time);
			firstCapture = firstCapture.value_or(time);
			const bool waiting = std::any_of(sources.begin(), sources.end(),
				[](const IReplayCaptureSource* source)
				{
					return !source->IsReady();
				});

			if (waiting && since < desc.MaxStartWait)
			{
				EndFrame(time, true, false, nullptr); // Sources keep building on it; events stay queued.
				return;
			}
		}

		const bool keyframe = first || time - lastKeyframe >= desc.KeyframeInterval;

		if (rolling)
		{
			// Kept encoded; the nodes and events it stores mark their assets used.
			written.clear();
			auto payload = std::make_shared<const std::vector<std::uint8_t>>(EndFrame(time, keyframe, true, &written));

			for (const NodeState* node : written)
			{
				UseAssets(*node, time);
			}

			for (const ReplayEvent& event : events)
			{
				UseAsset(event.Asset, time);

				for (const Property& p : event.Props)
				{
					if (const AssetId* asset = std::get_if<AssetId>(&p.Data))
					{
						UseAsset(*asset, time);
					}
				}
			}

			rollingBytes += payload->size();
			stats.FileBytes = rollingBytes;
			rollingFrames.push_back({ time, keyframe, std::move(payload) });
			TrimRolling(time);
		}
		else
		{
			writer.WriteNames(names, namesWritten);
			namesWritten = names.Size();
			writer.WriteEncodedFrame(time, keyframe, EndFrame(time, keyframe, true, nullptr));
			stats.FileBytes = writer.GetBytesWritten();
		}

		events.clear();

		if (keyframe)
		{
			lastKeyframe = time;
			++stats.Keyframes;
		}

		first = false;
		++stats.Frames;
		stats.Nodes = slots.size();
	}

	void ReplayRecorder::UseAsset(AssetId id, double time)
	{
		if (id == NoAsset)
		{
			return;
		}

		const auto found = rollingAssets.find(id);

		if (found == rollingAssets.end() || found->second.LastUsed >= time)
		{
			return; // Already marked this frame (or later): its dependencies are too.
		}

		found->second.LastUsed = time;

		for (const AssetId use : found->second.Uses)
		{
			UseAsset(use, time);
		}
	}

	void ReplayRecorder::UseAssets(const NodeState& node, double time)
	{
		for (const AssetId id : node.Assets)
		{
			UseAsset(id, time);
		}

		for (const Property& p : node.Props)
		{
			if (const AssetId* asset = std::get_if<AssetId>(&p.Data))
			{
				UseAsset(*asset, time);
			}
		}
	}

	void ReplayRecorder::TrimRolling(double now)
	{
		const auto over = [&]
		{
			return desc.RollingMaxBytes > 0 && rollingBytes > desc.RollingMaxBytes;
		};

		if (rollingFrames.empty() || (now - rollingFrames.front().Time <= rollingSeconds && !over()))
		{
			return; // Nothing to drop (the usual frame).
		}

		bool dropped = false;

		while (true)
		{
			// The next keyframe: everything before it goes together.
			std::size_t next = 1;

			while (next < rollingFrames.size() && !rollingFrames[next].Keyframe)
			{
				++next;
			}

			if (next >= rollingFrames.size() || (rollingFrames[next].Time > now - rollingSeconds && !over()))
			{
				break;
			}

			for (std::size_t i = 0; i < next; ++i)
			{
				rollingBytes -= rollingFrames.front().Payload->size();
				rollingFrames.pop_front();
			}

			dropped = true;
		}

		if (!dropped)
		{
			return;
		}

		const double start = rollingFrames.front().Time;

		while (!rollingMarkers.empty() && rollingMarkers.front().Time < start)
		{
			rollingMarkers.pop_front();
		}

		// Assets no kept frame uses.
		for (auto it = rollingAssets.begin(); it != rollingAssets.end();)
		{
			if (it->second.LastUsed >= start)
			{
				++it;
				continue;
			}

			for (const auto& key : it->second.Keys)
			{
				assetLookup.erase(key);
			}

			if (it->second.ContentKey)
			{
				cachedByHash.erase(*it->second.ContentKey);
			}

			if (it->second.Record->HasData)
			{
				rollingBytes -= it->second.Record->Data.size();
			}

			it = rollingAssets.erase(it);
			++evictions;
		}

		stats.FileBytes = rollingBytes;
	}

	std::future<RollingSaveResult> ReplayRecorder::SaveRolling(const std::filesystem::path& path, double seconds, std::string metadata)
	{
		std::promise<RollingSaveResult> promise;
		std::future<RollingSaveResult> result = promise.get_future();
		RollingSaveResult failed;
		failed.Path = path;

		if (!rolling || rollingFrames.empty())
		{
			failed.Error = rolling ? "nothing recorded yet" : "not a rolling recording";
			promise.set_value(std::move(failed));
			return result;
		}

		// The first keyframe that still covers the seconds asked for.
		std::size_t from = 0;

		if (std::isfinite(seconds) && seconds > 0.0)
		{
			const double want = rollingFrames.back().Time - seconds;

			for (std::size_t i = 0; i < rollingFrames.size(); ++i)
			{
				if (rollingFrames[i].Keyframe && rollingFrames[i].Time <= want)
				{
					from = i;
				}
			}
		}

		// Taken now (shared, not copied): the recording goes on while the worker writes.
		struct Job
		{
			std::filesystem::path Path;
			std::string Metadata;
			NameTable Names;
			std::vector<RollingFrame> Frames;
			std::map<AssetId, std::shared_ptr<const AssetRecord>> Assets;
			std::vector<RecordedMarker> Markers;
		};

		auto job = std::make_shared<Job>();
		job->Path = path;
		job->Metadata = metadata.empty() ? desc.Metadata : std::move(metadata);
		job->Names = names;
		job->Frames.assign(rollingFrames.begin() + static_cast<std::ptrdiff_t>(from), rollingFrames.end());
		const double start = job->Frames.front().Time;
		const double end = job->Frames.back().Time;

		for (const auto& [id, asset] : rollingAssets)
		{
			if (asset.LastUsed >= start)
			{
				job->Assets.emplace(id, asset.Record);
			}
		}

		for (const RecordedMarker& marker : rollingMarkers)
		{
			if (marker.Time >= start && marker.Time <= end)
			{
				job->Markers.push_back(marker);
			}
		}

		auto done = std::make_shared<std::atomic<bool>>(false);
		std::thread thread(
			[job, done, promise = std::move(promise)]() mutable
			{
				RollingSaveResult out;
				out.Path = job->Path;
				ReplayWriter writer;

				if (!writer.Open(job->Path, job->Metadata))
				{
					out.Error = "cannot write " + job->Path.string();
				}
				else
				{
					// Asset ids made dense again (the file's are its own).
					std::map<AssetId, AssetId> ids;

					for (const auto& [id, record] : job->Assets)
					{
						const auto next = static_cast<AssetId>(ids.size());
						ids.emplace(id, next);
						writer.WriteAsset(next, *record);
					}

					const auto remap = [&](AssetId& id)
					{
						if (id != NoAsset)
						{
							const auto found = ids.find(id);
							id = found != ids.end() ? found->second : NoAsset;
						}
					};
					const auto remapProps = [&](std::vector<Property>& props)
					{
						for (Property& p : props)
						{
							if (AssetId* asset = std::get_if<AssetId>(&p.Data))
							{
								remap(*asset);
							}
						}
					};

					writer.WriteNames(job->Names, 0);
					const double t0 = job->Frames.front().Time;
					std::vector<NodeState> state; // In the rolling recording's asset ids.
					std::vector<NodeState> before;
					bool ok = true;

					for (std::size_t i = 0; i < job->Frames.size() && ok; ++i)
					{
						const RollingFrame& f = job->Frames[i];
						ReplayFrame frame;
						ok = ReplayCodec::DecodeFrame(f.Payload->data(), f.Payload->size(), f.Keyframe || i == 0, state, &frame.Events);
						frame.Time = f.Time - t0;
						frame.Nodes = state;

						for (NodeState& node : frame.Nodes)
						{
							for (AssetId& id : node.Assets)
							{
								remap(id);
							}

							remapProps(node.Props);
						}

						for (ReplayEvent& event : frame.Events)
						{
							event.Time -= t0;
							remap(event.Asset);
							remapProps(event.Props);
						}

						writer.WriteFrame(frame, i == 0 ? nullptr : &before, f.Keyframe || i == 0);
						before = std::move(frame.Nodes);
					}

					for (RecordedMarker marker : job->Markers)
					{
						marker.Time -= t0;
						writer.WriteMarker(marker);
					}

					out.Frames = writer.GetFrameCount();
					const bool closed = writer.Close();
					out.Bytes = writer.GetBytesWritten();
					out.Duration = job->Frames.back().Time - t0;
					out.Ok = ok && closed;

					if (!ok)
					{
						out.Error = "a kept frame did not decode";
					}
					else if (!closed)
					{
						out.Error = "writing " + job->Path.string() + " failed";
					}

					if (!out.Ok)
					{
						std::error_code ec;
						std::filesystem::remove(job->Path, ec);
					}
				}

				promise.set_value(std::move(out));
				done->store(true);
			});
		saves.push_back({ std::move(thread), std::move(done) });
		return result;
	}

} // namespace Swim::Replay
