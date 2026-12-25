#pragma once

#include "Engine/Systems/Reflection/Value.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Engine
{

	// One component or behaviour as a file holds it: a type name, the version of that type
	// which wrote it, and its fields. The type need not exist in this build.
	struct ComponentRecord
	{
		std::string Type;
		std::uint32_t Version = 1;
		ValueObject Fields;

		bool operator==(const ComponentRecord&) const = default;
	};

	// A component record that is none: which entity of which prefab file this one was made from
	// (Editor/Core/Prefab.h). Kept in files for the editor; a running scene has no use for it.
	inline constexpr std::string_view PrefabLinkType = "Prefab";

	struct EntityRecord
	{
		std::uint64_t Id = 0; // SerializedEntityId::Value; never used again after a delete.
		std::uint64_t Parent = 0;
		std::string Name;
		bool Enabled = true; // Off: neither it nor what is under it is made when the scene runs.
		std::vector<std::string> Tags;
		std::vector<ComponentRecord> Components; // At most one of a type.

		bool operator==(const EntityRecord&) const = default;

		ComponentRecord* Find(std::string_view type);

		const ComponentRecord* Find(std::string_view type) const;

		bool Remove(std::string_view type);
	};

	// Gives a copied entity its new ID, and points its parent and the links in its fields at the
	// copies where their target was copied too.
	void RemapIds(EntityRecord& record, const std::unordered_map<std::uint64_t, std::uint64_t>& ids);

	// A part of a file this build does not know, written back as it was read.
	struct UnknownChunk
	{
		std::array<char, 4> Id{};
		std::uint32_t Version = 0;
		std::string Bytes;

		bool operator==(const UnknownChunk&) const = default;
	};

	// A scene as data: what a scene file holds, what the editor edits and what a running scene
	// is made from (SceneSpawner). It knows no component types, no renderer and no entt, so it
	// can be read, changed, compared and copied on any thread.
	class SceneDocument
	{

	  public:

		std::string Name;
		// The scene's settings (sky, exposure): an entity record with id 0, so that every edit
		// of them goes the way entity edits go.
		EntityRecord Settings;
		// Edge of a streaming cell in metres (0: the scene is loaded whole). Root entities are
		// put in cells by where they stand; what is under them comes along.
		float CellSize = 0.0f;
		std::vector<UnknownChunk> Unknown;

		// In the order shown; a parent need not come before its children.
		const std::vector<EntityRecord>& GetEntities() const { return entities; }

		std::size_t GetCount() const { return entities.size(); }

		// Null for an unknown id; id 0 is the settings record. Valid until entities are added
		// or removed.
		EntityRecord* Find(std::uint64_t id);

		const EntityRecord* Find(std::uint64_t id) const;

		std::size_t IndexOf(std::uint64_t id) const; // GetCount() when unknown.

		// An id no entity of this scene has ever had.
		std::uint64_t NewId() { return nextId++; }

		std::uint64_t GetNextId() const { return nextId; }

		void SetNextId(std::uint64_t value) { nextId = value > nextId ? value : nextId; }

		// Throws std::invalid_argument for id 0 or an id in use. An index past the end appends.
		void Insert(EntityRecord record, std::size_t index = static_cast<std::size_t>(-1));

		// Only this record: what is under it is the caller's business (GetSubtree).
		std::optional<EntityRecord> Remove(std::uint64_t id);

		std::vector<std::uint64_t> GetChildren(std::uint64_t parent) const; // Parent 0: the roots.

		// The entity and everything under it, parents first.
		std::vector<std::uint64_t> GetSubtree(std::uint64_t id) const;

		// The same for several in one go, each entity once.
		std::vector<std::uint64_t> GetSubtrees(std::span<const std::uint64_t> ids) const;

		// Whether `id` is `ancestor` or somewhere under it.
		bool IsUnder(std::uint64_t id, std::uint64_t ancestor) const;

		// Off itself, or under something that is.
		bool IsEnabled(std::uint64_t id) const;

		// Breaks parent loops and links to entities that do not exist (a file edited by hand or
		// merged): such entities become roots. How many there were.
		std::size_t RepairParents();

		bool operator==(const SceneDocument& other) const;

	  private:

		void Reindex(std::size_t from);

		std::vector<EntityRecord> entities;
		std::unordered_map<std::uint64_t, std::size_t> index;
		std::uint64_t nextId = 1;

	};

} // namespace Engine
