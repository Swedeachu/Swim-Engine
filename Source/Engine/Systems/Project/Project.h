#pragma once

#include "Engine/Systems/Tooling/Json.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Engine
{

	inline constexpr std::string_view ProjectExtension = ".swimproject";
	inline constexpr std::string_view SceneExtension = ".swimscene";
	inline constexpr std::string_view PrefabExtension = ".swimprefab";
	inline constexpr std::string_view MaterialExtension = ".swimmat";
	inline constexpr std::int64_t ProjectVersion = 1;

	// A game project: a folder with a project file in it, and
	//
	//   Assets/   what scenes use (materials, models); asset paths are relative to it
	//   Scenes/   scene files
	//   Source/   the game's C++, with a CMakeLists.txt beside the project file
	//   .swim/    the editor's own (layout, recovery): not for version control
	//
	// Paths inside a project are UTF-8 with forward slashes, relative to its folder.
	class Project
	{

	  public:

		std::string Name;
		std::string StartupScene; // "Scenes/Main.swimscene"; "" for none.
		std::string Module;		  // The C++ of the game, as swim_add_game names it; "" for none.
		std::string Company;	  // Whose folder an exported game keeps its settings under; "": its own.
		// Files and folders under Assets that an export takes along although no scene names them
		// (game code opens them by name).
		std::vector<std::string> AlwaysExport;
		// Folders of the engine's own Assets ("Textures/Surfaces") that game code reads as files; an
		// export puts them beside the program.
		std::vector<std::string> EngineAssets;
		// A film over the window while the game loads: a file under the project's Assets, or
		// the engine's ("Intro/SwimEngine.mp4"); "" for none.
		// Where the project file says nothing it is the engine's.
		std::string StartupFilm = "Intro/SwimEngine.mp4";
		bool ExportUpscaling = false; // An export takes the files of DLSS and frame generation along (116 MB).
		// Where a game's settings were before it was a project of its own ("Company/Program"), and
		// how the names of its variables begin. A player's first start takes them over.
		std::string OlderSettingsFolder;
		std::vector<std::string> OlderSettingsVariables;

		// A folder with one project file in it, or the file itself.
		static std::optional<Project> Load(const std::filesystem::path& path, std::string* error = nullptr);

		// Makes the folders and the project file. Refuses a folder that has a project already.
		static std::optional<Project> Create(const std::filesystem::path& folder, std::string_view name, std::string* error = nullptr);

		bool Save(std::string* error = nullptr);

		const std::filesystem::path& GetFolder() const { return folder; }

		const std::filesystem::path& GetFile() const { return file; }

		std::filesystem::path GetAssetsFolder() const { return folder / "Assets"; }

		std::filesystem::path GetScenesFolder() const { return folder / "Scenes"; }

		std::filesystem::path GetPrivateFolder() const { return folder / ".swim"; }

		// Empty for a path that leaves the project.
		std::filesystem::path Resolve(std::string_view relative) const;

		// "" for a path outside.
		std::string MakeRelative(const std::filesystem::path& path) const;

	  private:

		std::filesystem::path folder;
		std::filesystem::path file;
		Swim::Tooling::Json document; // As read, so that entries this build does not know survive a save.

	};

	// Letters, digits, spaces, '-' and '_' only, with something else than spaces in it: a name
	// that is a folder name on every system.
	bool IsUsableName(std::string_view name);

	// A name for C++: letters, digits and '_', not beginning with a digit.
	bool IsCodeName(std::string_view name);

	// "My 2nd Game" to "My2ndGame"; "Game" in front of a digit.
	std::string MakeCodeName(std::string_view name);

} // namespace Engine
