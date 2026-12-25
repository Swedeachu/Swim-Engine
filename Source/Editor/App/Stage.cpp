#include "Editor/App/Editor.h"

#include "Editor/Core/EditOperations.h"
#include "Editor/Core/Recovery.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/SceneFile/SceneFile.h"
#include "Engine/SwimEngine.h"

#include <algorithm>
#include <iostream>
#include <utility>

// One prefab or one asset by itself: a double click in the assets opens it over the scene, which
// waits below as it is, with its history and what is not saved, until one goes back.
namespace SwimEditor
{

	using Engine::EntityRecord;
	using Engine::Value;
	using Swim::Platform::PathFromUtf8;
	using Swim::Platform::PathToUtf8;

	namespace
	{

		bool IsOneOf(std::string_view extension, std::initializer_list<std::string_view> list)
		{
			return std::find(list.begin(), list.end(), extension) != list.end();
		}

		std::string ExtensionOf(const std::string& path)
		{
			std::string extension = PathToUtf8(PathFromUtf8(path).extension());
			std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return extension;
		}

	} // namespace

	bool Editor::HasUnsaved() const
	{
		return session.IsDirty() || std::any_of(stages.begin(), stages.end(), [](const Stage& stage) { return stage.Session.IsDirty(); });
	}

	bool Editor::HasStage(std::string_view extension)
	{
		return AnimationDesk::IsClip(extension) || IsOneOf(extension, { Engine::PrefabExtension, Engine::MaterialExtension, ".glb", ".gltf", ".png", ".jpg", ".jpeg", ".tga", ".bmp", ".hdr", ".wav", ".ogg",
									  ".mp3", ".flac" });
	}

	void Editor::OpenStage(const std::string& path)
	{
		if (path == shownAsset || path == scenePath)
		{
			return;
		}

		if (playing)
		{
			Stop();
		}

		// It is open further down already: back to it.
		if (std::any_of(stages.begin(), stages.end(), [&](const Stage& stage) { return stage.ScenePath == path; }))
		{
			AskToLeave(
				[this, path]
				{
					LeaveStage();
					OpenStage(path);
				});
			return;
		}

		// Assets stand side by side, not one on the other. And what was changed in materials here
		// has to be in their files before something else shows them.
		if (!shownAsset.empty() || (session.IsDirty() && !session.GetAssets().empty()))
		{
			AskToLeave(
				[this, path]
				{
					if (!shownAsset.empty())
					{
						LeaveStage();
					}

					ShowStage(path);
				});
			return;
		}

		ShowStage(path);
	}

	void Editor::ShowStage(const std::string& path)
	{
		if (path.ends_with(Engine::PrefabExtension))
		{
			OpenScene(path); // Read on a helper thread; FinishOpening puts it on top.
			return;
		}

		PushStage();
		shownAsset = path;
		scenePath.clear();
		session.Open({});
		selection.clear();
		nextSelection.reset();
		selectedAsset = path;
		view = LookFrom({ 1.6f, 1.1f, 2.6f }, glm::vec3(0.0f));
		viewTarget.reset();
		framePrefab = IsOneOf(ExtensionOf(path), { ".glb", ".gltf" });
		settings.Layout.Show("Scene");

		if (AnimationDesk::IsClip(path))
		{
			animation.Opened();
		}
	}

	void Editor::PushStage()
	{
		if (autosaveJob)
		{
			engine.GetJobSystem()->Wait(autosaveJob);
			autosaveJob = {};
		}

		KeepWork(); // The copy for a crash is of what waits, from here on.
		SaveViewCamera();
		Stage stage;
		stage.Session = std::exchange(session, EditSession());
		stage.ScenePath = std::exchange(scenePath, {});
		stage.Prefabs = std::exchange(prefabs, PrefabLibrary(project->GetAssetsFolder()));
		stage.View = view;
		stage.Selection = std::exchange(selection, {});
		stage.Folded = std::exchange(foldedEntities, {});
		stages.push_back(std::move(stage));
		ListenToSession();
		splinePoints.clear();
	}

