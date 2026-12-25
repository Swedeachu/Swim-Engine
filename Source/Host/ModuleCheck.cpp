#include "Host/ModuleHost.h"

namespace SwimHost
{

	std::string GetModuleFileName(const std::string& game)
	{
#ifdef _WIN32
		return game + ".dll";
#else
		return "lib" + game + ".so";
#endif
	}

	std::string CheckModule(const Engine::SwimModuleInfo* info, const std::string& game, const std::string& engineId)
	{
		if (!info || info->Magic != Engine::GameModuleMagic)
		{
			return "It is not a Swim game module.";
		}

		if (info->Version != Engine::GameModuleVersion)
		{
			return "It was built for another generation of the engine (module format " + std::to_string(info->Version) + ", this one has " +
				std::to_string(Engine::GameModuleVersion) + "). Build the game again.";
		}

		if (engineId != info->EngineId)
		{
			return "It was built against another version of the engine (" + std::string(info->EngineId) + ", this one is " + engineId +
				"). Build the game again; if that does not help, the engine's sources are newer than this program: build that first.";
		}

		if (game != info->Game)
		{
			return "It holds the game '" + std::string(info->Game) + "', not '" + game + "' (SWIM_GAME in its source and Module in the project file).";
		}

		return {};
	}

} // namespace SwimHost
