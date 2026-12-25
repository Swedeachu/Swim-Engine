#include "Editor/App/Editor.h"
#include "Editor/App/EditorScene.h"

#include "Editor/Core/AssetRefs.h"
#include "Editor/Core/Picture.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Runtime/EngineStateMachine.h"
#include "Engine/Systems/Scene/SceneSystem.h"
#include "Engine/Systems/SceneFile/SceneFile.h"
#include "Engine/SwimEngine.h"

#include <cctype>
#include <chrono>
#include <iostream>
#include <thread>

// Scene files coming in off the main thread, files that get another name, the scenes a game
// goes to while it plays, prefabs in the editor, and the projects' pictures for the launcher.
namespace SwimEditor
{

	using Engine::EntityRecord;
	using Swim::Platform::KeyCode;
	using Swim::Platform::PathFromUtf8;
	using Swim::Platform::PathToUtf8;

	// --- Opening ----------------------------------------------------------------------

	bool Editor::OpenScene(const std::string& path)
	{
		if (playing)
		{
			Stop();
		}

		FinishOpening(true); // One after the other.
		openProblem.clear();

		if (path.empty())
		{
			DropStages();
			scenePath.clear();
			prefabs = PrefabLibrary(project->GetAssetsFolder());
			session.Open(MakeNewScene(types, "Untitled"));
			SceneOpened();
			return true;
		}

		const auto file = project->Resolve(path);

		if (file.empty())
		{
			openProblem = path + " is not in the project.";
			Say(openProblem, LogLevel::Error);
			return false;
		}

		opening = std::make_shared<Opening>();
		opening->Path = path;
		opening->Since = seconds;
		opening->Prefabs = PrefabLibrary(project->GetAssetsFolder());
		opening->Job = engine.GetJobSystem()->ScheduleBlocking(
			[target = opening, file]
			{
				target->Document = Engine::LoadSceneFile(file, &target->Error);

				if (target->Document)
				{
					target->Changed = target->Prefabs.Refresh(*target->Document);
				}

				target->Done.store(true, std::memory_order_release);
			});
		return true;
	}

	void Editor::FinishOpening(bool wait)
	{
		if (!opening)
		{
			return;
		}

		if (wait)
		{
			engine.GetJobSystem()->Wait(opening->Job);
		}

		if (!opening->Done.load(std::memory_order_acquire))
		{
			return;
		}

		const auto done = std::exchange(opening, nullptr);

		if (!done->Document)
		{
			openProblem = done->Path + " could not be opened: " + done->Error;
			Say(openProblem, LogLevel::Error);
			dialogText = done->Path + " could not be opened.\n\n" + done->Error;
			ShowDialog(Dialog::Message);

			if (session.GetDocument().GetCount() == 0)
			{
				scenePath.clear();
				session.Open(MakeNewScene(types, "Untitled"));
				SceneOpened();
			}

			return;
		}

		Engine::UpgradeDocument(types, *done->Document);

		if (done->Path.ends_with(Engine::PrefabExtension))
		{
			PushStage(); // What was open waits below.
		}
		else
		{
			DropStages();
		}

		shownAsset.clear();
		scenePath = done->Path;
		prefabs = std::move(done->Prefabs);
		session.Open(std::move(*done->Document));
		std::cout << "[Editor] Opened " << scenePath << " (" << session.GetDocument().GetCount() << " entities)\n";
		SceneOpened();
	}

	void Editor::SceneOpened()
	{
		contentStale = true; // Edits to materials belonged to the session before.
		selection.clear();
		nextSelection.reset();
		selectedAsset.clear();
		autosavedRevision = session.GetRevision();
		lastAutosave = seconds;
		previewAt = seconds + 3.0;
		LoadViewCamera();
	}

	// --- The scenes of a running game --------------------------------------------------

	void Editor::RegisterProjectScenes()
	{
		// Game code goes to another scene by its path ("scene Scenes/Two.swimscene"), as it does
		// in an exported game.
		auto& system = *engine.GetSceneSystem();
		std::vector<std::string> paths;
		CollectAssets(Engine::SceneExtension, paths);

		for (const std::string& path : paths)
		{
			if (registeredScenes.insert(path).second)
			{
				system.RegisterScene<EditorScene>(path, path, *this);
			}
		}
	}