	void Editor::ListenToSession()
	{
		session.SetListener(
			[this](const ChangeSet& changes)
			{
				OnChanged(changes);
			});
	}

	void Editor::DropStages()
	{
		stages.clear();
		shownAsset.clear();
	}

	void Editor::LeaveStage()
	{
		if (stages.empty())
		{
			return;
		}

		if (playing)
		{
			Stop();
		}

		SaveViewCamera();
		animation.Closed();
		const std::string from = std::exchange(shownAsset, {});
		contentStale = contentStale || !session.GetAssets().empty(); // Edits that may not have been saved.
		Stage stage = std::move(stages.back());
		stages.pop_back();
		session = std::move(stage.Session);
		ListenToSession();
		scenePath = std::move(stage.ScenePath);
		prefabs = std::move(stage.Prefabs);
		view = stage.View;
		viewTarget.reset();
		framePrefab = false;
		selection = std::move(stage.Selection);
		foldedEntities = std::move(stage.Folded);
		nextSelection.reset();
		selectedAsset.clear();
		splinePoints.clear();
		autosavedRevision = session.GetRevision() - 1;
		lastAutosave = seconds;
		ChangeSet all;
		all.Everything = true;
		OnChanged(all);

		// Its copies here follow what was saved.
		if (const std::size_t changed = RefreshInstances(session, prefabs); changed > 0)
		{
			Say(std::to_string(changed) + (changed == 1 ? " entity follows" : " entities follow") + " the changed prefab.");
		}
	}

	void Editor::AskToLeave(std::function<void()> action)
	{
		if (!session.IsDirty())
		{
			action();
			return;
		}

		dialogAction = std::move(action);
		ShowDialog(Dialog::Unsaved);
	}

	void Editor::GoBack()
	{
		AskToLeave([this] { LeaveStage(); });
	}

	bool Editor::SaveShownAsset()
	{
		std::string error;

		for (const auto& [path, fields] : session.GetAssets())
		{
			const auto target = project->Resolve("Assets/" + path);

			if (target.empty() || !Swim::Platform::WriteFileAtomic(target, AnimationDesk::IsClip(path) ? AnimationDesk::GetText(fields) : Engine::DumpFields(fields), &error))
			{
				Say("Not saved: " + error, LogLevel::Error);
				return false;
			}
		}

		session.MarkSaved();
		materialColors.clear();
		Say("Saved " + shownAsset + ".");
		return true;
	}

	// --- What an asset is shown with ---------------------------------------------------

	void Editor::SpawnShownAsset()
	{
		const std::string extension = ExtensionOf(shownAsset);
		const std::string path = shownAsset.substr(7);
		Engine::SceneDocument stage = MakeNewScene(types, "Preview");

		for (const std::uint64_t id : stage.GetChildren(0))
		{
			if (stage.Find(id)->Find("Camera"))
			{
				stage.Remove(id);
			}
		}

		const auto add = [&](const char* name, const char* type, std::vector<std::pair<const char*, Value>> fields, const Placement& at)
		{
			EntityRecord record = MakeEntity(name, at);
			record.Id = stage.NewId();
			record.Components.push_back(MakeComponent(*types.Find(type)));

			for (auto& [field, value] : fields)
			{
				SetField(record.Components.back().Fields, field, value);
			}

			stage.Insert(std::move(record));
		};

		if (extension == Engine::MaterialExtension)
		{
			// Something round, something with edges, something flat.
			add("Ball", "Mesh", { { "Shape", Value::MakeEnum("Sphere") }, { "Material", Value::MakeAsset(path) } }, { glm::vec3(0.0f), glm::vec3(0.0f), glm::vec3(1.6f) });
			add("Box", "Mesh", { { "Shape", Value::MakeEnum("Cube") }, { "Material", Value::MakeAsset(path) } },
				{ { 1.7f, -0.3f, -0.9f }, { 0.0f, 30.0f, 0.0f }, glm::vec3(1.0f) });
			add("Floor", "Mesh", { { "Shape", Value::MakeEnum("Plane") }, { "Material", Value::MakeAsset(path) } },
				{ { 0.0f, -0.81f, 0.0f }, glm::vec3(0.0f), glm::vec3(6.0f) });
		}
		else if (AnimationDesk::IsClip(extension))
		{
			add("Floor", "Mesh", { { "Shape", Value::MakeEnum("Plane") } }, { glm::vec3(0.0f), glm::vec3(0.0f), glm::vec3(12.0f) });
		}
		else if (extension == ".glb" || extension == ".gltf")
		{
			add("Model", "Model", { { "File", Value::MakeAsset(path) } }, { glm::vec3(0.0f), glm::vec3(0.0f), glm::vec3(1.0f) });
		}

		shownEntities.clear();

		for (const EntityRecord& record : stage.GetEntities())
		{
			shownEntities.push_back(record.Id);
		}

		spawner->SpawnAll(stage);
	}

