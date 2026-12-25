#include "Editor/Core/EditOperations.h"

#include "Engine/Math/EulerAngles.h"
#include "Engine/Systems/SceneFile/SceneFile.h"
#include "Engine/Systems/SceneFile/SceneSpawner.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

namespace SwimEditor
{

	using Engine::ComponentRecord;
	using Engine::EntityRecord;
	using Engine::SceneDocument;
	using Engine::Value;
	using Engine::ValueKind;

	namespace
	{

		glm::vec3 ReadVector(const ComponentRecord& component, std::string_view name, const glm::vec3& fallback)
		{
			const Value* value = Engine::FindField(component.Fields, name);

			if (!value)
			{
				return fallback;
			}

			const auto parts = value->AsVector({ fallback.x, fallback.y, fallback.z, 0.0f });
			return { parts[0], parts[1], parts[2] };
		}

		std::string Describe(const SceneDocument& document, std::span<const std::uint64_t> ids)
		{
			const EntityRecord* first = ids.size() == 1 ? document.Find(ids.front()) : nullptr;
			return first ? (ids.front() == 0 ? "Scene" : first->Name) : std::to_string(ids.size()) + " Entities";
		}

		template <typename Function>
		void ForEachRecord(EditSession& session, std::span<const std::uint64_t> ids, const Function& change)
		{
			for (const std::uint64_t id : ids)
			{
				if (const EntityRecord* existing = session.GetDocument().Find(id))
				{
					EntityRecord record = *existing;

					if (change(record))
					{
						session.Put(std::move(record));
					}
				}
			}
		}

	} // namespace

	glm::mat4 Placement::ToMatrix() const
	{
		return glm::translate(glm::mat4(1.0f), Position) * glm::mat4_cast(Engine::EulerToQuat(Euler)) * glm::scale(glm::mat4(1.0f), Scale);
	}

	Placement GetPlacement(const EntityRecord& record)
	{
		Placement placement;

		if (const ComponentRecord* transform = record.Find("Transform"))
		{
			placement.Position = ReadVector(*transform, "Position", placement.Position);
			placement.Euler = ReadVector(*transform, "Rotation", placement.Euler);
			placement.Scale = ReadVector(*transform, "Scale", placement.Scale);
		}

		return placement;
	}

	void SetPlacement(EntityRecord& record, const Placement& placement)
	{
		ComponentRecord* transform = record.Find("Transform");

		if (!transform)
		{
			transform = &*record.Components.insert(record.Components.begin(), ComponentRecord{ "Transform", 1, {} });
		}

		const auto put = [&](std::string_view name, const glm::vec3& v)
		{
			Engine::SetField(transform->Fields, name, Value::MakeVec3(v.x, v.y, v.z));
		};
		put("Position", placement.Position);
		put("Rotation", placement.Euler);
		put("Scale", placement.Scale);
	}

	glm::mat4 GetWorldMatrix(const SceneDocument& document, std::uint64_t id)
	{
		glm::mat4 world(1.0f);

		for (std::size_t steps = 0; id != 0 && steps <= document.GetCount(); ++steps)
		{
			const EntityRecord* record = document.Find(id);

			if (!record)
			{
				break;
			}

			world = GetPlacement(*record).ToMatrix() * world;
			id = record->Parent;
		}

		return world;
	}

	Placement ToPlacement(const glm::mat4& matrix, const glm::vec3& near)
	{
		Placement placement;
		placement.Position = glm::vec3(matrix[3]);
		glm::mat3 axes(matrix);
		placement.Scale = { glm::length(axes[0]), glm::length(axes[1]), glm::length(axes[2]) };

		if (glm::determinant(axes) < 0.0f)
		{
			placement.Scale.x = -placement.Scale.x;
		}

		for (int i = 0; i < 3; ++i)
		{
			axes[i] = std::abs(placement.Scale[i]) > 1.0e-8f ? axes[i] / placement.Scale[i] : glm::mat3(1.0f)[i];
		}

		const glm::vec3 first = Engine::QuatToEuler(glm::normalize(glm::quat_cast(axes)));
		// The same turn written the other way round (pitch past 90 degrees).
		const glm::vec3 second(180.0f - first.x, first.y + 180.0f, first.z + 180.0f);
		float best = std::numeric_limits<float>::max();

		for (const glm::vec3& option : { first, second })
		{
			const glm::vec3 closest = option - 360.0f * glm::round((option - near) / 360.0f);
			const float distance = glm::length(closest - near);

			if (distance < best - 1.0e-3f)
			{
				best = distance;
				placement.Euler = closest;
			}
		}

		return placement;
	}

