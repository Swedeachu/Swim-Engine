#include "Editor/Core/GameBuild.h"

#include "Editor/Core/BuildLock.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Platform/Process.h"
#include "Engine/Systems/Tooling/Json.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <functional>

namespace SwimEditor
{

	using Swim::Platform::PathFromUtf8;
	using Swim::Platform::PathToUtf8;
	using Swim::Platform::ReadEnvironment;
	using Swim::Tooling::Json;

	namespace
	{

		bool ReadNumber(std::string_view text, std::size_t& at, int& number)
		{
			const auto [end, code] = std::from_chars(text.data() + at, text.data() + text.size(), number);

			if (code != std::errc() || number < 0)
			{
				return false;
			}

			at = static_cast<std::size_t>(end - text.data());
			return true;
		}

		bool LooksLikeFile(std::string_view text)
		{
			const std::size_t dot = text.rfind('.');
			return !text.empty() && text.size() < 1000 && dot != std::string_view::npos && dot + 1 < text.size() && text.size() - dot <= 10 &&
				text.find_first_of("<>|\"*?") == std::string_view::npos;
		}

#ifdef _WIN32

		// Where Visual Studio's environment script is: by the compiler the engine was built with,
		// else whatever Visual Studio has C++ tools.
		std::filesystem::path FindCompilerScript(const std::string& compiler)
		{
			std::error_code code;

			for (auto folder = PathFromUtf8(compiler).parent_path(); folder.has_relative_path(); folder = folder.parent_path())
			{
				const auto script = folder / "Auxiliary/Build/vcvars64.bat";

				if (std::filesystem::exists(script, code))
				{
					return script;
				}
			}

			const auto finder = PathFromUtf8(ReadEnvironment("ProgramFiles(x86)")) / "Microsoft Visual Studio/Installer/vswhere.exe";

			if (!std::filesystem::exists(finder, code))
			{
				return {};
			}

			const std::string arguments[] = { PathToUtf8(finder), "-latest", "-products", "*", "-requires",
				"Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath", "-utf8" };
			std::string found = Swim::Platform::RunProcess(arguments).Output;
			found.erase(std::find_if(found.begin(), found.end(),
							[](char c)
							{
								return c == '\r' || c == '\n';
							}),
				found.end());
			const auto script = PathFromUtf8(found) / "VC/Auxiliary/Build/vcvars64.bat";
			return !found.empty() && std::filesystem::exists(script, code) ? script : std::filesystem::path();
		}

		// What the script sets, read once: it takes seconds.
		const std::vector<std::pair<std::string, std::string>>& GetCompilerEnvironment(const std::string& compiler, const std::filesystem::path& scratch,
			const std::atomic<bool>& cancel)
		{
			static std::mutex guard;
			static std::string known;
			static std::vector<std::pair<std::string, std::string>> environment;
			const std::lock_guard lock(guard);

			if (!environment.empty() && known == compiler)
			{
				return environment;
			}

			environment.clear();
			known = compiler;
			const auto script = FindCompilerScript(compiler);

			if (script.empty())
			{
				return environment;
			}

			const auto file = scratch / "Environment.bat";

			if (!Swim::Platform::WriteFileAtomic(file, "@chcp 65001 >nul\r\n@set VSCMD_SKIP_SENDTELEMETRY=1\r\n@call \"" + PathToUtf8(script) + "\" >nul 2>nul\r\n@set\r\n"))
			{
				return environment;
			}

			const std::string arguments[] = { "cmd.exe", "/d", "/c", PathToUtf8(file.lexically_normal().make_preferred()) };
			Swim::Platform::ProcessOptions options;
			options.Cancel = &cancel; // It takes seconds, on a busy computer many.
			options.OnLine = [&](std::string_view line)
			{
				if (const std::size_t equals = line.find('='); equals != std::string_view::npos && equals > 0)
				{
					environment.emplace_back(line.substr(0, equals), line.substr(equals + 1));
				}
			};
			const auto run = Swim::Platform::RunProcess(arguments, options);
			const bool usable = !run.Cancelled && std::any_of(environment.begin(), environment.end(),
				[](const auto& entry)
				{
					return entry.first == "INCLUDE";
				});

			if (!usable)
			{
				environment.clear();
			}

			return environment;
		}

#endif