	void Editor::ChoosePlayedScene(const std::string& entered)
	{
		if (!playing || startPlaying)
		{
			playedPath.clear();
			playedDocument.reset();
			enteredScene = entered;
			return;
		}

		if (entered == enteredScene)
		{
			return; // The same one from the start again.
		}

		enteredScene = entered;
		playedPath.clear();
		playedDocument.reset();

		if (entered == "Editor" || entered == scenePath)
		{
			return; // As it is being edited.
		}

		std::string error;
		auto document = Engine::LoadSceneFile(project->Resolve(entered), &error);

		if (!document)
		{
			Say("The game went to " + entered + ", which could not be opened: " + error, LogLevel::Error);
			playedDocument.emplace();
		}
		else
		{
			PrefabLibrary(project->GetAssetsFolder()).Refresh(*document);
			Engine::UpgradeDocument(types, *document);
			playedDocument = std::move(document);
			Say("The game went to " + entered + ".");
		}

		playedPath = entered;
	}

	// --- Files with another name -------------------------------------------------------

	bool Editor::MoveProjectAsset(const std::string& from, const std::string& to, std::string& error)
	{
		if (playing)
		{
			error = "Stop the game first.";
			return false;
		}

		if (autosaveJob)
		{
			engine.GetJobSystem()->Wait(autosaveJob);
			autosaveJob = {};
		}

		AssetMove result;

		if (!MoveAsset(*project, from, to, result, &error))
		{
			return false;
		}

		// Scenes have their paths under the project, assets theirs under Assets.
		const bool isAsset = from.starts_with("Assets/");
		const auto renamed = [&](std::string& path)
		{
			if (std::string moved = MovedPath(path, from, to); !moved.empty())
			{
				path = std::move(moved);
			}
		};
		const std::string before = project->StartupScene;
		renamed(project->StartupScene);
		renamed(scenePath);
		renamed(selectedAsset);
		renamed(assetFolder);
		bool saveProject = before != project->StartupScene;

		for (std::string& path : project->AlwaysExport)
		{
			std::string full = "Assets/" + path;
			renamed(full);
			saveProject = saveProject || full.substr(7) != path;
			path = full.substr(7);
		}

		if (saveProject && !project->Save(&error))
		{
			Say("The project file could not be written: " + error, LogLevel::Error);
		}

		if (isAsset)
		{
			const std::string oldPath = from.substr(7);
			const std::string newPath = to.substr(7);
			prefabs.Forget();
			contentStale = true;
			session.MoveAssets(
				[&](Engine::ValueObject& fields)
				{
					MoveAssetPaths(fields, oldPath, newPath);
				},
				[&](const std::string& path)
				{
					std::string moved = MovedPath(path, oldPath, newPath);
					return moved.empty() ? path : moved;
				});
		}

		materialColors.clear();
		ScanAssets();
		autosavedRevision = session.GetRevision() - 1;

		for (const std::string& problem : result.Problems)
		{
			std::cerr << "[Editor] Its references could not be changed in " << problem << '\n';
		}

		Say("Moved " + from + " to " + to +
				(result.Files.empty() ? std::string(".")
						: "; " + std::to_string(result.Files.size()) + (result.Files.size() == 1 ? " file that uses it was changed." : " files that use it were changed.")) +
				(result.Problems.empty() ? "" : " Some could not be: see the console."),
			result.Problems.empty() ? LogLevel::Info : LogLevel::Warning);
		return true;
	}

	// --- Prefabs -----------------------------------------------------------------------

	bool Editor::MakePrefab(std::uint64_t id, const std::string& folder, std::string* error)
	{
		const EntityRecord* record = session.GetDocument().Find(id);

		if (playing || id == 0 || !record)
		{
			return false;
		}

		std::string stem;

		for (const char c : record->Name)
		{
			stem += std::isalnum(static_cast<unsigned char>(c)) || c == ' ' || c == '-' || c == '_' ? c : '_';
		}

		const std::string path = NewFileName(folder.starts_with("Assets") ? folder : std::string("Assets"), stem.empty() ? "Prefab" : stem, Engine::PrefabExtension);
		std::string problem;

		if (!CreatePrefab(session, prefabs, id, path.substr(7), &problem))
		{
			Say("The prefab could not be made: " + problem, LogLevel::Error);

			if (error)
			{
				*error = problem;
			}

			return false;
		}

		ScanAssets();
		Say("Made " + path + ".");
		return true;
	}

