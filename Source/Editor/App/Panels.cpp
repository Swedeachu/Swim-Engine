#include "Editor/App/Editor.h"
#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Platform/WindowSystem.h"
#include "Engine/SwimEngine.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iostream>
#include <utility>
#include <sstream>

// Entities, Assets, Console and History.
namespace SwimEditor
{

	using Engine::EntityRecord;
	using Swim::Platform::KeyCode;

	namespace
	{

		std::string JoinIds(const EntityIds& ids)
		{
			std::string text;

			for (const std::uint64_t id : ids)
			{
				text += std::to_string(id) + " ";
			}

			return text;
		}

		EntityIds SplitIds(const std::string& text)
		{
			std::istringstream stream(text);
			EntityIds ids;

			for (std::uint64_t id = 0; stream >> id;)
			{
				ids.push_back(id);
			}

			return ids;
		}

		Icon AssetIcon(std::string_view extension, bool folder)
		{
			if (folder)
			{
				return Icon::Folder;
			}

			if (extension == Engine::SceneExtension)
			{
				return Icon::Scene;
			}

			if (extension == Engine::MaterialExtension)
			{
				return Icon::Material;
			}

			if (extension == Engine::PrefabExtension)
			{
				return Icon::Entity;
			}

			if (extension == Swim::Animation::ChannelClipExtension)
			{
				return Icon::Wave;
			}

			if (extension == ".glb" || extension == ".gltf")
			{
				return Icon::Model;
			}

			return extension == ".cpp" || extension == ".h" || extension == ".txt" ? Icon::Code : Icon::File;
		}

	} // namespace

	// --- Entities ---------------------------------------------------------------------

	void Editor::BuildTree()
	{
		const auto& document = session.GetDocument();

		if (treeRevision == session.GetRevision() + 1)
		{
			return;
		}

		treeRevision = session.GetRevision() + 1;
		treeChildren.clear();

		for (const EntityRecord& record : document.GetEntities())
		{
			treeChildren[record.Parent].push_back(record.Id);
		}
	}