	// True: the asset is no scene, and all of the picture was drawn here.
	bool Editor::ShownAssetView(const Rect& area)
	{
		const std::string extension = ExtensionOf(shownAsset);

		if (IsOneOf(extension, { ".png", ".jpg", ".jpeg", ".tga", ".bmp", ".hdr" }))
		{
			gui.Fill(area, Style::Window);
			const auto picture = content.GetPicture(shownAsset.substr(7));

			if (!picture)
			{
				gui.Text(content.GetPendingCount() > 0 ? "Reading..." : "It cannot be read: see the console.", area, Style::TextDim, Align::Center);
				return true;
			}

			// Squares behind it, for what can be seen through.
			const float aspect = static_cast<float>(picture->Width) / static_cast<float>(std::max(1u, picture->Height));
			const Rect room = area.Inset(28, 34);
			const float width = std::min(room.W, room.H * aspect);
			const Rect place = room.Center(width, width / aspect);
			gui.PushClip(place);
			gui.Fill(place, Hex(0x2a2d33));
			constexpr float square = 12.0f;

			for (int y = 0; static_cast<float>(y) * square < place.H; ++y)
			{
				for (int x = y % 2; static_cast<float>(x) * square < place.W; x += 2)
				{
					gui.Fill({ place.X + static_cast<float>(x) * square, place.Y + static_cast<float>(y) * square, square, square }, Hex(0x3a3e46));
				}
			}

			gui.PopClip();
			gui.Image(place, picture->Texture, aspect);
			gui.Text(std::to_string(picture->Width) + " x " + std::to_string(picture->Height), { area.X, area.Bottom() - 30, area.W, 22 }, Style::Text, Align::Center);
			return true;
		}

		if (IsOneOf(extension, { ".wav", ".ogg", ".mp3", ".flac" }))
		{
			gui.Fill(area, Style::Window);
			thumbnails.Sound(area.Center(std::min(area.W - 48.0f, 1100.0f), std::min(area.H - 80.0f, 420.0f)), shownAsset);
			return true;
		}

		return false;
	}

	void Editor::StageBar(Rect& bar)
	{
		if (stages.empty())
		{
			return;
		}

		const Stage& below = stages.back();
		const std::string back = below.ScenePath.empty() ? std::string("Untitled") : PathToUtf8(PathFromUtf8(below.ScenePath).stem());
		const float width = gui.MeasureText(back) + 40.0f;
		const Rect place = bar.CutLeft(width);
		bar.CutLeft(8);

		if (gui.Button("< " + back, place, true, true))
		{
			Defer([this] { GoBack(); });
		}

		gui.Tooltip(place, "Back to what was open before. It is as you left it.");
		const std::string title = (shownAsset.empty() ? "Prefab  " : "Asset  ") + GetSceneTitle() + (session.IsDirty() ? " *" : "");
		gui.Text(title, bar.CutLeft(gui.MeasureText(title) + 14.0f), Style::AccentBright);
	}

} // namespace SwimEditor
