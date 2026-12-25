#include "Racing/RaceFiles.h"

#include <atomic>
#include <mutex>

namespace TakedownRush
{

	namespace
	{

		struct Files
		{
			std::mutex Lock;
			std::shared_ptr<const Engine::ProjectFiles> Current;
			Engine::DataAssets* Data = nullptr;
			std::atomic<std::uint64_t> Version = 1;
		};

		// For programs without data assets of their own: the tools, the tests, the baker.
		Engine::DataAssets& OwnData()
		{
			struct Known : Engine::TypeRegistry
			{
				Known() { RegisterCarTypes(*this); }
			};

			static const Known types;
			static Engine::DataAssets data(types);
			return data;
		}

		Files& State()
		{
			static Files files;
			return files;
		}

	} // namespace

	std::shared_ptr<const Engine::ProjectFiles> GetRaceFiles()
	{
		Files& state = State();
		const std::lock_guard lock(state.Lock);

		return state.Current;
	}

	Engine::DataAssets& GetRaceData()
	{
		Files& state = State();
		const std::lock_guard lock(state.Lock);
		return state.Data ? *state.Data : OwnData();
	}

	void SetRaceFiles(std::shared_ptr<const Engine::ProjectFiles> files, Engine::DataAssets* data)
	{
		Files& state = State();
		const std::lock_guard lock(state.Lock);

		if (!data)
		{
			OwnData().SetFiles(files);
		}

		state.Data = data;
		state.Current = std::move(files);
		++state.Version;
	}

	std::uint64_t GetRaceFilesVersion() { return State().Version.load(); }

} // namespace TakedownRush
