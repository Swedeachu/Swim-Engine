#include "Engine/Logging/Log.h"
#include "Engine/Runtime/HighPerformanceGpu.h"
#include "Engine/Systems/Scene/SceneSystem.h"
#include "Engine/SwimEngine.h"
#include "Game/Game.h"

#include <exception>
#include <iostream>

SWIM_REQUEST_HIGH_PERFORMANCE_GPU()

namespace
{

	class LoggingLifetime final
	{

	  public:

		LoggingLifetime() { Engine::Logging::Initialize(); }

		~LoggingLifetime() { Engine::Logging::Shutdown(); }

	};

} // namespace

int main(int argc, char** argv)
{
	LoggingLifetime loggingLifetime;

	try
	{
		auto parsedConfig = Engine::SwimEngine::ParseStartingEngineArgs(argc, argv);

		if (!parsedConfig)
		{
			for (const std::string& error : parsedConfig.Errors)
			{
				std::cerr << "[Engine] " << error << '\n';
			}

			std::cerr << Engine::GetEngineConfigUsage();
			return -1;
		}

		if (parsedConfig.Config.ShowHelp)
		{
			std::cout << Engine::GetEngineConfigUsage();
			return 0;
		}

		parsedConfig.Config.StartupFilmVolume = "demo_volume"; // What the menus set (Game/DemoMenu).
		Engine::SwimEngine engine(std::move(parsedConfig.Config));
		Game::Register(*engine.GetSceneSystem());
		engine.SetGameCommands([](Swim::Commands::CommandRegistry& commands) { Game::RegisterCommands(commands); });

		// However this block is left: a game may still be loading on helper threads.
		struct GameLifetime
		{
			~GameLifetime() { Game::Shutdown(); }
		} gameLifetime;

		if (engine.Start() == 0)
		{
			return engine.Run();
		}
	}
	catch (const std::exception& error)
	{
		std::cerr << "[Engine] Unhandled startup/runtime exception: " << error.what() << '\n';
		return -1;
	}
	catch (...)
	{
		std::cerr << "[Engine] Unhandled non-standard startup/runtime exception.\n";
		return -1;
	}

	return -1;
}
