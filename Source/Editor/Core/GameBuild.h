#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace SwimEditor
{

	enum class OutputKind : std::uint8_t
	{
		Info,
		Warning,
		Error,
	};

	// A place in a source file that a line of output is about.
	struct SourcePlace
	{
		std::string File; // As the line has it.
		int Line = 0;
		int Column = 0;
	};

	// "C:\a b\Game.cpp(12,5): error C2065: ..." or "CMake Error at CMakeLists.txt:4 (...)". None
	// for a line that names no place.
	std::optional<SourcePlace> FindSourcePlace(std::string_view line);

	OutputKind ClassifyBuildLine(std::string_view line);

	// The Sdk folder of the engine's build: beside the program, or where it was built
	// ("" when neither has one).
	std::filesystem::path FindGameSdk(const std::filesystem::path& programFolder);

	// The files a project needs to have C++ of its own: a CMakeLists.txt and Source/<name>.cpp with
	// a behaviour. Files that exist are left as they are.
	bool WriteStarterCode(const std::filesystem::path& projectFolder, const std::string& name, std::string* error);

	// Tells the project's CMakeLists.txt where the engine is, for when it is configured by something
	// else than the editor (Visual Studio): <project>/.swim/Engine.cmake.
	void WriteEnginePlace(const std::filesystem::path& projectFolder, const std::filesystem::path& sdk);

	// Builds the C++ of a project with CMake on a thread of its own, so that the editor stays
	// usable meanwhile. The result is <project>/.swim/Binaries/<name>.dll; the module in use is
	// another file and does not notice. `program`: also <name>.exe, the game with the engine in it,
	// for an export.
	class GameBuild
	{

	  public:

		struct Line
		{
			OutputKind Kind = OutputKind::Info;
			std::string Text;
		};

		struct Result
		{
			bool Ok = false;
			bool Cancelled = false;
			int Errors = 0;
			int Warnings = 0;
			double Seconds = 0.0;
			std::string Problem; // What stopped it when that was not the code.
		};

		GameBuild() = default;

		~GameBuild(); // Cancels.

		GameBuild(const GameBuild&) = delete;

		GameBuild& operator=(const GameBuild&) = delete;

		// False while one is running.
		bool Start(const std::filesystem::path& projectFolder, const std::string& name, const std::filesystem::path& sdk, bool program = false);

		// Builds the project's baker instead (docs/Baking.md) and runs it with these words.
		bool StartBaker(const std::filesystem::path& projectFolder, const std::string& name, const std::filesystem::path& sdk, std::vector<std::string> words);

		void Cancel() { cancel.store(true, std::memory_order_release); }

		bool IsRunning() const { return running; }

		// "Compiling 3 of 5": what it is at now.
		std::string GetStep() const;

		std::vector<Line> TakeLines(); // What came since.

		std::optional<Result> TakeResult(); // Once, when it is done. Main thread.

	  private:

		bool StartThread(const std::filesystem::path& folder, const std::string& name, const std::filesystem::path& sdk, bool program);

		void Run(const std::filesystem::path& folder, const std::string& name, const std::filesystem::path& sdk, bool program, Result& out);

		void Add(OutputKind kind, std::string text);

		void SetStep(std::string text);

		std::optional<std::vector<std::string>> bake; // The baker's words.
		std::thread thread;
		std::atomic<bool> cancel = false;
		std::atomic<bool> done = false;
		bool running = false;
		mutable std::mutex mutex;
		std::vector<Line> lines;
		std::string step;
		Result result;

	};

} // namespace SwimEditor