	std::vector<const Engine::TypeDesc*> GetUsefulSettings(const Engine::TypeRegistry& types, const Engine::SceneDocument& document)
	{
		std::unordered_set<std::string_view> present;

		for (const EntityRecord& record : document.GetEntities())
		{
			for (const ComponentRecord& component : record.Components)
			{
				present.insert(component.Type);
			}
		}

		std::unordered_set<std::string_view> replaced;

		for (const auto& type : types.GetTypes())
		{
			if (!type->Options.Replaces.empty() && present.contains(type->Name))
			{
				replaced.insert(type->Options.Replaces.begin(), type->Options.Replaces.end());
			}
		}

		std::vector<const Engine::TypeDesc*> useful;

		for (const auto& type : types.GetTypes())
		{
			const std::string& with = type->Options.OnlyWith;

			if (type->Kind == Engine::TypeCategory::SceneSetting && !replaced.contains(type->Name) && (with.empty() || present.contains(with)))
			{
				useful.push_back(type.get());
			}
		}

		return useful;
	}

	EntityRecord MakeEntity(std::string name, const Placement& placement)
	{
		EntityRecord record;
		record.Name = std::move(name);
		SetPlacement(record, placement);
		return record;
	}

	ComponentRecord MakeComponent(const Engine::TypeDesc& type)
	{
		return { type.Name, type.Options.Version, type.GetDefaults() };
	}

	std::uint64_t AddEntity(EditSession& session, EntityRecord record, std::uint64_t parent)
	{
		const EditScope scope(session, "Create " + record.Name);
		record.Id = session.NewId();
		record.Parent = parent;
		const std::uint64_t id = record.Id;
		session.Put(std::move(record));
		return id;
	}

	EntityIds TopmostOf(const SceneDocument& document, std::span<const std::uint64_t> ids)
	{
		const std::unordered_set<std::uint64_t> all(ids.begin(), ids.end());
		std::unordered_set<std::uint64_t> seen;
		EntityIds result;

		for (const std::uint64_t id : ids)
		{
			const EntityRecord* record = id == 0 ? nullptr : document.Find(id);

			if (!record || !seen.insert(id).second)
			{
				continue;
			}

			bool top = true;
			std::uint64_t parent = record->Parent;

			for (std::size_t steps = 0; top && parent != 0 && steps <= document.GetCount(); ++steps)
			{
				top = !all.contains(parent);
				const EntityRecord* above = document.Find(parent);
				parent = above ? above->Parent : 0;
			}

			if (top)
			{
				result.push_back(id);
			}
		}

		// As the tree shows them, whatever the order they were selected in.
		std::sort(result.begin(), result.end(),
			[&](std::uint64_t a, std::uint64_t b)
			{
				return document.IndexOf(a) < document.IndexOf(b);
			});
		return result;
	}

	void DeleteEntities(EditSession& session, std::span<const std::uint64_t> ids)
	{
		const EntityIds top = TopmostOf(session.GetDocument(), ids);
		const EditScope scope(session, "Delete " + Describe(session.GetDocument(), top));

		EntityIds all = session.GetDocument().GetSubtrees(top);

		// From behind: then none of those that are left has to move for it, nor when undone.
		std::sort(all.begin(), all.end(),
			[&document = session.GetDocument()](std::uint64_t a, std::uint64_t b)
			{
				return document.IndexOf(a) > document.IndexOf(b);
			});

		for (const std::uint64_t id : all)
		{
			session.Remove(id);
		}
	}

	UniqueNames::UniqueNames(const SceneDocument& document)
	{
		for (const EntityRecord& entity : document.GetEntities())
		{
			taken.insert(entity.Name);
		}
	}

	std::string UniqueNames::Take(std::string_view name)
	{
		if (taken.emplace(name).second)
		{
			return std::string(name);
		}

		// "Cube 7" counts on from "Cube".
		std::string base(name);
		const std::size_t digits = base.find_last_not_of("0123456789");

		if (digits != std::string::npos && digits + 1 < base.size() && base[digits] == ' ' && digits > 0)
		{
			base.resize(digits);
		}

		int& number = next.try_emplace(base, 2).first->second;

		for (;; ++number)
		{
			std::string candidate = base + " " + std::to_string(number);

			if (taken.insert(candidate).second)
			{
				return candidate;
			}
		}
	}

	std::string UniqueName(const SceneDocument& document, std::string_view name)
	{
		return UniqueNames(document).Take(name);
	}

