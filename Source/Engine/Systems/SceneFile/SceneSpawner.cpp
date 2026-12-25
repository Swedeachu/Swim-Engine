#include "Engine/Systems/SceneFile/SceneSpawner.h"

#include "Engine/Components/Tags.h"
#include "Engine/Components/Transform.h"

#include <algorithm>
#include <iostream>

namespace Engine
{

	namespace
	{

		// Entities a game makes while it runs get ids from here on, clear of any a file holds.
		constexpr std::uint64_t FirstRuntimeId = 1ull << 48;

	} // namespace

	bool UpgradeComponent(const TypeRegistry& types, ComponentRecord& component)
	{
		const TypeDesc* type = types.Find(component.Type);

		if (!type || !UpgradeFields(*type, component.Version, component.Fields))
		{
			return false;
		}

		component.Version = std::max(component.Version, type->Options.Version);
		return true;
	}

	std::size_t UpgradeDocument(const TypeRegistry& types, SceneDocument& document)
	{
		std::size_t count = 0;

		for (ComponentRecord& component : document.Settings.Components)
		{
			count += UpgradeComponent(types, component) ? 1 : 0;
		}

		for (const EntityRecord& entity : document.GetEntities())
		{
			for (ComponentRecord& component : document.Find(entity.Id)->Components)
			{
				count += UpgradeComponent(types, component) ? 1 : 0;
			}
		}

		return count;
	}

	SceneSpawner::SceneSpawner(Scene& scene, const TypeRegistry& types, SceneContent* content, bool running)
		: scene(scene), types(types), content(content), running(running)
	{
		if (!scene.IsValid(scene.FindEntityBySerializedId(SerializedEntityId{ FirstRuntimeId })))
		{
			scene.DestroyEntity(scene.CreateEntityWithSerializedId(SerializedEntityId{ FirstRuntimeId }));
		}
	}

	bool SceneSpawner::Makes(const TypeDesc& type) const
	{
		if (type.Kind == TypeCategory::Behavior)
		{
			return running || (motion && type.Options.Motion);
		}

		return type.Kind == TypeCategory::Component && (running || type.Name != "Rigidbody");
	}

	entt::entity SceneSpawner::Find(std::uint64_t id) const
	{
		return id == 0 ? entt::entity(entt::null) : scene.FindEntityBySerializedId(SerializedEntityId{ id });
	}

	entt::entity SceneSpawner::Create(const EntityRecord& record)
	{
		const entt::entity entity = scene.CreateEntityWithSerializedId(SerializedEntityId{ record.Id });
		scene.GetRegistry().emplace<Transform>(entity);
		return entity;
	}

	void SceneSpawner::Link(entt::entity entity, std::uint64_t parent)
	{
		const entt::entity target = Find(parent);

		if (scene.IsValid(target))
		{
			scene.SetParent(entity, target);
		}
		else if (scene.GetParent(entity) != entt::null)
		{
			scene.RemoveParent(entity);
		}
	}

	void SceneSpawner::ApplyComponent(entt::entity entity, const ComponentRecord& component)
	{
		const TypeDesc* type = types.Find(component.Type);

		if (component.Type == PrefabLinkType)
		{
			return;
		}

		if (!type)
		{
			if (reported.insert(component.Type).second)
			{
				// In the editor that is so until the game's code is built.
				(running ? std::cerr : std::cout) << "[Scene] No type '" << component.Type << "' in this build; its data is kept but it does nothing.\n";
			}

			return;
		}

		if (!Makes(*type))
		{
			return;
		}

		const ComponentRecord* source = &component;
		ComponentRecord upgraded;

		if (component.Version < type->Options.Version)
		{
			upgraded = component;
			UpgradeComponent(types, upgraded);
			source = &upgraded;
		}

		void* object = type->Add(scene, entity);
		// Fields the record lacks (added to the type since) take their defaults.
		type->Write(object, type->GetDefaults());
		type->Write(object, source->Fields);
		type->Changed({ scene, content, running }, entity);
	}

	void SceneSpawner::Apply(entt::entity entity, const EntityRecord& record, bool behaviors)
	{
		for (const ComponentRecord& component : record.Components)
		{
			const TypeDesc* type = types.Find(component.Type);

			if ((type && type->Kind == TypeCategory::Behavior) == behaviors)
			{
				ApplyComponent(entity, component);
			}
		}
	}

	void SceneSpawner::Spawn(std::span<const EntityRecord> records)
	{
		std::vector<std::pair<entt::entity, const EntityRecord*>> made;
		made.reserve(records.size());

		for (const EntityRecord& record : records)
		{
			const entt::entity entity = Create(record);
			scene.SetEntityName(entity, record.Name);

			for (const std::string& tag : record.Tags)
			{
				scene.AddTag(entity, tag);
			}

			made.emplace_back(entity, &record);
		}

		// Parents before components: physics bodies are built with the scale of all above them.
		for (const auto& [entity, record] : made)
		{
			Link(entity, record->Parent);
		}

		for (const bool behaviors : { false, true })
		{
			for (const auto& [entity, record] : made)
			{
				// A behaviour's Awake may have destroyed others.
				if (scene.IsValid(entity))
				{
					Apply(entity, *record, behaviors);
				}
			}
		}
	}

