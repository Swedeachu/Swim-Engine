#pragma once

#include "Editor/Core/EditSession.h"
#include "Editor/Core/Prefab.h"
#include "Engine/Systems/Project/Project.h"

#include <filesystem>
#include <map>
#include <optional>
#include <string>

namespace SwimEditor
{

	using AssetEdits = std::map<std::string, Engine::ValueObject, std::less<>>;

	// Unsaved work kept beside the project (.swim/Recovery) while there is any, so that a crash
	// costs at most the time between two autosaves. It never touches the project's own files.
	struct RecoveryData
	{
		std::string Scene; // The scene file it belongs to, relative to the project; "" for a new one.
		Engine::SceneDocument Document;
		AssetEdits Assets;
	};

	std::filesystem::path GetRecoveryFolder(const Engine::Project& project);

	// Safe on a helper thread: everything it needs is passed by value.
	bool WriteRecovery(const std::filesystem::path& folder, const RecoveryData& data, std::string* error = nullptr);

	std::optional<RecoveryData> ReadRecovery(const std::filesystem::path& folder);

	void ClearRecovery(const std::filesystem::path& folder);

	// Writes the scene and every edited asset. Each file whole or not at all.
	bool SaveAll(const Engine::Project& project, const std::string& scenePath, EditSession& session, std::string* error = nullptr, PrefabLibrary* prefabs = nullptr);

} // namespace SwimEditor
