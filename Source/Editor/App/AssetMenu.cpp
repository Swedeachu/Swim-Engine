#include "Editor/App/Editor.h"

#include "Engine/Platform/AtomicFile.h"
#include "Engine/Platform/Process.h"
#include "Engine/Platform/Window.h"
#include "Engine/SwimEngine.h"
#include "Engine/Systems/Animation/ChannelClip.h"
#include "Engine/Systems/SceneFile/SceneFile.h"

#include <algorithm>
#include <map>
#include <system_error>

// Files of the project: making them, their menu, their names, and putting them into a scene.
namespace SwimEditor
{

	using Engine::EntityRecord;
	using Engine::TypeCategory;
	using Engine::Value;
	using Swim::Platform::KeyCode;
	using Swim::Platform::PathFromUtf8;
	using Swim::Platform::PathToUtf8;

	namespace
	{

		std::string FolderOf(const std::string& path) { return path.substr(0, path.rfind('/')); }

		std::string NameOf(const std::string& path) { return path.substr(path.rfind('/') + 1); }

		std::string StemOf(const std::string& path)
		{
			const std::string name = NameOf(path);
			return name.substr(0, name.rfind('.'));
		}

		// Assets, Scenes and Source themselves have to be there.
		bool IsOwn(const std::string& path) { return path.starts_with("Assets/") || path.starts_with("Scenes/"); }

	} // namespace

	// --- Making -----------------------------------------------------------------------

	std::vector<Gui::MenuItem> Editor::MakeNewAssetMenu(const std::string& folder)
	{
		const auto later = [this, folder](auto action)
		{
			return std::function<void()>(
				[this, folder, action]
				{
					Defer(
						[this, folder, action]
						{
							assetFolder = folder; // What makes files makes them there.
							action();
						});
				});
		};
		std::vector<Gui::MenuItem> items{
			{ .Label = "Folder", .Symbol = Icon::Folder, .Action = later([this] { CreateFolder(); }) },
			{},
			{ .Label = "Scene", .Enabled = !playing, .Symbol = Icon::Scene, .Action = later([this] { CreateScene(); }) },
			{ .Label = "Prefab", .Enabled = !playing, .Symbol = Icon::Entity, .Action = later([this] { CreateEntityPrefab(); }) },
			{ .Label = "UI Prefab", .Enabled = !playing, .Symbol = Icon::Inspector, .Action = later([this] { CreateUiPrefab(); }) },
			{},
		};

		// A material, and what else has an ending of its own.
		for (const auto& type : types.GetTypes())
		{
			if (type->Kind == TypeCategory::Asset && !type->Options.File.empty())
			{
				items.push_back({ .Label = type->GetLabel(), .Symbol = type->Name == "Material" ? Icon::Material : Icon::Settings,
					.Action = later([this, name = type->Name] { CreateAsset(name); }) });
			}
		}

		items.push_back({ .Label = "Animation", .Symbol = Icon::Wave, .Action = later([this] { CreateAsset(std::string(Swim::Animation::ChannelClipExtension)); }) });

		for (const PluginAssetKind* kind : plugins.GetAssetKinds())
		{
			if (kind->Create)
			{
				items.push_back({ .Label = kind->Label.empty() ? kind->Extension : kind->Label, .Symbol = kind->Symbol,
					.Action = later([this, extension = kind->Extension] { CreateAsset(extension); }) });
			}
		}

		auto data = MakeDataMenu(folder);
		items.push_back({});
		items.push_back({ .Label = "Data", .Enabled = !data.empty(), .Symbol = Icon::Data, .Items = std::move(data) });
		return items;
	}

	void Editor::AssetMade(const std::string& path)
	{
		ScanAssets();
		assetFolder = FolderOf(path);
		assetFilter.clear();
		SelectAsset(path);
		StartRenamingAsset(path);
	}

	void Editor::CreateFolder()
	{
		const std::string path = NewFileName(assetFolder, "New Folder", {});
		std::error_code code;

		if (!std::filesystem::create_directories(project->Resolve(path), code))
		{
			Say("The folder could not be made: " + std::generic_category().message(code.value()), LogLevel::Error);
			return;
		}

		AssetMade(path);
	}

	void Editor::CreateScene()
	{
		// Scenes are found under Scenes only.
		const std::string path = NewFileName(assetFolder.starts_with("Scenes") ? assetFolder : std::string("Scenes"), "New Scene", Engine::SceneExtension);
		std::error_code code;
		std::filesystem::create_directories(project->Resolve(path).parent_path(), code);
		std::string error;

		if (!Engine::SaveSceneFile(project->Resolve(path), MakeNewScene(types, StemOf(path)), &error))
		{
			Say("The scene could not be made: " + error, LogLevel::Error);
			return;
		}

		AssetMade(path);
	}