	void Editor::EntitiesPanel(Rect area)
	{
		BuildTree();
		const auto& document = session.GetDocument();
		Rect bar = area.CutTop(28).Inset(6, 4);
		const Rect plus = bar.CutRight(24);
		bar.CutRight(4);
		gui.LiveTextField("Search", bar, entityFilter, "Search", Icon::Search);

		if (gui.IconButton("Create", Icon::Plus, plus, "Create an entity", false, CanEdit()))
		{
			gui.OpenPopup("CreateMenu", plus);
		}

		gui.Menu("CreateMenu", MakeCreateMenu(0));

		// What is unfolded, as one list of rows.
		treeRows.clear();

		if (revealEntity != 0)
		{
			for (const EntityRecord* record = document.Find(revealEntity); record && record->Parent != 0; record = document.Find(record->Parent))
			{
				foldedEntities.erase(record->Parent);
			}
		}

		if (!entityFilter.empty())
		{
			for (const EntityRecord& record : document.GetEntities())
			{
				const bool byType = std::any_of(record.Components.begin(), record.Components.end(),
					[&](const auto& component)
					{
						return Matches(component.Type, entityFilter);
					});

				if (byType || Matches(record.Name, entityFilter))
				{
					treeRows.push_back({ record.Id, 0, false });
				}
			}
		}
		else
		{
			const auto add = [&](const auto& self, std::uint64_t parent, int depth) -> void
			{
				const auto children = treeChildren.find(parent);

				if (children == treeChildren.end())
				{
					return;
				}

				for (const std::uint64_t id : children->second)
				{
					const bool folder = treeChildren.contains(id);
					treeRows.push_back({ id, depth, folder });

					if (folder && !foldedEntities.contains(id))
					{
						self(self, id, depth + 1);
					}
				}
			};
			add(add, 0, 0);
		}

		EntityKeys();
		const float height = Style::RowHeight;
		const float total = static_cast<float>(treeRows.size()) * height + 30.0f;
		const Rect rows = gui.BeginScroll("List", area, total);
		const bool quiet = activePanel != "Entities";
		const DragPayload* drag = playing ? nullptr : gui.GetDrag();
		gui.PushId("Row");

		for (std::size_t i = 0; i < treeRows.size(); ++i)
		{
			const TreeRow line = treeRows[i];
			const Rect row{ rows.X, rows.Y + static_cast<float>(i) * height, rows.W, height };

			if (line.Id == revealEntity)
			{
				gui.ScrollTo(row.Y - height, row.Bottom() + height);
				revealEntity = 0;
			}

			if (row.Bottom() < area.Y || row.Y > area.Bottom())
			{
				continue;
			}

			const EntityRecord& record = *document.Find(line.Id);
			const bool selected = IsSelected(line.Id);
			const bool alive = document.IsEnabled(line.Id) && (!playing || !spawner || scene->IsValid(spawner->Find(line.Id)));
			// Its name first, for scripts; entities of one name are told apart by their number.
			gui.PushId(record.Name);
			gui.PushId(line.Id);
			Rect inner = row.Inset(4, 0);
			const Rect eye = inner.CutRight(20);
			inner.CutLeft(static_cast<float>(line.Depth) * 14.0f);
			const Rect arrow = inner.CutLeft(16);
			const bool over = gui.IsHovered(row);

			if (!playing && gui.Interact("Eye", eye).Clicked)
			{
				Defer(
					[this, id = line.Id, on = !record.Enabled]
					{
						SetEntityEnabled(session, std::array{ id }, on);
					});
			}

			if (line.Folder && gui.Interact("Arrow", arrow).Clicked)
			{
				if (foldedEntities.erase(line.Id) == 0)
				{
					foldedEntities.insert(line.Id);
				}
			}

			if (renaming == line.Id)
			{
				Rect field = inner;
				gui.DrawIcon(IconOf(record), field.CutLeft(16), Style::Accent);
				field.CutLeft(4);

				if (renameFresh)
				{
					gui.FocusText("Name");
					renameFresh = false;
				}

				const EditResult result = gui.TextField("Name", field, renameText);

				if (result.Committed || (!gui.WantsText() && renameSeen))
				{
					if (result.Changed && !renameText.empty())
					{
						Defer(
							[this, id = line.Id, name = renameText]
							{
								RenameEntity(session, id, name);
							});
					}

					renaming = 0;
				}

				renameSeen = gui.WantsText();
				gui.PopId();
				gui.PopId();
				continue;
			}

			gui.PopId();
			gui.PopId();
			gui.PushId(record.Name);
			const Interaction it = gui.Interact(std::to_string(line.Id), row);
			gui.PopId();

			if (selected)
			{
				gui.Fill(row, quiet ? Style::SelectionQuiet : Style::Selection);
				gui.Fill({ row.X, row.Y, 2, row.H }, Style::Accent);
			}
			else if (it.Hovered)
			{
				gui.Fill(row, Style::Header);
			}

			if (line.Folder)
			{
				gui.DrawIcon(foldedEntities.contains(line.Id) ? Icon::ChevronRight : Icon::ChevronDown, arrow,
					gui.IsHovered(arrow) ? Style::TextStrong : Style::TextDim, 14.0f);
			}

			gui.DrawIcon(IconOf(record), inner.CutLeft(16), !alive ? Style::TextFaint : selected ? Style::AccentBright : Style::TextDim);
			inner.CutLeft(5);
			gui.Text(record.Name, inner, !alive ? Style::TextFaint : selected ? Style::TextStrong : record.Find(PrefabLinkType) ? Style::AccentBright : Style::Text);

			if (!playing && (over || !record.Enabled))
			{
				gui.DrawIcon(record.Enabled ? Icon::Eye : Icon::EyeOff, eye, gui.IsHovered(eye) ? Style::TextStrong : Style::TextFaint, 14.0f);
			}

			if (it.DoubleClicked)
			{
				Defer([this] { FrameSelection(); });
			}
			else if (it.Clicked)
			{
				ClickEntity(line.Id, i);
			}

			if (it.RightClicked)
			{
				if (!selected)
				{
					Select({ line.Id });
				}

				gui.PopId();
				gui.OpenPopup("EntityMenu", { gui.GetMouse().X, gui.GetMouse().Y, 0, 0 });
				gui.PushId("Row");
			}

			if (it.DragStarted && !playing)
			{
				const EntityIds dragged = selected ? selection : EntityIds{ line.Id };
				gui.StartDrag({ "entity", JoinIds(dragged), dragged.size() == 1 ? record.Name : std::to_string(dragged.size()) + " entities" });
			}

			if (drag && drag->Type == "entity" && gui.IsHovered(row))
			{
				// Above, below or into it, by where on the row the pointer is.
				const float part = (gui.GetMouse().Y - row.Y) / row.H;
				const bool above = part < 0.28f && entityFilter.empty();
				const bool below = part > 0.72f && entityFilter.empty() && (!line.Folder || foldedEntities.contains(line.Id));
				const Rect mark = above ? Rect{ inner.X - 20, row.Y - 1, row.Right() - inner.X + 20, 2 }
					: below				? Rect{ inner.X - 20, row.Bottom() - 1, row.Right() - inner.X + 20, 2 }
										: row;
				above || below ? gui.Fill(mark, Style::Accent) : gui.Box(mark, WithAlpha(Style::Accent, 0.2f), Style::Accent, 2.0f);
				const std::string ids = drag->Data;

				if (gui.DropTarget(row, "entity") == 2)
				{
					std::uint64_t before = above ? line.Id : 0;

					if (below)
					{
						const auto& siblings = treeChildren[record.Parent];
						const auto next = std::find(siblings.begin(), siblings.end(), line.Id) + 1;
						before = next == siblings.end() ? 0 : *next;
					}

					Defer(
						[this, moved = SplitIds(ids), parent = above || below ? record.Parent : line.Id, before]
						{
							if (!ReparentEntities(session, moved, parent, before))
							{
								Say("An entity cannot be put under itself.", LogLevel::Warning);
							}
							else if (!moved.empty())
							{
								revealEntity = moved.front();
							}
						});
				}
			}
			else if (drag && drag->Type == "asset" && !drag->Data.ends_with(Engine::MaterialExtension))
			{
				DropAssetOnEntity(row, line.Id);
			}
			else if (drag && drag->Type == "asset" && drag->Data.ends_with(Engine::MaterialExtension) && record.Find("Mesh") && gui.IsHovered(row))
			{
				gui.Box(row, WithAlpha(Style::Accent, 0.2f), Style::Accent, 2.0f);
				const std::string path = drag->Data;

				if (gui.DropTarget(row, "asset") == 2)
				{
					Defer(
						[this, path, id = line.Id]
						{
							GiveMaterial(id, path);
						});
				}
			}
		}

		gui.PopId();

		// The empty part under the rows: lets go of the selection, and takes entities to the top.
		const float end = rows.Y + static_cast<float>(treeRows.size()) * height;
		const Rect rest{ area.X, std::max(end, area.Y), area.W, std::max(0.0f, area.Bottom() - std::max(end, area.Y)) };
		const Interaction nothing = gui.Interact("Nothing", rest);

		if (nothing.Clicked)
		{
			Select({});
		}

		if (nothing.RightClicked)
		{
			gui.OpenPopup("CreateHere", { gui.GetMouse().X, gui.GetMouse().Y, 0, 0 });
		}

		if (gui.IsPopupOpen("CreateHere"))
		{
			gui.Menu("CreateHere", MakeCreateMenu(0));
		}

		DropAssetOnEntity(rest, 0);

		if (drag && drag->Type == "entity" && rest.H > 0.0f && gui.IsHovered(rest))
		{
			const std::string ids = drag->Data;
			gui.Fill({ rest.X + 4, rest.Y, rest.W - 8, 2 }, Style::Accent);

			if (gui.DropTarget(rest, "entity") == 2)
			{
				Defer(
					[this, moved = SplitIds(ids)]
					{
						ReparentEntities(session, moved, 0);
					});
			}
		}

		gui.EndScroll(total);
		EntityMenu("EntityMenu");
	}

