#include "Editor/Core/Prefab.h"

#include "Engine/Platform/AtomicFile.h"
#include "Engine/Systems/Project/Project.h"
#include "Engine/Systems/SceneFile/SceneFile.h"

#include <algorithm>
#include <iostream>
#include <unordered_map>

namespace SwimEditor
{

	using Engine::ComponentRecord;
	using Engine::EntityRecord;
	using Engine::SceneDocument;
	using Engine::Value;
	using Engine::ValueKind;
	using Engine::ValueObject;
	using Engine::ValueList;
	using Ids = std::unordered_map<std::uint64_t, std::uint64_t>;

	namespace
	{

		// Entity references led over to other ids; what is not in the map becomes none.
		Value MapValue(const Value& value, const Ids& ids)
		{
			if (value.GetKind() == ValueKind::Entity)
			{
				const auto found = ids.find(value.AsEntity());
				return Value::MakeEntity(found == ids.end() ? 0 : found->second);
			}

			if (value.GetKind() == ValueKind::List)
			{
				auto items = value.GetList();

				for (Value& item : items)
				{
					item = MapValue(item, ids);
				}

				return Value::MakeList(std::move(items));
			}

			if (value.GetKind() == ValueKind::Object)
			{
				auto fields = value.GetFields();

				for (auto& field : fields)
				{
					field.Item = MapValue(field.Item, ids);
				}

				return Value::MakeObject(std::move(fields));
			}

			return value;
		}

		void MapFields(EntityRecord& record, const Ids& ids)
		{
			for (ComponentRecord& component : record.Components)
			{
				for (auto& field : component.Fields)
				{
					field.Item = MapValue(field.Item, ids);
				}
			}
		}

		void SetLink(EntityRecord& record, const PrefabLink& link)
		{
			record.Remove(PrefabLinkType);
			ComponentRecord component;
			component.Type = std::string(PrefabLinkType);
			SetField(component.Fields, "File", Value::MakeAsset(link.File));
			SetField(component.Fields, "Source", Value::MakeInt(static_cast<std::int64_t>(link.Source)));
			SetField(component.Fields, "Root", Value::MakeEntity(link.Root));
			record.Components.push_back(std::move(component));
		}

		// One instance in a document: which entity stands for which of the prefab.
		struct Instance
		{
			std::string File;
			std::uint64_t Root = 0;
			Ids FromSource;
		};

		std::vector<Instance> FindInstances(const SceneDocument& document)
		{
			std::vector<Instance> instances;
			std::unordered_map<std::uint64_t, std::size_t> byRoot;

			for (const EntityRecord& record : document.GetEntities())
			{
				if (const auto link = GetPrefabLink(record); link && link->Root == record.Id)
				{
					byRoot[record.Id] = instances.size();
					instances.push_back({ link->File, record.Id, { { link->Source, record.Id } } });
				}
			}

			if (!instances.empty())
			{
				for (const EntityRecord& record : document.GetEntities())
				{
					const auto link = GetPrefabLink(record);
					const auto found = link && link->Root != record.Id ? byRoot.find(link->Root) : byRoot.end();

					if (found != byRoot.end() && instances[found->second].File == link->File && document.IsUnder(record.Id, link->Root))
					{
						instances[found->second].FromSource.emplace(link->Source, record.Id);
					}
				}
			}

			return instances;
		}

		bool BelongsTo(const Instance& instance, const EntityRecord& record)
		{
			const auto link = GetPrefabLink(record);
			const auto found = link ? instance.FromSource.find(link->Source) : instance.FromSource.end();
			return found != instance.FromSource.end() && found->second == record.Id;
		}

		// The prefab's entity as it would be in the instance, without a link.
		EntityRecord Expected(const EntityRecord& source, const Ids& ids)
		{
			EntityRecord record = source;
			record.Remove(PrefabLinkType);
			MapFields(record, ids);
			return record;
		}

		bool IsPlace(std::string_view type, std::string_view field)
		{
			return type == "Transform" && (field == "Position" || field == "Rotation");
		}

