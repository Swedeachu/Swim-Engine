#pragma once

#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"

#include <entt/entt.hpp>

#include <cstdint>
#include <span>
#include <string>
#include <unordered_set>
#include <vector>

namespace Engine
{

	class SceneContent;

	// Brings a component up to the version this build has (TypeOptions::Upgrade). Unknown types
	// and newer versions are left alone. True when it changed.
	bool UpgradeComponent(const TypeRegistry& types, ComponentRecord& component);

	std::size_t UpgradeDocument(const TypeRegistry& types, SceneDocument& document);

	// Makes a live scene from records and keeps single entities in step with them. Records are
	// the master: it never reads the scene back. Main thread only.
	class SceneSpawner
	{

	  public:

		// Running: everything. Not running (the editor, while nothing plays): no behaviours and
		// no physics bodies, only what is to be seen.
		SceneSpawner(Scene& scene, const TypeRegistry& types, SceneContent* content, bool running);

		// Not running, but with the behaviours that only move something (TypeOptions::Motion). For
		// what is spawned from then on.
		void SetMotion(bool value) { motion = value; }

		void SpawnAll(const SceneDocument& document);

		// These entities, whose parents are among them or in the scene already. Behaviours are
		// added once all of them exist, so that they find each other in Init.
		void Spawn(std::span<const EntityRecord> records);

		// Makes the live entity match its record: made, changed, moved under another parent, or
		// destroyed when the document has it no more (or it is switched off).
		void Sync(const SceneDocument& document, std::uint64_t id);

		void Sync(const SceneDocument& document, std::span<const std::uint64_t> ids);

		void Destroy(std::uint64_t id);

		void ApplySettings(const EntityRecord& settings);

		// The live value of a component's fields, for looking at a running game.
		std::optional<ValueObject> ReadLive(std::uint64_t id, std::string_view type) const;

		// Writes fields of a running game's component; the document is not touched.
		bool WriteLive(std::uint64_t id, std::string_view type, const ValueObject& fields);

		entt::entity Find(std::uint64_t id) const;

		Scene& GetScene() const { return scene; }

		bool IsRunning() const { return running; }

	  private:

		entt::entity Create(const EntityRecord& record);

		void Apply(entt::entity entity, const EntityRecord& record, bool behaviors);

		void ApplyComponent(entt::entity entity, const ComponentRecord& component);

		bool Makes(const TypeDesc& type) const;

		void Link(entt::entity entity, std::uint64_t parent);

		Scene& scene;
		const TypeRegistry& types;
		SceneContent* content;
		bool running;
		bool motion = false;
		std::unordered_set<std::string> reported; // Unknown types already mentioned.

	};

} // namespace Engine