	void Editor::ClickEntity(std::uint64_t id, std::size_t row)
	{
		if (gui.IsControl())
		{
			EntityIds next = selection;
			const auto found = std::find(next.begin(), next.end(), id);

			if (found != next.end())
			{
				next.erase(found);
			}
			else
			{
				next.push_back(id);
			}

			selectionAnchor = id;
			Select(std::move(next));
			return;
		}

		if (gui.IsShift())
		{
			const auto anchor = std::find_if(treeRows.begin(), treeRows.end(),
				[this](const TreeRow& line)
				{
					return line.Id == selectionAnchor;
				});

			if (anchor != treeRows.end())
			{
				const auto other = static_cast<std::size_t>(anchor - treeRows.begin());
				EntityIds next;

				for (std::size_t i = std::min(row, other); i <= std::max(row, other); ++i)
				{
					next.push_back(treeRows[i].Id);
				}

				Select(std::move(next));
				return;
			}
		}

		selectionAnchor = id;
		Select({ id });
	}

	void Editor::EntityKeys()
	{
		if (activePanel != "Entities" || treeRows.empty() || gameHasInput)
		{
			return;
		}

		const auto current = std::find_if(treeRows.begin(), treeRows.end(),
			[this](const TreeRow& line)
			{
				return !selection.empty() && line.Id == selection.back();
			});
		const auto choose = [&](std::uint64_t id)
		{
			revealEntity = id;
			selectionAnchor = id;
			Select({ id });
		};

		if (gui.Shortcut(KeyCode::Down))
		{
			choose(current == treeRows.end() ? treeRows.front().Id : current + 1 == treeRows.end() ? current->Id : (current + 1)->Id);
		}
		else if (gui.Shortcut(KeyCode::Up))
		{
			choose(current == treeRows.end() ? treeRows.back().Id : current == treeRows.begin() ? current->Id : (current - 1)->Id);
		}
		else if (current != treeRows.end() && gui.Shortcut(KeyCode::Right))
		{
			foldedEntities.erase(current->Id);
		}
		else if (current != treeRows.end() && gui.Shortcut(KeyCode::Left))
		{
			if (current->Folder && !foldedEntities.contains(current->Id))
			{
				foldedEntities.insert(current->Id);
			}
			else if (const std::uint64_t parent = session.GetDocument().Find(current->Id)->Parent)
			{
				choose(parent);
			}
		}
	}