		std::vector<std::string> Differences(const EntityRecord& record, const EntityRecord& expected, bool root)
		{
			std::vector<std::string> result;

			if (!root && record.Name != expected.Name)
			{
				result.push_back("Name");
			}

			if (record.Enabled != expected.Enabled)
			{
				result.push_back("Enabled");
			}

			if (record.Tags != expected.Tags)
			{
				result.push_back("Tags");
			}

			for (const ComponentRecord& component : record.Components)
			{
				if (component.Type == PrefabLinkType)
				{
					continue;
				}

				const ComponentRecord* other = expected.Find(component.Type);

				if (!other)
				{
					result.push_back("+" + component.Type);
					continue;
				}

				for (const auto& field : component.Fields)
				{
					const Value* value = Engine::FindField(other->Fields, field.Name);

					if ((!value || !(*value == field.Item)) && !(root && IsPlace(component.Type, field.Name)))
					{
						result.push_back(component.Type + "." + field.Name);
					}
				}
			}

			for (const ComponentRecord& component : expected.Components)
			{
				if (!record.Find(component.Type))
				{
					result.push_back("-" + component.Type);
				}
			}

			return result;
		}

		// `record` as the prefab has it, but for what is in `overrides`.
		EntityRecord Merge(const EntityRecord& record, EntityRecord expected, const std::set<std::string>& overrides, bool root)
		{
			expected.Id = record.Id;
			expected.Parent = record.Parent;
			expected.Name = root || overrides.contains("Name") ? record.Name : expected.Name;
			expected.Enabled = overrides.contains("Enabled") ? record.Enabled : expected.Enabled;
			expected.Tags = overrides.contains("Tags") ? record.Tags : expected.Tags;
			std::vector<ComponentRecord> components;

			// In the order the instance has them, so that nothing seems changed when nothing is.
			for (const ComponentRecord& component : record.Components)
			{
				const ComponentRecord* source = expected.Find(component.Type);

				if (component.Type == PrefabLinkType || (!source && overrides.contains("+" + component.Type)))
				{
					components.push_back(component);
				}
				else if (source)
				{
					ComponentRecord merged = *source;

					for (const auto& field : component.Fields)
					{
						if (overrides.contains(component.Type + "." + field.Name) || (root && IsPlace(component.Type, field.Name)))
						{
							SetField(merged.Fields, field.Name, field.Item);
						}
					}

					components.push_back(std::move(merged));
				}
			}

			for (const ComponentRecord& component : expected.Components)
			{
				if (!record.Find(component.Type) && !overrides.contains("-" + component.Type))
				{
					components.push_back(component);
				}
			}

			expected.Components = std::move(components);
			return expected;
		}

		std::set<std::string> ReadOverrides(const EntityRecord& record)
		{
			std::set<std::string> result;
			const ComponentRecord* link = record.Find(PrefabLinkType);

			if (const Value* list = link ? Engine::FindField(link->Fields, "Overrides") : nullptr)
			{
				for (const Value& item : list->GetList())
				{
					result.insert(item.AsString());
				}
			}

			return result;
		}

		std::set<std::uint64_t> ReadRemoved(const EntityRecord& root)
		{
			std::set<std::uint64_t> result;
			const ComponentRecord* link = root.Find(PrefabLinkType);

			if (const Value* list = link ? Engine::FindField(link->Fields, "Removed") : nullptr)
			{
				for (const Value& item : list->GetList())
				{
					result.insert(static_cast<std::uint64_t>(item.AsInt()));
				}
			}

			return result;
		}

		std::uint64_t RootOf(const SceneDocument& prefab)
		{
			for (const EntityRecord& record : prefab.GetEntities())
			{
				if (record.Parent == 0)
				{
					return record.Id;
				}
			}

			return 0;
		}

		// Makes the session's document the other one, by single records.
		void Replace(EditSession& session, const SceneDocument& wanted)
		{
			std::vector<std::uint64_t> gone;

			for (const EntityRecord& record : session.GetDocument().GetEntities())
			{
				if (!wanted.Find(record.Id))
				{
					gone.push_back(record.Id);
				}
			}

			for (const std::uint64_t id : gone)
			{
				session.Remove(id);
			}

			for (const EntityRecord& record : wanted.GetEntities())
			{
				const EntityRecord* now = session.GetDocument().Find(record.Id);

				if (!now)
				{
					// The session gives ids out itself: its count must be past every one used.
					while (session.GetDocument().GetNextId() <= record.Id)
					{
						session.NewId();
					}
				}

				if (!now || !(*now == record))
				{
					session.Put(record);
				}
			}
		}

		bool SetError(std::string* error, std::string text)
		{
			if (error)
			{
				*error = std::move(text);
			}

			return false;
		}

