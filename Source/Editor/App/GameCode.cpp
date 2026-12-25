#include "Editor/App/Editor.h"

#include "Engine/Platform/AtomicFile.h"
#include "Engine/Systems/Project/DataAssets.h"
#include "Engine/Platform/PlatformSystem.h"
#include "Engine/Platform/Process.h"
#include "Engine/Systems/Scene/SceneSystem.h"
#include "Engine/Runtime/UiLibrary.h"
#include "Engine/SwimEngine.h"

#include <spdlog/spdlog.h>

#include <iomanip>
#include <iostream>
#include <sstream>

// The C++ of the open project: built in the background, taken over while the editor (or the
// game in it) runs, and shown in a code editor (docs/Editor.md, "Game code").
namespace SwimEditor
{

	using Swim::Platform::PathFromUtf8;
	using Swim::Platform::PathToUtf8;

	std::filesystem::path Editor::GetModuleFile(const std::string& name) const
	{
		return project->GetPrivateFolder() / "Binaries" / SwimHost::GetModuleFileName(name);
	}

	void Editor::RemoveModuleTypes()
	{
		if (module.empty())
		{
			return;
		}

		LeaveBuilders(); // They are the module's.
		engine.GetUiLibrary().Clear(); // So are fonts it made.
		gameCode.Withdraw();
		auto& behaviors = engine.GetSceneSystem()->GetBehaviorRegistry();

		for (const auto& type : types.GetTypes())
		{
			if (type->Module == module && type->Kind == Engine::TypeCategory::Behavior)
			{
				behaviors.Unregister(type->Name);
			}
		}

		content.GetData().Clear(); // Its objects are of these types.
		types.RemoveModule(module);
		module.clear();
	}

	bool Editor::UseModule(const std::string& name)
	{
		moduleError.clear();

		if (name.empty())
		{
			RemoveModuleTypes();
			modules.Forget();
			engine.SetGameShaders({});
			return true;
		}

		if (codeOff)
		{
			moduleError = "The code of this project is off: its folder is not trusted.";
			return false;
		}

		const auto file = GetModuleFile(name);
		std::error_code code;

		if (!std::filesystem::exists(file, code))
		{
			moduleError = "The game code has not been built yet.";
			return false;
		}

		// The one in use goes only when the new one has shown that it works.
		const std::string before = module;
		const auto old = modules.GetCurrent();

		if (modules.Load(file, name, project->GetPrivateFolder() / "Loaded", moduleError))
		{
			auto& behaviors = engine.GetSceneSystem()->GetBehaviorRegistry();
			RemoveModuleTypes();

			try
			{
				modules.Register(types, name);
				module = name;
				types.PublishBehaviors(behaviors);
				gameCode.Publish(types, *engine.GetSceneSystem(), *engine.GetCommandRegistry(), engine.GetLoadingScreen());
				session.Migrate(
					[this](Engine::ComponentRecord& component)
					{
						return Engine::UpgradeComponent(types, component);
					});
				engine.SetGameShaders(file.parent_path());
				return true;
			}
			catch (const std::exception& error)
			{
				moduleError = "SWIM_GAME(" + name + ") threw: " + std::string(error.what());
				RemoveModuleTypes();
				types.RemoveModule(name);
				modules.SetCurrent(old);

				if (!before.empty())
				{
					modules.Register(types, before);
					module = before;
					types.PublishBehaviors(behaviors);
					gameCode.Publish(types, *engine.GetSceneSystem(), *engine.GetCommandRegistry(), engine.GetLoadingScreen());
				}
			}
		}

		Say("The game code cannot be used. " + moduleError, LogLevel::Error);
		return false;
	}

	Engine::SceneDocument Editor::ReadLiveScene() const
	{
		const Engine::SceneDocument& played = GetPlayedDocument();
		Engine::SceneDocument live = played;

		for (const Engine::EntityRecord& record : played.GetEntities())
		{
			if (!live.IsEnabled(record.Id))
			{
				continue; // It is not in the running scene, and stays as it is.
			}

			if (!scene->IsValid(spawner->Find(record.Id)))
			{
				live.Find(record.Id)->Enabled = false; // The game destroyed it.
				continue;
			}

			for (Engine::ComponentRecord& component : live.Find(record.Id)->Components)
			{
				if (auto fields = spawner->ReadLive(record.Id, component.Type))
				{
					component.Fields = std::move(*fields);
				}
			}
		}

		return live;
	}