	void Editor::EntityMenu(std::string_view popup)
	{
		if (!gui.IsPopupOpen(popup))
		{
			return;
		}

		const auto later = [this](auto action)
		{
			return std::function<void()>(
				[this, action]
				{
					Defer(action);
				});
		};
		const bool one = selection.size() == 1;
		const bool under = std::any_of(selection.begin(), selection.end(),
			[this](std::uint64_t id)
			{
				return session.GetDocument().Find(id)->Parent != 0;
			});
		std::vector<Gui::MenuItem> items{
			{ .Label = "Create Child", .Enabled = !playing && one, .Symbol = Icon::Plus, .Items = MakeCreateMenu(selection.empty() ? 0 : selection.front()) },
			{ .Label = "Put at the Top", .Enabled = !playing && under, .Action = later([this] { ReparentEntities(session, selection, 0); }) },
			{},
			{ .Label = "Look at", .Keys = "F", .Action = later([this] { FrameSelection(); }) },
			{ .Label = "Rename", .Keys = "F2", .Enabled = !playing && one, .Action = later([this] { StartRenaming(); }) },
			{ .Label = "Duplicate", .Keys = "Ctrl+D", .Enabled = !playing, .Action = later([this] { DuplicateSelection(); }) },
			{ .Label = "Copy", .Keys = "Ctrl+C", .Action = later([this] { CopySelection(false); }) },
			{ .Label = "Paste", .Keys = "Ctrl+V", .Enabled = !playing, .Action = later([this] { PasteClipboard(); }) },
			{},
			{ .Label = "Delete", .Keys = "Del", .Enabled = !playing, .Symbol = Icon::Trash,
				.Action = later(
					[this]
					{
						activePanel = "Entities";
						DeleteSelection();
					}) },
		};

		if (one)
		{
			items.push_back({});

			for (auto& item : MakePrefabMenu(selection.front()))
			{
				items.push_back(std::move(item));
			}
		}

		gui.Menu(popup, items);
	}

	void Editor::StartRenaming()
	{
		if (activePanel == "Assets" && !selectedAsset.empty() && !playing)
		{
			if (selectedAsset.starts_with("Assets/") || selectedAsset.starts_with("Scenes/"))
			{
				StartRenamingAsset(selectedAsset);
			}
		}
		else if (selection.size() == 1 && !playing)
		{
			renameNext = selection.front();
			revealEntity = renameNext;
			ShowPanel("Entities");
		}
	}

	void Editor::GiveMaterial(std::uint64_t id, const std::string& path)
	{
		if (path.starts_with("Assets/"))
		{
			SetComponentField(session, types, std::array{ id }, "Mesh", "Material", Engine::Value::MakeAsset(path.substr(7)), false);
		}
	}

	// --- Assets -----------------------------------------------------------------------

	Color Editor::MaterialColor(const std::string& path)
	{
		if (const auto* edited = path.starts_with("Assets/") ? session.FindAsset(path.substr(7)) : nullptr)
		{
			const auto* color = FindField(*edited, "BaseColor");
			const auto parts = color ? color->AsVector({ 0.6f, 0.6f, 0.6f, 1.0f }) : std::array<float, 4>{ 0.6f, 0.6f, 0.6f, 1.0f };
			return { parts[0], parts[1], parts[2], 1.0f };
		}

		const auto known = materialColors.find(path);

		if (known != materialColors.end())
		{
			return known->second;
		}

		Color result{ 0.6f, 0.6f, 0.6f, 1.0f };

		if (path.starts_with("Assets/"))
		{
			if (const auto fields = content.LoadFields(path.substr(7)))
			{
				const auto* color = FindField(*fields, "BaseColor");
				const auto parts = color ? color->AsVector({ 0.6f, 0.6f, 0.6f, 1.0f }) : std::array<float, 4>{ 0.6f, 0.6f, 0.6f, 1.0f };
				result = { parts[0], parts[1], parts[2], 1.0f };
			}
		}

		return materialColors[path] = result;
	}

	float Editor::FolderRows(Rect& area, const Asset& folder, int depth)
	{
		float height = 0.0f;

		for (const Asset& asset : folder.Children)
		{
			if (!asset.IsFolder)
			{
				continue;
			}

			const bool deeper = std::any_of(asset.Children.begin(), asset.Children.end(),
				[](const Asset& child)
				{
					return child.IsFolder;
				});
			const Rect row = area.CutTop(Style::RowHeight);
			height += row.H;
			Rect inner = row.Inset(4, 0);
			inner.CutLeft(static_cast<float>(depth) * 14.0f);
			const Rect arrow = inner.CutLeft(16);
			gui.PushId(asset.Path);
			float& open = gui.State("Open", depth == 0 ? 1.0f : 0.0f);

			if (deeper && gui.Interact("Arrow", arrow).Clicked)
			{
				open = open > 0.0f ? 0.0f : 1.0f;
			}

			const Interaction it = gui.Interact("Folder", row);
			const bool current = assetFolder == asset.Path;
			DropOnFolder(asset, row);

			if (current)
			{
				gui.Fill(row, activePanel == "Assets" ? Style::Selection : Style::SelectionQuiet);
			}
			else if (it.Hovered)
			{
				gui.Fill(row, Style::Header);
			}

			if (deeper)
			{
				gui.DrawIcon(open > 0.0f ? Icon::ChevronDown : Icon::ChevronRight, arrow, Style::TextDim, 14.0f);
			}

			gui.DrawIcon(current ? Icon::FolderOpen : Icon::Folder, inner.CutLeft(16), current ? Style::AccentBright : Style::TextDim);
			inner.CutLeft(5);
			gui.Text(asset.Name, inner, current ? Style::TextStrong : Style::Text);

			if (it.RightClicked)
			{
				OpenAssetMenu(asset.Path);
			}

			if (it.Clicked)
			{
				Defer(
					[this, path = asset.Path]
					{
						assetFolder = path;
						assetFilter.clear();
					});
			}

			const bool unfolded = open > 0.0f;
			gui.PopId();

			if (unfolded)
			{
				height += FolderRows(area, asset, depth + 1);
			}
		}

		return height;
	}

