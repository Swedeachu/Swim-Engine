#pragma once

#include "Editor/Core/EditOperations.h"
#include "Editor/Core/EditSession.h"

#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// Prefabs: a tree of entities kept in a file of its own (.swimprefab under Assets, written like
// a scene) and used in many places.
//
// An instance in a scene is made of ordinary, complete entities, so nothing that loads scenes
// needs to know of prefabs. Each entity carries a link (component "Prefab"): the file, which
// entity of it this is, and the root of its instance. What an instance has changed is what
// differs from the prefab; saving a scene writes that down (Overrides), and opening it brings
// everything else up to what the prefab is by then.
namespace SwimEditor
{

	using Engine::PrefabLinkType;

	class PrefabLibrary
	{

	  public:

		explicit PrefabLibrary(std::filesystem::path assetsFolder = {}) : assets(std::move(assetsFolder)) {}

		// The prefab as it is now, with the prefabs in it brought up to date. Null when it cannot
		// be read. `path` is under Assets. Valid until it is written or forgotten.
		const Engine::SceneDocument* Get(const std::string& path);

		bool Write(const std::string& path, const Engine::SceneDocument& prefab, std::string* error = nullptr);

		void Forget() { prefabs.clear(); } // Files may have changed.

		// Brings the instances of a document just loaded up to date. How many entities changed.
		std::size_t Refresh(Engine::SceneDocument& document);

		// Writes down what every instance changed, before the document goes to a file. Links that
		// mean nothing any more (a part moved out of its instance, a second copy) go.
		void StoreOverrides(Engine::SceneDocument& document);

		// Writes the prefab files anew that have this one in them, so that who reads the files alone (a
		// game) finds it as it is. Which ones; `path` was written just now.
		std::vector<std::string> UpdateUsers(const std::string& path);

		// Brings the scene files of a folder up to date with the prefabs they use, for a game that is
		// started from the project reads them as they are. Only of `users` (paths under Assets), or of
		// all when that is empty. The names of the files that changed.
		std::vector<std::string> RefreshScenes(const std::filesystem::path& folder, const std::vector<std::string>& users = {});

	  private:

		std::filesystem::path assets;
		std::map<std::string, std::shared_ptr<const Engine::SceneDocument>> prefabs; // Null: cannot be read.
		std::set<std::string> loading; // Prefabs within each other end here.

	};

	struct PrefabLink
	{
		std::string File;
		std::uint64_t Source = 0;
		std::uint64_t Root = 0;
	};

	std::optional<PrefabLink> GetPrefabLink(const Engine::EntityRecord& record);

	// The root of the instance an entity is a part of, or 0.
	std::uint64_t GetInstanceRoot(const Engine::SceneDocument& document, std::uint64_t id);

	// What an entity of an instance changed: "Type.Field", "+Type", "-Type", "Name", "Enabled",
	// "Tags". Where its root stands and what it is called is not a change.
	std::vector<std::string> GetOverrides(PrefabLibrary& library, const Engine::SceneDocument& document, std::uint64_t id);

	// Makes a prefab file of an entity and what is under it, and an instance of the entity.
	bool CreatePrefab(EditSession& session, PrefabLibrary& library, std::uint64_t root, const std::string& path, std::string* error = nullptr);

	// The new root, or 0.
	std::uint64_t PlacePrefab(EditSession& session, PrefabLibrary& library, const std::string& path, const Placement& placement, std::uint64_t parent = 0);

	// The instance's changes become the prefab's, and with it all other instances'. The file is
	// written at once and undo does not bring it back.
	bool ApplyToPrefab(EditSession& session, PrefabLibrary& library, std::uint64_t root, std::string* error = nullptr);

	// After prefab files changed: the instances of the open document follow. No step that somebody
	// made, so a saved scene stays saved. How many entities changed.
	std::size_t RefreshInstances(EditSession& session, PrefabLibrary& library);

	void RevertToPrefab(EditSession& session, PrefabLibrary& library, std::uint64_t root);

	// One field, given as GetOverrides names it.
	void RevertOverride(EditSession& session, PrefabLibrary& library, std::uint64_t id, const std::string& override);

	void UnlinkPrefab(EditSession& session, std::uint64_t root);

} // namespace SwimEditor
