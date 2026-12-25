#include "Engine/Systems/SceneFile/SceneInsert.h"

#include "Engine/Systems/Project/ProjectFiles.h"
#include "Engine/Systems/Scene/Scene.h"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace Engine
{

	bool IsSceneryRecord(const EntityRecord& record)
	{
		return std::any_of(record.Components.begin(), record.Components.end(),
			[](const ComponentRecord& component)
			{
				return component.Type == "Mesh" || component.Type == "Model" || component.Type == "Light" || component.Type == "Particles";
			});
	}

	void SceneInsert::Start(
		Scene& scene, const TypeRegistry& types, std::shared_ptr<const ProjectFiles> files, const SceneDocument& document, const Wants& wants)
	{
		Stop();
		std::unordered_set<std::uint64_t> wanted;

		for (const EntityRecord& record : document.GetEntities())
		{
			if (!document.IsEnabled(record.Id) || !wants(record))
			{
				continue;
			}

			for (const EntityRecord* at = &record; at && wanted.insert(at->Id).second;)
			{
				at = at->Parent != 0 ? document.Find(at->Parent) : nullptr;
			}
		}

		if (wanted.empty())
		{
			return;
		}

		std::vector<EntityRecord> records;
		std::unordered_map<std::uint64_t, std::uint64_t> ids;

		for (const EntityRecord& record : document.GetEntities())
		{
			if (wanted.contains(record.Id))
			{
				records.push_back(record);
				ids.emplace(record.Id, scene.ReserveSerializedEntityId().Value);
			}
		}

		// The scene has entities of its own already, numbered from 1 like those of the file.
		for (EntityRecord& record : records)
		{
			RemapIds(record, ids);

			if (record.Parent == 0)
			{
				roots.push_back(record.Id);
			}
		}

		content = scene.GetContent();

		if (!content || content->GetFiles() != files)
		{
			own = std::make_unique<SceneContent>(types);
			content = own.get();

			if (files && files->GetPack())
			{
				content->SetPack(files->GetPack());
			}
			else if (files)
			{
				content->SetRoot(files->GetFolder() / "Assets", files->GetFolder() / ".swim" / "Cooked");
			}

			content->SetServices(scene.GetRenderServices(), &scene.GetAssetSystem(), &scene.GetJobSystem());
		}

		if (auto* behaviors = scene.GetServices().Behaviors)
		{
			types.PublishBehaviors(*behaviors);
		}

		spawner = std::make_unique<SceneSpawner>(scene, types, content, true);
		spawner->Spawn(records);
	}

	void SceneInsert::Update()
	{
		if (spawner && own)
		{
			content->Update(spawner->GetScene());
		}
	}

	void SceneInsert::Stop()
	{
		if (!spawner)
		{
			return;
		}

		for (const std::uint64_t id : roots)
		{
			spawner->Destroy(id);
		}

		roots.clear();
		spawner.reset();
		content = nullptr;

		if (own)
		{
			own->Clear();
			own.reset();
		}
	}

} // namespace Engine