	void Editor::DropOnFolder(const Asset& folder, const Rect& area)
	{
		const DragPayload* drag = gui.GetDrag();

		if (folder.IsFolder && !playing && drag && drag->Type == "entity" && folder.Path.starts_with("Assets") && gui.IsHovered(area))
		{
			// An entity becomes a prefab in it.
			gui.Box(area, WithAlpha(Style::Accent, 0.2f), Style::Accent, 2.0f);

			if (const EntityIds dragged = SplitIds(drag->Data); gui.DropTarget(area, "entity") == 2 && dragged.size() == 1)
			{
				Defer([this, id = dragged.front(), path = folder.Path] { MakePrefab(id, path); });
			}

			return;
		}

		if (!folder.IsFolder || playing || !drag || drag->Type != "asset" || !gui.IsHovered(area))
		{
			return;
		}

		gui.Box(area, WithAlpha(Style::Accent, 0.2f), Style::Accent, 2.0f);
		const std::string from = drag->Data;
		const std::string to = folder.Path + from.substr(from.rfind('/'));

		if (gui.DropTarget(area, "asset") == 2 && to != from)
		{
			Defer(
				[this, from, to]
				{
					if (std::string error; !MoveProjectAsset(from, to, error))
					{
						Say(error, LogLevel::Error);
					}
				});
		}
	}

	void Editor::SetDefaultScene(const std::string& path)
	{
		if (!project || !path.ends_with(Engine::SceneExtension))
		{
			return;
		}

		project->StartupScene = path;
		std::string error;
		project->Save(&error) ? Say("The project opens and the game starts with " + path + ".") : Say("Not saved: " + error, LogLevel::Error);
	}

	void Editor::OpenAsset(const Asset& asset)
	{
		if (asset.IsFolder)
		{
			assetFolder = asset.Path;
			assetFilter.clear();
		}
		else if (asset.Extension == Engine::SceneExtension)
		{
			WhenSaved(
				[this, path = asset.Path]
				{
					OpenScene(path);
				});
		}
		else if (plugins.OpenAsset(asset.Path, asset.Extension))
		{
		}
		else if (AssetIcon(asset.Extension, false) == Icon::Code)
		{
			OpenSource({ Swim::Platform::PathToUtf8(project->Resolve(asset.Path)), 1, 0 });
		}
		else if (HasStage(asset.Extension) && asset.Path.starts_with("Assets/"))
		{
			OpenStage(asset.Path);
		}
	}

	bool Editor::AssetThumbnail(const Rect& area, const Asset& asset)
	{
		if (!asset.IsFolder)
		{
			return thumbnails.Tile(area, asset.Path);
		}

		// The first few things in it that can be seen, or one from each of its folders.
		const auto find = [](const auto& self, const Asset& child, int depth) -> const Asset*
		{
			if (!child.IsFolder)
			{
				const PreviewKind kind = GetPreviewKind(child.Extension);
				return kind == PreviewKind::Picture || kind == PreviewKind::Material || kind == PreviewKind::Model || kind == PreviewKind::Prefab ? &child : nullptr;
			}

			for (std::size_t i = 0; depth > 0 && i < std::min<std::size_t>(child.Children.size(), 12); ++i)
			{
				if (const Asset* found = self(self, child.Children[i], depth - 1))
				{
					return found;
				}
			}

			return nullptr;
		};
		std::vector<std::string> inside;

		for (std::size_t i = 0; i < std::min<std::size_t>(asset.Children.size(), 40) && inside.size() < 4; ++i)
		{
			if (const Asset* found = find(find, asset.Children[i], 3))
			{
				inside.push_back(found->Path);
			}
		}

		return thumbnails.FolderTile(area, inside);
	}

