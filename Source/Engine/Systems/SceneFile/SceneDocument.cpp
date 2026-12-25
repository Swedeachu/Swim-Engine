#include "Engine/Systems/SceneFile/SceneDocument.h"

#include <algorithm>
#include <stdexcept>
#include <unordered_set>

namespace Engine
{

	ComponentRecord* EntityRecord::Find(std::string_view type)
	{
		for (ComponentRecord& component : Components)
		{
			if (component.Type == type)
			{
				return &component;
			}
		}

		return nullptr;
	}

	const ComponentRecord* EntityRecord::Find(std::string_view type) const
	{
		return const_cast<EntityRecord*>(this)->Find(type);
	}

	bool EntityRecord::Remove(std::string_view type)
	{
		return std::erase_if(Components,
				   [&](const ComponentRecord& component)
				   {
					   return component.Type == type;
				   }) > 0;
	}

	EntityRecord* SceneDocument::Find(std::uint64_t id)
	{
		if (id == 0)
		{
			return &Settings;
		}

		const auto found = index.find(id);
		return found == index.end() ? nullptr : &entities[found->second];
	}

	const EntityRecord* SceneDocument::Find(std::uint64_t id) const
	{
		return const_cast<SceneDocument*>(this)->Find(id);
	}

	std::size_t SceneDocument::IndexOf(std::uint64_t id) const
	{
		const auto found = index.find(id);
		return found == index.end() ? entities.size() : found->second;
	}

	void SceneDocument::Reindex(std::size_t from)
	{
		for (std::size_t i = from; i < entities.size(); ++i)
		{
			index[entities[i].Id] = i;
		}
	}

	void SceneDocument::Insert(EntityRecord record, std::size_t position)
	{
		if (record.Id == 0 || index.contains(record.Id))
		{
			throw std::invalid_argument("SceneDocument: entity id " + std::to_string(record.Id) + " is zero or in use.");
		}

		nextId = std::max(nextId, record.Id + 1);
		position = std::min(position, entities.size());
		entities.insert(entities.begin() + static_cast<std::ptrdiff_t>(position), std::move(record));
		Reindex(position);
	}

	std::optional<EntityRecord> SceneDocument::Remove(std::uint64_t id)
	{
		const auto found = index.find(id);

		if (found == index.end())
		{
			return std::nullopt;
		}

		const std::size_t position = found->second;
		EntityRecord record = std::move(entities[position]);
		entities.erase(entities.begin() + static_cast<std::ptrdiff_t>(position));
		index.erase(found);
		Reindex(position);
		return record;
	}

	std::vector<std::uint64_t> SceneDocument::GetChildren(std::uint64_t parent) const
	{
		std::vector<std::uint64_t> children;

		for (const EntityRecord& entity : entities)
		{
			if (entity.Parent == parent)
			{
				children.push_back(entity.Id);
			}
		}

		return children;
	}

	std::vector<std::uint64_t> SceneDocument::GetSubtree(std::uint64_t id) const
	{
		return GetSubtrees(std::span(&id, 1));
	}

	std::vector<std::uint64_t> SceneDocument::GetSubtrees(std::span<const std::uint64_t> ids) const
	{
		std::unordered_map<std::uint64_t, std::vector<std::uint64_t>> children;
		std::unordered_set<std::uint64_t> seen;
		std::vector<std::uint64_t> result;

		for (const EntityRecord& entity : entities)
		{
			if (entity.Parent != 0)
			{
				children[entity.Parent].push_back(entity.Id);
			}
		}

		for (const std::uint64_t id : ids)
		{
			if (!index.contains(id) || !seen.insert(id).second)
			{
				continue;
			}

			std::size_t next = result.size();
			result.push_back(id);

			for (; next < result.size(); ++next)
			{
				const auto found = children.find(result[next]);

				if (found == children.end())
				{
					continue;
				}

				for (const std::uint64_t child : found->second)
				{
					if (seen.insert(child).second)
					{
						result.push_back(child);
					}
				}
			}
		}

		return result;
	}

	bool SceneDocument::IsUnder(std::uint64_t id, std::uint64_t ancestor) const
	{
		// Bounded by the number of entities, so that a loop in the data cannot hang it.
		for (std::size_t steps = 0; id != 0 && steps <= entities.size(); ++steps)
		{
			if (id == ancestor)
			{
				return true;
			}

			const EntityRecord* record = Find(id);
			id = record ? record->Parent : 0;
		}

		return false;
	}

	bool SceneDocument::IsEnabled(std::uint64_t id) const
	{
		for (std::size_t steps = 0; id != 0 && steps <= entities.size(); ++steps)
		{
			const EntityRecord* record = Find(id);

			if (!record)
			{
				break;
			}

			if (!record->Enabled)
			{
				return false;
			}

			id = record->Parent;
		}

		return true;
	}

	std::size_t SceneDocument::RepairParents()
	{
		std::size_t repaired = 0;
		std::unordered_set<std::uint64_t> safe; // Known to lead to a root.

		for (EntityRecord& entity : entities)
		{
			std::vector<std::uint64_t> path;
			std::unordered_set<std::uint64_t> seen;
			std::uint64_t id = entity.Id;

			while (id != 0 && !safe.contains(id))
			{
				if (!seen.insert(id).second)
				{
					// Round again: cut it where it was entered last.
					Find(path.back())->Parent = 0;
					++repaired;
					break;
				}

				path.push_back(id);
				EntityRecord* record = Find(id);

				if (record->Parent != 0 && !index.contains(record->Parent))
				{
					record->Parent = 0;
					++repaired;
				}

				id = record->Parent;
			}

			safe.insert(path.begin(), path.end());
		}

		return repaired;
	}

	bool SceneDocument::operator==(const SceneDocument& other) const
	{
		return Name == other.Name && Settings == other.Settings && CellSize == other.CellSize && Unknown == other.Unknown &&
			nextId == other.nextId && entities == other.entities;
	}

	namespace
	{

		void RemapLinks(Value& value, const std::unordered_map<std::uint64_t, std::uint64_t>& ids)
		{
			if (value.GetKind() == ValueKind::Entity)
			{
				if (const auto found = ids.find(value.AsEntity()); found != ids.end())
				{
					value = Value::MakeEntity(found->second);
				}
			}
			else if (value.GetKind() == ValueKind::List)
			{
				ValueList items = value.GetList();

				for (Value& item : items)
				{
					RemapLinks(item, ids);
				}

				value = Value::MakeList(std::move(items));
			}
			else if (value.GetKind() == ValueKind::Object)
			{
				ValueObject fields = value.GetFields();

				for (ValueField& field : fields)
				{
					RemapLinks(field.Item, ids);
				}

				value = Value::MakeObject(std::move(fields));
			}
		}

	} // namespace

	void RemapIds(EntityRecord& record, const std::unordered_map<std::uint64_t, std::uint64_t>& ids)
	{
		record.Id = ids.at(record.Id);

		if (const auto parent = ids.find(record.Parent); parent != ids.end())
		{
			record.Parent = parent->second;
		}

		for (ComponentRecord& component : record.Components)
		{
			for (ValueField& field : component.Fields)
			{
				RemapLinks(field.Item, ids);
			}
		}
	}

} // namespace Engine