		// A prefab document of an entity's tree. `ids`: from the scene's ids to the prefab's, for
		// those that have one already; the others are given one.
		SceneDocument Extract(const SceneDocument& document, std::uint64_t root, Ids& ids, std::uint64_t nextId, const std::string& name,
			const SceneDocument* before)
		{
			SceneDocument prefab;
			prefab.Name = name;
			prefab.SetNextId(nextId);
			const auto tree = document.GetSubtree(root);

			for (const std::uint64_t id : tree)
			{
				if (!ids.contains(id))
				{
					ids[id] = prefab.NewId();
				}
			}

			for (const std::uint64_t id : tree)
			{
				EntityRecord record = *document.Find(id);
				const auto link = GetPrefabLink(record);
				const std::uint64_t source = ids[id];
				MapFields(record, ids);
				record.Id = source;
				record.Parent = id == root ? 0 : ids[record.Parent];
				const EntityRecord* old = before ? before->Find(source) : nullptr;

				if (before && (link || old))
				{
					// The link was to this prefab; one the prefab itself has to another stays.
					record.Remove(PrefabLinkType);

					if (const ComponentRecord* inner = old ? old->Find(PrefabLinkType) : nullptr)
					{
						record.Components.push_back(*inner);
					}
				}

				if (id == root)
				{
					auto placement = GetPlacement(record);
					placement.Position = glm::vec3(0.0f);
					placement.Euler = glm::vec3(0.0f);
					SetPlacement(record, placement);
					record.Name = name;
				}

				prefab.Insert(std::move(record));
			}

			return prefab;
		}

		std::string NameOf(const std::string& path)
		{
			return Swim::Platform::PathToUtf8(Swim::Platform::PathFromUtf8(path).stem());
		}

	} // namespace

	std::optional<PrefabLink> GetPrefabLink(const EntityRecord& record)
	{
		const ComponentRecord* component = record.Find(PrefabLinkType);

		if (!component)
		{
			return std::nullopt;
		}

		PrefabLink link;

		if (const Value* file = Engine::FindField(component->Fields, "File"))
		{
			link.File = file->AsString();
		}

		if (const Value* source = Engine::FindField(component->Fields, "Source"))
		{
			link.Source = static_cast<std::uint64_t>(source->AsInt());
		}

		if (const Value* root = Engine::FindField(component->Fields, "Root"))
		{
			link.Root = root->AsEntity();
		}

		return link;
	}

	std::uint64_t GetInstanceRoot(const SceneDocument& document, std::uint64_t id)
	{
		const EntityRecord* record = document.Find(id);
		const auto link = record ? GetPrefabLink(*record) : std::nullopt;

		if (!link || (link->Root != id && !document.IsUnder(id, link->Root)))
		{
			return 0;
		}

		const EntityRecord* root = document.Find(link->Root);
		const auto rootLink = root ? GetPrefabLink(*root) : std::nullopt;
		return rootLink && rootLink->Root == link->Root && rootLink->File == link->File ? link->Root : 0;
	}

	const SceneDocument* PrefabLibrary::Get(const std::string& path)
	{
		if (const auto found = prefabs.find(path); found != prefabs.end())
		{
			return found->second.get();
		}

		if (!loading.insert(path).second)
		{
			std::cerr << "[Prefab] " << path << " contains itself; the inner one is left as it is.\n";
			return nullptr;
		}

		std::string error;
		auto document = Engine::LoadSceneFile(assets / Swim::Platform::PathFromUtf8(path), &error);

		if (document && RootOf(*document) == 0)
		{
			error = "there is nothing in it";
			document.reset();
		}

		if (document)
		{
			Refresh(*document);
		}
		else
		{
			std::cerr << "[Prefab] " << path << " cannot be used: " << error << '\n';
		}

		loading.erase(path);
		auto& entry = prefabs[path];
		entry = document ? std::make_shared<const SceneDocument>(std::move(*document)) : nullptr;
		return entry.get();
	}

	bool PrefabLibrary::Write(const std::string& path, const SceneDocument& prefab, std::string* error)
	{
		SceneDocument stored = prefab;
		StoreOverrides(stored);
		const auto file = assets / Swim::Platform::PathFromUtf8(path);
		std::error_code code;
		std::filesystem::create_directories(file.parent_path(), code);

		if (!Engine::SaveSceneFile(file, stored, error))
		{
			return false;
		}

		prefabs.clear(); // Others may have this one in them.
		return true;
	}