	void Editor::AssetsPanel(Rect area)
	{
		Rect bar = area.CutTop(28).Inset(6, 4);
		const Rect search = bar.CutRight(std::min(220.0f, bar.W * 0.4f));
		bar.CutRight(6);

		const Rect createButton = bar.CutLeft(24);

		if (gui.IconButton("Create", Icon::Plus, createButton, "Create") && !assetFolder.starts_with("Source"))
		{
			gui.OpenPopup("CreateAsset", createButton);
		}

		if (gui.IsPopupOpen("CreateAsset"))
		{
			gui.Menu("CreateAsset", MakeNewAssetMenu(assetFolder));
		}

		if (gui.IconButton("New Folder", Icon::Folder, bar.CutLeft(24), "New folder"))
		{
			Defer([this] { CreateFolder(); });
		}

		bar.CutLeft(8);

		// Where we are, each part a way back.
		std::string path;
		std::istringstream parts(assetFolder);
		gui.PushId("Path");

		for (std::string part; std::getline(parts, part, '/');)
		{
			if (!path.empty())
			{
				gui.DrawIcon(Icon::ChevronRight, bar.CutLeft(14), Style::TextFaint, 14.0f);
				path += '/';
			}

			path += part;
			const Rect place = bar.CutLeft(gui.MeasureText(part) + 8);
			const Interaction it = gui.Interact(path, place);
			gui.Text(part, place, path == assetFolder ? Style::TextStrong : it.Hovered ? Style::AccentBright : Style::TextDim, Align::Center);

			if (it.Clicked)
			{
				Defer([this, path] { assetFolder = path; });
			}
		}

		gui.PopId();
		gui.LiveTextField("Search", search, assetFilter, "Search all", Icon::Search);
		gui.Fill(area.CutTop(1), Style::Border);

		// Folders, a splitter, and what is in the chosen one.
		float& width = gui.State("Folders", 190.0f);
		width = std::clamp(width, 90.0f, std::max(90.0f, area.W - 160.0f));
		Rect left = area.CutLeft(width);
		const Rect splitter = area.CutLeft(5);
		const Interaction drag = gui.Interact("Splitter", splitter);
		gui.Fill(Rect{ splitter.X + 2, splitter.Y, 1, splitter.H }, drag.Held || drag.Hovered ? Style::Accent : Style::Border);

		if (drag.Hovered || drag.Held)
		{
			gui.SetCursor(Swim::Platform::CursorShape::ResizeHorizontal);
		}

		width += drag.Dragging ? drag.Delta.X : 0.0f;
		gui.PushId("Tree");
		Rect rows = gui.BeginScroll("Folders", left, foldersHeight);
		foldersHeight = FolderRows(rows, assets, 0);
		gui.EndScroll(foldersHeight);
		gui.PopId();

		std::vector<const Asset*> shown;

		if (!assetFilter.empty())
		{
			const auto collect = [&](const auto& self, const Asset& folder) -> void
			{
				for (const Asset& asset : folder.Children)
				{
					if (Matches(asset.Name, assetFilter))
					{
						shown.push_back(&asset);
					}

					self(self, asset);
				}
			};
			collect(collect, assets);
		}
		else if (const Asset* folder = FindAsset(assetFolder))
		{
			for (const Asset& asset : folder->Children)
			{
				shown.push_back(&asset);
			}
		}
		else
		{
			Defer([this] { assetFolder = "Assets"; });
		}

		constexpr float tileW = 104.0f;
		constexpr float tileH = 112.0f;
		const int columns = std::max(1, static_cast<int>((area.W - 14.0f) / tileW));
		const float total = std::ceil(static_cast<float>(shown.size()) / static_cast<float>(columns)) * tileH + 12.0f;
		const Rect tiles = gui.BeginScroll("Files", area, total);

		if (shown.empty())
		{
			gui.Text(assetFilter.empty() ? "Empty. Drop files on the window to copy them here." : "Nothing by that name.", area, Style::TextFaint, Align::Center);
		}

		gui.PushId("File");
		const bool quiet = activePanel != "Assets";

		for (std::size_t i = 0; i < shown.size(); ++i)
		{
			const Asset& asset = *shown[i];
			const Rect tile{ tiles.X + 7 + static_cast<float>(i % static_cast<std::size_t>(columns)) * tileW,
				tiles.Y + 6 + static_cast<float>(i / static_cast<std::size_t>(columns)) * tileH, tileW - 6, tileH - 4 };

			if (tile.Bottom() < area.Y || tile.Y > area.Bottom())
			{
				continue;
			}

			const Interaction it = gui.Interact(asset.Path, tile);
			const bool selected = selectedAsset == asset.Path;
			DropOnFolder(asset, tile);

			if (selected)
			{
				gui.Box(tile, quiet ? Style::SelectionQuiet : Style::Selection, Style::Accent, 4.0f);
			}
			else if (it.Hovered)
			{
				gui.Fill(tile, Style::Header, 4.0f);
			}

			const Rect picture{ tile.X + 5, tile.Y + 5, tile.W - 10, 72 };

			if (asset.Extension == Engine::DataExtension)
			{
				gui.DrawIcon(Icon::Data, picture, GetDataColor(GetAssetType(asset.Path)), 44.0f);
			}
			else if (!AssetThumbnail(picture, asset))
			{
				const PluginAssetKind* added = asset.IsFolder ? nullptr : plugins.FindAssetKind(asset.Extension);
				gui.DrawIcon(added ? added->Symbol : AssetIcon(asset.Extension, asset.IsFolder), picture,
					asset.IsFolder ? Style::AccentDeep : asset.Extension == Engine::SceneExtension ? Style::Accent : Style::TextDim, 44.0f);
			}

			if (asset.Path == project->StartupScene)
			{
				gui.DrawIcon(Icon::Play, { picture.Right() - 19, picture.Bottom() - 19, 18, 18 }, Style::AccentBright, 18.0f);
			}

			// The two lines under it: the name without its ending, broken where it must be.
			const std::size_t dot = asset.IsFolder ? std::string::npos : asset.Name.rfind('.');
			const std::string name = asset.Name.substr(0, dot);
			if (!AssetNameField({ tile.X + 1, tile.Y + 76, tile.W - 2, 20 }, asset.Path))
			{
				gui.Text(name, { tile.X + 3, tile.Y + 79, tile.W - 6, 16 }, selected ? Style::TextStrong : Style::Text, Align::Center, Style::SmallSize);
			}

			const std::string dataType = GetDataTypeName(asset.Path);
			const std::string ending = !dataType.empty() ? dataType : asset.IsFolder ? std::string("folder") : dot == std::string::npos ? std::string() : asset.Name.substr(dot + 1);
			gui.Text(ending, { tile.X + 3, tile.Y + 92, tile.W - 6, 14 }, Style::TextFaint, Align::Center, 10.0f);
			gui.Tooltip(tile, asset.Path == project->StartupScene ? asset.Path + "\nThe default scene: the project opens with it, and the game starts there." : asset.Path);

			if (it.DoubleClicked)
			{
				Defer([this, asset] { OpenAsset(asset); });
			}
			else if (it.Clicked)
			{
				SelectAsset(asset.Path);
			}

			if (it.DragStarted)
			{
				gui.StartDrag({ "asset", asset.Path, asset.Name });
			}

			if (it.RightClicked)
			{
				SelectAsset(asset.Path);
				OpenAssetMenu(asset.Path);
			}
		}

		gui.PopId();

		const Interaction nothing = gui.Interact("Nothing", area);

		if (nothing.Clicked)
		{
			SelectAsset({});
		}
		else if (nothing.RightClicked && !gui.HasPopup()) // Not on a tile.
		{
			OpenAssetMenu(assetFolder);
		}

		if (const DragPayload* drag = playing ? nullptr : gui.GetDrag(); drag && drag->Type == "entity")
		{
			// An entity let go among the files becomes a prefab.
			const EntityIds dragged = SplitIds(drag->Data);

			if (gui.IsHovered(area))
			{
				gui.Box(area, WithAlpha(Style::Accent, 0.08f), Style::Accent, 0.0f, 2.0f);
			}

			if (gui.DropTarget(area, "entity") == 2 && dragged.size() == 1)
			{
				Defer([this, id = dragged.front()] { MakePrefab(id, assetFolder); });
			}
		}

		gui.EndScroll(total);
		DrawAssetMenus();
	}

