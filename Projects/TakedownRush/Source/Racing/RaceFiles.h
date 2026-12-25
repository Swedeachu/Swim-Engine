#pragma once

#include "Engine/Systems/Project/DataAssets.h"
#include "Engine/Systems/Project/ProjectFiles.h"

#include <cstdint>
#include <memory>
#include <string>

namespace Engine
{
	class TypeRegistry;
}

// Where the game's own files come from: its project, as a folder or as the pack of an exported
// game, whichever the program running it gives. The courses are its scenes, the cars and paints data assets in
// Assets/Cars and Assets/Paints.
namespace TakedownRush
{

	// Null before SetRaceFiles.
	std::shared_ptr<const Engine::ProjectFiles> GetRaceFiles();

	// Reads from there from now on: courses and cars are read again when they are next asked for.
	// `data`: the project's data assets, where the program has them (SceneContent::GetData), which also
	// know what is being edited; they have to outlive all that reads cars. Else they are read from the files.
	void SetRaceFiles(std::shared_ptr<const Engine::ProjectFiles> files, Engine::DataAssets* data = nullptr);

	Engine::DataAssets& GetRaceData();

	// Raised by SetRaceFiles.
	std::uint64_t GetRaceFilesVersion();

	// Cars, paints and the numbers behind the stats, as kinds of asset files.
	void RegisterCarTypes(Engine::TypeRegistry& types);

	// Reads the cars and paints again. What was wrong, or "". Main thread.
	std::string ReloadCars();

	// Takes over cars and paints that were edited since, also while a race runs. True: there were some.
	bool FollowCars();

} // namespace TakedownRush
