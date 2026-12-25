#include "Player/PlayerScene.h"

#include "Engine/Logging/Log.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Platform/DevelopmentPaths.h"
#include "Engine/Platform/PlatformSystem.h"
#include "Engine/Runtime/HighPerformanceGpu.h"
#include "Engine/Runtime/Volumes.h"
#include "Engine/Systems/Project/GameCode.h"
#include "Engine/Systems/Project/Project.h"
#include "Engine/Systems/Scene/SceneSystem.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/Tooling/Json.h"
#include "Engine/Runtime/UiLibrary.h"
#include "Engine/SwimEngine.h"
#include "Host/ModuleHost.h"
#include "SwimEngineId.h"

#if defined(_WIN32)
#include <windows.h>
#endif

#include <iostream>
#include <string_view>
#include <vector>

// The program an exported game is: it runs what lies beside it, Game.swpk (scenes and assets,
// Editor/Core/GameExport.h), with the game's C++ linked in. It has no editor code in it.
//
// While a game is being made, "--project <folder>" runs it out of the project's folder without an
// export; the engine's own files are then named with --assets and SWIM_SHADER_DIR.
SWIM_REQUEST_HIGH_PERFORMANCE_GPU()

namespace Swim::Platform
{

	std::string_view GetDevelopmentAssetRoot()
	{
		return {}; // No path of the machine it was built on.
	}

} // namespace Swim::Platform

namespace
{

	class LoggingLifetime final
	{

	  public:

		LoggingLifetime() { Engine::Logging::Initialize(); }

		~LoggingLifetime() { Engine::Logging::Shutdown(); }

	};

	std::filesystem::path GetProgramFolder(const char* argument)
	{
#if defined(_WIN32)
		std::wstring path(32768, L'\0');
		path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
		(void)argument;
		return std::filesystem::path(path).parent_path();
#else
		std::error_code error;
		const auto self = std::filesystem::read_symlink("/proc/self/exe", error);
		return error ? std::filesystem::absolute(argument, error).parent_path() : self.parent_path();
#endif
	}

	// What an export writes into Game.json.
	Swim::Tooling::Json DescribeProject(const Engine::Project& project, const Engine::ProjectFiles& files)
	{
		using Swim::Tooling::Json;
		Json out = Json::MakeObject();
		out["Name"] = project.Name;
		out["Company"] = project.Company;
		out["Module"] = project.Module;
		out["StartupScene"] = project.StartupScene;
		out["StartupFilm"] = project.StartupFilm;
		out["OlderSettings"] = Json::MakeObject();
		out["OlderSettings"]["Folder"] = project.OlderSettingsFolder;
		out["OlderSettings"]["Variables"] = Json::MakeArray();

		for (const std::string& prefix : project.OlderSettingsVariables)
		{
			out["OlderSettings"]["Variables"].Push(prefix);
		}

		out["Scenes"] = Json::MakeArray();

		for (const std::string& path : files.List("Scenes", Engine::SceneExtension))
		{
			Json scene = Json::MakeObject();
			scene["Path"] = path;
			scene["Focus"] = Json::MakeArray();

			for (int i = 0; i < 3; ++i)
			{
				scene["Focus"].Push(0.0f); // Where a streamed scene begins, until its camera is there.
			}

			out["Scenes"].Push(std::move(scene));
		}

		return out;
	}

	// Somebody started a game with a double click: a line in a log would be no answer.
	int Fail(const std::string& name, const std::string& message, bool quiet)
	{
		std::cerr << "[Player] " << message << '\n';
#if defined(_WIN32)
		if (!quiet)
		{
			const auto wide = [](const std::string& text)
			{
				return std::filesystem::path(std::u8string(text.begin(), text.end())).wstring();
			};
			MessageBoxW(nullptr, wide(message).c_str(), wide(name).c_str(), MB_OK | MB_ICONERROR);
		}
#else
		(void)name;
		(void)quiet;
#endif
		return -1;
	}

} // namespace