		// Whether a build tree was made for this Sdk.
		bool IsConfigured(const std::filesystem::path& build, const std::filesystem::path& sdk)
		{
			std::error_code code;

			if (!std::filesystem::exists(build / "build.ninja", code))
			{
				return false;
			}

			// CMake ends its lines the way the system does.
			const auto cache = Swim::Platform::ReadWholeTextFile(build / "CMakeCache.txt");
			const std::string entry = "SwimEngine_DIR:UNINITIALIZED=" + PathToUtf8(sdk);
			const std::size_t at = cache ? cache->find(entry) : std::string::npos;
			return at != std::string::npos && at + entry.size() < cache->size() && std::string_view("\r\n").find((*cache)[at + entry.size()]) != std::string_view::npos;
		}

		// Ninja builds what is newer than its result. A file that was copied over another keeps its
		// old time (a backup, an unpacked archive), and would be passed over in silence: then
		// everything is built again.
		void NoticeOlderSources(const std::filesystem::path& folder, const std::filesystem::path& build)
		{
			std::error_code code;
			std::string now;

			for (auto it = std::filesystem::recursive_directory_iterator(folder / "Source", code); !code && it != std::filesystem::recursive_directory_iterator(); it.increment(code))
			{
				std::error_code ignored;

				if (it->is_regular_file(ignored))
				{
					now += PathToUtf8(it->path()) + "|" + std::to_string(it->file_size(ignored)) + "|" +
						std::to_string(it->last_write_time(ignored).time_since_epoch().count()) + "\n";
				}
			}

			const auto list = build / "Sources.txt";
			const auto before = Swim::Platform::ReadWholeTextFile(list);

			if (before && *before == now)
			{
				return;
			}

			const auto listed = std::filesystem::last_write_time(list, code);
			bool older = false;

			for (std::size_t at = 0; before && !code && at < now.size() && !older;)
			{
				const std::size_t end = now.find('\n', at);
				const std::string line = now.substr(at, end - at);
				at = end + 1;

				if (before->find(line + "\n") == std::string::npos)
				{
					std::error_code ignored;
					older = std::filesystem::last_write_time(PathFromUtf8(line.substr(0, line.find('|'))), ignored) <= listed;
				}
			}

			if (older)
			{
				std::filesystem::remove(build / ".ninja_deps", code);
				std::filesystem::remove(build / ".ninja_log", code);
			}

			Swim::Platform::WriteFileAtomic(list, now);
		}

	} // namespace

	std::optional<SourcePlace> FindSourcePlace(std::string_view line)
	{
		SourcePlace place;

		// file(12), file(12,5): and what follows is ": ".
		for (std::size_t open = line.find('('); open != std::string_view::npos; open = line.find('(', open + 1))
		{
			std::size_t at = open + 1;
			int number = 0;
			int column = 0;

			if (!ReadNumber(line, at, number) || (at < line.size() && line[at] == ',' && !ReadNumber(line, ++at, column)))
			{
				continue;
			}

			if (at < line.size() && line[at] == ')' && line.substr(at + 1, 8).find(':') != std::string_view::npos)
			{
				std::string_view file = line.substr(0, open);
				file.remove_prefix(std::min(file.find_first_not_of(" \t"), file.size()));

				if (LooksLikeFile(file))
				{
					return SourcePlace{ std::string(file), number, column };
				}
			}
		}

		// CMake Error at file:12 (command):
		if (const std::size_t from = line.find(" at "); line.starts_with("CMake ") && from != std::string_view::npos)
		{
			const std::string_view rest = line.substr(from + 4);

			for (std::size_t colon = rest.find(':'); colon != std::string_view::npos; colon = rest.find(':', colon + 1))
			{
				std::size_t at = colon + 1;
				int number = 0;

				if (ReadNumber(rest, at, number) && LooksLikeFile(rest.substr(0, colon)))
				{
					return SourcePlace{ std::string(rest.substr(0, colon)), number, 0 };
				}
			}
		}

		return std::nullopt;
	}

	OutputKind ClassifyBuildLine(std::string_view line)
	{
		const auto has = [&](std::string_view word)
		{
			return line.find(word) != std::string_view::npos;
		};

		if (has(": error ") || has(": fatal error ") || line.starts_with("CMake Error") || line.starts_with("ninja: error") || has(" error LNK"))
		{
			return OutputKind::Error;
		}

		return has(": warning ") || line.starts_with("CMake Warning") ? OutputKind::Warning : OutputKind::Info;
	}