	std::size_t PrefabLibrary::Refresh(SceneDocument& document)
	{
		std::size_t changed = 0;

		for (Instance& instance : FindInstances(document))
		{
			const auto kept = Get(instance.File) ? prefabs[instance.File] : nullptr;

			if (!kept || !document.Find(instance.Root))
			{
				continue; // It stays as it was saved.
			}

			const std::uint64_t sourceRoot = RootOf(*kept);
			const auto removed = ReadRemoved(*document.Find(instance.Root));
			// The root is the root, whatever id it once had.
			instance.FromSource[sourceRoot] = instance.Root;
			std::vector<const EntityRecord*> added;

			for (const std::uint64_t source : kept->GetSubtree(sourceRoot))
			{
				const EntityRecord* record = kept->Find(source);

				if (!instance.FromSource.contains(source) && !removed.contains(source) && instance.FromSource.contains(record->Parent))
				{
					instance.FromSource[source] = document.NewId();
					added.push_back(record);
				}
			}

			for (const EntityRecord* record : added)
			{
				EntityRecord copy = Expected(*record, instance.FromSource);
				copy.Id = instance.FromSource[record->Id];
				copy.Parent = instance.FromSource[record->Parent];
				SetLink(copy, { instance.File, record->Id, instance.Root });
				document.Insert(std::move(copy));
				++changed;
			}

			for (const auto& [source, id] : instance.FromSource)
			{
				EntityRecord* record = document.Find(id);
				const EntityRecord* from = kept->Find(source);

				if (!record || (source != sourceRoot && id == instance.Root))
				{
					continue;
				}

				if (!from)
				{
					// The prefab has it no more. What the scene put under it moves up.
					for (const std::uint64_t child : document.GetChildren(id))
					{
						document.Find(child)->Parent = record->Parent;
					}

					document.Remove(id);
					++changed;
					continue;
				}

				EntityRecord merged = Merge(*record, Expected(*from, instance.FromSource), ReadOverrides(*record), id == instance.Root);

				if (!(merged == *record))
				{
					*record = std::move(merged);
					++changed;
				}
			}
		}

		return changed;
	}

	void PrefabLibrary::StoreOverrides(SceneDocument& document)
	{
		std::set<std::uint64_t> valid;

		for (const Instance& instance : FindInstances(document))
		{
			const SceneDocument* prefab = Get(instance.File);

			for (const auto& [source, id] : instance.FromSource)
			{
				valid.insert(id);
				EntityRecord* record = document.Find(id);
				const EntityRecord* from = prefab ? prefab->Find(source) : nullptr;

				if (!from)
				{
					continue; // Not known now: what was written down stays.
				}

				ValueList overrides;

				for (std::string& name : Differences(*record, Expected(*from, instance.FromSource), id == instance.Root))
				{
					overrides.push_back(Value::MakeString(std::move(name)));
				}

				ComponentRecord& link = *record->Find(PrefabLinkType);
				RemoveField(link.Fields, "Overrides");
				RemoveField(link.Fields, "Removed");

				if (!overrides.empty())
				{
					SetField(link.Fields, "Overrides", Value::MakeList(std::move(overrides)));
				}

				if (id == instance.Root)
				{
					ValueList removed;

					for (const EntityRecord& other : prefab->GetEntities())
					{
						if (!instance.FromSource.contains(other.Id))
						{
							removed.push_back(Value::MakeInt(static_cast<std::int64_t>(other.Id)));
						}
					}

					if (!removed.empty())
					{
						SetField(link.Fields, "Removed", Value::MakeList(std::move(removed)));
					}
				}
			}
		}

		std::vector<std::uint64_t> stray;

		for (const EntityRecord& record : document.GetEntities())
		{
			if (record.Find(PrefabLinkType) && !valid.contains(record.Id))
			{
				stray.push_back(record.Id);
			}
		}

		for (const std::uint64_t id : stray)
		{
			document.Find(id)->Remove(PrefabLinkType);
		}
	}

