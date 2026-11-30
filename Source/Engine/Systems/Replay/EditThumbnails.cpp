#include "Engine/Systems/Replay/EditThumbnails.h"

#include "Engine/Systems/Replay/ReplayPlayer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <unordered_map>

namespace Swim::Replay
{

	namespace
	{

		constexpr char Magic[4] = { 'S', 'W', 'T', 'H' };
		constexpr std::size_t LoadsPerUpdate = 8;
		constexpr std::size_t OpenPlayers = 4;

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

		struct OpenPlayer
		{
			std::unique_ptr<ReplayPlayer> Player;
			std::uint64_t LastUsed = 0;
		};

		EditThumbnailsDesc Desc;
		std::unordered_map<std::string, Entry> Entries;
		std::vector<std::string> Queue; // Newest last.
		std::vector<std::string> Loads;
		std::map<ClipId, ClipMemo> Clips;
		std::map<std::string, OpenPlayer> Players;
		std::map<std::string, std::string> Stamps; // Source -> the file stamp its thumbnails were made from.
		std::uint64_t Updates = 0;
		std::uint64_t Generation = 0;
		bool InFlight = false;
		EditThumbnailsStats Stats;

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

			if (saved != stamp)
			{
				std::filesystem::remove_all(Folder(source), error);
			}
		}

		const ClipMemo& Memo(const EditClip& clip)
		{
			ClipMemo& memo = Clips[clip.Id];
			const std::uint64_t revision = Desc.Project->GetRevision() + 1; // 0: never computed.

			if (memo.Revision != revision)
			{
				memo.Revision = revision;
				memo.Hash = ProjectHash(clip.Project);
				memo.Project = memo.Hash != 0 ? std::make_shared<const ReplayProject>(clip.Project) : nullptr;
			}

			return memo;
		}

		Thumbnail Ask(const std::string& source, double time, const EditClip* clip, double at)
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

			CheckStamp(source, *item);
			const double step = Desc.Step > 0.0 ? Desc.Step : 1.0 / 30.0;
			const double high = item->Duration > 0.0 ? item->Duration : 1.0e9;
			const auto frame = static_cast<std::int64_t>(std::llround(std::clamp(time, 0.0, high) / step));
			thumbnail.Time = static_cast<double>(frame) * step;
			std::uint64_t hash = 0;
			std::shared_ptr<const ReplayProject> project;

			if (clip)
			{
				const ClipMemo& memo = Memo(*clip);
				hash = memo.Hash;
				project = memo.Project;
			}

			const std::string size = std::to_string(Desc.Width) + "x" + std::to_string(Desc.Height);
			const std::string name = Hex(hash) + "-" + std::to_string(std::llround(thumbnail.Time * 1000.0)) + "-" + size;
			const std::string key = source + "|" + name;
			auto [it, added] = Entries.try_emplace(key);
			Entry& e = it->second;

			if (added)
			{
				e.Source = source;
				e.Time = thumbnail.Time;
				e.Clip = clip && project ? clip->Id : NoClip;
				e.Project = std::move(project);
				e.File = Saving() ? Folder(source) / (name + ".rgba") : std::filesystem::path{};
				std::error_code ignored;
				const bool saved = !e.File.empty() && std::filesystem::exists(e.File, ignored);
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

		ReplayPlayer* PlayerFor(const std::string& source)
		{
			if (const auto found = Players.find(source); found != Players.end())
			{
				found->second.LastUsed = Updates;
				return found->second.Player.get();
			}

			const BinItem* item = Desc.Project->FindBin(source);
			auto player = std::make_unique<ReplayPlayer>();

			if (!item || !player->Open(Desc.Project->Resolve(item->Path)))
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
			open.LastUsed = Updates;
			return open.Player.get();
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
			}
		}

		// Issues the newest queued render when none is in flight.
		void Issue(std::weak_ptr<State> self)
		{
			while (!InFlight && !Queue.empty() && Desc.Render)
			{
				const std::string key = Queue.back();
				Queue.pop_back();
				const auto it = Entries.find(key);

				if (it == Entries.end() || it->second.State != Status::Queued)
				{
					continue;
				}

				Entry& e = it->second;
				ReplayPlayer* player = PlayerFor(e.Source);

				if (!player)
				{
					e.State = Status::Failed;
					++Stats.Failed;
					continue;
				}

				player->GetProject() = e.Project ? *e.Project : ReplayProject{};
				player->Refresh();
				const ReplayView view = player->Peek(e.Time);
				PreviewRequest request;
				request.Time = e.Time;
				request.Camera = view.Camera;
				request.Width = Desc.Width;
				request.Height = Desc.Height;
				request.Options["source"] = e.Source;
				request.Options["file"] = Desc.Project->Resolve(Desc.Project->FindBin(e.Source)->Path).string();
				request.Options["recordingTime"] = std::to_string(view.RecordingTime);

				if (e.Clip != NoClip)
				{
					request.Options["clip"] = std::to_string(e.Clip);
				}

				e.State = Status::Rendering;
				InFlight = true;
				Desc.Render(request,
					[self, key](Tooling::Image image, std::string error)
					{
						if (const auto s = self.lock())
						{
							s->Arrive(key, std::move(image), error);
						}
					});
				return; // One render per Update, even when the host answers at once.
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

		return state->Ask(source, time, nullptr, 0.0);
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

		for (std::int64_t k = first;; ++k)
		{
			const double at = clip.Start + static_cast<double>(k) * cellSeconds;

			if (at >= to - 1.0e-9)
			{
				break;
			}

			cells.push_back(state->Ask(clip.Source, clip.SourceAt(std::max(at, clip.Start)), &clip, at));
		}

		return cells;
	}

	void EditThumbnails::Update()
	{
		State& s = *state;
		++s.Updates;

		for (std::size_t n = 0; n < LoadsPerUpdate && !s.Loads.empty(); ++n)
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

		s.Issue(state);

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
	}

	std::size_t EditThumbnails::GetPending() const
	{
		std::size_t pending = 0;

		for (const auto& [key, e] : state->Entries)
		{
			pending += e.State == State::Status::Queued || e.State == State::Status::Loading || e.State == State::Status::Rendering ? 1 : 0;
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
		s.Players.erase(source);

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
