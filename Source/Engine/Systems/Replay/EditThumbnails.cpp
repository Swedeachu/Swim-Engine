#include "Engine/Systems/Replay/EditThumbnails.h"

#include "Engine/Logging/Log.h"
#include "Engine/Systems/Replay/EditCameraPaths.h"
#include "Engine/Systems/Replay/EditPlayer.h"
#include "Engine/Systems/Replay/ReplayPlayer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace Swim::Replay
{

	namespace
	{

		constexpr char Magic[4] = { 'S', 'W', 'T', 'H' };
		constexpr std::size_t LoadsPerUpdate = 8;
		constexpr std::size_t OpenPlayers = 4;
		// Main-thread milliseconds per Update for reading saved images, and per frame for
		// hashing clip projects in Poster and Strip (at least one each).
		constexpr double LoadBudgetMs = 2.0;
		constexpr double HashBudgetMs = 2.0;

		using Clock = std::chrono::steady_clock;

		double Since(Clock::time_point start)
		{
			return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
		}

		std::uint64_t HashText(std::string_view text)
		{
			std::uint64_t hash = 14695981039346656037ull;

			for (const char c : text)
			{
				hash = (hash ^ static_cast<unsigned char>(c)) * 1099511628211ull;
			}

			return hash;
		}

		std::string Hex(std::uint64_t value)
		{
			char text[24];
			std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(value));
			return text;
		}

		// The project a clip renders through, by its JSON (0: nothing beyond the recording).
		std::uint64_t ProjectHash(const ReplayProject& project)
		{
			static const std::uint64_t empty = HashText(ReplayProject{}.ToJson().Dump());
			const std::uint64_t hash = HashText(project.ToJson().Dump());
			return hash == empty ? 0 : hash;
		}

		bool ReadImage(const std::filesystem::path& path, Tooling::Image& image)
		{
			std::ifstream in(path, std::ios::binary);
			char magic[4] = {};
			std::uint32_t size[2] = {};

			if (!in.read(magic, 4) || std::memcmp(magic, Magic, 4) != 0 || !in.read(reinterpret_cast<char*>(size), sizeof(size)) ||
				size[0] == 0 || size[1] == 0 || size[0] > 8192 || size[1] > 8192)
			{
				return false;
			}

			image.Width = size[0];
			image.Height = size[1];
			image.Rgba.resize(std::size_t(size[0]) * size[1] * 4);
			return static_cast<bool>(in.read(reinterpret_cast<char*>(image.Rgba.data()), static_cast<std::streamsize>(image.Rgba.size())));
		}

		bool WriteImage(const std::filesystem::path& path, const Tooling::Image& image)
		{
			std::error_code ignored;
			std::filesystem::create_directories(path.parent_path(), ignored);
			std::ofstream out(path, std::ios::binary | std::ios::trunc);
			const std::uint32_t size[2] = { image.Width, image.Height };
			out.write(Magic, 4);
			out.write(reinterpret_cast<const char*>(size), sizeof(size));
			out.write(reinterpret_cast<const char*>(image.Rgba.data()), static_cast<std::streamsize>(image.Rgba.size()));
			return static_cast<bool>(out);
		}

	} // namespace

	struct EditThumbnails::State
	{
		enum class Status : std::uint8_t
		{
			Queued,
			Loading,
			Opening, // Its recording is being opened and peeked (on the worker).
			Rendering,
			Ready,
			Failed,
			Dropped,
		};

		struct Entry
		{
			std::string Source;
			double Time = 0.0;
			ClipId Clip = NoClip;
			std::shared_ptr<const ReplayProject> Project; // Empty: the recording as recorded.
			// The camera-path layer the frame is seen through (SetCameraOverride), or empty.
			std::shared_ptr<const CameraLayer> Layer;
			ClipId LayerClip = NoClip;
			double LayerScale = 1.0;
			double LayerOffset = 0.0;
			std::filesystem::path File;
			Status State = Status::Queued;
			Tooling::Image Image;
			std::uint64_t LastUsed = 0;
		};

		struct ClipMemo
		{
			std::uint64_t Revision = 0;
			std::uint64_t Hash = 0;
			std::shared_ptr<const ReplayProject> Project;
		};

		// A camera-path layer clip's camera, copied and hashed again after each project revision.
		struct LayerMemo
		{
			std::uint64_t Revision = 0;
			std::uint64_t Hash = 0;
			std::shared_ptr<const CameraLayer> Camera;
		};

		// Where a clip sits, so each cell can find the camera-path layer above it.
		struct Placement
		{
			const EditSequence* Sequence = nullptr;
			int Track = -1;
		};

		struct OpenPlayer
		{
			std::unique_ptr<ReplayPlayer> Player;
			std::uint64_t LastUsed = 0;
		};

		// What the worker needs to find a frame's camera, copied so it never reads the project.
		struct OpenJob
		{
			std::string Key;
			std::string Source;
			std::filesystem::path File;
			double Time = 0.0;
			std::shared_ptr<const ReplayProject> Project;
			std::shared_ptr<const CameraLayer> Layer;
			double LayerScale = 1.0;
			double LayerOffset = 0.0;
		};

		struct Opened
		{
			std::string Key;
			bool Ok = false;
			CameraPose Camera;
			double RecordingTime = 0.0;
		};

		EditThumbnailsDesc Desc;
		std::unordered_map<std::string, Entry> Entries;
		std::vector<std::string> Queue; // Newest last.
		std::vector<std::string> Loads;
		std::map<ClipId, ClipMemo> Clips;
		std::map<ClipId, LayerMemo> Layers;
		std::map<std::string, std::string> Stamps; // Source -> the file stamp its thumbnails were made from.
		// Source -> the image files in its folder, listed once (no file system call per ask).
		std::map<std::string, std::unordered_set<std::string>> Saved;
		// Main-thread time since the last Update outside it (Poster and Strip), by part.
		double AskMs = 0.0;
		double StampMs = 0.0;
		double HashMs = 0.0;
		std::size_t HashesDeferred = 0;
		std::uint64_t Updates = 0;
		std::uint64_t Generation = 0;
		bool InFlight = false; // Opening or rendering.
		bool Opening = false;  // A job is with the worker.
		EditThumbnailsStats Stats;

		// Used only by whoever runs Open: the worker, or Update when opening inline.
		std::map<std::string, OpenPlayer> Players;
		std::uint64_t Opens = 0;

		// Shared with the worker.
		std::mutex Mutex;
		std::condition_variable Wake;
		std::optional<OpenJob> Job;
		std::optional<Opened> Done;
		std::vector<std::string> Forget; // Sources whose players go before the next open.
		bool Stopping = false;
		std::thread Worker;

		State() = default;

		State(const State&) = delete;

		State& operator=(const State&) = delete;

		~State()
		{
			if (!Worker.joinable())
			{
				return;
			}

			{
				std::lock_guard lock(Mutex);
				Stopping = true;
			}

			Wake.notify_all();
			Worker.join();
		}

		std::filesystem::path Folder(const std::string& source) const
		{
			return Desc.Project ? Desc.Project->GetFolder() / "thumbs" / source : std::filesystem::path{};
		}

		bool Saving() const { return Desc.SaveToDisk && Desc.Project && !Desc.Project->GetFolder().empty(); }

		// Size and write time of the source file: thumbnails made from another file go.
		void CheckStamp(const std::string& source, const BinItem& item)
		{
			if (Stamps.contains(source))
			{
				return;
			}

			std::error_code error;
			const std::filesystem::path file = Desc.Project->Resolve(item.Path);
			const auto size = std::filesystem::file_size(file, error);
			const auto written = error ? std::filesystem::file_time_type{} : std::filesystem::last_write_time(file, error);
			const std::string stamp = std::to_string(error ? 0 : size) + " " + std::to_string(written.time_since_epoch().count());
			Stamps[source] = stamp;

			if (!Saving())
			{
				return;
			}

			std::string saved;
			std::ifstream in(Folder(source) / "stamp");
			std::getline(in, saved);

			std::unordered_set<std::string>& files = Saved[source];
			files.clear();

			if (saved != stamp)
			{
				std::filesystem::remove_all(Folder(source), error);
				return;
			}

			for (const auto& file : std::filesystem::directory_iterator(Folder(source), error))
			{
				files.insert(file.path().filename().string());
			}
		}

		// The clip's project and its hash, again after each project revision. Hashing serialises
		// the clip's project, so past HashBudgetMs in a frame a clip keeps its previous answer
		// (or, never hashed, is asked again next frame: nullptr).
		const ClipMemo* Memo(const EditClip& clip)
		{
			ClipMemo& memo = Clips[clip.Id];
			const std::uint64_t revision = Desc.Project->GetRevision() + 1; // 0: never computed.

			if (memo.Revision == revision)
			{
				return &memo;
			}

			if (HashMs >= HashBudgetMs)
			{
				++HashesDeferred;
				return memo.Revision != 0 ? &memo : nullptr;
			}

			const auto start = Clock::now();
			memo.Revision = revision;
			memo.Hash = ProjectHash(clip.Project);
			memo.Project = memo.Hash != 0 ? std::make_shared<const ReplayProject>(clip.Project) : nullptr;
			HashMs += Since(start);
			return &memo;
		}

		// The layer clip's camera and its hash (nullptr: past HashBudgetMs, never hashed yet).
		const LayerMemo* LayerFor(const EditClip& layer)
		{
			LayerMemo& memo = Layers[layer.Id];
			const std::uint64_t revision = Desc.Project->GetRevision() + 1;

			if (memo.Revision == revision)
			{
				return &memo;
			}

			if (HashMs >= HashBudgetMs)
			{
				++HashesDeferred;
				return memo.Revision != 0 ? &memo : nullptr;
			}

			const auto start = Clock::now();
			memo.Revision = revision;
			memo.Hash = HashText(ToJson(*layer.Camera).Dump());
			memo.Camera = std::make_shared<const CameraLayer>(*layer.Camera);
			HashMs += Since(start);
			return &memo;
		}

		Placement Place(const EditClip& clip) const
		{
			for (const EditSequence& sequence : Desc.Project->Sequences)
			{
				const EditTrack* track = nullptr;

				if (sequence.FindClip(clip.Id, &track) && track)
				{
					return { &sequence, static_cast<int>(track - sequence.Tracks.data()) };
				}
			}

			return {};
		}

		Thumbnail Ask(const std::string& source, double time, const EditClip* clip, double at, const Placement& placed = {})
		{
			Thumbnail thumbnail;
			thumbnail.Source = source;
			thumbnail.At = at;
			const BinItem* item = Desc.Project ? Desc.Project->FindBin(source) : nullptr;

			if (!item || item->Kind != BinKind::Recording)
			{
				thumbnail.Failed = true;
				return thumbnail;
			}

			const auto stamped = Clock::now();
			CheckStamp(source, *item);
			StampMs += Since(stamped);
			const double step = Desc.Step > 0.0 ? Desc.Step : 1.0 / 30.0;
			const double high = item->Duration > 0.0 ? item->Duration : 1.0e9;
			const auto frame = static_cast<std::int64_t>(std::llround(std::clamp(time, 0.0, high) / step));
			thumbnail.Time = static_cast<double>(frame) * step;
			std::uint64_t hash = 0;
			std::shared_ptr<const ReplayProject> project;

			if (clip)
			{
				const ClipMemo* memo = Memo(*clip);

				if (!memo)
				{
					return thumbnail; // Not hashed yet: pending, asked again next frame.
				}

				hash = memo->Hash;
				project = memo->Project;
			}

			// The camera-path layer over the cell, timed as EditPlayer installs it: player (source)
			// time = scale * key + offset. The frame depends on the layer's camera, the key time it
			// is seen at and the scale, so those name it: editing a path or moving the layer only
			// renames the cells it covers.
			const EditClip* layer = clip && placed.Sequence ? ResolveCameraLayer(*placed.Sequence, at, placed.Track) : nullptr;
			std::shared_ptr<const CameraLayer> camera;
			double scale = 1.0;
			double offset = 0.0;
			std::string layerName;

			if (layer)
			{
				const LayerMemo* memo = LayerFor(*layer);

				if (!memo)
				{
					return thumbnail;
				}

				scale = clip->Freeze || layer->Freeze ? 0.0 : clip->Speed / layer->Speed;

				if (std::isfinite(scale) && scale > 0.0)
				{
					offset = clip->SourceIn + (layer->Start - clip->Start) * clip->Speed - scale * layer->SourceIn;
				}
				else
				{
					scale = 1.0;
					offset = thumbnail.Time - layer->SourceAt(at);
				}

				const double key = (thumbnail.Time - offset) / scale;
				camera = memo->Camera;
				thumbnail.CameraLayer = layer->Id;
				layerName = "-L" + Hex(HashText(std::to_string(layer->Id) + " " + Hex(memo->Hash) + " " + std::to_string(std::llround(key * 1000.0)) +
										   " " + std::to_string(std::llround(scale * 1.0e6))));
			}

			const std::string size = std::to_string(Desc.Width) + "x" + std::to_string(Desc.Height);
			const std::string name = Hex(hash) + layerName + "-" + std::to_string(std::llround(thumbnail.Time * 1000.0)) + "-" + size;
			const std::string key = source + "|" + name;
			auto [it, added] = Entries.try_emplace(key);
			Entry& e = it->second;

			if (added)
			{
				e.Source = source;
				e.Time = thumbnail.Time;
				e.Clip = clip && (project || camera) ? clip->Id : NoClip;
				e.Project = std::move(project);
				e.Layer = std::move(camera);
				e.LayerClip = layer ? layer->Id : NoClip;
				e.LayerScale = scale;
				e.LayerOffset = offset;
				e.File = Saving() ? Folder(source) / (name + ".rgba") : std::filesystem::path{};
				const auto files = Saved.find(source);
				const bool saved = !e.File.empty() && files != Saved.end() && files->second.contains(name + ".rgba");
				e.State = saved ? Status::Loading : Status::Queued;
				(saved ? Loads : Queue).push_back(key);
			}
			else if (e.State == Status::Dropped)
			{
				e.State = Status::Queued;
				Queue.push_back(key);
			}

			e.LastUsed = Updates;
			thumbnail.Image = e.State == Status::Ready ? &e.Image : nullptr;
			thumbnail.Failed = e.State == Status::Failed;
			return thumbnail;
		}

		ReplayPlayer* PlayerFor(const std::string& source, const std::filesystem::path& file)
		{
			++Opens;

			if (const auto found = Players.find(source); found != Players.end())
			{
				found->second.LastUsed = Opens;
				return found->second.Player.get();
			}

			auto player = std::make_unique<ReplayPlayer>();

			if (!player->Open(file))
			{
				return nullptr;
			}

			if (Players.size() >= OpenPlayers)
			{
				const auto oldest = std::min_element(Players.begin(), Players.end(),
					[](const auto& a, const auto& b)
					{
						return a.second.LastUsed < b.second.LastUsed;
					});
				Players.erase(oldest);
			}

			OpenPlayer& open = Players[source];
			open.Player = std::move(player);
			open.LastUsed = Opens;
			return open.Player.get();
		}

		// The slow part of a thumbnail: opening the recording and finding the frame's camera.
		Opened Open(const OpenJob& job)
		{
			std::vector<std::string> forget;

			{
				std::lock_guard lock(Mutex);
				forget.swap(Forget);
			}

			for (const std::string& source : forget)
			{
				Players.erase(source);
			}

			Opened opened;
			opened.Key = job.Key;

			try
			{
				ReplayPlayer* player = PlayerFor(job.Source, job.File);

				if (player)
				{
					player->GetProject() = job.Project ? *job.Project : ReplayProject{};
					player->Refresh();
					player->SetCameraOverride(job.Layer.get(), job.LayerScale, job.LayerOffset); // nullptr clears a previous job's.
					const ReplayView view = player->Peek(job.Time);
					opened.Ok = true;
					opened.Camera = view.Camera;
					opened.RecordingTime = view.RecordingTime;
				}
			}
			catch (const std::exception&)
			{
				Players.erase(job.Source);
			}

			return opened;
		}

		void Run()
		{
			for (;;)
			{
				OpenJob job;

				{
					std::unique_lock lock(Mutex);
					Wake.wait(lock,
						[&]
						{
							return Stopping || Job.has_value();
						});

					if (Stopping)
					{
						return;
					}

					job = std::move(*Job);
					Job.reset();
				}

				Opened opened = Open(job);
				std::lock_guard lock(Mutex);
				Done = std::move(opened);
			}
		}

		void Post(OpenJob job)
		{
			if (!Worker.joinable())
			{
				Worker = std::thread(
					[this]
					{
						Run();
					});
			}

			{
				std::lock_guard lock(Mutex);
				Job = std::move(job);
			}

			Wake.notify_one();
		}

		// Hands an opened frame to the host; false when nothing was issued.
		bool Start(const Opened& opened, const std::weak_ptr<State>& self)
		{
			const auto it = Entries.find(opened.Key);

			if (it == Entries.end() || it->second.State != Status::Opening)
			{
				return false; // Invalidated meanwhile.
			}

			Entry& e = it->second;
			const BinItem* item = Desc.Project->FindBin(e.Source);

			if (!opened.Ok || !item)
			{
				e.State = Status::Failed;
				++Stats.Failed;
				return false;
			}

			PreviewRequest request;
			request.Time = e.Time;
			request.Camera = opened.Camera;
			request.Width = Desc.Width;
			request.Height = Desc.Height;
			request.Options["source"] = e.Source;
			request.Options["file"] = Desc.Project->Resolve(item->Path).string();
			request.Options["recordingTime"] = std::to_string(opened.RecordingTime);
			request.Project = e.Project; // The clip's snapshot (never the live project), or empty.

			if (e.Clip != NoClip)
			{
				request.Options["clip"] = std::to_string(e.Clip);
			}

			if (e.LayerClip != NoClip)
			{
				request.Options["cameraLayer"] = std::to_string(e.LayerClip);
			}

			e.State = Status::Rendering;
			InFlight = true;
			const std::string key = opened.Key;
			Desc.Render(request,
				[self, key](Tooling::Image image, std::string error)
				{
					if (const auto s = self.lock())
					{
						s->Arrive(key, std::move(image), error);
					}
				});
			return true;
		}

		void Arrive(const std::string& key, Tooling::Image image, const std::string& error)
		{
			InFlight = false;
			const auto it = Entries.find(key);

			if (it == Entries.end() || it->second.State != Status::Rendering)
			{
				return; // Invalidated meanwhile.
			}

			Entry& e = it->second;

			if (!image.IsValid() || !error.empty())
			{
				e.State = Status::Failed;
				++Stats.Failed;
				return;
			}

			e.Image = std::move(image);
			e.State = Status::Ready;
			++Stats.Rendered;
			++Generation;

			if (!e.File.empty() && WriteImage(e.File, e.Image))
			{
				std::ofstream(Folder(e.Source) / "stamp", std::ios::trunc) << Stamps[e.Source];
				Saved[e.Source].insert(e.File.filename().string());
			}
		}

		// Renders a frame the worker has opened, then starts opening the newest queued one when
		// nothing is in flight. One render per Update, even when the host answers at once; a
		// job posted here is never picked up before the next Update.
		void Issue(const std::weak_ptr<State>& self)
		{
			bool rendered = false;

			if (Opening)
			{
				std::optional<Opened> opened;

				{
					std::lock_guard lock(Mutex);
					opened.swap(Done);
				}

				if (!opened)
				{
					return; // Still opening.
				}

				Opening = false;
				InFlight = false;
				rendered = Start(*opened, self);
			}

			while (!InFlight && !Queue.empty() && Desc.Render)
			{
				if (rendered && !Desc.OpenInBackground)
				{
					return;
				}

				const std::string key = Queue.back();
				Queue.pop_back();
				const auto it = Entries.find(key);

				if (it == Entries.end() || it->second.State != Status::Queued)
				{
					continue;
				}

				Entry& e = it->second;
				const BinItem* item = Desc.Project->FindBin(e.Source);

				if (!item)
				{
					e.State = Status::Failed;
					++Stats.Failed;
					continue;
				}

				OpenJob job;
				job.Key = key;
				job.Source = e.Source;
				job.File = Desc.Project->Resolve(item->Path);
				job.Time = e.Time;
				job.Project = e.Project;
				job.Layer = e.Layer;
				job.LayerScale = e.LayerScale;
				job.LayerOffset = e.LayerOffset;
				e.State = Status::Opening;

				if (Desc.OpenInBackground)
				{
					InFlight = true;
					Opening = true;
					Post(std::move(job));
					return;
				}

				rendered = Start(Open(job), self);
			}
		}
	};

	EditThumbnails::EditThumbnails(EditThumbnailsDesc desc) : state(std::make_shared<State>())
	{
		state->Desc = std::move(desc);
	}

	EditThumbnails::~EditThumbnails() = default;

	Thumbnail EditThumbnails::Poster(const std::string& source, double time)
	{
		if (time < 0.0)
		{
			const BinItem* item = state->Desc.Project ? state->Desc.Project->FindBin(source) : nullptr;
			time = item ? item->Duration / 3.0 : 0.0;
		}

		const auto start = Clock::now();
		Thumbnail thumbnail = state->Ask(source, time, nullptr, 0.0);
		state->AskMs += Since(start);
		return thumbnail;
	}

	Thumbnail EditThumbnails::Poster(const EditClip& clip, double time)
	{
		if (time < 0.0)
		{
			time = clip.Start + clip.Duration / 3.0;
		}

		time = std::clamp(time, clip.Start, std::max(clip.Start, clip.End()));
		const auto start = Clock::now();
		Thumbnail thumbnail = state->Desc.Project ? state->Ask(clip.Source, clip.SourceAt(time), &clip, time, state->Place(clip)) : Thumbnail{};
		thumbnail.Failed = thumbnail.Failed || !state->Desc.Project;
		state->AskMs += Since(start);
		return thumbnail;
	}

	std::vector<Thumbnail> EditThumbnails::Strip(const EditClip& clip, double from, double to, double cellSeconds)
	{
		std::vector<Thumbnail> cells;
		const BinItem* item = state->Desc.Project ? state->Desc.Project->FindBin(clip.Source) : nullptr;

		if (!item || item->Kind != BinKind::Recording || !(cellSeconds > 0.0) || clip.Duration <= 0.0)
		{
			return cells;
		}

		from = std::max(from, clip.Start);
		to = std::min(to, clip.End());

		if (!(to > from) || (to - from) / cellSeconds > 4096.0)
		{
			return cells;
		}

		const auto first = static_cast<std::int64_t>(std::floor((from - clip.Start) / cellSeconds));
		const auto start = Clock::now();
		const State::Placement placed = state->Place(clip);

		for (std::int64_t k = first;; ++k)
		{
			const double at = clip.Start + static_cast<double>(k) * cellSeconds;

			if (at >= to - 1.0e-9)
			{
				break;
			}

			cells.push_back(state->Ask(clip.Source, clip.SourceAt(std::max(at, clip.Start)), &clip, std::max(at, clip.Start), placed));
		}

		state->AskMs += Since(start);
		return cells;
	}

	void EditThumbnails::Update()
	{
		State& s = *state;
		++s.Updates;
		const auto start = Clock::now();
		std::size_t loaded = 0;

		for (std::size_t n = 0; n < LoadsPerUpdate && !s.Loads.empty() && (n == 0 || Since(start) < LoadBudgetMs); ++n)
		{
			const std::string key = s.Loads.front();
			s.Loads.erase(s.Loads.begin());
			const auto it = s.Entries.find(key);

			if (it == s.Entries.end() || it->second.State != State::Status::Loading)
			{
				continue;
			}

			if (ReadImage(it->second.File, it->second.Image))
			{
				it->second.State = State::Status::Ready;
				++s.Stats.Loaded;
				++s.Generation;
				++loaded;
			}
			else
			{
				it->second.State = State::Status::Queued;
				s.Queue.push_back(key);
			}
		}

		// Requests for cells scrolled away since: not rendered unless asked for again.
		std::erase_if(s.Queue,
			[&](const std::string& key)
			{
				const auto it = s.Entries.find(key);

				if (it == s.Entries.end() || it->second.State != State::Status::Queued)
				{
					return true;
				}

				if (it->second.LastUsed + s.Desc.StaleUpdates < s.Updates)
				{
					it->second.State = State::Status::Dropped;
					++s.Stats.Dropped;
					return true;
				}

				return false;
			});

		const auto loads = Clock::now();
		s.Issue(state);
		const auto issued = Clock::now();

		// Over the limit: the least recently used images go (their files stay).
		std::size_t ready = 0;

		for (const auto& [key, e] : s.Entries)
		{
			ready += e.State == State::Status::Ready ? 1 : 0;
		}

		if (ready > s.Desc.MemoryLimit)
		{
			std::vector<std::pair<std::uint64_t, std::string>> order;

			for (const auto& [key, e] : s.Entries)
			{
				if (e.State == State::Status::Ready)
				{
					order.push_back({ e.LastUsed, key });
				}
			}

			std::sort(order.begin(), order.end());

			for (std::size_t i = 0; i < ready - s.Desc.MemoryLimit; ++i)
			{
				s.Entries.erase(order[i].second);
			}
		}

		s.Stats.LastUpdateMs = Since(start);
		s.Stats.MaxUpdateMs = std::max(s.Stats.MaxUpdateMs, s.Stats.LastUpdateMs);
		s.Stats.LastAskMs = s.AskMs;

		if (Engine::Logging::GetDebugLevel() >= 2 && s.Stats.LastUpdateMs + s.AskMs >= 4.0)
		{
			const auto ms = [](Clock::time_point a, Clock::time_point b)
			{
				return std::chrono::duration<double, std::milli>(b - a).count();
			};
			char text[320];
			std::snprintf(text, sizeof(text),
				"[EditThumbnails] update %.1f ms (loads %.1f: %zu read, issue %.1f, evict %.1f); asks since %.1f ms (stamps %.1f, "
				"hashes %.1f, %zu deferred); %zu queued, %zu loading",
				s.Stats.LastUpdateMs, ms(start, loads), loaded, ms(loads, issued), Since(issued), s.AskMs, s.StampMs, s.HashMs,
				s.HashesDeferred, s.Queue.size(), s.Loads.size());
			Engine::Logging::Write(Engine::Logging::Level::Debug, text);
		}

		s.AskMs = 0.0;
		s.StampMs = 0.0;
		s.HashMs = 0.0;
		s.HashesDeferred = 0;
	}

	std::size_t EditThumbnails::GetPending() const
	{
		std::size_t pending = 0;

		for (const auto& [key, e] : state->Entries)
		{
			pending += e.State == State::Status::Queued || e.State == State::Status::Loading || e.State == State::Status::Opening ||
					e.State == State::Status::Rendering
				? 1
				: 0;
		}

		return pending;
	}

	std::uint64_t EditThumbnails::GetGeneration() const
	{
		return state->Generation;
	}

	void EditThumbnails::Invalidate(const std::string& source)
	{
		State& s = *state;
		std::erase_if(s.Entries,
			[&](const auto& entry)
			{
				return entry.second.Source == source;
			});
		s.Stamps.erase(source);
		s.Saved.erase(source);

		{
			std::lock_guard lock(s.Mutex);
			s.Forget.push_back(source); // Its player closes before the next open.
		}

		if (s.Saving())
		{
			std::error_code ignored;
			std::filesystem::remove_all(s.Folder(source), ignored);
		}

		++s.Generation;
	}

	std::size_t EditThumbnails::GetCount() const
	{
		return state->Entries.size();
	}

	const EditThumbnailsStats& EditThumbnails::GetStats() const
	{
		return state->Stats;
	}

	std::filesystem::path EditThumbnails::GetFolder(const std::string& source) const
	{
		return state->Folder(source);
	}

} // namespace Swim::Replay
