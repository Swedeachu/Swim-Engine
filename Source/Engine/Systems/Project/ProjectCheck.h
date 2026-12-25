#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace Engine
{

	class TypeRegistry;

	// Reads the project file, every scene and every material of a project and holds them against
	// `types` (the engine's and the game's): a behaviour or field that was renamed without an
	// upgrade, a file that is gone, a scene that is not there. One line for each problem; for the
	// tests of a project.
	std::vector<std::string> FindProjectProblems(const std::filesystem::path& folder, const TypeRegistry& types);

} // namespace Engine