	// --- Console ----------------------------------------------------------------------

	void Editor::ConsolePanel(Rect area)
	{
		Rect bar = area.CutTop(28).Inset(6, 4);

		if (gui.Button("Clear", bar.CutLeft(52)))
		{
			Defer(
				[this]
				{
					log.Clear();
					selectedLine = -1;
				});
		}

		bar.CutLeft(8);
		constexpr Icon icons[3] = { Icon::Info, Icon::Warning, Icon::Error };
		const Color colors[3] = { Style::AccentBright, Style::Warning, Style::Danger };
		constexpr const char* names[3] = { "Info", "Warnings", "Errors" };

		for (int i = 0; i < 3; ++i)
		{
			const std::string count = std::to_string(log.GetCount(static_cast<LogLevel>(i)));
			Rect button = bar.CutLeft(28.0f + gui.MeasureText(count));
			bar.CutLeft(4);
			const Interaction it = gui.Interact(names[i], button);
			gui.Box(button, showLevels[i] ? Style::Raised : Style::Panel, it.Hovered ? Style::Accent : Style::Border, Style::Radius);
			gui.Tooltip(button, names[i]);
			button = button.Inset(4, 0);
			gui.DrawIcon(icons[i], button.CutLeft(16), showLevels[i] ? colors[i] : Style::TextFaint, 14.0f);
			gui.Text(count, button, showLevels[i] ? Style::Text : Style::TextFaint, Align::Right);
			showLevels[i] = showLevels[i] != it.Clicked;
		}

		bar.CutLeft(6);
		gui.LiveTextField("Search", bar.CutRight(std::min(240.0f, bar.W)), consoleFilter, "Filter", Icon::Search);
		Rect input = area.CutBottom(28).Inset(6, 4);
		gui.TextField("Command", input, consoleInput, "Engine command, then Enter (try: help)", Icon::ChevronRight);

		if (gui.KeyPressed(KeyCode::Enter) && !gui.WantsText() && !consoleInput.empty())
		{
			Defer(
				[this, line = std::exchange(consoleInput, {})]
				{
					bool ok = false;
					RunCommand(line, ok);
					consoleFollows = true;
				});
		}

		const auto& lines = log.GetLines();

		// The whole of the chosen line, wrapped.
		if (selectedLine >= 0 && selectedLine < static_cast<std::int64_t>(lines.size()))
		{
			const LogLine& line = lines[static_cast<std::size_t>(selectedLine)];
			const auto place = FindSourcePlace(line.Text);
			const float height = std::min(area.H * 0.45f, gui.TextBlock(line.Text, { 0, 0, area.W - (place ? 120.0f : 20.0f), 1000 }, Style::Text, Style::FontSize, Font::Mono, false) + 12);
			Rect detail = area.CutBottom(place ? std::max(height, 32.0f) : height);
			gui.Fill(detail, Style::Header);

			if (place)
			{
				Rect side = detail.CutRight(100);

				if (gui.Button("Open File", side.CutTop(30).Inset(6, 4)))
				{
					Defer([this, place = *place] { OpenSource(place); });
				}
			}

			gui.Fill({ detail.X, detail.Y, detail.W, 1 }, Style::BorderStrong);
			gui.PushClip(detail);
			gui.TextBlock(line.Text, detail.Inset(10, 6), Style::Text, Style::FontSize, Font::Mono);
			gui.PopClip();
		}

		shownLines.clear();

		for (std::size_t i = 0; i < lines.size(); ++i)
		{
			if (showLevels[static_cast<int>(lines[i].Level)] && (consoleFilter.empty() || Matches(lines[i].Text, consoleFilter)))
			{
				shownLines.push_back(i);
			}
		}

		constexpr float height = 18.0f;
		const float total = static_cast<float>(shownLines.size()) * height + 4.0f;
		float& offset = gui.State("Lines", 0.0f);
		const float bottom = std::max(0.0f, total - area.H);

		if (gui.GetWheel() != 0.0f && gui.IsHovered(area))
		{
			consoleFollows = gui.GetWheel() < 0.0f && offset + 60.0f >= bottom;
		}

		if (consoleFollows)
		{
			offset = bottom;
		}

		const Rect rows = gui.BeginScroll("Lines", area, total);
		gui.PushId("Line");
		const auto first = static_cast<std::size_t>(std::max(0.0f, (area.Y - rows.Y) / height));

		for (std::size_t i = first; i < shownLines.size(); ++i)
		{
			const Rect row{ rows.X, rows.Y + static_cast<float>(i) * height, rows.W, height };

			if (row.Y > area.Bottom())
			{
				break;
			}

			const LogLine& line = lines[shownLines[i]];
			const auto level = static_cast<int>(line.Level);
			const Interaction it = gui.Interact(std::to_string(shownLines[i]), row);
			const bool selected = selectedLine == static_cast<std::int64_t>(shownLines[i]);

			if (selected || it.Hovered)
			{
				gui.Fill(row, selected ? Style::SelectionQuiet : Style::Header);
			}

			if (it.DoubleClicked)
			{
				if (const auto place = FindSourcePlace(line.Text))
				{
					Defer([this, place = *place] { OpenSource(place); });
				}
			}
			else if (it.Clicked)
			{
				const std::int64_t clicked = selected ? -1 : static_cast<std::int64_t>(shownLines[i]);
				Defer(
					[this, clicked]
					{
						selectedLine = clicked;
						consoleFollows = false;
					});
			}

			Rect inner = row.Inset(6, 0);
			gui.DrawIcon(icons[level], inner.CutLeft(16), colors[level], 14.0f);
			inner.CutLeft(4);
			gui.Text(line.Time, inner.CutLeft(58), Style::TextFaint, Align::Left, Style::SmallSize, Font::Mono);

			if (line.Count > 1)
			{
				const std::string count = std::to_string(line.Count);
				const Rect tag = inner.CutRight(gui.MeasureText(count, Style::SmallSize) + 12);
				gui.Fill(tag.Inset(0, 2), Style::AccentDeep, 7.0f);
				gui.Text(count, tag, Style::TextStrong, Align::Center, Style::SmallSize);
				inner.CutRight(6);
			}

			const std::string_view text(line.Text);
			gui.Text(text.substr(0, std::min(text.find('\n'), std::size_t{ 400 })), inner,
				line.Level == LogLevel::Info ? Style::Text : colors[level], Align::Left, Style::SmallSize, Font::Mono);
		}

		gui.PopId();
		gui.EndScroll(total);
	}

