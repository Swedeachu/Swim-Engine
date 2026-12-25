#pragma once

#include "Engine/Jobs/BackgroundTask.h"
#include "Engine/Systems/Animation/ChannelClip.h"
#include "Engine/Systems/Project/ProjectFiles.h"

#include <chrono>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace Engine
{

	// All animations (.swimanim) under a folder of a project, read on a thread of its own and kept. While
	// the project is a folder, changed files are read again as they are saved.
	//
	//   ClipFolder moves(scene.GetProjectFiles(), "Assets/Animations"); // Begins to read.
	//   if (moves.IsReady()) ...                                         // Or Get(), which waits.
	//   if (moves.Update()) ...                                          // Once a frame: something is new.
	//
	// Owned by one thread. What Get gave stays valid for as long as somebody holds it.
	class ClipFolder
	{

	  public:

		// By path in the folder, without the ending: "Kicks/Shot".
		using Clips = std::map<std::string, std::shared_ptr<const Swim::Animation::ChannelClip>, std::less<>>;

		ClipFolder(std::shared_ptr<const ProjectFiles> files, std::string folder);

		bool IsReady() const { return clips != nullptr || reading.IsReady(); }

		const std::shared_ptr<const Clips>& Get();

		// Takes what was read since. True: Get gives other clips than before.
		bool Update();

		// Another clip than the file has (it is being edited); null: the file's again.
		void Put(const std::string& name, std::shared_ptr<const Swim::Animation::ChannelClip> clip);

		// What was wrong with files at the last reading. Their clips stay as they were, or are missing.
		const std::vector<std::string>& GetProblems() const { return problems; }

		void Stop() { reading.Stop(); } // Before the program ends.

	  private:

		struct File
		{
			std::int64_t Time = 0;
			std::uint64_t Size = 0;
			std::shared_ptr<const Swim::Animation::ChannelClip> Clip;

			bool IsSame(const File& other) const { return Time == other.Time && Size == other.Size; }
		};

		using Files = std::map<std::string, File, std::less<>>;

		struct Result
		{
			Files Read;
			std::vector<std::string> Problems;
			bool Changed = false;
		};

		static Result Read(const ProjectFiles& project, const std::string& folder, Files before);

		void Begin();

		void Take(Result result);

		void Join();

		std::shared_ptr<const ProjectFiles> project;
		std::string folder;
		Files files;
		Clips edited;
		std::shared_ptr<const Clips> clips;
		std::vector<std::string> problems;
		Swim::Jobs::BackgroundTask<Result> reading;
		std::chrono::steady_clock::time_point looked{};

	};

} // namespace Engine
