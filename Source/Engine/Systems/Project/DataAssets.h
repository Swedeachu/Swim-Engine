#pragma once

#include "Engine/Systems/Reflection/TypeRegistry.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <typeindex>
#include <utility>
#include <vector>

namespace Swim::Jobs
{
	class JobSystem;
}

// Data assets as code reads them (docs/DataAssets.md):
//
//   types.Data<Weapon>("Weapon", { .Category = "Combat" }).Field("Damage", &Weapon::Damage);  // SWIM_GAME
//
//   Engine::DataRef<Weapon> Held;                                      // A field of a component.
//   auto held = scene.GetContent()->GetData().Load(Held);              // Begins to read it.
//   if (const auto weapon = held.Get()) { Hit(weapon->Damage); }       // Null until it is there.
//
// A file is read once, however many ask for it. When it changes while the game runs, every handle
// gives the new one.
namespace Engine
{

	class ProjectFiles;

	// One file, shared by all handles on it.
	struct DataEntry
	{
		DataEntry(std::string path, std::type_index type) : Path(std::move(path)), Type(type) {}

		const std::string Path; // Under Assets.
		const std::type_index Type;

		mutable std::mutex Lock; // For what is below.
		std::shared_ptr<const void> Object;
		std::string Error;

		std::atomic<std::uint32_t> Version = 0; // Raised with each object.
		std::atomic<bool> Done = false;			// Read, or found to be unreadable.

		// Of the file that was read; the one that reads keeps them.
		std::int64_t Time = 0;
		std::uint64_t Size = 0;
	};

	template <typename T> class DataHandle
	{

	  public:

		DataHandle() = default;

		explicit DataHandle(std::shared_ptr<const DataEntry> entry) : entry(std::move(entry)) {}

		// It names a file.
		explicit operator bool() const { return entry != nullptr; }

		// Read, or known to be unreadable.
		bool IsReady() const { return !entry || entry->Done.load(std::memory_order_acquire); }

		// What the file says. It stays as it is for as long as somebody holds it; a file that changes
		// makes another. Null until it is read, and when it cannot be. Any thread.
		std::shared_ptr<const T> Get() const
		{
			if (!entry)
			{
				return nullptr;
			}

			const std::lock_guard lock(entry->Lock);
			return std::static_pointer_cast<const T>(entry->Object);
		}

		// Another number after each change.
		std::uint32_t GetVersion() const { return entry ? entry->Version.load(std::memory_order_acquire) : 0; }

		// What was wrong with the file, with its name and the field's; "" for nothing.
		std::string GetError() const
		{
			if (!entry)
			{
				return {};
			}

			const std::lock_guard lock(entry->Lock);
			return entry->Error;
		}

		std::string GetPath() const { return entry ? entry->Path : std::string(); }

		bool operator==(const DataHandle&) const = default;

	  private:

		std::shared_ptr<const DataEntry> entry;

	};

	// The data assets of a project that somebody asked for. SceneContent::GetData is that of the project
	// that runs; a tool or test makes its own. Loading is for any thread, the rest for the main one.
	class DataAssets
	{

	  public:

		explicit DataAssets(const TypeRegistry& types);

		~DataAssets();

		DataAssets(const DataAssets&) = delete;

		DataAssets& operator=(const DataAssets&) = delete;

		// Another project: handles given before keep what they have and hear of nothing new. Without a
		// job system files are read where they are asked for.
		void SetFiles(std::shared_ptr<const ProjectFiles> files, Swim::Jobs::JobSystem* jobs = nullptr);

		void SetJobs(Swim::Jobs::JobSystem* jobs);

		// Path under Assets; "" gives a handle that names nothing. Read on a helper thread.
		template <typename T> DataHandle<T> Load(std::string_view path) { return DataHandle<T>(Open(path, typeid(T), false)); }

		template <typename T> DataHandle<T> Load(const DataRef<T>& reference) { return Load<T>(reference.Path); }

		// Read when this returns.
		template <typename T> DataHandle<T> LoadNow(std::string_view path) { return DataHandle<T>(Open(path, typeid(T), true)); }

		template <typename T> DataHandle<T> LoadNow(const DataRef<T>& reference) { return LoadNow<T>(reference.Path); }

		// Every data asset of this type in a folder under Assets ("" for all), sorted as
		// ProjectFiles::List does. Reads them, so not in the middle of a game.
		template <typename T> std::vector<DataHandle<T>> LoadFolder(std::string_view folder)
		{
			std::vector<DataHandle<T>> found;

			for (const std::string& path : Find(folder, typeid(T)))
			{
				found.push_back(LoadNow<T>(path));
			}

			return found;
		}

		// Other fields than the file has: it is being edited. Everyone who has it follows.
		void SetFields(std::string_view path, const ValueObject& fields);

		// The files are right again, whatever SetFields said.
		void DropFields();

		// Once a frame: looks every now and then, on a helper thread, whether files changed.
		void Update();

		// Reads all of them again now, those that changed or not.
		void Reload();

		// Lets go of everything that was loaded. After it nothing uses the types any more: before a
		// game's code is taken out.
		void Clear();

		// Raised by every object that was made anew after the first.
		std::uint64_t GetRevision() const;

	  private:

		struct State;

		std::shared_ptr<const DataEntry> Open(std::string_view path, std::type_index type, bool now);

		std::vector<std::string> Find(std::string_view folder, std::type_index type) const;

		std::shared_ptr<State> state;
		double lookedAt = 0.0;

	};

} // namespace Engine