	// --- History ----------------------------------------------------------------------

	void Editor::HistoryPanel(Rect area)
	{
		const auto& history = session.GetHistory();
		const std::size_t position = session.GetPosition();
		const float total = static_cast<float>(history.size() + 1) * Style::RowHeight;
		Rect rows = gui.BeginScroll("Steps", area, total);

		if (historySeen != position)
		{
			historySeen = position;
			const float y = rows.Y + static_cast<float>(position) * Style::RowHeight;
			gui.ScrollTo(y, y + Style::RowHeight);
		}

		for (std::size_t i = 0; i <= history.size(); ++i)
		{
			Rect row = rows.CutTop(Style::RowHeight);

			if (row.Bottom() < area.Y || row.Y > area.Bottom())
			{
				continue;
			}

			const Interaction it = playing ? Interaction{} : gui.Interact(std::to_string(i), row);

			if (i == position)
			{
				gui.Fill(row, Style::SelectionQuiet);
				gui.Fill({ row.X, row.Y, 2, row.H }, Style::Accent);
			}
			else if (it.Hovered)
			{
				gui.Fill(row, Style::Header);
			}

			gui.Text(i == 0 ? std::string_view("Opened") : std::string_view(history[i - 1].Label), row.Inset(10, 0),
				i > position ? Style::TextFaint : i == position ? Style::TextStrong : Style::Text);

			if (it.Clicked)
			{
				Defer([this, i] { session.GoTo(i); });
			}
		}

		gui.EndScroll(total);
	}

} // namespace SwimEditor