int main(int argc, char** argv)
{
	LoggingLifetime loggingLifetime;
	const auto folder = GetProgramFolder(argv[0]);
	std::string name = "Game";
	bool quiet = false;

	try
	{
		std::vector<char*> arguments(argv, argv + argc);
		std::filesystem::path projectFolder;

		for (std::size_t i = 1; i + 1 < arguments.size(); ++i)
		{
			if (std::string_view(arguments[i]) == "--project")
			{
				projectFolder = std::filesystem::absolute(Swim::Platform::PathFromUtf8(arguments[i + 1]));
				arguments.erase(arguments.begin() + static_cast<std::ptrdiff_t>(i), arguments.begin() + static_cast<std::ptrdiff_t>(i) + 2);
				break;
			}
		}

		auto parsed = Engine::SwimEngine::ParseStartingEngineArgs(static_cast<int>(arguments.size()), arguments.data());

		for (const std::string& error : parsed.Errors)
		{
			std::cerr << "[Player] " << error << '\n';
		}

		if (!parsed || parsed.Config.ShowHelp)
		{
			std::cout << Engine::GetEngineConfigUsage();
			return parsed ? 0 : -1;
		}

		auto& config = parsed.Config;
		quiet = config.Present == Engine::PresentMode::Headless || !config.Render || config.MaxFrames > 0;
		std::string error;
		SwimPlayer::Game game;
		std::shared_ptr<const Swim::IO::PackReader> pack;
		Swim::Tooling::Json json;

		if (projectFolder.empty())
		{
			pack = Swim::IO::PackReader::FromFile(folder / "Game.swpk", &error);
			const auto description = pack ? pack->Read("Game.json") : std::nullopt;

			if (!description)
			{
				return Fail(name, "Game.swpk is missing or damaged. It belongs beside this program; install the game again.", quiet);
			}

			json = Swim::Tooling::Json::Parse(std::string(reinterpret_cast<const char*>(description->data()), description->size()));
			game.Files = Engine::ProjectFiles::FromPack(pack);
		}
		else
		{
			const auto project = Engine::Project::Load(projectFolder, &error);

			if (!project)
			{
				return Fail(name, error, quiet);
			}

			projectFolder = project->GetFolder();
			game.Files = Engine::ProjectFiles::FromFolder(projectFolder);
			json = DescribeProject(*project, *game.Files);
		}

		name = json["Name"].AsString();
		const std::string company = json["Company"].AsString();
		const std::string module = json["Module"].AsString();
		Engine::RegisterEngineTypes(game.Types);

		if (!module.empty())
		{
			// Its C++ is in this program, which an export links for it.
			error = SwimHost::CheckModule(Engine::SwimLinkedGame(), module, SWIM_ENGINE_ID);

			if (!error.empty())
			{
				return Fail(name, "The game cannot start. " + error, quiet);
			}

			game.Types.SetModule(module);
			Engine::SwimLinkedGameRegister(&game.Types);
			game.Types.SetModule("");
		}

		config.ApplicationName = name;
		config.OrganizationName = company.empty() ? name : company;
		config.OlderSettingsFolder = json["OlderSettings"]["Folder"].AsString();

		for (const auto& prefix : json["OlderSettings"]["Variables"].GetArray())
		{
			config.OlderSettingsVariables.push_back(prefix.AsString());
		}

		config.Window.Title = name;

		// Not where --intro names another film, or none; "--intro=on" is the project's.
		if (!config.StartupFilmGiven || config.StartupFilm == Engine::EngineConfig{}.StartupFilm)
		{
			config.StartupFilm = json["StartupFilm"].AsString();
			std::error_code ignored;

			if (const auto own = projectFolder / "Assets" / Swim::Platform::PathFromUtf8(config.StartupFilm);
				!projectFolder.empty() && std::filesystem::is_regular_file(own, ignored))
			{
				config.StartupFilm = Swim::Platform::PathToUtf8(own);
			}
		}

		config.StartupFilmVolume = Engine::MasterVolumeName;

		if (pack || config.AssetRoot.empty())
		{
			config.AssetRoot = Swim::Platform::PathToUtf8(folder / "Assets");
		}

		config.InitialState = Engine::EngineState::Playing;

		if (config.StartupScene.empty())
		{
			config.StartupScene = json["StartupScene"].AsString();
		}

		const bool ownFolder = config.UserDataRoot.empty();
		Engine::SwimEngine engine(std::move(config));

		if (pack)
		{
			game.Content.SetPack(pack);
		}
		else
		{
			game.Content.SetRoot(projectFolder / "Assets", projectFolder / ".swim" / "Cooked");
			engine.SetGameShaders(folder);
		}

		engine.GetSceneSystem()->SetProject(game.Content.GetFiles(), &game.Types, &game.Content);
		engine.GetUiLibrary().SetProject(game.Content.GetFiles(), &game.Types, &game.Content);
		game.Types.PublishBehaviors(engine.GetSceneSystem()->GetBehaviorRegistry());
		Engine::GameCode code; // After the engine: it goes first.
		engine.SetGameCommands(
			[&](Swim::Commands::CommandRegistry& commands)
			{
				code.Publish(game.Types, *engine.GetSceneSystem(), commands, nullptr);
			});
		engine.SetGameEnd(
			[&code]
			{
				code.Withdraw();
			});

		for (const auto& scene : json["Scenes"].GetArray())
		{
			const auto& focus = scene["Focus"].GetArray();
			const glm::vec3 start(static_cast<float>(focus[0].AsNumber()), static_cast<float>(focus[1].AsNumber()), static_cast<float>(focus[2].AsNumber()));
			engine.GetSceneSystem()->RegisterSceneType(scene["Path"].AsString(),
				[&game, start](const std::string& path)
				{
					return std::static_pointer_cast<Engine::Scene>(std::make_shared<SwimPlayer::PlayerScene>(path, game, start));
				});
		}

		if (engine.Start() != 0)
		{
			return Fail(name, "The game could not start on this computer. A graphics card and driver with Vulkan 1.3 or Direct3D 12 are needed; "
							  "the newest driver may help. The log has the details.", quiet);
		}

		if (ownFolder)
		{
			// Beside the game's settings, not in the folder the game was put in.
			Engine::Logging::SetDirectory(engine.GetPlatformSystem().GetFileSystem().GetUserDataRoot() / "Logs");
		}

		return engine.Run();
	}
	catch (const std::exception& error)
	{
		return Fail(name, "The game stopped: " + std::string(error.what()), quiet);
	}
}
