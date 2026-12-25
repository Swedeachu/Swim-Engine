// Compiled into every exported game (cmake/SwimGame.cmake): tells the player which game is linked
// into the program, so that there is no library to load.
#include "Engine/Systems/Project/GameModule.h"

#include "SwimEngineId.h"

extern "C" const char* SwimGameName();
extern "C" void SwimGameRegister(Engine::TypeRegistry& types);

extern "C" const Engine::SwimModuleInfo* SwimLinkedGame()
{
	static const Engine::SwimModuleInfo info{ Engine::GameModuleMagic, Engine::GameModuleVersion, SWIM_ENGINE_ID, "", SwimGameName() };
	return &info;
}

extern "C" void SwimLinkedGameRegister(Engine::TypeRegistry* types)
{
	SwimGameRegister(*types);
}