	void Editor::CreateEntityPrefab()
	{
		const std::string path = NewFileName(assetFolder.starts_with("Assets") ? assetFolder : std::string("Assets"), "New Prefab", Engine::PrefabExtension);
		Engine::SceneDocument document;
		EntityRecord root = MakeEntity("New Prefab");
		root.Id = document.NewId();
		document.Name = root.Name;
		document.Insert(std::move(root));
		std::string error;

		if (!Engine::SaveSceneFile(project->Resolve(path), document, &error))
		{
			Say("The prefab could not be made: " + error, LogLevel::Error);
			return;
		}

		AssetMade(path);
	}

	std::string Editor::DuplicateAsset(const std::string& path)
	{
		const Asset* asset = FindAsset(path);

		if (!asset || !IsOwn(path))
		{
			Say(asset ? "Only files under Assets and Scenes can be duplicated." : "There is no file " + path + ".", LogLevel::Warning);
			return {};
		}

		// "Lamp 2" makes "Lamp 3".
		const std::string extension = asset->IsFolder ? std::string() : PathToUtf8(PathFromUtf8(path).extension());
		std::string stem = asset->IsFolder ? asset->Name : StemOf(path);
		const std::size_t last = stem.find_last_not_of("0123456789");

		if (last != std::string::npos && last + 1 < stem.size() && stem[last] == ' ' && last > 0)
		{
			stem.resize(last);
		}

		const std::string to = NewFileName(FolderOf(path), stem, extension);
		std::error_code code;

		if (const auto* edited = path.starts_with("Assets/") ? session.FindAsset(path.substr(7)) : nullptr)
		{
			// As it is being edited, not as it was saved.
			std::string error;

			if (!Swim::Platform::WriteFileAtomic(project->Resolve(to), Engine::DumpFields(*edited), &error))
			{
				Say(path + " could not be copied: " + error, LogLevel::Error);
				return {};
			}
		}
		else
		{
			std::filesystem::copy(project->Resolve(path), project->Resolve(to), std::filesystem::copy_options::recursive, code);
		}

		if (code)
		{
			Say(path + " could not be copied: " + std::generic_category().message(code.value()), LogLevel::Error);
			return {};
		}

		ScanAssets();
		return to;
	}

	// --- Names ------------------------------------------------------------------------

	void Editor::StartRenamingAsset(const std::string& path)
	{
		const Asset* asset = FindAsset(path);

		if (!asset || playing || !IsOwn(path))
		{
			return;
		}

		// Its name is written on its tile.
		if (assetFilter.empty())
		{
			assetFolder = FolderOf(path);
		}

		ShowPanel("Assets");
		renamingAsset = path;
		renameAssetText = asset->IsFolder ? asset->Name : StemOf(path);
		renameAssetFresh = true;
		renameAssetSeen = false;
	}

	bool Editor::AssetNameField(const Rect& area, const std::string& path)
	{
		if (renamingAsset != path)
		{
			return false;
		}

		if (std::exchange(renameAssetFresh, false))
		{
			gui.FocusText("Name");
		}

		const EditResult result = gui.TextField("Name", area, renameAssetText);

		if (result.Committed || (!gui.WantsText() && renameAssetSeen))
		{
			const Asset* asset = FindAsset(path);
			const std::string name = renameAssetText;
			const std::string to = FolderOf(path) + "/" + name + (asset && !asset->IsFolder ? PathToUtf8(PathFromUtf8(path).extension()) : std::string());

			if (result.Changed && asset && to != path)
			{
				Defer(
					[this, path, to, name]
					{
						std::string error = name.empty() || name.find_first_of("/\\:*?\"<>|") != std::string::npos || name.front() == '.' ? "That cannot be a file's name." : "";

						if (!error.empty() || !MoveProjectAsset(path, to, error))
						{
							Say(error, LogLevel::Error);
						}
					});
			}

			renamingAsset.clear();
		}

		renameAssetSeen = gui.WantsText();
		return true;
	}

	// --- The menu ---------------------------------------------------------------------

	void Editor::OpenAssetMenu(const std::string& path)
	{
		menuAsset = path;
		gui.PushRoot("AssetMenus");
		gui.OpenPopup("FileMenu", { gui.GetMouse().X, gui.GetMouse().Y, 0, 0 });
		gui.PopRoot();
	}