	EntityIds DuplicateEntities(EditSession& session, std::span<const std::uint64_t> ids)
	{
		const EntityIds top = TopmostOf(session.GetDocument(), ids);
		const EditScope scope(session, "Duplicate " + Describe(session.GetDocument(), top));
		std::unordered_map<std::uint64_t, std::uint64_t> copies;
		std::vector<EntityRecord> records;
		EntityIds result;

		for (const std::uint64_t entity : session.GetDocument().GetSubtrees(top))
		{
			records.push_back(*session.GetDocument().Find(entity));
			copies[entity] = session.NewId();
		}

		const std::unordered_set<std::uint64_t> tops(top.begin(), top.end());
		UniqueNames names(session.GetDocument());

		for (EntityRecord& record : records)
		{
			const bool isTop = tops.contains(record.Id);
			// Behind the original (many: all of them behind everything); what is under it goes to
			// the end, where its order holds.
			const std::size_t index = isTop && top.size() <= 100 ? session.GetDocument().IndexOf(record.Id) + 1 : session.GetDocument().GetCount();
			Engine::RemapIds(record, copies);

			if (isTop)
			{
				record.Name = names.Take(record.Name);
				result.push_back(record.Id);
			}

			session.Put(std::move(record), index);
		}

		return result;
	}

	std::string CopyEntities(const SceneDocument& document, std::span<const std::uint64_t> ids)
	{
		SceneDocument part;
		part.Name = "Clipboard";

		for (const std::uint64_t id : TopmostOf(document, ids))
		{
			// Where it is in the world, as its parent stays behind.
			const EntityRecord* source = document.Find(id);
			const Placement world = source->Parent == 0 ? GetPlacement(*source) : ToPlacement(GetWorldMatrix(document, id));

			for (const std::uint64_t entity : document.GetSubtree(id))
			{
				EntityRecord record = *document.Find(entity);

				if (entity == id)
				{
					record.Parent = 0;
					SetPlacement(record, world);
				}

				part.Insert(std::move(record));
			}
		}

		return part.GetCount() == 0 ? std::string() : Engine::DumpSceneText(part);
	}

	EntityIds PasteEntities(EditSession& session, std::string_view text, std::uint64_t parent)
	{
		auto part = Engine::ParseSceneText(text);

		if (!part || part->GetCount() == 0)
		{
			return {};
		}

		part->RepairParents();
		const EditScope scope(session, "Paste");
		const glm::mat4 toParent = parent == 0 ? glm::mat4(1.0f) : glm::inverse(GetWorldMatrix(session.GetDocument(), parent));
		std::unordered_map<std::uint64_t, std::uint64_t> copies;
		EntityIds result;

		for (const EntityRecord& record : part->GetEntities())
		{
			copies[record.Id] = session.NewId();
		}

		for (EntityRecord record : part->GetEntities())
		{
			const bool top = record.Parent == 0;
			Engine::RemapIds(record, copies);

			if (top)
			{
				record.Parent = parent;
				record.Name = UniqueName(session.GetDocument(), record.Name);

				if (parent != 0)
				{
					const Placement placement = GetPlacement(record);
					SetPlacement(record, ToPlacement(toParent * placement.ToMatrix(), placement.Euler));
				}

				result.push_back(record.Id);
			}

			session.Put(std::move(record));
		}

		return result;
	}

	bool ReparentEntities(EditSession& session, std::span<const std::uint64_t> ids, std::uint64_t parent, std::uint64_t before)
	{
		const EntityIds top = TopmostOf(session.GetDocument(), ids);

		if (top.empty() || (parent != 0 && !session.GetDocument().Find(parent)))
		{
			return false;
		}

		for (const std::uint64_t id : top)
		{
			if (id == before || session.GetDocument().IsUnder(parent, id))
			{
				return false;
			}
		}

		const EditScope scope(session, "Move " + Describe(session.GetDocument(), top) + " in Tree");
		const glm::mat4 toParent = parent == 0 ? glm::mat4(1.0f) : glm::inverse(GetWorldMatrix(session.GetDocument(), parent));

		for (const std::uint64_t id : top)
		{
			EntityRecord record = *session.GetDocument().Find(id);

			if (record.Parent != parent)
			{
				const glm::mat4 world = GetWorldMatrix(session.GetDocument(), id);
				SetPlacement(record, ToPlacement(toParent * world, GetPlacement(record).Euler));
				record.Parent = parent;
				session.Put(std::move(record));
			}

			std::size_t index = session.GetDocument().GetCount();

			if (before != 0)
			{
				index = session.GetDocument().IndexOf(before);
				index -= session.GetDocument().IndexOf(id) < index ? 1 : 0; // It leaves its old place first.
			}

			session.Move(id, index);
		}

		return true;
	}