	void SceneSpawner::SpawnAll(const SceneDocument& document)
	{
		ApplySettings(document.Settings);
		std::vector<EntityRecord> records;
		records.reserve(document.GetCount());

		for (const EntityRecord& record : document.GetEntities())
		{
			if (document.IsEnabled(record.Id))
			{
				records.push_back(record);
			}
		}

		Spawn(records);
	}

	void SceneSpawner::Destroy(std::uint64_t id)
	{
		if (const entt::entity entity = Find(id); scene.IsValid(entity))
		{
			scene.DestroyEntity(entity);
		}
	}

	void SceneSpawner::Sync(const SceneDocument& document, std::span<const std::uint64_t> ids)
	{
		std::vector<std::uint64_t> missing;
		std::vector<std::uint64_t> there;

		for (const std::uint64_t id : ids)
		{
			if (id != 0 && document.Find(id) && document.IsEnabled(id) && !scene.IsValid(Find(id)))
			{
				missing.push_back(id);
			}
			else
			{
				there.push_back(id);
			}
		}

		// Switched on or brought back: whatever is under them comes along.
		std::vector<EntityRecord> records;

		for (const std::uint64_t id : missing.empty() ? missing : document.GetSubtrees(missing))
		{
			if (document.IsEnabled(id) && !scene.IsValid(Find(id)))
			{
				records.push_back(*document.Find(id));
			}
		}

		Spawn(records);

		for (const std::uint64_t id : there)
		{
			Sync(document, id);
		}
	}

	void SceneSpawner::Sync(const SceneDocument& document, std::uint64_t id)
	{
		if (id == 0)
		{
			ApplySettings(document.Settings);
			return;
		}

		const EntityRecord* record = document.Find(id);
		entt::entity entity = Find(id);
		const bool wanted = record && document.IsEnabled(id);

		if (!wanted)
		{
			Destroy(id);
			return;
		}

		if (!scene.IsValid(entity))
		{
			// Switched on or brought back: whatever is under it comes along.
			std::vector<EntityRecord> records;

			for (const std::uint64_t child : document.GetSubtree(id))
			{
				if (document.IsEnabled(child) && !scene.IsValid(Find(child)))
				{
					records.push_back(*document.Find(child));
				}
			}

			Spawn(records);
			return;
		}

		auto& registry = scene.GetRegistry();
		scene.SetEntityName(entity, record->Name);

		if (const TagSet* tags = scene.GetTags(entity))
		{
			const auto old = tags->Values;

			for (const TagId tag : old)
			{
				scene.RemoveTag(entity, tag);
			}
		}

		for (const std::string& tag : record->Tags)
		{
			scene.AddTag(entity, tag);
		}

		Link(entity, record->Parent);

		for (const auto& type : types.GetTypes())
		{
			if (Makes(*type) && !type->Options.Required && !record->Find(type->Name) && type->Find(scene, entity))
			{
				type->Remove(scene, entity);
			}
		}

		if (!record->Find("Transform"))
		{
			registry.get<Transform>(entity).SetPosition(glm::vec3(0.0f));
			registry.get<Transform>(entity).SetScale(glm::vec3(1.0f));
			registry.get<Transform>(entity).SetRotation(glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
		}

		for (const ComponentRecord& component : record->Components)
		{
			// Only what differs: making a model or a particle emitter again shows.
			const TypeDesc* type = types.Find(component.Type);
			const void* live = type && Makes(*type) ? type->Find(scene, entity) : nullptr;

			if (live)
			{
				ComponentRecord upgraded = component;
				UpgradeComponent(types, upgraded);
				ValueObject wantedFields = type->GetDefaults();

				for (const ValueField& field : upgraded.Fields)
				{
					if (type->FindField(field.Name))
					{
						SetField(wantedFields, field.Name, field.Item);
					}
				}

				if (type->Read(live) == wantedFields)
				{
					continue;
				}
			}

			ApplyComponent(entity, component);
		}
	}

	void SceneSpawner::ApplySettings(const EntityRecord& settings)
	{
		for (const auto& type : types.GetTypes())
		{
			if (type->Kind != TypeCategory::SceneSetting || !type->Apply)
			{
				continue;
			}

			const std::shared_ptr<void> object = type->Make();

			if (const ComponentRecord* component = settings.Find(type->Name))
			{
				ComponentRecord upgraded = *component;
				UpgradeComponent(types, upgraded);
				type->Write(object.get(), upgraded.Fields);
			}

			type->Apply({ scene, content, running }, object.get());
		}
	}

	std::optional<ValueObject> SceneSpawner::ReadLive(std::uint64_t id, std::string_view typeName) const
	{
		const TypeDesc* type = types.Find(typeName);
		const entt::entity entity = Find(id);

		if (!type || !type->Find || !scene.IsValid(entity))
		{
			return std::nullopt;
		}

		const void* object = type->Find(scene, entity);
		return object ? std::optional(type->Read(object)) : std::nullopt;
	}

	bool SceneSpawner::WriteLive(std::uint64_t id, std::string_view typeName, const ValueObject& fields)
	{
		const TypeDesc* type = types.Find(typeName);
		const entt::entity entity = Find(id);
		void* object = type && type->Find && scene.IsValid(entity) ? type->Find(scene, entity) : nullptr;

		if (!object)
		{
			return false;
		}

		type->Write(object, fields);
		type->Changed({ scene, content, running }, entity);
		return true;
	}

} // namespace Engine
