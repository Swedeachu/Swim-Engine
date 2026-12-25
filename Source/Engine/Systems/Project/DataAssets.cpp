#include "Engine/Systems/Project/DataAssets.h"

#include "Engine/Jobs/JobSystem.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Systems/Project/ProjectFiles.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <map>
#include <optional>
#include <shared_mutex>

namespace Engine
{

	namespace
	{

		double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

	} // namespace

	// What helper threads work with. They hold it, and look whether it is still theirs.
	struct DataAssets::State : std::enable_shared_from_this<DataAssets::State>
	{
		// Shared while types, files and jobs are used, alone to change them: Clear waits for the readers.
		std::shared_mutex Use;
		const TypeRegistry* Types = nullptr;
		std::shared_ptr<const ProjectFiles> Files;
		Swim::Jobs::JobSystem* Jobs = nullptr;
		std::uint64_t Generation = 0; // Raised by Clear: jobs of before do nothing.

		std::mutex Lock; // For the maps. Never held while a file is read.
		std::map<std::pair<std::string, std::type_index>, std::shared_ptr<DataEntry>> Entries;
		std::map<std::string, ValueObject, std::less<>> Edited;

		std::mutex Reading; // One at a time for each file's time and size.
		std::atomic<std::uint64_t> Revision = 0;
		std::atomic<bool> Looking = false;

		// With Use held. `onlyChanged`: not when the file is the one that was read.
		void Read(DataEntry& entry, bool onlyChanged)
		{
			const std::lock_guard reading(Reading);
			const TypeDesc* type = Types ? Types->Find(entry.Type, TypeCategory::Data) : nullptr;
			std::optional<ValueObject> fields;
			std::int64_t time = 0;
			std::uint64_t size = 0;
			std::string problem;

			{
				const std::lock_guard lock(Lock);

				if (const auto found = Edited.find(entry.Path); found != Edited.end())
				{
					fields = found->second;
					time = -1;
				}
			}

			if (!fields && Files && !Files->GetPack())
			{
				std::error_code code;
				const auto file = Files->GetFolder() / "Assets" / Swim::Platform::PathFromUtf8(entry.Path);
				time = std::filesystem::last_write_time(file, code).time_since_epoch().count();
				size = std::filesystem::file_size(file, code);
			}

			if (onlyChanged && entry.Done && (time == -1 || (entry.Time == time && entry.Size == size)))
			{
				return;
			}

			if (!type)
			{
				problem = entry.Path + ": this build has no such type of data asset";
			}
			else if (!fields)
			{
				fields = Files ? Files->ReadFields("Assets/" + entry.Path, &problem) : std::nullopt;
			}

			std::shared_ptr<void> object = type && fields ? type->Make() : nullptr;

			if (object && !ApplyFields(entry.Path, *type, std::move(*fields), object.get(), problem))
			{
				object.reset();
			}

			entry.Time = time;
			entry.Size = size;
			bool again = false;
			bool news = false;

			{
				const std::lock_guard lock(entry.Lock);
				again = entry.Object != nullptr;
				news = entry.Error != problem;
				entry.Error = problem;

				if (object)
				{
					entry.Object = std::move(object); // One that cannot be read leaves the last good one.
					entry.Version.fetch_add(1, std::memory_order_release);
				}
				else
				{
					again = false;
				}
			}

			entry.Done.store(true, std::memory_order_release);

			if (again)
			{
				++Revision;
			}

			if (news && !problem.empty())
			{
				std::cerr << "[Data] " << problem << '\n';
			}
		}

		// With Use held.
		void Schedule(std::function<void(State&)> work)
		{
			Jobs->ScheduleBlocking(
				[state = shared_from_this(), generation = Generation, work = std::move(work)]
				{
					const std::shared_lock use(state->Use);

					if (state->Generation == generation)
					{
						work(*state);
					}
				});
		}

		std::vector<std::shared_ptr<DataEntry>> GetEntries()
		{
			const std::lock_guard lock(Lock);
			std::vector<std::shared_ptr<DataEntry>> all;

			for (const auto& [key, entry] : Entries)
			{
				all.push_back(entry);
			}

			return all;
		}

		void ReadAll(bool onlyChanged)
		{
			for (const auto& entry : GetEntries())
			{
				Read(*entry, onlyChanged);
			}
		}
	};