	void RenameEntity(EditSession& session, std::uint64_t id, std::string name)
	{
		const EditScope scope(session, "Rename to " + name);
		ForEachRecord(session, std::array{ id },
			[&](EntityRecord& record)
			{
				record.Name = name;
				return true;
			});
	}

	void SetEntityEnabled(EditSession& session, std::span<const std::uint64_t> ids, bool enabled)
	{
		const EditScope scope(session, (enabled ? "Enable " : "Disable ") + Describe(session.GetDocument(), ids));
		ForEachRecord(session, ids,
			[&](EntityRecord& record)
			{
				const bool changed = record.Enabled != enabled;
				record.Enabled = enabled;
				return changed;
			});
	}

	void SetEntityTags(EditSession& session, std::uint64_t id, std::vector<std::string> tags)
	{
		const EditScope scope(session, "Change Tags");
		ForEachRecord(session, std::array{ id },
			[&](EntityRecord& record)
			{
				record.Tags = tags;
				return true;
			});
	}

	void SetComponentField(EditSession& session, const Engine::TypeRegistry& types, std::span<const std::uint64_t> ids, std::string_view typeName,
		std::string_view field, const Value& value, bool merge)
	{
		const Engine::TypeDesc* type = types.Find(typeName);
		const Engine::FieldDesc* desc = type ? type->FindField(field) : nullptr;
		std::string key;

		if (merge)
		{
			key = std::string(typeName) + "." + std::string(field);

			for (const std::uint64_t id : ids)
			{
				key += "/" + std::to_string(id);
			}
		}

		const EditScope scope(session,
			"Change " + (desc ? type->GetFieldLabel(*desc) : std::string(field)) + " of " + Describe(session.GetDocument(), ids), std::move(key));
		ForEachRecord(session, ids,
			[&](EntityRecord& record)
			{
				ComponentRecord* component = record.Find(typeName);

				if (!component && type && type->Kind == Engine::TypeCategory::SceneSetting && record.Id == 0)
				{
					// Settings that were never touched are not in the file.
					record.Components.push_back(MakeComponent(*type));
					component = &record.Components.back();
				}

				if (!component)
				{
					return false;
				}

				Engine::UpgradeComponent(types, *component);
				Engine::SetField(component->Fields, field, value);
				return true;
			});
	}

	bool AddComponent(EditSession& session, const Engine::TypeRegistry& types, std::span<const std::uint64_t> ids, std::string_view typeName)
	{
		const Engine::TypeDesc* type = types.Find(typeName);

		if (!type || (type->Kind != Engine::TypeCategory::Component && type->Kind != Engine::TypeCategory::Behavior))
		{
			return false;
		}

		const EditScope scope(session, "Add " + type->GetLabel());
		bool added = false;
		ForEachRecord(session, ids,
			[&](EntityRecord& record)
			{
				if (record.Id == 0 || record.Find(typeName))
				{
					return false;
				}

				record.Components.push_back(MakeComponent(*type));
				added = true;
				return true;
			});
		return added;
	}

	void RemoveComponent(EditSession& session, std::span<const std::uint64_t> ids, std::string_view type)
	{
		const EditScope scope(session, "Remove " + std::string(type));
		ForEachRecord(session, ids,
			[&](EntityRecord& record)
			{
				return record.Remove(type);
			});
	}

	void ResetComponent(EditSession& session, const Engine::TypeRegistry& types, std::span<const std::uint64_t> ids, std::string_view typeName)
	{
		const Engine::TypeDesc* type = types.Find(typeName);

		if (!type)
		{
			return;
		}

		const EditScope scope(session, "Reset " + type->GetLabel());
		ForEachRecord(session, ids,
			[&](EntityRecord& record)
			{
				ComponentRecord* component = record.Find(typeName);

				if (component)
				{
					*component = MakeComponent(*type);
				}

				return component != nullptr;
			});
	}

	bool Matches(std::string_view text, std::string_view wanted)
	{
		return std::search(text.begin(), text.end(), wanted.begin(), wanted.end(),
				   [](unsigned char a, unsigned char b)
				   {
					   return std::tolower(a) == std::tolower(b);
				   }) != text.end();
	}

} // namespace SwimEditor