	std::vector<std::string> PrefabLibrary::UpdateUsers(const std::string& path)
	{
		std::vector<std::string> done;
		std::vector<std::string> open{ path };
		std::set<std::string> seen{ path };

		while (!open.empty())
		{
			const std::string inner = std::move(open.back());
			open.pop_back();
			std::error_code code;

			for (std::filesystem::recursive_directory_iterator it(assets, code), end; !code && it != end; it.increment(code))
			{
				if (it->path().extension() != Swim::Platform::PathFromUtf8(Engine::PrefabExtension))
				{
					continue;
				}

				std::string other = Swim::Platform::PathToUtf8(it->path().lexically_relative(assets));
				std::replace(other.begin(), other.end(), '\\', '/');
				auto document = seen.contains(other) ? std::nullopt : Engine::LoadSceneFile(it->path());

				if (!document)
				{
					continue;
				}

				const auto instances = FindInstances(*document);

				if (std::none_of(instances.begin(), instances.end(), [&inner](const Instance& instance) { return instance.File == inner; }))
				{
					continue;
				}

				seen.insert(other);
				open.push_back(other);
				prefabs.clear();

				if (Refresh(*document) > 0 && Write(other, *document))
				{
					done.push_back(other);
				}
			}
		}

		prefabs.clear();
		return done;
	}

	std::vector<std::string> PrefabLibrary::RefreshScenes(const std::filesystem::path& folder, const std::vector<std::string>& users)
	{
		std::vector<std::string> done;
		std::error_code code;
		prefabs.clear();

		for (std::filesystem::recursive_directory_iterator it(folder, code), end; !code && it != end; it.increment(code))
		{
			auto document = it->path().extension() == Swim::Platform::PathFromUtf8(Engine::SceneExtension) ? Engine::LoadSceneFile(it->path()) : std::nullopt;

			if (!document)
			{
				continue;
			}

			const auto instances = FindInstances(*document);
			const bool uses = std::any_of(instances.begin(), instances.end(), [&users](const Instance& instance)
				{ return users.empty() || std::find(users.begin(), users.end(), instance.File) != users.end(); });

			if (!uses || Refresh(*document) == 0)
			{
				continue;
			}

			StoreOverrides(*document);

			if (Engine::SaveSceneFile(it->path(), *document))
			{
				done.push_back(Swim::Platform::PathToUtf8(it->path().filename()));
			}
		}

		return done;
	}

	std::vector<std::string> GetOverrides(PrefabLibrary& library, const SceneDocument& document, std::uint64_t id)
	{
		const std::uint64_t root = GetInstanceRoot(document, id);
		const auto link = root != 0 ? GetPrefabLink(*document.Find(id)) : std::nullopt;
		const SceneDocument* prefab = link ? library.Get(link->File) : nullptr;
		const EntityRecord* source = prefab ? prefab->Find(link->Source) : nullptr;

		if (!source)
		{
			return {};
		}

		Ids ids;

		for (const std::uint64_t part : document.GetSubtree(root))
		{
			if (const auto other = GetPrefabLink(*document.Find(part)); other && other->Root == root)
			{
				ids.emplace(other->Source, part);
			}
		}

		return Differences(*document.Find(id), Expected(*source, ids), id == root);
	}

	bool CreatePrefab(EditSession& session, PrefabLibrary& library, std::uint64_t root, const std::string& path, std::string* error)
	{
		if (!session.GetDocument().Find(root))
		{
			return SetError(error, "There is no such entity.");
		}

		if (const std::uint64_t outer = GetInstanceRoot(session.GetDocument(), root); outer != 0 && outer != root)
		{
			return SetError(error, "It is a part of another prefab's instance. Unlink that, or open the prefab.");
		}

		SceneDocument copy = session.GetDocument();
		library.StoreOverrides(copy);
		Ids ids;
		const SceneDocument prefab = Extract(copy, root, ids, 1, NameOf(path), nullptr);

		if (!library.Write(path, prefab, error))
		{
			return false;
		}

		const EditScope scope(session, "Create Prefab " + NameOf(path));

		for (const std::uint64_t id : session.GetDocument().GetSubtree(root))
		{
			EntityRecord record = *session.GetDocument().Find(id);
			SetLink(record, { path, ids[id], root });
			session.Put(std::move(record));
		}

		return true;
	}

	std::uint64_t PlacePrefab(EditSession& session, PrefabLibrary& library, const std::string& path, const Placement& placement, std::uint64_t parent)
	{
		const SceneDocument* prefab = library.Get(path);

		if (!prefab)
		{
			return 0;
		}

		const EditScope scope(session, "Place " + NameOf(path));
		const std::uint64_t sourceRoot = RootOf(*prefab);
		const auto tree = prefab->GetSubtree(sourceRoot);
		Ids ids;

		for (const std::uint64_t source : tree)
		{
			ids[source] = session.NewId();
		}

		for (const std::uint64_t source : tree)
		{
			EntityRecord record = Expected(*prefab->Find(source), ids);
			record.Id = ids[source];
			record.Parent = source == sourceRoot ? parent : ids[prefab->Find(source)->Parent];

			if (source == sourceRoot)
			{
				Placement place = GetPlacement(record);
				place.Position = placement.Position;
				place.Euler = placement.Euler;
				SetPlacement(record, place);
				record.Name = UniqueName(session.GetDocument(), NameOf(path));
			}

			SetLink(record, { path, source, ids[sourceRoot] });
			session.Put(std::move(record));
		}

		return ids[sourceRoot];
	}