	bool Editor::TakeNewModule()
	{
		moduleWaits = false;

		// Read with the old code's fields, made again with the new code's: fields that are in both
		// keep what they are now.
		if (playing && !startPlaying && spawner)
		{
			liveDocument = ReadLiveScene();
		}

		const bool ok = UseModule(project->Module);

		if (!ok)
		{
			liveDocument.reset();
			return false; // What ran runs on.
		}

		if (liveDocument)
		{
			Engine::UpgradeDocument(types, *liveDocument);
		}

		Respawn();
		return true;
	}

	void Editor::Build(bool program)
	{
		if (!project || build.IsRunning())
		{
			buildQueued = project && buildLeft; // The one running is another project's, and ending.
			return;
		}

		if (project->Module.empty())
		{
			Say("This project has no C++ code. Project Settings can add it.", LogLevel::Warning);
			return;
		}

		if (codeOff)
		{
			Say("The code of this project is off. Build > Trust This Project switches it on.", LogLevel::Warning);
			return;
		}

		const auto sdk = FindGameSdk(engine.GetPlatformSystem().GetFileSystem().GetExecutableDirectory());
		std::cout << "[Build] " << project->Module << " ...\n";
		buildResult.reset();
		buildLines.clear();
		buildsProgram = program;
		buildsAssets = false;
		WriteEnginePlace(project->GetFolder(), sdk);
		build.Start(project->GetFolder(), project->Module, sdk, program);
	}

	bool Editor::HasBaker() const
	{
		std::error_code code;
		return project && !project->Module.empty() && std::filesystem::is_directory(project->GetFolder() / "Tools" / "Bake", code);
	}

	void Editor::MakeAssets(std::vector<std::string> words)
	{
		if (!project || build.IsRunning())
		{
			return;
		}

		if (!HasBaker())
		{
			Say("This project bakes no assets: it has no Tools/Bake (docs/Baking.md).", LogLevel::Warning);
			return;
		}

		if (codeOff)
		{
			Say("The code of this project is off. Build > Trust This Project switches it on.", LogLevel::Warning);
			return;
		}

		const auto sdk = FindGameSdk(engine.GetPlatformSystem().GetFileSystem().GetExecutableDirectory());
		std::cout << "[Build] Assets of " << project->Module << " ...\n";
		buildResult.reset();
		buildLines.clear();
		buildsProgram = false;
		buildsAssets = true;
		WriteEnginePlace(project->GetFolder(), sdk);
		build.StartBaker(project->GetFolder(), project->Module, sdk, std::move(words));
	}

	void Editor::UpdateBuild()
	{
		for (GameBuild::Line& line : build.TakeLines())
		{
			spdlog::default_logger()->log(line.Kind == OutputKind::Error ? spdlog::level::err
					: line.Kind == OutputKind::Warning					 ? spdlog::level::warn
																		 : spdlog::level::info,
				line.Text);
			buildLines.push_back(std::move(line));
		}

		auto result = build.TakeResult();

		if (!result)
		{
			return;
		}

		if (std::exchange(buildLeft, false))
		{
			if (std::exchange(buildQueued, false))
			{
				Build();
			}

			return;
		}

		std::ostringstream time;
		time << std::fixed << std::setprecision(1) << result->Seconds << " s";
		buildResult = *result;

		if (result->Cancelled)
		{
			Say("The build was cancelled.", LogLevel::Warning);
			return;
		}

		if (buildsAssets)
		{
			ScanAssets(); // What is shown follows its files by itself.

			// So do the scenes with the prefabs that were made: the open one, and the files of all.
			for (const std::string& scene : prefabs.RefreshScenes(project->GetScenesFolder()))
			{
				std::cout << "[Build] Scenes/" << scene << " follows its prefabs.\n";
			}

			RefreshInstances(session, prefabs);

			if (result->Ok)
			{
				Say("Made the assets of " + project->Module + " in " + time.str() + (result->Warnings > 0 ? "; what was changed by hand is kept." : "."));
			}
			else
			{
				settings.Layout.Show("Console");
				Say("The assets could not all be made" + (result->Problem.empty() ? std::string(". The console says why.") : ": " + result->Problem), LogLevel::Error);
			}

			return;
		}

		if (!result->Ok)
		{
			settings.Layout.Show("Console");
			Say("The build failed" +
					(!result->Problem.empty() ? ": " + result->Problem
							: result->Errors == 1 ? std::string(" with 1 error.")
												  : " with " + std::to_string(result->Errors) + " errors.") +
					(module.empty() ? "" : " The code from before is still in use."),
				LogLevel::Error);
			return;
		}

		plugins.GameBuilt();

		if (playing && !startPlaying && IsGameSceneActive())
		{
			// Its objects are the old code's, and only that can take them apart.
			moduleWaits = true;
			Say("Built " + project->Module + " in " + time.str() + ". The scene that runs is C++ itself: the new code is used once you press Stop.");
		}
		else if (TakeNewModule())
		{
			Say("Built and loaded " + project->Module + " in " + time.str() +
				(result->Warnings > 0 ? ", " + std::to_string(result->Warnings) + (result->Warnings == 1 ? " warning." : " warnings.") : std::string(".")));
		}
		else
		{
			buildResult->Ok = false;
			buildResult->Problem = moduleError;
		}
	}

