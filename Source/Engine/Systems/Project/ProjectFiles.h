#pragma once

#include "Engine/Systems/Reflection/Value.h"

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Swim::IO
{
	class PackReader;
}

namespace Engine
{

	class SceneDocument;
	class TypeRegistry;
	struct TypeDesc;

	// The files of a game project as game code reads them, whether the project is a folder (the
	// editor, a program built from this repository) or the pack of an exported game. Paths are
	// UTF-8, relative to the project: "Scenes/Main.swimscene", "Assets/Cars/Coupe.swimdata".
	// Reading changes nothing here, so any thread may.
	class ProjectFiles
	{

	  public:

		static std::shared_ptr<const ProjectFiles> FromFolder(std::filesystem::path folder);

		static std::shared_ptr<const ProjectFiles> FromPack(std::shared_ptr<const Swim::IO::PackReader> pack);

		// Projects/<name>, looked for from the program and from the working folder upward: a build
		// folder is inside the repository, a shipped program has Projects beside it. Null without.
		static std::shared_ptr<const ProjectFiles> FindProject(std::string_view name);

		std::optional<std::vector<std::byte>> Read(std::string_view path) const;

		// The files under a folder ("Assets/Cars") with this ending, sorted by path; those that
		// begin with a number ("10_name") by that number.
		std::vector<std::string> List(std::string_view folder, std::string_view ending) const;

		std::optional<SceneDocument> ReadScene(std::string_view path, std::string* error = nullptr) const;

		// The fields of a small text asset or a data asset, as the file has them.
		std::optional<ValueObject> ReadFields(std::string_view path, std::string* error = nullptr) const;

		// Fills an object of the type registered under this name from a small text asset or a data
		// asset. False with `error` when the file cannot be read or is of another type; what it does not
		// mention stays as it was. Fields that do not fit are left out: `error` names them, and it is true.
		bool ReadAsset(std::string_view path, const TypeRegistry& types, std::string_view type, void* object, std::string* error = nullptr) const;

		// Null for a folder.
		const std::shared_ptr<const Swim::IO::PackReader>& GetPack() const { return pack; }

		// Empty for a pack.
		const std::filesystem::path& GetFolder() const { return folder; }

	  private:

		std::filesystem::path folder;
		std::shared_ptr<const Swim::IO::PackReader> pack;

	};

	// Fields as they were read into an object of their type, brought up to date before. `path` is for
	// `problem`: what does not fit, or, when it is false, why nothing was done.
	bool ApplyFields(std::string_view path, const TypeDesc& type, ValueObject fields, void* object, std::string& problem);

	// The number a file name begins with ("Scenes/3_glacier.swimscene": 3), or -1.
	int GetFileNumber(std::string_view path);

} // namespace Engine