	bool ApplyToPrefab(EditSession& session, PrefabLibrary& library, std::uint64_t root, std::string* error)
	{
		const SceneDocument& document = session.GetDocument();
		const auto link = GetInstanceRoot(document, root) == root ? GetPrefabLink(*document.Find(root)) : std::nullopt;
		const SceneDocument* old = link ? library.Get(link->File) : nullptr;

		if (!old)
		{
			return SetError(error, "Its prefab cannot be read.");
		}

		const SceneDocument before = *old;
		SceneDocument copy = document;
		library.StoreOverrides(copy); // Against the prefab as it was.
		Ids ids;

		for (const std::uint64_t id : copy.GetSubtree(root))
		{
			if (const auto part = GetPrefabLink(*copy.Find(id)); part && part->Root == root && before.Find(part->Source))
			{
				ids[id] = part->Source;
			}
		}

		// What was put under the instance becomes a part, unless it is a prefab's instance itself.
		SceneDocument prefab = Extract(copy, root, ids, before.GetNextId(), before.Find(RootOf(before))->Name, &before);
		prefab.Settings = before.Settings;

		if (!library.Write(link->File, prefab, error))
		{
			return false;
		}

		for (const auto& [id, source] : ids)
		{
			SetLink(*copy.Find(id), { link->File, source, root });
		}

		library.Refresh(copy);
		const EditScope scope(session, "Apply to Prefab " + NameOf(link->File));
		Replace(session, copy);
		return true;
	}

	std::size_t RefreshInstances(EditSession& session, PrefabLibrary& library)
	{
		SceneDocument copy = session.GetDocument();
		library.StoreOverrides(copy); // Against the prefabs as they were.
		library.Forget();
		const std::size_t changed = library.Refresh(copy);

		if (changed > 0)
		{
			const bool saved = !session.IsDirty();
			{
				const EditScope scope(session, "Follow Changed Prefab");
				Replace(session, copy);
			}

			if (saved)
			{
				session.MarkSaved(); // Opened again, its file gives the same.
			}
		}

		return changed;
	}

	void RevertToPrefab(EditSession& session, PrefabLibrary& library, std::uint64_t root)
	{
		SceneDocument copy = session.GetDocument();
		library.StoreOverrides(copy);

		for (const std::uint64_t id : copy.GetSubtree(root))
		{
			if (ComponentRecord* link = copy.Find(id)->Find(PrefabLinkType))
			{
				RemoveField(link->Fields, "Overrides");
				RemoveField(link->Fields, "Removed");
			}
		}

		library.Refresh(copy);
		const EditScope scope(session, "Revert to Prefab");
		Replace(session, copy);
	}

	void RevertOverride(EditSession& session, PrefabLibrary& library, std::uint64_t id, const std::string& name)
	{
		SceneDocument copy = session.GetDocument();
		library.StoreOverrides(copy);
		EntityRecord* record = copy.Find(id);
		ComponentRecord* link = record ? record->Find(PrefabLinkType) : nullptr;
		const Value* list = link ? Engine::FindField(link->Fields, "Overrides") : nullptr;

		if (!list)
		{
			return;
		}

		ValueList rest = list->GetList();
		std::erase_if(rest, [&name](const Value& item) { return item.AsString() == name; });
		SetField(link->Fields, "Overrides", Value::MakeList(std::move(rest)));
		library.Refresh(copy);
		const EditScope scope(session, "Revert " + name);
		Replace(session, copy);
	}

	void UnlinkPrefab(EditSession& session, std::uint64_t root)
	{
		const EditScope scope(session, "Unlink from Prefab");

		for (const std::uint64_t id : session.GetDocument().GetSubtree(root))
		{
			EntityRecord record = *session.GetDocument().Find(id);
			const auto link = GetPrefabLink(record);

			if (link && link->Root == root)
			{
				record.Remove(PrefabLinkType);
				session.Put(std::move(record));
			}
		}
	}

} // namespace SwimEditor