	std::vector<Gui::MenuItem> Editor::MakePrefabMenu(std::uint64_t id)
	{
		const std::uint64_t root = GetInstanceRoot(session.GetDocument(), id);

		if (root == 0)
		{
			return { { .Label = "Make Prefab", .Enabled = !playing && id != 0, .Symbol = Icon::Entity,
				.Action = [this, id] { Defer([this, id] { MakePrefab(id, assetFolder); }); } } };
		}

		const std::string file = GetPrefabLink(*session.GetDocument().Find(root))->File;
		return {
			{ .Label = "Open Prefab", .Enabled = !playing, .Symbol = Icon::Entity,
				.Action = [this, file] { Defer([this, file] { OpenStage("Assets/" + file); }); } },
			{ .Label = "Show Prefab File",
				.Action =
					[this, file]
				{
					Defer(
						[this, file]
						{
							settings.Layout.Show("Assets");
							assetFolder = "Assets/" + file.substr(0, file.rfind('/') == std::string::npos ? 0 : file.rfind('/'));
							assetFolder = assetFolder.back() == '/' ? assetFolder.substr(0, assetFolder.size() - 1) : assetFolder;
							assetFilter.clear();
							SelectAsset("Assets/" + file);
						});
				} },
			{ .Label = "Apply Changes to Prefab", .Enabled = !playing, .Symbol = Icon::Save, .Action =
						 [this, root]
					 {
						 Defer(
							 [this, root]
							 {
								 Confirm("Change the prefab?", "Its file takes over the changes made here, and so do all other copies of it, in every scene. Undo does not bring the old file back.",
									 "Change Prefab", [this, root] { ApplyPrefab(root); });
							 });
					 } },
			{ .Label = "Revert to Prefab", .Enabled = !playing, .Symbol = Icon::Undo,
				.Action = [this, root] { Defer([this, root] { RevertToPrefab(session, prefabs, root); }); } },
			{ .Label = "Unlink from Prefab", .Enabled = !playing, .Action = [this, root] { Defer([this, root] { UnlinkPrefab(session, root); }); } },
		};
	}

	bool Editor::ApplyPrefab(std::uint64_t root)
	{
		std::string error;

		if (!ApplyToPrefab(session, prefabs, root, &error))
		{
			Say("The prefab was not changed: " + error, LogLevel::Error);
			return false;
		}

		Say("The prefab file was written. Its other instances follow, those in other scenes when they are opened.");
		return true;
	}

	// --- Pictures of projects ----------------------------------------------------------

	void Editor::UpdatePreview()
	{
		if (previewShot)
		{
			if (!previewShot->Asked)
			{
				previewShot->Asked = engine.RequestCapture(previewShot->File, true);

				if (!previewShot->Asked)
				{
					previewShot.reset();
				}

				return;
			}

			if (!previewShot->Working)
			{
				// Read, made small and written on a helper thread, which waits for the file.
				previewShot->Working = true;
				engine.GetJobSystem()->ScheduleBlocking(
					[shot = previewShot]
					{
						Swim::Tooling::Image image;
						bool read = false;

						for (int i = 0; i < 60 && !(read = ReadPpm(shot->File, image)); ++i)
						{
							std::this_thread::sleep_for(std::chrono::milliseconds(50));
						}

						if (read)
						{
							const std::uint32_t height = std::max(1u, image.Height * 320u / image.Width);
							const auto view = Swim::Tooling::TileImages(std::span(&image, 1), 320, height, 1, 0);
							WritePpm(shot->Target, view);

							if (!shot->View.empty())
							{
								std::error_code code;
								std::filesystem::create_directories(shot->View.parent_path(), code);
								WritePpm(shot->View, view);
							}
						}

						std::error_code ignored;
						std::filesystem::remove(shot->File, ignored);
						shot->Done.store(true, std::memory_order_release);
					});
			}

			if (previewShot->Done.load(std::memory_order_acquire))
			{
				previewShot.reset();
			}

			return;
		}

		if (previewAt > 0.0 && seconds >= previewAt && project && scene && sceneVisible && !opening && !shooting && !playing && content.GetPendingCount() == 0 &&
			dialog == Dialog::None)
		{
			previewAt = 0.0;
			previewShot = std::make_shared<PreviewShot>();
			previewShot->File = project->GetPrivateFolder() / "Preview.tmp.ppm";
			previewShot->Target = project->GetPrivateFolder() / "Preview.ppm";
			previewShot->View = scenePath.empty() ? std::filesystem::path() : Thumbnails::GetViewFile(project->GetPrivateFolder(), scenePath);
		}
	}

} // namespace SwimEditor
