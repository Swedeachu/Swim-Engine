#include "Tests/Framework/Test.h"

#include "Engine/Systems/Project/GameModule.h"
#include "Engine/Systems/Project/ProjectCheck.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"

#include <iostream>

extern "C" void SwimGameRegister(Engine::TypeRegistry& types);

// The scenes load, and everything in them is known to the code beside them.
SWIM_TEST("WaterPlayground", "FilesMatchTheCode")
{
	Engine::TypeRegistry types;
	Engine::RegisterEngineTypes(types);
	SwimGameRegister(types);
	const auto problems = Engine::FindProjectProblems(SWIM_PROJECT_FOLDER, types);

	for (const auto& problem : problems)
	{
		std::cerr << problem << '\n';
	}

	SWIM_CHECK(problems.empty());
}