	void Editor::DrawAssetMenus()
	{
		gui.PushRoot("AssetMenus");
		const auto later = [this](auto action)
		{
			return std::function<void()>([this, action] { Defer(action); });
		};

		if (gui.IsPopupOpen("FileMenu"))
		{
			const Asset* asset = FindAsset(menuAsset);
			const bool own = asset && IsOwn(menuAsset);
			const std::string folder = asset && !asset->IsFolder ? FolderOf(menuAsset) : menuAsset;
			const bool isScene = menuAsset.ends_with(Engine::SceneExtension);
			const std::string extension = asset ? asset->Extension : std::string();
			const bool places = extension == Engine::PrefabExtension || extension == ".glb" || extension == ".gltf";
			std::vector<Gui::MenuItem> menu{
				{ .Label = "Create", .Enabled = !menuAsset.starts_with("Source"), .Symbol = Icon::Plus, .Items = MakeNewAssetMenu(folder) },
				{},
				{ .Label = "Open", .Enabled = asset != nullptr,
					.Action = later(
						[this]
						{
							if (const Asset* chosen = FindAsset(menuAsset))
							{
								OpenAsset(Asset(*chosen));
							}
						}) },
			};

			if (places)
			{
				menu.push_back({ .Label = "Put in the Scene", .Enabled = CanEdit(),
					.Action = later([this] { PlaceAsset(menuAsset, { GetViewFocus() - glm::vec3(0.0f, 0.5f, 0.0f), glm::vec3(0.0f), glm::vec3(1.0f) }, 0); }) });
			}

			if (isScene)
			{
				menu.push_back({ .Label = menuAsset == project->StartupScene ? "Default Scene" : "Set as Default Scene", .Enabled = menuAsset != project->StartupScene,
					.Checked = menuAsset == project->StartupScene, .Action = later([this] { SetDefaultScene(menuAsset); }) });
			}

			menu.insert(menu.end(),
				{
					{ .Label = "Show in Explorer", .Action = later([this] { ShowInExplorer(menuAsset); }) },
					{ .Label = "Copy Path", .Action = [this] { Swim::Platform::WindowSystem::SetClipboardText(menuAsset); } },
					{ .Label = "Find Uses", .Enabled = own, .Symbol = Icon::Search, .Action = later([this] { ShowUses(menuAsset); }) },
					{},
					{ .Label = "Rename", .Keys = "F2", .Enabled = own && !playing, .Action = later([this] { StartRenamingAsset(menuAsset); }) },
					{ .Label = "Duplicate", .Keys = "Ctrl+D", .Enabled = own,
						.Action = later(
							[this]
							{
								if (const std::string made = DuplicateAsset(menuAsset); !made.empty())
								{
									AssetMade(made);
								}
							}) },
					{ .Label = "Delete...", .Keys = "Del", .Enabled = own && MovedPath(scenePath, menuAsset, "x").empty(), .Symbol = Icon::Trash,
						.Action = later(
							[this]
							{
								selectedAsset = menuAsset;
								ShowDialog(Dialog::DeleteAsset);
							}) },
				});
			gui.Menu("FileMenu", menu);
		}

		if (std::exchange(usesFresh, false))
		{
			gui.OpenPopup("Uses", { usesAt.X, usesAt.Y, 0, 0 });
		}

		if (gui.IsPopupOpen("Uses"))
		{
			std::vector<Gui::MenuItem> menu{ { .Label = "Uses of " + NameOf(usesOf), .Enabled = false }, {} };

			if (!useSearch || !useSearch->Done.load(std::memory_order_acquire))
			{
				menu.push_back({ .Label = "Looking...", .Enabled = false });
			}
			else if (useSearch->Found.empty())
			{
				menu.push_back({ .Label = "Nothing in the project's saved files names it.", .Enabled = false });
			}
			else
			{
				for (const AssetUse& use : useSearch->Found)
				{
					menu.push_back({ .Label = NameOf(use.File) + "   " + use.Where, .Enabled = use.File.find('/') != std::string::npos, .Symbol = Icon::File,
						.Action = later(
							[this, file = use.File]
							{
								settings.Layout.Show("Assets");
								assetFolder = FolderOf(file);
								assetFilter.clear();
								SelectAsset(file);
							}) });
				}
			}

			gui.Menu("Uses", menu);
		}

		gui.PopRoot();
	}

