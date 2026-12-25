#pragma once

#include "Engine/Systems/Project/Project.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"

#include <functional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// Which assets things refer to. Fields that hold an asset say so themselves (ValueKind::Asset),
// so this works for the components of game code that is not even built.
namespace SwimEditor
{

	void CollectAssetPaths(const Engine::Value& value, std::set<std::string>& paths);

	void CollectAssetPaths(const Engine::ValueObject& fields, std::set<std::string>& paths);

	void CollectAssetPaths(const Engine::SceneDocument& document, std::set<std::string>& paths);

	// The new path of an asset when `from` (a file, or a folder with what is in it) becomes `to`;
	// "" when it is not concerned. Paths are under Assets.
	std::string MovedPath(std::string_view path, std::string_view from, std::string_view to);

	// How many references were changed.
	std::size_t MoveAssetPaths(Engine::ValueObject& fields, std::string_view from, std::string_view to);

	std::size_t MoveAssetPaths(Engine::EntityRecord& record, std::string_view from, std::string_view to);

	struct AssetUse
	{
		std::string File;  // In the project.
		std::string Where; // The entity and field, or the line.
	};

	// Everything in the files of the project that names an asset or folder ("Assets/..."), also its
	// C++, where a path stands as text. Reads all of them, so not on the main thread.
	std::vector<AssetUse> FindAssetUses(const Engine::Project& project, const std::string& path);

	struct AssetMove
	{
		std::vector<std::string> Files; // Whose references were rewritten, as paths in the project.
		std::vector<std::string> Problems; // Files that could not be read or written.
	};

	// Moves a file or folder of the project (`from` and `to` as "Assets/...", or both as
	// "Scenes/...", which nothing but the project file refers to) and rewrites every
	// scene, prefab and material file that refers to it. False: nothing was moved.
	bool MoveAsset(const Engine::Project& project, const std::string& from, const std::string& to, AssetMove& result, std::string* error = nullptr);

} // namespace SwimEditor