	std::filesystem::path FindGameSdk(const std::filesystem::path& programFolder)
	{
		std::vector<std::filesystem::path> places{ programFolder / "Sdk" };
#ifdef SWIM_EDITOR_SDK
		places.push_back(PathFromUtf8(SWIM_EDITOR_SDK));
#endif

		for (const auto& place : places)
		{
			std::error_code code;

			if (std::filesystem::exists(place / "SwimEngineConfig.cmake", code))
			{
				return place;
			}
		}

		return {};
	}

	bool WriteStarterCode(const std::filesystem::path& projectFolder, const std::string& name, std::string* error)
	{
		std::string lists = R"(cmake_minimum_required(VERSION 3.25)
project(@ LANGUAGES CXX)

include("${CMAKE_CURRENT_SOURCE_DIR}/.swim/Engine.cmake" OPTIONAL) # Written by the editor: where the engine is.
find_package(SwimEngine REQUIRED HINTS "$ENV{SWIM_ENGINE_SDK}")

file(GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS Source/*.cpp Source/*.h)
swim_add_game(@ SOURCES ${GAME_SOURCES})
)";
		std::string presets = R"({
	"version": 6,
	"configurePresets": [
		{
			"name": "visual-studio",
			"displayName": "Visual Studio 2022",
			"generator": "Visual Studio 17 2022",
			"architecture": "x64",
			"binaryDir": "${sourceDir}/.swim/VisualStudio"
		},
		{
			"name": "ninja",
			"displayName": "Ninja",
			"generator": "Ninja",
			"binaryDir": "${sourceDir}/.swim/Ninja"
		}
	],
	"buildPresets": [
		{ "name": "visual-studio", "configurePreset": "visual-studio", "configuration": "Release" },
		{ "name": "ninja", "configurePreset": "ninja" }
	]
}
)";
		std::string code = R"(#include "Engine/Components/Transform.h"
#include "Engine/Systems/Project/GameModule.h"

#include <cmath>

// A behaviour: put it on an entity with Add Component, press Play, and change its fields in the
// inspector. Build (Ctrl+B) takes over what you change here, also while the game runs.
class Hover : public Engine::Behavior
{

  public:

	using Behavior::Behavior;

	float Height = 0.5f; // Metres up and down.
	float Seconds = 2.0f;

	int Init() override
	{
		if (const Engine::Transform* transform = GetTransform())
		{
			start = transform->GetPosition();
		}

		return 0;
	}

	void Update(double dt) override
	{
		time += dt;

		if (Engine::Transform* transform = GetTransform())
		{
			const double turn = time / Seconds * 6.283185307;
			transform->SetPosition(start + glm::vec3(0.0f, Height * static_cast<float>(std::sin(turn)), 0.0f));
		}
	}

  private:

	glm::vec3 start{ 0.0f };
	double time = 0.0;

};

// Every type the editor and scene files should know.
SWIM_GAME(@)
{
	types.Behavior<Hover>("Hover", { .Category = "Game", .Tooltip = "Floats up and down." })
		.Field("Height", &Hover::Height, { .Tooltip = "Metres to each side.", .Min = 0 })
		.Field("Seconds", &Hover::Seconds, { .Tooltip = "Up and down once.", .Min = 0.05 });
}
)";

		for (std::string* text : { &lists, &code })
		{
			for (std::size_t at = text->find('@'); at != std::string::npos; at = text->find('@', at + name.size()))
			{
				text->replace(at, 1, name);
			}
		}

		const std::pair<std::filesystem::path, const std::string*> files[] = { { projectFolder / "CMakeLists.txt", &lists }, { projectFolder / "CMakePresets.json", &presets },
			{ projectFolder / "Source" / (name + ".cpp"), &code } };

		for (const auto& [file, text] : files)
		{
			std::error_code ignored;

			if (!std::filesystem::exists(file, ignored) && !Swim::Platform::WriteFileAtomic(file, *text, error))
			{
				return false;
			}
		}

		return true;
	}

	void WriteEnginePlace(const std::filesystem::path& projectFolder, const std::filesystem::path& sdk)
	{
		const auto file = projectFolder / ".swim" / "Engine.cmake";
		const std::string text = "if(NOT SwimEngine_DIR)\n\tset(SwimEngine_DIR \"" + PathToUtf8(sdk) + "\")\nendif()\n";
		std::error_code ignored;

		if (sdk.empty() || !std::filesystem::exists(projectFolder / "CMakeLists.txt", ignored) || Swim::Platform::ReadWholeTextFile(file) == text)
		{
			return;
		}

		std::filesystem::create_directories(file.parent_path(), ignored);
		Swim::Platform::WriteFileAtomic(file, text);
	}

	GameBuild::~GameBuild()
	{
		Cancel();

		if (thread.joinable())
		{
			thread.join();
		}
	}

	bool GameBuild::Start(const std::filesystem::path& folder, const std::string& name, const std::filesystem::path& sdk, bool program)
	{
		if (running)
		{
			return false;
		}

		bake.reset();
		return StartThread(folder, name, sdk, program);
	}

	bool GameBuild::StartBaker(
		const std::filesystem::path& folder, const std::string& name, const std::filesystem::path& sdk, std::vector<std::string> words)
	{
		if (running)
		{
			return false;
		}

		bake = std::move(words);
		return StartThread(folder, name, sdk, false);
	}

	bool GameBuild::StartThread(const std::filesystem::path& projectFolder, const std::string& name, const std::filesystem::path& sdk, bool program)
	{
		if (running)
		{
			return false;
		}

		cancel = false;
		done = false;
		running = true;
		result = {};
		SetStep("Starting");
		thread = std::thread(
			[this, projectFolder, name, sdk, program]
			{
				const auto start = std::chrono::steady_clock::now();
				Result made;

				try
				{
					Run(projectFolder, name, sdk, program, made);
				}
				catch (const std::exception& error)
				{
					made.Problem = error.what();
				}

				made.Cancelled = cancel.load(std::memory_order_acquire);
				made.Ok = made.Ok && !made.Cancelled;
				made.Seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
				result = std::move(made);
				done.store(true, std::memory_order_release);
			});
		return true;
	}

	void GameBuild::Run(const std::filesystem::path& folder, const std::string& name, const std::filesystem::path& sdk, bool program, Result& out)
	{
		std::error_code code;

		if (!std::filesystem::exists(folder / "CMakeLists.txt", code))
		{
			out.Problem = "The project has no CMakeLists.txt. Project Settings can write one.";
			return;
		}

		const auto description = Swim::Platform::ReadWholeTextFile(sdk / "SwimSdk.json");
		const auto tools = description ? Json::TryParse(*description) : std::nullopt;

		if (!tools)
		{
			out.Problem = "The engine's Sdk folder was not found. Build the target SwimEditor of the engine once: that writes it.";
			return;
		}

		// Several programs that build the same engine may take turns: they agree on a folder
		// (SWIM_BUILD_LOCK), and whoever could make it has the turn. Without the variable there is
		// no lock.
		const auto lockFolder = PathFromUtf8(ReadEnvironment("SWIM_BUILD_LOCK"));
		BuildLock lock(lockFolder);

		if (!lockFolder.empty() && std::filesystem::is_directory(lockFolder.parent_path(), code) &&
			!lock.Take(cancel,
				[this](const std::string& why)
				{
					SetStep(why);
				}))
		{
			return;
		}

		const auto build = folder / ".swim" / "Build";
		std::filesystem::create_directories(build, code);

		if (code)
		{
			out.Problem = "The folder " + PathToUtf8(build) + " cannot be written: " + code.message();
			return;
		}

		Swim::Platform::ProcessOptions options;
		options.Cancel = &cancel;
#ifdef _WIN32
		SetStep("Looking for the compiler");
		options.Environment = GetCompilerEnvironment((*tools)["Compiler"].AsString(), build, cancel);

		if (cancel.load(std::memory_order_acquire))
		{
			return;
		}

		if (options.Environment.empty())
		{
			out.Problem = "No C++ compiler was found. Install Visual Studio 2022 with \"Desktop development with C++\".";
			return;
		}

		options.Environment.emplace_back("VSLANG", "1033"); // Lines as they are looked for here.
#endif
		const auto tool = [&](const char* key, const char* otherwise)
		{
			const std::string known = (*tools)[key].AsString();
			return std::filesystem::exists(PathFromUtf8(known), code) ? known : std::string(otherwise);
		};
		const std::string cmake = tool("CMake", "cmake");
		bool skip = false;
		const std::u8string ownFolder = (folder.lexically_normal() / "").make_preferred().u8string();
		const std::string own(ownFolder.begin(), ownFolder.end());
		options.OnLine = [&](std::string_view line)
		{
			// "[3/5] Building ..." is progress; the command of a step that failed is pages long.
			if (line.starts_with("FAILED: "))
			{
				skip = true;
				return;
			}

			if (std::exchange(skip, false) || line.empty() || line.starts_with("ninja: build stopped"))
			{
				return;
			}

			if (line.starts_with('['))
			{
				const std::size_t slash = line.find('/');
				const std::size_t close = line.find(']');

				if (slash < close && close != std::string_view::npos)
				{
					SetStep("Building " + std::string(line.substr(1, slash - 1)) + " of " + std::string(line.substr(slash + 1, close - slash - 1)));
					return;
				}
			}

			if (line.starts_with("-- "))
			{
				return;
			}

			const OutputKind kind = ClassifyBuildLine(line);
			out.Errors += kind == OutputKind::Error ? 1 : 0;
			out.Warnings += kind == OutputKind::Warning ? 1 : 0;
			std::string text(line);

			// The project's own files by their place in it: shorter to read.
			for (std::size_t at = text.find(own); at != std::string::npos; at = text.find(own, at))
			{
				text.erase(at, own.size());
			}

			Add(kind, std::move(text));
		};

		if (!IsConfigured(build, sdk))
		{
			SetStep("Setting up");
			const std::string configure[] = { cmake, "--fresh", "-G", "Ninja", "-S", PathToUtf8(folder), "-B", PathToUtf8(build),
				"-DCMAKE_BUILD_TYPE=" + (*tools)["Configuration"].AsString(), "-DCMAKE_MAKE_PROGRAM=" + tool("Ninja", "ninja"),
				"-DCMAKE_CXX_COMPILER=" + tool("Compiler", "cl"), "-DSwimEngine_DIR=" + PathToUtf8(sdk) };
			const auto run = Swim::Platform::RunProcess(configure, options);

			if (!run.Started)
			{
				out.Problem = "CMake could not be started (" + cmake + "): " + run.Error;
				return;
			}

			if (run.ExitCode != 0)
			{
				// Half a build tree would be taken for a whole one.
				std::filesystem::remove(build / "build.ninja", code);
				return;
			}
		}

		SetStep("Building");
		NoticeOlderSources(folder, build);
		std::vector<std::string> compile{ cmake, "--build", PathToUtf8(build), "--target", bake ? name + "Baker" : name };

		if (program)
		{
			compile.push_back(name + "Program");
		}

		const auto run = Swim::Platform::RunProcess(compile, options);
		out.Ok = run.Started && run.ExitCode == 0;

		if (!out.Ok && out.Errors == 0 && !cancel.load(std::memory_order_acquire))
		{
			out.Problem = run.Started ? "The build ended with code " + std::to_string(run.ExitCode) + "." : run.Error;
		}

		if (!out.Ok || !bake || cancel.load(std::memory_order_acquire))
		{
			return;
		}

#ifdef _WIN32
		const auto baker = folder / ".swim" / "Binaries" / PathFromUtf8(name + "Baker.exe");
#else
		const auto baker = folder / ".swim" / "Binaries" / PathFromUtf8(name + "Baker");
#endif
		SetStep("Making assets");
		std::vector<std::string> command{ PathToUtf8(baker) };
		command.insert(command.end(), bake->begin(), bake->end());
		options.OnLine = [this, &out](std::string_view line)
		{
			const OutputKind kind = line.starts_with("FAILED") ? OutputKind::Error : line.starts_with("kept") ? OutputKind::Warning : OutputKind::Info;
			out.Errors += kind == OutputKind::Error ? 1 : 0;
			out.Warnings += kind == OutputKind::Warning ? 1 : 0;
			Add(kind, std::string(line));
		};
		const auto baked = Swim::Platform::RunProcess(command, options);
		out.Ok = baked.Started && baked.ExitCode == 0;

		if (!out.Ok && out.Errors == 0 && !cancel.load(std::memory_order_acquire))
		{
			out.Problem = baked.Started ? "The baker ended with code " + std::to_string(baked.ExitCode) + "." : baked.Error;
		}
	}

	void GameBuild::Add(OutputKind kind, std::string text)
	{
		const std::lock_guard lock(mutex);
		lines.push_back({ kind, std::move(text) });
	}

	void GameBuild::SetStep(std::string text)
	{
		const std::lock_guard lock(mutex);
		step = std::move(text);
	}

	std::string GameBuild::GetStep() const
	{
		const std::lock_guard lock(mutex);
		return step;
	}

	std::vector<GameBuild::Line> GameBuild::TakeLines()
	{
		const std::lock_guard lock(mutex);
		return std::exchange(lines, {});
	}

	std::optional<GameBuild::Result> GameBuild::TakeResult()
	{
		if (!running || !done.load(std::memory_order_acquire))
		{
			return std::nullopt;
		}

		thread.join();
		running = false;
		return std::move(result);
	}

} // namespace SwimEditor
