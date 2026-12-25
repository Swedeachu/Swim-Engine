#include "Engine/Systems/Project/GameModule.h"

// The player as a program of its own has no game in it (Source/Sdk/ProgramEntry.cpp): it runs
// games without C++, and loads the library of one that has some.
extern "C" const Engine::SwimModuleInfo* SwimLinkedGame()
{
	return nullptr;
}

extern "C" void SwimLinkedGameRegister(Engine::TypeRegistry*)
{
}