	DataAssets::DataAssets(const TypeRegistry& types) : state(std::make_shared<State>()) { state->Types = &types; }

	DataAssets::~DataAssets()
	{
		Clear();
		const std::unique_lock use(state->Use);
		state->Types = nullptr;
		state->Jobs = nullptr;
	}

	void DataAssets::SetFiles(std::shared_ptr<const ProjectFiles> files, Swim::Jobs::JobSystem* jobs)
	{
		Clear();
		DropFields();
		const std::unique_lock use(state->Use);
		state->Files = std::move(files);
		state->Jobs = jobs ? jobs : state->Jobs;
	}

	void DataAssets::SetJobs(Swim::Jobs::JobSystem* jobs)
	{
		const std::unique_lock use(state->Use);
		state->Jobs = jobs;
	}

	std::shared_ptr<const DataEntry> DataAssets::Open(std::string_view path, std::type_index type, bool now)
	{
		if (path.empty())
		{
			return nullptr;
		}

		const std::shared_lock use(state->Use);
		std::shared_ptr<DataEntry> entry;
		bool fresh = false;

		{
			const std::lock_guard lock(state->Lock);
			auto& place = state->Entries[{ std::string(path), type }];
			fresh = place == nullptr;
			place = fresh ? std::make_shared<DataEntry>(std::string(path), type) : place;
			entry = place;
		}

		if (now || !state->Jobs)
		{
			if (!entry->Done.load(std::memory_order_acquire))
			{
				state->Read(*entry, true);
			}
		}
		else if (fresh)
		{
			state->Schedule([entry](State& own) { own.Read(*entry, true); });
		}

		return entry;
	}

	std::vector<std::string> DataAssets::Find(std::string_view folder, std::type_index type) const
	{
		const std::shared_lock use(state->Use);
		const TypeDesc* wanted = state->Types ? state->Types->Find(type, TypeCategory::Data) : nullptr;
		std::vector<std::string> found;

		if (!wanted || !state->Files)
		{
			return found;
		}

		for (const std::string& path : state->Files->List(folder.empty() ? std::string("Assets") : "Assets/" + std::string(folder), DataExtension))
		{
			const auto fields = state->Files->ReadFields(path);
			const Value* name = fields ? FindField(*fields, DataTypeField) : nullptr;

			if (name && name->AsString() == wanted->Name)
			{
				found.push_back(path.substr(7)); // Without "Assets/".
			}
		}

		return found;
	}

	void DataAssets::SetFields(std::string_view path, const ValueObject& fields)
	{
		const std::shared_lock use(state->Use);

		{
			const std::lock_guard lock(state->Lock);
			ValueObject& kept = state->Edited[std::string(path)];

			if (kept == fields)
			{
				return;
			}

			kept = fields;
		}

		for (const auto& entry : state->GetEntries())
		{
			if (entry->Path == path)
			{
				state->Read(*entry, false);
			}
		}
	}

	void DataAssets::DropFields()
	{
		const std::shared_lock use(state->Use);
		std::map<std::string, ValueObject, std::less<>> before;

		{
			const std::lock_guard lock(state->Lock);
			before.swap(state->Edited);
		}

		for (const auto& entry : state->GetEntries())
		{
			if (before.contains(entry->Path))
			{
				state->Read(*entry, false);
			}
		}
	}

	void DataAssets::Update()
	{
		if (Now() - lookedAt < 0.7 || state->Looking.exchange(true))
		{
			return;
		}

		lookedAt = Now();
		const std::shared_lock use(state->Use);

		if (!state->Jobs || !state->Files || state->Files->GetPack())
		{
			state->Looking = false;
			return;
		}

		// By itself, not Schedule: Looking has to end in any case.
		state->Jobs->ScheduleBlocking(
			[own = state, generation = state->Generation]
			{
				{
					const std::shared_lock use(own->Use);

					if (own->Generation == generation)
					{
						own->ReadAll(true);
					}
				}

				own->Looking = false;
			});
	}

	void DataAssets::Reload()
	{
		const std::shared_lock use(state->Use);
		state->ReadAll(false);
	}

	void DataAssets::Clear()
	{
		const std::unique_lock use(state->Use);
		const std::lock_guard lock(state->Lock);
		++state->Generation;
		state->Entries.clear();
	}

	std::uint64_t DataAssets::GetRevision() const { return state->Revision.load(); }

} // namespace Engine