	bool Editor::AddGameCode()
	{
		const std::string name = project->Module.empty() ? Engine::MakeCodeName(project->Name) : project->Module;
		std::string error;

		if (!WriteStarterCode(project->GetFolder(), name, &error))
		{
			Say("The files could not be written: " + error, LogLevel::Error);
			return false;
		}

		project->Module = name;

		if (!project->Save(&error))
		{
			Say("The project file could not be written: " + error, LogLevel::Error);
			return false;
		}

		ScanAssets();
		Build();
		return true;
	}

	void Editor::OpenSource(const SourcePlace& place)
	{
		std::filesystem::path file = PathFromUtf8(place.File);
		std::error_code code;

		if (file.is_relative())
		{
			const auto inBuild = project->GetPrivateFolder() / "Build" / file;
			file = std::filesystem::exists(project->GetFolder() / file, code) ? project->GetFolder() / file : inBuild;
		}

		if (!std::filesystem::exists(file, code))
		{
			Say(place.File + " does not exist.", LogLevel::Warning);
			return;
		}

		const std::string name = PathToUtf8(file.lexically_normal());
		const std::string line = std::to_string(std::max(place.Line, 1));
		std::vector<std::string> command;

		// The user's own command: words, quotes around those with spaces, {file} and {line}.
		if (!settings.CodeEditor.empty())
		{
			std::istringstream stream(settings.CodeEditor);

			for (std::string word; stream >> std::quoted(word, '"', '\0');)
			{
				for (const auto& [mark, value] : { std::pair<std::string, std::string>("{file}", name), { "{line}", line } })
				{
					for (std::size_t at = word.find(mark); at != std::string::npos; at = word.find(mark, at + value.size()))
					{
						word.replace(at, mark.size(), value);
					}
				}

				command.push_back(word);
			}
		}
		else
		{
			// Visual Studio Code, where it installs itself.
			const auto add = [&](const char* variable, const char* rest)
			{
				const std::string folder = Swim::Platform::ReadEnvironment(variable);

				if (command.empty() && !folder.empty() && std::filesystem::exists(PathFromUtf8(folder) / rest, code))
				{
					command = { PathToUtf8(PathFromUtf8(folder) / rest), "-g", name + ":" + line + (place.Column > 0 ? ":" + std::to_string(place.Column) : "") };
				}
			};
			add("LOCALAPPDATA", "Programs/Microsoft VS Code/Code.exe");
			add("ProgramFiles", "Microsoft VS Code/Code.exe");
		}

		std::cout << "[Editor] Showing " << name << ':' << line << '\n';

		if (scripted)
		{
			return; // Nobody is there to see it.
		}

		std::string error;

		if (!command.empty() ? !Swim::Platform::StartProcess(command, &error) : !Swim::Platform::OpenWithSystem(name, &error))
		{
			Say("The code editor could not be started" + (error.empty() ? std::string(".") : ": " + error) + " See Editor Settings.", LogLevel::Error);
		}
	}

} // namespace SwimEditor
