#include "Editor/App/Editor.h"
#include "Editor/App/EditorScene.h"
#include "Engine/Logging/Log.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Runtime/HighPerformanceGpu.h"
#include "Engine/Systems/Scene/SceneSystem.h"
#include "Engine/Systems/SceneFile/SceneFile.h"
#include "Engine/SwimEngine.h"

#include <exception>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

SWIM_REQUEST_HIGH_PERFORMANCE_GPU()

namespace
{

	using Swim::Platform::PathFromUtf8;

	class LoggingLifetime final
	{

	  public:

		LoggingLifetime() { Engine::Logging::Initialize(); }

		~LoggingLifetime() { Engine::Logging::Shutdown(); }

	};

	constexpr std::string_view Usage = "Swim Editor\n"
									   "  <project>                      open this project (its folder or .swimproject file)\n"
									   "  --trust-projects               code of any project may run, for tests: nobody is asked\n"
									   "  --script=<file>                drive the editor from a script (docs/Editor.md)\n"
									   "  --agent-connection=<file>      agent access on; address and token go to this file\n"
									   "  --scene-dump=<scene> --out=<f> a scene file as text, and nothing else\n"
									   "  --scene-build=<text> --out=<f> that text as a scene file\n"
									   "The engine's own options work as well:\n\n";

	// Scene files as text and back, for looking at them, comparing and merging.
	int ConvertScene(const std::string& input, const std::string& output, bool dump)
	{
		if (output.empty())
		{
			std::cerr << "[Editor] --out=<file> says where the result goes.\n";
			return -1;
		}

		std::string error;

		if (dump)
		{
			const auto document = Engine::LoadSceneFile(PathFromUtf8(input), &error);

			if (!document || !Swim::Platform::WriteFileAtomic(PathFromUtf8(output), Engine::DumpSceneText(*document), &error))
			{
				std::cerr << "[Editor] " << input << ": " << error << '\n';
				return -1;
			}

			return 0;
		}

		const auto text = Swim::Platform::ReadWholeTextFile(PathFromUtf8(input));
		const auto document = text ? Engine::ParseSceneText(*text, &error) : std::nullopt;

		if (!document || !Engine::SaveSceneFile(PathFromUtf8(output), *document, &error))
		{
			std::cerr << "[Editor] " << input << ": " << (text ? error : std::string("cannot be read")) << '\n';
			return -1;
		}

		return 0;
	}

} // namespace

int main(int argc, char** argv)
{
	LoggingLifetime loggingLifetime;

	try
	{
		SwimEditor::EditorOptions options;
		std::string dump;
		std::string build;
		std::string output;
		std::vector<char*> rest{ argv[0] };

		for (int i = 1; i < argc; ++i)
		{
			const std::string_view argument = argv[i];
			const auto take = [&](std::string_view name, auto& target)
			{
				if (!argument.starts_with(name))
				{
					return false;
				}

				target = std::string(argument.substr(name.size()));
				return true;
			};
			std::string script;

			std::string connection;

			if (take("--agent-connection=", connection))
			{
				options.AgentConnection = PathFromUtf8(connection);
			}
			else if (take("--script=", script))
			{
				options.Script = PathFromUtf8(script);
			}
			else if (argument == "--trust-projects")
			{
				options.TrustProjects = true;
			}
			else if (!argument.starts_with("-"))
			{
				options.Project = PathFromUtf8(argument);
			}
			else if (!take("--scene-dump=", dump) && !take("--scene-build=", build) && !take("--out=", output))
			{
				rest.push_back(argv[i]);
			}
		}

		if (!dump.empty() || !build.empty())
		{
			return ConvertScene(dump.empty() ? build : dump, output, !dump.empty());
		}

		auto parsed = Engine::SwimEngine::ParseStartingEngineArgs(static_cast<int>(rest.size()), rest.data());

		if (!parsed || parsed.Config.ShowHelp)
		{
			for (const std::string& error : parsed.Errors)
			{
				std::cerr << "[Editor] " << error << '\n';
			}

			std::cout << Usage << Engine::GetEngineConfigUsage();
			return parsed ? 0 : -1;
		}

		auto& config = parsed.Config;
		config.ApplicationName = "Swim Editor"; // Its own settings, apart from the games'.
		config.Window.Title = "Swim Editor";

		// Over the window while the shaders and the upscalers load; not where a script or an agent
		// drives the editor and nobody watches.
		if (!config.StartupFilmGiven && (!options.Script.empty() || !options.AgentConnection.empty()))
		{
			config.StartupFilm.clear();
		}

		config.StartupScene = "Editor";
		config.InitialState = Engine::EngineState::Stopped;
		// The interface and the overlay belong to the frame they are drawn for.
		config.PipelinedRendering = false;
		Engine::SwimEngine engine(std::move(config));
		SwimEditor::Editor editor(engine, std::move(options));
		engine.GetSceneSystem()->RegisterSceneType("Editor",
			[&editor](const std::string& name)
			{
				return std::static_pointer_cast<Engine::Scene>(std::make_shared<SwimEditor::EditorScene>(name, editor));
			});

		try
		{
			if (engine.Start() == 0)
			{
				return engine.Run();
			}
		}
		catch (...)
		{
			// While the editor is still there: its scene ends with the engine.
			editor.KeepWork();
			engine.Exit();
			throw;
		}
	}
	catch (const std::exception& error)
	{
		std::cerr << "[Editor] Unhandled exception: " << error.what() << '\n';
	}

	return -1;
}