	void Editor::ShowInExplorer(const std::string& path)
	{
		// The folder it is in: every system can open one.
		const Asset* asset = FindAsset(path);
		const auto file = project->Resolve(asset && asset->IsFolder ? path : FolderOf(path));
		std::string error;

		if (!Swim::Platform::OpenWithSystem(PathToUtf8(file), &error))
		{
			Say(PathToUtf8(file) + " could not be shown: " + error, LogLevel::Error);
		}
	}

	void Editor::ShowUses(const std::string& path)
	{
		usesOf = path;
		usesFresh = true;
		usesAt = gui.GetMouse();
		useSearch = std::make_shared<UseSearch>();
		engine.GetJobSystem()->ScheduleBlocking(
			[search = useSearch, copy = *project, path]
			{
				search->Found = FindAssetUses(copy, path);
				search->Done.store(true, std::memory_order_release);
			});
	}

	// --- Into the scene ---------------------------------------------------------------

	std::uint64_t Editor::PlaceAsset(const std::string& path, const Placement& placement, std::uint64_t parent)
	{
		if (!path.starts_with("Assets/") || !CanEdit())
		{
			return 0;
		}

		const std::string extension = PathToUtf8(PathFromUtf8(path).extension());

		if (extension == Engine::PrefabExtension)
		{
			if (path == scenePath)
			{
				Say("A prefab cannot be put into itself.", LogLevel::Warning);
				return 0;
			}

			if (parent == 0 && scenePath.ends_with(Engine::PrefabExtension))
			{
				const auto top = session.GetDocument().GetChildren(0);
				parent = top.empty() ? 0 : top.front(); // A prefab has one entity at the top.
			}

			const std::uint64_t id = PlacePrefab(session, prefabs, path.substr(7), placement, parent);

			if (id == 0)
			{
				Say(path + " cannot be read.", LogLevel::Error);
				return 0;
			}

			revealEntity = id;
			Select({ id });
			return id;
		}

		if (extension == ".glb" || extension == ".gltf")
		{
			EntityRecord record = MakeEntity(StemOf(path), placement);
			record.Components.push_back(MakeComponent(*types.Find("Model")));
			SetField(record.Components.back().Fields, "File", Value::MakeAsset(path.substr(7)));
			return Create(std::move(record), parent);
		}

		Say(extension == Engine::DataExtension ? "A data asset goes onto a field of the Inspector that takes one." : "Files of this kind cannot be put in a scene.");
		return 0;
	}

	void Editor::DropAssetOnEntity(const Rect& area, std::uint64_t id)
	{
		const DragPayload* drag = gui.GetDrag();

		if (!drag || drag->Type != "asset" || !CanEdit() || area.H <= 0.0f || !gui.IsHovered(area))
		{
			return;
		}

		const std::string path = drag->Data;

		if (!path.ends_with(Engine::PrefabExtension) && !path.ends_with(".glb") && !path.ends_with(".gltf"))
		{
			return;
		}

		id != 0 ? gui.Box(area, WithAlpha(Style::Accent, 0.2f), Style::Accent, 2.0f) : gui.Fill({ area.X + 4, area.Y, area.W - 8, 2 }, Style::Accent);

		if (gui.DropTarget(area, "asset") == 2)
		{
			// Under another it lies where that one is.
			Defer([this, path, id] { PlaceAsset(path, { id != 0 ? glm::vec3(0.0f) : GetViewFocus() - glm::vec3(0.0f, 0.5f, 0.0f), glm::vec3(0.0f), glm::vec3(1.0f) }, id); });
		}
	}

	std::vector<Gui::MenuItem> Editor::MakePrefabChoices(std::uint64_t parent)
	{
		std::vector<std::string> paths;
		CollectAssets(Engine::PrefabExtension, paths);
		std::map<std::string, std::vector<Gui::MenuItem>> folders;

		for (const std::string& path : paths)
		{
			folders[FolderOf(path)].push_back({ .Label = StemOf(path), .Enabled = path != scenePath, .Symbol = Icon::Entity,
				.Action = [this, path, parent]
				{
					Defer([this, path, parent] { PlaceAsset(path, { parent != 0 ? glm::vec3(0.0f) : GetViewFocus() - glm::vec3(0.0f, 0.5f, 0.0f), glm::vec3(0.0f), glm::vec3(1.0f) }, parent); });
				} });
		}

		if (folders.size() == 1)
		{
			return std::move(folders.begin()->second);
		}

		std::vector<Gui::MenuItem> items;

		for (auto& [folder, inside] : folders)
		{
			items.push_back({ .Label = folder == "Assets" ? folder : folder.substr(7), .Symbol = Icon::Folder, .Items = std::move(inside) });
		}

		return items;
	}

} // namespace SwimEditor
