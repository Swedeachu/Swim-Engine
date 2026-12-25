#pragma once

#include "Engine/Systems/Project/Project.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace SwimEditor
{

	// What an export needs, all of it copied: the thread shares nothing with the editor.
	struct ExportSettings
	{
		Engine::Project Project;
		std::filesystem::path Folder;	// The game goes here; made when it is not there.
		std::filesystem::path Player;	// The program, with the game's C++ in it if it has any; it gets the game's name.
		std::filesystem::path GameShaders; // Where Shaders.txt and Shaders/ of the game are; empty: none.
		std::filesystem::path Shaders;	// The engine's compiled shaders (Shaders/Runtime).
		std::filesystem::path Fonts;	// The interface's fonts.
		std::filesystem::path EngineAssets; // The engine's Assets folder (Project::EngineAssets).
		std::filesystem::path Upscaling; // The folder Streamline beside the editor (Project::ExportUpscaling).
		// Types this editor knows, and whether each is a behaviour.
		std::map<std::string, bool, std::less<>> Types;
		std::map<std::string, std::vector<std::byte>> AddedAssets; // From plugins, by path in Assets.
		std::map<std::string, std::vector<std::byte>> AddedFiles;  // Beside the program.
		std::vector<std::string> Warnings;
	};

	struct ExportResult
	{
		bool Ok = false;
		bool Cancelled = false;
		std::string Problem; // And what to do about it.
		std::vector<std::string> Warnings;
		std::filesystem::path Program; // The game.
		std::size_t Scenes = 0;
		std::size_t Assets = 0;
		std::vector<std::string> Unused; // Files under Assets the game does not take along.
		std::uint64_t Bytes = 0;
		double Seconds = 0.0;
	};

	// Whether a path in Exported.json may be used: relative, and nowhere a ".." in it.
	bool IsPathInExport(std::string_view path);

	// Makes a folder with the finished game: the program under the game's name,
	// Game.swpk (the scenes and what they use, cooked), Engine.swpk (shaders) and the fonts.
	// It runs from anywhere and has no editor and no path of this computer in it.
	//
	// Exported.json in that folder says which files an export wrote, with their hashes. Only
	// those are ever replaced or deleted, and only while they are as they were written.
	class GameExport
	{

	  public:

		GameExport() = default;

		~GameExport(); // Cancels.

		GameExport(const GameExport&) = delete;

		GameExport& operator=(const GameExport&) = delete;

		bool Start(ExportSettings settings); // False while one is running.

		void Cancel() { cancel.store(true, std::memory_order_release); }

		bool IsRunning() const { return running; }

		float GetProgress() const { return progress.load(std::memory_order_relaxed); }

		std::string GetStep() const;

		std::optional<ExportResult> TakeResult(); // Once, when it is done. Main thread.

	  private:

		void Run(const ExportSettings& settings);

		void SetStep(std::string text, float value);

		std::thread thread;
		std::atomic<bool> cancel = false;
		std::atomic<bool> done = false;
		std::atomic<float> progress = 0.0f;
		bool running = false;
		mutable std::mutex mutex;
		std::string step;
		ExportResult result;

	};

} // namespace SwimEditor
